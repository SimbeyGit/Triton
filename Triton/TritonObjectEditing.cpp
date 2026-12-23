#include <windows.h>
#include <windowsx.h>
#include <mshtmdid.h>
#include "Library\ActiveX\DLLServer.h"
#include "Library\Core\CoreDefs.h"
#include "Gumbo\gumbo.h"
#include "TritonControl.h"
#include "TritonAutomation.h"
#include "TritonHtmlDom.h"

static bool IsSelectableControl (const TritonStyledElement& entry)
{
	return GUMBO_TAG_IMG == entry.tag || GUMBO_TAG_HR == entry.tag ||
		(GUMBO_TAG_SVG == entry.tag && entry.iImage < -1);
}

static VOID ReleaseElements (TArray<IHTMLElement*>& elements)
{
	for(sysint i = 0; i < elements.Length(); i++)
	{
		elements[i]->Release();
	}
	elements.Clear();
}

class CTritonControlRange : public CBaseUnknown, public IHTMLControlRange, public IHTMLControlRange2
{
	TStackRef<CTritonSelection> m_selection;
	TArray<IHTMLElement*> m_elements;

	CTritonDocument* Document () const
	{
		return m_selection->Content()->Document();
	}

public:
	explicit CTritonControlRange (CTritonSelection* selection) : m_selection(selection)
	{
		DLLAddRef();
	}

	~CTritonControlRange ()
	{
		ReleaseElements(m_elements);
		DLLRelease();
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(IHTMLControlRange)
		UNK_INTERFACE(IHTMLControlRange2)
		UNK_INTERFACE_PATH(IDispatch, IHTMLControlRange)
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHODIMP select ()
	{
		return m_selection->SetControls(m_elements);
	}

	IFACEMETHODIMP add (IHTMLControlElement* control)
	{
		HRESULT hr;
		TStackRef<IHTMLElement> element;
		CheckIf(!control, E_INVALIDARG);
		Check(control->QueryInterface(&element));
		hr = addElement(element);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP addElement (IHTMLElement* element)
	{
		HRESULT hr;
		CheckIf(!element || m_selection->ControlIndex(element) < 0, E_INVALIDARG);
		for(sysint i = 0; i < m_elements.Length(); i++)
		{
			CheckIfIgnore(m_elements[i] == element, S_OK);
		}
		Check(m_elements.Append(element));
		element->AddRef();

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP remove (LONG index)
	{
		HRESULT hr = S_OK;
		IHTMLElement* element;
		CheckIf(index < 0 || index >= m_elements.Length(), E_INVALIDARG);
		m_elements.Remove(index, &element);
		element->Release();

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP item (LONG index, IHTMLElement** result)
	{
		HRESULT hr = S_OK;
		CheckIf(!result, E_POINTER);
		*result = NULL;
		CheckIf(index < 0 || index >= m_elements.Length(), E_INVALIDARG);
		SetInterface(*result, m_elements[index]);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP scrollIntoView (VARIANT top)
	{
		HRESULT hr;
		CTritonDocument* document = Document();
		CheckIf(!document, OLE_E_NOCONNECTION);
		CheckIfIgnore(!m_elements.Length(), S_FALSE);
		CheckIf(VT_EMPTY != top.vt && VT_ERROR != top.vt && VT_BOOL != top.vt, DISP_E_TYPEMISMATCH);
		bool alignTop = VT_BOOL != top.vt || VARIANT_FALSE != top.boolVal;
		sysint element = m_selection->ControlIndex(m_elements[alignTop ? 0 : m_elements.Length() - 1]);
		CheckIf(element < 0, OLE_E_NOCONNECTION);
		hr = document->ScrollToControl(element, alignTop);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP queryCommandSupported (BSTR name, VARIANT_BOOL* result)
	{
		CTritonDocument* document = Document();
		return document ? document->queryCommandSupported(name, result) : OLE_E_NOCONNECTION;
	}

	IFACEMETHODIMP queryCommandEnabled (BSTR name, VARIANT_BOOL* result)
	{
		CTritonDocument* document = Document();
		return document ? document->queryCommandEnabled(name, result) : OLE_E_NOCONNECTION;
	}

	IFACEMETHODIMP queryCommandState (BSTR name, VARIANT_BOOL* result)
	{
		CTritonDocument* document = Document();
		return document ? document->queryCommandState(name, result) : OLE_E_NOCONNECTION;
	}

	IFACEMETHODIMP queryCommandIndeterm (BSTR name, VARIANT_BOOL* result)
	{
		CTritonDocument* document = Document();
		return document ? document->queryCommandIndeterm(name, result) : OLE_E_NOCONNECTION;
	}

	IFACEMETHODIMP queryCommandText (BSTR name, BSTR* text)
	{
		CTritonDocument* document = Document();
		return document ? document->queryCommandText(name, text) : OLE_E_NOCONNECTION;
	}

	IFACEMETHODIMP queryCommandValue (BSTR name, VARIANT* value)
	{
		CTritonDocument* document = Document();
		return document ? document->queryCommandValue(name, value) : OLE_E_NOCONNECTION;
	}

	IFACEMETHODIMP execCommand (BSTR name, VARIANT_BOOL prompt, VARIANT value, VARIANT_BOOL* result)
	{
		HRESULT hr;
		TStackRef<CTritonDocument> document(Document());
		CheckIf(!document, OLE_E_NOCONNECTION);
		Check(select());
		CheckIf(document != Document(), E_ABORT);
		hr = document->execCommand(name, prompt, value, result);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP execCommandShowHelp (BSTR, VARIANT_BOOL* result)
	{
		if(!result)
		{
			return E_POINTER;
		}
		*result = VARIANT_FALSE;
		return S_OK;
	}

	IFACEMETHODIMP commonParentElement (IHTMLElement** result)
	{
		HRESULT hr;
		CheckIf(!result, E_POINTER);
		*result = NULL;
		CheckIfIgnore(!m_elements.Length(), S_OK);
		CTritonTextContent* content = m_selection->Content();
		sysint first = m_selection->ControlIndex(m_elements[0]);
		CheckIf(first < 0, OLE_E_NOCONNECTION);
		sysint parent = content->GetElement(first).iParent;
		for(sysint i = 1; i < m_elements.Length(); i++)
		{
			sysint element = m_selection->ControlIndex(m_elements[i]);
			CheckIf(element < 0, OLE_E_NOCONNECTION);
			while(parent >= 0 && (element <= parent || element >= content->GetElement(parent).iAfter))
			{
				parent = content->GetElement(parent).iParent;
			}
		}
		hr = CreateTritonElement(content, parent, result);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP get_length (LONG* count)
	{
		if(!count)
		{
			return E_POINTER;
		}
		*count = static_cast<LONG>(m_elements.Length());
		return S_OK;
	}

	IFACEMETHODIMP GetTypeInfoCount (UINT* count)
	{
		return TritonTypeInfoCount(count);
	}

	IFACEMETHODIMP GetTypeInfo (UINT index, LCID, ITypeInfo** result)
	{
		return TritonTypeInfo(__uuidof(IHTMLControlRange), index, result);
	}

	IFACEMETHODIMP GetIDsOfNames (REFIID iid, LPOLESTR* names, UINT count, LCID, DISPID* ids)
	{
		HRESULT hr = TritonDispatchNames(__uuidof(IHTMLControlRange), iid, names, count, ids);
		if(DISP_E_UNKNOWNNAME == hr)
		{
			hr = TritonDispatchNames(__uuidof(IHTMLControlRange2), iid, names, count, ids);
		}
		return hr;
	}

	IFACEMETHODIMP Invoke (DISPID member, REFIID iid, LCID, WORD flags, DISPPARAMS* arguments, VARIANT* result,
		EXCEPINFO* exception, UINT* argumentError)
	{
		static const IID interfaces[] = {__uuidof(IHTMLControlRange), __uuidof(IHTMLControlRange2)};
		return TritonDispatchInvoke(static_cast<IHTMLControlRange*>(this), interfaces, ARRAYSIZE(interfaces), member, iid,
			flags, arguments, result, exception, argumentError);
	}
};

bool CTritonSelection::HasControls () const
{
	return m_controls.Length() > 0;
}

sysint CTritonSelection::ControlCount () const
{
	return m_controls.Length();
}

sysint CTritonSelection::ControlIndex (IHTMLElement* element) const
{
	for(sysint i = 0; element && i < m_srContent->ElementCount(); i++)
	{
		const TritonStyledElement& entry = m_srContent->GetElement(i);
		if(entry.object == element && IsSelectableControl(entry))
		{
			return i;
		}
	}
	return -1;
}

sysint CTritonSelection::SelectedControl (sysint index) const
{
	return ControlIndex(m_controls[index]);
}

bool CTritonSelection::IsSelectedControl (sysint element) const
{
	IHTMLElement* object = m_srContent->GetElement(element).object;
	for(sysint i = 0; i < m_controls.Length(); i++)
	{
		if(m_controls[i] == object)
		{
			return true;
		}
	}
	return false;
}

VOID CTritonSelection::ClearControls ()
{
	ReleaseElements(m_controls);
}

VOID CTritonSelection::PruneControls ()
{
	for(sysint i = m_controls.Length(); i-- > 0;)
	{
		if(ControlIndex(m_controls[i]) < 0)
		{
			IHTMLElement* element;
			m_controls.Remove(i, &element);
			element->Release();
		}
	}
}

HRESULT CTritonSelection::SetControls (const TArray<IHTMLElement*>& elements)
{
	HRESULT hr;
	TStackRef<CTritonDocument> document(m_srContent->Document());
	TArray<IHTMLElement*> snapshot;
	CheckIf(!document, OLE_E_NOCONNECTION);
	Check(document->CheckDomEdit());
	for(sysint i = 0; i < elements.Length(); i++)
	{
		IHTMLElement* element = elements[i];
		CheckIf(ControlIndex(element) < 0, E_INVALIDARG);
		Check(snapshot.Append(element));
		element->AddRef();
	}
	UINT offset = m_focus;
	if(snapshot.Length())
	{
		offset = m_srContent->TextOffsetAtMarkup(m_srContent->GetElement(ControlIndex(snapshot[0])).cbMarkupStart);
	}
	SetRange(offset, offset, false);
	m_controls.Swap(snapshot);
	if(m_hwnd)
	{
		InvalidateRect(m_hwnd, NULL, FALSE);
	}
	document->EndTypingSequence();
	document->NotifySelectionChanged();

Cleanup:
	ReleaseElements(snapshot);
	return hr;
}

HRESULT CTritonSelection::CreateControlRange (IDispatch** result, bool selected)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonControlRange> range;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	range.Attach(__new CTritonControlRange(this));
	CheckAlloc(range);
	for(sysint i = 0; selected && i < m_controls.Length(); i++)
	{
		Check(range->addElement(m_controls[i]));
	}
	*result = range.StaticCast<IHTMLControlRange>();
	range.Detach();

Cleanup:
	return hr;
}

VOID CTritonSelection::RestoreControls (const TArray<ULONG>& identities)
{
	for(sysint i = 0; i < identities.Length(); i++)
	{
		for(sysint j = 0; j < m_srContent->ElementCount(); j++)
		{
			const TritonStyledElement& element = m_srContent->GetElement(j);
			if(element.editId == identities[i] && IsSelectableControl(element))
			{
				TStackRef<IHTMLElement> object;
				if(SUCCEEDED(CreateTritonElement(m_srContent, j, &object)) && SUCCEEDED(m_controls.Append(object)))
				{
					object.Detach();
				}
				break;
			}
		}
	}
	if(HasControls())
	{
		if(m_hwnd)
		{
			InvalidateRect(m_hwnd, NULL, FALSE);
		}
		else if(m_srContent->Document())
		{
			m_srContent->Document()->InvalidateSelectionView();
		}
	}
}

HRESULT CTritonDocument::ScrollToControl (sysint element, bool top)
{
	HRESULT hr;
	TStackRef<CTritonControl> control(m_pControl);
	CheckIf(!control || !control->PresentationWindow(), OLE_E_NOT_INPLACEACTIVE);
	CheckIfIgnore(!control->m_fFrameScrolling, S_OK);
	Check(control->PrepareDocumentLayout(m_srTextContent));
	CheckIfIgnore(S_OK != hr, S_FALSE);
	hr = control->m_renderer.RevealObject(control->m_hwnd, element, top);
	if(S_FALSE == hr && element >= 0 && element < m_srTextContent->ElementCount())
	{
		control->m_renderer.RevealFragment(control->m_hwnd, m_srTextContent, element, 0);
		hr = S_OK;
	}
	if(S_OK == hr && control->IsFrameContext())
	{
		control->InvalidatePresentation();
	}

Cleanup:
	return hr;
}

static UINT HitResizeHandle (const RECT& box, POINT point)
{
	RECT handle;
	UINT edge;
	for(UINT i = 0; (edge = TritonResizeHandle(box, i, handle)) != 0; i++)
	{
		if(PtInRect(&handle, point))
		{
			return edge;
		}
	}
	return 0;
}

bool CTritonControl::ObjectResizeCursor (LPARAM position)
{
	if(m_srDocument && m_srDocument->IsDesignMode() && m_srDocument->m_fPositioning)
	{
		CTritonSelection* selection = m_srDocument->GetSelection();
		RECT bounds;
		POINT point = {GET_X_LPARAM(position), GET_Y_LPARAM(position)};
		UINT edges = m_resizeEdges;
		if(!edges && selection->ControlCount() == 1 && m_renderer.ObjectClientRect(selection->SelectedControl(0), bounds))
		{
			edges = HitResizeHandle(bounds, point);
		}
		if(edges)
		{
			PCWSTR cursor = IDC_SIZENWSE;
			if(TritonResizeWidth == edges)
			{
				cursor = IDC_SIZEWE;
			}
			else if(TritonResizeHeight == edges)
			{
				cursor = IDC_SIZENS;
			}
			SetCursor(LoadCursorW(NULL, cursor));
			return true;
		}
	}
	return false;
}

bool CTritonControl::PressObject (LPARAM position, bool extend)
{
	TStackRef<CTritonDocument> document(m_srDocument);
	if(!document || FAILED(document->CheckDomEdit()))
	{
		return false;
	}
	CTritonTextContent* content = document->GetTextContent();
	CTritonSelection* selection = document->GetSelection();
	POINT point = {GET_X_LPARAM(position), GET_Y_LPARAM(position)};
	RECT bounds;
	if(!extend && document->m_fPositioning && selection->ControlCount() == 1)
	{
		sysint selected = selection->SelectedControl(0);
		if(m_renderer.ObjectClientRect(selected, bounds))
		{
			UINT edges = HitResizeHandle(bounds, point);
			if(edges && m_renderer.ObjectCssSize(selected, m_resizeWidth, m_resizeHeight))
			{
				if(CaptureView())
				{
					m_resizeElement.Set(content->GetElement(selected).object);
					m_resizeStart = bounds;
					m_resizePreview = bounds;
					m_resizeOrigin = point;
					m_resizeEdges = edges;
					m_resizeRevision = document->m_nRevision;
				}
				return true;
			}
		}
	}
	bool text;
	sysint element = m_renderer.ElementAtPoint(content, point.x, point.y, &text);
	if(element < 0 || !IsSelectableControl(content->GetElement(element)) || !m_renderer.ObjectClientRect(element, bounds))
	{
		return false;
	}
	TStackRef<IHTMLElement> object;
	TArray<IHTMLElement*> controls;
	if(FAILED(CreateTritonElement(content, element, &object)))
	{
		return true;
	}
	for(sysint i = 0; extend && i < selection->ControlCount(); i++)
	{
		sysint old = selection->SelectedControl(i);
		if(old >= 0 && old != element && FAILED(controls.Append(content->GetElement(old).object)))
		{
			return true;
		}
	}
	if(!extend || !selection->IsSelectedControl(element))
	{
		if(FAILED(controls.Append(object)))
		{
			return true;
		}
	}
	selection->SetControls(controls);
	return true;
}

bool CTritonControl::DragObjectResize (UINT message, LPARAM position)
{
	if(!m_resizeEdges)
	{
		return false;
	}
	TStackRef<CTritonDocument> document(m_srDocument);
	if(!document || document->m_nRevision != m_resizeRevision || !document->IsDesignMode())
	{
		CancelObjectResize();
		return true;
	}
	if(m_resizeEdges & TritonResizeWidth)
	{
		m_resizePreview.right = max(m_resizeStart.left + 1, m_resizeStart.right + GET_X_LPARAM(position) - m_resizeOrigin.x);
	}
	if(m_resizeEdges & TritonResizeHeight)
	{
		m_resizePreview.bottom = max(m_resizeStart.top + 1, m_resizeStart.bottom + GET_Y_LPARAM(position) - m_resizeOrigin.y);
	}
	InvalidatePresentation();
	if(WM_LBUTTONUP == message)
	{
		TStackRef<IHTMLElement> element(m_resizeElement);
		UINT edges = m_resizeEdges;
		bool changed = !EqualRect(&m_resizeStart, &m_resizePreview);
		INT width = m_resizeWidth + m_renderer.ClientPixelsToCss(m_resizePreview.right - m_resizeStart.right);
		INT height = m_resizeHeight + m_renderer.ClientPixelsToCss(m_resizePreview.bottom - m_resizeStart.bottom);
		CancelObjectResize();
		if(changed && document == static_cast<CTritonDocument*>(m_srDocument) && document->m_nRevision == m_resizeRevision)
		{
			document->ResizeControl(element, width, height, edges);
		}
	}
	return true;
}

VOID CTritonControl::CancelObjectResize ()
{
	if(m_resizeEdges)
	{
		m_resizeEdges = 0;
		m_resizeElement.Release();
		InvalidatePresentation();
		ReleaseViewCapture();
	}
}

VOID CTritonControl::ReadObjectOutlines (TArray<RECT>& boxes)
{
	if(m_resizeEdges)
	{
		boxes.Append(m_resizePreview);
		return;
	}
	CTritonSelection* selection = m_srDocument->GetSelection();
	for(sysint i = 0; i < selection->ControlCount(); i++)
	{
		RECT box;
		if(m_renderer.ObjectClientRect(selection->SelectedControl(i), box) && FAILED(boxes.Append(box)))
		{
			break;
		}
	}
}
