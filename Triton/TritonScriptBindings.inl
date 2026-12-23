// The host function, handles and lookup cache stay inside the bootstrap.
// Coercions take place in script before the guarded native entry point.
static const PCWSTR s_events[] =
{
	L"click", L"input", L"change", L"beforeinput", L"focus", L"blur", L"focusin", L"focusout",
	L"reset", L"submit", L"invalid", L"formdata", L"beforetoggle", L"toggle", L"command",
	L"cancel", L"close", L"keydown", L"keyup", L"DOMContentLoaded", L"load"
};

// Handler attributes retain their separate fixed list in EventName.
static bool ScriptEventType (BSTR name)
{
	UINT length = SysStringLen(name);
	if(!length || length > 128)
	{
		return false;
	}
	for(UINT i = 0; i < length; ++i)
	{
		if(!name[i])
		{
			return false;
		}
	}
	return true;
}

static PCWSTR EventName (BSTR name)
{
	for(UINT i = 0; i < ARRAYSIZE(s_events); ++i)
	{
		if(CSTR_EQUAL == CompareStringOrdinal(name, SysStringLen(name), s_events[i], -1, FALSE))
		{
			return s_events[i];
		}
	}
	return NULL;
}

bool CTritonScript::Install ()
{
	JsRef factory;
	JsRef args[4];
	JsRef resolver;
	HMODULE module;
	UINT units, written;
	if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		reinterpret_cast<PCWSTR>(&ReadTritonBootstrap), &module) ||
		!ReadTritonBootstrap(module, NULL, 65536, units))
	{
		return Latch(TritonScriptEngine);
	}
	if(!PermitNode(this, sizeof(WCHAR) * (units + 1)))
	{
		return false;
	}
	CStackBSTR bootstrap;
	bootstrap.Attach(SysAllocStringLen(NULL, units));
	if(!bootstrap)
	{
		return Latch(TritonScriptMemory);
	}
	if(!ReadTritonBootstrap(module, bootstrap, units, written) || written != units)
	{
		return Latch(TritonScriptEngine);
	}
	if(!Authorized())
	{
		return false;
	}
	if(!Engine(JsGetGlobalObject(&m.global)) || !Engine(JsGetUndefinedValue(&m.undefined)) ||
		!Engine(JsSetPromiseContinuationCallback(Enqueue, this)) ||
		!Engine(JsRunScript(bootstrap, 0, L"triton:bindings", &factory)) ||
		!Engine(JsCreateFunction(Bridge, this, &args[1])))
	{
		return false;
	}
	args[0] = m.global;
	bootstrap.Clear();

	// The HTTP identity is constant for the lifetime of this realm.
	CStackBSTR userAgent;
	HRESULT hr = TritonGetUserAgent(&userAgent);
	if(FAILED(hr))
	{
		return Latch(E_OUTOFMEMORY == hr ? TritonScriptMemory : TritonScriptEngine);
	}
	args[2] = String(userAgent);
	userAgent.Clear();

	// Use the document's snapshot for both the frozen array and every XHR.
	// The first lookup can reenter the STA during Windows Runtime activation.
	if(!PermitNode(this, limits.strings * sizeof(WCHAR)))
	{
		return false;
	}
	TStackRef<CTritonResources> resources(document->GetTextContent()->Resources());
	m.checking = true;
	hr = resources ? resources->GetLanguages(&languages) : CTritonLanguages::Capture(&languages);
	m.checking = false;
	if(!Native(hr) || !languages)
	{
		return Latch(TritonScriptEngine);
	}
	if(languages->Length() >= limits.strings || !PermitNode(this, languages->Bytes()))
	{
		return Latch(TritonScriptQuota);
	}
	m.writeLimit -= languages->Bytes();
	nodeOwner->metrics.allowance = m.writeLimit;
	if(!Engine(JsPointerToString(languages->Tags(), languages->Length(), &args[3])))
	{
		return false;
	}
	if(!Authorized() || !Engine(JsCallFunction(factory, args, ARRAYSIZE(args), &resolver)) || !Hold(resolver))
	{
		return false;
	}
	m.resolver = resolver;
	return Handlers();
}

bool CTritonScript::Native (HRESULT result)
{
	if(E_OUTOFMEMORY == result)
	{
		return Latch(TritonScriptMemory);
	}
	if(HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA) == result || HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) == result)
	{
		return Latch(TritonScriptQuota);
	}
	return SUCCEEDED(result) && Authorized();
}

// A wrapper owns at most one script-written string. Resolve its current
// length by identity after normalization, reset or nested native events.
UINT CTritonScript::LiveCharge (const Wrapper& slot)
{
	if(slot.pin && slot.pin->Arena()->Detached())
	{
		CTritonTextContent* fields = slot.pin->Projection();
		sysint item = fields ? fields->FindDomElement(slot.pin->Node()) : -1;
		if(item >= 0 && fields->GetElement(item).iField >= 0)
		{
			return 16 + SysStringByteLen(fields->Forms()->Control(fields->GetElement(item).iField).value);
		}
		return slot.retained;
	}
	CTritonTextContent* content = document->GetTextContent();
	sysint index = slot.pin ? content->FindDomElement(slot.pin->Node()) : document->FindDomIdentity(slot.identity);
	BSTR value = NULL;
	if(index >= 0)
	{
		const TritonStyledElement& entry = content->GetElement(index);
		if(entry.iField >= 0)
		{
			value = content->Forms()->Control(entry.iField).value;
		}
		else if(IsTritonDialog(entry.node))
		{
			for(sysint i = 0; i < document->m_dialogStates.Length(); ++i)
			{
				if(document->m_dialogStates[i].identity == slot.identity)
				{
					value = document->m_dialogStates[i].result;
					break;
				}
			}
		}
	}
	return value ? 16 + SysStringByteLen(value) : 0;
}

bool CTritonScript::BeginWrite (Wrapper& slot, UINT units, UINT& outer)
{
	const UINT bytes = 16 + sizeof(WCHAR) * units;
	if(bytes > m.writeLimit - m.turnWrites)
	{
		return Latch(TritonScriptQuota);
	}
	// A native reset can shrink other fields without entering the bridge.
	// Reconcile on pressure. Never release a still-pending outer write.
	const SIZE_T nodes = nodeOwner->ScriptBytes() + m.nodeBytes;
	if(nodes + bytes > m.writeLimit - m.reservedWrites + slot.Reserved())
	{
		for(UINT i = 0; i < m.wrappersUsed && Authorized(); ++i)
		{
			if(!m.wrappers[i].current)
			{
				continue;
			}
			Wrapper& old = *m.wrappers[i].current;
			if(old.retained)
			{
				const UINT live = LiveCharge(old);
				m.reservedWrites -= old.Reserved();
				old.retained = min(old.retained, live);
				m.reservedWrites += old.Reserved();
			}
		}
	}
	if(!Authorized())
	{
		return false;
	}
	if(nodes + bytes > m.writeLimit - m.reservedWrites + slot.Reserved())
	{
		return Latch(TritonScriptQuota);
	}
	m.turnWrites += bytes;
	outer = slot.pending;
	m.reservedWrites -= slot.Reserved();
	slot.pending = max(bytes, outer);
	m.reservedWrites += slot.Reserved();
	return true;
}

VOID CTritonScript::EndWrite (Wrapper& slot, UINT outer, HRESULT result)
{
	const UINT reserved = slot.Reserved();
	m.reservedWrites -= reserved;
	if(S_OK == result && Authorized())
	{
		const UINT live = LiveCharge(slot);
		slot.retained = min(live, reserved);
	}
	slot.pending = outer;
	m.reservedWrites += slot.Reserved();
}

JsRef CTritonScript::Number (int value)
{
	JsRef result = m.undefined;
	Engine(JsIntToNumber(value, &result));
	return result;
}

JsRef CTritonScript::String (BSTR value)
{
	JsRef result = m.undefined;
	UINT units = SysStringLen(value);
	if(units > limits.strings)
	{
		Latch(TritonScriptQuota);
	}
	else if(Authorized())
	{
		Engine(JsPointerToString(value ? value : L"", units, &result));
	}
	return result;
}

#include "TritonScriptNodes.inl"
#include "TritonScriptNetwork.inl"

VOID CTritonScript::Unlisten (UINT index)
{
	CScriptListener* listener = m.listeners[index];
	m.listeners[index] = m.listeners[--m.listenersUsed];
	listener->script = NULL;
	document->DomEvents().Remove(listener->identity, listener->type, listener, listener->capture);
	if(IsNetworkListener(listener->identity, listener->type))
	{
		--m.networkListeners;
		if(!m.networkListeners)
		{
			m.networkDue = 0;
			m.networkChanges = 0;
			StopNetwork();
		}
	}
	Drop(listener->callback);
	listener->Release();
}

bool CTritonScript::Listen (ULONG identity, PCWSTR type, int flags, JsRef function, JsRef callback)
{
	const bool capture = 0 != (flags & 1);
	const bool remove = 0 != (flags & 4);
	for(UINT i = 0; i < m.listenersUsed; ++i)
	{
		CScriptListener* item = m.listeners[i];
		if(item->identity == identity && item->function == function && !lstrcmpW(item->type, type) && item->capture == capture)
		{
			if(remove)
			{
				Unlisten(i);
			}
			return true;
		}
	}
	if(remove)
	{
		return true;
	}
	if(m.listenersUsed + m.detachedListeners >= limits.listeners)
	{
		return Latch(TritonScriptQuota);
	}
	TStackRef<CScriptListener> listener;
	listener.Attach(__new CScriptListener);
	if(!listener)
	{
		return Latch(TritonScriptMemory);
	}
	listener->identity = identity;
	listener->type.Attach(SysAllocString(type));
	if(!listener->type)
	{
		return Latch(TritonScriptMemory);
	}
	listener->capture = capture;
	listener->function = function;
	listener->callback = callback;
	listener->script = this;
	if(!Hold(callback))
	{
		return false;
	}
	if(!Authorized() || !Native(document->DomEvents().Add(identity, type, listener, capture, false, 0 != (flags & 2))))
	{
		document->DomEvents().Remove(identity, type, listener, capture);
		Drop(callback);
		return Latch(TritonScriptEngine);
	}
	m.listeners[m.listenersUsed++] = listener.Detach();
	if(IsNetworkListener(identity, type))
	{
		++m.networkListeners;
		if(1 == m.networkListeners)
		{
			ReadNetwork(true);
		}
	}
	return Authorized();
}

JsRef CTritonScript::Event (int op, UINT token)
{
	CTritonDomEvent* event = m.event;
	if(!event || !token || token != m.activeSerial || !Authorized())
	{
		return m.undefined;
	}
	switch(op)
	{
	case BindPreventDefault:
		event->PreventDefault();
		return Number(event->DefaultPrevented());
	case BindEventFlags:
		return Number(event->phase | (event->bubbles ? 4 : 0) | (event->cancelable ? 8 : 0) |
			(event->trusted ? 16 : 0) | (event->DefaultPrevented() ? 32 : 0) |
			(event->oldOpen ? 64 : 0) | (event->newOpen ? 128 : 0));
	case BindEventTarget:
		if(event->target.object && event->target.identity && event->target.identity != TritonWindowEventTarget &&
			document->FindDomIdentity(event->target.identity) < 0)
		{
			// A listener may have detached the original event target. The
			// native dispatch snapshot still pins its particular COM adapter.
			TStackRef<ITritonDomBinding> retained;
			if(S_OK == event->target.object->QueryInterface(IID_PPV_ARGS(&retained)))
			{
				CTritonDomBinding* binding = retained->GetBinding();
				return WrapNode(binding->Arena(), binding->Node());
			}
		}
		return Wrap(event->target.identity);
	case BindStop:
		event->StopPropagation();
		break;
	case BindStopImmediate:
		event->StopImmediatePropagation();
		break;
	case BindSubmitter:
		return event->submitter ? Wrap(event->submitter) : m.undefined;
	case BindRelated:
		return event->related ? Wrap(event->related) : m.undefined;
	}
	return m.undefined;
}

#include "TritonScriptQuery.inl"
#include "TritonScriptStyle.inl"
#include "TritonScriptHtml.inl"

static bool DialogSubmission (const CTritonForms& forms, sysint form, const TritonFormControl* button)
{
	PCWSTR method = button && button->overrides.method ? button->overrides.method : forms.Form(form).options.method;
	return method && !lstrcmpiW(method, L"dialog");
}

JsRef CTritonScript::Field (Wrapper& slot, int op, CTritonTextContent* content, sysint index, JsRef* args)
{
	TStackRef<CTritonForms> forms(content->Forms());
	TritonFormControl& field = forms->Control(index);
	if(TritonFormControl::File == field.kind || TritonFormControl::Password == field.kind)
	{
		return m.undefined;
	}
	int value;
	if(BindValue == op)
	{
		if(TritonFormControl::Select == field.kind)
		{
			for(sysint i = 0; i < field.choices.Length(); ++i)
			{
				if(field.choices[i]->fSelected)
				{
					return String(field.choices[i]->value);
				}
			}
			return String(NULL);
		}
		return String(field.value);
	}
	if(BindPutValue == op && (field.IsText() || TritonFormControl::Select == field.kind || TritonFormControl::Date == field.kind))
	{
		CStackBSTR text;
		UINT outer = 0;
		const bool stores = TritonFormControl::Select != field.kind;
		if(CopyString(args[3], text) && Authorized() && (!stores || BeginWrite(slot, text.Length(), outer)))
		{
			HRESULT hr = forms->SetValue(index, text);
			if(stores)
			{
				EndWrite(slot, outer, hr);
			}
			if(Native(hr) && site && !slot.pin->Arena()->Detached())
			{
				site->ValueCommitted(status.load);
			}
		}
	}
	else if(BindDefaultValue == op)
	{
		return String(field.defaultValue);
	}
	else if(BindName == op)
	{
		return String(field.name);
	}
	else if(BindType == op)
	{
		return String(field.type);
	}
	else if(BindDisabled == op)
	{
		return Number(field.fDisabled);
	}
	else if(BindForm == op && field.form >= 0)
	{
		return Wrap(document->GetTextContent()->GetElement(forms->Form(field.form).element).editId);
	}
	else if(op >= BindChecked && op <= BindPutIndeterminate && (TritonFormControl::Checkbox == field.kind || TritonFormControl::Radio == field.kind))
	{
		switch(op)
		{
		case BindChecked:
			return Number(field.fChecked);
		case BindDefaultChecked:
			return Number(field.fDefaultChecked);
		case BindIndeterminate:
			return Number(field.fIndeterminate);
		default:
			if(Engine(JsNumberToInt(args[3], &value)) && Authorized())
			{
				if(BindPutChecked == op)
				{
					forms->SetChecked(index, 0 != value);
				}
				else
				{
					field.fIndeterminate = 0 != value;
					forms->Changed(index);
				}
			}
			break;
		}
	}
	else if(op >= BindSelectionStart && op <= BindSetRange && field.IsText())
	{
		if(BindSelectionStart == op || BindSelectionEnd == op)
		{
			return Number(BindSelectionStart == op ? field.selectionStart : field.selectionEnd);
		}
		if(BindDirection == op)
		{
			JsRef direction = m.undefined;
			if(field.selectionBackward)
			{
				Engine(JsPointerToString(SLP(L"backward"), &direction));
			}
			else
			{
				Engine(JsPointerToString(SLP(L"forward"), &direction));
			}
			return direction;
		}
		int end;
		int backwards;
		if(Engine(JsNumberToInt(args[3], &value)) && Authorized())
		{
			if(BindSetRange == op && Engine(JsNumberToInt(args[4], &end)) && Engine(JsNumberToInt(args[5], &backwards)) && Authorized())
			{
				Native(forms->SetSelection(index, value, end, 0 != backwards));
			}
			else if(BindPutSelectionStart == op)
			{
				Native(forms->SetSelection(index, value, max(static_cast<DWORD>(value), field.selectionEnd), field.selectionBackward));
			}
			else if(BindPutSelectionEnd == op)
			{
				Native(forms->SetSelection(index, field.selectionStart, value, field.selectionBackward));
			}
		}
	}
	else if(TritonFormControl::Select == field.kind)
	{
		if(BindSelectedIndex == op)
		{
			for(sysint i = 0; i < field.choices.Length(); ++i)
			{
				if(field.choices[i]->fSelected)
				{
					return Number(i);
				}
			}
			return Number(-1);
		}
		if(BindPutSelectedIndex == op && Engine(JsNumberToInt(args[3], &value)) && Authorized())
		{
			Native(forms->SetSelectedIndex(index, value));
		}
	}
	return m.undefined;
}

JsRef CTritonScript::Element (Wrapper& slot, int op, sysint index, JsRef* args, UINT count)
{
	TStackRef<CTritonTextContent> content(document->GetTextContent());
	const TritonStyledElement& entry = content->GetElement(index);
	const ULONG identity = entry.editId;
	const bool dialog = IsTritonDialog(entry.node);
	const bool details = IsTritonDetails(entry.node);
	int flag;
	if(BindKind == op)
	{
		int kind = dialog ? 3 : details ? 1 : entry.iForm >= 0 ? 4 : 0;
		// Options reference their owning select's field. They install their
		// own value and selection accessors, never the select's descriptors.
		if(entry.iField >= 0 && entry.iOption < 0)
		{
			const TritonFormControl& field = content->Forms()->Control(entry.iField);
			if(field.kind != TritonFormControl::File && field.kind != TritonFormControl::Password)
			{
				kind |= 8;
				if(field.kind == TritonFormControl::Checkbox || field.kind == TritonFormControl::Radio)
				{
					kind |= 16;
				}
				if(field.IsText())
				{
					kind |= 32;
				}
				if(field.kind == TritonFormControl::Select)
				{
					kind |= 64;
				}
			}
		}
		return Number(kind);
	}
	if(BindTagName == op)
	{
		if(entry.bstrTag)
		{
			return String(entry.bstrTag);
		}
		WCHAR name[64];
		int length = MultiByteToWideChar(CP_UTF8, 0, gumbo_normalized_tagname(static_cast<GumboTag>(entry.tag)),
			-1, name, ARRAYSIZE(name));
		JsRef result = m.undefined;
		if(length)
		{
			CharUpperBuffW(name, length - 1);
			Engine(JsPointerToString(name, length - 1, &result));
		}
		return result;
	}
	if(BindParent == op)
	{
		return entry.iParent >= 0 ? Wrap(content->GetElement(entry.iParent).editId) : m.undefined;
	}
	if(BindFocus == op && entry.iFrame < 0 && document->CanFocusDomElement(index, false))
	{
		Native(document->FocusDomElement(index, TritonEventSynthetic));
	}
	else if(BindBlur == op && document->FocusedDomElement() == index)
	{
		Native(document->FocusDomElement(-1, TritonEventSynthetic));
	}
	else if(BindClick == op)
	{
		if(document->IsDisclosureLabel(index))
		{
			Native(document->ActivateDisclosure(index, TritonEventSynthetic));
		}
		else if(entry.iField >= 0)
		{
			const TritonFormControl& field = content->Forms()->Control(entry.iField);
			if(field.kind == TritonFormControl::Checkbox || field.kind == TritonFormControl::Radio ||
				field.kind == TritonFormControl::Button || field.kind == TritonFormControl::Reset ||
				(field.kind == TritonFormControl::Submit && field.form >= 0 &&
				DialogSubmission(*content->Forms(), field.form, &field)))
			{
				Native(document->ActivateWindowlessForm(index, TritonEventSynthetic));
			}
		}
		else
		{
			CTritonDomEvent event(L"click", TritonEventSynthetic, true, true);
			Native(document->DispatchDomEvent(index, event));
		}
	}
	else if(BindOpen == op)
	{
		return Number(dialog ? entry.dialogMode != 0 : entry.disclosureOpen);
	}
	else if(BindPutOpen == op && Engine(JsNumberToInt(args[3], &flag)) && Authorized())
	{
		if(details)
		{
			Native(document->SetDisclosureView(index, flag != 0));
		}
		else if(dialog)
		{
			Native(document->OperateDialog(identity, flag ? CTritonDocument::ReflectDialogOpen :
				CTritonDocument::ReflectDialogClosed, NULL, 0, TritonEventSynthetic));
		}
	}
	else if(dialog && op >= BindReturnValue && op <= BindRequestClose)
	{
		CStackBSTR text;
		UINT outer = 0;
		if(BindReturnValue == op || BindPutReturnValue == op)
		{
			sysint i = 0;
			while(i < document->m_dialogStates.Length() && document->m_dialogStates[i].identity != identity)
			{
				++i;
			}
			if(BindReturnValue == op)
			{
				return String(i < document->m_dialogStates.Length() ? document->m_dialogStates[i].result : NULL);
			}
			if(CopyString(args[3], text) && BeginWrite(slot, text.Length(), outer))
			{
				if(i == document->m_dialogStates.Length())
				{
					CTritonDocument::DialogState state = {identity, 0, NULL, 0, 0};
					if(!Native(document->m_dialogStates.Append(state)))
					{
						EndWrite(slot, outer, E_ABORT);
						return m.undefined;
					}
				}
				SysFreeString(document->m_dialogStates[i].result);
				document->m_dialogStates[i].result = text.Detach();
				EndWrite(slot, outer, S_OK);
			}
		}
		else if(BindClosedBy == op)
		{
			const GumboAttribute* attr = gumbo_get_attribute(&entry.node->v.element.attributes, "closedby");
			PCSTR policy = attr ? attr->value : "";
			JsRef result = m.undefined;
			if(!lstrcmpiA(policy, "any"))
			{
				Engine(JsPointerToString(SLP(L"any"), &result));
			}
			else if(!lstrcmpiA(policy, "closerequest") || (lstrcmpiA(policy, "none") && entry.dialogMode >= TritonDialogFirstModal))
			{
				Engine(JsPointerToString(SLP(L"closerequest"), &result));
			}
			else
			{
				Engine(JsPointerToString(SLP(L"none"), &result));
			}
			return result;
		}
		else if(BindShow == op && Engine(JsNumberToInt(args[3], &flag)) && Authorized())
		{
			HRESULT hr = document->OperateDialog(identity, flag ? CTritonDocument::ShowModalDialog :
				CTritonDocument::ShowDialog, NULL, 0, TritonEventSynthetic);
			if(E_UNEXPECTED == hr && Authorized())
			{
				return Number(-1);
			}
			Native(hr);
		}
		else if(op >= BindClose && Authorized() &&
			(3 == count || (CopyString(args[3], text) && BeginWrite(slot, text.Length(), outer))))
		{
			HRESULT hr = document->OperateDialog(identity, BindClose == op ? CTritonDocument::CloseDialog :
				CTritonDocument::RequestDialogClose, text, 0, TritonEventSynthetic);
			if(text)
			{
				EndWrite(slot, outer, hr);
			}
			Native(hr);
		}
	}
	else if(entry.iForm >= 0 && op >= BindReset && op <= BindSubmit)
	{
		TStackRef<CTritonForms> forms(content->Forms());
		if(BindReset == op)
		{
			Native(forms->Reset(entry.iForm, TritonEventSynthetic));
		}
		else if(DialogSubmission(*forms, entry.iForm, NULL))
		{
			Native(forms->Submit(entry.iForm, -1, BindRequestSubmit == op, TritonEventSynthetic));
		}
	}
	else if(entry.iField >= 0)
	{
		return Field(slot, op, content, entry.iField, args);
	}
	return m.undefined;
}

#include "TritonScriptData.inl"

static UINT ScriptHardwareConcurrency ()
{
	HANDLE process = GetCurrentProcess();
	HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
	BOOL (WINAPI* getGroups)(HANDLE, USHORT*, USHORT*);
	DWORD (WINAPI* getActiveCount)(USHORT);
	USHORT groups[64];
	USHORT groupCount = ARRAYSIZE(groups);
	DWORD_PTR allowed;
	DWORD_PTR active;
	UINT count = 0;

	// A single affinity mask cannot describe a process spanning processor groups.
	if(SUCCEEDED(TGetFunction(kernel, "GetProcessGroupAffinity", &getGroups)) &&
		getGroups(process, &groupCount, groups) && groupCount > 1 &&
		SUCCEEDED(TGetFunction(kernel, "GetActiveProcessorCount", &getActiveCount)))
	{
		for(USHORT i = 0; i < groupCount; ++i)
		{
			DWORD processors = getActiveCount(groups[i]);
			if(!processors)
			{
				count = 0;
				break;
			}
			count += processors;
		}
	}
	if(!count && GetProcessAffinityMask(process, &allowed, &active))
	{
		for(DWORD_PTR mask = allowed & active; mask; mask &= mask - 1)
		{
			++count;
		}
	}
	if(!count)
	{
		SYSTEM_INFO info;
		GetSystemInfo(&info);
		count = info.dwNumberOfProcessors;
	}
	return count ? count : 1;
}

JsRef CTritonScript::Access (JsRef* args, UINT count)
{
	int op;
	int key;
	if(count < 3 || !Engine(JsNumberToInt(args[1], &op)))
	{
		return m.undefined;
	}
	// During a fragment move only structural reads can use the provisional
	// links. EditTritonNode checks whether an insertion consumes the move.
	bool flush = (op < BindMaterialize && op != BindKind) || op == BindClone;
	if(m.batch.fragment)
	{
		flush = !((op >= BindValidate && op <= BindPreviousSibling) ||
			(op >= BindLookup && op <= BindContains) || op == BindPosition || op == BindText || op == BindInsert);
	}
	if(flush && !FlushLive())
	{
		return m.undefined;
	}
	if((BindTimer == op || BindFrame == op) && 4 == count)
	{
		double delay;
		if(Engine(JsNumberToDouble(args[3], &delay)) && delay >= 0 && delay <= ScriptPolicy::MaxDelay)
		{
			for(UINT i = 0; i < limits.timers; ++i)
			{
				if(!m.timers[i].function)
				{
					if(m.serial == INT_MAX)
					{
						Latch(TritonScriptQuota);
						return m.undefined;
					}
					if(Hold(args[2]))
					{
						m.timers[i].ticket = ++m.serial;
						m.timers[i].function = args[2];
						LONGLONG now = ClockTicks();
						m.timers[i].frame = BindFrame == op;
						if(m.timers[i].frame)
						{
							// A shared 60 Hz timeline on the owning STA, using the timer quota.
							LONGLONG period = max(1, m.frequency / 60);
							m.timers[i].due = now + period - (now - m.origin) % period;
						}
						else
							m.timers[i].due = now + static_cast<UINT>(delay) * m.frequency / 1000;
						return Number(m.timers[i].ticket);
					}
					return m.undefined;
				}
			}
			Latch(TritonScriptQuota);
		}
		return m.undefined;
	}
	if(BindFindId == op || BindActiveElement == op)
	{
		TStackRef<CTritonTextContent> content(document->GetTextContent());
		CStackBSTR id;
		sysint index = -1;
		if(BindActiveElement == op)
		{
			index = document->FocusedDomElement();
		}
		else if(CopyString(args[2], id) && id.Length())
		{
			index = content->FindId(id);
		}
		return index >= 0 ? Wrap(content->GetElement(index).editId) : m.undefined;
	}
	if(!Engine(JsNumberToInt(args[2], &key)))
	{
		return m.undefined;
	}
	if(BindClearTimer == op || BindCancelFrame == op)
	{
		for(UINT i = 0; i < limits.timers; ++i)
		{
			if(m.timers[i].function && m.timers[i].ticket == key && m.timers[i].frame == (BindCancelFrame == op))
			{
				Drop(m.timers[i].function);
				m.timers[i].function = NULL;
				break;
			}
		}
		return m.undefined;
	}
	if(BindCookie == op || BindPutCookie == op || BindCookieEnabled == op)
	{
		CStackBSTR text;
		bool write = BindPutCookie == op;
		if(!m.checking && (!write || (4 == count && CopyString(args[3], text))) && Authorized())
		{
			HRESULT hr;
			m.checking = true;
			if(BindCookieEnabled == op)
			{
				hr = document->AccessCookies(CTritonDocument::CheckCookiePolicy, NULL, NULL);
			}
			else
			{
				hr = write ? document->put_cookie(text) : document->get_cookie(&text);
			}
			m.checking = false;
			if(Native(hr) && !write)
			{
				return BindCookieEnabled == op ? Number(S_OK == hr) : String(text);
			}
		}
		return m.undefined;
	}
	if(BindDeviceMemory == op)
	{
		// The VS2008 SDK lacks this API. Use installed RAM, including hardware reservations.
		BOOL (WINAPI* getInstalledMemory)(ULONGLONG*);
		ULONGLONG installedKiB;
		JsRef result = m.undefined;
		if(SUCCEEDED(TGetFunction(GetModuleHandleW(L"kernel32.dll"), "GetPhysicallyInstalledSystemMemory", &getInstalledMemory)) &&
			getInstalledMemory(&installedKiB) && installedKiB)
		{
			Engine(JsDoubleToNumber(static_cast<double>(installedKiB) / (1024.0 * 1024.0), &result));
		}
		return result;
	}
	if(BindHardwareConcurrency == op)
	{
		return Number(ScriptHardwareConcurrency());
	}
	if(BindOnLine == op)
	{
		bool connected = ReadNetwork(false);
		return Authorized() ? Number(connected) : m.undefined;
	}
	if(op >= BindDataSite && op <= BindDataException)
	{
		return DataAccess(op, key, args, count);
	}
	if(BindPreventDefault == op || (op >= BindEventFlags && op <= BindRelated))
	{
		return Event(op, key);
	}
	if(op == BindLocation)
	{
		CStackBSTR url;
		return Native(document->get_URL(&url)) ? String(url) : m.undefined;
	}
	if(op == BindReadyState)
	{
		return Number(m.readiness);
	}
	if(op == BindDispatch)
	{
		return SendEvent(key, args, count);
	}
	if(op == BindDispatched)
	{
		return m.event && m.event == m.synthetic && m.activeSerial == static_cast<UINT>(key) ? m.dispatched : m.undefined;
	}
	if(op >= BindMaterialize)
	{
		return NodeAccess(op, key, args, count);
	}
	Wrapper* slot = key > 0 ? Slot(key) : NULL;
	if(key < -1 || (key > 0 && !slot))
	{
		return m.undefined;
	}
	if(slot && slot->pin && (slot->pin->Arena()->Detached() || (BindKind == op && m.batch.arena)))
	{
		if(BindKind == op && slot->key.kind == 1)
		{
			const GumboElement& element = slot->pin->Node()->v.element;
			if(IsTritonDialog(slot->pin->Node()) || IsTritonDetails(slot->pin->Node()) || element.tag == GUMBO_TAG_FORM)
			{
				return Number(element.tag == GUMBO_TAG_FORM ? 4 : IsTritonDialog(slot->pin->Node()) ? 3 : 1);
			}
			if(element.tag == GUMBO_TAG_INPUT)
			{
				const GumboAttribute* type = gumbo_get_attribute(&element.attributes, "type");
				if(type && (!lstrcmpiA(type->value, "checkbox") || !lstrcmpiA(type->value, "radio")))
				{
					return Number(8 | 16);
				}
				return Number(!type || (lstrcmpiA(type->value, "file") && lstrcmpiA(type->value, "password")) ? (8 | 32) : 0);
			}
			return Number(element.tag == GUMBO_TAG_TEXTAREA ? (8 | 32) : element.tag == GUMBO_TAG_BUTTON ? 8 :
				element.tag == GUMBO_TAG_SELECT ? (8 | 64) : 0);
		}
		bool fieldWrite = op == BindPutValue || op == BindPutChecked || op == BindPutIndeterminate ||
			op == BindPutSelectedIndex;
		bool select = slot->key.kind == 1 && slot->pin->Node()->v.element.tag == GUMBO_TAG_SELECT &&
			(op == BindValue || op == BindSelectedIndex);
		if((fieldWrite || select) && !slot->pin->Projection())
		{
			TritonNodeGuard guard = {this, PermitNode};
			nodeOwner->guard = &guard;
			HRESULT hr = slot->pin->EnsureControls();
			nodeOwner->guard = NULL;
			if(!Native(hr))
			{
				return m.undefined;
			}
		}
		// A previously live control can still own a detached projection.
		// Share the normal read path without invoking a site or following
		// a detached form index into the connected document.
		if(slot->pin->Projection() && (fieldWrite || op == BindValue || op == BindDefaultValue ||
			op == BindName || op == BindType || op == BindDisabled || op == BindChecked ||
			op == BindDefaultChecked || op == BindIndeterminate || op == BindSelectedIndex ||
			op == BindSelectionStart || op == BindSelectionEnd || op == BindDirection))
		{
			CTritonTextContent* fields = slot->pin->Projection();
			sysint item = fields->FindDomElement(slot->pin->Node());
			if(item >= 0 && fields->GetElement(item).iField >= 0)
			{
				return Field(*slot, op, fields, fields->GetElement(item).iField, args);
			}
		}
		if(BindListen != op)
		{
			return m.undefined;
		}
	}
	else if(slot && slot->pin && slot->key.kind == 1)
	{
		if(!FlushLive())
		{
			return m.undefined;
		}
		CTritonTextContent* content = document->GetTextContent();
		sysint position = content->FindDomElement(slot->pin->Node());
		if(position < 0)
		{
			return m.undefined;
		}
		slot->identity = content->GetElement(position).editId;
	}
	ULONG identity = slot ? slot->identity : key < 0 ? TritonWindowEventTarget : 0;
	sysint index = key > 0 ? document->FindDomIdentity(identity) : -1;
	if(key > 0 && index < 0 && BindListen != op)
	{
		return m.undefined;
	}
	if(BindListen == op && 7 == count)
	{
		CStackBSTR name;
		int flags;
		if(CopyString(args[3], name) && Engine(JsNumberToInt(args[4], &flags)) && Authorized())
		{
			PCWSTR type = ScriptEventType(name) ? static_cast<BSTR>(name) : NULL;
			if(type && (index >= 0 || key <= 0 || (flags & 4)))
			{
				if(Listen(identity, type, flags, args[5], args[6]))
				{
					return Number(1);
				}
			}
		}
	}
	else if(index >= 0 && Authorized())
	{
		return Element(*slot, op, index, args, count);
	}
	return m.undefined;
}
