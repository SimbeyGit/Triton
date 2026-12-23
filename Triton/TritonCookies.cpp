#include <windows.h>
#include <shlwapi.h>
#include <strsafe.h>
#include "TritonControl.h"

VOID CTritonControl::CookieSite (ITritonCookieSite** site)
{
	TStackRef<IServiceProvider> services;
	TStackRef<ITritonCookieSite> policy;
	if(m_srClientSite && S_OK == m_srClientSite.QueryInterface(&services) && services &&
		S_OK == services->QueryService(__uuidof(ITritonCookieSite), IID_PPV_ARGS(&policy)))
	{
		*site = policy.Detach();
	}
}

HRESULT CTritonControl::CheckCookieHop (CTritonDocumentRequest* request, BSTR url, ULONG_PTR load, bool completion)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonDocument> owner(m_srDocument);
	ULONG revocation = owner ? owner->m_scriptRevocation : 0;
	DWORD flags = request->m_cookieKind;
	bool initial = !completion && !request->m_cookieHops;
	if(initial)
	{
		if(!IsTritonCookieUrl(url) || IsFrameContext() || m_modeChanges || m_fChangingActivation ||
			!m_srClientSite || (owner && owner->IsDesignMode()))
		{
			goto Cleanup;
		}
		if(owner && owner->m_cookieLoad && owner->m_cookieSite)
		{
			request->m_initiatorLoad = owner->m_cookieLoad;
			Check(request->m_cookieSource.AppendBSTR(owner->m_cookieUrl));
		}
		if(TritonCookieNavigate == flags)
		{
			CookieSite(&request->m_cookieSite);
		}
		else if(request->m_initiatorLoad && IsTritonSameOrigin(request->m_cookieSource, url))
		{
			request->m_cookieSite.Set(owner->m_cookieSite);
		}
		if(!request->m_cookieSite)
		{
			goto Cleanup;
		}
		request->m_cookieStart = GetTickCount();
	}
	else
	{
		CheckIfIgnore(!IsTritonCookieUrl(url) || !IsTritonSameOrigin(request->m_bstrUrl, url), INET_E_REDIRECT_FAILED);
		if(request->m_cookieHops)
		{
			flags |= TritonCookieRedirect;
		}
		if(completion)
		{
			flags |= TritonCookieCompletion;
		}
	}
	CheckIfIgnore(load != m_nDocumentLoad || request->m_cookieEpoch != m_cookieEpoch || m_modeChanges ||
		m_fChangingActivation || (owner && revocation != owner->m_scriptRevocation), E_ABORT);
	hr = request->m_cookieSite->AuthorizeCookieRequest(load, request->m_initiatorLoad, request->m_cookieSource,
		request->m_srPost ? L"POST" : L"GET", url, flags);
	CheckIfIgnore(load != m_nDocumentLoad || request->m_cookieEpoch != m_cookieEpoch || m_modeChanges ||
		m_fChangingActivation || (owner && revocation != owner->m_scriptRevocation), E_ABORT);
	if(initial && S_FALSE == hr)
	{
		request->m_cookieSite.Release();
		hr = S_OK;
	}
	else if(S_OK != hr)
	{
		hr = E_ACCESSDENIED;
	}

Cleanup:
	return hr;
}

VOID CTritonControl::AdmitCookies (CTritonDocumentRequest* request, BSTR url, ULONG_PTR load)
{
	TStackRef<CTritonDocument> owner(m_srDocument);
	if(!owner || !load || IsFrameContext() || !IsTritonCookieUrl(url) || owner->IsDesignMode() ||
		m_modeChanges || m_fChangingActivation || !m_srClientSite || request->m_cookieEpoch != m_cookieEpoch)
	{
		return;
	}
	ULONG revocation = owner->m_scriptRevocation;
	TStackRef<ITritonCookieSite> site(request->m_cookieSite);
	if(!site && request->m_srMoniker && request->m_iHistory < 0 && load == m_canvasInputLoad)
	{
		CookieSite(&site);
	}
	if(site && load == m_nDocumentLoad && request->m_cookieEpoch == m_cookieEpoch && revocation == owner->m_scriptRevocation &&
		S_OK == site->AuthorizeCookieDocument(load, request->m_srContent, url) &&
		load == m_nDocumentLoad && m_srDocument == owner && revocation == owner->m_scriptRevocation &&
		request->m_cookieEpoch == m_cookieEpoch && !m_modeChanges && !owner->IsDesignMode() &&
		owner->m_bstrUrl.Length() == SysStringLen(url) && !memcmp(url, static_cast<BSTR>(owner->m_bstrUrl), SysStringByteLen(url)))
	{
		// Same-document fragments change location, never the cookie URL.
		owner->m_cookieUrl.Attach(SysAllocStringLen(url, SysStringLen(url)));
		if(owner->m_cookieUrl)
		{
			owner->m_cookieSite.Attach(site.Detach());
			owner->m_cookieLoad = load;
		}
	}
}

bool CTritonDocument::CookieCurrent () const
{
	return m_cookieLoad && m_cookieSite && !m_fDesignMode && m_pControl && m_pControl->m_srDocument == this &&
		m_pControl->m_srClientSite && !m_pControl->m_modeChanges && !m_pControl->m_fChangingActivation &&
		!m_pControl->IsFrameContext() && READYSTATE_LOADING != m_pControl->m_eDocumentState && AllowScriptDefault();
}

static bool PreferenceChar (WCHAR ch)
{
	return (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') || (ch >= L'0' && ch <= L'9') ||
		L'-' == ch || L'_' == ch || L'.' == ch;
}

// Parse one bounded preference, not a response header. Reconstruct approved
// attributes so Windows never receives an unchecked attribute or delimiter.
static HRESULT Preference (BSTR text, CStackBSTR& name, CStackBSTR& data)
{
	HRESULT hr;
	UINT length = SysStringLen(text);
	UINT i = 0;
	bool secure = false;
	bool path = false;
	CheckIfIgnore(!length || length > 4096 || (L'_' == text[0] && L'_' == text[1]), S_FALSE);
	while(i < length && PreferenceChar(text[i]))
	{
		++i;
	}
	CheckIfIgnore(!i || i > 128 || L'=' != text[i], S_FALSE);
	Check(name.Append(text, i));
	UINT start = ++i;
	while(i < length && L';' != text[i])
	{
		WCHAR ch = text[i++];
		CheckIfIgnore(ch < 33 || ch > 126 || L'"' == ch || L',' == ch || L'\\' == ch, S_FALSE);
	}
	CheckIfIgnore(i == start, S_FALSE);
	Check(data.Append(text + start, i - start));
	while(i < length)
	{
		++i;
		while(i < length && L' ' == text[i])
		{
			++i;
		}
		start = i;
		while(i < length && L';' != text[i])
		{
			++i;
		}
		if(!secure && i - start == StaticLength(L"Secure") && TStrMatchLeftIChecked(text + start, SLP(L"Secure")))
		{
			secure = true;
		}
		else
		{
			CheckIfIgnore(path || i - start < StaticLength(L"Path=/") ||
				!TStrMatchLeftIChecked(text + start, SLP(L"Path=/")), S_FALSE);
			path = true;
			start += StaticLength(L"Path=");
			for(UINT p = start; p < i; ++p)
			{
				CheckIfIgnore(!PreferenceChar(text[p]) && L'/' != text[p], S_FALSE);
			}
			Check(data.Append(SLP(L"; Path=")));
			Check(data.Append(text + start, i - start));
		}
	}
	Check(data.Append(SLP(L"; Secure")));
	CheckIfIgnore(name.Length() + 1 + data.Length() > 4096, S_FALSE);
	hr = S_OK;

Cleanup:
	return hr;
}

HRESULT CTritonDocument::AccessCookies (CookieOperation operation, BSTR assignment, BSTR* result)
{
	HRESULT hr = S_FALSE;
	TStackRef<CTritonDocument> owner(this);
	TStackRef<ITritonCookieSite> site;
	CStackBSTR name;
	CStackBSTR data;
	CStackBSTR url;
	bool entered = false;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	if(m_cookieChecking || !CookieCurrent())
	{
		goto Cleanup;
	}
	m_cookieChecking = true;
	entered = true;
	ULONG_PTR load = m_cookieLoad;
	ULONG_PTR generation = m_pControl->m_nDocumentLoad;
	if(WriteCookie == operation)
	{
		Check(Preference(assignment, name, data));
		if(S_FALSE == hr)
		{
			goto Cleanup;
		}
	}
	Check(url.AppendBSTR(m_cookieUrl));
	site.Set(m_cookieSite);
	if(S_OK != site->AuthorizeCookieAccess(load, url, name) || load != m_cookieLoad || !CookieCurrent() ||
		generation != m_pControl->m_nDocumentLoad)
	{
		hr = S_FALSE;
		goto Cleanup;
	}
	// navigator.cookieEnabled asks only for the current document read grant.
	// An empty store and an unavailable cookie are both compatible with it.
	if(CheckCookiePolicy == operation)
	{
		hr = S_OK;
		goto Cleanup;
	}
	// Authorize the committed address. As in OpenHttpRequest, do not
	// include its client-side fragment in the Windows request path.
	PCWSTR fragment = TStrChr(static_cast<BSTR>(url), L'#');
	if(fragment)
	{
		url[fragment - url] = L'\0';
	}
	if(ReadCookies == operation)
	{
		// Input capacity is in characters. Never retry with an unbounded
		// size or publish a partial pair on a sizing race.
		const DWORD capacity = 32768;
		DWORD size = capacity;
		size_t units;
		data.Attach(SysAllocStringLen(NULL, capacity));
		CheckAlloc(data);
		CheckIfIgnore(!InternetGetCookieExW(url, NULL, data, &size, 0, NULL) ||
			FAILED(StringCchLengthW(data, capacity, &units)) || load != m_cookieLoad || !CookieCurrent() ||
			generation != m_pControl->m_nDocumentLoad, S_FALSE);
		*result = SysAllocStringLen(data, static_cast<UINT>(units));
		CheckAlloc(*result);
		hr = S_OK;
	}
	else
	{
		hr = COOKIE_STATE_ACCEPT == InternetSetCookieExW(url, name, data, 0, 0) ? S_OK : S_FALSE;
	}

Cleanup:
	if(entered)
	{
		m_cookieChecking = false;
	}
	return hr;
}

IFACEMETHODIMP CTritonDocument::get_cookie (BSTR* result)
{
	HRESULT hr;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(AccessCookies(ReadCookies, NULL, result));
	if(!*result)
	{
		*result = SysAllocStringLen(NULL, 0);
		CheckAlloc(*result);
	}
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::put_cookie (BSTR value)
{
	HRESULT hr = AccessCookies(WriteCookie, value, NULL);
	return S_FALSE == hr ? S_OK : hr;
}
