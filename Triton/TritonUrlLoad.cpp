#include <windows.h>
#include <wininet.h>
#include <shlwapi.h>
#include <strsafe.h>
#include "Library\Core\CoreDefs.h"
#include "Library\Util\StackBSTR.h"
#include "TritonDocument.h"
#include "TritonRuntime.h"
#include "TritonLanguages.h"
#include "TritonUrlLoad.h"

static const DWORD c_dwLoadDeadline = TRITON_DOCUMENT_TIMEOUT_MS;
static LONG g_cHttpThreads = 0;

static PCWSTR TritonUserAgentPlatform ()
{
	// IsWow64Process2 identifies the native CPU even under ARM64 emulation.
	const USHORT machineARM64 = 0xAA64; // IMAGE_FILE_MACHINE_ARM64 in newer SDKs
	BOOL (WINAPI* pfnIsWow64Process2)(HANDLE, USHORT*, USHORT*);
	USHORT process, native;
	if(SUCCEEDED(TGetFunction(GetModuleHandleW(L"kernel32.dll"), "IsWow64Process2", &pfnIsWow64Process2)) &&
		pfnIsWow64Process2(GetCurrentProcess(), &process, &native))
	{
		if(machineARM64 == native)
		{
			return IMAGE_FILE_MACHINE_I386 == process ? L"; WOW64; ARM64" : L"; Win64; ARM64";
		}
	}
	else
	{
		// Windows 8.1 lacks IsWow64Process2.
		SYSTEM_INFO info;
		GetNativeSystemInfo(&info);
		native = IMAGE_FILE_MACHINE_UNKNOWN;
		if(PROCESSOR_ARCHITECTURE_AMD64 == info.wProcessorArchitecture)
		{
			native = IMAGE_FILE_MACHINE_AMD64;
		}
		else if(PROCESSOR_ARCHITECTURE_INTEL == info.wProcessorArchitecture)
		{
			native = IMAGE_FILE_MACHINE_I386;
		}
	}
	if(IMAGE_FILE_MACHINE_AMD64 == native)
	{
		return sizeof(void*) == 8 ? L"; Win64; x64" : L"; WOW64";
	}
	if(IMAGE_FILE_MACHINE_I386 == native)
	{
		return L"; Win32; x86";
	}
	// An unrecognized CPU still has a known Windows process bitness.
	return sizeof(void*) == 8 ? L"; Win64" : L"; Win32";
}

extern "C" HRESULT WINAPI TritonGetUserAgent (__deref_out BSTR* pbstrUserAgent)
{
	HRESULT hr;
	OSVERSIONINFOW version;
	WCHAR agent[96];
	PWSTR end;

	CheckIfIgnore(NULL == pbstrUserAgent, E_POINTER);
	*pbstrUserAgent = NULL;

	Check(GetTritonWindowsVersion(version));
	Check(StringCchPrintfExW(agent, ARRAYSIZE(agent), &end, NULL, 0,
		L"Mozilla/5.0 (Windows NT %lu.%lu%s) Triton/1.0",
		version.dwMajorVersion, version.dwMinorVersion, TritonUserAgentPlatform()));
	*pbstrUserAgent = SysAllocStringLen(agent, static_cast<UINT>(end - agent));
	CheckAlloc(*pbstrUserAgent);

Cleanup:
	return hr;
}

static const UINT c_maxLanguageUnits = 32768;

HRESULT CTritonLanguages::Capture (CTritonLanguages** result)
{
	HRESULT hr;
	CMemoryStream tags;
	*result = NULL;
	Check(TritonLanguages::Read(tags, c_maxLanguageUnits));
	hr = FromTags(tags, result);

Cleanup:
	return hr;
}

HRESULT CTritonLanguages::FromTags (CMemoryStream& tags, CTritonLanguages** result)
{
	HRESULT hr;
	TStackRef<CTritonLanguages> snapshot;
	CMemoryStream header;
	ULONG written;
	const UINT units = tags.TDataRemaining<WCHAR>();
	PCWSTR text = tags.TGetReadPtr<WCHAR>();
	UINT count = 0;
	UINT part = 0;
	bool primary = true;
	*result = NULL;
	CheckIfIgnore(!units || units > c_maxLanguageUnits || tags.DataRemaining() % sizeof(WCHAR) || text[units - 1], E_INVALIDARG);
	// Only basic language ranges may reach WinINet. A tag cannot supply
	// another range, a weight or any header syntax of its own.
	for(UINT i = 0; i < units; ++i)
	{
		WCHAR ch = text[i];
		if(!ch || L'-' == ch)
		{
			CheckIfIgnore(!part, E_INVALIDARG);
			part = 0;
			primary = !ch;
			if(primary)
			{
				++count;
			}
		}
		else
		{
			bool letter = (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z');
			++part;
			CheckIfIgnore(part > 8 || (!letter && (primary || ch < L'0' || ch > L'9')), E_INVALIDARG);
		}
	}

	// First tag has implicit weight 1. Use enough decimal places for
	// longer lists without ever assigning zero (unacceptable).
	const UINT step = count <= 10 ? 100 : count <= 100 ? 10 : 1;
	UINT start = 0;
	UINT rank = 0;
	Check(header.TWrite(SLP(L"Accept-Language: "), &written));
	for(UINT end = 0; end < units; ++end)
	{
		if(text[end])
		{
			continue;
		}
		if(rank)
		{
			Check(header.TWrite(SLP(L", "), &written));
		}
		Check(header.TWrite(text + start, end - start, &written));
		if(rank)
		{
			UINT weight = 1000 - min(999u, rank * step);
			WCHAR quality[] = L";q=0.000";
			quality[5] += static_cast<WCHAR>(weight / 100);
			quality[6] += static_cast<WCHAR>(weight / 10 % 10);
			quality[7] += static_cast<WCHAR>(weight % 10);
			UINT length = StaticLength(quality);
			while(L'0' == quality[length - 1])
			{
				--length;
			}
			Check(header.TWrite(quality, length, &written));
		}
		++rank;
		start = end + 1;
	}
	Check(header.TWrite(SLP(L"\r\n"), &written));
	snapshot.Attach(__new CTritonLanguages);
	CheckAlloc(snapshot);
	snapshot->m_tags.Attach(SysAllocStringLen(text, units - 1));
	CheckAlloc(snapshot->m_tags);
	snapshot->m_header.Attach(SysAllocStringLen(header.TGetReadPtr<WCHAR>(), header.TDataRemaining<WCHAR>()));
	CheckAlloc(snapshot->m_header);
	*result = snapshot.Detach();
	hr = S_OK;

Cleanup:
	return hr;
}

HRESULT CTritonLanguages::Apply (HINTERNET request) const
{
	return HttpAddRequestHeadersW(request, m_header, SysStringLen(m_header),
		HTTP_ADDREQ_FLAG_ADD | HTTP_ADDREQ_FLAG_REPLACE) ? S_OK : HrEnsureLastError();
}

class CTritonHttpOperation
{
	HANDLE m_complete;
	HANDLE m_closed;
	DWORD m_error;

	static VOID CALLBACK OnStatus (HINTERNET, DWORD_PTR context, DWORD status, LPVOID info, DWORD size)
	{
		CTritonHttpOperation* operation = reinterpret_cast<CTritonHttpOperation*>(context);
		if(INTERNET_STATUS_REQUEST_COMPLETE == status && size == sizeof(INTERNET_ASYNC_RESULT))
		{
			operation->m_error = static_cast<INTERNET_ASYNC_RESULT*>(info)->dwError;
			SetEvent(operation->m_complete);
		}
		else if(INTERNET_STATUS_HANDLE_CLOSING == status)
		{
			SetEvent(operation->m_closed);
		}
	}

public:
	CTritonHttpOperation () : m_complete(NULL), m_closed(NULL), m_error(0)
	{
	}

	~CTritonHttpOperation ()
	{
		SafeCloseHandle(m_complete);
		SafeCloseHandle(m_closed);
	}

	HRESULT Initialize (HINTERNET session)
	{
		HRESULT hr;
		m_complete = CreateEventW(NULL, FALSE, FALSE, NULL);
		CheckIfGetLastError(!m_complete);
		m_closed = CreateEventW(NULL, FALSE, FALSE, NULL);
		CheckIfGetLastError(!m_closed);
		CheckIfGetLastError(INTERNET_INVALID_STATUS_CALLBACK == InternetSetStatusCallback(session, OnStatus));
		hr = S_OK;

	Cleanup:
		return hr;
	}

	HRESULT Wait (BOOL completed, HANDLE cancel, DWORD started)
	{
		HRESULT hr = S_OK;
		if(!completed)
		{
			DWORD error = GetLastError();
			if(ERROR_IO_PENDING == error)
			{
				DWORD elapsed = GetTickCount() - started;
				HANDLE events[] = {cancel, m_complete};
				DWORD result = WaitForMultipleObjects(ARRAYSIZE(events), events, FALSE,
					elapsed < c_dwLoadDeadline ? c_dwLoadDeadline - elapsed : 0);
				switch(result)
				{
				case WAIT_OBJECT_0:
					hr = E_ABORT;
					break;
				case WAIT_OBJECT_0 + 1:
					hr = HRESULT_FROM_WIN32(m_error);
					break;
				case WAIT_TIMEOUT:
					hr = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
					break;
				default:
					hr = HrEnsureLastError();
					break;
				}
			}
			else
			{
				hr = HRESULT_FROM_WIN32(error ? error : ERROR_GEN_FAILURE);
			}
		}
		return hr;
	}

	VOID Close (HINTERNET& request)
	{
		if(request)
		{
			InternetCloseHandle(request);
			request = NULL;
			// Keep the callback context and I/O buffers alive until WinINet retires the handle.
			// Only the worker waits here. Cancel signals it without blocking the owner thread.
			WaitForSingleObject(m_closed, INFINITE);
			ResetEvent(m_complete);
		}
	}
};

bool IsTritonHttpUrl (PCWSTR pcwzUrl)
{
	return TStrMatchLeftIChecked(pcwzUrl, SLP(L"http://")) || TStrMatchLeftIChecked(pcwzUrl, SLP(L"https://"));
}

bool IsTritonCustomUrl (PCWSTR url)
{
	TStackRef<IUri> uri;
	DWORD scheme;
	return url && TStrStr(url, L"://") &&
		SUCCEEDED(CreateUri(url, Uri_CREATE_NO_IE_SETTINGS, 0, &uri)) &&
		S_OK == uri->GetScheme(&scheme) && URL_SCHEME_UNKNOWN == scheme;
}

// Validate a bounded token before constructing any address. CreateUri only
// classifies the scheme. It does not bind a moniker or consult a handler.
bool IsTritonCustomScheme (PCWSTR scheme, UINT length)
{
	WCHAR probe[33 + StaticLength(L"://host/")];
	if(!scheme || !length || length > 32)
	{
		return false;
	}
	for(UINT i = 0; i < length; ++i)
	{
		WCHAR ch = scheme[i];
		if(!((ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') ||
			(i && ((ch >= L'0' && ch <= L'9') || ch == L'+' || ch == L'-' || ch == L'.'))))
		{
			return false;
		}
	}
	static const PCWSTR reserved[] = {L"about", L"data", L"javascript", L"vbscript", L"blob", L"ws", L"wss"};
	for(UINT i = 0; i < ARRAYSIZE(reserved); ++i)
	{
		if(CSTR_EQUAL == CompareStringOrdinal(scheme, length, reserved[i], -1, TRUE))
		{
			return false;
		}
	}
	CopyMemory(probe, scheme, length * sizeof(WCHAR));
	CopyMemory(probe + length, L"://host/", sizeof(L"://host/"));
	return IsTritonCustomUrl(probe);
}

bool HasSameTritonCustomScheme (PCWSTR origin, PCWSTR url)
{
	if(!origin || !url)
		return false;
	PCWSTR first = TStrChr(origin, L':');
	PCWSTR second = TStrChr(url, L':');
	return first && second && first - origin == second - url &&
		TStrMatchLeftChecked(second, SLP(L"://")) &&
		CSTR_EQUAL == CompareStringOrdinal(origin, static_cast<INT>(first - origin), url, static_cast<INT>(second - url), TRUE) &&
		IsTritonCustomUrl(origin);
}

bool IsTritonSameOrigin (PCWSTR first, PCWSTR second)
{
	URL_COMPONENTSW a = {sizeof(a)};
	URL_COMPONENTSW b = {sizeof(b)};
	a.dwHostNameLength = 1;
	b.dwHostNameLength = 1;
	return IsTritonHttpUrl(first) && IsTritonHttpUrl(second) &&
		InternetCrackUrlW(first, 0, 0, &a) && InternetCrackUrlW(second, 0, 0, &b) &&
		a.nScheme == b.nScheme && a.nPort == b.nPort && a.dwHostNameLength == b.dwHostNameLength &&
		0 != a.dwHostNameLength && CSTR_EQUAL == CompareStringOrdinal(a.lpszHostName, a.dwHostNameLength,
			b.lpszHostName, b.dwHostNameLength, TRUE);
}

// Authorize only addresses for which URLMON and the actual WinINet
// transport agree. Keep the initial profile to canonical ASCII HTTPS.
bool IsTritonCookieUrl (BSTR url)
{
	UINT length = SysStringLen(url);
	if(length >= 4096 || length <= StaticLength(L"https://") || !TStrMatchLeftChecked(url, SLP(L"https://")))
	{
		return false;
	}
	bool authority = true;
	bool extra = false;
	for(UINT i = StaticLength(L"https://"); i < length; ++i)
	{
		WCHAR ch = url[i];
		if(ch <= 32 || ch >= 127 || L'\\' == ch || (!extra && L'%' == ch))
		{
			return false;
		}
		if(authority)
		{
			if(L'/' == ch)
			{
				if(L'.' == url[i - 1])
				{
					return false;
				}
				authority = false;
			}
			else if(!(ch >= L'a' && ch <= L'z') && !(ch >= L'0' && ch <= L'9') && L'-' != ch && L'.' != ch && L':' != ch)
			{
				return false;
			}
		}
		else if(L'?' == ch || L'#' == ch)
		{
			extra = true;
		}
	}
	TStackRef<IUri> uri;
	CStackBSTR canonical;
	CStackBSTR host;
	return !authority && S_OK == CreateUri(url, Uri_CREATE_NO_IE_SETTINGS, 0, &uri) &&
		S_OK == uri->GetHost(&host) && host.Length() && L'.' != host[host.Length() - 1] &&
		S_OK == uri->GetAbsoluteUri(&canonical) && length == canonical.Length() &&
		!memcmp(url, static_cast<BSTR>(canonical), length * sizeof(WCHAR));
}

#include "TritonDataTransfer.inl"

CTritonUrlLoad::CTritonUrlLoad (CTritonLanguages* languages, bool cookies, DWORD start) :
	m_data(NULL),
	m_languages(languages),
	m_hrResult(E_PENDING),
	m_dwStatus(0),
	m_dwStart(start),
	m_cbLimit(TRITON_MAX_INPUT_BYTES),
	m_hCancel(NULL),
	m_fDone(0),
	m_fCanceled(0),
	m_cbReceived(0),
	m_cbExpected(0),
	m_fSawData(false),
	m_fSameOriginRedirects(false),
	m_cookies(cookies)
{
	m_wzContentType[0] = L'\0';
}

CTritonUrlLoad::~CTritonUrlLoad ()
{
	if(m_data)
	{
		InterlockedDecrement(&m_data->pool->active);
		m_data->pool->Release();
		__delete m_data;
		InterlockedDecrement(&s_dataTransfers);
	}
	SafeCloseHandle(m_hCancel);
}

HRESULT CTritonUrlLoad::Start (BSTR bstrUrl, bool fHttp, bool fSameOriginRedirects, CMemoryStream* pPost, PCWSTR pcwzPostType, ULONG cbLimit)
{
	HRESULT hr;
	m_cbLimit = cbLimit;
	m_bstrUrl.Attach(SysAllocStringLen(bstrUrl, SysStringLen(bstrUrl)));
	CheckAlloc(m_bstrUrl);
	CheckIf(m_cookies && (!fHttp || !IsTritonCookieUrl(m_bstrUrl)), E_ACCESSDENIED);
	m_fSameOriginRedirects = fSameOriginRedirects || m_cookies;
	if(pPost)
	{
		CheckIf(!fHttp || !pcwzPostType, E_INVALIDARG);
		m_bstrPostType.Attach(SysAllocString(pcwzPostType));
		CheckAlloc(m_bstrPostType);
		m_srPost.Set(pPost);
	}
	if(fHttp)
	{
		if(!m_languages)
		{
			Check(CTritonLanguages::Capture(&m_languages));
		}
		m_hCancel = CreateEventW(NULL, TRUE, FALSE, NULL);
		CheckIfGetLastError(!m_hCancel);
		if(InterlockedIncrement(&g_cHttpThreads) > 8)
		{
			InterlockedDecrement(&g_cHttpThreads);
			Check(HRESULT_FROM_WIN32(ERROR_BUSY));
		}
		AddRef();
		HANDLE hThread = CreateThread(NULL, 0, DownloadThread, this, 0, NULL);
		if(!hThread)
		{
			hr = HrEnsureLastError();
			InterlockedDecrement(&g_cHttpThreads);
			Release();
			goto Cleanup;
		}
		CloseHandle(hThread);
	}
	else
	{
		TStackRef<IMoniker> srMoniker;
		TStackRef<IBindCtx> srContext;
		TStackRef<IStream> srStream;
		m_dwStatus = 200;
		Check(CreateURLMoniker(NULL, bstrUrl, &srMoniker));
		Check(CreateAsyncBindCtx(0, this, NULL, &srContext));
		hr = srMoniker->BindToStorage(srContext, NULL, IID_IStream, reinterpret_cast<PVOID*>(&srStream));
		if(E_PENDING != hr)
		{
			Check(hr);
			if(S_OK == hr && srStream && !m_fDone)
			{
				hr = m_fSawData ? S_OK : ReadBindingStream(srStream);
				Complete(hr);
			}
		}
	}
	hr = S_OK;

Cleanup:
	if(FAILED(hr))
	{
		Cancel();
	}
	return hr;
}

VOID CTritonUrlLoad::Cancel ()
{
	InterlockedExchange(&m_fCanceled, 1);
	if(m_hCancel)
	{
		SetEvent(m_hCancel);
	}
	if(m_srBinding)
	{
		TStackRef<IBinding> srBinding;
		srBinding.Attach(m_srBinding.Detach());
		srBinding->Abort();
	}
}

bool CTritonUrlLoad::IsReady ()
{
	return 0 != InterlockedCompareExchange(&m_fDone, 0, 0) || GetTickCount() - m_dwStart >= c_dwLoadDeadline;
}

LONG CTritonUrlLoad::GetProgress (LONG* pcbExpected)
{
	*pcbExpected = InterlockedCompareExchange(&m_cbExpected, 0, 0);
	return InterlockedCompareExchange(&m_cbReceived, 0, 0);
}

VOID CTritonUrlLoad::Complete (HRESULT hr)
{
	if(!m_fDone)
	{
		m_hrResult = hr;
		InterlockedExchange(&m_fDone, 1);
	}
}

HRESULT CTritonUrlLoad::GetResult (BSTR* pbstrUrl, BSTR* pbstrSource, DWORD* pdwStatus, PFNTRITONCHARSETSNIFFER pfnSniff)
{
	HRESULT hr;
	CheckIf(!InterlockedCompareExchange(&m_fDone, 0, 0), HRESULT_FROM_WIN32(ERROR_TIMEOUT));
	*pdwStatus = m_dwStatus;
	*pbstrUrl = SysAllocStringLen(m_bstrUrl, m_bstrUrl.Length());
	CheckAlloc(*pbstrUrl);
	Check(m_hrResult);
	if(m_cookies && (301 == m_dwStatus || 302 == m_dwStatus || 303 == m_dwStatus || 307 == m_dwStatus || 308 == m_dwStatus))
	{
		hr = S_FALSE;
		goto Cleanup;
	}
	hr = DecodeTritonText(m_stmBody.TGetReadPtr<BYTE>(), m_stmBody.DataRemaining(), m_wzContentType, pbstrSource, pfnSniff);

Cleanup:
	return hr;
}

HRESULT CTritonUrlLoad::GetResource (CMemoryStream& body, BSTR* pbstrUrl, PWSTR pwzType, UINT cchType)
{
	HRESULT hr;
	CheckIf(!InterlockedCompareExchange(&m_fDone, 0, 0), HRESULT_FROM_WIN32(ERROR_TIMEOUT));
	Check(m_hrResult);
	CheckIf(m_dwStatus < 200 || m_dwStatus >= 300, INET_E_RESOURCE_NOT_FOUND);
	Check(TStrCchCpy(pwzType, cchType, m_wzContentType));
	*pbstrUrl = SysAllocStringLen(m_bstrUrl, m_bstrUrl.Length());
	CheckAlloc(*pbstrUrl);
	m_stmBody.Swap(body);

Cleanup:
	return hr;
}

DWORD WINAPI CTritonUrlLoad::DownloadThread (PVOID pvLoad)
{
	CTritonUrlLoad* pLoad = static_cast<CTritonUrlLoad*>(pvLoad);
	pLoad->Complete(pLoad->DownloadHttp());
	InterlockedDecrement(&g_cHttpThreads);
	pLoad->Release();
	return 0;
}

HRESULT CTritonUrlLoad::OpenHttpRequest (HINTERNET hSession, DWORD_PTR context, HINTERNET* phConnection, HINTERNET* phRequest)
{
	HRESULT hr;
	WCHAR host[256];
	WCHAR path[4096] = {0};
	WCHAR extra[4096] = {0};
	URL_COMPONENTSW url = {sizeof(url)};
	url.lpszHostName = host;
	url.dwHostNameLength = ARRAYSIZE(host);
	url.lpszUrlPath = path;
	url.dwUrlPathLength = ARRAYSIZE(path);
	url.lpszExtraInfo = extra;
	url.dwExtraInfoLength = ARRAYSIZE(extra);
	CheckIfGetLastError(!InternetCrackUrlW(m_bstrUrl, m_bstrUrl.Length(), 0, &url));
	PCWSTR fragment = TStrChr(extra, L'#');
	if(fragment)
	{
		extra[fragment - extra] = L'\0';
	}
	if(!*path)
	{
		path[0] = L'/';
		path[1] = L'\0';
		url.dwUrlPathLength = 1;
	}
	Check(TStrCchCpy(path + url.dwUrlPathLength, ARRAYSIZE(path) - url.dwUrlPathLength, extra));
	*phConnection = InternetConnectW(hSession, host, url.nPort, NULL, NULL, INTERNET_SERVICE_HTTP, 0, 0);
	CheckIfGetLastError(!*phConnection);
	DWORD flags = INTERNET_FLAG_NO_AUTO_REDIRECT | INTERNET_FLAG_NO_UI | INTERNET_FLAG_RELOAD |
		INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_NO_AUTH;
	if(!m_cookies)
	{
		flags |= INTERNET_FLAG_NO_COOKIES;
	}
	if(INTERNET_SCHEME_HTTPS == url.nScheme)
	{
		flags |= INTERNET_FLAG_SECURE;
	}
	*phRequest = HttpOpenRequestW(*phConnection, m_srPost ? L"POST" : L"GET", path, NULL, NULL, NULL, flags, context);
	CheckIfGetLastError(!*phRequest);
	Check(m_languages->Apply(*phRequest));

Cleanup:
	return hr;
}

HRESULT CTritonUrlLoad::DownloadHttp ()
{
	HRESULT hr;
	CTritonHttpOperation operation;
	HINTERNET hSession = NULL;
	HINTERNET hRequest = NULL;
	HINTERNET hConnection = NULL;
	WCHAR headers[256];
	BYTE rgb[8192];
	DWORD cbRead;
	DWORD cchHeaders = 0;
	DWORD dwTimeout = 10000;
	DWORD cRetries = 1;
	DWORD cb;
	DWORD cbExpected;
	BOOL fLengthKnown;
	CStackBSTR bsUserAgent;

	Check(TritonGetUserAgent(&bsUserAgent));
	hSession = InternetOpenW(bsUserAgent, INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, INTERNET_FLAG_ASYNC);
	CheckIfGetLastError(!hSession);

	Check(operation.Initialize(hSession));
	CheckIfGetLastError(!InternetSetOptionW(hSession, INTERNET_OPTION_CONNECT_TIMEOUT, &dwTimeout, sizeof(dwTimeout)));
	CheckIfGetLastError(!InternetSetOptionW(hSession, INTERNET_OPTION_SEND_TIMEOUT, &dwTimeout, sizeof(dwTimeout)));
	CheckIfGetLastError(!InternetSetOptionW(hSession, INTERNET_OPTION_RECEIVE_TIMEOUT, &dwTimeout, sizeof(dwTimeout)));
	CheckIfGetLastError(!InternetSetOptionW(hSession, INTERNET_OPTION_CONNECT_RETRIES, &cRetries, sizeof(cRetries)));

	if(m_srPost)
	{
		const WCHAR prefix[] = L"Content-Type: ";
		CopyMemory(headers, prefix, sizeof(prefix) - sizeof(WCHAR));
		Check(TStrCchCpy(headers + StaticLength(prefix), ARRAYSIZE(headers) - StaticLength(prefix),
			static_cast<BSTR>(m_bstrPostType)));
		cchHeaders = StaticLength(prefix) + m_bstrPostType.Length();
	}
	for(UINT iRedirect = 0;; iRedirect++)
	{
		CheckIfIgnore(InterlockedCompareExchange(&m_fCanceled, 0, 0), E_ABORT);
		CheckIf(GetTickCount() - m_dwStart >= c_dwLoadDeadline, HRESULT_FROM_WIN32(ERROR_TIMEOUT));
		Check(OpenHttpRequest(hSession, reinterpret_cast<DWORD_PTR>(&operation), &hConnection, &hRequest));
		CheckIfIgnore(InterlockedCompareExchange(&m_fCanceled, 0, 0), E_ABORT);
		PCWSTR sendHeaders = m_data ? m_data->headers : (m_srPost ? headers : NULL);
		BOOL sent = HttpSendRequestW(hRequest, sendHeaders, m_data ? m_data->units : cchHeaders,
			m_srPost ? const_cast<BYTE*>(m_srPost->TGetReadPtr<BYTE>()) : NULL, m_srPost ? m_srPost->DataRemaining() : 0);
		Check(operation.Wait(sent, m_hCancel, m_dwStart));
		cb = sizeof(m_dwStatus);
		CheckIfGetLastError(!HttpQueryInfoW(hRequest, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &m_dwStatus, &cb, NULL));
		if(301 != m_dwStatus && 302 != m_dwStatus && 303 != m_dwStatus && 307 != m_dwStatus && 308 != m_dwStatus)
		{
			break;
		}
		CheckIf(iRedirect >= 10, INET_E_REDIRECT_FAILED);
		WCHAR wzLocation[4096];
		WCHAR wzUrl[4096];
		DWORD cchUrl = ARRAYSIZE(wzUrl);
		cb = sizeof(wzLocation);
		CheckIfGetLastError(!HttpQueryInfoW(hRequest, HTTP_QUERY_LOCATION, wzLocation, &cb, NULL));
		Check(UrlCombineW(m_bstrUrl, wzLocation, wzUrl, &cchUrl, 0));
		CheckIf(!IsTritonHttpUrl(wzUrl), INET_E_REDIRECT_FAILED);
		CheckIf(m_fSameOriginRedirects && !IsTritonSameOrigin(m_bstrUrl, wzUrl), INET_E_REDIRECT_FAILED);
		CheckIf(TStrMatchLeftIChecked(static_cast<BSTR>(m_bstrUrl), SLP(L"https://")) && TStrMatchLeftIChecked(wzUrl, SLP(L"http://")),
			INET_E_REDIRECT_FAILED);
		if(m_data)
		{
			// No worker authority to follow even same-origin redirects.
			CheckIf(!cchUrl || cchUrl >= ARRAYSIZE(m_data->redirect), INET_E_REDIRECT_FAILED);
			Check(TStrCchCpy(m_data->redirect, ARRAYSIZE(m_data->redirect), wzUrl));
			hr = S_OK;
			goto Cleanup;
		}
		m_bstrUrl.Attach(SysAllocStringLen(wzUrl, cchUrl));
		CheckAlloc(m_bstrUrl);
		if(m_cookies)
		{
			// The STA authorizes the resolved address and resulting method.
			hr = S_OK;
			goto Cleanup;
		}
		operation.Close(hRequest);
		InternetCloseHandle(hConnection);
		hConnection = NULL;
		if(301 == m_dwStatus || 302 == m_dwStatus || 303 == m_dwStatus)
		{
			m_srPost.Release();
		}
	}

	if(m_data)
	{
		Check(ReadDataHeaders(hRequest));
	}
	cb = sizeof(m_wzContentType);
	if(!HttpQueryInfoW(hRequest, HTTP_QUERY_CONTENT_TYPE, m_wzContentType, &cb, NULL))
	{
		m_wzContentType[0] = L'\0';
	}
	if(m_data && m_wzContentType[0])
	{
		CheckIf(!DataMediaType(m_wzContentType), E_ACCESSDENIED);
	}
	cb = sizeof(cbExpected);
	fLengthKnown = HttpQueryInfoW(hRequest, HTTP_QUERY_CONTENT_LENGTH | HTTP_QUERY_FLAG_NUMBER, &cbExpected, &cb, NULL);
	CheckIf(fLengthKnown && cbExpected > m_cbLimit, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	if(fLengthKnown)
	{
		InterlockedExchange(&m_cbExpected, cbExpected);
	}
	for(;;)
	{
		ULONG cbWritten;
		CheckIfIgnore(InterlockedCompareExchange(&m_fCanceled, 0, 0), E_ABORT);
		CheckIf(GetTickCount() - m_dwStart >= c_dwLoadDeadline, HRESULT_FROM_WIN32(ERROR_TIMEOUT));
		BOOL read = InternetReadFile(hRequest, rgb, sizeof(rgb), &cbRead);
		Check(operation.Wait(read, m_hCancel, m_dwStart));
		if(!cbRead)
		{
			break;
		}
		CheckIf(cbRead > m_cbLimit - m_stmBody.DataRemaining(), HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		Check(m_stmBody.Write(rgb, cbRead, &cbWritten));
		InterlockedExchange(&m_cbReceived, m_stmBody.DataRemaining());
	}
	CheckIf(fLengthKnown && m_stmBody.DataRemaining() != cbExpected, STG_E_READFAULT);
	hr = S_OK;

Cleanup:
	operation.Close(hRequest);
	if(hConnection)
	{
		InternetCloseHandle(hConnection);
	}
	if(hSession)
	{
		InternetCloseHandle(hSession);
	}
	return hr;
}

HRESULT CTritonUrlLoad::ReadBindingStream (IStream* pStream)
{
	HRESULT hr;
	BYTE rgb[8192];
	ULONG cbRead;
	ULONG cbWritten;
	bool fWaitForData;
	do
	{
		CheckIfIgnore(m_fCanceled, E_ABORT);
		CheckIf(GetTickCount() - m_dwStart >= c_dwLoadDeadline, HRESULT_FROM_WIN32(ERROR_TIMEOUT));
		cbRead = 0;
		hr = pStream->Read(rgb, sizeof(rgb), &cbRead);
		fWaitForData = E_PENDING == hr || S_FALSE == hr;
		if(E_PENDING != hr)
		{
			Check(hr);
		}
		CheckIf(cbRead > sizeof(rgb), STG_E_READFAULT);
		CheckIf(cbRead > m_cbLimit - m_stmBody.DataRemaining(), HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		if(cbRead)
		{
			Check(m_stmBody.Write(rgb, cbRead, &cbWritten));
			InterlockedExchange(&m_cbReceived, m_stmBody.DataRemaining());
		}
	} while(cbRead && !fWaitForData);
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonUrlLoad::OnStartBinding (DWORD, IBinding* pBinding)
{
	if(m_fCanceled)
	{
		return E_ABORT;
	}
	m_srBinding.Set(pBinding);
	return S_OK;
}

IFACEMETHODIMP CTritonUrlLoad::GetPriority (LONG*)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonUrlLoad::OnLowResource (DWORD)
{
	return S_OK;
}

IFACEMETHODIMP CTritonUrlLoad::OnProgress (ULONG, ULONG, ULONG ulStatusCode, LPCWSTR pcwzStatus)
{
	HRESULT hr = S_OK;
	CheckIfIgnore(m_fCanceled, E_ABORT);
	if(pcwzStatus && (BINDSTATUS_MIMETYPEAVAILABLE == ulStatusCode || BINDSTATUS_VERIFIEDMIMETYPEAVAILABLE == ulStatusCode))
	{
		TStrCchCpy(m_wzContentType, ARRAYSIZE(m_wzContentType), pcwzStatus);
	}
	else if(pcwzStatus && BINDSTATUS_REDIRECTING == ulStatusCode)
	{
		// Restricted binds cannot redirect. Other custom binds stay in their scheme.
		CheckIf(m_fSameOriginRedirects, INET_E_REDIRECT_FAILED);
		PCWSTR pwzScheme = TStrChr(pcwzStatus, L':');
		PCWSTR pwzOriginal = TStrChr(static_cast<BSTR>(m_bstrUrl), L':');
		CheckIf(!pwzScheme || !pwzOriginal || pwzScheme - pcwzStatus != pwzOriginal - static_cast<BSTR>(m_bstrUrl) ||
			!TStrMatchLeftIChecked(pcwzStatus, static_cast<BSTR>(m_bstrUrl), static_cast<INT>(pwzScheme - pcwzStatus + 1)),
			INET_E_REDIRECT_FAILED);
		m_bstrUrl.Attach(SysAllocString(pcwzStatus));
		CheckAlloc(m_bstrUrl);
	}

Cleanup:
	if(FAILED(hr))
	{
		Complete(hr);
		Cancel();
	}
	return hr;
}

IFACEMETHODIMP CTritonUrlLoad::OnStopBinding (HRESULT hrStatus, LPCWSTR)
{
	m_srBinding.Release();
	if(m_data && !m_fDone && !m_fCanceled && SUCCEEDED(hrStatus))
	{
		TStrCchCpy(m_data->reason, ARRAYSIZE(m_data->reason), L"OK");
		m_data->reasonUnits = StaticLength(L"OK");
		if(m_wzContentType[0] && !TStrChr(m_wzContentType, L'\r') && !TStrChr(m_wzContentType, L'\n'))
		{
			PWSTR end;
			INT left;
			TStrCchCpyEx(m_data->reply, ARRAYSIZE(m_data->reply), L"Content-Type: ", &end, &left);
			TStrCchCpyEx(end, left, m_wzContentType, &end, &left);
			TStrCchCpy(end, left, L"\r\n");
			m_data->replyUnits = end - m_data->reply + 2;
		}
	}
	Complete(m_fCanceled ? E_ABORT : hrStatus);
	return S_OK;
}

IFACEMETHODIMP CTritonUrlLoad::GetBindInfo (DWORD* pgrfBINDF, BINDINFO* pBindInfo)
{
	if(!pgrfBINDF || !pBindInfo)
	{
		return E_POINTER;
	}
	if(pBindInfo->cbSize < sizeof(BINDINFO))
	{
		return E_INVALIDARG;
	}
	*pgrfBINDF = BINDF_ASYNCHRONOUS | BINDF_ASYNCSTORAGE | BINDF_PULLDATA | BINDF_SILENTOPERATION | BINDF_NO_UI | BINDF_NOWRITECACHE | BINDF_GETNEWESTVERSION;
	DWORD cbSize = pBindInfo->cbSize;
	ZeroMemory(pBindInfo, sizeof(BINDINFO));
	pBindInfo->cbSize = cbSize;
	pBindInfo->dwBindVerb = BINDVERB_GET;
	return S_OK;
}

IFACEMETHODIMP CTritonUrlLoad::OnDataAvailable (DWORD flags, DWORD size, FORMATETC*, STGMEDIUM* pMedium)
{
	HRESULT hr;
	CheckIfIgnore(m_fDone || m_fCanceled, E_ABORT);
	CheckIf(!pMedium || TYMED_ISTREAM != pMedium->tymed || !pMedium->pstm, DV_E_TYMED);
	if(!(flags & BSCF_AVAILABLEDATASIZEUNKNOWN))
	{
		CheckIf(size > m_cbLimit, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		InterlockedExchange(&m_cbExpected, size);
	}
	m_fSawData = true;
	Check(ReadBindingStream(pMedium->pstm));
	if(!(flags & BSCF_AVAILABLEDATASIZEUNKNOWN) && (flags & (BSCF_LASTDATANOTIFICATION | BSCF_DATAFULLYAVAILABLE)))
		CheckIf(size != m_stmBody.DataRemaining(), STG_E_READFAULT);

Cleanup:
	if(FAILED(hr))
	{
		Complete(hr);
		Cancel();
	}
	return hr;
}

IFACEMETHODIMP CTritonUrlLoad::OnObjectAvailable (REFIID, IUnknown*)
{
	return E_NOTIMPL;
}
