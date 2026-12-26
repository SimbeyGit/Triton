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
		{TritonEventClose, L"close"},
		{TritonEventPointerMove, L"pointermove"},
		{TritonEventPointerEnter, L"pointerenter"},
		{TritonEventPointerLeave, L"pointerleave"},
		{TritonEventDoubleClick, L"dblclick"}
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

// Snapshot the originating message before script or host callbacks can pump
// more input. Mouse messages carry their own Shift and Control state.
static DWORD InputModifiers (bool shift, bool control)
{
	return (shift ? TritonModifierShift : 0) | (control ? TritonModifierControl : 0) |
		(GetKeyState(VK_MENU) < 0 ? TritonModifierAlt : 0) |
		(GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0 ? TritonModifierWindowsKey : 0);
}

VOID CTritonDomEvent::CaptureKey (WPARAM value, LPARAM flags, bool ime, bool down)
{
	key = static_cast<UINT>(value);
	modifiers = InputModifiers(GetKeyState(VK_SHIFT) < 0, GetKeyState(VK_CONTROL) < 0);
	repeat = down && (flags & 0x40000000L) != 0;
	composing = ime;
}

VOID CTritonDomEvent::CapturePointer (LPARAM point, WPARAM state)
{
	mouse.point = point;
	mouse.buttons = state & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON | MK_XBUTTON1 | MK_XBUTTON2);
	mouse.modifiers = InputModifiers((state & MK_SHIFT) != 0, (state & MK_CONTROL) != 0);
	mouse.present = true;
}

VOID CTritonDocument::PointerListeners::Change (DWORD kind, bool add)
{
	UINT* count;
	switch(kind)
	{
	case TritonEventPointerMove:
		count = &move;
		break;
	case TritonEventPointerEnter:
		count = &enter;
		break;
	case TritonEventPointerLeave:
		count = &leave;
		break;
	default:
		return;
	}
	if(add)
	{
		++*count;
	}
	else
	{
		Assert(*count);
		--*count;
		if(!Active())
		{
			target = -1;
		}
	}
}

static VOID EventDetails (const CTritonDomEvent& event, DWORD kind, TritonElementEventDetails& details)
{
	if(event.key)
	{
		details.available |= TritonHasKey | TritonHasModifiers | TritonHasComposition;
		details.virtualKey = event.key;
		details.modifiers = event.modifiers;
		details.repeat = event.repeat;
	}
	if(event.mouse.present)
	{
		details.available |= TritonHasPointer | TritonHasModifiers;
		details.clientX = static_cast<SHORT>(LOWORD(event.mouse.point));
		details.clientY = static_cast<SHORT>(HIWORD(event.mouse.point));
		if(TritonEventPointerMove != kind && TritonEventPointerEnter != kind && TritonEventPointerLeave != kind)
		{
			details.button = MK_LBUTTON;
		}
		details.buttons = event.mouse.buttons;
		details.modifiers = event.mouse.modifiers;
	}
	if(event.inputType)
	{
		details.available |= TritonHasComposition;
	}
	if(event.hasToggle)
	{
		details.available |= TritonHasToggle;
		details.oldOpen = event.oldOpen;
		details.newOpen = event.newOpen;
	}
	details.composing = event.composing;
	details.relatedTarget = event.relatedObject;
	details.source = event.sourceObject;
	details.command = event.command;
	details.inputType = event.inputType;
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
	TStackRef<ITritonElementEventSink2> extended;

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
		CheckIfIgnore(!owner || (TritonEventSynthetic == event.origin && !(options & TritonIncludeSynthetic)), S_FALSE);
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
			owner->RemoveElementListener(this);
		}
		if(extended)
		{
			TritonElementEventDetails details = {sizeof(details)};
			EventDetails(event, kind, details);
			hr = extended->OnElementEvent2(&info, &details, &actions);
		}
		else
		{
			hr = sink->OnElementEvent(&info, &actions);
		}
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
	TStackRef<ITritonElementEventSink2> extended;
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
		hr = sink->QueryInterface(IID_ITritonElementEventSink2, reinterpret_cast<void**>(&extended));
		CheckIfIgnore(FAILED(hr) && E_NOINTERFACE != hr, hr);
		if(!extended)
		{
			retained.Set(sink);
		}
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
	listener->extended.Attach(extended.Detach());
	CheckNoTrace(document->m_domEvents.Add(editId, name, listener, capture, false, (options & TritonPassive) != 0));
	listener->next = document->m_elementListeners;
	document->m_elementListeners = listener.Detach();
	document->m_pointerListeners.Change(kind, true);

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
		m_pointerListeners.Change(listener->kind, false);
		listener->document = NULL;
		m_domEvents.Remove(listener->editId, ElementEventName(listener->kind), listener, listener->Capture());
		listener->Release();
	}
}

// Surviving nodes keep their edit IDs and dispatcher order. Unlink the entire
// retired set before any external Release can observe partially published edits.
CNativeElementListener* CTritonDocument::UnlinkElementListeners (const TArray<sysint>* mapping)
{
	if(!mapping)
	{
		m_pointerListeners.ResetTarget();
	}
	else if(m_pointerListeners.target >= 0)
	{
		// Follow a surviving node through a live rebuild, never a replacement
		// with the same HTML id. Invalidate a pending move if the hit vanished.
		sysint next = m_pointerListeners.target < mapping->Length() ? (*mapping)[m_pointerListeners.target] : -1;
		if(next < 0)
		{
			m_pointerListeners.ResetTarget();
		}
		else
		{
			m_pointerListeners.target = next;
		}
	}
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
			m_pointerListeners.Change(entry->kind, false);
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
	++m_domGeneration;
	CNativeElementListener* listeners = UnlinkElementListeners(NULL);
	m_domEvents.Clear();
	RevokeScript();
	ReleaseElementListeners(listeners);
	m_retiringListeners = retiring;
}

