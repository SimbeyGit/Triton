#include <windows.h>
#include <windowsx.h>
#include <mshtmcid.h>
#include "Library\Core\CoreDefs.h"
#include "TritonControl.h"
#include "TritonAccessibility.h"
#include "TritonTransfer.h"
#include "Gumbo/gumbo.h"

sysint CTritonDocument::FocusedTextField () const
{
	const sysint element = FocusedDomElement();
	if(!IsDesignMode() && CanFocusDomElement(element, false))
	{
		const sysint field = m_srTextContent->GetElement(element).iField;
		if(field >= 0 && m_srTextContent->Forms()->Control(field).IsText())
		{
			return field;
		}
	}
	return -1;
}

sysint CTritonDocument::SpellableFormField (PCSTR* language) const
{
	const sysint index = FocusedTextField();
	if(language)
	{
		*language = "";
	}
	if(index < 0)
	{
		return -1;
	}
	const TritonFormControl& field = m_srTextContent->Forms()->Control(index);
	if(field.fReadOnly || !SysStringLen(field.value) || (TritonFormControl::TextArea != field.kind &&
		(TritonFormControl::Text != field.kind || (0 != lstrcmpW(field.type, L"text") && 0 != lstrcmpW(field.type, L"search")))))
	{
		return -1;
	}
	bool languageFound = false;
	bool permissionFound = false;
	for(sysint element = field.element; element >= 0; element = m_srTextContent->GetElement(element).iParent)
	{
		const GumboVector& attrs = m_srTextContent->GetElement(element).node->v.element.attributes;
		if(language && !languageFound)
		{
			const GumboAttribute* lang = gumbo_get_attribute(&attrs, "lang");
			if(lang)
			{
				*language = lang->value;
				languageFound = true;
			}
		}
		if(!permissionFound)
		{
			const GumboAttribute* check = gumbo_get_attribute(&attrs, "spellcheck");
			if(check)
			{
				if(0 == lstrcmpiA(check->value, "false"))
				{
					return -1;
				}
				permissionFound = !*check->value || 0 == lstrcmpiA(check->value, "true");
			}
		}
	}
	return index;
}

HRESULT CTritonDocument::ReplaceFormText (sysint field, UINT start, UINT end, PCWSTR text, UINT length, TritonEventOrigin origin,
	PCWSTR inputType, bool composing, FormTextHistory history)
{
	HRESULT hr;
	TStackRef<CTritonDocument> self(this);
	TStackRef<CTritonForms> forms(m_srTextContent->Forms());
	CTritonDomEvent before(L"beforeinput", origin, true, true);
	CTritonDomEvent input(L"input", origin, true, false);
	CTritonGraphemeMap graphemes;
	CStackBSTR baseline;
	const ULONG generation = m_domGeneration;
	CheckIfIgnore(!m_pControl || field < 0 || field != FocusedTextField(), S_FALSE);
	{
		TritonFormControl& control = forms->Control(field);
		const ULONG identity = m_srTextContent->GetElement(control.element).editId;
		const ULONG revision = control.textRevision;
		const UINT units = SysStringLen(control.value);
		const ULONG focus = m_focusRevision;
		const UINT selectionStart = control.selectionStart;
		const UINT selectionEnd = control.selectionEnd;
		const bool backwards = control.selectionBackward;
		CheckIfIgnore(control.fReadOnly || start > end || end > units, S_FALSE);
		Check(graphemes.Build(control.value, units));
		if(start == end)
		{
			start = end = graphemes.Snap(start, control.textTrailing);
		}
		else
		{
			start = graphemes.Snap(start, false);
			end = graphemes.Snap(end, true);
		}
		before.inputType = input.inputType = inputType;
		before.data = input.data = text;
		before.dataLength = input.dataLength = length;
		before.composing = input.composing = composing;
		Check(DispatchDomEvent(control.element, before));
		CheckIfIgnore(before.DefaultPrevented() || generation != m_domGeneration || !m_pControl ||
			m_srTextContent->Forms() != static_cast<CTritonForms*>(forms) || field != FocusedTextField() ||
			m_focusRevision != focus || control.textRevision != revision || control.selectionStart != selectionStart ||
			control.selectionEnd != selectionEnd || control.selectionBackward != backwards ||
			FindDomIdentity(identity) != control.element, S_FALSE);
		if(!control.changeBaseline)
		{
			baseline.Attach(SysAllocStringLen(control.value, units));
			CheckAlloc(baseline);
		}
		if(FormTextNoHistory == history)
		{
			Check(forms->ReplaceText(field, start, end, text, length));
		}
		else
		{
			Check(forms->UndoText(field, FormTextRedo == history));
		}
		if(S_OK == hr && generation == m_domGeneration && FindDomIdentity(identity) >= 0)
		{
			if(baseline && !control.changeBaseline)
			{
				control.changeBaseline.Attach(baseline.Detach());
			}
			Check(DispatchDomEvent(FindDomIdentity(identity), input));
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonDocument::CommitFormTextChange (sysint field, TritonEventOrigin origin)
{
	HRESULT hr;
	TStackRef<CTritonForms> forms(m_srTextContent->Forms());
	TritonFormControl& control = forms->Control(field);
	CTritonDomEvent change(L"change", origin, true, false);
	CheckIfIgnore(!control.changeBaseline, S_FALSE);
	{
		const UINT length = SysStringLen(control.changeBaseline);
		const bool changed = length != SysStringLen(control.value) ||
			0 != memcmp(static_cast<BSTR>(control.changeBaseline), static_cast<BSTR>(control.value), length * sizeof(WCHAR));
		control.ClearChangeBaseline();
		CheckIfIgnore(!changed, S_FALSE);
	}
	hr = DispatchDomEvent(control.element, change);

Cleanup:
	return hr;
}

HRESULT CTritonDocument::StepFormNumber (sysint field, bool up, TritonEventOrigin origin)
{
	HRESULT hr;
	TStackRef<CTritonForms> forms(m_srTextContent->Forms());
	CStackBSTR value;
	Check(forms->FormatNumberStep(field, up, &value));
	CheckIfIgnore(S_OK != hr, S_FALSE);
	Check(ReplaceFormText(field, 0, SysStringLen(forms->Control(field).value), value, value.Length(), origin, L"insertReplacementText"));
	if(S_OK == hr && m_srTextContent->Forms() == static_cast<CTritonForms*>(forms))
	{
		hr = CommitFormTextChange(field, origin);
	}

Cleanup:
	return hr;
}

VOID CTritonControl::FormSelectionChanged (sysint field)
{
	if(m_srDocument && PresentationWindow() && field == m_srDocument->FocusedTextField())
	{
		CTritonTextContent* content = m_srDocument->GetTextContent();
		if(SUCCEEDED(PrepareDocumentLayout(content)))
		{
			m_renderer.RevealFormText(content->Forms()->Control(field), field, true);
		}
		ResetEditCaret();
		InvalidatePresentation();
		NotifyAccessibility(TritonAccessibleFormState);
		QueueTextServicesUpdate();
	}
}

static UINT FormTextFocus (const TritonFormControl& field)
{
	return field.selectionBackward ? field.selectionStart : field.selectionEnd;
}

static UINT FormTextAnchor (const TritonFormControl& field)
{
	return field.selectionBackward ? field.selectionEnd : field.selectionStart;
}

static bool IsFormWordCharacter (WCHAR ch)
{
	WORD kind = 0;
	return L'_' == ch || (GetStringTypeW(CT_CTYPE1, &ch, 1, &kind) && (kind & (C1_ALPHA | C1_DIGIT)));
}

static VOID FormWordAt (const TritonFormControl& field, const CTritonGraphemeMap& graphemes,
	UINT& first, UINT& last, bool trailing)
{
	BSTR text = field.value;
	const UINT length = SysStringLen(text);
	if((trailing || first == length) && first)
	{
		first = graphemes.Move(first, false);
	}
	last = graphemes.Move(first, true);
	if(first < length && IsFormWordCharacter(text[first]))
	{
		while(first)
		{
			UINT before = graphemes.Move(first, false);
			if(!IsFormWordCharacter(text[before]))
			{
				break;
			}
			first = before;
		}
		while(last < length && IsFormWordCharacter(text[last]))
		{
			last = graphemes.Move(last, true);
		}
	}
}

bool CTritonControl::PressFormText (LPARAM point, WPARAM state, bool word, bool extend)
{
	TStackRef<CTritonDocument> document(m_srDocument);
	if(!document || document->IsDesignMode())
	{
		return false;
	}
	sysint target, label;
	sysint index = WindowlessFormAtPoint(point, target, label);
	CTritonTextContent* content = document->GetTextContent();
	if(index < 0 || (label >= 0 && (word || extend)) || !content->Forms()->Control(index).IsText())
	{
		return false;
	}
	const TritonFormControl& field = content->Forms()->Control(index);
	if(field.fDisabled)
	{
		return label < 0;
	}
	const ULONG identity = content->GetElement(field.element).editId;
	const ULONG labelId = label >= 0 ? content->GetElement(label).editId : 0;
	const ULONG_PTR load = m_nDocumentLoad;
	CTritonDomEvent event(L"pointerdown", TritonEventPointer, true, true);
	event.CapturePointer(point, state);
	if(S_OK != document->DispatchDomEvent(target, event) || load != m_nDocumentLoad || !PresentationWindow())
	{
		return true;
	}
	m_textWordEnd = 0;
	if(!labelId)
	{
		FocusFormControl(document->GetTextContent()->FormControlAt(document->FindDomIdentity(identity), NULL), TritonEventPointer);
		if(load != m_nDocumentLoad || !PresentationWindow() || document->FocusedDomElement() != document->FindDomIdentity(identity))
		{
			return true;
		}
		content = document->GetTextContent();
		index = document->FocusedTextField();
		if(index < 0 || FAILED(PrepareDocumentLayout(content)))
		{
			return true;
		}
		TritonFormControl& current = content->Forms()->Control(index);
		POINT at = {GET_X_LPARAM(point), GET_Y_LPARAM(point)};
		UINT offset;
		bool trailing;
		CTritonGraphemeMap graphemes;
		if(S_OK == m_renderer.HitFormText(current, index, at, offset, trailing, true) &&
			SUCCEEDED(graphemes.Build(current.value, SysStringLen(current.value))))
		{
			offset = graphemes.Snap(offset, trailing);
			UINT anchor = extend ? FormTextAnchor(current) : offset;
			if(word && !extend)
			{
				FormWordAt(current, graphemes, anchor, offset, trailing);
				m_textWordEnd = offset;
				trailing = true;
			}
			m_textAnchor = anchor;
			current.textColumn = -1.0f;
			content->Forms()->SetSelection(index, min(anchor, offset), max(anchor, offset), offset < anchor, trailing);
		}
		else
		{
			return true;
		}
	}
	if(load == m_nDocumentLoad && PresentationWindow())
	{
		if(CaptureView())
		{
			m_labelDownPoint = point;
			m_textPress = identity;
			m_textPressLabel = labelId;
		}
	}
	return true;
}

VOID CTritonControl::DragFormText (UINT message, LPARAM point, WPARAM state)
{
	TStackRef<CTritonDocument> document(m_srDocument);
	const ULONG identity = m_textPress;
	const ULONG labelId = m_textPressLabel;
	const ULONG_PTR load = m_nDocumentLoad;
	const bool moved = SelectionDragThreshold(point);
	if(!labelId && document && document->FocusedDomElement() == document->FindDomIdentity(identity))
	{
		const sysint index = document->FocusedTextField();
		CTritonTextContent* content = document->GetTextContent();
		if(index >= 0 && (WM_MOUSEMOVE == message || (WM_LBUTTONUP == message && moved)) &&
			(!m_textWordEnd || moved) && SUCCEEDED(PrepareDocumentLayout(content)))
		{
			CTritonForms* forms = content->Forms();
			TritonFormControl& field = forms->Control(index);
			const POINT at = {GET_X_LPARAM(point), GET_Y_LPARAM(point)};
			UINT offset;
			bool trailing;
			CTritonGraphemeMap graphemes;
			if(S_OK == m_renderer.HitFormText(field, index, at, offset, trailing, true) &&
				SUCCEEDED(graphemes.Build(field.value, SysStringLen(field.value))))
			{
				offset = graphemes.Snap(offset, trailing);
				UINT anchor = m_textAnchor;
				if(m_textWordEnd && (offset < anchor || offset > m_textWordEnd))
				{
					UINT end;
					FormWordAt(field, graphemes, offset, end, trailing);
					if(offset < m_textAnchor)
					{
						anchor = m_textWordEnd;
						trailing = false;
					}
					else
					{
						offset = end;
						trailing = true;
					}
				}
				else if(m_textWordEnd)
				{
					offset = m_textWordEnd;
					trailing = true;
				}
				forms->SetSelection(index, min(anchor, offset), max(anchor, offset), offset < anchor, trailing);
			}
		}
		if(WM_MOUSEMOVE == message)
		{
			TrackSelectionScroll(point);
		}
	}
	if(WM_LBUTTONUP == message)
	{
		CancelSelectionDrag();
		if(document && !moved && load == m_nDocumentLoad)
		{
			sysint target, label;
			sysint index = WindowlessFormAtPoint(point, target, label);
			if(index >= 0 && document->GetTextContent()->Forms()->Control(index).element == document->FindDomIdentity(identity) &&
				(label < 0 ? !labelId : label == document->FindDomIdentity(labelId)))
			{
				const ULONG hit = document->GetTextContent()->GetElement(target).editId;
				CTritonDomEvent up(L"pointerup", TritonEventPointer, true, true);
				up.CapturePointer(point, state);
				if(S_OK == document->DispatchDomEvent(target, up) && load == m_nDocumentLoad)
				{
					document->ActivateWindowlessForm(document->FindDomIdentity(hit), TritonEventPointer, &up.mouse);
				}
			}
		}
	}
}

bool CTritonControl::FormTextChar (WPARAM key, LPARAM flags)
{
	TStackRef<CTritonDocument> document(m_srDocument);
	const sysint index = document ? document->FocusedTextField() : -1;
	if(index < 0)
	{
		return false;
	}
	if(key > 0xffff || m_fImeComposing || (m_textServiceScan && m_textServiceScan == (flags & 0x01ff0000)))
	{
		return true;
	}
	TritonFormControl& field = document->GetTextContent()->Forms()->Control(index);
	const WCHAR ch = static_cast<WCHAR>(key);
	const WCHAR high = m_highSurrogate;
	m_highSurrogate = 0;
	if(ch >= 0xd800 && ch <= 0xdbff)
	{
		m_highSurrogate = ch;
	}
	else if(ch >= 0xdc00 && ch <= 0xdfff)
	{
		if(high)
		{
			const WCHAR pair[] = {high, ch};
			document->ReplaceFormText(index, field.selectionStart, field.selectionEnd, pair, ARRAYSIZE(pair), TritonEventKeyboard);
		}
	}
	else if(ch >= L' ' || (L'\r' == ch && TritonFormControl::TextArea == field.kind))
	{
		document->ReplaceFormText(index, field.selectionStart, field.selectionEnd, &ch, 1, TritonEventKeyboard,
			L'\r' == ch || L'\n' == ch ? L"insertLineBreak" : L"insertText");
	}
	return true;
}

static DWORD FormTextShortcut (WPARAM key, bool control, bool shift)
{
	if(VK_INSERT == key)
	{
		return control ? IDM_COPY : shift ? IDM_PASTE : 0;
	}
	if(VK_DELETE == key && shift)
	{
		return IDM_CUT;
	}
	if(control)
	{
		switch(key)
		{
		case 'A':
			return IDM_SELECTALL;
		case 'C':
			return IDM_COPY;
		case 'X':
			return IDM_CUT;
		case 'V':
			return IDM_PASTE;
		case 'Z':
			return shift ? IDM_REDO : IDM_UNDO;
		case 'Y':
			return IDM_REDO;
		}
	}
	return 0;
}

bool CTritonControl::CancelFormKeyDefault (UINT message, WPARAM key, LPARAM flags)
{
	TStackRef<CTritonDocument> document(m_srDocument);
	const sysint element = document ? document->FocusedDomElement() : -1;
	if(element < 0 || !document->DomEvents().HasListeners() || document->GetTextContent()->GetElement(element).iField < 0)
	{
		return false;
	}
	const ULONG focus = document->m_focusRevision;
	const bool down = WM_KEYDOWN == message || WM_SYSKEYDOWN == message;
	CTritonDomEvent event(down ? L"keydown" : L"keyup", TritonEventKeyboard, true, true);
	event.CaptureKey(key, flags, IsComposing(), down);
	TStackRef<CTritonForms> forms(document->GetTextContent()->Forms());
	const bool canceled = S_OK != DispatchFormEvent(*forms, element, event) || document->m_focusRevision != focus;
	if(canceled && !down && VK_SPACE == key && m_simpleSpace && m_srDocument == static_cast<CTritonDocument*>(document))
	{
		if(document->m_pointerState.active == m_simpleSpace)
		{
			document->m_pointerState.active = 0;
			InvalidatePresentation();
		}
		m_simpleSpace = 0;
	}
	return canceled;
}

bool CTritonControl::FormTextKey (UINT message, WPARAM key)
{
	TStackRef<CTritonDocument> document(m_srDocument);
	const sysint index = document ? document->FocusedTextField() : -1;
	if(index < 0 || GetKeyState(VK_MENU) < 0)
	{
		return false;
	}
	DWORD command = 0;
	bool controlKey = GetKeyState(VK_CONTROL) < 0;
	bool shift = GetKeyState(VK_SHIFT) < 0;
	switch(message)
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
	case WM_KEYDOWN:
		command = FormTextShortcut(key, controlKey, shift);
		break;
	}
	if(command)
	{
		RunFormTextCommand(index, command);
		return true;
	}
	if(WM_KEYDOWN != message || VK_TAB == key)
	{
		return false;
	}
	CTritonTextContent* content = document->GetTextContent();
	CTritonForms* forms = content->Forms();
	TritonFormControl& field = forms->Control(index);
	const bool multiline = TritonFormControl::TextArea == field.kind;
	if(VK_RETURN == key)
	{
		if(!multiline)
		{
			TStackRef<CTritonForms> active(forms);
			const ULONG_PTR load = m_nDocumentLoad;
			document->CommitFormTextChange(index, TritonEventKeyboard);
			if(load == m_nDocumentLoad && document->GetTextContent()->Forms() == forms && document->FocusedTextField() == index)
			{
				forms->ImplicitSubmit(index);
			}
		}
		return true;
	}
	if((VK_UP == key || VK_DOWN == key) && !multiline && 0 == lstrcmpW(field.type, L"number"))
	{
		document->StepFormNumber(index, VK_UP == key, TritonEventKeyboard);
		return true;
	}
	if(VK_BACK != key && VK_DELETE != key && VK_LEFT != key && VK_RIGHT != key &&
		VK_HOME != key && VK_END != key && VK_UP != key && VK_DOWN != key)
	{
		return false;
	}
	const UINT length = SysStringLen(field.value);
	CTritonGraphemeMap graphemes;
	if(FAILED(graphemes.Build(field.value, length)))
	{
		return true;
	}
	UINT first = field.selectionStart;
	UINT last = field.selectionEnd;
	if(VK_BACK == key || VK_DELETE == key)
	{
		if(first == last)
		{
			if(VK_BACK == key)
			{
				first = controlKey ? graphemes.MoveWord(field.value, first, false) : graphemes.Move(first, false);
			}
			else
			{
				last = controlKey ? graphemes.MoveWord(field.value, last, true) : graphemes.Move(last, true);
			}
		}
		document->ReplaceFormText(index, first, last, NULL, 0, TritonEventKeyboard,
			VK_BACK == key ? L"deleteContentBackward" : L"deleteContentForward");
		return true;
	}
	UINT offset = FormTextFocus(field);
	bool trailing = field.textTrailing;
	bool forwards = (VK_RIGHT == key) != content->GetElement(field.element).style.rtl;
	if(VK_LEFT == key || VK_RIGHT == key)
	{
		if(!shift && first != last)
		{
			offset = forwards ? last : first;
		}
		else if(!controlKey && SUCCEEDED(PrepareDocumentLayout(content)) &&
			S_OK == m_renderer.MoveFormText(field, index, static_cast<UINT>(key), offset, trailing, field.textColumn))
		{
			forwards = trailing;
		}
		else
		{
			offset = controlKey ? graphemes.MoveWord(field.value, offset, forwards) : graphemes.Move(offset, forwards);
		}
		trailing = forwards;
		field.textColumn = -1.0f;
	}
	else if(!multiline || (controlKey && (VK_HOME == key || VK_END == key)))
	{
		offset = VK_HOME == key || VK_UP == key ? 0 : length;
		trailing = offset != 0;
		field.textColumn = -1.0f;
	}
	else if(FAILED(PrepareDocumentLayout(content)) ||
		S_OK != m_renderer.MoveFormText(field, index, static_cast<UINT>(key), offset, trailing, field.textColumn))
	{
		return true;
	}
	offset = graphemes.Snap(offset, trailing);
	const UINT anchor = shift ? FormTextAnchor(field) : offset;
	forms->SetSelection(index, min(anchor, offset), max(anchor, offset), offset < anchor, trailing);
	return true;
}

DWORD CTritonControl::FormTextCommandFlags (sysint index, DWORD command) const
{
	const CTritonForms* forms = m_srDocument->GetTextContent()->Forms();
	const TritonFormControl& field = forms->Control(index);
	const bool selected = field.selectionStart != field.selectionEnd;
	const bool password = TritonFormControl::Password == field.kind;
	bool enabled;
	switch(command)
	{
	case IDM_COPY:
		enabled = selected && !password;
		break;
	case IDM_CUT:
		enabled = selected && !password && !field.fReadOnly;
		break;
	case IDM_PASTE:
		enabled = !field.fReadOnly && (IsClipboardFormatAvailable(CF_UNICODETEXT) || IsClipboardFormatAvailable(CF_TEXT));
		break;
	case IDM_SELECTALL:
		enabled = SysStringLen(field.value) != 0;
		break;
	case IDM_DELETE:
		enabled = !field.fReadOnly && field.selectionStart < SysStringLen(field.value);
		break;
	case IDM_UNDO:
	case IDM_REDO:
		enabled = forms->CanUndoText(index, IDM_REDO == command);
		break;
	default:
		return 0;
	}
	return OLECMDF_SUPPORTED | (enabled ? OLECMDF_ENABLED : 0);
}

HRESULT CTritonControl::RunFormTextCommand (sysint index, DWORD command)
{
	HRESULT hr;
	TStackRef<CTritonDocument> document(m_srDocument);
	TStackRef<CTritonForms> forms(document->GetTextContent()->Forms());
	TritonFormControl& field = forms->Control(index);
	CStackBSTR text;
	const ULONG_PTR load = m_nDocumentLoad;
	const ULONG revision = field.textRevision;
	UINT start = field.selectionStart;
	UINT end = field.selectionEnd;
	PCWSTR inputType = L"deleteContentForward";
	CheckIf(!(FormTextCommandFlags(index, command) & OLECMDF_ENABLED), OLECMDERR_E_DISABLED);
	if(IDM_SELECTALL == command)
	{
		hr = forms->SetSelection(index, 0, SysStringLen(field.value));
		goto Cleanup;
	}
	if(IDM_UNDO == command || IDM_REDO == command)
	{
		hr = document->ReplaceFormText(index, start, end, NULL, 0, TritonEventNative,
			IDM_REDO == command ? L"historyRedo" : L"historyUndo", false,
			IDM_REDO == command ? CTritonDocument::FormTextRedo : CTritonDocument::FormTextUndo);
		goto Cleanup;
	}
	if(IDM_CUT == command || IDM_COPY == command || IDM_PASTE == command)
	{
		PCWSTR type = IDM_COPY == command ? L"copy" : IDM_CUT == command ? L"cut" : L"paste";
		CTritonDomEvent event(type, TritonEventNative, true, true);
		Check(DispatchFormEvent(*forms, field.element, event));
		CheckIfIgnore(event.DefaultPrevented() || document->FocusedTextField() != index || revision != field.textRevision ||
			start != field.selectionStart || end != field.selectionEnd, S_FALSE);
	}
	if(IDM_CUT == command || IDM_COPY == command)
	{
		CTritonGraphemeMap graphemes;
		Check(graphemes.Build(field.value, SysStringLen(field.value)));
		start = graphemes.Snap(start, false);
		end = graphemes.Snap(end, true);
		text.Attach(SysAllocStringLen(static_cast<BSTR>(field.value) + start, end - start));
		CheckAlloc(text);
		Check(CopyTritonClipboardText(text));
		if(IDM_COPY == command)
		{
			goto Cleanup;
		}
		text.Clear();
		inputType = L"deleteByCut";
	}
	else if(IDM_PASTE == command)
	{
		inputType = L"insertFromPaste";
		Check(ReadTritonClipboardText(&text));
		CheckIfIgnore(S_OK != hr, S_FALSE);
	}
	else if(start == end)
	{
		CTritonGraphemeMap graphemes;
		Check(graphemes.Build(field.value, SysStringLen(field.value)));
		end = graphemes.Move(end, true);
	}
	CheckIfIgnore(load != m_nDocumentLoad || document->GetTextContent()->Forms() != static_cast<CTritonForms*>(forms) ||
		revision != field.textRevision, S_FALSE);
	hr = document->ReplaceFormText(index, start, end, text, text.Length(), TritonEventNative, inputType);

Cleanup:
	return hr;
}
