// The URLMON and WinINet loaders only publish bounded data. All service
// calls, redirect decisions, decoding and JSRT entry stay on the owning STA.
static bool IsDataAddress (PCWSTR url, UINT units)
{
	if(!units || units >= TritonDataTransfer::Address)
	{
		return false;
	}
	for(UINT i = 0; i < units; ++i)
	{
		if(url[i] <= 32 || url[i] > 126 || url[i] == L'\\')
		{
			return false;
		}
	}
	PCWSTR colon = TStrStr(url, L"://");
	if(!colon || (!IsTritonHttpUrl(url) && !IsTritonCustomScheme(url, colon - url)))
	{
		return false;
	}
	PCWSTR host = colon + 3;
	PCWSTR path = TStrChr(host, L'/');
	if(!path || path == host)
	{
		return false;
	}
	bool port = false;
	UINT number = 0;
	for(PCWSTR p = host; p < path; ++p)
	{
		WCHAR c = *p;
		if(port)
		{
			if(c < L'0' || c > L'9' || number > 6553)
			{
				return false;
			}
			number = number * 10 + c - L'0';
		}
		else if(c == L':' && p > host && IsTritonHttpUrl(url))
		{
			port = true;
		}
		else if(!((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
			(c >= L'0' && c <= L'9') || c == L'.' || c == L'-'))
		{
			return false;
		}
	}
	if(port && (!number || number > 65535))
	{
		return false;
	}
	for(PCWSTR p = path; *p && *p != L'?'; ++p)
	{
		if(*p == L'%' || (*p == L'/' && (p[1] == L'.' || p[1] == L'/')))
		{
			return false;
		}
	}
	return !TStrChr(path, L'#');
}

bool CTritonScript::ResolveData (BSTR input, CStackBSTR& url)
{
	CStackBSTR base;
	WCHAR absolute[TritonDataTransfer::Address];
	DWORD length = ARRAYSIZE(absolute);
	UINT units = SysStringLen(input);
	if(units >= length || TStrCchChr(input, units, L'\0') || TStrChr(input, L'\\') ||
		!Native(document->GetBaseUrl(&base)) || !base ||
		FAILED(UrlCombineW(base, input, absolute, &length, URL_DONT_ESCAPE_EXTRA_INFO)))
	{
		return false;
	}
	PCWSTR fragment = TStrChr(absolute, L'#');
	if(fragment)
	{
		length = fragment - absolute;
		absolute[length] = 0;
	}
	if(!IsDataAddress(absolute, length))
	{
		return false;
	}
	url.Attach(SysAllocStringLen(absolute, length));
	return url || Latch(TritonScriptMemory);
}

static bool DataHeaders (BSTR headers)
{
	UINT units = SysStringLen(headers);
	if(units >= TritonDataTransfer::Headers || TStrCchChr(headers, units, L'\0'))
	{
		return false;
	}
	PCWSTR line = headers;
	while(*line)
	{
		PCWSTR end = TStrStr(line, L"\r\n");
		if(!end || !(TStrMatchLeftIChecked(line, SLP(L"Accept: ")) ||
			TStrMatchLeftIChecked(line, SLP(L"Content-Type: ")) ||
			TStrMatchLeftIChecked(line, SLP(L"If-Modified-Since: ")) ||
			TStrMatchLeftIChecked(line, SLP(L"If-None-Match: ")) ||
			TStrMatchLeftIChecked(line, SLP(L"X-Requested-With: ")) ||
			TStrMatchLeftIChecked(line, SLP(L"X-App-"))))
		{
			return false;
		}
		bool name = true;
		for(PCWSTR p = line; p < end; ++p)
		{
			WCHAR c = *p;
			if(c == L':')
			{
				name = false;
			}
			if(c < 32 || c > 126 || (name && !(c == L'-' || (c >= L'0' && c <= L'9') ||
				(c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z'))))
			{
				return false;
			}
		}
		if(name)
		{
			return false;
		}
		line = end + 2;
	}
	return true;
}

void CTritonScript::ConfigureData ()
{
	HRESULT hr = site ? site.QueryInterface(&dataSite) : E_NOINTERFACE;
	if(S_OK == hr && dataSite && Authorized())
	{
		TStackRef<ITritonRequestCapacity> capacity;
		UINT slots = ScriptPolicy::Requests;
		hr = site.QueryInterface(&capacity);
		if(E_NOINTERFACE != hr && Authorized())
		{
			slots = UINT_MAX;
			if(S_OK != hr || !capacity || S_OK != capacity->GetRequestCapacity(status.load, &slots))
			{
				Latch(TritonScriptUnavailable);
			}
		}
		capacity.Release();
		if(Authorized() && slots)
		{
			if(slots > ScriptPolicy::Requests || m.writeLimit <= slots * ScriptPolicy::RequestCharge)
			{
				Latch(TritonScriptQuota);
			}
			else
			{
				m.requestSlots = static_cast<BYTE>(slots);
				m.writeLimit -= slots * ScriptPolicy::RequestCharge;
				nodeOwner->metrics.allowance = m.writeLimit;
			}
		}
	}
	if(!m.requestSlots)
	{
		dataSite.Release();
	}
}

bool CTritonScript::AllowData (Request& request, bool completion)
{
	DWORD flags = request.local ? TritonDataLocal : 0;
	if(completion)
	{
		flags |= TritonDataCompletion;
	}
	if(request.hops)
	{
		flags |= TritonDataRedirect;
	}
	PCWSTR method = request.post ? L"POST" : L"GET";
	if(!Authorized() || S_OK != dataSite->AuthorizeRequest(status.load, method, request.url, request.headers, flags) ||
		!Authorized())
	{
		return false;
	}
	// Anonymous chains stay anonymous. A shared chain may never downgrade.
	bool initial = !completion && !request.hops;
	if(!initial && !request.cookies)
	{
		return true;
	}
	if(request.local || !document->CookieCurrent() || document->m_cookieLoad != status.load ||
		!IsTritonCookieUrl(request.url) || !IsTritonSameOrigin(document->m_cookieUrl, request.url))
	{
		return initial && Authorized();
	}
	TStackRef<ITritonCookieSite> site(document->m_cookieSite);
	CStackBSTR source;
	if(!Native(source.AppendBSTR(document->m_cookieUrl)))
	{
		return false;
	}
	DWORD kind = TritonCookieData | (completion ? TritonCookieCompletion : 0) | (request.hops ? TritonCookieRedirect : 0);
	HRESULT hr = site->AuthorizeCookieRequest(status.load, status.load, source, method, request.url, kind);
	if(!Authorized() || !document->CookieCurrent() || document->m_cookieLoad != status.load)
	{
		return false;
	}
	request.cookies = S_OK == hr;
	return request.cookies || (initial && S_FALSE == hr);
}

VOID CTritonScript::CancelData (UINT index)
{
	Request* request = m.requests[index];
	if(request)
	{
		m.requests[index] = NULL;
		Drop(request->callback);
		if(request->loader)
		{
			request->loader->Cancel();
		}
		__delete request;
	}
}

bool CTritonScript::DataTick ()
{
	for(UINT n = 0; n < m.requestSlots; ++n)
	{
		UINT index = (m.cursor + n) % m.requestSlots;
		Request* request = m.requests[index];
		if(request && (!request->loader || request->loader->IsReady() || ClockTicks() >= request->due))
		{
			m.cursor = (index + 1) % m.requestSlots;
			Turn(Data, request->callback, NULL, 0, NULL, request->ticket);
			return true;
		}
	}
	return false;
}

// Zero keeps the slot pending. Negative outcomes never expose partial data.
int CTritonScript::PollData (Request& request)
{
	if(ClockTicks() >= request.due)
	{
		return -2;
	}
	if(request.loader)
	{
		if(!AllowData(request, true))
		{
			return -1;
		}
		const TritonDataTransfer* reply = NULL;
		HRESULT hr = request.loader->TakeData(&reply, &request.text, &request.bytes);
		if(hr == E_OUTOFMEMORY)
		{
			Latch(TritonScriptMemory);
		}
		if(ClockTicks() >= request.due || hr == HRESULT_FROM_WIN32(ERROR_TIMEOUT) ||
			hr == HRESULT_FROM_WIN32(ERROR_INTERNET_TIMEOUT))
		{
			return -2;
		}
		if(FAILED(hr) || !reply)
		{
			return -1;
		}
		if(!reply->redirect[0])
		{
			request.reply = reply;
			return reply->status;
		}
		// No body or header forwarding across origins. POST is never replayed.
		CStackBSTR next(reply->redirect);
		if(!next || request.local || request.post || ++request.hops > ScriptPolicy::Redirects ||
			!IsDataAddress(next, next.Length()) || !IsTritonSameOrigin(request.url, next))
		{
			return -1;
		}
		request.url.Attach(next.Detach());
		request.loader.Release();
	}
	if(!AllowData(request, false))
	{
		return -1;
	}
	if(ClockTicks() >= request.due)
	{
		return -2;
	}
	request.loader.Attach(__new CTritonUrlLoad(languages, request.cookies));
	if(!request.loader)
	{
		Latch(TritonScriptMemory);
		return -1;
	}
	HRESULT hr = request.loader->StartData(dataPool, request.url, request.local, request.headers, request.post);
	if(E_OUTOFMEMORY == hr)
	{
		Latch(TritonScriptMemory);
	}
	return SUCCEEDED(hr) && Authorized() ? 0 : -1;
}

static HRESULT MakeUpload (BSTR body, bool multipart, CStackBSTR& headers, CMemoryStream** result)
{
	HRESULT hr;
	TStackRef<CMemoryStream> stream;
	stream.Attach(__new CMemoryStream);
	CheckAlloc(stream);
	UINT units = SysStringLen(body);
	if(multipart)
	{
		CTritonFormData data;
		CStackBSTR type;
		CheckIf(units > 4096, E_INVALIDARG);
		PCWSTR p = body;
		PCWSTR end = p + units;
		while(p < end)
		{
			PCWSTR name = TStrCchChr(p, end - p, L'\0');
			CheckIf(!name || data.Count() >= 32, E_INVALIDARG);
			PCWSTR value = TStrCchChr(name + 1, end - name - 1, L'\0');
			CheckIf(!value, E_INVALIDARG);
			Check(data.AppendText(p, name + 1));
			p = value + 1;
		}
		Check(CTritonForms::Encode(data, true, L"multipart/form-data", *stream, type));
		CheckIf(stream->DataRemaining() > TritonDataTransfer::Upload, E_INVALIDARG);
		Check(headers.Append(SLP(L"Content-Type: ")));
		Check(headers.Append(type, type.Length()));
		Check(headers.Append(SLP(L"\r\n")));
		CheckIf(headers.Length() >= TritonDataTransfer::Headers, E_INVALIDARG);
	}
	else if(units)
	{
		INT bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, body, units, NULL, 0, NULL, NULL);
		CheckIf(!bytes || bytes > TritonDataTransfer::Upload, E_INVALIDARG);
		PBYTE buffer;
		Check(stream->Reserve(bytes));
		Check(stream->WriteAdvance(&buffer, bytes));
		CheckIfGetLastError(!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, body, units,
			reinterpret_cast<PSTR>(buffer), bytes, NULL, NULL));
	}
	*result = stream.Detach();
	hr = S_OK;

Cleanup:
	return hr;
}

JsRef CTritonScript::DataAccess (int op, int key, JsRef* args, UINT count)
{
	if(!dataSite || !m.requestSlots || m.checking)
	{
		return m.undefined;
	}
	if(BindDataException == op)
	{
		++status.exceptions;
		status.exceptionSource = 0;
		return m.undefined;
	}
	if(BindDataSite == op)
	{
		return Number(1);
	}
	if(BindResolveData == op && 4 == count)
	{
		CStackBSTR input;
		CStackBSTR url;
		return CopyString(args[3], input) && ResolveData(input, url) ? String(url) : m.undefined;
	}
	if(BindSendData == op && 8 == count)
	{
		// Count queued tickets once. The pool counts started transfers, including
		// canceled ones still owned by workers after their tickets disappeared.
		UINT occupied = dataPool ? static_cast<UINT>(InterlockedCompareExchange(&dataPool->active, 0, 0)) : 0;
		UINT i = m.requestSlots;
		for(UINT n = 0; n < m.requestSlots; ++n)
		{
			if(!m.requests[n])
			{
				if(i == m.requestSlots)
				{
					i = n;
				}
			}
			else if(!m.requests[n]->loader)
			{
				++occupied;
			}
		}
		if(occupied >= m.requestSlots || i == m.requestSlots || m.serial == INT_MAX)
		{
			return m.undefined;
		}
		if(!dataPool)
		{
			dataPool.Attach(__new CTritonDataPool(m.requestSlots));
			if(!dataPool)
			{
				Latch(TritonScriptMemory);
				return m.undefined;
			}
		}
		int delay;
		CStackBSTR body;
		Request* request = __new Request();
		if(!request)
		{
			Latch(TritonScriptMemory);
			return m.undefined;
		}
		if(CopyString(args[3], request->url) && IsDataAddress(request->url, request->url.Length()) &&
			CopyString(args[4], request->headers) && DataHeaders(request->headers) &&
			(!key || (IsTritonHttpUrl(request->url) && CopyString(args[5], body) &&
				Native(MakeUpload(body, 2 == key, request->headers, &request->post)))) &&
			Engine(JsNumberToInt(args[6], &delay)) && delay >= 0 && delay <= ScriptPolicy::RequestDeadline &&
			Hold(args[7]))
		{
			request->callback = args[7];
			request->local = !IsTritonHttpUrl(request->url);
			request->ticket = ++m.serial;
			request->sent = ClockTicks();
			request->due = request->sent + m.frequency * (delay > 0 ? delay : ScriptPolicy::RequestDeadline) / 1000;
			m.requests[i] = request;
			return Number(request->ticket);
		}
		__delete request;
		return m.undefined;
	}
	for(UINT i = 0; i < m.requestSlots; ++i)
	{
		Request* request = m.requests[i];
		if(!request || request->ticket != key)
		{
			continue;
		}
		if(BindPollData == op)
		{
			m.checking = true;
			int state = PollData(*request);
			m.checking = false;
			return Number(state);
		}
		if(BindAbortData == op)
		{
			m.checking = true;
			CancelData(i);
			m.checking = false;
		}
		else if(BindTimeData == op && 4 == count)
		{
			int delay;
			if(Engine(JsNumberToInt(args[3], &delay)) && delay >= 0 && delay <= ScriptPolicy::RequestDeadline)
			{
				request->due = request->sent + m.frequency * (delay ? delay : ScriptPolicy::RequestDeadline) / 1000;
			}
		}
		else if(BindReadData == op && request->reply && 4 == count)
		{
			int field;
			if(Engine(JsNumberToInt(args[3], &field)))
			{
				if(!field)
				{
					return String(request->text);
				}
				if(field == 1)
				{
					return String(request->url);
				}
				if(field == 4)
				{
					return Number(request->bytes);
				}
				PCWSTR value = field == 2 ? request->reply->reply : request->reply->reason;
				JsRef result = m.undefined;
				UINT units = field == 2 ? request->reply->replyUnits : request->reply->reasonUnits;
				Engine(JsPointerToString(value, units, &result));
				return result;
			}
		}
		break;
	}
	return m.undefined;
}
