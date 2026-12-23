// A canceled WinINet operation can still be closing its handle. Keep its
// transfer charged until the last (possibly worker) reference disappears.
static LONG s_dataTransfers;

HRESULT CTritonUrlLoad::StartData (CTritonDataPool* pool, BSTR url, bool local, BSTR headers, CMemoryStream* post)
{
	HRESULT hr;
	CheckIf(m_data || SysStringLen(headers) >= TritonDataTransfer::Headers, E_INVALIDARG);
	if(InterlockedIncrement(&pool->active) > pool->limit)
	{
		InterlockedDecrement(&pool->active);
		Check(HRESULT_FROM_WIN32(ERROR_BUSY));
	}
	if(InterlockedIncrement(&s_dataTransfers) > 6)
	{
		InterlockedDecrement(&s_dataTransfers);
		InterlockedDecrement(&pool->active);
		Check(HRESULT_FROM_WIN32(ERROR_BUSY));
	}
	m_data = __new TritonDataTransfer;
	if(!m_data)
	{
		InterlockedDecrement(&s_dataTransfers);
		InterlockedDecrement(&pool->active);
		Check(E_OUTOFMEMORY);
	}
	ZeroMemory(m_data, sizeof(*m_data));
	pool->AddRef();
	m_data->pool = pool;
	m_data->units = SysStringLen(headers);
	CopyMemory(m_data->headers, headers, SysStringByteLen(headers));
	Check(m_stmBody.Reserve(TritonDataTransfer::Download));
	hr = Start(url, !local, true, post, L"", TritonDataTransfer::Download);

Cleanup:
	return hr;
}

static UINT DefaultDataEncoding (const BYTE*, ULONG)
{
	return CP_UTF8;
}

// Only explicitly typed textual data. No MIME sniffing into a document,
// script, executable handler or external application.
static bool DataMediaType (PCWSTR type)
{
	static const PCWSTR supported[] =
	{
		L"text/plain", L"text/html", L"text/csv", L"text/xml", L"application/xml",
		L"application/json", L"application/x-www-form-urlencoded"
	};
	PCWSTR end = type;
	while(*end && *end != L';' && *end != L' ' && *end != L'\t')
	{
		++end;
	}
	for(UINT i = 0; i < ARRAYSIZE(supported); ++i)
	{
		if(CSTR_EQUAL == CompareStringOrdinal(type, end - type, supported[i], -1, TRUE))
		{
			return true;
		}
	}
	return false;
}

// Observe only after Complete's interlocked publication. HTTP error status
// and body are ordinary responses. A redirect has no exposed body.
HRESULT CTritonUrlLoad::TakeData (const TritonDataTransfer** result, BSTR* text, ULONG* bytes)
{
	HRESULT hr;
	CheckIf(!m_data || !InterlockedCompareExchange(&m_fDone, 0, 0), HRESULT_FROM_WIN32(ERROR_TIMEOUT));
	Check(m_hrResult);
	m_data->status = m_dwStatus;
	if(!m_data->redirect[0])
	{
		*bytes = m_stmBody.DataRemaining();
		CheckIf(*bytes && !DataMediaType(m_wzContentType), E_ACCESSDENIED);
		Check(DecodeTritonText(m_stmBody.TGetReadPtr<BYTE>(), *bytes, m_wzContentType, text, DefaultDataEncoding));
	}
	*result = m_data;
	hr = S_OK;

Cleanup:
	return hr;
}

static bool PublicDataHeader (PCWSTR name, int units)
{
	static const PCWSTR allowed[] =
	{
		L"Content-Type", L"Content-Length", L"Content-Language", L"Cache-Control", L"ETag",
		L"Expires", L"Last-Modified", L"Pragma", L"Retry-After", L"Date"
	};
	for(UINT i = 0; i < ARRAYSIZE(allowed); ++i)
	{
		if(CSTR_EQUAL == CompareStringOrdinal(name, units, allowed[i], -1, TRUE))
		{
			return true;
		}
	}
	return units > 2 && TStrMatchLeftIChecked(name, SLP(L"X-"));
}

HRESULT CTritonUrlLoad::ReadDataHeaders (HINTERNET request)
{
	HRESULT hr;
	WCHAR raw[TritonDataTransfer::Reply];
	DWORD size = sizeof(raw);
	CheckIfGetLastError(!HttpQueryInfoW(request, HTTP_QUERY_RAW_HEADERS_CRLF, raw, &size, NULL));
	CheckIf(size >= sizeof(raw), E_FAIL);
	raw[size / sizeof(WCHAR)] = 0;
	PCWSTR line = TStrStr(raw, L"\r\n");
	CheckIf(!line, E_FAIL);
	line += 2;
	PWSTR write = m_data->reply;
	while(*line && *line != L'\r')
	{
		PCWSTR end = TStrStr(line, L"\r\n");
		CheckIf(!end, E_FAIL);
		PCWSTR colon = TStrCchChr(line, end - line, L':');
		CheckIf(!colon || colon == line, E_FAIL);
		for(PCWSTR p = line; p < end; ++p)
		{
			CheckIf((*p < 32 && *p != L'\t') || (p < colon && *p <= 32), E_FAIL);
		}
		if(PublicDataHeader(line, colon - line))
		{
			CopyMemory(write, line, (end + 2 - line) * sizeof(WCHAR));
			write += end + 2 - line;
		}
		line = end + 2;
	}
	m_data->replyUnits = write - m_data->reply;
	size = sizeof(m_data->reason);
	if(!HttpQueryInfoW(request, HTTP_QUERY_STATUS_TEXT, m_data->reason, &size, NULL))
	{
		m_data->reason[0] = 0;
	}
	else
	{
		m_data->reasonUnits = size / sizeof(WCHAR);
	}
	hr = S_OK;

Cleanup:
	return hr;
}
