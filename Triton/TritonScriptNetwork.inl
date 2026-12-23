static bool IsNetworkListener (ULONG identity, PCWSTR type)
{
	return TritonWindowEventTarget == identity && (!lstrcmpW(type, L"online") || !lstrcmpW(type, L"offline"));
}

HRESULT CTritonScript::WatchNetwork ()
{
	HRESULT hr;
	TStackRef<IConnectionPointContainer> container;
	CheckNoTrace(networkManager.QueryInterface(&container));
	CheckNoTrace(container->FindConnectionPoint(__uuidof(INetworkListManagerEvents), &networkPoint));
	CheckIfIgnore(!Authorized(), E_ABORT);
	networkSink.Attach(__new CTritonNetworkSink(window, CTritonControl::WM_TRITON_CONNECTIVITY));
	CheckAlloc(networkSink);
	CheckNoTrace(networkPoint->Advise(networkSink.StaticCast<INetworkListManagerEvents>(), &m.networkCookie));

Cleanup:
	if(FAILED(hr))
	{
		StopNetwork();
	}
	return hr;
}

VOID CTritonScript::StopNetwork ()
{
	const bool checking = m.checking;
	m.checking = true;
	if(networkSink)
	{
		networkSink->Close();
		networkSink.Release();
	}
	if(m.networkCookie)
	{
		networkPoint->Unadvise(m.networkCookie);
		m.networkCookie = 0;
	}
	networkPoint.Release();
	m.checking = checking;
}

bool CTritonScript::ReadNetwork (bool baseline)
{
	HRESULT hr = S_OK;
	VARIANT_BOOL connected = VARIANT_FALSE;
	m.checking = true;
	if(!networkManager)
	{
		hr = CoCreateInstance(__uuidof(NetworkListManager), NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&networkManager));
	}
	if(S_OK == hr && Authorized())
	{
		// Subscribe before taking the baseline. A notification racing the
		// read will only cause another sample on the owner STA.
		if(m.networkListeners && !networkSink && !m.networkDue)
		{
			Native(WatchNetwork());
		}
		if(Authorized())
		{
			hr = networkManager->get_IsConnected(&connected);
		}
	}
	if(FAILED(hr))
	{
		StopNetwork();
		networkManager.Release();
	}
	m.checking = false;
	Native(hr);
	// As with the live getter, unknown means possibly online.
	const bool online = S_OK != hr || VARIANT_FALSE != connected;
	if(m.networkListeners && Authorized())
	{
		if(!networkSink && !m.networkDue)
		{
			// Recover from temporary manager or notification service failures.
			m.networkDue = ClockTicks() + m.frequency;
		}
		if(!baseline && online != m.onLine)
		{
			// Boolean edges alternate. Keep their order without allocating a
			// job per read or dispatching synchronously from the getter.
			if(m.networkChanges >= limits.jobs)
			{
				Latch(TritonScriptQuota);
			}
			else
			{
				++m.networkChanges;
			}
		}
		m.onLine = online;
	}
	return online;
}

VOID CTritonDocument::OnConnectivityChange ()
{
	CTritonScript* script = m_script;
	if(script && script->networkSink && script->networkSink->Consume())
	{
		// The normal script timer defers delivery across nested host loops
		// and rechecks the incumbent after a navigation or mode transition.
		script->m.networkDue = ClockTicks();
		if(!script->m.depth && !script->m.checking && !script->Schedule())
		{
			script->Retire();
		}
	}
}

bool CTritonScript::NetworkTurn ()
{
	if(m.networkDue && m.networkDue <= ClockTicks())
	{
		m.networkDue = 0;
		ReadNetwork(false);
	}
	if(!m.networkChanges || !Authorized())
	{
		return Live();
	}
	--m.networkChanges;
	const bool online = (m.networkChanges & 1) ? !m.onLine : m.onLine;
	CTritonDomEvent event(online ? L"online" : L"offline", TritonEventNative, false, false);
	// Share one genuine Event between all listeners in this dispatch. Only
	// this private bootstrap call can create a trusted connectivity event.
	JsRef args[] = {m.global, m.undefined, NULL};
	JsRef object;
	if(!Engine(JsPointerToString(event.type, online ? StaticLength(L"online") : StaticLength(L"offline"), &args[2])) ||
		!Evaluate(JsCallFunction(m.resolver, args, ARRAYSIZE(args), &object), 0) || !Hold(object))
	{
		return false;
	}
	m.synthetic = &event;
	m.dispatched = object;
	HRESULT hr = DispatchWindow(event);
	m.dispatched = NULL;
	m.synthetic = NULL;
	Drop(object);
	return Native(hr);
}
