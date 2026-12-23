#include <windows.h>
#include <windowsx.h>
#include <ole2.h>
#include <mshtmhst.h>
#include "Library\ActiveX\DLLServer.h"
#include "Library\Core\CoreDefs.h"
#include "TritonControl.h"
#include "TritonTransfer.h"

class CTritonDropTarget : public CBaseUnknown, public IDropTarget
{
private:
	CTritonControl* m_control;
	TStackRef<IDropTarget> m_default;
	TStackRef<IDropTarget> m_host;
	TStackRef<IDropTarget> m_active;
	TStackRef<IDataObject> m_data;
	ULONG_PTR m_generation;
	CTritonControl* m_view;
	ULONG_PTR m_viewLoad;
	POINTL m_point;
	bool m_scrollTimer;
	bool m_copyAllowed;

	CTritonControl* ViewAt (POINTL screen)
	{
		POINT root = {screen.x, screen.y};
		RECT client;
		if(!m_control || !ScreenToClient(m_control->m_hwnd, &root) ||
			!m_control->ViewClientRect(client) || !PtInRect(&client, root))
		{
			return NULL;
		}
		return m_control->ViewAtPoint(root);
	}

	VOID SetPreviewView (CTritonControl* view)
	{
		if(m_view && m_view != view)
		{
			Preview(m_view, NULL);
		}
		m_view = view;
		m_viewLoad = view ? view->m_nDocumentLoad : 0;
	}

	VOID StopScroll ()
	{
		if(m_scrollTimer)
		{
			m_scrollTimer = false;
			if(m_control)
			{
				m_control->StopDocumentTimer(CTritonControl::TRITON_DROP_TIMER);
			}
		}
	}

	bool ScrollPoint (CTritonControl* view, POINT& local)
	{
		RECT box;
		local.x = m_point.x;
		local.y = m_point.y;
		if(!view || !view->m_fFrameScrolling || !view->ViewPoint(local) || !view->ViewClientRect(box))
		{
			return false;
		}
		// OLE continues to send coordinates inside the target HWND. Extend a small edge band
		// into the same autoscroll coordinate range used by captured selections.
		const LONG bandX = min(12L, box.right / 3);
		const LONG bandY = min(12L, box.bottom / 3);
		local.x += local.x < bandX ? -bandX : local.x >= box.right - bandX ? bandX : 0;
		local.y += local.y < bandY ? -bandY : local.y >= box.bottom - bandY ? bandY : 0;
		return !PtInRect(&box, local);
	}

	bool DropCaret (CTritonControl* control, POINTL screen, TritonBoundary& boundary, bool& trailing)
	{
		POINT point = {screen.x, screen.y};
		UINT offset;
		return control->PresentationWindow() && control->m_srDocument && control->m_srDocument->IsDesignMode() &&
			SUCCEEDED(control->m_srDocument->CheckDomEdit()) && control->ViewPoint(point) &&
			S_OK == control->PrepareDocumentLayout(control->m_srDocument->GetTextContent()) &&
			control->HitSelectionBoundary(point.x, point.y, boundary, offset, trailing);
	}

	static VOID Preview (CTritonControl* control, const TritonBoundary* boundary, bool trailing = false)
	{
		bool show = NULL != boundary;
		CTritonDocument* document = control->m_srDocument;
		ULONG revision = document ? document->Revision() : 0;
		if(control->m_fDropCaret != show || (show && (revision != control->m_dropRevision ||
			trailing != control->m_fDropTrailing || document->GetTextContent()->Boundaries().Compare(*boundary, control->m_dropCaret))))
		{
			control->m_fDropCaret = show;
			if(show)
			{
				control->m_dropCaret = *boundary;
				control->m_dropRevision = revision;
				control->m_fDropTrailing = trailing;
			}
			control->InvalidatePresentation();
		}
	}

	HRESULT DelegateEnter (IDropTarget* target, IDataObject* data, DWORD keys, POINTL point, DWORD allowed, DWORD* effect, bool fallback)
	{
		TStackRef<IDropTarget> delegate(target);
		ULONG_PTR generation = m_control->m_nDocumentLoad;
		m_active.Set(delegate);
		*effect = allowed;
		HRESULT hr = delegate->DragEnter(data, keys, point, effect);
		*effect &= allowed;
		if(!m_control || m_control->m_nDocumentLoad != generation || !(m_active == target))
		{
			*effect = DROPEFFECT_NONE;
			return E_ABORT;
		}
		if(FAILED(hr) || (!*effect && !fallback))
		{
			*effect = DROPEFFECT_NONE;
			m_active.Release();
			delegate->DragLeave();
		}
		return hr;
	}

public:
	CTritonDropTarget (CTritonControl* control, IDropTarget* fallback, IDropTarget* host) :
		m_control(control), m_default(fallback), m_host(host), m_generation(0), m_view(NULL), m_viewLoad(0),
		m_scrollTimer(false), m_copyAllowed(false)
	{
		ZeroMemory(&m_point, sizeof(m_point));
		DLLAddRef();
	}

	~CTritonDropTarget ()
	{
		m_active.Release();
		m_data.Release();
		m_host.Release();
		m_default.Release();
		DLLRelease();
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(IDropTarget)
		*ppvObj = NULL;
	END_UNK_MAP

	VOID Detach ()
	{
		TStackRef<IDropTarget> active;
		active.Attach(m_active.Detach());
		StopScroll();
		SetPreviewView(NULL);
		m_control = NULL;
		m_data.Release();
		if(active)
		{
			active->DragLeave();
		}
		m_host.Release();
		m_default.Release();
	}

	bool UsesView (CTritonControl* view) const
	{
		return m_view && view->ContainsView(m_view);
	}

	bool IsPreviewHidden () const
	{
		return m_view && m_view->IsFrameContext() && !m_view->HasCurrentViewport();
	}

	VOID Autoscroll ()
	{
		TStackRef<CTritonDropTarget> self(this);
		TStackRef<CTritonControl> root(m_control);
		TStackRef<CTritonControl> view(m_view);
		POINT local;
		if(!root || !view || m_generation != root->m_nDocumentLoad || m_viewLoad != view->m_nDocumentLoad ||
			ViewAt(m_point) != static_cast<CTritonControl*>(view) || !ScrollPoint(view, local))
		{
			StopScroll();
			return;
		}
		if(view->m_renderer.ScrollSelection(view->m_hwnd, local))
		{
			view->InvalidatePresentation();
			UpdateWindow(root->m_hwnd);
			DWORD effect = DROPEFFECT_COPY;
			DragOver(0, m_point, &effect);
		}
	}

	IFACEMETHODIMP DragEnter (IDataObject* data, DWORD keys, POINTL point, DWORD* effect)
	{
		HRESULT hr = S_OK;
		TStackRef<CTritonDropTarget> self(this);
		TStackRef<CTritonControl> control(m_control);
		TStackRef<IDataObject> filtered;
		ULONG_PTR generation = control ? control->m_nDocumentLoad : 0;
		CheckIf(!effect, E_POINTER);
		DWORD allowed = *effect;
		*effect = DROPEFFECT_NONE;
		Check(DragLeave());
		CheckIfIgnore(!m_control || !data || generation != control->m_nDocumentLoad, S_OK);
		if(m_default)
		{
			if(m_host)
			{
				hr = DelegateEnter(m_host, data, keys, point, allowed, effect, false);
				CheckIfIgnore(E_ABORT == hr || !m_control || generation != control->m_nDocumentLoad, S_OK);
			}
			if(!*effect)
			{
				hr = DelegateEnter(m_default, data, keys, point, allowed, effect, true);
			}
		}
		else if((allowed & DROPEFFECT_COPY) && control->m_srDocument
			)
		{
			Check(control->FilterTransferData(data, &filtered));
			CheckIfIgnore(!m_control || generation != control->m_nDocumentLoad, S_OK);
			if(CanReadTritonTransfer(filtered) && m_control && generation == control->m_nDocumentLoad)
			{
				m_data.Set(filtered);
				m_generation = generation;
				m_copyAllowed = true;
				*effect = allowed;
				hr = DragOver(keys, point, effect);
			}
		}

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP DragOver (DWORD keys, POINTL point, DWORD* effect)
	{
		HRESULT hr = S_OK;
		TStackRef<CTritonDropTarget> self(this);
		TStackRef<CTritonControl> control(m_control);
		TStackRef<IDropTarget> active(m_active);
		TritonBoundary boundary;
		bool trailing = false;
		CheckIf(!effect, E_POINTER);
		DWORD allowed = *effect;
		*effect = DROPEFFECT_NONE;
		CheckIfIgnore(!control, S_OK);
		if(active)
		{
			*effect = allowed;
			hr = active->DragOver(keys, point, effect);
			*effect = SUCCEEDED(hr) && m_control && (m_active == static_cast<IDropTarget*>(active)) ? *effect & allowed : DROPEFFECT_NONE;
		}
		else
		{
			TStackRef<CTritonControl> view;
			if(m_copyAllowed && (allowed & DROPEFFECT_COPY) && m_data && m_generation == control->m_nDocumentLoad)
			{
				UpdateWindow(control->m_hwnd);
				if(m_control && m_copyAllowed && m_generation == control->m_nDocumentLoad)
				{
					view.Set(ViewAt(point));
				}
			}
			const bool accepts = view && DropCaret(view, point, boundary, trailing);
			SetPreviewView(accepts ? static_cast<CTritonControl*>(view) : NULL);
			if(accepts)
			{
				Preview(view, &boundary, trailing);
				m_point = point;
				POINT local;
				if(ScrollPoint(view, local))
				{
					if(!m_scrollTimer)
					{
						m_scrollTimer = SUCCEEDED(control->StartDocumentTimer(CTritonControl::TRITON_DROP_TIMER, 45));
					}
				}
				else
				{
					StopScroll();
				}
				*effect = DROPEFFECT_COPY;
			}
			else
			{
				StopScroll();
			}
		}

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP DragLeave ()
	{
		TStackRef<IDropTarget> active;
		TStackRef<IDataObject> data;
		active.Attach(m_active.Detach());
		data.Attach(m_data.Detach());
		m_copyAllowed = false;
		StopScroll();
		SetPreviewView(NULL);
		return active ? active->DragLeave() : S_OK;
	}

	IFACEMETHODIMP Drop (IDataObject* data, DWORD keys, POINTL point, DWORD* effect)
	{
		HRESULT hr = S_OK;
		TStackRef<CTritonDropTarget> self(this);
		TStackRef<CTritonControl> control(m_control);
		TStackRef<IDropTarget> active;
		TStackRef<IDataObject> filtered;
		TStackRef<CTritonDocument> document;
		TritonBoundary boundary;
		bool trailing = false;
		CheckIf(!effect, E_POINTER);
		DWORD allowed = *effect;
		*effect = DROPEFFECT_NONE;
		CheckIfIgnore(!control, S_OK);
		active.Attach(m_active.Detach());
		if(active)
		{
			*effect = allowed;
			hr = active->Drop(data, keys, point, effect);
			*effect = SUCCEEDED(hr) ? *effect & allowed : DROPEFFECT_NONE;
		}
		else if(!m_default)
		{
			TStackRef<CTritonControl> view;
			if(m_copyAllowed && (allowed & DROPEFFECT_COPY) && m_data && m_generation == control->m_nDocumentLoad)
			{
				UpdateWindow(control->m_hwnd);
				if(m_control && m_copyAllowed && m_generation == control->m_nDocumentLoad)
				{
					view.Set(ViewAt(point));
				}
			}
			const bool accepts = view && DropCaret(view, point, boundary, trailing);
			filtered.Attach(m_data.Detach());
			m_copyAllowed = false;
			StopScroll();
			SetPreviewView(NULL);
			if(accepts)
			{
				document.Set(view->m_srDocument);
				hr = document->PasteDataObject(filtered, &boundary, true);
				if(S_OK == hr)
				{
					*effect = DROPEFFECT_COPY;
				}
			}
		}

	Cleanup:
		return hr;
	}
};

class CTritonDropSource : public CBaseUnknown, public IDropSource
{
public:
	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(IDropSource)
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHODIMP QueryContinueDrag (BOOL escape, DWORD keys)
	{
		if(escape)
		{
			return DRAGDROP_S_CANCEL;
		}
		return (keys & MK_LBUTTON) ? S_OK : DRAGDROP_S_DROP;
	}

	IFACEMETHODIMP GiveFeedback (DWORD)
	{
		return DRAGDROP_S_USEDEFAULTCURSORS;
	}
};

HRESULT CTritonControl::FilterTransferData (IDataObject* original, IDataObject** filtered)
{
	HRESULT hr = S_FALSE;
	TStackRef<CTritonControl> control(FrameRoot());
	TStackRef<IOleClientSite> site(control->m_srClientSite);
	TStackRef<IDocHostUIHandler> handler;
	TStackRef<IDataObject> replacement;
	if(site && SUCCEEDED(site.QueryInterface(&handler)))
	{
		hr = handler->FilterDataObject(original, &replacement);
	}
	if(S_OK == hr && replacement)
	{
		*filtered = replacement.Detach();
	}
	else if(SUCCEEDED(hr) || E_NOTIMPL == hr)
	{
		SetInterface(*filtered, original);
		hr = S_OK;
	}
	return hr;
}

HRESULT CTritonControl::RegisterEditorDropTarget (IOleClientSite* site)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonDropTarget> native;
	TStackRef<CTritonDropTarget> router;
	TStackRef<IDocHostUIHandler> handler;
	TStackRef<IDropTarget> alternate;
	TStackRef<IOleClientSite> client(site ? site : static_cast<IOleClientSite*>(FrameRoot()->m_srClientSite));
	CheckIfIgnore(!m_fRegisterDropTarget || !m_hwnd || m_srDropTarget, S_OK);
	HWND window = m_hwnd;
	native.Attach(__new CTritonDropTarget(this, NULL, NULL));
	CheckAlloc(native);
	if(client && SUCCEEDED(client.QueryInterface(&handler)))
	{
		hr = handler->GetDropTarget(native, &alternate);
		if(S_OK != hr || alternate == static_cast<IDropTarget*>(native) || alternate == static_cast<IDropTarget*>(this))
		{
			alternate.Release();
		}
	}
	CheckIf(m_hwnd != window || !m_fRegisterDropTarget || m_srDropTarget, E_ABORT);
	router.Attach(__new CTritonDropTarget(this, native, alternate));
	CheckAlloc(router);
	Check(RegisterDragDrop(window, router));
	m_srNativeDropTarget.Attach(native.Detach());
	m_srDropTarget.Attach(router.Detach());

Cleanup:
	if(native)
	{
		native->Detach();
	}
	if(router)
	{
		router->Detach();
	}
	return hr;
}

VOID CTritonControl::RevokeEditorDropTarget ()
{
	TStackRef<IDropTarget> router;
	TStackRef<IDropTarget> native;
	HWND window = m_hwnd;
	router.Attach(m_srDropTarget.Detach());
	native.Attach(m_srNativeDropTarget.Detach());
	if(native)
	{
		static_cast<CTritonDropTarget*>(static_cast<IDropTarget*>(native))->Detach();
	}
	if(router)
	{
		static_cast<CTritonDropTarget*>(static_cast<IDropTarget*>(router))->Detach();
		if(window)
		{
			RevokeDragDrop(window);
		}
	}
	if(m_fDropCaret)
	{
		m_fDropCaret = false;
		if(window)
		{
			InvalidateRect(window, NULL, FALSE);
		}
	}
}

VOID CTritonControl::CancelEditorDrop ()
{
	TStackRef<IDropTarget> router(m_srDropTarget);
	if(router)
	{
		router->DragLeave();
	}
	m_fDropCaret = false;
}

VOID CTritonControl::ValidateEditorDrop ()
{
	TStackRef<IDropTarget> native(m_srNativeDropTarget);
	if(native && static_cast<CTritonDropTarget*>(static_cast<IDropTarget*>(native))->IsPreviewHidden())
	{
		CancelEditorDrop();
	}
}

VOID CTritonControl::RetireDropView (CTritonControl* view)
{
	TStackRef<IDropTarget> native(m_srNativeDropTarget);
	if(native && static_cast<CTritonDropTarget*>(static_cast<IDropTarget*>(native))->UsesView(view))
	{
		CancelEditorDrop();
	}
}

VOID CTritonControl::ScrollEditorDrop ()
{
	TStackRef<IDropTarget> native(m_srNativeDropTarget);
	if(native)
	{
		static_cast<CTritonDropTarget*>(static_cast<IDropTarget*>(native))->Autoscroll();
	}
}

IFACEMETHODIMP CTritonControl::DragEnter (IDataObject* data, DWORD keys, POINTL point, DWORD* effect)
{
	HRESULT hr = S_OK;
	TStackRef<IDropTarget> router(m_srDropTarget);
	CheckIf(!effect, E_POINTER);
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	if(router)
	{
		hr = router->DragEnter(data, keys, point, effect);
	}
	else
	{
		*effect = DROPEFFECT_NONE;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::DragOver (DWORD keys, POINTL point, DWORD* effect)
{
	HRESULT hr = S_OK;
	TStackRef<IDropTarget> router(m_srDropTarget);
	CheckIf(!effect, E_POINTER);
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	if(router)
	{
		hr = router->DragOver(keys, point, effect);
	}
	else
	{
		*effect = DROPEFFECT_NONE;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::DragLeave ()
{
	HRESULT hr = S_OK;
	TStackRef<IDropTarget> router(m_srDropTarget);
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	if(router)
	{
		hr = router->DragLeave();
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonControl::Drop (IDataObject* data, DWORD keys, POINTL point, DWORD* effect)
{
	HRESULT hr = S_OK;
	TStackRef<IDropTarget> router(m_srDropTarget);
	CheckIf(!effect, E_POINTER);
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	if(router)
	{
		hr = router->Drop(data, keys, point, effect);
	}
	else
	{
		*effect = DROPEFFECT_NONE;
	}

Cleanup:
	return hr;
}

bool CTritonControl::PointInSelection (LPARAM point)
{
	CTritonSelection* selection = m_srDocument ? m_srDocument->GetSelection() : NULL;
	TritonBoundary boundary;
	UINT offset;
	bool trailing;
	return selection && selection->HasRange() && HitSelectionBoundary(GET_X_LPARAM(point), GET_Y_LPARAM(point), boundary, offset, trailing) &&
		selection->ContainsPoint(boundary, trailing);
}

VOID CTritonControl::StartSelectionDrag ()
{
	TStackRef<CTritonControl> self(this);
	TStackRef<CTritonDocument> document(m_srDocument);
	TStackRef<IDataObject> data;
	TStackRef<IDropSource> source;
	if(document)
	{
		CTritonSelection* selection = document->GetSelection();
		if(selection->HasRange() && SUCCEEDED(selection->GetSelectionData(&data)))
		{
			source.Attach(__new CTritonDropSource);
		}
	}
	CancelSelectionDrag();
	if(source && PresentationWindow() && (m_srDocument == static_cast<CTritonDocument*>(document)))
	{
		DWORD effect;
		DoDragDrop(data, source, DROPEFFECT_COPY, &effect);
	}
}
