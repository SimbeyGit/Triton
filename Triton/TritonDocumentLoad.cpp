#include <windows.h>
#include <oleauto.h>
#include <ExDispId.h>
#include <shlwapi.h>
#include "TritonControl.h"
#include "TritonAccessibility.h"

#ifndef URL_UNESCAPE_AS_UTF8
#define URL_UNESCAPE_AS_UTF8 0x00040000
#endif

IFACEMETHODIMP CTritonControl::LoadHtml (PCWSTR pcwzHtml, UINT cchHtml, PCWSTR pcwzBaseUrl)
{
	HRESULT hr;
	TStackRef<CTritonDocumentRequest> srRequest;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!pcwzHtml && cchHtml, E_POINTER);
	CheckIf(cchHtml > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	srRequest.Attach(__new CTritonDocumentRequest(CTritonDocumentRequest::Html));
	CheckAlloc(srRequest);
	srRequest->m_bstrText.Attach(SysAllocStringLen(pcwzHtml, cchHtml));
	CheckAlloc(srRequest->m_bstrText);
	if(pcwzBaseUrl && *pcwzBaseUrl)
	{
		srRequest->m_bstrUrl.Attach(SysAllocString(pcwzBaseUrl));
		CheckAlloc(srRequest->m_bstrUrl);
	}
	hr = QueueDocument(srRequest);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::LoadContent (IUnknown* pContent)
{
	if(!pContent)
	{
		return E_POINTER;
	}
	return QueueContent(pContent, NULL, NULL);
}

IFACEMETHODIMP_(VOID) CTritonControl::OnContentQueued (IMoniker* content)
{
	// IPersistMoniker::Load passes this exact interface pointer to
	// QueueContent. Never call back into the moniker to match a request.
	if(m_dwThread == GetCurrentThreadId() && !m_modeChanges && content && m_srPendingDocument &&
		m_srDocument && !m_srDocument->IsDesignMode() && READYSTATE_LOADING == m_eDocumentState &&
		CTritonDocumentRequest::Content == m_srPendingDocument->m_eSource &&
		m_srPendingDocument->m_fLegacyInput && m_srPendingDocument->m_srContent == static_cast<IUnknown*>(content))
	{
		m_canvasInputLoad = m_nDocumentLoad;
	}
}

IFACEMETHODIMP CTritonControl::BeginModeChange ()
{
	HRESULT hr;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	++m_modeChanges;
	++m_cookieEpoch;
	m_canvasInputLoad = 0;
	if(m_srDocument)
	{
		m_srDocument->EndInteractiveSession();
	}
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP_(VOID) CTritonControl::EndModeChange ()
{
	if(m_dwThread == GetCurrentThreadId() && m_modeChanges)
	{
		--m_modeChanges;
	}
}

HRESULT CTritonControl::QueueContent (IUnknown* pContent, IBindCtx* pBindContext, CTritonDocument* pTarget)
{
	HRESULT hr;
	TStackRef<CTritonDocumentRequest> srRequest;
	TStackRef<ITritonContentPolicy> srPolicy;
	ULONG_PTR load = m_nDocumentLoad;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(pTarget && pTarget != static_cast<CTritonDocument*>(m_srDocument), OLE_E_NOCONNECTION);
	srRequest.Attach(__new CTritonDocumentRequest(pContent ? CTritonDocumentRequest::Content : CTritonDocumentRequest::Html));
	CheckAlloc(srRequest);
	srRequest->m_srContent.Set(pContent);
	srRequest->m_srBindContext.Set(pBindContext);
	if(pTarget != m_pBootstrapDocument)
	{
		srRequest->m_srTarget.Set(pTarget);
	}
	srRequest->m_fLegacyInput = NULL != pTarget;
	if(pContent && SUCCEEDED(pContent->QueryInterface(__uuidof(ITritonContentPolicy), reinterpret_cast<PVOID*>(&srPolicy))))
	{
		srRequest->m_fExternalResources = FALSE != srPolicy->AllowsExternalResources();
	}
	CheckIfIgnore(load != m_nDocumentLoad, E_ABORT);
	hr = QueueDocument(srRequest);

Cleanup:
	return hr;
}

static bool IsEmptyNavigationArgument (const VARIANT* pArgument)
{
	return !pArgument || VT_EMPTY == pArgument->vt || (VT_ERROR == pArgument->vt && DISP_E_PARAMNOTFOUND == pArgument->scode);
}

IFACEMETHODIMP CTritonControl::Navigate (BSTR bstrUrl, VARIANT* pvFlags, VARIANT* pvTarget, VARIANT* pvPost, VARIANT* pvHeaders)
{
	HRESULT hr;
	TStackRef<CMemoryStream> srPost;
	CStackBSTR bstrType;
	PCWSTR type = L"application/x-www-form-urlencoded";
	LONG dwFlags = 0;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!bstrUrl || !*bstrUrl || SysStringLen(bstrUrl) != static_cast<UINT>(TStrLenChecked(bstrUrl)), E_INVALIDARG);
	if(!IsEmptyNavigationArgument(pvFlags))
	{
		CheckIf(VT_I4 != pvFlags->vt || (pvFlags->lVal & ~navNoHistory), E_NOTIMPL);
		dwFlags = pvFlags->lVal;
	}
	CheckIf(!IsEmptyNavigationArgument(pvTarget) && VT_BSTR != pvTarget->vt, DISP_E_TYPEMISMATCH);
	if(!IsEmptyNavigationArgument(pvPost))
	{
		CheckIf((VT_ARRAY | VT_UI1) != pvPost->vt || !pvPost->parray || 1 != SafeArrayGetDim(pvPost->parray), DISP_E_TYPEMISMATCH);
		ULONG bytes = pvPost->parray->rgsabound[0].cElements;
		CheckIf(bytes > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		if(!IsEmptyNavigationArgument(pvHeaders))
		{
			CheckIf(VT_BSTR != pvHeaders->vt || !pvHeaders->bstrVal, DISP_E_TYPEMISMATCH);
			const WCHAR prefix[] = L"Content-Type: ";
			CheckIf(!TStrMatchLeftIChecked(pvHeaders->bstrVal, SLP(prefix)), E_NOTIMPL);
			PCWSTR header = pvHeaders->bstrVal + StaticLength(prefix);
			UINT length = SysStringLen(pvHeaders->bstrVal) - StaticLength(prefix);
			if(length >= 2 && L'\r' == header[length - 2] && L'\n' == header[length - 1])
			{
				length -= 2;
			}
			CheckIf(!length || length > 180, E_INVALIDARG);
			for(UINT i = 0; i < length; i++)
			{
				CheckIf(header[i] < L' ' || header[i] > L'~', E_INVALIDARG);
			}
			bstrType.Attach(SysAllocStringLen(header, length));
			CheckAlloc(bstrType);
			type = bstrType;
		}
		srPost.Attach(__new CMemoryStream);
		CheckAlloc(srPost);
		if(bytes)
		{
			PVOID data;
			ULONG written;
			Check(SafeArrayAccessData(pvPost->parray, &data));
			hr = srPost->Write(data, bytes, &written);
			SafeArrayUnaccessData(pvPost->parray);
			Check(hr);
		}
	}
	else
	{
		CheckIf(!IsEmptyNavigationArgument(pvHeaders), E_NOTIMPL);
	}
	hr = QueueTargetNavigation(bstrUrl, IsEmptyNavigationArgument(pvTarget) ? NULL : pvTarget->bstrVal, dwFlags, srPost, type);

Cleanup:
	return hr;
}

HRESULT CTritonControl::QueueNavigation (BSTR bstrUrl, LONG dwFlags, CMemoryStream* pPost, PCWSTR pcwzPostType, PCWSTR target, DWORD kind)
{
	HRESULT hr;
	TStackRef<CTritonDocumentRequest> srRequest;
	CStackBSTR bstrBase;
	CStackBSTR bstrLocation;
	CStackBSTR bstrResolved;
	WCHAR wzUrl[4096];
	DWORD cchUrl = ARRAYSIZE(wzUrl);
	CheckIf(!bstrUrl || !*bstrUrl, E_INVALIDARG);
	if(!UrlIsW(bstrUrl, URLIS_URL))
	{
		CheckIf(!m_srDocument, E_INVALIDARG);
		if('#' == bstrUrl[0])
		{
			Check(m_srDocument->GetUrl(&bstrBase));
		}
		else
		{
			Check(m_srDocument->GetBaseUrl(&bstrBase));
		}
		// A query-only reference must replace the previous query and fragment.
		// Shlwapi can otherwise append it to the fragment of the current page.
		PCWSTR fragment = bstrBase ? TStrChr(static_cast<BSTR>(bstrBase), L'#') : NULL;
		if(fragment)
		{
			bstrBase[fragment - bstrBase] = 0;
		}
		Check(UrlCombineW(bstrBase, bstrUrl, wzUrl, &cchUrl, 0));
		bstrResolved.Attach(SysAllocStringLen(wzUrl, cchUrl));
	}
	else
	{
		bstrResolved.Attach(SysAllocStringLen(bstrUrl, SysStringLen(bstrUrl)));
	}
	CheckAlloc(bstrResolved);
	CheckIf(bstrResolved.Length() >= ARRAYSIZE(wzUrl), HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER));
	CheckIf(pPost && !IsTritonHttpUrl(bstrResolved), INET_E_UNKNOWN_PROTOCOL);
	Check(CheckInlineFrameUrl(bstrResolved));
	CTritonDocumentRequest::Source eSource = CTritonDocumentRequest::Url;
	if(m_srDocument && !pPost)
	{
		Check(m_srDocument->GetUrl(&bstrLocation));
		PCWSTR pwzAnchor = TStrChr(static_cast<BSTR>(bstrResolved), L'#');
		PCWSTR pwzOldAnchor = TStrChr(static_cast<BSTR>(bstrLocation), L'#');
		INT cchLocation = pwzOldAnchor ? static_cast<INT>(pwzOldAnchor - bstrLocation) : static_cast<INT>(bstrLocation.Length());
		if(pwzAnchor && pwzAnchor - bstrResolved == cchLocation &&
			0 == memcmp(static_cast<BSTR>(bstrResolved), static_cast<BSTR>(bstrLocation), (pwzAnchor - bstrResolved) * sizeof(WCHAR)))
		{
			eSource = CTritonDocumentRequest::Fragment;
		}
	}
	srRequest.Attach(__new CTritonDocumentRequest(eSource));
	CheckAlloc(srRequest);
	srRequest->m_cookieKind = kind;
	srRequest->m_fAddHistory = !(dwFlags & navNoHistory);
	srRequest->m_dwFlags = dwFlags;
	srRequest->m_bstrUrl.Attach(bstrResolved.Detach());
	if(target && *target)
	{
		srRequest->m_bstrTargetName.Attach(SysAllocString(target));
		CheckAlloc(srRequest->m_bstrTargetName);
	}
	if(pPost)
	{
		srRequest->m_srPost.Set(pPost);
		srRequest->m_bstrPostType.Attach(SysAllocString(pcwzPostType));
		CheckAlloc(srRequest->m_bstrPostType);
		// History retains the response. Refreshing it must not silently repeat a submission.
		srRequest->m_fReloadUrl = false;
	}
	hr = QueueDocument(srRequest);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::Navigate2 (VARIANT* pvUrl, VARIANT* pvFlags, VARIANT* pvTarget, VARIANT* pvPost, VARIANT* pvHeaders)
{
	HRESULT hr;
	CheckIf(!pvUrl, E_POINTER);
	CheckIf(VT_BSTR != pvUrl->vt, DISP_E_TYPEMISMATCH);
	hr = Navigate(pvUrl->bstrVal, pvFlags, pvTarget, pvPost, pvHeaders);

Cleanup:
	return hr;
}

HRESULT CTritonControl::QueueDocument (CTritonDocumentRequest* pRequest)
{
	HRESULT hr;
	TStackRef<CTritonControl> srThis(this);
	TStackRef<CTritonDocumentRequest> srPrevious;
	ULONG_PTR nLoad = m_nDocumentLoad + 1;
	CheckIf(m_fChangingActivation || !PresentationWindow(), OLE_E_NOT_INPLACEACTIVE);
	if(!nLoad)
	{
		nLoad++;
	}
	Check(PostDocumentLoad(nLoad));
	m_nDocumentLoad = nLoad;
	pRequest->m_cookieEpoch = m_cookieEpoch;
	m_canvasInputLoad = 0;
	m_eDocumentState = READYSTATE_LOADING;
	srPrevious.Attach(m_srPendingDocument.Detach());
	m_srPendingDocument.Set(pRequest);
	CancelPendingLoads();
	if(IsFrameContext() && nLoad == m_nDocumentLoad)
	{
		RetireViewInput();
	}
	hr = S_OK;

Cleanup:
	return hr;
}

VOID CTritonControl::CancelDocumentLoad ()
{
	TStackRef<CTritonDocumentRequest> srPending;
	srPending.Attach(m_srPendingDocument.Detach());
	ULONG_PTR generation = ++m_nDocumentLoad;
	m_canvasInputLoad = 0;
	if(m_srDocument)
	{
		m_srDocument->RevokeScript();
	}
	StopDocumentTimer(0);
	StopDocumentTimer(TRITON_DISCLOSURE_WORK);
	m_eDocumentState = m_srDocument ? READYSTATE_COMPLETE : READYSTATE_UNINITIALIZED;
	CancelPendingLoads();
	if(generation == m_nDocumentLoad)
	{
		RetireViewInput();
	}
	if(generation == m_nDocumentLoad)
	{
		m_highSurrogate = 0;
		m_cancelledFormKey = 0;
		CancelEditorDrop();
	}
	if(generation == m_nDocumentLoad)
	{
		StopTextServices();
	}
}

VOID CTritonControl::FinishViewport ()
{
	TStackRef<CTritonResources> srResources;
	srResources.Attach(m_srViewportResources.Detach());
	if(srResources)
	{
		StopDocumentTimer(TRITON_VIEWPORT_TIMER);
		srResources->Finish();
	}
}

// A user gesture can reopen just one failed image. Reuse viewport work for
// asynchronous completion, generation checks and presentation-only reflow.
VOID CTritonControl::RetryImage (sysint image)
{
	if(!m_srDocument || m_srDocument->IsDesignMode() || m_fChangingActivation || m_fUpdatingViewport ||
		m_srViewportResources || !PresentationWindow() || READYSTATE_COMPLETE != m_eDocumentState)
	{
		return;
	}
	CTritonResources* resources = m_srDocument->GetTextContent()->Resources();
	if(resources && resources->BeginImageRetry(image))
	{
		m_srViewportResources.Set(resources);
		resources->Resume(&m_nDocumentLoad, m_nDocumentLoad);
		RefreshViewport();
	}
}

VOID CTritonControl::RefreshViewport ()
{
	if(m_fChangingActivation || m_fUpdatingViewport || !PresentationWindow() || !m_srDocument || READYSTATE_COMPLETE != m_eDocumentState)
	{
		return;
	}
	CTritonTextContent* content = m_srDocument->GetTextContent();
	const bool retry = m_srViewportResources && m_srViewportResources->RetryingImage();
	if(!retry && !content->HasImageNotices() && !content->HasViewportQueries() && !content->HasPointerRules() && !content->HasWindowlessForms())
	{
		return;
	}
	FLOAT width;
	FLOAT height;
	ReadDocumentViewport(width, height);
	if(!retry && !m_srDocument->NeedsViewport(width, height))
	{
		FinishViewport();
		return;
	}
	TStackRef<CTritonDocument> document(m_srDocument);
	TStackRef<CTritonResources> resources(document->GetTextContent()->Resources());
	ULONG_PTR generation = m_nDocumentLoad;
	if(m_srViewportResources && resources && !resources->ReadyToRetry())
	{
		return;
	}
	m_fUpdatingViewport = true;
	if(resources && !m_srViewportResources)
	{
		if(generation == m_nDocumentLoad)
		{
			m_srViewportResources.Set(resources);
			resources->Resume(&m_nDocumentLoad, generation);
		}
	}
	if(generation == m_nDocumentLoad)
	{
		HRESULT hr = document->UpdateViewport(width, height, &m_nDocumentLoad, generation);
		if(generation == m_nDocumentLoad && E_PENDING == hr && SUCCEEDED(StartDocumentTimer(TRITON_VIEWPORT_TIMER, 30)))
		{
			m_fUpdatingViewport = false;
			return;
		}
		FinishViewport();
		if(S_OK == hr && generation == m_nDocumentLoad)
		{
			m_renderer.InvalidateLayout();
			if(retry)
			{
				document->ValidateDomFocus(-1);
			}
			if(retry || IsFrameContext())
			{
				InvalidatePresentation();
			}
		}
	}
	m_fUpdatingViewport = false;
}

VOID CTritonControl::ProcessDocument (ULONG_PTR nLoad)
{
	HRESULT hr;
	TStackRef<CTritonControl> srThis(this);
	TStackRef<CTritonDocumentRequest> srRequest;
	CStackBSTR bstrUrl;
	CStackBSTR bstrSource;
	if(m_nDocumentLoad != nLoad || !m_srPendingDocument)
	{
		return;
	}

	srRequest.Attach(m_srPendingDocument.Detach());
	Check(srRequest->GetUrl(&bstrUrl));
	CheckIfIgnore(m_nDocumentLoad != nLoad, E_ABORT);
	Check(BeforeDocumentLoad(bstrUrl, srRequest, nLoad));
	CheckIfIgnore(m_nDocumentLoad != nLoad, E_ABORT);
	hr = NotifyContentBootstrap(bstrUrl, srRequest, nLoad);
	if(S_FALSE != hr)
		goto Cleanup;
	if(CTritonDocumentRequest::Fragment == srRequest->m_eSource)
	{
		CheckIf(!m_srDocument, OLE_E_NOCONNECTION);
		Check(m_srDocument->GetSource(&bstrSource));
		hr = CommitDocument(srRequest, bstrUrl, bstrSource, nLoad);
		goto Cleanup;
	}
	// The asynchronous BeforeNavigate2 veto and Canvas blank bootstrap
	// leave the incumbent intact. Only an accepted replacement revokes it.
	if(srRequest->m_cookieKind && CTritonDocumentRequest::Url == srRequest->m_eSource)
	{
		CheckNoTrace(CheckCookieHop(srRequest, bstrUrl, nLoad, false));
		CheckIfIgnore(m_nDocumentLoad != nLoad, E_ABORT);
	}
	if(m_srDocument)
	{
		m_srDocument->RevokeScript();
		CheckIfIgnore(m_nDocumentLoad != nLoad, E_ABORT);
	}
	if(CTritonDocumentRequest::Url == srRequest->m_eSource)
	{
		PCWSTR url = bstrUrl;
		PCWSTR schemeEnd = TStrChr(url, L':');
		bool fHttp = IsTritonHttpUrl(url);
		if(fHttp || (schemeEnd && TStrMatchLeftChecked(schemeEnd, SLP(L"://")) &&
			!TStrMatchLeftIChecked(url, SLP(L"file:")) && !TStrMatchLeftIChecked(url, SLP(L"data:"))))
		{
			Check(StartUrlLoad(srRequest, bstrUrl, nLoad, fHttp));
			goto Cleanup;
		}
	}
	Check(srRequest->ReadSource(bstrUrl, &bstrSource, &m_nDocumentLoad, nLoad));
	hr = CommitDocument(srRequest, bstrUrl, bstrSource, nLoad);

Cleanup:
	if(FAILED(hr))
	{
		FailDocument(bstrUrl, hr, nLoad);
	}
}

HRESULT CTritonControl::NotifyContentBootstrap (BSTR bstrUrl, const CTritonDocumentRequest* pRequest, ULONG_PTR nLoad)
{
	HRESULT hr;
	TStackRef<ITritonContentBootstrap> site;
	TStackRef<CTritonDocument> document;
	CTritonDocument* previous;

	CheckIfIgnore(!m_srDocument || !m_srClientSite || !(pRequest->m_dwFlags & navNoHistory) ||
		0 != lstrcmpiW(bstrUrl, L"about:blank"), S_FALSE);
	CheckIfIgnore(FAILED(m_srClientSite.QueryInterface(&site)) || !site->IsContentBootstrap(), S_FALSE);
	CheckIfIgnore(m_nDocumentLoad != nLoad, E_ABORT);
	m_eDocumentState = READYSTATE_INTERACTIVE;
	NotifyDocumentLoad(DISPID_NAVIGATECOMPLETE2, bstrUrl, nLoad);
	CheckIfIgnore(m_nDocumentLoad != nLoad, E_ABORT);
	// Canvas will perform its normal IPersist load from the completion callback.
	// Keep the current document published and replace it only after the input commits.
	document.Set(m_srDocument);
	previous = m_pBootstrapDocument;
	m_pBootstrapDocument = document;
	m_eDocumentState = READYSTATE_COMPLETE;
	NotifyDocumentLoad(DISPID_DOCUMENTCOMPLETE, bstrUrl, nLoad);
	m_pBootstrapDocument = previous;
	hr = S_OK;

Cleanup:
	return hr;
}

static HRESULT StageDocumentSource (CTritonDocumentRequest* request, BSTR url, BSTR source)
{
	HRESULT hr = S_OK;
	if(!request->m_bstrStagedUrl)
	{
		request->m_bstrStagedSource.Attach(SysAllocStringLen(source, SysStringLen(source)));
		CheckAlloc(request->m_bstrStagedSource);
		request->m_bstrStagedUrl.Attach(SysAllocStringLen(url, SysStringLen(url)));
		CheckAlloc(request->m_bstrStagedUrl);
	}

Cleanup:
	return hr;
}

VOID CTritonControl::ScrollToFragment (BSTR url, ULONG_PTR load)
{
	PCWSTR fragment = url ? TStrChr(url, L'#') : NULL;
	if(!fragment || !m_srDocument || !PresentationWindow() || !m_fFrameScrolling)
	{
		return;
	}
	++fragment;
	TStackRef<CTritonDocument> document(m_srDocument);
	TStackRef<CTritonTextContent> content(document->GetTextContent());
	sysint element = -1;
	if(*fragment)
	{
		CStackBSTR name(fragment, SysStringLen(url) - static_cast<UINT>(fragment - url));
		if(!name || !content)
		{
			return;
		}
		// Try the literal spelling first, then the percent-decoded UTF-8 name.
		element = content->FindAnchor(name);
		if(element < 0 && TStrChr(fragment, L'%'))
		{
			WCHAR decoded[4096];
			DWORD length = ARRAYSIZE(decoded);
			if(S_OK == UrlUnescapeW(name, decoded, &length, URL_UNESCAPE_AS_UTF8))
			{
				name.Attach(SysAllocStringLen(decoded, length));
				if(!name)
				{
					return;
				}
				element = content->FindAnchor(name);
			}
		}
		if(element >= 0)
		{
			if(S_OK != PrepareDocumentLayout(content))
			{
				return;
			}
		}
		else if(0 != lstrcmpiW(name, L"top"))
		{
			return;
		}
	}
	if(m_nDocumentLoad == load && m_srDocument == static_cast<CTritonDocument*>(document) &&
		document->GetTextContent() == content && PresentationWindow())
	{
		if(element < 0)
		{
			m_renderer.ScrollTo(m_hwnd, 0.0f, 0.0f);
		}
		else
		{
			m_renderer.RevealFragment(m_hwnd, content, element);
		}
		if(IsFrameContext())
		{
			InvalidatePresentation();
		}
	}
}

HRESULT CTritonControl::CommitDocument (CTritonDocumentRequest* pRequest, BSTR bstrUrl, BSTR bstrSource, ULONG_PTR nLoad)
{
	HRESULT hr;
	TStackRef<CTritonDocument> srDocument;
	CStackBSTR bstrLocation;
	CheckIfIgnore(m_nDocumentLoad != nLoad, E_ABORT);
	if(CTritonDocumentRequest::Fragment == pRequest->m_eSource)
	{
		CheckIf(!m_srDocument, OLE_E_NOCONNECTION);
		bstrLocation.Attach(SysAllocStringLen(bstrUrl, SysStringLen(bstrUrl)));
		CheckAlloc(bstrLocation);
		Check(UpdateHistory(pRequest, bstrUrl, bstrSource));
		m_srDocument->SetLocation(bstrLocation.Detach());
	}
	else
	{
		if(pRequest->m_srStagedDocument)
		{
			srDocument.Set(pRequest->m_srStagedDocument);
		}
		else
		{
			if(!pRequest->m_srResources)
			{
				CheckIfIgnore(m_nDocumentLoad != nLoad, E_ABORT);
				pRequest->m_srResources.Attach(__new CTritonResources);
				CheckAlloc(pRequest->m_srResources);
				PCWSTR origin = pRequest->m_bstrFallbackBase && m_frameOrigin ? static_cast<BSTR>(m_frameOrigin) : bstrUrl;
				bool fNetwork = IsTritonHttpUrl(origin) &&
					(pRequest->m_fAllowOriginResources || pRequest->m_bstrFallbackBase);
				Check(pRequest->m_srResources->Initialize(origin, fNetwork, &m_nDocumentLoad, nLoad,
					pRequest->m_fExternalResources, pRequest->m_srLanguages));
			}
			FLOAT width;
			FLOAT height;
			ReadDocumentViewport(width, height);
			hr = CTritonDocument::Create(bstrSource, bstrUrl, pRequest->m_fLegacyInput, &srDocument,
				m_serialization, pRequest->m_srResources, pRequest->m_bstrFallbackBase, width, height);
			if(E_PENDING == hr)
			{
				CheckIfIgnore(m_nDocumentLoad != nLoad || !PresentationWindow(), E_ABORT);
				Check(StageDocumentSource(pRequest, bstrUrl, bstrSource));
				Check(StartDocumentTimer(TRITON_URL_TIMER, 15));
				m_srResourceRequest.Set(pRequest);
				goto Cleanup;
			}
			Check(hr);
			pRequest->m_srResources->Finish();
			srDocument->SetMoniker(pRequest->m_srMoniker);
		}
		CheckIfIgnore(m_nDocumentLoad != nLoad, E_ABORT);
		Check(StageInlineFrames(pRequest, srDocument, bstrUrl, nLoad));
		if(S_FALSE == hr)
		{
			Check(StageDocumentSource(pRequest, bstrUrl, bstrSource));
			Check(StartDocumentTimer(TRITON_IFRAME_TIMER, 15));
			m_srFrameRequest.Set(pRequest);
			goto Cleanup;
		}
		if(m_hwnd)
		{
			Check(m_renderer.PrepareContent(m_hwnd, srDocument->GetTextContent()));
		}
		StopTextServices();
		CheckIfIgnore(m_nDocumentLoad != nLoad, E_ABORT);
		Check(UpdateHistory(pRequest, bstrUrl, bstrSource));
		CancelSelectionDrag();
		m_simpleSpace = 0;
		CloseFormPicker();
		DetachInlineFrames(m_srDocument);
		CheckIfIgnore(m_nDocumentLoad != nLoad, E_ABORT);
		if(pRequest->m_srTarget)
		{
			pRequest->m_srTarget->ApplyContent(srDocument);
		}
		else
		{
			TStackRef<CTritonDocument> srPrevious;
			srPrevious.Attach(m_srDocument.Detach());
			if(m_frameDepth)
			{
				srDocument->AdoptInlineWindow(srPrevious);
			}
			srDocument->SetControl(this);
			m_srDocument.Attach(srDocument.Detach());
			if(!m_frameParent)
			{
				m_spellFocus = NULL;
			}
			if(srPrevious)
			{
				srPrevious->SetControl(NULL);
			}
		}
		if(m_nDocumentLoad == nLoad)
		{
			if(IsFrameContext())
			{
				m_renderer.InvalidateLayout();
				m_renderer.DocumentChanged(NULL);
				InvalidatePresentation();
				NotifyAccessibility(TritonAccessibleReload);
			}
			else if(m_hwnd)
			{
				m_renderer.DocumentChanged(m_hwnd);
				ResetEditCaret();
				NotifyAccessibility(TritonAccessibleReload);
			}
		}
	}
	if(pRequest == static_cast<CTritonDocumentRequest*>(m_srFrameRequest))
	{
		StopDocumentTimer(TRITON_IFRAME_TIMER);
		m_srFrameRequest.Release();
	}
	pRequest->m_srStagedDocument.Release();
	CheckIfIgnore(m_nDocumentLoad != nLoad, E_ABORT);
	if(m_fFrameStaged)
	{
		m_eDocumentState = READYSTATE_COMPLETE;
		m_fFrameComplete = true;
		hr = S_OK;
		goto Cleanup;
	}
	m_eDocumentState = READYSTATE_INTERACTIVE;
	if(pRequest->m_cookieSite || (m_canvasInputLoad == nLoad && pRequest->m_srMoniker))
	{
		AdmitCookies(pRequest, bstrUrl, nLoad);
		CheckIfIgnore(m_nDocumentLoad != nLoad, E_ABORT);
	}
	NotifyDocumentLoad(DISPID_NAVIGATECOMPLETE2, bstrUrl, nLoad);
	if(m_nDocumentLoad == nLoad)
	{
		PublishInlineFrames(m_srDocument, nLoad);
	}
	if(m_nDocumentLoad == nLoad && CTritonDocumentRequest::Content == pRequest->m_eSource &&
		!IsFrameContext() && pRequest->m_srContent && pRequest->m_iHistory < 0)
	{
		// Canvas also accepts a plain IStream. Only a persistence load
		// queued by the content bootstrap lacks a target document.
		// The event sink independently excludes internal mode reloads.
		if(!pRequest->m_srMoniker && pRequest->m_fLegacyInput && !pRequest->m_srTarget)
		{
			m_canvasInputLoad = nLoad;
		}
		if(m_canvasInputLoad == nLoad)
		{
			AdmitScript(pRequest->m_srContent, bstrUrl, nLoad);
		}
	}
	if(m_nDocumentLoad == nLoad)
	{
		m_eDocumentState = READYSTATE_COMPLETE;
		if(CTritonDocumentRequest::Content == pRequest->m_eSource)
		{
			OutputDebugStringA("Triton: document content loaded\r\n");
		}
		else
		{
			ScrollToFragment(bstrUrl, nLoad);
		}
	}
	if(m_nDocumentLoad == nLoad)
	{
		NotifyDocumentLoad(DISPID_DOCUMENTCOMPLETE, bstrUrl, nLoad);
		if(m_nDocumentLoad == nLoad)
		{
			StartTextServices();
		}
	}
	hr = S_OK;

Cleanup:
	if(FAILED(hr) && pRequest->m_srStagedDocument)
	{
		DetachInlineFrames(pRequest->m_srStagedDocument);
		pRequest->m_srStagedDocument.Release();
	}
	return hr;
}

VOID CTritonControl::FailDocument (BSTR bstrUrl, HRESULT hr, ULONG_PTR nLoad)
{
	if(m_nDocumentLoad == nLoad)
	{
		m_eDocumentState = m_srDocument ? READYSTATE_COMPLETE : READYSTATE_UNINITIALIZED;
		if(E_ABORT != hr)
		{
			NotifyDocumentError(bstrUrl, hr, nLoad);
		}
	}
}

HRESULT CTritonControl::StartUrlLoad (CTritonDocumentRequest* pRequest, BSTR bstrUrl, ULONG_PTR nLoad, bool fHttp)
{
	HRESULT hr;
	TStackRef<CTritonUrlLoad> srLoad;
	if(fHttp && !pRequest->m_srLanguages)
	{
		Check(CTritonLanguages::Capture(&pRequest->m_srLanguages));
		CheckIfIgnore(m_nDocumentLoad != nLoad, E_ABORT);
	}
	bool cookies = NULL != pRequest->m_cookieSite;
	CheckIfIgnore(cookies && (m_cookieEpoch != pRequest->m_cookieEpoch || m_modeChanges), E_ABORT);
	srLoad.Attach(__new CTritonUrlLoad(pRequest->m_srLanguages, cookies, cookies ? pRequest->m_cookieStart : GetTickCount()));
	CheckAlloc(srLoad);
	pRequest->m_bstrUrl.Attach(SysAllocStringLen(bstrUrl, SysStringLen(bstrUrl)));
	CheckAlloc(pRequest->m_bstrUrl);
	Check(srLoad->Start(bstrUrl, fHttp, 0 != m_frameDepth, pRequest->m_srPost, pRequest->m_bstrPostType));
	CheckIfIgnore(m_nDocumentLoad != nLoad, E_ABORT);
	Check(StartDocumentTimer(TRITON_URL_TIMER, 15));
	m_srUrlRequest.Set(pRequest);
	m_srUrlLoad.Attach(srLoad.Detach());
	m_cbDocumentProgress = 0;
	hr = S_OK;

Cleanup:
	if(srLoad)
	{
		srLoad->Cancel();
	}
	return hr;
}

VOID CTritonControl::PollUrlLoad ()
{
	HRESULT hr;
	TStackRef<CTritonControl> srThis(this);
	TStackRef<CTritonUrlLoad> srLoad;
	TStackRef<CTritonDocumentRequest> srRequest;
	CStackBSTR bstrUrl;
	CStackBSTR bstrSource;
	DWORD dwStatus;
	ULONG_PTR nLoad = m_nDocumentLoad;
	if(!m_srUrlLoad)
	{
		if(m_srResourceRequest && m_srResourceRequest->m_srResources->ReadyToRetry())
		{
			StopDocumentTimer(TRITON_URL_TIMER);
			srRequest.Attach(m_srResourceRequest.Detach());
			hr = CommitDocument(srRequest, srRequest->m_bstrStagedUrl, srRequest->m_bstrStagedSource, nLoad);
			if(FAILED(hr))
			{
				FailDocument(srRequest->m_bstrStagedUrl, hr, nLoad);
			}
		}
		return;
	}
	if(!m_srUrlLoad->IsReady())
	{
		VARIANTARG args[2] = {0};
		args[0].vt = VT_I4;
		args[1].vt = VT_I4;
		args[1].lVal = m_srUrlLoad->GetProgress(&args[0].lVal);
		if(m_cbDocumentProgress != args[1].lVal)
		{
			m_cbDocumentProgress = args[1].lVal;
			m_browserEvents.Fire(DISPID_PROGRESSCHANGE, args, ARRAYSIZE(args), nLoad);
		}
		return;
	}
	StopDocumentTimer(TRITON_URL_TIMER);
	srLoad.Attach(m_srUrlLoad.Detach());
	srRequest.Attach(m_srUrlRequest.Detach());
	Check(srLoad->GetResult(&bstrUrl, &bstrSource, &dwStatus, SniffTritonHtmlCodePage));
	if(srRequest->m_cookieSite)
	{
		bool redirect = S_FALSE == hr;
		CheckNoTrace(CheckCookieHop(srRequest, srRequest->m_bstrUrl, nLoad, true));
		if(redirect)
		{
			CheckIf(++srRequest->m_cookieHops > 10, INET_E_REDIRECT_FAILED);
			if(301 == dwStatus || 302 == dwStatus || 303 == dwStatus)
			{
				srRequest->m_srPost.Release();
				srRequest->m_bstrPostType.Clear();
			}
			CheckNoTrace(CheckCookieHop(srRequest, bstrUrl, nLoad, false));
			hr = StartUrlLoad(srRequest, bstrUrl, nLoad, true);
			goto Cleanup;
		}
	}
	if(dwStatus >= 400)
	{
		CheckIfIgnore(!NotifyDocumentError(bstrUrl, dwStatus, nLoad), E_ABORT);
	}
	hr = CommitDocument(srRequest, bstrUrl, bstrSource, nLoad);

Cleanup:
	srLoad->Cancel();
	if(FAILED(hr))
	{
		FailDocument(bstrUrl ? static_cast<BSTR>(bstrUrl) : static_cast<BSTR>(srRequest->m_bstrUrl), hr, nLoad);
	}
}

VOID CTritonControl::CancelPendingLoads ()
{
	TStackRef<CTritonUrlLoad> srLoad;
	TStackRef<CTritonDocumentRequest> srRequest;
	TStackRef<CTritonDocumentRequest> srResources;
	TStackRef<CTritonDocumentRequest> srFrames;
	TStackRef<CTritonResources> srViewport;
	// Detach all old work before calling the transport or releasing a host-owned object.
	srLoad.Attach(m_srUrlLoad.Detach());
	srRequest.Attach(m_srUrlRequest.Detach());
	srResources.Attach(m_srResourceRequest.Detach());
	srFrames.Attach(m_srFrameRequest.Detach());
	srViewport.Attach(m_srViewportResources.Detach());
	if(srLoad || srResources)
	{
		StopDocumentTimer(TRITON_URL_TIMER);
	}
	if(srFrames)
	{
		StopDocumentTimer(TRITON_IFRAME_TIMER);
	}
	if(srViewport || IsFrameContext())
	{
		StopDocumentTimer(TRITON_VIEWPORT_TIMER);
	}
	if(srViewport)
	{
		srViewport->Finish();
	}
	if(srLoad)
	{
		srLoad->Cancel();
	}
	if(srResources)
	{
		srResources->m_srResources->Finish();
	}
	if(srFrames)
	{
		DetachInlineFrames(srFrames->m_srStagedDocument);
		srFrames->m_srStagedDocument.Release();
	}
}

HRESULT CTritonControl::QueueHistory (sysint iHistory, bool fRefresh)
{
	HRESULT hr;
	TStackRef<CTritonDocumentRequest> srRequest;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(iHistory < 0 || iHistory >= m_aHistory.Length(), OLECMDERR_E_DISABLED);
	CTritonDocumentRequest* pEntry = m_aHistory[iHistory];
	srRequest.Attach(__new CTritonDocumentRequest(fRefresh && pEntry->m_fReloadUrl ?
		CTritonDocumentRequest::Url : CTritonDocumentRequest::Html));
	CheckAlloc(srRequest);
	srRequest->m_iHistory = iHistory;
	if(CTritonDocumentRequest::Url == srRequest->m_eSource)
	{
		srRequest->m_cookieKind = TritonCookieNavigate;
	}
	srRequest->m_fReloadUrl = pEntry->m_fReloadUrl;
	srRequest->m_fAllowOriginResources = pEntry->m_fAllowOriginResources;
	srRequest->m_fLegacyInput = pEntry->m_fLegacyInput;
	srRequest->m_fExternalResources = pEntry->m_fExternalResources;
	srRequest->m_bstrUrl.Attach(SysAllocStringLen(pEntry->m_bstrUrl, pEntry->m_bstrUrl.Length()));
	CheckAlloc(srRequest->m_bstrUrl);
	if(CTritonDocumentRequest::Html == srRequest->m_eSource)
	{
		if(pEntry->m_bstrFallbackBase)
		{
			srRequest->m_bstrFallbackBase.Attach(SysAllocStringLen(pEntry->m_bstrFallbackBase, pEntry->m_bstrFallbackBase.Length()));
			CheckAlloc(srRequest->m_bstrFallbackBase);
		}
		srRequest->m_bstrText.Attach(SysAllocStringLen(pEntry->m_bstrText, pEntry->m_bstrText.Length()));
		CheckAlloc(srRequest->m_bstrText);
	}
	hr = QueueDocument(srRequest);

Cleanup:
	return hr;
}

HRESULT CTritonControl::UpdateHistory (CTritonDocumentRequest* pRequest, BSTR bstrUrl, BSTR bstrSource)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonDocumentRequest> srEntry;
	if(!pRequest->m_fAddHistory)
	{
		goto Cleanup;
	}
	srEntry.Attach(__new CTritonDocumentRequest(CTritonDocumentRequest::Html));
	CheckAlloc(srEntry);
	srEntry->m_bstrUrl.Attach(SysAllocStringLen(bstrUrl, SysStringLen(bstrUrl)));
	CheckAlloc(srEntry->m_bstrUrl);
	srEntry->m_bstrText.Attach(SysAllocStringLen(bstrSource, SysStringLen(bstrSource)));
	CheckAlloc(srEntry->m_bstrText);
	srEntry->m_fReloadUrl = pRequest->m_fReloadUrl;
	srEntry->m_fAllowOriginResources = pRequest->m_fAllowOriginResources;
	srEntry->m_fLegacyInput = pRequest->m_fLegacyInput;
	srEntry->m_fExternalResources = pRequest->m_fExternalResources;
	if(pRequest->m_bstrFallbackBase)
	{
		srEntry->m_bstrFallbackBase.Attach(SysAllocStringLen(pRequest->m_bstrFallbackBase, pRequest->m_bstrFallbackBase.Length()));
		CheckAlloc(srEntry->m_bstrFallbackBase);
	}
	if(pRequest->m_iHistory >= 0 || (pRequest->m_fLegacyInput && m_iHistory >= 0 &&
		0 == lstrcmpW(m_aHistory[m_iHistory]->m_bstrUrl, bstrUrl)))
	{
		if(pRequest->m_iHistory >= 0)
		{
			m_iHistory = pRequest->m_iHistory;
		}
		m_aHistory[m_iHistory]->Release();
		m_aHistory[m_iHistory] = srEntry.Detach();
	}
	else
	{
		Check(m_aHistory.Reserve(1));
		TrimHistory(m_iHistory + 1);
		Check(m_aHistory.Append(srEntry));
		srEntry.Detach();
		if(m_aHistory.Length() > 16)
		{
			CTritonDocumentRequest* pOld;
			m_aHistory.Remove(0, &pOld);
			pOld->Release();
		}
		m_iHistory = m_aHistory.Length() - 1;
	}

Cleanup:
	return hr;
}

VOID CTritonControl::TrimHistory (sysint cKeep)
{
	while(m_aHistory.Length() > cKeep)
	{
		CTritonDocumentRequest* pEntry;
		m_aHistory.Remove(m_aHistory.Length() - 1, &pEntry);
		pEntry->Release();
	}
}

HRESULT CTritonControl::BeforeDocumentLoad (BSTR bstrUrl, CTritonDocumentRequest* pRequest, ULONG_PTR nLoad)
{
	HRESULT hr = S_OK;
	VARIANT_BOOL vfCancel = VARIANT_FALSE;
	VARIANTARG args[7] = {0};
	VARIANT values[5] = {0};
	CStackBSTR headers;
	SAFEARRAY* pPost = NULL;
	if(pRequest->m_srPost)
	{
		headers.Attach(SysAllocString(L"Content-Type: "));
		CheckAlloc(headers);
		Check(headers.AppendBSTR(pRequest->m_bstrPostType));
		Check(headers.Append(SLP(L"\r\n")));
		values[0].vt = VT_BSTR;
		values[0].bstrVal = headers;
		ULONG length = pRequest->m_srPost->DataRemaining();
		pPost = SafeArrayCreateVector(VT_UI1, 0, length);
		CheckAlloc(pPost);
		if(length)
		{
			PVOID data;
			Check(SafeArrayAccessData(pPost, &data));
			CopyMemory(data, pRequest->m_srPost->GetReadPtr(), length);
			SafeArrayUnaccessData(pPost);
		}
		values[1].vt = VT_ARRAY | VT_UI1;
		values[1].parray = pPost;
	}
	values[3].vt = VT_I4;
	values[3].lVal = pRequest->m_dwFlags;
	if(pRequest->m_bstrTargetName)
	{
		values[2].vt = VT_BSTR;
		values[2].bstrVal = pRequest->m_bstrTargetName;
	}
	values[4].vt = VT_BSTR;
	values[4].bstrVal = bstrUrl;
	args[0].vt = VT_BOOL | VT_BYREF;
	args[0].pboolVal = &vfCancel;
	for(UINT i = 0; i < ARRAYSIZE(values); i++)
	{
		args[i + 1].vt = VT_VARIANT | VT_BYREF;
		args[i + 1].pvarVal = &values[i];
	}
	args[6].vt = VT_DISPATCH;
	args[6].pdispVal = static_cast<IWebBrowser2*>(this);
	hr = FireNavigationEvent(DISPID_BEFORENAVIGATE2, args, ARRAYSIZE(args), nLoad) && VARIANT_FALSE == vfCancel ? S_OK : E_ABORT;

Cleanup:
	if(pPost)
	{
		SafeArrayDestroy(pPost);
	}
	return hr;
}

VOID CTritonControl::NotifyDocumentLoad (DISPID dispid, BSTR bstrUrl, ULONG_PTR nLoad)
{
	VARIANTARG args[2] = {0};
	VARIANT url = {0};
	url.vt = VT_BSTR;
	url.bstrVal = bstrUrl;
	args[0].vt = VT_VARIANT | VT_BYREF;
	args[0].pvarVal = &url;
	args[1].vt = VT_DISPATCH;
	args[1].pdispVal = static_cast<IWebBrowser2*>(this);
	FireNavigationEvent(dispid, args, ARRAYSIZE(args), nLoad);
}

bool CTritonControl::NotifyDocumentError (BSTR bstrUrl, LONG nStatus, ULONG_PTR nLoad)
{
	VARIANT_BOOL vfCancel = VARIANT_FALSE;
	VARIANTARG args[5] = {0};
	VARIANT values[3] = {0};
	values[0].vt = VT_I4;
	values[0].lVal = nStatus;
	values[1].vt = VT_BSTR;
	values[2].vt = VT_BSTR;
	values[2].bstrVal = bstrUrl;
	args[0].vt = VT_BOOL | VT_BYREF;
	args[0].pboolVal = &vfCancel;
	for(UINT i = 0; i < ARRAYSIZE(values); i++)
	{
		args[i + 1].vt = VT_VARIANT | VT_BYREF;
		args[i + 1].pvarVal = &values[i];
	}
	args[4].vt = VT_DISPATCH;
	args[4].pdispVal = static_cast<IWebBrowser2*>(this);
	return FireNavigationEvent(DISPID_NAVIGATEERROR, args, ARRAYSIZE(args), nLoad) && VARIANT_FALSE == vfCancel;
}
