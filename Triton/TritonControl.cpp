#include <windows.h>
#include <windowsx.h>
#include <ole2.h>
#include <mshtmcid.h>
#include <mshtmhst.h>
#include <limits.h>
#include "Library\ActiveX\DLLServer.h"
#include "TritonControl.h"
#include "../Published/TritonHost.h"
#include "TritonAccessibility.h"
#include <UIAutomationCoreApi.h>
#include "TritonTransfer.h"
#include "TritonInlineSpelling.h"

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

#ifndef WM_DPICHANGED_AFTERPARENT
#define WM_DPICHANGED_AFTERPARENT 0x02E3
#endif

#ifndef WM_MOUSEHWHEEL
#define WM_MOUSEHWHEEL 0x020E
#endif

static const WCHAR c_wzTritonWindowClass[] = L"Simbey.Triton.Control";
static const WCHAR c_wzTritonUserType[] = L"Triton Control";

CTritonControl::CTritonControl (HINSTANCE hInstance) :
	m_hInstance(hInstance),
	m_dwThread(GetCurrentThreadId()),
	m_hwnd(NULL),
	m_spellFocus(NULL),
	m_findWindow(NULL),
	m_fFrameActiveObject(false),
	m_fDocumentActiveObject(false),
	m_browserEvents(this, DIID_DWebBrowserEvents2, &m_nDocumentLoad),
	m_fUpdatingViewport(false),
	m_pBootstrapDocument(NULL),
	m_viewEventHold(0),
	m_viewEventPosted(false),
	m_picker(),
	m_pickerLoad(0),
	m_pickerTypeTick(0),
	m_pickerSearchLength(0),
	m_pickerSearchField(0),
	m_choiceWheel(0),
	m_accessibilityEvents(0),
	m_accessibilityClosing(false),
	m_iHistory(-1),
	m_nDocumentLoad(0),
	m_canvasInputLoad(0),
	m_cookieEpoch(0),
	m_modeChanges(0),
	m_cbDocumentProgress(0),
	m_eDocumentState(READYSTATE_UNINITIALIZED),
	m_bstrStatusText(NULL),
	m_fUIActive(false),
	m_fChangingActivation(false),
	m_imageRegistration(ImagesIdle),
	m_fSelecting(false),
	m_fShowingContextMenu(false),
	m_fPendingSelectionDrag(false),
	m_fRegisterDropTarget(true),
	m_fDropCaret(false),
	m_fDropTrailing(false),
	m_dropCaret(),
	m_dropRevision(0),
	m_fEditCaretVisible(false),
	m_editCaretInterval(0),
	m_editCaretTick(0),
	m_highSurrogate(0),
	m_cancelledFormKey(0),
	m_textServiceScan(0),
	m_imeRevision(0),
	m_imeField(0),
	m_imeStart(0),
	m_imeEnd(0),
	m_imeCursor(0),
	m_fImeComposing(false),
	m_resizeWidth(0),
	m_resizeHeight(0),
	m_resizeRevision(0),
	m_resizeEdges(0),
	m_labelDownPoint(0),
	m_linkDown(-1),
	m_frameParent(NULL),
	m_pFrameOwner(NULL),
	m_frameDepth(0),
	m_frameCount(0),
	m_frameElement(-1),
	m_fFrameStaged(false),
	m_fFrameComplete(false),
	m_fFrameSandboxed(false),
	m_fFrameForms(true),
	m_fFrameScrolling(true),
	m_framePaintScrollX(0.0f),
	m_framePaintScrollY(0.0f),
	m_nextAccessibleScope(0),
	m_accessibleScope(0),
	m_frameScene(0),
	m_viewFocus(NULL),
	m_viewCapture(NULL),
	m_viewHover(NULL),
	m_viewFocusRevision(0),
	m_blurredViewLoad(0),
	m_blurredViewElement(0),
	m_viewCaptureLoad(0),
	m_viewScrollDrag(0),
	m_scrollDragElement(0),
	m_scrollKeyElement(0),
	m_scrollKeyLoad(0),
	m_viewScrollGrab(0.0f),
	m_nextFrameWork(0),
	m_imagePress(-1),
	m_imageElement(0),
	m_disclosurePress(0),
	m_disclosureSpace(0),
	m_elementPress(0),
	m_simplePress(0),
	m_simplePressControl(0),
	m_simpleSpace(0),
	m_textPress(0),
	m_textPressLabel(0),
	m_textAnchor(0),
	m_textWordEnd(0),
	m_selectionPoint(0),
	m_selectionTimer(false)
{
	m_renderer.Display().SetViewObserver(this);
	ZeroMemory(&m_frameViewport, sizeof(m_frameViewport));
	ZeroMemory(&m_viewCapturePoint, sizeof(m_viewCapturePoint));
	DLLAddRef();
	ZeroMemory(&m_sizeExtent, sizeof(m_sizeExtent));
}

CTritonControl::~CTritonControl ()
{
	ResetInlineSpelling();
	if(m_hwnd)
	{
		SetWindowLongPtrW(m_hwnd, GWLP_USERDATA, 0);
	}
	CloseAccessibility();
	StopTextServices();
	RevokeEditorDropTarget();
	ReleaseTransferImages();
	CloseFormPicker();
	CancelPendingLoads();
	TrimHistory(0);
	if(m_srDocument)
	{
		DetachInlineFrames(m_srDocument);
		m_srDocument->SetControl(NULL);
	}
	ClearFrameWork();
	if(m_hwnd)
	{
		SetWindowLongPtrW(m_hwnd, GWLP_USERDATA, 0);
		DestroyWindow(m_hwnd);
	}
	SysFreeString(m_bstrStatusText);
	DLLRelease();
}

HRESULT WINAPI CTritonControl::QueryCreateIID (REFIID riid, PVOID* ppvObject)
{
	HRESULT hr;
	TStackRef<CTritonControl> srControl;
	srControl.Attach(__new CTritonControl(CDLLServer::m_pThis->m_hModule));
	CheckAlloc(srControl);
	hr = srControl->QueryInterface(riid, ppvObject);

Cleanup:
	return hr;
}

static HRESULT ReadSerializationPrefix (IOleClientSite* site, TritonSerializationPrefix& prefix)
{
	HRESULT hr = S_OK;
	TStackRef<ITritonResourceScheme> preference;
	CStackBSTR scheme;
	if(site)
	{
		HRESULT result = site->QueryInterface(IID_PPV_ARGS(&preference));
		CheckIf(E_OUTOFMEMORY == result, E_OUTOFMEMORY);
		if(S_OK == result && preference)
		{
			result = preference->CopyScheme(&scheme);
			CheckIf(E_OUTOFMEMORY == result, E_OUTOFMEMORY);
			UINT length = scheme.Length();
			if(S_OK == result && SysStringByteLen(scheme) == length * sizeof(WCHAR) &&
				IsTritonCustomScheme(scheme, length) && length <= ARRAYSIZE(prefix.bytes) - sizeof("://"))
			{
				for(UINT i = 0; i < length; ++i)
				{
					prefix.bytes[i] = static_cast<CHAR>(scheme[i]);
				}
				CopyMemory(prefix.bytes + length, "://", sizeof("://"));
				prefix.length = length + StaticLength("://");
			}
		}
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::SetClientSite (IOleClientSite* pClientSite)
{
	HRESULT hr;
	TStackRef<CTritonControl> srThis(this);
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(m_fChangingActivation, E_UNEXPECTED);
	hr = S_OK;
	if(!(m_srClientSite == pClientSite) || (!pClientSite && m_srInPlaceSite))
	{
		bool fWasVisible = IsBrowserVisible();
		m_fChangingActivation = true;
		++m_cookieEpoch;
		m_canvasInputLoad = 0;
		if(m_srDocument)
		{
			m_srDocument->EndInteractiveSession();
		}
		hr = DeactivateInPlace();
		if(!m_srInPlaceSite)
		{
			TritonSerializationPrefix prefix;
			HRESULT result = ReadSerializationPrefix(pClientSite, prefix);
			if(SUCCEEDED(result))
			{
				if(!(m_srClientSite == pClientSite))
				{
					ReleaseTransferImages();
				}
				m_serialization = prefix;
				m_srClientSite.Set(pClientSite);
			}
			else
			{
				hr = result;
			}
		}
		m_fChangingActivation = false;
		NotifyBrowserVisibility(fWasVisible);
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::GetClientSite (IOleClientSite** ppClientSite)
{
	HRESULT hr;
	CheckIf(NULL == ppClientSite, E_POINTER);
	*ppClientSite = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	hr = m_srClientSite.CopyTo(ppClientSite);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::SetHostNames (LPCOLESTR, LPCOLESTR)
{
	return S_OK;
}

IFACEMETHODIMP CTritonControl::Close (DWORD dwSaveOption)
{
	HRESULT hr;
	TStackRef<CTritonControl> srThis(this);
	TStackRef<IOleAdviseHolder> srAdvise;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(m_fChangingActivation, E_UNEXPECTED);
	CheckIf(dwSaveOption != OLECLOSE_NOSAVE && dwSaveOption != OLECLOSE_SAVEIFDIRTY && dwSaveOption != OLECLOSE_PROMPTSAVE, E_INVALIDARG);

	m_fChangingActivation = true;
	CancelDocumentLoad();
	ResetInlineSpelling();
	DetachInlineFrames(m_srDocument);
	m_browserEvents.DisconnectAll();
	hr = DeactivateInPlace();
	if(IsFrameContext())
	{
		CloseAccessibility();
		m_renderer.ResetWindow();
		m_frameClips.Clear();
		m_framePaintScrollX = 0.0f;
		m_framePaintScrollY = 0.0f;
		m_frameScene = 0;
		ZeroMemory(&m_frameViewport, sizeof(m_frameViewport));
	}
	if(!m_srInPlaceSite)
	{
		if(m_srDocument)
		{
			m_srDocument->SetControl(NULL);
		}
		m_srDocument.Release();
		ReleaseTransferImages();
		TrimHistory(0);
		m_iHistory = -1;
		m_eDocumentState = READYSTATE_UNINITIALIZED;
		SysFreeString(m_bstrStatusText);
		m_bstrStatusText = NULL;
		m_srClientSite.Release();
		m_serialization = TritonSerializationPrefix();
		srAdvise.Attach(m_srAdvise.Detach());
		if(srAdvise)
		{
			srAdvise->SendOnClose();
		}
		srAdvise.Release();
		m_browserEvents.DisconnectAll();
	}
	m_fChangingActivation = false;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::SetMoniker (DWORD, IMoniker*)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::GetMoniker (DWORD, DWORD, IMoniker** ppMoniker)
{
	if(NULL == ppMoniker)
		return E_POINTER;
	*ppMoniker = NULL;
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::InitFromData (IDataObject* data, BOOL creation, DWORD reserved)
{
	HRESULT hr;
	TStackRef<CTritonControl> self(this);
	TStackRef<CTritonDocument> document(m_srDocument);
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(reserved, E_INVALIDARG);
	CheckIf(creation || !document, E_NOTIMPL);
	hr = document->PasteDataObject(data);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::GetClipboardData (DWORD, IDataObject** ppDataObject)
{
	HRESULT hr;
	CheckIf(!ppDataObject, E_POINTER);
	*ppDataObject = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!m_srDocument, OLE_E_NOCONNECTION);
	CTritonSelection* selection = m_srDocument->GetSelection();
	hr = selection->GetSelectionData(ppDataObject);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::DoVerb (LONG iVerb, LPMSG, IOleClientSite* pActiveSite, LONG, HWND hwndParent, LPCRECT prcPosition)
{
	HRESULT hr;
	TStackRef<CTritonControl> srThis(this);
	bool fWasVisible;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(m_fChangingActivation, E_UNEXPECTED);
	fWasVisible = IsBrowserVisible();
	switch(iVerb)
	{
	case OLEIVERB_PRIMARY:
	case OLEIVERB_UIACTIVATE:
		hr = Activate(true, pActiveSite, hwndParent, prcPosition);
		break;
	case OLEIVERB_SHOW:
	case OLEIVERB_INPLACEACTIVATE:
		hr = Activate(false, pActiveSite, hwndParent, prcPosition);
		break;
	case OLEIVERB_HIDE:
		m_fChangingActivation = true;
		hr = DeactivateUI();
		if(m_hwnd)
			ShowWindow(m_hwnd, SW_HIDE);
		if(!m_hwnd && m_srInPlaceSite)
		{
			HRESULT hrDeactivate = DeactivateInPlace();
			if(SUCCEEDED(hr))
				hr = hrDeactivate;
		}
		m_fChangingActivation = false;
		break;
	default:
		hr = E_NOTIMPL;
		break;
	}
	NotifyBrowserVisibility(fWasVisible);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::EnumVerbs (IEnumOLEVERB** ppEnumVerb)
{
	if(NULL == ppEnumVerb)
		return E_POINTER;
	*ppEnumVerb = NULL;
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::Update ()
{
	return S_OK;
}

IFACEMETHODIMP CTritonControl::IsUpToDate ()
{
	return S_OK;
}

IFACEMETHODIMP CTritonControl::GetUserClassID (CLSID* pClsid)
{
	if(NULL == pClsid)
		return E_POINTER;
	*pClsid = CLSID_TritonControl;
	return S_OK;
}

IFACEMETHODIMP CTritonControl::GetUserType (DWORD, LPOLESTR* ppwzType)
{
	HRESULT hr;
	CheckIf(NULL == ppwzType, E_POINTER);
	*ppwzType = static_cast<LPOLESTR>(CoTaskMemAlloc(sizeof(c_wzTritonUserType)));
	CheckAlloc(*ppwzType);
	CopyMemory(*ppwzType, c_wzTritonUserType, sizeof(c_wzTritonUserType));
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::SetExtent (DWORD dwAspect, SIZEL* pSize)
{
	HRESULT hr;
	CheckIf(NULL == pSize, E_POINTER);
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(DVASPECT_CONTENT != dwAspect, DV_E_DVASPECT);
	CheckIf(pSize->cx < 0 || pSize->cy < 0, E_INVALIDARG);
	m_sizeExtent = *pSize;
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::GetExtent (DWORD dwAspect, SIZEL* pSize)
{
	HRESULT hr;
	CheckIf(NULL == pSize, E_POINTER);
	ZeroMemory(pSize, sizeof(*pSize));
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(DVASPECT_CONTENT != dwAspect, DV_E_DVASPECT);
	*pSize = m_sizeExtent;
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::Advise (IAdviseSink* pSink, DWORD* pdwConnection)
{
	HRESULT hr;
	TStackRef<CTritonControl> srThis(this);
	TStackRef<IOleAdviseHolder> srAdvise;
	CheckIf(NULL == pdwConnection, E_POINTER);
	*pdwConnection = 0;
	CheckIf(NULL == pSink, E_POINTER);
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(m_fChangingActivation, E_UNEXPECTED);
	Check(EnsureAdviseHolder());
	srAdvise = m_srAdvise;
	hr = srAdvise->Advise(pSink, pdwConnection);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::Unadvise (DWORD dwConnection)
{
	HRESULT hr;
	TStackRef<IOleAdviseHolder> srAdvise;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!m_srAdvise, OLE_E_NOCONNECTION);
	srAdvise = m_srAdvise;
	hr = srAdvise->Unadvise(dwConnection);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::EnumAdvise (IEnumSTATDATA** ppEnumAdvise)
{
	HRESULT hr;
	TStackRef<IOleAdviseHolder> srAdvise;
	CheckIf(NULL == ppEnumAdvise, E_POINTER);
	*ppEnumAdvise = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(m_fChangingActivation, E_UNEXPECTED);
	Check(EnsureAdviseHolder());
	srAdvise = m_srAdvise;
	hr = srAdvise->EnumAdvise(ppEnumAdvise);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::GetMiscStatus (DWORD dwAspect, DWORD* pdwStatus)
{
	if(NULL == pdwStatus)
		return E_POINTER;
	*pdwStatus = 0;
	if(DVASPECT_CONTENT != dwAspect)
		return DV_E_DVASPECT;
	*pdwStatus = OLEMISC_INSIDEOUT | OLEMISC_ACTIVATEWHENVISIBLE | OLEMISC_SETCLIENTSITEFIRST;
	return S_OK;
}

IFACEMETHODIMP CTritonControl::SetColorScheme (LOGPALETTE*)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::GetWindow (HWND* phwnd)
{
	HRESULT hr;
	CheckIf(NULL == phwnd, E_POINTER);
	*phwnd = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(NULL == m_hwnd, OLE_E_NOT_INPLACEACTIVE);
	*phwnd = m_hwnd;
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::ContextSensitiveHelp (BOOL)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonControl::TranslateAccelerator (LPMSG message)
{
	HRESULT hr = S_FALSE;
	TStackRef<CTritonControl> self(this);
	TStackRef<IDocHostUIHandler> host;
	CheckIf(!message, E_INVALIDARG);
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIfIgnore(!m_fUIActive || !m_hwnd || (message->hwnd != m_hwnd && !IsChild(m_hwnd, message->hwnd)), S_FALSE);
	if(m_srClientSite && SUCCEEDED(m_srClientSite.QueryInterface(&host)))
	{
		hr = host->TranslateAccelerator(message, NULL, 0);
		if(E_NOTIMPL == hr)
		{
			hr = S_FALSE;
		}
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::OnFrameWindowActivate (BOOL active)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonControl> self(this);
	TStackRef<IDocHostUIHandler> host;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	if(m_srClientSite && SUCCEEDED(m_srClientSite.QueryInterface(&host)))
	{
		hr = host->OnFrameWindowActivate(active);
	}

Cleanup:
	return E_NOTIMPL == hr ? S_OK : hr;
}

IFACEMETHODIMP CTritonControl::OnDocWindowActivate (BOOL active)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonControl> self(this);
	TStackRef<IDocHostUIHandler> host;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	if(m_srClientSite && SUCCEEDED(m_srClientSite.QueryInterface(&host)))
	{
		hr = host->OnDocWindowActivate(active);
	}

Cleanup:
	return E_NOTIMPL == hr ? S_OK : hr;
}

IFACEMETHODIMP CTritonControl::ResizeBorder (LPCRECT border, IOleInPlaceUIWindow* window, BOOL frame)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonControl> self(this);
	TStackRef<IDocHostUIHandler> host;
	RECT bounds;
	CheckIf(!border || !window, E_INVALIDARG);
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	bounds = *border;
	if(m_srClientSite && SUCCEEDED(m_srClientSite.QueryInterface(&host)))
	{
		hr = host->ResizeBorder(&bounds, window, frame);
	}

Cleanup:
	return E_NOTIMPL == hr ? S_OK : hr;
}

IFACEMETHODIMP CTritonControl::EnableModeless (BOOL enable)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonControl> self(this);
	TStackRef<IDocHostUIHandler> host;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	if(m_srClientSite && SUCCEEDED(m_srClientSite.QueryInterface(&host)))
	{
		hr = host->EnableModeless(enable);
	}

Cleanup:
	return E_NOTIMPL == hr ? S_OK : hr;
}

IFACEMETHODIMP CTritonControl::InPlaceDeactivate ()
{
	HRESULT hr;
	TStackRef<CTritonControl> srThis(this);
	bool fWasVisible;

	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(m_fChangingActivation, E_UNEXPECTED);
	fWasVisible = IsBrowserVisible();
	m_fChangingActivation = true;
	hr = DeactivateInPlace();
	m_fChangingActivation = false;
	NotifyBrowserVisibility(fWasVisible);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::UIDeactivate ()
{
	HRESULT hr;
	TStackRef<CTritonControl> srThis(this);
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(m_fChangingActivation, E_UNEXPECTED);
	m_fChangingActivation = true;
	hr = DeactivateUI();
	if(!m_hwnd && m_srInPlaceSite)
	{
		HRESULT hrDeactivate = DeactivateInPlace();
		if(SUCCEEDED(hr))
			hr = hrDeactivate;
	}
	m_fChangingActivation = false;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::SetObjectRects (LPCRECT prcPosition, LPCRECT prcClip)
{
	HRESULT hr;
	TStackRef<CTritonControl> srThis(this);
	HRGN hRegion = NULL;
	RECT rcVisible;
	LONGLONG nWidth;
	LONGLONG nHeight;
	HWND hwnd;
	CheckIf(NULL == prcPosition || NULL == prcClip, E_POINTER);
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	hwnd = m_hwnd;
	CheckIf(NULL == hwnd, OLE_E_NOT_INPLACEACTIVE);

	nWidth = static_cast<LONGLONG>(prcPosition->right) - prcPosition->left;
	nHeight = static_cast<LONGLONG>(prcPosition->bottom) - prcPosition->top;
	CheckIf(nWidth < 0 || nWidth > INT_MAX || nHeight < 0 || nHeight > INT_MAX, E_INVALIDARG);
	if(!IntersectRect(&rcVisible, prcPosition, prcClip))
	{
		hRegion = CreateRectRgn(0, 0, 0, 0);
		CheckAlloc(hRegion);
	}
	else if(!EqualRect(prcPosition, &rcVisible))
	{
		hRegion = CreateRectRgn(rcVisible.left - prcPosition->left, rcVisible.top - prcPosition->top,
			rcVisible.right - prcPosition->left, rcVisible.bottom - prcPosition->top);
		CheckAlloc(hRegion);
	}

	CheckIfGetLastError(!SetWindowPos(hwnd, NULL, prcPosition->left, prcPosition->top, static_cast<int>(nWidth),
		static_cast<int>(nHeight), SWP_NOACTIVATE | SWP_NOZORDER));
	CheckIf(hwnd != m_hwnd, OLE_E_NOT_INPLACEACTIVE);
	CheckIf(!SetWindowRgn(hwnd, hRegion, TRUE), E_FAIL);
	hRegion = NULL;
	hr = S_OK;

Cleanup:
	if(hRegion)
		DeleteObject(hRegion);
	return hr;
}

IFACEMETHODIMP CTritonControl::ReactivateAndUndo ()
{
	return E_NOTIMPL;
}

HRESULT CTritonControl::Activate (bool fUIActivate, IOleClientSite* pActiveSite, HWND hwndParent, LPCRECT prcPosition)
{
	HRESULT hr;
	TStackRef<IOleClientSite> srClient(pActiveSite ? pActiveSite : static_cast<IOleClientSite*>(m_srClientSite));
	TStackRef<IOleInPlaceSite> srSite;
	bool fActivatedHere = false;
	if(m_frameDepth)
	{
		CheckIf(!m_frameParent || !PresentationWindow(), OLE_E_NOT_INPLACEACTIVE);
		if(fUIActivate)
		{
			HWND hwnd = PresentationWindow();
			Check(FrameRoot()->DoVerb(OLEIVERB_UIACTIVATE, NULL, NULL, 0, NULL, NULL));
			CheckIf(hwnd != PresentationWindow(), OLE_E_NOT_INPLACEACTIVE);
			m_fUIActive = true;
			FocusView();
		}
		hr = S_OK;
		goto Cleanup;
	}

	m_fChangingActivation = true;
	if(!m_hwnd && m_srInPlaceSite)
	{
		Check(DeactivateInPlace());
	}
	if(!m_srInPlaceSite)
	{
		CheckIf(!srClient, OLE_E_NOCONNECTION);
		Check(srClient.QueryInterface(&srSite));
		Check(srSite->CanInPlaceActivate());
		CheckIf(S_OK != hr, OLE_E_NOT_INPLACEACTIVE);
		Check(srSite->OnInPlaceActivate());
		m_srInPlaceSite = srSite;
		fActivatedHere = true;
		Check(CreateInPlaceWindow(srSite, hwndParent, prcPosition));
		Check(srClient->ShowObject());
		CheckIf(NULL == m_hwnd, OLE_E_NOT_INPLACEACTIVE);
	}
	if(fUIActivate && !m_fUIActive)
	{
		Check(m_srInPlaceSite->OnUIActivate());
		m_fUIActive = true;
		CheckIf(NULL == m_hwnd, OLE_E_NOT_INPLACEACTIVE);
		if(m_srInPlaceFrame)
		{
			m_fFrameActiveObject = SUCCEEDED(m_srInPlaceFrame->SetActiveObject(this, NULL));
		}
		CheckIf(NULL == m_hwnd, OLE_E_NOT_INPLACEACTIVE);
		if(m_srInPlaceDocument)
		{
			m_fDocumentActiveObject = SUCCEEDED(m_srInPlaceDocument->SetActiveObject(this, NULL));
		}
	}
	ShowWindow(m_hwnd, SW_SHOWNA);
	CheckIf(NULL == m_hwnd, OLE_E_NOT_INPLACEACTIVE);
	if(fUIActivate)
		SetFocus(m_hwnd);
	CheckIf(NULL == m_hwnd, OLE_E_NOT_INPLACEACTIVE);
	hr = S_OK;

Cleanup:
	if(FAILED(hr) && (fActivatedHere || !m_hwnd))
		DeactivateInPlace();
	m_fChangingActivation = false;
	return hr;
}

HRESULT CTritonControl::CreateInPlaceWindow (IOleInPlaceSite* pSite, HWND hwndParent, LPCRECT prcPosition)
{
	HRESULT hr;
	TStackRef<IOleInPlaceFrame> srFrame;
	TStackRef<IOleInPlaceUIWindow> srDocument;
	OLEINPLACEFRAMEINFO info = {0};
	RECT rcSite = {0};
	RECT rcClip = {0};

	if(NULL == hwndParent)
	{
		Check(pSite->GetWindow(&hwndParent));
	}
	CheckIf(!IsWindow(hwndParent), E_INVALIDARG);
	CheckIf(m_dwThread != GetWindowThreadProcessId(hwndParent, NULL), RPC_E_WRONG_THREAD);
	info.cb = sizeof(info);
	Check(pSite->GetWindowContext(&srFrame, &srDocument, &rcSite, &rcClip, &info));
	m_srInPlaceFrame.Attach(srFrame.Detach());
	m_srInPlaceDocument.Attach(srDocument.Detach());
	Check(CreateHostWindow(hwndParent));
	hr = SetObjectRects(prcPosition ? prcPosition : &rcSite, &rcClip);

Cleanup:
	return hr;
}

HRESULT CTritonControl::CreateHostWindow (HWND hwndParent)
{
	HRESULT hr;
	WNDCLASSW wc = {0};
	Check(m_renderer.Initialize());

	wc.style = CS_DBLCLKS;
	wc.lpfnWndProc = WindowProc;
	wc.hInstance = m_hInstance;
	wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
	wc.lpszClassName = c_wzTritonWindowClass;
	if(!RegisterClassW(&wc))
	{
		CheckIf(ERROR_CLASS_ALREADY_EXISTS != GetLastError(), HrEnsureLastError());
	}
	CheckIfGetLastError(!CreateWindowExW(0, c_wzTritonWindowClass, NULL, WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
		0, 0, 0, 0, hwndParent, NULL, m_hInstance, this));
	// A container can register its own target. Preserve activation in that case.
	hr = RegisterEditorDropTarget(NULL);
	if(DRAGDROP_E_ALREADYREGISTERED == hr || CO_E_NOTINITIALIZED == hr || E_OUTOFMEMORY == hr)
	{
		hr = S_OK;
	}

Cleanup:
	return hr;
}

HRESULT CTritonControl::DeactivateInPlace ()
{
	HRESULT hr = DeactivateUI();
	TStackRef<IOleInPlaceSite> srSite;
	if(m_hwnd && !DestroyWindow(m_hwnd))
	{
		if(SUCCEEDED(hr))
			hr = HrEnsureLastError();
	}
	if(!m_hwnd && m_srInPlaceSite)
	{
		m_srInPlaceFrame.Release();
		m_srInPlaceDocument.Release();
		srSite.Attach(m_srInPlaceSite.Detach());
		HRESULT hrSite = srSite->OnInPlaceDeactivate();
		if(SUCCEEDED(hr))
			hr = hrSite;
	}
	return hr;
}

HRESULT CTritonControl::DeactivateUI ()
{
	HRESULT hr = S_OK;
	m_clicks.Reset();
	if(m_srDocument)
	{
		m_srDocument->m_pointerListeners.ResetTarget();
	}
	if(m_fUIActive)
	{
		m_fUIActive = false;
		if(m_fDocumentActiveObject)
		{
			m_fDocumentActiveObject = false;
			m_srInPlaceDocument->SetActiveObject(NULL, NULL);
		}
		if(m_fFrameActiveObject)
		{
			m_fFrameActiveObject = false;
			m_srInPlaceFrame->SetActiveObject(NULL, NULL);
		}
		HWND focus = GetFocus();
		if(m_hwnd && (focus == m_hwnd || IsChild(m_hwnd, focus)))
		{
			SetFocus(GetParent(m_hwnd));
		}
		if(m_srInPlaceSite)
		{
			hr = m_srInPlaceSite->OnUIDeactivate(FALSE);
		}
	}
	return hr;
}

HRESULT CTritonControl::EnsureAdviseHolder ()
{
	if(m_srAdvise)
		return S_OK;
	return CreateOleAdviseHolder(&m_srAdvise);
}

VOID CTritonControl::StopEditCaret ()
{
	if(m_editCaretInterval)
	{
		StopDocumentTimer(TRITON_CARET_TIMER);
		m_editCaretInterval = 0;
	}
	if(m_fEditCaretVisible)
	{
		m_fEditCaretVisible = false;
		InvalidatePresentation();
	}
}

VOID CTritonControl::ResetEditCaret ()
{
	StopEditCaret();
	UpdateInlineSpelling();
	if(HasViewFocus() && m_srDocument)
	{
		CTritonSelection* selection = m_srDocument->IsDesignMode() ? m_srDocument->GetSelection() : NULL;
		sysint index = m_srDocument->FocusedTextField();
		const TritonFormControl* field = index >= 0 ? &m_srDocument->GetTextContent()->Forms()->Control(index) : NULL;
		if((field && field->selectionStart == field->selectionEnd) ||
			(selection && !selection->HasRange() && !selection->HasControls()))
		{
			m_fEditCaretVisible = true;
			m_editCaretTick = GetTickCount();
			UINT interval = GetCaretBlinkTime();
			if(interval && INFINITE != interval && SUCCEEDED(StartDocumentTimer(TRITON_CARET_TIMER, interval)))
			{
				m_editCaretInterval = interval;
			}
			InvalidatePresentation();
		}
	}
}

VOID CTritonControl::BlinkEditCaret ()
{
	// Ignore timer messages queued before the latest edit or focus change.
	DWORD elapsed = GetTickCount() - m_editCaretTick;
	if(m_editCaretInterval && elapsed >= m_editCaretInterval)
	{
		CTritonSelection* selection = m_srDocument && m_srDocument->IsDesignMode() ? m_srDocument->GetSelection() : NULL;
		sysint index = m_srDocument ? m_srDocument->FocusedTextField() : -1;
		const TritonFormControl* field = index >= 0 ? &m_srDocument->GetTextContent()->Forms()->Control(index) : NULL;
		if(!HasViewFocus() || (field ? field->selectionStart != field->selectionEnd :
			!selection || selection->HasRange() || selection->HasControls()))
		{
			StopEditCaret();
		}
		else
		{
			DWORD intervals = elapsed / m_editCaretInterval;
			m_editCaretTick += intervals * m_editCaretInterval;
			if(intervals % 2)
			{
				m_fEditCaretVisible = !m_fEditCaretVisible;
				if(IsFrameContext())
				{
					InvalidatePresentation();
					return;
				}
				RECT caret;
				bool visible;
				if(field)
				{
					visible = m_renderer.FormTextRect(*field, index, field->selectionEnd, field->textTrailing, caret);
				}
				else
				{
					bool after;
					sysint atomic = selection->AtomicCaret(after);
					visible = m_renderer.CaretClientRect(selection->Content(), selection->Focus(), selection->IsTrailing(), caret,
						atomic, after);
				}
				if(visible)
				{
					InflateRect(&caret, 1, 1);
					InvalidateRect(m_hwnd, &caret, FALSE);
				}
			}
		}
	}
}

bool CTritonControl::HitSelectionBoundary (INT x, INT y, TritonBoundary& boundary, UINT& offset, bool& trailing) const
{
	if(m_srDocument)
	{
		CTritonTextContent* content = m_srDocument->GetTextContent();
		bool text = false;
		const sysint element = m_renderer.ElementAtPoint(content, x, y, &text);
		if(!text && element >= 0 && content->ProjectsButtonLabel(element))
		{
			UINT first;
			UINT last;
			content->TextBounds(element, first, last);
			if(first == last)
			{
				boundary = content->ElementBoundary(element, ELEM_ADJ_AfterBegin);
				offset = first;
				trailing = false;
				return true;
			}
		}
		bool after = false;
		sysint atomic = text ? -1 : m_renderer.AtomicAtPoint(content, x, y, after);
		if(atomic >= 0)
		{
			boundary = content->ElementBoundary(atomic, after ? ELEM_ADJ_AfterEnd : ELEM_ADJ_BeforeBegin);
			offset = content->TextAtBoundary(boundary);
			trailing = after;
			return true;
		}
		BOOL fTrailing;
		if(S_OK == m_renderer.HitTestCaret(content, x, y, &offset, &fTrailing))
		{
			trailing = FALSE != fTrailing;
			offset = content->SnapTextOffset(offset, trailing);
			boundary = content->BoundaryAtText(offset, trailing);
			return true;
		}
	}
	return false;
}

bool CTritonControl::SelectAtPoint (LPARAM point, bool fExtend)
{
	TritonBoundary boundary;
	UINT offset;
	bool trailing;
	if(!m_srDocument || S_OK != PrepareDocumentLayout(m_srDocument->GetTextContent()) ||
		!HitSelectionBoundary(GET_X_LPARAM(point), GET_Y_LPARAM(point), boundary, offset, trailing))
	{
		return false;
	}
	CTritonSelection* selection = m_srDocument->GetSelection();
	if(fExtend || selection->HasRange() || selection->Content()->Boundaries().Compare(boundary, selection->FocusBoundary()))
	{
		m_srDocument->EndTypingSequence();
	}
	selection->SetCaretBoundary(boundary, offset, trailing, fExtend);
	ResetEditCaret();
	return true;
}

bool CTritonControl::SelectWordAtPoint (LPARAM point)
{
	if(!m_srDocument)
	{
		return false;
	}
	CTritonSelection* selection = m_srDocument->GetSelection();
	CTritonTextContent* content = selection->Content();
	INT x = GET_X_LPARAM(point);
	INT y = GET_Y_LPARAM(point);
	bool text;
	UINT offset;
	BOOL trailing;
	m_renderer.ElementAtPoint(content, x, y, &text);
	if(!text || S_OK != m_renderer.HitTestCaret(content, x, y, &offset, &trailing, true) ||
		!selection->SelectWord(offset, FALSE != trailing))
	{
		return false;
	}
	m_srDocument->EndTypingSequence();
	return true;
}

// Share the hit test with CSS, but also track native motion on plain pages.
// A false result means a callback superseded the input being processed.
bool CTritonControl::UpdatePointer (UINT message, LPARAM point, WPARAM keys)
{
	if(!m_srDocument)
	{
		return true;
	}
	CTritonTextContent* content = m_srDocument->GetTextContent();
	const bool style = content->HasPointerRules() || content->HasWindowlessForms();
	const bool motion = WM_MOUSEMOVE == message || WM_MOUSELEAVE == message;
	if(!style && !m_srDocument->m_pointerListeners.Active())
	{
		m_srDocument->m_pointerState.hovered = 0;
		m_srDocument->m_pointerState.active = 0;
		return true;
	}
	sysint hit = -1;
	TritonPointerState state = m_srDocument->m_pointerState;
	if(WM_MOUSELEAVE == message)
	{
		state.hovered = 0;
	}
	else if(WM_CANCELMODE == message || WM_CAPTURECHANGED == message)
	{
		state.active = 0;
	}
	else
	{
		RECT client;
		POINT at = {GET_X_LPARAM(point), GET_Y_LPARAM(point)};
		state.hovered = 0;
		if(ViewClientRect(client) && PtInRect(&client, at))
		{
			TRACKMOUSEEVENT tracking = {sizeof(tracking), TME_LEAVE, PresentationWindow(), 0};
			TrackMouseEvent(&tracking);
			bool text;
			hit = m_renderer.ElementAtPoint(content, at.x, at.y, &text);
			if(hit >= 0)
			{
				state.hovered = content->GetElement(hit).editId;
			}
		}
		if(WM_LBUTTONDOWN == message || WM_LBUTTONDBLCLK == message)
		{
			state.active = state.hovered;
		}
		else if(WM_LBUTTONUP == message)
		{
			state.active = 0;
		}
	}
	if(!(state == m_srDocument->m_pointerState))
	{
		m_srDocument->m_pointerState = state;
		if(style)
		{
			InvalidatePresentation();
		}
	}
	return !motion || m_srDocument->DispatchPointerMotion(hit, WM_MOUSEMOVE == message ? &point : NULL, keys);
}

VOID CTritonControl::CancelSelectionDrag ()
{
	CancelObjectResize();
	StopSelectionScroll();
	m_imagePress = -1;
	m_disclosurePress = 0;
	m_elementPress = 0;
	m_simplePress = 0;
	m_simplePressControl = 0;
	m_textPress = 0;
	m_textPressLabel = 0;
	m_fSelecting = false;
	m_fPendingSelectionDrag = false;
	m_linkDown = -1;
	m_viewScrollDrag = 0;
	m_scrollDragElement = 0;
	ReleaseViewCapture();
}

bool CTritonControl::SelectionDragThreshold (LPARAM point) const
{
	POINT start = {GET_X_LPARAM(m_labelDownPoint), GET_Y_LPARAM(m_labelDownPoint)};
	POINT current = {GET_X_LPARAM(point), GET_Y_LPARAM(point)};
	if(IsFrameContext() && (!ToScreenPoint(start) || !ToScreenPoint(current)))
	{
		return false;
	}
	return abs(current.x - start.x) >= GetSystemMetrics(SM_CXDRAG) ||
		abs(current.y - start.y) >= GetSystemMetrics(SM_CYDRAG);
}

bool CTritonControl::PromoteLabelSelection (LPARAM point)
{
	const bool simpleLabel = m_simplePress && m_simplePress != m_simplePressControl;
	if((!m_textPressLabel && !simpleLabel && !m_disclosurePress) || !SelectionDragThreshold(point))
	{
		return false;
	}
	const HWND hwnd = PresentationWindow();
	const ULONG_PTR load = m_nDocumentLoad;
	TStackRef<CTritonDocument> document(m_srDocument);
	m_textPress = 0;
	m_textPressLabel = 0;
	m_simplePress = 0;
	m_simplePressControl = 0;
	m_disclosurePress = 0;
	if(document)
	{
		document->FocusDomElement(-1, TritonEventPointer);
		if(load == m_nDocumentLoad && hwnd == PresentationWindow() && HasViewCapture() && SelectAtPoint(m_labelDownPoint, false))
		{
			m_fSelecting = true;
			return true;
		}
	}
	CancelSelectionDrag();
	return false;
}

VOID CTritonControl::StopSelectionScroll ()
{
	if(m_selectionTimer)
	{
		StopDocumentTimer(TRITON_SELECTION_TIMER);
		m_selectionTimer = false;
	}
}

VOID CTritonControl::TrackSelectionScroll (LPARAM point)
{
	m_selectionPoint = point;
	if(!m_selectionTimer && HasViewCapture())
	{
		m_selectionTimer = SUCCEEDED(StartDocumentTimer(TRITON_SELECTION_TIMER, 40));
	}
}

VOID CTritonControl::ScrollCapturedSelection ()
{
	TStackRef<CTritonControl> self(this);
	TStackRef<CTritonDocument> document(m_srDocument);
	if(!HasViewCapture() || !document || (!m_fSelecting && (!m_textPress || m_textPressLabel)))
	{
		StopSelectionScroll();
		return;
	}
	const ULONG_PTR load = m_nDocumentLoad;
	CTritonTextContent* content = document->GetTextContent();
	if(S_OK != PrepareDocumentLayout(content))
	{
		return;
	}
	POINT point = {GET_X_LPARAM(m_selectionPoint), GET_Y_LPARAM(m_selectionPoint)};
	if(IsFrameContext())
	{
		point = FrameRoot()->m_viewCapturePoint;
		if(!ToLocalPoint(point, false))
		{
			CancelSelectionDrag();
			return;
		}
		m_selectionPoint = MAKELPARAM(point.x, point.y);
	}
	if(m_fSelecting)
	{
		const FLOAT scale = 1.0f / m_renderer.CssToClientPixels(1.0f);
		FLOAT x;
		FLOAT y;
		m_renderer.ReadScroll(x, y);
		CTritonSelection* selection = document->GetSelection();
		sysint anchor = selection ? content->MapTextPosition(selection->Anchor(), false).iElement : -1;
		if(m_renderer.Display().ScrollDrag(anchor, point.x * scale, point.y * scale, x, y) ||
			(m_fFrameScrolling && m_renderer.ScrollSelection(m_hwnd, point)))
		{
			m_elementPress = 0;
			m_linkDown = -1;
			SelectAtPoint(m_selectionPoint, true);
			InvalidatePresentation();
		}
	}
	else
	{
		const sysint field = document->FocusedTextField();
		if(field >= 0 && document->FocusedDomElement() == document->FindDomIdentity(m_textPress) &&
			m_renderer.ScrollFormSelection(content->Forms()->Control(field), field, point) && load == m_nDocumentLoad)
		{
			DragFormText(WM_MOUSEMOVE, m_selectionPoint, 0);
		}
	}
}

sysint CTritonControl::DisclosureAtPoint (LPARAM point) const
{
	if(!m_srDocument || m_srDocument->IsDesignMode())
	{
		return -1;
	}
	bool text = false;
	sysint hit = m_renderer.ElementAtPoint(m_srDocument->GetTextContent(), GET_X_LPARAM(point), GET_Y_LPARAM(point), &text);
	return m_srDocument->DisclosureAt(hit, text);
}

bool CTritonControl::IsCurrentPress (CTritonDocument* document, HWND hwnd, ULONG_PTR load, ULONG generation) const
{
	return hwnd == PresentationWindow() && load == m_nDocumentLoad &&
		m_srDocument == document && generation == document->m_domGeneration;
}

// Keep the hit element as the event target, even when a containing row
// owns the tab stop. A false return suppresses the remaining mouse defaults.
// A zero identity leaves ordinary selection and link handling alone.
bool CTritonControl::BeginElementPress (LPARAM point, WPARAM state, ULONG& pressed)
{
	TStackRef<CTritonDocument> document(m_srDocument);
	if(!document->DomEvents().HasListeners() || document->IsDesignMode())
	{
		return true;
	}
	bool text;
	sysint hit = m_renderer.ElementAtPoint(document->GetTextContent(), GET_X_LPARAM(point), GET_Y_LPARAM(point), &text);
	if(!document->IsOrdinaryTarget(hit))
	{
		return true;
	}
	const HWND hwnd = PresentationWindow();
	const ULONG_PTR load = m_nDocumentLoad;
	const ULONG generation = document->m_domGeneration;
	const ULONG identity = document->GetTextContent()->GetElement(hit).editId;
	const ULONG serial = m_clicks.serial;
	CTritonDomEvent down(L"pointerdown", TritonEventPointer, true, true);
	down.CapturePointer(point, state);
	if(S_OK != document->DispatchDomEvent(hit, down) || serial != m_clicks.serial ||
		!IsCurrentPress(document, hwnd, load, generation))
	{
		return false;
	}
	hit = document->FindDomIdentity(identity);
	if(!document->IsOrdinaryTarget(hit))
	{
		return false;
	}
	sysint focus = hit;
	while(focus >= 0 && !document->CanFocusDomElement(focus, false))
	{
		focus = document->GetTextContent()->GetElement(focus).iParent;
	}
	document->FocusDomElement(focus, TritonEventPointer);
	if(serial != m_clicks.serial || !IsCurrentPress(document, hwnd, load, generation) ||
		!document->IsOrdinaryTarget(document->FindDomIdentity(identity)))
	{
		return false;
	}
	pressed = identity;
	return true;
}

VOID CTritonControl::ReleaseElementPress (LPARAM point, WPARAM state)
{
	TStackRef<CTritonDocument> document(m_srDocument);
	const HWND hwnd = PresentationWindow();
	const ULONG_PTR load = m_nDocumentLoad;
	const ULONG pressed = m_elementPress;
	if(!document || !HasViewCapture())
	{
		CancelSelectionDrag();
		return;
	}
	const ULONG generation = document->m_domGeneration;
	const bool selecting = m_fSelecting || m_fPendingSelectionDrag;
	if(selecting)
	{
		SelectAtPoint(point, m_fSelecting);
	}
	// Releasing our own capture synchronously sends WM_CAPTURECHANGED.
	// Preserve the pair locally, then guard against new input from callbacks.
	const bool current = pressed == m_elementPress && HasViewCapture();
	const ElementClicks clicks = m_clicks;
	CancelSelectionDrag();
	if(!current || !IsCurrentPress(document, hwnd, load, generation))
	{
		return;
	}
	DispatchElementRelease(document, pressed, clicks, point, state);
	if(selecting && IsCurrentPress(document, hwnd, load, generation))
	{
		document->NotifySelectionChanged();
	}
}

VOID CTritonControl::DispatchElementRelease (CTritonDocument* document, ULONG pressed, const ElementClicks& clicks,
	LPARAM point, WPARAM state)
{
	const HWND hwnd = PresentationWindow();
	const ULONG_PTR load = m_nDocumentLoad;
	const ULONG generation = document->m_domGeneration;
	const ULONG serial = m_clicks.serial;
	bool text;
	sysint hit = m_renderer.ElementAtPoint(document->GetTextContent(), GET_X_LPARAM(point), GET_Y_LPARAM(point), &text);
	if(!document->IsOrdinaryTarget(hit) || hit != document->FindDomIdentity(pressed))
	{
		return;
	}
	CTritonDomEvent up(L"pointerup", TritonEventPointer, true, true);
	up.CapturePointer(point, state);
	if(S_OK != document->DispatchDomEvent(hit, up) || serial != m_clicks.serial ||
		!IsCurrentPress(document, hwnd, load, generation))
	{
		return;
	}
	hit = document->FindDomIdentity(pressed);
	if(!document->IsOrdinaryTarget(hit))
	{
		return;
	}
	// Canceling a click affects its default, not the completed press.
	CTritonDomEvent click(L"click", TritonEventPointer, true, true);
	click.mouse = up.mouse;
	if(FAILED(document->DispatchDomEvent(hit, click)) || serial != m_clicks.serial ||
		!IsCurrentPress(document, hwnd, load, generation))
	{
		return;
	}
	hit = document->FindDomIdentity(pressed);
	if(!document->IsOrdinaryTarget(hit))
	{
		return;
	}
	if(!clicks.second)
	{
		m_clicks.first = pressed;
		m_clicks.load = load;
		m_clicks.generation = generation;
	}
	else if(pressed == clicks.first && load == clicks.load && generation == clicks.generation)
	{
		CTritonDomEvent twice(L"dblclick", TritonEventPointer, true, true);
		twice.mouse = up.mouse;
		document->DispatchDomEvent(hit, twice);
	}
}

// Resolve the target once for this message. Keyup resolves it again after
// keydown listeners and defaults (such as Tab) have had a chance to move focus.
bool CTritonControl::CancelKeyDefault (UINT message, WPARAM key, LPARAM flags)
{
	TStackRef<CTritonDocument> document(m_srDocument);
	if(!document || document->IsDesignMode() || !document->DomEvents().HasListeners())
	{
		return false;
	}
	const sysint focused = document->FocusedDomElement();
	const bool fallback = !document->CanFocusDomElement(focused, false);
	sysint element = focused;
	if(fallback)
	{
		// Leave system and IME input alone. HandleDialogEscape already
		// dispatches to the dialog when there is no focused element.
		if((WM_KEYDOWN != message && WM_KEYUP != message) || VK_PROCESSKEY == key || VK_PACKET == key)
		{
			return false;
		}
		element = document->KeyboardBodyTarget();
		if(element < 0 || (VK_ESCAPE == key && WM_KEYDOWN == message &&
			document->GetTextContent()->HasOpenDialogs() && document->DismissibleDialog(false) >= 0))
		{
			return false;
		}
	}
	const ULONG identity = document->GetTextContent()->GetElement(element).editId;
	const ULONG dialogs = document->m_dialogRevision;
	const ULONG focus = document->m_focusRevision;
	const ULONG generation = document->m_domGeneration;
	const ULONG_PTR load = m_nDocumentLoad;
	TStackRef<CTritonForms> forms(document->GetTextContent()->GetElement(element).iField >= 0 ?
		document->GetTextContent()->Forms() : NULL);
	const bool down = WM_KEYDOWN == message || WM_SYSKEYDOWN == message;
	CTritonDomEvent event(down ? L"keydown" : L"keyup", TritonEventKeyboard, true, true);
	event.CaptureKey(key, flags, IsComposing(), down);
	HRESULT hr = document->DispatchDomEvent(element, event);
	if(document != static_cast<CTritonDocument*>(m_srDocument) || load != m_nDocumentLoad ||
		generation != document->m_domGeneration)
	{
		return true;
	}
	bool canceled = S_OK != hr || document->m_focusRevision != focus || document->FocusedDomElement() != focused;
	if(fallback)
	{
		// Do not apply this key to a replacement view, a newly opened
		// dialog or a new focus owner, even if the callback did not cancel.
		canceled = canceled || dialogs != document->m_dialogRevision || document->KeyboardBodyTarget() != element ||
			document->GetTextContent()->GetElement(element).editId != identity;
	}
	else
	{
		canceled = canceled || (forms && forms != document->GetTextContent()->Forms()) ||
			!document->CanFocusDomElement(element, false);
	}
	if(canceled && !down && VK_SPACE == key)
	{
		m_disclosureSpace = 0;
		if(m_simpleSpace && document->m_pointerState.active == m_simpleSpace)
		{
			document->m_pointerState.active = 0;
			InvalidatePresentation();
		}
		m_simpleSpace = 0;
	}
	return canceled;
}

bool CTritonControl::HandleDisclosureKey (UINT message, WPARAM key, LPARAM flags)
{
	TStackRef<CTritonDocument> document(m_srDocument);
	if(!document || document->IsDesignMode() || (VK_RETURN != key && VK_SPACE != key) ||
		GetKeyState(VK_CONTROL) < 0 || GetKeyState(VK_MENU) < 0)
	{
		return false;
	}
	sysint target = document->FocusedDomElement();
	if(!document->IsDisclosureLabel(target))
	{
		m_disclosureSpace = 0;
		return false;
	}
	const ULONG identity = document->GetTextContent()->GetElement(target).editId;
	if(WM_KEYDOWN == message && !(flags & 0x40000000))
	{
		if(VK_SPACE == key)
		{
			m_disclosureSpace = identity;
		}
		else
		{
			document->ActivateDisclosure(target, TritonEventKeyboard);
		}
	}
	else if(WM_KEYUP == message)
	{
		const ULONG pressed = m_disclosureSpace;
		m_disclosureSpace = 0;
		if(VK_SPACE == key && pressed == identity)
		{
			document->ActivateDisclosure(target, TritonEventKeyboard);
		}
	}
	return true;
}

VOID CTritonControl::ReadViewPaint (CTritonTextContent* content, TritonViewportPaint& paint)
{
	CTritonSelection* pSelection = m_srDocument ? m_srDocument->GetSelection() : NULL;
	TritonSelectionGeometry& geometry = paint.selection;
	if(m_srDocument && HasViewFocus())
	{
		geometry.formField = m_srDocument->FocusedTextField() + 1;
		geometry.formCaret = m_fEditCaretVisible;
	}
	UpdateInlineSpelling();
	paint.spelling.Set(m_inlineSpelling);
	if(m_inlineSpelling)
	{
		m_inlineSpelling->SetGeometry(geometry);
	}
	if(pSelection)
	{
		geometry.anchor = pSelection->Anchor();
		geometry.focus = pSelection->Focus();
		geometry.trailing = pSelection->IsTrailing();
		geometry.caret = m_fEditCaretVisible && HasViewFocus() && m_srDocument->IsDesignMode();
		geometry.atomicCaret = pSelection->AtomicCaret(geometry.afterAtomic) + 1;
		TritonBoundary first;
		TritonBoundary last;
		pSelection->OrderedBoundaries(first, last);
		content->MarkupAtBoundary(first, geometry.markupFirst);
		content->MarkupAtBoundary(last, geometry.markupLast);
		if(!geometry.formField)
		{
			ReadComposition(geometry);
		}
		else
		{
			geometry.anchor = geometry.focus;
			geometry.markupFirst = geometry.markupLast;
			ReadFormComposition(geometry, paint.composition);
		}
		if(pSelection->HasControls() && m_srDocument->IsDesignMode() &&
			SUCCEEDED(PrepareDocumentLayout(content)))
		{
			ReadObjectOutlines(paint.outlines);
			if(paint.outlines.Length())
			{
				geometry.objectOutlines = &paint.outlines[0];
				geometry.objectCount = paint.outlines.Length();
				geometry.resizeHandles = 1 == geometry.objectCount && m_srDocument->m_fPositioning;
			}
		}
		if(m_fDropCaret && m_dropRevision == m_srDocument->Revision())
		{
			geometry.anchor = content->TextAtBoundary(m_dropCaret);
			geometry.focus = geometry.anchor;
			geometry.trailing = m_fDropTrailing;
			geometry.caret = true;
			geometry.atomicCaret = content->AtomicNeighbor(m_dropCaret, geometry.trailing, geometry.afterAtomic) + 1;
			geometry.markupLast = geometry.markupFirst;
		}
	}
	if(ReadFormPicker(paint.picker))
	{
		geometry.picker = &paint.picker;
	}
}

LRESULT CALLBACK CTritonControl::WindowProc (HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	if(WM_NCCREATE == uMsg)
	{
		CREATESTRUCTW* pCreate = reinterpret_cast<CREATESTRUCTW*>(lParam);
		CTritonControl* pControl = static_cast<CTritonControl*>(pCreate->lpCreateParams);
		SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(pControl));
		pControl->m_hwnd = hwnd;
		RegisterTritonSpellWindow(pControl->m_spellWindow, hwnd);
		pControl->m_accessibilityClosing = false;
		if(pControl->m_srDocument && pControl->m_srDocument->GetSelection())
		{
			pControl->m_srDocument->GetSelection()->SetWindow(hwnd);
		}
	}
	else if(WM_TRITON_DICTIONARY_CHANGED == uMsg)
	{
		CTritonControl* pControl = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if(pControl && pControl->m_inlineSpelling && pControl->m_srDocument &&
			!pControl->m_inlineSpelling->IsCurrent(*pControl->m_srDocument, pControl->m_nDocumentLoad))
		{
			pControl->UpdateInlineSpelling();
			InvalidateRect(hwnd, NULL, FALSE);
		}
		return 0;
	}
	else if(WM_GETOBJECT == uMsg && (static_cast<LONG>(lParam) == OBJID_CLIENT || static_cast<LONG>(lParam) == UiaRootObjectId))
	{
		CTritonControl* pControl = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		TStackRef<CTritonControl> self(pControl);
		if(pControl && SUCCEEDED(pControl->EnsureAccessibility()))
		{
			return pControl->m_accessibility->GetObject(wParam, lParam);
		}
	}
	else if(WM_DESTROY == uMsg)
	{
		CTritonControl* pControl = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		TStackRef<CTritonControl> self(pControl);
		if(pControl)
		{
			bool changing = pControl->m_fChangingActivation;
			pControl->m_fChangingActivation = true;
			pControl->CancelDocumentLoad();
			if(pControl->m_findWindow)
			{
				DestroyWindow(pControl->m_findWindow);
			}
			if(pControl->m_srDocument)
			{
				pControl->m_srDocument->CloseFind(true);
			}
			pControl->ResetInlineSpelling();
			pControl->StopEditCaret();
			pControl->CloseAccessibility();
			pControl->m_fChangingActivation = changing;
		}
	}
	else if(WM_NCDESTROY == uMsg)
	{
		CTritonControl* pControl = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if(pControl)
		{
			TStackRef<CTritonControl> srControl(pControl);
			bool changing = pControl->m_fChangingActivation;
			pControl->m_fChangingActivation = true;
			SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
			UnregisterTritonSpellWindow(pControl->m_spellWindow);
			pControl->CloseAccessibility();
			pControl->StopTextServices();
			pControl->RevokeEditorDropTarget();
			pControl->CancelSelectionDrag();
			pControl->CloseFormPicker();
			pControl->RetireViewInput();
			pControl->DetachInlineFrames(pControl->m_srDocument);
			if(pControl->m_srDocument && pControl->m_srDocument->GetSelection())
			{
				pControl->m_srDocument->GetSelection()->SetWindow(NULL);
			}
			pControl->ClearFrameWork();
			pControl->m_hwnd = NULL;
			pControl->m_viewEventPosted = false;
			pControl->m_renderer.ResetWindow();
			pControl->m_fChangingActivation = changing;
			if(!changing)
			{
				pControl->Close(OLECLOSE_NOSAVE);
			}
		}
	}
	else if(WM_TRITON_VIEW_EVENTS == uMsg)
	{
		TStackRef<CTritonControl> control(reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA)));
		if(control)
		{
			control->m_viewEventPosted = false;
			if(!control->m_viewEventHold && control->m_srDocument)
			{
				++control->m_viewEventHold;
				TStackRef<CTritonDocument> document(control->m_srDocument);
				document->DeliverGeometryEvents();
				document->DeliverScrollEvents();
				document->DeliverFieldSelectionEvents(true);
				--control->m_viewEventHold;
				control->PostViewEvents();
			}
		}
		return 0;
	}
	else if(WM_TRITON_DISCLOSURE == uMsg)
	{
		CTritonControl* control = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if(control && control->m_srDocument)
		{
			control->m_srDocument->DeliverDisclosureToggles();
		}
		return 0;
	}
	else if(WM_TRITON_ACCESSIBILITY == uMsg)
	{
		CTritonControl* pControl = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		TStackRef<CTritonControl> self(pControl);
		if(pControl)
		{
			pControl->DeliverAccessibility();
		}
		return 0;
	}
	else if(WM_TRITON_TEXT_SERVICES == uMsg)
	{
		CTritonControl* pControl = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if(pControl)
		{
			TStackRef<CTritonControl> focused(pControl->FocusedView());
			focused->UpdateTextServices();
		}
		return 0;
	}
	else if(WM_TRITON_FRAME_WORK == uMsg || (WM_TIMER == uMsg && TRITON_FRAME_TIMER == wParam))
	{
		CTritonControl* control = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if(control)
		{
			TStackRef<CTritonControl> self(control);
			if(WM_TIMER == uMsg)
			{
				control->DispatchFrameTimer();
			}
			else
			{
				control->DispatchFrameWork(wParam);
			}
		}
		return 0;
	}
	else if(WM_TRITON_LOAD_DOCUMENT == uMsg)
	{
		CTritonControl* pControl = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if(pControl)
		{
			pControl->ProcessDocument(static_cast<ULONG_PTR>(wParam));
		}
		return 0;
	}
	else if(WM_TIMER == uMsg && (TRITON_URL_TIMER == wParam || TRITON_IFRAME_TIMER == wParam))
	{
		CTritonControl* pControl = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if(pControl)
		{
			if(TRITON_URL_TIMER == wParam)
			{
				pControl->PollUrlLoad();
			}
			else
			{
				pControl->PollInlineFrames();
			}
		}
		return 0;
	}
	else if(WM_PAINT == uMsg)
	{
		CTritonControl* pControl = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if(pControl)
		{
			TStackRef<CTritonControl> srControl(pControl);
			++pControl->m_viewEventHold;
			pControl->RefreshViewport();
			if(hwnd == pControl->m_hwnd)
			{
				TStackRef<CTritonTextContent> srContent(pControl->m_srDocument ? pControl->m_srDocument->GetTextContent() : NULL);
				TritonViewportPaint paint;
				pControl->ReadViewPaint(srContent, paint);
				pControl->m_renderer.Paint(hwnd, srContent, &paint.selection, pControl);
				pControl->ValidateViewInput();
				if(hwnd == pControl->m_hwnd && pControl->m_fFrameScrolling)
				{
					pControl->m_renderer.UpdateScrollBars(hwnd);
				}
			}
			--pControl->m_viewEventHold;
			pControl->PostViewEvents();
			return 0;
		}
	}
	else if(WM_TRITON_CONNECTIVITY == uMsg)
	{
		CTritonControl* control = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if(control && control->m_srDocument)
		{
			TStackRef<CTritonControl> self(control);
			control->m_srDocument->OnConnectivityChange();
		}
		return 0;
	}
	else if(WM_TIMER == uMsg && TRITON_SCRIPT_TIMER == wParam)
	{
		CTritonControl* control = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if(control && control->m_srDocument)
		{
			TStackRef<CTritonControl> self(control);
			control->m_srDocument->RunScriptTimer();
		}
		return 0;
	}
	else if(WM_TIMER == uMsg && CTritonWindowRenderer::RetryTimer == wParam)
	{
		CTritonControl* control = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if(control)
		{
			control->m_renderer.RetryPaint(hwnd);
		}
		return 0;
	}
	else if(WM_TIMER == uMsg && TRITON_SELECTION_TIMER == wParam)
	{
		CTritonControl* control = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if(control)
		{
			control->ScrollCapturedSelection();
		}
		return 0;
	}
	else if(WM_TIMER == uMsg && TRITON_DROP_TIMER == wParam)
	{
		CTritonControl* control = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if(control)
		{
			control->ScrollEditorDrop();
		}
		return 0;
	}
	else if(WM_TIMER == uMsg && TRITON_CARET_TIMER == wParam)
	{
		CTritonControl* pControl = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if(pControl)
		{
			pControl->BlinkEditCaret();
		}
		return 0;
	}
	else if(WM_TIMER == uMsg && TRITON_VIEWPORT_TIMER == wParam)
	{
		InvalidateRect(hwnd, NULL, FALSE);
		return 0;
	}
	else if(WM_TIMER == uMsg && TRITON_SPELL_TIMER == wParam)
	{
		CTritonControl* control = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if(control)
		{
			control->PollInlineSpelling();
		}
		return 0;
	}
	else if(WM_ERASEBKGND == uMsg)
	{
		return TRUE;
	}
	else if(WM_SETCURSOR == uMsg && HTCLIENT == LOWORD(lParam) && hwnd == reinterpret_cast<HWND>(wParam))
	{
		CTritonControl* pControl = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		POINT point;
		if(pControl && pControl->m_srDocument && GetCursorPos(&point) && ScreenToClient(hwnd, &point))
		{
			TStackRef<CTritonControl> root(pControl);
			pControl = root->m_viewCapture ? root->m_viewCapture : root->ViewAtPoint(point);
			if(!pControl->ToLocalPoint(point, false))
			{
				return DefWindowProcW(hwnd, uMsg, wParam, lParam);
			}
			if(pControl->ObjectResizeCursor(MAKELPARAM(point.x, point.y)))
			{
				return TRUE;
			}
			CTritonTextContent* content = pControl->m_srDocument->GetTextContent();
			bool text;
			sysint index = pControl->m_renderer.ElementAtPoint(content, point.x, point.y, &text);
			TritonCssCursor cursor = index >= 0 ? content->GetElement(index).style.cursor : CssCursorAuto;
			if(CssCursorAuto == cursor)
			{
				sysint link = content->LinkElement(index);
				if(!pControl->m_srDocument->IsDesignMode() && ((link >= 0 &&
					!TStrMatchLeftIChecked(content->GetElement(link).bstrHref, SLP(L"javascript:"))) ||
					pControl->m_srDocument->RetryableImage(index) >= 0 ||
					pControl->m_srDocument->DisclosureAt(index, text) >= 0))
				{
					cursor = CssCursorPointer;
				}
				else
				{
					cursor = text ? CssCursorText : CssCursorDefault;
				}
			}
			static const PCWSTR cursors[] = {IDC_ARROW, IDC_ARROW, IDC_HAND, IDC_IBEAM, IDC_CROSS, IDC_SIZEALL,
				IDC_WAIT, IDC_APPSTARTING, IDC_HELP, IDC_NO};
			SetCursor(LoadCursorW(NULL, cursors[cursor]));
			return TRUE;
		}
	}
	else if(WM_SHOWWINDOW == uMsg && !wParam)
	{
		CTritonControl* control = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if(control && control->m_srDocument)
		{
			control->m_srDocument->m_scrollEvents.Clear();
			control->m_srDocument->ResetGeometryBaselines();
			control->m_srDocument->DeliverFieldSelectionEvents(false);
		}
	}
	else if(WM_SIZE == uMsg || WM_MOVE == uMsg || (WM_SHOWWINDOW == uMsg && wParam))
	{
		if(WM_MOVE != uMsg)
		{
			InvalidateRect(hwnd, NULL, FALSE);
		}
		CTritonControl* control = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if(control)
		{
			if(control->m_srDocument && control->m_srDocument->m_geometryWatches.Length() &&
				(WM_SHOWWINDOW == uMsg || (WM_SIZE == uMsg && (control->m_viewEventHold || control->m_srDocument->m_boundsWatches))))
			{
				// An empty viewport and a return to the previous size may
				// both reuse the last layout, yet change clipped bounds.
				// Showing restores the baseline after WS_VISIBLE is set.
				// A listener resizing the host can defer layout until paint.
				// Include that change in the same feedback limit as DOM edits.
				control->m_srDocument->m_layoutPending = true;
				control->PostViewEvents();
			}
			control->FocusedView()->QueueTextServicesUpdate();
		}
	}
	else if(WM_DISPLAYCHANGE == uMsg)
	{
		CTritonControl* control = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if(control)
		{
			control->m_renderer.DisplayChanged(hwnd);
		}
	}
	else if(WM_DPICHANGED == uMsg || WM_DPICHANGED_AFTERPARENT == uMsg)
	{
		CTritonControl* pControl = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if(pControl)
		{
			pControl->m_renderer.DpiChanged(hwnd, WM_DPICHANGED == uMsg ? LOWORD(wParam) : 0);
			pControl->FocusedView()->QueueTextServicesUpdate();
		}
		return 0;
	}
	CTritonControl* control = reinterpret_cast<CTritonControl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
	if(control)
	{
		switch(uMsg)
		{
		case WM_HSCROLL:
		case WM_VSCROLL:
		case WM_SETFOCUS:
		case WM_KILLFOCUS:
			return HandleViewInput(control, hwnd, uMsg, wParam, lParam);
		case WM_IME_STARTCOMPOSITION:
		case WM_IME_COMPOSITION:
		case WM_IME_ENDCOMPOSITION:
		case WM_IME_NOTIFY:
			return HandleViewInput(control->FocusedView(), hwnd, uMsg, wParam, lParam);
		case WM_MOUSEWHEEL:
		case WM_MOUSEHWHEEL:
		case WM_CONTEXTMENU:
		case WM_LBUTTONDOWN:
		case WM_LBUTTONDBLCLK:
		case WM_MOUSEMOVE:
		case WM_LBUTTONUP:
		case WM_MOUSELEAVE:
		case WM_CANCELMODE:
		case WM_CAPTURECHANGED:
		case WM_GETDLGCODE:
		case WM_CHAR:
		case WM_SYSKEYDOWN:
		case WM_SYSKEYUP:
		case WM_KEYDOWN:
		case WM_KEYUP:
		case WM_COPY:
		case WM_CUT:
		case WM_PASTE:
		case WM_UNDO:
			{
				LRESULT result;
				if(control->RouteViewInput(hwnd, uMsg, wParam, lParam, result))
				{
					return result;
				}
			}
			break;
		}
	}
	return DefWindowProcW(hwnd, uMsg, wParam, lParam);
}

LRESULT CTritonControl::HandleViewInput (CTritonControl* pControl, HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	if((WM_HSCROLL == uMsg || WM_VSCROLL == uMsg) && !lParam)
	{
		if(pControl && pControl->m_fFrameScrolling)
		{
			pControl->m_renderer.ScrollBar(hwnd, WM_HSCROLL == uMsg, LOWORD(wParam));
			return 0;
		}
	}
	else if(WM_CONTEXTMENU == uMsg && reinterpret_cast<HWND>(wParam) == hwnd)
	{
		if(pControl)
		{
			pControl->CloseFormPicker();
			pControl->ShowContextMenu(lParam);
			return 0;
		}
	}
	else if(WM_LBUTTONDOWN == uMsg || WM_LBUTTONDBLCLK == uMsg)
	{
		if(pControl)
		{
			TStackRef<CTritonControl> srControl(pControl);
			if(pControl->HandleFormPickerPointer(uMsg, lParam))
			{
				return 0;
			}
			pControl->UpdatePointer(uMsg, lParam);
			if(pControl->m_inlineSpelling)
			{
				pControl->m_inlineSpelling->CancelMenu();
			}
			if(pControl->m_accessibility)
			{
				pControl->m_accessibility->ClearLinkFocus();
			}
			pControl->DoVerb(OLEIVERB_UIACTIVATE, NULL, NULL, 0, NULL, NULL);
			if(hwnd == pControl->PresentationWindow())
			{
				if(!pControl->FocusView() || hwnd != pControl->PresentationWindow())
				{
					return 0;
				}
				UpdateWindow(hwnd);
				if(hwnd != pControl->PresentationWindow())
				{
					return 0;
				}
				// A listener may have replaced the live tree before the
				// window painted. All press paths must hit the current tree.
				if(pControl->m_srDocument && pControl->m_srDocument->DomEvents().HasListeners() &&
					pControl->m_renderer.Display().Content() != pControl->m_srDocument->GetTextContent() &&
					S_OK != pControl->PrepareDocumentLayout(pControl->m_srDocument->GetTextContent()))
				{
					return 0;
				}
				// This is a renderer action. Do not follow an enclosing link, activate
				// a label or let an authored click simulate permission to retry.
				if(pControl->m_srDocument && pControl->m_srDocument->GetTextContent()->HasImageNotices())
				{
					TStackRef<CTritonDocument> document(pControl->m_srDocument);
					bool text;
					const sysint hit = pControl->m_renderer.ElementAtPoint(document->GetTextContent(),
						GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), &text);
					const sysint image = document->RetryableImage(hit);
					if(image >= 0)
					{
						if(WM_LBUTTONDOWN == uMsg && !(wParam & (MK_SHIFT | MK_CONTROL)))
						{
							const ULONG identity = document->GetTextContent()->GetElement(hit).editId;
							const ULONG_PTR load = pControl->m_nDocumentLoad;
							const ULONG generation = document->m_domGeneration;
							document->FocusDomElement(hit, TritonEventPointer);
							if(pControl->IsCurrentPress(document, hwnd, load, generation) &&
								document->RetryableImage(document->FindDomIdentity(identity)) == image && pControl->CaptureView())
							{
								pControl->m_imagePress = image;
								pControl->m_imageElement = identity;
								pControl->m_labelDownPoint = lParam;
							}
						}
						return 0;
					}
				}
				ULONG pressed = 0;
				if(pControl->HandleNumberPointer(lParam, wParam) ||
					pControl->PressSimpleForm(lParam, wParam, WM_LBUTTONDBLCLK == uMsg || 0 != (wParam & MK_SHIFT)))
				{
					return 0;
				}
				if(pControl->PressFormText(lParam, wParam, WM_LBUTTONDBLCLK == uMsg, 0 != (wParam & MK_SHIFT)))
				{
					return 0;
				}
				if(pControl->m_srDocument)
				{
					TStackRef<CTritonDocument> document(pControl->m_srDocument);
					sysint label = WM_LBUTTONDOWN == uMsg && !(wParam & (MK_SHIFT | MK_CONTROL)) ?
						pControl->DisclosureAtPoint(lParam) : -1;
					if(label >= 0)
					{
						const ULONG identity = document->GetTextContent()->GetElement(label).editId;
						const ULONG_PTR load = pControl->m_nDocumentLoad;
						CTritonDomEvent event(L"pointerdown", TritonEventPointer, true, true);
						event.CapturePointer(lParam, wParam);
						if(S_OK == document->DispatchDomEvent(label, event) && load == pControl->m_nDocumentLoad && hwnd == pControl->PresentationWindow())
						{
							document->FocusDomElement(document->FindDomIdentity(identity), TritonEventPointer);
							if(load == pControl->m_nDocumentLoad && hwnd == pControl->PresentationWindow())
							{
								pControl->m_disclosurePress = pControl->CaptureView() ? identity : 0;
								pControl->m_labelDownPoint = lParam;
							}
						}
						return 0;
					}
					if(!pControl->BeginElementPress(lParam, wParam, pressed))
					{
						return 0;
					}
					if(!pressed)
					{
						document->FocusDomElement(-1, TritonEventPointer);
					}
					if(hwnd != pControl->PresentationWindow() || document != static_cast<CTritonDocument*>(pControl->m_srDocument))
					{
						return 0;
					}
				}
				if(WM_LBUTTONDBLCLK == uMsg && !(wParam & (MK_SHIFT | MK_CONTROL)) && pControl->SelectWordAtPoint(lParam))
				{
					pControl->CancelSelectionDrag();
					// Track the release without starting a drag that would
					// collapse the word selected on the second press.
					if(pressed && pControl->CaptureView())
					{
						pControl->m_labelDownPoint = lParam;
						pControl->m_elementPress = pressed;
					}
					if(pControl->m_srDocument)
					{
						pControl->m_srDocument->NotifySelectionChanged();
					}
					return 0;
				}
				if(!(wParam & MK_SHIFT) && pControl->PressObject(lParam, 0 != (wParam & MK_CONTROL)))
				{
					return 0;
				}
				if(!(wParam & MK_SHIFT) && pControl->PointInSelection(lParam))
				{
					pControl->m_labelDownPoint = lParam;
					pControl->m_fPendingSelectionDrag = pControl->CaptureView();
					pControl->m_elementPress = pControl->m_fPendingSelectionDrag ? pressed : 0;
					return 0;
				}
				bool fSelected = pControl->SelectAtPoint(lParam, 0 != (wParam & MK_SHIFT));
				// Reflow during pointerdown must never start a link gesture.
				pControl->m_linkDown = pressed || (wParam & MK_SHIFT) ? -1 : pControl->LinkAtPoint(lParam);
				if(fSelected || pControl->m_linkDown >= 0 || pressed)
				{
					pControl->m_labelDownPoint = lParam;
					const bool captured = pControl->CaptureView();
					pControl->m_fSelecting = captured && (fSelected || pControl->m_linkDown >= 0);
					pControl->m_elementPress = captured ? pressed : 0;
				}
			}
		}
		return 0;
	}
	else if(WM_MOUSEMOVE == uMsg || WM_LBUTTONUP == uMsg || WM_MOUSELEAVE == uMsg)
	{
		TStackRef<CTritonControl> pickerOwner(pControl);
		if(pControl && pControl->HandleFormPickerPointer(uMsg, lParam))
		{
			if(WM_MOUSEMOVE == uMsg && pControl->m_srDocument)
			{
				pControl->m_srDocument->DispatchPointerMotion(-1, &lParam, wParam);
			}
			return 0;
		}
		if(pControl && !pControl->UpdatePointer(uMsg, lParam, wParam))
		{
			return 0;
		}
		if(WM_MOUSELEAVE == uMsg)
		{
			return 0;
		}
		if(pControl && pControl->m_imagePress >= 0)
		{
			const bool drag = pControl->SelectionDragThreshold(lParam);
			if(WM_LBUTTONUP == uMsg || drag)
			{
				TStackRef<CTritonDocument> document(pControl->m_srDocument);
				const sysint image = pControl->m_imagePress;
				const ULONG identity = pControl->m_imageElement;
				const ULONG_PTR load = pControl->m_nDocumentLoad;
				pControl->CancelSelectionDrag();
				if(!drag && document && load == pControl->m_nDocumentLoad && document == pControl->m_srDocument)
				{
					bool text;
					const sysint hit = pControl->m_renderer.ElementAtPoint(document->GetTextContent(),
						GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), &text);
					if(hit == document->FindDomIdentity(identity) && document->RetryableImage(hit) == image)
					{
						pControl->RetryImage(image);
					}
				}
			}
			return 0;
		}
		if(pControl)
		{
			pControl->PromoteLabelSelection(lParam);
		}
		if(pControl && pControl->m_textPress)
		{
			TStackRef<CTritonControl> self(pControl);
			pControl->DragFormText(uMsg, lParam, wParam);
			return 0;
		}
		if(pControl && pControl->m_simplePress)
		{
			if(WM_LBUTTONUP == uMsg)
			{
				TStackRef<CTritonControl> self(pControl);
				pControl->ReleaseSimpleForm(lParam, wParam);
			}
			return 0;
		}
		if(pControl && pControl->m_disclosurePress)
		{
			TStackRef<CTritonControl> self(pControl);
			TStackRef<CTritonDocument> document(pControl->m_srDocument);
			const ULONG pressed = pControl->m_disclosurePress;
			const ULONG_PTR load = pControl->m_nDocumentLoad;
			bool drag = pControl->SelectionDragThreshold(lParam);
			if(WM_LBUTTONUP == uMsg || drag)
			{
				pControl->CancelSelectionDrag();
			}
			if(WM_LBUTTONUP == uMsg && !drag && document && load == pControl->m_nDocumentLoad)
			{
				sysint label = pControl->DisclosureAtPoint(lParam);
				if(label >= 0 && label == document->FindDomIdentity(pressed))
				{
					CTritonDomEvent event(L"pointerup", TritonEventPointer, true, true);
					event.CapturePointer(lParam, wParam);
					if(S_OK == document->DispatchDomEvent(label, event) && load == pControl->m_nDocumentLoad)
					{
						document->ActivateDisclosure(document->FindDomIdentity(pressed), TritonEventPointer, &event.mouse);
					}
				}
			}
			return 0;
		}
		if(pControl && pControl->m_resizeEdges)
		{
			TStackRef<CTritonControl> self(pControl);
			pControl->DragObjectResize(uMsg, lParam);
			return 0;
		}
		if(pControl && pControl->m_elementPress)
		{
			// Once the drag threshold is crossed, returning to the start
			// point must not turn a selection gesture back into a click.
			if(pControl->SelectionDragThreshold(lParam))
			{
				pControl->m_elementPress = 0;
				if(!pControl->m_fSelecting && !pControl->m_fPendingSelectionDrag)
				{
					pControl->CancelSelectionDrag();
				}
			}
			else if(WM_LBUTTONUP == uMsg)
			{
				pControl->ReleaseElementPress(lParam, wParam);
				return 0;
			}
		}
		if(pControl && pControl->m_fPendingSelectionDrag)
		{
			TStackRef<CTritonControl> srControl(pControl);
			if(WM_LBUTTONUP == uMsg)
			{
				pControl->CancelSelectionDrag();
				pControl->SelectAtPoint(lParam, false);
				if(pControl->m_srDocument)
				{
					pControl->m_srDocument->NotifySelectionChanged();
				}
			}
			else if(pControl->SelectionDragThreshold(lParam))
			{
				pControl->StartSelectionDrag();
			}
			return 0;
		}
		if(pControl && pControl->m_fSelecting)
		{
			TStackRef<CTritonControl> srControl(pControl);
			if(pControl->m_linkDown >= 0 && pControl->SelectionDragThreshold(lParam))
			{
				pControl->m_linkDown = -1;
			}
			pControl->SelectAtPoint(lParam, true);
			if(WM_MOUSEMOVE == uMsg)
			{
				pControl->TrackSelectionScroll(lParam);
			}
			if(WM_LBUTTONUP == uMsg)
			{
				sysint link = pControl->m_linkDown;
				pControl->CancelSelectionDrag();
				if(link >= 0 && pControl->LinkAtPoint(lParam) == link)
				{
					pControl->FollowLink(link);
				}
				else if(pControl->m_srDocument)
				{
					pControl->m_srDocument->NotifySelectionChanged();
				}
			}
			return 0;
		}
	}
	else if(WM_CANCELMODE == uMsg || WM_CAPTURECHANGED == uMsg)
	{
		if(pControl)
		{
			pControl->UpdatePointer(uMsg, lParam);
			if(WM_CANCELMODE == uMsg)
			{
				pControl->CloseFormPicker();
				pControl->CancelSelectionDrag();
			}
			else
			{
				pControl->CancelObjectResize();
				pControl->StopSelectionScroll();
				pControl->m_fSelecting = false;
				pControl->m_viewScrollDrag = 0;
				pControl->m_scrollDragElement = 0;
				pControl->m_fPendingSelectionDrag = false;
				pControl->m_imagePress = -1;
				pControl->m_disclosurePress = 0;
				pControl->m_elementPress = 0;
				pControl->m_simplePress = 0;
				pControl->m_simplePressControl = 0;
				pControl->m_textPress = 0;
				pControl->m_textPressLabel = 0;
				pControl->m_linkDown = -1;
			}
		}
	}
	else if(WM_SETFOCUS == uMsg || WM_KILLFOCUS == uMsg)
	{
		TStackRef<CTritonControl> self(pControl);
		LRESULT result = DefWindowProcW(hwnd, uMsg, wParam, lParam);
		if(pControl)
		{
			pControl->m_highSurrogate = 0;
			if(WM_SETFOCUS == uMsg && hwnd == pControl->PresentationWindow())
			{
				pControl->FrameRoot()->m_spellFocus = hwnd;
				pControl->RestoreViewFocus();
				pControl->NotifyAccessibility(TritonAccessibleFocus);
				if(pControl->m_frameParent && pControl->m_frameParent->m_srDocument)
				{
					pControl->m_frameParent->m_srDocument->FocusDomElement(pControl->m_frameElement, TritonEventNative);
				}
			}
			else
			{
				pControl->m_clicks.Reset();
				pControl->BlurView();
				pControl->CloseFormPicker();
				pControl->CancelSelectionDrag();
				pControl->m_disclosureSpace = 0;
				if(pControl->m_srDocument && (!wParam || !IsChild(hwnd, reinterpret_cast<HWND>(wParam))))
				{
					pControl->m_srDocument->FocusDomElement(-1, TritonEventNative);
				}
				CTritonControl* parent = pControl->m_frameParent;
				if(parent && parent->m_srDocument && parent->m_hwnd != reinterpret_cast<HWND>(wParam) &&
					!IsChild(parent->m_hwnd, reinterpret_cast<HWND>(wParam)))
				{
					parent->m_srDocument->FocusDomElement(-1, TritonEventNative);
				}
				if(pControl->m_inlineSpelling)
				{
					pControl->m_inlineSpelling->CancelMenu();
				}
				pControl->StopEditCaret();
				if(pControl->m_accessibility)
				{
					pControl->m_accessibility->ClearLinkFocus();
				}
				pControl->UpdateTextServices();
				pControl->StopTextServices();
			}
		}
		InvalidateRect(hwnd, NULL, FALSE);
		return result;
	}
	else if(WM_IME_STARTCOMPOSITION == uMsg || WM_IME_COMPOSITION == uMsg || WM_IME_ENDCOMPOSITION == uMsg || WM_IME_NOTIFY == uMsg)
	{
		if(pControl && pControl->HasViewFocus() && pControl->HandleIme(uMsg, wParam, lParam))
		{
			return 0;
		}
	}
	else if(WM_GETDLGCODE == uMsg)
	{
		CTritonDocument* document = pControl ? static_cast<CTritonDocument*>(pControl->m_srDocument) : NULL;
		const bool backwards = GetKeyState(VK_SHIFT) < 0;
		const bool tab = pControl && pControl->TraverseViewTab(backwards, false);
		return DLGC_WANTARROWS | (tab ? DLGC_WANTTAB : 0) |
			(document && (document->IsDesignMode() || document->FocusedDomElement() >= 0) ? DLGC_WANTCHARS : 0) |
			(pControl && pControl->m_picker.identity ? DLGC_WANTALLKEYS : 0);
	}
	else if(WM_CHAR == uMsg)
	{
		TStackRef<CTritonDocument> document(pControl ? static_cast<CTritonDocument*>(pControl->m_srDocument) : NULL);
		TStackRef<CTritonControl> self(pControl);
		if(pControl && pControl->m_cancelledFormKey == ((lParam & 0x01ff0000) | 1))
		{
			return 0;
		}
		if(pControl && (pControl->HandleFormPickerChar(wParam) || pControl->FormTextChar(wParam, lParam)))
		{
			return 0;
		}
		if(document && document->IsDesignMode() && wParam <= 0xffff)
		{
			if(pControl->m_fImeComposing ||
				(pControl->m_textServiceScan && pControl->m_textServiceScan == (lParam & 0x01ff0000)))
			{
				return 0;
			}
			WCHAR character = static_cast<WCHAR>(wParam);
			if(0xd800 <= character && character <= 0xdbff)
			{
				pControl->m_highSurrogate = character;
				return 0;
			}
			WCHAR previous = pControl->m_highSurrogate;
			pControl->m_highSurrogate = 0;
			if(0xdc00 <= character && character <= 0xdfff)
			{
				if(previous)
				{
					WCHAR pair[] = {previous, character};
					document->InsertKeyboardText(pair, ARRAYSIZE(pair));
				}
				return 0;
			}
			if(L'\r' == character)
			{
				TStackRef<CTritonControl> self(pControl);
				if(SUCCEEDED(document->InsertKeyboardBreak(GetKeyState(VK_SHIFT) < 0)) && hwnd == pControl->PresentationWindow() &&
					document == static_cast<CTritonDocument*>(pControl->m_srDocument) &&
					pControl->m_fFrameScrolling &&
					SUCCEEDED(pControl->PrepareDocumentLayout(document->GetTextContent())))
				{
					CTritonSelection* selection = document->GetSelection();
					pControl->m_renderer.RevealCaret(pControl->m_hwnd, selection->Focus(), selection->IsTrailing(), 0);
					pControl->InvalidatePresentation();
				}
				return 0;
			}
			if(character >= L' ')
			{
				document->InsertKeyboardText(&character, 1);
				return 0;
			}
			if(L'\b' == character || L'\t' == character)
			{
				return 0;
			}
		}
	}
	else if(WM_SYSKEYDOWN == uMsg || WM_SYSKEYUP == uMsg)
	{
		TStackRef<CTritonControl> self(pControl);
		if(pControl && (pControl->CancelKeyDefault(uMsg, wParam, lParam) ||
			((VK_DOWN == wParam || VK_UP == wParam) && pControl->HandleFormPickerKey(uMsg, wParam))))
		{
			return 0;
		}
	}
	else if(WM_KEYDOWN == uMsg || WM_KEYUP == uMsg || WM_COPY == uMsg || WM_CUT == uMsg || WM_PASTE == uMsg || WM_UNDO == uMsg)
	{
		TStackRef<CTritonControl> self(pControl);
		if(pControl && (WM_KEYDOWN == uMsg || WM_KEYUP == uMsg))
		{
			if(WM_KEYDOWN == uMsg)
			{
				pControl->m_cancelledFormKey = 0;
				if(VK_ESCAPE != wParam && !(lParam & 0x40000000L) && pControl->m_srDocument)
				{
					pControl->m_srDocument->NotifyDialogUserActivation();
				}
			}
			if(pControl->CancelKeyDefault(uMsg, wParam, lParam))
			{
				if(WM_KEYDOWN == uMsg)
				{
					pControl->m_cancelledFormKey = (lParam & 0x01ff0000) | 1;
					pControl->m_highSurrogate = 0;
				}
				return 0;
			}
			if((VK_RETURN == wParam || VK_SPACE == wParam) && pControl->m_srDocument &&
				GetKeyState(VK_CONTROL) >= 0 && GetKeyState(VK_MENU) >= 0)
			{
				CTritonDocument* document = pControl->m_srDocument;
				const sysint image = document->RetryableImage(document->FocusedDomElement());
				if(image >= 0)
				{
					if(WM_KEYDOWN == uMsg && !(lParam & 0x40000000L))
					{
						pControl->RetryImage(image);
					}
					return 0;
				}
			}
			if(pControl->HandleFormPickerKey(uMsg, wParam) || pControl->HandleSimpleFormKey(uMsg, wParam, lParam) || pControl->HandleDisclosureKey(uMsg, wParam, lParam))
			{
				return 0;
			}
			if(WM_KEYDOWN == uMsg && VK_ESCAPE == wParam && pControl->m_srDocument &&
				pControl->m_srDocument->GetTextContent()->HasOpenDialogs() && !pControl->m_fImeComposing)
			{
				if(pControl->OfferTextServiceKey(uMsg, wParam, lParam) || !pControl->m_srDocument ||
					hwnd != pControl->PresentationWindow() || pControl->m_srDocument->HandleDialogEscape(lParam))
				{
					return 0;
				}
			}
			if(WM_KEYDOWN == uMsg && pControl->m_srDocument && VK_F3 == wParam &&
				GetKeyState(VK_CONTROL) >= 0 && GetKeyState(VK_MENU) >= 0 &&
				SUCCEEDED(pControl->m_srDocument->RepeatFind(GetKeyState(VK_SHIFT) < 0)))
			{
				return 0;
			}
			if(WM_KEYDOWN == uMsg && pControl->m_inlineSpelling)
			{
				pControl->m_inlineSpelling->CancelMenu();
			}
			if(WM_KEYDOWN == uMsg && VK_RETURN == wParam && pControl->m_srDocument && !pControl->m_srDocument->IsDesignMode())
			{
				CTritonDocument* document = pControl->m_srDocument;
				const sysint link = document->GetTextContent()->LinkElement(document->FocusedDomElement());
				if(link >= 0 && SUCCEEDED(pControl->FollowLink(link)))
				{
					return 0;
				}
			}
			if(WM_KEYDOWN == uMsg && VK_RETURN == wParam && pControl->m_accessibility &&
				pControl->m_accessibility->ActivateFocusedLink())
			{
				return 0;
			}
			if(pControl->OfferTextServiceKey(uMsg, wParam, lParam) || hwnd != pControl->PresentationWindow())
			{
				return 0;
			}
			if(WM_KEYUP == uMsg)
			{
				return DefWindowProcW(hwnd, uMsg, wParam, lParam);
			}
		}
		if(pControl && pControl->FormTextKey(uMsg, wParam))
		{
			return 0;
		}
		if(pControl && WM_KEYDOWN == uMsg && VK_TAB == wParam && pControl->TabFormControl(-1, GetKeyState(VK_SHIFT) < 0))
		{
			return 0;
		}
		TStackRef<CTritonDocument> document(pControl ? static_cast<CTritonDocument*>(pControl->m_srDocument) : NULL);
		CTritonSelection* pSelection = document ? document->GetSelection() : NULL;
		if(pSelection)
		{
			if(WM_KEYDOWN == uMsg && VK_ESCAPE == wParam && pControl->m_resizeEdges)
			{
				pControl->CancelObjectResize();
				return 0;
			}
			bool fControl = GetKeyState(VK_CONTROL) < 0;
			if(WM_KEYDOWN == uMsg && !fControl && GetKeyState(VK_SHIFT) >= 0 && !document->IsDesignMode() &&
				pControl->ScrollElementKey(static_cast<UINT>(wParam)))
			{
				return 0;
			}
			DWORD command = 0;
			switch(uMsg)
			{
			case WM_COPY:
				command = IDM_COPY;
				break;
			case WM_CUT:
				command = IDM_CUT;
				break;
			case WM_PASTE:
				command = IDM_PASTE;
				break;
			case WM_UNDO:
				command = IDM_UNDO;
				break;
			default:
				if(fControl && GetKeyState(VK_MENU) >= 0)
				{
					switch(wParam)
					{
					case 'A':
						command = IDM_SELECTALL;
						break;
					case 'B':
						command = IDM_BOLD;
						break;
					case 'C':
						command = IDM_COPY;
						break;
					case 'I':
						command = IDM_ITALIC;
						break;
					case 'U':
						command = IDM_UNDERLINE;
						break;
					case 'V':
						command = IDM_PASTE;
						break;
					case 'X':
						command = IDM_CUT;
						break;
					case 'Y':
						command = IDM_REDO;
						break;
					case 'Z':
						command = GetKeyState(VK_SHIFT) < 0 ? IDM_REDO : IDM_UNDO;
						break;
					}
				}
				else if(VK_DELETE == wParam && document->IsDesignMode())
				{
					command = IDM_DELETE;
				}
				else if(VK_BACK == wParam && document->IsDesignMode())
				{
					document->DeleteBackwards();
					return 0;
				}
				break;
			}
			if(command && (document->IsDesignMode() || IDM_COPY == command || IDM_SELECTALL == command))
			{
				document->Exec(&CGID_MSHTML, command, OLECMDEXECOPT_DONTPROMPTUSER, NULL, NULL);
				return 0;
			}
			if(WM_KEYDOWN == uMsg && (VK_LEFT == wParam || VK_RIGHT == wParam || VK_UP == wParam || VK_DOWN == wParam ||
				VK_HOME == wParam || VK_END == wParam || VK_PRIOR == wParam || VK_NEXT == wParam))
			{
				document->EndTypingSequence();
				bool extend = GetKeyState(VK_SHIFT) < 0;
				bool horizontal = VK_LEFT == wParam || VK_RIGHT == wParam;
				bool trailing = pSelection->IsTrailing();
				UINT offset = pSelection->Focus();
				FLOAT column = pSelection->GetCaretColumn();
				if(fControl && horizontal)
				{
					offset = MoveTritonWord(*pSelection->Content(), offset, VK_RIGHT == wParam);
					pSelection->SetCaret(offset, VK_RIGHT == wParam, extend);
				}
				else if(fControl && (VK_HOME == wParam || VK_END == wParam))
				{
					bool end = VK_END == wParam;
					CTritonTextContent* content = pSelection->Content();
					TritonBoundaryRange range;
					document->GetEditingRootBounds(pSelection->FocusBoundary(), range);
					const TritonBoundary& boundary = end ? range.last : range.first;
					pSelection->SetCaretBoundary(boundary, content->TextAtBoundary(boundary), end, extend);
				}
				else if(!fControl)
				{
					TStackRef<CTritonControl> self(pControl);
					UpdateWindow(hwnd);
					if(hwnd != pControl->PresentationWindow() || document != static_cast<CTritonDocument*>(pControl->m_srDocument) ||
						FAILED(pControl->PrepareDocumentLayout(document->GetTextContent())))
					{
						return 0;
					}
					if(!horizontal || !pSelection->MoveAcrossAtomic(VK_RIGHT == wParam, extend))
					{
						bool after;
						sysint atomic = pSelection->AtomicCaret(after);
						if(horizontal && !extend && pSelection->HasRange())
						{
							pSelection->MoveCaret(VK_RIGHT == wParam, false);
						}
						else if(S_OK == pControl->m_renderer.NavigateCaret(static_cast<UINT>(wParam), offset, trailing, column,
							atomic, after))
						{
							if(atomic >= 0)
							{
								CTritonTextContent* content = pSelection->Content();
								TritonBoundary boundary = content->ElementBoundary(atomic,
									after ? ELEM_ADJ_AfterEnd : ELEM_ADJ_BeforeBegin);
								pSelection->SetCaretBoundary(boundary, content->TextAtBoundary(boundary), after, extend);
							}
							else
							{
								pSelection->SetCaret(offset, trailing, extend);
							}
							if(VK_UP == wParam || VK_DOWN == wParam || VK_PRIOR == wParam || VK_NEXT == wParam)
							{
								pSelection->SetCaretColumn(column);
							}
						}
						else if(horizontal)
						{
							pSelection->MoveCaret(VK_RIGHT == wParam, extend);
						}
						else if(pControl->IsFrameContext() && pControl->m_fFrameScrolling && !extend && !document->IsDesignMode())
						{
							const UINT action = VK_PRIOR == wParam ? SB_PAGEUP : VK_NEXT == wParam ? SB_PAGEDOWN :
								VK_UP == wParam ? SB_LINEUP : VK_DOWN == wParam ? SB_LINEDOWN :
								VK_HOME == wParam ? SB_TOP : SB_BOTTOM;
							pControl->m_renderer.ScrollBar(NULL, false, action, TritonEventKeyboard);
							pControl->InvalidatePresentation();
							return 0;
						}
					}
				}
				else
				{
					return DefWindowProcW(hwnd, uMsg, wParam, lParam);
				}
				if(pControl->m_fFrameScrolling)
				{
					bool after;
					sysint atomic = pSelection->AtomicCaret(after);
					pControl->m_renderer.RevealCaret(pControl->m_hwnd, pSelection->Focus(), pSelection->IsTrailing(), 0, atomic, after);
					if(pControl->IsFrameContext())
					{
						pControl->InvalidatePresentation();
					}
				}
				document->NotifySelectionChanged();
				return 0;
			}
		}
	}
	return DefWindowProcW(hwnd, uMsg, wParam, lParam);
}
