JsRef CTritonScript::Markup (CTritonDomBinding* pin, JsRef* args, UINT count)
{
	int action;
	CStackBSTR text;
	if(count != 5 || !Engine(JsNumberToInt(args[3], &action)) || !CopyString(args[4], text) ||
		(!pin && action != 4) || !Authorized())
	{
		return m.undefined;
	}
	if(action < 2 && !FlushLive())
	{
		return m.undefined;
	}
	TStackRef<IHTMLDOMNode> created;
	TStackRef<ITritonDomBinding> access;
	CStackBSTR result;
	TritonNodeGuard guard = {this, PermitNode};
	LONGLONG start = ClockTicks();
	nodeOwner->guard = &guard;
	HRESULT hr;
	if(action == 4)
	{
		hr = ParseTritonInert(document->GetTextContent()->DomArena(), NULL, text, &created);
	}
	else if(action < 2)
	{
		hr = ReadTritonMarkup(pin, action == 1, &result, limits.strings);
	}
	else
	{
		hr = m.batch.Markup(pin, action == 3, text);
	}
	nodeOwner->guard = NULL;
	RecordWork(start);
	if(Native(hr))
	{
		if(action != 4)
		{
			return action < 2 ? String(result) : Number(1);
		}
		if(Native(created.QueryInterface(&access)))
		{
			CTritonDomBinding* binding = access->GetBinding();
			return WrapNode(binding->Arena(), binding->Node());
		}
	}
	return m.undefined;
}

JsRef CTritonScript::SendEvent (int key, JsRef* args, UINT count)
{
	CStackBSTR type;
	int flags;
	if(count != 6 || !CopyString(args[3], type) || !ScriptEventType(type) ||
		!Engine(JsNumberToInt(args[4], &flags)) || !FlushLive())
	{
		return m.undefined;
	}
	sysint index = -1;
	if(key > 0)
	{
		Wrapper* target = Slot(key);
		if(!target || !target->pin || target->pin->Arena()->Detached())
		{
			return m.undefined;
		}
		index = document->GetTextContent()->FindDomElement(target->pin->Node());
		if(index < 0)
		{
			return m.undefined;
		}
	}
	CTritonDomEvent event(type, TritonEventSynthetic, (flags & 1) != 0, (flags & 2) != 0);
	if(flags & 4)
	{
		event.PreventDefault();
	}
	// The argument remains on the active JSRT call stack. Only listeners
	// dispatched for this exact event can see the original Event object.
	CTritonDomEvent* previous = m.synthetic;
	JsRef object = m.dispatched;
	m.synthetic = &event;
	m.dispatched = args[5];
	HRESULT hr;
	if(key == -1)
	{
		hr = DispatchWindow(event);
	}
	else
	{
		hr = document->DispatchDomEvent(index, event);
	}
	m.synthetic = previous;
	m.dispatched = object;
	return Native(hr) ? Number(event.DefaultPrevented() ? 0 : 1) : m.undefined;
}
