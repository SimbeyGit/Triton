// Included by TritonInteraction.cpp. Only this adapter translates the host ABI.
static bool IsClippedEvent (DWORD kind)
{
	return TritonEventClippedBoundsChange == kind || TritonEventClippedFragmentsChange == kind;
}

static bool IsBoundsEvent (DWORD kind)
{
	return TritonEventBoundsChange == kind || IsClippedEvent(kind);
}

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
		{TritonEventDoubleClick, L"dblclick"},
		{TritonEventScroll, L"scroll"},
		{TritonEventResize, L"resize"},
		{TritonEventBoundsChange, L"boundschange"},
		{TritonEventClippedBoundsChange, L"clippedboundschange"},
		{TritonEventClippedFragmentsChange, L"clippedfragmentschange"},
		{TritonEventTextSelectionChange, L"textselectionchange"}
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
	DWORD scope;
	DWORD kind;
	DWORD options;
	TStackRef<IUnknown> identity;
	TStackRef<ITritonElementEventSink> sink;
	TStackRef<ITritonElementEventSink2> extended;
	TStackRef<ITritonDocumentEventSink> documentSink;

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

	bool WatchesFieldSelection () const
	{
		return !scope && TritonEventTextSelectionChange == kind && (options & TritonIncludeSynthetic);
	}

	bool WatchesGeometry () const
	{
		return !scope && (TritonEventResize == kind || IsBoundsEvent(kind)) && (options & TritonIncludeSynthetic);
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
		TStackRef<IUnknown> currentScope;
		TStackRef<IHTMLElement> submitter;
		TritonElementEvent info = {sizeof(info)};
		DWORD actions = 0;
		CheckIfIgnore(!owner || (TritonEventSynthetic == event.origin && !(options & TritonIncludeSynthetic)), S_FALSE);
		// The dispatcher also carries window-only notifications for script.
		// Both native APIs are restricted to paths starting at an element.
		CheckIfIgnore(!event.target.identity || TritonWindowEventTarget == event.target.identity, S_FALSE);
		Check(event.target.object->QueryInterface(IID_IHTMLElement, reinterpret_cast<void**>(&target)));
		if(scope)
		{
			CheckIfIgnore(!owner->IsNativeDomActive(), S_FALSE);
			Check(event.current.object->QueryInterface(IID_IUnknown, reinterpret_cast<void**>(&currentScope)));
		}
		else
		{
			Check(event.current.object->QueryInterface(IID_IHTMLElement, reinterpret_cast<void**>(&current)));
		}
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
		// Only real collected data is visible, and only while inside a
		// native formdata sink. A script-created event has no such data.
		event.nativeFormCallback = NULL != event.formData;
		if(documentSink || extended)
		{
			TritonElementEventDetails details = {sizeof(details)};
			EventDetails(event, kind, details);
			if(documentSink)
			{
				TritonDocumentEvent scoped = {sizeof(scoped), scope, kind, info.phase, info.origin, info.state,
					target, currentScope, submitter};
				hr = documentSink->OnDocumentEvent(&scoped, &details, &actions);
			}
			else
			{
				hr = extended->OnElementEvent2(&info, &details, &actions);
			}
		}
		else
		{
			hr = sink->OnElementEvent(&info, &actions);
		}
		event.nativeFormCallback = false;
		// Queueing navigation can precede the dispatcher generation
		// change. Do not continue the old path through the new load.
		if((documentSink || event.nativeOnly) && !owner->IsNativeDomActive())
		{
			event.StopImmediatePropagation();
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

// A reload can reuse the document COM object. Give each query a binding
// to the current interactive session while preserving document identity.
class CTritonDocument::CDocumentEvents : public CBaseUnknown, public ITritonDocumentEvents
{
	TStackRef<CTritonDocument> m_document;
	ULONG m_generation;

	HRESULT Change (DWORD scope, DWORD kind, ITritonDocumentEventSink* sink, DWORD options, bool add)
	{
		HRESULT hr;
		CheckIfIgnore(m_document->m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
		CheckIfIgnore(TritonScopeDocument != scope && TritonScopeWindow != scope, E_INVALIDARG);
		CheckIfIgnore(m_generation != m_document->m_domGeneration || m_document->m_retiringListeners,
			add ? CO_E_OBJNOTCONNECTED : S_FALSE);
		hr = m_document->ChangeNativeListener(NULL, scope, kind, NULL, sink, options, add);

	Cleanup:
		return hr;
	}

public:
	CDocumentEvents (CTritonDocument* document) : m_document(document), m_generation(document->m_domGeneration)
	{
	}

	IFACEMETHODIMP QueryInterface (REFIID riid, PVOID* result)
	{
		return VirtualQueryInterface(riid, result);
	}

	IFACEMETHODIMP_(ULONG) AddRef ()
	{
		return CBaseUnknown::AddRef();
	}

	IFACEMETHODIMP_(ULONG) Release ()
	{
		return CBaseUnknown::Release();
	}

	virtual HRESULT VirtualQueryInterface (REFIID riid, PVOID* result)
	{
		return m_document->QueryInterface(riid, result);
	}

	IFACEMETHODIMP AddEventListener (DWORD scope, DWORD kind, ITritonDocumentEventSink* sink, DWORD options)
	{
		return Change(scope, kind, sink, options, true);
	}

	IFACEMETHODIMP RemoveEventListener (DWORD scope, DWORD kind, ITritonDocumentEventSink* sink, DWORD options)
	{
		return Change(scope, kind, sink, options, false);
	}
};

HRESULT CTritonDocument::QueryDocumentEvents (PVOID* result)
{
	HRESULT hr = S_OK;
	*result = NULL;
	CheckIfIgnore(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIfIgnore(m_retiringListeners, CO_E_OBJNOTCONNECTED);
	*result = static_cast<ITritonDocumentEvents*>(__new CDocumentEvents(this));
	CheckAlloc(*result);

Cleanup:
	return hr;
}

HRESULT CTritonDocument::ChangeElementListener (CTritonDomBinding& binding, DWORD kind, ITritonElementEventSink* sink,
	DWORD options, bool add)
{
	HRESULT hr;
	CTritonDomArena* arena = binding.Arena();
	const HRESULT disconnected = add ? CO_E_OBJNOTCONNECTED : S_FALSE;
	CheckIfIgnore(!sink, E_POINTER);
	CheckIfIgnore(!arena || !arena->owner, disconnected);
	CheckIfIgnore(arena->owner->thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIfIgnore(arena->Detached() || !arena->owner->document, disconnected);
	hr = arena->owner->document->ChangeNativeListener(&binding, 0, kind, sink, NULL, options, add);

Cleanup:
	return hr;
}

HRESULT CTritonDocument::ChangeNativeListener (CTritonDomBinding* binding, DWORD scope, DWORD kind,
	ITritonElementEventSink* elementSink, ITritonDocumentEventSink* documentSink, DWORD options, bool add)
{
	HRESULT hr;
	TStackRef<CTritonDocument> self(this);
	TStackRef<IUnknown> identity;
	TStackRef<ITritonElementEventSink> retained;
	TStackRef<ITritonElementEventSink2> extended;
	TStackRef<ITritonDocumentEventSink> scoped;
	TStackRef<CNativeElementListener> listener;
	IUnknown* sink = binding ? static_cast<IUnknown*>(elementSink) : static_cast<IUnknown*>(documentSink);
	PCWSTR name = ElementEventName(kind);
	const bool capture = (options & TritonCapture) != 0;
	const HRESULT disconnected = add ? CO_E_OBJNOTCONNECTED : S_FALSE;
	const ULONG generation = m_domGeneration;
	TritonNodeIdentity key = {0};
	sysint index = -1;
	ULONG editId = TritonScopeWindow == scope ? TritonWindowEventTarget : 0;
	CheckIfIgnore(!sink, E_POINTER);
	CheckIfIgnore(!name || (options & ~(TritonCapture | TritonOnce | TritonPassive | TritonIncludeSynthetic)), E_INVALIDARG);
	if(binding)
	{
		key = binding->Identity();
	}

	// QueryInterface and AddRef may run host code, including a navigation.
	CheckNoTrace(sink->QueryInterface(IID_IUnknown, reinterpret_cast<void**>(&identity)));
	CheckIfIgnore(!identity, E_NOINTERFACE);
	if(add && documentSink)
	{
		scoped.Set(documentSink);
	}
	else if(add)
	{
		hr = sink->QueryInterface(IID_ITritonElementEventSink2, reinterpret_cast<void**>(&extended));
		CheckIfIgnore(FAILED(hr) && E_NOINTERFACE != hr, hr);
		if(!extended)
		{
			retained.Set(elementSink);
		}
	}
	CheckIfIgnore(generation != m_domGeneration || m_retiringListeners || !m_srTextContent ||
		!m_pControl || m_pControl->m_srDocument != this, disconnected);
	if(binding)
	{
		CTritonDomArena* arena = binding->Arena();
		CheckIfIgnore(!arena || arena->Detached() || arena != m_srTextContent->DomArena() ||
			key.generation != binding->Identity().generation || key.serial != binding->Identity().serial ||
			key.kind != binding->Identity().kind, disconnected);
		CheckIfIgnore(add && (m_fDesignMode || !m_pControl->IsBrowserVisible() || m_pControl->IsFrameContext() ||
			m_pControl->m_modeChanges || m_pControl->m_fChangingActivation || m_pControl->m_srPendingDocument ||
			READYSTATE_COMPLETE != m_pControl->m_eDocumentState), E_ACCESSDENIED);
		index = m_srTextContent->FindDomElement(binding->Node());
		CheckIfIgnore(index < 0, disconnected);
		editId = m_srTextContent->GetElement(index).editId;
		CheckIfIgnore(!editId, disconnected);
	}
	else
	{
		CheckIfIgnore(add && !IsNativeDomActive(), E_ACCESSDENIED);
	}
	for(CNativeElementListener* entry = m_elementListeners; entry; entry = entry->next)
	{
		if(entry->scope == scope && (!binding || entry->Matches(key)) && entry->kind == kind && entry->Capture() == capture &&
			entry->identity == static_cast<IUnknown*>(identity))
		{
			CheckIfIgnore(add, S_FALSE);
			RemoveElementListener(entry);
			hr = S_OK;
			goto Cleanup;
		}
	}
	CheckIfIgnore(!add, S_FALSE);
	listener.Attach(__new CNativeElementListener);
	CheckAlloc(listener);
	listener->document = this;
	listener->node = key;
	listener->index = index;
	listener->editId = editId;
	listener->scope = scope;
	listener->kind = kind;
	listener->options = options;
	listener->identity.Attach(identity.Detach());
	listener->sink.Attach(retained.Detach());
	listener->extended.Attach(extended.Detach());
	listener->documentSink.Attach(scoped.Detach());
	CheckNoTrace(m_domEvents.Add(editId, name, listener, capture, false, (options & TritonPassive) != 0,
		TritonEventScroll == kind || TritonEventResize == kind || IsBoundsEvent(kind) || TritonEventTextSelectionChange == kind));
	if(listener->WatchesGeometry() || listener->WatchesFieldSelection())
	{
		hr = listener->WatchesFieldSelection() ? WatchFieldSelection(editId, index) : WatchGeometry(editId, index, kind);
		if(FAILED(hr))
		{
			m_domEvents.Remove(editId, name, listener, capture);
			goto Cleanup;
		}
	}
	listener->next = m_elementListeners;
	m_elementListeners = listener.Detach();
	ChangeListenerCount(m_elementListeners, true);

Cleanup:
	return hr;
}

VOID CTritonDocument::ChangeListenerCount (const CNativeElementListener* listener, bool add)
{
	const DWORD kind = listener->kind;
	if(listener->WatchesGeometry())
	{
		if(!add)
		{
			UnwatchGeometry(listener->editId, kind);
		}
	}
	else if(listener->WatchesFieldSelection())
	{
		FieldSelectionWatch* watch;
		if(!add && SUCCEEDED(m_fieldSelections.FindPtr(listener->editId, &watch)) && !--watch->listeners)
		{
			m_fieldSelections.Remove(listener->editId, NULL);
		}
	}
	else if(TritonEventScroll == kind)
	{
		if(add)
		{
			++m_scrollListeners;
		}
		else
		{
			Assert(m_scrollListeners);
			--m_scrollListeners;
			if(!m_scrollListeners)
			{
				m_scrollEvents.Clear();
			}
		}
	}
	else
	{
		m_pointerListeners.Change(kind, add);
	}
}

bool CTritonDocument::GeometryPending () const
{
	return m_layoutPending || m_boundsPending;
}

VOID CTritonControl::PostViewEvents ()
{
	if(!m_viewEventHold && !m_viewEventPosted && m_hwnd && m_srDocument &&
		(m_srDocument->m_scrollEvents.Length() || m_srDocument->GeometryPending() || m_srDocument->m_fieldSelectionPending))
	{
		m_viewEventPosted = 0 != PostMessageW(m_hwnd, WM_TRITON_VIEW_EVENTS, 0, 0);
	}
}

bool CTritonDocument::FieldSelectionWatch::Update (const TritonFormControl& field)
{
	const bool changed = start != field.selectionStart || end != field.selectionEnd || backward != field.selectionBackward;
	due = 0;
	start = field.selectionStart;
	end = field.selectionEnd;
	backward = field.selectionBackward;
	return changed;
}

HRESULT CTritonDocument::WatchFieldSelection (ULONG identity, sysint element)
{
	HRESULT hr = S_OK;
	const TritonStyledElement& entry = m_srTextContent->GetElement(element);
	// Ancestors may capture without observing a field of their own.
	CheckIfIgnore(entry.iField < 0 || entry.iOption >= 0, S_OK);
	const TritonFormControl& field = m_srTextContent->Forms()->Control(entry.iField);
	CheckIfIgnore(!field.IsText() || TritonFormControl::Password == field.kind, S_OK);
	FieldSelectionWatch* existing;
	if(SUCCEEDED(m_fieldSelections.FindPtr(identity, &existing)))
	{
		++existing->listeners;
	}
	else
	{
		FieldSelectionWatch watch = {element, 1};
		watch.Update(field);
		hr = m_fieldSelections.Add(identity, watch);
	}

Cleanup:
	return hr;
}

VOID CTritonDocument::DeliverFieldSelectionEvents (bool notify)
{
	if(notify && !m_fieldSelectionPending)
	{
		return;
	}
	m_fieldSelectionPending = false;
	const ULONG generation = m_domGeneration;
	const UINT round = ++m_fieldSelectionRounds;
	const bool deliver = notify && round <= 8 && IsNativeDomActive();
	sysint i = 0;
	while(i < m_fieldSelections.Length())
	{
		const ULONG identity = m_fieldSelections.GetKey(i);
		FieldSelectionWatch& watch = *m_fieldSelections.GetValuePtr(i++);
		// Finish this batch even if a previous sink queued more work.
		// At the feedback limit or on hide, just refresh the baselines.
		if(deliver && watch.due != round)
		{
			continue;
		}
		const sysint element = watch.element;
		const TritonStyledElement& entry = m_srTextContent->GetElement(element);
		if(entry.iField < 0 || entry.iOption >= 0)
		{
			continue;
		}
		const TritonFormControl& field = m_srTextContent->Forms()->Control(entry.iField);
		if(!field.IsText() || TritonFormControl::Password == field.kind || !watch.Update(field) ||
			!deliver || !DialogAllowsElement(element))
		{
			continue;
		}
		CTritonDomEvent event(ElementEventName(TritonEventTextSelectionChange), TritonEventSynthetic, false, false);
		event.nativeOnly = true;
		DispatchDomEvent(element, event);
		// Never retain field or watch references across host code. A once
		// listener can remove the current key, and a callback can rebind it.
		if(generation != m_domGeneration || !IsNativeDomActive())
		{
			break;
		}
		if(m_fieldSelections.IndexOf(identity, &i))
		{
			++i;
		}
	}
	if(!m_fieldSelectionPending)
	{
		m_fieldSelectionRounds = 0;
	}
}

HRESULT CTritonDocument::WatchGeometry (ULONG identity, sysint element, DWORD kind)
{
	HRESULT hr;
	bool changed;
	GeometryWatch watch = {identity, element, kind, 1};
	GeometrySample sample;
	sysint insert = m_geometryWatches.Length();
	for(sysint i = 0; i < m_geometryWatches.Length(); ++i)
	{
		GeometryWatch& entry = m_geometryWatches[i];
		if(entry.identity != identity)
		{
			continue;
		}
		if(entry.kind == kind)
		{
			++entry.listeners;
			hr = S_OK;
			goto Cleanup;
		}
		// Keep both clipped reads together so a delivery pass can reuse
		// one renderer result without retaining lists for bounds alone.
		if(IsClippedEvent(kind) && IsClippedEvent(entry.kind))
		{
			insert = i + 1;
		}
	}
	// The first listener establishes a baseline, even before the first paint.
	CheckNoTrace(MeasureGeometry(watch, sample, changed));
	Check(m_geometryWatches.InsertAt(watch, insert));
	if(insert < m_geometryCursor)
	{
		++m_geometryCursor;
	}
	if(IsBoundsEvent(kind))
	{
		++m_boundsWatches;
	}

Cleanup:
	if(FAILED(hr))
	{
		ReleaseFragments(watch);
	}
	return hr;
}

VOID CTritonDocument::UnwatchGeometry (ULONG identity, DWORD kind)
{
	for(sysint i = 0; i < m_geometryWatches.Length(); ++i)
	{
		GeometryWatch& watch = m_geometryWatches[i];
		if(watch.identity == identity && watch.kind == kind)
		{
			if(!--watch.listeners)
			{
				// A once listener or callback can remove an earlier entry.
				if(i < m_geometryCursor)
				{
					--m_geometryCursor;
				}
				if(IsBoundsEvent(kind) && !--m_boundsWatches)
				{
					m_boundsPending = false;
				}
				ReleaseFragments(watch);
				m_geometryWatches.Remove(i, NULL);
				if(!m_geometryWatches.Length())
				{
					m_layoutPending = false;
					m_geometryRounds = 0;
				}
			}
			break;
		}
	}
}

VOID CTritonDocument::ResetGeometryBaselines ()
{
	m_layoutPending = false;
	m_boundsPending = false;
	m_geometryRounds = 0;
	for(sysint i = 0; i < m_geometryWatches.Length(); ++i)
	{
		ReleaseFragments(m_geometryWatches[i]);
		m_geometryWatches[i].valid = false;
	}
}

VOID CTritonControl::LayoutChanged (CTritonTextContent* content)
{
	// Layout can run during painting, a DOM read or a script. Only queue
	// work here. A page capture listener alone never requests measurements.
	CTritonDocument* document = m_srDocument;
	if(document && document->m_geometryWatches.Length() && document->GetTextContent() == content &&
		document->IsNativeDomActive())
	{
		document->m_layoutPending = true;
		PostViewEvents();
	}
}

VOID CTritonDocument::DeliverGeometryEvents ()
{
	if(!GeometryPending())
	{
		return;
	}
	const bool layoutRequested = m_layoutPending;
	m_layoutPending = false;
	m_boundsPending = false;
	if(!IsNativeDomActive())
	{
		ResetGeometryBaselines();
		return;
	}
	// A later edit may have invalidated the layout that posted the message.
	// Finish that layout before comparing geometry. The control holds posts
	// across this whole pass, including nested message pumps in listeners.
	TStackRef<CTritonControl> control(m_pControl);
	const ULONG generation = m_domGeneration;
	if(FAILED(control->PrepareDocumentLayout(m_srTextContent)) ||
		control->m_renderer.Display().Content() != m_srTextContent)
	{
		return;
	}
	// Scroll affects all bounds and fragment queries. Only layout can change client size.
	const bool layout = layoutRequested || m_layoutPending;
	m_layoutPending = false;
	m_boundsPending = false;
	GeometrySample sample;
	const UINT round = m_geometryRounds;
	m_geometryCursor = 0;
	while(m_geometryCursor < m_geometryWatches.Length())
	{
		GeometryWatch& watch = m_geometryWatches[m_geometryCursor++];
		if(!layout && TritonEventResize == watch.kind)
		{
			continue;
		}
		// A live edit may shift the element. Reuse the last index only
		// while it still identifies the observed node.
		if(watch.element < 0 || watch.element >= m_srTextContent->ElementCount() ||
			m_srTextContent->GetElement(watch.element).editId != watch.identity)
		{
			watch.element = FindDomIdentity(watch.identity);
		}
		const sysint element = watch.element;
		bool changed;
		if(element < 0 || FAILED(MeasureGeometry(watch, sample, changed)))
		{
			continue;
		}
		if(changed && round < 8 && DialogAllowsElement(element))
		{
			CTritonDomEvent event(ElementEventName(watch.kind), TritonEventSynthetic, false, false);
			event.nativeOnly = true;
			DispatchDomEvent(element, event);
			// Do not use watch after host code. Rebuilds remap surviving IDs,
			// and removal can retire any observation, including this one.
			if(generation != m_domGeneration || !IsNativeDomActive() || !m_geometryWatches.Length())
			{
				break;
			}
			const bool stale = control->m_renderer.Display().Content() != m_srTextContent;
			if(GeometryPending() || stale)
			{
				// Resume the whole pass after listener-induced layout or scroll.
				// Accept new baselines silently after eight consecutive rounds.
				m_layoutPending = layout || stale || m_layoutPending;
				m_geometryRounds = round + 1;
				break;
			}
		}
	}
	m_geometryCursor = 0;
	if(!GeometryPending())
	{
		m_geometryRounds = 0;
	}
}

VOID CTritonControl::ScrollChanged (CTritonTextContent* content, sysint element, POINT before, bool pixelChanged, TritonEventOrigin origin)
{
	// A screen renderer can outlive its content. Record identities only,
	// never a display-list pointer, element object or host reference.
	CTritonDocument* document = m_srDocument;
	if(!document || (!document->m_scrollListeners && !document->m_boundsWatches) ||
		content != document->GetTextContent() || !document->IsNativeDomActive() || !content->DomTree())
	{
		return;
	}
	// A watched descendant may move even with no scroll subscriptions.
	if(document->m_boundsWatches)
	{
		document->m_boundsPending = true;
		PostViewEvents();
	}
	if(!pixelChanged || !document->m_scrollListeners)
	{
		return;
	}
	if(element < 0)
	{
		element = content->FindDomElement(content->DomTree()->root);
	}
	else if(content->GetElement(element).node == content->DomTree()->root ||
		(document->m_fQuirksMode && element == content->GetBodyIndex()))
	{
		// ElementScroll exposes the viewport for both of these aliases.
		return;
	}
	if(element < 0 || !document->DialogAllowsElement(element))
	{
		return;
	}
	const ULONG identity = content->GetElement(element).editId;
	TArray<CTritonDocument::PendingScroll>& events = document->m_scrollEvents;
	for(sysint i = 0; i < events.Length(); ++i)
	{
		CTritonDocument::PendingScroll& pending = events[i];
		if(pending.identity == identity)
		{
			// Never promote a programmatic change to trusted input.
			if(TritonEventSynthetic != pending.origin)
			{
				pending.origin = origin;
			}
			PostViewEvents();
			return;
		}
	}
	CTritonDocument::PendingScroll entry = {identity, before, origin};
	if(SUCCEEDED(events.Append(entry)))
	{
		PostViewEvents();
	}
}

VOID CTritonDocument::DeliverScrollEvents ()
{
	TStackRef<CTritonDocument> self(this);
	TArray<PendingScroll> pending;
	const ULONG generation = m_domGeneration;
	pending.Swap(m_scrollEvents);
	for(sysint i = 0; i < pending.Length() && generation == m_domGeneration && IsNativeDomActive(); ++i)
	{
		const PendingScroll& change = pending[i];
		const sysint element = FindDomIdentity(change.identity);
		if(element < 0 || !DialogAllowsElement(element))
		{
			continue;
		}
		// Read through the same layout and viewport rules as IHTMLElement2.
		// Live edits can remove the overflow box itself between notifications.
		POINT current = {0};
		if(S_OK != ElementScroll(element, TritonScrollLeft, current.x, false) ||
			S_OK != ElementScroll(element, TritonScrollTop, current.y, false) ||
			generation != m_domGeneration || !IsNativeDomActive())
		{
			continue;
		}
		// A preceding listener may have moved another pending target.
		// Keep its original baseline and defer it to the next message.
		bool deferred = false;
		for(sysint j = 0; j < m_scrollEvents.Length(); ++j)
		{
			PendingScroll& later = m_scrollEvents[j];
			if(later.identity == change.identity)
			{
				later.before = change.before;
				if(TritonEventSynthetic == change.origin)
				{
					later.origin = change.origin;
				}
				deferred = true;
				break;
			}
		}
		if(!deferred && (change.before.x != current.x || change.before.y != current.y))
		{
			CTritonDomEvent event(L"scroll", change.origin, false, false);
			event.nativeOnly = true;
			DispatchDomEvent(element, event);
		}
	}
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
		ChangeListenerCount(listener, false);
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
		// Document and window registrations have no live tree index.
		if(mapping && entry->scope)
		{
			link = &entry->next;
			continue;
		}
		sysint index = mapping && entry->index < mapping->Length() ? (*mapping)[entry->index] : -1;
		TritonNodeIdentity key;
		if(index >= 0 && index < m_srTextContent->ElementCount() && m_srTextContent->GetElement(index).editId == entry->editId &&
			S_OK == m_srTextContent->DomArena()->Identify(m_srTextContent->GetElement(index).node, key) && entry->Matches(key))
		{
			entry->index = index;
			FieldSelectionWatch* watch;
			if(entry->WatchesFieldSelection() && SUCCEEDED(m_fieldSelections.FindPtr(entry->editId, &watch)))
			{
				watch->element = index;
			}
			link = &entry->next;
		}
		else
		{
			*link = entry->next;
			ChangeListenerCount(entry, false);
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
	m_fieldSelectionPending = false;
	m_fieldSelectionRounds = 0;
	m_domEvents.Clear();
	RevokeScript();
	ReleaseElementListeners(listeners);
	m_retiringListeners = retiring;
}

