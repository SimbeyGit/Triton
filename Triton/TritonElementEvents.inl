// Included by TritonInteraction.cpp. Only this adapter translates the host ABI.
static PCWSTR ElementEventName (DWORD kind)
{
	static const struct
	{
		DWORD kind;
		PCWSTR name;
	} names[] =
	{
		{TritonEventClick, L"click"},
		{TritonEventInput, L"input"},
		{TritonEventChange, L"change"},
		{TritonEventSubmit, L"submit"},
		{TritonEventReset, L"reset"},
		{TritonEventBeforeInput, L"beforeinput"},
		{TritonEventInvalid, L"invalid"},
		{TritonEventFormData, L"formdata"},
		{TritonEventKeyDown, L"keydown"},
		{TritonEventKeyUp, L"keyup"},
		{TritonEventPointerDown, L"pointerdown"},
		{TritonEventPointerUp, L"pointerup"},
		{TritonEventFocus, L"focus"},
		{TritonEventBlur, L"blur"},
		{TritonEventFocusIn, L"focusin"},
		{TritonEventFocusOut, L"focusout"},
		{TritonEventCompositionStart, L"compositionstart"},
		{TritonEventCompositionUpdate, L"compositionupdate"},
		{TritonEventCompositionEnd, L"compositionend"},
		{TritonEventCopy, L"copy"},
		{TritonEventCut, L"cut"},
		{TritonEventPaste, L"paste"},
		{TritonEventBeforeToggle, L"beforetoggle"},
		{TritonEventToggle, L"toggle"},
		{TritonEventCommand, L"command"},
		{TritonEventCancel, L"cancel"},
		{TritonEventClose, L"close"}
	};
	for(UINT i = 0; i < ARRAYSIZE(names); ++i)
	{
		if(names[i].kind == kind)
		{
			return names[i].name;
		}
	}
	return NULL;
}

static DWORD ElementEventOrigin (TritonEventOrigin origin)
{
	switch(origin)
	{
	case TritonEventPointer:
		return TritonOriginPointer;
	case TritonEventKeyboard:
		return TritonOriginKeyboard;
	case TritonEventAccessibility:
		return TritonOriginAccessibility;
	case TritonEventNative:
		return TritonOriginNative;
	case TritonEventSynthetic:
		return TritonOriginSynthetic;
	}
	return 0;
}

// Only the innermost synchronous sink can update its own document. A nested
// dispatch (including a synthetic one) must not inherit the caller's access.
struct NativeElementCall
{
	CTritonDocument* document;
	ULONG_PTR load;
	ULONG generation;
};

static __declspec(thread) const NativeElementCall* s_nativeCall;

HRESULT CTritonDocument::InvokeElementSink (ITritonElementEventSink* sink, const TritonElementEvent* info, DWORD* actions)
{
	// Keep synthetic delivery distinct from application code outside a sink.
	const NativeElementCall call = {TritonOriginSynthetic == info->origin ? NULL : this,
		m_pControl ? m_pControl->m_nDocumentLoad : 0, m_domGeneration};
	const NativeElementCall* previous = s_nativeCall;
	s_nativeCall = &call;
	HRESULT hr = sink->OnElementEvent(info, actions);
	s_nativeCall = previous;
	return hr;
}

bool CTritonDocument::IsCurrentPresentation (ULONG_PTR load, ULONG generation) const
{
	return load && m_dwThread == GetCurrentThreadId() && generation == m_domGeneration &&
		!m_retiringListeners && !m_fDesignMode && !m_fEditing && !m_srMarkupOwner &&
		m_pControl && m_pControl->m_srDocument == this && load == m_pControl->m_nDocumentLoad &&
		!m_pControl->IsFrameContext() && !m_pControl->m_modeChanges && !m_pControl->m_fChangingActivation &&
		!m_pControl->m_srPendingDocument && READYSTATE_COMPLETE == m_pControl->m_eDocumentState;
}

VOID CTritonDocument::AuthorizeNativePresentation (ULONG_PTR load)
{
	const ULONG generation = m_domGeneration;
	DWORD flags = 0;
	if(!IsCurrentPresentation(load, generation) || !m_pControl->m_srClientSite)
	{
		return;
	}

	// AddRef, QueryInterface, the decision and Release may all reenter.
	// Site changes and same-document reloads retire the DOM generation.
	{
		TStackRef<IOleClientSite> client(m_pControl->m_srClientSite);
		TStackRef<ITritonNativePresentationSite> site;
		if(!IsCurrentPresentation(load, generation) || S_OK != client.QueryInterface(&site) || !site ||
			!IsCurrentPresentation(load, generation) ||
			S_OK != site->AuthorizeNativePresentation(static_cast<IHTMLDocument2*>(this), load, &flags))
		{
			return;
		}
	}
	if(TritonPresentationInnerText == flags && IsCurrentPresentation(load, generation))
	{
		m_nativeTextLoad = load;
	}
}

bool CTritonDocument::CanWriteNativeText () const
{
	if(s_nativeCall && s_nativeCall->document != this)
	{
		return false;
	}
	const ULONG_PTR load = s_nativeCall ? s_nativeCall->load : m_nativeTextLoad;
	const ULONG generation = s_nativeCall ? s_nativeCall->generation : m_domGeneration;
	return IsCurrentPresentation(load, generation) && m_pControl->IsBrowserVisible() &&
		!InScript() && m_srDomOwner && !m_srDomOwner->guard;
}

class CNativeElementListener : public CBaseUnknown, public ITritonDomEventListener
{
public:
	CNativeElementListener* next;
	CTritonDocument* document;
	TritonNodeIdentity node;
	sysint index;
	ULONG editId;
	DWORD kind;
	DWORD options;
	TStackRef<IUnknown> identity;
	TStackRef<ITritonElementEventSink> sink;

	IMP_BASE_UNKNOWN

	virtual HRESULT VirtualQueryInterface (REFIID, PVOID* object)
	{
		*object = NULL;
		return E_NOINTERFACE;
	}

	bool Matches (const TritonNodeIdentity& key) const
	{
		return node.generation == key.generation && node.serial == key.serial && node.kind == key.kind;
	}

	bool Capture () const
	{
		return (options & TritonCapture) != 0;
	}

	virtual HRESULT HandleEvent (CTritonDomEvent& event)
	{
		HRESULT hr;
		TStackRef<CTritonDocument> owner(document);
		TStackRef<IHTMLElement> target;
		TStackRef<IHTMLElement> current;
		TStackRef<IHTMLElement> submitter;
		TritonElementEvent info = {sizeof(info)};
		DWORD actions = 0;
		CheckIfIgnore(!document || (TritonEventSynthetic == event.origin && !(options & TritonIncludeSynthetic)), S_FALSE);
		Check(event.target.object->QueryInterface(IID_IHTMLElement, reinterpret_cast<void**>(&target)));
		Check(event.current.object->QueryInterface(IID_IHTMLElement, reinterpret_cast<void**>(&current)));
		if(event.submitterObject)
		{
			Check(event.submitterObject->QueryInterface(IID_IHTMLElement, reinterpret_cast<void**>(&submitter)));
		}
		info.kind = kind;
		info.phase = CTritonDomEvent::Capture == event.phase ? TritonPhaseCapture :
			(CTritonDomEvent::Target == event.phase ? TritonPhaseTarget : TritonPhaseBubble);
		info.origin = ElementEventOrigin(event.origin);
		info.state = (event.bubbles ? TritonBubbles : 0) | (event.cancelable ? TritonCancelable : 0) |
			(event.DefaultPrevented() ? TritonDefaultPrevented : 0) | (event.trusted ? TritonTrusted : 0);
		info.target = target;
		info.currentTarget = current;
		info.submitter = submitter;

		// Invoke holds this adapter (and therefore its sink) until we return.
		// Filter first so skipped synthetic events cannot consume a once listener.
		if(options & TritonOnce)
		{
			document->RemoveElementListener(this);
		}
		hr = owner->InvokeElementSink(sink, &info, &actions);
		CheckIfIgnore(S_OK != hr, hr);
		CheckIfIgnore(actions & ~(TritonPreventDefault | TritonStopPropagation | TritonStopImmediate), E_INVALIDARG);
		if(actions & TritonPreventDefault)
		{
			event.PreventDefault();
		}
		if(actions & TritonStopImmediate)
		{
			event.StopImmediatePropagation();
		}
		else if(actions & TritonStopPropagation)
		{
			event.StopPropagation();
		}

	Cleanup:
		return hr;
	}
};

HRESULT CTritonDocument::ChangeElementListener (CTritonDomBinding& binding, DWORD kind, ITritonElementEventSink* sink,
	DWORD options, bool add)
{
	HRESULT hr;
	TStackRef<CTritonDocument> document;
	TStackRef<IUnknown> identity;
	TStackRef<ITritonElementEventSink> retained;
	TStackRef<CNativeElementListener> listener;
	PCWSTR name = ElementEventName(kind);
	const bool capture = (options & TritonCapture) != 0;
	const HRESULT disconnected = add ? CO_E_OBJNOTCONNECTED : S_FALSE;
	CTritonDomArena* arena = binding.Arena();
	TritonNodeIdentity key;
	CheckIfIgnore(!sink, E_POINTER);
	CheckIfIgnore(!name || (options & ~(TritonCapture | TritonOnce | TritonPassive | TritonIncludeSynthetic)), E_INVALIDARG);
	CheckIfIgnore(!arena || !arena->owner, disconnected);
	CheckIfIgnore(arena->owner->thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIfIgnore(arena->Detached() || !arena->owner->document, disconnected);
	document.Set(arena->owner->document);
	const ULONG generation = document->m_domGeneration;
	key = binding.Identity();

	// QueryInterface and AddRef may run host code, including a navigation.
	CheckNoTrace(sink->QueryInterface(IID_IUnknown, reinterpret_cast<void**>(&identity)));
	CheckIfIgnore(!identity, E_NOINTERFACE);
	if(add)
	{
		retained.Set(sink);
	}
	arena = binding.Arena();
	CheckIfIgnore(!arena || arena->Detached() || !document->m_srTextContent ||
		arena != document->m_srTextContent->DomArena() || generation != document->m_domGeneration ||
		key.generation != binding.Identity().generation || key.serial != binding.Identity().serial ||
		key.kind != binding.Identity().kind || document->m_retiringListeners, disconnected);
	CTritonControl* control = document->m_pControl;
	CheckIfIgnore(!control || control->m_srDocument != static_cast<CTritonDocument*>(document), disconnected);
	CheckIfIgnore(add && (document->m_fDesignMode || !control->IsBrowserVisible() || control->IsFrameContext() ||
		control->m_modeChanges || control->m_fChangingActivation || control->m_srPendingDocument ||
		READYSTATE_COMPLETE != control->m_eDocumentState), E_ACCESSDENIED);
	sysint index = document->m_srTextContent->FindDomElement(binding.Node());
	CheckIfIgnore(index < 0, disconnected);
	ULONG editId = document->m_srTextContent->GetElement(index).editId;
	CheckIfIgnore(!editId, disconnected);
	for(CNativeElementListener* entry = document->m_elementListeners; entry; entry = entry->next)
	{
		if(entry->Matches(key) && entry->kind == kind && entry->Capture() == capture &&
			entry->identity == static_cast<IUnknown*>(identity))
		{
			CheckIfIgnore(add, S_FALSE);
			document->RemoveElementListener(entry);
			hr = S_OK;
			goto Cleanup;
		}
	}
	CheckIfIgnore(!add, S_FALSE);
	listener.Attach(__new CNativeElementListener);
	CheckAlloc(listener);
	listener->document = document;
	listener->node = key;
	listener->index = index;
	listener->editId = editId;
	listener->kind = kind;
	listener->options = options;
	listener->identity.Attach(identity.Detach());
	listener->sink.Attach(retained.Detach());
	CheckNoTrace(document->m_domEvents.Add(editId, name, listener, capture, false, (options & TritonPassive) != 0));
	listener->next = document->m_elementListeners;
	document->m_elementListeners = listener.Detach();

Cleanup:
	return hr;
}

VOID CTritonDocument::RemoveElementListener (CNativeElementListener* listener)
{
	CNativeElementListener** link = &m_elementListeners;
	while(*link && *link != listener)
	{
		link = &(*link)->next;
	}
	if(*link)
	{
		*link = listener->next;
		listener->document = NULL;
		m_domEvents.Remove(listener->editId, ElementEventName(listener->kind), listener, listener->Capture());
		listener->Release();
	}
}

// Surviving nodes keep their edit IDs and dispatcher order. Unlink the entire
// retired set before any external Release can observe partially published edits.
CNativeElementListener* CTritonDocument::UnlinkElementListeners (const TArray<sysint>* mapping)
{
	CNativeElementListener* retired = NULL;
	CNativeElementListener** link = &m_elementListeners;
	while(*link)
	{
		CNativeElementListener* entry = *link;
		sysint index = mapping && entry->index < mapping->Length() ? (*mapping)[entry->index] : -1;
		TritonNodeIdentity key;
		if(index >= 0 && index < m_srTextContent->ElementCount() && m_srTextContent->GetElement(index).editId == entry->editId &&
			S_OK == m_srTextContent->DomArena()->Identify(m_srTextContent->GetElement(index).node, key) && entry->Matches(key))
		{
			entry->index = index;
			link = &entry->next;
		}
		else
		{
			*link = entry->next;
			entry->document = NULL;
			if(mapping)
			{
				m_domEvents.Remove(entry->editId, ElementEventName(entry->kind), entry, entry->Capture());
			}
			entry->next = retired;
			retired = entry;
		}
	}
	return retired;
}

VOID CTritonDocument::ReleaseElementListeners (CNativeElementListener* listeners)
{
	while(listeners)
	{
		CNativeElementListener* entry = listeners;
		listeners = entry->next;
		entry->Release();
	}
}

VOID CTritonDocument::EndInteractiveSession ()
{
	const bool retiring = m_retiringListeners;
	m_retiringListeners = true;
	m_nativeTextLoad = 0;
	++m_domGeneration;
	CNativeElementListener* listeners = UnlinkElementListeners(NULL);
	m_domEvents.Clear();
	RevokeScript();
	ReleaseElementListeners(listeners);
	m_retiringListeners = retiring;
}

