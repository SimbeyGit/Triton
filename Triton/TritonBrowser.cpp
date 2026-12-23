#include <windows.h>
#include <oleauto.h>
#include <olectl.h>
#include <ExDispId.h>
#include <mshtmcid.h>
#include <mshtmhst.h>
#include <limits.h>
#include "Library\Core\StringCore.h"
#include "TritonControl.h"
#include "TritonAutomation.h"

static HRESULT LoadTritonTypeLibrary (ITypeLib** result)
{
	HRESULT hr;
	HMODULE module = NULL;
	WCHAR path[MAX_PATH];
	CheckIfGetLastError(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		reinterpret_cast<PCWSTR>(&LoadTritonTypeLibrary), &module));
	DWORD length = GetModuleFileNameW(module, path, ARRAYSIZE(path));
	CheckIfGetLastError(!length);
	CheckIf(length >= ARRAYSIZE(path), HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER));
	hr = LoadTypeLibEx(path, REGKIND_NONE, result);

Cleanup:
	return hr;
}

HRESULT TritonTypeInfoCount (UINT* count)
{
	if(!count)
	{
		return E_POINTER;
	}
	*count = 1;
	return S_OK;
}

HRESULT TritonTypeInfo (REFGUID type, UINT index, ITypeInfo** result)
{
	HRESULT hr;
	TStackRef<ITypeLib> library;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(index, DISP_E_BADINDEX);
	Check(LoadTritonTypeLibrary(&library));
	hr = library->GetTypeInfoOfGuid(type, result);

Cleanup:
	return hr;
}

HRESULT TritonDispatchNames (REFGUID type, REFIID iid, LPOLESTR* names, UINT count, DISPID* ids)
{
	HRESULT hr;
	TStackRef<ITypeInfo> info;
	CheckIf(iid != IID_NULL, DISP_E_UNKNOWNINTERFACE);
	CheckIf(!names || !ids, E_POINTER);
	CheckIf(!count, E_INVALIDARG);
	for(UINT i = 0; i < count; i++)
	{
		ids[i] = DISPID_UNKNOWN;
		CheckIf(!names[i], E_INVALIDARG);
	}
	Check(TritonTypeInfo(type, 0, &info));
	hr = DispGetIDsOfNames(info, names, count, ids);

Cleanup:
	return hr;
}

HRESULT TritonDispatchInvoke (IUnknown* object, const IID* interfaces, UINT count, DISPID member, REFIID iid, WORD flags,
	DISPPARAMS* arguments, VARIANT* result, EXCEPINFO* exception, UINT* argumentError)
{
	HRESULT hr;
	TStackRef<ITypeLib> library;
	if(result)
	{
		VariantInit(result);
	}
	CheckIf(iid != IID_NULL, DISP_E_UNKNOWNINTERFACE);
	CheckIf(!arguments, E_POINTER);
	CheckIf(arguments->cNamedArgs > arguments->cArgs || (arguments->cArgs && !arguments->rgvarg) ||
		(arguments->cNamedArgs && !arguments->rgdispidNamedArgs), E_INVALIDARG);
	Check(LoadTritonTypeLibrary(&library));
	for(UINT i = 0; i < count; i++)
	{
		TStackRef<IUnknown> native;
		TStackRef<ITypeInfo> info;
		if(SUCCEEDED(object->QueryInterface(interfaces[i], reinterpret_cast<PVOID*>(&native))))
		{
			Check(library->GetTypeInfoOfGuid(interfaces[i], &info));
			hr = DispInvoke(native, info, member, flags, arguments, result, exception, argumentError);
			if(DISP_E_MEMBERNOTFOUND != hr)
			{
				goto Cleanup;
			}
		}
	}
	hr = DISP_E_MEMBERNOTFOUND;

Cleanup:
	return hr;
}

static HRESULT CopyBrowserString (PCWSTR pcwzText, UINT cchText, BSTR* pbstrText)
{
	HRESULT hr;
	CheckIf(NULL == pbstrText, E_POINTER);
	*pbstrText = SysAllocStringLen(pcwzText, cchText);
	CheckAlloc(*pbstrText);
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::GetTypeInfoCount (UINT* pcTypeInfo)
{
	return TritonTypeInfoCount(pcTypeInfo);
}

IFACEMETHODIMP CTritonControl::GetTypeInfo (UINT iTypeInfo, LCID, ITypeInfo** ppTypeInfo)
{
	HRESULT hr;
	CheckIf(NULL == ppTypeInfo, E_POINTER);
	*ppTypeInfo = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(0 != iTypeInfo, DISP_E_BADINDEX);
	if(!m_srBrowserTypeInfo)
	{
		Check(TritonTypeInfo(IID_IWebBrowser2, 0, &m_srBrowserTypeInfo));
	}
	hr = m_srBrowserTypeInfo.CopyTo(ppTypeInfo);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::GetIDsOfNames (REFIID riid, LPOLESTR* ppwzNames, UINT cNames, LCID lcid, DISPID* pDispIDs)
{
	HRESULT hr;
	TStackRef<ITypeInfo> srTypeInfo;
	CheckIf(riid != IID_NULL, DISP_E_UNKNOWNINTERFACE);
	CheckIf(NULL == ppwzNames || NULL == pDispIDs, E_POINTER);
	CheckIf(0 == cNames, E_INVALIDARG);
	Check(GetTypeInfo(0, lcid, &srTypeInfo));
	hr = DispGetIDsOfNames(srTypeInfo, ppwzNames, cNames, pDispIDs);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::Invoke (DISPID dispid, REFIID riid, LCID lcid, WORD wFlags, DISPPARAMS* pParams,
	VARIANT* pvResult, EXCEPINFO* pException, UINT* piArgError)
{
	HRESULT hr;
	TStackRef<ITypeInfo> srTypeInfo;
	TStackRef<CTritonControl> srThis(this);
	CheckIf(riid != IID_NULL, DISP_E_UNKNOWNINTERFACE);
	CheckIf(NULL == pParams, E_POINTER);
	Check(GetTypeInfo(0, lcid, &srTypeInfo));
	hr = DispInvoke(static_cast<IWebBrowser2*>(this), srTypeInfo, dispid, wFlags, pParams, pvResult, pException, piArgError);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::EnumConnectionPoints (IEnumConnectionPoints** ppEnum)
{
	HRESULT hr;
	CheckIf(NULL == ppEnum, E_POINTER);
	*ppEnum = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	hr = m_browserEvents.EnumPoint(ppEnum);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::FindConnectionPoint (REFIID riid, IConnectionPoint** ppPoint)
{
	HRESULT hr;
	CheckIf(NULL == ppPoint, E_POINTER);
	*ppPoint = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(riid != DIID_DWebBrowserEvents2, CONNECT_E_NOCONNECTION);
	SetInterface(*ppPoint, static_cast<IConnectionPoint*>(&m_browserEvents));
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::get_Application (IDispatch** ppDispatch)
{
	return FrameRoot()->QueryInterface(IID_IDispatch, reinterpret_cast<PVOID*>(ppDispatch));
}

IFACEMETHODIMP CTritonControl::get_Parent (IDispatch** ppDispatch)
{
	HRESULT hr;
	TStackRef<CTritonControl> srThis(this);
	if(m_frameParent)
	{
		return m_frameParent->QueryInterface(IID_IDispatch, reinterpret_cast<PVOID*>(ppDispatch));
	}
	Check(get_Container(ppDispatch));
	if(!*ppDispatch)
		hr = get_Application(ppDispatch);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::get_Container (IDispatch** ppDispatch)
{
	HRESULT hr;
	TStackRef<IOleClientSite> srSite;
	TStackRef<IOleContainer> srContainer;
	CheckIf(NULL == ppDispatch, E_POINTER);
	*ppDispatch = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	if(m_frameParent)
	{
		hr = m_frameParent->get_Document(ppDispatch);
		goto Cleanup;
	}
	srSite = m_srClientSite;
	hr = S_OK;
	if(srSite)
	{
		hr = srSite->GetContainer(&srContainer);
		if(SUCCEEDED(hr) && srContainer)
			hr = srContainer->QueryInterface(IID_IDispatch, reinterpret_cast<PVOID*>(ppDispatch));
		if(E_NOTIMPL == hr || E_NOINTERFACE == hr)
			hr = S_OK;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::get_Document (IDispatch** ppDispatch)
{
	HRESULT hr;
	if(!ppDispatch)
	{
		return E_POINTER;
	}
	*ppDispatch = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	if(m_srDocument)
	{
		SetInterface(*ppDispatch, static_cast<IDispatch*>(m_srDocument.StaticCast<IHTMLDocument2>()));
	}
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::get_TopLevelContainer (VARIANT_BOOL* pfTopLevel)
{
	if(!pfTopLevel)
		return E_POINTER;
	*pfTopLevel = m_frameDepth ? VARIANT_FALSE : VARIANT_TRUE;
	return S_OK;
}

IFACEMETHODIMP CTritonControl::get_Type (BSTR* pbstrType)
{
	return CopyBrowserString(NULL, 0, pbstrType);
}

IFACEMETHODIMP CTritonControl::get_LocationName (BSTR* pbstrName)
{
	HRESULT hr;
	CheckIf(!pbstrName, E_POINTER);
	*pbstrName = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	if(m_srDocument)
	{
		hr = m_srDocument->GetTitle(pbstrName);
	}
	else
	{
		hr = CopyBrowserString(NULL, 0, pbstrName);
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::get_LocationURL (BSTR* pbstrURL)
{
	HRESULT hr;
	CheckIf(!pbstrURL, E_POINTER);
	*pbstrURL = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	if(m_srDocument)
	{
		hr = m_srDocument->GetUrl(pbstrURL);
	}
	else
	{
		hr = CopyBrowserString(NULL, 0, pbstrURL);
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::get_Name (BSTR* pbstrName)
{
	return CopyBrowserString(SLP(L"Triton"), pbstrName);
}

IFACEMETHODIMP CTritonControl::get_ReadyState (READYSTATE* pReadyState)
{
	if(!pReadyState)
	{
		return E_POINTER;
	}
	if(m_dwThread != GetCurrentThreadId())
	{
		*pReadyState = READYSTATE_UNINITIALIZED;
		return RPC_E_WRONG_THREAD;
	}
	*pReadyState = m_eDocumentState;
	return S_OK;
}

IFACEMETHODIMP CTritonControl::get_Busy (VARIANT_BOOL* pfBusy)
{
	if(!pfBusy)
	{
		return E_POINTER;
	}
	if(m_dwThread != GetCurrentThreadId())
	{
		*pfBusy = VARIANT_FALSE;
		return RPC_E_WRONG_THREAD;
	}
	*pfBusy = READYSTATE_LOADING == m_eDocumentState || READYSTATE_INTERACTIVE == m_eDocumentState ? VARIANT_TRUE : VARIANT_FALSE;
	return S_OK;
}

IFACEMETHODIMP CTritonControl::Stop ()
{
	HRESULT hr;
	TStackRef<CTritonControl> srThis(this);
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	if(READYSTATE_LOADING == m_eDocumentState || READYSTATE_INTERACTIVE == m_eDocumentState)
	{
		CancelDocumentLoad();
	}
	hr = S_OK;

Cleanup:
	return hr;
}

CTritonDocument* CTritonControl::FocusedCommandDocument ()
{
	CTritonControl* view = FrameRoot()->FocusedView();
	if(ContainsView(view) && view->m_srDocument)
	{
		return view->m_srDocument;
	}
	HWND focus = GetFocus();
	if(focus != m_hwnd && !IsChild(m_hwnd, focus))
	{
		focus = FrameRoot()->m_spellFocus;
	}
	CTritonControl* current = this;
	while(current->m_srDocument && focus && focus != current->m_hwnd)
	{
		const CTritonTextContent& content = *current->m_srDocument->GetTextContent();
		CTritonControl* child = NULL;
		for(sysint i = 0; i < content.FrameCount(); i++)
		{
			const TritonInlineFrame& frame = content.Frame(i);
			if(frame.control && frame.control->m_hwnd && frame.control->m_srDocument &&
				(focus == frame.control->m_hwnd || IsChild(frame.control->m_hwnd, focus)))
			{
				child = frame.control;
				break;
			}
		}
		if(!child)
		{
			break;
		}
		current = child;
	}
	return current->m_srDocument;
}

IFACEMETHODIMP CTritonControl::QueryStatus (const GUID* pGroup, ULONG cCommands, OLECMD* pCommands, OLECMDTEXT* pText)
{
	HRESULT hr;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!m_srDocument, OLECMDERR_E_DISABLED);
	CTritonDocument* focused = FocusedCommandDocument();
	bool scoped = focused->m_pControl && focused->m_pControl->IsFrameContext();
	Check(m_srDocument->QueryStatus(pGroup, cCommands, pCommands, pText));
	if(scoped)
	{
		for(ULONG i = 0; i < cCommands; i++)
		{
			const DWORD command = MapTritonEditingCommand(pGroup, pCommands[i].cmdID);
			if(command && command != IDM_PRINT && command != IDM_PRINTPREVIEW && command != IDM_PAGESETUP)
			{
				Check(focused->QueryStatus(pGroup, 1, &pCommands[i], 1 == cCommands ? pText : NULL));
			}
		}
	}
	const sysint field = focused->FocusedTextField();
	if(field >= 0 && focused->m_pControl && this != focused->m_pControl)
	{
		for(ULONG i = 0; i < cCommands; i++)
		{
			const DWORD flags = focused->m_pControl->FormTextCommandFlags(field, MapTritonEditingCommand(pGroup, pCommands[i].cmdID));
			if(flags)
			{
				pCommands[i].cmdf = flags;
			}
		}
	}
	if(pGroup && *pGroup == CGID_MSHTML)
	{
		for(ULONG i = 0; i < cCommands; i++)
		{
			if(IDM_SPELL == pCommands[i].cmdID)
			{
				pCommands[i].cmdf = FocusedCommandDocument()->SpellCommandFlags();
			}
			else if(IDM_FIND == pCommands[i].cmdID || IDM_REPLACE == pCommands[i].cmdID)
			{
				pCommands[i].cmdf = FocusedCommandDocument()->FindCommandFlags(pCommands[i].cmdID);
			}
		}
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::Exec (const GUID* pGroup, DWORD dwCommand, DWORD dwOptions, VARIANT* pvInput, VARIANT* pvOutput)
{
	HRESULT hr;
	if(pvOutput)
	{
		VariantInit(pvOutput);
	}
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!m_srDocument, OLECMDERR_E_DISABLED);
	CTritonDocument* focused = FocusedCommandDocument();
	const sysint field = focused->FocusedTextField();
	const DWORD editCommand = MapTritonEditingCommand(pGroup, dwCommand);
	if((pGroup && *pGroup == CGID_MSHTML && (IDM_SPELL == dwCommand || IDM_FIND == dwCommand || IDM_REPLACE == dwCommand)) ||
		(focused->m_pControl && focused->m_pControl->IsFrameContext() && editCommand &&
			editCommand != IDM_PRINT && editCommand != IDM_PRINTPREVIEW && editCommand != IDM_PAGESETUP) ||
		(field >= 0 && focused->m_pControl && focused->m_pControl->FormTextCommandFlags(field, editCommand)))
	{
		hr = focused->Exec(pGroup, dwCommand, dwOptions, pvInput, pvOutput);
	}
	else
	{
		hr = m_srDocument->Exec(pGroup, dwCommand, dwOptions, pvInput, pvOutput);
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::get_HWND (SHANDLE_PTR* phwnd)
{
	HRESULT hr;
	HWND hwnd;
	CheckIf(NULL == phwnd, E_POINTER);
	*phwnd = 0;
	Check(GetWindow(&hwnd));
	*phwnd = reinterpret_cast<SHANDLE_PTR>(hwnd);

Cleanup:
	return hr;
}

bool CTritonControl::IsBrowserVisible () const
{
	return m_hwnd && (GetWindowLongPtrW(m_hwnd, GWL_STYLE) & WS_VISIBLE);
}

VOID CTritonControl::NotifyBrowserVisibility (bool fWasVisible)
{
	bool fVisible = IsBrowserVisible();
	if(fVisible != fWasVisible)
	{
		VARIANTARG value;
		VariantInit(&value);
		value.vt = VT_BOOL;
		value.boolVal = fVisible ? VARIANT_TRUE : VARIANT_FALSE;
		m_browserEvents.Fire(DISPID_ONVISIBLE, &value, 1);
	}
}

IFACEMETHODIMP CTritonControl::get_Visible (VARIANT_BOOL* pfVisible)
{
	HRESULT hr;
	CheckIf(NULL == pfVisible, E_POINTER);
	*pfVisible = VARIANT_FALSE;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	if(IsBrowserVisible())
		*pfVisible = VARIANT_TRUE;
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::put_Visible (VARIANT_BOOL fVisible)
{
	return DoVerb(fVisible ? OLEIVERB_SHOW : OLEIVERB_HIDE, NULL, NULL, 0, NULL, NULL);
}

HRESULT CTritonControl::GetBrowserRect (RECT* prcWindow)
{
	HRESULT hr;
	HWND hwnd;
	Check(GetWindow(&hwnd));
	CheckIfGetLastError(!GetWindowRect(hwnd, prcWindow));
	SetLastError(0);
	if(!MapWindowPoints(HWND_DESKTOP, GetParent(hwnd), reinterpret_cast<POINT*>(prcWindow), 2))
	{
		CheckIf(0 != GetLastError(), HrEnsureLastError());
	}
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::ClientToWindow (int* pcx, int* pcy)
{
	HRESULT hr;
	HWND hwnd;
	RECT rcWindow;
	RECT rcClient;
	LONGLONG cx;
	LONGLONG cy;
	CheckIf(NULL == pcx || NULL == pcy, E_POINTER);
	CheckIf(*pcx < 0 || *pcy < 0, E_INVALIDARG);
	Check(GetWindow(&hwnd));
	CheckIfGetLastError(!GetWindowRect(hwnd, &rcWindow));
	CheckIfGetLastError(!GetClientRect(hwnd, &rcClient));
	cx = static_cast<LONGLONG>(*pcx) + rcWindow.right - rcWindow.left - rcClient.right;
	cy = static_cast<LONGLONG>(*pcy) + rcWindow.bottom - rcWindow.top - rcClient.bottom;
	CheckIf(cx < 0 || cx > INT_MAX || cy < 0 || cy > INT_MAX, E_INVALIDARG);
	*pcx = static_cast<int>(cx);
	*pcy = static_cast<int>(cy);
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::get_StatusText (BSTR* pbstrText)
{
	HRESULT hr;
	CheckIf(NULL == pbstrText, E_POINTER);
	*pbstrText = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	hr = CopyBrowserString(m_bstrStatusText, SysStringLen(m_bstrStatusText), pbstrText);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::put_StatusText (BSTR bstrText)
{
	HRESULT hr;
	TStackRef<CTritonControl> srThis(this);
	BSTR bstrNext = NULL;
	BSTR bstrEvent = NULL;
	UINT cbText;
	VARIANTARG value;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(m_fChangingActivation, E_UNEXPECTED);
	cbText = SysStringByteLen(bstrText);
	hr = S_OK;
	if(cbText != SysStringByteLen(m_bstrStatusText) || (cbText && 0 != memcmp(bstrText, m_bstrStatusText, cbText)))
	{
		Check(CopyBrowserString(bstrText, SysStringLen(bstrText), &bstrNext));
		Check(CopyBrowserString(bstrNext, SysStringLen(bstrNext), &bstrEvent));
		SysFreeString(m_bstrStatusText);
		m_bstrStatusText = bstrNext;
		bstrNext = NULL;

		VariantInit(&value);
		value.vt = VT_BSTR;
		value.bstrVal = bstrEvent;
		m_browserEvents.Fire(DISPID_STATUSTEXTCHANGE, &value, 1);
	}

Cleanup:
	SysFreeString(bstrEvent);
	SysFreeString(bstrNext);
	return hr;
}

IFACEMETHODIMP CTritonControl::QueryStatusWB (OLECMDID, OLECMDF* pFlags)
{
	if(!pFlags)
		return E_POINTER;
	*pFlags = static_cast<OLECMDF>(0);
	return OLECMDERR_E_NOTSUPPORTED;
}

IFACEMETHODIMP CTritonControl::ExecWB (OLECMDID, OLECMDEXECOPT, VARIANT*, VARIANT*)
{
	return OLECMDERR_E_NOTSUPPORTED;
}

IFACEMETHODIMP CTritonControl::GetProperty (BSTR, VARIANT* pvValue)
{
	if(!pvValue)
		return E_POINTER;
	VariantInit(pvValue);
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::get_Left (long* pnValue)
{
	HRESULT hr;
	RECT rc;
	CheckIf(NULL == pnValue, E_POINTER);
	*pnValue = 0;
	Check(GetBrowserRect(&rc));
	*pnValue = rc.left;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::get_Top (long* pnValue)
{
	HRESULT hr;
	RECT rc;
	CheckIf(NULL == pnValue, E_POINTER);
	*pnValue = 0;
	Check(GetBrowserRect(&rc));
	*pnValue = rc.top;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::get_Width (long* pnValue)
{
	HRESULT hr;
	RECT rc;
	CheckIf(NULL == pnValue, E_POINTER);
	*pnValue = 0;
	Check(GetBrowserRect(&rc));
	*pnValue = rc.right - rc.left;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::get_Height (long* pnValue)
{
	HRESULT hr;
	RECT rc;
	CheckIf(NULL == pnValue, E_POINTER);
	*pnValue = 0;
	Check(GetBrowserRect(&rc));
	*pnValue = rc.bottom - rc.top;

Cleanup:
	return hr;
}

// These members require the document loader, an application window or services outside the OLE shell.

IFACEMETHODIMP CTritonControl::GoBack ()
{
	return QueueHistory(m_iHistory - 1, false);
}

IFACEMETHODIMP CTritonControl::GoForward ()
{
	return QueueHistory(m_iHistory + 1, false);
}

IFACEMETHODIMP CTritonControl::GoHome ()
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::GoSearch ()
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::Refresh ()
{
	return QueueHistory(m_iHistory, true);
}

IFACEMETHODIMP CTritonControl::Refresh2 (VARIANT* pvLevel)
{
	if(pvLevel && VT_EMPTY != pvLevel->vt && VT_I4 != pvLevel->vt)
	{
		return E_INVALIDARG;
	}
	return Refresh();
}

IFACEMETHODIMP CTritonControl::put_Left (long)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::put_Top (long)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::put_Width (long)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::put_Height (long)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::Quit ()
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::PutProperty (BSTR, VARIANT)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::put_StatusBar (VARIANT_BOOL)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::put_ToolBar (int)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::put_MenuBar (VARIANT_BOOL)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::put_FullScreen (VARIANT_BOOL)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::ShowBrowserBar (VARIANT*, VARIANT*, VARIANT*)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::put_Offline (VARIANT_BOOL)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::put_Silent (VARIANT_BOOL)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::put_RegisterAsBrowser (VARIANT_BOOL)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::put_RegisterAsDropTarget (VARIANT_BOOL value)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonControl> self(this);
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	m_fRegisterDropTarget = VARIANT_FALSE != value;
	if(m_fRegisterDropTarget)
	{
		hr = RegisterEditorDropTarget(NULL);
		if(FAILED(hr))
		{
			m_fRegisterDropTarget = false;
		}
	}
	else
	{
		RevokeEditorDropTarget();
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::put_TheaterMode (VARIANT_BOOL)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::put_AddressBar (VARIANT_BOOL)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::put_Resizable (VARIANT_BOOL)
{
	return E_NOTIMPL;
}

template <class T>
static HRESULT UnavailableBrowserProperty (T* pValue)
{
	if(!pValue)
		return E_POINTER;
	*pValue = T();
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::get_FullName (BSTR* pValue)
{
	return UnavailableBrowserProperty(pValue);
}

IFACEMETHODIMP CTritonControl::get_Path (BSTR* pValue)
{
	return UnavailableBrowserProperty(pValue);
}

IFACEMETHODIMP CTritonControl::get_StatusBar (VARIANT_BOOL* pValue)
{
	return UnavailableBrowserProperty(pValue);
}

IFACEMETHODIMP CTritonControl::get_ToolBar (int* pValue)
{
	return UnavailableBrowserProperty(pValue);
}

IFACEMETHODIMP CTritonControl::get_MenuBar (VARIANT_BOOL* pValue)
{
	return UnavailableBrowserProperty(pValue);
}

IFACEMETHODIMP CTritonControl::get_FullScreen (VARIANT_BOOL* pValue)
{
	return UnavailableBrowserProperty(pValue);
}

IFACEMETHODIMP CTritonControl::get_Offline (VARIANT_BOOL* pValue)
{
	return UnavailableBrowserProperty(pValue);
}

IFACEMETHODIMP CTritonControl::get_Silent (VARIANT_BOOL* pValue)
{
	return UnavailableBrowserProperty(pValue);
}

IFACEMETHODIMP CTritonControl::get_RegisterAsBrowser (VARIANT_BOOL* pValue)
{
	return UnavailableBrowserProperty(pValue);
}

IFACEMETHODIMP CTritonControl::get_RegisterAsDropTarget (VARIANT_BOOL* pValue)
{
	HRESULT hr = S_OK;
	CheckIf(!pValue, E_POINTER);
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	*pValue = m_fRegisterDropTarget ? VARIANT_TRUE : VARIANT_FALSE;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::get_TheaterMode (VARIANT_BOOL* pValue)
{
	return UnavailableBrowserProperty(pValue);
}

IFACEMETHODIMP CTritonControl::get_AddressBar (VARIANT_BOOL* pValue)
{
	return UnavailableBrowserProperty(pValue);
}

IFACEMETHODIMP CTritonControl::get_Resizable (VARIANT_BOOL* pValue)
{
	return UnavailableBrowserProperty(pValue);
}
