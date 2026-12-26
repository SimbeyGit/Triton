#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include "Library\Core\CoreDefs.h"
#include "TritonControl.h"
#include "TritonAccessibility.h"

HRESULT CTritonControl::GetFormUrls (BSTR* pbstrDocument, BSTR* pbstrBase)
{
	HRESULT hr;
	CheckIf(!m_srDocument, OLE_E_NOCONNECTION);
	Check(m_srDocument->GetUrl(pbstrDocument));
	hr = m_srDocument->GetBaseUrl(pbstrBase);

Cleanup:
	return hr;
}

HRESULT CTritonControl::NavigateForm (BSTR bstrAction, PCWSTR target, CMemoryStream* pPost, PCWSTR type)
{
	HRESULT hr;
	CheckIf(GetCurrentThreadId() != m_dwThread, RPC_E_WRONG_THREAD);
	CheckIf(!m_srDocument || m_srDocument->IsDesignMode(), OLE_E_NOCONNECTION);
	CheckIfIgnore(m_srDocument->InScript(), E_ACCESSDENIED);
	CheckIf(m_fFrameSandboxed && !m_fFrameForms, E_ACCESSDENIED);
	hr = QueueTargetNavigation(bstrAction, target ? target : m_srDocument->GetTextContent()->BaseTarget(), 0, pPost, type,
		TritonCookieForm);

Cleanup:
	return hr;
}

HRESULT CTritonControl::CompleteDialogForm (CTritonForms& model, sysint element, BSTR result, TritonEventOrigin origin)
{
	HRESULT hr = S_FALSE;
	TStackRef<CTritonDocument> document(m_srDocument);
	CheckIf(GetCurrentThreadId() != m_dwThread, RPC_E_WRONG_THREAD);
	CheckIf(!document || document->GetTextContent()->Forms() != &model, E_ABORT);
	CheckIf(document->IsDesignMode(), OLE_E_NOCONNECTION);
	CheckIf(m_fFrameSandboxed && !m_fFrameForms, E_ACCESSDENIED);
	const CTritonTextContent& content = *document->GetTextContent();
	for(sysint parent = content.GetElement(element).iParent; parent >= 0; parent = content.GetElement(parent).iParent)
	{
		const TritonStyledElement& ancestor = content.GetElement(parent);
		if(IsTritonDialog(ancestor.node))
		{
			hr = document->OperateDialog(ancestor.editId, CTritonDocument::CloseDialog, result, 0, origin);
			break;
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonControl::DispatchFormEvent (CTritonForms& model, sysint element, CTritonDomEvent& event, sysint submitter)
{
	HRESULT hr;
	TStackRef<CTritonControl> self(this);
	TStackRef<CTritonDocument> document(m_srDocument);
	const ULONG_PTR load = m_nDocumentLoad;
	ULONG generation;
	CheckIf(!document || document->GetTextContent()->Forms() != &model, E_ABORT);
	generation = document->m_domGeneration;
	if(submitter >= 0)
	{
		event.submitter = document->GetTextContent()->GetElement(submitter).editId;
	}
	Check(document->DispatchDomEvent(element, event));
	CheckIf(document != static_cast<CTritonDocument*>(m_srDocument) || document->GetTextContent()->Forms() != &model ||
		load != m_nDocumentLoad || generation != document->m_domGeneration, E_ABORT);

Cleanup:
	return hr;
}

HRESULT CTritonControl::ActivateFormSubmitter (CTritonForms& model, sysint element, TritonEventOrigin origin)
{
	TStackRef<CTritonDocument> document(m_srDocument);
	return document && document->GetTextContent()->Forms() == &model ?
		document->ActivateWindowlessForm(element, origin) : E_ABORT;
}

VOID CTritonControl::FormControlChanged (sysint field)
{
	CTritonForms* forms = m_srDocument ? m_srDocument->GetTextContent()->Forms() : NULL;
	if(forms && field >= 0 && field < forms->ControlCount() && forms->Control(field).IsWindowless())
	{
		// A live size or multiple change can turn the open dropdown into a list.
		const TritonFormControl& changed = forms->Control(field);
		if(m_picker.identity && changed.IsListBox() &&
			m_picker.identity == m_srDocument->GetTextContent()->GetElement(changed.element).editId)
		{
			CloseFormPicker();
		}
		++m_srDocument->m_pointerState.formRevision;
		NotifyAccessibility(TritonAccessibleFormState);
		if(forms->Control(field).IsPicker())
		{
			NotifyAccessibility(TritonAccessibleFormValue);
		}
		if(!forms->Control(field).IsChoice())
		{
			m_renderer.InvalidateLayout();
		}
		InvalidatePresentation();
		if(forms->Control(field).IsText())
		{
			NotifyAccessibility(TritonAccessibleFormValue);
			FormSelectionChanged(field);
			QueueTextServicesUpdate();
		}
	}
}

VOID CTritonControl::FocusFormControl (sysint field)
{
	FocusFormControl(field, TritonEventNative);
}

VOID CTritonControl::FocusFormControl (sysint field, TritonEventOrigin origin)
{
	if(PresentationWindow() && m_srDocument && !m_srDocument->IsDesignMode())
	{
		TStackRef<CTritonControl> srThis(this);
		TStackRef<CTritonDocument> srDocument(m_srDocument);
		CTritonSelection* pSelection = srDocument->GetSelection();
		TStackRef<CTritonForms> pForms(pSelection ? pSelection->Content()->Forms() : NULL);
		if(!pForms || field < 0 || field >= pForms->ControlCount() || !pForms->Control(field).CanFocus())
		{
			return;
		}
		const sysint element = pForms->Control(field).element;
		if(srDocument->InScript())
		{
			if(srDocument->AllowScriptDefault())
			{
				srDocument->FocusDomElement(element, TritonEventSynthetic);
			}
			return;
		}
		const ULONG identity = srDocument->GetTextContent()->GetElement(element).editId;
		if(!m_fUIActive && FAILED(DoVerb(OLEIVERB_UIACTIVATE, NULL, NULL, 0, NULL, NULL)))
		{
			return;
		}
		UpdateWindow(PresentationWindow());
		if(!PresentationWindow() || !(srDocument == static_cast<CTritonDocument*>(m_srDocument)))
		{
			return;
		}
		CTritonTextContent* content = srDocument->GetTextContent();
		field = content->FormControlAt(srDocument->FindDomIdentity(identity), NULL);
		if(field < 0 || !srDocument->CanFocusDomElement(content->Forms()->Control(field).element, false) ||
			FAILED(PrepareDocumentLayout(content)))
		{
			return;
		}
		if(TritonEventPointer != origin || srDocument->FocusedDomElement() != srDocument->FindDomIdentity(identity))
		{
			m_renderer.RevealFormControl(m_hwnd, field);
			if(IsFrameContext())
			{
				InvalidatePresentation();
			}
		}
		if(m_picker.identity != identity)
		{
			CloseFormPicker();
		}
		if(FocusView() && srDocument == static_cast<CTritonDocument*>(m_srDocument))
		{
			srDocument->FocusDomElement(srDocument->FindDomIdentity(identity), origin);
		}
	}
}

sysint CTritonControl::FindFormTabStop (sysint previous, bool fBackward)
{
	if(!PresentationWindow() || !m_srDocument || m_srDocument->IsDesignMode())
	{
		return -1;
	}
	CTritonTextContent* content = m_srDocument->GetTextContent();
	CTritonForms* forms = content->Forms();
	if(!forms || previous >= forms->ControlCount() || FAILED(PrepareDocumentLayout(content)))
	{
		return -1;
	}
	TArray<TritonFormBox> boxes;
	if(FAILED(m_renderer.GetEmbeddedWindows(m_hwnd, boxes)))
	{
		return -1;
	}
	sysint count = forms->ControlCount();
	sysint currentElement = previous >= 0 ? forms->Control(previous).element : m_srDocument->FocusedDomElement();
	INT currentOrder = currentElement >= 0 ? m_srDocument->DomTabOrder(currentElement) : -1;
	if(0 == currentOrder)
	{
		currentOrder = INT_MAX;
	}
	sysint next = -1;
	INT nextOrder = fBackward ? -1 : INT_MAX;
	for(sysint i = 0; i < boxes.Length(); i++)
	{
		sysint field = boxes[i].field;
		const TritonFormControl& control = forms->Control(field);
		if(!m_srDocument->CanFocusDomElement(control.element, true) || boxes[i].rect.left >= boxes[i].rect.right ||
			boxes[i].rect.top >= boxes[i].rect.bottom)
		{
			continue;
		}
		if(TritonFormControl::Radio == control.kind && SysStringLen(control.name) && !control.fChecked)
		{
			bool fSkipRadio = false;
			for(sysint j = 0; j < boxes.Length() && !fSkipRadio; j++)
			{
				sysint peer = boxes[j].field;
				const TritonFormControl& other = forms->Control(peer);
				fSkipRadio = peer != field && control.IsRadioPeer(other) && m_srDocument->CanFocusDomElement(other.element, true) &&
					(other.fChecked || (!fBackward && peer < field) || (fBackward && peer > field));
			}
			if(fSkipRadio)
			{
				continue;
			}
		}
		INT order = control.tabIndex ? control.tabIndex : INT_MAX;
		bool fLater = currentElement < 0 || (fBackward ? order < currentOrder || (order == currentOrder && control.element < currentElement) :
			order > currentOrder || (order == currentOrder && control.element > currentElement));
		if(fLater && (next < 0 || (fBackward ? order > nextOrder || (order == nextOrder && field > next) :
			order < nextOrder || (order == nextOrder && field < next))))
		{
			next = field;
			nextOrder = order;
		}
	}
	return next < count ? next : -1;
}

sysint CTritonControl::FindDisclosureTabStop (sysint previous, bool backward)
{
	if(!m_srDocument || m_srDocument->IsDesignMode() || !m_srDocument->GetTextContent()->HasDisclosures())
	{
		return -1;
	}
	CTritonTextContent* content = m_srDocument->GetTextContent();
	CTritonForms* forms = content->Forms();
	sysint current = previous >= 0 && forms && previous < forms->ControlCount() ?
		forms->Control(previous).element : m_srDocument->FocusedDomElement();
	INT from = current >= 0 ? m_srDocument->DomTabOrder(current) : 0;
	sysint best = -1;
	INT bestOrder = 0;
	for(sysint i = content->GetBodyIndex() + 1; i < content->ElementCount(); ++i)
	{
		if(m_srDocument->IsDisclosureLabel(i) && m_srDocument->CanFocusDomElement(i, true))
		{
			INT order = m_srDocument->DomTabOrder(i);
			bool follows = current < 0 || (backward ? order < from || (order == from && i < current) :
				order > from || (order == from && i > current));
			if(follows && (best < 0 || (backward ? order >= bestOrder : order < bestOrder)))
			{
				best = i;
				bestOrder = order;
			}
		}
	}
	return best;
}

bool CTritonControl::TabFormControl (sysint previous, bool fBackward)
{
	UNREFERENCED_PARAMETER(previous);
	return TraverseViewTab(fBackward, true);
}

sysint CTritonControl::WindowlessFormAtPoint (LPARAM point, sysint& target, sysint& label) const
{
	target = -1;
	label = -1;
	if(!m_srDocument || m_srDocument->IsDesignMode())
	{
		return -1;
	}
	CTritonTextContent* content = m_srDocument->GetTextContent();
	bool text;
	target = m_renderer.ElementAtPoint(content, GET_X_LPARAM(point), GET_Y_LPARAM(point), &text);
	const sysint field = content->FormControlAt(target, &label);
	return field >= 0 && content->Forms()->Control(field).IsWindowless() ? field : -1;
}

bool CTritonControl::PressSimpleForm (LPARAM point, WPARAM state, bool selectLabel)
{
	TStackRef<CTritonDocument> document(m_srDocument);
	sysint target;
	sysint label;
	const sysint field = WindowlessFormAtPoint(point, target, label);
	if(field < 0 || (label >= 0 && selectLabel))
	{
		return false;
	}
	const CTritonTextContent* content = document->GetTextContent();
	const TritonFormControl& form = content->Forms()->Control(field);
	if(!form.IsSimple() && !form.IsPicker())
	{
		return false;
	}
	if(!form.CanFocus())
	{
		return label < 0;
	}
	const ULONG identity = content->GetElement(form.element).editId;
	const ULONG pressed = label >= 0 ? content->GetElement(label).editId : identity;
	const ULONG_PTR load = m_nDocumentLoad;
	const HWND hwnd = PresentationWindow();
	CTritonDomEvent event(L"pointerdown", TritonEventPointer, true, true);
	event.CapturePointer(point, state);
	if(S_OK == document->DispatchDomEvent(target, event) && load == m_nDocumentLoad && hwnd == PresentationWindow())
	{
		if(label < 0)
		{
			FocusFormControl(document->GetTextContent()->FormControlAt(document->FindDomIdentity(identity), NULL), TritonEventPointer);
		}
		if(load == m_nDocumentLoad && hwnd == PresentationWindow() && document->FindDomIdentity(pressed) >= 0)
		{
			if(CaptureView())
			{
				m_labelDownPoint = point;
				m_simplePress = pressed;
				m_simplePressControl = identity;
			}
		}
	}
	return true;
}

VOID CTritonControl::ReleaseSimpleForm (LPARAM point, WPARAM state)
{
	TStackRef<CTritonDocument> document(m_srDocument);
	const ULONG_PTR load = m_nDocumentLoad;
	const ULONG pressed = m_simplePress;
	const ULONG identity = m_simplePressControl;
	sysint target;
	sysint label;
	const sysint field = WindowlessFormAtPoint(point, target, label);
	CancelSelectionDrag();
	if(field >= 0 && load == m_nDocumentLoad)
	{
		const CTritonTextContent* content = document->GetTextContent();
		const sysint element = content->Forms()->Control(field).element;
		if(element == document->FindDomIdentity(identity) && (label >= 0 ? label : element) == document->FindDomIdentity(pressed))
		{
			const ULONG hit = content->GetElement(target).editId;
			CTritonDomEvent event(L"pointerup", TritonEventPointer, true, true);
			event.CapturePointer(point, state);
			if(S_OK == document->DispatchDomEvent(target, event) && load == m_nDocumentLoad)
			{
				target = document->FindDomIdentity(hit);
				sysint after = document->GetTextContent()->FormControlAt(target, NULL);
				if(after >= 0 && document->GetTextContent()->Forms()->Control(after).element == document->FindDomIdentity(identity))
				{
					document->ActivateWindowlessForm(target, TritonEventPointer, &event.mouse);
				}
			}
		}
	}
}

bool CTritonControl::HandleSimpleFormKey (UINT message, WPARAM key, LPARAM flags)
{
	TStackRef<CTritonDocument> document(m_srDocument);
	if(!document || document->IsDesignMode() || GetKeyState(VK_CONTROL) < 0 || GetKeyState(VK_MENU) < 0)
	{
		return false;
	}
	const sysint element = document->FocusedDomElement();
	const CTritonTextContent* content = document->GetTextContent();
	const sysint field = content->FormControlAt(element, NULL);
	const ULONG pressed = m_simpleSpace;
	if(VK_SPACE == key && WM_KEYUP == message)
	{
		m_simpleSpace = 0;
		if(pressed && document->m_pointerState.active == pressed)
		{
			document->m_pointerState.active = 0;
			InvalidatePresentation();
		}
	}
	if(field < 0 || !content->Forms()->Control(field).IsSimple() || !document->CanFocusDomElement(element, false))
	{
		return false;
	}
	const TritonFormControl& control = content->Forms()->Control(field);
	const bool radioArrow = TritonFormControl::Radio == control.kind &&
		(VK_LEFT == key || VK_RIGHT == key || VK_UP == key || VK_DOWN == key);
	if(!radioArrow && VK_SPACE != key && (VK_RETURN != key || control.IsChoice()))
	{
		return false;
	}
	const ULONG identity = content->GetElement(element).editId;
	if(WM_KEYDOWN == message)
	{
		if(radioArrow)
		{
			MoveFormRadio(field, VK_LEFT == key || VK_UP == key);
		}
		else if(!(flags & 0x40000000))
		{
			if(VK_SPACE == key)
			{
				m_simpleSpace = identity;
				document->m_pointerState.active = identity;
				InvalidatePresentation();
			}
			else
			{
				document->ActivateWindowlessForm(element, TritonEventKeyboard);
			}
		}
	}
	else if(VK_SPACE == key && pressed == identity)
	{
		document->ActivateWindowlessForm(element, TritonEventKeyboard);
	}
	return true;
}

bool CTritonControl::MoveFormRadio (sysint previous, bool fBackward)
{
	if(!m_srDocument || !PresentationWindow() || previous < 0)
	{
		return false;
	}
	TStackRef<CTritonDocument> document(m_srDocument);
	TStackRef<CTritonForms> forms(document->GetTextContent()->Forms());
	if(!forms || previous >= forms->ControlCount())
	{
		return false;
	}
	const TritonFormControl& control = forms->Control(previous);
	TArray<TritonFormBox> boxes;
	if(FAILED(m_renderer.GetEmbeddedWindows(m_hwnd, boxes)))
	{
		return false;
	}
	sysint first = -1;
	sysint next = -1;
	for(sysint i = 0; i < boxes.Length(); i++)
	{
		sysint field = boxes[i].field;
		const TritonFormControl& other = forms->Control(field);
		if(field != previous && control.IsRadioPeer(other) && document->CanFocusDomElement(other.element, false))
		{
			if(first < 0 || (fBackward ? field > first : field < first))
			{
				first = field;
			}
			if((fBackward ? field < previous : field > previous) && (next < 0 || (fBackward ? field > next : field < next)))
			{
				next = field;
			}
		}
	}
	if(first < 0)
	{
		return false;
	}
	sysint field = next >= 0 ? next : first;
	const ULONG identity = document->GetTextContent()->GetElement(forms->Control(field).element).editId;
	FocusFormControl(field, TritonEventKeyboard);
	if(document == static_cast<CTritonDocument*>(m_srDocument))
	{
		document->ActivateWindowlessForm(document->FindDomIdentity(identity), TritonEventKeyboard);
	}
	return true;
}

static bool PickerContains (const D2D1_RECT_F& rect, FLOAT x, FLOAT y)
{
	return x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom;
}

VOID CTritonControl::CloseFormPicker ()
{
	if(m_picker.identity)
	{
		m_picker.identity = 0;
		m_picker.pressed = -1;
		NotifyAccessibility(TritonAccessibleFormState);
		InvalidatePresentation();
	}
}

bool CTritonControl::ReadFormPicker (TritonPickerView& view)
{
	if(!m_picker.identity)
	{
		return false;
	}
	if(!PresentationWindow() || !m_srDocument || m_pickerLoad != m_nDocumentLoad)
	{
		CloseFormPicker();
		return false;
	}
	CTritonTextContent* content = m_srDocument->GetTextContent();
	const sysint element = m_srDocument->FindDomIdentity(m_picker.identity);
	const sysint field = content->FormControlAt(element, NULL);
	TArray<TritonFormBox> boxes;
	RECT client;
	if(field < 0 || element != m_srDocument->FocusedDomElement() || !m_srDocument->CanFocusDomElement(element, false) ||
		FAILED(PrepareDocumentLayout(content)) || FAILED(m_renderer.GetEmbeddedWindows(m_hwnd, boxes)) ||
		!ViewClientRect(client))
	{
		CloseFormPicker();
		return false;
	}
	const TritonFormControl& control = content->Forms()->Control(field);
	const bool calendar = TritonFormControl::Date == control.kind;
	const TritonComputedStyle& style = content->GetElement(element).style;
	const FLOAT rowHeight = TritonChoiceRowHeight(style);
	const FLOAT scale = 1.0f / m_renderer.CssToClientPixels(1.0f);
	const FLOAT width = client.right * scale;
	const FLOAT height = client.bottom * scale;
	if(!calendar && (TritonFormControl::Select != control.kind || control.IsListBox() || !control.choiceRows.Length()))
	{
		CloseFormPicker();
		return false;
	}
	for(sysint i = 0; i < boxes.Length(); ++i)
	{
		const TritonFormBox& box = boxes[i];
		if(box.field != field || box.clip.left >= box.clip.right || box.clip.top >= box.clip.bottom)
		{
			continue;
		}
		const FLOAT below = max(0.0f, height - box.rect.bottom * scale - 2.0f);
		const FLOAT above = max(0.0f, box.rect.top * scale - 2.0f);
		const FLOAT desired = rowHeight * (calendar ? 9 : min(9, control.choiceRows.Length()));
		const bool flip = below < desired && above > below;
		const FLOAT available = flip ? above : below;
		sysint visible = calendar ? 9 : min(min(9, control.choiceRows.Length()), static_cast<sysint>(available / rowHeight));
		FLOAT popupHeight = calendar ? min(height - 4.0f, desired) : visible * rowHeight;
		if(!calendar && !visible)
		{
			// A very short viewport can still host a dropdown in front of its anchor.
			visible = min(control.choiceRows.Length(), static_cast<sysint>((height - 4.0f) / rowHeight));
			popupHeight = visible * rowHeight;
		}
		const FLOAT popupWidth = min(width - 4.0f, max((box.rect.right - box.rect.left) * scale, calendar ? 246.0f : 72.0f));
		if(visible <= 0 || popupHeight < (calendar ? 54.0f : rowHeight) || popupWidth < 12.0f)
		{
			break;
		}
		const FLOAT anchor = (style.rtl ? box.rect.right * scale - popupWidth : box.rect.left * scale);
		const FLOAT left = max(2.0f, min(anchor, width - popupWidth - 2.0f));
		const FLOAT top = max(2.0f, min(flip ? box.rect.top * scale - 1.0f - popupHeight :
			box.rect.bottom * scale + 1.0f, height - popupHeight - 2.0f));
		view = m_picker;
		view.field = field;
		view.rect = D2D1::RectF(left, top, left + popupWidth, top + popupHeight);
		view.rowHeight = rowHeight;
		view.visible = visible;
		view.first = calendar ? 0 : min(m_picker.first, max(0, control.choiceRows.Length() - visible));
		return true;
	}
	CloseFormPicker();
	return false;
}

HRESULT CTritonControl::OpenFormPicker (sysint field)
{
	HRESULT hr = S_OK;
	TritonPickerView view;
	const TritonFormControl& control = m_srDocument->GetTextContent()->Forms()->Control(field);
	CheckIfIgnore(control.fReadOnly || (TritonFormControl::Select == control.kind && !control.choiceRows.Length()), S_FALSE);
	m_picker.identity = m_srDocument->GetTextContent()->GetElement(control.element).editId;
	m_pickerLoad = m_nDocumentLoad;
	m_picker.first = 0;
	m_picker.hot = -1;
	m_picker.pressed = -1;
	m_picker.cursor = control.SelectedOption();
	if(TritonFormControl::Date == control.kind && !ReadTritonFormDate(control.value, m_picker.date))
	{
		if(!ReadTritonFormDate(control.minimum, m_picker.date))
		{
			GetLocalTime(&m_picker.date);
		}
	}
	if(TritonFormControl::Date == control.kind)
	{
		MoveTritonDate(m_picker.date, 0, 0);
	}
	CheckIfIgnore(!ReadFormPicker(view), S_FALSE);
	if(TritonFormControl::Select == control.kind && m_picker.cursor >= 0)
	{
		m_picker.first = max(0, control.RowForOption(m_picker.cursor) - view.visible + 1);
	}
	NotifyAccessibility(TritonAccessibleFormState);
	InvalidatePresentation();

Cleanup:
	return hr;
}

static VOID FirePickerChange (CTritonDocument& document, CTritonTextContent* content, ULONG identity, TritonEventOrigin origin)
{
	if(content == document.GetTextContent() && document.FindDomIdentity(identity) >= 0)
	{
		CTritonDomEvent input(L"input", origin, true, false);
		document.DispatchDomEvent(document.FindDomIdentity(identity), input);
		if(content == document.GetTextContent() && document.FindDomIdentity(identity) >= 0)
		{
			CTritonDomEvent change(L"change", origin, true, false);
			document.DispatchDomEvent(document.FindDomIdentity(identity), change);
		}
	}
}

VOID CTritonControl::RevealFormChoice (TritonFormControl& field, sysint option, sysint visible, sysint& first)
{
	const sysint row = field.RowForOption(option);
	if(row >= 0)
	{
		const sysint next = min(row, max(first, row - visible + 1));
		if(next != first)
		{
			first = next;
			if(field.IsListBox())
			{
				m_renderer.InvalidateLayout();
			}
		}
	}
	InvalidatePresentation();
}

VOID CTritonControl::CommitFormChoice (sysint field, sysint option, TritonEventOrigin origin, bool range, bool toggle, bool all)
{
	TStackRef<CTritonDocument> document(m_srDocument);
	TStackRef<CTritonTextContent> content(document->GetTextContent());
	TStackRef<CTritonForms> forms(content->Forms());
	TritonFormControl& control = forms->Control(field);
	if(!control.CanFocus() || (!all && (option < 0 || option >= control.choices.Length() || control.choices[option]->fDisabled)))
	{
		return;
	}
	const ULONG identity = content->GetElement(control.element).editId;
	if(control.IsListBox() && !all)
	{
		const FLOAT height = TritonChoiceRowHeight(content->GetElement(control.element).style);
		const sysint visible = TritonVisibleChoiceRows(m_renderer.FormBoxHeight(field), height);
		RevealFormChoice(control, option, visible, control.choiceFirstRow);
	}
	const bool changed = forms->ChooseOptions(field, option, range, toggle, all);
	InvalidatePresentation();
	if(changed)
	{
		FirePickerChange(*document, content, identity, origin);
	}
}

VOID CTritonControl::CommitFormDate (sysint field, const SYSTEMTIME* date, TritonEventOrigin origin)
{
	TStackRef<CTritonDocument> document(m_srDocument);
	TStackRef<CTritonTextContent> content(document->GetTextContent());
	TStackRef<CTritonForms> forms(content->Forms());
	TritonFormControl& control = forms->Control(field);
	CStackBSTR value;
	if(control.fReadOnly || !control.CanFocus() || (date && !TritonDateValue(*date, value)) || !control.ValidDate(value))
	{
		return;
	}
	const ULONG identity = content->GetElement(control.element).editId;
	CloseFormPicker();
	if(0 != lstrcmpW(control.value ? static_cast<BSTR>(control.value) : L"", value ? static_cast<BSTR>(value) : L"") &&
		SUCCEEDED(forms->SetValue(field, value)))
	{
		FirePickerChange(*document, content, identity, origin);
	}
}

HRESULT CTritonControl::DefaultFormPicker (sysint field, TritonEventOrigin origin, const LPARAM* point)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonControl> self(this);
	TStackRef<CTritonDocument> document(m_srDocument);
	TStackRef<CTritonTextContent> content(document->GetTextContent());
	TStackRef<CTritonForms> forms(content->Forms());
	TritonFormControl& control = forms->Control(field);
	const ULONG identity = content->GetElement(control.element).editId;
	const ULONG_PTR load = m_nDocumentLoad;
	if(control.IsListBox())
	{
		D2D1_POINT_2F local;
		D2D1_RECT_F box;
		if(point && m_renderer.HitFormBox(field, *point, local, box))
		{
			const FLOAT height = TritonChoiceRowHeight(content->GetElement(control.element).style);
			const sysint visible = TritonVisibleChoiceRows(box.bottom - box.top, height);
			const sysint row = control.FirstChoiceRow(visible) + static_cast<sysint>(local.y / height);
			if(row < control.choiceRows.Length())
			{
				CommitFormChoice(field, control.choiceRows[row], origin, GetKeyState(VK_SHIFT) < 0, GetKeyState(VK_CONTROL) < 0, false);
			}
		}
	}
	else if(TritonFormControl::File == control.kind)
	{
		CheckIf(m_fFrameSandboxed && !m_fFrameForms, E_ACCESSDENIED);
		WCHAR path[4096] = {0};
		OPENFILENAMEW dialog = {sizeof(dialog)};
		dialog.hwndOwner = GetAncestor(PresentationWindow(), GA_ROOT);
		DWORD ownerProcess = 0;
		CheckIf(GetWindowThreadProcessId(dialog.hwndOwner, &ownerProcess) != GetCurrentThreadId() ||
			ownerProcess != GetCurrentProcessId(), E_ACCESSDENIED);
		dialog.lpstrFile = path;
		dialog.nMaxFile = ARRAYSIZE(path);
		dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
		if(GetOpenFileNameW(&dialog) && PresentationWindow() && load == m_nDocumentLoad && document == static_cast<CTritonDocument*>(m_srDocument) &&
			content == document->GetTextContent() && document->FindDomIdentity(identity) == control.element && control.CanFocus())
		{
			Check(forms->SetFile(field, path));
			FirePickerChange(*document, content, identity, origin);
		}
	}
	else if(m_picker.identity == identity)
	{
		CloseFormPicker();
	}
	else
	{
		hr = OpenFormPicker(field);
	}

Cleanup:
	return hr;
}

static sysint NextFormChoice (const TritonFormControl& control, sysint from, INT direction)
{
	for(sysint index = from + direction; index >= 0 && index < control.choices.Length(); index += direction)
	{
		if(!control.choices[index]->fDisabled)
		{
			return index;
		}
	}
	return -1;
}

bool CTritonControl::HandleFormPickerKey (UINT message, WPARAM key)
{
	TStackRef<CTritonDocument> document(m_srDocument);
	if(!document || document->IsDesignMode())
	{
		return false;
	}
	TStackRef<CTritonTextContent> content(document->GetTextContent());
	const sysint element = document->FocusedDomElement();
	const sysint field = content->FormControlAt(element, NULL);
	if(field < 0 || !content->Forms()->Control(field).IsPicker() || !document->CanFocusDomElement(element, false))
	{
		return false;
	}
	TritonFormControl& form = content->Forms()->Control(field);
	TritonPickerView view;
	const bool opened = ReadFormPicker(view);
	const bool select = TritonFormControl::Select == form.kind;
	const bool navigation = VK_UP == key || VK_DOWN == key || VK_LEFT == key || VK_RIGHT == key ||
		VK_HOME == key || VK_END == key || VK_PRIOR == key || VK_NEXT == key;
	const bool ctrl = GetKeyState(VK_CONTROL) < 0;
	const bool shift = GetKeyState(VK_SHIFT) < 0;
	const bool alt = GetKeyState(VK_MENU) < 0;
	if(VK_TAB == key && opened)
	{
		CloseFormPicker();
		return false;
	}
	if(!(VK_SPACE == key || VK_RETURN == key || (opened && VK_ESCAPE == key) ||
		(opened && navigation) || (select && (navigation || VK_F4 == key || (ctrl && L'A' == key && form.fMultiple))) ||
		(TritonFormControl::Date == form.kind && VK_F4 == key)))
	{
		return false;
	}
	if(WM_KEYDOWN != message && WM_SYSKEYDOWN != message)
	{
		return true;
	}
	if(VK_ESCAPE == key || (opened && (VK_F4 == key || (alt && VK_UP == key))))
	{
		CloseFormPicker();
	}
	else if(opened && (VK_RETURN == key || VK_SPACE == key))
	{
		if(select)
		{
			CloseFormPicker();
			CommitFormChoice(field, view.cursor, TritonEventKeyboard, false, false, false);
		}
		else
		{
			CommitFormDate(field, &view.date, TritonEventKeyboard);
		}
	}
	else if(opened && !select && navigation)
	{
		INT days = VK_LEFT == key ? -1 : (VK_RIGHT == key ? 1 : (VK_UP == key ? -7 : (VK_DOWN == key ? 7 : 0)));
		INT months = VK_PRIOR == key ? -1 : (VK_NEXT == key ? 1 : 0);
		if(VK_HOME == key || VK_END == key)
		{
			days = VK_HOME == key ? -static_cast<INT>(view.date.wDayOfWeek) : 6 - view.date.wDayOfWeek;
		}
		MoveTritonDate(m_picker.date, months, days);
		m_picker.hot = -1;
		InvalidatePresentation();
	}
	else if(!opened && !form.IsListBox() && (VK_RETURN == key || VK_SPACE == key || VK_F4 == key || (alt && VK_DOWN == key)))
	{
		document->ActivateWindowlessForm(element, TritonEventKeyboard);
	}
	else if(select)
	{
		sysint current = opened ? view.cursor : (form.IsListBox() && form.choiceCursor >= 0 ? form.choiceCursor : form.SelectedOption());
		if(form.IsListBox() && ctrl && L'A' == key && form.fMultiple)
		{
			CommitFormChoice(field, -1, TritonEventKeyboard, false, false, true);
		}
		else if(form.IsListBox() && VK_SPACE == key)
		{
			CommitFormChoice(field, current, TritonEventKeyboard, shift, form.fMultiple && ctrl, false);
		}
		else if(navigation)
		{
			const INT direction = VK_UP == key || VK_LEFT == key || VK_HOME == key || VK_PRIOR == key ? -1 : 1;
			const sysint limit = direction > 0 ? -1 : form.choices.Length();
			sysint option = NextFormChoice(form, VK_HOME == key ? -1 : (VK_END == key ? form.choices.Length() :
				(current < 0 ? limit : current)), VK_HOME == key ? 1 : (VK_END == key ? -1 : direction));
			if(VK_PRIOR == key || VK_NEXT == key)
			{
				const sysint count = opened ? view.visible : form.rows;
				for(sysint i = 1; i < count && option >= 0; ++i)
				{
					const sysint next = NextFormChoice(form, option, direction);
					if(next < 0)
					{
						break;
					}
					option = next;
				}
			}
			if(option >= 0 && opened)
			{
				m_picker.cursor = option;
				m_picker.hot = -1;
				m_picker.first = view.first;
				RevealFormChoice(form, option, view.visible, m_picker.first);
			}
			else if(option >= 0 && ctrl && !shift && form.fMultiple)
			{
				form.choiceCursor = option;
				const FLOAT height = TritonChoiceRowHeight(content->GetElement(element).style);
				const sysint visible = TritonVisibleChoiceRows(m_renderer.FormBoxHeight(field), height);
				RevealFormChoice(form, option, visible, form.choiceFirstRow);
			}
			else if(option >= 0)
			{
				if(shift && form.fMultiple && form.choiceAnchor < 0)
				{
					form.choiceAnchor = current;
				}
				CommitFormChoice(field, option, TritonEventKeyboard, shift, ctrl, false);
			}
		}
	}
	return true;
}

bool CTritonControl::HandleFormPickerChar (WPARAM key)
{
	TStackRef<CTritonDocument> document(m_srDocument);
	if(!document || document->IsDesignMode())
	{
		return false;
	}
	CTritonTextContent* content = document->GetTextContent();
	const sysint element = document->FocusedDomElement();
	const sysint field = content->FormControlAt(element, NULL);
	if(field < 0 || !content->Forms()->Control(field).IsPicker())
	{
		return false;
	}
	TritonFormControl& form = content->Forms()->Control(field);
	if(TritonFormControl::Select != form.kind || key <= L' ' || 0x7f == key || key > 0xffff || !form.choices.Length())
	{
		return true;
	}
	TritonPickerView view;
	const bool opened = ReadFormPicker(view);
	const ULONG identity = content->GetElement(element).editId;
	const DWORD now = GetTickCount();
	const WCHAR letter = static_cast<WCHAR>(key);
	if(m_pickerSearchField != identity || now - m_pickerTypeTick > 800 || m_pickerSearchLength == ARRAYSIZE(m_pickerSearch))
	{
		m_pickerSearchLength = 0;
	}
	m_pickerTypeTick = now;
	m_pickerSearchField = identity;
	const bool repeat = 1 == m_pickerSearchLength &&
		CSTR_EQUAL == CompareStringW(LOCALE_USER_DEFAULT, NORM_IGNORECASE, m_pickerSearch, 1, &letter, 1);
	if(!repeat)
	{
		m_pickerSearch[m_pickerSearchLength++] = letter;
	}
	const sysint current = opened ? view.cursor : (form.choiceCursor >= 0 ? form.choiceCursor : form.SelectedOption());
	for(sysint i = 0; i < form.choices.Length(); ++i)
	{
		const sysint option = (current + (1 == m_pickerSearchLength || current < 0 ? 1 : 0) + i) % form.choices.Length();
		const TritonFormOption& choice = *form.choices[option];
		if(!choice.fDisabled && SysStringLen(choice.label) >= m_pickerSearchLength &&
			CSTR_EQUAL == CompareStringW(LOCALE_USER_DEFAULT, NORM_IGNORECASE, choice.label, m_pickerSearchLength,
				m_pickerSearch, m_pickerSearchLength))
		{
			if(opened)
			{
				m_picker.cursor = option;
				m_picker.hot = -1;
				m_picker.first = view.first;
				RevealFormChoice(form, option, view.visible, m_picker.first);
			}
			else
			{
				CommitFormChoice(field, option, TritonEventKeyboard, false, false, false);
			}
			break;
		}
	}
	return true;
}

bool CTritonControl::HandleFormPickerPointer (UINT message, LPARAM point)
{
	TritonPickerView view;
	if(!ReadFormPicker(view))
	{
		return false;
	}
	const FLOAT scale = 1.0f / m_renderer.CssToClientPixels(1.0f);
	const FLOAT x = GET_X_LPARAM(point) * scale;
	const FLOAT y = GET_Y_LPARAM(point) * scale;
	const bool down = WM_LBUTTONDOWN == message || WM_LBUTTONDBLCLK == message;
	if(WM_MOUSELEAVE == message || !PickerContains(view.rect, x, y))
	{
		if(WM_LBUTTONUP == message && m_picker.pressed >= 0)
		{
			m_picker.pressed = -1;
			return true;
		}
		if(down)
		{
			sysint target;
			sysint label;
			const sysint hit = WindowlessFormAtPoint(point, target, label);
			CloseFormPicker();
			return hit == view.field;
		}
		else if(m_picker.hot >= 0)
		{
			m_picker.hot = -1;
			InvalidatePresentation();
		}
		return false;
	}
	const TritonFormControl& control = m_srDocument->GetTextContent()->Forms()->Control(view.field);
	sysint row = -1;
	if(TritonFormControl::Select == control.kind)
	{
		row = static_cast<sysint>((y - view.rect.top) / view.rowHeight);
	}
	else
	{
		for(sysint cell = 0; cell < 54; ++cell)
		{
			if(PickerContains(TritonCalendarCell(view.rect, cell), x, y))
			{
				row = cell;
				break;
			}
		}
	}
	if(WM_MOUSEMOVE == message)
	{
		TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, PresentationWindow()};
		TrackMouseEvent(&track);
	}
	if(row != m_picker.hot)
	{
		m_picker.hot = row;
		InvalidatePresentation();
	}
	if(down)
	{
		m_picker.pressed = row;
	}
	else if(WM_LBUTTONUP == message)
	{
		const sysint pressed = m_picker.pressed;
		m_picker.pressed = -1;
		if(row < 0 || row != pressed)
		{
			return true;
		}
		if(TritonFormControl::Select == control.kind)
		{
			const sysint at = view.first + row;
			if(at < control.choiceRows.Length() && control.choiceRows[at] >= 0 && !control.choices[control.choiceRows[at]]->fDisabled)
			{
				const sysint option = control.choiceRows[at];
				CloseFormPicker();
				CommitFormChoice(view.field, option, TritonEventPointer, false, false, false);
			}
		}
		else if(row < 2)
		{
			MoveTritonDate(m_picker.date, row ? 1 : -1, 0);
			InvalidatePresentation();
		}
		else if(52 == row)
		{
			CommitFormDate(view.field, NULL, TritonEventPointer);
		}
		else
		{
			SYSTEMTIME date;
			if(53 == row)
			{
				GetLocalTime(&date);
				CommitFormDate(view.field, &date, TritonEventPointer);
			}
			else if(TritonCalendarDate(view.date, row, date))
			{
				CommitFormDate(view.field, &date, TritonEventPointer);
			}
		}
	}
	return true;
}

bool CTritonControl::HandleNumberPointer (LPARAM point, WPARAM state)
{
	TStackRef<CTritonDocument> document(m_srDocument);
	sysint target;
	sysint label;
	sysint field = WindowlessFormAtPoint(point, target, label);
	if(field < 0 || label >= 0)
	{
		return false;
	}
	TStackRef<CTritonTextContent> content(document->GetTextContent());
	TStackRef<CTritonForms> forms(content->Forms());
	const TritonFormControl& form = forms->Control(field);
	const TritonComputedStyle& style = content->GetElement(form.element).style;
	D2D1_POINT_2F local;
	D2D1_RECT_F box;
	if(!form.IsNumber() || !form.CanFocus() || form.fReadOnly || style.appearanceNone ||
		!m_renderer.HitFormBox(field, point, local, box) ||
		(style.rtl ? local.x >= 17.0f : local.x < box.right - box.left - 17.0f))
	{
		return false;
	}
	const ULONG identity = content->GetElement(form.element).editId;
	const ULONG_PTR load = m_nDocumentLoad;
	CTritonDomEvent press(L"pointerdown", TritonEventPointer, true, true);
	press.CapturePointer(point, state);
	if(S_OK == document->DispatchDomEvent(form.element, press) && load == m_nDocumentLoad && content == document->GetTextContent())
	{
		FocusFormControl(field, TritonEventPointer);
		if(load == m_nDocumentLoad && content == document->GetTextContent() &&
			document->FocusedDomElement() == document->FindDomIdentity(identity))
		{
			document->StepFormNumber(field, local.y < (box.bottom - box.top) * 0.5f, TritonEventPointer);
		}
	}
	return true;
}

bool CTritonControl::HandleFormPickerWheel (WPARAM keys, LPARAM point)
{
	TritonPickerView view;
	const bool opened = ReadFormPicker(view);
	POINT client = {GET_X_LPARAM(point), GET_Y_LPARAM(point)};
	if(!m_srDocument || m_srDocument->IsDesignMode() || (!opened && FAILED(PrepareDocumentLayout(m_srDocument->GetTextContent()))))
	{
		return false;
	}
	sysint target;
	sysint label = -1;
	const LPARAM at = MAKELPARAM(client.x, client.y);
	const sysint field = opened ? view.field : WindowlessFormAtPoint(at, target, label);
	if(field < 0 || (!opened && label >= 0))
	{
		return false;
	}
	TritonFormControl& control = m_srDocument->GetTextContent()->Forms()->Control(field);
	if(!opened && !control.IsListBox())
	{
		return false;
	}
	if(TritonFormControl::Select != control.kind)
	{
		const SHORT delta = GET_WHEEL_DELTA_WPARAM(keys);
		MoveTritonDate(m_picker.date, delta > 0 ? -1 : 1, 0);
		InvalidatePresentation();
		return true;
	}
	const TritonComputedStyle& style = m_srDocument->GetTextContent()->GetElement(control.element).style;
	const FLOAT height = TritonChoiceRowHeight(style);
	D2D1_RECT_F box = {};
	D2D1_POINT_2F local;
	if(!opened && !m_renderer.HitFormBox(field, at, local, box))
	{
		return false;
	}
	const sysint visible = opened ? view.visible : TritonVisibleChoiceRows(box.bottom - box.top, height);
	if(control.choiceRows.Length() <= visible)
	{
		return opened;
	}
	UINT lines = 3;
	SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
	m_choiceWheel += GET_WHEEL_DELTA_WPARAM(keys);
	const INT steps = m_choiceWheel / WHEEL_DELTA;
	m_choiceWheel %= WHEEL_DELTA;
	sysint& first = opened ? m_picker.first : control.choiceFirstRow;
	const sysint distance = WHEEL_PAGESCROLL == lines ? visible : min(static_cast<sysint>(lines), visible);
	const sysint start = opened ? view.first : control.FirstChoiceRow(visible);
	first = max(0, min(control.choiceRows.Length() - visible, start - steps * distance));
	if(!opened)
	{
		m_renderer.InvalidateLayout();
	}
	else
	{
		m_picker.hot = -1;
		m_picker.pressed = -1;
	}
	InvalidatePresentation();
	return true;
}
