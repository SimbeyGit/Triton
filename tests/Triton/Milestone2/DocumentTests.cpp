#include <windows.h>
#include <commctrl.h>
#include <exdisp.h>
#include <exdispid.h>
#include <docobj.h>
#include <mshtml.h>
#include <shlwapi.h>
#include <stdio.h>
#include "shared/library/core/BaseUnknown.h"
#include "shared/library/util/StackBSTR.h"
#include "Triton/TritonFactory.h"
#include "Triton/TritonFrameAbi.h"
#include "Published/TritonHost.h"

#define VerifyLoad(condition) \
	if(!(condition)) \
	{ \
		wprintf(L"FAIL document test at line %d: %hs\n", __LINE__, #condition); \
		hr = E_FAIL; \
		goto Cleanup; \
	}

class CDocumentEvents : public CBaseUnknown, public IDispatch
{
public:
	DISPID m_rgEvents[32];
	TStackRef<IWebBrowser2> m_completedChildren[8];
	UINT m_childCount;
	UINT m_cEvents;
	bool m_fValid;
	bool m_fCancel;
	DWORD m_cbPost;
	bool m_fPostHeader;
	bool m_fAllowChildren;
	bool m_fTopComplete;
	HRESULT m_hrError;
	IWebBrowser2* m_pBrowser;
	ITritonDocumentLoader* m_pReplace;

	CDocumentEvents (IWebBrowser2* pBrowser) : m_pBrowser(pBrowser)
	{
		Reset();
	}

	IMP_BASE_UNKNOWN

	BEGIN_UNK_MAP
		UNK_INTERFACE(IDispatch)
		*ppvObj = NULL;
	END_UNK_MAP

	VOID Reset ()
	{
		for(UINT i = 0; i < ARRAYSIZE(m_completedChildren); i++)
		{
			m_completedChildren[i].Release();
		}
		m_childCount = 0;
		m_cEvents = 0;
		m_fValid = true;
		m_fCancel = false;
		m_cbPost = 0;
		m_fPostHeader = false;
		m_fAllowChildren = false;
		m_fTopComplete = false;
		m_hrError = S_OK;
		m_pReplace = NULL;
	}

	IFACEMETHODIMP GetTypeInfoCount (UINT* pcCount)
	{
		*pcCount = 0;
		return S_OK;
	}

	IFACEMETHODIMP GetTypeInfo (UINT, LCID, ITypeInfo** ppInfo)
	{
		*ppInfo = NULL;
		return DISP_E_BADINDEX;
	}

	IFACEMETHODIMP GetIDsOfNames (REFIID, LPOLESTR*, UINT, LCID, DISPID*)
	{
		return DISP_E_UNKNOWNNAME;
	}

	IFACEMETHODIMP Invoke (DISPID dispid, REFIID, LCID, WORD, DISPPARAMS* pParams, VARIANT*, EXCEPINFO*, UINT*)
	{
		UINT cArgs;
		switch(dispid)
		{
		case DISPID_BEFORENAVIGATE2:
			cArgs = 7;
			break;
		case DISPID_NAVIGATEERROR:
			cArgs = 5;
			break;
		case DISPID_DOCUMENTCOMPLETE:
		case DISPID_NAVIGATECOMPLETE2:
			cArgs = 2;
			break;
		default:
			return S_OK;
		}
		if(m_cEvents == ARRAYSIZE(m_rgEvents) || cArgs != pParams->cArgs ||
			VT_DISPATCH != pParams->rgvarg[cArgs - 1].vt || !pParams->rgvarg[cArgs - 1].pdispVal ||
			(VT_VARIANT | VT_BYREF) != pParams->rgvarg[cArgs - 2].vt || VT_BSTR != pParams->rgvarg[cArgs - 2].pvarVal->vt)
		{
			m_fValid = false;
			return E_FAIL;
		}
		IDispatch* source = pParams->rgvarg[cArgs - 1].pdispVal;
		bool fTop = static_cast<IDispatch*>(m_pBrowser) == source;
		if(!fTop && !m_fAllowChildren)
		{
			m_fValid = false;
			return E_FAIL;
		}
		m_rgEvents[m_cEvents++] = dispid;
		if(DISPID_BEFORENAVIGATE2 == dispid && (VT_VARIANT | VT_BYREF) == pParams->rgvarg[2].vt &&
			(VT_ARRAY | VT_UI1) == pParams->rgvarg[2].pvarVal->vt)
		{
			m_cbPost = pParams->rgvarg[2].pvarVal->parray->rgsabound[0].cElements;
			const VARIANTARG& headers = pParams->rgvarg[1];
			m_fPostHeader = (VT_VARIANT | VT_BYREF) == headers.vt && VT_BSTR == headers.pvarVal->vt &&
				TStrMatchLeftIChecked(headers.pvarVal->bstrVal, SLP(L"Content-Type: "));
		}
		if(DISPID_BEFORENAVIGATE2 == dispid && m_fCancel)
		{
			if((VT_BOOL | VT_BYREF) != pParams->rgvarg[0].vt)
			{
				m_fValid = false;
				return E_FAIL;
			}
			*pParams->rgvarg[0].pboolVal = VARIANT_TRUE;
		}
		else if(DISPID_NAVIGATEERROR == dispid)
		{
			m_hrError = pParams->rgvarg[1].pvarVal->lVal;
		}
		else if(DISPID_NAVIGATECOMPLETE2 == dispid && m_pReplace)
		{
			ITritonDocumentLoader* pLoader = m_pReplace;
			m_pReplace = NULL;
			m_fValid = SUCCEEDED(pLoader->LoadHtml(SLP(L"<title>replacement</title>"), L"file:///new.html"));
		}
		else if(DISPID_DOCUMENTCOMPLETE == dispid)
		{
			READYSTATE eState;
			VARIANT_BOOL vfBusy;
			VARIANT_BOOL vfTop;
			TStackRef<IDispatch> srDocument;
			TStackRef<IWebBrowser2> browser;
			m_fValid = m_fValid && SUCCEEDED(source->QueryInterface(&browser)) &&
				SUCCEEDED(browser->get_Busy(&vfBusy)) && VARIANT_FALSE == vfBusy &&
				SUCCEEDED(browser->get_TopLevelContainer(&vfTop)) && (fTop ? VARIANT_TRUE : VARIANT_FALSE) == vfTop &&
				SUCCEEDED(browser->get_ReadyState(&eState)) && READYSTATE_COMPLETE == eState &&
				SUCCEEDED(browser->get_Document(&srDocument)) && srDocument;
			if(fTop)
			{
				m_fTopComplete = true;
			}
			else if(m_childCount < ARRAYSIZE(m_completedChildren) && !m_fTopComplete)
			{
				m_completedChildren[m_childCount++].Set(browser);
			}
			else
			{
				m_fValid = false;
			}
		}
		return S_OK;
	}
};

class CChunkedInput : public CBaseUnknown, public ISequentialStream, public ITritonContentPolicy
{
private:
	const CHAR* m_pcszBytes;
	ULONG m_cbRemaining;
	bool m_fFail;
	bool m_fRead;
	IWebBrowser2* m_pBrowser;
	IDispatch* m_pPrevious;
	bool m_fAllowExternal;

public:
	CChunkedInput (PCSTR pcszBytes, ULONG cbBytes, bool fFail, IWebBrowser2* pBrowser,
		IDispatch* pPrevious, bool fAllowExternal = false) :
		m_pcszBytes(pcszBytes), m_cbRemaining(cbBytes), m_fFail(fFail), m_fRead(false), m_pBrowser(pBrowser),
		m_pPrevious(pPrevious), m_fAllowExternal(fAllowExternal)
	{
	}

	IMP_BASE_UNKNOWN

	BEGIN_UNK_MAP
		UNK_INTERFACE(ISequentialStream)
		UNK_INTERFACE(ITritonContentPolicy)
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHODIMP_(BOOL) AllowsExternalResources ()
	{
		return m_fAllowExternal;
	}

	IFACEMETHODIMP Read (PVOID pv, ULONG cb, ULONG* pcbRead)
	{
		HRESULT hr;
		TStackRef<IDispatch> srDocument;
		ULONG cbChunk = min(2UL, min(cb, m_cbRemaining));
		*pcbRead = 0;
		Check(m_pBrowser->get_Document(&srDocument));
		CheckIf(!(srDocument == m_pPrevious), E_UNEXPECTED);
		CheckIf(m_fRead && m_fFail, STG_E_READFAULT);
		CopyMemory(pv, m_pcszBytes, cbChunk);
		m_pcszBytes += cbChunk;
		m_cbRemaining -= cbChunk;
		m_fRead = true;
		*pcbRead = cbChunk;
		hr = cbChunk ? S_OK : S_FALSE;

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP Write (const void*, ULONG, ULONG*)
	{
		return E_NOTIMPL;
	}
};

static VOID PumpControl ()
{
	MSG msg;
	while(PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
	{
		DispatchMessageW(&msg);
	}
}

static bool PumpFor (IWebBrowser2* pBrowser, DWORD dwWait, bool fWaitForIdle)
{
	DWORD dwStart = GetTickCount();
	do
	{
		VARIANT_BOOL vfBusy;
		PumpControl();
		if(fWaitForIdle && SUCCEEDED(pBrowser->get_Busy(&vfBusy)) && VARIANT_FALSE == vfBusy)
		{
			return true;
		}
		MsgWaitForMultipleObjects(0, NULL, FALSE, 10, QS_ALLINPUT);
	} while(GetTickCount() - dwStart < dwWait);
	return !fWaitForIdle;
}

static HRESULT TestDocumentWrite (IWebBrowser2* pBrowser, CDocumentEvents* pEvents)
{
	HRESULT hr;
	TStackRef<IDispatch> srDocument;
	TStackRef<IDispatch> srCurrent;
	TStackRef<IHTMLDocument2> srHtml;
	TStackRef<IDispatch> srWindow;
	SAFEARRAY* pValues = SafeArrayCreateVector(VT_VARIANT, 0, 1);
	VARIANT arg = {VT_BSTR};
	VARIANT empty = {0};
	LONG iValue = 0;
	CStackBSTR bstrTitle;
	CheckAlloc(pValues);
	Check(pBrowser->get_Document(&srDocument));
	Check(srDocument.QueryInterface(&srHtml));
	pEvents->Reset();
	Check(srHtml->open(NULL, empty, empty, empty, &srWindow));
	arg.bstrVal = SysAllocString(L"<title>buffered");
	CheckAlloc(arg.bstrVal);
	Check(SafeArrayPutElement(pValues, &iValue, &arg));
	Check(srHtml->write(pValues));
	VariantClear(&arg);
	arg.vt = VT_BSTR;
	arg.bstrVal = SysAllocString(L" write</title>");
	CheckAlloc(arg.bstrVal);
	Check(SafeArrayPutElement(pValues, &iValue, &arg));
	Check(srHtml->writeln(pValues));
	PumpControl();
	VerifyLoad(0 == pEvents->m_cEvents);
	Check(srHtml->close());
	PumpControl();
	Check(pBrowser->get_Document(&srCurrent));
	VerifyLoad(3 == pEvents->m_cEvents && srCurrent == static_cast<IDispatch*>(srDocument));
	Check(srHtml->get_title(&bstrTitle));
	VerifyLoad(0 == lstrcmpW(bstrTitle, L"buffered write"));
	hr = S_OK;

Cleanup:
	VariantClear(&arg);
	if(pValues)
	{
		SafeArrayDestroy(pValues);
	}
	return hr;
}

static HRESULT TestDocumentOverflow (IOleObject* control, ITritonDocumentLoader* loader, CDocumentEvents* events)
{
	HRESULT hr;
	TStackRef<IOleWindow> window;
	HWND hwnd;
	SCROLLINFO horizontal = {sizeof(horizontal), SIF_ALL};
	SCROLLINFO vertical = {sizeof(vertical), SIF_ALL};
	events->Reset();
	Check(control->QueryInterface(&window));
	Check(window->GetWindow(&hwnd));
	Check(loader->LoadHtml(SLP(L"<!doctype html><div style='position:absolute;left:820px;top:680px;"
		L"width:20px;height:20px'>Overflow</div>"), NULL));
	PumpControl();
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	VerifyLoad(GetScrollInfo(hwnd, SB_HORZ, &horizontal) && horizontal.nMax >= 840 && horizontal.nPage < 840);
	VerifyLoad(GetScrollInfo(hwnd, SB_VERT, &vertical) && vertical.nMax >= 700 && vertical.nPage < 700);
	VerifyLoad((GetWindowLongPtrW(hwnd, GWL_STYLE) & (WS_HSCROLL | WS_VSCROLL)) == (WS_HSCROLL | WS_VSCROLL));
	SendMessageW(hwnd, WM_HSCROLL, SB_PAGEDOWN, 0);
	SendMessageW(hwnd, WM_VSCROLL, SB_PAGEDOWN, 0);
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	VerifyLoad(GetScrollInfo(hwnd, SB_HORZ, &horizontal) && horizontal.nPos > 0);
	VerifyLoad(GetScrollInfo(hwnd, SB_VERT, &vertical) && vertical.nPos > 0);
	events->Reset();
	Check(loader->LoadHtml(SLP(L"<!doctype html><div style='position:absolute;width:80px;height:60px;overflow:hidden'>"
		L"<div style='width:1000px;height:1000px'>Clipped overflow</div></div>"), NULL));
	PumpControl();
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	VerifyLoad(!(GetWindowLongPtrW(hwnd, GWL_STYLE) & (WS_HSCROLL | WS_VSCROLL)));
	wprintf(L"PASS document scrollbars for positioned HTML overflow and clipped content\n");

Cleanup:
	return hr;
}

static HRESULT TestTransportCancellation (IWebBrowser2* browser, CDocumentEvents* events, PCWSTR base)
{
	HRESULT hr;
	TStackRef<IDispatch> previous;
	TStackRef<IDispatch> current;
	CStackBSTR url;
	CStackBSTR title;
	WCHAR address[512];
	VARIANT_BOOL busy;
	const PCWSTR routes[] = {L"/phase-stalled-headers", L"/phase-stalled-body", L"/phase-stalled-resource",
		L"/phase-stalled-frame"};

	Check(browser->get_Document(&previous));
	for(UINT i = 0; i < 12; i++)
	{
		url.Attach(SysAllocStringLen(address, wsprintfW(address, L"%ls%ls", base, routes[i % ARRAYSIZE(routes)])));
		CheckAlloc(url);
		events->Reset();
		Check(browser->Navigate(url, NULL, NULL, NULL, NULL));
		VerifyLoad(PumpFor(browser, 170, false));
		Check(browser->get_Busy(&busy));
		VerifyLoad(VARIANT_TRUE == busy && 1 == events->m_cEvents);
		Check(browser->Stop());
		Check(browser->get_Busy(&busy));
		Check(browser->get_Document(&current));
		VerifyLoad(VARIANT_FALSE == busy && current == static_cast<IDispatch*>(previous));
		current.Release();
	}
	url.Attach(SysAllocStringLen(address, wsprintfW(address, L"%ls/phase-after-stop", base)));
	CheckAlloc(url);
	events->Reset();
	Check(browser->Navigate(url, NULL, NULL, NULL, NULL));
	VerifyLoad(PumpFor(browser, 1500, true));
	Check(browser->get_LocationName(&title));
	VerifyLoad(0 == lstrcmpW(title, L"after stop") && 3 == events->m_cEvents &&
		DISPID_DOCUMENTCOMPLETE == events->m_rgEvents[2]);
	wprintf(L"PASS Stop cancels stalled headers, bodies, stylesheet loads and child documents without exhausting HTTP workers\n");
	hr = S_OK;

Cleanup:
	return hr;
}

static HRESULT TestHttpNavigation (IWebBrowser2* pBrowser, CDocumentEvents* pEvents, PCWSTR pcwzBase)
{
	HRESULT hr;
	WCHAR wzUrl[512];
	TStackRef<IDispatch> srPrevious;
	TStackRef<IDispatch> srCurrent;
	TStackRef<ITritonDocument> srSnapshot;
	CStackBSTR bstrUrl;
	CStackBSTR bstrValue;
	VARIANT_BOOL vfBusy;
	Check(pBrowser->get_Document(&srPrevious));
	wsprintfW(wzUrl, L"%ls/redirect", pcwzBase);
	bstrUrl.Attach(SysAllocString(wzUrl));
	CheckAlloc(bstrUrl);
	pEvents->Reset();
	Check(pBrowser->Navigate(bstrUrl, NULL, NULL, NULL, NULL));
	VerifyLoad(PumpFor(pBrowser, 120, false));
	Check(pBrowser->get_Busy(&vfBusy));
	Check(pBrowser->get_Document(&srCurrent));
	VerifyLoad(VARIANT_TRUE == vfBusy && pEvents->m_cEvents == 1 && srCurrent == static_cast<IDispatch*>(srPrevious));
	srCurrent.Release();
	VerifyLoad(PumpFor(pBrowser, 6000, true));
	VerifyLoad(pEvents->m_fValid && 3 == pEvents->m_cEvents && DISPID_DOCUMENTCOMPLETE == pEvents->m_rgEvents[2]);
	Check(pBrowser->get_LocationName(&bstrValue));
	VerifyLoad(0 == lstrcmpW(bstrValue, L"\x0416"));
	bstrValue.Clear();
	Check(pBrowser->get_LocationURL(&bstrValue));
	wsprintfW(wzUrl, L"%ls/delayed/final", pcwzBase);
	VerifyLoad(0 == lstrcmpW(bstrValue, wzUrl));
	bstrValue.Clear();
	Check(pBrowser->get_Document(&srCurrent));
	Check(srCurrent.QueryInterface(&srSnapshot));
	Check(srSnapshot->GetBaseUrl(&bstrValue));
	wsprintfW(wzUrl, L"%ls/asset/", pcwzBase);
	VerifyLoad(0 == lstrcmpW(bstrValue, wzUrl));
	bstrValue.Clear();
	srCurrent.Release();

	pEvents->Reset();
	bstrUrl.Attach(SysAllocString(L"../missing"));
	CheckAlloc(bstrUrl);
	Check(pBrowser->Navigate(bstrUrl, NULL, NULL, NULL, NULL));
	VerifyLoad(PumpFor(pBrowser, 6000, true));
	VerifyLoad(pEvents->m_fValid && 4 == pEvents->m_cEvents && DISPID_NAVIGATEERROR == pEvents->m_rgEvents[1] &&
		404 == pEvents->m_hrError && DISPID_DOCUMENTCOMPLETE == pEvents->m_rgEvents[3]);
	Check(pBrowser->get_LocationName(&bstrValue));
	VerifyLoad(0 == lstrcmpW(bstrValue, L"not found"));
	bstrValue.Clear();

	pEvents->Reset();
	Check(pBrowser->GoBack());
	PumpControl();
	Check(pBrowser->get_LocationName(&bstrValue));
	VerifyLoad(0 == lstrcmpW(bstrValue, L"\x0416") && 3 == pEvents->m_cEvents);
	bstrValue.Clear();
	pEvents->Reset();
	Check(pBrowser->GoForward());
	PumpControl();
	Check(pBrowser->get_LocationName(&bstrValue));
	VerifyLoad(0 == lstrcmpW(bstrValue, L"not found") && 3 == pEvents->m_cEvents);
	bstrValue.Clear();

	wsprintfW(wzUrl, L"%ls/delayed/final", pcwzBase);
	bstrUrl.Attach(SysAllocString(wzUrl));
	CheckAlloc(bstrUrl);
	pEvents->Reset();
	Check(pBrowser->Navigate(bstrUrl, NULL, NULL, NULL, NULL));
	VerifyLoad(PumpFor(pBrowser, 120, false));
	Check(pBrowser->Stop());
	VerifyLoad(PumpFor(pBrowser, 700, false));
	VerifyLoad(1 == pEvents->m_cEvents);
	Check(pBrowser->get_LocationName(&bstrValue));
	VerifyLoad(0 == lstrcmpW(bstrValue, L"not found"));
	bstrValue.Clear();
	pEvents->Reset();
	Check(pBrowser->Refresh());
	VerifyLoad(PumpFor(pBrowser, 6000, true));
	VerifyLoad(4 == pEvents->m_cEvents && 404 == pEvents->m_hrError);

	srPrevious.Release();
	Check(pBrowser->get_Document(&srPrevious));
	wsprintfW(wzUrl, L"%ls/phase-short-body", pcwzBase);
	bstrUrl.Attach(SysAllocString(wzUrl));
	CheckAlloc(bstrUrl);
	pEvents->Reset();
	Check(pBrowser->Navigate(bstrUrl, NULL, NULL, NULL, NULL));
	VerifyLoad(PumpFor(pBrowser, 6000, true));
	VerifyLoad(pEvents->m_fValid && 2 == pEvents->m_cEvents && DISPID_NAVIGATEERROR == pEvents->m_rgEvents[1] &&
		FAILED(pEvents->m_hrError));
	Check(pBrowser->get_Document(&srCurrent));
	VerifyLoad(srCurrent == static_cast<IDispatch*>(srPrevious));
	srCurrent.Release();
	wprintf(L"PASS a short HTTP body reports NavigateError and leaves the old document committed\n");
	const PCWSTR limits[] = {L"/phase-oversized-header", L"/phase-oversized-body"};
	for(UINT i = 0; i < ARRAYSIZE(limits); i++)
	{
		wsprintfW(wzUrl, L"%ls%ls", pcwzBase, limits[i]);
		bstrUrl.Attach(SysAllocString(wzUrl));
		CheckAlloc(bstrUrl);
		pEvents->Reset();
		Check(pBrowser->Navigate(bstrUrl, NULL, NULL, NULL, NULL));
		VerifyLoad(PumpFor(pBrowser, 6000, true));
		VerifyLoad(pEvents->m_fValid && 2 == pEvents->m_cEvents && DISPID_NAVIGATEERROR == pEvents->m_rgEvents[1] &&
			HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) == pEvents->m_hrError);
		Check(pBrowser->get_Document(&srCurrent));
		VerifyLoad(srCurrent == static_cast<IDispatch*>(srPrevious));
		srCurrent.Release();
	}
	wprintf(L"PASS declared and streamed HTTP overflow leave the old document committed\n");

	{
		TStackRef<IHTMLDocument3> srHtml;
		TStackRef<IHTMLElement> srElement;
		TStackRef<IHTMLElement2> srElement2;
		TStackRef<IHTMLCurrentStyle> srStyle;
		CStackBSTR id(L"ready");
		CStackBSTR paint;
		wsprintfW(wzUrl, L"%ls/phase-resource", pcwzBase);
		bstrUrl.Attach(SysAllocString(wzUrl));
		CheckAlloc(bstrUrl);
		pEvents->Reset();
		Check(pBrowser->Navigate(bstrUrl, NULL, NULL, NULL, NULL));
		VerifyLoad(PumpFor(pBrowser, 150, false));
		Check(pBrowser->get_Busy(&vfBusy));
		VerifyLoad(VARIANT_TRUE == vfBusy && 1 == pEvents->m_cEvents);
		Check(pBrowser->get_LocationName(&bstrValue));
		VerifyLoad(0 == lstrcmpW(bstrValue, L"not found"));
		VerifyLoad(PumpFor(pBrowser, 9000, true));
		VerifyLoad(pEvents->m_fValid && 3 == pEvents->m_cEvents && DISPID_DOCUMENTCOMPLETE == pEvents->m_rgEvents[2]);
		Check(pBrowser->get_Document(&srCurrent));
		Check(srCurrent.QueryInterface(&srHtml));
		Check(srHtml->getElementById(id, &srElement));
		VerifyLoad(srElement);
		Check(srElement.QueryInterface(&srElement2));
		Check(srElement2->get_currentStyle(&srStyle));
		VARIANT value;
		VariantInit(&value);
		HRESULT read = srStyle->get_color(&value);
		if(SUCCEEDED(read) && VT_BSTR == value.vt)
		{
			paint.Attach(value.bstrVal);
			value.vt = VT_EMPTY;
		}
		VariantClear(&value);
		Check(read);
		VerifyLoad(paint && 0 == lstrcmpiW(paint, L"#154075"));
	}
	wprintf(L"PASS initial resource graph gates commitment and cascades imported CSS before DocumentComplete\n");
	wprintf(L"PASS delayed HTTP commit, status document, redirect URL/base, header charset, history, refresh and Stop\n");
	hr = S_OK;

Cleanup:
	return hr;
}

// The hidden OLE host can observe the notice (64 CSS pixels tall) being
// replaced by the decoded PNG (80 pixels) without sampling the desktop.
static HRESULT ImageBounds (HWND child, IHTMLElement2* image, RECT& box)
{
	HRESULT hr;
	TStackRef<IHTMLRect> rect;
	// Retry completion invalidates the viewport. Hidden windows need an explicit paint.
	SendMessageW(child, WM_PAINT, 0, 0);
	Check(image->getBoundingClientRect(&rect));
	Check(rect->get_left(&box.left));
	Check(rect->get_top(&box.top));
	Check(rect->get_right(&box.right));
	Check(rect->get_bottom(&box.bottom));

Cleanup:
	return hr;
}

static HRESULT TestImageLimits (IOleObject* control, IWebBrowser2* browser, CDocumentEvents* events, PCWSTR base)
{
	HRESULT hr;
	enum Action { Denied, Automatic, Click, DragThenClick, Enter, Space, Blocked };
	static const struct
	{
		PCWSTR name;
		Action action;
		PCSTR prefix;
		PCSTR suffix;
	} cases[] =
	{
		{L"denied", Denied, "", ""},
		{L"automatic", Automatic, "", ""},
		// Rejection at the 8 MiB stylesheet limit must not prevent loading the same URL as an image.
		{L"shared", Automatic, "<link rel=stylesheet href='shared'>", ""},
		{L"linked", DragThenClick, "<a href='#end'>", "</a><div style='height:1200px'></div><p id=end>End</p>"},
		{L"stream", Click, "", ""},
		{L"enter", Enter, "", ""},
		{L"space", Space, "", ""},
		{L"file", Blocked, "", ""},
		{L"axis", Blocked, "", ""},
		{L"pixels", Blocked, "", ""},
		{L"document", Blocked, "<img src='retained'><br>", ""}
	};
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IOleWindow> window;
	HWND child;
	CStackBSTR id(L"test");
	CheckAlloc(id);
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&window));
	Check(window->GetWindow(&child));
	HDC dc = GetDC(child);
	VerifyLoad(dc);
	int dpi = GetDeviceCaps(dc, LOGPIXELSX);
	ReleaseDC(child, dc);

	for(UINT i = 0; i < ARRAYSIZE(cases); i++)
	{
		const Action action = cases[i].action;
		TStackRef<IDispatch> dispatch;
		TStackRef<IHTMLDocument3> dom;
		TStackRef<IHTMLElement> element;
		TStackRef<IHTMLElement2> image;
		RECT box;
		TStackRef<IDispatch> previous;
		TStackRef<CChunkedInput> input;
		CHAR html[1024];
		int length = wsprintfA(html, "<!doctype html><base href='%S/image-limit/'><style>body{margin:0}</style>"
			"%s<img id=test src='%S'>%s", base, cases[i].prefix, cases[i].name, cases[i].suffix);
		Check(browser->get_Document(&previous));
		input.Attach(__new CChunkedInput(html, length, false, browser, previous, Denied != action));
		CheckAlloc(input);
		events->Reset();
		Check(loader->LoadContent(input.StaticCast<ISequentialStream>()));
		VerifyLoad(PumpFor(browser, 9000, true));
		VerifyLoad(events->m_fValid && 3 == events->m_cEvents);
		Check(browser->get_Document(&dispatch));
		Check(dispatch.QueryInterface(&dom));
		Check(dom->getElementById(id, &element));
		VerifyLoad(element);
		if(Denied == action)
		{
			// The document loaded. The server independently checks for zero image requests.
			continue;
		}
		Check(element.QueryInterface(&image));
		Check(ImageBounds(child, image, box));
		// Fractional line positions can round the enclosing rectangle out by one pixel.
		if(Automatic == action)
		{
			VerifyLoad(abs(box.bottom - box.top - 80) <= 1);
			wprintf(L"PASS image limit %ls\n", cases[i].name);
			continue;
		}
		VerifyLoad(abs(box.bottom - box.top - 64) <= 1);

		if(Enter == action || Space == action)
		{
			const UINT key = Enter == action ? VK_RETURN : VK_SPACE;
			SendMessageW(child, WM_KEYDOWN, VK_TAB, 1);
			SendMessageW(child, WM_KEYUP, VK_TAB, 0xc0000001);
			SendMessageW(child, WM_KEYDOWN, key, 1);
			SendMessageW(child, WM_KEYUP, key, 0xc0000001);
		}
		else
		{
			LPARAM point = MAKELPARAM(MulDiv(box.left + 16, dpi, 96), MulDiv(box.top + 16, dpi, 96));
			if(DragThenClick == action)
			{
				SendMessageW(child, WM_LBUTTONDOWN, MK_LBUTTON, point);
				SendMessageW(child, WM_MOUSEMOVE, MK_LBUTTON, point + 80);
				SendMessageW(child, WM_LBUTTONUP, 0, point);
				PumpFor(browser, 250, false);
				Check(ImageBounds(child, image, box));
				VerifyLoad(abs(box.bottom - box.top - 64) <= 1);
			}
			SendMessageW(child, WM_LBUTTONDOWN, MK_LBUTTON, point);
			SendMessageW(child, WM_LBUTTONUP, 0, point);
		}

		if(Blocked == action)
		{
			PumpFor(browser, 250, false);
			Check(ImageBounds(child, image, box));
			VerifyLoad(abs(box.bottom - box.top - 64) <= 1);
		}
		else
		{
			DWORD start = GetTickCount();
			do
			{
				PumpFor(browser, 30, false);
				Check(ImageBounds(child, image, box));
			} while(abs(box.bottom - box.top - 64) <= 1 && GetTickCount() - start < 9000);
			VerifyLoad(abs(box.bottom - box.top - 80) <= 1);
		}
		VerifyLoad(3 == events->m_cEvents);
		wprintf(L"PASS image limit %ls\n", cases[i].name);
	}

Cleanup:
	return hr;
}

static HRESULT TestForms (IOleObject* pControl, IWebBrowser2* pBrowser, ITritonDocumentLoader* pLoader,
	CDocumentEvents* pEvents, PCWSTR pcwzBase)
{
	HRESULT hr;
	const WCHAR html[] = L"<!doctype html><title>forms</title>"
		L"<label for=case style='position:absolute;left:0;top:100px'>Check</label>"
		L"<form id=demo action='/form-get?old=1#result'>"
		L"<input id=message name=message required minlength=3>"
		L"<input type=hidden name=__charset__ value=wrong>"
		L"<fieldset disabled><input name=discard value=bad></fieldset>"
		L"<input id=case type=checkbox name=checked checked><input type=checkbox name=unchecked>"
		L"<select id=choice name=choice><option value=a>A</option><option value=b>B</option></select>"
		L"<textarea name=note>one\ntwo</textarea>"
		L"<button name=send value=yes>Send</button></form><input form=demo name=extra value=external>"
		L"<input id=number form=demo type=number min=1 max=5 step=2 value=3>"
		L"<input id=email form=demo type=email multiple value='one@example.test,two@example.test'>"
		L"<input id=url form=demo type=url value='https://example.test/'>"
		L"<input id=appointment form=demo type=date required min=2026-06-01 max=2026-06-20 step=2 value=2026-06-03 "
		L"style='position:absolute;top:140px;left:0'>"
		L"<input id=radio-one type=radio name=local checked style='position:absolute;left:125px;top:140px'>"
		L"<input id=radio-two type=radio name=local style='position:absolute;left:145px;top:140px'>";
	const WCHAR post[] = L"<!doctype html><title>post form</title><form method=post action='/form-post'>"
		L"<input name=message value='&#1046; + &#128512;'><input name=dup value=one><input name=dup value=two></form>";
	TStackRef<IOleWindow> srWindow;
	TStackRef<IDispatch> srDocument;
	TStackRef<IHTMLDocument2> srHtml;
	TStackRef<IHTMLDocument3> srDom;
	TStackRef<IHTMLElementCollection> srForms;
	TStackRef<IHTMLElementCollection> srElements;
	TStackRef<IDispatch> srDispatch;
	TStackRef<IHTMLFormElement> srForm;
	TStackRef<IHTMLInputElement> srInput;
	TStackRef<IHTMLInputElement> srNumber, srEmail, srUrl;
	TStackRef<IHTMLElement> message, number, email, url;
	TStackRef<IHTMLElement2> messageFocus, numberFocus;
	TStackRef<IHTMLInputElement> srDate;
	TStackRef<IHTMLElement2> dateFocus;
	TStackRef<IHTMLSelectElement> srSelect;
	TStackRef<IHTMLElement> checkbox;
	TStackRef<IHTMLElement> radioOne;
	TStackRef<IHTMLElement> radioTwo;
	TStackRef<IHTMLElement2> radioFocus;
	TStackRef<IHTMLInputElement> srCheckbox;
	TStackRef<IHTMLInputElement> firstRadio;
	TStackRef<IHTMLInputElement> secondRadio;
	CStackBSTR bstrValue;
	CStackBSTR bstrName;
	VARIANT name = {VT_BSTR};
	VARIANT index = {VT_I4};
	VARIANT empty = {0};
	WCHAR base[512];
	HWND hwnd;
	VARIANT_BOOL checked;
	CStackBSTR invalidDate(L"2026-06-04");
	CStackBSTR validDate(L"2026-06-05");
	LONG length;
	LONG selected;
	wsprintfW(base, L"%ls/forms", pcwzBase);
	pEvents->Reset();
	Check(pControl->QueryInterface(IID_IOleWindow, reinterpret_cast<PVOID*>(&srWindow)));
	Check(srWindow->GetWindow(&hwnd));
	Check(pLoader->LoadHtml(SLP(html), base));
	VerifyLoad(PumpFor(pBrowser, 6000, true));
	Check(pBrowser->get_Document(&srDocument));
	Check(srDocument.QueryInterface(&srHtml));
	Check(srDocument.QueryInterface(&srDom));
	Check(srHtml->get_forms(&srForms));
	Check(srForms->get_length(&length));
	VerifyLoad(1 == length);
	Check(srForms->item(index, empty, &srDispatch));
	Check(srDispatch.QueryInterface(&srForm));
	srDispatch.Release();
	Check(srForm->get_elements(&srDispatch));
	Check(srDispatch.QueryInterface(&srElements));
	srDispatch.Release();
	Check(srElements->get_length(&length));
	VerifyLoad(13 == length);
	bstrName.Attach(SysAllocString(L"message"));
	CheckAlloc(bstrName);
	name.bstrVal = bstrName;
	Check(srElements->item(name, index, &srDispatch));
	Check(srDispatch.QueryInterface(&srInput));
	srDispatch.Release();
	bstrName.Attach(SysAllocString(L"choice"));
	CheckAlloc(bstrName);
	name.bstrVal = bstrName;
	Check(srElements->item(name, index, &srDispatch));
	Check(srDispatch.QueryInterface(&srSelect));
	srDispatch.Release();
	bstrName.Attach(SysAllocString(L"appointment"));
	CheckAlloc(bstrName);
	name.bstrVal = bstrName;
	Check(srElements->item(name, index, &srDispatch));
	Check(srDispatch.QueryInterface(&srDate));
	Check(srDispatch.QueryInterface(&dateFocus));
	srDispatch.Release();
	Check(srSelect->get_selectedIndex(&selected));
	VerifyLoad(0 == selected);
	Check(srSelect->put_selectedIndex(1));
	Check(srForm->reset());
	Check(srSelect->get_selectedIndex(&selected));
	VerifyLoad(0 == selected);
	Check(srSelect->put_selectedIndex(1));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	VerifyLoad(!GetDlgItem(hwnd, 1) && !GetDlgItem(hwnd, 7) && !GetDlgItem(hwnd, 10) &&
		!GetDlgItem(hwnd, 11) && !GetDlgItem(hwnd, 12));
	Check(srDom->getElementById(CStackBSTR(L"message"), &message));
	Check(message.QueryInterface(&messageFocus));
	Check(srDom->getElementById(CStackBSTR(L"number"), &number));
	Check(number.QueryInterface(&numberFocus));
	Check(number.QueryInterface(&srNumber));
	Check(srDom->getElementById(CStackBSTR(L"email"), &email));
	Check(email.QueryInterface(&srEmail));
	Check(srDom->getElementById(CStackBSTR(L"url"), &url));
	Check(url.QueryInterface(&srUrl));
	Check(srDom->getElementById(CStackBSTR(L"case"), &checkbox));
	Check(checkbox.QueryInterface(&srCheckbox));
	Check(srCheckbox->get_checked(&checked));
	VerifyLoad(VARIANT_TRUE == checked);
	VerifyLoad(!GetWindow(hwnd, GW_CHILD));
	Check(srDom->getElementById(CStackBSTR(L"radio-one"), &radioOne));
	Check(radioOne.QueryInterface(&radioFocus));
	Check(radioOne.QueryInterface(&firstRadio));
	Check(srDom->getElementById(CStackBSTR(L"radio-two"), &radioTwo));
	Check(radioTwo.QueryInterface(&secondRadio));
	Check(srDate->get_value(&bstrValue));
	VerifyLoad(0 == lstrcmpW(bstrValue, L"2026-06-03"));
	bstrValue.Clear();
	Check(radioFocus->focus());
	VerifyLoad(GetFocus() == hwnd);
	SendMessageW(hwnd, WM_KEYDOWN, VK_RIGHT, 0);
	Check(firstRadio->get_checked(&checked));
	VerifyLoad(VARIANT_FALSE == checked);
	Check(secondRadio->get_checked(&checked));
	VerifyLoad(VARIANT_TRUE == checked);
	Check(messageFocus->focus());
	VerifyLoad(0 != (SendMessageW(hwnd, WM_GETDLGCODE, VK_TAB, 0) & DLGC_WANTTAB));
	SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(4, 108));
	SendMessageW(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(4, 108));
	Check(srCheckbox->get_checked(&checked));
	VerifyLoad(VARIANT_FALSE == checked);
	SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(4, 108));
	SendMessageW(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(4, 108));
	Check(srCheckbox->get_checked(&checked));
	VerifyLoad(VARIANT_TRUE == checked);
	pEvents->Reset();
	Check(messageFocus->focus());
	SendMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0);
	PumpControl();
	VerifyLoad(0 == pEvents->m_cEvents);
	SendMessageW(hwnd, WM_CHAR, L'x', 0);
	SendMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0);
	PumpControl();
	VerifyLoad(0 == pEvents->m_cEvents);
	Check(srInput->put_value(CStackBSTR(L"\x0416 + \xd83d\xde00")));
	Check(srInput->get_value(&bstrValue));
	VerifyLoad(0 == lstrcmpW(bstrValue, L"\x0416 + \xd83d\xde00"));
	bstrValue.Clear();
	Check(numberFocus->focus());
	SendMessageW(hwnd, WM_KEYDOWN, VK_UP, 0);
	SendMessageW(hwnd, WM_KEYDOWN, VK_UP, 0);
	Check(srNumber->get_value(&bstrValue));
	VerifyLoad(0 == lstrcmpW(bstrValue, L"5"));
	bstrValue.Clear();
	SendMessageW(hwnd, WM_KEYDOWN, VK_DOWN, 0);
	Check(srNumber->get_value(&bstrValue));
	VerifyLoad(0 == lstrcmpW(bstrValue, L"3"));
	bstrValue.Clear();
	Check(srNumber->put_value(CStackBSTR(L"4")));
	SendMessageW(hwnd, WM_KEYDOWN, VK_DOWN, 0);
	Check(srNumber->get_value(&bstrValue));
	VerifyLoad(0 == lstrcmpW(bstrValue, L"3"));
	bstrValue.Clear();
	wprintf(L"PASS windowless number input steps from aligned and unaligned values and honors the maximum\n");
	Check(srNumber->put_value(CStackBSTR(L"4")));
	Check(messageFocus->focus());
	SendMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0);
	PumpControl();
	VerifyLoad(0 == pEvents->m_cEvents);
	Check(srNumber->put_value(CStackBSTR(L"3")));
	Check(srEmail->put_value(CStackBSTR(L"malformed@")));
	Check(messageFocus->focus());
	SendMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0);
	PumpControl();
	VerifyLoad(0 == pEvents->m_cEvents);
	Check(srEmail->put_value(CStackBSTR(L"one@example.test,two@example.test")));
	Check(srUrl->put_value(CStackBSTR(L"not a URL")));
	Check(messageFocus->focus());
	SendMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0);
	PumpControl();
	VerifyLoad(0 == pEvents->m_cEvents);
	Check(srUrl->put_value(CStackBSTR(L"https://example.test/")));
	Check(srDate->put_value(invalidDate));
	Check(messageFocus->focus());
	SendMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0);
	PumpControl();
	VerifyLoad(0 == pEvents->m_cEvents);
	Check(srDate->put_value(CStackBSTR(L"2026-06-03")));
	Check(dateFocus->focus());
	SendMessageW(hwnd, WM_KEYDOWN, VK_F4, 0);
	SendMessageW(hwnd, WM_KEYDOWN, VK_RIGHT, 0);
	SendMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0);
	Check(srDate->get_value(&bstrValue));
	VerifyLoad(0 == lstrcmpW(bstrValue, L"2026-06-03"));
	bstrValue.Clear();
	SendMessageW(hwnd, WM_KEYDOWN, VK_RIGHT, 0);
	SendMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0);
	Check(srDate->get_value(&bstrValue));
	VerifyLoad(0 == lstrcmpW(bstrValue, validDate));
	bstrValue.Clear();
	wprintf(L"PASS windowless calendar value and step constraint, label clicks and radio arrow-key navigation\n");
	Check(messageFocus->focus());
	SendMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0);
	VerifyLoad(PumpFor(pBrowser, 6000, true));
	Check(pBrowser->get_LocationName(&bstrValue));
	VerifyLoad(0 == lstrcmpW(bstrValue, L"form-get-ok"));
	VerifyLoad(pEvents->m_fValid && 3 == pEvents->m_cEvents && !pEvents->m_cbPost);
	bstrValue.Clear();
	Check(pBrowser->get_LocationURL(&bstrValue));
	VerifyLoad(TStrChr(static_cast<PCWSTR>(bstrValue), L'#') && !wcsstr(bstrValue, L"old=1"));
	bstrValue.Clear();

	srForm.Release();
	srForms.Release();
	srHtml.Release();
	srDocument.Release();
	pEvents->Reset();
	Check(pLoader->LoadHtml(SLP(post), base));
	VerifyLoad(PumpFor(pBrowser, 6000, true));
	Check(pBrowser->get_Document(&srDocument));
	Check(srDocument.QueryInterface(&srHtml));
	Check(srHtml->get_forms(&srForms));
	Check(srForms->item(index, empty, &srDispatch));
	Check(srDispatch.QueryInterface(&srForm));
	pEvents->Reset();
	pEvents->m_fCancel = true;
	Check(srForm->submit());
	PumpControl();
	VerifyLoad(pEvents->m_fValid && 1 == pEvents->m_cEvents && pEvents->m_cbPost && pEvents->m_fPostHeader);
	pEvents->Reset();
	Check(srForm->submit());
	VerifyLoad(PumpFor(pBrowser, 6000, true));
	VerifyLoad(pEvents->m_fValid && 3 == pEvents->m_cEvents && pEvents->m_cbPost && pEvents->m_fPostHeader);
	Check(pBrowser->get_LocationName(&bstrValue));
	VerifyLoad(0 == lstrcmpW(bstrValue, L"form-post-ok"));
	bstrValue.Clear();
	const WCHAR* types[] = {L"multipart/form-data", L"text/plain", L"application/x-www-form-urlencoded", L"application/x-www-form-urlencoded"};
	const WCHAR* routes[] = {L"/form-multipart", L"/form-plain", L"/form-redirect", L"/form-preserve"};
	const WCHAR* titles[] = {L"form-multipart-ok", L"form-plain-ok", L"form-redirect-ok", L"form-preserved-ok"};
	for(UINT i = 0; i < ARRAYSIZE(types); i++)
	{
		WCHAR document[512];
		wsprintfW(document, L"<!doctype html><form method=post enctype='%ls' action='%ls'>"
			L"<input name=message value='&#1046; + &#128512;'>%ls</form>", types[i], routes[i],
			0 == i ? L"<input type=file name=attachment value='ignored.txt'>" : L"");
		srForm.Release();
		srDispatch.Release();
		srForms.Release();
		srHtml.Release();
		srDocument.Release();
		pEvents->Reset();
		Check(pLoader->LoadHtml(document, TStrLenChecked(document), base));
		VerifyLoad(PumpFor(pBrowser, 6000, true));
		Check(pBrowser->get_Document(&srDocument));
		Check(srDocument.QueryInterface(&srHtml));
		Check(srHtml->get_forms(&srForms));
		Check(srForms->item(index, empty, &srDispatch));
		Check(srDispatch.QueryInterface(&srForm));
		pEvents->Reset();
		Check(srForm->submit());
		VerifyLoad(PumpFor(pBrowser, 6000, true));
		Check(pBrowser->get_LocationName(&bstrValue));
		VerifyLoad(0 == lstrcmpW(bstrValue, titles[i]));
		bstrValue.Clear();
	}
	wprintf(L"PASS native forms, labels, DOM values, reset, validation, GET/POST serialization, UTF-8 markers, cancellation and redirects\n");

Cleanup:
	return hr;
}

static HRESULT TestInlineFrames (IOleObject* control, IWebBrowser2* browser, ITritonDocumentLoader* loader,
	CDocumentEvents* events, PCWSTR base)
{
	HRESULT hr;
	CStackBSTR url;
	CStackBSTR paneId(L"pane-id");
	CStackBSTR paneName(L"pane");
	CStackBSTR postedTitle;
	CStackBSTR title;
	CStackBSTR source;
	TStackRef<IOleWindow> hostWindow;
	TStackRef<IOleWindow> paneOle;
	TStackRef<IWebBrowser2> paneBrowser;
	TStackRef<IDispatch> oldDocument;
	TStackRef<IDispatch> topDispatch;
	TStackRef<IDispatch> formDispatch;
	TStackRef<IHTMLDocument2> top;
	TStackRef<IHTMLDocument2> child;
	TStackRef<IHTMLDocument2> nestedDocument;
	TStackRef<IHTMLDocument2> replacement;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IHTMLDocument3> childDom;
	TStackRef<IHTMLElementCollection> childInputs;
	TStackRef<IHTMLElement> childInput;
	TStackRef<IHTMLElement2> childGeometry;
	TStackRef<IHTMLRect> inputRect;
	TStackRef<IHTMLWindow2> topWindow;
	TStackRef<IHTMLWindow2> childWindow;
	TStackRef<IHTMLWindow2> sameWindow;
	TStackRef<IHTMLWindow2> nestedWindow;
	TStackRef<IHTMLWindow4> window4;
	TStackRef<IHTMLElement> element;
	TStackRef<IHTMLFrameBase> frame;
	TStackRef<IHTMLFrameBase> owner;
	TStackRef<IHTMLFrameBase2> frame2;
	TStackRef<IHTMLIFrameElement> iframe;
	TStackRef<IHTMLIFrameElement2> dimensions;
	TStackRef<IHTMLIFrameElement3> iframe3;
	TStackRef<ITypeInfo> frameType;
	TStackRef<ITypeInfo> extendedFrameType;
	TStackRef<ITypeLib> typeLibrary;
	TStackRef<IUnknown> ownerIdentity;
	TStackRef<IUnknown> frameIdentity;
	TStackRef<IHTMLFramesCollection2> frames;
	TStackRef<IHTMLElementCollection> forms;
	TStackRef<IHTMLFormElement> form;
	VARIANT key = {VT_BSTR};
	VARIANT result = {0};
	VARIANT first = {VT_I4};
	VARIANT empty = {0};
	VARIANT newWidth = {VT_I4};
	UINT typeIndex;
	DISPID putId = DISPID_PROPERTYPUT;
	DISPPARAMS putArgs = {&newWidth, &putId, 1, 1};
	DISPPARAMS noArgs = {0};
	CStackBSTR editMode(SLP(L"On"));
	HWND hwnd;
	HWND paneHwnd = NULL;
	LONG inputX, inputY;
	LONG count;
	VARIANT_BOOL busy;
	WCHAR address[512];
	wsprintfW(address, L"%ls/iframe-top", base);
	url.Attach(SysAllocString(address));
	CheckAlloc(url);
	Check(browser->get_Document(&oldDocument));
	events->Reset();
	events->m_fAllowChildren = true;
	Check(browser->Navigate(url, NULL, NULL, NULL, NULL));
	VerifyLoad(PumpFor(browser, 170, false));
	Check(browser->get_Busy(&busy));
	Check(browser->get_Document(&topDispatch));
	VerifyLoad(VARIANT_TRUE == busy && topDispatch == static_cast<IDispatch*>(oldDocument) && !events->m_fTopComplete);
	topDispatch.Release();
	VerifyLoad(PumpFor(browser, 6000, true));
	VerifyLoad(events->m_fValid && events->m_fTopComplete && 3 == events->m_childCount);
	paneBrowser = events->m_completedChildren[1];
	Check(browser->get_Document(&topDispatch));
	Check(topDispatch.QueryInterface(&top));
	Check(topDispatch.QueryInterface(&dom));
	Check(top->get_parentWindow(&topWindow));
	Check(top->get_frames(&frames));
	Check(frames->get_length(&count));
	VerifyLoad(2 == count);
	Check(dom->getElementById(paneId, &element));
	Check(element.QueryInterface(&frame));
	Check(element.QueryInterface(&frame2));
	Check(element.QueryInterface(&iframe));
	Check(element.QueryInterface(&dimensions));
	Check(element.QueryInterface(&iframe3));
	Check(element->GetTypeInfo(0, LOCALE_USER_DEFAULT, &frameType));
	Check(frameType->GetContainingTypeLib(&typeLibrary, &typeIndex));
	Check(typeLibrary->GetTypeInfoOfGuid(__uuidof(IHTMLIFrameElement3), &extendedFrameType));
	Check(frame2->get_contentWindow(&childWindow));
	VerifyLoad(childWindow);
	key.bstrVal = paneName;
	Check(frames->item(&key, &result));
	VerifyLoad(VT_DISPATCH == result.vt && static_cast<IDispatch*>(childWindow) == result.pdispVal);
	VariantClear(&result);
	Check(childWindow->get_document(&child));
	Check(childWindow->get_name(&title));
	VerifyLoad(0 == lstrcmpW(title, paneName));
	title.Clear();
	Check(iframe3->get_contentDocument(&formDispatch));
	VerifyLoad(static_cast<IDispatch*>(child) == static_cast<IDispatch*>(formDispatch));
	formDispatch.Release();
	Check(element->Invoke(DISPID_IHTMLIFRAMEELEMENT3_CONTENTDOCUMENT, IID_NULL, LOCALE_USER_DEFAULT,
		DISPATCH_PROPERTYGET, &noArgs, &result, NULL, NULL));
	VerifyLoad(VT_DISPATCH == result.vt && result.pdispVal == static_cast<IDispatch*>(child));
	VariantClear(&result);
	Check(child->get_title(&title));
	VerifyLoad(0 == lstrcmpW(title, L"iframe-pane"));
	title.Clear();
	Check(paneBrowser->get_Document(&formDispatch));
	VerifyLoad(static_cast<IDispatch*>(child) == static_cast<IDispatch*>(formDispatch));
	formDispatch.Release();
	Check(childWindow->get_parent(&sameWindow));
	VerifyLoad(sameWindow == static_cast<IHTMLWindow2*>(topWindow));
	sameWindow.Release();
	Check(childWindow.QueryInterface(&window4));
	Check(window4->get_frameElement(&owner));
	Check(owner.QueryInterface(&ownerIdentity));
	Check(frame.QueryInterface(&frameIdentity));
	VerifyLoad(ownerIdentity == static_cast<IUnknown*>(frameIdentity));
	Check(childWindow->item(&first, &result));
	VerifyLoad(VT_DISPATCH == result.vt && result.pdispVal);
	Check(result.pdispVal->QueryInterface(&nestedWindow));
	VariantClear(&result);
	Check(nestedWindow->get_top(&sameWindow));
	VerifyLoad(sameWindow == static_cast<IHTMLWindow2*>(topWindow));
	sameWindow.Release();
	Check(nestedWindow->get_document(&nestedDocument));
	Check(nestedDocument->get_title(&title));
	VerifyLoad(0 == lstrcmpW(title, L"nested-srcdoc"));
	title.Clear();
	Check(control->QueryInterface(&hostWindow));
	Check(paneBrowser.QueryInterface(&paneOle));
	Check(hostWindow->GetWindow(&hwnd));
	VerifyLoad(OLE_E_NOT_INPLACEACTIVE == paneOle->GetWindow(&paneHwnd) && !paneHwnd);
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Check(child.QueryInterface(&childDom));
	Check(childDom->getElementsByTagName(CStackBSTR(L"input"), &childInputs));
	Check(childInputs->item(first, empty, &formDispatch));
	Check(formDispatch.QueryInterface(&childInput));
	formDispatch.Release();
	Check(childInput.QueryInterface(&childGeometry));
	Check(childGeometry->getBoundingClientRect(&inputRect));
	Check(inputRect->get_left(&inputX));
	Check(inputRect->get_top(&inputY));
	VerifyLoad(inputX >= 0 && inputY >= 0);

	events->Reset();
	events->m_fAllowChildren = true;
	SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(4, 8));
	SendMessageW(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(4, 8));
	VerifyLoad(PumpFor(paneBrowser, 6000, true));
	Check(childWindow->get_document(&replacement));
	VerifyLoad(!(replacement == static_cast<IHTMLDocument2*>(child)) && events->m_childCount == 1 && !events->m_fTopComplete);
	Check(replacement->get_title(&title));
	VerifyLoad(0 == lstrcmpW(title, L"iframe-link"));
	title.Clear();
	Check(frame2->get_contentWindow(&sameWindow));
	VerifyLoad(sameWindow == static_cast<IHTMLWindow2*>(childWindow));

	Check(top->get_forms(&forms));
	Check(forms->item(first, empty, &formDispatch));
	Check(formDispatch.QueryInterface(&form));
	events->Reset();
	events->m_fAllowChildren = true;
	events->m_fCancel = true;
	Check(form->submit());
	VerifyLoad(PumpFor(paneBrowser, 6000, true));
	VerifyLoad(events->m_fValid && 1 == events->m_cEvents && 0 == events->m_childCount && !events->m_fTopComplete);
	events->Reset();
	events->m_fAllowChildren = true;
	Check(form->submit());
	VerifyLoad(PumpFor(paneBrowser, 6000, true));
	VerifyLoad(events->m_fValid && 1 == events->m_childCount && !events->m_fTopComplete && events->m_cbPost && events->m_fPostHeader);
	replacement.Release();
	Check(childWindow->get_document(&replacement));
	Check(replacement->get_title(&postedTitle));
	VerifyLoad(0 == lstrcmpW(postedTitle, L"iframe-post-ok"));
	events->Reset();
	events->m_fAllowChildren = true;
	Check(paneBrowser->GoBack());
	VerifyLoad(PumpFor(paneBrowser, 6000, true));
	replacement.Release();
	Check(childWindow->get_document(&replacement));
	Check(replacement->get_title(&title));
	VerifyLoad(0 == lstrcmpW(title, L"iframe-link") && events->m_childCount == 1 && !events->m_fTopComplete);
	title.Clear();
	events->Reset();
	events->m_fAllowChildren = true;
	Check(paneBrowser->GoForward());
	VerifyLoad(PumpFor(paneBrowser, 6000, true));
	replacement.Release();
	Check(childWindow->get_document(&replacement));
	Check(replacement->get_title(&title));
	VerifyLoad(0 == lstrcmpW(title, L"iframe-post-ok") && events->m_childCount == 1 && !events->m_fTopComplete);
	title.Clear();
	oldDocument.Release();
	Check(browser->get_Document(&oldDocument));
	VerifyLoad(topDispatch == static_cast<IDispatch*>(oldDocument));

	Check(top->put_designMode(editMode));
	newWidth.lVal = 176;
	Check(element->Invoke(DISPID_IHTMLIFRAMEELEMENT2_WIDTH, IID_NULL, LOCALE_USER_DEFAULT,
		DISPATCH_PROPERTYPUT, &putArgs, NULL, NULL, NULL));
	Check(dimensions->get_width(&result));
	VerifyLoad(VT_BSTR == result.vt && 0 == lstrcmpW(result.bstrVal, L"176"));
	VariantClear(&result);
	newWidth.lVal = 106;
	Check(dimensions->put_height(newWidth));
	Check(dimensions->get_height(&result));
	VerifyLoad(VT_BSTR == result.vt && 0 == lstrcmpW(result.bstrVal, L"106"));
	VariantClear(&result);
	sameWindow.Release();
	Check(frame2->get_contentWindow(&sameWindow));
	VerifyLoad(sameWindow == static_cast<IHTMLWindow2*>(childWindow));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	paneOle.Release();
	Check(paneBrowser.QueryInterface(&paneOle));
	VerifyLoad(OLE_E_NOT_INPLACEACTIVE == paneOle->GetWindow(&paneHwnd) && !paneHwnd);
	wprintf(L"PASS embedded iframe automation metadata, late-bound contentDocument and dimension edits preserve child identity\n");

	events->Reset();
	Check(loader->LoadHtml(SLP(L"<html><frameset rows='50%,50%'><frame src='/legacy-fetch'><noframes>Fallback</noframes></frameset></html>"), base));
	VerifyLoad(PumpFor(browser, 6000, true));
	VerifyLoad(events->m_fValid && events->m_fTopComplete && 0 == events->m_childCount && !IsWindow(paneHwnd));
	topDispatch.Release();
	Check(browser->get_Document(&topDispatch));
	dom.Release();
	Check(topDispatch.QueryInterface(&dom));
	element.Release();
	Check(dom->get_documentElement(&element));
	Check(element->get_outerHTML(&source));
	VerifyLoad(wcsstr(source, L"<frameset") && wcsstr(source, L"<frame src=\"/legacy-fetch\">") &&
		wcsstr(source, L"<noframes>Fallback</noframes>") && !wcsstr(source, L"</frame>"));
	wprintf(L"PASS nested iframe loading, windowless layout, COM identities, child-first completion, named links and forms, per-frame Back/Forward, frameset serialization\n");

Cleanup:
	VariantClear(&result);
	return hr;
}

static HRESULT TestHostInterfaces (IOleObject* control, IDispatch* document, BSTR expected)
{
	HRESULT hr;
	TStackRef<ITritonDocumentLifecycle> lifecycle;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IOleCommandTarget> target;
	CStackBSTR root;
	CStackBSTR source;
	OLECMD commands[] =
	{
		{TritonDialogInsert, 0},
		{TritonDialogEdit, 0},
		{TritonDialogDelete, 0},
		{TritonDialogExport, 0}
	};

	Check(control->QueryInterface(IID_PPV_ARGS(&lifecycle)));
	Check(document->QueryInterface(IID_PPV_ARGS(&authored)));
	Check(authored->CopyAuthoredMarkup(&root, &source));
	VerifyLoad(S_OK == hr && root.Length() && source.Length() == SysStringLen(expected));
	VerifyLoad(!memcmp(static_cast<BSTR>(source), expected, SysStringByteLen(expected)));
	Check(document->QueryInterface(IID_PPV_ARGS(&target)));
	Check(target->QueryStatus(&CGID_TritonDialogAuthoring, ARRAYSIZE(commands), commands, NULL));
	for(UINT i = 0; i < ARRAYSIZE(commands); ++i)
	{
		VerifyLoad(OLECMDF_SUPPORTED == commands[i].cmdf);
	}
	Check(lifecycle->BeginModeChange());
	lifecycle->EndModeChange();
	wprintf(L"PASS document lifecycle, authored markup and dialog command discovery in normal mode\n");

Cleanup:
	return hr;
}

HRESULT TestDocumentLoading (IOleObject* pControl, PCWSTR pcwzFixture)
{
	const WCHAR c_wzHtml[] = L"<!doctype html><base href='../assets/'><title>A&amp;B</title><body>x\0y";
	const CHAR c_szChunked[] = "\xef\xbb\xbf<title>\xe2\x82\xac</title>";
	const WCHAR c_wzFile[] = L"\xfeff<title>file</title>";
	HRESULT hr;
	TStackRef<IWebBrowser2> srBrowser;
	TStackRef<ITritonDocumentLoader> srLoader;
	TStackRef<ITritonCanvasCapabilities> srCapabilities;
	TStackRef<ITritonDocument> srFirst;
	TStackRef<IDispatch> srOldDispatch;
	TStackRef<IDispatch> srDocument;
	TStackRef<CDocumentEvents> srEvents;
	TStackRef<CChunkedInput> srStream;
	CStackBSTR bstrValue;
	CStackBSTR bstrFileUrl;
	CStackBSTR bstrNavigate;
	WCHAR wzHtml[ARRAYSIZE(c_wzHtml)];
	WCHAR wzFileUrl[2 * MAX_PATH];
	WCHAR wzDeep[5 * 300];
	WCHAR wzHttp[256] = {0};
	DWORD cchUrl = ARRAYSIZE(wzFileUrl);
	HANDLE hFile = INVALID_HANDLE_VALUE;
	DWORD cbWritten;
	DWORD dwCookie = 0;
	VARIANT_BOOL vfBusy;
	DISPID dispid;
	WCHAR wzTitle[] = L"title";
	LPOLESTR pwzName = wzTitle;
	DISPPARAMS noArgs = {0};
	VARIANT result = {0};
	TRITON_CANVAS_CAPABILITIES capabilities = {sizeof(capabilities)};

	Check(pControl->QueryInterface(&srLoader));
	Check(pControl->QueryInterface(&srBrowser));
	Check(pControl->QueryInterface(&srCapabilities));
	Check(srCapabilities->GetCanvasCapabilities(&capabilities));
	VerifyLoad((TRITON_CANVAS_OLE_SHELL | TRITON_CANVAS_DOCUMENT |
		TRITON_CANVAS_COMPLETE_INPUT | TRITON_CANVAS_AUTO_PROFILE) == capabilities.dwFlags);
	srEvents.Attach(__new CDocumentEvents(srBrowser));
	CheckAlloc(srEvents);
	Check(ComConnect(pControl, srEvents.StaticCast<IDispatch>(), DIID_DWebBrowserEvents2, &dwCookie));

	CopyMemory(wzHtml, c_wzHtml, sizeof(wzHtml));
	Check(srLoader->LoadHtml(wzHtml, StaticLength(c_wzHtml), L"file:///work/mail/item.html"));
	wzHtml[0] = L'X';
	VerifyLoad(S_OK == srBrowser->get_Busy(&vfBusy) && VARIANT_TRUE == vfBusy);
	VerifyLoad(S_OK == srBrowser->get_Document(&srDocument) && !srDocument && !srEvents->m_cEvents);
	PumpControl();
	VerifyLoad(srEvents->m_fValid && 3 == srEvents->m_cEvents && DISPID_BEFORENAVIGATE2 == srEvents->m_rgEvents[0] &&
		DISPID_NAVIGATECOMPLETE2 == srEvents->m_rgEvents[1] && DISPID_DOCUMENTCOMPLETE == srEvents->m_rgEvents[2]);
	Check(srBrowser->get_Document(&srOldDispatch));
	Check(srOldDispatch.QueryInterface(&srFirst));
	Check(srFirst->GetSource(&bstrValue));
	Check(TestHostInterfaces(pControl, srOldDispatch, bstrValue));
	VerifyLoad(StaticLength(c_wzHtml) == bstrValue.Length() && 0 == memcmp(static_cast<BSTR>(bstrValue), c_wzHtml, sizeof(c_wzHtml) - sizeof(WCHAR)));
	bstrValue.Clear();
	Check(srFirst->GetBaseUrl(&bstrValue));
	VerifyLoad(0 == lstrcmpW(bstrValue, L"file:///work/assets/"));
	bstrValue.Clear();
	Check(srOldDispatch->GetIDsOfNames(IID_NULL, &pwzName, 1, LOCALE_USER_DEFAULT, &dispid));
	Check(srOldDispatch->Invoke(dispid, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYGET, &noArgs, &result, NULL, NULL));
	VerifyLoad(VT_BSTR == result.vt && 0 == lstrcmpW(result.bstrVal, L"A&B"));
	VariantClear(&result);

	srEvents->Reset();
	srStream.Attach(__new CChunkedInput(SLP(c_szChunked), true, srBrowser, srOldDispatch));
	CheckAlloc(srStream);
	Check(srLoader->LoadContent(srStream.StaticCast<ISequentialStream>()));
	srStream.Release();
	PumpControl();
	VerifyLoad(srEvents->m_fValid && 2 == srEvents->m_cEvents && STG_E_READFAULT == srEvents->m_hrError);
	Check(srBrowser->get_Document(&srDocument));
	VerifyLoad(srDocument == static_cast<IDispatch*>(srOldDispatch));
	srDocument.Release();

	srEvents->Reset();
	srEvents->m_fCancel = true;
	Check(srLoader->LoadHtml(SLP(L"<title>canceled</title>"), NULL));
	PumpControl();
	VerifyLoad(1 == srEvents->m_cEvents && DISPID_BEFORENAVIGATE2 == srEvents->m_rgEvents[0]);
	srEvents->Reset();
	Check(srLoader->LoadHtml(SLP(L"<title>stopped</title>"), NULL));
	Check(srBrowser->Stop());
	PumpControl();
	VerifyLoad(!srEvents->m_cEvents);

	Check(srLoader->LoadHtml(SLP(L"<title>superseded</title>"), NULL));
	srStream.Attach(__new CChunkedInput(SLP(c_szChunked), false, srBrowser, srOldDispatch));
	CheckAlloc(srStream);
	Check(srLoader->LoadContent(srStream.StaticCast<ISequentialStream>()));
	PumpControl();
	VerifyLoad(srEvents->m_fValid && 3 == srEvents->m_cEvents);
	Check(srBrowser->get_LocationName(&bstrValue));
	VerifyLoad(0 == lstrcmpW(bstrValue, L"\x20ac"));
	bstrValue.Clear();
	srStream.Release();

	hFile = CreateFileW(pcwzFixture, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	CheckIfGetLastError(INVALID_HANDLE_VALUE == hFile);
	CheckIfGetLastError(!WriteFile(hFile, c_wzFile, sizeof(c_wzFile) - sizeof(WCHAR), &cbWritten, NULL));
	CloseHandle(hFile);
	hFile = INVALID_HANDLE_VALUE;
	Check(UrlCreateFromPathW(pcwzFixture, wzFileUrl, &cchUrl, 0));
	bstrFileUrl.Attach(SysAllocStringLen(wzFileUrl, cchUrl));
	CheckAlloc(bstrFileUrl);

	srEvents->Reset();
	Check(srBrowser->Navigate(bstrFileUrl, NULL, NULL, NULL, NULL));
	PumpControl();
	VerifyLoad(srEvents->m_fValid && 3 == srEvents->m_cEvents);
	Check(srBrowser->get_LocationName(&bstrValue));
	VerifyLoad(0 == lstrcmpW(bstrValue, L"file"));
	bstrValue.Clear();

	srOldDispatch.Release();
	Check(srBrowser->get_Document(&srOldDispatch));
	bstrNavigate.Attach(SysAllocString(L"#anchor"));
	CheckAlloc(bstrNavigate);
	Check(srBrowser->Navigate(bstrNavigate, NULL, NULL, NULL, NULL));
	PumpControl();
	Check(srBrowser->get_Document(&srDocument));
	VerifyLoad(srDocument == static_cast<IDispatch*>(srOldDispatch));
	srDocument.Release();
	Check(srBrowser->get_LocationURL(&bstrValue));
	PCWSTR pwzAnchor = TStrRChr(static_cast<BSTR>(bstrValue), L'#');
	VerifyLoad(pwzAnchor && 0 == lstrcmpW(pwzAnchor, L"#anchor"));
	bstrValue.Clear();

	bstrNavigate.Attach(SysAllocString(L"data:text/html;base64,PHRpdGxlPmRhdGE8L3RpdGxlPg=="));
	CheckAlloc(bstrNavigate);
	Check(srBrowser->Navigate(bstrNavigate, NULL, NULL, NULL, NULL));
	PumpControl();
	Check(srBrowser->get_LocationName(&bstrValue));
	VerifyLoad(0 == lstrcmpW(bstrValue, L"data"));
	bstrValue.Clear();
	Check(TestDocumentWrite(srBrowser, srEvents));

	const CHAR c_szMeta[] = "<!--<meta charset=utf-8>--><meta http-equiv='content-type' content='text/html; charset=windows-1251'><title>\xc6</title>";
	Check(srBrowser->get_Document(&srDocument));
	srEvents->Reset();
	srStream.Attach(__new CChunkedInput(SLP(c_szMeta), false, srBrowser, srDocument));
	CheckAlloc(srStream);
	Check(srLoader->LoadContent(srStream.StaticCast<ISequentialStream>()));
	PumpControl();
	srDocument.Release();
	srStream.Release();
	Check(srBrowser->get_LocationName(&bstrValue));
	VerifyLoad(0 == lstrcmpW(bstrValue, L"\x0416"));
	bstrValue.Clear();

	srEvents->Reset();
	for(UINT i = 0; i < ARRAYSIZE(wzDeep); i += 5)
	{
		CopyMemory(wzDeep + i, L"<div>", 5 * sizeof(WCHAR));
	}
	Check(srLoader->LoadHtml(wzDeep, ARRAYSIZE(wzDeep), NULL));
	PumpControl();
	VerifyLoad(2 == srEvents->m_cEvents && HRESULT_FROM_WIN32(ERROR_STACK_OVERFLOW) == srEvents->m_hrError);

	srEvents->Reset();
	srEvents->m_pReplace = srLoader;
	Check(srLoader->LoadHtml(SLP(L"<title>first completion</title>"), NULL));
	PumpControl();
	VerifyLoad(srEvents->m_fValid && 5 == srEvents->m_cEvents && DISPID_BEFORENAVIGATE2 == srEvents->m_rgEvents[2] &&
		DISPID_DOCUMENTCOMPLETE == srEvents->m_rgEvents[4]);
	Check(srBrowser->get_LocationName(&bstrValue));
	VerifyLoad(0 == lstrcmpW(bstrValue, L"replacement"));
	bstrValue.Clear();

	if(GetEnvironmentVariableW(L"SIMBEY_TRITON_HTTP_FIXTURE", wzHttp, ARRAYSIZE(wzHttp)))
	{
		Check(TestHttpNavigation(srBrowser, srEvents, wzHttp));
		Check(TestImageLimits(pControl, srBrowser, srEvents, wzHttp));
		Check(TestForms(pControl, srBrowser, srLoader, srEvents, wzHttp));
		Check(TestInlineFrames(pControl, srBrowser, srLoader, srEvents, wzHttp));
		Check(TestTransportCancellation(srBrowser, srEvents, wzHttp));
		WCHAR frameUrl[300];
		INT cchFrameUrl = wsprintfW(frameUrl, L"%ls/phase-frame-depth/0", wzHttp);
		CStackBSTR frameLoad(frameUrl, cchFrameUrl);
		CheckAlloc(frameLoad);
		srEvents->Reset();
		srEvents->m_fAllowChildren = true;
		Check(srBrowser->Navigate(frameLoad, NULL, NULL, NULL, NULL));
		VerifyLoad(PumpFor(srBrowser, 6000, true));
		Check(srBrowser->get_LocationName(&bstrValue));
		VerifyLoad(srEvents->m_fValid && srEvents->m_childCount == 8 && 0 == lstrcmpW(bstrValue, L"depth-0"));
		bstrValue.Clear();
		wprintf(L"PASS a deep iframe chain commits the outer document after bounded child loading\n");
	}
	Check(TestDocumentOverflow(pControl, srLoader, srEvents));

	srEvents->Reset();
	if(*wzHttp)
	{
		TStackRef<IOleWindow> oleWindow;
		TStackRef<IOleClientSite> site;
		WCHAR address[512];
		HWND window;
		CStackBSTR url(address, wsprintfW(address, L"%ls/phase-stalled-frame", wzHttp));
		CheckAlloc(url);
		Check(pControl->QueryInterface(&oleWindow));
		Check(oleWindow->GetWindow(&window));
		Check(srBrowser->Navigate(url, NULL, NULL, NULL, NULL));
		VerifyLoad(PumpFor(srBrowser, 170, false) && srEvents->m_cEvents == 1);
		CheckIfGetLastError(!DestroyWindow(window));
		Check(pControl->GetClientSite(&site));
		VerifyLoad(!site && PumpFor(srBrowser, 100, true) && srEvents->m_cEvents == 1);
		wprintf(L"PASS external control window destruction closes a staged iframe and detaches the client site\n");
	}
	else
	{
		Check(srLoader->LoadHtml(SLP(L"<title>closed</title>"), NULL));
		Check(pControl->Close(OLECLOSE_NOSAVE));
	}
	dwCookie = 0;
	PumpControl();
	VerifyLoad(srEvents->m_cEvents == (*wzHttp ? 1 : 0) && S_OK == srBrowser->get_Document(&srDocument) && !srDocument);
	Check(srFirst->GetSource(&bstrValue));
	VerifyLoad(StaticLength(c_wzHtml) == bstrValue.Length());
	wprintf(L"PASS complete-input strings, streams, files, commit events, errors, nesting limits, replacement, and close\n");

Cleanup:
	VariantClear(&result);
	SafeCloseFileHandle(hFile);
	if(dwCookie)
	{
		ComDisconnect(pControl, DIID_DWebBrowserEvents2, dwCookie);
	}
	return hr;
}
