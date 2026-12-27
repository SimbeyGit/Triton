#include <windows.h>
#include <windowsx.h>
#include <math.h>
#include <float.h>
#include "TritonControl.h"

#ifndef WM_MOUSEHWHEEL
#define WM_MOUSEHWHEEL 0x020E
#endif

static bool InViewportRect (const D2D1_RECT_F& rect, FLOAT x, FLOAT y)
{
	return x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom;
}

static LONG ViewCoordinate (FLOAT value)
{
	return static_cast<LONG>(floorf(max(-32768.0f, min(32767.0f, value))));
}

static LPARAM ViewPosition (const POINT& point)
{
	return MAKELPARAM(point.x, point.y);
}

bool CTritonControl::ViewClientRect (RECT& rect) const
{
	if(!IsFrameContext())
	{
		return FALSE != GetClientRect(m_hwnd, &rect);
	}
	SetRect(&rect, 0, 0, static_cast<LONG>(m_frameViewport.width), static_cast<LONG>(m_frameViewport.height));
	return !IsRectEmpty(&rect);
}

bool CTritonControl::ToLocalPoint (POINT& point, bool screen) const
{
	if(screen && !ScreenToClient(PresentationWindow(), &point))
	{
		return false;
	}
	if(IsFrameContext())
	{
		const CTritonControl* root = this;
		while(root->m_frameParent)
		{
			root = root->m_frameParent;
		}
		if(!root->m_hwnd || !m_frameScene || m_frameScene != root->m_frameScene)
		{
			return false;
		}
		const FLOAT css = 1.0f / root->m_renderer.CssToClientPixels(1.0f);
		const D2D1_POINT_2F local = D2D1::Matrix3x2F::ReinterpretBaseType(&m_frameViewport.fromRoot)->
			TransformPoint(D2D1::Point2F(point.x * css, point.y * css));
		point.x = ViewCoordinate(local.x);
		point.y = ViewCoordinate(local.y);
	}
	return true;
}

bool CTritonControl::ToScreenPoint (POINT& point) const
{
	if(IsFrameContext())
	{
		const CTritonControl* root = this;
		while(root->m_frameParent)
		{
			root = root->m_frameParent;
		}
		if(!root->m_hwnd || !m_frameScene || m_frameScene != root->m_frameScene)
		{
			return false;
		}
		const D2D1_POINT_2F position = D2D1::Matrix3x2F::ReinterpretBaseType(&m_frameViewport.toRoot)->
			TransformPoint(D2D1::Point2F(static_cast<FLOAT>(point.x), static_cast<FLOAT>(point.y)));
		point.x = ViewCoordinate(root->m_renderer.CssToClientPixels(position.x));
		point.y = ViewCoordinate(root->m_renderer.CssToClientPixels(position.y));
	}
	return FALSE != ClientToScreen(PresentationWindow(), &point);
}

static FLOAT ClipSide (const TritonViewportClip& clip, UINT edge, const D2D1_POINT_2F& point)
{
	const D2D1_POINT_2F& a = clip.points[edge];
	const D2D1_POINT_2F& b = clip.points[(edge + 1) % ARRAYSIZE(clip.points)];
	return (b.x - a.x) * (point.y - a.y) - (b.y - a.y) * (point.x - a.x);
}

static HRESULT ClipViewPolygon (TArray<D2D1_POINT_2F>& points, TArray<D2D1_POINT_2F>& next, const TritonViewportClip& clip)
{
	HRESULT hr = S_OK;
	for(UINT edge = 0; edge < ARRAYSIZE(clip.points) && points.Length(); edge++)
	{
		next.Clear();
		D2D1_POINT_2F start = points[points.Length() - 1];
		FLOAT startSide = ClipSide(clip, edge, start);
		for(sysint i = 0; i < points.Length(); i++)
		{
			const D2D1_POINT_2F end = points[i];
			const FLOAT endSide = ClipSide(clip, edge, end);
			if((startSide < 0.0f) != (endSide < 0.0f))
			{
				const FLOAT fraction = startSide / (startSide - endSide);
				const D2D1_POINT_2F intersection = D2D1::Point2F(start.x + fraction * (end.x - start.x),
					start.y + fraction * (end.y - start.y));
				Check(next.Append(intersection));
			}
			if(endSide >= 0.0f)
			{
				Check(next.Append(end));
			}
			start = end;
			startSide = endSide;
		}
		next.Swap(points);
	}

Cleanup:
	return hr;
}

static D2D1_RECT_F ProjectedBounds (const D2D1_POINT_2F* points, sysint count)
{
	D2D1_RECT_F bounds = D2D1::RectF(points[0].x, points[0].y, points[0].x, points[0].y);
	for(sysint i = 1; i < count; i++)
	{
		bounds.left = min(bounds.left, points[i].x);
		bounds.top = min(bounds.top, points[i].y);
		bounds.right = max(bounds.right, points[i].x);
		bounds.bottom = max(bounds.bottom, points[i].y);
	}
	return bounds;
}

HRESULT CTritonControl::ScreenViewRect (const D2D1_RECT_F& local, D2D1_RECT_F& screen, bool& clipped) const
{
	HRESULT hr;
	RECT client;
	TArray<D2D1_POINT_2F> polygon;
	TArray<D2D1_POINT_2F> scratch;
	TritonViewportClip projected;
	TritonViewportClip clip;
	POINT origin = {0};
	const HWND window = PresentationWindow();
	const CTritonControl* root = this;
	FLOAT scale = 1.0f;
	D2D1_RECT_F bounds;
	D2D1_RECT_F visible;
	screen = D2D1::RectF();
	clipped = false;
	CheckIf(!window, OLE_E_NOT_INPLACEACTIVE);
	if(IsFrameContext())
	{
		CheckIfIgnore(!HasCurrentViewport(), S_FALSE);
		while(root->m_frameParent)
		{
			root = root->m_frameParent;
		}
		const D2D1_RECT_F& rootClip = m_frameViewport.rootClip;
		TransformTritonViewportClip(local, m_frameViewport.toRoot, projected);
		bounds = ProjectedBounds(projected.points, ARRAYSIZE(projected.points));
		visible = D2D1::RectF(max(rootClip.left, bounds.left), max(rootClip.top, bounds.top),
			min(rootClip.right, bounds.right), min(rootClip.bottom, bounds.bottom));
		if(m_frameClips.Length() && visible.left < visible.right && visible.top < visible.bottom)
		{
			Check(polygon.Resize(ARRAYSIZE(projected.points)));
			CopyMemory(&polygon[0], projected.points, sizeof(projected.points));
			TransformTritonViewportClip(rootClip, D2D1::IdentityMatrix(), clip);
			Check(ClipViewPolygon(polygon, scratch, clip));
			for(sysint i = 0; i < m_frameClips.Length() && polygon.Length(); i++)
			{
				Check(ClipViewPolygon(polygon, scratch, m_frameClips[i]));
			}
			CheckIfIgnore(polygon.Length() < 3, S_FALSE);
			visible = ProjectedBounds(&polygon[0], polygon.Length());
			for(sysint i = 0; i < m_frameClips.Length() && !clipped; i++)
			{
				for(UINT j = 0; j < ARRAYSIZE(projected.points); j++)
				{
					for(UINT edge = 0; edge < ARRAYSIZE(clip.points); edge++)
					{
						clipped |= ClipSide(m_frameClips[i], edge, projected.points[j]) < 0.0f;
					}
				}
			}
		}
		scale = root->m_renderer.CssToClientPixels(1.0f);
	}
	else
	{
		CheckIfGetLastError(!GetClientRect(window, &client));
		bounds = local;
		visible = D2D1::RectF(max(0.0f, local.left), max(0.0f, local.top),
			min(static_cast<FLOAT>(client.right), local.right), min(static_cast<FLOAT>(client.bottom), local.bottom));
	}
	CheckIfIgnore(visible.left >= visible.right || visible.top >= visible.bottom, S_FALSE);
	CheckIfGetLastError(!ClientToScreen(window, &origin));
	clipped |= visible.left != bounds.left || visible.top != bounds.top || visible.right != bounds.right || visible.bottom != bounds.bottom;
	screen = D2D1::RectF(origin.x + visible.left * scale, origin.y + visible.top * scale,
		origin.x + visible.right * scale, origin.y + visible.bottom * scale);
	hr = S_OK;

Cleanup:
	if(S_FALSE == hr)
	{
		clipped = true;
	}
	return hr;
}

bool CTritonControl::ViewPoint (POINT& screen) const
{
	POINT client = screen;
	if(!ScreenToClient(PresentationWindow(), &client) || !HitViewPoint(client))
	{
		return false;
	}
	screen = client;
	return true;
}

bool CTritonControl::HitViewPoint (POINT& client) const
{
	RECT bounds;
	if(IsFrameContext())
	{
		if(!HasCurrentViewport())
		{
			return false;
		}
		const CTritonControl* root = m_frameParent;
		while(root->m_frameParent)
		{
			root = root->m_frameParent;
		}
		const FLOAT scale = 1.0f / root->m_renderer.CssToClientPixels(1.0f);
		const D2D1_POINT_2F point = D2D1::Point2F(client.x * scale, client.y * scale);
		if(!InViewportRect(m_frameViewport.rootClip, point.x, point.y))
		{
			return false;
		}
		for(sysint i = 0; i < m_frameClips.Length(); i++)
		{
			for(UINT edge = 0; edge < ARRAYSIZE(m_frameClips[i].points); edge++)
			{
				if(ClipSide(m_frameClips[i], edge, point) < 0.0f)
				{
					return false;
				}
			}
		}
	}
	return ToLocalPoint(client, false) && ViewClientRect(bounds) && PtInRect(&bounds, client);
}

bool CTritonControl::ContainsView (const CTritonControl* view) const
{
	while(view && view != this)
	{
		view = view->m_frameParent;
	}
	return view == this;
}

bool CTritonControl::HasCurrentViewport () const
{
	const CTritonControl* root = this;
	while(root->m_frameParent)
	{
		root = root->m_frameParent;
	}
	return IsFrameContext() && root->m_hwnd && m_srDocument && !m_fFrameStaged && m_frameScene &&
		m_frameScene == root->m_frameScene && m_pFrameOwner && m_frameParent && m_frameParent->m_srDocument &&
		m_pFrameOwner == m_frameParent->m_srDocument->GetTextContent();
}

CTritonControl* CTritonControl::FocusedView ()
{
	return m_viewFocus && m_viewFocus->HasCurrentViewport() ? m_viewFocus : this;
}

bool CTritonControl::HasViewFocus () const
{
	HWND window = PresentationWindow();
	if(!window || GetFocus() != window)
	{
		return false;
	}
	if(IsFrameContext())
	{
		const CTritonControl* root = m_frameParent;
		while(root && root->m_frameParent)
		{
			root = root->m_frameParent;
		}
		return root && root->m_viewFocus == this && HasCurrentViewport();
	}
	return !m_viewFocus;
}

bool CTritonControl::FocusView ()
{
	const HWND window = PresentationWindow();
	if(!window)
	{
		return false;
	}
	TStackRef<CTritonControl> root(FrameRoot());
	if(IsFrameContext() && !HasCurrentViewport())
	{
		return false;
	}
	for(CTritonControl* frame = this; frame->m_frameParent; frame = frame->m_frameParent)
	{
		CTritonDocument* owner = frame->m_frameParent->m_srDocument;
		if(!owner || !owner->DialogAllowsElement(frame->m_frameElement))
		{
			return false;
		}
	}
	root->SetViewFocus(this);
	if(root->FocusedView() != this || window != PresentationWindow())
	{
		return false;
	}
	SetFocus(window);
	return HasViewFocus();
}

VOID CTritonControl::SetViewFocus (CTritonControl* view)
{
	if(view == FocusedView() && (!m_viewFocus || m_viewFocus == view))
	{
		return;
	}
	TStackRef<CTritonControl> previous(m_viewFocus ? m_viewFocus : this);
	TStackRef<CTritonControl> next(view);
	TStackRef<CTritonControl> path[TritonMaxInlineDepth];
	TStackRef<CTritonControl> oldPath[TritonMaxInlineDepth + 1];
	UINT depth = 0;
	UINT oldDepth = 0;
	for(CTritonControl* child = view; child != this && child && depth < ARRAYSIZE(path); child = child->m_frameParent)
	{
		path[depth++].Set(child);
	}
	for(CTritonControl* old = previous; old && oldDepth < ARRAYSIZE(oldPath); old = old->m_frameParent)
	{
		oldPath[oldDepth++].Set(old);
	}
	const ULONG_PTR revision = ++m_viewFocusRevision;
	m_viewFocus = this == view ? NULL : view;
	for(UINT i = 0; i < oldDepth; i++)
	{
		CTritonControl* old = oldPath[i];
		old->m_highSurrogate = 0;
		old->m_blurredViewElement = 0;
		old->m_blurredViewLoad = 0;
		old->StopEditCaret();
		old->StopTextServices();
		if(revision != m_viewFocusRevision || !m_hwnd)
		{
			return;
		}
		if(old->ContainsView(view) && old != static_cast<CTritonControl*>(previous))
		{
			break;
		}
		old->CloseFormPicker();
		old->CancelSelectionDrag();
		if(old->m_srDocument)
		{
			old->m_srDocument->FocusDomElement(-1, TritonEventNative);
		}
		if(revision != m_viewFocusRevision || !m_hwnd)
		{
			return;
		}
	}
	while(depth)
	{
		CTritonControl* child = path[--depth];
		CTritonControl* parent = child->m_frameParent;
		if(!parent || !child->HasCurrentViewport())
		{
			return;
		}
		parent->m_srDocument->FocusDomElement(child->m_frameElement, TritonEventNative);
		if(revision != m_viewFocusRevision || !m_hwnd)
		{
			return;
		}
	}
	next->ResetEditCaret();
	if(!m_fChangingActivation && GetFocus() == m_hwnd)
	{
		next->QueueTextServicesUpdate();
	}
}

VOID CTritonControl::BlurView ()
{
	TStackRef<CTritonControl> view(m_viewFocus);
	if(view && view->m_srDocument)
	{
		const sysint focused = view->m_srDocument->FocusedDomElement();
		view->m_blurredViewLoad = view->m_nDocumentLoad;
		view->m_blurredViewElement = focused >= 0 ? view->m_srDocument->GetTextContent()->GetElement(focused).editId : 0;
	}
	const ULONG_PTR revision = m_viewFocusRevision;
	while(view && view != this)
	{
		TStackRef<CTritonControl> parent(view->m_frameParent);
		view->CloseFormPicker();
		view->CancelSelectionDrag();
		view->StopEditCaret();
		view->StopTextServices();
		if(revision != m_viewFocusRevision)
		{
			break;
		}
		view->m_highSurrogate = 0;
		view->m_disclosureSpace = 0;
		if(view->m_srDocument)
		{
			view->m_srDocument->FocusDomElement(-1, TritonEventNative);
		}
		if(revision != m_viewFocusRevision)
		{
			break;
		}
		view.Set(parent);
	}
}

VOID CTritonControl::RestoreViewFocus ()
{
	TStackRef<CTritonControl> view(FocusedView());
	if(view == this)
	{
		ResetEditCaret();
		StartTextServices();
		return;
	}
	const ULONG_PTR load = view->m_blurredViewLoad;
	const ULONG element = view->m_blurredViewElement;
	view->m_blurredViewElement = 0;
	view->m_blurredViewLoad = 0;
	if(load && load == view->m_nDocumentLoad)
	{
		m_viewFocus = NULL;
		SetViewFocus(view);
		if(element && m_viewFocus == view && view->m_nDocumentLoad == load && view->m_srDocument)
		{
			view->m_srDocument->FocusDomElement(view->m_srDocument->FindDomIdentity(element), TritonEventNative);
		}
	}
	else
	{
		view->ResetEditCaret();
		view->QueueTextServicesUpdate();
	}
}

bool CTritonControl::CaptureView ()
{
	const HWND hwnd = PresentationWindow();
	if(!hwnd)
	{
		return false;
	}
	TStackRef<CTritonControl> root(FrameRoot());
	TStackRef<CTritonControl> previous(root->m_viewCapture);
	if(previous && previous != this)
	{
		previous->CancelSelectionDrag();
	}
	root->m_viewCapture = this;
	root->m_viewCaptureLoad = m_nDocumentLoad;
	SetCapture(hwnd);
	if(HasViewCapture())
	{
		return true;
	}
	if(root->m_viewCapture == this)
	{
		ReleaseViewCapture();
	}
	return false;
}

bool CTritonControl::HasViewCapture () const
{
	HWND hwnd = PresentationWindow();
	if(!hwnd || GetCapture() != hwnd)
	{
		return false;
	}
	const CTritonControl* root = this;
	while(root->m_frameParent)
	{
		root = root->m_frameParent;
	}
	return root->m_viewCapture == this && root->m_viewCaptureLoad == m_nDocumentLoad;
}

VOID CTritonControl::ReleaseViewCapture ()
{
	HWND hwnd = PresentationWindow();
	CTritonControl* root = FrameRoot();
	if(root->m_viewCapture != this)
	{
		return;
	}
	root->m_viewCapture = NULL;
	if(hwnd && GetCapture() == hwnd)
	{
		ReleaseCapture();
	}
}

VOID CTritonControl::RetireViewInput ()
{
	TStackRef<CTritonControl> root(FrameRoot());
	root->RetireDropView(this);
	if(root->m_viewCapture && ContainsView(root->m_viewCapture))
	{
		TStackRef<CTritonControl> captured(root->m_viewCapture);
		captured->CancelSelectionDrag();
	}
	if(root->m_viewHover && ContainsView(root->m_viewHover))
	{
		root->m_viewHover = NULL;
	}
	if(root->m_viewFocus && ContainsView(root->m_viewFocus))
	{
		root->SetViewFocus(root);
	}
}

VOID CTritonControl::ValidateViewInput ()
{
	ValidateEditorDrop();
	if(m_viewCapture && m_viewCapture->IsFrameContext() && !m_viewCapture->HasCurrentViewport())
	{
		TStackRef<CTritonControl> capture(m_viewCapture);
		capture->CancelSelectionDrag();
	}
	if(m_viewHover && m_viewHover->IsFrameContext() && !m_viewHover->HasCurrentViewport())
	{
		m_viewHover = NULL;
	}
	if(m_viewFocus && !m_viewFocus->HasCurrentViewport())
	{
		SetViewFocus(this);
	}
}

CTritonControl* CTritonControl::ViewAtPoint (POINT point)
{
	CTritonControl* view = this;
	for(UINT depth = 0; depth < TritonMaxInlineDepth && view->m_srDocument; depth++)
	{
		POINT local = point;
		if(!view->ToLocalPoint(local, false))
		{
			break;
		}
		TritonPickerView picker;
		const FLOAT css = 1.0f / view->m_renderer.CssToClientPixels(1.0f);
		if(view->ReadFormPicker(picker) && InViewportRect(picker.rect, local.x * css, local.y * css))
		{
			break;
		}
		if(view->IsFrameContext() && view->m_fFrameScrolling)
		{
			TritonViewportScrollbar bars[2];
			view->m_renderer.ReadViewportScrollbars(bars);
			if((bars[0].limit > 0.0f && InViewportRect(bars[0].track, static_cast<FLOAT>(local.x), static_cast<FLOAT>(local.y))) ||
				(bars[1].limit > 0.0f && InViewportRect(bars[1].track, static_cast<FLOAT>(local.x), static_cast<FLOAT>(local.y))))
			{
				break;
			}
		}
		CTritonTextContent* content = view->m_srDocument->GetTextContent();
		bool text;
		const sysint element = view->m_renderer.ElementAtPoint(content, local.x, local.y, &text);
		if(element < 0 || !view->m_srDocument->DialogAllowsElement(element))
		{
			break;
		}
		const sysint index = content->GetElement(element).iFrame;
		CTritonControl* child = index >= 0 ? content->Frame(index).control : NULL;
		local = point;
		if(!child || !child->HitViewPoint(local))
		{
			break;
		}
		view = child;
	}
	return view;
}

bool CTritonControl::ScrollAncestor (sysint element, UINT axis, FLOAT step, bool page, TritonEventOrigin origin)
{
	CTritonTextContent* content = m_srDocument->GetTextContent();
	CTritonDisplayList& display = m_renderer.Display();
	for(sysint i = element; i >= 0 && display.Content() == content; i = content->GetElement(i).iParent)
	{
		const TritonScrollBox* box = display.ScrollBox(i);
		if(box && box->bar[axis] && box->limit[axis] > 0.0f)
		{
			FLOAT position = box->offset[axis] + step * (page ? box->length[axis] : 1.0f);
			if(display.ScrollElement(i, axis ? box->offset[0] : position, axis ? position : box->offset[1], origin))
			{
				InvalidatePresentation();
				QueueTextServicesUpdate();
				return true;
			}
		}
		if(i == m_srDocument->ModalDialog())
		{
			return true;
		}
	}
	return m_srDocument->ModalDialog() >= 0;
}

bool CTritonControl::ScrollElementKey (UINT key)
{
	UINT axis = 1;
	FLOAT step;
	bool page = false;
	switch(key)
	{
	case VK_LEFT:
	case VK_RIGHT:
		axis = 0;
		step = key == VK_LEFT ? -16.0f : 16.0f;
		break;
	case VK_UP:
	case VK_DOWN:
		step = key == VK_UP ? -16.0f : 16.0f;
		break;
	case VK_NEXT:
	case VK_PRIOR:
		page = true;
		step = key == VK_PRIOR ? -1.0f : 1.0f;
		break;
	case VK_HOME:
	case VK_END:
		step = key == VK_HOME ? -FLT_MAX : FLT_MAX;
		break;
	default:
		return false;
	}
	TStackRef<CTritonDocument> document(m_srDocument);
	if(S_OK != PrepareDocumentLayout(document->GetTextContent()) || m_srDocument != static_cast<CTritonDocument*>(document))
	{
		return false;
	}
	sysint element = document->FocusedDomElement();
	if(element < 0 && m_scrollKeyLoad == m_nDocumentLoad)
	{
		element = m_srDocument->FindDomIdentity(m_scrollKeyElement);
	}
	return element >= 0 && m_srDocument->DialogAllowsElement(element) && ScrollAncestor(element, axis, step, page, TritonEventKeyboard);
}

bool CTritonControl::HandleElementScrollbar (UINT message, LPARAM point)
{
	bool down = WM_LBUTTONDOWN == message || WM_LBUTTONDBLCLK == message;
	if(!m_srDocument || (!down && !m_scrollDragElement))
	{
		return false;
	}
	CTritonTextContent* content = m_srDocument->GetTextContent();
	CTritonDisplayList& display = m_renderer.Display();
	const INT x = GET_X_LPARAM(point);
	const INT y = GET_Y_LPARAM(point);
	bool text;
	const sysint element = down ? m_renderer.ElementAtPoint(content, x, y, &text) :
		m_srDocument->FindDomIdentity(m_scrollDragElement);
	const TritonScrollBox* box = display.Content() == content ? display.ScrollBox(element) : NULL;
	if(down)
	{
		m_scrollKeyElement = element >= 0 ? content->GetElement(element).editId : 0;
		m_scrollKeyLoad = m_nDocumentLoad;
	}
	if(box && m_srDocument->DialogAllowsElement(element))
	{
		FLOAT sx;
		FLOAT sy;
		m_renderer.ReadScroll(sx, sy);
		const FLOAT scale = 1.0f / m_renderer.CssToClientPixels(1.0f);
		for(UINT axis = 0; axis < 2; ++axis)
		{
			FLOAT at;
			FLOAT start;
			FLOAT size;
			FLOAT travel;
			if(!box->bar[axis] || (!down && m_viewScrollDrag != axis + 1) ||
				!display.ScrollbarPoint(element, axis, x * scale, y * scale, sx, sy, !down, at, start, size, travel))
			{
				continue;
			}
			if(down && at >= start && at < start + size)
			{
				const ULONG identity = m_scrollKeyElement;
				if(travel > 0 && CaptureView())
				{
					m_viewScrollDrag = axis + 1;
					m_scrollDragElement = identity;
					m_viewScrollGrab = at - start;
				}
				return true;
			}
			if(travel > 0)
			{
				FLOAT position = down ? box->offset[axis] + (at < start ? -box->length[axis] : box->length[axis]) :
					(at - m_viewScrollGrab) * box->limit[axis] / travel;
				if(display.ScrollElement(element, axis ? box->offset[0] : position, axis ? position : box->offset[1], TritonEventPointer))
				{
					InvalidatePresentation();
					QueueTextServicesUpdate();
				}
			}
			if(WM_LBUTTONUP == message)
			{
				m_scrollDragElement = 0;
				m_viewScrollDrag = 0;
				ReleaseViewCapture();
			}
			return true;
		}
	}
	if(m_scrollDragElement)
	{
		CancelSelectionDrag();
		return true;
	}
	return false;
}

bool CTritonControl::ScrollViewWheel (WPARAM keys, LPARAM point, bool horizontal)
{
	const bool shift = !horizontal && (GET_KEYSTATE_WPARAM(keys) & MK_SHIFT);
	SHORT delta = GET_WHEEL_DELTA_WPARAM(keys);
	if(shift)
	{
		horizontal = true;
		delta = static_cast<SHORT>(-delta);
	}
	bool text;
	const sysint hit = m_srDocument ? m_renderer.ElementAtPoint(m_srDocument->GetTextContent(),
		GET_X_LPARAM(point), GET_Y_LPARAM(point), &text) : -1;
	if(m_srDocument && !m_srDocument->DialogAllowsElement(hit))
	{
		return true;
	}
	if(!horizontal && m_srDocument && !m_srDocument->IsDesignMode())
	{
		sysint element;
		sysint label;
		const sysint index = WindowlessFormAtPoint(point, element, label);
		if(index >= 0 && label < 0)
		{
			TritonFormControl& field = m_srDocument->GetTextContent()->Forms()->Control(index);
			if(TritonFormControl::TextArea == field.kind && m_renderer.ScrollFormText(field, index, delta))
			{
				InvalidatePresentation();
				return true;
			}
		}
	}
	if(m_srDocument)
	{
		UINT lines = 3;
		SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
		bool page = WHEEL_PAGESCROLL == lines;
		FLOAT step = (horizontal ? delta : -delta) * (page ? 1.0f : lines * 16.0f) / WHEEL_DELTA;
		if(ScrollAncestor(hit, horizontal ? 0 : 1, step, page, TritonEventPointer))
		{
			return true;
		}
	}
	if(m_fFrameScrolling && m_renderer.ScrollWheel(m_hwnd, delta, horizontal))
	{
		if(IsFrameContext())
		{
			InvalidatePresentation();
		}
		return true;
	}
	return false;
}

bool CTritonControl::HandleViewScrollbar (UINT message, LPARAM point)
{
	if(!IsFrameContext() || !m_fFrameScrolling)
	{
		return false;
	}
	const FLOAT x = static_cast<FLOAT>(GET_X_LPARAM(point));
	const FLOAT y = static_cast<FLOAT>(GET_Y_LPARAM(point));
	TritonViewportScrollbar bars[2];
	m_renderer.ReadViewportScrollbars(bars);
	if(WM_LBUTTONDOWN == message || WM_LBUTTONDBLCLK == message)
	{
		for(UINT axis = 0; axis < ARRAYSIZE(bars); axis++)
		{
			const TritonViewportScrollbar& bar = bars[axis];
			if(bar.limit > 0.0f && InViewportRect(bar.track, x, y))
			{
				const FLOAT at = axis ? y : x;
				const FLOAT thumbStart = axis ? bar.thumb.top : bar.thumb.left;
				const FLOAT thumbEnd = axis ? bar.thumb.bottom : bar.thumb.right;
				if(at >= thumbStart && at < thumbEnd)
				{
					if(CaptureView())
					{
						m_viewScrollDrag = axis + 1;
						m_viewScrollGrab = at - thumbStart;
					}
				}
				else
				{
					m_renderer.ScrollBar(NULL, !axis, at < thumbStart ? SB_PAGEUP : SB_PAGEDOWN);
					InvalidatePresentation();
				}
				return true;
			}
		}
	}
	else if(m_viewScrollDrag)
	{
		const UINT axis = m_viewScrollDrag - 1;
		const TritonViewportScrollbar& bar = bars[axis];
		const FLOAT track = axis ? bar.track.bottom : bar.track.right;
		const FLOAT size = axis ? bar.thumb.bottom - bar.thumb.top : bar.thumb.right - bar.thumb.left;
		if(track > size)
		{
			FLOAT scrollX;
			FLOAT scrollY;
			m_renderer.ReadScroll(scrollX, scrollY);
			const FLOAT offset = ((axis ? y : x) - m_viewScrollGrab) * bar.limit / (track - size);
			m_renderer.ScrollTo(NULL, axis ? scrollX : offset, axis ? offset : scrollY, TritonEventPointer);
			InvalidatePresentation();
		}
		if(WM_LBUTTONUP == message)
		{
			m_viewScrollDrag = 0;
			ReleaseViewCapture();
		}
		return true;
	}
	return false;
}

bool CTritonControl::RouteViewInput (HWND hwnd, UINT message, WPARAM keys, LPARAM position, LRESULT& result)
{
	TStackRef<CTritonControl> self(this);
	CTritonControl* target = this;
	POINT point = {GET_X_LPARAM(position), GET_Y_LPARAM(position)};
	// Consume the previous click before any picker, scrollbar or frame can
	// take the next press. A second double-click message cannot reuse it.
	if(WM_LBUTTONDOWN == message || WM_LBUTTONDBLCLK == message)
	{
		const ULONG first = WM_LBUTTONDBLCLK == message && !m_clicks.second ? m_clicks.first : 0;
		m_clicks.Reset();
		m_clicks.first = first;
		m_clicks.second = WM_LBUTTONDBLCLK == message;
	}
	else if(WM_CANCELMODE == message || WM_CAPTURECHANGED == message)
	{
		m_clicks.Reset();
	}
	const bool wheel = WM_MOUSEWHEEL == message || WM_MOUSEHWHEEL == message;
	const bool menu = WM_CONTEXTMENU == message && reinterpret_cast<HWND>(keys) == hwnd;
	const bool pointer = WM_LBUTTONDOWN == message || WM_LBUTTONDBLCLK == message || WM_MOUSEMOVE == message || WM_LBUTTONUP == message;
	if(wheel || (menu && -1 != position))
	{
		if(!ScreenToClient(hwnd, &point))
		{
			return false;
		}
	}
	const bool focusKey = m_viewFocus && (WM_KEYDOWN == message || WM_CHAR == message);
	if(pointer || wheel || menu || focusKey)
	{
		TStackRef<CTritonControl> previous(focusKey ? FocusedView() : NULL);
		const ULONG_PTR load = previous ? previous->m_nDocumentLoad : 0;
		UpdateWindow(hwnd);
		if(hwnd != m_hwnd || (previous && (FocusedView() != previous || load != previous->m_nDocumentLoad)))
		{
			result = 0;
			return true;
		}
	}
	if(pointer || wheel || (menu && -1 != position))
	{
		if(pointer && m_viewCapture && GetCapture() == hwnd)
		{
			target = m_viewCapture;
		}
		else
		{
			target = ViewAtPoint(point);
			CTritonControl* focused = FocusedView();
			TritonPickerView picker;
			if(focused != target && focused->ReadFormPicker(picker))
			{
				focused->CloseFormPicker();
			}
		}
	}
	else if(WM_CAPTURECHANGED == message || WM_CANCELMODE == message)
	{
		target = m_viewCapture ? m_viewCapture : FocusedView();
		if(WM_CAPTURECHANGED == message)
		{
			m_viewCapture = NULL;
		}
	}
	else if(WM_MOUSELEAVE == message)
	{
		target = m_viewHover ? m_viewHover : this;
		m_viewHover = NULL;
	}
	else
	{
		target = FocusedView();
	}
	TStackRef<CTritonControl> retained(target);
	if(wheel)
	{
		for(TStackRef<CTritonControl> view(target); view;)
		{
			TStackRef<CTritonControl> parent(view->m_frameParent);
			POINT local = point;
			if(WM_MOUSEHWHEEL != message && view->ToLocalPoint(local, false) &&
				view->HandleFormPickerWheel(keys, ViewPosition(local)))
			{
				result = 0;
				return true;
			}
			local = point;
			if(view->ToLocalPoint(local, false) && view->ScrollViewWheel(keys, ViewPosition(local), WM_MOUSEHWHEEL == message))
			{
				result = 0;
				return true;
			}
			if(!view->IsFrameContext())
			{
				break;
			}
			view.Set(parent);
		}
		return false;
	}
	if(pointer)
	{
		m_viewCapturePoint = point;
		if(!target->ToLocalPoint(point, false))
		{
			target->CancelSelectionDrag();
			result = 0;
			return true;
		}
		position = ViewPosition(point);
		if(WM_LBUTTONDOWN == message && target->m_srDocument)
		{
			target->m_srDocument->NotifyDialogUserActivation();
		}
		if(WM_LBUTTONDOWN == message || WM_LBUTTONUP == message)
		{
			for(CTritonControl* ancestor = target->m_frameParent; ancestor; ancestor = ancestor->m_frameParent)
			{
				if(ancestor->m_srDocument)
				{
					ancestor->m_srDocument->m_dialogPointerDown = 0;
				}
			}
		}
		if(target->m_srDocument && target->m_srDocument->GetTextContent()->HasOpenDialogs())
		{
			TStackRef<CTritonDocument> document(target->m_srDocument);
			bool text;
			const sysint hit = target->m_renderer.ElementAtPoint(document->GetTextContent(), point.x, point.y, &text);
			TritonPickerView picker;
			const FLOAT css = 1.0f / target->m_renderer.CssToClientPixels(1.0f);
			const bool insidePicker = target->ReadFormPicker(picker) && InViewportRect(picker.rect, point.x * css, point.y * css);
			if((!insidePicker && document->HandleDialogPointer(hit, message)) || target->m_srDocument != static_cast<CTritonDocument*>(document))
			{
				if(WM_MOUSEMOVE == message && target->m_srDocument == static_cast<CTritonDocument*>(document))
				{
					document->DispatchPointerMotion(-1, &position, keys);
				}
				if(WM_LBUTTONUP == message)
				{
					target->CancelSelectionDrag();
				}
				result = 0;
				return true;
			}
		}
		if(m_viewHover != target)
		{
			TStackRef<CTritonControl> previous(m_viewHover);
			m_viewHover = target;
			if(previous)
			{
				// Leaving the old viewport can call the host and retire the new one.
				const ULONG_PTR load = target->m_nDocumentLoad;
				if(!previous->UpdatePointer(WM_MOUSELEAVE, 0) || hwnd != m_hwnd ||
					m_viewHover != target || load != target->m_nDocumentLoad)
				{
					result = 0;
					return true;
				}
			}
		}
		if((!target->m_scrollDragElement && target->HandleViewScrollbar(message, position)) ||
			target->HandleElementScrollbar(message, position))
		{
			if(WM_MOUSEMOVE == message && target->m_srDocument)
			{
				target->m_srDocument->DispatchPointerMotion(-1, &position, keys);
			}
			result = 0;
			return true;
		}
	}
	if(menu && target->m_srDocument && target->m_srDocument->ModalDialog() >= 0)
	{
		POINT local = point;
		bool text;
		if(-1 == position || !target->ToLocalPoint(local, false) ||
			!target->m_srDocument->DialogAllowsElement(target->m_renderer.ElementAtPoint(target->m_srDocument->GetTextContent(),
				local.x, local.y, &text)))
		{
			result = 0;
			return true;
		}
	}
	result = HandleViewInput(target, hwnd, message, keys, position);
	return true;
}

sysint CTritonControl::FindViewTabStop (sysint previous, bool backward)
{
	if(!m_srDocument)
	{
		return -1;
	}
	const CTritonDocument& document = *m_srDocument;
	CTritonTextContent* content = document.GetTextContent();
	const bool editing = document.IsDesignMode();
	const CTritonForms* forms = content->Forms();
	const INT previousOrder = previous >= 0 ? document.DomTabOrder(previous) : 0;
	INT bestOrder = 0;
	sysint best = -1;
	for(sysint i = 0; i < content->ElementCount(); i++)
	{
		if(!document.CanFocusDomElement(i, true))
		{
			continue;
		}
		const TritonStyledElement& entry = content->GetElement(i);
		if(entry.iFrame >= 0)
		{
			const TritonInlineFrame& frame = content->Frame(entry.iFrame);
			if(!frame.control || frame.control->m_fFrameStaged)
			{
				continue;
			}
		}
		else if(editing)
		{
			continue;
		}
		if(entry.iField >= 0 && forms)
		{
			const TritonFormControl& field = forms->Control(entry.iField);
			if(TritonFormControl::Radio == field.kind && SysStringLen(field.name) && !field.fChecked)
			{
				bool skip = false;
				for(sysint j = 0; j < forms->ControlCount(); j++)
				{
					const TritonFormControl& peer = forms->Control(j);
					if(j != entry.iField && field.IsRadioPeer(peer) && document.CanFocusDomElement(peer.element, true) &&
						(peer.fChecked || (backward ? j > entry.iField : j < entry.iField)))
					{
						skip = true;
						break;
					}
				}
				if(skip)
				{
					continue;
				}
			}
		}
		INT order = document.DomTabOrder(i);
		order = order ? order : INT_MAX;
		const INT start = previousOrder ? previousOrder : INT_MAX;
		if(previous >= 0 && !(backward ? order < start || (order == start && i < previous) :
			order > start || (order == start && i > previous)))
		{
			continue;
		}
		if(best < 0 || (backward ? order > bestOrder || (order == bestOrder && i > best) :
			order < bestOrder || (order == bestOrder && i < best)))
		{
			best = i;
			bestOrder = order;
		}
	}
	return best;
}

bool CTritonControl::TraverseViewTab (bool backward, bool apply)
{
	TStackRef<CTritonControl> view(this);
	sysint previous = m_srDocument ? m_srDocument->FocusedDomElement() : -1;
	bool descending = false;
	while(view && view->m_srDocument)
	{
		TStackRef<CTritonDocument> document(view->m_srDocument);
		const sysint next = view->FindViewTabStop(previous, backward);
		if(next < 0)
		{
			const sysint modal = document->ModalDialog();
			if(modal >= 0)
			{
				if(previous >= 0)
				{
					previous = -1;
					continue;
				}
				if(apply && view->FocusView() && view->m_srDocument == static_cast<CTritonDocument*>(document))
				{
					document->FocusDomElement(document->ModalDialog(), TritonEventKeyboard);
				}
				return true;
			}
			if(descending)
			{
				return !apply || view->FocusView();
			}
			previous = view->m_frameElement;
			CTritonControl* parent = view->m_frameParent;
			view.Set(parent);
			continue;
		}
		if(!apply)
		{
			return true;
		}
		const TritonStyledElement& entry = document->GetTextContent()->GetElement(next);
		if(entry.iFrame >= 0)
		{
			TStackRef<CTritonControl> child(document->GetTextContent()->Frame(entry.iFrame).control);
			if(child && !child->HasCurrentViewport())
			{
				document->ScrollToControl(next, backward);
				const HWND window = view->PresentationWindow();
				if(window)
				{
					UpdateWindow(window);
				}
			}
			if(child && child->HasCurrentViewport())
			{
				descending = true;
				view.Set(child);
				previous = -1;
				continue;
			}
			previous = next;
			continue;
		}
		if(entry.iField >= 0)
		{
			view->FocusFormControl(entry.iField, TritonEventKeyboard);
		}
		else if(view->FocusView() && view->m_srDocument == static_cast<CTritonDocument*>(document))
		{
			document->FocusDomElement(next, TritonEventKeyboard);
			if(document->FocusedDomElement() == next)
			{
				document->ScrollToControl(next, false);
			}
		}
		return true;
	}
	return false;
}
