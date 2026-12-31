#include <windows.h>
#include <ole2.h>
#include <oleauto.h>
#include <olectl.h>
#include <exdisp.h>
#include <exdispid.h>
#include <mshtmhst.h>
#include <mshtmcid.h>
#include <mshtml.h>
#include <oleacc.h>
#include <stdio.h>
#include "Triton/TritonFactory.h"
#include "Published/TritonAPI.h"
#include "Published/TritonHost.h"
#include "shared/library/core/BaseUnknown.h"
#include "shared/library/util/StackBSTR.h"
#include "../Editing/EditorInput.h"

#define VerifyShell(condition) \
	if(!(condition)) \
	{ \
		wprintf(L"FAIL at line %d: %hs\n", __LINE__, #condition); \
		hr = E_FAIL; \
		goto Cleanup; \
	}

class CTestSite : public CBaseUnknown, public IOleClientSite, public IOleInPlaceSite, public IDocHostUIHandler, public IOleInPlaceFrame
{
public:
	HWND m_hwnd;
	HRESULT m_hrCanActivate;
	HRESULT m_hrContext;
	HRESULT m_hrShow;
	HRESULT m_hrUIActivate;
	UINT m_cInPlaceActivate;
	UINT m_cInPlaceDeactivate;
	UINT m_cUIActivate;
	UINT m_cUIDeactivate;
	UINT m_cContextMenus;
	bool m_fContextValid;
	IOleObject* m_pCloseOnContextMenu;
	CHAR m_activationTrace[48];
	UINT m_activationEvents;
	UINT m_cAccelerators;
	UINT m_cResizeBorder;
	HRESULT m_hrAccelerator;
	RECT m_border;
	BOOL m_borderFrame;
	bool m_fSupplyFrame;

	CTestSite (HWND hwnd) :
		m_hwnd(hwnd),
		m_hrCanActivate(S_OK),
		m_hrContext(S_OK),
		m_hrShow(S_OK),
		m_hrUIActivate(S_OK),
		m_cInPlaceActivate(0),
		m_cInPlaceDeactivate(0),
		m_cUIActivate(0),
		m_cUIDeactivate(0),
		m_cContextMenus(0),
		m_fContextValid(false),
		m_pCloseOnContextMenu(NULL),
		m_activationEvents(0),
		m_cAccelerators(0),
		m_cResizeBorder(0),
		m_hrAccelerator(E_NOTIMPL),
		m_borderFrame(FALSE),
		m_fSupplyFrame(false)
	{
		ZeroMemory(&m_border, sizeof(m_border));
		ZeroMemory(m_activationTrace, sizeof(m_activationTrace));
	}

	IMP_BASE_UNKNOWN

	BEGIN_UNK_MAP
		UNK_INTERFACE(IOleClientSite)
		UNK_INTERFACE(IOleInPlaceSite)
		UNK_INTERFACE_PATH(IOleWindow, IOleInPlaceSite)
		UNK_INTERFACE(IDocHostUIHandler)
		UNK_INTERFACE(IOleInPlaceFrame)
		UNK_INTERFACE_PATH(IOleInPlaceUIWindow, IOleInPlaceFrame)
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHODIMP SaveObject ()
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP GetMoniker (DWORD, DWORD, IMoniker** ppMoniker)
	{
		*ppMoniker = NULL;
		return E_NOTIMPL;
	}

	IFACEMETHODIMP GetContainer (IOleContainer** ppContainer)
	{
		*ppContainer = NULL;
		return E_NOINTERFACE;
	}

	IFACEMETHODIMP ShowObject ()
	{
		return m_hrShow;
	}

	IFACEMETHODIMP OnShowWindow (BOOL)
	{
		return S_OK;
	}

	IFACEMETHODIMP RequestNewObjectLayout ()
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP GetWindow (HWND* phwnd)
	{
		*phwnd = m_hwnd;
		return S_OK;
	}

	IFACEMETHODIMP ContextSensitiveHelp (BOOL)
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP CanInPlaceActivate ()
	{
		return m_hrCanActivate;
	}

	IFACEMETHODIMP OnInPlaceActivate ()
	{
		TraceActivation('I');
		m_cInPlaceActivate++;
		return S_OK;
	}

	IFACEMETHODIMP OnUIActivate ()
	{
		if(SUCCEEDED(m_hrUIActivate))
		{
			TraceActivation('U');
			m_cUIActivate++;
		}
		return m_hrUIActivate;
	}

	IFACEMETHODIMP GetWindowContext (IOleInPlaceFrame** ppFrame, IOleInPlaceUIWindow** ppDocument,
		LPRECT prcPosition, LPRECT prcClip, LPOLEINPLACEFRAMEINFO pInfo)
	{
		*ppFrame = NULL;
		*ppDocument = NULL;
		if(FAILED(m_hrContext))
			return m_hrContext;
		GetClientRect(m_hwnd, prcPosition);
		*prcClip = *prcPosition;
		pInfo->hwndFrame = m_hwnd;
		if(m_fSupplyFrame)
		{
			SetInterface(*ppFrame, static_cast<IOleInPlaceFrame*>(this));
		}
		return S_OK;
	}

	IFACEMETHODIMP Scroll (SIZE)
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP OnUIDeactivate (BOOL)
	{
		TraceActivation('u');
		m_cUIDeactivate++;
		return S_OK;
	}

	IFACEMETHODIMP OnInPlaceDeactivate ()
	{
		TraceActivation('i');
		m_cInPlaceDeactivate++;
		return S_OK;
	}

	IFACEMETHODIMP DiscardUndoState ()
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP DeactivateAndUndo ()
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP OnPosRectChange (LPCRECT)
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP ShowContextMenu (DWORD kind, POINT* point, IUnknown* commands, IDispatch* target)
	{
		TStackRef<IOleCommandTarget> commandTarget;
		TStackRef<IHTMLElement> element;
		OLECMD selectAll = {IDM_SELECTALL, 0};
		m_cContextMenus++;
		m_fContextValid = CONTEXT_MENU_DEFAULT == kind && point && commands && target &&
			SUCCEEDED(commands->QueryInterface(&commandTarget)) && SUCCEEDED(target->QueryInterface(&element)) &&
			SUCCEEDED(commandTarget->QueryStatus(&CGID_MSHTML, 1, &selectAll, NULL)) && (selectAll.cmdf & OLECMDF_ENABLED);
		if(m_pCloseOnContextMenu)
		{
			m_pCloseOnContextMenu->Close(OLECLOSE_NOSAVE);
			return S_FALSE;
		}
		return S_OK;
	}

	IFACEMETHODIMP GetHostInfo (DOCHOSTUIINFO*)
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP ShowUI (DWORD, IOleInPlaceActiveObject*, IOleCommandTarget*, IOleInPlaceFrame*, IOleInPlaceUIWindow*)
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP HideUI ()
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP UpdateUI ()
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP EnableModeless (BOOL)
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP OnDocWindowActivate (BOOL)
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP OnFrameWindowActivate (BOOL)
	{
		return E_NOTIMPL;
	}

	VOID TraceActivation (CHAR event)
	{
		if(m_activationEvents + 1 < ARRAYSIZE(m_activationTrace))
		{
			m_activationTrace[m_activationEvents++] = event;
		}
	}

	IFACEMETHODIMP ResizeBorder (LPCRECT border, IOleInPlaceUIWindow*, BOOL frame)
	{
		m_cResizeBorder++;
		m_border = *border;
		m_borderFrame = frame;
		return S_OK;
	}

	IFACEMETHODIMP TranslateAccelerator (LPMSG, const GUID*, DWORD)
	{
		m_cAccelerators++;
		return m_hrAccelerator;
	}

	IFACEMETHODIMP GetBorder (LPRECT)
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP RequestBorderSpace (LPCBORDERWIDTHS)
	{
		return INPLACE_E_NOTOOLSPACE;
	}

	IFACEMETHODIMP SetBorderSpace (LPCBORDERWIDTHS)
	{
		return S_OK;
	}

	IFACEMETHODIMP SetActiveObject (IOleInPlaceActiveObject* object, LPCOLESTR)
	{
		TraceActivation(object ? 'A' : 'a');
		return S_OK;
	}

	IFACEMETHODIMP InsertMenus (HMENU, LPOLEMENUGROUPWIDTHS)
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP SetMenu (HMENU, HOLEMENU, HWND)
	{
		return S_OK;
	}

	IFACEMETHODIMP RemoveMenus (HMENU)
	{
		return S_OK;
	}

	IFACEMETHODIMP SetStatusText (LPCOLESTR)
	{
		return S_OK;
	}

	IFACEMETHODIMP TranslateAccelerator (LPMSG, WORD)
	{
		return S_FALSE;
	}

	IFACEMETHODIMP GetOptionKeyPath (LPOLESTR*, DWORD)
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP GetDropTarget (IDropTarget*, IDropTarget**)
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP GetExternal (IDispatch**)
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP TranslateUrl (DWORD, OLECHAR*, OLECHAR**)
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP FilterDataObject (IDataObject*, IDataObject**)
	{
		return E_NOTIMPL;
	}
};

class CBrowserSink : public CBaseUnknown, public IDispatch
{
public:
	IConnectionPoint* m_pUnadvise;
	DWORD m_dwCookie;
	IOleObject* m_pClose;
	HRESULT m_hrCallback;
	UINT m_cVisible;
	UINT m_cStatus;
	VARIANT_BOOL m_fVisible;
	UINT m_cchStatus;
	WCHAR m_wchStatusEnd;

	CBrowserSink () :
		m_pUnadvise(NULL),
		m_dwCookie(0),
		m_pClose(NULL),
		m_hrCallback(E_UNEXPECTED),
		m_cVisible(0),
		m_cStatus(0),
		m_fVisible(VARIANT_FALSE),
		m_cchStatus(0),
		m_wchStatusEnd(0)
	{
	}

	IMP_BASE_UNKNOWN

	BEGIN_UNK_MAP
		UNK_INTERFACE(IDispatch)
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHODIMP GetTypeInfoCount (UINT* pcTypeInfo)
	{
		*pcTypeInfo = 0;
		return S_OK;
	}

	IFACEMETHODIMP GetTypeInfo (UINT, LCID, ITypeInfo** ppTypeInfo)
	{
		*ppTypeInfo = NULL;
		return DISP_E_BADINDEX;
	}

	IFACEMETHODIMP GetIDsOfNames (REFIID, LPOLESTR*, UINT, LCID, DISPID*)
	{
		return DISP_E_UNKNOWNNAME;
	}

	IFACEMETHODIMP Invoke (DISPID dispid, REFIID riid, LCID, WORD wFlags, DISPPARAMS* pParams, VARIANT*, EXCEPINFO*, UINT*)
	{
		if(riid != IID_NULL || DISPATCH_METHOD != wFlags || !pParams || 1 != pParams->cArgs || pParams->cNamedArgs)
			return DISP_E_BADPARAMCOUNT;
		if(DISPID_ONVISIBLE == dispid && VT_BOOL == pParams->rgvarg[0].vt)
		{
			m_cVisible++;
			m_fVisible = pParams->rgvarg[0].boolVal;
			if(m_pUnadvise)
			{
				m_hrCallback = m_pUnadvise->Unadvise(m_dwCookie);
				m_pUnadvise = NULL;
			}
			return S_OK;
		}
		if(DISPID_STATUSTEXTCHANGE == dispid && VT_BSTR == pParams->rgvarg[0].vt)
		{
			BSTR bstrText = pParams->rgvarg[0].bstrVal;
			m_cStatus++;
			if(m_pClose)
				m_hrCallback = m_pClose->Close(OLECLOSE_NOSAVE);
			m_cchStatus = SysStringLen(bstrText);
			m_wchStatusEnd = m_cchStatus ? bstrText[m_cchStatus - 1] : 0;
			return S_OK;
		}
		return DISP_E_MEMBERNOTFOUND;
	}
};

static HRESULT TestBrowser (IOleObject* pObject, HWND hwndChild)
{
	HRESULT hr;
	TStackRef<IOleObject> srObject(pObject);
	TStackRef<IWebBrowser2> srBrowser;
	TStackRef<IWebBrowser> srBase;
	TStackRef<IWebBrowserApp> srApp;
	TStackRef<IDispatch> srDispatch;
	TStackRef<IDispatch> srApplication;
	TStackRef<IDispatch> srDocument;
	TStackRef<IUnknown> srObjectIdentity;
	TStackRef<IUnknown> srBrowserIdentity;
	TStackRef<IConnectionPointContainer> srContainer;
	TStackRef<IConnectionPointContainer> srReturnedContainer;
	TStackRef<IConnectionPoint> srPoint;
	TStackRef<IConnectionPoint> srEnumeratedPoint;
	TStackRef<IEnumConnectionPoints> srPoints;
	TStackRef<IEnumConnectionPoints> srPointsClone;
	TStackRef<IEnumConnections> srConnections;
	TStackRef<IEnumConnections> srConnectionsClone;
	TStackRef<CBrowserSink> srFirst;
	TStackRef<CBrowserSink> srSecond;
	TStackRef<ITypeInfo> srTypeInfo;
	TStackRef<ITypeLib> srTypeLib;
	CONNECTDATA data;
	IID iid;
	UINT cTypeInfo;
	UINT iTypeInfo;
	TLIBATTR* pLibAttr = NULL;
	const GUID libidTritonBrowser = {0x278a126a, 0xc617, 0x499d, {0xa5, 0x9e, 0x42, 0x6b, 0x38, 0x8d, 0xbd, 0xc3}};
	READYSTATE readyState;
	SHANDLE_PTR hBrowser;
	VARIANT_BOOL fVisible;
	VARIANT_BOOL fBusy;
	DISPID dispid;
	DISPID namedPut = DISPID_PROPERTYPUT;
	OLECHAR wzVisible[] = L"visible";
	OLECHAR wzReadyState[] = L"ReadyState";
	OLECHAR wzLocationURL[] = L"LocationURL";
	OLECHAR* pwzName;
	DISPPARAMS noArgs = {0};
	VARIANT result;
	VARIANTARG value;
	DISPPARAMS putArgs = {&value, &namedPut, 1, 1};
	BSTR bstrStatus = NULL;
	BSTR bstrRead = NULL;
	BSTR bstrClose = NULL;
	const WCHAR wzStatus[] = {L'a', 0, L'b'};
	DWORD dwFirst;
	DWORD dwSecond;
	DWORD dwRejected = 99;
	VariantInit(&result);
	VariantInit(&value);

	VerifyShell(srObject.QueryInterface(&srBrowser) == S_OK);
	VerifyShell(srObject.QueryInterface(&srObjectIdentity) == S_OK);
	VerifyShell(srBrowser.QueryInterface(&srBase) == S_OK);
	VerifyShell(srBase.QueryInterface(&srApp) == S_OK);
	VerifyShell(srApp.QueryInterface(&srDispatch) == S_OK);
	VerifyShell(srDispatch.QueryInterface(&srBrowserIdentity) == S_OK);
	VerifyShell(static_cast<IUnknown*>(srBrowserIdentity) == static_cast<IUnknown*>(srObjectIdentity));
	VerifyShell(srBrowser->get_Application(&srApplication) == S_OK);
	VerifyShell(static_cast<IDispatch*>(srApplication) == static_cast<IDispatch*>(srDispatch));
	VerifyShell(srBrowser->get_Document(&srDocument) == S_OK && !srDocument);
	VerifyShell(srBrowser->get_Busy(&fBusy) == S_OK && VARIANT_FALSE == fBusy);
	VerifyShell(srBrowser->get_ReadyState(&readyState) == S_OK && READYSTATE_UNINITIALIZED == readyState);
	VerifyShell(srBrowser->get_HWND(&hBrowser) == S_OK && reinterpret_cast<HWND>(hBrowser) == hwndChild);
	VerifyShell(srBrowser->Navigate2(&value, NULL, NULL, NULL, NULL) == DISP_E_TYPEMISMATCH);

	VerifyShell(srDispatch->GetTypeInfoCount(&cTypeInfo) == S_OK && 1 == cTypeInfo);
	VerifyShell(srDispatch->GetTypeInfo(1, LOCALE_USER_DEFAULT, &srTypeInfo) == DISP_E_BADINDEX && !srTypeInfo);
	VerifyShell(srDispatch->GetTypeInfo(0, LOCALE_USER_DEFAULT, &srTypeInfo) == S_OK);
	VerifyShell(srTypeInfo->GetContainingTypeLib(&srTypeLib, &iTypeInfo) == S_OK);
	VerifyShell(srTypeLib->GetLibAttr(&pLibAttr) == S_OK && pLibAttr->guid == libidTritonBrowser);
	pwzName = wzReadyState;
	VerifyShell(srDispatch->GetIDsOfNames(IID_NULL, &pwzName, 1, LOCALE_USER_DEFAULT, &dispid) == S_OK);
	VerifyShell(srDispatch->Invoke(dispid, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYGET, &noArgs, &result, NULL, NULL) == S_OK);
	VerifyShell(VT_I4 == result.vt && READYSTATE_UNINITIALIZED == result.lVal);
	VariantClear(&result);
	pwzName = wzLocationURL;
	VerifyShell(srDispatch->GetIDsOfNames(IID_NULL, &pwzName, 1, LOCALE_USER_DEFAULT, &dispid) == S_OK);
	VerifyShell(srDispatch->Invoke(dispid, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYGET, &noArgs, &result, NULL, NULL) == S_OK);
	VerifyShell(VT_BSTR == result.vt && result.bstrVal && !SysStringLen(result.bstrVal));
	VariantClear(&result);
	pwzName = wzVisible;
	VerifyShell(srDispatch->GetIDsOfNames(IID_NULL, &pwzName, 1, LOCALE_USER_DEFAULT, &dispid) == S_OK && 402 == dispid);
	VerifyShell(srDispatch->Invoke(dispid, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYGET, &noArgs, &result, NULL, NULL) == S_OK);
	VerifyShell(VT_BOOL == result.vt && VARIANT_TRUE == result.boolVal);

	VerifyShell(srObject.QueryInterface(&srContainer) == S_OK);
	VerifyShell(srContainer->FindConnectionPoint(IID_IPropertyNotifySink, &srPoint) == CONNECT_E_NOCONNECTION && !srPoint);
	VerifyShell(srContainer->FindConnectionPoint(DIID_DWebBrowserEvents2, &srPoint) == S_OK);
	VerifyShell(srPoint->GetConnectionInterface(&iid) == S_OK && iid == DIID_DWebBrowserEvents2);
	VerifyShell(srPoint->GetConnectionPointContainer(&srReturnedContainer) == S_OK);
	VerifyShell(static_cast<IConnectionPointContainer*>(srReturnedContainer) == static_cast<IConnectionPointContainer*>(srContainer));
	VerifyShell(srContainer->EnumConnectionPoints(&srPoints) == S_OK);
	VerifyShell(srPoints->Clone(&srPointsClone) == S_OK);
	VerifyShell(srPointsClone->Next(1, &srEnumeratedPoint, NULL) == S_OK);
	VerifyShell(static_cast<IConnectionPoint*>(srEnumeratedPoint) == static_cast<IConnectionPoint*>(srPoint));
	srEnumeratedPoint.Release();
	VerifyShell(srPointsClone->Next(1, &srEnumeratedPoint, NULL) == S_FALSE && !srEnumeratedPoint);
	VerifyShell(srPoint->Advise(static_cast<IEnumConnectionPoints*>(srPoints), &dwRejected) == CONNECT_E_CANNOTCONNECT && !dwRejected);

	srFirst.Attach(__new CBrowserSink);
	srSecond.Attach(__new CBrowserSink);
	VerifyShell(srFirst && srSecond);
	VerifyShell(srPoint->Advise(srFirst.StaticCast<IDispatch>(), &dwFirst) == S_OK);
	VerifyShell(srPoint->Advise(srSecond.StaticCast<IDispatch>(), &dwSecond) == S_OK && dwFirst && dwSecond && dwFirst != dwSecond);
	VerifyShell(srPoint->EnumConnections(&srConnections) == S_OK);
	VerifyShell(srConnections->Clone(&srConnectionsClone) == S_OK);
	srFirst->m_pUnadvise = srPoint;
	srFirst->m_dwCookie = dwFirst;
	value.vt = VT_BOOL;
	value.boolVal = VARIANT_FALSE;
	VerifyShell(srDispatch->Invoke(dispid, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYPUT, &putArgs, NULL, NULL, NULL) == S_OK);
	VerifyShell(1 == srFirst->m_cVisible && VARIANT_FALSE == srFirst->m_fVisible && S_OK == srFirst->m_hrCallback);
	VerifyShell(1 == srSecond->m_cVisible && VARIANT_FALSE == srSecond->m_fVisible);
	VerifyShell(srBrowser->get_Visible(&fVisible) == S_OK && VARIANT_FALSE == fVisible);
	VerifyShell(srPoint->Unadvise(dwFirst) == CONNECT_E_NOCONNECTION);
	VerifyShell(srConnectionsClone->Next(1, &data, NULL) == S_OK);
	data.pUnk->Release();
	VerifyShell(data.dwCookie == dwFirst);
	VerifyShell(srConnectionsClone->Skip(1) == S_OK);
	VerifyShell(srConnectionsClone->Next(1, &data, NULL) == S_FALSE);
	VerifyShell(srBrowser->put_Visible(VARIANT_TRUE) == S_OK);
	VerifyShell(srBrowser->put_Visible(VARIANT_TRUE) == S_OK);
	VerifyShell(1 == srFirst->m_cVisible && 2 == srSecond->m_cVisible && VARIANT_TRUE == srSecond->m_fVisible);

	bstrStatus = SysAllocStringLen(wzStatus, ARRAYSIZE(wzStatus));
	VerifyShell(bstrStatus);
	VerifyShell(srBrowser->put_StatusText(bstrStatus) == S_OK && srBrowser->put_StatusText(bstrStatus) == S_OK);
	VerifyShell(0 == srFirst->m_cStatus && 1 == srSecond->m_cStatus && 3 == srSecond->m_cchStatus && L'b' == srSecond->m_wchStatusEnd);
	VerifyShell(srBrowser->get_StatusText(&bstrRead) == S_OK && 3 == SysStringLen(bstrRead) && 0 == bstrRead[1]);

	VerifyShell(srPoint->Unadvise(dwSecond) == S_OK);
	VerifyShell(srPoint->Advise(srFirst.StaticCast<IDispatch>(), &dwFirst) == S_OK);
	VerifyShell(srPoint->Advise(srSecond.StaticCast<IDispatch>(), &dwSecond) == S_OK);
	srFirst->m_pClose = pObject;
	bstrClose = SysAllocString(L"close");
	VerifyShell(bstrClose);
	VerifyShell(srBrowser->put_StatusText(bstrClose) == S_OK);
	VerifyShell(1 == srFirst->m_cStatus && S_OK == srFirst->m_hrCallback && L'e' == srFirst->m_wchStatusEnd);
	VerifyShell(1 == srSecond->m_cStatus && !IsWindow(hwndChild));
	VerifyShell(srPoint->Unadvise(dwFirst) == CONNECT_E_NOCONNECTION && srPoint->Unadvise(dwSecond) == CONNECT_E_NOCONNECTION);
	wprintf(L"PASS browser identity, embedded type info, native and late-bound properties, connection snapshots, and reentrant Close\n");
	hr = S_OK;

Cleanup:
	if(pLibAttr)
		srTypeLib->ReleaseTLibAttr(pLibAttr);
	VariantClear(&result);
	SysFreeString(bstrStatus);
	SysFreeString(bstrRead);
	SysFreeString(bstrClose);
	return hr;
}

HRESULT TestDocumentLoading (IOleObject* pControl, PCWSTR pcwzFixture);

static VOID CALLBACK CancelContextMenu (HWND, UINT, UINT_PTR, DWORD)
{
	EndMenu();
}

class CTextSink : public CBaseUnknown, public ITritonElementEventSink
{
public:
	TStackRef<IHTMLElement> output;
	TStackRef<IHTMLElement> style;
	UINT calls;
	HRESULT result;

	CTextSink () : calls(0), result(E_PENDING)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonElementEventSink)
	END_UNK_MAP

	IFACEMETHODIMP OnElementEvent (const TritonElementEvent* info, DWORD* actions)
	{
		HRESULT hr = S_OK;
		CStackBSTR literal(L"<b>Zo\xeb & Co.</b>");
		CStackBSTR placement(L"beforeend");
		CStackBSTR markup;
		++calls;
		VerifyShell(TritonEventClick == info->kind);
		VerifyShell(S_OK == output->put_innerHTML(literal));
		VerifyShell(S_OK == output->get_innerHTML(&markup) && wcsstr(markup, L"<b>"));
		markup.Clear();
		VerifyShell(E_ACCESSDENIED == output->put_outerHTML(CStackBSTR(L"<script>blocked()</script>")));
		VerifyShell(S_OK == output->insertAdjacentText(placement, literal));
		VerifyShell(E_ACCESSDENIED == style->put_innerText(literal));
		VerifyShell(S_OK == output->put_innerText(1 == calls ? (BSTR)literal : NULL));
		VerifyShell(S_OK == output->get_innerHTML(&markup));
		if(1 == calls)
		{
			VerifyShell(markup && wcsstr(markup, L"&lt;b") && wcsstr(markup, L"&amp;") && !wcsstr(markup, L"<b>"));
		}
		else
		{
			VerifyShell(!SysStringLen(markup));
		}
		*actions = TritonPreventDefault;

	Cleanup:
		result = hr;
		return hr;
	}
};

template <class T>
static HRESULT FindField (IHTMLDocument3* dom, PCWSTR id, T** field)
{
	HRESULT hr;
	TStackRef<IHTMLElement> element;
	CStackBSTR key(id);
	Check(dom->getElementById(key, &element));
	CheckIf(!element, E_FAIL);
	hr = element.QueryInterface(field);

Cleanup:
	return hr;
}

// Re-query after each projection so the test also sees any replacement fields.
static HRESULT TestFormOverrides (IHTMLDocument3* dom, bool initialize, bool reset)
{
	HRESULT hr;
	TStackRef<IHTMLInputElement> field;
	TStackRef<IHTMLInputElement> box;
	TStackRef<IHTMLTextAreaElement> area;
	TStackRef<IHTMLButtonElement> inherited;
	TStackRef<IHTMLSelectElement> list;
	TStackRef<IHTMLOptionElement> option;
	TStackRef<IHTMLOptionElement> empty;
	CStackBSTR edited(L"edited");
	CStackBSTR value;
	VARIANT_BOOL state;
	LONG index;
	Check(FindField(dom, L"field", &field));
	Check(FindField(dom, L"box", &box));
	Check(FindField(dom, L"area", &area));
	Check(FindField(dom, L"inherited", &inherited));
	Check(FindField(dom, L"list", &list));
	Check(FindField(dom, L"option", &option));
	Check(FindField(dom, L"empty", &empty));
	if(initialize)
	{
		Check(field->put_value(edited));
		Check(field->put_disabled(VARIANT_TRUE));
		Check(field->put_readOnly(VARIANT_TRUE));
		Check(box->put_checked(VARIANT_TRUE));
		Check(area->put_disabled(VARIANT_FALSE));
		Check(area->put_readOnly(VARIANT_FALSE));
		Check(inherited->put_disabled(VARIANT_FALSE));
		Check(list->put_selectedIndex(1));
		Check(option->put_value(edited));
		Check(empty->put_value(NULL));
	}
	VerifyShell(S_OK == field->get_disabled(&state) && state);
	VerifyShell(S_OK == field->get_readOnly(&state) && state);
	VerifyShell(S_OK == field->get_value(&value) && !lstrcmpW(value, reset ? L"original" : L"edited"));
	VerifyShell(S_OK == box->get_checked(&state) && state == (reset ? VARIANT_FALSE : VARIANT_TRUE));
	VerifyShell(S_OK == area->get_disabled(&state) && !state);
	VerifyShell(S_OK == area->get_readOnly(&state) && !state);
	VerifyShell(S_OK == inherited->get_disabled(&state) && state);
	VerifyShell(S_OK == list->get_selectedIndex(&index) && index == (reset ? 0 : 1));
	value.Clear();
	VerifyShell(S_OK == option->get_value(&value) && !lstrcmpW(value, edited));
	value.Clear();
	VerifyShell(S_OK == empty->get_value(&value) && !SysStringLen(value));
	value.Clear();
	VerifyShell(S_OK == list->get_value(&value) && !lstrcmpW(value, reset ? L"first" : L"edited"));

Cleanup:
	return hr;
}

// Create a full select in one edit. The next insertion must fail atomically.
static HRESULT TestChoiceLimit (IHTMLDocument2* document, IHTMLElement* output)
{
	static const WCHAR start[] = L"<select>";
	static const WCHAR item[] = L"<option>x</option>";
	static const WCHAR end[] = L"</select>";
	HRESULT hr;
	TStackRef<IHTMLDOMNode> parent;
	TStackRef<IHTMLDOMNode> child;
	TStackRef<IHTMLDOMNode> owner;
	TStackRef<IHTMLSelectElement> select;
	TStackRef<IHTMLElement> extra;
	TStackRef<IHTMLOptionElement> option;
	CStackBSTR markup;
	CStackBSTR value;
	VARIANT empty = {0};
	LONG n;
	markup.Attach(SysAllocStringLen(NULL, StaticLength(start) + 4096 * StaticLength(item) + StaticLength(end)));
	CheckAlloc(markup);
	PWSTR cursor = markup;
	CopyMemory(cursor, start, sizeof(start) - sizeof(WCHAR));
	cursor += StaticLength(start);
	for(UINT i = 0; i < 4096; ++i)
	{
		CopyMemory(cursor, item, sizeof(item) - sizeof(WCHAR));
		cursor += StaticLength(item);
	}
	CopyMemory(cursor, end, sizeof(end));
	Check(output->put_innerHTML(markup));
	Check(output->QueryInterface(&parent));
	Check(parent->get_firstChild(&child));
	VerifyShell(child);
	Check(child.QueryInterface(&select));
	{
		TStackRef<IElementSelector> scope;
		TStackRef<IHTMLDOMChildrenCollection> matches;
		TStackRef<IHTMLElement> first;
		Check(output->QueryInterface(&scope));
		VerifyShell(HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA) == scope->querySelectorAll(CStackBSTR(L"*"), &matches) && !matches);
		CStackBSTR expensive(L".a,.b,.c,.d,.e,.f,.g,.h,.i,.j,.k,.l,.m,.n,.o,.p");
		VerifyShell(HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA) == scope->querySelector(expensive, &first) && !first);
		VerifyShell(S_OK == scope->querySelector(CStackBSTR(L"option"), &first) && first);
		wprintf(L"PASS selectors bound work and result size without partial output\n");
	}
	Check(select->put_selectedIndex(13));
	Check(document->createElement(CStackBSTR(L"option"), &extra));
	Check(extra.QueryInterface(&option));
	Check(option->put_text(CStackBSTR(L"Extra")));
	VerifyShell(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) == select->add(extra, empty));
	VerifyShell(S_OK == select->get_length(&n) && n == 4096);
	VerifyShell(S_OK == select->get_selectedIndex(&n) && n == 13);
	child.Release();
	Check(extra.QueryInterface(&child));
	Check(child->get_parentNode(&owner));
	VerifyShell(!owner);
	Check(option->get_text(&value));
	VerifyShell(!lstrcmpW(value, L"Extra"));
	Check(select->remove(4095));
	Check(select->add(extra, empty));
	VerifyShell(S_OK == option->get_index(&n) && n == 4095);
	Check(output->put_innerText(NULL));
	wprintf(L"PASS select option limit, atomic rejection and retry\n");

Cleanup:
	return hr;
}

static HRESULT TestDetachedChoices (IHTMLDocument2* document, IHTMLElement* output)
{
	HRESULT hr;
	TStackRef<IHTMLElement> element;
	TStackRef<IHTMLSelectElement> select;
	TStackRef<IHTMLElement> first;
	TStackRef<IHTMLElement> second;
	TStackRef<IHTMLOptionElement> city;
	TStackRef<IHTMLDOMNode> parent;
	TStackRef<IHTMLDOMNode> child;
	TStackRef<IHTMLDOMNode> moved;
	VARIANT empty = {0};
	LONG n;
	Check(document->createElement(CStackBSTR(L"select"), &element));
	Check(element.QueryInterface(&select));
	Check(document->createElement(CStackBSTR(L"option"), &first));
	Check(first.QueryInterface(&city));
	Check(city->put_text(CStackBSTR(L"Oslo")));
	Check(select->add(first, empty));
	VerifyShell(S_OK == select->get_selectedIndex(&n) && !n);
	Check(document->createElement(CStackBSTR(L"option"), &second));
	city.Release();
	Check(second.QueryInterface(&city));
	Check(city->put_text(CStackBSTR(L"Bergen")));
	Check(city->put_selected(VARIANT_TRUE));
	Check(select->add(second, empty));
	VerifyShell(S_OK == select->get_selectedIndex(&n) && 1 == n);
	Check(output->QueryInterface(&parent));
	Check(element.QueryInterface(&child));
	Check(parent->appendChild(child, &moved));
	VerifyShell(S_OK == select->get_selectedIndex(&n) && 1 == n);
	Check(select->remove(1));
	VerifyShell(S_OK == select->get_selectedIndex(&n) && !n);
	Check(city->put_selected(VARIANT_TRUE));
	Check(select->add(second, empty));
	VerifyShell(S_OK == select->get_selectedIndex(&n) && 1 == n);
	wprintf(L"PASS detached select construction and selected option reinsertion\n");

Cleanup:
	return hr;
}

// A command on the country control refreshes the existing city list.
class CChoiceSink : public CBaseUnknown, public ITritonElementEventSink
{
public:
	TStackRef<IHTMLSelectElement> cities;
	TStackRef<IHTMLElement> city;
	HRESULT result;
	UINT calls;

	CChoiceSink () : result(E_FAIL), calls(0)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonElementEventSink)
	END_UNK_MAP

	IFACEMETHODIMP OnElementEvent (const TritonElementEvent* info, DWORD* actions)
	{
		if(TritonEventClick != info->kind)
		{
			return E_UNEXPECTED;
		}
		++calls;
		*actions = TritonPreventDefault;
		if(1 == calls)
		{
			VARIANT index = {0};
			index.vt = VT_I4;
			result = cities->add(city, index);
		}
		return S_OK;
	}
};

static DWORD WINAPI WrongThreadChoice (void* data)
{
	return static_cast<IHTMLSelectElement*>(data)->remove(0);
}

static HRESULT TestChoiceEdits (IHTMLDocument2* document, IHTMLDocument3* dom, IHTMLElement* output)
{
	HRESULT hr;
	TStackRef<CChoiceSink> sink;
	TStackRef<IHTMLFormElement> form;
	TStackRef<IHTMLElement> country;
	TStackRef<ITritonElementEvents> trigger;
	TStackRef<ITritonElementEvents> listener;
	TStackRef<IHTMLElement> select;
	TStackRef<IHTMLElement2> focus;
	TStackRef<IHTMLElement> active;
	TStackRef<IHTMLOptionElement> added;
	TStackRef<IHTMLOptionElement> original;
	TStackRef<IHTMLOptionElement> lookup;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLElementCollection> options;
	TStackRef<IHTMLSelectElement> multi;
	TStackRef<IHTMLOptionElement> first;
	TStackRef<IHTMLOptionElement> last;
	TStackRef<IHTMLElement> grouped;
	TStackRef<IHTMLElement> bad;
	TStackRef<IHTMLDOMNode> parent;
	TStackRef<IHTMLDOMNode> child;
	TStackRef<IHTMLDOMNode> moved;
	CStackBSTR value;
	CStackBSTR literal(L"Rome <a> & Co");
	VARIANT empty = {0};
	VARIANT index = {0};
	VARIANT_BOOL state;
	LONG n;
	HANDLE worker = NULL;
	DWORD result;
	sink.Attach(__new CChoiceSink);
	CheckAlloc(sink);
	Check(FindField(dom, L"locations", &form));
	Check(FindField(dom, L"country", &country));
	Check(FindField(dom, L"cities", &select));
	Check(select.QueryInterface(&sink->cities));
	worker = CreateThread(NULL, 0, WrongThreadChoice, static_cast<IHTMLSelectElement*>(sink->cities), 0, NULL);
	CheckIfGetLastError(!worker);
	VerifyShell(WAIT_OBJECT_0 == WaitForSingleObject(worker, INFINITE));
	VerifyShell(GetExitCodeThread(worker, &result) && static_cast<HRESULT>(result) == RPC_E_WRONG_THREAD);
	Check(select.QueryInterface(&focus));
	Check(select.QueryInterface(&listener));
	Check(country.QueryInterface(&trigger));
	Check(FindField(dom, L"originalCity", &original));
	Check(sink->cities->get_options(&dispatch));
	Check(dispatch.QueryInterface(&options));
	dispatch.Release();
	Check(document->createElement(CStackBSTR(L"option"), &sink->city));
	Check(sink->city->put_innerText(CStackBSTR(L"Rome")));
	Check(select.QueryInterface(&parent));
	Check(sink->city.QueryInterface(&child));
	VerifyShell(E_ACCESSDENIED == parent->appendChild(child, &moved));
	VerifyShell(S_OK == trigger->AddEventListener(TritonEventClick, sink, TritonIncludeSynthetic | TritonOnce));
	VerifyShell(S_OK == listener->AddEventListener(TritonEventClick, sink, TritonIncludeSynthetic));
	Check(focus->focus());
	Check(country->click());
	VerifyShell(1 == sink->calls && S_OK == sink->result);
	Check(document->get_activeElement(&active));
	VerifyShell(active == static_cast<IHTMLElement*>(select));
	VerifyShell(S_OK == options->get_length(&n) && 4 == n);
	VerifyShell(S_OK == sink->cities->get_selectedIndex(&n) && 1 == n);
	VerifyShell(S_OK == original->get_index(&n) && 1 == n);
	index.vt = VT_I4;
	Check(options->item(index, empty, &dispatch));
	VerifyShell(dispatch);
	Check(dispatch.QueryInterface(&lookup));
	Check(sink->city.QueryInterface(&added));
	VerifyShell(lookup == static_cast<IHTMLOptionElement*>(added));
	VerifyShell(S_OK == added->put_text(literal));
	Check(added->get_text(&value));
	VerifyShell(!lstrcmpW(value, literal));
	value.Clear();
	Check(added->get_value(&value));
	VerifyShell(!lstrcmpW(value, literal));
	value.Clear();
	Check(sink->city->get_innerHTML(&value));
	VerifyShell(wcsstr(value, L"&lt;a") && wcsstr(value, L"&amp;") && !wcsstr(value, L"<a>"));
	VerifyShell(E_ACCESSDENIED == sink->city->put_innerText(literal));
	Check(added->put_value(CStackBSTR(L"IT")));
	Check(added->put_text(CStackBSTR(L"Roma")));
	Check(original->put_defaultSelected(VARIANT_FALSE));
	Check(added->put_defaultSelected(VARIANT_TRUE));
	Check(output->put_innerText(CStackBSTR(L"Cities updated")));
	VerifyShell(S_OK == added->get_defaultSelected(&state) && state);
	VerifyShell(S_OK == original->get_defaultSelected(&state) && !state);
	VerifyShell(S_OK == original->get_selected(&state) && state);
	Check(form->reset());
	value.Clear();
	Check(sink->cities->get_value(&value));
	VerifyShell(!lstrcmpW(value, L"IT"));
	Check(select->click());
	VerifyShell(2 == sink->calls);
	VerifyShell(S_OK == listener->RemoveEventListener(TritonEventClick, sink, 0));
	VerifyShell(S_OK == sink->cities->remove(0));
	VerifyShell(S_OK == sink->cities->get_selectedIndex(&n) && 0 == n);
	VerifyShell(S_OK == options->get_length(&n) && 3 == n);
	value.Clear();
	Check(added->get_value(&value));
	VerifyShell(!lstrcmpW(value, L"IT"));
	Check(added->put_selected(VARIANT_FALSE));
	Check(added->put_text(CStackBSTR(L"Milano")));
	Check(sink->cities->add(sink->city, empty));
	VerifyShell(S_OK == added->get_index(&n) && 3 == n);
	VerifyShell(S_OK == added->get_defaultSelected(&state) && state);
	VerifyShell(S_OK == sink->cities->remove(0));
	// The first remaining option belongs to a disabled group.
	VerifyShell(S_OK == sink->cities->get_selectedIndex(&n) && 1 == n);
	Check(form->reset());
	VerifyShell(S_OK == sink->cities->get_selectedIndex(&n) && 2 == n);
	VerifyShell(S_OK == options->get_length(&n) && 3 == n);

	Check(FindField(dom, L"multi", &multi));
	VerifyShell(S_OK == multi->get_multiple(&state) && state);
	Check(FindField(dom, L"firstChoice", &first));
	Check(FindField(dom, L"lastChoice", &last));
	Check(document->createElement(CStackBSTR(L"option"), &bad));
	Check(bad->put_innerHTML(CStackBSTR(L"<b>nested</b>")));
	VerifyShell(FAILED(multi->add(bad, empty)));
	VerifyShell(FAILED(multi->add(country, empty)));
	VerifyShell(S_OK == multi->get_length(&n) && 2 == n);
	index.lVal = 1;
	Check(multi->add(sink->city, index));
	VerifyShell(S_OK == first->get_selected(&state) && state);
	VerifyShell(S_OK == last->get_selected(&state) && state);
	VerifyShell(S_OK == added->get_selected(&state) && state);
	VerifyShell(S_OK == multi->remove(1));
	VerifyShell(S_OK == last->get_index(&n) && 1 == n);
	VerifyShell(S_OK == first->get_selected(&state) && state);
	VerifyShell(S_OK == last->get_selected(&state) && state);
	VerifyShell(S_OK == options->get_length(&n) && 2 == n);

	// Reuse the removed option and address a grouped option by object.
	Check(FindField(dom, L"grouped", &grouped));
	index.vt = VT_DISPATCH;
	index.pdispVal = grouped;
	VerifyShell(E_INVALIDARG == multi->add(sink->city, index));
	Check(sink->cities->put_selectedIndex(-1));
	Check(added->put_selected(VARIANT_FALSE));
	Check(sink->cities->add(sink->city, index));
	VerifyShell(S_OK == added->get_index(&n) && !n);
	VerifyShell(S_OK == sink->cities->get_selectedIndex(&n) && -1 == n);
	VerifyShell(S_OK == sink->cities->remove(0));
	VerifyShell(S_FALSE == sink->cities->remove(99));
	VerifyShell(S_OK == options->get_length(&n) && 2 == n);
	Check(added->put_text(NULL));
	value.Clear();
	Check(added->get_text(&value));
	VerifyShell(!SysStringLen(value));
	wprintf(L"PASS live option insertion, text, defaults, focus, listener, removal, move and multi-selection\n");

Cleanup:
	if(worker)
	{
		CloseHandle(worker);
	}
	if(listener && sink)
	{
		listener->RemoveEventListener(TritonEventClick, sink, 0);
	}
	return hr;
}

// A live update must preserve explicit properties without turning them into
// markup or attaching them to a different element that reuses the same ID.
static HRESULT TestFormProperties (IHTMLDocument3* dom, IHTMLElement* output)
{
	HRESULT hr;
	TStackRef<IHTMLFormElement> form;
	TStackRef<IHTMLInputElement> field;
	TStackRef<IHTMLInputElement> box;
	TStackRef<IHTMLInputElement> checked;
	TStackRef<IHTMLTextAreaElement> area;
	TStackRef<IHTMLElement> destination;
	TStackRef<ITritonHtmlDialogElement> dialog;
	TStackRef<IHTMLFormElement> dialogForm;
	TStackRef<IHTMLDOMNode> parent;
	TStackRef<IHTMLDOMNode> child;
	TStackRef<IHTMLDOMNode> moved;
	CStackBSTR value;
	VARIANT_BOOL state;
	Check(FindField(dom, L"fields", &form));
	Check(FindField(dom, L"field", &field));
	Check(FindField(dom, L"box", &box));
	Check(FindField(dom, L"checked", &checked));
	Check(FindField(dom, L"area", &area));
	Check(FindField(dom, L"destination", &destination));
	Check(FindField(dom, L"prompt", &dialog));
	Check(FindField(dom, L"dialogForm", &dialogForm));
	Check(dialogForm->put_method(CStackBSTR(L"dialog")));
	Check(form->put_name(CStackBSTR(L"account")));
	Check(form->put_action(CStackBSTR(L"/save")));
	Check(form->put_method(CStackBSTR(L"post")));
	Check(form->put_encoding(CStackBSTR(L"text/plain")));
	Check(form->put_target(CStackBSTR(L"_self")));
	Check(field->put_name(CStackBSTR(L"login")));
	Check(field->put_defaultValue(CStackBSTR(L"guest")));
	Check(field->put_value(CStackBSTR(L"typing")));
	Check(box->put_defaultChecked(VARIANT_TRUE));
	Check(checked->put_defaultChecked(VARIANT_FALSE));
	Check(area->put_name(NULL));
	Check(area->put_defaultValue(NULL));
	Check(output->put_innerText(CStackBSTR(L"Updated")));

	VerifyShell(S_OK == form->get_name(&value) && !lstrcmpW(value, L"account"));
	value.Clear();
	VerifyShell(S_OK == field->get_defaultValue(&value) && !lstrcmpW(value, L"guest"));
	value.Clear();

	// Exercise a connected move and a separate detach/reattach of the same node.
	Check(destination.QueryInterface(&parent));
	Check(field.QueryInterface(&child));
	Check(parent->appendChild(child, &moved));
	moved.Release();
	Check(parent->removeChild(child, &moved));
	VerifyShell(moved == static_cast<IHTMLDOMNode*>(child));
	moved.Release();
	Check(parent->appendChild(child, &moved));
	VerifyShell(moved == static_cast<IHTMLDOMNode*>(child));
	form.Release();
	field.Release();
	Check(FindField(dom, L"fields", &form));
	Check(FindField(dom, L"field", &field));
	VerifyShell(S_OK == form->get_name(&value) && !lstrcmpW(value, L"account"));
	value.Clear();
	VerifyShell(S_OK == form->get_action(&value) && !lstrcmpW(value, L"/save"));
	value.Clear();
	VerifyShell(S_OK == form->get_method(&value) && !lstrcmpW(value, L"post"));
	value.Clear();
	VerifyShell(S_OK == form->get_encoding(&value) && !lstrcmpW(value, L"text/plain"));
	value.Clear();
	VerifyShell(S_OK == form->get_target(&value) && !lstrcmpW(value, L"_self"));
	value.Clear();
	VerifyShell(S_OK == field->get_name(&value) && !lstrcmpW(value, L"login"));
	value.Clear();
	VerifyShell(S_OK == field->get_value(&value) && !lstrcmpW(value, L"typing"));
	value.Clear();
	VerifyShell(S_OK == field->get_defaultValue(&value) && !lstrcmpW(value, L"guest"));
	value.Clear();
	VerifyShell(S_OK == area->get_name(&value) && !SysStringLen(value));
	value.Clear();
	VerifyShell(S_OK == area->get_defaultValue(&value) && !SysStringLen(value));
	VerifyShell(S_OK == box->get_defaultChecked(&state) && state);
	VerifyShell(S_OK == checked->get_defaultChecked(&state) && !state);
	VerifyShell(S_OK == box->get_checked(&state) && !state);
	VerifyShell(S_OK == checked->get_checked(&state) && state);
	VerifyShell(S_OK == form->reset());
	value.Clear();
	VerifyShell(S_OK == field->get_value(&value) && !lstrcmpW(value, L"guest"));
	value.Clear();
	VerifyShell(S_OK == area->get_value(&value) && !SysStringLen(value));
	VerifyShell(S_OK == box->get_checked(&state) && state);
	VerifyShell(S_OK == checked->get_checked(&state) && !state);

	Check(form->put_target(NULL));
	Check(destination->put_innerHTML(CStackBSTR(L"<input id='field' value='replacement'>")));
	field.Release();
	Check(FindField(dom, L"field", &field));
	value.Clear();
	VerifyShell(S_OK == field->get_name(&value) && !SysStringLen(value));
	value.Clear();
	VerifyShell(S_OK == field->get_defaultValue(&value) && !lstrcmpW(value, L"replacement"));
	value.Clear();
	VerifyShell(S_OK == form->get_target(&value) && !SysStringLen(value));

	// A method override must affect actual submission, without a network request.
	VerifyShell(S_OK == dialog->ShowModal());
	VerifyShell(S_OK == dialogForm->submit());
	VerifyShell(S_OK == dialog->get_open(&state) && !state);
	wprintf(L"PASS live form defaults, names, submission settings, reset, move and replacement\n");

Cleanup:
	return hr;
}

static HRESULT CheckBoxBounds (IHTMLDocument3* dom, PCWSTR id, LONG x, LONG width)
{
	HRESULT hr;
	TStackRef<IHTMLElement2> element;
	TStackRef<IHTMLRect> rect;
	LONG left;
	LONG right;
	Check(FindField(dom, id, &element));
	Check(element->getBoundingClientRect(&rect));
	Check(rect->get_left(&left));
	Check(rect->get_right(&right));
	if(left != x || right != x + width)
	{
		wprintf(L"FAIL %s: expected [%ld, %ld], got [%ld, %ld]\n", id, x, x + width, left, right);
		hr = E_FAIL;
	}

Cleanup:
	return hr;
}

static HRESULT TestAutoMargins (IOleObject* control, IOleInPlaceObject* view, HWND child)
{
	static const WCHAR html[] = L"<!doctype html><style>"
		L"body{margin:0}main,div{margin:0 auto;height:16px;background:teal}"
		L"main{display:flex;max-width:200px;padding:0 12px}"
		L"#min{width:40px;min-width:160px}"
		L"#max{box-sizing:border-box;width:360px;max-width:50%;padding:0 8px;border:2px solid}"
		L"#left{max-width:144px;margin-right:16px}"
		L"#right{width:80px;min-width:120px;margin-left:16px}"
		L"#overflow{width:40px;min-width:160px;max-width:100px}"
		L"</style><main id='card'></main><div id='min'></div><div id='max'></div>"
		L"<div id='left'></div><div id='right'></div>"
		L"<section style='width:120px'><div id='overflow'></div></section>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> document;
	TStackRef<IHTMLDocument3> dom;
	RECT bounds = {0, 0, 400, 200};
	MSG msg;
	Check(view->SetObjectRects(&bounds, &bounds));
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(html), L"about:blank"));
	while(PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
	{
		DispatchMessageW(&msg);
	}
	Check(browser->get_Document(&document));
	VerifyShell(document);
	Check(document.QueryInterface(&dom));
	SendMessageW(child, WM_PAINT, 0, 0);
	Check(CheckBoxBounds(dom, L"card", 88, 224));
	Check(CheckBoxBounds(dom, L"min", 120, 160));
	Check(CheckBoxBounds(dom, L"max", 100, 200));
	Check(CheckBoxBounds(dom, L"left", 240, 144));
	Check(CheckBoxBounds(dom, L"right", 16, 120));
	Check(CheckBoxBounds(dom, L"overflow", 0, 160));

	// Cross the max-width threshold in both directions without reloading.
	bounds.right = 200;
	Check(view->SetObjectRects(&bounds, &bounds));
	SendMessageW(child, WM_PAINT, 0, 0);
	Check(CheckBoxBounds(dom, L"card", 0, 200));
	bounds.right = 480;
	Check(view->SetObjectRects(&bounds, &bounds));
	SendMessageW(child, WM_PAINT, 0, 0);
	Check(CheckBoxBounds(dom, L"card", 128, 224));
	Check(CheckBoxBounds(dom, L"max", 120, 240));
	wprintf(L"PASS automatic margins with min-width, max-width, border-box, overflow and resize\n");

Cleanup:
	return hr;
}

static bool HostElementId (IHTMLElement* element, PCWSTR id)
{
	CStackBSTR name;
	return element && S_OK == element->get_id(&name) && name && !lstrcmpW(name, id);
}

static bool HostFocus (IHTMLDocument2* document, PCWSTR id)
{
	TStackRef<IHTMLElement> active;
	return S_OK == document->get_activeElement(&active) && HostElementId(active, id);
}

class CHostEventSink : public CBaseUnknown, public ITritonElementEventSink2
{
public:
	UINT calls[TritonEventClose + 1];
	UINT shortcuts;
	UINT repeats;
	UINT composition;
	UINT spaces;
	UINT escapes;
	UINT pointers;
	POINT point;
	bool related;
	bool opened;
	bool closed;
	bool cancelInvalid;
	bool cancelSubmit;
	bool submittedButton;
	bool rejectedReentry;
	bool failed;
	ITritonHtmlFormElement* validating;

	CHostEventSink () : shortcuts(0), repeats(0), composition(0), spaces(0), escapes(0), pointers(0),
		point(), related(false), opened(false), closed(false), cancelInvalid(false), cancelSubmit(false),
		submittedButton(false), rejectedReentry(false), failed(false), validating(NULL)
	{
		ZeroMemory(calls, sizeof(calls));
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonElementEventSink)
		UNK_INTERFACE(ITritonElementEventSink2)
	END_UNK_MAP

	IFACEMETHODIMP OnElementEvent (const TritonElementEvent*, DWORD*)
	{
		failed = true;
		return E_UNEXPECTED;
	}

	IFACEMETHODIMP OnElementEvent2 (const TritonElementEvent* info, const TritonElementEventDetails* data, DWORD* actions)
	{
		HRESULT hr = S_OK;
		const DWORD keys = TritonHasKey | TritonHasModifiers | TritonHasComposition;
		VerifyShell(sizeof(*info) == info->cbSize && sizeof(*data) == data->cbSize);
		VerifyShell(info->kind < ARRAYSIZE(calls));
		++calls[info->kind];
		switch(info->kind)
		{
		case TritonEventKeyDown:
		case TritonEventKeyUp:
			VerifyShell(keys == (data->available & keys) && TritonOriginKeyboard == info->origin);
			if(TritonEventKeyUp == info->kind)
			{
				VerifyShell(!data->repeat);
			}
			else if(VK_RETURN == data->virtualKey && (data->modifiers & TritonModifierControl))
			{
				if(data->composing)
				{
					++composition;
					break;
				}
				if(data->repeat)
				{
					++repeats;
				}
				else
				{
					++shortcuts;
					// A nested synthetic event must not overwrite this key or its actions.
					Check(info->target->click());
					VerifyShell(1 == calls[TritonEventClick] && VK_RETURN == data->virtualKey);
				}
				*actions = TritonPreventDefault;
			}
			else if(VK_SPACE == data->virtualKey && HostElementId(info->target, L"heading"))
			{
				++spaces;
			}
			else if(VK_ESCAPE == data->virtualKey)
			{
				++escapes;
			}
			break;
		case TritonEventBeforeInput:
		case TritonEventInput:
			VerifyShell(data->inputType && !lstrcmpW(data->inputType, L"insertLineBreak"));
			VerifyShell((data->available & TritonHasComposition) && !data->composing);
			break;
		case TritonEventFocus:
			related = HostElementId(data->relatedTarget, L"notes");
			break;
		case TritonEventPointerDown:
		case TritonEventPointerUp:
		case TritonEventClick:
			if(TritonOriginSynthetic == info->origin)
			{
				VerifyShell(!(data->available & (TritonHasPointer | TritonHasKey)));
				break;
			}
			VerifyShell(TritonOriginPointer == info->origin && (data->available & TritonHasPointer));
			VerifyShell((data->available & TritonHasModifiers) && (data->modifiers & TritonModifierShift));
			VerifyShell(point.x == data->clientX && point.y == data->clientY && MK_LBUTTON == data->button);
			VerifyShell((TritonEventPointerDown == info->kind ? MK_LBUTTON : 0u) == data->buttons);
			++pointers;
			break;
		case TritonEventCommand:
			VerifyShell(HostElementId(data->source, L"launch") && data->command && !lstrcmpW(data->command, L"show-modal"));
			break;
		case TritonEventBeforeToggle:
		case TritonEventToggle:
			VerifyShell(data->available & TritonHasToggle);
			if(!data->oldOpen && data->newOpen)
			{
				opened = true;
				if(TritonEventBeforeToggle == info->kind)
				{
					VerifyShell(HostElementId(data->source, L"launch"));
				}
			}
			if(data->oldOpen && !data->newOpen)
			{
				closed = true;
			}
			break;
		case TritonEventInvalid:
			VerifyShell(TritonOriginSynthetic == info->origin && HostElementId(info->target, L"required"));
			if(cancelInvalid)
			{
				*actions = TritonPreventDefault;
			}
			if(validating)
			{
				VARIANT_BOOL valid;
				ITritonHtmlFormElement* form = validating;
				validating = NULL;
				rejectedReentry = HRESULT_FROM_WIN32(ERROR_BUSY) == form->CheckValidity(&valid) &&
					S_FALSE == form->RequestSubmit(NULL);
			}
			break;
		case TritonEventSubmit:
			VerifyShell(TritonOriginSynthetic == info->origin && !(info->state & TritonTrusted));
			submittedButton = HostElementId(info->submitter, L"accept");
			VerifyShell(!info->submitter || submittedButton);
			if(cancelSubmit)
			{
				*actions = TritonPreventDefault;
			}
			break;
		}

	Cleanup:
		if(FAILED(hr))
		{
			failed = true;
		}
		return hr;
	}
};

static HRESULT HostListen (IHTMLDocument3* dom, PCWSTR id, DWORD kind, CHostEventSink* sink, DWORD options = 0)
{
	HRESULT hr;
	TStackRef<ITritonElementEvents> events;
	Check(FindField(dom, id, &events));
	VerifyShell(S_OK == events->AddEventListener(kind, sink, options));

Cleanup:
	return hr;
}

static VOID PumpHostEvents ()
{
	MSG msg;
	while(PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
	{
		DispatchMessageW(&msg);
	}
}

static HRESULT TestHostKeys (IHTMLDocument3* dom, HWND child, CHostEventSink* sink)
{
	HRESULT hr;
	TStackRef<IHTMLElement2> notes;
	TStackRef<IHTMLTextAreaElement> text;
	TStackRef<IHTMLElement2> heading;
	CStackBSTR value;
	BYTE previous[256];
	BYTE keys[256];
	bool restore = false;
	Check(FindField(dom, L"notes", &notes));
	Check(FindField(dom, L"notes", &text));
	Check(HostListen(dom, L"notes", TritonEventKeyDown, sink));
	Check(HostListen(dom, L"notes", TritonEventKeyUp, sink));
	Check(HostListen(dom, L"notes", TritonEventClick, sink, TritonIncludeSynthetic | TritonOnce));
	Check(HostListen(dom, L"notes", TritonEventBeforeInput, sink));
	Check(HostListen(dom, L"notes", TritonEventInput, sink));
	Check(notes->focus());
	VerifyShell(GetKeyboardState(previous));
	CopyMemory(keys, previous, sizeof(keys));
	keys[VK_CONTROL] = 0x80;
	VerifyShell(SetKeyboardState(keys));
	restore = true;
	SendMessageW(child, WM_KEYDOWN, VK_RETURN, 0x001c0001);
	SendMessageW(child, WM_CHAR, L'\r', 0x001c0001);
	SendMessageW(child, WM_KEYDOWN, VK_RETURN, 0x401c0001);
	SendMessageW(child, WM_CHAR, L'\r', 0x401c0001);
	SendMessageW(child, WM_KEYUP, VK_RETURN, 0xc01c0001);
	VerifyShell(1 == sink->shortcuts && 1 == sink->repeats && !sink->calls[TritonEventInput]);
	Check(text->get_value(&value));
	VerifyShell(!value.Length());
	SendMessageW(child, WM_IME_STARTCOMPOSITION, 0, 0);
	SendMessageW(child, WM_KEYDOWN, VK_RETURN, 0x001c0001);
	SendMessageW(child, WM_KEYUP, VK_RETURN, 0xc01c0001);
	SendMessageW(child, WM_IME_ENDCOMPOSITION, 0, 0);
	VerifyShell(1 == sink->shortcuts && 1 == sink->composition);
	keys[VK_CONTROL] = 0;
	VerifyShell(SetKeyboardState(keys));
	SendMessageW(child, WM_KEYDOWN, VK_RETURN, 0x001c0001);
	SendMessageW(child, WM_CHAR, L'\r', 0x001c0001);
	SendMessageW(child, WM_KEYUP, VK_RETURN, 0xc01c0001);
	value.Clear();
	Check(text->get_value(&value));
	VerifyShell(value && (wcschr(value, L'\n') || wcschr(value, L'\r')));
	VerifyShell(1 == sink->calls[TritonEventBeforeInput] && 1 == sink->calls[TritonEventInput]);
	VerifyShell(4 == sink->calls[TritonEventKeyDown] && 3 == sink->calls[TritonEventKeyUp]);
	Check(FindField(dom, L"heading", &heading));
	Check(HostListen(dom, L"heading", TritonEventKeyDown, sink));
	Check(HostListen(dom, L"heading", TritonEventKeyUp, sink));
	Check(HostListen(dom, L"heading", TritonEventFocus, sink, TritonIncludeSynthetic));
	Check(HostListen(dom, L"details", TritonEventToggle, sink));
	Check(heading->focus());
	SendMessageW(child, WM_KEYDOWN, VK_SPACE, 0x00390001);
	SendMessageW(child, WM_KEYUP, VK_SPACE, 0xc0390001);
	PumpHostEvents();
	VerifyShell(sink->related && 1 == sink->spaces && sink->opened && !sink->failed);
	VerifyShell(1 == sink->calls[TritonEventToggle]);
	wprintf(L"PASS host shortcut, repeat, IME composition, plain Enter, input type, focus and disclosure keys\n");

Cleanup:
	if(restore)
	{
		SetKeyboardState(previous);
	}
	return hr;
}

static HRESULT TestHostPointer (IHTMLDocument3* dom, HWND child, CHostEventSink* sink)
{
	HRESULT hr;
	TStackRef<IHTMLElement> box;
	TStackRef<IHTMLElement2> geometry;
	TStackRef<IHTMLRect> rect;
	TStackRef<ITritonElementEvents> events;
	TStackRef<IHTMLElement2> launch;
	TStackRef<ITritonHtmlDialogElement> notice;
	VARIANT_BOOL open;
	LPARAM at;
	Check(FindField(dom, L"check", &box));
	Check(box.QueryInterface(&geometry));
	Check(box.QueryInterface(&events));
	Check(HostListen(dom, L"check", TritonEventPointerDown, sink));
	Check(HostListen(dom, L"check", TritonEventPointerUp, sink));
	Check(HostListen(dom, L"check", TritonEventClick, sink));
	VerifyShell(S_FALSE == events->AddEventListener(TritonEventClick, sink, TritonOnce));
	Check(box->click());
	VerifyShell(1 == sink->calls[TritonEventClick]);
	Check(geometry->getBoundingClientRect(&rect));
	Check(rect->get_left(&sink->point.x));
	Check(rect->get_top(&sink->point.y));
	sink->point.x += 6;
	sink->point.y += 6;
	at = MAKELPARAM(sink->point.x, sink->point.y);
	SendMessageW(child, WM_LBUTTONDOWN, MK_LBUTTON | MK_SHIFT, at);
	SendMessageW(child, WM_LBUTTONUP, MK_SHIFT, at);
	VerifyShell(3 == sink->pointers && 2 == sink->calls[TritonEventClick] && !sink->failed);
	VerifyShell(S_OK == events->RemoveEventListener(TritonEventClick, sink, 0));
	Check(HostListen(dom, L"check", TritonEventClick, sink, TritonIncludeSynthetic | TritonOnce));
	Check(box->click());
	Check(box->click());
	VerifyShell(3 == sink->calls[TritonEventClick] && !sink->failed);
	Check(FindField(dom, L"launch", &launch));
	Check(FindField(dom, L"notice", &notice));
	Check(HostListen(dom, L"notice", TritonEventCommand, sink));
	Check(HostListen(dom, L"notice", TritonEventBeforeToggle, sink));
	Check(HostListen(dom, L"notice", TritonEventKeyDown, sink));
	sink->opened = false;
	Check(launch->focus());
	SendMessageW(child, WM_KEYDOWN, VK_RETURN, 0x001c0001);
	SendMessageW(child, WM_KEYUP, VK_RETURN, 0xc01c0001);
	VerifyShell(S_OK == notice->get_modal(&open) && open);
	VerifyShell(1 == sink->calls[TritonEventCommand] && sink->opened);
	SendMessageW(child, WM_KEYDOWN, VK_ESCAPE, 0x00010001);
	SendMessageW(child, WM_KEYUP, VK_ESCAPE, 0xc0010001);
	VerifyShell(S_OK == notice->get_open(&open) && !open);
	VerifyShell(1 == sink->escapes && sink->closed && !sink->failed);
	wprintf(L"PASS host pointer snapshots, synthetic filtering, removal, command source, toggle and dialog Escape\n");

Cleanup:
	return hr;
}

static HRESULT TestHostValidation (IHTMLDocument2* document, IHTMLDocument3* dom, CHostEventSink* sink)
{
	HRESULT hr;
	TStackRef<ITritonHtmlDialogElement> dialog;
	TStackRef<ITritonHtmlFormElement> form;
	TStackRef<IHTMLFormElement> direct;
	TStackRef<IHTMLInputElement> required;
	TStackRef<IHTMLElement> accept;
	TStackRef<IHTMLElement> foreign;
	TStackRef<IHTMLElement> other;
	TStackRef<IHTMLElement2> focus;
	CStackBSTR result;
	VARIANT_BOOL valid;
	VARIANT_BOOL open;
	Check(FindField(dom, L"prompt", &dialog));
	Check(FindField(dom, L"fields", &form));
	Check(FindField(dom, L"fields", &direct));
	Check(FindField(dom, L"required", &required));
	Check(FindField(dom, L"accept", &accept));
	Check(FindField(dom, L"foreign", &foreign));
	Check(FindField(dom, L"other", &other));
	Check(other.QueryInterface(&focus));
	Check(HostListen(dom, L"required", TritonEventInvalid, sink, TritonIncludeSynthetic));
	Check(HostListen(dom, L"fields", TritonEventSubmit, sink, TritonIncludeSynthetic));
	Check(HostListen(dom, L"fields", TritonEventFormData, sink, TritonIncludeSynthetic));
	Check(dialog->ShowModal());
	Check(focus->focus());
	VerifyShell(HostFocus(document, L"other"));
	VerifyShell(E_INVALIDARG == form->RequestSubmit(foreign));
	VerifyShell(E_INVALIDARG == form->RequestSubmit(other));
	VerifyShell(!sink->calls[TritonEventInvalid] && !sink->calls[TritonEventSubmit]);
	sink->validating = form;
	VerifyShell(S_OK == form->CheckValidity(&valid) && !valid);
	VerifyShell(1 == sink->calls[TritonEventInvalid] && sink->rejectedReentry && HostFocus(document, L"other"));
	sink->cancelInvalid = true;
	VerifyShell(S_OK == form->ReportValidity(&valid) && !valid && HostFocus(document, L"other"));
	sink->cancelInvalid = false;
	VerifyShell(S_OK == form->ReportValidity(&valid) && !valid && HostFocus(document, L"required"));
	VerifyShell(S_FALSE == form->RequestSubmit(NULL));
	VerifyShell(4 == sink->calls[TritonEventInvalid] && !sink->calls[TritonEventSubmit]);
	// The button bypasses validation and overrides the default GET with dialog.
	sink->cancelSubmit = true;
	VerifyShell(S_FALSE == form->RequestSubmit(accept));
	VerifyShell(sink->submittedButton && 1 == sink->calls[TritonEventSubmit] && !sink->calls[TritonEventFormData]);
	Check(required->put_value(CStackBSTR(L"ready")));
	VerifyShell(S_OK == form->CheckValidity(&valid) && valid);
	VerifyShell(S_FALSE == form->RequestSubmit(NULL));
	VerifyShell(!sink->submittedButton && 2 == sink->calls[TritonEventSubmit]);
	VerifyShell(S_OK == dialog->get_open(&open) && open);
	sink->cancelSubmit = false;
	VerifyShell(S_OK == form->RequestSubmit(accept));
	VerifyShell(sink->submittedButton && 3 == sink->calls[TritonEventSubmit] && 1 == sink->calls[TritonEventFormData]);
	VerifyShell(S_OK == dialog->get_open(&open) && !open);
	Check(dialog->get_returnValue(&result));
	VerifyShell(result && !lstrcmpW(result, L"saved"));
	// about:blank cannot navigate. Direct submit still collects data and
	// bypasses both invalid and submit, even with an empty required field.
	Check(required->put_value(CStackBSTR(L"")));
	VerifyShell(INET_E_UNKNOWN_PROTOCOL == direct->submit());
	VerifyShell(4 == sink->calls[TritonEventInvalid] && 3 == sink->calls[TritonEventSubmit]);
	VerifyShell(2 == sink->calls[TritonEventFormData] && !sink->failed);
	wprintf(L"PASS host validation, focus, cancellation, submitter ownership, overrides, dialog result and direct submit\n");

Cleanup:
	return hr;
}

static HRESULT TestHostStyle (IHTMLDocument3* dom)
{
	HRESULT hr;
	TStackRef<IHTMLElement> element;
	TStackRef<IHTMLStyle> style;
	CStackBSTR family;
	CStackBSTR margin(L"12px");
	CStackBSTR saved;
	CStackBSTR after;
	VARIANT value = {VT_BSTR};
	VARIANT result = {0};
	VARIANT_BOOL removed;
	Check(FindField(dom, L"styled", &element));
	Check(element->get_style(&style));
	VerifyShell(S_OK == style->put_fontFamily(CStackBSTR(L"Arial")));
	Check(style->get_fontFamily(&family));
	VerifyShell(family && !lstrcmpW(family, L"Arial"));
	value.bstrVal = margin;
	VerifyShell(S_OK == style->put_marginLeft(value));
	VerifyShell(S_OK == style->getAttribute(CStackBSTR(L"margin-left"), 1, &result));
	VerifyShell(VT_BSTR == result.vt && !lstrcmpW(result.bstrVal, margin));
	VariantClear(&result);
	VerifyShell(S_OK == style->setAttribute(CStackBSTR(L"minWidth"), value, 1));
	Check(style->getAttribute(CStackBSTR(L"min-width"), 0, &result));
	VerifyShell(VT_BSTR == result.vt && !lstrcmpW(result.bstrVal, margin));
	VariantClear(&result);
	Check(style->get_cssText(&saved));
	VerifyShell(saved && wcsstr(saved, L"color: teal !important") && wcsstr(saved, L"padding: 4px"));
	VerifyShell(S_FALSE == style->put_margin(CStackBSTR(L"invalid")));
	VerifyShell(E_ACCESSDENIED == style->put_fontFamily(CStackBSTR(L"Arial; color: red")));
	VerifyShell(E_ACCESSDENIED == style->put_backgroundImage(CStackBSTR(L"url(https://example.invalid/test)")));
	VerifyShell(E_INVALIDARG == style->removeAttribute(CStackBSTR(L"MarginLeft"), 1, &removed));
	Check(style->get_cssText(&after));
	VerifyShell(!lstrcmpW(after, saved));
	Check(style->removeAttribute(CStackBSTR(L"marginLeft"), 1, &removed));
	VerifyShell(removed);
	Check(style->removeAttribute(CStackBSTR(L"margin-left"), 0, &removed));
	VerifyShell(!removed);
	Check(style->put_fontFamily(NULL));
	after.Clear();
	Check(style->get_cssText(&after));
	VerifyShell(!wcsstr(after, L"margin-left") && !wcsstr(after, L"font-family") && wcsstr(after, L"min-width"));
	VerifyShell(wcsstr(after, L"color: teal !important") && wcsstr(after, L"padding: 4px"));
	wprintf(L"PASS CSS typed and named properties, individual removal, preserved priority and rejected values\n");

Cleanup:
	VariantClear(&result);
	return hr;
}

static HRESULT TestNativeUI (IOleObject* control, HWND child)
{
	static const WCHAR html[] = L"<!doctype html><input id='check' type='checkbox'>"
		L"<textarea id='notes'></textarea><details id='details'><summary id='heading'>Open</summary>Text</details>"
		L"<button type='button' id='launch' commandfor='notice' command='show-modal'>Open</button>"
		L"<dialog id='notice'>Notice</dialog><form><button id='foreign' type='submit'>Other</button></form>"
		L"<dialog id='prompt'><form id='fields'><input id='required' required>"
		L"<button type='button' id='other'>Other</button>"
		L"<button type='submit' id='accept' formnovalidate formmethod='dialog' value='saved'>Save</button>"
		L"</form></dialog><div id='styled' style='color: teal !important; padding: 4px; font-family: serif'>Content</div>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> document;
	TStackRef<IHTMLDocument2> mode;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<CHostEventSink> sink;
	TStackRef<ITritonHtmlFormElement> oldForm;
	TStackRef<IHTMLElement> button;
	TStackRef<IHTMLStyle> oldStyle;
	CStackBSTR before;
	CStackBSTR source;
	CStackBSTR after;
	CStackBSTR saved;
	VARIANT_BOOL enabled;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(html), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&document));
	Check(document.QueryInterface(&dom));
	Check(document.QueryInterface(&mode));
	Check(document.QueryInterface(&authored));
	Check(document.QueryInterface(&persist));
	Check(authored->CopyAuthoredMarkup(&before, &source));
	sink.Attach(__new CHostEventSink);
	CheckAlloc(sink);
	Check(TestHostKeys(dom, child, sink));
	Check(TestHostPointer(dom, child, sink));
	Check(TestHostValidation(mode, dom, sink));
	Check(TestHostStyle(dom));
	Check(authored->CopyAuthoredMarkup(&after, &saved));
	VerifyShell(!lstrcmpW(before, after) && !lstrcmpW(source, saved));
	VerifyShell(S_FALSE == persist->IsDirty() && !GetModuleHandleW(L"chakra.dll"));
	VerifyShell(S_OK == mode->queryCommandEnabled(CStackBSTR(L"Undo"), &enabled) && !enabled);
	VerifyShell(S_OK == mode->queryCommandEnabled(CStackBSTR(L"Redo"), &enabled) && !enabled);
	Check(FindField(dom, L"accept", &button));
	VerifyShell(E_NOINTERFACE == button.QueryInterface(&oldForm));
	Check(button->get_style(&oldStyle));
	Check(FindField(dom, L"fields", &oldForm));
	Check(loader->LoadHtml(SLP(L"<!doctype html><form id='fields'></form>"), L"about:blank"));
	PumpHostEvents();
	VerifyShell(FAILED(oldForm->CheckValidity(&enabled)) && !enabled);
	VerifyShell(FAILED(oldForm->RequestSubmit(button)));
	VerifyShell(FAILED(oldStyle->put_fontFamily(CStackBSTR(L"Arial"))));
	wprintf(L"PASS host operations without script, authored changes, dirty state or editor history\n");

Cleanup:
	return hr;
}

static DWORD WINAPI WrongThreadSelector (void* data)
{
	TStackRef<IHTMLElement> result;
	return static_cast<IDocumentSelector*>(data)->querySelector(CStackBSTR(L"body"), &result);
}

static bool MatchAt (IHTMLDOMChildrenCollection* list, LONG index, IHTMLElement* expected)
{
	TStackRef<IDispatch> item;
	TStackRef<IHTMLElement> element;
	return S_OK == list->item(index, &item) && item && S_OK == item.QueryInterface(&element) && element == expected;
}

struct FragmentThreadCheck
{
	IDocumentSelector* query;
	IHTMLDocument3* ids;
};

static DWORD WINAPI WrongThreadFragment (void* data)
{
	FragmentThreadCheck& test = *static_cast<FragmentThreadCheck*>(data);
	CStackBSTR key(L"div");
	IHTMLElement* first = reinterpret_cast<IHTMLElement*>(data);
	IHTMLDOMChildrenCollection* all = reinterpret_cast<IHTMLDOMChildrenCollection*>(data);
	if(RPC_E_WRONG_THREAD != test.query->querySelector(key, &first) || first ||
		RPC_E_WRONG_THREAD != test.query->querySelectorAll(key, &all) || all)
	{
		return 0;
	}
	first = reinterpret_cast<IHTMLElement*>(data);
	return RPC_E_WRONG_THREAD == test.ids->getElementById(key, &first) && !first;
}

static HRESULT CheckFragmentDispatch (IDispatch* fragment, IHTMLElement* first, IHTMLElement* nested, IHTMLElement* last)
{
	HRESULT hr = S_OK;
	LPOLESTR names[] = {L"querySelector", L"querySelectorAll", L"getElementById"};
	CStackBSTR selector(L".part, #nested");
	CStackBSTR key(L"nested");
	VARIANT arg = {VT_BSTR};
	VARIANT result = {0};
	DISPPARAMS args = {&arg, NULL, 1, 0};
	for(UINT i = 0; i < ARRAYSIZE(names); ++i)
	{
		DISPID id;
		Check(fragment->GetIDsOfNames(IID_NULL, &names[i], 1, LOCALE_USER_DEFAULT, &id));
		arg.bstrVal = i == 2 ? static_cast<BSTR>(key) : static_cast<BSTR>(selector);
		Check(fragment->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD, &args, &result, NULL, NULL));
		VerifyShell(VT_DISPATCH == result.vt && result.pdispVal);
		if(i == 1)
		{
			LONG count;
			TStackRef<IHTMLDOMChildrenCollection> matches;
			Check(result.pdispVal->QueryInterface(&matches));
			VerifyShell(S_OK == matches->get_length(&count) && count == 3);
			VerifyShell(MatchAt(matches, 0, first) && MatchAt(matches, 1, nested) && MatchAt(matches, 2, last));
		}
		else
		{
			TStackRef<IHTMLElement> found;
			Check(result.pdispVal->QueryInterface(&found));
			VerifyShell(found == (i == 2 ? nested : first));
		}
		VariantClear(&result);
	}

Cleanup:
	VariantClear(&result);
	return hr;
}

static HRESULT CheckEmptyFragment (IDocumentSelector* query, IHTMLDocument3* ids)
{
	HRESULT hr;
	TStackRef<IHTMLElement> found;
	TStackRef<IHTMLDOMChildrenCollection> results;
	CStackBSTR invalid(SLP(L"div\0span"));
	LONG count;
	VerifyShell(E_POINTER == query->querySelector(NULL, NULL));
	VerifyShell(E_POINTER == query->querySelectorAll(NULL, NULL));
	VerifyShell(E_POINTER == ids->getElementById(NULL, NULL));
	VerifyShell(E_INVALIDARG == query->querySelector(invalid, &found) && !found);
	VerifyShell(E_INVALIDARG == query->querySelectorAll(CStackBSTR(L"div, ["), &results) && !results);
	VerifyShell(S_OK == query->querySelector(CStackBSTR(L"*"), &found) && !found);
	VerifyShell(S_OK == ids->getElementById(CStackBSTR(L"nested"), &found) && !found);
	Check(query->querySelectorAll(CStackBSTR(L":scope, *"), &results));
	VerifyShell(results && S_OK == results->get_length(&count) && !count);

Cleanup:
	return hr;
}

static HRESULT CheckFragmentLimits (IHTMLDocument3* dom, IDocumentSelector* other)
{
	// Clone a whole panel in one operation. The root and its children
	// exceed the result limit for '*', but exactly 4096 children match 'i'.
	static const WCHAR item[] = L"<i></i>";
	HRESULT hr;
	CStackBSTR markup;
	CStackBSTR expensive(L".a,.b,.c,.d,.e,.f,.g,.h,.i,.j,.k,.l,.m,.n,.o,.p");
	TStackRef<IHTMLDocument2> fragment;
	TStackRef<IDocumentSelector> query;
	TStackRef<IHTMLDOMNode> nodes;
	TStackRef<IHTMLElement> panel;
	TStackRef<IHTMLDOMNode> source;
	TStackRef<IHTMLDOMNode> copy;
	TStackRef<IHTMLDOMNode> result;
	TStackRef<IHTMLElement> first;
	TStackRef<IHTMLDOMChildrenCollection> matches;
	LONG count;
	markup.Attach(SysAllocStringLen(NULL, 4096 * StaticLength(item)));
	CheckAlloc(markup);
	for(UINT i = 0; i < 4096; ++i)
	{
		CopyMemory(static_cast<BSTR>(markup) + i * StaticLength(item), item, StaticLength(item) * sizeof(WCHAR));
	}
	Check(FindField(dom, L"many", &panel));
	Check(panel->put_innerHTML(markup));
	Check(panel.QueryInterface(&source));
	Check(source->cloneNode(VARIANT_TRUE, &copy));
	Check(dom->createDocumentFragment(&fragment));
	Check(fragment.QueryInterface(&nodes));
	Check(fragment.QueryInterface(&query));
	Check(nodes->appendChild(copy, &result));
	// The other fragment still contains #nested. Only this one contains i.
	VerifyShell(S_OK == other->querySelector(CStackBSTR(L"i"), &first) && !first);
	VerifyShell(S_OK == query->querySelector(CStackBSTR(L"#nested"), &first) && !first);
	VerifyShell(HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA) == query->querySelectorAll(CStackBSTR(L"*"), &matches) && !matches);
	VerifyShell(HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA) == query->querySelector(expensive, &first) && !first);
	Check(query->querySelectorAll(CStackBSTR(L"i"), &matches));
	VerifyShell(S_OK == matches->get_length(&count) && 4096 == count);
	VerifyShell(S_OK == query->querySelector(CStackBSTR(L"i"), &first) && first && MatchAt(matches, 0, first));
	wprintf(L"PASS fragment query work budget, result limit, no partial output and recovery\n");

Cleanup:
	return hr;
}

struct FragmentEditThread
{
	IHTMLElement* label;
	IHTMLDOMNode* parent;
	IHTMLDOMNode* text;
};

static DWORD WINAPI WrongThreadFragmentEdit (void* data)
{
	FragmentEditThread& test = *static_cast<FragmentEditThread*>(data);
	CStackBSTR value(L"worker");
	IHTMLDOMNode* result = reinterpret_cast<IHTMLDOMNode*>(data);
	return RPC_E_WRONG_THREAD == test.label->put_id(value) &&
		RPC_E_WRONG_THREAD == test.label->put_innerText(value) &&
		RPC_E_WRONG_THREAD == test.label->put_innerHTML(value) &&
		RPC_E_WRONG_THREAD == test.parent->appendChild(test.text, &result) && !result;
}

static HRESULT CheckFragmentChildren (IHTMLDocument3* dom, IHTMLDocument3* ids, IHTMLElement* label)
{
	HRESULT hr;
	TStackRef<IHTMLDOMNode> parent;
	TStackRef<IHTMLDOMNode> old;
	TStackRef<IHTMLDOMNode> text;
	TStackRef<IHTMLDOMNode> extra;
	TStackRef<IHTMLDOMNode> result;
	TStackRef<IHTMLDOMTextNode> characters;
	TStackRef<IHTMLDocument2> donor;
	TStackRef<IHTMLDOMNode> nodes;
	TStackRef<IHTMLElement> item;
	TStackRef<IHTMLElement> found;
	CStackBSTR literal(L"<b>&");
	CStackBSTR read;
	VARIANT before = {VT_DISPATCH};
	FragmentEditThread test;
	HANDLE worker = NULL;
	DWORD code;
	Check(label->QueryInterface(&parent));
	Check(parent->get_firstChild(&old));
	VerifyShell(old);
	Check(dom->createTextNode(CStackBSTR(L"added"), &text));
	test.label = label;
	test.parent = parent;
	test.text = text;
	worker = CreateThread(NULL, 0, WrongThreadFragmentEdit, &test, 0, NULL);
	VerifyShell(worker && WAIT_OBJECT_0 == WaitForSingleObject(worker, INFINITE));
	VerifyShell(GetExitCodeThread(worker, &code) && code == 1);
	VerifyShell(S_OK == parent->removeChild(old, &result) && result == static_cast<IHTMLDOMNode*>(old));
	result.Release();
	VerifyShell(S_OK == parent->appendChild(text, &result) && result == static_cast<IHTMLDOMNode*>(text));
	result.Release();
	Check(text.QueryInterface(&characters));
	Check(characters->put_data(literal));
	VerifyShell(S_OK == characters->get_data(&read) && !lstrcmpW(read, literal));
	read.Clear();
	VerifyShell(FAILED(characters->splitText(1, &result)) && !result);
	before.pdispVal = text;
	Check(parent->insertBefore(old, before, &result));
	result.Release();
	VerifyShell(S_OK == old->get_nextSibling(&result) && result == static_cast<IHTMLDOMNode*>(text));
	result.Release();
	Check(dom->createDocumentFragment(&donor));
	Check(donor.QueryInterface(&nodes));
	Check(donor->createElement(CStackBSTR(L"span"), &item));
	Check(item->put_id(CStackBSTR(L"extra")));
	Check(item.QueryInterface(&extra));
	Check(nodes->appendChild(extra, &result));
	result.Release();
	Check(parent->appendChild(nodes, &result));
	result.Release();
	VerifyShell(S_OK == ids->getElementById(CStackBSTR(L"extra"), &found) && found == static_cast<IHTMLElement*>(item));
	found.Release();
	VerifyShell(S_OK == parent->replaceChild(extra, old, &result) && result == static_cast<IHTMLDOMNode*>(old));
	result.Release();
	VerifyShell(S_OK == extra->get_nextSibling(&result) && result == static_cast<IHTMLDOMNode*>(text));
	result.Release();
	VerifyShell(S_OK == extra->removeNode(VARIANT_TRUE, &result) && result == static_cast<IHTMLDOMNode*>(extra));
	result.Release();
	VerifyShell(S_OK == ids->getElementById(CStackBSTR(L"extra"), &found) && !found);
	Check(label->put_innerText(literal));
	VerifyShell(S_OK == label->get_innerHTML(&read) && wcsstr(read, L"&lt;b") && wcsstr(read, L"&amp;"));
	read.Clear();
	VerifyShell(S_OK == label->get_innerText(&read) && !lstrcmpW(read, literal));
	wprintf(L"PASS fragment edit text, child order, replacement, fragment donor, identity and STA\n");

Cleanup:
	if(worker)
	{
		CloseHandle(worker);
	}
	return hr;
}

static HRESULT CheckFragmentRollback (IHTMLDocument2* fragment, IHTMLElement* label, IHTMLDOMNode* panel)
{
	HRESULT hr;
	TStackRef<IHTMLDOMNode> parent;
	TStackRef<IHTMLDOMNode> bad;
	TStackRef<IHTMLDOMNode> result;
	TStackRef<IHTMLElement> unsafe;
	CStackBSTR blocked(L"blocked()");
	VARIANT value = {VT_BSTR};
	CStackBSTR before;
	CStackBSTR after;
	CStackBSTR oversized;
	CStackBSTR deep;
	static const WCHAR tag[] = L"<div>";
	Check(label->QueryInterface(&parent));
	Check(label->get_innerHTML(&before));
	value.bstrVal = blocked;
	VerifyShell(E_ACCESSDENIED == label->setAttribute(CStackBSTR(L"onclick"), value, 0));
	VerifyShell(E_ACCESSDENIED == label->put_innerHTML(CStackBSTR(L"<b>partial</b><img src='blocked'>")));
	Check(fragment->createElement(CStackBSTR(L"span"), &unsafe));
	Check(unsafe->setAttribute(CStackBSTR(L"onclick"), value, 0));
	Check(unsafe.QueryInterface(&bad));
	VerifyShell(E_ACCESSDENIED == parent->appendChild(bad, &result) && !result);
	VerifyShell(S_OK == bad->get_parentNode(&result) && !result);
	VerifyShell(E_INVALIDARG == parent->appendChild(panel, &result) && !result);
	// The markup fits on its own but exceeds the combined depth under this label.
	deep.Attach(SysAllocStringLen(NULL, 254 * StaticLength(tag)));
	CheckAlloc(deep);
	for(UINT i = 0; i < 254; ++i)
	{
		CopyMemory(static_cast<BSTR>(deep) + i * StaticLength(tag), tag, StaticLength(tag) * sizeof(WCHAR));
	}
	VerifyShell(HRESULT_FROM_WIN32(ERROR_STACK_OVERFLOW) == label->put_innerHTML(deep));
	oversized.Attach(SysAllocStringLen(NULL, 8 * 1024 * 1024 + 1));
	CheckAlloc(oversized);
	VerifyShell(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) == label->put_innerText(oversized));
	VerifyShell(S_OK == label->get_innerHTML(&after) && !lstrcmpW(before, after));
	Check(label->put_innerHTML(CStackBSTR(L"<b id='inside'>ready</b>")));
	wprintf(L"PASS fragment edit protected attributes and markup, cycle, depth, size, rollback and retry\n");

Cleanup:
	return hr;
}

static HRESULT TestFragmentEdits (IOleObject* control)
{
	static const WCHAR page[] = L"<!doctype html><div id='panel'><span id='label'>seed</span>"
		L"<input id='sibling' value='guest'><select id='protected'><option>one</option></select></div><div id='dest'></div>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> document;
	TStackRef<IHTMLDocument2> mode;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<IHTMLDocument2> fragment;
	TStackRef<IHTMLDocument3> ids;
	TStackRef<IDocumentSelector> query;
	TStackRef<IHTMLDOMNode> root;
	TStackRef<IHTMLDOMNode> source;
	TStackRef<IHTMLDOMNode> panel;
	TStackRef<IHTMLDOMNode> child;
	TStackRef<IHTMLDOMNode> result;
	TStackRef<IHTMLDOMNode> destination;
	TStackRef<IHTMLElement> top;
	TStackRef<IHTMLElement> label;
	TStackRef<IHTMLElement> duplicate;
	TStackRef<IHTMLInputElement> sibling;
	TStackRef<IHTMLElement> choices;
	TStackRef<IHTMLElement> found;
	TStackRef<IHTMLElement> inside;
	TStackRef<IHTMLDOMChildrenCollection> saved;
	TStackRef<ITritonAttributeSource> attributes;
	TStackRef<ITritonAttributeNameSnapshot> names;
	CStackBSTR original;
	CStackBSTR before;
	CStackBSTR after;
	CStackBSTR markup;
	CStackBSTR read;
	CStackBSTR id(L"label");
	CStackBSTR key(L"updated.id");
	CStackBSTR title(L"caption");
	CStackBSTR data(L"data-field");
	VARIANT value = {VT_BSTR};
	VARIANT_BOOL state;
	LONG count;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&document));
	Check(document.QueryInterface(&mode));
	Check(document.QueryInterface(&dom));
	Check(document.QueryInterface(&authored));
	Check(document.QueryInterface(&persist));
	Check(authored->CopyAuthoredMarkup(&before, &original));
	Check(dom->createDocumentFragment(&fragment));
	Check(fragment.QueryInterface(&root));
	Check(fragment.QueryInterface(&ids));
	Check(fragment.QueryInterface(&query));
	Check(FindField(dom, L"panel", &source));
	Check(source->cloneNode(VARIANT_TRUE, &panel));
	Check(panel.QueryInterface(&top));
	Check(top->put_title(CStackBSTR(L"before")));
	Check(root->appendChild(panel, &result));
	result.Release();
	Check(FindField(ids, L"sibling", &sibling));
	Check(sibling->put_value(CStackBSTR(L"edited")));
	Check(FindField(ids, L"protected", &choices));
	VerifyShell(E_ACCESSDENIED == choices->put_innerHTML(CStackBSTR(L"<option>two</option>")));
	VerifyShell(E_ACCESSDENIED == choices->put_innerText(title));
	Check(top->put_title(title));
	VerifyShell(S_OK == top->get_title(&read) && !lstrcmpW(read, title));
	read.Clear();
	Check(ids->getElementById(id, &label));
	VerifyShell(label);
	Check(query->querySelectorAll(CStackBSTR(L"#panel, #label"), &saved));
	Check(fragment->createElement(CStackBSTR(L"div"), &duplicate));
	Check(duplicate->put_id(id));
	Check(duplicate.QueryInterface(&child));
	Check(root->appendChild(child, &result));
	result.Release();
	Check(label->put_id(key));
	VerifyShell(S_OK == ids->getElementById(key, &found) && found == static_cast<IHTMLElement*>(label));
	found.Release();
	VerifyShell(S_OK == ids->getElementById(id, &found) && found == static_cast<IHTMLElement*>(duplicate));
	found.Release();
	Check(label->put_className(CStackBSTR(L"ready")));
	VerifyShell(S_OK == query->querySelector(CStackBSTR(L"#panel > .ready"), &found) && found == static_cast<IHTMLElement*>(label));
	found.Release();
	Check(label->put_title(title));
	value.bstrVal = title;
	Check(label->setAttribute(data, value, 0));
	VerifyShell(S_OK == query->querySelector(CStackBSTR(L"[title=caption] > [data-field=caption]"), &found) && found == static_cast<IHTMLElement*>(label));
	found.Release();
	Check(label.QueryInterface(&attributes));
	Check(attributes->GetAttributeNames(&names));
	VerifyShell(S_OK == names->get_length(&count) && count == 4);
	VerifyShell(S_OK == label->removeAttribute(data, 0, &state) && state);
	VerifyShell(S_OK == query->querySelector(CStackBSTR(L"[data-field]"), &found) && !found);
	VerifyShell(S_OK == names->get_length(&count) && count == 4);
	names.Release();
	Check(attributes->GetAttributeNames(&names));
	VerifyShell(S_OK == names->get_length(&count) && count == 3);
	Check(CheckFragmentChildren(dom, ids, label));
	Check(CheckFragmentRollback(fragment, label, panel));
	Check(ids->getElementById(CStackBSTR(L"inside"), &inside));
	VerifyShell(inside && MatchAt(saved, 0, top) && MatchAt(saved, 1, label));
	saved.Release();
	Check(query->querySelectorAll(CStackBSTR(L"#inside"), &saved));
	Check(label->put_innerHTML(CStackBSTR(L"<b id='inside'>replacement</b>")));
	Check(ids->getElementById(CStackBSTR(L"inside"), &found));
	VerifyShell(found && found != static_cast<IHTMLElement*>(inside) && MatchAt(saved, 0, inside));
	found.Release();
	VerifyShell(S_OK == dom->getElementById(key, &found) && !found);
	Check(FindField(dom, L"dest", &destination));
	Check(destination->appendChild(root, &result));
	result.Release();
	VerifyShell(S_OK == ids->getElementById(key, &found) && !found);
	VerifyShell(S_OK == dom->getElementById(key, &found) && found == static_cast<IHTMLElement*>(label));
	found.Release();
	VerifyShell(S_OK == sibling->get_value(&read) && !lstrcmpW(read, L"edited"));
	read.Clear();
	VerifyShell(S_OK == sibling->get_defaultValue(&read) && !lstrcmpW(read, L"guest"));
	read.Clear();
	Check(label->put_innerText(title));
	Check(root->appendChild(panel, &result));
	result.Release();
	Check(label->put_id(CStackBSTR(L"again")));
	VerifyShell(S_OK == ids->getElementById(CStackBSTR(L"again"), &found) && found == static_cast<IHTMLElement*>(label));
	found.Release();
	VerifyShell(S_OK == ids->getElementById(key, &found) && !found);
	Check(authored->CopyAuthoredMarkup(&after, &markup));
	VerifyShell(!lstrcmpW(before, after) && !lstrcmpW(original, markup));
	VerifyShell(S_FALSE == persist->IsDirty() && !GetModuleHandleW(L"chakra.dll"));
	VerifyShell(S_OK == mode->queryCommandEnabled(CStackBSTR(L"Undo"), &state) && !state);
	VerifyShell(S_OK == mode->queryCommandEnabled(CStackBSTR(L"Redo"), &state) && !state);
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	VerifyShell(FAILED(label->put_title(title)));
	VerifyShell(FAILED(label->put_innerText(title)));
	VerifyShell(FAILED(label->put_innerHTML(title)));
	VerifyShell(FAILED(panel->appendChild(child, &result)) && !result);
	wprintf(L"PASS fragment edit IDs, classes, attributes, snapshots, inert HTML, transfer, reuse, history and reload\n");

Cleanup:
	return hr;
}

static HRESULT DispatchPlacement (IHTMLElement* target, LPOLESTR name, BSTR position, BSTR text)
{
	HRESULT hr;
	DISPID member;
	DISPID put = DISPID_PROPERTYPUT;
	VARIANT args[2] = {0};
	DISPPARAMS params = {args, NULL, 2, 0};
	Check(target->GetIDsOfNames(IID_NULL, &name, 1, LOCALE_USER_DEFAULT, &member));
	args[0].vt = VT_BSTR;
	args[0].bstrVal = text;
	if(position)
	{
		args[1].vt = VT_BSTR;
		args[1].bstrVal = position;
	}
	else
	{
		params.cArgs = 1;
		params.cNamedArgs = 1;
		params.rgdispidNamedArgs = &put;
	}
	hr = target->Invoke(member, IID_NULL, LOCALE_USER_DEFAULT, position ? DISPATCH_METHOD : DISPATCH_PROPERTYPUT,
		&params, NULL, NULL, NULL);

Cleanup:
	return hr;
}

static HRESULT CheckPlacementOrder (IHTMLElement* target, bool dispatch)
{
	static const PCWSTR positions[] = {L"beforebegin", L"afterbegin", L"beforeend", L"afterend"};
	HRESULT hr;
	TStackRef<IHTMLDOMNode> node;
	CStackBSTR literal(L"<tag>&\n\x2603");
	CStackBSTR markup(L"<b>bold</b>");
	Check(target->QueryInterface(&node));
	for(UINT i = 0; i < ARRAYSIZE(positions); ++i)
	{
		CStackBSTR at(positions[i]);
		CStackBSTR read;
		TStackRef<IHTMLDOMNode> text;
		TStackRef<IHTMLDOMNode> sibling;
		TStackRef<IHTMLDOMTextNode> data;
		TStackRef<IHTMLElement> bold;
		if(dispatch)
		{
			Check(DispatchPlacement(target, L"insertAdjacentHTML", at, markup));
			Check(DispatchPlacement(target, L"insertAdjacentText", at, literal));
		}
		else
		{
			Check(target->insertAdjacentHTML(at, markup));
			Check(target->insertAdjacentText(at, literal));
		}
		// Empty insertions leave the literal node nearest the insertion point.
		VerifyShell(S_OK == target->insertAdjacentText(at, NULL));
		VerifyShell(S_OK == target->insertAdjacentHTML(at, NULL));
		switch(i)
		{
		case 0:
			Check(node->get_previousSibling(&text));
			break;
		case 1:
			Check(node->get_firstChild(&text));
			break;
		case 2:
			Check(node->get_lastChild(&text));
			break;
		case 3:
			Check(node->get_nextSibling(&text));
			break;
		}
		VerifyShell(text);
		Check(text.QueryInterface(&data));
		VerifyShell(S_OK == data->get_data(&read) && !lstrcmpW(read, literal));
		read.Clear();
		if(i == 0 || i == 2)
		{
			Check(text->get_previousSibling(&sibling));
		}
		else
		{
			Check(text->get_nextSibling(&sibling));
		}
		VerifyShell(sibling);
		Check(sibling.QueryInterface(&bold));
		VerifyShell(S_OK == bold->get_innerHTML(&read) && !lstrcmpW(read, L"bold"));
	}

Cleanup:
	return hr;
}

static DWORD WINAPI WrongThreadPlacement (void* data)
{
	IHTMLElement* element = static_cast<IHTMLElement*>(data);
	CStackBSTR before(L"beforebegin");
	CStackBSTR text(L"wrong");
	return RPC_E_WRONG_THREAD == element->insertAdjacentText(before, text) &&
		RPC_E_WRONG_THREAD == element->insertAdjacentHTML(before, text) &&
		RPC_E_WRONG_THREAD == element->put_outerHTML(text);
}

static HRESULT CheckPlacementFailures (IHTMLDocument3* ids, IHTMLElement* top, IHTMLElement* slot)
{
	static const WCHAR tag[] = L"<div>";
	HRESULT hr;
	TStackRef<IHTMLElement> field;
	TStackRef<IHTMLElement> choices;
	TStackRef<IHTMLElement> match;
	CStackBSTR first(L"afterbegin");
	CStackBSTR beside(L"beforebegin");
	CStackBSTR content(L"<i>retry</i>");
	CStackBSTR before;
	CStackBSTR after;
	CStackBSTR deep;
	CStackBSTR oversized;
	HANDLE worker = NULL;
	DWORD code;
	Check(top->get_outerHTML(&before));
	worker = CreateThread(NULL, 0, WrongThreadPlacement, top, 0, NULL);
	VerifyShell(worker && WAIT_OBJECT_0 == WaitForSingleObject(worker, INFINITE));
	VerifyShell(GetExitCodeThread(worker, &code) && 1 == code);
	VerifyShell(E_INVALIDARG == top->insertAdjacentHTML(CStackBSTR(L"replace"), content));
	VerifyShell(E_INVALIDARG == slot->insertAdjacentText(CStackBSTR(L"invalid"), content));
	Check(FindField(ids, L"entry", &field));
	Check(FindField(ids, L"choices", &choices));
	VerifyShell(E_INVALIDARG == field->insertAdjacentHTML(first, content));
	VerifyShell(E_INVALIDARG == field->insertAdjacentText(first, content));
	VerifyShell(E_ACCESSDENIED == choices->insertAdjacentText(first, content));
	VerifyShell(E_ACCESSDENIED == choices->insertAdjacentHTML(first, content));
	VerifyShell(E_ACCESSDENIED == top->insertAdjacentHTML(beside,
		CStackBSTR(L"<b id='partial'>one</b><script>blocked()</script>")));
	VerifyShell(E_ACCESSDENIED == top->put_outerHTML(CStackBSTR(L"<b>bad</b><div onclick='blocked()'></div>")));
	VerifyShell(E_ACCESSDENIED == slot->put_outerHTML(CStackBSTR(L"<b>bad</b><img src='blocked'>")));
	VerifyShell(E_ACCESSDENIED == top->insertAdjacentHTML(beside, CStackBSTR(L"<form></form>")));
	deep.Attach(SysAllocStringLen(NULL, 254 * StaticLength(tag)));
	CheckAlloc(deep);
	for(UINT i = 0; i < 254; ++i)
	{
		CopyMemory(static_cast<BSTR>(deep) + i * StaticLength(tag), tag, StaticLength(tag) * sizeof(WCHAR));
	}
	VerifyShell(HRESULT_FROM_WIN32(ERROR_STACK_OVERFLOW) == slot->insertAdjacentHTML(first, deep));
	oversized.Attach(SysAllocStringLen(NULL, 8 * 1024 * 1024 + 1));
	CheckAlloc(oversized);
	VerifyShell(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) == top->insertAdjacentText(beside, oversized));
	VerifyShell(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) == top->put_outerHTML(oversized));
	VerifyShell(S_OK == top->get_outerHTML(&after) && !lstrcmpW(before, after));
	VerifyShell(S_OK == ids->getElementById(CStackBSTR(L"partial"), &match) && !match);
	Check(FindField(ids, L"slot", &match));
	VerifyShell(match == slot);
	Check(slot->insertAdjacentHTML(first, content));
	wprintf(L"PASS fragment placement atomic rejection, protected targets, invalid positions, size, depth, STA and retry\n");

Cleanup:
	if(worker)
	{
		CloseHandle(worker);
	}
	return hr;
}

static HRESULT TestFragmentPlacement (IOleObject* control)
{
	static const WCHAR page[] = L"<!doctype html><div id='reference'><div>seed</div></div>"
		L"<div id='dest'></div><div id='final'></div>";
	static const WCHAR content[] = L"<div id='slot'>seed</div><input id='entry' value='guest'>"
		L"<select id='choices'><option>one</option></select><table><tbody id='rows'></tbody></table>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> document;
	TStackRef<IHTMLDocument2> mode;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<IHTMLDocument2> fragment;
	TStackRef<IHTMLDocument3> ids;
	TStackRef<IDocumentSelector> query;
	TStackRef<IHTMLDOMNode> root;
	TStackRef<IHTMLDOMNode> parent;
	TStackRef<IHTMLDOMNode> source;
	TStackRef<IHTMLDOMNode> clone;
	TStackRef<IHTMLDOMNode> result;
	TStackRef<IHTMLDOMNode> old;
	TStackRef<IHTMLDOMNode> panel;
	TStackRef<IHTMLElement> reference;
	TStackRef<IHTMLElement> live;
	TStackRef<IHTMLElement> copy;
	TStackRef<IHTMLElement> dest;
	TStackRef<IHTMLElement> top;
	TStackRef<IHTMLElement> slot;
	TStackRef<IHTMLElement> rows;
	TStackRef<IHTMLElement> edge;
	TStackRef<IHTMLElement> found;
	TStackRef<IHTMLStyle> style;
	TStackRef<IHTMLInputElement> field;
	CStackBSTR before;
	CStackBSTR original;
	CStackBSTR after;
	CStackBSTR markup;
	CStackBSTR expected;
	CStackBSTR read;
	CStackBSTR last(L"beforeend");
	CStackBSTR key(L"slot");
	VARIANT_BOOL state;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&document));
	Check(document.QueryInterface(&mode));
	Check(document.QueryInterface(&dom));
	Check(document.QueryInterface(&authored));
	Check(document.QueryInterface(&persist));
	Check(authored->CopyAuthoredMarkup(&before, &original));
	Check(dom->createDocumentFragment(&fragment));
	Check(fragment.QueryInterface(&root));
	Check(fragment.QueryInterface(&ids));
	Check(fragment.QueryInterface(&query));

	// The same tree order and escaping must result when assembled off the page.
	Check(FindField(dom, L"reference", &reference));
	Check(reference.QueryInterface(&parent));
	Check(parent->get_firstChild(&source));
	Check(source.QueryInterface(&live));
	Check(source->cloneNode(VARIANT_TRUE, &clone));
	Check(clone.QueryInterface(&copy));
	Check(root->appendChild(clone, &result));
	result.Release();
	Check(CheckPlacementOrder(copy, true));
	Check(CheckPlacementOrder(live, false));
	Check(reference->get_innerHTML(&expected));
	VerifyShell(wcsstr(expected, L"&lt;tag") && wcsstr(expected, L"&amp;"));
	Check(FindField(dom, L"dest", &dest));
	parent.Release();
	Check(dest.QueryInterface(&parent));
	Check(parent->appendChild(root, &result));
	result.Release();
	VerifyShell(S_OK == dest->get_innerHTML(&read) && !lstrcmpW(expected, read));
	read.Clear();
	VerifyShell(S_OK == root->get_firstChild(&result) && !result);
	wprintf(L"PASS fragment placement all positions, Automation, literal Unicode and line breaks, live order and escaping\n");

	Check(fragment->createElement(CStackBSTR(L"div"), &top));
	Check(top->put_id(CStackBSTR(L"panel")));
	Check(top.QueryInterface(&panel));
	Check(root->appendChild(panel, &result));
	result.Release();
	Check(top->put_innerHTML(CStackBSTR(content)));
	Check(FindField(ids, L"slot", &slot));
	Check(FindField(ids, L"entry", &field));
	Check(field->put_value(CStackBSTR(L"typing")));
	Check(top->get_style(&style));
	Check(style->put_cssText(CStackBSTR(L"width:111px")));
	Check(CheckPlacementFailures(ids, top, slot));
	Check(CheckPlacementOrder(slot, false));
	Check(slot.QueryInterface(&old));
	Check(slot->put_outerHTML(CStackBSTR(L"<span id='slot'>new</span>text<i id='next'>second</i>")));
	VerifyShell(S_OK == old->get_parentNode(&result) && !result);
	old.Release();
	Check(query->querySelector(CStackBSTR(L"#panel > #slot"), &found));
	VerifyShell(found && found != static_cast<IHTMLElement*>(slot));
	Check(found->get_innerHTML(&read));
	VerifyShell(!lstrcmpW(read, L"new"));
	read.Clear();
	found.Release();
	Check(FindField(ids, L"rows", &rows));
	Check(rows->insertAdjacentHTML(last, CStackBSTR(L"<tr><td id='cell'>value</td></tr>")));
	Check(query->querySelector(CStackBSTR(L"#rows > tr > #cell"), &found));
	VerifyShell(found);
	found.Release();
	wprintf(L"PASS fragment placement nested replacement, detached identity, fresh queries and table context\n");

	Check(top->insertAdjacentHTML(CStackBSTR(L"afterend"), CStackBSTR(L"<div id='edge'></div>")));
	Check(FindField(ids, L"edge", &edge));
	Check(edge.QueryInterface(&old));
	Check(DispatchPlacement(edge, L"outerHTML", NULL,
		CStackBSTR(L"left<b id='edge'>first</b><i id='remove'>second</i>right")));
	VerifyShell(S_OK == old->get_parentNode(&result) && !result);
	Check(FindField(ids, L"edge", &found));
	VerifyShell(found != static_cast<IHTMLElement*>(edge));
	found.Release();
	Check(FindField(ids, L"remove", &found));
	Check(found->put_outerHTML(NULL));
	found.Release();
	VerifyShell(S_OK == ids->getElementById(CStackBSTR(L"remove"), &found) && !found);
	VerifyShell(S_OK == dom->getElementById(key, &found) && !found);
	parent.Release();
	Check(FindField(dom, L"final", &parent));
	Check(parent->appendChild(root, &result));
	result.Release();
	Check(parent.QueryInterface(&found));
	Check(found->get_innerHTML(&read));
	VerifyShell(wcsstr(read, L"</div>left<b id=\"edge\">first</b>right") && !wcsstr(read, L"<body"));
	read.Clear();
	found.Release();
	Check(FindField(dom, L"panel", &found));
	VerifyShell(found == static_cast<IHTMLElement*>(top));
	Check(style->get_cssText(&read));
	VerifyShell(wcsstr(read, L"111px"));
	read.Clear();
	VerifyShell(S_OK == field->get_value(&read) && !lstrcmpW(read, L"typing"));
	read.Clear();
	VerifyShell(S_OK == field->get_defaultValue(&read) && !lstrcmpW(read, L"guest"));
	wprintf(L"PASS fragment placement root replacement, multiple siblings, empty removal, retained style and form state\n");

	Check(root->appendChild(panel, &result));
	result.Release();
	Check(authored->CopyAuthoredMarkup(&after, &markup));
	VerifyShell(!lstrcmpW(before, after) && !lstrcmpW(original, markup));
	VerifyShell(S_FALSE == persist->IsDirty() && !GetModuleHandleW(L"chakra.dll"));
	VerifyShell(S_OK == mode->queryCommandEnabled(CStackBSTR(L"Undo"), &state) && !state);
	VerifyShell(S_OK == mode->queryCommandEnabled(CStackBSTR(L"Redo"), &state) && !state);
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	VerifyShell(FAILED(top->insertAdjacentText(last, key)));
	VerifyShell(FAILED(top->insertAdjacentHTML(CStackBSTR(L"beforebegin"), key)));
	VerifyShell(FAILED(top->put_outerHTML(key)));
	wprintf(L"PASS fragment placement authored source, clean state, history, script denial and retired owner\n");

Cleanup:
	return hr;
}

static HRESULT TestFragmentQueries (IOleObject* control)
{
	static const WCHAR page[] = L"<!doctype html><div id='outside' class='part'></div><div id='dest'></div>"
		L"<div id='first' class='part'><span id='nested' class='part' hidden data-key='k'>Hidden</span></div>"
		L"<div id='many'></div>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IHTMLDocument2> mode;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<IHTMLDocument2> fragment;
	TStackRef<IHTMLDocument3> ids;
	TStackRef<IDocumentSelector> query;
	TStackRef<ITritonDocumentEvents> events;
	TStackRef<IUnknown> identity;
	TStackRef<IUnknown> other;
	TStackRef<IHTMLDOMNode> nodes;
	TStackRef<IHTMLDOMNode> source;
	TStackRef<IHTMLDOMNode> clone;
	TStackRef<IHTMLDOMNode> child;
	TStackRef<IHTMLDOMNode> text;
	TStackRef<IHTMLDOMNode> result;
	TStackRef<IHTMLDOMNode> dest;
	TStackRef<IElementSelector> target;
	TStackRef<IHTMLElement> first;
	TStackRef<IHTMLElement> nested;
	TStackRef<IHTMLElement> last;
	TStackRef<IHTMLElement> duplicate;
	TStackRef<IHTMLElement> found;
	TStackRef<IHTMLDOMChildrenCollection> saved;
	TStackRef<IHTMLDOMChildrenCollection> current;
	TStackRef<ITritonAttributeSource> attributes;
	TStackRef<ITritonAttributeNameSnapshot> names;
	CStackBSTR before;
	CStackBSTR original;
	CStackBSTR after;
	CStackBSTR markup;
	CStackBSTR selector(L".part, #nested");
	CStackBSTR literal(L"item.a:[b]");
	FragmentThreadCheck test;
	HANDLE worker = NULL;
	DWORD code;
	LONG count;
	VARIANT_BOOL state;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&document));
	Check(document.QueryInterface(&dom));
	Check(document.QueryInterface(&mode));
	Check(document.QueryInterface(&authored));
	Check(document.QueryInterface(&persist));
	Check(authored->CopyAuthoredMarkup(&before, &original));
	Check(dom->createDocumentFragment(&fragment));
	Check(fragment.QueryInterface(&nodes));
	Check(fragment.QueryInterface(&ids));
	Check(nodes.QueryInterface(&query));
	Check(fragment.QueryInterface(&identity));
	Check(query.QueryInterface(&other));
	VerifyShell(static_cast<IUnknown*>(identity) == static_cast<IUnknown*>(other));
	VerifyShell(E_NOINTERFACE == query.QueryInterface(&events));
	Check(CheckEmptyFragment(query, ids));

	// Search a clone with the same IDs as the page, plus a text sibling
	// and a second root. Keep these interfaces through insertion and reuse.
	Check(FindField(dom, L"first", &source));
	Check(source->cloneNode(VARIANT_TRUE, &clone));
	Check(clone.QueryInterface(&first));
	Check(nodes->appendChild(clone, &result));
	result.Release();
	Check(dom->createTextNode(CStackBSTR(L"between"), &text));
	Check(nodes->appendChild(text, &result));
	result.Release();
	Check(fragment->createElement(CStackBSTR(L"div"), &last));
	Check(last->put_id(CStackBSTR(L"last")));
	Check(last->put_className(CStackBSTR(L"part")));
	Check(last.QueryInterface(&child));
	Check(nodes->appendChild(child, &result));
	result.Release();
	child.Release();
	Check(clone->get_firstChild(&child));
	Check(child.QueryInterface(&nested));
	VerifyShell(S_OK == ids->getElementById(CStackBSTR(L"first"), &found) && found == static_cast<IHTMLElement*>(first));
	found.Release();
	VerifyShell(S_OK == ids->getElementById(CStackBSTR(L"nested"), &found) && found == static_cast<IHTMLElement*>(nested));
	Check(found.QueryInterface(&attributes));
	Check(attributes->GetAttributeNames(&names));
	VerifyShell(S_OK == names->get_length(&count) && 4 == count);
	found.Release();
	VerifyShell(S_OK == ids->getElementById(CStackBSTR(L"outside"), &found) && !found);
	VerifyShell(S_OK == query->querySelector(CStackBSTR(L"#outside, :scope, :scope > .part"), &found) && !found);
	Check(query->querySelector(CStackBSTR(L"div > span[hidden]"), &found));
	VerifyShell(found == static_cast<IHTMLElement*>(nested));
	found.Release();
	Check(query->querySelector(selector, &found));
	VerifyShell(found == static_cast<IHTMLElement*>(first));
	found.Release();
	Check(query->querySelectorAll(selector, &saved));
	VerifyShell(S_OK == saved->get_length(&count) && 3 == count);
	VerifyShell(MatchAt(saved, 0, first) && MatchAt(saved, 1, nested) && MatchAt(saved, 2, last));
	Check(CheckFragmentDispatch(fragment, first, nested, last));
	test.query = query;
	test.ids = ids;
	worker = CreateThread(NULL, 0, WrongThreadFragment, &test, 0, NULL);
	VerifyShell(worker && WAIT_OBJECT_0 == WaitForSingleObject(worker, INFINITE));
	VerifyShell(GetExitCodeThread(worker, &code) && 1 == code);
	wprintf(L"PASS fragment query empty, hidden and multiple roots, identity, order, Automation and STA\n");

	Check(FindField(dom, L"dest", &dest));
	Check(dest.QueryInterface(&target));
	Check(dest->appendChild(nodes, &result));
	result.Release();
	Check(CheckEmptyFragment(query, ids));
	Check(target->querySelectorAll(selector, &current));
	VerifyShell(S_OK == current->get_length(&count) && 3 == count);
	VerifyShell(MatchAt(current, 0, first) && MatchAt(current, 1, nested) && MatchAt(current, 2, last));
	current.Release();
	child.Release();
	for(int i = 0; i < 3; ++i)
	{
		TStackRef<IHTMLElement> item;
		TStackRef<IHTMLDOMNode> node;
		Check(fragment->createElement(CStackBSTR(L"div"), &item));
		CStackBSTR name(i ? static_cast<PCWSTR>(literal) : L"nested");
		Check(item->put_id(name));
		Check(item.QueryInterface(&node));
		Check(nodes->appendChild(node, &result));
		if(i == 1)
		{
			duplicate.Set(item);
		}
		result.Release();
	}
	Check(ids->getElementById(CStackBSTR(L"nested"), &found));
	VerifyShell(found && found != static_cast<IHTMLElement*>(nested));
	found.Release();
	Check(ids->getElementById(literal, &found));
	VerifyShell(found == static_cast<IHTMLElement*>(duplicate));
	found.Release();
	VerifyShell(S_OK == ids->getElementById(CStackBSTR(L"Item.a:[b]"), &found) && !found);
	Check(query->querySelectorAll(selector, &current));
	VerifyShell(S_OK == current->get_length(&count) && 1 == count);
	current.Release();
	VerifyShell(MatchAt(saved, 0, first) && MatchAt(saved, 1, nested) && MatchAt(saved, 2, last));
	Check(CheckFragmentLimits(dom, query));
	Check(authored->CopyAuthoredMarkup(&after, &markup));
	VerifyShell(!lstrcmpW(before, after) && !lstrcmpW(original, markup));
	VerifyShell(S_FALSE == persist->IsDirty() && !GetModuleHandleW(L"chakra.dll"));
	VerifyShell(S_OK == mode->queryCommandEnabled(CStackBSTR(L"Undo"), &state) && !state);
	VerifyShell(S_OK == mode->queryCommandEnabled(CStackBSTR(L"Redo"), &state) && !state);
	Check(loader->LoadHtml(SLP(L"<!doctype html><div id='nested'></div>"), L"about:blank"));
	PumpHostEvents();
	VerifyShell(FAILED(ids->getElementById(literal, &found)) && !found);
	VerifyShell(FAILED(query->querySelector(selector, &found)) && !found);
	VerifyShell(FAILED(query->querySelectorAll(selector, &current)) && !current);
	wprintf(L"PASS fragment query insertion, static results, literal IDs, reuse, history and reload\n");

Cleanup:
	if(worker)
	{
		CloseHandle(worker);
	}
	return hr;
}

static HRESULT TestSelectors (IHTMLDocument3* dom, IDocumentSelector* document)
{
	HRESULT hr;
	TStackRef<IElementSelector> scope;
	TStackRef<IHTMLElement> first;
	TStackRef<IHTMLElement> second;
	TStackRef<IHTMLElement> found;
	TStackRef<IHTMLDOMChildrenCollection> list;
	TStackRef<IHTMLDOMChildrenCollection> empty;
	TStackRef<IHTMLDOMChildrenCollection> replaced;
	TStackRef<IHTMLInputElement> box;
	TStackRef<IDispatch> item;
	TStackRef<IUnknown> enumeration;
	TStackRef<IEnumVARIANT> iterator;
	CStackBSTR selector(L".match");
	CStackBSTR invalid;
	VARIANT value = {0};
	VARIANT arg = {VT_BSTR};
	DISPPARAMS args = {&arg, NULL, 1, 0};
	LPOLESTR name = L"querySelector";
	DISPID id;
	LONG n;
	DWORD result;
	HANDLE worker = NULL;
	Check(FindField(dom, L"group", &scope));
	Check(FindField(dom, L"first", &first));
	Check(FindField(dom, L"second", &second));
	Check(document->querySelector(selector, &found));
	VerifyShell(HostElementId(found, L"outside"));
	found.Release();
	Check(scope->querySelector(CStackBSTR(L":scope > span[data-key='one']"), &found));
	VerifyShell(found == static_cast<IHTMLElement*>(first));
	found.Release();
	VerifyShell(S_OK == scope->querySelector(CStackBSTR(L"#outside, #group"), &found) && !found);
	Check(scope->querySelectorAll(CStackBSTR(L"#second, .match, #first"), &list));
	VerifyShell(list && S_OK == list->get_length(&n) && n == 2);
	VerifyShell(MatchAt(list, 0, first) && MatchAt(list, 1, second));
	VerifyShell(S_OK == list->item(2, &item) && !item);
	Check(list->get__newEnum(&enumeration));
	Check(enumeration.QueryInterface(&iterator));
	VerifyShell(S_OK == iterator->Next(1, &value, NULL) && value.vt == VT_DISPATCH);
	VariantClear(&value);
	Check(document->querySelectorAll(CStackBSTR(L".not-present"), &empty));
	VerifyShell(empty && S_OK == empty->get_length(&n) && !n);
	empty.Release();
	VerifyShell(E_INVALIDARG == document->querySelectorAll(CStackBSTR(L"div, ["), &empty) && !empty);
	VerifyShell(E_INVALIDARG == scope->querySelector(NULL, &found) && !found);
	invalid.Attach(SysAllocStringLen(L"a\0b", 3));
	VerifyShell(E_INVALIDARG == scope->querySelector(invalid, &found) && !found);
	invalid.Clear();
	invalid.Attach(SysAllocStringLen(NULL, 4097));
	CheckAlloc(invalid);
	VerifyShell(E_INVALIDARG == document->querySelector(invalid, &found) && !found);
	worker = CreateThread(NULL, 0, WrongThreadSelector, document, 0, NULL);
	VerifyShell(worker && WAIT_OBJECT_0 == WaitForSingleObject(worker, 5000));
	VerifyShell(GetExitCodeThread(worker, &result) && RPC_E_WRONG_THREAD == static_cast<HRESULT>(result));
	Check(scope->GetIDsOfNames(IID_NULL, &name, 1, LOCALE_USER_DEFAULT, &id));
	arg.bstrVal = selector;
	Check(scope->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD, &args, &value, NULL, NULL));
	VerifyShell(VT_DISPATCH == value.vt && value.pdispVal);
	Check(value.pdispVal->QueryInterface(&found));
	VerifyShell(found == static_cast<IHTMLElement*>(first));
	VariantClear(&value);
	found.Release();
	Check(document->GetIDsOfNames(IID_NULL, &name, 1, LOCALE_USER_DEFAULT, &id));
	Check(document->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD, &args, &value, NULL, NULL));
	VerifyShell(VT_DISPATCH == value.vt && value.pdispVal);
	Check(value.pdispVal->QueryInterface(&found));
	VerifyShell(HostElementId(found, L"outside"));
	VariantClear(&value);
	found.Release();
	Check(FindField(dom, L"box", &box));
	Check(box->put_checked(VARIANT_TRUE));
	Check(document->querySelector(CStackBSTR(L"input:checked"), &found));
	VerifyShell(HostElementId(found, L"box"));
	found.Release();
	Check(first->put_outerHTML(CStackBSTR(L"<span id='new' class='match'>Replacement</span>")));
	Check(scope->querySelectorAll(selector, &replaced));
	VerifyShell(S_OK == replaced->get_length(&n) && n == 2);
	Check(FindField(dom, L"new", &found));
	VerifyShell(MatchAt(replaced, 0, found) && MatchAt(replaced, 1, second));
	VerifyShell(MatchAt(list, 0, first) && MatchAt(list, 1, second));
	wprintf(L"PASS selectors scope, order, deduplication, Automation, state, invalid input, STA and static snapshots\n");

Cleanup:
	if(worker)
	{
		CloseHandle(worker);
	}
	VariantClear(&value);
	return hr;
}

static HRESULT TestHostRange (IHTMLDocument3* dom, PCWSTR id)
{
	HRESULT hr;
	TStackRef<ITritonTextControl> range;
	TStackRef<IHTMLElement> element;
	CStackBSTR backward(L"backward");
	CStackBSTR direction;
	LONG n;
	LPOLESTR method = L"setSelectionRange";
	LPOLESTR property = L"selectionDirection";
	DISPID member;
	VARIANT arguments[3] = {0};
	VARIANT result = {0};
	DISPPARAMS args = {arguments, NULL, 3, 0};
	DISPPARAMS empty = {0};
	Check(FindField(dom, id, &element));
	Check(element.QueryInterface(&range));
	Check(range->setSelectionRange(2, 99, backward));
	VerifyShell(S_OK == range->get_selectionStart(&n) && 2 == n);
	VerifyShell(S_OK == range->get_selectionEnd(&n) && 6 == n);
	Check(range->get_selectionDirection(&direction));
	VerifyShell(!lstrcmpW(direction, backward));
	Check(range->put_selectionEnd(4));
	Check(range->put_selectionStart(1));
	VerifyShell(S_OK == range->get_selectionStart(&n) && 1 == n);
	VerifyShell(S_OK == range->get_selectionEnd(&n) && 4 == n);
	VerifyShell(E_INVALIDARG == range->setSelectionRange(0, 1, CStackBSTR(L"sideways")));
	Check(element->GetIDsOfNames(IID_NULL, &property, 1, LOCALE_USER_DEFAULT, &member));
	Check(element->Invoke(member, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYGET, &empty, &result, NULL, NULL));
	VerifyShell(VT_BSTR == result.vt && !lstrcmpW(result.bstrVal, backward));
	Check(range->put_selectionDirection(CStackBSTR(L"forward")));
	direction.Clear();
	VerifyShell(S_OK == range->get_selectionDirection(&direction) && !lstrcmpW(direction, L"forward"));
	Check(element->GetIDsOfNames(IID_NULL, &method, 1, LOCALE_USER_DEFAULT, &member));
	arguments[0].vt = VT_BSTR;
	arguments[0].bstrVal = backward;
	arguments[1].vt = VT_I4;
	arguments[1].lVal = 5;
	arguments[2].vt = VT_I4;
	arguments[2].lVal = 3;
	Check(element->Invoke(member, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD, &args, NULL, NULL, NULL));
	Check(element->put_title(CStackBSTR(L"Range")));
	VerifyShell(S_OK == range->get_selectionStart(&n) && 3 == n);
	VerifyShell(S_OK == range->get_selectionEnd(&n) && 5 == n);
	direction.Clear();
	VerifyShell(S_OK == range->get_selectionDirection(&direction) && !lstrcmpW(direction, backward));
	Check(range->put_selectionStart(8));
	VerifyShell(S_OK == range->get_selectionStart(&n) && 6 == n);
	VerifyShell(S_OK == range->get_selectionEnd(&n) && 6 == n);
	args.cArgs = 2;
	args.rgvarg = arguments + 1;
	arguments[2].lVal = -1;
	Check(element->Invoke(member, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD, &args, NULL, NULL, NULL));
	VerifyShell(S_OK == range->get_selectionStart(&n) && 0 == n);
	VerifyShell(S_OK == range->get_selectionEnd(&n) && 5 == n);
	wprintf(L"PASS native range %ls, direction, clamping, Automation and live edit preservation\n", id);

Cleanup:
	VariantClear(&result);
	return hr;
}

static HRESULT TestLiteralEdits (IHTMLDocument3* dom)
{
	HRESULT hr;
	TStackRef<IHTMLElement> target;
	TStackRef<IHTMLElement> holder;
	TStackRef<IHTMLElement> protectedTag;
	TStackRef<IHTMLDOMNode> node;
	TStackRef<IHTMLDOMNode> removed;
	TStackRef<IHTMLDOMNode> parent;
	TStackRef<IHTMLDOMNode> child;
	TStackRef<IHTMLDOMNode> blocked;
	CStackBSTR title(L"Native & <literal>");
	CStackBSTR read;
	CStackBSTR markup;
	Check(FindField(dom, L"target", &target));
	Check(FindField(dom, L"holder", &holder));
	Check(FindField(dom, L"css", &protectedTag));
	Check(target->put_title(title));
	Check(target->get_title(&read));
	VerifyShell(!lstrcmpW(title, read));
	Check(target->insertAdjacentText(CStackBSTR(L"beforebegin"), CStackBSTR(L"left")));
	Check(target->insertAdjacentText(CStackBSTR(L"afterbegin"), CStackBSTR(L"<b>&")));
	Check(target->insertAdjacentText(CStackBSTR(L"beforeend"), CStackBSTR(L"end")));
	Check(target->insertAdjacentText(CStackBSTR(L"afterend"), CStackBSTR(L"right")));
	Check(holder->get_innerHTML(&markup));
	VerifyShell(markup && wcsstr(markup, L"left<span") && wcsstr(markup, L"&lt;b") &&
		wcsstr(markup, L"&amp;<i>old</i>end</span>right"));
	VerifyShell(E_INVALIDARG == target->insertAdjacentText(CStackBSTR(L"invalid"), title));
	VerifyShell(E_ACCESSDENIED == protectedTag->insertAdjacentText(CStackBSTR(L"beforeend"), title));
	Check(protectedTag.QueryInterface(&blocked));
	VerifyShell(FAILED(blocked->removeNode(VARIANT_TRUE, &removed)) && !removed);
	Check(target.QueryInterface(&node));
	VerifyShell(E_NOTIMPL == node->removeNode(VARIANT_FALSE, &removed));
	Check(node->removeNode(VARIANT_TRUE, &removed));
	VerifyShell(removed == static_cast<IHTMLDOMNode*>(node));
	VerifyShell(S_OK == node->get_parentNode(&parent) && !parent);
	VerifyShell(S_OK == node->get_firstChild(&child) && child);
	markup.Clear();
	Check(holder->get_innerHTML(&markup));
	VerifyShell(!lstrcmpW(markup, L"leftright"));
	Check(holder.QueryInterface(&parent));
	removed.Release();
	Check(parent->appendChild(node, &removed));
	VerifyShell(removed == static_cast<IHTMLDOMNode*>(node));
	wprintf(L"PASS native literal adjacent text, title, deep removal, protected branches and reattachment\n");

Cleanup:
	return hr;
}

static HRESULT TestSelectConfiguration (IHTMLDocument2* document, IHTMLDocument3* dom, IDocumentSelector* query)
{
	HRESULT hr;
	TStackRef<IHTMLFormElement> form;
	TStackRef<IHTMLSelectElement> select;
	TStackRef<IHTMLOptionElement> first;
	TStackRef<IHTMLOptionElement> second;
	TStackRef<IHTMLElement3> own;
	TStackRef<IHTMLElement3> group;
	TStackRef<IHTMLElement> found;
	TStackRef<IDispatch> options;
	TStackRef<IHTMLElementCollection> collection;
	TStackRef<IHTMLElement> detached;
	TStackRef<IHTMLSelectElement> built;
	TStackRef<IElementSelector> scope;
	TStackRef<IHTMLDOMNode> child;
	TStackRef<IHTMLDOMNode> parent;
	TStackRef<IHTMLDOMNode> moved;
	TStackRef<IHTMLDOMNode> option;
	CStackBSTR type;
	VARIANT_BOOL state;
	LONG n;
	Check(FindField(dom, L"settings", &form));
	Check(FindField(dom, L"list", &select));
	Check(FindField(dom, L"one", &first));
	Check(FindField(dom, L"two", &second));
	Check(first.QueryInterface(&own));
	Check(FindField(dom, L"three", &group));
	Check(select->get_options(&options));
	Check(options.QueryInterface(&collection));
	VerifyShell(S_OK == group->get_disabled(&state) && !state);
	VerifyShell(S_OK == group->get_isDisabled(&state) && state);
	Check(own->put_disabled(VARIANT_TRUE));
	VerifyShell(S_OK == own->get_disabled(&state) && state);
	Check(query->querySelector(CStackBSTR(L"#one:disabled"), &found));
	VerifyShell(HostElementId(found, L"one"));
	found.Release();
	Check(own->put_disabled(VARIANT_FALSE));
	Check(group->put_disabled(VARIANT_TRUE));
	Check(group->put_disabled(VARIANT_FALSE));
	VerifyShell(S_OK == group->get_isDisabled(&state) && state);
	Check(select->put_multiple(VARIANT_TRUE));
	VerifyShell(S_OK == select->get_multiple(&state) && state);
	VerifyShell(S_OK == select->get_type(&type) && !lstrcmpW(type, L"select-multiple"));
	Check(second->put_selected(VARIANT_TRUE));
	VerifyShell(S_OK == first->get_selected(&state) && state);
	VerifyShell(S_OK == second->get_selected(&state) && state);
	Check(select->put_multiple(VARIANT_FALSE));
	VerifyShell(S_OK == select->get_selectedIndex(&n) && 1 == n);
	VerifyShell(S_OK == first->get_selected(&state) && !state);
	Check(form->reset());
	VerifyShell(S_OK == select->get_selectedIndex(&n) && 0 == n);
	Check(select->put_multiple(VARIANT_TRUE));
	Check(second->put_defaultSelected(VARIANT_TRUE));
	Check(form->reset());
	VerifyShell(S_OK == first->get_selected(&state) && state);
	VerifyShell(S_OK == second->get_selected(&state) && state);
	Check(select->put_length(6));
	VerifyShell(S_OK == collection->get_length(&n) && 6 == n);
	{
		TStackRef<IHTMLOptionElement> blank;
		CStackBSTR text;
		Check(query->querySelector(CStackBSTR(L"#list > option:last-child"), &found));
		VerifyShell(found);
		Check(found.QueryInterface(&blank));
		VerifyShell(S_OK == blank->get_index(&n) && 5 == n);
		VerifyShell(S_OK == blank->get_text(&text) && !text.Length());
		VerifyShell(S_OK == blank->get_selected(&state) && !state);
		found.Release();
	}
	VerifyShell(E_INVALIDARG == select->put_length(-1));
	VerifyShell(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) == select->put_length(4097));
	VerifyShell(S_OK == select->get_length(&n) && 6 == n);
	VerifyShell(S_OK == second->get_selected(&state) && state);
	Check(group.QueryInterface(&option));
	Check(collection->put_length(2));
	VerifyShell(S_OK == select->get_length(&n) && 2 == n);
	VerifyShell(S_OK == option->get_parentNode(&parent) && !parent);
	VerifyShell(S_OK == group->get_isDisabled(&state) && !state);
	VerifyShell(S_OK == second->get_index(&n) && 1 == n);
	Check(select->put_length(0));
	VerifyShell(S_OK == collection->get_length(&n) && !n);
	Check(select->put_length(3));
	VerifyShell(S_OK == select->get_selectedIndex(&n) && -1 == n);
	Check(select->put_multiple(VARIANT_FALSE));
	VerifyShell(S_OK == select->get_selectedIndex(&n) && !n);
	Check(form->reset());
	VerifyShell(S_OK == select->get_selectedIndex(&n) && !n);
	Check(document->createElement(CStackBSTR(L"select"), &detached));
	Check(detached.QueryInterface(&built));
	Check(built->put_multiple(VARIANT_TRUE));
	Check(built->put_length(2));
	Check(detached.QueryInterface(&scope));
	Check(scope->querySelector(CStackBSTR(L":scope > option"), &found));
	VerifyShell(found);
	own.Release();
	Check(found.QueryInterface(&own));
	Check(own->put_disabled(VARIANT_TRUE));
	Check(FindField(dom, L"holder", &parent));
	Check(detached.QueryInterface(&child));
	Check(parent->appendChild(child, &moved));
	VerifyShell(S_OK == built->get_multiple(&state) && state);
	VerifyShell(S_OK == own->get_isDisabled(&state) && state);
	Check(built->put_multiple(VARIANT_FALSE));
	VerifyShell(S_OK == built->get_selectedIndex(&n) && 1 == n);
	wprintf(L"PASS select configuration, mode changes, Reset, disabled groups, atomic resize and retained options\n");

Cleanup:
	return hr;
}

// One listener survives replacement of the rows. Another handles the toolbar
// using only the published target, currentTarget and extended key information.
class CNavigationSink : public CBaseUnknown, public ITritonElementEventSink2
{
public:
	UINT clicks;
	UINT downs;
	UINT ups;
	bool veto;
	bool failed;

	CNavigationSink () : clicks(0), downs(0), ups(0), veto(false), failed(false)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonElementEventSink)
		UNK_INTERFACE(ITritonElementEventSink2)
	END_UNK_MAP

	IFACEMETHODIMP OnElementEvent (const TritonElementEvent*, DWORD*)
	{
		failed = true;
		return E_UNEXPECTED;
	}

	IFACEMETHODIMP OnElementEvent2 (const TritonElementEvent* info, const TritonElementEventDetails* data, DWORD* actions)
	{
		HRESULT hr = S_OK;
		VerifyShell(TritonPhaseBubble == info->phase);
		if(TritonEventClick == info->kind)
		{
			TStackRef<ITritonElementMatcher> target;
			TStackRef<IHTMLElement> row;
			VARIANT_BOOL hit;
			Check(info->target->QueryInterface(&target));
			VerifyShell(S_OK == target->Matches(CStackBSTR(L"button.action"), &hit) && hit);
			Check(target->Closest(CStackBSTR(L"[data-row]"), &row));
			VerifyShell(HostElementId(row, L"row"));
			VerifyShell(S_OK == info->currentTarget->contains(row, &hit) && hit);
			++clicks;
		}
		else
		{
			VerifyShell((data->available & TritonHasKey) && TritonOriginKeyboard == info->origin);
			if(TritonEventKeyUp == info->kind)
			{
				++ups;
			}
			else
			{
				++downs;
				if(veto)
				{
					*actions = TritonPreventDefault;
				}
				else if(VK_RIGHT == data->virtualKey || VK_LEFT == data->virtualKey)
				{
					TStackRef<IElementSelector> toolbar;
					TStackRef<IHTMLElement> next;
					TStackRef<IHTMLElement2> from;
					TStackRef<IHTMLElement2> to;
					const bool right = VK_RIGHT == data->virtualKey;
					VerifyShell(HostElementId(info->target, right ? L"toolA" : L"toolB"));
					Check(info->currentTarget->QueryInterface(&toolbar));
					Check(toolbar->querySelector(CStackBSTR(right ? L"#toolB" : L"#toolA"), &next));
					VerifyShell(next);
					Check(info->target->QueryInterface(&from));
					Check(next.QueryInterface(&to));
					Check(from->put_tabIndex(-1));
					Check(to->put_tabIndex(0));
					Check(to->focus());
					*actions = TritonPreventDefault;
				}
			}
		}

	Cleanup:
		if(FAILED(hr))
		{
			failed = true;
		}
		return hr;
	}
};

struct NavigationThreadCheck
{
	IHTMLElement* element;
	IHTMLElement2* focus;
	ITritonElementMatcher* matcher;
};

static DWORD WINAPI WrongThreadNavigation (void* data)
{
	NavigationThreadCheck& check = *static_cast<NavigationThreadCheck*>(data);
	VARIANT_BOOL hit;
	short index;
	TStackRef<IHTMLElement> match;
	CStackBSTR selector(L"div");
	return RPC_E_WRONG_THREAD == check.element->contains(check.element, &hit) &&
		RPC_E_WRONG_THREAD == check.focus->get_tabIndex(&index) &&
		RPC_E_WRONG_THREAD == check.focus->put_tabIndex(3) &&
		RPC_E_WRONG_THREAD == check.matcher->Matches(selector, &hit) &&
		RPC_E_WRONG_THREAD == check.matcher->Closest(selector, &match);
}

static HRESULT TestDelegation (IHTMLDocument3* dom)
{
	HRESULT hr;
	TStackRef<CNavigationSink> sink;
	TStackRef<ITritonElementEvents> events;
	TStackRef<IHTMLElement> list;
	TStackRef<IHTMLElement> row;
	TStackRef<IHTMLElement> button;
	TStackRef<IHTMLElement> found;
	TStackRef<ITritonElementMatcher> matcher;
	TStackRef<IHTMLDOMNode> branch;
	TStackRef<IHTMLDOMNode> parent;
	TStackRef<IHTMLDOMNode> moved;
	VARIANT_BOOL hit;
	sink.Attach(__new CNavigationSink);
	CheckAlloc(sink);
	Check(FindField(dom, L"rows", &list));
	Check(list.QueryInterface(&events));
	Check(events->AddEventListener(TritonEventClick, sink, TritonIncludeSynthetic));
	Check(list->put_innerHTML(CStackBSTR(L"<div data-row='outer'><div id='row' data-row='inner'>"
		L"<button type='button' class='action' id='action'>Open</button></div></div>")));
	Check(FindField(dom, L"action", &button));
	Check(FindField(dom, L"row", &row));
	Check(button.QueryInterface(&matcher));
	Check(button->click());
	VerifyShell(1 == sink->clicks && !sink->failed);
	VerifyShell(S_OK == list->contains(list, &hit) && hit);
	VerifyShell(S_OK == list->contains(NULL, &hit) && !hit);
	VerifyShell(S_OK == button->contains(list, &hit) && !hit);
	VerifyShell(S_OK == matcher->Matches(CStackBSTR(L":scope.action"), &hit) && hit);
	VerifyShell(S_OK == matcher->Matches(CStackBSTR(L"[data-row]"), &hit) && !hit);
	Check(matcher->Closest(CStackBSTR(L":scope"), &found));
	VerifyShell(found == static_cast<IHTMLElement*>(button));
	found.Release();
	VerifyShell(S_OK == matcher->Closest(CStackBSTR(L"div:scope"), &found) && !found);
	VerifyShell(E_INVALIDARG == matcher->Matches(CStackBSTR(L"["), &hit) && !hit);
	VerifyShell(E_INVALIDARG == matcher->Closest(NULL, &found) && !found);
	Check(row.QueryInterface(&branch));
	Check(branch->removeNode(VARIANT_TRUE, &moved));
	{
		TStackRef<IHTMLElement2> detached;
		short index;
		Check(row.QueryInterface(&detached));
		Check(detached->put_tabIndex(-2));
		VerifyShell(S_OK == detached->get_tabIndex(&index) && -2 == index);
	}
	VerifyShell(S_OK == list->contains(button, &hit) && !hit);
	VerifyShell(S_OK == row->contains(button, &hit) && hit);
	Check(matcher->Closest(CStackBSTR(L"[data-row]"), &found));
	VerifyShell(found == static_cast<IHTMLElement*>(row));
	found.Release();
	VerifyShell(S_OK == matcher->Closest(CStackBSTR(L"#rows"), &found) && !found);
	moved.Release();
	Check(list.QueryInterface(&parent));
	Check(parent->appendChild(branch, &moved));
	Check(matcher->Closest(CStackBSTR(L"[tabindex='-2']"), &found));
	VerifyShell(found == static_cast<IHTMLElement*>(row));
	VerifyShell(S_OK == list->contains(button, &hit) && hit);
	Check(button->click());
	VerifyShell(2 == sink->clicks && !sink->failed);
	Check(events->RemoveEventListener(TritonEventClick, sink, 0));
	Check(button->click());
	VerifyShell(2 == sink->clicks);
	wprintf(L"PASS delegated click, self and nearest ancestor, scope, detached subtree and reattachment\n");

Cleanup:
	return hr;
}

static VOID NavigationKey (HWND child, UINT key)
{
	LPARAM scan = 1 | (MapVirtualKeyW(key, MAPVK_VK_TO_VSC) << 16);
	SendMessageW(child, WM_KEYDOWN, key, scan);
	SendMessageW(child, WM_KEYUP, key, scan | 0xc0000000);
}

static HRESULT TestTabOrder (IHTMLDocument2* document, IHTMLDocument3* dom, HWND child)
{
	HRESULT hr;
	TStackRef<IHTMLElement> tool;
	TStackRef<IHTMLElement2> first;
	TStackRef<IHTMLElement2> second;
	TStackRef<IHTMLElement2> before;
	TStackRef<IHTMLElement2> after;
	TStackRef<ITritonElementMatcher> matcher;
	TStackRef<ITritonElementEvents> panel;
	TStackRef<ITritonHtmlDialogElement> dialog;
	TStackRef<CNavigationSink> sink;
	VARIANT_BOOL hit;
	short index;
	BYTE keys[256];
	BYTE saved[256];
	bool restore = false;
	HANDLE worker = NULL;
	DWORD code;
	NavigationThreadCheck test;
	VARIANT value = {VT_I2};
	Check(FindField(dom, L"toolA", &tool));
	Check(tool.QueryInterface(&first));
	Check(tool.QueryInterface(&matcher));
	Check(FindField(dom, L"toolB", &second));
	Check(FindField(dom, L"prior", &before));
	Check(FindField(dom, L"next", &after));
	Check(FindField(dom, L"panel", &panel));
	Check(FindField(dom, L"modal", &dialog));
	test.element = tool;
	test.focus = first;
	test.matcher = matcher;
	worker = CreateThread(NULL, 0, WrongThreadNavigation, &test, 0, NULL);
	VerifyShell(worker && WAIT_OBJECT_0 == WaitForSingleObject(worker, INFINITE));
	VerifyShell(GetExitCodeThread(worker, &code) && 1 == code);
	VerifyShell(S_OK == before->get_tabIndex(&index) && 0 == index);
	VerifyShell(S_OK == first->get_tabIndex(&index) && -1 == index);
	VerifyShell(S_OK == second->get_tabIndex(&index) && -1 == index);
	value.iVal = 2;
	VerifyShell(E_ACCESSDENIED == tool->setAttribute(CStackBSTR(L"tabindex"), value, 0));
	Check(first->put_tabIndex(-32768));
	VerifyShell(S_OK == first->get_tabIndex(&index) && -32768 == index);
	Check(first->put_tabIndex(0));
	VerifyShell(S_OK == matcher->Matches(CStackBSTR(L"[tabindex='0']"), &hit) && hit);
	Check(before->put_tabIndex(2));
	Check(after->put_tabIndex(1));
	VerifyShell(S_OK == after->get_tabIndex(&index) && 1 == index);
	VerifyShell(GetKeyboardState(saved));
	restore = true;
	CopyMemory(keys, saved, sizeof(keys));
	keys[VK_CONTROL] = 0;
	keys[VK_MENU] = 0;
	keys[VK_SHIFT] = 0;
	VerifyShell(SetKeyboardState(keys));
	Check(after->focus());
	VerifyShell(HostFocus(document, L"next"));
	NavigationKey(child, VK_TAB);
	VerifyShell(HostFocus(document, L"prior"));
	// Focusing a form control laid out the blank options from TestSelectConfiguration.
	// Rebuilding that display list must also handle rows without a text layout.
	Check(before->put_tabIndex(0));
	Check(after->put_tabIndex(0));
	NavigationKey(child, VK_TAB);
	VerifyShell(HostFocus(document, L"toolA"));

	sink.Attach(__new CNavigationSink);
	CheckAlloc(sink);
	Check(panel->AddEventListener(TritonEventKeyDown, sink, 0));
	Check(panel->AddEventListener(TritonEventKeyUp, sink, 0));
	NavigationKey(child, VK_RIGHT);
	VerifyShell(HostFocus(document, L"toolB") && 1 == sink->downs && 1 == sink->ups && !sink->failed);
	VerifyShell(S_OK == first->get_tabIndex(&index) && -1 == index);
	VerifyShell(S_OK == second->get_tabIndex(&index) && 0 == index);
	NavigationKey(child, VK_LEFT);
	VerifyShell(HostFocus(document, L"toolA") && 2 == sink->downs && 2 == sink->ups && !sink->failed);
	sink->veto = true;
	NavigationKey(child, VK_TAB);
	VerifyShell(HostFocus(document, L"toolA") && 3 == sink->downs && 3 == sink->ups);
	sink->veto = false;
	// Hidden, disabled and negative tab stops are skipped in both directions.
	NavigationKey(child, VK_TAB);
	VerifyShell(HostFocus(document, L"next"));
	keys[VK_SHIFT] = 0x80;
	VerifyShell(SetKeyboardState(keys));
	NavigationKey(child, VK_TAB);
	VerifyShell(HostFocus(document, L"toolA") && 5 == sink->downs && 5 == sink->ups);
	keys[VK_SHIFT] = 0;
	VerifyShell(SetKeyboardState(keys));
	Check(second->focus());
	VerifyShell(HostFocus(document, L"toolB"));
	wprintf(L"PASS live tabIndex, roving focus, positive order, hidden and disabled skips, canceled Tab and Shift+Tab\n");

	Check(dialog->ShowModal());
	VerifyShell(HostFocus(document, L"inside"));
	VerifyShell(FAILED(first->focus()) && HostFocus(document, L"inside"));
	NavigationKey(child, VK_TAB);
	VerifyShell(HostFocus(document, L"inside"));
	sink->veto = true;
	NavigationKey(child, VK_ESCAPE);
	VerifyShell(S_OK == dialog->get_open(&hit) && hit && 7 == sink->downs && 7 == sink->ups);
	sink->veto = false;
	NavigationKey(child, VK_ESCAPE);
	VerifyShell(S_OK == dialog->get_open(&hit) && !hit && 8 == sink->downs && 8 == sink->ups && !sink->failed);
	Check(panel->RemoveEventListener(TritonEventKeyDown, sink, 0));
	Check(panel->RemoveEventListener(TritonEventKeyUp, sink, 0));
	wprintf(L"PASS focused key delivery once, modal confinement, Escape cancellation and STA checks\n");

Cleanup:
	if(worker)
	{
		CloseHandle(worker);
	}
	if(restore)
	{
		SetKeyboardState(saved);
	}
	return hr;
}

class CActivationSink : public CBaseUnknown, public ITritonElementEventSink2
{
public:
	PCWSTR target;
	LPARAM point;
	DWORD cancel;
	DWORD replace;
	UINT down;
	UINT up;
	UINT clicks;
	UINT synthetic;
	UINT captures;
	UINT forwarded;
	bool failed;

	CActivationSink () : target(L"leaf"), point(0), cancel(0), replace(0), down(0), up(0), clicks(0),
		synthetic(0), captures(0), forwarded(0), failed(false)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonElementEventSink)
		UNK_INTERFACE(ITritonElementEventSink2)
	END_UNK_MAP

	IFACEMETHODIMP OnElementEvent (const TritonElementEvent*, DWORD*)
	{
		failed = true;
		return E_UNEXPECTED;
	}

	IFACEMETHODIMP OnElementEvent2 (const TritonElementEvent* info, const TritonElementEventDetails* data, DWORD* actions)
	{
		HRESULT hr = S_OK;
		VerifyShell(HostElementId(info->currentTarget, L"list"));
		if(HostElementId(info->target, L"box"))
		{
			VerifyShell(!lstrcmpW(target, L"label") && TritonEventClick == info->kind && TritonOriginPointer == info->origin);
			if(TritonPhaseBubble == info->phase)
			{
				++forwarded;
			}
			goto Cleanup;
		}
		VerifyShell(HostElementId(info->target, target));
		VerifyShell((info->state & TritonBubbles) && (info->state & TritonCancelable));
		if(TritonOriginSynthetic == info->origin)
		{
			VerifyShell(TritonEventClick == info->kind && TritonPhaseBubble == info->phase);
			VerifyShell(!(info->state & TritonTrusted) && !(data->available & TritonHasPointer));
			++synthetic;
		}
		else
		{
			VerifyShell(TritonOriginPointer == info->origin && (info->state & TritonTrusted));
			VerifyShell((data->available & TritonHasPointer) && MK_LBUTTON == data->button);
			VerifyShell(MAKELPARAM(data->clientX, data->clientY) == point);
			VerifyShell((TritonEventPointerDown == info->kind ? MK_LBUTTON : 0u) == data->buttons);
			if(TritonPhaseCapture == info->phase)
			{
				VerifyShell(TritonEventClick == info->kind && captures == clicks);
				++captures;
			}
			else
			{
				VerifyShell(TritonPhaseBubble == info->phase);
				if(TritonEventPointerDown == info->kind)
				{
					++down;
				}
				else if(TritonEventPointerUp == info->kind)
				{
					VerifyShell(down > up);
					++up;
				}
				else
				{
					VerifyShell(up > clicks && captures == clicks + 1);
					++clicks;
				}
			}
		}
		if(cancel == info->kind)
		{
			*actions = TritonPreventDefault;
		}
		if(replace == info->kind)
		{
			replace = 0;
			Check(info->target->put_outerHTML(CStackBSTR(L"<span id='leaf'>Replacement</span>")));
		}

	Cleanup:
		if(FAILED(hr))
		{
			failed = true;
		}
		return hr;
	}
};

static HRESULT ActivationPoint (IHTMLDocument2* document, IHTMLDocument3* dom, HWND child, PCWSTR id, CActivationSink* sink)
{
	HRESULT hr;
	TStackRef<IHTMLElement2> element;
	TStackRef<IHTMLElement> hit;
	TStackRef<IHTMLRect> rect;
	LONG x;
	LONG y;
	HDC dc;
	int dpi;
	Check(FindField(dom, id, &element));
	Check(element->getBoundingClientRect(&rect));
	Check(rect->get_left(&x));
	Check(rect->get_top(&y));
	x += 6;
	y += 6;
	Check(document->elementFromPoint(x, y, &hit));
	VerifyShell(HostElementId(hit, id));
	dc = GetDC(child);
	VerifyShell(dc);
	dpi = GetDeviceCaps(dc, LOGPIXELSX);
	ReleaseDC(child, dc);
	sink->point = MAKELPARAM(MulDiv(x, dpi, 96), MulDiv(y, dpi, 96));
	sink->target = id;

Cleanup:
	return hr;
}

static VOID ActivationPress (HWND child, LPARAM at)
{
	SendMessageW(child, WM_LBUTTONDOWN, MK_LBUTTON, at);
	SendMessageW(child, WM_LBUTTONUP, 0, at);
}

static DWORD WINAPI WrongThreadClick (PVOID data)
{
	return RPC_E_WRONG_THREAD == static_cast<IHTMLElement*>(data)->click();
}

static HRESULT WindowScrollRoot (IHTMLWindow2* window, IHTMLElement2** root)
{
	HRESULT hr;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IHTMLElement> element;
	Check(window->get_document(&document));
	Check(document.QueryInterface(&dom));
	Check(dom->get_documentElement(&element));
	hr = element.QueryInterface(root);

Cleanup:
	return hr;
}

static HRESULT CheckScrollOffset (IHTMLElement2* element, LONG x, LONG y)
{
	HRESULT hr;
	LONG left;
	LONG top;
	Check(element->get_scrollLeft(&left));
	Check(element->get_scrollTop(&top));
	if(left != x || top != y)
	{
		wprintf(L"FAIL expected scroll (%ld, %ld), got (%ld, %ld)\n", x, y, left, top);
		hr = E_FAIL;
	}

Cleanup:
	return hr;
}

static HRESULT DispatchWindowScroll (IHTMLWindow2* window, LPOLESTR method, LONG x, LONG y)
{
	HRESULT hr;
	DISPID id;
	VARIANT args[2] = {0};
	DISPPARAMS params = {args, NULL, 2, 0};
	args[0].vt = VT_I4;
	args[0].lVal = y;
	args[1].vt = VT_I4;
	args[1].lVal = x;
	Check(window->GetIDsOfNames(IID_NULL, &method, 1, LOCALE_USER_DEFAULT, &id));
	hr = window->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD, &params, NULL, NULL, NULL);

Cleanup:
	return hr;
}

static DWORD WINAPI WrongThreadScroll (void* data)
{
	IHTMLWindow2* window = static_cast<IHTMLWindow2*>(data);
	return RPC_E_WRONG_THREAD == window->scroll(8, 9) &&
		RPC_E_WRONG_THREAD == window->scrollBy(8, 9) &&
		RPC_E_WRONG_THREAD == window->scrollTo(8, 9);
}

class CWindowScrollSink : public CBaseUnknown, public ITritonElementEventSink
{
public:
	TStackRef<IHTMLWindow2> window;
	UINT scrolls;

	CWindowScrollSink () : scrolls(0)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonElementEventSink)
	END_UNK_MAP

	IFACEMETHODIMP OnElementEvent (const TritonElementEvent* info, DWORD* actions)
	{
		*actions = 0;
		if(TritonEventScroll == info->kind)
		{
			++scrolls;
			return S_OK;
		}
		return window->scrollBy(12, -20);
	}
};

static HRESULT TestFrameScrolling (ITritonDocumentLoader* loader, IWebBrowser2* browser, HWND child)
{
	static const WCHAR page[] = L"<!doctype html><style>body{margin:0}iframe{width:90px;height:60px}</style>"
		L"<iframe id='pane' srcdoc='<div style=&quot;width:700px;height:900px&quot;>A</div>'></iframe>"
		L"<iframe id='locked' scrolling='no' srcdoc='<div style=&quot;width:700px;height:900px&quot;>B</div>'></iframe>"
		L"<dialog id='modal'>Test</dialog><div style='height:2000px'></div>";
	HRESULT hr;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IHTMLWindow2> top;
	TStackRef<IHTMLElement2> root;
	TStackRef<ITritonElementEvents> events;
	TStackRef<CWindowScrollSink> sink;
	TStackRef<ITritonHtmlDialogElement> modal;
	READYSTATE state;
	DWORD start = GetTickCount();
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	do
	{
		PumpHostEvents();
		Check(browser->get_ReadyState(&state));
		if(READYSTATE_COMPLETE == state)
		{
			break;
		}
		Sleep(5);
	} while(GetTickCount() - start < 5000);
	VerifyShell(READYSTATE_COMPLETE == state);
	// The hidden test host must paint once to establish the child viewports.
	SendMessageW(child, WM_PAINT, 0, 0);
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(dispatch.QueryInterface(&dom));
	Check(document->get_parentWindow(&top));
	Check(WindowScrollRoot(top, &root));
	Check(root.QueryInterface(&events));
	sink.Attach(__new CWindowScrollSink);
	CheckAlloc(sink);
	Check(events->AddEventListener(TritonEventScroll, sink, TritonIncludeSynthetic | TritonCapture));
	Check(FindField(dom, L"modal", &modal));
	for(UINT i = 0; i < 2; ++i)
	{
		TStackRef<IHTMLFrameBase2> frame;
		TStackRef<IHTMLWindow2> window;
		TStackRef<IHTMLElement2> inner;
		LONG extent;
		Check(FindField(dom, i ? L"locked" : L"pane", &frame));
		Check(frame->get_contentWindow(&window));
		VerifyShell(window);
		Check(WindowScrollRoot(window, &inner));
		Check(inner->get_scrollHeight(&extent));
		VerifyShell(extent >= 900);
		Check(window->scroll(36, 80));
		Check(window->scrollBy(12, -20));
		SendMessageW(child, WM_PAINT, 0, 0);
		Check(CheckScrollOffset(inner, i ? 0 : 48, i ? 0 : 60));
		Check(CheckScrollOffset(root, 0, 0));
		if(!i)
		{
			Check(modal->ShowModal());
			Check(window->scrollBy(5, 5));
			Check(CheckScrollOffset(inner, 48, 60));
			Check(modal->Close(NULL));
		}
	}
	PumpHostEvents();
	VerifyShell(!sink->scrolls);
	Check(events->RemoveEventListener(TritonEventScroll, sink, TritonCapture));
	wprintf(L"PASS window scroll independent child viewport, parent modal scope and scrolling=no\n");

Cleanup:
	return hr;
}

class CResizeSink : public CBaseUnknown, public ITritonElementEventSink
{
public:
	UINT count;
	UINT bounds;
	UINT clips;
	LONG width;
	HWND feedback;
	UINT responses;

	CResizeSink () : count(0), bounds(0), clips(0), width(0), feedback(NULL), responses(0)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonElementEventSink)
	END_UNK_MAP

	IFACEMETHODIMP OnElementEvent (const TritonElementEvent* info, DWORD* actions)
	{
		HRESULT hr;
		TStackRef<IHTMLElement2> box;
		*actions = 0;
		CheckIf(TritonPhaseTarget != info->phase, E_FAIL);
		if(TritonEventClippedBoundsChange == info->kind || TritonEventClippedFragmentsChange == info->kind)
		{
			TStackRef<ITritonElementView2> view;
			TStackRef<IHTMLRect> rect;
			Check(info->target->QueryInterface(IID_ITritonElementView2, reinterpret_cast<void**>(&view)));
			Check(view->GetClippedClientRect(&rect));
			width = 0;
			if(rect)
			{
				Check(rect->get_right(&width));
			}
			++clips;
			hr = S_OK;
			goto Cleanup;
		}
		if(TritonEventBoundsChange == info->kind)
		{
			++bounds;
			hr = S_OK;
			goto Cleanup;
		}
		CheckIf(TritonEventResize != info->kind, E_FAIL);
		Check(info->target->QueryInterface(IID_IHTMLElement2, reinterpret_cast<void**>(&box)));
		Check(box->get_clientWidth(&width));
		++count;
		if(feedback && responses < 10)
		{
			RECT rect;
			CheckIfGetLastError(!GetClientRect(feedback, &rect));
			int delta = responses % 2 ? -60 : 60;
			++responses;
			CheckIfGetLastError(!SetWindowPos(feedback, NULL, 0, 0, rect.right + delta, rect.bottom,
				SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
		}

	Cleanup:
		return hr;
	}
};

static HRESULT TestResizeLifetime (IOleObject* control, HWND child)
{
	static const WCHAR page[] = L"<!doctype html><style>body{margin:0}#panel{width:50%;height:20px}</style>"
		L"<div id='panel'></div><dialog id='modal'>Modal</dialog>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IHTMLElement2> panel;
	TStackRef<ITritonElementEvents> events;
	TStackRef<ITritonHtmlDialogElement> modal;
	TStackRef<CResizeSink> sink;
	RECT rect = {0};
	LONG before;
	LONG after;
	const UINT flags = SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(dispatch.QueryInterface(&dom));
	Check(FindField(dom, L"panel", &panel));
	Check(FindField(dom, L"modal", &modal));
	Check(panel.QueryInterface(&events));
	sink.Attach(__new CResizeSink);
	CheckAlloc(sink);
	VerifyShell(GetClientRect(child, &rect) && rect.right > 80);
	Check(panel->get_clientWidth(&before));
	VerifyShell(E_INVALIDARG == events->AddEventListener(38, sink, TritonIncludeSynthetic));
	Check(events->AddEventListener(TritonEventBoundsChange, sink, TritonIncludeSynthetic));
	Check(events->AddEventListener(TritonEventResize, sink, TritonIncludeSynthetic));
	VerifyShell(SetWindowPos(child, NULL, 0, 0, rect.right - 60, rect.bottom, flags));
	SendMessageW(child, WM_PAINT, 0, 0);
	VerifyShell(!sink->count && !sink->bounds);
	PumpHostEvents();
	Check(panel->get_clientWidth(&after));
	VerifyShell(after < before && 1 == sink->count && 1 == sink->bounds && after == sink->width);
	wprintf(L"PASS resize events percentage width after host resize, deferred outside paint\n");

	Check(modal->ShowModal());
	VerifyShell(SetWindowPos(child, NULL, 0, 0, rect.right, rect.bottom, flags));
	Check(panel->get_clientWidth(&after));
	VerifyShell(after == before);
	PumpHostEvents();
	Check(modal->Close(NULL));
	SendMessageW(child, WM_PAINT, 0, 0);
	PumpHostEvents();
	VerifyShell(1 == sink->count && 1 == sink->bounds);
	VerifyShell(SetWindowPos(child, NULL, 0, 0, rect.right - 60, rect.bottom, flags));
	Check(panel->get_clientWidth(&after));
	ShowWindow(child, SW_HIDE);
	VerifyShell(E_ACCESSDENIED == events->AddEventListener(TritonEventResize, sink, TritonCapture | TritonIncludeSynthetic));
	VerifyShell(E_ACCESSDENIED == events->AddEventListener(TritonEventBoundsChange, sink, TritonCapture | TritonIncludeSynthetic));
	ShowWindow(child, SW_SHOWNOACTIVATE);
	PumpHostEvents();
	VerifyShell(1 == sink->count && 1 == sink->bounds);
	VerifyShell(SetWindowPos(child, NULL, 0, 0, rect.right, rect.bottom, flags));
	Check(panel->get_clientWidth(&after));
	PumpHostEvents();
	VerifyShell(2 == sink->count && 2 == sink->bounds && before == sink->width);
	wprintf(L"PASS bounds change host resize outside paint, modal exclusion, hide and restore\n");
	wprintf(L"PASS resize events modal exclusion, hidden view discards pending work and resumes\n");

	VerifyShell(SetWindowPos(child, NULL, 0, 0, rect.right - 60, rect.bottom, flags));
	Check(panel->get_clientWidth(&after));
	sink->feedback = child;
	PumpHostEvents();
	sink->feedback = NULL;
	VerifyShell(8 == sink->responses && 10 == sink->count && 10 == sink->bounds);
	VerifyShell(SetWindowPos(child, NULL, 0, 0, rect.right, rect.bottom, flags));
	SendMessageW(child, WM_PAINT, 0, 0);
	PumpHostEvents();
	VerifyShell(11 == sink->count && 11 == sink->bounds && before == sink->width);
	wprintf(L"PASS resize events host window feedback limit and recovery after layout\n");

	VerifyShell(SetWindowPos(child, NULL, 0, 0, rect.right - 60, rect.bottom, flags));
	Check(panel->get_clientWidth(&after));
	Check(document->put_designMode(CStackBSTR(L"On")));
	Check(document->put_designMode(CStackBSTR(L"Off")));
	PumpHostEvents();
	VerifyShell(11 == sink->count && 11 == sink->bounds);
	events.Release();
	panel.Release();
	Check(FindField(dom, L"panel", &panel));
	Check(panel.QueryInterface(&events));
	Check(events->AddEventListener(TritonEventBoundsChange, sink, TritonIncludeSynthetic));
	Check(events->AddEventListener(TritonEventResize, sink, TritonIncludeSynthetic));
	VerifyShell(SetWindowPos(child, NULL, 0, 0, rect.right, rect.bottom, flags));
	Check(panel->get_clientWidth(&after));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	VerifyShell(11 == sink->count && 11 == sink->bounds);
	wprintf(L"PASS bounds change shared feedback limit, recovery, Design mode and reload\n");
	wprintf(L"PASS resize events discard pending work on Design mode and navigation\n");

Cleanup:
	return hr;
}

static HRESULT TestClippedEventLifetime (IOleObject* control, HWND child, DWORD kind)
{
	static const WCHAR page[] = L"<!doctype html><style>body{margin:0}#wide{width:2000px;height:20px}</style>"
		L"<div id='wide'></div><dialog id='modal'>Modal</dialog>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<ITritonElementEvents> events;
	TStackRef<ITritonHtmlDialogElement> modal;
	TStackRef<CResizeSink> sink;
	RECT client;
	LONG narrow;
	PCWSTR label = TritonEventClippedFragmentsChange == kind ? L"fragment event" : L"clip event";
	const DWORD opt = TritonIncludeSynthetic;
	const UINT flags = SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(dispatch.QueryInterface(&dom));
	Check(FindField(dom, L"wide", &events));
	Check(FindField(dom, L"modal", &modal));
	sink.Attach(__new CResizeSink);
	CheckAlloc(sink);
	VerifyShell(GetClientRect(child, &client) && client.right > 80);
	Check(events->AddEventListener(kind, sink, opt));
	Check(events->AddEventListener(TritonEventBoundsChange, sink, opt));
	VerifyShell(SetWindowPos(child, NULL, 0, 0, client.right - 60, client.bottom, flags));
	SendMessageW(child, WM_PAINT, 0, 0);
	VerifyShell(!sink->clips && !sink->bounds);
	PumpHostEvents();
	VerifyShell(1 == sink->clips && !sink->bounds && sink->width > 0);
	narrow = sink->width;
	// No paint or fresh layout is required to empty and restore the viewport.
	VerifyShell(SetWindowPos(child, NULL, 0, 0, 0, 0, flags));
	PumpHostEvents();
	VerifyShell(2 == sink->clips && !sink->width);
	VerifyShell(SetWindowPos(child, NULL, 0, 0, client.right - 60, client.bottom, flags));
	PumpHostEvents();
	VerifyShell(3 == sink->clips && narrow == sink->width && !sink->bounds);
	wprintf(L"PASS %s viewport resize, zero area and restore without moving the target\n", label);

	Check(modal->ShowModal());
	VerifyShell(SetWindowPos(child, NULL, 0, 0, client.right, client.bottom, flags));
	PumpHostEvents();
	Check(modal->Close(NULL));
	SendMessageW(child, WM_PAINT, 0, 0);
	PumpHostEvents();
	VerifyShell(3 == sink->clips);
	VerifyShell(SetWindowPos(child, NULL, 0, 0, client.right - 60, client.bottom, flags));
	ShowWindow(child, SW_HIDE);
	VerifyShell(E_ACCESSDENIED == events->AddEventListener(kind, sink, opt | TritonCapture));
	ShowWindow(child, SW_SHOWNOACTIVATE);
	PumpHostEvents();
	VerifyShell(3 == sink->clips);
	VerifyShell(SetWindowPos(child, NULL, 0, 0, client.right, client.bottom, flags));
	PumpHostEvents();
	VerifyShell(4 == sink->clips && sink->width > narrow && !sink->bounds);
	wprintf(L"PASS %s modal exclusion, hidden view drops pending work and observation resumes\n", label);

	VerifyShell(SetWindowPos(child, NULL, 0, 0, client.right - 60, client.bottom, flags));
	Check(document->put_designMode(CStackBSTR(L"On")));
	Check(document->put_designMode(CStackBSTR(L"Off")));
	PumpHostEvents();
	VerifyShell(4 == sink->clips);
	events.Release();
	Check(FindField(dom, L"wide", &events));
	Check(events->AddEventListener(kind, sink, opt));
	VerifyShell(SetWindowPos(child, NULL, 0, 0, client.right, client.bottom, flags));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	VerifyShell(4 == sink->clips);
	wprintf(L"PASS %s pending work retired on Design mode and reload\n", label);

Cleanup:
	return hr;
}

static HRESULT TestScrollEventLifetime (IOleObject* control, HWND child)
{
	// In quirks mode the body aliases the viewport. Only the root is a target.
	static const WCHAR page[] = L"<html><body style='margin:0'><div style='width:2000px;height:1600px'>Start</div>"
		L"<div id='marker'>Reveal</div><dialog id='modal'>Modal</dialog></body></html>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IHTMLWindow2> window;
	TStackRef<IHTMLElement2> root;
	TStackRef<IHTMLElement> body;
	TStackRef<IHTMLElement2> box;
	TStackRef<IHTMLElement> marker;
	TStackRef<ITritonHtmlDialogElement> modal;
	TStackRef<ITritonElementEvents> events;
	TStackRef<ITritonElementEvents> alias;
	TStackRef<CWindowScrollSink> sink;
	VARIANT align = {VT_BOOL};
	align.boolVal = VARIANT_TRUE;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(dispatch.QueryInterface(&dom));
	Check(document->get_parentWindow(&window));
	Check(WindowScrollRoot(window, &root));
	Check(root.QueryInterface(&events));
	Check(document->get_body(&body));
	Check(body.QueryInterface(&box));
	Check(body.QueryInterface(&alias));
	Check(FindField(dom, L"marker", &marker));
	Check(FindField(dom, L"modal", &modal));
	sink.Attach(__new CWindowScrollSink);
	CheckAlloc(sink);
	Check(events->AddEventListener(TritonEventScroll, sink, TritonIncludeSynthetic));
	Check(alias->AddEventListener(TritonEventScroll, sink, TritonIncludeSynthetic));
	Check(box->put_scrollTop(16));
	Check(CheckScrollOffset(root, 0, 16));
	VerifyShell(!sink->scrolls);
	PumpHostEvents();
	VerifyShell(1 == sink->scrolls);
	Check(marker->scrollIntoView(align));
	PumpHostEvents();
	VerifyShell(2 == sink->scrolls);
	Check(window->scrollTo(0, 0));
	Check(events->RemoveEventListener(TritonEventScroll, sink, 0));
	PumpHostEvents();
	VerifyShell(2 == sink->scrolls);
	Check(events->AddEventListener(TritonEventScroll, sink, TritonIncludeSynthetic));
	Check(modal->ShowModal());
	Check(window->scrollBy(20, 30));
	Check(CheckScrollOffset(root, 0, 0));
	Check(modal->Close(NULL));
	PumpHostEvents();
	VerifyShell(2 == sink->scrolls);
	Check(window->scrollTo(0, 40));
	ShowWindow(child, SW_HIDE);
	hr = window->scrollBy(10, 15);
	ShowWindow(child, SW_SHOWNOACTIVATE);
	VerifyShell(S_OK == hr);
	PumpHostEvents();
	Check(CheckScrollOffset(root, 0, 40));
	VerifyShell(2 == sink->scrolls);
	wprintf(L"PASS scroll events quirks body alias, reveal, listener removal, modal and hidden views\n");

	Check(window->scrollTo(0, 60));
	Check(document->put_designMode(CStackBSTR(L"On")));
	Check(document->put_designMode(CStackBSTR(L"Off")));
	PumpHostEvents();
	VerifyShell(2 == sink->scrolls);
	events.Release();
	root.Release();
	Check(WindowScrollRoot(window, &root));
	Check(root.QueryInterface(&events));
	Check(events->AddEventListener(TritonEventScroll, sink, TritonIncludeSynthetic));
	Check(window->scrollTo(0, 80));
	PumpHostEvents();
	VerifyShell(3 == sink->scrolls);
	Check(window->scrollTo(0, 100));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	VerifyShell(3 == sink->scrolls);
	wprintf(L"PASS scroll events retire pending work on mode change and navigation\n");

Cleanup:
	return hr;
}

static HRESULT CheckSingleClip (IHTMLRectCollection* fragments, LONG left, LONG top, LONG right, LONG bottom)
{
	HRESULT hr;
	LONG value;
	VARIANT index = {0};
	VARIANT item = {0};
	TStackRef<IHTMLRect> rect;
	VerifyShell(fragments && S_OK == fragments->get_length(&value) && 1 == value);
	index.vt = VT_I4;
	Check(fragments->item(&index, &item));
	VerifyShell(VT_DISPATCH == item.vt && item.pdispVal);
	Check(item.pdispVal->QueryInterface(IID_IHTMLRect, reinterpret_cast<void**>(&rect)));
	VerifyShell(S_OK == rect->get_left(&value) && left == value);
	VerifyShell(S_OK == rect->get_top(&value) && top == value);
	VerifyShell(S_OK == rect->get_right(&value) && right == value);
	VerifyShell(S_OK == rect->get_bottom(&value) && bottom == value);

Cleanup:
	VariantClear(&item);
	return hr;
}

static DWORD WINAPI WrongThreadClip (void* data)
{
	ITritonElementView3* target = static_cast<ITritonElementView3*>(data);
	IHTMLRect* rect = reinterpret_cast<IHTMLRect*>(1);
	IHTMLRectCollection* fragments = reinterpret_cast<IHTMLRectCollection*>(1);
	return RPC_E_WRONG_THREAD == target->GetClippedClientRect(&rect) && !rect &&
		RPC_E_WRONG_THREAD == target->GetClippedClientRects(&fragments) && !fragments;
}

class CFieldSelectionSink : public CBaseUnknown, public ITritonElementEventSink2
{
public:
	UINT count;
	LONG first;
	LONG last;
	bool failed;

	CFieldSelectionSink () : count(0), first(-1), last(-1), failed(false)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonElementEventSink)
		UNK_INTERFACE(ITritonElementEventSink2)
	END_UNK_MAP

	IFACEMETHODIMP OnElementEvent (const TritonElementEvent*, DWORD*)
	{
		failed = true;
		return E_UNEXPECTED;
	}

	IFACEMETHODIMP OnElementEvent2 (const TritonElementEvent* info, const TritonElementEventDetails* details, DWORD* actions)
	{
		HRESULT hr = S_OK;
		TStackRef<ITritonTextControl> field;
		++count;
		VerifyShell(TritonEventTextSelectionChange == info->kind && TritonPhaseTarget == info->phase);
		VerifyShell(info->target && info->target == info->currentTarget && !info->submitter);
		VerifyShell(TritonOriginSynthetic == info->origin && !info->state && !details->available && !*actions);
		Check(info->target->QueryInterface(IID_ITritonTextControl, reinterpret_cast<void**>(&field)));
		Check(field->get_selectionStart(&first));
		Check(field->get_selectionEnd(&last));

	Cleanup:
		if(FAILED(hr))
		{
			failed = true;
		}
		return hr;
	}
};

static HRESULT TestFieldSelectionEvents (IOleObject* control, HWND child)
{
	static const WCHAR page[] = L"<!doctype html><style>body{margin:0}input{width:260px;height:36px}</style>"
		L"<input id='field' value='abcdef'><dialog id='modal'><input id='inside' value='abc'></dialog>";
	HRESULT hr;
	const DWORD kind = TritonEventTextSelectionChange;
	const DWORD opt = TritonIncludeSynthetic;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IHTMLElement2> focus;
	TStackRef<ITritonTextControl> field;
	TStackRef<ITritonTextControl> inside;
	TStackRef<ITritonElementEvents> events;
	TStackRef<ITritonElementEvents> inner;
	TStackRef<ITritonHtmlDialogElement> modal;
	TStackRef<CFieldSelectionSink> sink;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(dispatch.QueryInterface(&dom));
	Check(FindField(dom, L"field", &field));
	Check(field.QueryInterface(&focus));
	Check(field.QueryInterface(&events));
	Check(FindField(dom, L"modal", &modal));
	Check(FindField(dom, L"inside", &inside));
	Check(inside.QueryInterface(&inner));
	sink.Attach(__new CFieldSelectionSink);
	CheckAlloc(sink);
	Check(focus->focus());
	Check(field->setSelectionRange(1, 4, CStackBSTR(L"backward")));
	Check(events->AddEventListener(kind, sink, opt));
	PumpHostEvents();
	VerifyShell(!sink->count);
	NavigationKey(child, VK_RIGHT);
	VerifyShell(!sink->count);
	PumpHostEvents();
	VerifyShell(1 == sink->count && 4 == sink->first && 4 == sink->last);
	SendMessageW(child, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(140, 16));
	SendMessageW(child, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(10, 16));
	SendMessageW(child, WM_LBUTTONUP, 0, MAKELPARAM(10, 16));
	PumpHostEvents();
	VerifyShell(2 == sink->count && sink->first < sink->last && !sink->failed);
	wprintf(L"PASS field selection event keyboard collapse, pointer drag and extended sink range reads\n");

	Check(field->setSelectionRange(1, 1, NULL));
	Check(modal->ShowModal());
	Check(inner->AddEventListener(kind, sink, opt));
	Check(inside->setSelectionRange(2, 2, NULL));
	PumpHostEvents();
	VerifyShell(3 == sink->count && 2 == sink->first && 2 == sink->last);
	Check(field->setSelectionRange(3, 3, NULL));
	Check(modal->Close(NULL));
	PumpHostEvents();
	VerifyShell(3 == sink->count);
	Check(field->setSelectionRange(5, 5, NULL));
	ShowWindow(child, SW_HIDE);
	ShowWindow(child, SW_SHOWNOACTIVATE);
	PumpHostEvents();
	VerifyShell(3 == sink->count);
	Check(field->setSelectionRange(4, 4, NULL));
	PumpHostEvents();
	VerifyShell(4 == sink->count && 4 == sink->first && !sink->failed);
	wprintf(L"PASS field selection event modal scope, hidden view drops pending work and observation resumes\n");

	Check(field->setSelectionRange(0, 1, NULL));
	Check(document->put_designMode(CStackBSTR(L"On")));
	Check(document->put_designMode(CStackBSTR(L"Off")));
	PumpHostEvents();
	VerifyShell(4 == sink->count);
	field.Release();
	events.Release();
	Check(FindField(dom, L"field", &field));
	Check(field.QueryInterface(&events));
	Check(events->AddEventListener(kind, sink, opt));
	Check(field->setSelectionRange(2, 5, NULL));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	VerifyShell(4 == sink->count && !sink->failed);
	wprintf(L"PASS field selection event Design mode and reload discard pending changes\n");

Cleanup:
	return hr;
}

static DWORD WINAPI WrongThreadReplace (void* data)
{
	ITritonTextControl2* field = static_cast<ITritonTextControl2*>(data);
	return RPC_E_WRONG_THREAD == field->ReplaceSelection(NULL);
}

static HRESULT TestReplaceSelection (IOleObject* control)
{
	static const WCHAR page[] = L"<!doctype html><div id='parent'><input id='field' value='abcdef'></div>"
		L"<input id='secret' type='password'><input id='file' type='file'>"
		L"<input id='hidden' type='hidden'><input id='box' type='checkbox'>"
		L"<select id='list'><option>Choice</option></select>"
		L"<dialog id='modal'><input id='inside'></dialog>";
	static const PCWSTR excluded[] = {L"secret", L"file", L"hidden", L"box", L"list", L"modal"};
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IHTMLElement> parent;
	TStackRef<IHTMLInputElement> input;
	TStackRef<ITritonTextControl> original;
	TStackRef<ITritonTextControl2> field;
	TStackRef<ITritonTextControl2> inside;
	TStackRef<ITritonHtmlDialogElement> modal;
	TStackRef<IUnknown> identity;
	TStackRef<IUnknown> extended;
	HANDLE worker = NULL;
	DWORD code;
	LPOLESTR name = L"ReplaceSelection";
	DISPID member;
	CStackBSTR value;
	CStackBSTR direction;
	LONG offset;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&dom));
	Check(dispatch.QueryInterface(&document));
	Check(FindField(dom, L"secret", &original));
	original.Release();
	for(UINT i = 0; i < ARRAYSIZE(excluded); ++i)
	{
		VerifyShell(E_NOINTERFACE == FindField(dom, excluded[i], &field) && !field);
	}
	Check(FindField(dom, L"field", &input));
	Check(input.QueryInterface(&original));
	Check(original.QueryInterface(&field));
	Check(input.QueryInterface(&identity));
	Check(field.QueryInterface(&extended));
	VerifyShell(identity == static_cast<IUnknown*>(extended));
	VerifyShell(DISP_E_UNKNOWNNAME == input->GetIDsOfNames(IID_NULL, &name, 1, LOCALE_USER_DEFAULT, &member));
	wprintf(L"PASS replace selection typed COM identity, original range IID and excluded field types\n");

	Check(original->setSelectionRange(1, 4, CStackBSTR(L"backward")));
	worker = CreateThread(NULL, 0, WrongThreadReplace, static_cast<ITritonTextControl2*>(field), 0, NULL);
	VerifyShell(worker && WAIT_OBJECT_0 == WaitForSingleObject(worker, INFINITE));
	VerifyShell(GetExitCodeThread(worker, &code) && 1 == code);
	Check(FindField(dom, L"modal", &modal));
	Check(FindField(dom, L"inside", &inside));
	Check(modal->ShowModal());
	VerifyShell(E_ACCESSDENIED == field->ReplaceSelection(NULL));
	VerifyShell(S_OK == inside->ReplaceSelection(CStackBSTR(L"inside")));
	Check(modal->Close(NULL));
	PumpHostEvents();
	VerifyShell(S_OK == input->get_value(&value) && !lstrcmpW(value, L"abcdef"));
	VerifyShell(S_OK == original->get_selectionStart(&offset) && 1 == offset);
	VerifyShell(S_OK == original->get_selectionEnd(&offset) && 4 == offset);
	VerifyShell(S_OK == original->get_selectionDirection(&direction) && !lstrcmpW(direction, L"backward"));
	wprintf(L"PASS replace selection owning thread, modal containment and unchanged blocked range\n");

	Check(FindField(dom, L"parent", &parent));
	Check(parent->put_innerHTML(CStackBSTR(L"<input id='field' value='new'>")));
	VerifyShell(FAILED(field->ReplaceSelection(CStackBSTR(L"stale"))));
	input.Release();
	value.Clear();
	Check(FindField(dom, L"field", &input));
	VerifyShell(S_OK == input->get_value(&value) && !lstrcmpW(value, L"new"));
	field.Release();
	Check(input.QueryInterface(&field));
	VerifyShell(S_OK == field->ReplaceSelection(CStackBSTR(L"live")));
	Check(document->put_designMode(CStackBSTR(L"On")));
	VerifyShell(FAILED(field->ReplaceSelection(NULL)));
	Check(document->put_designMode(CStackBSTR(L"Off")));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	VerifyShell(FAILED(field->ReplaceSelection(CStackBSTR(L"stale"))));
	input.Release();
	dom.Release();
	dispatch.Release();
	value.Clear();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&dom));
	Check(FindField(dom, L"field", &input));
	VerifyShell(S_OK == input->get_value(&value) && !lstrcmpW(value, L"abcdef"));
	wprintf(L"PASS replace selection same-ID replacement, Design mode and stale binding after reload\n");

Cleanup:
	if(worker)
	{
		CloseHandle(worker);
	}
	return hr;
}

static HRESULT TestClippedClientRect (IOleObject* control, HWND child)
{
	static const WCHAR page[] = L"<!doctype html><style>body{margin:0}"
		L"#outer{width:130px;height:120px;overflow:hidden}"
		L"#inner{width:95px;height:60px;margin-left:45px;overflow:hidden}"
		L"#item{width:80px;height:50px;margin-left:60px}"
		L"#pin{position:fixed;top:-7px;left:-8px;width:60px;height:18px}</style>"
		L"<div id='outer'><div style='height:40px'></div><div id='inner'>"
		L"<div style='height:40px'></div><div id='item'></div></div></div>"
		L"<div id='pin'></div><div style='height:2000px'></div>"
		L"<dialog id='modal'><button id='inside'>OK</button></dialog>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IHTMLWindow2> window;
	TStackRef<IHTMLElement> item;
	TStackRef<IHTMLElement2> root;
	TStackRef<ITritonElementView> original;
	TStackRef<ITritonElementView2> target;
	TStackRef<ITritonElementView3> fragments;
	TStackRef<ITritonElementView3> pin;
	TStackRef<ITritonElementView3> inside;
	TStackRef<IHTMLRectCollection> snapshot;
	TStackRef<IHTMLRectCollection> current;
	IHTMLRectCollection* rejected = reinterpret_cast<IHTMLRectCollection*>(1);
	HRESULT clipHr;
	TStackRef<ITritonHtmlDialogElement> modal;
	TStackRef<IUnknown> identity;
	TStackRef<IUnknown> viewIdentity;
	TStackRef<IHTMLRect> rect;
	IHTMLRect* failed = reinterpret_cast<IHTMLRect*>(1);
	HANDLE worker = NULL;
	DWORD code;
	LONG edge;
	LPOLESTR name = L"GetClippedClientRect";
	DISPID id;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(dispatch.QueryInterface(&dom));
	Check(document->get_parentWindow(&window));
	Check(WindowScrollRoot(window, &root));
	Check(FindField(dom, L"item", &item));
	Check(FindField(dom, L"pin", &pin));
	Check(FindField(dom, L"modal", &modal));
	Check(FindField(dom, L"inside", &inside));
	VerifyShell(E_NOINTERFACE == dom.QueryInterface(&target));
	Check(item.QueryInterface(&original));
	Check(original.QueryInterface(&target));
	Check(item.QueryInterface(&identity));
	Check(target.QueryInterface(&viewIdentity));
	VerifyShell(identity == static_cast<IUnknown*>(viewIdentity));
	VerifyShell(DISP_E_UNKNOWNNAME == item->GetIDsOfNames(IID_NULL, &name, 1, LOCALE_USER_DEFAULT, &id));
	VerifyShell(E_POINTER == target->GetClippedClientRect(NULL));
	VerifyShell(E_NOINTERFACE == dom.QueryInterface(&fragments));
	Check(target.QueryInterface(&fragments));
	viewIdentity.Release();
	Check(fragments.QueryInterface(&viewIdentity));
	VerifyShell(identity == static_cast<IUnknown*>(viewIdentity));
	name = L"GetClippedClientRects";
	VerifyShell(DISP_E_UNKNOWNNAME == item->GetIDsOfNames(IID_NULL, &name, 1, LOCALE_USER_DEFAULT, &id));
	VerifyShell(E_POINTER == fragments->GetClippedClientRects(NULL));
	worker = CreateThread(NULL, 0, WrongThreadClip, static_cast<ITritonElementView3*>(fragments), 0, NULL);
	VerifyShell(worker && WAIT_OBJECT_0 == WaitForSingleObject(worker, INFINITE));
	VerifyShell(GetExitCodeThread(worker, &code) && 1 == code);
	ShowWindow(child, SW_HIDE);
	hr = target->GetClippedClientRect(&failed);
	clipHr = fragments->GetClippedClientRects(&rejected);
	ShowWindow(child, SW_SHOWNOACTIVATE);
	VerifyShell(OLE_E_NOT_INPLACEACTIVE == hr && !failed);
	wprintf(L"PASS clipped rect typed interface identity, null output, owning thread and hidden view\n");

	VerifyShell(OLE_E_NOT_INPLACEACTIVE == clipHr && !rejected);
	wprintf(L"PASS clip fragments typed COM identity, null output, wrong thread and hidden view\n");
	Check(modal->ShowModal());
	failed = reinterpret_cast<IHTMLRect*>(1);
	VerifyShell(E_ACCESSDENIED == target->GetClippedClientRect(&failed) && !failed);
	VerifyShell(S_OK == inside->GetClippedClientRect(&rect) && rect);
	rect.Release();
	rejected = reinterpret_cast<IHTMLRectCollection*>(1);
	VerifyShell(E_ACCESSDENIED == fragments->GetClippedClientRects(&rejected) && !rejected);
	VerifyShell(S_OK == inside->GetClippedClientRects(&current) && current);
	VerifyShell(S_OK == current->get_length(&edge) && edge > 0);
	current.Release();
	Check(modal->Close(NULL));
	PumpHostEvents();
	// The outer clip supplies the right edge and the inner clip the bottom.
	VerifyShell(S_OK == target->GetClippedClientRect(&rect) && rect);
	VerifyShell(S_OK == rect->get_left(&edge) && 105 == edge);
	VerifyShell(S_OK == rect->get_right(&edge) && 130 == edge);
	VerifyShell(S_OK == rect->get_top(&edge) && 80 == edge);
	VerifyShell(S_OK == rect->get_bottom(&edge) && 100 == edge);
	rect.Release();
	VerifyShell(S_OK == fragments->GetClippedClientRects(&snapshot));
	Check(CheckSingleClip(snapshot, 105, 80, 130, 100));
	Check(window->scrollTo(0, 90));
	VerifyShell(S_OK == target->GetClippedClientRect(&rect) && rect);
	VerifyShell(S_OK == rect->get_top(&edge) && 0 == edge);
	VerifyShell(S_OK == rect->get_bottom(&edge) && 10 == edge);
	rect.Release();
	VerifyShell(S_OK == fragments->GetClippedClientRects(&current));
	Check(CheckSingleClip(current, 105, 0, 130, 10));
	current.Release();
	Check(window->scrollTo(0, 100));
	failed = reinterpret_cast<IHTMLRect*>(1);
	VerifyShell(S_FALSE == target->GetClippedClientRect(&failed) && !failed);
	VerifyShell(S_OK == pin->GetClippedClientRect(&rect) && rect);
	VerifyShell(S_OK == rect->get_left(&edge) && 0 == edge);
	VerifyShell(S_OK == rect->get_top(&edge) && 0 == edge);
	VerifyShell(S_OK == rect->get_right(&edge) && 52 == edge);
	VerifyShell(S_OK == rect->get_bottom(&edge) && 11 == edge);
	VerifyShell(S_OK == fragments->GetClippedClientRects(&current) && current);
	VerifyShell(S_OK == current->get_length(&edge) && !edge);
	current.Release();
	VerifyShell(S_OK == pin->GetClippedClientRects(&current));
	Check(CheckSingleClip(current, 0, 0, 52, 11));
	wprintf(L"PASS clip fragments modal scope, nested panes, viewport clipping and fixed target\n");
	Check(CheckScrollOffset(root, 0, 100));
	wprintf(L"PASS clipped rect modal scope, nested clips, viewport edge and fixed target\n");

	Check(document->put_designMode(CStackBSTR(L"On")));
	failed = reinterpret_cast<IHTMLRect*>(1);
	VerifyShell(FAILED(target->GetClippedClientRect(&failed)) && !failed);
	rejected = reinterpret_cast<IHTMLRectCollection*>(1);
	VerifyShell(FAILED(fragments->GetClippedClientRects(&rejected)) && !rejected);
	Check(document->put_designMode(CStackBSTR(L"Off")));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	failed = reinterpret_cast<IHTMLRect*>(1);
	VerifyShell(FAILED(target->GetClippedClientRect(&failed)) && !failed);
	rejected = reinterpret_cast<IHTMLRectCollection*>(1);
	VerifyShell(FAILED(fragments->GetClippedClientRects(&rejected)) && !rejected);
	VerifyShell(S_OK == rect->get_right(&edge) && 52 == edge);
	Check(CheckSingleClip(snapshot, 105, 80, 130, 100));
	wprintf(L"PASS clip fragments Design mode, stale target and retained snapshot after scrolling and reload\n");
	wprintf(L"PASS clipped rect Design mode, stale binding and independent snapshot after reload\n");

Cleanup:
	if(worker)
	{
		CloseHandle(worker);
	}
	return hr;
}

static DWORD WINAPI WrongThreadNearest (void* data)
{
	ITritonElementView* target = static_cast<ITritonElementView*>(data);
	return RPC_E_WRONG_THREAD == target->ScrollIntoViewNearest();
}

static HRESULT TestNearestScroll (IOleObject* control, HWND child)
{
	static const WCHAR page[] = L"<!doctype html><style>body{margin:0}"
		L"#outer{width:240px;height:160px;overflow:scroll}"
		L"#inner{margin-left:140px;width:200px;height:100px;overflow:scroll}"
		L"#item{margin-left:230px;width:30px;height:20px}"
		L".space{width:600px;height:600px}#pin{position:fixed;top:10px;width:40px;height:10px}"
		L"#start{position:absolute;top:30px;width:20px;height:10px}</style>"
		L"<div id='outer'><div style='height:120px'></div><div id='inner'>"
		L"<div style='height:180px'></div><div id='item'></div><div id='large' class='space'></div></div>"
		L"<div class='space'></div></div><div id='pin'></div><div id='start'></div>"
		L"<div id='hidden' style='display:none'></div><div style='height:2400px'></div>"
		L"<dialog id='modal'><button id='inside'>OK</button></dialog>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IHTMLWindow2> window;
	TStackRef<IHTMLElement2> root;
	TStackRef<IHTMLElement2> outer;
	TStackRef<IHTMLElement2> inner;
	TStackRef<IHTMLElement> item;
	TStackRef<ITritonElementView> target;
	TStackRef<ITritonElementView> large;
	TStackRef<ITritonElementView> pin;
	TStackRef<ITritonElementView> start;
	TStackRef<ITritonElementView> hidden;
	TStackRef<ITritonElementView> inside;
	TStackRef<ITritonHtmlDialogElement> modal;
	TStackRef<IUnknown> identity;
	TStackRef<IUnknown> viewIdentity;
	HANDLE worker = NULL;
	DWORD code;
	LPOLESTR name = L"ScrollIntoViewNearest";
	DISPID id;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(dispatch.QueryInterface(&dom));
	Check(document->get_parentWindow(&window));
	Check(WindowScrollRoot(window, &root));
	Check(FindField(dom, L"outer", &outer));
	Check(FindField(dom, L"inner", &inner));
	Check(FindField(dom, L"item", &item));
	Check(FindField(dom, L"large", &large));
	Check(FindField(dom, L"pin", &pin));
	Check(FindField(dom, L"start", &start));
	Check(FindField(dom, L"hidden", &hidden));
	Check(FindField(dom, L"inside", &inside));
	Check(FindField(dom, L"modal", &modal));
	VerifyShell(E_NOINTERFACE == dom.QueryInterface(&target));
	Check(item.QueryInterface(&target));
	Check(item.QueryInterface(&identity));
	Check(target.QueryInterface(&viewIdentity));
	VerifyShell(identity == static_cast<IUnknown*>(viewIdentity));
	VerifyShell(DISP_E_UNKNOWNNAME == item->GetIDsOfNames(IID_NULL, &name, 1, LOCALE_USER_DEFAULT, &id));
	worker = CreateThread(NULL, 0, WrongThreadNearest, static_cast<ITritonElementView*>(target), 0, NULL);
	VerifyShell(worker && WAIT_OBJECT_0 == WaitForSingleObject(worker, INFINITE));
	VerifyShell(GetExitCodeThread(worker, &code) && 1 == code);
	ShowWindow(child, SW_HIDE);
	hr = target->ScrollIntoViewNearest();
	ShowWindow(child, SW_SHOWNOACTIVATE);
	VerifyShell(OLE_E_NOT_INPLACEACTIVE == hr);
	Check(CheckScrollOffset(inner, 0, 0));
	Check(CheckScrollOffset(outer, 0, 0));
	wprintf(L"PASS nearest scroll element identity, typed COM only, owning thread and inactive view\n");

	Check(modal->ShowModal());
	VerifyShell(E_ACCESSDENIED == target->ScrollIntoViewNearest());
	VerifyShell(S_OK == inside->ScrollIntoViewNearest());
	Check(CheckScrollOffset(inner, 0, 0));
	Check(CheckScrollOffset(outer, 0, 0));
	Check(modal->Close(NULL));
	PumpHostEvents();
	// First expose the item's right and bottom edges in the inner pane.
	// Its newly visible portion then needs only 100 x 60 in the outer pane.
	VerifyShell(S_OK == target->ScrollIntoViewNearest());
	Check(CheckScrollOffset(inner, 60, 100));
	Check(CheckScrollOffset(outer, 100, 60));
	VerifyShell(S_OK == target->ScrollIntoViewNearest());
	Check(CheckScrollOffset(inner, 60, 100));
	Check(CheckScrollOffset(outer, 100, 60));
	Check(inner->put_scrollTop(350));
	VerifyShell(S_OK == large->ScrollIntoViewNearest());
	Check(CheckScrollOffset(inner, 60, 350));
	Check(CheckScrollOffset(outer, 100, 60));
	wprintf(L"PASS nearest scroll modal containment, nested panes on both axes, repeat and oversized target\n");

	Check(window->scrollTo(0, 800));
	VerifyShell(S_OK == pin->ScrollIntoViewNearest());
	VerifyShell(S_OK == hidden->ScrollIntoViewNearest());
	Check(CheckScrollOffset(root, 0, 800));
	VerifyShell(S_OK == start->ScrollIntoViewNearest());
	Check(CheckScrollOffset(root, 0, 30));
	wprintf(L"PASS nearest scroll fixed and unrendered targets leave viewport alone, offscreen target aligns to nearest edge\n");

	Check(document->put_designMode(CStackBSTR(L"On")));
	VerifyShell(FAILED(target->ScrollIntoViewNearest()));
	Check(document->put_designMode(CStackBSTR(L"Off")));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	VerifyShell(FAILED(target->ScrollIntoViewNearest()));
	wprintf(L"PASS nearest scroll Design mode and stale target after reload\n");

Cleanup:
	if(worker)
	{
		CloseHandle(worker);
	}
	return hr;
}

static HRESULT TestWindowScrolling (IOleObject* control, HWND child)
{
	static const WCHAR page[] = L"<!doctype html><style>body{margin:0}.big{width:2400px;height:2500px}"
		L"#marker{margin-left:60px;width:80px;height:30px}#nested{width:90px;height:40px;overflow:scroll}</style>"
		L"<div id='extent' class='big'><div style='height:100px'></div><div id='marker'>Scroll</div>"
		L"<div id='nested'><div style='height:600px;width:600px'>Inner</div></div></div>"
		L"<dialog id='modal'>Modal</dialog>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IHTMLWindow2> window;
	TStackRef<IHTMLWindow2> replacement;
	TStackRef<IHTMLDocument2> detached;
	TStackRef<IHTMLElement2> root;
	TStackRef<IHTMLElement2> nested;
	TStackRef<IHTMLElement> marker;
	TStackRef<IHTMLElement2> geometry;
	TStackRef<IHTMLElement> extent;
	TStackRef<ITritonElementEvents> events;
	TStackRef<CWindowScrollSink> sink;
	TStackRef<ITritonHtmlDialogElement> modal;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	CStackBSTR before;
	CStackBSTR source;
	CStackBSTR after;
	CStackBSTR saved;
	VARIANT_BOOL enabled;
	LONG width;
	LONG height;
	LONG maxX;
	LONG maxY;
	HANDLE worker = NULL;
	DWORD code;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(dispatch.QueryInterface(&dom));
	Check(dispatch.QueryInterface(&authored));
	Check(dispatch.QueryInterface(&persist));
	Check(authored->CopyAuthoredMarkup(&before, &source));
	Check(document->get_parentWindow(&window));
	Check(WindowScrollRoot(window, &root));
	Check(FindField(dom, L"nested", &nested));
	Check(FindField(dom, L"marker", &marker));
	Check(FindField(dom, L"extent", &extent));
	Check(FindField(dom, L"modal", &modal));
	Check(marker.QueryInterface(&geometry));
	Check(marker.QueryInterface(&events));
	Check(nested->put_scrollLeft(13));
	Check(nested->put_scrollTop(19));
	for(UINT pass = 0; pass < 2; ++pass)
	{
		TStackRef<IHTMLRect> rect;
		LONG left;
		LONG top;
		Check(pass ? DispatchWindowScroll(window, L"scrollTo", 36, 80) : window->scrollTo(36, 80));
		Check(CheckScrollOffset(root, 36, 80));
		Check(pass ? DispatchWindowScroll(window, L"scrollBy", 12, -20) : window->scrollBy(12, -20));
		Check(CheckScrollOffset(root, 48, 60));
		Check(geometry->getBoundingClientRect(&rect));
		Check(rect->get_left(&left));
		Check(rect->get_top(&top));
		VerifyShell(12 == left && 40 == top);
		Check(pass ? DispatchWindowScroll(window, L"scroll", 7, 15) : window->scroll(7, 15));
		Check(CheckScrollOffset(root, 7, 15));
		Check(CheckScrollOffset(nested, 13, 19));
	}
	wprintf(L"PASS window scroll typed and Automation methods, CSS coordinates and nested overflow\n");

	Check(window->scrollTo(36, 80));
	sink.Attach(__new CWindowScrollSink);
	CheckAlloc(sink);
	sink->window.Set(window);
	Check(events->AddEventListener(TritonEventClick, sink, TritonIncludeSynthetic));
	Check(marker->click());
	Check(events->RemoveEventListener(TritonEventClick, sink, 0));
	Check(CheckScrollOffset(root, 48, 60));
	worker = CreateThread(NULL, 0, WrongThreadScroll, static_cast<IHTMLWindow2*>(window), 0, NULL);
	VerifyShell(worker && WAIT_OBJECT_0 == WaitForSingleObject(worker, INFINITE));
	VerifyShell(GetExitCodeThread(worker, &code) && 1 == code);
	Check(CheckScrollOffset(root, 48, 60));
	ShowWindow(child, SW_HIDE);
	hr = window->scroll(0, 0);
	ShowWindow(child, SW_SHOWNOACTIVATE);
	VerifyShell(S_OK == hr);
	Check(CheckScrollOffset(root, 48, 60));
	Check(window->scroll(0, 0));
	Check(modal->ShowModal());
	Check(window->scroll(10, 50));
	Check(window->scrollBy(10, 50));
	Check(window->scrollTo(10, 50));
	Check(CheckScrollOffset(root, 0, 0));
	Check(modal->Close(NULL));
	wprintf(L"PASS window scroll native callback, owning thread, hidden view and modal isolation\n");

	Check(window->scroll(7, 15));
	Check(window->scrollBy(0, 0));
	Check(CheckScrollOffset(root, 7, 15));
	Check(window->scrollBy(LONG_MAX, LONG_MAX));
	Check(root->get_scrollLeft(&maxX));
	Check(root->get_scrollTop(&maxY));
	Check(root->get_scrollWidth(&width));
	Check(root->get_scrollHeight(&height));
	VerifyShell(maxX > 0 && maxX < width && maxY > 0 && maxY < height);
	Check(window->scrollBy(LONG_MAX, 0));
	Check(CheckScrollOffset(root, maxX, maxY));
	Check(window->scrollBy(LONG_MIN, LONG_MIN));
	Check(CheckScrollOffset(root, 0, 0));
	Check(window->scroll(LONG_MAX, LONG_MAX));
	Check(CheckScrollOffset(root, maxX, maxY));
	Check(extent->put_className(CStackBSTR(L"small")));
	Check(window->scrollBy(20, 30));
	Check(CheckScrollOffset(root, 0, 0));
	Check(extent->put_className(CStackBSTR(L"big")));
	Check(window->scrollBy(12, 25));
	Check(CheckScrollOffset(root, 12, 25));
	wprintf(L"PASS window scroll extreme signed deltas, clamping, layout changes and non-scrollable viewport\n");

	Check(authored->CopyAuthoredMarkup(&after, &saved));
	VerifyShell(!lstrcmpW(before, after) && !lstrcmpW(source, saved));
	VerifyShell(S_FALSE == persist->IsDirty() && !GetModuleHandleW(L"chakra.dll"));
	VerifyShell(S_OK == document->queryCommandEnabled(CStackBSTR(L"Undo"), &enabled) && !enabled);
	VerifyShell(S_OK == document->queryCommandEnabled(CStackBSTR(L"Redo"), &enabled) && !enabled);
	Check(TestFrameScrolling(loader, browser, child));
	// A retained top-level window cannot scroll the replacement document.
	dispatch.Release();
	document.Release();
	root.Release();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(document->get_parentWindow(&replacement));
	Check(WindowScrollRoot(replacement, &root));
	Check(replacement->scroll(0, 40));
	Check(window->scroll(5, 5));
	Check(window->scrollBy(8, 8));
	Check(window->scrollTo(0, 0));
	Check(CheckScrollOffset(root, 0, 40));
	dom.Release();
	authored.Release();
	persist.Release();
	VerifyShell(OLE_E_NOCONNECTION == window->get_document(&detached) && !detached);
	VerifyShell(S_OK == window->scrollBy(3, 4));
	VerifyShell(S_OK == window->scroll(1, 2));
	Check(CheckScrollOffset(root, 0, 40));
	wprintf(L"PASS window scroll reload, detached window, scripting denied, clean source and history\n");

Cleanup:
	if(worker)
	{
		CloseHandle(worker);
	}
	return hr;
}

static HRESULT TestElementPress (IOleObject* object, HWND child)
{
	static const WCHAR html[] = L"<!doctype html><style>body{margin:0}#leaf{display:block;width:180px;height:36px;"
		L"background:teal}#pad{height:40px}#end{height:1200px}</style><div id='pad'></div>"
		L"<div id='list'><div id='row' tabindex='0'><span id='leaf'>Select this ordinary text</span></div>"
		L"<button id='cmd' type='button'>Run</button><button id='off' disabled>Off</button>"
		L"<span id='hidden' hidden>Hidden</span><a id='link' href='#end'>Link</a>"
		L"<details><summary id='head'>Expand</summary>Details</details>"
		L"<input type='checkbox' id='box'><label for='box' id='label'>Check</label></div>"
		L"<dialog id='modal'><button>Close</button></dialog><div id='end'></div>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IHTMLWindow2> window;
	TStackRef<IHTMLElement> leaf;
	TStackRef<IHTMLElement> hidden;
	TStackRef<IHTMLElement> link;
	TStackRef<IHTMLElement> detached;
	TStackRef<IHTMLElement> disabled;
	TStackRef<IHTMLElement2> button;
	TStackRef<IHTMLInputElement> box;
	VARIANT_BOOL checked;
	TStackRef<ITritonHtmlDialogElement> modal;
	TStackRef<ITritonElementEvents> events;
	TStackRef<IHTMLSelectionObject> selection;
	TStackRef<CActivationSink> sink;
	TStackRef<IPersistStreamInit> persist;
	CStackBSTR type;
	HANDLE worker = NULL;
	DWORD result;
	LPARAM at;
	LPARAM drag;
	Check(object->QueryInterface(&loader));
	Check(object->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(html), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(dispatch.QueryInterface(&dom));
	Check(dispatch.QueryInterface(&persist));
	Check(FindField(dom, L"leaf", &leaf));
	Check(FindField(dom, L"list", &events));
	Check(FindField(dom, L"cmd", &button));
	Check(FindField(dom, L"box", &box));
	Check(FindField(dom, L"hidden", &hidden));
	Check(FindField(dom, L"off", &disabled));
	Check(FindField(dom, L"link", &link));
	Check(FindField(dom, L"modal", &modal));
	sink.Attach(__new CActivationSink);
	CheckAlloc(sink);
	Check(events->AddEventListener(TritonEventPointerDown, sink, 0));
	Check(events->AddEventListener(TritonEventPointerUp, sink, 0));
	Check(events->AddEventListener(TritonEventClick, sink, TritonCapture));
	Check(events->AddEventListener(TritonEventClick, sink, TritonIncludeSynthetic));
	Check(button->focus());
	VerifyShell(S_OK == leaf->click() && 1 == sink->synthetic && !sink->captures && HostFocus(document, L"cmd"));
	sink->cancel = TritonEventClick;
	VerifyShell(S_FALSE == leaf->click() && 2 == sink->synthetic && !sink->failed);
	sink->cancel = 0;
	Check(document->createElement(CStackBSTR(L"div"), &detached));
	VerifyShell(FAILED(detached->click()));
	VerifyShell(S_FALSE == hidden->click() && S_FALSE == disabled->click() && S_FALSE == link->click());
	worker = CreateThread(NULL, 0, WrongThreadClick, static_cast<IHTMLElement*>(leaf), 0, NULL);
	VerifyShell(worker && WAIT_OBJECT_0 == WaitForSingleObject(worker, INFINITE));
	VerifyShell(GetExitCodeThread(worker, &result) && 1 == result);
	Check(modal->ShowModal());
	VerifyShell(S_FALSE == leaf->click() && 2 == sink->synthetic);
	Check(modal->Close(NULL));
	PumpHostEvents();
	VerifyShell(!sink->failed && !sink->captures && !sink->down && !sink->up);
	wprintf(L"PASS ordinary click, synthetic opt-in, veto, focus, hidden, disabled, link, modal and STA boundaries\n");

	Check(document->get_parentWindow(&window));
	Check(window->scrollTo(0, 36));
	PumpHostEvents();
	Check(ActivationPoint(document, dom, child, L"leaf", sink));
	at = sink->point;
	VerifyShell(HIWORD(at) < 32);
	ActivationPress(child, at);
	VerifyShell(1 == sink->down && 1 == sink->up && 1 == sink->clicks && 1 == sink->captures && !sink->failed);
	VerifyShell(HostFocus(document, L"row"));
	Check(ActivationPoint(document, dom, child, L"cmd", sink));
	ActivationPress(child, sink->point);
	VerifyShell(2 == sink->down && 2 == sink->up && 2 == sink->clicks && !sink->failed);
	Check(ActivationPoint(document, dom, child, L"off", sink));
	ActivationPress(child, sink->point);
	VerifyShell(2 == sink->down && 2 == sink->up && 2 == sink->clicks && !sink->failed);
	Check(ActivationPoint(document, dom, child, L"head", sink));
	ActivationPress(child, sink->point);
	VerifyShell(3 == sink->down && 3 == sink->up && 3 == sink->clicks && !sink->failed);
	wprintf(L"PASS scrolled child hit, ancestor focus, capture and bubbling with coordinates, single button and disclosure activation\n");

	Check(ActivationPoint(document, dom, child, L"leaf", sink));
	at = sink->point;
	sink->cancel = TritonEventPointerDown;
	ActivationPress(child, at);
	VerifyShell(4 == sink->down && 3 == sink->up && 3 == sink->clicks);
	sink->cancel = TritonEventPointerUp;
	ActivationPress(child, at);
	VerifyShell(5 == sink->down && 4 == sink->up && 3 == sink->clicks);
	sink->cancel = 0;
	SendMessageW(child, WM_LBUTTONDOWN, MK_LBUTTON, at);
	VerifyShell(child == GetCapture() && ReleaseCapture());
	SendMessageW(child, WM_LBUTTONUP, 0, at);
	SendMessageW(child, WM_LBUTTONDOWN, MK_LBUTTON, at);
	SendMessageW(child, WM_CANCELMODE, 0, 0);
	SendMessageW(child, WM_LBUTTONUP, 0, at);
	VerifyShell(7 == sink->down && 4 == sink->up && 3 == sink->clicks);
	drag = MAKELPARAM(LOWORD(at) + 70, HIWORD(at));
	SendMessageW(child, WM_LBUTTONDOWN, MK_LBUTTON, at);
	SendMessageW(child, WM_MOUSEMOVE, MK_LBUTTON, drag);
	SendMessageW(child, WM_LBUTTONUP, 0, drag);
	Check(document->get_selection(&selection));
	VerifyShell(S_OK == selection->get_type(&type) && !lstrcmpW(type, L"Text"));
	SendMessageW(child, WM_LBUTTONDOWN, MK_LBUTTON, at);
	SendMessageW(child, WM_MOUSEMOVE, MK_LBUTTON, drag);
	SendMessageW(child, WM_LBUTTONUP, 0, at);
	VerifyShell(9 == sink->down && 3 == sink->clicks && !sink->failed && GetCapture() != child);
	wprintf(L"PASS canceled ordinary press and release, capture loss, cancel mode and text selection drag\n");

	sink->replace = TritonEventPointerDown;
	ActivationPress(child, at);
	VerifyShell(!sink->replace && !sink->failed && 3 == sink->clicks && FAILED(leaf->click()));
	// Press again before painting or measuring the new tree.
	sink->replace = TritonEventPointerUp;
	ActivationPress(child, at);

	VerifyShell(!sink->replace && !sink->failed && 3 == sink->clicks);
	Check(ActivationPoint(document, dom, child, L"leaf", sink));
	at = sink->point;
	SendMessageW(child, WM_LBUTTONDOWN, MK_LBUTTON, at);
	leaf.Release();
	Check(FindField(dom, L"leaf", &leaf));
	Check(leaf->put_outerHTML(CStackBSTR(L"<span id='leaf'>Another</span>")));
	SendMessageW(child, WM_LBUTTONUP, 0, at);
	VerifyShell(3 == sink->clicks && !sink->failed);
	leaf.Release();
	Check(FindField(dom, L"leaf", &leaf));
	Check(ActivationPoint(document, dom, child, L"leaf", sink));
	at = sink->point;
	ActivationPress(child, at);
	VerifyShell(4 == sink->clicks && 4 == sink->captures && !sink->failed);
	Check(ActivationPoint(document, dom, child, L"label", sink));
	ActivationPress(child, sink->point);
	VerifyShell(S_OK == box->get_checked(&checked) && checked);
	VerifyShell(5 == sink->clicks && 5 == sink->captures && 1 == sink->forwarded && !sink->failed);
	Check(ActivationPoint(document, dom, child, L"leaf", sink));
	at = sink->point;
	SendMessageW(child, WM_LBUTTONDOWN, MK_LBUTTON, at);
	VerifyShell(child == GetCapture());
	Check(loader->LoadHtml(SLP(html), L"about:blank"));
	PumpHostEvents();
	SendMessageW(child, WM_LBUTTONUP, 0, at);
	VerifyShell(FAILED(leaf->click()) && 5 == sink->clicks && GetCapture() != child && !sink->failed);
	VerifyShell(S_FALSE == persist->IsDirty() && !GetModuleHandleW(L"chakra.dll"));
	wprintf(L"PASS callback and mid-press same-ID replacement, fresh activation, label forwarding, reload and stale click rejection\n");

Cleanup:
	if(worker)
	{
		CloseHandle(worker);
	}
	return hr;
}

class CMotionSink : public CBaseUnknown, public ITritonElementEventSink2
{
	struct Sample
	{
		DWORD kind;
		DWORD phase;
		WCHAR target;
		WCHAR related;
	};

	Sample m_log[32];
	LPARAM m_point;
	WPARAM m_keys;

	static WCHAR Name (IHTMLElement* element)
	{
		if(!element)
		{
			return 0;
		}
		if(HostElementId(element, L"list"))
		{
			return L'L';
		}
		if(HostElementId(element, L"a"))
		{
			return L'A';
		}
		return HostElementId(element, L"b") ? L'B' : L'?';
	}

public:
	UINT count;
	bool failed;
	bool replace;
	bool stop;

	CMotionSink () : m_point(0), m_keys(0), count(0), failed(false), replace(false), stop(false)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonElementEventSink)
		UNK_INTERFACE(ITritonElementEventSink2)
	END_UNK_MAP

	VOID Move (HWND window, LPARAM point, WPARAM keys = 0)
	{
		m_point = point;
		m_keys = keys;
		SendMessageW(window, point ? WM_MOUSEMOVE : WM_MOUSELEAVE, keys, point);
	}

	bool Saw (UINT i, DWORD kind, WCHAR target, WCHAR related = 0, DWORD phase = TritonPhaseCapture) const
	{
		return !failed && i < count && m_log[i].kind == kind && m_log[i].phase == phase &&
			m_log[i].target == target && m_log[i].related == related;
	}

	IFACEMETHODIMP OnElementEvent (const TritonElementEvent*, DWORD*)
	{
		failed = true;
		return E_UNEXPECTED;
	}

	IFACEMETHODIMP OnElementEvent2 (const TritonElementEvent* info, const TritonElementEventDetails* data, DWORD* actions)
	{
		HRESULT hr = S_OK;
		VerifyShell(count < ARRAYSIZE(m_log) && HostElementId(info->currentTarget, L"list"));
		VerifyShell(TritonOriginPointer == info->origin && (info->state & TritonTrusted));
		VerifyShell(!(info->state & (TritonCancelable | TritonDefaultPrevented)));
		VerifyShell(!!(info->state & TritonBubbles) == (TritonEventPointerMove == info->kind));
		VerifyShell(!data->button && !!(data->available & TritonHasPointer) == !!m_point);
		if(m_point)
		{
			VerifyShell(data->clientX == (SHORT)LOWORD(m_point) && data->clientY == (SHORT)HIWORD(m_point));
			VerifyShell(data->buttons == (m_keys & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON | MK_XBUTTON1 | MK_XBUTTON2)));
			VerifyShell((data->available & TritonHasModifiers) && !!(data->modifiers & TritonModifierShift) == !!(m_keys & MK_SHIFT));
			VerifyShell(!!(data->modifiers & TritonModifierControl) == !!(m_keys & MK_CONTROL));
		}
		m_log[count].kind = info->kind;
		m_log[count].phase = info->phase;
		m_log[count].target = Name(info->target);
		m_log[count].related = Name(data->relatedTarget);
		++count;
		*actions = TritonPreventDefault;
		if(stop && TritonEventPointerMove == info->kind)
		{
			*actions |= TritonStopPropagation;
		}
		if(replace && TritonEventPointerEnter == info->kind && HostElementId(info->target, L"a"))
		{
			replace = false;
			Check(info->target->put_outerHTML(CStackBSTR(L"<div id='a'></div>")));
		}

	Cleanup:
		if(FAILED(hr))
		{
			failed = true;
		}
		return hr;
	}
};

static HRESULT CheckMotionOrder (HWND window, IHTMLDocument3* dom, CMotionSink* sink, LPARAM a, LPARAM b, bool styled)
{
	HRESULT hr;
	TStackRef<IHTMLElement> item;
	TStackRef<ITritonElementMatcher> matcher;
	VARIANT_BOOL hit;
	LONG width;
	Check(FindField(dom, L"a", &item));
	Check(item.QueryInterface(&matcher));
	sink->Move(window, a);
	SendMessageW(window, WM_PAINT, 0, 0);
	VerifyShell(S_OK == matcher->Matches(CStackBSTR(L":hover"), &hit) && hit);
	VerifyShell(S_OK == item->get_offsetWidth(&width) && width == (styled ? 120 : 80));
	sink->Move(window, a + 1, MK_SHIFT | MK_RBUTTON);
	sink->Move(window, b);
	SendMessageW(window, WM_PAINT, 0, 0);
	VerifyShell(S_OK == matcher->Matches(CStackBSTR(L":hover"), &hit) && !hit);
	VerifyShell(S_OK == item->get_offsetWidth(&width) && 80 == width);
	sink->Move(window, 0);
	sink->Move(window, 0);
	VerifyShell(12 == sink->count && !sink->failed);
	VerifyShell(sink->Saw(0, TritonEventPointerEnter, L'L', 0, TritonPhaseTarget));
	VerifyShell(sink->Saw(1, TritonEventPointerEnter, L'A'));
	VerifyShell(sink->Saw(2, TritonEventPointerMove, L'A'));
	VerifyShell(sink->Saw(3, TritonEventPointerMove, L'A', 0, TritonPhaseBubble));
	VerifyShell(sink->Saw(4, TritonEventPointerMove, L'A'));
	VerifyShell(sink->Saw(5, TritonEventPointerMove, L'A', 0, TritonPhaseBubble));
	VerifyShell(sink->Saw(6, TritonEventPointerLeave, L'A', L'B'));
	VerifyShell(sink->Saw(7, TritonEventPointerEnter, L'B', L'A'));
	VerifyShell(sink->Saw(8, TritonEventPointerMove, L'B'));
	VerifyShell(sink->Saw(9, TritonEventPointerMove, L'B', 0, TritonPhaseBubble));
	VerifyShell(sink->Saw(10, TritonEventPointerLeave, L'B'));
	VerifyShell(sink->Saw(11, TritonEventPointerLeave, L'L', 0, TritonPhaseTarget));
	wprintf(L"PASS pointer motion %s, sibling order, related targets, capture, bubbling, buttons and viewport exit\n",
		styled ? L"with hover CSS" : L"without hover CSS");

Cleanup:
	return hr;
}

static HRESULT TestPointerMotion (IOleObject* control, HWND window, bool styled)
{
#define MOTION_PAGE L"<!doctype html><style>body{margin:0}#a,#b{width:80px;height:36px;background:teal}"
#define MOTION_ROWS L"#pad{height:40px}#end{height:1200px}</style><div id='pad'></div>" \
	L"<div id='list'><div id='a'></div><div id='b'></div></div><dialog id='modal'>Busy</dialog><div id='end'></div>"
	static const WCHAR hover[] = MOTION_PAGE L"#a:hover,#b:hover{width:120px}" MOTION_ROWS;
	static const WCHAR plain[] = MOTION_PAGE MOTION_ROWS;
#undef MOTION_PAGE
#undef MOTION_ROWS
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IHTMLWindow2> view;
	TStackRef<ITritonElementEvents> events;
	TStackRef<ITritonHtmlDialogElement> modal;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<CActivationSink> press;
	TStackRef<CMotionSink> sink;
	TStackRef<CMotionSink> once;
	CStackBSTR before;
	CStackBSTR original;
	CStackBSTR after;
	CStackBSTR saved;
	VARIANT_BOOL state;
	LPARAM a;
	LPARAM b;
	UINT count;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(styled ? hover : plain, styled ? ARRAYSIZE(hover) - 1 : ARRAYSIZE(plain) - 1, L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(dispatch.QueryInterface(&dom));
	Check(dispatch.QueryInterface(&authored));
	Check(dispatch.QueryInterface(&persist));
	Check(authored->CopyAuthoredMarkup(&before, &original));
	Check(FindField(dom, L"list", &events));
	Check(FindField(dom, L"modal", &modal));
	Check(document->get_parentWindow(&view));
	Check(view->scrollTo(0, 36));
	PumpHostEvents();
	press.Attach(__new CActivationSink);
	CheckAlloc(press);
	Check(ActivationPoint(document, dom, window, L"a", press));
	a = press->point;
	VerifyShell(HIWORD(a) < 32);
	Check(ActivationPoint(document, dom, window, L"b", press));
	b = press->point;
	sink.Attach(__new CMotionSink);
	CheckAlloc(sink);
	Check(events->AddEventListener(TritonEventPointerEnter, sink, TritonCapture));
	Check(events->AddEventListener(TritonEventPointerLeave, sink, TritonCapture));
	Check(events->AddEventListener(TritonEventPointerMove, sink, TritonCapture));
	Check(events->AddEventListener(TritonEventPointerMove, sink, 0));
	VerifyShell(S_FALSE == events->AddEventListener(TritonEventPointerMove, sink, 0));
	Check(CheckMotionOrder(window, dom, sink, a, b, styled));
	if(styled)
	{
		goto Cleanup;
	}

	sink->count = 0;
	Check(events->AddEventListener(TritonEventPointerDown, press, 0));
	Check(events->AddEventListener(TritonEventPointerUp, press, 0));
	Check(events->AddEventListener(TritonEventClick, press, TritonCapture));
	Check(events->AddEventListener(TritonEventClick, press, 0));
	sink->Move(window, b);
	SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, b);
	sink->Move(window, b, MK_LBUTTON);
	SendMessageW(window, WM_LBUTTONUP, 0, b);
	VerifyShell(1 == press->down && 1 == press->up && 1 == press->clicks && !press->failed);
	SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, b);
	sink->Move(window, MAKELPARAM(-4, HIWORD(b)), MK_CONTROL | MK_LBUTTON | MK_MBUTTON);
	VerifyShell(8 == sink->count && sink->Saw(6, TritonEventPointerLeave, L'B'));
	VerifyShell(window == GetCapture() && ReleaseCapture());
	SendMessageW(window, WM_LBUTTONUP, 0, b);
	sink->Move(window, 0);
	VerifyShell(8 == sink->count && !sink->failed);
	VerifyShell(1 == press->clicks && !press->failed);
	wprintf(L"PASS pointer motion scrolled coordinates, held button, single click and capture loss\n");

	sink->count = 0;
	sink->stop = true;
	sink->Move(window, a);
	VerifyShell(3 == sink->count && sink->Saw(2, TritonEventPointerMove, L'A'));
	sink->stop = false;
	Check(events->RemoveEventListener(TritonEventPointerMove, sink, TritonCapture));
	Check(events->RemoveEventListener(TritonEventPointerMove, sink, 0));
	VerifyShell(S_FALSE == events->RemoveEventListener(TritonEventPointerMove, sink, 0));
	sink->Move(window, a);
	VerifyShell(3 == sink->count);
	once.Attach(__new CMotionSink);
	CheckAlloc(once);
	Check(events->AddEventListener(TritonEventPointerMove, once, TritonOnce | TritonPassive));
	once->Move(window, a);
	once->Move(window, a);
	VerifyShell(1 == once->count && once->Saw(0, TritonEventPointerMove, L'A', 0, TritonPhaseBubble));
	Check(events->AddEventListener(TritonEventPointerMove, sink, 0));
	Check(modal->ShowModal());
	SendMessageW(window, WM_PAINT, 0, 0);
	sink->Move(window, b);
	VerifyShell(3 == sink->count && !sink->failed);
	Check(modal->Close(NULL));
	SendMessageW(window, WM_PAINT, 0, 0);
	wprintf(L"PASS pointer motion stop propagation, passive once, removal and modal exclusion\n");

	sink->count = 0;
	sink->replace = true;
	Check(ActivationPoint(document, dom, window, L"a", press));
	a = press->point;
	sink->Move(window, a);
	VerifyShell(!sink->replace && 2 == sink->count && sink->Saw(1, TritonEventPointerEnter, L'A'));
	SendMessageW(window, WM_PAINT, 0, 0);
	sink->Move(window, a);
	VerifyShell(5 == sink->count && sink->Saw(3, TritonEventPointerEnter, L'A'));
	VerifyShell(sink->Saw(4, TritonEventPointerMove, L'A', 0, TritonPhaseBubble));
	Check(authored->CopyAuthoredMarkup(&after, &saved));
	VerifyShell(!lstrcmpW(before, after) && !lstrcmpW(original, saved));
	VerifyShell(S_FALSE == persist->IsDirty() && !GetModuleHandleW(L"chakra.dll"));
	VerifyShell(S_OK == document->queryCommandEnabled(CStackBSTR(L"Undo"), &state) && !state);
	VerifyShell(S_OK == document->queryCommandEnabled(CStackBSTR(L"Redo"), &state) && !state);
	count = sink->count;
	Check(loader->LoadHtml(SLP(plain), L"about:blank"));
	PumpHostEvents();
	sink->Move(window, 0);
	sink->Move(window, a);
	VerifyShell(count == sink->count && !sink->failed);
	VerifyShell(FAILED(events->AddEventListener(TritonEventPointerMove, sink, 0)));
	wprintf(L"PASS pointer motion same-ID replacement during enter, reload, source and editor history\n");

Cleanup:
	return hr;
}

// D, U and C are bubbling down, up and click. A double-click produces
// B in capture and b in bubble, both with the second release's details.
class CDoubleClickSink : public CBaseUnknown, public ITritonElementEventSink2
{
	WCHAR m_trace[64];
	UINT m_count;
	LPARAM m_release;
	WPARAM m_keys;
	bool m_failed;

public:
	PCWSTR target;
	DWORD cancel;
	bool highlight;
	bool replace;

	CDoubleClickSink () : m_count(0), m_release(0), m_keys(0), m_failed(false), target(L"leaf"), cancel(0), highlight(false), replace(false)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonElementEventSink)
		UNK_INTERFACE(ITritonElementEventSink2)
	END_UNK_MAP

	VOID Second (HWND window, LPARAM at, WPARAM keys = 0)
	{
		m_release = keys ? at + 1 : at;
		m_keys = keys;
		SendMessageW(window, WM_LBUTTONDBLCLK, MK_LBUTTON | keys, at);
		SendMessageW(window, WM_LBUTTONUP, keys, m_release);
	}

	bool Expect (PCWSTR expected)
	{
		m_trace[m_count] = 0;
		m_count = 0;
		if(m_failed || lstrcmpW(m_trace, expected))
		{
			wprintf(L"Expected %s, got %s\n", expected, m_trace);
			return false;
		}
		return true;
	}

	IFACEMETHODIMP OnElementEvent (const TritonElementEvent*, DWORD*)
	{
		m_failed = true;
		return E_UNEXPECTED;
	}

	IFACEMETHODIMP OnElementEvent2 (const TritonElementEvent* info, const TritonElementEventDetails* data, DWORD* actions)
	{
		HRESULT hr = S_OK;
		const bool capture = TritonPhaseCapture == info->phase;
		VerifyShell(m_count + 1 < ARRAYSIZE(m_trace));
		VerifyShell(HostElementId(info->currentTarget, L"list") && HostElementId(info->target, target));
		VerifyShell(capture || TritonPhaseBubble == info->phase);
		if(TritonOriginSynthetic == info->origin)
		{
			VerifyShell(TritonEventClick == info->kind && !(data->available & TritonHasPointer));
			m_trace[m_count++] = L'S';
			goto Cleanup;
		}
		VerifyShell(TritonOriginPointer == info->origin && (info->state & TritonTrusted));
		VerifyShell((info->state & TritonBubbles) && (info->state & TritonCancelable));
		VerifyShell((data->available & TritonHasPointer) && MK_LBUTTON == data->button);
		if(TritonEventDoubleClick == info->kind)
		{
			VerifyShell(MAKELPARAM(data->clientX, data->clientY) == m_release);
			VerifyShell(data->buttons == (m_keys & MK_RBUTTON));
			VerifyShell(data->available & TritonHasModifiers);
			VerifyShell(!!(data->modifiers & TritonModifierShift) == !!(m_keys & MK_SHIFT));
			VerifyShell(!!(info->state & TritonDefaultPrevented) == (!capture && cancel == info->kind));
			m_trace[m_count++] = capture ? L'B' : L'b';
		}
		else
		{
			VerifyShell(!capture);
			m_trace[m_count++] = TritonEventPointerDown == info->kind ? L'D' : TritonEventPointerUp == info->kind ? L'U' : L'C';
		}
		if(cancel == info->kind)
		{
			*actions = TritonPreventDefault;
		}
		if(highlight && TritonEventClick == info->kind)
		{
			highlight = false;
			Check(info->target->put_className(CStackBSTR(L"selected")));
		}
		if(replace && TritonEventClick == info->kind)
		{
			replace = false;
			Check(info->target->put_outerHTML(CStackBSTR(L"<div id='leaf'></div>")));
		}

	Cleanup:
		if(FAILED(hr))
		{
			m_failed = true;
		}
		return hr;
	}
};

static HRESULT TestDoubleClick (IOleObject* control, HWND window)
{
	static const WCHAR html[] = L"<!doctype html><style>body{margin:0}#leaf,#other,#words{width:180px;height:36px;background:teal}.selected{color:navy}"
		L"</style><div id='list'><div id='row' tabindex='0'><div id='leaf'></div></div>"
		L"<div id='other'></div><div id='words'>Select this word</div><button id='cmd' type='button'>Run</button></div>"
		L"<dialog id='modal'>Wait</dialog>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<ITritonElementEvents> events;
	TStackRef<IHTMLElement> leaf;
	TStackRef<ITritonHtmlDialogElement> modal;
	TStackRef<IHTMLSelectionObject> selection;
	TStackRef<IDispatch> selected;
	TStackRef<IHTMLTxtRange> range;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<CActivationSink> point;
	TStackRef<CDoubleClickSink> sink;
	CStackBSTR before;
	CStackBSTR source;
	CStackBSTR after;
	CStackBSTR saved;
	CStackBSTR text;
	VARIANT_BOOL enabled;
	LPARAM a;
	LPARAM b;
	LPARAM words;
	LPARAM button;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(html), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(dispatch.QueryInterface(&dom));
	Check(dispatch.QueryInterface(&authored));
	Check(dispatch.QueryInterface(&persist));
	Check(authored->CopyAuthoredMarkup(&before, &source));
	Check(FindField(dom, L"list", &events));
	Check(FindField(dom, L"leaf", &leaf));
	Check(FindField(dom, L"modal", &modal));
	point.Attach(__new CActivationSink);
	CheckAlloc(point);
	Check(ActivationPoint(document, dom, window, L"leaf", point));
	a = point->point;
	Check(ActivationPoint(document, dom, window, L"other", point));
	b = point->point;
	Check(ActivationPoint(document, dom, window, L"words", point));
	words = point->point;
	Check(ActivationPoint(document, dom, window, L"cmd", point));
	button = point->point;
	sink.Attach(__new CDoubleClickSink);
	CheckAlloc(sink);
	Check(events->AddEventListener(TritonEventClick, sink, TritonIncludeSynthetic));
	ActivationPress(window, a);
	sink->Second(window, a);
	VerifyShell(sink->Expect(L"CC") && HostFocus(document, L"row"));
	Check(events->AddEventListener(TritonEventPointerDown, sink, 0));
	Check(events->AddEventListener(TritonEventPointerUp, sink, 0));
	Check(events->AddEventListener(TritonEventDoubleClick, sink, TritonCapture));
	Check(events->AddEventListener(TritonEventDoubleClick, sink, 0));
	VerifyShell(S_FALSE == events->AddEventListener(TritonEventDoubleClick, sink, TritonOnce));
	sink->highlight = true;
	ActivationPress(window, a);
	VerifyShell(!sink->highlight && sink->Expect(L"DUC") && HostFocus(document, L"row"));
	SendMessageW(window, WM_PAINT, 0, 0);
	sink->cancel = TritonEventDoubleClick;
	sink->Second(window, a + 1, MK_SHIFT | MK_RBUTTON);
	VerifyShell(sink->Expect(L"DUCBb") && HostFocus(document, L"row"));
	sink->cancel = 0;
	sink->Second(window, a);
	VerifyShell(sink->Expect(L"DUC"));
	ActivationPress(window, a);
	ActivationPress(window, a);
	VerifyShell(sink->Expect(L"DUCDUC"));
	sink->target = L"other";
	sink->Second(window, b);
	VerifyShell(sink->Expect(L"DUC"));
	ActivationPress(window, b);
	sink->Second(window, b);
	VerifyShell(sink->Expect(L"DUCDUCBb"));
	wprintf(L"PASS double click sequence, immediate clicks, nested focus, capture, cancellation and release details\n");

	sink->target = L"leaf";
	Check(leaf->click());
	Check(leaf->click());
	sink->Second(window, a);
	VerifyShell(sink->Expect(L"SSDUC"));
	ActivationPress(window, a);
	sink->cancel = TritonEventPointerDown;
	sink->Second(window, a);
	VerifyShell(sink->Expect(L"DUCD"));
	sink->cancel = 0;
	ActivationPress(window, a);
	sink->cancel = TritonEventPointerUp;
	sink->Second(window, a);
	VerifyShell(sink->Expect(L"DUCDU"));
	ActivationPress(window, a);
	sink->cancel = 0;
	sink->Second(window, a);
	VerifyShell(sink->Expect(L"DUDUC"));
	ActivationPress(window, a);
	SendMessageW(window, WM_LBUTTONDBLCLK, MK_LBUTTON, a);
	VerifyShell(window == GetCapture() && ReleaseCapture());
	SendMessageW(window, WM_LBUTTONUP, 0, a);
	VerifyShell(sink->Expect(L"DUCD"));
	ActivationPress(window, a);
	SendMessageW(window, WM_CANCELMODE, 0, 0);
	sink->Second(window, a);
	VerifyShell(sink->Expect(L"DUCDUC"));
	ActivationPress(window, a);
	SendMessageW(window, WM_LBUTTONDBLCLK, MK_LBUTTON, a);
	SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, a + 40);
	SendMessageW(window, WM_LBUTTONUP, 0, a);
	VerifyShell(sink->Expect(L"DUCD"));
	wprintf(L"PASS double click synthetic and interrupted presses, drag, canceled down and up, capture loss\n");

	sink->target = L"words";
	ActivationPress(window, words);
	sink->Second(window, words);
	VerifyShell(sink->Expect(L"DUCDUCBb"));
	Check(document->get_selection(&selection));
	Check(selection->createRange(&selected));
	Check(selected.QueryInterface(&range));
	Check(range->get_text(&text));
	VerifyShell(text && !lstrcmpW(text, L"Select"));
	sink->target = L"cmd";
	ActivationPress(window, button);
	sink->Second(window, button);
	VerifyShell(sink->Expect(L"DUCDUC"));
	wprintf(L"PASS double click preserves word selection and specialized button activation\n");

	sink->target = L"leaf";
	Check(events->RemoveEventListener(TritonEventDoubleClick, sink, TritonCapture));
	VerifyShell(S_FALSE == events->RemoveEventListener(TritonEventDoubleClick, sink, TritonCapture));
	Check(events->RemoveEventListener(TritonEventDoubleClick, sink, 0));
	Check(events->AddEventListener(TritonEventDoubleClick, sink, TritonOnce));
	ActivationPress(window, a);
	sink->Second(window, a);
	ActivationPress(window, a);
	sink->Second(window, a);
	VerifyShell(sink->Expect(L"DUCDUCbDUCDUC"));
	Check(events->AddEventListener(TritonEventDoubleClick, sink, 0));
	ActivationPress(window, a);
	Check(modal->ShowModal());
	Check(modal->Close(NULL));
	SendMessageW(window, WM_PAINT, 0, 0);
	sink->Second(window, a);
	VerifyShell(sink->Expect(L"DUCDUC"));
	sink->replace = true;
	ActivationPress(window, a);
	SendMessageW(window, WM_PAINT, 0, 0);
	sink->Second(window, a);
	VerifyShell(!sink->replace && sink->Expect(L"DUCDUC"));
	ActivationPress(window, a);
	sink->replace = true;
	sink->Second(window, a);
	VerifyShell(!sink->replace && sink->Expect(L"DUCDUC"));
	SendMessageW(window, WM_PAINT, 0, 0);
	ActivationPress(window, a);
	sink->Second(window, a);
	VerifyShell(sink->Expect(L"DUCDUCb"));
	Check(authored->CopyAuthoredMarkup(&after, &saved));
	VerifyShell(!lstrcmpW(before, after) && !lstrcmpW(source, saved));
	VerifyShell(S_FALSE == persist->IsDirty() && !GetModuleHandleW(L"chakra.dll"));
	VerifyShell(S_OK == document->queryCommandEnabled(CStackBSTR(L"Undo"), &enabled) && !enabled);
	VerifyShell(S_OK == document->queryCommandEnabled(CStackBSTR(L"Redo"), &enabled) && !enabled);
	wprintf(L"PASS double click once, removal, modal change, same-ID replacement during either click and editor history\n");

	ActivationPress(window, a);
	VerifyShell(sink->Expect(L"DUC"));
	Check(loader->LoadHtml(SLP(html), L"about:blank"));
	PumpHostEvents();
	VerifyShell(FAILED(events->AddEventListener(TritonEventDoubleClick, sink, 0)));
	dispatch.Release();
	dom.Release();
	events.Release();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&dom));
	Check(FindField(dom, L"list", &events));
	Check(events->AddEventListener(TritonEventClick, sink, 0));
	Check(events->AddEventListener(TritonEventDoubleClick, sink, 0));
	sink->Second(window, a);
	VerifyShell(sink->Expect(L"C"));
	wprintf(L"PASS double click reload retires pending candidate and previous listeners\n");

Cleanup:
	return hr;
}

class CPageSink : public CBaseUnknown, public ITritonDocumentEventSink, public ITritonElementEventSink
{
	WCHAR m_trace[40];
	UINT m_count;
	bool m_failed;

public:
	// The test keeps the binding and identities alive for the duration of dispatch.
	ITritonDocumentEvents* events;
	ITritonDocumentLoader* reload;
	IUnknown* document;
	IUnknown* window;
	PCWSTR keyTarget;
	DWORD action;
	bool remove;
	bool reenter;

	CPageSink () : m_count(0), m_failed(false), events(NULL), reload(NULL), document(NULL), window(NULL),
		keyTarget(NULL), action(0), remove(false), reenter(false)
	{
	}

	IMP_BASE_UNKNOWN

	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonDocumentEventSink)
		UNK_INTERFACE(ITritonElementEventSink)
	END_UNK_MAP

	bool Expect (PCWSTR expected)
	{
		m_trace[m_count] = 0;
		m_count = 0;
		if(m_failed || lstrcmpW(m_trace, expected))
		{
			wprintf(L"Expected %s, got %s\n", expected, m_trace);
			return false;
		}
		return true;
	}

	IFACEMETHODIMP OnElementEvent (const TritonElementEvent* info, DWORD*)
	{
		HRESULT hr = S_OK;
		VerifyShell(m_count + 1 < ARRAYSIZE(m_trace) && HostElementId(info->target, L"a"));
		if(TritonPhaseTarget == info->phase)
		{
			VerifyShell(HostElementId(info->currentTarget, L"a"));
			m_trace[m_count++] = L'T';
		}
		else
		{
			VerifyShell(HostElementId(info->currentTarget, L"list"));
			m_trace[m_count++] = TritonPhaseCapture == info->phase ? L'A' : L'a';
		}

	Cleanup:
		m_failed |= FAILED(hr);
		return hr;
	}

	IFACEMETHODIMP OnDocumentEvent (const TritonDocumentEvent* info, const TritonElementEventDetails* data, DWORD* actions)
	{
		HRESULT hr = S_OK;
		const bool capture = TritonPhaseCapture == info->phase;
		const bool outer = TritonScopeWindow == info->scope;
		VerifyShell(sizeof(*info) == info->cbSize && sizeof(*data) == data->cbSize && info->target);
		VerifyShell(outer || TritonScopeDocument == info->scope);
		VerifyShell(info->currentTarget == (outer ? window : document));
		VerifyShell(capture || TritonPhaseBubble == info->phase);
		switch(info->kind)
		{
		case TritonEventPointerEnter:
			if(!HostElementId(info->target, L"b"))
			{
				goto Cleanup;
			}
			VerifyShell(HostElementId(data->relatedTarget, L"a") && !(info->state & TritonBubbles));
			break;
		case TritonEventPointerMove:
			VerifyShell(HostElementId(info->target, L"a") && (data->available & TritonHasPointer));
			VerifyShell(TritonOriginPointer == info->origin && (info->state & TritonTrusted));
			break;
		case TritonEventKeyDown:
		case TritonEventKeyUp:
			VerifyShell(keyTarget && HostElementId(info->target, keyTarget) && (data->available & TritonHasKey) &&
				VK_F8 == data->virtualKey);
			VerifyShell(TritonOriginKeyboard == info->origin && (info->state & TritonTrusted));
			break;
		case TritonEventCommand:
			VerifyShell(HostElementId(info->target, L"notice") && HostElementId(data->source, L"launch"));
			VerifyShell(data->command && !lstrcmpW(data->command, L"show-modal"));
			*actions = TritonPreventDefault;
			break;
		case TritonEventSubmit:
			VerifyShell(HostElementId(info->target, L"form") && HostElementId(info->submitter, L"accept"));
			*actions = TritonPreventDefault;
			break;
		case TritonEventClick:
			VerifyShell(HostElementId(info->target, L"a") && (info->state & TritonCancelable));
			VerifyShell((TritonOriginSynthetic == info->origin) == !(info->state & TritonTrusted));
			break;
		default:
			hr = E_UNEXPECTED;
			goto Cleanup;
		}
		VerifyShell(m_count + 1 < ARRAYSIZE(m_trace));
		m_trace[m_count++] = outer ? (capture ? L'W' : L'w') : (capture ? L'D' : L'd');
		if(outer && capture && TritonEventClick == info->kind)
		{
			*actions = action;
			if(remove)
			{
				VerifyShell(S_OK == events->RemoveEventListener(TritonScopeDocument, info->kind, this, TritonCapture));
			}
			if(reenter)
			{
				reenter = false;
				Check(info->target->click());
			}
			if(reload)
			{
				static const WCHAR html[] = L"<!doctype html><button type='button' id='launch' commandfor='notice' command='show-modal'>Open</button>"
					L"<dialog id='notice'>Busy</dialog><form method='dialog' id='form'><button id='accept'>Submit</button></form>";
				Check(reload->LoadHtml(SLP(html), L"about:blank"));
			}
		}

	Cleanup:
		m_failed |= FAILED(hr);
		return hr;
	}
};

static DWORD WINAPI WrongThreadDocumentEvents (PVOID data)
{
	CPageSink* sink = static_cast<CPageSink*>(data);
	return RPC_E_WRONG_THREAD == sink->events->AddEventListener(TritonScopeWindow, TritonEventClick, sink, 0) &&
		RPC_E_WRONG_THREAD == sink->events->RemoveEventListener(TritonScopeWindow, TritonEventClick, sink, 0);
}

static bool PageShortcut (HWND window, CPageSink* sink, PCWSTR target)
{
	sink->keyTarget = target;
	PCWSTR expected = target ? L"WDdw" : L"";
	SendMessageW(window, WM_KEYDOWN, VK_F8, 0x00420001);
	bool down = sink->Expect(expected);
	SendMessageW(window, WM_KEYUP, VK_F8, 0xc0420001);
	return sink->Expect(expected) && down;
}

static HRESULT TestDocumentEvents (IOleObject* control, HWND window)
{
	static const WCHAR html[] = L"<!doctype html><style>body{margin:0}#a,#b{width:100px;height:34px;background:teal}</style>"
		L"<body id='page'><div id='list'><div id='a' tabindex='0'></div><div id='b'></div></div>";
	const DWORD doc = TritonScopeDocument;
	const DWORD win = TritonScopeWindow;
	const DWORD capture = TritonCapture | TritonIncludeSynthetic;
	const DWORD click = TritonEventClick;
	static const DWORD keys[] = {TritonEventKeyDown, TritonEventKeyUp};
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IHTMLWindow2> view;
	TStackRef<IUnknown> docId;
	TStackRef<IUnknown> winId;
	TStackRef<IUnknown> identity;
	TStackRef<ITritonDocumentEvents> events;
	TStackRef<ITritonDocumentEvents> fresh;
	TStackRef<IHTMLElement> list;
	TStackRef<IHTMLElement> leaf;
	TStackRef<IHTMLElement2> focus;
	TStackRef<ITritonElementEvents> ancestor;
	TStackRef<ITritonElementEvents> target;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<ITritonHtmlDialogElement> notice;
	TStackRef<ITritonHtmlFormElement> form;
	TStackRef<IHTMLElement> accept;
	TStackRef<CActivationSink> point;
	TStackRef<CPageSink> sink;
	CStackBSTR before;
	CStackBSTR source;
	CStackBSTR after;
	CStackBSTR saved;
	VARIANT_BOOL enabled;
	LPARAM a;
	LPARAM b;
	HANDLE worker;
	DWORD result;
	BOOL exited;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(html), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(dispatch.QueryInterface(&dom));
	Check(dispatch.QueryInterface(&events));
	Check(dispatch.QueryInterface(&docId));
	Check(events.QueryInterface(&identity));
	VerifyShell(identity == static_cast<IUnknown*>(docId));
	Check(document->get_parentWindow(&view));
	Check(view.QueryInterface(&winId));
	Check(dispatch.QueryInterface(&authored));
	Check(dispatch.QueryInterface(&persist));
	Check(authored->CopyAuthoredMarkup(&before, &source));
	Check(FindField(dom, L"list", &list));
	Check(FindField(dom, L"a", &leaf));
	Check(list.QueryInterface(&ancestor));
	Check(leaf.QueryInterface(&target));
	point.Attach(__new CActivationSink);
	CheckAlloc(point);
	Check(ActivationPoint(document, dom, window, L"a", point));
	a = point->point;
	Check(ActivationPoint(document, dom, window, L"b", point));
	b = point->point;
	sink.Attach(__new CPageSink);
	CheckAlloc(sink);
	sink->events = events;
	sink->document = docId;
	sink->window = winId;
	VerifyShell(E_INVALIDARG == events->AddEventListener(0, click, sink, 0));
	VerifyShell(E_INVALIDARG == events->AddEventListener(doc, 0, sink, 0));
	VerifyShell(E_INVALIDARG == events->AddEventListener(win, click, sink, 0x80));
	VerifyShell(E_POINTER == events->AddEventListener(doc, click, NULL, 0));
	worker = CreateThread(NULL, 0, WrongThreadDocumentEvents, static_cast<CPageSink*>(sink), 0, NULL);
	VerifyShell(worker);
	WaitForSingleObject(worker, INFINITE);
	exited = GetExitCodeThread(worker, &result);
	CloseHandle(worker);
	VerifyShell(exited && 1 == result);

	// No hover rules, form controls, script or element listeners to enable tracking.
	Check(events->AddEventListener(win, TritonEventPointerMove, sink, 0));
	SendMessageW(window, WM_MOUSEMOVE, 0, a);
	VerifyShell(sink->Expect(L"w"));
	Check(events->RemoveEventListener(win, TritonEventPointerMove, sink, 0));
	SendMessageW(window, WM_MOUSELEAVE, 0, 0);
	Check(events->AddEventListener(doc, TritonEventPointerEnter, sink, TritonCapture));
	Check(events->AddEventListener(doc, TritonEventPointerEnter, sink, 0));
	SendMessageW(window, WM_MOUSEMOVE, 0, a);
	SendMessageW(window, WM_MOUSEMOVE, 0, b);
	VerifyShell(sink->Expect(L"D"));
	Check(events->RemoveEventListener(doc, TritonEventPointerEnter, sink, TritonCapture));
	Check(events->RemoveEventListener(doc, TritonEventPointerEnter, sink, 0));
	wprintf(L"PASS document events window-only move, document-only enter, related target and owning thread\n");

	for(UINT i = 0; i < ARRAYSIZE(keys); ++i)
	{
		Check(events->AddEventListener(win, keys[i], sink, TritonCapture));
		Check(events->AddEventListener(doc, keys[i], sink, TritonCapture));
		Check(events->AddEventListener(doc, keys[i], sink, 0));
		Check(events->AddEventListener(win, keys[i], sink, 0));
	}
	VerifyShell(HostFocus(document, L"page") && PageShortcut(window, sink, L"page"));
	// Messages delivered to an unfocused view, system keys and IME keys
	// must not turn into page shortcuts.
	SetFocus(NULL);
	VerifyShell(GetFocus() != window && PageShortcut(window, sink, NULL));
	SetFocus(window);
	VerifyShell(GetFocus() == window);
	SendMessageW(window, WM_SYSKEYDOWN, VK_F8, 0x20420001);
	SendMessageW(window, WM_SYSKEYUP, VK_F8, 0xe0420001);
	SendMessageW(window, WM_KEYDOWN, VK_PROCESSKEY, 1);
	SendMessageW(window, WM_KEYUP, VK_PROCESSKEY, 0xc0000001);
	VerifyShell(sink->Expect(L""));
	Check(leaf.QueryInterface(&focus));
	Check(focus->focus());
	VerifyShell(HostFocus(document, L"a") && PageShortcut(window, sink, L"a"));
	Check(focus->blur());
	VerifyShell(HostFocus(document, L"page") && PageShortcut(window, sink, L"page"));

	// A skipped synthetic click must leave this once listener installed.
	Check(events->AddEventListener(win, click, sink, TritonOnce));
	VerifyShell(S_FALSE == events->AddEventListener(win, click, sink, TritonIncludeSynthetic));
	Check(leaf->click());
	VerifyShell(sink->Expect(L""));
	ActivationPress(window, a);
	VerifyShell(sink->Expect(L"w"));
	VerifyShell(S_FALSE == events->RemoveEventListener(win, click, sink, 0));
	Check(events->AddEventListener(win, click, sink, capture | TritonOnce));
	Check(events->AddEventListener(doc, click, sink, capture));
	sink->reenter = true;
	ActivationPress(window, a);
	VerifyShell(!sink->reenter && sink->Expect(L"WDD"));
	VerifyShell(S_FALSE == events->RemoveEventListener(win, click, sink, TritonCapture));

	Check(events->AddEventListener(win, click, sink, capture));
	Check(events->AddEventListener(doc, click, sink, TritonIncludeSynthetic));
	Check(events->AddEventListener(win, click, sink, TritonIncludeSynthetic));
	Check(ancestor->AddEventListener(click, sink, capture));
	Check(ancestor->AddEventListener(click, sink, TritonIncludeSynthetic));
	Check(target->AddEventListener(click, sink, TritonIncludeSynthetic));
	ActivationPress(window, a);
	VerifyShell(sink->Expect(L"WDATadw"));
	sink->action = TritonStopPropagation;
	VerifyShell(S_OK == leaf->click() && sink->Expect(L"W"));
	{
		TStackRef<CPageSink> later;
		later.Attach(__new CPageSink);
		CheckAlloc(later);
		later->window = winId;
		Check(events->AddEventListener(win, click, later, capture));
		VerifyShell(S_OK == leaf->click() && sink->Expect(L"W") && later->Expect(L"W"));
		sink->action = TritonStopImmediate;
		VerifyShell(S_OK == leaf->click() && sink->Expect(L"W") && later->Expect(L""));
		Check(events->RemoveEventListener(win, click, later, capture));
	}
	sink->action = TritonPreventDefault;
	VerifyShell(S_FALSE == leaf->click() && sink->Expect(L"WDATadw"));
	Check(events->RemoveEventListener(win, click, sink, TritonCapture));
	Check(events->AddEventListener(win, click, sink, capture | TritonPassive));
	VerifyShell(S_OK == leaf->click() && sink->Expect(L"WDATadw"));
	sink->action = 0;
	sink->remove = true;
	VerifyShell(S_OK == leaf->click() && sink->Expect(L"WATadw"));
	sink->remove = false;
	VerifyShell(S_FALSE == events->RemoveEventListener(doc, click, sink, capture));
	Check(events->AddEventListener(doc, click, sink, capture));
	wprintf(L"PASS document events shared propagation, once, duplicate, removal, stop, cancellation and passive\n");

	Check(focus->focus());
	VerifyShell(HostFocus(document, L"a"));
	Check(list->put_outerHTML(CStackBSTR(L"<div id='list'><div id='a'>Live</div></div>")));
	VerifyShell(HostFocus(document, L"page") && PageShortcut(window, sink, L"page"));
	leaf.Release();
	Check(FindField(dom, L"a", &leaf));
	VerifyShell(S_OK == leaf->click() && sink->Expect(L"WDdw"));
	focus.Release();
	Check(leaf.QueryInterface(&focus));
	Check(focus->put_tabIndex(-1));
	Check(focus->focus());
	VerifyShell(HostFocus(document, L"a") && PageShortcut(window, sink, L"a"));
	for(UINT i = 0; i < ARRAYSIZE(keys); ++i)
	{
		Check(events->RemoveEventListener(win, keys[i], sink, TritonCapture));
		Check(events->RemoveEventListener(doc, keys[i], sink, TritonCapture));
		Check(events->RemoveEventListener(doc, keys[i], sink, 0));
		Check(events->RemoveEventListener(win, keys[i], sink, 0));
	}
	VerifyShell(HostFocus(document, L"a") && PageShortcut(window, sink, NULL));
	wprintf(L"PASS page keys F8 at both scopes on load, focus, blur, removal and replacement, with system and inactive input excluded\n");
	Check(authored->CopyAuthoredMarkup(&after, &saved));
	VerifyShell(!lstrcmpW(before, after) && !lstrcmpW(source, saved));
	VerifyShell(S_FALSE == persist->IsDirty() && !GetModuleHandleW(L"chakra.dll"));
	VerifyShell(S_OK == document->queryCommandEnabled(CStackBSTR(L"Undo"), &enabled) && !enabled);
	VerifyShell(S_OK == document->queryCommandEnabled(CStackBSTR(L"Redo"), &enabled) && !enabled);

	sink->reload = loader;
	leaf->click();
	sink->reload = NULL;
	PumpHostEvents();
	VerifyShell(sink->Expect(L"W"));
	VerifyShell(CO_E_OBJNOTCONNECTED == events->AddEventListener(doc, click, sink, 0));
	VerifyShell(S_FALSE == events->RemoveEventListener(win, click, sink, TritonCapture));
	dispatch.Release();
	document.Release();
	dom.Release();
	docId.Release();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(dispatch.QueryInterface(&dom));
	Check(dispatch.QueryInterface(&docId));
	Check(dispatch.QueryInterface(&fresh));
	sink->document = docId;
	sink->events = fresh;
	focus.Release();
	Check(FindField(dom, L"launch", &focus));
	Check(FindField(dom, L"notice", &notice));
	Check(FindField(dom, L"form", &form));
	Check(FindField(dom, L"accept", &accept));
	Check(fresh->AddEventListener(doc, TritonEventCommand, sink, TritonCapture));
	Check(fresh->AddEventListener(doc, TritonEventSubmit, sink, capture));
	Check(focus->focus());
	SendMessageW(window, WM_KEYDOWN, VK_RETURN, 0x001c0001);
	SendMessageW(window, WM_KEYUP, VK_RETURN, 0xc01c0001);
	VerifyShell(sink->Expect(L"D") && S_OK == notice->get_open(&enabled) && !enabled);
	VerifyShell(S_FALSE == form->RequestSubmit(accept) && sink->Expect(L"D"));
	Check(document->put_designMode(CStackBSTR(L"On")));
	VerifyShell(CO_E_OBJNOTCONNECTED == fresh->AddEventListener(doc, click, sink, 0));
	fresh.Release();
	Check(dispatch.QueryInterface(&fresh));
	VerifyShell(E_ACCESSDENIED == fresh->AddEventListener(doc, click, sink, 0));
	Check(document->put_designMode(CStackBSTR(L"Off")));
	wprintf(L"PASS document events live replacement, history, capture reload, stale binding, source, submitter and Design mode\n");

Cleanup:
	return hr;
}

// A body subscription also sees the target phase when the page has no
// focused item. After Tab, the corresponding keyup can bubble from a child.
class CBodyKeySink : public CBaseUnknown, public ITritonElementEventSink2
{
	UINT m_calls;
	DWORD m_kind;
	PCWSTR m_target;
	bool m_failed;

public:
	bool cancel;
	IHTMLElement2* move;
	ITritonHtmlDialogElement* open;
	ITritonDocumentLoader* reload;
	DWORD key;
	DWORD modifiers;
	bool repeat;

	CBodyKeySink () : m_calls(0), m_kind(0), m_target(NULL), m_failed(false), cancel(false),
		move(NULL), open(NULL), reload(NULL), key(0), modifiers(0), repeat(false)
	{
	}

	IMP_BASE_UNKNOWN

	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonElementEventSink)
		UNK_INTERFACE(ITritonElementEventSink2)
	END_UNK_MAP

	bool Send (HWND window, UINT message, WPARAM vk, LPARAM flags, PCWSTR target)
	{
		m_target = target;
		m_kind = WM_KEYDOWN == message ? TritonEventKeyDown : TritonEventKeyUp;
		m_calls = 0;
		SendMessageW(window, message, vk, flags);
		return !m_failed && (target ? 1 == m_calls && key == vk : !m_calls);
	}

	IFACEMETHODIMP OnElementEvent (const TritonElementEvent*, DWORD*)
	{
		m_failed = true;
		return E_UNEXPECTED;
	}

	IFACEMETHODIMP OnElementEvent2 (const TritonElementEvent* info, const TritonElementEventDetails* data, DWORD* actions)
	{
		HRESULT hr = S_OK;
		const DWORD state = TritonTrusted | TritonCancelable | TritonBubbles;
		const DWORD details = TritonHasKey | TritonHasModifiers | TritonHasComposition;
		++m_calls;
		VerifyShell(info->kind == m_kind && m_target && HostElementId(info->target, m_target));
		VerifyShell(HostElementId(info->currentTarget, L"page") && TritonOriginKeyboard == info->origin);
		VerifyShell(info->phase == static_cast<DWORD>(!lstrcmpW(m_target, L"page") ? TritonPhaseTarget : TritonPhaseBubble));
		VerifyShell((info->state & state) == state && (data->available & details) == details && !data->composing);
		key = data->virtualKey;
		modifiers = data->modifiers;
		repeat = !!data->repeat;
		if(TritonEventKeyDown == info->kind)
		{
			if(cancel)
			{
				*actions = TritonPreventDefault;
			}
			if(move)
			{
				Check(move->focus());
			}
			if(open)
			{
				Check(open->ShowModal());
			}
			if(reload)
			{
				static const WCHAR next[] = L"<!doctype html><body id='new'><input id='untouched'>";
				Check(reload->LoadHtml(SLP(next), L"about:blank"));
			}
		}

	Cleanup:
		m_failed |= FAILED(hr);
		return hr;
	}
};

static HRESULT TestBodyKeys (IOleObject* control, HWND window)
{
	static const WCHAR html[] = L"<!doctype html><body id='page' tabindex='-1'>"
		L"<div id='first' tabindex='0'>First</div><input id='last'><dialog id='modal' closedby='closerequest'>Wait</dialog>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IHTMLElement2> body;
	TStackRef<IHTMLElement2> first;
	TStackRef<IHTMLElement2> last;
	TStackRef<IHTMLElement2> modal;
	TStackRef<ITritonHtmlDialogElement> dialog;
	TStackRef<ITritonElementEvents> events;
	TStackRef<CBodyKeySink> sink;
	VARIANT_BOOL open;
	BYTE saved[256];
	BYTE keys[256];
	bool restore = false;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(html), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(dispatch.QueryInterface(&dom));
	Check(FindField(dom, L"page", &body));
	Check(FindField(dom, L"first", &first));
	Check(FindField(dom, L"last", &last));
	Check(FindField(dom, L"modal", &modal));
	Check(modal.QueryInterface(&dialog));
	Check(body.QueryInterface(&events));
	sink.Attach(__new CBodyKeySink);
	CheckAlloc(sink);
	Check(events->AddEventListener(TritonEventKeyDown, sink, 0));
	Check(events->AddEventListener(TritonEventKeyUp, sink, 0));
	VerifyShell(GetKeyboardState(saved));
	restore = true;
	CopyMemory(keys, saved, sizeof(keys));
	keys[VK_CONTROL] = 0;
	keys[VK_MENU] = 0;
	keys[VK_SHIFT] = 0;
	VerifyShell(SetKeyboardState(keys));
	VerifyShell(window == GetFocus() && HostFocus(document, L"page"));
	VerifyShell(sink->Send(window, WM_KEYDOWN, VK_F8, 0x40420001, L"page") && sink->repeat);
	VerifyShell(sink->Send(window, WM_KEYUP, VK_F8, 0xc0420001, L"page") && !sink->repeat);
	VerifyShell(S_FALSE == body->blur());
	Check(body->focus());
	VerifyShell(sink->Send(window, WM_KEYDOWN, VK_F8, 0x00420001, L"page") && !sink->repeat);
	VerifyShell(sink->Send(window, WM_KEYUP, VK_F8, 0xc0420001, L"page"));
	VerifyShell(S_OK == body->blur());

	sink->cancel = true;
	VerifyShell(sink->Send(window, WM_KEYDOWN, VK_TAB, 0x000f0001, L"page") && HostFocus(document, L"page"));
	VerifyShell(sink->Send(window, WM_KEYUP, VK_TAB, 0xc00f0001, L"page"));
	Check(events->RemoveEventListener(TritonEventKeyDown, sink, 0));
	Check(events->AddEventListener(TritonEventKeyDown, sink, TritonPassive));
	VerifyShell(sink->Send(window, WM_KEYDOWN, VK_TAB, 0x000f0001, L"page") && HostFocus(document, L"first"));
	VerifyShell(sink->Send(window, WM_KEYUP, VK_TAB, 0xc00f0001, L"first"));
	Check(first->blur());
	sink->cancel = false;
	keys[VK_SHIFT] = 0x80;
	VerifyShell(SetKeyboardState(keys));
	VerifyShell(sink->Send(window, WM_KEYDOWN, VK_TAB, 0x000f0001, L"page") && HostFocus(document, L"last"));
	VerifyShell((sink->modifiers & TritonModifierShift) && sink->Send(window, WM_KEYUP, VK_TAB, 0xc00f0001, L"last"));
	Check(last->blur());
	keys[VK_SHIFT] = 0;
	VerifyShell(SetKeyboardState(keys));
	wprintf(L"PASS page keys body target, repeat, explicit body focus, canceled Tab, passive Tab and Shift+Tab\n");

	// Focus set by a callback wins over the Tab default. No second
	// keydown is sent to the new owner, and keyup sees that owner.
	sink->move = first;
	VerifyShell(sink->Send(window, WM_KEYDOWN, VK_TAB, 0x000f0001, L"page") && HostFocus(document, L"first"));
	sink->move = NULL;
	VerifyShell(sink->Send(window, WM_KEYUP, VK_TAB, 0xc00f0001, L"first"));
	Check(first->blur());
	sink->open = dialog;
	VerifyShell(sink->Send(window, WM_KEYDOWN, VK_F8, 0x00420001, L"page") && HostFocus(document, L"modal"));
	sink->open = NULL;
	VerifyShell(sink->Send(window, WM_KEYUP, VK_F8, 0xc0420001, L"modal"));
	Check(modal->blur());
	VerifyShell(HostFocus(document, L"page"));
	VerifyShell(sink->Send(window, WM_KEYDOWN, VK_F8, 0x00420001, NULL));
	VerifyShell(sink->Send(window, WM_KEYUP, VK_F8, 0xc0420001, NULL));
	VerifyShell(sink->Send(window, WM_KEYDOWN, VK_ESCAPE, 0x00010001, L"modal"));
	VerifyShell(S_OK == dialog->get_open(&open) && !open);
	VerifyShell(sink->Send(window, WM_KEYUP, VK_ESCAPE, 0xc0010001, L"page"));
	// A modeless dialog leaves the body eligible. Escape still has
	// just one keydown target, the dismissible dialog.
	Check(dialog->Show());
	Check(modal->blur());
	VerifyShell(sink->Send(window, WM_KEYDOWN, VK_F8, 0x00420001, L"page"));
	VerifyShell(sink->Send(window, WM_KEYUP, VK_F8, 0xc0420001, L"page"));
	VerifyShell(sink->Send(window, WM_KEYDOWN, VK_ESCAPE, 0x00010001, L"modal"));
	VerifyShell(S_OK == dialog->get_open(&open) && !open);
	VerifyShell(sink->Send(window, WM_KEYUP, VK_ESCAPE, 0xc0010001, L"page"));
	wprintf(L"PASS page keys callback focus and modal changes, inert body exclusion and single dialog Escape\n");

	sink->reload = loader;
	VerifyShell(sink->Send(window, WM_KEYDOWN, VK_TAB, 0x000f0001, L"page"));
	sink->reload = NULL;
	PumpHostEvents();
	dispatch.Release();
	document.Release();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	VerifyShell(HostFocus(document, L"new"));
	VerifyShell(sink->Send(window, WM_KEYUP, VK_TAB, 0xc00f0001, NULL));
	VerifyShell(FAILED(events->AddEventListener(TritonEventKeyDown, sink, 0)));
	wprintf(L"PASS page keys reload during Tab retires the old target and suppresses stale traversal\n");

Cleanup:
	if(restore)
	{
		SetKeyboardState(saved);
	}
	return hr;
}

static bool AttributeNamesMatch (ITritonAttributeNameSnapshot* snapshot, const PCWSTR* names, LONG count)
{
	LONG length;
	if(S_OK != snapshot->get_length(&length) || length != count)
	{
		return false;
	}
	for(LONG i = 0; i < count; ++i)
	{
		CStackBSTR name;
		if(S_OK != snapshot->item(i, &name) || !name || lstrcmpW(name, names[i]))
		{
			return false;
		}
	}
	return true;
}

struct AttributeThreadCheck
{
	ITritonAttributeSource* source;
	ITritonAttributeNameSnapshot* saved;
};

static DWORD WINAPI WrongThreadAttributes (void* data)
{
	AttributeThreadCheck& test = *static_cast<AttributeThreadCheck*>(data);
	ITritonAttributeNameSnapshot* result = test.saved;
	BSTR name = reinterpret_cast<BSTR>(data);
	LONG count = 1;
	return RPC_E_WRONG_THREAD == test.source->GetAttributeNames(&result) && !result &&
		RPC_E_WRONG_THREAD == test.saved->get_length(&count) && !count &&
		RPC_E_WRONG_THREAD == test.saved->item(0, &name) && !name;
}

static HRESULT CheckAttributeLimit (ITritonDocumentLoader* loader, IWebBrowser2* browser, bool bytes)
{
	// The id contributes one name and two UTF-16 units. A valueless
	// attribute with a long name exercises the byte limit independently.
	static const WCHAR prefix[] = L"<!doctype html><div id='limit'";
	const UINT units = 4 * 1024 * 1024 - StaticLength(L"id");
	const LONG expected = bytes ? 2 : 4096;
	HRESULT hr;
	CStackBSTR html;
	CStackBSTR last;
	TStackRef<IDispatch> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IHTMLElement> element;
	TStackRef<ITritonAttributeSource> source;
	TStackRef<ITritonAttributeNameSnapshot> exact;
	TStackRef<ITritonAttributeNameSnapshot> retry;
	VARIANT_BOOL removed;
	LONG count;
	UINT pos = StaticLength(prefix);
	html.Attach(SysAllocStringLen(NULL, StaticLength(prefix) + (bytes ? 1 + units : 4095 * 2) + 1));
	CheckAlloc(html);
	CopyMemory(html, prefix, StaticLength(prefix) * sizeof(WCHAR));
	if(bytes)
	{
		html[pos++] = L' ';
		for(UINT i = 0; i < units; ++i)
		{
			html[pos++] = L'x';
		}
	}
	else
	{
		for(UINT i = 0; i < 4095; ++i)
		{
			html[pos++] = L' ';
			html[pos++] = static_cast<WCHAR>(0x4e00 + i);
		}
	}
	html[pos++] = L'>';
	Check(loader->LoadHtml(html, pos, L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&document));
	Check(document.QueryInterface(&dom));
	Check(FindField(dom, L"limit", &element));
	Check(element.QueryInterface(&source));
	Check(source->GetAttributeNames(&exact));
	VerifyShell(S_OK == exact->get_length(&count) && expected == count);
	Check(exact->item(count - 1, &last));
	VerifyShell(bytes ? units == last.Length() : !lstrcmpW(last, L"\x5dfe"));
	Check(element->put_title(CStackBSTR(L"extra")));
	VerifyShell(HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA) == source->GetAttributeNames(&retry) && !retry);
	VerifyShell(S_OK == exact->get_length(&count) && expected == count);
	VerifyShell(S_OK == element->removeAttribute(CStackBSTR(L"title"), 0, &removed) && removed);
	Check(source->GetAttributeNames(&retry));
	VerifyShell(S_OK == retry->get_length(&count) && expected == count);

Cleanup:
	return hr;
}

static HRESULT TestAttributeNames (IOleObject* control)
{
	static const WCHAR html[] = L"<!doctype html><div id='row' DATA-id='42' aria-label='' class='row' "
		L"classname='literal' data-@='opaque' data-\x2603></div><dialog id='notice'>Hello</dialog>"
		L"<svg id='vector' width='2' height='2'></svg>";
	static const PCWSTR initial[] = {L"id", L"data-id", L"aria-label", L"class", L"classname", L"data-@", L"data-\x2603"};
	static const PCWSTR edited[] = {L"id", L"aria-label", L"class", L"classname", L"data-@", L"data-\x2603", L"title"};
	static const PCWSTR id[] = {L"id"};
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> document;
	TStackRef<IHTMLDocument2> mode;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<IHTMLElement> row;
	TStackRef<IHTMLElement> vector;
	TStackRef<IHTMLElement> detached;
	TStackRef<IHTMLElement> notice;
	TStackRef<ITritonHtmlDialogElement> dialog;
	TStackRef<ITritonAttributeSource> source;
	TStackRef<ITritonAttributeSource> other;
	TStackRef<ITritonAttributeNameSnapshot> saved;
	TStackRef<ITritonAttributeNameSnapshot> current;
	TStackRef<IUnknown> first;
	TStackRef<IUnknown> second;
	CStackBSTR before;
	CStackBSTR original;
	CStackBSTR after;
	CStackBSTR markup;
	CStackBSTR copy;
	VARIANT value = {0};
	VARIANT_BOOL state;
	AttributeThreadCheck test;
	HANDLE worker = NULL;
	DWORD code;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(html), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&document));
	Check(document.QueryInterface(&mode));
	Check(document.QueryInterface(&dom));
	Check(document.QueryInterface(&authored));
	Check(document.QueryInterface(&persist));
	Check(authored->CopyAuthoredMarkup(&before, &original));
	Check(FindField(dom, L"row", &row));
	Check(FindField(dom, L"vector", &vector));
	VerifyShell(E_NOINTERFACE == vector.QueryInterface(&other));
	Check(row.QueryInterface(&source));
	Check(row.QueryInterface(&first));
	Check(source.QueryInterface(&second));
	VerifyShell(static_cast<IUnknown*>(first) == static_cast<IUnknown*>(second));
	VerifyShell(E_NOINTERFACE == row.QueryInterface(&current));
	VerifyShell(E_POINTER == source->GetAttributeNames(NULL));
	Check(source->GetAttributeNames(&saved));
	VerifyShell(E_POINTER == saved->get_length(NULL) && E_POINTER == saved->item(0, NULL));
	VerifyShell(S_OK == saved->item(-1, &copy) && copy && !copy.Length());
	copy.Clear();
	VerifyShell(S_OK == saved->item(ARRAYSIZE(initial), &copy) && copy && !copy.Length());
	copy.Clear();
	Check(saved->item(1, &copy));
	copy[0] = L'X';
	VerifyShell(AttributeNamesMatch(saved, initial, ARRAYSIZE(initial)));
	test.source = source;
	test.saved = saved;
	worker = CreateThread(NULL, 0, WrongThreadAttributes, &test, 0, NULL);
	VerifyShell(worker && WAIT_OBJECT_0 == WaitForSingleObject(worker, INFINITE));
	VerifyShell(GetExitCodeThread(worker, &code) && 1 == code);

	Check(row->put_className(CStackBSTR(L"changed")));
	VerifyShell(S_OK == row->removeAttribute(CStackBSTR(L"data-id"), 0, &state) && state);
	Check(row->put_title(CStackBSTR(L"new")));
	Check(source->GetAttributeNames(&current));
	VerifyShell(AttributeNamesMatch(current, edited, ARRAYSIZE(edited)));
	current.Release();
	VerifyShell(AttributeNamesMatch(saved, initial, ARRAYSIZE(initial)));
	Check(row->getAttribute(CStackBSTR(L"classname"), 0, &value));
	VerifyShell(VT_BSTR == value.vt && !lstrcmpW(value.bstrVal, L"changed"));
	VariantClear(&value);
	Check(row->getAttribute(CStackBSTR(L"classname"), 1, &value));
	VerifyShell(VT_BSTR == value.vt && !lstrcmpW(value.bstrVal, L"literal"));
	VariantClear(&value);
	VerifyShell(E_INVALIDARG == row->getAttribute(CStackBSTR(L"data-@"), 1, &value));
	VerifyShell(E_ACCESSDENIED == row->removeAttribute(CStackBSTR(L"onclick"), 0, &state));

	Check(mode->createElement(CStackBSTR(L"span"), &detached));
	Check(detached.QueryInterface(&other));
	Check(other->GetAttributeNames(&current));
	VerifyShell(AttributeNamesMatch(current, NULL, 0));
	current.Release();
	Check(detached->put_id(CStackBSTR(L"later")));
	Check(other->GetAttributeNames(&current));
	VerifyShell(AttributeNamesMatch(current, id, ARRAYSIZE(id)));
	current.Release();
	other.Release();

	// A shown dialog has an effective open value without a stored key.
	Check(FindField(dom, L"notice", &notice));
	Check(notice.QueryInterface(&dialog));
	Check(notice.QueryInterface(&other));
	Check(dialog->Show());
	Check(notice->getAttribute(CStackBSTR(L"open"), 0, &value));
	VerifyShell(VT_BSTR == value.vt && !SysStringLen(value.bstrVal));
	VariantClear(&value);
	Check(other->GetAttributeNames(&current));
	VerifyShell(AttributeNamesMatch(current, id, ARRAYSIZE(id)));
	current.Release();
	Check(dialog->Close(NULL));
	Check(notice->getAttribute(CStackBSTR(L"open"), 0, &value));
	VerifyShell(VT_NULL == value.vt);
	Check(other->GetAttributeNames(&current));
	VerifyShell(AttributeNamesMatch(current, id, ARRAYSIZE(id)));
	current.Release();
	Check(authored->CopyAuthoredMarkup(&after, &markup));
	VerifyShell(!lstrcmpW(before, after) && !lstrcmpW(original, markup));
	VerifyShell(S_FALSE == persist->IsDirty() && !GetModuleHandleW(L"chakra.dll"));
	VerifyShell(S_OK == mode->queryCommandEnabled(CStackBSTR(L"Undo"), &state) && !state);
	VerifyShell(S_OK == mode->queryCommandEnabled(CStackBSTR(L"Redo"), &state) && !state);
	wprintf(L"PASS attribute names order, ownership, literal keys, detached elements, effective open and history\n");

	Check(CheckAttributeLimit(loader, browser, false));
	Check(CheckAttributeLimit(loader, browser, true));
	VerifyShell(FAILED(source->GetAttributeNames(&current)) && !current);
	other.Release();
	Check(detached.QueryInterface(&other));
	VerifyShell(FAILED(other->GetAttributeNames(&current)) && !current);
	VerifyShell(AttributeNamesMatch(saved, initial, ARRAYSIZE(initial)));
	wprintf(L"PASS attribute names exact count and UTF-16 budgets, atomic failure, retry, thread and reload\n");

Cleanup:
	VariantClear(&value);
	if(worker)
	{
		CloseHandle(worker);
	}
	return hr;
}

static bool ClassItem (ITritonClassList2* list, LONG index, PCWSTR expected)
{
	CStackBSTR token;
	return S_OK == list->item(index, &token) && token && !lstrcmpW(token, expected);
}

static bool ClassStringIs (IHTMLElement* element, PCWSTR expected)
{
	CStackBSTR actual;
	return S_OK == element->get_className(&actual) && actual && !lstrcmpW(actual, expected);
}

static HRESULT TestClassBatches (IHTMLDocument3* dom, IHTMLElement* tile, ITritonClassList3* list)
{
	HRESULT hr;
	TStackRef<IUnknown> elementId;
	TStackRef<IUnknown> listId;
	TStackRef<ITritonClassList> legacy;
	CStackBSTR original;
	CStackBSTR raw(L"row  compact compact");
	CStackBSTR row(L"row");
	CStackBSTR compact(L"compact");
	CStackBSTR ready(L"ready");
	CStackBSTR confirmed(L"confirmed");
	CStackBSTR upper(L"Ready");
	CStackBSTR literal(L"item.a:[b]");
	CStackBSTR unicode(L"x\x00a0\x2603");
	CStackBSTR blank(L"");
	CStackBSTR spaced(L"two words");
	CStackBSTR embedded(SLP(L"bad\0token"));
	CStackBSTR surrogate(SLP(L"\xd800"));
	BSTR existing[] = {compact, row, compact};
	BSTR additions[] = {ready, confirmed, ready, compact};
	BSTR others[] = {upper, literal, unicode, upper};
	BSTR removals[] = {confirmed, literal, ready, ready, compact};
	BSTR invalid[] = {NULL, blank, spaced, embedded, surrogate};
	LONG count;
	Check(tile->QueryInterface(&elementId));
	Check(list->QueryInterface(&listId));
	VerifyShell(static_cast<IUnknown*>(elementId) == static_cast<IUnknown*>(listId));
	Check(list->QueryInterface(&legacy));
	Check(tile->get_className(&original));
	Check(tile->put_className(raw));
	Check(list->AddMany(0, NULL));
	Check(list->RemoveMany(0, NULL));
	VerifyShell(E_POINTER == list->AddMany(1, NULL));
	VerifyShell(E_POINTER == list->RemoveMany(1, NULL));
	Check(list->AddMany(ARRAYSIZE(existing), existing));
	Check(list->RemoveMany(ARRAYSIZE(others), others));
	VerifyShell(ClassStringIs(tile, raw));
	for(UINT i = 0; i < ARRAYSIZE(invalid); ++i)
	{
		BSTR badAdd[] = {ready, ready, invalid[i]};
		BSTR badRemove[] = {compact, row, invalid[i]};
		VerifyShell(E_INVALIDARG == list->AddMany(ARRAYSIZE(badAdd), badAdd));
		VerifyShell(E_INVALIDARG == list->RemoveMany(ARRAYSIZE(badRemove), badRemove));
		VerifyShell(ClassStringIs(tile, raw));
	}
	Check(CheckBoxBounds(dom, L"tile", 0, 40));
	Check(list->AddMany(ARRAYSIZE(additions), additions));
	VerifyShell(ClassStringIs(tile, L"row compact ready confirmed"));
	Check(CheckBoxBounds(dom, L"tile", 0, 120));
	Check(list->AddMany(ARRAYSIZE(others), others));
	VerifyShell(S_OK == list->get_length(&count) && 7 == count);
	VerifyShell(ClassItem(list, 4, upper) && ClassItem(list, 5, literal) && ClassItem(list, 6, unicode));
	Check(list->RemoveMany(ARRAYSIZE(removals), removals));
	VerifyShell(ClassStringIs(tile, L"row Ready x\x00a0\x2603"));
	Check(CheckBoxBounds(dom, L"tile", 0, 40));
	Check(legacy->Add(ready));
	VerifyShell(ClassItem(list, 3, ready));
	Check(tile->put_className(raw));
	Check(list->RemoveMany(ARRAYSIZE(existing), existing));
	VerifyShell(ClassStringIs(tile, L""));
	Check(tile->put_className(original));
	wprintf(L"PASS class batch identity, validation, no-ops, ordered additions, removals and live layout\n");

Cleanup:
	return hr;
}

static HRESULT TestClassBatchLimits (IHTMLElement* tile, ITritonClassList2* live, BSTR first, BSTR full)
{
	HRESULT hr;
	const HRESULT quota = HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA);
	const HRESULT tooLarge = HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
	TStackRef<ITritonClassList3> list;
	CStackBSTR extra(L"extra");
	CStackBSTR pending(L"pending");
	CStackBSTR larger(full);
	CStackBSTR large;
	BSTR pair[] = {first, extra};
	BSTR last[] = {pending, extra};
	BSTR repeated[4097];
	LONG count;
	Check(live->QueryInterface(&list));
	// full holds 4096 distinct names followed by pending. The live
	// Replace just reduced it to 4096 by merging pending with first.
	Check(list->RemoveMany(1, pair));
	VerifyShell(S_OK == live->get_length(&count) && 4095 == count);
	VerifyShell(quota == list->AddMany(ARRAYSIZE(pair), pair));
	VerifyShell(S_OK == live->get_length(&count) && 4095 == count);
	VerifyShell(ClassItem(live, 0, L"\x4e01") && ClassItem(live, 4094, L"\x5dff"));
	Check(list->AddMany(1, pair));
	VerifyShell(ClassItem(live, 4095, first));
	Check(larger.Append(SLP(L" extra")));
	Check(tile->put_className(larger));
	Check(list->AddMany(ARRAYSIZE(last), last));
	VerifyShell(quota == list->RemoveMany(1, last));
	VerifyShell(ClassStringIs(tile, larger));
	Check(list->RemoveMany(ARRAYSIZE(last), last));
	VerifyShell(S_OK == live->get_length(&count) && 4096 == count);
	VerifyShell(ClassItem(live, 0, first) && ClassItem(live, 4095, L"\x5dff"));
	for(UINT i = 0; i < ARRAYSIZE(repeated); ++i)
	{
		repeated[i] = first;
	}
	Check(list->AddMany(4096, repeated));
	VerifyShell(quota == list->RemoveMany(ARRAYSIZE(repeated), repeated));
	VerifyShell(ClassItem(live, 0, first));
	wprintf(L"PASS class batch argument limit, atomic 4095 overflow and 4098 to 4096 recovery\n");

	// Repeated input counts against the request budget. One such token
	// fits the request but is too large when escaped into live markup.
	Check(tile->put_className(first));
	large.Attach(SysAllocStringLen(NULL, 2 * 1024 * 1024));
	CheckAlloc(large);
	for(UINT i = 0; i < large.Length(); ++i)
	{
		large[i] = L'&';
	}
	BSTR oversized[] = {large, large, large, large, extra};
	BSTR escaped[] = {extra, large};
	VerifyShell(tooLarge == list->RemoveMany(ARRAYSIZE(oversized), oversized));
	VerifyShell(tooLarge == list->AddMany(ARRAYSIZE(escaped), escaped));
	VerifyShell(ClassStringIs(tile, first));
	Check(list->AddMany(ARRAYSIZE(last), last));
	VerifyShell(ClassItem(live, 1, pending) && ClassItem(live, 2, extra));
	wprintf(L"PASS class batch aggregate input, escaped output rollback and retry\n");

Cleanup:
	return hr;
}

static HRESULT TestClassList2 (IHTMLDocument3* dom, IHTMLElement* tile, ITritonClassList2* list)
{
	HRESULT hr;
	TStackRef<IUnknown> first;
	TStackRef<IUnknown> second;
	TStackRef<ITritonClassList> legacy;
	TStackRef<IHTMLFormElement> form;
	TStackRef<IHTMLSelectElement> select;
	TStackRef<ITritonClassList2> formTokens;
	TStackRef<ITritonClassList2> selectTokens;
	CStackBSTR original;
	CStackBSTR raw(L"row  pending compact pending");
	CStackBSTR pending(L"pending");
	CStackBSTR ready(L"ready");
	CStackBSTR missing(L"Pending");
	CStackBSTR embedded(SLP(L"bad\0token"));
	CStackBSTR current;
	CStackBSTR saved;
	VARIANT_BOOL replaced;
	LONG count;
	Check(tile->QueryInterface(&first));
	Check(list->QueryInterface(&second));
	VerifyShell(static_cast<IUnknown*>(first) == static_cast<IUnknown*>(second));
	Check(list->QueryInterface(&legacy));

	// The form, select and class list all have a get_length method.
	Check(FindField(dom, L"counts", &form));
	Check(FindField(dom, L"choices", &select));
	Check(form.QueryInterface(&formTokens));
	Check(select.QueryInterface(&selectTokens));
	VerifyShell(S_OK == form->get_length(&count) && 1 == count);
	VerifyShell(S_OK == formTokens->get_length(&count) && 2 == count);
	VerifyShell(S_OK == select->get_length(&count) && 2 == count);
	VerifyShell(S_OK == selectTokens->get_length(&count) && 1 == count);

	Check(tile->get_className(&original));
	Check(tile->put_className(raw));
	VerifyShell(S_OK == list->get_length(&count) && 3 == count);
	VerifyShell(ClassItem(list, 0, L"row") && ClassItem(list, 2, L"compact"));
	VerifyShell(ClassItem(list, -1, L"") && ClassItem(list, 3, L""));
	VerifyShell(S_OK == list->item(1, &saved) && !lstrcmpW(saved, pending));
	Check(CheckBoxBounds(dom, L"tile", 0, 80));
	VerifyShell(E_POINTER == list->get_length(NULL));
	VerifyShell(E_POINTER == list->item(0, NULL));
	VerifyShell(E_POINTER == list->Replace(pending, ready, NULL));
	VerifyShell(S_OK == list->Replace(missing, ready, &replaced) && !replaced);
	VerifyShell(S_OK == list->Replace(pending, pending, &replaced) && replaced);
	VerifyShell(E_INVALIDARG == list->Replace(missing, CStackBSTR(L"two words"), &replaced) && !replaced);
	VerifyShell(E_INVALIDARG == list->Replace(embedded, ready, &replaced) && !replaced);
	VerifyShell(E_INVALIDARG == list->Replace(pending, embedded, &replaced) && !replaced);
	VerifyShell(E_INVALIDARG == list->Replace(NULL, ready, &replaced) && !replaced);
	VerifyShell(E_INVALIDARG == list->Replace(pending, CStackBSTR(L""), &replaced) && !replaced);
	Check(tile->get_className(&current));
	VerifyShell(!lstrcmpW(current, raw));
	current.Clear();
	Check(CheckBoxBounds(dom, L"tile", 0, 80));
	VerifyShell(S_OK == list->Replace(pending, ready, &replaced) && replaced);
	Check(tile->get_className(&current));
	VerifyShell(!lstrcmpW(current, L"row ready compact") && !lstrcmpW(saved, pending));
	current.Clear();
	VerifyShell(ClassItem(list, 1, ready));
	VerifyShell(S_OK == legacy->Contains(ready, &replaced) && replaced);
	Check(CheckBoxBounds(dom, L"tile", 0, 120));

	for(int i = 0; i < 2; ++i)
	{
		Check(tile->put_className(CStackBSTR(i ? L"a next b old c" : L"a old b next c")));
		VerifyShell(S_OK == list->Replace(CStackBSTR(L"old"), CStackBSTR(L"next"), &replaced) && replaced);
		Check(tile->get_className(&current));
		VerifyShell(!lstrcmpW(current, L"a next b c"));
		current.Clear();
	}
	Check(tile->put_className(CStackBSTR(L" A\ta\r\nA\fitem.a:[b] ")));
	VerifyShell(S_OK == list->Replace(CStackBSTR(L"a"), CStackBSTR(L"x\x00a0\x2603"), &replaced) && replaced);
	VerifyShell(S_OK == list->get_length(&count) && 3 == count);
	VerifyShell(ClassItem(list, 0, L"A") && ClassItem(list, 1, L"x\x00a0\x2603") && ClassItem(list, 2, L"item.a:[b]"));
	Check(tile->put_className(original));
	wprintf(L"PASS class list enumeration, COM identity, ordered replacement, validation and live layout\n");

Cleanup:
	return hr;
}

static HRESULT TestClassList (IHTMLDocument3* dom, IHTMLElement* tile, ITritonClassList* classes)
{
	HRESULT hr;
	TStackRef<ITritonElementMatcher> matcher;
	TStackRef<IUnknown> first;
	TStackRef<IUnknown> second;
	CStackBSTR original;
	CStackBSTR current;
	CStackBSTR active(L"active");
	CStackBSTR literal(L"item.a:[b]");
	CStackBSTR unicode(L"wide\x00a0\x2603");
	CStackBSTR embedded(SLP(L"bad\0token"));
	VARIANT_BOOL present;
	const VARIANT_BOOL on = VARIANT_TRUE;
	const VARIANT_BOOL off = VARIANT_FALSE;
	Check(tile->QueryInterface(&first));
	Check(classes->QueryInterface(&second));
	VerifyShell(static_cast<IUnknown*>(first) == static_cast<IUnknown*>(second));
	Check(tile->QueryInterface(&matcher));
	Check(tile->get_className(&original));
	VerifyShell(S_OK == classes->Contains(CStackBSTR(L"Row"), &present) && present);
	VerifyShell(S_OK == classes->Contains(CStackBSTR(L"ro"), &present) && !present);
	VerifyShell(S_OK == classes->Contains(CStackBSTR(L"ROW"), &present) && !present);
	Check(classes->Add(CStackBSTR(L"row")));
	Check(classes->Remove(active));
	VerifyShell(S_OK == classes->Toggle(active, &off, &present) && !present);
	Check(tile->get_className(&current));
	VerifyShell(!lstrcmpW(current, original));
	current.Clear();
	VerifyShell(E_POINTER == classes->Contains(active, NULL));
	VerifyShell(E_POINTER == classes->Toggle(active, NULL, NULL));
	VerifyShell(E_INVALIDARG == classes->Add(NULL));
	VerifyShell(E_INVALIDARG == classes->Remove(CStackBSTR(L"")));
	VerifyShell(E_INVALIDARG == classes->Contains(embedded, &present) && !present);
	VerifyShell(E_INVALIDARG == classes->Add(CStackBSTR(L"two words")));
	VerifyShell(E_INVALIDARG == classes->Remove(CStackBSTR(L"bad\ftoken")));
	present = VARIANT_TRUE;
	VerifyShell(E_INVALIDARG == classes->Toggle(CStackBSTR(L"bad\tname"), NULL, &present) && !present);
	Check(tile->get_className(&current));
	VerifyShell(!lstrcmpW(current, original));
	current.Clear();
	VerifyShell(S_OK == classes->Toggle(active, NULL, &present) && present);
	VerifyShell(S_OK == classes->Toggle(active, &on, &present) && present);
	VerifyShell(S_OK == classes->Toggle(active, &on, &present) && present);
	Check(tile->get_className(&current));
	VerifyShell(!lstrcmpW(current, L"row Row fixed active"));
	current.Clear();
	Check(classes->Add(literal));
	Check(classes->Add(unicode));
	VerifyShell(S_OK == classes->Contains(literal, &present) && present);
	VerifyShell(S_OK == classes->Contains(unicode, &present) && present);
	VerifyShell(S_OK == classes->Contains(CStackBSTR(L"item"), &present) && !present);
	Check(classes->Remove(literal));
	Check(classes->Remove(unicode));
	VerifyShell(S_OK == matcher->Matches(CStackBSTR(L".row.fixed.active"), &present) && present);
	Check(CheckBoxBounds(dom, L"tile", 0, 80));
	VerifyShell(S_OK == classes->Toggle(active, NULL, &present) && !present);
	VerifyShell(S_OK == matcher->Matches(CStackBSTR(L".active"), &present) && !present);
	Check(CheckBoxBounds(dom, L"tile", 0, 40));
	VerifyShell(S_OK == classes->Toggle(active, &on, &present) && present);
	Check(classes->Remove(CStackBSTR(L"Row")));
	Check(tile->get_className(&current));
	VerifyShell(!lstrcmpW(current, L"row fixed active"));
	wprintf(L"PASS class tokens, literal membership, order, idempotence, rejection and rendered selectors\n");

Cleanup:
	return hr;
}

static HRESULT TestInlineDeclarations (IHTMLDocument3* dom, IHTMLStyle* style, ITritonInlineStyle* declarations)
{
	static const PCWSTR properties[] = {L"color", L"color", L"padding-top", L"width"};
	HRESULT hr;
	TStackRef<IUnknown> first;
	TStackRef<IUnknown> second;
	CStackBSTR color(L"color");
	CStackBSTR width(L"width");
	CStackBSTR original;
	CStackBSTR after;
	CStackBSTR priority;
	CStackBSTR name;
	CStackBSTR important(L"important");
	CStackBSTR embedded(SLP(L"important\0"));
	VARIANT saved = {0};
	VARIANT current = {0};
	LONG count;
	Check(style->QueryInterface(&first));
	Check(declarations->QueryInterface(&second));
	VerifyShell(static_cast<IUnknown*>(first) == static_cast<IUnknown*>(second));
	VerifyShell(E_POINTER == declarations->get_length(NULL));
	VerifyShell(E_POINTER == declarations->item(0, NULL));
	VerifyShell(E_POINTER == declarations->getPropertyPriority(color, NULL));
	VerifyShell(S_OK == declarations->get_length(&count) && static_cast<LONG>(ARRAYSIZE(properties)) == count);
	for(LONG i = 0; i < count; ++i)
	{
		Check(declarations->item(i, &name));
		VerifyShell(name && !lstrcmpW(name, properties[i]));
		name.Clear();
	}
	VerifyShell(S_OK == declarations->item(-1, &name) && name && !name.Length());
	name.Clear();
	VerifyShell(S_OK == declarations->item(count, &name) && name && !name.Length());
	name.Clear();
	VerifyShell(E_INVALIDARG == declarations->getPropertyPriority(CStackBSTR(L"unknown"), &name) && !name);
	Check(declarations->getPropertyPriority(CStackBSTR(L"marginLeft"), &name));
	VerifyShell(name && !name.Length());
	name.Clear();
	Check(style->getAttribute(color, 0, &saved));
	VerifyShell(VT_BSTR == saved.vt && !lstrcmpW(saved.bstrVal, L"teal"));
	Check(declarations->getPropertyPriority(color, &priority));
	VerifyShell(!lstrcmpW(priority, important));
	Check(declarations->setProperty(color, CStackBSTR(L"red"), NULL));
	VerifyShell(S_OK == declarations->get_length(&count) && 3 == count);
	Check(declarations->getPropertyPriority(color, &name));
	VerifyShell(name && !name.Length());
	name.Clear();
	Check(declarations->setProperty(CStackBSTR(L"paddingTop"), CStackBSTR(L"6px"), CStackBSTR(L"IMPORTANT")));
	Check(declarations->setProperty(color, saved.bstrVal, priority));
	Check(style->getAttribute(color, 0, &current));
	VerifyShell(VT_BSTR == current.vt && !lstrcmpW(current.bstrVal, saved.bstrVal));
	Check(declarations->getPropertyPriority(color, &name));
	VerifyShell(!lstrcmpW(name, important));
	name.Clear();
	Check(declarations->getPropertyPriority(CStackBSTR(L"padding-top"), &name));
	VerifyShell(!lstrcmpW(name, important));
	name.Clear();
	Check(style->get_cssText(&original));
	VerifyShell(wcsstr(original, L"padding-top: 6px !important"));
	VerifyShell(E_INVALIDARG == declarations->setProperty(CStackBSTR(L"unknown"), CStackBSTR(L"1"), NULL));
	VerifyShell(E_INVALIDARG == declarations->setProperty(width, NULL, CStackBSTR(L"urgent")));
	VerifyShell(E_INVALIDARG == declarations->setProperty(color, CStackBSTR(L"red"), embedded));
	VerifyShell(E_ACCESSDENIED == declarations->setProperty(color, CStackBSTR(L"red !important"), NULL));
	VerifyShell(E_ACCESSDENIED == declarations->setProperty(width, CStackBSTR(L"1px; color:red"), important));
	VerifyShell(E_ACCESSDENIED == declarations->setProperty(CStackBSTR(L"background-image"),
		CStackBSTR(L"url(https://example.invalid/blocked)"), important));
	VerifyShell(S_FALSE == declarations->setProperty(width, CStackBSTR(L"invalid"), important));
	Check(style->get_cssText(&after));
	VerifyShell(!lstrcmpW(after, original));
	Check(CheckBoxBounds(dom, L"tile", 0, 80));
	Check(declarations->setProperty(width, CStackBSTR(L"90px"), important));
	Check(CheckBoxBounds(dom, L"tile", 0, 90));
	Check(declarations->setProperty(width, CStackBSTR(L"90px"), CStackBSTR(L"")));
	Check(CheckBoxBounds(dom, L"tile", 0, 80));
	Check(declarations->setProperty(width, NULL, NULL));
	VerifyShell(S_OK == declarations->get_length(&count) && 2 == count);
	Check(declarations->setProperty(width, CStackBSTR(L"90px"), important));
	wprintf(L"PASS inline declaration enumeration, duplicate values, priority restore, CSS policy and cascade\n");

Cleanup:
	VariantClear(&current);
	VariantClear(&saved);
	return hr;
}

static HRESULT TestStyleLimits (IHTMLDocument2* document, IHTMLDocument3* dom, IHTMLElement* tile, ITritonClassList2* live)
{
	HRESULT hr;
	TStackRef<IHTMLElement> element;
	TStackRef<ITritonClassList> classes;
	TStackRef<IHTMLStyle> style;
	TStackRef<ITritonInlineStyle> declarations;
	TStackRef<ITritonClassList2> list;
	const HRESULT quota = HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA);
	CStackBSTR first(SLP(L"\x4e00"));
	CStackBSTR pending(L"pending");
	CStackBSTR original;
	CStackBSTR tokens;
	CStackBSTR values;
	CStackBSTR current;
	CStackBSTR extra(L"extra");
	const WCHAR rule[] = L"color:red;";
	VARIANT_BOOL present;
	LONG count;
	Check(document->createElement(CStackBSTR(L"div"), &element));
	Check(element.QueryInterface(&classes));
	Check(classes.QueryInterface(&list));
	VerifyShell(S_OK == list->get_length(&count) && !count && ClassItem(list, 0, L""));
	Check(element->get_style(&style));
	Check(style.QueryInterface(&declarations));
	VerifyShell(S_OK == declarations->get_length(&count) && !count);
	VerifyShell(S_OK == classes->Contains(extra, &present) && !present);
	Check(classes->Add(extra));
	Check(classes->Remove(extra));
	Check(element->get_className(&current));
	VerifyShell(current && !current.Length());
	current.Clear();
	// A detached element can be prepared before it is inserted. Neither
	// a full token list nor a full declaration list may be partially edited.
	tokens.Attach(SysAllocStringLen(NULL, 4096 * 2 - 1));
	CheckAlloc(tokens);
	for(UINT i = 0; i < 4096; ++i)
	{
		if(i)
		{
			tokens[2 * i - 1] = L' ';
		}
		tokens[2 * i] = static_cast<WCHAR>(0x4e00 + i);
	}
	Check(element->put_className(tokens));
	VerifyShell(HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA) == classes->Toggle(extra, NULL, &present) && !present);
	Check(element->get_className(&current));
	VerifyShell(tokens.Length() == current.Length() && !memcmp(tokens, current, SysStringByteLen(tokens)));
	current.Clear();
	VerifyShell(S_OK == list->get_length(&count) && 4096 == count);
	VerifyShell(S_OK == list->Replace(first, extra, &present) && present);
	VerifyShell(ClassItem(list, 0, extra) && ClassItem(list, 4095, L"\x5dff"));
	Check(element->put_className(tokens));

	// An oversized attribute must not expose a partial list or lose its style.
	Check(tile->get_className(&original));
	Check(tokens.Append(SLP(L" pending")));
	Check(tile->put_className(tokens));
	Check(CheckBoxBounds(dom, L"tile", 0, 80));
	VerifyShell(quota == live->get_length(&count) && !count);
	VerifyShell(quota == live->item(0, &current) && !current);
	present = VARIANT_TRUE;
	VerifyShell(quota == live->Replace(pending, extra, &present) && !present);
	Check(tile->get_className(&current));
	VerifyShell(tokens.Length() == current.Length() && !memcmp(tokens, current, SysStringByteLen(tokens)));
	Check(CheckBoxBounds(dom, L"tile", 0, 80));
	VerifyShell(S_OK == live->Replace(pending, first, &present) && present);
	VerifyShell(S_OK == live->get_length(&count) && 4096 == count);
	Check(CheckBoxBounds(dom, L"tile", 0, 40));
	Check(TestClassBatchLimits(tile, live, first, tokens));
	Check(tile->put_className(original));
	wprintf(L"PASS class list detached replacement at capacity, quota rejection and live recovery\n");
	Check(classes->Remove(first));
	Check(classes->Add(extra));
	VerifyShell(S_OK == classes->Contains(extra, &present) && present);
	values.Attach(SysAllocStringLen(NULL, 256 * StaticLength(rule)));
	CheckAlloc(values);
	for(UINT i = 0; i < 256; ++i)
	{
		CopyMemory(static_cast<BSTR>(values) + i * StaticLength(rule), rule, StaticLength(rule) * sizeof(WCHAR));
	}
	Check(style->put_cssText(values));
	VerifyShell(S_OK == declarations->get_length(&count) && 256 == count);
	VerifyShell(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) == declarations->setProperty(
		CStackBSTR(L"width"), CStackBSTR(L"1px"), NULL));
	VerifyShell(S_OK == declarations->get_length(&count) && 256 == count);
	Check(declarations->setProperty(CStackBSTR(L"color"), CStackBSTR(L"blue"), CStackBSTR(L"important")));
	VerifyShell(S_OK == declarations->get_length(&count) && 1 == count);
	values.Attach(SysAllocStringLen(NULL, 32769));
	CheckAlloc(values);
	for(UINT i = 0; i < 32769; ++i)
	{
		values[i] = L'x';
	}
	VerifyShell(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) == declarations->setProperty(CStackBSTR(L"color"), values, NULL));
	Check(declarations->setProperty(CStackBSTR(L"color"), CStackBSTR(L""), NULL));
	VerifyShell(S_OK == declarations->get_length(&count) && !count);
	wprintf(L"PASS detached class and declaration limits, atomic rejection and recovery\n");

Cleanup:
	return hr;
}

struct StyleThreadCheck
{
	ITritonClassList* classes;
	ITritonClassList2* list;
	ITritonClassList3* batch;
	ITritonInlineStyle* declarations;
};

static DWORD WINAPI WrongThreadStyle (void* data)
{
	StyleThreadCheck& test = *static_cast<StyleThreadCheck*>(data);
	CStackBSTR token(L"active");
	CStackBSTR name(L"color");
	CStackBSTR result;
	VARIANT_BOOL present = VARIANT_TRUE;
	VARIANT_BOOL replaced = VARIANT_TRUE;
	LONG length = 1;
	LONG count = 1;
	BSTR tokens[] = {token, name};
	return RPC_E_WRONG_THREAD == test.batch->AddMany(ARRAYSIZE(tokens), tokens) &&
		RPC_E_WRONG_THREAD == test.batch->RemoveMany(0, NULL) &&
		RPC_E_WRONG_THREAD == test.classes->Contains(token, &present) && !present &&
		RPC_E_WRONG_THREAD == test.classes->Add(token) &&
		RPC_E_WRONG_THREAD == test.list->get_length(&length) && !length &&
		RPC_E_WRONG_THREAD == test.list->item(0, &result) && !result &&
		RPC_E_WRONG_THREAD == test.list->Replace(token, name, &replaced) && !replaced &&
		RPC_E_WRONG_THREAD == test.declarations->get_length(&count) && !count &&
		RPC_E_WRONG_THREAD == test.declarations->item(0, &result) && !result &&
		RPC_E_WRONG_THREAD == test.declarations->getPropertyPriority(name, &result) && !result &&
		RPC_E_WRONG_THREAD == test.declarations->setProperty(name, NULL, NULL);
}

static HRESULT TestNativeStyle (IOleObject* control)
{
	static const WCHAR html[] = L"<!doctype html><style>body{margin:0}#tile{height:10px}"
		L"#tile.pending{width:80px !important}#tile.ready{width:120px !important}"
		L"#tile.active{width:80px !important}</style><div id='tile' class=' row\tRow row\nfixed  ' "
		L"style='color:teal !important; color:blue; padding-top:4px !important; width:40px'></div>"
		L"<div id='other'>Before</div><form id='counts' class='x x y'><select id='choices' class='q'>"
		L"<option>A</option><option>B</option></select></form>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> document;
	TStackRef<IHTMLDocument2> mode;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<IHTMLElement> tile;
	TStackRef<IHTMLElement> other;
	TStackRef<ITritonClassList> classes;
	TStackRef<IHTMLStyle> style;
	TStackRef<ITritonInlineStyle> declarations;
	CStackBSTR before;
	CStackBSTR source;
	CStackBSTR after;
	CStackBSTR saved;
	CStackBSTR result;
	CStackBSTR active(L"active");
	CStackBSTR width(L"width");
	LONG count;
	VARIANT_BOOL state;
	TStackRef<ITritonClassList2> list;
	TStackRef<ITritonClassList3> batch;
	BSTR tokens[] = {active, width};
	StyleThreadCheck test;
	HANDLE worker = NULL;
	DWORD code;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(html), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&document));
	Check(document.QueryInterface(&dom));
	Check(document.QueryInterface(&mode));
	Check(document.QueryInterface(&authored));
	Check(document.QueryInterface(&persist));
	Check(authored->CopyAuthoredMarkup(&before, &source));
	Check(FindField(dom, L"tile", &tile));
	Check(FindField(dom, L"other", &other));
	Check(tile->get_style(&style));
	VerifyShell(E_NOINTERFACE == tile.QueryInterface(&declarations));
	VerifyShell(E_NOINTERFACE == style.QueryInterface(&classes));
	Check(tile.QueryInterface(&classes));
	Check(style.QueryInterface(&declarations));
	VerifyShell(E_NOINTERFACE == style.QueryInterface(&list));
	Check(classes.QueryInterface(&list));
	VerifyShell(E_NOINTERFACE == style.QueryInterface(&batch));
	Check(list.QueryInterface(&batch));
	test.batch = batch;
	test.classes = classes;
	test.list = list;
	test.declarations = declarations;
	worker = CreateThread(NULL, 0, WrongThreadStyle, &test, 0, NULL);
	VerifyShell(worker && WAIT_OBJECT_0 == WaitForSingleObject(worker, INFINITE));
	VerifyShell(GetExitCodeThread(worker, &code) && 1 == code);
	Check(TestStyleLimits(mode, dom, tile, list));
	Check(TestClassBatches(dom, tile, batch));
	Check(TestClassList2(dom, tile, list));
	Check(TestClassList(dom, tile, classes));
	Check(TestInlineDeclarations(dom, style, declarations));
	Check(other->put_innerText(CStackBSTR(L"After")));
	Check(CheckBoxBounds(dom, L"tile", 0, 90));
	VerifyShell(S_OK == classes->Contains(active, &state) && state);
	VerifyShell(S_OK == list->get_length(&count) && 3 == count && ClassItem(list, 2, active));
	{
		TStackRef<ITritonElementMatcher> matcher;
		Check(tile.QueryInterface(&matcher));
		VerifyShell(S_OK == matcher->Matches(CStackBSTR(L".row.active"), &state) && state);
	}
	Check(declarations->getPropertyPriority(width, &result));
	VerifyShell(!lstrcmpW(result, L"important"));
	result.Clear();
	Check(declarations->setProperty(width, CStackBSTR(L"40px"), NULL));
	Check(CheckBoxBounds(dom, L"tile", 0, 80));
	Check(classes->Remove(active));
	Check(CheckBoxBounds(dom, L"tile", 0, 40));
	Check(authored->CopyAuthoredMarkup(&after, &saved));
	VerifyShell(!lstrcmpW(before, after) && !lstrcmpW(source, saved));
	VerifyShell(S_FALSE == persist->IsDirty() && !GetModuleHandleW(L"chakra.dll"));
	VerifyShell(S_OK == mode->queryCommandEnabled(CStackBSTR(L"Undo"), &state) && !state);
	VerifyShell(S_OK == mode->queryCommandEnabled(CStackBSTR(L"Redo"), &state) && !state);
	Check(loader->LoadHtml(SLP(L"<!doctype html><div id='tile'></div>"), L"about:blank"));
	PumpHostEvents();
	state = VARIANT_TRUE;
	count = 1;
	VerifyShell(FAILED(batch->AddMany(0, NULL)));
	VerifyShell(FAILED(batch->RemoveMany(ARRAYSIZE(tokens), tokens)));
	VerifyShell(FAILED(classes->Toggle(active, NULL, &state)) && !state);
	VerifyShell(FAILED(classes->Contains(active, &state)) && !state);
	state = VARIANT_TRUE;
	VerifyShell(FAILED(list->Replace(active, width, &state)) && !state);
	VerifyShell(FAILED(list->get_length(&count)) && !count);
	VerifyShell(FAILED(list->item(0, &result)) && !result);
	count = 1;
	VerifyShell(FAILED(declarations->get_length(&count)) && !count);
	VerifyShell(FAILED(declarations->item(0, &result)) && !result);
	VerifyShell(FAILED(declarations->getPropertyPriority(width, &result)) && !result);
	VerifyShell(FAILED(declarations->setProperty(width, NULL, NULL)));
	wprintf(L"PASS native styling preserves live state, authored source, history, thread ownership and lifetime\n");

Cleanup:
	if(worker)
	{
		CloseHandle(worker);
	}
	return hr;
}

class CValiditySink : public CBaseUnknown, public ITritonElementEventSink
{
public:
	UINT invalid;
	UINT submit;
	UINT focus;

	CValiditySink () : invalid(0), submit(0), focus(0)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonElementEventSink)
	END_UNK_MAP

	IFACEMETHODIMP OnElementEvent (const TritonElementEvent* info, DWORD* actions)
	{
		switch(info->kind)
		{
		case TritonEventInvalid:
			++invalid;
			break;
		case TritonEventSubmit:
			++submit;
			*actions = TritonPreventDefault;
			break;
		case TritonEventFocus:
			++focus;
			break;
		}
		return S_OK;
	}
};

static HRESULT CheckFieldValidity (IHTMLDocument3* dom, PCWSTR id, bool required, bool eligible, DWORD expected)
{
	HRESULT hr;
	TStackRef<ITritonControlValidity> field;
	TStackRef<ITritonElementMatcher> matcher;
	VARIANT_BOOL candidate = VARIANT_FALSE;
	VARIANT_BOOL hit;
	DWORD reasons = 0;
	Check(FindField(dom, id, &field));
	Check(field.QueryInterface(&matcher));
	VerifyShell(S_OK == field->GetValidity(&candidate, &reasons));
	VerifyShell(candidate == (eligible ? VARIANT_TRUE : VARIANT_FALSE) && expected == reasons);
	VerifyShell(S_OK == matcher->Matches(CStackBSTR(L":required"), &hit) && !!hit == required);
	VerifyShell(S_OK == matcher->Matches(CStackBSTR(L":valid"), &hit) && !!hit == (eligible && !expected));
	VerifyShell(S_OK == matcher->Matches(CStackBSTR(L":invalid"), &hit) && !!hit == (eligible && expected));

Cleanup:
	if(FAILED(hr))
	{
		wprintf(L"FAIL validity for %s, eligible %d, reasons 0x%lx\n", id, candidate, reasons);
	}
	return hr;
}

static HRESULT CheckFormEntry (ITritonFormDataSnapshot* snapshot, LONG index, PCWSTR key, PCWSTR text,
	DWORD expected = TritonFormDataText)
{
	HRESULT hr = S_OK;
	CStackBSTR name;
	CStackBSTR value;
	DWORD kind = 0;
	VerifyShell(S_OK == snapshot->GetEntry(index, &name, &value, &kind));
	VerifyShell(kind == expected && name && !lstrcmpW(name, key));
	if(text)
	{
		VerifyShell(value && !lstrcmpW(value, text));
	}
	else
	{
		VerifyShell(!value);
	}

Cleanup:
	if(FAILED(hr))
	{
		wprintf(L"FAIL snapshot entry %ld (%s)\n", index, key);
	}
	return hr;
}

class CCustomValiditySink : public CBaseUnknown, public ITritonElementEventSink
{
public:
	UINT calls[TritonEventClose + 1];
	bool cancelFirst;
	bool cancelReset;

	CCustomValiditySink () : cancelFirst(false), cancelReset(false)
	{
		ZeroMemory(calls, sizeof(calls));
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonElementEventSink)
	END_UNK_MAP

	IFACEMETHODIMP OnElementEvent (const TritonElementEvent* info, DWORD* actions)
	{
		++calls[info->kind];
		if(TritonEventSubmit == info->kind || (cancelReset && TritonEventReset == info->kind) ||
			(cancelFirst && TritonEventInvalid == info->kind && HostElementId(info->target, L"user")))
		{
			*actions = TritonPreventDefault;
		}
		return S_OK;
	}
};

static HRESULT CheckCustomEntries (ITritonFormDataSource* source, IHTMLElement* save)
{
	HRESULT hr;
	TStackRef<ITritonFormDataSnapshot> snapshot;
	LONG count;
	Check(source->GetFormDataSnapshot(save, &snapshot));
	VerifyShell(S_OK == snapshot->get_length(&count) && 3 == count);
	Check(CheckFormEntry(snapshot, 0, L"_charset_", L"UTF-8"));
	Check(CheckFormEntry(snapshot, 1, L"user", L"ada"));
	Check(CheckFormEntry(snapshot, 2, L"action", L"save"));

Cleanup:
	return hr;
}

static HRESULT TestCustomForm (IHTMLDocument2* document, IHTMLDocument3* dom, HWND child)
{
	static const DWORD kinds[] = {TritonEventInvalid, TritonEventSubmit, TritonEventFormData, TritonEventFocus,
		TritonEventReset, TritonEventInput, TritonEventChange};
	const DWORD options = TritonCapture | TritonIncludeSynthetic;
	HRESULT hr;
	TStackRef<ITritonCustomValidity> first;
	TStackRef<ITritonCustomValidity> second;
	TStackRef<ITritonCustomValidity> external;
	TStackRef<ITritonCustomValidity> otherForm;
	TStackRef<ITritonControlConstraints> rules;
	TStackRef<IHTMLInputElement> input;
	TStackRef<ITritonHtmlFormElement> form;
	TStackRef<IHTMLFormElement> direct;
	TStackRef<ITritonFormDataSource> source;
	TStackRef<ITritonElementEvents> events;
	TStackRef<CCustomValiditySink> sink;
	TStackRef<IHTMLElement> save;
	TStackRef<IHTMLElement> bypass;
	TStackRef<IHTMLElement> user;
	TStackRef<IHTMLElement2> anchor;
	CStackBSTR before;
	CStackBSTR after;
	CStackBSTR message(L"Name already taken <b>&");
	CStackBSTR result;
	VARIANT_BOOL valid;
	Check(FindField(dom, L"account", &form));
	Check(form.QueryInterface(&direct));
	Check(form.QueryInterface(&source));
	Check(form.QueryInterface(&events));
	Check(FindField(dom, L"user", &first));
	Check(first.QueryInterface(&input));
	Check(first.QueryInterface(&user));
	Check(first.QueryInterface(&rules));
	Check(FindField(dom, L"second", &second));
	Check(FindField(dom, L"external", &external));
	Check(FindField(dom, L"save", &save));
	Check(FindField(dom, L"bypass", &bypass));
	Check(FindField(dom, L"anchor", &anchor));
	Check(anchor->focus());
	sink.Attach(__new CCustomValiditySink);
	CheckAlloc(sink);
	for(UINT i = 0; i < ARRAYSIZE(kinds); ++i)
	{
		Check(events->AddEventListener(kinds[i], sink, options));
	}
	Check(CheckCustomEntries(source, save));
	SendMessageW(child, WM_PAINT, 0, 0);
	Check(CheckBoxBounds(dom, L"mark", 0, 20));
	Check(user->get_outerHTML(&before));
	Check(first->SetCustomValidity(message));
	static_cast<BSTR>(message)[0] = L'!';
	VerifyShell(S_OK == first->GetCustomValidity(&result) && !lstrcmpW(result, L"Name already taken <b>&"));
	static_cast<BSTR>(result)[0] = L'?';
	result.Clear();
	VerifyShell(S_OK == first->GetCustomValidity(&result) && !lstrcmpW(result, L"Name already taken <b>&"));
	result.Clear();
	Check(user->get_outerHTML(&after));
	VerifyShell(!lstrcmpW(before, after));
	Check(CheckFieldValidity(dom, L"user", true, true, TritonValidityCustomError));
	SendMessageW(child, WM_PAINT, 0, 0);
	Check(CheckBoxBounds(dom, L"mark", 0, 70));
	Check(CheckCustomEntries(source, save));
	VerifyShell(HostFocus(document, L"anchor"));
	for(UINT i = 0; i < ARRAYSIZE(kinds); ++i)
	{
		VerifyShell(!sink->calls[kinds[i]]);
	}
	VerifyShell(S_OK == form->CheckValidity(&valid) && !valid && 1 == sink->calls[TritonEventInvalid]);
	VerifyShell(HostFocus(document, L"anchor"));
	VerifyShell(S_FALSE == form->RequestSubmit(save) && 2 == sink->calls[TritonEventInvalid]);
	VerifyShell(!sink->calls[TritonEventSubmit] && !sink->calls[TritonEventFormData] && HostFocus(document, L"user"));
	Check(rules->put_minLength(4));
	Check(CheckFieldValidity(dom, L"user", true, true, TritonValidityTooShort | TritonValidityCustomError));
	Check(first->SetCustomValidity(NULL));
	Check(CheckFieldValidity(dom, L"user", true, true, TritonValidityTooShort));
	Check(rules->put_minLength(-1));
	Check(CheckFieldValidity(dom, L"user", true, true, 0));
	Check(CheckCustomEntries(source, save));
	Check(first->SetCustomValidity(CStackBSTR(L"Rejected")));
	SendMessageW(child, WM_PAINT, 0, 0);
	Check(CheckBoxBounds(dom, L"mark", 0, 70));
	Check(first->SetCustomValidity(CStackBSTR(L"")));
	SendMessageW(child, WM_PAINT, 0, 0);
	Check(CheckBoxBounds(dom, L"mark", 0, 20));
	VerifyShell(S_OK == form->CheckValidity(&valid) && valid);
	VerifyShell(S_FALSE == form->RequestSubmit(save) && 1 == sink->calls[TritonEventSubmit]);
	wprintf(L"PASS custom validity silent reads and writes, owned text, CSS, combined reasons, markup and snapshots\n");

	Check(first->SetCustomValidity(CStackBSTR(L"Taken")));
	Check(second->SetCustomValidity(CStackBSTR(L"Mismatch")));
	Check(anchor->focus());
	sink->cancelFirst = true;
	VerifyShell(S_OK == form->ReportValidity(&valid) && !valid && HostFocus(document, L"second"));
	VerifyShell(4 == sink->calls[TritonEventInvalid]);
	sink->cancelFirst = false;
	VerifyShell(S_OK == form->ReportValidity(&valid) && !valid && HostFocus(document, L"user"));
	VerifyShell(6 == sink->calls[TritonEventInvalid]);
	VerifyShell(S_FALSE == form->RequestSubmit(bypass) && 2 == sink->calls[TritonEventSubmit]);
	VerifyShell(6 == sink->calls[TritonEventInvalid] && !sink->calls[TritonEventFormData]);
	// about:blank has no HTTP destination. Direct submission still collects data.
	VerifyShell(INET_E_UNKNOWN_PROTOCOL == direct->submit());
	VerifyShell(6 == sink->calls[TritonEventInvalid] && 2 == sink->calls[TritonEventSubmit] &&
		1 == sink->calls[TritonEventFormData]);
	wprintf(L"PASS custom validity invalid cancellation, first unhandled focus, formnovalidate and direct submit\n");

	Check(input->put_disabled(VARIANT_TRUE));
	Check(CheckFieldValidity(dom, L"user", true, false, 0));
	Check(input->put_disabled(VARIANT_FALSE));
	Check(input->put_readOnly(VARIANT_TRUE));
	Check(CheckFieldValidity(dom, L"user", true, false, 0));
	VerifyShell(S_OK == first->GetCustomValidity(&result) && !lstrcmpW(result, L"Taken"));
	result.Clear();
	Check(input->put_readOnly(VARIANT_FALSE));
	Check(input->select());
	SendMessageW(child, WM_CHAR, L'x', 1);
	VerifyShell(S_OK == input->get_value(&result) && !lstrcmpW(result, L"x"));
	result.Clear();
	Check(CheckFieldValidity(dom, L"user", true, true, TritonValidityCustomError));
	Check(first->SetCustomValidity(CStackBSTR(L"Still unavailable")));
	Check(input->put_value(CStackBSTR(L"grace")));
	VerifyShell(S_OK == first->GetCustomValidity(&result) && !lstrcmpW(result, L"Still unavailable"));
	result.Clear();
	Check(CheckFieldValidity(dom, L"user", true, true, TritonValidityCustomError));
	Check(external->SetCustomValidity(CStackBSTR(L"External")));
	Check(FindField(dom, L"box", &otherForm));
	Check(otherForm->SetCustomValidity(CStackBSTR(L"Other form")));
	sink->cancelReset = true;
	VerifyShell(S_FALSE == direct->reset());
	Check(CheckFieldValidity(dom, L"user", true, true, TritonValidityCustomError));
	Check(CheckFieldValidity(dom, L"external", false, true, TritonValidityCustomError));
	sink->cancelReset = false;
	VerifyShell(S_OK == direct->reset() && 2 == sink->calls[TritonEventReset]);
	VerifyShell(S_OK == first->GetCustomValidity(&result) && result && !result.Length());
	Check(CheckFieldValidity(dom, L"user", true, true, 0));
	Check(CheckFieldValidity(dom, L"second", false, true, 0));
	Check(CheckFieldValidity(dom, L"external", false, true, 0));
	Check(CheckFieldValidity(dom, L"box", false, true, TritonValidityCustomError));
	Check(otherForm->SetCustomValidity(NULL));
	SendMessageW(child, WM_PAINT, 0, 0);
	Check(CheckBoxBounds(dom, L"mark", 0, 20));
	Check(CheckCustomEntries(source, save));
	VerifyShell(S_OK == form->CheckValidity(&valid) && valid);
	wprintf(L"PASS custom validity disabled and read-only exclusion, edited values, canceled Reset and successful Reset\n");

Cleanup:
	return hr;
}

static DWORD WINAPI WrongThreadCustomValidity (void* data)
{
	ITritonCustomValidity* field = static_cast<ITritonCustomValidity*>(data);
	CStackBSTR result;
	return RPC_E_WRONG_THREAD == field->GetCustomValidity(&result) && !result &&
		RPC_E_WRONG_THREAD == field->SetCustomValidity(NULL);
}

static HRESULT TestCustomTargets (IHTMLDocument3* dom)
{
	static const PCWSTR excluded[] = {L"account", L"hidden", L"save", L"option", L"mark"};
	static const PCWSTR supported[] = {L"box", L"radio", L"choice", L"file", L"day", L"notes"};
	HRESULT hr;
	TStackRef<ITritonCustomValidity> field;
	TStackRef<ITritonHtmlFormElement> skip;
	TStackRef<ITritonElementEvents> events;
	TStackRef<CValiditySink> sink;
	CStackBSTR invalid(SLP(L"bad\0message"));
	CStackBSTR large;
	CStackBSTR limit;
	CStackBSTR read;
	HANDLE thread = NULL;
	DWORD code;
	for(UINT i = 0; i < ARRAYSIZE(excluded); ++i)
	{
		VerifyShell(E_NOINTERFACE == FindField(dom, excluded[i], &field) && !field);
	}
	for(UINT i = 0; i < ARRAYSIZE(supported); ++i)
	{
		Check(FindField(dom, supported[i], &field));
		Check(field->SetCustomValidity(CStackBSTR(L"Invalid")));
		Check(CheckFieldValidity(dom, supported[i], false, true, TritonValidityCustomError));
		Check(field->SetCustomValidity(NULL));
		Check(CheckFieldValidity(dom, supported[i], false, true, 0));
		field.Release();
	}
	Check(FindField(dom, L"skip", &skip));
	Check(skip.QueryInterface(&events));
	sink.Attach(__new CValiditySink);
	CheckAlloc(sink);
	Check(events->AddEventListener(TritonEventSubmit, sink, TritonIncludeSynthetic));
	Check(FindField(dom, L"box", &field));
	VerifyShell(E_POINTER == field->GetCustomValidity(NULL));
	large.Attach(SysAllocStringLen(NULL, 32768));
	CheckAlloc(large);
	for(UINT i = 0; i < 32768; ++i)
	{
		static_cast<BSTR>(large)[i] = L'x';
	}
	limit.Attach(SysAllocStringLen(large, 32767));
	CheckAlloc(limit);
	Check(field->SetCustomValidity(limit));
	VerifyShell(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) == field->SetCustomValidity(large));
	VerifyShell(E_INVALIDARG == field->SetCustomValidity(invalid));
	thread = CreateThread(NULL, 0, WrongThreadCustomValidity, static_cast<ITritonCustomValidity*>(field), 0, NULL);
	VerifyShell(thread && WAIT_OBJECT_0 == WaitForSingleObject(thread, INFINITE));
	VerifyShell(GetExitCodeThread(thread, &code) && 1 == code);
	VerifyShell(S_OK == field->GetCustomValidity(&read) && 32767 == read.Length());
	Check(CheckFieldValidity(dom, L"box", false, true, TritonValidityCustomError));
	VerifyShell(S_FALSE == skip->RequestSubmit(NULL) && 1 == sink->submit);
	wprintf(L"PASS custom validity control types, bounds, atomic rejection, thread ownership and novalidate\n");

Cleanup:
	if(thread)
	{
		CloseHandle(thread);
	}
	return hr;
}

static HRESULT TestCustomValidity (IOleObject* control, HWND window)
{
	static const WCHAR html[] = L"<!doctype html><style>body{margin:0}#mark{width:20px;height:8px}"
		L"#user:invalid + #mark{width:70px}</style><form id='account'>"
		L"<input id='user' required name='user' value='ada'><div id='mark'></div>"
		L"<input id='second'><button type='button' id='anchor'>Focus</button>"
		L"<button id='save' name='action' value='save'>Save</button><button id='bypass' formnovalidate>Skip</button>"
		L"</form><input id='external' form='account'><input id='hidden' type='hidden'>"
		L"<form id='skip' novalidate><input type='checkbox' id='box'></form>"
		L"<input type='radio' id='radio'><select id='choice'><option id='option'>A</option></select>"
		L"<input type='file' id='file'><input type='date' id='day'><textarea id='notes'></textarea>"
		L"<div><input id='moved'></div><div id='destination'></div><div id='status'>Before</div>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<ITritonCustomValidity> field;
	TStackRef<ITritonCustomValidity> fresh;
	TStackRef<IHTMLElement> output;
	TStackRef<IHTMLElement> destination;
	TStackRef<IHTMLDOMNode> parent;
	TStackRef<IHTMLDOMNode> child;
	TStackRef<IHTMLDOMNode> moved;
	CStackBSTR before;
	CStackBSTR original;
	CStackBSTR after;
	CStackBSTR saved;
	CStackBSTR message;
	VARIANT_BOOL state;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(html), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(dispatch.QueryInterface(&dom));
	Check(dispatch.QueryInterface(&authored));
	Check(dispatch.QueryInterface(&persist));
	Check(authored->CopyAuthoredMarkup(&before, &original));
	Check(TestCustomForm(document, dom, window));
	Check(TestCustomTargets(dom));
	Check(FindField(dom, L"moved", &field));
	Check(FindField(dom, L"status", &output));
	Check(FindField(dom, L"destination", &destination));
	Check(field->SetCustomValidity(CStackBSTR(L"Keep this")));
	Check(output->put_innerText(CStackBSTR(L"After")));
	Check(destination.QueryInterface(&parent));
	Check(field.QueryInterface(&child));
	Check(parent->appendChild(child, &moved));
	Check(CheckFieldValidity(dom, L"moved", false, true, TritonValidityCustomError));
	moved.Release();
	Check(parent->removeChild(child, &moved));
	VerifyShell(FAILED(field->SetCustomValidity(NULL)));
	VerifyShell(FAILED(field->GetCustomValidity(&message)) && !message);
	moved.Release();
	Check(parent->appendChild(child, &moved));
	VerifyShell(S_OK == field->GetCustomValidity(&message) && !lstrcmpW(message, L"Keep this"));
	message.Clear();
	Check(destination->put_innerHTML(CStackBSTR(L"<input id='moved'>")));
	VerifyShell(FAILED(field->SetCustomValidity(CStackBSTR(L"Late reply"))));
	Check(FindField(dom, L"moved", &fresh));
	VerifyShell(S_OK == fresh->GetCustomValidity(&message) && message && !message.Length());
	message.Clear();
	Check(CheckFieldValidity(dom, L"moved", false, true, 0));
	Check(fresh->SetCustomValidity(CStackBSTR(L"Temporary")));
	Check(authored->CopyAuthoredMarkup(&after, &saved));
	VerifyShell(!lstrcmpW(before, after) && !lstrcmpW(original, saved));
	VerifyShell(S_FALSE == persist->IsDirty() && !GetModuleHandleW(L"chakra.dll"));
	VerifyShell(S_OK == document->queryCommandEnabled(CStackBSTR(L"Undo"), &state) && !state);
	VerifyShell(S_OK == document->queryCommandEnabled(CStackBSTR(L"Redo"), &state) && !state);
	Check(loader->LoadHtml(SLP(html), L"about:blank"));
	PumpHostEvents();
	VerifyShell(FAILED(fresh->GetCustomValidity(&message)) && !message);
	VerifyShell(FAILED(fresh->SetCustomValidity(CStackBSTR(L"Late reply"))));
	dispatch.Release();
	dom.Release();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&dom));
	Check(CheckFieldValidity(dom, L"moved", false, true, 0));
	wprintf(L"PASS custom validity live rebuild, moves, detached access, same-ID replacement, reload, source and history\n");

Cleanup:
	return hr;
}

static HRESULT CheckSelectRows (IHTMLSelectElement* select, LONG expected, PCWSTR attribute)
{
	HRESULT hr;
	TStackRef<IHTMLElement> element;
	VARIANT size = {0};
	LONG value;
	Check(select->QueryInterface(&element));
	VerifyShell(S_OK == select->get_size(&value) && value == expected);
	Check(element->getAttribute(CStackBSTR(L"size"), 0, &size));
	if(attribute)
	{
		VerifyShell(VT_BSTR == size.vt && !lstrcmpW(attribute, size.bstrVal));
	}
	else
	{
		VerifyShell(VT_NULL == size.vt);
	}

Cleanup:
	VariantClear(&size);
	return hr;
}

static HRESULT CheckSelectEntry (ITritonFormDataSource* source, PCWSTR expected)
{
	HRESULT hr;
	LONG count;
	TStackRef<ITritonFormDataSnapshot> snapshot;
	Check(source->GetFormDataSnapshot(NULL, &snapshot));
	VerifyShell(S_OK == snapshot->get_length(&count) && count == (expected ? 2 : 1));
	if(expected)
	{
		Check(CheckFormEntry(snapshot, 1, L"color", expected));
	}

Cleanup:
	return hr;
}

static HRESULT TestLimitDispatch (IHTMLElement* element, LPOLESTR property, LONG clear);

static HRESULT TestSelectPresentation (IHTMLDocument2* document, IHTMLDocument3* dom, HWND window, IHTMLSelectElement* select)
{
	static const DWORD kinds[] = {TritonEventInput, TritonEventChange, TritonEventInvalid};
	HRESULT hr;
	TStackRef<IHTMLElement> element;
	TStackRef<IHTMLElement2> focus;
	TStackRef<IHTMLOptionElement> first;
	TStackRef<IDispatch> options;
	TStackRef<IHTMLElementCollection> collection;
	TStackRef<ITritonCustomValidity> custom;
	TStackRef<ITritonHtmlFormElement> commands;
	TStackRef<ITritonFormDataSource> source;
	TStackRef<ITritonElementEvents> events;
	TStackRef<ITritonElementEvents> formEvents;
	TStackRef<CCustomValiditySink> sink;
	CStackBSTR message;
	VARIANT_BOOL state;
	LONG dropdownHeight;
	LONG listHeight;
	LONG value;
	Check(select->QueryInterface(&element));
	Check(element.QueryInterface(&focus));
	Check(element.QueryInterface(&custom));
	Check(FindField(dom, L"empty", &first));
	Check(select->get_options(&options));
	Check(options.QueryInterface(&collection));
	Check(FindField(dom, L"form", &commands));
	Check(commands.QueryInterface(&source));
	Check(element.QueryInterface(&events));
	Check(commands.QueryInterface(&formEvents));
	sink.Attach(__new CCustomValiditySink);
	CheckAlloc(sink);
	for(UINT i = 0; i < ARRAYSIZE(kinds); ++i)
	{
		Check(events->AddEventListener(kinds[i], sink, TritonCapture | TritonIncludeSynthetic));
	}
	Check(formEvents->AddEventListener(TritonEventSubmit, sink, TritonIncludeSynthetic));
	Check(focus->focus());
	SendMessageW(window, WM_PAINT, 0, 0);
	VerifyShell(HostFocus(document, L"list"));
	VerifyShell(S_OK == element->get_offsetHeight(&dropdownHeight) && dropdownHeight > 0);
	Check(CheckSelectRows(select, 1, NULL));
	Check(CheckSelectEntry(source, L""));
	Check(custom->SetCustomValidity(CStackBSTR(L"Reserved")));
	Check(CheckFieldValidity(dom, L"list", true, true, TritonValidityValueMissing | TritonValidityCustomError));
	NavigationKey(window, VK_F4);
	VerifyShell(SendMessageW(window, WM_GETDLGCODE, 0, 0) & DLGC_WANTALLKEYS);
	VerifyShell(E_INVALIDARG == select->put_size(101));
	VerifyShell(SendMessageW(window, WM_GETDLGCODE, 0, 0) & DLGC_WANTALLKEYS);
	Check(select->put_size(3));
	VerifyShell(!(SendMessageW(window, WM_GETDLGCODE, 0, 0) & DLGC_WANTALLKEYS));
	SendMessageW(window, WM_PAINT, 0, 0);
	VerifyShell(S_OK == element->get_offsetHeight(&listHeight) && listHeight > dropdownHeight);
	Check(CheckSelectRows(select, 3, L"3"));
	Check(CheckFieldValidity(dom, L"list", true, true, TritonValidityCustomError));
	Check(CheckSelectEntry(source, L""));
	Check(select->put_size(1));
	Check(CheckFieldValidity(dom, L"list", true, true, TritonValidityValueMissing | TritonValidityCustomError));
	VerifyShell(S_OK == custom->GetCustomValidity(&message) && !lstrcmpW(message, L"Reserved"));
	VerifyShell(S_OK == first->get_selected(&state) && state);
	VerifyShell(S_OK == collection->get_length(&value) && 6 == value);
	VerifyShell(S_OK == select->get_selectedIndex(&value) && !value && HostFocus(document, L"list"));
	VerifyShell(!sink->calls[TritonEventInput] && !sink->calls[TritonEventChange] && !sink->calls[TritonEventInvalid]);
	wprintf(L"PASS select size live layout, picker dismissal, focus, retained options, custom errors and snapshot\n");

	Check(custom->SetCustomValidity(NULL));
	Check(CheckFieldValidity(dom, L"list", true, true, TritonValidityValueMissing));
	SendMessageW(window, WM_PAINT, 0, 0);
	Check(CheckBoxBounds(dom, L"mark", 0, 70));
	VerifyShell(S_OK == commands->CheckValidity(&state) && !state);
	VerifyShell(S_FALSE == commands->RequestSubmit(NULL) && 2 == sink->calls[TritonEventInvalid]);
	VerifyShell(!sink->calls[TritonEventSubmit]);
	Check(select->put_size(3));
	Check(CheckFieldValidity(dom, L"list", true, true, 0));
	SendMessageW(window, WM_PAINT, 0, 0);
	Check(CheckBoxBounds(dom, L"mark", 0, 20));
	VerifyShell(S_OK == commands->CheckValidity(&state) && state);
	VerifyShell(S_FALSE == commands->RequestSubmit(NULL) && 1 == sink->calls[TritonEventSubmit]);
	VerifyShell(2 == sink->calls[TritonEventInvalid]);
	NavigationKey(window, VK_NEXT);
	VerifyShell(S_OK == select->get_selectedIndex(&value) && 3 == value);
	Check(CheckSelectEntry(source, L"C"));
	Check(select->put_size(2));
	VerifyShell(S_OK == select->get_selectedIndex(&value) && 3 == value);
	NavigationKey(window, VK_PRIOR);
	VerifyShell(S_OK == select->get_selectedIndex(&value) && 1 == value);
	VerifyShell(2 == sink->calls[TritonEventInput] && 2 == sink->calls[TritonEventChange]);
	Check(select->put_size(1));
	SendMessageW(window, WM_PAINT, 0, 0);
	VerifyShell(S_OK == element->get_offsetHeight(&value) && value == dropdownHeight);
	Check(CheckSelectEntry(source, L"A"));
	VerifyShell(S_OK == first->get_selected(&state) && !state);
	VerifyShell(S_OK == first->get_defaultSelected(&state) && state);
	wprintf(L"PASS select size placeholder CSS, validated submission, keyboard paging and event delivery\n");

Cleanup:
	return hr;
}

static DWORD WINAPI WrongThreadSelectSize (void* data)
{
	IHTMLSelectElement* select = static_cast<IHTMLSelectElement*>(data);
	LONG rows = -1;
	return RPC_E_WRONG_THREAD == select->get_size(&rows) && !rows &&
		RPC_E_WRONG_THREAD == select->put_size(5);
}

static HRESULT TestSelectDefaults (IHTMLDocument3* dom, IHTMLSelectElement* select)
{
	HRESULT hr;
	TStackRef<IHTMLFormElement> form;
	TStackRef<IHTMLElement> element;
	TStackRef<IHTMLInputElement> input;
	TStackRef<IHTMLOptionElement> first;
	TStackRef<IHTMLOptionElement> second;
	TStackRef<ITritonFormDataSource> source;
	TStackRef<ITritonFormDataSnapshot> snapshot;
	OLECHAR property[] = L"size";
	CStackBSTR key(L"size");
	CStackBSTR text(L"7");
	VARIANT attr = {VT_BSTR};
	VARIANT_BOOL state;
	LONG value;
	HANDLE thread = NULL;
	DWORD code;
	Check(FindField(dom, L"form", &form));
	Check(FindField(dom, L"width", &input));
	Check(FindField(dom, L"empty", &first));
	Check(FindField(dom, L"a", &second));
	Check(form.QueryInterface(&source));
	Check(select->QueryInterface(&element));
	VerifyShell(E_POINTER == select->get_size(NULL));
	VerifyShell(E_NOTIMPL == input->get_size(&value) && E_NOTIMPL == input->put_size(5));
	attr.bstrVal = text;
	VerifyShell(E_ACCESSDENIED == element->setAttribute(key, attr, 0));
	VerifyShell(E_ACCESSDENIED == element->removeAttribute(key, 0, &state));
	Check(CheckSelectRows(select, 1, L"1"));
	Check(select->put_selectedIndex(-1));
	Check(select->put_size(3));
	Check(select->put_size(0));
	Check(CheckSelectRows(select, 1, NULL));
	VerifyShell(S_OK == select->get_selectedIndex(&value) && -1 == value);
	Check(CheckSelectEntry(source, NULL));
	Check(form->reset());
	VerifyShell(S_OK == select->get_selectedIndex(&value) && !value);
	// Explicit one must not be optimized away when the current default is one.
	Check(select->put_size(1));
	Check(select->put_multiple(VARIANT_TRUE));
	Check(CheckSelectRows(select, 1, L"1"));
	Check(second->put_selected(VARIANT_TRUE));
	Check(select->put_size(0));
	Check(CheckSelectRows(select, 4, NULL));
	Check(select->put_size(2));
	Check(source->GetFormDataSnapshot(NULL, &snapshot));
	VerifyShell(S_OK == snapshot->get_length(&value) && 3 == value);
	Check(CheckFormEntry(snapshot, 1, L"color", L""));
	Check(CheckFormEntry(snapshot, 2, L"color", L"A"));
	Check(second->put_defaultSelected(VARIANT_TRUE));
	Check(select->put_size(3));
	Check(select->put_selectedIndex(-1));
	Check(form->reset());
	Check(CheckSelectRows(select, 3, L"3"));
	VerifyShell(S_OK == first->get_selected(&state) && state);
	VerifyShell(S_OK == second->get_selected(&state) && state);
	Check(select->put_multiple(VARIANT_FALSE));
	Check(CheckSelectRows(select, 3, L"3"));
	VerifyShell(S_OK == select->get_selectedIndex(&value) && 1 == value);
	Check(select->put_size(0));
	Check(CheckSelectRows(select, 1, NULL));
	wprintf(L"PASS select size explicit and automatic rows, multiple values, cleared selection and Reset defaults\n");

	Check(select->put_size(100));
	VerifyShell(E_INVALIDARG == select->put_size(-1));
	VerifyShell(E_INVALIDARG == select->put_size(101));
	thread = CreateThread(NULL, 0, WrongThreadSelectSize, select, 0, NULL);
	VerifyShell(thread && WAIT_OBJECT_0 == WaitForSingleObject(thread, INFINITE));
	VerifyShell(GetExitCodeThread(thread, &code) && 1 == code);
	Check(CheckSelectRows(select, 100, L"100"));
	Check(TestLimitDispatch(element, property, 0));
	Check(CheckSelectRows(select, 1, NULL));
	Check(CheckSelectEntry(source, L"A"));
	wprintf(L"PASS select size Automation, limits, rejected writes, thread ownership, generic attribute and input isolation\n");

Cleanup:
	if(thread)
	{
		CloseHandle(thread);
	}
	return hr;
}

// Exercise the same property operations on the staged clone and after transfer.
static HRESULT CheckStyleProperties (IHTMLStyle* style, ITritonInlineStyle* declarations)
{
	HRESULT hr;
	CStackBSTR width(L"width");
	CStackBSTR size(L"92px");
	CStackBSTR important(L"important");
	CStackBSTR name;
	CStackBSTR priority;
	VARIANT value = {VT_BSTR};
	VARIANT read = {0};
	VARIANT_BOOL removed;
	LONG count;
	value.bstrVal = size;
	Check(style->put_cssText(CStackBSTR(L"width:55px !important; height:12px; width:60px")));
	VerifyShell(S_OK == declarations->get_length(&count) && 3 == count);
	Check(declarations->item(2, &name));
	VerifyShell(!lstrcmpW(name, width));
	Check(style->get_width(&read));
	VerifyShell(VT_BSTR == read.vt && !lstrcmpW(read.bstrVal, L"55px"));
	VariantClear(&read);
	Check(declarations->getPropertyPriority(width, &priority));
	VerifyShell(!lstrcmpW(priority, important));
	priority.Clear();
	Check(style->put_width(value));
	VerifyShell(S_OK == declarations->get_length(&count) && 2 == count);
	Check(declarations->getPropertyPriority(width, &priority));
	VerifyShell(priority && !priority.Length());
	Check(style->getAttribute(width, 0, &read));
	VerifyShell(VT_BSTR == read.vt && !lstrcmpW(read.bstrVal, size));
	VariantClear(&read);
	Check(style->removeAttribute(width, 0, &removed));
	VerifyShell(removed);
	Check(style->removeAttribute(width, 0, &removed));
	VerifyShell(!removed);
	Check(style->setAttribute(width, value, 0));
	Check(declarations->setProperty(width, NULL, NULL));
	VerifyShell(S_OK == declarations->get_length(&count) && 1 == count);
	Check(declarations->setProperty(width, size, important));

Cleanup:
	VariantClear(&read);
	return hr;
}

static HRESULT CheckFragmentStyleLimits (IHTMLStyle* style, ITritonInlineStyle* declarations)
{
	static const WCHAR rule[] = L"color:red;";
	static const WCHAR css[] = L"width:73px;";
	const HRESULT tooLarge = HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
	HRESULT hr;
	CStackBSTR width(L"width");
	CStackBSTR cssValue(L"2px");
	CStackBSTR before;
	CStackBSTR after;
	CStackBSTR rules;
	CStackBSTR bytes;
	LONG count;
	rules.Attach(SysAllocStringLen(NULL, 256 * StaticLength(rule)));
	CheckAlloc(rules);
	for(UINT i = 0; i < 256; ++i)
	{
		CopyMemory(static_cast<BSTR>(rules) + i * StaticLength(rule), rule, StaticLength(rule) * sizeof(WCHAR));
	}
	Check(style->put_cssText(rules));
	VerifyShell(S_OK == declarations->get_length(&count) && 256 == count);
	VerifyShell(tooLarge == declarations->setProperty(width, CStackBSTR(L"1px"), NULL));
	VerifyShell(S_OK == declarations->get_length(&count) && 256 == count);

	// Exactly 32,768 ASCII bytes, including trailing whitespace.
	bytes.Attach(SysAllocStringLen(NULL, 32768));
	CheckAlloc(bytes);
	CopyMemory(static_cast<BSTR>(bytes), css, StaticLength(css) * sizeof(WCHAR));
	for(UINT i = StaticLength(css); i < 32768; ++i)
	{
		bytes[i] = L' ';
	}
	Check(style->put_cssText(bytes));
	Check(style->get_cssText(&before));
	VerifyShell(!lstrcmpW(before, L"width: 73px;"));
	// One two-byte UTF-8 character pushes the same BSTR over the byte limit.
	bytes[32767] = 0xe9;
	VerifyShell(E_INVALIDARG == style->put_cssText(bytes));
	VerifyShell(E_INVALIDARG == declarations->setProperty(width, cssValue, CStackBSTR(L"urgent")));
	VerifyShell(E_INVALIDARG == declarations->setProperty(CStackBSTR(L"unknown"), cssValue, NULL));
	VerifyShell(S_FALSE == declarations->setProperty(width, CStackBSTR(L"invalid"), NULL));
	VerifyShell(E_ACCESSDENIED == style->put_cssText(CStackBSTR(L"background:url(https://example.invalid/x)")));
	VerifyShell(E_ACCESSDENIED == declarations->setProperty(width, CStackBSTR(L"2px; color:red"), NULL));
	Check(style->get_cssText(&after));
	VerifyShell(!lstrcmpW(before, after));
	Check(declarations->setProperty(width, CStackBSTR(L"160px"), NULL));
	wprintf(L"PASS fragment style exact declaration and UTF-8 limits, blocked CSS, atomic rejection and retry\n");

Cleanup:
	return hr;
}

static DWORD WINAPI WrongThreadFragmentStyle (void* data)
{
	IHTMLStyle* style = static_cast<IHTMLStyle*>(data);
	CStackBSTR text;
	return RPC_E_WRONG_THREAD == style->get_cssText(&text) && !text &&
		RPC_E_WRONG_THREAD == style->put_cssText(NULL);
}

static HRESULT TestFragmentStyles (IOleObject* control)
{
	static const WCHAR page[] = L"<!doctype html><style>body{margin:0}.bar{width:40px !important;height:8px}</style>"
		L"<div id='template'><div id='original' class='bar'></div><input id='entry' value='guest'>"
		L"<select id='choices'><option>A</option></select></div><div id='dest'></div>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> document;
	TStackRef<IHTMLDocument2> mode;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<IHTMLDocument2> fragment;
	TStackRef<IHTMLDocument3> ids;
	TStackRef<IDocumentSelector> query;
	TStackRef<IHTMLDOMNode> root;
	TStackRef<IHTMLDOMNode> source;
	TStackRef<IHTMLDOMNode> panel;
	TStackRef<IHTMLDOMNode> destination;
	TStackRef<IHTMLDOMNode> result;
	TStackRef<IHTMLElement> top;
	TStackRef<IHTMLElement> bar;
	TStackRef<IHTMLElement> found;
	TStackRef<IHTMLElement2> tab;
	TStackRef<IHTMLInputElement> field;
	TStackRef<IHTMLStyle> outer;
	TStackRef<IHTMLStyle> style;
	TStackRef<IHTMLStyle> fresh;
	TStackRef<ITritonInlineStyle> limits;
	TStackRef<ITritonInlineStyle> declarations;
	TStackRef<ITritonElementEvents> events;
	TStackRef<CCustomValiditySink> sink;
	CStackBSTR before;
	CStackBSTR original;
	CStackBSTR after;
	CStackBSTR sourceText;
	CStackBSTR text;
	CStackBSTR id(L"progress");
	CStackBSTR attr(L"style");
	CStackBSTR css(L"width:4px");
	VARIANT raw = {VT_BSTR};
	VARIANT_BOOL state;
	HANDLE worker = NULL;
	DWORD exitCode;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&document));
	Check(document.QueryInterface(&mode));
	Check(document.QueryInterface(&dom));
	Check(document.QueryInterface(&authored));
	Check(document.QueryInterface(&persist));
	Check(authored->CopyAuthoredMarkup(&before, &original));
	Check(FindField(dom, L"dest", &destination));
	Check(destination.QueryInterface(&events));
	sink.Attach(__new CCustomValiditySink);
	CheckAlloc(sink);
	Check(events->AddEventListener(TritonEventClick, sink, TritonIncludeSynthetic));
	Check(dom->createDocumentFragment(&fragment));
	Check(fragment.QueryInterface(&root));
	Check(fragment.QueryInterface(&ids));
	Check(fragment.QueryInterface(&query));
	Check(FindField(dom, L"template", &source));
	Check(source->cloneNode(VARIANT_TRUE, &panel));
	Check(panel.QueryInterface(&top));
	Check(top->put_id(CStackBSTR(L"copy")));
	Check(top->get_style(&outer));
	Check(outer.QueryInterface(&limits));
	Check(root->appendChild(panel, &result));
	result.Release();
	Check(FindField(ids, L"entry", &field));
	Check(field->put_value(CStackBSTR(L"typing")));
	Check(CheckFragmentStyleLimits(outer, limits));
	Check(query->querySelector(CStackBSTR(L"#copy > .bar"), &bar));
	VerifyShell(bar);
	Check(bar->put_id(id));
	Check(bar->get_style(&style));
	Check(style.QueryInterface(&declarations));
	Check(CheckStyleProperties(style, declarations));

	// The style object is the only new way to write CSS inside the fragment.
	raw.bstrVal = css;
	VerifyShell(E_ACCESSDENIED == bar->setAttribute(attr, raw, 0));
	VerifyShell(E_ACCESSDENIED == bar->removeAttribute(attr, 0, &state) && !state);
	Check(bar.QueryInterface(&tab));
	VerifyShell(E_ACCESSDENIED == tab->put_tabIndex(2));
	Check(FindField(ids, L"choices", &found));
	Check(found->get_style(&fresh));
	VerifyShell(E_ACCESSDENIED == fresh->put_cssText(css));
	fresh.Release();
	found.Release();
	worker = CreateThread(NULL, 0, WrongThreadFragmentStyle, static_cast<IHTMLStyle*>(style), 0, NULL);
	VerifyShell(worker && WAIT_OBJECT_0 == WaitForSingleObject(worker, INFINITE));
	VerifyShell(GetExitCodeThread(worker, &exitCode) && 1 == exitCode);
	Check(query->querySelector(CStackBSTR(L"#progress[style]"), &found));
	VerifyShell(found == static_cast<IHTMLElement*>(bar));
	Check(found->get_style(&fresh));
	Check(fresh->get_cssText(&text));
	VerifyShell(wcsstr(text, L"width: 92px !important"));
	text.Clear();
	found.Release();
	VerifyShell(S_OK == dom->getElementById(id, &found) && !found);
	Check(CheckBoxBounds(dom, L"original", 0, 40));
	wprintf(L"PASS fragment style queried clone, priority, protected attributes, select isolation and STA\n");

	Check(destination->appendChild(root, &result));
	result.Release();
	VerifyShell(S_OK == ids->getElementById(id, &found) && !found);
	VerifyShell(S_OK == dom->getElementById(id, &found) && found == static_cast<IHTMLElement*>(bar));
	Check(CheckBoxBounds(dom, L"copy", 0, 160));
	Check(CheckBoxBounds(dom, L"progress", 0, 92));
	Check(outer->put_cssText(CStackBSTR(L"width:170px")));
	Check(CheckBoxBounds(dom, L"copy", 0, 170));
	Check(declarations->setProperty(CStackBSTR(L"width"), CStackBSTR(L"78px"), NULL));
	Check(CheckBoxBounds(dom, L"progress", 0, 40));
	Check(CheckStyleProperties(style, declarations));
	Check(CheckBoxBounds(dom, L"progress", 0, 92));
	VerifyShell(S_OK == field->get_value(&text) && !lstrcmpW(text, L"typing"));
	text.Clear();
	VerifyShell(S_OK == field->get_defaultValue(&text) && !lstrcmpW(text, L"guest"));
	VerifyShell(!sink->calls[TritonEventClick]);
	Check(bar->click());
	VerifyShell(1 == sink->calls[TritonEventClick]);
	Check(events->RemoveEventListener(TritonEventClick, sink, 0));
	wprintf(L"PASS fragment style retained interfaces, live cascade, geometry, form state and delegated click\n");

	// Leave the same panel staged when its owning page is retired.
	Check(root->appendChild(panel, &result));
	result.Release();
	Check(authored->CopyAuthoredMarkup(&after, &sourceText));
	VerifyShell(!lstrcmpW(before, after) && !lstrcmpW(original, sourceText));
	VerifyShell(S_FALSE == persist->IsDirty() && !GetModuleHandleW(L"chakra.dll"));
	VerifyShell(S_OK == mode->queryCommandEnabled(CStackBSTR(L"Undo"), &state) && !state);
	VerifyShell(S_OK == mode->queryCommandEnabled(CStackBSTR(L"Redo"), &state) && !state);
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	VerifyShell(FAILED(outer->put_cssText(css)));
	VerifyShell(FAILED(declarations->setProperty(CStackBSTR(L"width"), NULL, NULL)));
	wprintf(L"PASS fragment style authored source, clean state, history, script denial and retired owner\n");

Cleanup:
	if(worker)
	{
		CloseHandle(worker);
	}
	return hr;
}

static HRESULT DispatchGroup (IHTMLSelectElement* select, IHTMLElement* group, const VARIANT& before, bool remove)
{
	HRESULT hr;
	LPOLESTR name = remove ? L"removeChild" : L"add";
	VARIANT args[2] = {0};
	VARIANT result = {0};
	DISPID id;
	const UINT count = remove ? 1 : 2;
	DISPPARAMS params = {args, NULL, count, 0};
	TStackRef<IHTMLElement> detached;
	Check(select->GetIDsOfNames(IID_NULL, &name, 1, LOCALE_USER_DEFAULT, &id));
	args[count - 1].vt = VT_DISPATCH;
	args[count - 1].pdispVal = group;
	if(!remove)
	{
		args[0] = before;
	}
	Check(select->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD, &params, &result, NULL, NULL));
	if(remove)
	{
		VerifyShell(VT_DISPATCH == result.vt && result.pdispVal);
		Check(result.pdispVal->QueryInterface(&detached));
		VerifyShell(detached == group);
	}

Cleanup:
	VariantClear(&result);
	return hr;
}

static HRESULT MakeOptionGroup (IHTMLDocument2* document, bool disabled, IHTMLElement** result)
{
	HRESULT hr;
	TStackRef<IHTMLElement> group;
	CStackBSTR caption(L"Same heading");
	VARIANT value = {VT_BSTR};
	value.bstrVal = caption;
	Check(document->createElement(CStackBSTR(L"optgroup"), &group));
	Check(group->setAttribute(CStackBSTR(L"label"), value, 0));
	if(disabled)
	{
		value.bstrVal = NULL;
		Check(group->setAttribute(CStackBSTR(L"disabled"), value, 0));
	}
	*result = group.Detach();

Cleanup:
	return hr;
}

struct GroupThreadCheck
{
	IHTMLSelectElement* select;
	IHTMLElement* group;
	IHTMLDOMNode* parent;
	IHTMLDOMNode* child;
};

static DWORD WINAPI WrongThreadGroup (void* data)
{
	GroupThreadCheck& check = *static_cast<GroupThreadCheck*>(data);
	IHTMLDOMNode* result = reinterpret_cast<IHTMLDOMNode*>(data);
	VARIANT empty = {0};
	VARIANT_BOOL removed;
	return RPC_E_WRONG_THREAD == check.group->setAttribute(CStackBSTR(L"label"), empty, 0) &&
		RPC_E_WRONG_THREAD == check.group->removeAttribute(CStackBSTR(L"disabled"), 0, &removed) &&
		RPC_E_WRONG_THREAD == check.select->add(check.group, empty) &&
		RPC_E_WRONG_THREAD == check.parent->removeChild(check.child, &result) && !result;
}

static HRESULT CheckGroupBoundaries (IHTMLDocument2* document, IHTMLDocument3* dom)
{
	HRESULT hr;
	TStackRef<IHTMLSelectElement> target;
	TStackRef<IHTMLSelectElement> source;
	TStackRef<IHTMLDOMNode> parent;
	TStackRef<IHTMLDOMNode> original;
	TStackRef<IHTMLDOMNode> node;
	TStackRef<IHTMLDOMNode> child;
	TStackRef<IHTMLDOMNode> result;
	TStackRef<IHTMLElement> branch;
	TStackRef<IHTMLElement> invalid;
	TStackRef<IHTMLElement> option;
	TStackRef<IHTMLElement> group;
	TStackRef<IHTMLOptionElement> selected;
	VARIANT empty = {0};
	VARIANT ref = {VT_DISPATCH};
	VARIANT value = {VT_BSTR};
	CStackBSTR code(L"blocked()");
	VARIANT_BOOL state;
	LONG count;
	GroupThreadCheck test;
	HANDLE worker = NULL;
	DWORD exitCode;
	Check(FindField(dom, L"full", &target));
	Check(FindField(dom, L"source", &source));
	Check(FindField(dom, L"pair", &group));
	Check(FindField(dom, L"kept", &selected));
	Check(target.QueryInterface(&parent));
	Check(source.QueryInterface(&original));
	Check(group.QueryInterface(&node));
	test.select = target;
	test.group = group;
	test.parent = original;
	test.child = node;
	worker = CreateThread(NULL, 0, WrongThreadGroup, &test, 0, NULL);
	VerifyShell(worker && WAIT_OBJECT_0 == WaitForSingleObject(worker, INFINITE));
	VerifyShell(GetExitCodeThread(worker, &exitCode) && 1 == exitCode);

	Check(MakeOptionGroup(document, false, &branch));
	Check(branch.QueryInterface(&child));
	ref.pdispVal = group;
	VerifyShell(E_INVALIDARG == target->add(branch, ref));
	VerifyShell(E_INVALIDARG == parent->removeChild(node, &result) && !result);
	VerifyShell(E_ACCESSDENIED == parent->appendChild(child, &result) && !result);
	Check(MakeOptionGroup(document, false, &invalid));
	Check(invalid.QueryInterface(&result));
	{
		TStackRef<IHTMLDOMNode> added;
		Check(child->appendChild(result, &added));
	}
	result.Release();
	VerifyShell(FAILED(target->add(branch, empty)));
	Check(branch->put_innerText(CStackBSTR(L"not an option")));
	VerifyShell(FAILED(target->add(branch, empty)));
	Check(branch->put_innerText(NULL));
	Check(document->createElement(CStackBSTR(L"option"), &option));
	Check(option->put_innerHTML(CStackBSTR(L"<b>nested</b>")));
	{
		TStackRef<IHTMLDOMNode> nested;
		Check(option.QueryInterface(&nested));
		Check(child->appendChild(nested, &result));
		result.Release();
	}
	VerifyShell(FAILED(target->add(branch, empty)));
	Check(option->put_innerText(CStackBSTR(L"text")));
	value.bstrVal = code;
	Check(option->setAttribute(CStackBSTR(L"onclick"), value, 0));
	VerifyShell(E_ACCESSDENIED == target->add(branch, empty));
	Check(option->removeAttribute(CStackBSTR(L"onclick"), 0, &state));
	Check(branch->setAttribute(CStackBSTR(L"src"), value, 0));
	VerifyShell(E_ACCESSDENIED == target->add(branch, empty));
	VerifyShell(S_OK == target->get_length(&count) && !count);
	VerifyShell(S_OK == child->get_parentNode(&result) && !result);
	wprintf(L"PASS option group anchors, direct removal, protected branches, wrong thread and generic insertion\n");

	// Reject the whole transfer with only one slot free, then retry at 4096.
	Check(target->put_length(4095));
	Check(target->put_selectedIndex(13));
	VerifyShell(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) == target->add(group, empty));
	VerifyShell(S_OK == target->get_length(&count) && 4095 == count);
	VerifyShell(S_OK == target->get_selectedIndex(&count) && 13 == count);
	VerifyShell(S_OK == source->get_length(&count) && 2 == count);
	VerifyShell(S_OK == source->get_selectedIndex(&count) && 1 == count);
	VerifyShell(S_OK == node->get_parentNode(&result) && result == static_cast<IHTMLDOMNode*>(original));
	result.Release();
	VerifyShell(S_OK == selected->get_index(&count) && 1 == count);
	Check(target->remove(4094));
	Check(target->add(group, empty));
	VerifyShell(S_OK == target->get_length(&count) && 4096 == count);
	VerifyShell(S_OK == selected->get_index(&count) && 4095 == count);
	VerifyShell(S_OK == target->get_selectedIndex(&count) && 4095 == count);
	VerifyShell(S_OK == source->get_length(&count) && !count);
	wprintf(L"PASS option group cross-select rollback, selection, retry and exact option limit\n");

Cleanup:
	if(worker)
	{
		CloseHandle(worker);
	}
	return hr;
}

static HRESULT DispatchGroupAttribute (IHTMLElement* group, BSTR name, BSTR value)
{
	HRESULT hr;
	DISPID id;
	LPOLESTR method = value ? L"setAttribute" : L"removeAttribute";
	VARIANT args[3] = {0};
	VARIANT result = {0};
	const UINT count = value ? 3 : 2;
	DISPPARAMS params = {args, NULL, count, 0};
	Check(group->GetIDsOfNames(IID_NULL, &method, 1, LOCALE_USER_DEFAULT, &id));
	args[0].vt = VT_I4;
	if(value)
	{
		args[1].vt = VT_BSTR;
		args[1].bstrVal = value;
	}
	args[count - 1].vt = VT_BSTR;
	args[count - 1].bstrVal = name;
	Check(group->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD, &params, &result, NULL, NULL));
	if(!value)
	{
		VerifyShell(VT_BOOL == result.vt && result.boolVal);
	}

Cleanup:
	VariantClear(&result);
	return hr;
}

static HRESULT CheckGroupAttributes (IHTMLDocument3* dom, IHTMLSelectElement* list, IHTMLElement* group,
	ITritonFormDataSource* entries)
{
	HRESULT hr;
	TStackRef<IHTMLElement> first;
	TStackRef<IHTMLElement> retained;
	TStackRef<IHTMLElement3> flags;
	TStackRef<IHTMLElement3> second;
	TStackRef<ITritonElementMatcher> matcher;
	CStackBSTR label(L"label");
	CStackBSTR disabled(L"disabled");
	CStackBSTR caption(L"Bright <&> \x2603");
	CStackBSTR literal(L"false");
	CStackBSTR original(L"Same heading");
	CStackBSTR current;
	CStackBSTR large;
	VARIANT value = {VT_BSTR};
	VARIANT read = {0};
	VARIANT_BOOL state;
	LONG index;
	Check(FindField(dom, L"primary", &first));
	Check(first.QueryInterface(&flags));
	Check(first.QueryInterface(&matcher));
	Check(FindField(dom, L"second", &second));
	Check(second->put_disabled(VARIANT_TRUE));
	Check(DispatchGroupAttribute(group, label, caption));
	Check(group->getAttribute(label, 0, &read));
	VerifyShell(VT_BSTR == read.vt && !lstrcmpW(read.bstrVal, caption));
	VariantClear(&read);
	VerifyShell(S_OK == list->get_selectedIndex(&index) && !index);
	Check(CheckSelectEntry(entries, L"A"));
	VerifyShell(S_OK == group->removeAttribute(disabled, 0, &state) && !state);
	value.bstrVal = literal;
	Check(group->setAttribute(CStackBSTR(L"DISABLED"), value, 0));
	Check(group->setAttribute(disabled, value, 0));
	Check(group->getAttribute(disabled, 0, &read));
	VerifyShell(VT_BSTR == read.vt && !lstrcmpW(read.bstrVal, literal));
	VariantClear(&read);
	VerifyShell(S_OK == flags->get_disabled(&state) && !state);
	VerifyShell(S_OK == flags->get_isDisabled(&state) && state);
	VerifyShell(S_OK == matcher->Matches(CStackBSTR(L":disabled"), &state) && state);
	VerifyShell(S_OK == list->get_selectedIndex(&index) && !index);
	VerifyShell(S_OK == list->get_value(&current) && !lstrcmpW(current, L"A"));
	Check(CheckFieldValidity(dom, L"left", true, true, TritonValidityValueMissing));
	Check(CheckSelectEntry(entries, NULL));
	Check(DispatchGroupAttribute(group, disabled, NULL));
	VerifyShell(S_OK == flags->get_isDisabled(&state) && !state);
	VerifyShell(S_OK == matcher->Matches(CStackBSTR(L":disabled"), &state) && !state);
	VerifyShell(S_OK == second->get_disabled(&state) && state);
	VerifyShell(S_OK == second->get_isDisabled(&state) && state);
	Check(CheckFieldValidity(dom, L"left", true, true, 0));
	Check(CheckSelectEntry(entries, L"A"));
	Check(second->put_disabled(VARIANT_FALSE));
	Check(list->put_disabled(VARIANT_TRUE));
	Check(DispatchGroupAttribute(group, disabled, literal));
	VerifyShell(S_OK == group->removeAttribute(disabled, 0, &state) && state);
	VerifyShell(S_OK == flags->get_isDisabled(&state) && state);
	Check(list->put_disabled(VARIANT_FALSE));
	VerifyShell(S_OK == flags->get_isDisabled(&state) && !state);
	Check(FindField(dom, L"primary", &retained));
	VerifyShell(retained == static_cast<IHTMLElement*>(first));
	wprintf(L"PASS group attributes selection, inheritance, CSS, required validity, form entries and Automation\n");

	// The label fits the input limit but its escaped markup exceeds the document limit.
	const UINT length = 2 * 1024 * 1024;
	large.Attach(SysAllocStringLen(NULL, length));
	CheckAlloc(large);
	for(UINT i = 0; i < length; ++i)
	{
		static_cast<BSTR>(large)[i] = L'&';
	}
	value.bstrVal = large;
	VerifyShell(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) == group->setAttribute(label, value, 0));
	Check(group->getAttribute(label, 0, &read));
	VerifyShell(VT_BSTR == read.vt && !lstrcmpW(read.bstrVal, caption));
	VariantClear(&read);

	VerifyShell(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) == first->setAttribute(label, value, 0));
	value.bstrVal = literal;
	VerifyShell(S_OK == first->getAttribute(label, 0, &read) && VT_NULL == read.vt);
	Check(first->setAttribute(label, value, 0));
	VerifyShell(S_OK == first->removeAttribute(label, 0, &state) && state);
	VerifyShell(E_ACCESSDENIED == first->setAttribute(disabled, value, 0));
	VerifyShell(E_ACCESSDENIED == group->setAttribute(CStackBSTR(L"onclick"), value, 0));
	VerifyShell(E_ACCESSDENIED == group->setAttribute(CStackBSTR(L"src"), value, 0));
	VerifyShell(E_ACCESSDENIED == group->removeAttribute(CStackBSTR(L"selected"), 0, &state) && !state);
	Check(CheckSelectEntry(entries, L"A"));
	Check(DispatchGroupAttribute(group, label, NULL));
	VerifyShell(S_OK == group->getAttribute(label, 0, &read) && VT_NULL == read.vt);
	VerifyShell(S_OK == group->removeAttribute(label, 0, &state) && !state);
	value.bstrVal = NULL;
	Check(group->setAttribute(label, value, 0));
	Check(group->getAttribute(label, 0, &read));
	VerifyShell(VT_BSTR == read.vt && !SysStringLen(read.bstrVal));
	VariantClear(&read);
	value.bstrVal = original;
	Check(group->setAttribute(label, value, 0));
	wprintf(L"PASS group attributes Unicode heading, removal, empty value, policy, rollback and retry\n");

Cleanup:
	VariantClear(&read);
	return hr;
}

static HRESULT TestOptionGroups (IOleObject* control, HWND window)
{
	static const WCHAR page[] = L"<!doctype html><form id='form'><select id='left' name='color' required>"
		L"<optgroup id='alpha' label='Same heading'><option id='primary' value='A' selected>A</option>"
		L"<option id='second'>B</option></optgroup><option id='third' value='C'>C</option></select></form>"
		L"<form id='other'><select id='right' multiple name='color'><option selected>R</option></select></form>"
		L"<select id='full'></select><select id='source'><optgroup id='pair' label='Two'>"
		L"<option>first</option><option id='kept' selected>last</option></optgroup></select>";
	static const DWORD events[] = {TritonEventInput, TritonEventChange, TritonEventClick};
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<IHTMLFormElement> form;
	TStackRef<IHTMLFormElement> other;
	TStackRef<ITritonFormDataSource> entries;
	TStackRef<ITritonFormDataSource> otherEntries;
	TStackRef<IHTMLSelectElement> left;
	TStackRef<IHTMLSelectElement> right;
	TStackRef<IHTMLElement> alpha;
	TStackRef<IHTMLElement> second;
	TStackRef<IHTMLElement> third;
	TStackRef<IHTMLElement> blank;
	TStackRef<IHTMLElement> group;
	TStackRef<IHTMLDOMNode> parent;
	TStackRef<IHTMLDOMNode> node;
	TStackRef<IHTMLDOMNode> anchor;
	TStackRef<IHTMLDOMNode> result;
	TStackRef<IHTMLOptionElement> first;
	TStackRef<IHTMLOptionElement> retained;
	TStackRef<IHTMLElement3> flags;
	TStackRef<IHTMLElementCollection> options;
	TStackRef<IHTMLElementCollection> others;
	TStackRef<IHTMLElement2> focus;
	TStackRef<IHTMLElement> element;
	TStackRef<ITritonElementEvents> listener;
	TStackRef<CCustomValiditySink> sink;
	CStackBSTR before;
	CStackBSTR original;
	CStackBSTR after;
	CStackBSTR markup;
	VARIANT label = {0};
	VARIANT index = {VT_I4};
	VARIANT ref = {VT_DISPATCH};
	VARIANT empty = {0};
	VARIANT_BOOL state;
	LONG n;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(dispatch.QueryInterface(&dom));
	Check(dispatch.QueryInterface(&authored));
	Check(dispatch.QueryInterface(&persist));
	dispatch.Release();
	Check(authored->CopyAuthoredMarkup(&before, &original));
	Check(FindField(dom, L"form", &form));
	Check(FindField(dom, L"other", &other));
	Check(form.QueryInterface(&entries));
	Check(other.QueryInterface(&otherEntries));
	Check(FindField(dom, L"left", &left));
	Check(FindField(dom, L"right", &right));
	Check(FindField(dom, L"alpha", &alpha));
	Check(FindField(dom, L"second", &second));
	Check(FindField(dom, L"third", &third));
	Check(alpha.QueryInterface(&anchor));
	Check(left.QueryInterface(&parent));
	Check(left.QueryInterface(&element));
	Check(left.QueryInterface(&focus));
	Check(left.QueryInterface(&listener));
	Check(left->get_options(&dispatch));
	Check(dispatch.QueryInterface(&options));
	dispatch.Release();
	Check(right->get_options(&dispatch));
	Check(dispatch.QueryInterface(&others));
	dispatch.Release();
	sink.Attach(__new CCustomValiditySink);
	CheckAlloc(sink);
	for(UINT i = 0; i < ARRAYSIZE(events); ++i)
	{
		Check(listener->AddEventListener(events[i], sink, TritonIncludeSynthetic));
	}
	Check(focus->focus());
	Check(CheckGroupAttributes(dom, left, alpha, entries));
	VerifyShell(HostFocus(document, L"left"));
	Check(MakeOptionGroup(document, false, &blank));
	ref.pdispVal = alpha;
	Check(DispatchGroup(left, blank, ref, false));
	Check(DispatchGroupAttribute(blank, CStackBSTR(L"label"), CStackBSTR(L"Empty")));
	Check(DispatchGroupAttribute(blank, CStackBSTR(L"disabled"), CStackBSTR(L"disabled")));
	VerifyShell(S_OK == left->get_selectedIndex(&n) && !n);
	Check(blank.QueryInterface(&node));
	VerifyShell(S_OK == node->get_nextSibling(&result) && result == static_cast<IHTMLDOMNode*>(anchor));
	result.Release();
	VerifyShell(S_OK == options->get_length(&n) && 3 == n);
	Check(DispatchGroup(left, blank, empty, true));
	VerifyShell(S_OK == node->get_parentNode(&result) && !result);
	node.Release();

	// Index one is inside alpha. A group goes before alpha, never inside it.
	Check(MakeOptionGroup(document, true, &group));
	Check(group->put_innerHTML(CStackBSTR(L" \n<option id='first'>X</option>\t<option>Y</option>")));
	Check(group.QueryInterface(&node));
	index.lVal = 1;
	Check(left->add(group, index));
	VerifyShell(S_OK == node->get_nextSibling(&result) && result == static_cast<IHTMLDOMNode*>(anchor));
	result.Release();
	Check(FindField(dom, L"first", &first));
	Check(first.QueryInterface(&flags));
	VerifyShell(S_OK == flags->get_disabled(&state) && !state);
	VerifyShell(S_OK == flags->get_isDisabled(&state) && state);
	VerifyShell(S_OK == first->get_index(&n) && !n);
	VerifyShell(S_OK == left->get_selectedIndex(&n) && 2 == n);
	VerifyShell(S_OK == options->get_length(&n) && 5 == n);
	Check(CheckSelectEntry(entries, L"A"));
	Check(left->add(group, empty));
	VerifyShell(S_OK == first->get_index(&n) && 3 == n);
	ref.pdispVal = third;
	Check(left->add(group, ref));
	VerifyShell(S_OK == first->get_index(&n) && 2 == n);
	ref.pdispVal = second;
	Check(DispatchGroup(left, group, ref, false));
	VerifyShell(S_OK == first->get_index(&n) && !n);
	index.lVal = 4;
	Check(DispatchGroup(left, group, index, false));
	VerifyShell(S_OK == first->get_index(&n) && 2 == n);
	index.lVal = 1;
	Check(left->add(group, index));
	VerifyShell(S_OK == first->get_index(&n) && !n);
	Check(left->add(group, index)); // Anchor inside the group itself.
	VerifyShell(S_OK == first->get_index(&n) && !n);
	VerifyShell(HostFocus(document, L"left"));
	wprintf(L"PASS option group numeric and object anchors, duplicate headings, empty groups, focus and Automation\n");

	// A disabled group can be selected programmatically, but contributes no entries.
	Check(first->put_selected(VARIANT_TRUE));
	Check(first->put_defaultSelected(VARIANT_TRUE));
	Check(CheckSelectEntry(entries, NULL));
	Check(CheckFieldValidity(dom, L"left", true, true, TritonValidityValueMissing));
	Check(right->add(group, empty));
	Check(group->getAttribute(CStackBSTR(L"label"), 0, &label));
	VerifyShell(VT_BSTR == label.vt && !lstrcmpW(label.bstrVal, L"Same heading"));
	VerifyShell(S_OK == options->get_length(&n) && 3 == n);
	VerifyShell(S_OK == others->get_length(&n) && 3 == n);
	VerifyShell(S_OK == first->get_selected(&state) && state);
	VerifyShell(S_OK == first->get_index(&n) && n == 1);
	VerifyShell(S_OK == left->get_selectedIndex(&n) && !n);
	Check(CheckSelectEntry(entries, L"A"));
	Check(CheckSelectEntry(otherEntries, L"R"));
	Check(DispatchGroupAttribute(group, CStackBSTR(L"disabled"), NULL));
	{
		TStackRef<ITritonFormDataSnapshot> both;
		Check(otherEntries->GetFormDataSnapshot(NULL, &both));
		VerifyShell(S_OK == both->get_length(&n) && 3 == n);
		Check(CheckFormEntry(both, 1, L"color", L"R"));
		Check(CheckFormEntry(both, 2, L"color", L"X"));
	}
	Check(first->put_selected(VARIANT_FALSE));
	Check(DispatchGroupAttribute(group, CStackBSTR(L"disabled"), CStackBSTR(L"")));
	VerifyShell(S_OK == first->get_selected(&state) && !state);
	VerifyShell(S_OK == first->get_defaultSelected(&state) && state);
	Check(other->reset());
	VerifyShell(S_OK == first->get_selected(&state) && state);
	Check(DispatchGroup(right, group, empty, true));
	VerifyShell(S_OK == node->get_parentNode(&result) && !result);
	VerifyShell(S_OK == others->get_length(&n) && n == 1);
	VerifyShell(S_OK == first->get_defaultSelected(&state) && state);
	Check(first->put_selected(VARIANT_FALSE));
	Check(left->put_selectedIndex(-1));
	ref.pdispVal = alpha;
	Check(left->add(group, ref));
	Check(DispatchGroupAttribute(group, CStackBSTR(L"label"), CStackBSTR(L"Renamed")));
	Check(DispatchGroupAttribute(group, CStackBSTR(L"disabled"), NULL));
	VerifyShell(S_OK == left->get_selectedIndex(&n) && -1 == n);
	Check(DispatchGroupAttribute(group, CStackBSTR(L"disabled"), CStackBSTR(L"true")));
	VerifyShell(S_OK == left->get_selectedIndex(&n) && -1 == n);
	Check(FindField(dom, L"first", &retained));
	VerifyShell(retained == static_cast<IHTMLOptionElement*>(first));
	Check(parent->removeChild(node, &result));
	VerifyShell(result == static_cast<IHTMLDOMNode*>(node));
	result.Release();
	Check(form->reset());
	Check(CheckSelectEntry(entries, L"A"));
	VerifyShell(!sink->calls[TritonEventInput] && !sink->calls[TritonEventChange]);
	Check(element->click());
	VerifyShell(sink->calls[TritonEventClick] == 1);
	for(UINT i = 0; i < ARRAYSIZE(events); ++i)
	{
		Check(listener->RemoveEventListener(events[i], sink, 0));
	}
	Check(left->add(group, ref));
	Check(focus->focus());
	SendMessageW(window, WM_PAINT, 0, 0);
	NavigationKey(window, VK_HOME);
	VerifyShell(S_OK == left->get_selectedIndex(&n) && 2 == n);
	NavigationKey(window, VK_DOWN);
	VerifyShell(S_OK == left->get_selectedIndex(&n) && 3 == n);
	wprintf(L"PASS option group inherited disabling, keyboard, retained options, events, submission, selection and Reset\n");
	Check(DispatchGroupAttribute(group, CStackBSTR(L"disabled"), NULL));
	SendMessageW(window, WM_PAINT, 0, 0);
	NavigationKey(window, VK_HOME);
	VerifyShell(S_OK == left->get_selectedIndex(&n) && !n);
	Check(DispatchGroupAttribute(group, CStackBSTR(L"disabled"), CStackBSTR(L"disabled")));
	VerifyShell(S_OK == left->get_selectedIndex(&n) && !n);
	NavigationKey(window, VK_DOWN);
	VerifyShell(S_OK == left->get_selectedIndex(&n) && 2 == n);
	wprintf(L"PASS group attributes empty and duplicate groups, focus, events, keyboard, multi-select, Reset and no selection\n");

	Check(CheckGroupBoundaries(document, dom));
	Check(authored->CopyAuthoredMarkup(&after, &markup));
	VerifyShell(!lstrcmpW(before, after) && !lstrcmpW(original, markup));
	VerifyShell(S_FALSE == persist->IsDirty() && !GetModuleHandleW(L"chakra.dll"));
	VerifyShell(S_OK == document->queryCommandEnabled(CStackBSTR(L"Undo"), &state) && !state);
	VerifyShell(S_OK == document->queryCommandEnabled(CStackBSTR(L"Redo"), &state) && !state);
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	VerifyShell(FAILED(group->setAttribute(CStackBSTR(L"label"), empty, 0)));
	VerifyShell(FAILED(group->removeAttribute(CStackBSTR(L"disabled"), 0, &state)) && !state);
	VerifyShell(FAILED(left->add(blank, empty)));
	VerifyShell(FAILED(parent->removeChild(node, &result)) && !result);
	wprintf(L"PASS option group source, clean state, history, script denial and retired load\n");

Cleanup:
	VariantClear(&label);
	return hr;
}

static HRESULT CheckOptionCaption (IHTMLElement* element, PCWSTR caption, PCWSTR text, PCWSTR value, bool explicitLabel)
{
	HRESULT hr;
	TStackRef<IHTMLOptionElement> option;
	TStackRef<IHTMLOptionElement3> labels;
	CStackBSTR read;
	VARIANT stored = {0};
	Check(element->QueryInterface(&option));
	Check(element->QueryInterface(&labels));
	VerifyShell(S_OK == labels->get_label(&read) && read && !lstrcmpW(read, caption));
	read.Clear();
	VerifyShell(S_OK == option->get_text(&read) && !lstrcmpW(read, text));
	read.Clear();
	VerifyShell(S_OK == option->get_value(&read) && !lstrcmpW(read, value));
	Check(element->getAttribute(CStackBSTR(L"label"), 0, &stored));
	VerifyShell(explicitLabel ? (VT_BSTR == stored.vt && !lstrcmpW(stored.bstrVal, caption)) : VT_NULL == stored.vt);

Cleanup:
	VariantClear(&stored);
	return hr;
}

static HRESULT DispatchOptionLabel (IHTMLElement* element, BSTR caption)
{
	HRESULT hr;
	LPOLESTR name = L"label";
	DISPID id;
	DISPID put = DISPID_PROPERTYPUT;
	VARIANT value = {VT_BSTR};
	VARIANT result = {0};
	DISPPARAMS write = {&value, &put, 1, 1};
	DISPPARAMS read = {0};
	value.bstrVal = caption;
	Check(element->GetIDsOfNames(IID_NULL, &name, 1, LOCALE_USER_DEFAULT, &id));
	Check(element->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYPUT, &write, NULL, NULL, NULL));
	Check(element->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYGET, &read, &result, NULL, NULL));
	VerifyShell(VT_BSTR == result.vt && !lstrcmpW(result.bstrVal, caption));

Cleanup:
	VariantClear(&result);
	return hr;
}

static DWORD WINAPI WrongThreadOptionLabel (void* data)
{
	IHTMLOptionElement3* option = static_cast<IHTMLOptionElement3*>(data);
	BSTR result = reinterpret_cast<BSTR>(data);
	return RPC_E_WRONG_THREAD == option->get_label(&result) && !result &&
		RPC_E_WRONG_THREAD == option->put_label(NULL);
}

static HRESULT CheckLabeledImport (IHTMLDocument2* document, IHTMLDocument3* dom, IHTMLSelectElement* list)
{
	HRESULT hr;
	TStackRef<IHTMLElement> item;
	TStackRef<IHTMLElement> retained;
	TStackRef<IHTMLOptionElement> option;
	TStackRef<IHTMLOptionElement3> labels;
	TStackRef<IHTMLElement3> flags;
	CStackBSTR label(L"label");
	CStackBSTR name(L"Added");
	CStackBSTR caption(L"Orange");
	VARIANT value = {VT_BSTR};
	VARIANT before = {VT_I4};
	VARIANT append = {0};
	VARIANT_BOOL state;
	LONG n;
	before.lVal = 1;
	value.bstrVal = caption;
	Check(document->createElement(CStackBSTR(L"option"), &item));
	Check(item->put_id(name));
	Check(item.QueryInterface(&option));
	Check(item.QueryInterface(&labels));
	Check(item.QueryInterface(&flags));
	Check(option->put_text(CStackBSTR(L"Fruit")));
	Check(item->setAttribute(label, value, 0));
	Check(CheckOptionCaption(item, L"Orange", L"Fruit", L"Fruit", true));
	VerifyShell(S_OK == item->removeAttribute(label, 0, &state) && state);
	Check(CheckOptionCaption(item, L"Fruit", L"Fruit", L"Fruit", false));
	Check(labels->put_label(caption));
	Check(option->put_defaultSelected(VARIANT_TRUE));
	Check(flags->put_disabled(VARIANT_TRUE));
	Check(item->setAttribute(CStackBSTR(L"onclick"), value, 0));
	VerifyShell(E_ACCESSDENIED == list->add(item, before));
	Check(item->removeAttribute(CStackBSTR(L"onclick"), 0, &state));
	Check(item->put_innerHTML(CStackBSTR(L"<b>nested</b>")));
	VerifyShell(FAILED(list->add(item, before)));
	VerifyShell(S_OK == list->get_length(&n) && 3 == n);
	Check(option->put_text(CStackBSTR(L"Fruit")));

	// Insert inside the group, move out, then reuse the detached option.
	Check(list->add(item, before));
	VerifyShell(S_OK == option->get_index(&n) && 1 == n);
	Check(CheckOptionCaption(item, L"Orange", L"Fruit", L"Fruit", true));
	Check(list->add(item, append));
	VerifyShell(S_OK == option->get_index(&n) && 3 == n);
	Check(option->put_value(CStackBSTR(L"fruit-key")));
	Check(list->remove(n));
	Check(labels->put_label(CStackBSTR(L"Citrus")));
	Check(list->add(item, append));
	Check(FindField(dom, name, &retained));
	VerifyShell(retained == static_cast<IHTMLElement*>(item));
	VerifyShell(S_OK == option->get_defaultSelected(&state) && state);
	VerifyShell(S_OK == flags->get_disabled(&state) && state);
	Check(CheckOptionCaption(item, L"Citrus", L"Fruit", L"fruit-key", true));
	wprintf(L"PASS option label detached configuration, checked import, move, removal and reinsertion\n");

Cleanup:
	return hr;
}

static HRESULT TestOptionLabels (IOleObject* control)
{
	static const WCHAR page[] = L"<!doctype html><form id='form'><select id='list' name='color' required>"
		L"<optgroup id='warm' label='Warm'><option id='red' label='Scarlet' value='R' selected>Red</option>"
		L"<option id='blue'>Blue</option></optgroup><option id='gold' label='Sun'>Gold</option>"
		L"</select></form><div id='panel'></div>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<IHTMLFormElement> form;
	TStackRef<ITritonFormDataSource> entries;
	TStackRef<IHTMLSelectElement> list;
	TStackRef<IHTMLElement2> focus;
	TStackRef<IHTMLElement> red;
	TStackRef<IHTMLElement> blue;
	TStackRef<IHTMLElement> gold;
	TStackRef<IHTMLElement> group;
	TStackRef<IHTMLElement> panel;
	TStackRef<IHTMLOptionElement> option;
	TStackRef<IHTMLOptionElement3> labels;
	TStackRef<IHTMLOptionElement3> invalid;
	TStackRef<ITritonElementEvents> listener;
	TStackRef<CCustomValiditySink> sink;
	CStackBSTR original;
	CStackBSTR before;
	CStackBSTR after;
	CStackBSTR markup;
	CStackBSTR label(L"label");
	CStackBSTR caption(L"Berry <&> \x2603");
	CStackBSTR bad(SLP(L"a\0b"));
	CStackBSTR stale;
	VARIANT_BOOL state;
	LONG n;
	HANDLE worker = NULL;
	DWORD code;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(dispatch.QueryInterface(&dom));
	Check(dispatch.QueryInterface(&authored));
	Check(dispatch.QueryInterface(&persist));
	Check(authored->CopyAuthoredMarkup(&before, &original));
	Check(FindField(dom, L"form", &form));
	Check(form.QueryInterface(&entries));
	Check(FindField(dom, L"list", &list));
	Check(FindField(dom, L"red", &red));
	Check(FindField(dom, L"blue", &blue));
	Check(FindField(dom, L"gold", &gold));
	Check(FindField(dom, L"warm", &group));
	Check(FindField(dom, L"panel", &panel));
	VerifyShell(E_NOINTERFACE == group.QueryInterface(&invalid) && !invalid);
	VerifyShell(E_NOINTERFACE == list.QueryInterface(&invalid) && !invalid);
	VerifyShell(E_NOINTERFACE == panel.QueryInterface(&invalid) && !invalid);
	Check(list.QueryInterface(&listener));
	sink.Attach(__new CCustomValiditySink);
	CheckAlloc(sink);
	Check(listener->AddEventListener(TritonEventInput, sink, TritonIncludeSynthetic));
	Check(listener->AddEventListener(TritonEventChange, sink, TritonIncludeSynthetic));
	Check(list.QueryInterface(&focus));
	Check(focus->focus());
	Check(red.QueryInterface(&labels));
	Check(red.QueryInterface(&option));
	VerifyShell(E_POINTER == labels->get_label(NULL));
	Check(CheckOptionCaption(red, L"Scarlet", L"Red", L"R", true));
	Check(option->put_text(CStackBSTR(L"Ruby")));
	Check(CheckOptionCaption(red, L"Scarlet", L"Ruby", L"R", true));
	Check(labels->put_label(caption));
	Check(labels->put_label(caption));
	Check(CheckOptionCaption(red, caption, L"Ruby", L"R", true));
	VerifyShell(S_OK == option->get_selected(&state) && state);
	VerifyShell(S_OK == option->get_defaultSelected(&state) && state);
	Check(CheckSelectEntry(entries, L"R"));
	Check(CheckFieldValidity(dom, L"list", true, true, 0));
	Check(DispatchOptionLabel(red, CStackBSTR(L"Cherry")));
	Check(CheckOptionCaption(red, L"Cherry", L"Ruby", L"R", true));
	Check(labels->put_label(NULL));
	Check(CheckOptionCaption(red, L"", L"Ruby", L"R", true));
	VerifyShell(S_OK == red->removeAttribute(label, 0, &state) && state);
	VerifyShell(S_OK == red->removeAttribute(label, 0, &state) && !state);
	Check(CheckOptionCaption(red, L"Ruby", L"Ruby", L"R", false));
	VerifyShell(E_INVALIDARG == labels->put_label(bad));
	Check(CheckOptionCaption(red, L"Ruby", L"Ruby", L"R", false));
	Check(labels->put_label(caption));
	VerifyShell(HostFocus(document, L"list"));
	wprintf(L"PASS option label typed and Automation writes, literal Unicode, empty and absent labels, focus and stable key\n");

	option.Release();
	Check(blue.QueryInterface(&option));
	Check(option->put_text(CStackBSTR(L"Azure")));
	Check(CheckOptionCaption(blue, L"Azure", L"Azure", L"Azure", false));
	option.Release();
	Check(gold.QueryInterface(&option));
	Check(option->put_text(CStackBSTR(L"Yellow")));
	Check(CheckOptionCaption(gold, L"Sun", L"Yellow", L"Yellow", true));
	Check(list->put_selectedIndex(2));
	Check(DispatchGroupAttribute(gold, label, CStackBSTR(L"Light")));
	Check(CheckOptionCaption(gold, L"Light", L"Yellow", L"Yellow", true));
	Check(CheckSelectEntry(entries, L"Yellow"));
	Check(DispatchGroupAttribute(gold, label, NULL));
	Check(CheckOptionCaption(gold, L"Yellow", L"Yellow", L"Yellow", false));
	Check(form->reset());
	VerifyShell(S_OK == list->get_selectedIndex(&n) && !n);
	Check(CheckSelectEntry(entries, L"R"));
	Check(CheckOptionCaption(red, caption, L"Ruby", L"R", true));
	VerifyShell(!sink->calls[TritonEventInput] && !sink->calls[TritonEventChange]);
	Check(listener->RemoveEventListener(TritonEventInput, sink, 0));
	Check(listener->RemoveEventListener(TritonEventChange, sink, 0));
	wprintf(L"PASS option label grouped and ungrouped text fallback, implicit values, snapshots, Reset and quiet edits\n");

	worker = CreateThread(NULL, 0, WrongThreadOptionLabel, static_cast<IHTMLOptionElement3*>(labels), 0, NULL);
	VerifyShell(worker && WAIT_OBJECT_0 == WaitForSingleObject(worker, INFINITE));
	VerifyShell(GetExitCodeThread(worker, &code) && code == 1);
	VerifyShell(E_ACCESSDENIED == panel->put_innerHTML(CStackBSTR(L"<select><option label='X'>Y</option></select>")));
	Check(CheckLabeledImport(document, dom, list));
	Check(authored->CopyAuthoredMarkup(&after, &markup));
	VerifyShell(!lstrcmpW(before, after) && !lstrcmpW(original, markup));
	VerifyShell(S_FALSE == persist->IsDirty() && !GetModuleHandleW(L"chakra.dll"));
	VerifyShell(S_OK == document->queryCommandEnabled(CStackBSTR(L"Undo"), &state) && !state);
	VerifyShell(S_OK == document->queryCommandEnabled(CStackBSTR(L"Redo"), &state) && !state);
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	VerifyShell(FAILED(labels->get_label(&stale)) && !stale);
	VerifyShell(FAILED(labels->put_label(caption)));
	wprintf(L"PASS option label targets, STA, markup policy, stale load, authored source, history and script denial\n");

Cleanup:
	if(worker)
	{
		CloseHandle(worker);
	}
	return hr;
}

static HRESULT TestSelectSize (IOleObject* control, HWND window)
{
	static const WCHAR html[] = L"<!doctype html><style>body{margin:0}#mark{width:20px;height:8px}"
		L"#list:invalid + #mark{width:70px}</style><form id='form'><div id='holder'>"
		L"<select id='list' name='color' required><option id='empty' value='' selected>Choose</option>"
		L"<option id='a'>A</option><option>B</option><option>C</option><option>D</option><option>E</option>"
		L"</select><div id='mark'></div></div></form><input id='width' size='12'>"
		L"<div id='container'><select id='movable'><option>A</option><option>B</option></select>"
		L"<select id='oversize' size='101'><option>A</option></select></div><div id='status'></div>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<IHTMLSelectElement> select;
	TStackRef<IHTMLDOMNode> parent;
	TStackRef<IHTMLDOMNode> child;
	TStackRef<IHTMLDOMNode> moved;
	TStackRef<IHTMLElement> output;
	CStackBSTR before;
	CStackBSTR original;
	CStackBSTR after;
	CStackBSTR saved;
	VARIANT_BOOL state;
	LONG value;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(html), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(dispatch.QueryInterface(&dom));
	Check(dispatch.QueryInterface(&authored));
	Check(dispatch.QueryInterface(&persist));
	Check(authored->CopyAuthoredMarkup(&before, &original));
	Check(FindField(dom, L"list", &select));
	Check(TestSelectPresentation(document, dom, window, select));
	Check(TestSelectDefaults(dom, select));
	Check(FindField(dom, L"container", &parent));
	Check(FindField(dom, L"status", &output));
	VerifyShell(E_ACCESSDENIED == output->put_innerHTML(CStackBSTR(L"<select size='3'></select>")));
	select.Release();
	Check(FindField(dom, L"oversize", &select));
	Check(CheckSelectRows(select, 100, L"101"));
	Check(select.QueryInterface(&child));
	Check(parent->removeChild(child, &moved));
	moved.Release();
	VerifyShell(E_ACCESSDENIED == parent->appendChild(child, &moved) && !moved);
	Check(select->put_size(0));
	Check(parent->appendChild(child, &moved));
	moved.Release();
	child.Release();
	select.Release();
	Check(FindField(dom, L"movable", &select));
	Check(select->put_selectedIndex(1));
	Check(select->put_size(3));
	Check(select.QueryInterface(&child));
	Check(parent->removeChild(child, &moved));
	Check(CheckSelectRows(select, 3, L"3"));
	Check(select->put_size(5));
	Check(CheckSelectRows(select, 5, L"5"));
	moved.Release();
	Check(parent->appendChild(child, &moved));
	Check(output->put_innerText(CStackBSTR(L"Done")));
	Check(CheckSelectRows(select, 5, L"5"));
	VerifyShell(S_OK == select->get_selectedIndex(&value) && 1 == value);
	Check(authored->CopyAuthoredMarkup(&after, &saved));
	VerifyShell(!lstrcmpW(before, after) && !lstrcmpW(original, saved));
	VerifyShell(S_FALSE == persist->IsDirty() && !GetModuleHandleW(L"chakra.dll"));
	VerifyShell(S_OK == document->queryCommandEnabled(CStackBSTR(L"Undo"), &state) && !state);
	VerifyShell(S_OK == document->queryCommandEnabled(CStackBSTR(L"Redo"), &state) && !state);
	Check(loader->LoadHtml(SLP(html), L"about:blank"));
	PumpHostEvents();
	VerifyShell(FAILED(select->get_size(&value)) && !value);
	VerifyShell(FAILED(select->put_size(2)));
	dispatch.Release();
	dom.Release();
	select.Release();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&dom));
	Check(FindField(dom, L"list", &select));
	Check(CheckSelectRows(select, 1, NULL));
	wprintf(L"PASS select size detached edits, reinsertion, live rebuild, reload and authored history\n");

Cleanup:
	return hr;
}

struct SnapshotThreadCheck
{
	ITritonFormDataSource* source;
	ITritonFormDataSnapshot* snapshot;
};

static DWORD WINAPI WrongThreadSnapshot (void* data)
{
	SnapshotThreadCheck* check = static_cast<SnapshotThreadCheck*>(data);
	TStackRef<ITritonFormDataSnapshot> other;
	CStackBSTR name;
	CStackBSTR value;
	DWORD kind = 42;
	LONG count = 42;
	return RPC_E_WRONG_THREAD == check->source->GetFormDataSnapshot(NULL, &other) && !other &&
		RPC_E_WRONG_THREAD == check->snapshot->get_length(&count) && !count &&
		RPC_E_WRONG_THREAD == check->snapshot->GetEntry(0, &name, &value, &kind) && !name && !value && !kind;
}

static HRESULT CheckSnapshotAccess (ITritonFormDataSource* source, ITritonFormDataSnapshot* snapshot, PCWSTR expected)
{
	HRESULT hr;
	CStackBSTR name;
	CStackBSTR value;
	DWORD kind = 42;
	DWORD result;
	SnapshotThreadCheck args = {source, snapshot};
	HANDLE thread = CreateThread(NULL, 0, WrongThreadSnapshot, &args, 0, NULL);
	CheckIfGetLastError(!thread);
	VerifyShell(WAIT_OBJECT_0 == WaitForSingleObject(thread, INFINITE));
	VerifyShell(GetExitCodeThread(thread, &result) && 1 == result);
	VerifyShell(E_POINTER == source->GetFormDataSnapshot(NULL, NULL));
	VerifyShell(E_POINTER == snapshot->get_length(NULL));
	VerifyShell(E_POINTER == snapshot->GetEntry(0, NULL, &value, &kind) && !value && !kind);
	VerifyShell(E_POINTER == snapshot->GetEntry(0, &name, NULL, &kind) && !name && !kind);
	VerifyShell(E_POINTER == snapshot->GetEntry(0, &name, &value, NULL) && !name && !value);
	VerifyShell(E_INVALIDARG == snapshot->GetEntry(0, &name, &name, &kind) && !name && !kind);
	VerifyShell(DISP_E_BADINDEX == snapshot->GetEntry(-1, &name, &value, &kind) && !name && !value && !kind);
	VerifyShell(DISP_E_BADINDEX == snapshot->GetEntry(6, &name, &value, &kind) && !name && !value && !kind);
	Check(snapshot->GetEntry(1, &name, &value, &kind));
	VerifyShell(name && name.Length() && value && value.Length());
	static_cast<BSTR>(name)[0] = L'!';
	static_cast<BSTR>(value)[0] = L'!';
	Check(CheckFormEntry(snapshot, 1, L"tag", expected));

Cleanup:
	if(thread)
	{
		CloseHandle(thread);
	}
	return hr;
}

static HRESULT CheckSnapshotPrivacy (IHTMLDocument3* dom)
{
	HRESULT hr;
	TStackRef<ITritonFormDataSource> source;
	TStackRef<ITritonFormDataSnapshot> snapshot;
	TStackRef<IHTMLInputElement> password;
	TStackRef<IHTMLInputElement> file;
	CStackBSTR unchanged;
	LONG count;
	Check(FindField(dom, L"extras", &source));
	Check(FindField(dom, L"password", &password));
	Check(FindField(dom, L"file", &file));
	Check(password->put_value(CStackBSTR(L"private")));
	VerifyShell(E_ACCESSDENIED == file->put_value(CStackBSTR(L"blocked.txt")));
	Check(source->GetFormDataSnapshot(NULL, &snapshot));
	VerifyShell(S_OK == snapshot->get_length(&count) && 8 == count);
	Check(CheckFormEntry(snapshot, 0, L"_charset_", L"UTF-8"));
	Check(CheckFormEntry(snapshot, 1, L"group", L"two"));
	Check(CheckFormEntry(snapshot, 2, L"yes", L"on"));
	Check(CheckFormEntry(snapshot, 3, L"same", L""));
	Check(CheckFormEntry(snapshot, 4, L"same", NULL, TritonFormDataPassword));
	Check(CheckFormEntry(snapshot, 5, L"same", NULL, TritonFormDataFile));
	Check(CheckFormEntry(snapshot, 6, L"same", L"visible"));
	Check(CheckFormEntry(snapshot, 7, L"fixed", L"read"));
	VerifyShell(S_OK == password->get_value(&unchanged) && !lstrcmpW(unchanged, L"private"));
	wprintf(L"PASS snapshot radio, checkbox, fieldset, hidden charset, read-only, empty text, password and file markers\n");

Cleanup:
	return hr;
}

static HRESULT CheckSnapshotLimit (IHTMLDocument3* dom)
{
	// Two empty selected options repeat the name. Include the charset pair
	// in the exact 8 MiB budget, then cross it on the last entry.
	const UINT units = (4 * 1024 * 1024 - StaticLength(L"_charset_") - StaticLength(L"UTF-8")) / 2;
	HRESULT hr;
	TStackRef<ITritonFormDataSource> source;
	TStackRef<ITritonFormDataSnapshot> snapshot;
	TStackRef<ITritonFormDataSnapshot> failed;
	TStackRef<IHTMLSelectElement> list;
	CStackBSTR name;
	CStackBSTR exact;
	LONG count;
	Check(FindField(dom, L"boundary", &source));
	Check(FindField(dom, L"many", &list));
	name.Attach(SysAllocStringLen(NULL, units + 1));
	CheckAlloc(name);
	for(UINT i = 0; i <= units; ++i)
	{
		static_cast<BSTR>(name)[i] = L'x';
	}
	exact.Attach(SysAllocStringLen(name, units));
	CheckAlloc(exact);
	Check(list->put_name(exact));
	Check(source->GetFormDataSnapshot(NULL, &snapshot));
	VerifyShell(S_OK == snapshot->get_length(&count) && 3 == count);
	Check(list->put_name(name));
	VerifyShell(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) == source->GetFormDataSnapshot(NULL, &failed) && !failed);
	Check(list->put_name(CStackBSTR(L"short")));
	Check(source->GetFormDataSnapshot(NULL, &failed));
	Check(CheckFormEntry(failed, 2, L"short", L""));
	VerifyShell(S_OK == snapshot->get_length(&count) && 3 == count);
	wprintf(L"PASS snapshot exact data budget, atomic quota failure and recovery\n");

Cleanup:
	return hr;
}

struct FormReadThread
{
	ITritonControlValidity3* field;
	ITritonFormDataSource2* source;
};

static DWORD WINAPI WrongThreadFormReads (void* data)
{
	FormReadThread* args = static_cast<FormReadThread*>(data);
	BSTR message = reinterpret_cast<BSTR>(1);
	ITritonFormDataSnapshot* entries = reinterpret_cast<ITritonFormDataSnapshot*>(1);
	return RPC_E_WRONG_THREAD == args->field->GetValidationMessage(&message) && !message &&
		RPC_E_WRONG_THREAD == args->source->GetSubmittingFormDataSnapshot(&entries) && !entries;
}

static HRESULT CheckMessage (ITritonControlValidity3* field, PCWSTR expected)
{
	HRESULT hr = S_OK;
	CStackBSTR message;
	VerifyShell(S_OK == field->GetValidationMessage(&message) && message && !lstrcmpW(message, expected));

Cleanup:
	return hr;
}

static HRESULT TestValidationMessages (IOleObject* control, HWND child)
{
	static const WCHAR page[] = L"<!doctype html><input id='focus'><form id='f' novalidate>"
		L"<input id='mail' type='email' minlength='5' value='x'><input id='count' type='number' min='2' max='8' step='2' value='1'>"
		L"<input id='short' minlength='4' value='x'><textarea id='long' maxlength='3'>long</textarea>"
		L"<input id='day' type='date' max='2025-01-05' value='2025-01-06'><input id='url' type='url' value='bad'>"
		L"<select id='choice' required><option value=''>Pick</option></select><input id='locked' readonly required>"
		L"<button id='save'>Save</button></form><div id='plain'></div>";
	static const struct
	{
		PCWSTR id;
		PCWSTR expected;
	} checks[] =
	{
		{L"focus", L""},
		{L"choice", L"Please fill in this field."},
		{L"mail", L"Please enter a valid email address."},
		{L"url", L"Please enter a valid URL."},
		{L"short", L"Please enter a longer value."},
		{L"long", L"Please enter a shorter value."},
		{L"count", L"Please enter a value at or above the minimum."},
		{L"day", L"Please enter a value at or below the maximum."},
		{L"locked", L""},
		{L"save", L""}
	};
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IHTMLElement2> focus;
	TStackRef<IHTMLFormElement> form;
	TStackRef<ITritonFormDataSource2> source;
	TStackRef<ITritonFormDataSnapshot> snapshot;
	TStackRef<IHTMLInputElement> mail;
	TStackRef<IHTMLInputElement> count;
	TStackRef<ITritonControlValidity3> field;
	TStackRef<ITritonControlValidity3> number;
	TStackRef<ITritonCustomValidity> custom;
	TStackRef<ITritonControlValidity2> commands;
	TStackRef<ITritonFormDataSource> original;
	TStackRef<IUnknown> a;
	TStackRef<IUnknown> b;
	TStackRef<ITritonControlValidity3> unsupported;
	TStackRef<ITritonFormDataSource2> unrelated;
	TStackRef<ITritonElementEvents> events;
	TStackRef<CValiditySink> sink;
	CStackBSTR message;
	HANDLE worker = NULL;
	DWORD result;
	FormReadThread args;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(dispatch.QueryInterface(&dom));
	Check(FindField(dom, L"f", &form));
	Check(FindField(dom, L"mail", &mail));
	Check(FindField(dom, L"count", &count));
	Check(FindField(dom, L"focus", &focus));
	Check(form.QueryInterface(&source));
	Check(source.QueryInterface(&original));
	Check(original.QueryInterface(&a));
	Check(source.QueryInterface(&b));
	VerifyShell(a == static_cast<IUnknown*>(b));
	a.Release();
	b.Release();
	Check(mail.QueryInterface(&field));
	Check(mail.QueryInterface(&custom));
	Check(field.QueryInterface(&commands));
	Check(commands.QueryInterface(&a));
	Check(field.QueryInterface(&b));
	VerifyShell(a == static_cast<IUnknown*>(b));
	VerifyShell(E_NOINTERFACE == form.QueryInterface(&unsupported));
	VerifyShell(E_NOINTERFACE == mail.QueryInterface(&unrelated));
	VerifyShell(E_POINTER == field->GetValidationMessage(NULL));
	VerifyShell(E_POINTER == source->GetSubmittingFormDataSnapshot(NULL));
	VerifyShell(S_FALSE == source->GetSubmittingFormDataSnapshot(&snapshot) && !snapshot);
	args.field = field;
	args.source = source;
	worker = CreateThread(NULL, 0, WrongThreadFormReads, &args, 0, NULL);
	CheckIfGetLastError(!worker);
	VerifyShell(WAIT_OBJECT_0 == WaitForSingleObject(worker, INFINITE));
	VerifyShell(GetExitCodeThread(worker, &result) && result);
	wprintf(L"PASS form feedback interface identity, target filtering, null outputs and owning thread\n");

	Check(form.QueryInterface(&events));
	sink.Attach(__new CValiditySink);
	CheckAlloc(sink);
	Check(events->AddEventListener(TritonEventInvalid, sink, TritonCapture | TritonIncludeSynthetic));
	Check(focus->focus());
	for(UINT i = 0; i < ARRAYSIZE(checks); ++i)
	{
		TStackRef<ITritonControlValidity3> test;
		Check(FindField(dom, checks[i].id, &test));
		Check(CheckMessage(test, checks[i].expected));
	}
	Check(count.QueryInterface(&number));
	Check(count->put_value(CStackBSTR(L"bad")));
	Check(CheckMessage(number, L"Please enter a valid number."));
	Check(count->put_value(CStackBSTR(L"3")));
	Check(CheckMessage(number, L"Please enter a value that matches the allowed step."));
	VerifyShell(!sink->invalid && HostFocus(document, L"focus"));
	wprintf(L"PASS form feedback silent validation strings, all built-in reasons, precedence and excluded controls\n");

	Check(custom->SetCustomValidity(CStackBSTR(L"Use work email")));
	Check(field->GetValidationMessage(&message));
	VerifyShell(message && !lstrcmpW(message, L"Use work email"));
	static_cast<BSTR>(message)[0] = L'!';
	message.Clear();
	Check(CheckMessage(field, L"Use work email"));
	Check(mail->put_disabled(VARIANT_TRUE));
	Check(CheckMessage(field, L""));
	Check(mail->put_disabled(VARIANT_FALSE));
	Check(CheckMessage(field, L"Use work email"));
	Check(mail->put_value(CStackBSTR(L"user@example.org")));
	Check(CheckMessage(field, L"Use work email"));
	Check(custom->SetCustomValidity(NULL));
	Check(CheckMessage(field, L""));
	Check(custom->SetCustomValidity(CStackBSTR(L"Reset me")));
	Check(form->reset());
	Check(CheckMessage(field, L"Please enter a valid email address."));
	VerifyShell(!sink->invalid);
	wprintf(L"PASS form feedback owned custom message, disable, restore, correction, clear and reset\n");

	ShowWindow(child, SW_HIDE);
	hr = field->GetValidationMessage(&message);
	ShowWindow(child, SW_SHOWNOACTIVATE);
	VerifyShell(FAILED(hr) && !message);
	Check(document->put_designMode(CStackBSTR(L"On")));
	VerifyShell(FAILED(source->GetSubmittingFormDataSnapshot(&snapshot)) && !snapshot);
	VerifyShell(FAILED(field->GetValidationMessage(&message)) && !message);
	Check(document->put_designMode(CStackBSTR(L"Off")));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	VerifyShell(FAILED(field->GetValidationMessage(&message)) && !message);
	VerifyShell(FAILED(source->GetSubmittingFormDataSnapshot(&snapshot)) && !snapshot);
	wprintf(L"PASS form feedback hidden view, Design mode and stale form and control after reload\n");

Cleanup:
	if(worker)
	{
		CloseHandle(worker);
	}
	return hr;
}

class CSubmissionVeto : public CBrowserSink
{
public:
	CStackBSTR url;

	IFACEMETHODIMP Invoke (DISPID id, REFIID, LCID, WORD, DISPPARAMS* args, VARIANT*, EXCEPINFO*, UINT*)
	{
		HRESULT hr = S_OK;
		if(DISPID_BEFORENAVIGATE2 == id)
		{
			VerifyShell(args && 7 == args->cArgs && (VT_BOOL | VT_BYREF) == args->rgvarg[0].vt);
			*args->rgvarg[0].pboolVal = VARIANT_TRUE;
			VerifyShell(!url && args->rgvarg[5].pvarVal);
			url.Attach(SysAllocString(args->rgvarg[5].pvarVal->bstrVal));
			CheckAlloc(url);
		}

	Cleanup:
		return hr;
	}
};

class CSubmissionReader : public CBaseUnknown, public ITritonElementEventSink
{
public:
	IHTMLInputElement* field;
	IHTMLElement* save;
	TStackRef<ITritonFormDataSnapshot> early;
	TStackRef<ITritonFormDataSnapshot> collected;
	TStackRef<ITritonFormDataSnapshot> late;
	bool complete;

	CSubmissionReader (IHTMLInputElement* input, IHTMLElement* button) : field(input), save(button), complete(false)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonElementEventSink)
	END_UNK_MAP

	IFACEMETHODIMP OnElementEvent (const TritonElementEvent* info, DWORD* actions)
	{
		HRESULT hr;
		TStackRef<ITritonFormDataSource2> form;
		TStackRef<ITritonFormDataSnapshot> snapshot;
		*actions = 0;
		Check(info->target->QueryInterface(IID_PPV_ARGS(&form)));
		if(TritonEventSubmit == info->kind)
		{
			VerifyShell(info->submitter == save);
			VerifyShell(S_FALSE == form->GetSubmittingFormDataSnapshot(&snapshot) && !snapshot);
			if(TritonPhaseCapture == info->phase)
			{
				Check(form->GetFormDataSnapshot(info->submitter, &early));
			}
			else
			{
				Check(field->put_value(CStackBSTR(L"bravo")));
			}
		}
		else
		{
			VerifyShell(TritonEventFormData == info->kind && !info->submitter && !(info->state & TritonCancelable));
			if(TritonPhaseCapture == info->phase)
			{
				// Change the live form before even the first on-demand copy.
				Check(field->put_value(CStackBSTR(L"charlie")));
				VerifyShell(S_OK == form->GetSubmittingFormDataSnapshot(&collected) && collected);
			}
			else
			{
				VerifyShell(S_OK == form->GetSubmittingFormDataSnapshot(&snapshot) && snapshot);
				VerifyShell(snapshot == static_cast<ITritonFormDataSnapshot*>(collected));
				Check(form->GetFormDataSnapshot(save, &late));
				complete = true;
			}
		}

	Cleanup:
		return hr;
	}
};

static HRESULT TestSubmittedEntries (IOleObject* control)
{
	static const WCHAR page[] = L"<!doctype html><div id='wrap'><form id='f' method='get' action='http://127.0.0.1:1/save'>"
		L"<input id='field' name='tag' value='alpha'><input id='secret' name='tag' type='password'>"
		L"<input name='tag' type='file'><input name='tag'><input disabled name='skip' value='skip'>"
		L"<button id='save' type='submit' name='action' value='save'>Save</button></form></div>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IConnectionPointContainer> container;
	TStackRef<IConnectionPoint> point;
	TStackRef<CSubmissionVeto> veto;
	TStackRef<ITritonHtmlFormElement> form;
	TStackRef<ITritonFormDataSource2> source;
	TStackRef<ITritonFormDataSnapshot> empty;
	TStackRef<IHTMLInputElement> field;
	TStackRef<IHTMLInputElement> secret;
	TStackRef<IHTMLElement> save;
	TStackRef<ITritonElementEvents> parent;
	TStackRef<ITritonElementEvents> target;
	TStackRef<CSubmissionReader> reader;
	DWORD cookie = 0;
	DWORD start;
	const DWORD capture = TritonCapture | TritonIncludeSynthetic;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&dom));
	Check(FindField(dom, L"f", &form));
	Check(FindField(dom, L"wrap", &parent));
	Check(FindField(dom, L"field", &field));
	Check(FindField(dom, L"secret", &secret));
	Check(FindField(dom, L"save", &save));
	Check(form.QueryInterface(&target));
	Check(form.QueryInterface(&source));
	Check(secret->put_value(CStackBSTR(L"fixture")));
	veto.Attach(__new CSubmissionVeto);
	CheckAlloc(veto);
	Check(control->QueryInterface(&container));
	Check(container->FindConnectionPoint(DIID_DWebBrowserEvents2, &point));
	Check(point->Advise(veto.StaticCast<IDispatch>(), &cookie));
	reader.Attach(__new CSubmissionReader(field, save));
	CheckAlloc(reader);
	Check(parent->AddEventListener(TritonEventSubmit, reader, capture));
	Check(target->AddEventListener(TritonEventSubmit, reader, TritonIncludeSynthetic));
	Check(parent->AddEventListener(TritonEventFormData, reader, capture));
	Check(target->AddEventListener(TritonEventFormData, reader, TritonIncludeSynthetic));
	VerifyShell(S_OK == form->RequestSubmit(save) && reader->complete);
	start = GetTickCount();
	while(!veto->url && GetTickCount() - start < 5000)
	{
		PumpHostEvents();
	}
	VerifyShell(veto->url && !lstrcmpW(veto->url,
		L"http://127.0.0.1:1/save?_charset_=UTF-8&tag=bravo&tag=fixture&tag=&tag=&action=save"));
	VerifyShell(S_FALSE == source->GetSubmittingFormDataSnapshot(&empty) && !empty);
	Check(CheckFormEntry(reader->early, 1, L"tag", L"alpha"));
	Check(CheckFormEntry(reader->collected, 1, L"tag", L"bravo"));
	Check(CheckFormEntry(reader->late, 1, L"tag", L"charlie"));
	wprintf(L"PASS form feedback submit edits, capture and target share collected entries, vetoed GET matches\n");

	Check(CheckFormEntry(reader->collected, 0, L"_charset_", L"UTF-8"));
	Check(CheckFormEntry(reader->collected, 2, L"tag", NULL, TritonFormDataPassword));
	Check(CheckFormEntry(reader->collected, 3, L"tag", NULL, TritonFormDataFile));
	Check(CheckFormEntry(reader->collected, 4, L"tag", L""));
	Check(CheckFormEntry(reader->collected, 5, L"action", L"save"));
	Check(CheckSnapshotAccess(source, reader->collected, L"bravo"));
	Check(point->Unadvise(cookie));
	cookie = 0;
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	Check(CheckFormEntry(reader->collected, 1, L"tag", L"bravo"));
	Check(CheckFormEntry(reader->collected, 2, L"tag", NULL, TritonFormDataPassword));
	VerifyShell(FAILED(source->GetSubmittingFormDataSnapshot(&empty)) && !empty);
	wprintf(L"PASS form feedback redaction by kind, duplicate names, empty text, submitter and retention across reload\n");

Cleanup:
	if(cookie)
	{
		point->Unadvise(cookie);
	}
	return hr;
}

static HRESULT TestNativeSnapshots (IOleObject* control)
{
	static const WCHAR html[] = L"<!doctype html><dialog id='dialog'><form id='save' method='dialog'>"
		L"<input id='entry' name='tag' value='alpha'><input type='checkbox' name='off'>"
		L"<input disabled name='locked' value='skip'><select id='list' multiple name='tag'>"
		L"<option selected value='b'>B</option><option selected value='c'>C</option>"
		L"<option disabled selected value='d'>D</option></select>"
		L"<button type='submit' id='accept' name='action' value='save'>Save</button>"
		L"<button type='submit' id='other' name='action' value='other'>Other</button>"
		L"<input value='skip'></form><input form='save' id='external' name='region' value='west'></dialog>"
		L"<form id='extras'><input type='hidden' name='_CHARSET_' value='wrong'>"
		L"<fieldset disabled><input name='skip' value='disabled'></fieldset>"
		L"<input type='radio' name='group' value='one'><input type='radio' name='group' value='two' checked>"
		L"<input type='checkbox' checked name='yes'><input name='same'>"
		L"<input id='password' type='password' name='same'><input id='file' type='file' name='same'>"
		L"<input type='hidden' name='same' value='visible'><input readonly name='fixed' value='read'>"
		L"<button id='foreign' type='submit'>Other form</button></form>"
		L"<form id='boundary'><select multiple id='many'><option value='' selected>A</option>"
		L"<option value='' selected>B</option></select></form><div id='status'></div>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<ITritonFormDataSource> source;
	TStackRef<ITritonFormDataSource> fresh;
	TStackRef<ITritonFormDataSnapshot> saved;
	TStackRef<ITritonFormDataSnapshot> current;
	TStackRef<ITritonHtmlDialogElement> dialog;
	TStackRef<ITritonControlConstraints> rules;
	TStackRef<IHTMLInputElement> input;
	TStackRef<IHTMLFormElement> form;
	TStackRef<IHTMLElement> accept;
	TStackRef<IHTMLElement> other;
	TStackRef<IHTMLElement> foreign;
	TStackRef<IHTMLElement> status;
	TStackRef<IHTMLElement2> focus;
	TStackRef<CHostEventSink> sink;
	CStackBSTR before;
	CStackBSTR original;
	CStackBSTR after;
	CStackBSTR markup;
	VARIANT_BOOL state;
	LONG count;
	const DWORD options = TritonCapture | TritonIncludeSynthetic;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(html), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(dispatch.QueryInterface(&dom));
	Check(dispatch.QueryInterface(&authored));
	Check(dispatch.QueryInterface(&persist));
	Check(authored->CopyAuthoredMarkup(&before, &original));
	VerifyShell(E_NOINTERFACE == FindField(dom, L"entry", &source) && !source);
	Check(FindField(dom, L"save", &form));
	Check(form.QueryInterface(&source));
	Check(FindField(dom, L"dialog", &dialog));
	Check(FindField(dom, L"accept", &accept));
	Check(FindField(dom, L"other", &other));
	Check(FindField(dom, L"foreign", &foreign));
	Check(FindField(dom, L"status", &status));
	Check(FindField(dom, L"entry", &input));
	Check(input.QueryInterface(&rules));
	Check(input.QueryInterface(&focus));
	Check(rules->put_maxLength(3));
	Check(CheckFieldValidity(dom, L"entry", false, true, TritonValidityTooLong));
	Check(dialog->ShowModal());
	Check(focus->focus());
	VerifyShell(HostFocus(document, L"entry"));
	sink.Attach(__new CHostEventSink);
	CheckAlloc(sink);
	Check(HostListen(dom, L"save", TritonEventInvalid, sink, options));
	Check(HostListen(dom, L"save", TritonEventSubmit, sink, options));
	Check(HostListen(dom, L"save", TritonEventFormData, sink, options));
	Check(HostListen(dom, L"save", TritonEventFocus, sink, options));
	VerifyShell(E_INVALIDARG == source->GetFormDataSnapshot(foreign, &current) && !current);
	VerifyShell(E_INVALIDARG == source->GetFormDataSnapshot(status, &current) && !current);
	Check(source->GetFormDataSnapshot(accept, &saved));
	VerifyShell(S_OK == saved->get_length(&count) && count == 6);
	Check(CheckFormEntry(saved, 0, L"_charset_", L"UTF-8"));
	Check(CheckFormEntry(saved, 1, L"tag", L"alpha"));
	Check(CheckFormEntry(saved, 2, L"tag", L"b"));
	Check(CheckFormEntry(saved, 3, L"tag", L"c"));
	Check(CheckFormEntry(saved, 4, L"action", L"save"));
	Check(CheckFormEntry(saved, 5, L"region", L"west"));
	Check(source->GetFormDataSnapshot(NULL, &current));
	VerifyShell(S_OK == current->get_length(&count) && count == 5);
	Check(CheckFormEntry(current, 4, L"region", L"west"));
	current.Release();
	Check(source->GetFormDataSnapshot(other, &current));
	Check(CheckFormEntry(current, 4, L"action", L"other"));
	current.Release();
	PumpHostEvents();
	VerifyShell(!sink->failed && !sink->calls[TritonEventInvalid] && !sink->calls[TritonEventSubmit] &&
		!sink->calls[TritonEventFormData] && !sink->calls[TritonEventFocus] && HostFocus(document, L"entry"));
	VerifyShell(S_OK == dialog->get_open(&state) && state);
	wprintf(L"PASS snapshot ordered duplicates, multi-select, external owner, optional submitter and silent invalid dialog\n");
	Check(CheckSnapshotAccess(source, saved, L"alpha"));
	wprintf(L"PASS snapshot owned strings, bad indices, output pointers and thread checks\n");
	Check(dialog->Close(NULL));
	Check(input->put_name(CStackBSTR(L"newName")));
	Check(input->put_value(CStackBSTR(L"now")));
	Check(status->put_innerText(CStackBSTR(L"Edited")));
	Check(source->GetFormDataSnapshot(NULL, &current));
	Check(CheckFormEntry(current, 1, L"newName", L"now"));
	Check(form->reset());
	Check(CheckFormEntry(current, 1, L"newName", L"now"));
	current.Release();
	Check(source->GetFormDataSnapshot(NULL, &current));
	Check(CheckFormEntry(current, 1, L"newName", L"alpha"));
	current.Release();
	Check(CheckSnapshotPrivacy(dom));
	Check(CheckSnapshotLimit(dom));
	Check(authored->CopyAuthoredMarkup(&after, &markup));
	VerifyShell(!lstrcmpW(before, after) && !lstrcmpW(original, markup));
	VerifyShell(S_FALSE == persist->IsDirty() && !GetModuleHandleW(L"chakra.dll"));
	VerifyShell(S_OK == document->queryCommandEnabled(CStackBSTR(L"Undo"), &state) && !state);
	VerifyShell(S_OK == document->queryCommandEnabled(CStackBSTR(L"Redo"), &state) && !state);
	Check(loader->LoadHtml(SLP(html), L"about:blank"));
	PumpHostEvents();
	VerifyShell(FAILED(source->GetFormDataSnapshot(NULL, &current)) && !current);
	dispatch.Release();
	dom.Release();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&dom));
	Check(FindField(dom, L"save", &fresh));
	VerifyShell(FAILED(fresh->GetFormDataSnapshot(accept, &current)) && !current);
	Check(fresh->GetFormDataSnapshot(NULL, &current));
	Check(CheckFormEntry(current, 1, L"tag", L"alpha"));
	Check(CheckFormEntry(saved, 1, L"tag", L"alpha"));
	Check(CheckFormEntry(saved, 4, L"action", L"save"));
	wprintf(L"PASS snapshot live name, value, Reset, source, history, reload and stale form and submitter\n");

Cleanup:
	return hr;
}

static HRESULT TestLimitDispatch (IHTMLElement* element, LPOLESTR property, LONG clear)
{
	HRESULT hr;
	DISPID member;
	DISPID put = DISPID_PROPERTYPUT;
	VARIANT limit = {VT_I4};
	VARIANT result = {0};
	DISPPARAMS args = {&limit, &put, 1, 1};
	DISPPARAMS empty = {0};
	limit.lVal = 5;
	Check(element->GetIDsOfNames(IID_NULL, &property, 1, LOCALE_USER_DEFAULT, &member));
	Check(element->Invoke(member, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYPUT, &args, NULL, NULL, NULL));
	Check(element->Invoke(member, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYGET, &empty, &result, NULL, NULL));
	VerifyShell(VT_I4 == result.vt && 5 == result.lVal);
	limit.lVal = clear;
	Check(element->Invoke(member, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYPUT, &args, NULL, NULL, NULL));

Cleanup:
	VariantClear(&result);
	return hr;
}

static HRESULT TestLengthRules (IHTMLDocument2* document, IHTMLDocument3* dom, HWND child)
{
	HRESULT hr;
	TStackRef<IHTMLElement> element;
	TStackRef<IHTMLElement2> focus;
	TStackRef<IHTMLInputElement> input;
	TStackRef<ITritonTextControl> selection;
	TStackRef<ITritonControlConstraints> rules;
	TStackRef<ITritonControlConstraints> notes;
	TStackRef<IHTMLTextAreaElement> area;
	TStackRef<IHTMLFormElement> reset;
	TStackRef<ITritonHtmlFormElement> form;
	TStackRef<ITritonElementEvents> events;
	TStackRef<CValiditySink> sink;
	TStackRef<IHTMLElement> message;
	CStackBSTR value;
	CStackBSTR backward(L"backward");
	CStackBSTR maximum(L"maxlength");
	CStackBSTR other(L"12");
	VARIANT attribute = {0};
	VARIANT write = {VT_BSTR};
	VARIANT_BOOL removed = VARIANT_TRUE;
	VARIANT_BOOL valid;
	LONG length;
	const DWORD options = TritonIncludeSynthetic | TritonCapture;
	Check(FindField(dom, L"entry", &element));
	Check(element.QueryInterface(&input));
	Check(element.QueryInterface(&focus));
	Check(element.QueryInterface(&selection));
	Check(element.QueryInterface(&rules));
	Check(FindField(dom, L"save", &form));
	Check(form.QueryInterface(&reset));
	Check(form.QueryInterface(&events));
	Check(FindField(dom, L"message", &message));
	sink.Attach(__new CValiditySink);
	CheckAlloc(sink);
	Check(events->AddEventListener(TritonEventInvalid, sink, options));
	Check(events->AddEventListener(TritonEventSubmit, sink, options));
	Check(events->AddEventListener(TritonEventFocus, sink, options));
	OLECHAR property[] = L"maxLength";
	Check(TestLimitDispatch(element, property, -1));
	VerifyShell(E_POINTER == input->get_maxLength(NULL) && E_POINTER == rules->get_required(NULL));
	VerifyShell(S_OK == input->get_maxLength(&length) && -1 == length);
	VerifyShell(S_OK == rules->get_minLength(&length) && -1 == length);
	VerifyShell(E_INVALIDARG == input->put_maxLength(-2) && E_INVALIDARG == rules->put_minLength(32768));
	VerifyShell(E_INVALIDARG == rules->put_step(CStackBSTR(L"2")));
	Check(input->put_defaultValue(CStackBSTR(L"xy")));
	Check(input->put_value(CStackBSTR(L"abcd")));
	Check(focus->focus());
	Check(selection->setSelectionRange(1, 3, backward));
	sink->focus = 0;
	Check(input->put_maxLength(3));
	Check(rules->put_minLength(2));
	Check(rules->put_required(VARIANT_TRUE));
	Check(message->put_innerText(CStackBSTR(L"Updated")));
	VerifyShell(HostFocus(document, L"entry") && !sink->focus && !sink->invalid && !sink->submit);
	VerifyShell(S_OK == rules->get_maxLength(&length) && 3 == length);
	VerifyShell(S_OK == input->get_value(&value) && !lstrcmpW(value, L"abcd"));
	value.Clear();
	VerifyShell(S_OK == selection->get_selectionStart(&length) && 1 == length);
	VerifyShell(S_OK == selection->get_selectionEnd(&length) && 3 == length);
	VerifyShell(S_OK == selection->get_selectionDirection(&value) && !lstrcmpW(value, backward));
	value.Clear();
	Check(element->getAttribute(maximum, 0, &attribute));
	VerifyShell(VT_BSTR == attribute.vt && !lstrcmpW(attribute.bstrVal, L"3"));
	VariantClear(&attribute);
	write.bstrVal = other;
	VerifyShell(E_ACCESSDENIED == element->setAttribute(maximum, write, 0));
	VerifyShell(E_ACCESSDENIED == element->removeAttribute(CStackBSTR(L"required"), 0, &removed) && !removed);
	Check(CheckFieldValidity(dom, L"entry", true, true, TritonValidityTooLong));
	Check(CheckBoxBounds(dom, L"mark", 0, 70));
	VerifyShell(S_OK == form->CheckValidity(&valid) && !valid && 1 == sink->invalid);
	VerifyShell(S_FALSE == form->RequestSubmit(NULL) && 2 == sink->invalid && !sink->submit);
	SendMessageW(child, WM_CHAR, L'X', 1);
	SendMessageW(child, WM_CHAR, L'Y', 1);
	VerifyShell(S_OK == input->get_value(&value) && !lstrcmpW(value, L"aXd"));
	value.Clear();
	Check(CheckFieldValidity(dom, L"entry", true, true, 0));
	SendMessageW(child, WM_PAINT, 0, 0);
	Check(CheckBoxBounds(dom, L"mark", 0, 20));
	Check(input->put_value(CStackBSTR(L"abcd")));
	Check(CheckFieldValidity(dom, L"entry", true, true, TritonValidityTooLong));
	Check(rules->put_maxLength(-1));
	VerifyShell(S_OK == input->get_maxLength(&length) && -1 == length);
	VerifyShell(S_OK == element->getAttribute(maximum, 0, &attribute) && VT_NULL == attribute.vt);
	VerifyShell(S_OK == form->CheckValidity(&valid) && valid);
	VerifyShell(S_FALSE == form->RequestSubmit(NULL) && 1 == sink->submit);
	Check(input->put_value(CStackBSTR(L"z")));
	Check(CheckFieldValidity(dom, L"entry", true, true, TritonValidityTooShort));
	Check(rules->put_minLength(-1));
	Check(input->put_maxLength(0));
	VerifyShell(S_OK == rules->get_maxLength(&length) && !length);
	Check(CheckFieldValidity(dom, L"entry", true, true, TritonValidityTooLong));
	Check(input->put_value(NULL));
	SendMessageW(child, WM_CHAR, L'Z', 1);
	VerifyShell(S_OK == input->get_value(&value) && !value.Length());
	value.Clear();
	Check(CheckFieldValidity(dom, L"entry", true, true, TritonValidityValueMissing));
	Check(input->put_maxLength(32767));
	Check(input->put_maxLength(1));
	Check(reset->reset());
	VerifyShell(S_OK == input->get_value(&value) && !lstrcmpW(value, L"xy"));
	VerifyShell(S_OK == rules->get_maxLength(&length) && 1 == length);
	Check(CheckFieldValidity(dom, L"entry", true, true, TritonValidityTooLong));
	Check(FindField(dom, L"notes", &notes));
	Check(notes.QueryInterface(&area));
	Check(notes->put_maxLength(1));
	Check(notes->put_minLength(0));
	VerifyShell(S_OK == notes->get_minLength(&length) && !length);
	Check(area->put_value(CStackBSTR(SLP(L"\xd83d\xde03"))));
	Check(CheckFieldValidity(dom, L"notes", false, true, TritonValidityTooLong));
	Check(notes->put_maxLength(2));
	Check(CheckFieldValidity(dom, L"notes", false, true, 0));
	wprintf(L"PASS live length rules, UTF-16, selection, input, defaults, Reset, CSS, validation and submission\n");

Cleanup:
	VariantClear(&attribute);
	return hr;
}

static HRESULT TestRequiredRules (IHTMLDocument3* dom)
{
	static const PCWSTR required[] = {L"box", L"radio", L"choice", L"file"};
	static const PCWSTR excluded[] = {L"hidden", L"button", L"option", L"save", L"mark"};
	HRESULT hr;
	TStackRef<ITritonControlConstraints> rules;
	TStackRef<IHTMLInputElement> box;
	TStackRef<IHTMLInputElement> peer;
	TStackRef<IHTMLSelectElement> choice;
	TStackRef<IHTMLInputElement> file;
	TStackRef<IHTMLInputElement> locked;
	VARIANT_BOOL state;
	LONG length;
	for(UINT i = 0; i < ARRAYSIZE(excluded); ++i)
	{
		VerifyShell(E_NOINTERFACE == FindField(dom, excluded[i], &rules) && !rules);
	}
	for(UINT i = 0; i < ARRAYSIZE(required); ++i)
	{
		Check(FindField(dom, required[i], &rules));
		VerifyShell(S_OK == rules->get_required(&state) && !state);
		Check(rules->put_required(VARIANT_TRUE));
		VerifyShell(S_OK == rules->get_required(&state) && state);
		Check(CheckFieldValidity(dom, required[i], true, true, TritonValidityValueMissing));
		VerifyShell(E_INVALIDARG == rules->get_maxLength(&length) && -1 == length);
		VerifyShell(E_INVALIDARG == rules->put_minLength(3));
		Check(rules->put_required(VARIANT_FALSE));
		Check(CheckFieldValidity(dom, required[i], false, true, 0));
		Check(rules->put_required(VARIANT_TRUE));
		rules.Release();
	}
	Check(FindField(dom, L"box", &box));
	Check(FindField(dom, L"peer", &peer));
	Check(FindField(dom, L"choice", &choice));
	Check(FindField(dom, L"file", &file));
	Check(box->put_checked(VARIANT_TRUE));
	Check(peer->put_checked(VARIANT_TRUE));
	Check(choice->put_selectedIndex(1));
	VerifyShell(E_ACCESSDENIED == file->put_value(CStackBSTR(L"blocked.txt")));
	Check(file->put_disabled(VARIANT_TRUE));
	Check(FindField(dom, L"locked", &locked));
	Check(locked.QueryInterface(&rules));
	Check(rules->put_required(VARIANT_TRUE));
	Check(CheckFieldValidity(dom, L"locked", true, false, 0));
	Check(locked->put_readOnly(VARIANT_FALSE));
	Check(CheckFieldValidity(dom, L"locked", true, true, TritonValidityValueMissing));
	rules.Release();
	Check(FindField(dom, L"grouped", &rules));
	Check(rules->put_required(VARIANT_TRUE));
	Check(CheckFieldValidity(dom, L"grouped", true, false, 0));
	Check(CheckFieldValidity(dom, L"file", true, false, 0));
	Check(CheckFieldValidity(dom, L"box", true, true, 0));
	Check(CheckFieldValidity(dom, L"radio", true, true, 0));
	Check(CheckFieldValidity(dom, L"peer", false, true, 0));
	Check(CheckFieldValidity(dom, L"choice", true, true, 0));
	wprintf(L"PASS live required state, radio peers, dropdown, disabled fieldset, read-only and protected file input\n");

Cleanup:
	return hr;
}

static HRESULT TestRangeRules (IHTMLDocument3* dom, HWND child)
{
	HRESULT hr;
	TStackRef<ITritonControlConstraints> number;
	TStackRef<ITritonControlConstraints> date;
	TStackRef<IHTMLInputElement> count;
	TStackRef<IHTMLInputElement> day;
	TStackRef<IHTMLElement2> focus;
	CStackBSTR value;
	CStackBSTR embedded(SLP(L"any\0step"));
	Check(FindField(dom, L"number", &number));
	Check(number.QueryInterface(&count));
	Check(number.QueryInterface(&focus));
	VerifyShell(E_POINTER == number->get_min(NULL));
	VerifyShell(S_OK == number->get_min(&value) && value && !value.Length());
	value.Clear();
	Check(number->put_min(CStackBSTR(L"1")));
	Check(number->put_max(CStackBSTR(L"7")));
	Check(number->put_step(CStackBSTR(L"2")));
	VerifyShell(E_INVALIDARG == number->put_min(CStackBSTR(L"NaN")));
	VerifyShell(E_INVALIDARG == number->put_max(CStackBSTR(L"1;2")));
	VerifyShell(E_INVALIDARG == number->put_step(embedded));
	VerifyShell(E_INVALIDARG == number->put_step(CStackBSTR(L"0")));
	VerifyShell(E_INVALIDARG == number->put_step(CStackBSTR(L"-1")));
	VerifyShell(S_OK == number->get_min(&value) && !lstrcmpW(value, L"1"));
	value.Clear();
	VerifyShell(S_OK == number->get_max(&value) && !lstrcmpW(value, L"7"));
	value.Clear();
	VerifyShell(S_OK == number->get_step(&value) && !lstrcmpW(value, L"2"));
	value.Clear();
	Check(CheckFieldValidity(dom, L"number", false, true, TritonValidityStepMismatch));
	Check(focus->focus());
	NavigationKey(child, VK_UP);
	VerifyShell(S_OK == count->get_value(&value) && !lstrcmpW(value, L"3"));
	value.Clear();
	Check(CheckFieldValidity(dom, L"number", false, true, 0));
	Check(number->put_min(CStackBSTR(L"4")));
	Check(CheckFieldValidity(dom, L"number", false, true, TritonValidityRangeUnderflow | TritonValidityStepMismatch));
	Check(number->put_min(NULL));
	Check(CheckFieldValidity(dom, L"number", false, true, TritonValidityStepMismatch));
	Check(number->put_step(CStackBSTR(L"any")));
	NavigationKey(child, VK_UP);
	VerifyShell(S_OK == count->get_value(&value) && !lstrcmpW(value, L"3"));
	value.Clear();
	Check(number->put_max(CStackBSTR(L"2.5")));
	Check(CheckFieldValidity(dom, L"number", false, true, TritonValidityRangeOverflow));
	Check(number->put_max(CStackBSTR(L"")));
	Check(number->put_step(NULL));
	Check(CheckFieldValidity(dom, L"number", false, true, 0));
	wprintf(L"PASS live numeric min, max, step base, arrow stepping, any, clearing and atomic rejection\n");

	focus.Release();
	Check(FindField(dom, L"day", &date));
	Check(date.QueryInterface(&day));
	Check(date.QueryInterface(&focus));
	Check(date->put_min(CStackBSTR(L"2024-02-28")));
	Check(date->put_max(CStackBSTR(L"2024-03-01")));
	Check(date->put_step(CStackBSTR(L"2")));
	VerifyShell(E_INVALIDARG == date->put_min(CStackBSTR(L"2025-02-29")));
	VerifyShell(E_INVALIDARG == date->put_step(CStackBSTR(L"bad")));
	VerifyShell(E_INVALIDARG == date->put_maxLength(5));
	VerifyShell(S_OK == date->get_min(&value) && !lstrcmpW(value, L"2024-02-28"));
	value.Clear();
	Check(day->put_value(CStackBSTR(L"2024-03-02")));
	Check(CheckFieldValidity(dom, L"day", false, true, TritonValidityRangeOverflow | TritonValidityStepMismatch));
	Check(day->put_value(NULL));
	Check(focus->focus());
	SendMessageW(child, WM_PAINT, 0, 0);
	NavigationKey(child, VK_F4);
	NavigationKey(child, VK_RIGHT);
	NavigationKey(child, VK_RETURN);
	VerifyShell(S_OK == day->get_value(&value) && !value.Length());
	value.Clear();
	NavigationKey(child, VK_RIGHT);
	NavigationKey(child, VK_RETURN);
	VerifyShell(S_OK == day->get_value(&value) && !lstrcmpW(value, L"2024-03-01"));
	value.Clear();
	Check(CheckFieldValidity(dom, L"day", false, true, 0));
	Check(date->put_step(CStackBSTR(L"ANY")));
	Check(day->put_value(CStackBSTR(L"2024-02-29")));
	Check(CheckFieldValidity(dom, L"day", false, true, 0));
	Check(date->put_min(NULL));
	Check(date->put_max(NULL));
	Check(date->put_step(CStackBSTR(L"")));
	VerifyShell(S_OK == date->get_step(&value) && value && !value.Length());
	wprintf(L"PASS live calendar limits, leap day, invalid picker choice, valid commit and step any\n");

Cleanup:
	return hr;
}

static DWORD WINAPI WrongThreadConstraint (void* data)
{
	ITritonControlConstraints* rules = static_cast<ITritonControlConstraints*>(data);
	VARIANT_BOOL state = VARIANT_TRUE;
	LONG length = 4;
	CStackBSTR result;
	return RPC_E_WRONG_THREAD == rules->get_required(&state) && !state &&
		RPC_E_WRONG_THREAD == rules->put_required(VARIANT_TRUE) &&
		RPC_E_WRONG_THREAD == rules->get_maxLength(&length) && -1 == length &&
		RPC_E_WRONG_THREAD == rules->put_minLength(1) &&
		RPC_E_WRONG_THREAD == rules->get_step(&result) && !result &&
		RPC_E_WRONG_THREAD == rules->put_min(NULL);
}

static HRESULT TestNativeConstraints (IOleObject* control, HWND child)
{
	static const WCHAR html[] = L"<!doctype html><style>body{margin:0}#mark{height:6px;width:20px}"
		L"#entry:required:invalid + #mark{width:70px}</style>"
		L"<input id='day' type='date'><input id='number' type='number' value='2'>"
		L"<form id='save'><input id='entry' value='original'><div id='mark'></div></form>"
		L"<textarea id='notes'></textarea><input type='checkbox' id='box'>"
		L"<input type='radio' id='radio' name='g'><input type='radio' id='peer' name='g'>"
		L"<select id='choice'><option value='' id='option'>Select</option><option>Other</option></select>"
		L"<input id='file' type='file'><input id='locked' readonly><fieldset disabled><input id='grouped'></fieldset>"
		L"<button id='button'>Button</button><input id='hidden' type='hidden'>"
		L"<p id='message'>Before</p><div id='container'><input id='swap'></div>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<ITritonControlConstraints> rules;
	TStackRef<ITritonControlConstraints> fresh;
	TStackRef<IHTMLElement> parent;
	TStackRef<IHTMLDOMNode> childNode;
	TStackRef<IHTMLDOMNode> removed;
	CStackBSTR before;
	CStackBSTR source;
	CStackBSTR after;
	CStackBSTR saved;
	VARIANT_BOOL state;
	LONG length;
	HANDLE thread = NULL;
	DWORD code;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(html), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&document));
	Check(dispatch.QueryInterface(&dom));
	Check(dispatch.QueryInterface(&authored));
	Check(dispatch.QueryInterface(&persist));
	Check(authored->CopyAuthoredMarkup(&before, &source));
	Check(FindField(dom, L"swap", &rules));
	thread = CreateThread(NULL, 0, WrongThreadConstraint, static_cast<ITritonControlConstraints*>(rules), 0, NULL);
	VerifyShell(thread && WAIT_OBJECT_0 == WaitForSingleObject(thread, INFINITE));
	VerifyShell(GetExitCodeThread(thread, &code) && 1 == code);
	Check(TestLengthRules(document, dom, child));
	Check(TestRequiredRules(dom));
	Check(TestRangeRules(dom, child));
	Check(rules->put_required(VARIANT_TRUE));
	Check(rules.QueryInterface(&childNode));
	Check(childNode->removeNode(VARIANT_TRUE, &removed));
	VerifyShell(FAILED(rules->put_required(VARIANT_FALSE)));
	Check(FindField(dom, L"container", &parent));
	Check(parent->put_innerHTML(CStackBSTR(L"<input id='swap'>")));
	Check(FindField(dom, L"swap", &fresh));
	VerifyShell(S_OK == fresh->get_required(&state) && !state);
	VerifyShell(FAILED(rules->get_required(&state)) && !state);
	Check(fresh->put_maxLength(5));
	Check(parent->put_innerHTML(CStackBSTR(L"<input id='swap'>")));
	VerifyShell(FAILED(fresh->put_maxLength(2)));
	fresh.Release();
	Check(FindField(dom, L"swap", &fresh));
	VerifyShell(S_OK == fresh->get_maxLength(&length) && -1 == length);
	Check(CheckFieldValidity(dom, L"entry", true, true, TritonValidityTooLong));
	Check(authored->CopyAuthoredMarkup(&after, &saved));
	VerifyShell(!lstrcmpW(before, after) && !lstrcmpW(source, saved));
	VerifyShell(S_FALSE == persist->IsDirty() && !GetModuleHandleW(L"chakra.dll"));
	VerifyShell(S_OK == document->queryCommandEnabled(CStackBSTR(L"Undo"), &state) && !state);
	VerifyShell(S_OK == document->queryCommandEnabled(CStackBSTR(L"Redo"), &state) && !state);
	Check(loader->LoadHtml(SLP(html), L"about:blank"));
	PumpHostEvents();
	VerifyShell(FAILED(fresh->get_maxLength(&length)) && -1 == length);
	VerifyShell(FAILED(fresh->put_required(VARIANT_TRUE)));
	fresh.Release();
	dom.Release();
	dispatch.Release();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&dom));
	Check(FindField(dom, L"entry", &fresh));
	VerifyShell(S_OK == fresh->get_maxLength(&length) && -1 == length);
	Check(CheckFieldValidity(dom, L"entry", false, true, 0));
	wprintf(L"PASS constraint ownership, removal, same-ID replacement, reload, source and editor history\n");

Cleanup:
	if(thread)
	{
		CloseHandle(thread);
	}
	return hr;
}

static HRESULT CheckValiditySnapshot (IHTMLDocument2* document, IHTMLDocument3* dom, CValiditySink* sink, bool filled)
{
	static const struct
	{
		PCWSTR id;
		bool required;
		bool eligible;
		DWORD initial;
	} fields[] =
	{
		{L"text", true, true, TritonValidityValueMissing},
		{L"box", true, true, TritonValidityValueMissing},
		{L"radio", true, true, TritonValidityValueMissing},
		{L"peer", false, true, 0},
		{L"choice", true, true, TritonValidityValueMissing},
		{L"mail", false, true, TritonValidityTypeMismatch | TritonValidityTooShort},
		{L"count", false, true, TritonValidityRangeUnderflow | TritonValidityStepMismatch},
		{L"day", false, true, TritonValidityRangeOverflow | TritonValidityStepMismatch},
		{L"notes", false, true, 0},
		{L"locked", true, false, 0},
		{L"blocked", true, false, 0},
		{L"grouped", true, false, 0},
		{L"hidden", false, false, 0},
		{L"anchor", false, false, 0},
		{L"send", false, false, 0}
	};
	HRESULT hr;
	TStackRef<ITritonHtmlFormElement> form;
	TStackRef<IHTMLElement2> anchor;
	UINT invalid;
	UINT submit;
	UINT focus;
	UINT failures = filled ? 0 : 1;
	Check(FindField(dom, L"data", &form));
	Check(FindField(dom, L"anchor", &anchor));
	Check(anchor->focus());
	VerifyShell(HostFocus(document, L"anchor"));
	invalid = sink->invalid;
	submit = sink->submit;
	focus = sink->focus;
	Check(CheckFieldValidity(dom, L"file", true, !filled, filled ? 0 : TritonValidityValueMissing));
	for(UINT i = 0; i < ARRAYSIZE(fields); ++i)
	{
		const DWORD reasons = filled ? 0 : fields[i].initial;
		Check(CheckFieldValidity(dom, fields[i].id, fields[i].required, fields[i].eligible, reasons));
		if(reasons)
		{
			++failures;
		}
	}
	VerifyShell(sink->invalid == invalid && sink->submit == submit && sink->focus == focus && HostFocus(document, L"anchor"));
	// Check each control independently, including excluded controls. Only
	// failing controls should reach the form's capture listener.
	for(UINT i = 0; i < ARRAYSIZE(fields); ++i)
	{
		TStackRef<ITritonControlValidity2> commands;
		VARIANT_BOOL valid;
		Check(FindField(dom, fields[i].id, &commands));
		VerifyShell(S_OK == commands->CheckControlValidity(&valid));
		if(filled || !fields[i].initial)
		{
			VerifyShell(VARIANT_TRUE == valid);
			VerifyShell(S_OK == commands->ReportControlValidity(&valid) && VARIANT_TRUE == valid);
		}
		else
		{
			VerifyShell(VARIANT_FALSE == valid);
			++invalid;
		}
		VerifyShell(sink->invalid == invalid && sink->submit == submit && sink->focus == focus);
	}
	VerifyShell(HostFocus(document, L"anchor"));
	// A valid request reaches the canceling submit listener. Invalid requests
	// dispatch one event per failing control and focus the first one.
	VerifyShell(S_FALSE == form->RequestSubmit(NULL));
	VerifyShell(sink->invalid == invalid + failures && sink->submit == submit + (failures ? 0 : 1));
	VerifyShell(HostFocus(document, filled ? L"anchor" : L"text"));

Cleanup:
	return hr;
}

static DWORD WINAPI WrongThreadDetails (void* data)
{
	ITritonHtmlDetailsElement* details = static_cast<ITritonHtmlDetailsElement*>(data);
	VARIANT_BOOL open = VARIANT_TRUE;
	return RPC_E_WRONG_THREAD == details->get_open(&open) && !open &&
		RPC_E_WRONG_THREAD == details->put_open(VARIANT_TRUE);
}

static HRESULT TestDetailsState (IOleObject* control, HWND child)
{
	static const WCHAR page[] = L"<!doctype html><div id='host'><details id='item'><summary id='label'>Title</summary>"
		L"Body</details></div><dialog id='prompt'>Prompt</dialog>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IHTMLElement> item;
	TStackRef<IHTMLElement> host;
	TStackRef<ITritonHtmlDetailsElement> details;
	TStackRef<ITritonHtmlDialogElement> dialog;
	TStackRef<IUnknown> elementIdentity;
	TStackRef<IUnknown> detailsIdentity;
	VARIANT_BOOL open;
	HANDLE worker = NULL;
	DWORD code;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&dispatch));
	Check(dispatch.QueryInterface(&dom));
	Check(dispatch.QueryInterface(&document));
	Check(FindField(dom, L"item", &item));
	Check(FindField(dom, L"host", &host));
	VerifyShell(E_NOINTERFACE == item.QueryInterface(&dialog));
	Check(FindField(dom, L"prompt", &dialog));
	VerifyShell(E_NOINTERFACE == dialog.QueryInterface(&details));
	VerifyShell(E_NOINTERFACE == host.QueryInterface(&details));
	VerifyShell(E_NOINTERFACE == FindField(dom, L"label", &details));
	Check(item.QueryInterface(&details));
	Check(item.QueryInterface(&elementIdentity));
	Check(details.QueryInterface(&detailsIdentity));
	VerifyShell(elementIdentity == static_cast<IUnknown*>(detailsIdentity));
	VerifyShell(E_POINTER == details->get_open(NULL));
	worker = CreateThread(NULL, 0, WrongThreadDetails, static_cast<ITritonHtmlDetailsElement*>(details), 0, NULL);
	VerifyShell(worker && WAIT_OBJECT_0 == WaitForSingleObject(worker, INFINITE));
	VerifyShell(GetExitCodeThread(worker, &code) && 1 == code);
	ShowWindow(child, SW_HIDE);
	hr = details->put_open(VARIANT_TRUE);
	ShowWindow(child, SW_SHOWNOACTIVATE);
	VerifyShell(OLE_E_NOT_INPLACEACTIVE == hr);
	VerifyShell(S_OK == details->get_open(&open) && !open);
	Check(dialog->put_open(VARIANT_TRUE));
	VerifyShell(S_OK == dialog->get_open(&open) && open);
	VerifyShell(S_OK == dialog->get_modal(&open) && !open);
	Check(dialog->put_open(VARIANT_FALSE));
	VerifyShell(S_OK == dialog->get_open(&open) && !open);
	PumpHostEvents();
	wprintf(L"PASS details state COM identity, target eligibility, null output, thread, hidden view and dialog isolation\n");

	VerifyShell(S_OK == details->put_open(VARIANT_TRUE));
	Check(document->put_designMode(CStackBSTR(L"On")));
	open = VARIANT_TRUE;
	VerifyShell(FAILED(details->get_open(&open)) && !open);
	VerifyShell(FAILED(details->put_open(VARIANT_FALSE)));
	Check(document->put_designMode(CStackBSTR(L"Off")));
	PumpHostEvents();
	// A mode switch alone retains disclosure view state, as for a summary
	// click. Entering Design after a live DOM edit restores authored markup.
	VerifyShell(S_OK == details->get_open(&open) && open);
	Check(host->put_className(CStackBSTR(L"live")));
	Check(document->put_designMode(CStackBSTR(L"On")));
	Check(document->put_designMode(CStackBSTR(L"Off")));
	PumpHostEvents();
	details.Release();
	Check(FindField(dom, L"item", &details));
	VerifyShell(S_OK == details->get_open(&open) && !open);

	// The live structural policy excludes details. Use the editor to
	// remove the node and replace it with a different one of the same ID.
	host.Release();
	Check(FindField(dom, L"host", &host));
	VerifyShell(E_ACCESSDENIED == host->put_innerHTML(NULL));
	Check(document->put_designMode(CStackBSTR(L"On")));
	Check(host->put_innerHTML(NULL));
	Check(host->put_innerHTML(CStackBSTR(L"<details id='item'>Replacement</details>")));
	Check(document->put_designMode(CStackBSTR(L"Off")));
	PumpHostEvents();
	open = VARIANT_TRUE;
	VerifyShell(FAILED(details->get_open(&open)) && !open);
	VerifyShell(FAILED(details->put_open(VARIANT_TRUE)));
	details.Release();
	Check(FindField(dom, L"item", &details));
	VerifyShell(S_OK == details->get_open(&open) && !open);
	wprintf(L"PASS details state removal policy and same-ID replacement disconnect the old interface\n");
	Check(loader->LoadHtml(SLP(page), L"about:blank"));
	PumpHostEvents();
	open = VARIANT_TRUE;
	VerifyShell(FAILED(details->get_open(&open)) && !open);
	VerifyShell(FAILED(details->put_open(VARIANT_TRUE)));
	VerifyShell(!GetModuleHandleW(L"chakra.dll"));
	wprintf(L"PASS details state Design mode, restored authored state and stale access after navigation\n");

Cleanup:
	if(worker)
	{
		CloseHandle(worker);
	}
	return hr;
}

static DWORD WINAPI WrongThreadValidity (void* data)
{
	VARIANT_BOOL eligible = VARIANT_TRUE;
	DWORD reasons = MAXDWORD;
	ITritonControlValidity2* field = static_cast<ITritonControlValidity2*>(data);
	VARIANT_BOOL checked = VARIANT_TRUE;
	VARIANT_BOOL reported = VARIANT_TRUE;
	return RPC_E_WRONG_THREAD == field->GetValidity(&eligible, &reasons) && !eligible && !reasons &&
		RPC_E_WRONG_THREAD == field->CheckControlValidity(&checked) && !checked &&
		RPC_E_WRONG_THREAD == field->ReportControlValidity(&reported) && !reported;
}

static HRESULT TestNativeValidity (IOleObject* control, HWND child)
{
	static const WCHAR html[] = L"<!doctype html><style>body{margin:0}div{width:10px;height:8px}"
		L"#choice:valid + #mark{width:80px}#radio:valid + #group{width:60px}#base:valid + #step{width:40px}</style>"
		L"<form id='data'><input id='text' required><input id='box' type='checkbox' required>"
		L"<input type='radio' id='radio' name='g' required><div id='group'></div><input type='radio' id='peer' name='other'>"
		L"<select id='choice' required><option id='first' value=''>Choose</option>"
		L"<optgroup disabled><option>Blocked</option></optgroup><option>Good</option></select><div id='mark'></div>"
		L"<input id='file' type='file' required value='ignored'><input id='mail' type='email' multiple minlength='4' value='x'>"
		L"<input id='count' type='number' min='2' max='8' step='2' value='1'>"
		L"<input id='day' type='date' min='2025-01-01' max='2025-01-05' step='2' value='2025-01-06'>"
		L"<textarea id='notes' maxlength='3'></textarea><input id='locked' required readonly>"
		L"<input id='blocked' type='date' disabled required><fieldset disabled><input id='grouped' required></fieldset>"
		L"<input id='hidden' type='hidden' required><button id='anchor' type='button'>Focus</button>"
		L"<button id='send' type='submit'>Send</button></form>"
		L"<form id='skip' novalidate><input type='radio' name='g' checked><input id='skipped' required></form>"
		L"<input id='base' type='number' step='2' value='2'>"
		L"<div id='step'></div><input id='url' type='url' value='bad'><p id='message'>Before</p>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> document;
	TStackRef<IHTMLDocument2> mode;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<ITritonElementEvents> events;
	TStackRef<CValiditySink> sink;
	TStackRef<IHTMLFormElement> form;
	TStackRef<ITritonHtmlFormElement> skip;
	TStackRef<ITritonElementEvents> bypass;
	TStackRef<IHTMLInputElement> text;
	TStackRef<IHTMLInputElement> box;
	TStackRef<IHTMLInputElement> peer;
	TStackRef<IHTMLInputElement> file;
	TStackRef<IHTMLInputElement> mail;
	TStackRef<IHTMLInputElement> count;
	TStackRef<IHTMLInputElement> day;
	TStackRef<IHTMLInputElement> base;
	TStackRef<IHTMLInputElement> locked;
	TStackRef<IHTMLTextAreaElement> notes;
	TStackRef<IHTMLSelectElement> choice;
	TStackRef<IHTMLOptionElement> first;
	TStackRef<IHTMLElement> message;
	TStackRef<ITritonControlValidity> field;
	TStackRef<ITritonControlValidity2> commands;
	TStackRef<IUnknown> original;
	TStackRef<IUnknown> extension;
	CStackBSTR before;
	CStackBSTR source;
	CStackBSTR after;
	CStackBSTR saved;
	VARIANT_BOOL eligible = VARIANT_TRUE;
	DWORD reasons = MAXDWORD;
	HANDLE worker = NULL;
	DWORD code;
	const DWORD options = TritonCapture | TritonIncludeSynthetic;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(html), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&document));
	Check(document.QueryInterface(&dom));
	Check(document.QueryInterface(&mode));
	Check(document.QueryInterface(&authored));
	Check(document.QueryInterface(&persist));
	Check(authored->CopyAuthoredMarkup(&before, &source));
	Check(FindField(dom, L"data", &form));
	Check(form.QueryInterface(&events));
	sink.Attach(__new CValiditySink);
	CheckAlloc(sink);
	Check(events->AddEventListener(TritonEventInvalid, sink, options));
	Check(events->AddEventListener(TritonEventSubmit, sink, options));
	Check(events->AddEventListener(TritonEventFocus, sink, options));
	Check(FindField(dom, L"text", &text));
	Check(FindField(dom, L"box", &box));
	Check(FindField(dom, L"peer", &peer));
	Check(FindField(dom, L"choice", &choice));
	Check(FindField(dom, L"first", &first));
	Check(FindField(dom, L"file", &file));
	Check(FindField(dom, L"mail", &mail));
	Check(FindField(dom, L"count", &count));
	Check(FindField(dom, L"day", &day));
	Check(FindField(dom, L"notes", &notes));
	Check(FindField(dom, L"locked", &locked));
	Check(FindField(dom, L"base", &base));
	Check(FindField(dom, L"message", &message));
	VerifyShell(E_NOINTERFACE == first.QueryInterface(&field));
	VerifyShell(E_NOINTERFACE == form.QueryInterface(&field));
	Check(box.QueryInterface(&field));
	VerifyShell(E_POINTER == field->GetValidity(NULL, &reasons) && !reasons);
	VerifyShell(E_POINTER == field->GetValidity(&eligible, NULL) && !eligible);
	VerifyShell(E_NOINTERFACE == first.QueryInterface(&commands));
	VerifyShell(E_NOINTERFACE == form.QueryInterface(&commands));
	VerifyShell(E_NOINTERFACE == message.QueryInterface(&commands));
	Check(field.QueryInterface(&commands));
	Check(field.QueryInterface(&original));
	Check(commands.QueryInterface(&extension));
	VerifyShell(original == static_cast<IUnknown*>(extension));
	VerifyShell(E_POINTER == commands->CheckControlValidity(NULL));
	VerifyShell(E_POINTER == commands->ReportControlValidity(NULL));
	worker = CreateThread(NULL, 0, WrongThreadValidity, static_cast<ITritonControlValidity2*>(commands), 0, NULL);
	VerifyShell(worker && WAIT_OBJECT_0 == WaitForSingleObject(worker, INFINITE));
	VerifyShell(GetExitCodeThread(worker, &code) && 1 == code);

	// novalidate bypasses submission checks only. Field diagnostics still apply.
	Check(FindField(dom, L"skip", &skip));
	Check(skip.QueryInterface(&bypass));
	Check(bypass->AddEventListener(TritonEventInvalid, sink, options));
	Check(bypass->AddEventListener(TritonEventSubmit, sink, options));
	Check(CheckFieldValidity(dom, L"skipped", true, true, TritonValidityValueMissing));
	{
		TStackRef<ITritonControlValidity2> skipped;
		Check(FindField(dom, L"skipped", &skipped));
		VerifyShell(S_OK == skipped->CheckControlValidity(&eligible) && !eligible && 1 == sink->invalid);
		sink->invalid = 0;
	}
	VerifyShell(S_FALSE == skip->RequestSubmit(NULL) && 1 == sink->submit && !sink->invalid);
	Check(CheckValiditySnapshot(mode, dom, sink, false));
	Check(CheckFieldValidity(dom, L"url", false, true, TritonValidityTypeMismatch));
	Check(text->put_value(CStackBSTR(L"ready")));
	Check(box->put_checked(VARIANT_TRUE));
	Check(peer->put_checked(VARIANT_TRUE));
	Check(CheckFieldValidity(dom, L"radio", true, true, TritonValidityValueMissing));
	// The test site is hidden. Drive the normal paint-time style refresh explicitly.
	SendMessageW(child, WM_PAINT, 0, 0);
	Check(CheckBoxBounds(dom, L"group", 0, 10));
	Check(peer->put_name(CStackBSTR(L"g")));
	Check(CheckFieldValidity(dom, L"radio", true, true, 0));
	SendMessageW(child, WM_PAINT, 0, 0);
	Check(CheckBoxBounds(dom, L"group", 0, 60));
	Check(choice->put_selectedIndex(1));
	Check(CheckFieldValidity(dom, L"choice", true, true, TritonValidityValueMissing));
	Check(choice->put_selectedIndex(0));
	SendMessageW(child, WM_PAINT, 0, 0);
	Check(CheckBoxBounds(dom, L"mark", 0, 10));
	Check(first->put_value(CStackBSTR(L"real")));
	SendMessageW(child, WM_PAINT, 0, 0);
	Check(CheckBoxBounds(dom, L"mark", 0, 80));
	Check(file->put_disabled(VARIANT_TRUE));
	Check(locked->put_readOnly(VARIANT_FALSE));
	Check(CheckFieldValidity(dom, L"locked", true, true, TritonValidityValueMissing));
	Check(locked->put_readOnly(VARIANT_TRUE));
	Check(mail->put_value(CStackBSTR(L"a@example.org,bad")));
	Check(CheckFieldValidity(dom, L"mail", false, true, TritonValidityTypeMismatch));
	Check(mail->put_value(CStackBSTR(L"a@example.org,b@example.org")));
	Check(notes->put_value(CStackBSTR(L"long")));
	Check(CheckFieldValidity(dom, L"notes", false, true, TritonValidityTooLong));
	Check(notes->put_value(CStackBSTR(L"ok")));
	Check(count->put_value(CStackBSTR(L"bad")));
	Check(CheckFieldValidity(dom, L"count", false, true, TritonValidityBadInput));
	Check(count->put_value(CStackBSTR(L"10")));
	Check(CheckFieldValidity(dom, L"count", false, true, TritonValidityRangeOverflow));
	Check(count->put_value(CStackBSTR(L"6")));
	Check(day->put_value(CStackBSTR(L"2024-12-30")));
	Check(CheckFieldValidity(dom, L"day", false, true, TritonValidityRangeUnderflow));
	Check(day->put_value(CStackBSTR(L"2025-01-03")));
	Check(base->put_value(CStackBSTR(L"3")));
	SendMessageW(child, WM_PAINT, 0, 0);
	Check(CheckBoxBounds(dom, L"step", 0, 10));
	Check(base->put_defaultValue(CStackBSTR(L"1")));
	SendMessageW(child, WM_PAINT, 0, 0);
	Check(CheckBoxBounds(dom, L"step", 0, 40));
	Check(CheckValiditySnapshot(mode, dom, sink, true));

	Check(message->put_innerText(CStackBSTR(L"After")));
	Check(CheckBoxBounds(dom, L"mark", 0, 80));
	Check(CheckBoxBounds(dom, L"group", 0, 60));
	Check(CheckBoxBounds(dom, L"step", 0, 40));
	Check(CheckValiditySnapshot(mode, dom, sink, true));
	VerifyShell(S_OK == field->GetValidity(&eligible, &reasons) && eligible && !reasons);
	Check(first->put_value(CStackBSTR(L"")));
	Check(choice->put_selectedIndex(2));
	Check(message->put_innerText(CStackBSTR(L"Selected")));
	Check(CheckBoxBounds(dom, L"mark", 0, 80));
	Check(CheckValiditySnapshot(mode, dom, sink, true));
	// Retain the selected node as its index shifts. Removing it then
	// reconciles selection to the placeholder before styles are computed.
	Check(choice->remove(1));
	Check(CheckBoxBounds(dom, L"mark", 0, 80));
	Check(CheckFieldValidity(dom, L"choice", true, true, 0));
	Check(choice->remove(1));
	Check(CheckBoxBounds(dom, L"mark", 0, 10));
	Check(CheckFieldValidity(dom, L"choice", true, true, TritonValidityValueMissing));
	Check(file->put_disabled(VARIANT_FALSE));
	Check(form->reset());
	Check(CheckValiditySnapshot(mode, dom, sink, false));
	SendMessageW(child, WM_PAINT, 0, 0);
	Check(CheckBoxBounds(dom, L"mark", 0, 10));
	VerifyShell(S_OK == field->GetValidity(&eligible, &reasons) && eligible && TritonValidityValueMissing == reasons);
	Check(authored->CopyAuthoredMarkup(&after, &saved));
	VerifyShell(!lstrcmpW(before, after) && !lstrcmpW(source, saved));
	VerifyShell(S_FALSE == persist->IsDirty() && !GetModuleHandleW(L"chakra.dll"));
	VerifyShell(S_OK == mode->queryCommandEnabled(CStackBSTR(L"Undo"), &eligible) && !eligible);
	VerifyShell(S_OK == mode->queryCommandEnabled(CStackBSTR(L"Redo"), &eligible) && !eligible);
	Check(loader->LoadHtml(SLP(L"<!doctype html><input>"), L"about:blank"));
	PumpHostEvents();
	eligible = VARIANT_TRUE;
	VerifyShell(FAILED(field->GetValidity(&eligible, &reasons)) && !eligible && !reasons);
	eligible = VARIANT_TRUE;
	VerifyShell(FAILED(commands->CheckControlValidity(&eligible)) && !eligible);
	eligible = VARIANT_TRUE;
	VerifyShell(FAILED(commands->ReportControlValidity(&eligible)) && !eligible);
	wprintf(L"PASS field commands identity, eligibility, grouped radios, novalidate, thread, lifetime and history\n");
	wprintf(L"PASS control validity reasons, CSS, silent reads, RequestSubmit, live state, reset and lifetime\n");

Cleanup:
	if(worker)
	{
		CloseHandle(worker);
	}
	return hr;
}

static HRESULT TestNativeDiscovery (IOleObject* control, HWND child)
{
	static const WCHAR html[] = L"<!doctype html><style id='css'>span{color:teal}</style>"
		L"<span class='match' id='outside'>Outside</span><div id='group'>"
		L"<span class='match' id='first' data-key='one'>First</span>"
		L"<div><span class='match' id='second' hidden>Second</span></div></div>"
		L"<input type='checkbox' id='box'><input id='field' value='abcdef'><textarea id='area'>abcdef</textarea>"
		L"<div id='holder'><span id='target'><i>old</i></span></div>"
		L"<form id='settings'><select id='list'><option id='one' selected>One</option>"
		L"<optgroup label='Active'><option id='two'>Two</option></optgroup>"
		L"<optgroup disabled><option id='three'>Three</option></optgroup><option>Four</option></select></form>"
		L"<div id='rows'><div>old</div></div>"
		L"<div id='panel'><button id='prior' type='button'>Before</button>"
		L"<div id='toolA'>First tool</div><div id='toolB' tabindex='-1'>Second tool</div>"
		L"<span tabindex='0' hidden>Hidden</span><input disabled tabindex='0'>"
		L"<button id='next' type='button'>After</button>"
		L"<dialog id='modal'><div tabindex='0' id='inside'>Inside</div></dialog></div>"
		L"<div hidden><div><div><div><div><div><div><div><div><div>"
		L"<div><div><div><div><div><div><div><div><div><div id='deep'>Deep"
		L"</div></div></div></div></div></div></div></div></div></div>"
		L"</div></div></div></div></div></div></div></div></div></div>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> document;
	TStackRef<IHTMLDocument2> mode;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IDocumentSelector> query;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<IElementSelector> group;
	TStackRef<IHTMLSelectElement> list;
	TStackRef<ITritonTextControl> range;
	TStackRef<ITritonElementMatcher> matcher;
	TStackRef<IHTMLElement2> focus;
	TStackRef<IHTMLElement> tool;
	TStackRef<IHTMLElement> found;
	CStackBSTR before;
	CStackBSTR source;
	CStackBSTR after;
	CStackBSTR saved;
	VARIANT_BOOL enabled;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(html), L"about:blank"));
	PumpHostEvents();
	Check(browser->get_Document(&document));
	Check(document.QueryInterface(&dom));
	Check(document.QueryInterface(&mode));
	Check(document.QueryInterface(&query));
	Check(document.QueryInterface(&authored));
	Check(document.QueryInterface(&persist));
	Check(authored->CopyAuthoredMarkup(&before, &source));
	Check(TestSelectors(dom, query));
	Check(TestHostRange(dom, L"field"));
	Check(TestHostRange(dom, L"area"));
	Check(TestLiteralEdits(dom));
	Check(TestSelectConfiguration(mode, dom, query));
	Check(TestDelegation(dom));
	Check(TestTabOrder(mode, dom, child));
	Check(FindField(dom, L"deep", &matcher));
	{
		CStackBSTR expensive(L".missing div div div div div div div div div div");
		VerifyShell(HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA) == matcher->Matches(expensive, &enabled) && !enabled);
		VerifyShell(HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA) == matcher->Closest(expensive, &found) && !found);
	}
	matcher.Release();
	Check(FindField(dom, L"box", &matcher));
	VerifyShell(S_OK == matcher->Matches(CStackBSTR(L"input:checked"), &enabled) && enabled);
	Check(FindField(dom, L"toolA", &tool));
	Check(tool.QueryInterface(&focus));
	wprintf(L"PASS matching limits, live checked state and empty failure results\n");
	Check(authored->CopyAuthoredMarkup(&after, &saved));
	VerifyShell(!lstrcmpW(before, after) && !lstrcmpW(source, saved));
	VerifyShell(S_FALSE == persist->IsDirty() && !GetModuleHandleW(L"chakra.dll"));
	VerifyShell(S_OK == mode->queryCommandEnabled(CStackBSTR(L"Undo"), &enabled) && !enabled);
	VerifyShell(S_OK == mode->queryCommandEnabled(CStackBSTR(L"Redo"), &enabled) && !enabled);
	Check(FindField(dom, L"group", &group));
	Check(FindField(dom, L"list", &list));
	VerifyShell(E_NOINTERFACE == list.QueryInterface(&range));
	Check(FindField(dom, L"field", &range));
	Check(loader->LoadHtml(SLP(L"<!doctype html><div id='group'></div>"), L"about:blank"));
	PumpHostEvents();
	VerifyShell(FAILED(group->querySelector(CStackBSTR(L"*"), &found)) && !found);
	VerifyShell(FAILED(range->setSelectionRange(0, 1, NULL)));
	short index;
	VerifyShell(FAILED(matcher->Matches(CStackBSTR(L"input"), &enabled)) && !enabled);
	VerifyShell(FAILED(matcher->Closest(CStackBSTR(L"body"), &found)) && !found);
	VerifyShell(FAILED(tool->contains(tool, &enabled)) && !enabled);
	VerifyShell(FAILED(focus->put_tabIndex(0)) && FAILED(focus->get_tabIndex(&index)));
	dom.Release();
	document.Release();
	Check(browser->get_Document(&document));
	Check(document.QueryInterface(&dom));
	Check(FindField(dom, L"group", &found));
	VerifyShell(S_OK == found->contains(tool, &enabled) && !enabled);
	VerifyShell(FAILED(list->put_length(3)) && FAILED(list->put_multiple(VARIANT_TRUE)));
	wprintf(L"PASS discovery and compatibility operations preserve authored state and reject obsolete bindings\n");

Cleanup:
	return hr;
}

static HRESULT TestNativeText (IOleObject* control, HWND child)
{
	static const WCHAR html[] = L"<!doctype html><style id='css'>div{color:teal}</style>"
		L"<button id='show'>Show</button><div id='output'><span id='old'>Before</span></div>"
		L"<form id='fields' name='original' method='get' action='/old' target='_blank'>"
		L"<input id='field' value='original'><input id='box' type='checkbox'>"
		L"<input id='checked' type='checkbox' checked><div id='destination'></div>"
		L"<textarea id='area' name='notes' disabled readonly>authored</textarea>"
		L"<fieldset disabled><button id='inherited'>Disabled</button></fieldset>"
		L"<select id='list'><option value='first' selected>A</option><option id='option' value='b'>B</option>"
		L"<option id='empty' value='c'>C</option></select></form>"
		L"<form id='locations'><button type='button' id='country'>Country</button>"
		L"<select id='cities'><option id='originalCity' selected>London</option>"
		L"<optgroup disabled label='Unavailable'><option id='grouped'>York</option></optgroup><option>Paris</option></select>"
		L"<select multiple id='multi'><option id='firstChoice' selected>One</option>"
		L"<option id='lastChoice' selected>Two</option></select></form>"
		L"<dialog id='prompt'><form id='dialogForm'><button type='submit'>OK</button></form></dialog>";
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> document;
	TStackRef<IHTMLDocument2> mode;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<IHTMLElement> button;
	TStackRef<IHTMLElement2> focus;
	TStackRef<ITritonElementEvents> events;
	TStackRef<CTextSink> sink;
	TStackRef<IHTMLFormElement> fields;
	TStackRef<IHTMLElement> old;
	TStackRef<ITritonElementEvents> removed;
	TStackRef<IHTMLElement> edited;
	CStackBSTR undo(L"Undo");
	CStackBSTR redo(L"Redo");
	VARIANT_BOOL enabled;
	VARIANT empty = {0};
	CStackBSTR oldId(L"old");
	CStackBSTR buttonId(L"show");
	CStackBSTR outputId(L"output");
	CStackBSTR styleId(L"css");
	CStackBSTR design;
	CStackBSTR before;
	CStackBSTR source;
	CStackBSTR after;
	CStackBSTR saved;
	CStackBSTR text;
	MSG msg;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&browser));
	Check(loader->LoadHtml(SLP(html), L"about:blank"));
	while(PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
	{
		DispatchMessageW(&msg);
	}
	Check(browser->get_Document(&document));
	VerifyShell(document);
	Check(document.QueryInterface(&dom));
	Check(document.QueryInterface(&mode));
	Check(document.QueryInterface(&authored));
	Check(document.QueryInterface(&persist));
	Check(authored->CopyAuthoredMarkup(&before, &source));
	Check(dom->getElementById(buttonId, &button));
	VerifyShell(button);
	Check(button.QueryInterface(&focus));
	Check(button.QueryInterface(&events));
	sink.Attach(__new CTextSink);
	CheckAlloc(sink);
	Check(dom->getElementById(outputId, &sink->output));
	Check(dom->getElementById(styleId, &sink->style));
	VerifyShell(sink->output && sink->style);
	Check(dom->getElementById(oldId, &old));
	VerifyShell(old);
	Check(old.QueryInterface(&removed));
	Check(TestFormOverrides(dom, true, false));
	Check(removed->AddEventListener(TritonEventClick, sink, 0));
	Check(events->AddEventListener(TritonEventClick, sink, 0));
	Check(focus->focus());
	for(UINT i = 1; i <= 2; ++i)
	{
		EditorKeyTrace trace;
		Check(PressEditorKey(child, VK_RETURN, false, false, &trace));
		VerifyShell(0 == trace.beforeDown && 0 == trace.beforeChar);
		VerifyShell(i == sink->calls && S_OK == sink->result);
		Check(TestFormOverrides(dom, false, false));
		text.Clear();
		Check(sink->output->get_innerText(&text));
		VerifyShell(1 == i ? !lstrcmpW(text, L"<b>Zo\xeb & Co.</b>") : !SysStringLen(text));
		VerifyShell(S_OK == sink->output->put_innerText(buttonId));
		text.Clear();
		Check(sink->output->get_innerText(&text));
		VerifyShell(!lstrcmpW(text, buttonId));
		Check(TestFormOverrides(dom, false, false));
		VerifyShell(S_FALSE == persist->IsDirty());
	}
	Check(FindField(dom, L"fields", &fields));
	Check(fields->reset());
	Check(TestFormOverrides(dom, false, true));
	Check(TestFormProperties(dom, sink->output));
	Check(TestChoiceEdits(mode, dom, sink->output));
	Check(TestDetachedChoices(mode, sink->output));
	Check(TestChoiceLimit(mode, sink->output));
	VerifyShell(S_FALSE == persist->IsDirty());
	wprintf(L"PASS form overrides, option values, selection, fieldset inheritance and reset after live edits\n");
	VerifyShell(S_OK == events->RemoveEventListener(TritonEventClick, sink, 0));
	VerifyShell(S_FALSE == removed->RemoveEventListener(TritonEventClick, sink, 0));
	text.Clear();
	Check(old->get_innerText(&text));
	VerifyShell(!lstrcmpW(text, L"Before"));
	Check(authored->CopyAuthoredMarkup(&after, &saved));
	VerifyShell(!lstrcmpW(before, after) && !lstrcmpW(source, saved));
	Check(mode->get_designMode(&design));
	VerifyShell(!lstrcmpiW(design, L"Off") && !GetModuleHandleW(L"chakra.dll"));
	VerifyShell(S_OK == mode->queryCommandEnabled(undo, &enabled) && !enabled);
	VerifyShell(S_OK == mode->queryCommandEnabled(redo, &enabled) && !enabled);
	wprintf(L"PASS native innerText inside and outside events, literal text, clearing and clean authored state\n");

	// Entering the editor restores the original source. The same setter now
	// creates an authored change with a real undo record.
	Check(mode->put_designMode(CStackBSTR(L"On")));
	{
		TStackRef<IHTMLSelectElement> restored;
		TStackRef<IHTMLOptionElement> original;
		LONG length;
		Check(FindField(dom, L"cities", &restored));
		Check(FindField(dom, L"originalCity", &original));
		VerifyShell(S_OK == restored->get_length(&length) && 3 == length);
		VerifyShell(E_ACCESSDENIED == restored->remove(0));
		VerifyShell(E_ACCESSDENIED == original->put_text(NULL));
	}
	Check(FindField(dom, L"output", &edited));
	text.Clear();
	Check(edited->get_innerText(&text));
	VerifyShell(!lstrcmpW(text, L"Before"));
	VerifyShell(S_OK == mode->queryCommandEnabled(undo, &enabled) && !enabled);
	Check(edited->put_innerText(buttonId));
	VerifyShell(S_OK == persist->IsDirty());
	VerifyShell(S_OK == mode->queryCommandEnabled(undo, &enabled) && enabled);
	VerifyShell(S_OK == mode->execCommand(undo, VARIANT_FALSE, empty, &enabled) && enabled);
	edited.Release();
	Check(FindField(dom, L"output", &edited));
	text.Clear();
	Check(edited->get_innerText(&text));
	VerifyShell(!lstrcmpW(text, L"Before"));
	Check(mode->put_designMode(CStackBSTR(L"Off")));
	wprintf(L"PASS Design mode restores authored text, records edits and supports undo\n");

Cleanup:
	return hr;
}

class CTextLoadEvents : public CBrowserSink
{
public:
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLElement> output;
	HRESULT interactive;

	CTextLoadEvents () : interactive(E_PENDING)
	{
	}

	IFACEMETHODIMP Invoke (DISPID id, REFIID, LCID, WORD, DISPPARAMS* args, VARIANT*, EXCEPINFO*, UINT*)
	{
		HRESULT hr = S_OK;
		TStackRef<IWebBrowser2> browser;
		TStackRef<IDispatch> dispatch;
		TStackRef<IHTMLDocument3> dom;
		CStackBSTR ready(L"Ready");
		if(DISPID_NAVIGATECOMPLETE2 == id)
		{
			VerifyShell(args && args->cArgs == 2 && VT_DISPATCH == args->rgvarg[1].vt);
			Check(args->rgvarg[1].pdispVal->QueryInterface(&browser));
			Check(browser->get_Document(&dispatch));
			VerifyShell(dispatch);
			document.Release();
			output.Release();
			Check(dispatch.QueryInterface(&document));
			Check(dispatch.QueryInterface(&dom));
			Check(FindField(dom, L"status", &output));
			interactive = output->put_innerText(ready);
		}
		else if(DISPID_DOCUMENTCOMPLETE == id && output)
		{
			m_hrCallback = output->put_innerText(ready);
		}

	Cleanup:
		return hr;
	}
};

static DWORD WINAPI WrongThreadText (void* data)
{
	return static_cast<IHTMLElement*>(data)->put_innerText(NULL);
}

static HRESULT TestApplicationText (HWND parent, IHTMLDocument2* document, IHTMLElement* output)
{
	HRESULT hr;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<ITritonScriptSession> session;
	TStackRef<IHTMLDocument3> dom;
	TStackRef<IHTMLElement> style;
	TritonScriptStatus status;
	CStackBSTR before;
	CStackBSTR source;
	CStackBSTR after;
	CStackBSTR saved;
	CStackBSTR literal(L"<b>Done & ready</b>");
	CStackBSTR position(L"beforeend");
	CStackBSTR tooLarge;
	OLECHAR name[] = L"innerText";
	LPOLESTR names[] = {name};
	DISPID property;
	DISPID put = DISPID_PROPERTYPUT;
	VARIANT argument = {VT_BSTR};
	DISPPARAMS args = {&argument, &put, 1, 1};
	CStackBSTR read;
	MSG msg;
	DWORD result;
	HANDLE worker = NULL;
	const UINT messages[] = {WM_TIMER, WM_COMMAND, WM_APP};
	Check(document->QueryInterface(&persist));
	Check(document->QueryInterface(&authored));
	Check(document->QueryInterface(&session));
	Check(document->QueryInterface(&dom));
	Check(FindField(dom, L"style", &style));
	Check(authored->CopyAuthoredMarkup(&before, &source));
	VerifyShell(before && wcsstr(before, L"Pending") && !wcsstr(before, L"Ready"));
	VerifyShell(S_OK == output->get_innerText(&read) && !lstrcmpW(read, L"Ready"));
	VerifyShell(E_ACCESSDENIED == output->put_innerHTML(literal));
	VerifyShell(E_ACCESSDENIED == output->put_outerHTML(literal));
	VerifyShell(S_OK == output->insertAdjacentText(position, literal));
	VerifyShell(S_OK == output->put_className(literal));
	VARIANT_BOOL removed;
	VerifyShell(S_OK == output->removeAttribute(CStackBSTR(L"class"), 0, &removed) && removed);
	VerifyShell(E_ACCESSDENIED == output->removeAttribute(CStackBSTR(L"onclick"), 0, &removed));
	VerifyShell(E_ACCESSDENIED == style->put_innerText(literal));
	Check(output->GetIDsOfNames(IID_NULL, names, 1, LOCALE_USER_DEFAULT, &property));
	argument.bstrVal = literal;
	VerifyShell(S_OK == output->Invoke(property, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYPUT, &args, NULL, NULL, NULL));
	tooLarge.Attach(SysAllocStringLen(NULL, 8 * 1024 * 1024 + 1));
	CheckAlloc(tooLarge);
	VerifyShell(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) == output->put_innerText(tooLarge));
	tooLarge.Clear();
	read.Clear();
	Check(output->get_innerText(&read));
	VerifyShell(!lstrcmpW(read, literal));
	worker = CreateThread(NULL, 0, WrongThreadText, output, 0, NULL);
	CheckIfGetLastError(!worker);
	VerifyShell(WAIT_OBJECT_0 == WaitForSingleObject(worker, INFINITE));
	VerifyShell(GetExitCodeThread(worker, &result) && (HRESULT)result == RPC_E_WRONG_THREAD);
	for(UINT i = 0; i < ARRAYSIZE(messages); ++i)
	{
		VerifyShell(PostMessageW(parent, messages[i], 0, 0));
		VerifyShell(PeekMessageW(&msg, parent, messages[i], messages[i], PM_REMOVE));
		VerifyShell(S_OK == output->put_innerText(WM_COMMAND == msg.message ? NULL : (BSTR)literal));
		read.Clear();
		Check(output->get_innerText(&read));
		VerifyShell(WM_COMMAND == msg.message ? !SysStringLen(read) : !lstrcmpW(read, literal));
	}
	Check(authored->CopyAuthoredMarkup(&after, &saved));
	VerifyShell(!lstrcmpW(before, after) && !lstrcmpW(source, saved));
	VerifyShell(S_FALSE == persist->IsDirty());
	Check(session->ReadScriptStatus(&status));
	VerifyShell(!status.load && !status.scripts && !GetModuleHandleW(L"chakra.dll"));
	wprintf(L"PASS direct DocumentComplete, Automation, timer, command and posted text, STA, size and script restrictions\n");

Cleanup:
	if(worker)
	{
		CloseHandle(worker);
	}
	return hr;
}

static HRESULT TestTextLifetime (IOleObject* object)
{
	static const WCHAR html[] = L"<!doctype html><style id='style'>output{color:teal}</style>"
		L"<output id='status'>Pending</output><script>document.body.textContent='script'</script>";
	HRESULT hr;
	HRESULT duringChange;
	TStackRef<CTestSite> site;
	TStackRef<CTextLoadEvents> events;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<ITritonDocumentLifecycle> lifecycle;
	TStackRef<IConnectionPointContainer> container;
	TStackRef<IConnectionPoint> point;
	TStackRef<IHTMLElement> previous;
	TStackRef<IHTMLDocument2> original;
	DWORD cookie = 0;
	MSG msg;
	HWND parent = CreateWindowExW(0, L"STATIC", NULL, WS_POPUP, 0, 0, 320, 240, NULL, NULL, GetModuleHandleW(NULL), NULL);
	CheckIfGetLastError(!parent);
	site.Attach(__new CTestSite(parent));
	CheckAlloc(site);
	events.Attach(__new CTextLoadEvents);
	CheckAlloc(events);
	Check(object->SetClientSite(site.StaticCast<IOleClientSite>()));
	Check(object->DoVerb(OLEIVERB_UIACTIVATE, NULL, NULL, 0, NULL, NULL));
	Check(object->QueryInterface(&loader));
	Check(object->QueryInterface(&lifecycle));
	Check(object->QueryInterface(&container));
	Check(container->FindConnectionPoint(DIID_DWebBrowserEvents2, &point));
	Check(point->Advise(events.StaticCast<IDispatch>(), &cookie));
	for(UINT i = 0; i < 3; ++i)
	{
		events->interactive = E_PENDING;
		events->m_hrCallback = E_PENDING;
		previous.Set(events->output);
		if(1 == i)
		{
			// Reload through persistence to reuse the document COM identity.
			TStackRef<IPersistStreamInit> persist;
			TStackRef<IStream> stream;
			LARGE_INTEGER start = {0};
			original.Set(events->document);
			Check(original.QueryInterface(&persist));
			Check(CreateStreamOnHGlobal(NULL, TRUE, &stream));
			Check(persist->Save(stream, FALSE));
			Check(stream->Seek(start, STREAM_SEEK_SET, NULL));
			Check(persist->Load(stream));
		}
		else
		{
			Check(loader->LoadHtml(SLP(html), L"about:blank"));
		}
		if(previous)
		{
			VerifyShell(FAILED(previous->put_innerText(NULL)));
		}
		while(PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
		{
			DispatchMessageW(&msg);
		}
		VerifyShell(E_ACCESSDENIED == events->interactive && S_OK == events->m_hrCallback);
		if(!i)
		{
			Check(TestApplicationText(parent, events->document, events->output));
		}
		else
		{
			VerifyShell(FAILED(previous->put_innerText(NULL)));
			VerifyShell((1 == i) == (original == static_cast<IHTMLDocument2*>(events->document)));
		}
	}
	Check(lifecycle->BeginModeChange());
	duringChange = events->output->put_innerText(NULL);
	lifecycle->EndModeChange();
	VerifyShell(E_ACCESSDENIED == duringChange);
	VerifyShell(S_OK == events->output->put_innerText(NULL));
	Check(point->Unadvise(cookie));
	cookie = 0;
	Check(object->Close(OLECLOSE_NOSAVE));
	VerifyShell(FAILED(events->output->put_innerText(NULL)));
	wprintf(L"PASS native text follows document readiness, reload, navigation, mode transitions and close\n");

Cleanup:
	if(cookie)
	{
		point->Unadvise(cookie);
	}
	object->Close(OLECLOSE_NOSAVE);
	if(parent)
	{
		DestroyWindow(parent);
	}
	return hr;
}

static HRESULT TestHostContextMenu (IOleObject* control, CTestSite* site)
{
	HRESULT hr;
	TStackRef<ITritonDocumentLoader> loader;
	TStackRef<IOleWindow> window;
	HWND browser = NULL;
	UINT_PTR timer = 0;
	MSG msg;
	Check(control->QueryInterface(&loader));
	Check(control->QueryInterface(&window));
	Check(window->GetWindow(&browser));
	Check(loader->LoadHtml(SLP(L"<!doctype html><p>Native context menu</p>"), L"about:blank"));
	while(PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
	{
		DispatchMessageW(&msg);
	}
	timer = SetTimer(browser, 1, 1000, CancelContextMenu);
	CheckIfGetLastError(!timer);
	SendMessageW(browser, WM_CONTEXTMENU, reinterpret_cast<WPARAM>(browser), MAKELPARAM(-1, -1));
	VerifyShell(1 == site->m_cContextMenus && site->m_fContextValid && IsWindow(browser));
	site->m_pCloseOnContextMenu = control;
	SendMessageW(browser, WM_CONTEXTMENU, reinterpret_cast<WPARAM>(browser), MAKELPARAM(-1, -1));
	VerifyShell(2 == site->m_cContextMenus && site->m_fContextValid && !IsWindow(browser));
	wprintf(L"PASS OLE host can replace the context menu and close the control from its callback\n");
	hr = S_OK;

Cleanup:
	site->m_pCloseOnContextMenu = NULL;
	if(timer && IsWindow(browser))
	{
		KillTimer(browser, timer);
	}
	return hr;
}

#include "../Editing/EditorBreaks.inl"

static HRESULT TestAcceleratorEditing (IOleObject* object, IOleInPlaceActiveObject* active, CTestSite* site, HWND child)
{
	HRESULT hr;
	TStackRef<IWebBrowser2> browser;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLElement> body;
	TStackRef<IHTMLSelectionObject> selection;
	TStackRef<IDispatch> rangeDispatch;
	TStackRef<IHTMLTxtRange> range;
	CStackBSTR url(L"about:blank");
	CStackBSTR designMode(L"On");
	CStackBSTR content(L"ABC");
	CStackBSTR actual;
	MSG key = {0};
	DWORD start;
	UINT callbacks = site->m_cAccelerators;
	Check(object->QueryInterface(&browser));
	Check(browser->Navigate(url, NULL, NULL, NULL, NULL));
	start = GetTickCount();
	while(FAILED(browser->get_Document(&dispatch)) || !dispatch)
	{
		CheckIf(GetTickCount() - start >= 5000, HRESULT_FROM_WIN32(ERROR_TIMEOUT));
		MSG message;
		if(PeekMessageW(&message, NULL, 0, 0, PM_REMOVE))
		{
			DispatchMessageW(&message);
		}
		else
		{
			MsgWaitForMultipleObjects(0, NULL, FALSE, 10, QS_ALLINPUT);
		}
	}
	Check(dispatch.QueryInterface(&document));
	Check(document->put_designMode(designMode));
	Check(document->get_body(&body));
	Check(body->put_innerText(content));
	Check(document->get_selection(&selection));
	Check(selection->createRange(&rangeDispatch));
	Check(rangeDispatch.QueryInterface(&range));
	Check(range->moveToElementText(body));
	Check(range->collapse(VARIANT_TRUE));
	Check(range->select());
	key.hwnd = child;
	key.message = WM_KEYDOWN;
	key.wParam = VK_DELETE;
	site->m_hrAccelerator = S_OK;
	VerifyShell(S_OK == active->TranslateAccelerator(&key));
	Check(body->get_innerText(&actual));
	VerifyShell(0 == lstrcmpW(actual, L"ABC"));
	site->m_hrAccelerator = S_FALSE;
	VerifyShell(S_FALSE == active->TranslateAccelerator(&key));
	DispatchMessageW(&key);
	actual.Clear();
	Check(body->get_innerText(&actual));
	VerifyShell(0 == lstrcmpW(actual, L"BC") && callbacks + 2 == site->m_cAccelerators);
	wprintf(L"PASS host consumes Delete or lets the editor remove exactly one character\n");
	Check(TestEditorBreaks(document, body, child));

Cleanup:
	return hr;
}

static HRESULT TestFocusedActivation (IOleObject* object, bool triton)
{
	HRESULT hr;
	TStackRef<CTestSite> site;
	TStackRef<IOleInPlaceObject> inPlace;
	TStackRef<IOleInPlaceActiveObject> active;
	HWND window = NULL;
	HWND child = NULL;
	HWND retrieved = NULL;
	RECT border = {7, 9, 194, 160};
	MSG key = {0};
	HRESULT handled;
	HRESULT declined;
	HRESULT resize;
	HRESULT inactiveResize;
	HRESULT closedResize;
	UINT acceleratorCount;
	window = CreateWindowExW(0, L"STATIC", NULL, WS_POPUP, 0, 0, 320, 240, NULL, NULL, GetModuleHandleW(NULL), NULL);
	VerifyShell(window);
	site.Attach(__new CTestSite(window));
	CheckAlloc(site);
	site->m_fSupplyFrame = true;
	Check(object->SetClientSite(site.StaticCast<IOleClientSite>()));
	Check(object->QueryInterface(&inPlace));
	Check(object->QueryInterface(&active));
	Check(object->DoVerb(OLEIVERB_UIACTIVATE, NULL, site.StaticCast<IOleClientSite>(), 0, window, NULL));
	Check(active->GetWindow(&child));
	VerifyShell(child && IsChild(window, child));
	key.hwnd = child;
	key.message = WM_KEYDOWN;
	key.wParam = VK_F8;
	site->m_hrAccelerator = S_OK;
	handled = active->TranslateAccelerator(&key);
	site->m_hrAccelerator = S_FALSE;
	declined = active->TranslateAccelerator(&key);
	resize = active->ResizeBorder(&border, site.StaticCast<IOleInPlaceFrame>(), TRUE);
	if(triton)
	{
		VerifyShell(S_OK == handled && S_FALSE == declined && 2 == site->m_cAccelerators);
		VerifyShell(S_OK == resize && 1 == site->m_cResizeBorder && EqualRect(&site->m_border, &border) && site->m_borderFrame);
		key.hwnd = window;
		VerifyShell(S_FALSE == active->TranslateAccelerator(&key) && 2 == site->m_cAccelerators);
		key.hwnd = child;
		Check(TestAcceleratorEditing(object, active, site, child));
	}
	acceleratorCount = site->m_cAccelerators;
	Check(inPlace->UIDeactivate());
	Check(inPlace->UIDeactivate());
	inactiveResize = active->ResizeBorder(&border, site.StaticCast<IOleInPlaceFrame>(), FALSE);
	if(triton)
	{
		VerifyShell(S_FALSE == active->TranslateAccelerator(&key) && acceleratorCount == site->m_cAccelerators);
		VerifyShell(S_OK == active->GetWindow(&retrieved) && retrieved == child);
		VerifyShell(!IsChild(child, GetFocus()) && GetFocus() != child);
		VerifyShell(S_OK == inactiveResize && 2 == site->m_cResizeBorder && !site->m_borderFrame);
	}
	Check(inPlace->InPlaceDeactivate());
	Check(inPlace->InPlaceDeactivate());
	Check(object->Close(OLECLOSE_NOSAVE));
	closedResize = active->ResizeBorder(&border, site.StaticCast<IOleInPlaceFrame>(), TRUE);
	if(triton)
	{
		VerifyShell(!IsWindow(child));
		VerifyShell(OLE_E_NOT_INPLACEACTIVE == active->GetWindow(&retrieved) && !retrieved);
		VerifyShell(S_FALSE == active->TranslateAccelerator(&key));
		VerifyShell(S_OK == closedResize && 2 == site->m_cResizeBorder);
	}
	wprintf(L"Activation trace %hs; accelerator handled=%08lx declined=%08lx calls=%u; ResizeBorder=%08lx/%08lx/%08lx calls=%u\n",
		site->m_activationTrace, handled, declined, site->m_cAccelerators, resize, inactiveResize, closedResize, site->m_cResizeBorder);
	VerifyShell(0 == lstrcmpA("IUAaui", site->m_activationTrace));
	wprintf(L"PASS direct activation, frame registration, accelerator routing, border arguments and repeated deactivation\n");

Cleanup:
	object->Close(OLECLOSE_NOSAVE);
	if(window)
	{
		DestroyWindow(window);
	}
	return hr;
}

#include "../NativeEvents/NativeHost.inl"

static HRESULT TestShell (PCWSTR pcwzDLL, PCWSTR pcwzFixture)
{
	HRESULT hr;
	HMODULE hModule = NULL;
	PFNGETTRITONCONTROLFACTORY pfnFactory;
	TStackRef<IClassFactory> srFactory;
	TStackRef<IOleObject> srObject;
	TStackRef<IOleInPlaceObject> srInPlace;
	TStackRef<IOleWindow> srWindow;
	TStackRef<IUnknown> srObjectIdentity;
	TStackRef<IUnknown> srWindowIdentity;
	TStackRef<IOleInPlaceActiveObject> srActive;
	TStackRef<IUnknown> srActiveIdentity;
	TStackRef<CTestSite> srSite;
	TStackRef<IOleClientSite> srClientSite;
	IClassFactory* pRejectedFactory;
	PVOID pvRejected;
	HWND hwndParent = NULL;
	HWND hwndChild = NULL;
	HWND hwndCheck;
	HRGN hRegion = NULL;
	MSG key = {0};
	RECT rcPosition = {8, 10, 136, 92};
	RECT rcClip = {20, 22, 120, 80};
	RECT rcExpected = {12, 12, 112, 70};
	RECT rcActual;

	hModule = LoadLibraryExW(pcwzDLL, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
	VerifyShell(NULL != hModule);
	VerifyShell(TGetFunction(hModule, "GetTritonControlFactory", &pfnFactory) == S_OK);
	VerifyShell(GetProcAddress(hModule, MAKEINTRESOURCEA(18)) == reinterpret_cast<FARPROC>(pfnFactory));
	VerifyShell(pfnFactory(TRITON_CONTROL_ABI_V3, NULL) == E_POINTER);
	pRejectedFactory = reinterpret_cast<IClassFactory*>(1);
	VerifyShell(pfnFactory(1, &pRejectedFactory) == HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH));
	VerifyShell(!pRejectedFactory);
	pRejectedFactory = reinterpret_cast<IClassFactory*>(1);
	VerifyShell(pfnFactory(2, &pRejectedFactory) == HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH));
	VerifyShell(!pRejectedFactory);
	VerifyShell(pfnFactory(TRITON_CONTROL_ABI_V3 + 1, &pRejectedFactory) == HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH));
	VerifyShell(NULL == pRejectedFactory);
	VerifyShell(pfnFactory(TRITON_CONTROL_ABI_V3, &srFactory) == S_OK);
	VerifyShell(FreeLibrary(hModule));
	VerifyShell(hModule == GetModuleHandleW(L"Triton.dll"));
	hModule = NULL;
	if(pcwzFixture && !lstrcmpW(pcwzFixture, L"--script-interop"))
	{
		NativeEvents::Run(srFactory, true);
		return S_OK;
	}
	VerifyShell(srFactory->LockServer(TRUE) == S_OK);
	VerifyShell(srFactory->LockServer(FALSE) == S_OK);

	pvRejected = reinterpret_cast<PVOID>(1);
	VerifyShell(srFactory->CreateInstance(static_cast<IClassFactory*>(srFactory), IID_IOleObject, &pvRejected) == CLASS_E_NOAGGREGATION);
	VerifyShell(NULL == pvRejected);
	pvRejected = reinterpret_cast<PVOID>(1);
	VerifyShell(srFactory->CreateInstance(NULL, IID_IClassFactory, &pvRejected) == E_NOINTERFACE);
	VerifyShell(NULL == pvRejected);
	VerifyShell(srFactory->CreateInstance(NULL, IID_IOleObject, reinterpret_cast<PVOID*>(&srObject)) == S_OK);
	VerifyShell(srObject.QueryInterface(&srInPlace) == S_OK);
	VerifyShell(srInPlace.QueryInterface(&srWindow) == S_OK);
	VerifyShell(srObject.QueryInterface(&srObjectIdentity) == S_OK);
	VerifyShell(srWindow.QueryInterface(&srWindowIdentity) == S_OK);
	VerifyShell(static_cast<IUnknown*>(srObjectIdentity) == static_cast<IUnknown*>(srWindowIdentity));
	VerifyShell(srObject.QueryInterface(&srActive) == S_OK);
	VerifyShell(srActive.QueryInterface(&srActiveIdentity) == S_OK);
	VerifyShell(static_cast<IUnknown*>(srObjectIdentity) == static_cast<IUnknown*>(srActiveIdentity));
	VerifyShell(srActive->GetWindow(&hwndCheck) == OLE_E_NOT_INPLACEACTIVE && NULL == hwndCheck);
	VerifyShell(srObject->DoVerb(OLEIVERB_INPLACEACTIVATE, NULL, NULL, 0, NULL, NULL) == OLE_E_NOCONNECTION);

	hwndParent = CreateWindowExW(0, L"STATIC", NULL, WS_POPUP, 0, 0, 320, 240, NULL, NULL, GetModuleHandleW(NULL), NULL);
	VerifyShell(NULL != hwndParent);
	srSite.Attach(__new CTestSite(hwndParent));
	VerifyShell(srSite);
	VerifyShell(srObject->SetClientSite(srSite.StaticCast<IOleClientSite>()) == S_OK);

	srSite->m_hrCanActivate = S_FALSE;
	VerifyShell(srObject->DoVerb(OLEIVERB_INPLACEACTIVATE, NULL, NULL, 0, NULL, NULL) == OLE_E_NOT_INPLACEACTIVE);
	VerifyShell(0 == srSite->m_cInPlaceActivate);
	srSite->m_hrCanActivate = S_OK;
	srSite->m_hrContext = E_FAIL;
	VerifyShell(srObject->DoVerb(OLEIVERB_INPLACEACTIVATE, NULL, NULL, 0, NULL, NULL) == E_FAIL);
	VerifyShell(1 == srSite->m_cInPlaceActivate && 1 == srSite->m_cInPlaceDeactivate);
	srSite->m_hrContext = S_OK;
	srSite->m_hrShow = E_ABORT;
	VerifyShell(srObject->DoVerb(OLEIVERB_INPLACEACTIVATE, NULL, NULL, 0, NULL, NULL) == E_ABORT);
	VerifyShell(2 == srSite->m_cInPlaceActivate && 2 == srSite->m_cInPlaceDeactivate);
	VerifyShell(NULL == GetWindow(hwndParent, GW_CHILD));
	srSite->m_hrShow = S_OK;

	VerifyShell(srObject->DoVerb(OLEIVERB_INPLACEACTIVATE, NULL, NULL, 0, NULL, NULL) == S_OK);
	VerifyShell(srWindow->GetWindow(&hwndChild) == S_OK && GetParent(hwndChild) == hwndParent);
	VerifyShell(srInPlace->SetObjectRects(&rcPosition, &rcClip) == S_OK);
	VerifyShell(GetClientRect(hwndChild, &rcActual) && rcActual.right == 128 && rcActual.bottom == 82);
	hRegion = CreateRectRgn(0, 0, 0, 0);
	VerifyShell(NULL != hRegion);
	VerifyShell(SIMPLEREGION == GetWindowRgn(hwndChild, hRegion));
	VerifyShell(SIMPLEREGION == GetRgnBox(hRegion, &rcActual) && EqualRect(&rcExpected, &rcActual));
	VerifyShell(srInPlace->SetObjectRects(&rcPosition, &rcPosition) == S_OK);
	VerifyShell(ERROR == GetWindowRgn(hwndChild, hRegion));
	srSite->m_hrUIActivate = E_ABORT;
	VerifyShell(srObject->DoVerb(OLEIVERB_UIACTIVATE, NULL, NULL, 0, NULL, NULL) == E_ABORT);
	VerifyShell(0 == srSite->m_cUIActivate && IsWindow(hwndChild));
	srSite->m_hrUIActivate = S_OK;
	SendMessageW(hwndChild, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(32, 24));
	VerifyShell(1 == srSite->m_cUIActivate && hwndChild == GetFocus());
	VerifyShell(srActive->GetWindow(&hwndCheck) == S_OK && hwndCheck == hwndChild);
	key.hwnd = hwndChild;
	key.message = WM_KEYDOWN;
	key.wParam = VK_F8;
	VerifyShell(srActive->TranslateAccelerator(&key) == S_FALSE);
	VerifyShell(srActive->OnFrameWindowActivate(TRUE) == S_OK);
	VerifyShell(srActive->OnDocWindowActivate(TRUE) == S_OK);
	VerifyShell(srActive->EnableModeless(TRUE) == S_OK);
	wprintf(L"PASS active OLE object identity, window and site notifications\n");
	VerifyShell(srObject->DoVerb(OLEIVERB_HIDE, NULL, NULL, 0, NULL, NULL) == S_OK);
	VerifyShell(1 == srSite->m_cUIDeactivate && !(GetWindowLongPtrW(hwndChild, GWL_STYLE) & WS_VISIBLE));
	VerifyShell(srObject->DoVerb(OLEIVERB_SHOW, NULL, NULL, 0, NULL, NULL) == S_OK);
	VerifyShell(GetWindowLongPtrW(hwndChild, GWL_STYLE) & WS_VISIBLE);
	VerifyShell(3 == srSite->m_cInPlaceActivate);
	VerifyShell(TestBrowser(srObject, hwndChild) == S_OK);
	VerifyShell(srObject->Close(OLECLOSE_NOSAVE) == S_OK);
	VerifyShell(!IsWindow(hwndChild) && 3 == srSite->m_cInPlaceDeactivate);
	VerifyShell(srObject->GetClientSite(&srClientSite) == S_OK && !srClientSite);
	VerifyShell(srObject->Close(OLECLOSE_NOSAVE) == S_OK);

	VerifyShell(srObject->DoVerb(OLEIVERB_INPLACEACTIVATE, NULL, srSite.StaticCast<IOleClientSite>(), 0, NULL, NULL) == S_OK);
	VerifyShell(srObject->DoVerb(OLEIVERB_UIACTIVATE, NULL, NULL, 0, NULL, NULL) == S_OK);
	Check(srWindow->GetWindow(&hwndChild));
	Check(TestResizeLifetime(srObject, hwndChild));
	Check(TestClippedEventLifetime(srObject, hwndChild, TritonEventClippedBoundsChange));
	Check(TestClippedEventLifetime(srObject, hwndChild, TritonEventClippedFragmentsChange));
	Check(TestScrollEventLifetime(srObject, hwndChild));
	Check(TestWindowScrolling(srObject, hwndChild));
	Check(TestNearestScroll(srObject, hwndChild));
	Check(TestFieldSelectionEvents(srObject, hwndChild));
	Check(TestReplaceSelection(srObject));
	Check(TestClippedClientRect(srObject, hwndChild));
	Check(TestElementPress(srObject, hwndChild));
	Check(TestPointerMotion(srObject, hwndChild, false));
	Check(TestPointerMotion(srObject, hwndChild, true));
	Check(TestDoubleClick(srObject, hwndChild));
	Check(TestDocumentEvents(srObject, hwndChild));
	Check(TestBodyKeys(srObject, hwndChild));
	Check(TestNativeStyle(srObject));
	Check(TestAttributeNames(srObject));
	Check(TestFragmentQueries(srObject));
	Check(TestFragmentEdits(srObject));
	Check(TestFragmentStyles(srObject));
	Check(TestFragmentPlacement(srObject));
	Check(TestCustomValidity(srObject, hwndChild));
	Check(TestSelectSize(srObject, hwndChild));
	Check(TestOptionGroups(srObject, hwndChild));
	Check(TestOptionLabels(srObject));
	Check(TestValidationMessages(srObject, hwndChild));
	Check(TestSubmittedEntries(srObject));
	Check(TestNativeSnapshots(srObject));
	Check(TestNativeConstraints(srObject, hwndChild));
	Check(TestDetailsState(srObject, hwndChild));
	Check(TestNativeValidity(srObject, hwndChild));
	Check(TestNativeDiscovery(srObject, hwndChild));
	Check(TestNativeUI(srObject, hwndChild));
	Check(TestNativeText(srObject, hwndChild));
	Check(TestAutoMargins(srObject, srInPlace, hwndChild));
	VerifyShell(DestroyWindow(hwndParent));
	hwndParent = NULL;
	VerifyShell(srInPlace->GetWindow(&hwndCheck) == OLE_E_NOT_INPLACEACTIVE && NULL == hwndCheck);
	VerifyShell(4 == srSite->m_cInPlaceDeactivate && 2 == srSite->m_cUIDeactivate);
	VerifyShell(srObject->Close(OLECLOSE_NOSAVE) == S_OK);
	VerifyShell(4 == srSite->m_cInPlaceDeactivate);
	Check(TestTextLifetime(srObject));
	NativeEvents::Run(srFactory, false);
	if(pcwzFixture)
	{
		TStackRef<IOleObject> srDocumentControl;
		TStackRef<CTestSite> srDocumentSite;
		hwndParent = CreateWindowExW(0, L"STATIC", NULL, WS_POPUP, 0, 0, 320, 240, NULL, NULL, GetModuleHandleW(NULL), NULL);
		VerifyShell(NULL != hwndParent);
		srDocumentSite.Attach(__new CTestSite(hwndParent));
		VerifyShell(srDocumentSite);
		VerifyShell(srFactory->CreateInstance(NULL, IID_IOleObject, reinterpret_cast<PVOID*>(&srDocumentControl)) == S_OK);
		VerifyShell(srDocumentControl->SetClientSite(srDocumentSite.StaticCast<IOleClientSite>()) == S_OK);
		VerifyShell(srDocumentControl->DoVerb(OLEIVERB_INPLACEACTIVATE, NULL, NULL, 0, NULL, NULL) == S_OK);
		hr = TestDocumentLoading(srDocumentControl, pcwzFixture);
		srDocumentControl->Close(OLECLOSE_NOSAVE);
		Check(hr);
		Check(srDocumentControl->SetClientSite(srDocumentSite.StaticCast<IOleClientSite>()));
		Check(srDocumentControl->DoVerb(OLEIVERB_INPLACEACTIVATE, NULL, NULL, 0, NULL, NULL));
		Check(TestHostContextMenu(srDocumentControl, srDocumentSite));
	}
	VerifyShell(!GetModuleHandleW(L"mshtml.dll"));
	VerifyShell(GetModuleHandleW(L"urlmon.dll") && !GetModuleHandleW(L"ieframe.dll"));
	VerifyShell(!GetModuleHandleW(L"shdocvw.dll") && !GetModuleHandleW(L"ieframe.dll"));
	wprintf(L"PASS factory negotiation, COM identity, activation rollback, clipping, focus, close, and host destruction\n");
	srObject.Release();
	Check(srFactory->CreateInstance(NULL, IID_IOleObject, reinterpret_cast<PVOID*>(&srObject)));
	Check(TestFocusedActivation(srObject, true));
	hr = S_OK;

Cleanup:
	if(hRegion)
		DeleteObject(hRegion);
	if(srObject)
		srObject->Close(OLECLOSE_NOSAVE);
	if(hwndParent)
		DestroyWindow(hwndParent);
	if(hModule)
		FreeLibrary(hModule);
	return hr;
}

int wmain (int argc, WCHAR** ppwzArgs)
{
	setvbuf(stdout, NULL, _IONBF, 0);
	if(2 != argc && 3 != argc)
		return 2;
	HRESULT hr = OleInitialize(NULL);
	if(SUCCEEDED(hr))
	{
		if(0 == lstrcmpW(ppwzArgs[1], L"--trident-activation"))
		{
			TStackRef<IOleObject> object;
			hr = CoCreateInstance(CLSID_WebBrowser, NULL, CLSCTX_INPROC_SERVER, IID_IOleObject, reinterpret_cast<PVOID*>(&object));
			if(SUCCEEDED(hr))
			{
				hr = TestFocusedActivation(object, false);
			}
		}
		else
		{
			hr = TestShell(ppwzArgs[1], 3 == argc ? ppwzArgs[2] : NULL);
		}
		OleUninitialize();
	}
	if(FAILED(hr))
	{
		wprintf(L"OLE shell HRESULT 0x%08lx\n", hr);
	}
	return FAILED(hr) ? 1 : 0;
}
