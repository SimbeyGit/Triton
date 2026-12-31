#include "EditorCaret.h"

static HRESULT GetEditorSelection (IHTMLDocument2* document, IHTMLTxtRange** range)
{
	HRESULT hr;
	TStackRef<IHTMLSelectionObject> selection;
	TStackRef<IDispatch> dispatch;
	Check(document->get_selection(&selection));
	Check(selection->createRange(&dispatch));
	Check(dispatch.QueryInterface(range));

Cleanup:
	return hr;
}

static HRESULT GetEditorElements (IHTMLDocument2* document, PCWSTR tag, IHTMLElementCollection** elements)
{
	HRESULT hr;
	TStackRef<IHTMLDocument3> dom;
	CStackBSTR name(tag);
	Check(document->QueryInterface(&dom));
	Check(dom->getElementsByTagName(name, elements));

Cleanup:
	return hr;
}

static HRESULT GetEditorElement (IHTMLElementCollection* elements, LONG index, IHTMLElement** element)
{
	HRESULT hr;
	TStackRef<IDispatch> dispatch;
	VARIANT position = {VT_I4};
	VARIANT missing = {0};
	position.lVal = index;
	Check(elements->item(position, missing, &dispatch));
	CheckIf(!dispatch, E_FAIL);
	Check(dispatch.QueryInterface(element));

Cleanup:
	return hr;
}

static HRESULT CheckBreakParagraph (IHTMLDocument2* document, PCWSTR expected, bool afterBreak)
{
	HRESULT hr;
	TStackRef<IHTMLElementCollection> paragraphs;
	TStackRef<IHTMLElement> paragraph;
	CStackBSTR html;
	LONG count;
	Check(GetEditorElements(document, L"p", &paragraphs));
	Check(paragraphs->get_length(&count));
	CheckIf(2 != count, E_FAIL);
	Check(GetEditorElement(paragraphs, 1, &paragraph));
	Check(paragraph->get_innerHTML(&html));
	CheckIf(0 != lstrcmpW(html, expected), E_FAIL);
	if(afterBreak)
	{
		TStackRef<IHTMLTxtRange> range;
		TStackRef<IMarkupServices> services;
		TStackRef<IMarkupPointer> start;
		TStackRef<IMarkupPointer> end;
		TStackRef<IMarkupPointer> edge;
		BOOL collapsed;
		BOOL atEnd;
		Check(GetEditorSelection(document, &range));
		Check(document->QueryInterface(&services));
		Check(services->CreateMarkupPointer(&start));
		Check(services->CreateMarkupPointer(&end));
		Check(services->CreateMarkupPointer(&edge));
		Check(services->MovePointersToRange(range, start, end));
		Check(edge->MoveAdjacentToElement(paragraph, ELEM_ADJ_BeforeEnd));
		Check(start->IsEqualTo(end, &collapsed));
		Check(start->IsEqualTo(edge, &atEnd));
		CheckIf(!collapsed || !atEnd, E_FAIL);
	}

Cleanup:
	if(FAILED(hr))
	{
		wprintf(L"FAIL Shift+Enter expected second paragraph [%ls], got [%ls], HRESULT 0x%08lX\n",
			expected, html ? static_cast<BSTR>(html) : L"", hr);
	}
	return hr;
}

static HRESULT TestEditorSoftBreak (IHTMLDocument2* document, IHTMLElement* body, HWND editor, PCWSTR input, UINT length)
{
	HRESULT hr;
	TStackRef<IOleCommandTarget> commands;
	CStackBSTR empty(L"");
	Check(document->QueryInterface(&commands));
	Check(body->put_innerHTML(empty));
	SetFocus(editor);
	for(UINT i = 0; i < length; i++)
	{
		SendMessageW(editor, WM_CHAR, input[i], 1);
	}
	Check(PressEditorKey(editor, VK_RETURN, false));
	Check(CheckBreakParagraph(document, L"\xa0", false));
	Check(PressEditorKey(editor, VK_RETURN, true));
	Check(CheckBreakParagraph(document, L"<br>", true));
	SendMessageW(editor, WM_CHAR, L'Z', 1);
	Check(CheckBreakParagraph(document, L"<br>Z", false));

	Check(commands->Exec(&CGID_MSHTML, IDM_UNDO, OLECMDEXECOPT_DONTPROMPTUSER, NULL, NULL));
	Check(CheckBreakParagraph(document, L"<br>", true));
	Check(commands->Exec(&CGID_MSHTML, IDM_UNDO, OLECMDEXECOPT_DONTPROMPTUSER, NULL, NULL));
	Check(CheckBreakParagraph(document, L"\xa0", false));
	Check(commands->Exec(&CGID_MSHTML, IDM_REDO, OLECMDEXECOPT_DONTPROMPTUSER, NULL, NULL));
	Check(CheckBreakParagraph(document, L"<br>", true));
	Check(commands->Exec(&CGID_MSHTML, IDM_REDO, OLECMDEXECOPT_DONTPROMPTUSER, NULL, NULL));
	Check(CheckBreakParagraph(document, L"<br>Z", false));

	Check(commands->Exec(&CGID_MSHTML, IDM_UNDO, OLECMDEXECOPT_DONTPROMPTUSER, NULL, NULL));
	Check(PressEditorKey(editor, VK_RETURN, true));
	Check(CheckBreakParagraph(document, L"<br><br>", true));
	Check(PressEditorKey(editor, VK_BACK, false));
	Check(CheckBreakParagraph(document, L"<br>", true));
	SendMessageW(editor, WM_CHAR, L'X', 1);
	Check(CheckBreakParagraph(document, L"<br>X", false));

Cleanup:
	return hr;
}

static HRESULT CheckParagraphCaret (IHTMLDocument2* document, HWND editor, PCWSTR expected, const RECT& position, bool typed = false)
{
	HRESULT hr;
	TStackRef<IHTMLTxtRange> range;
	TStackRef<IHTMLElement> parent;
	CStackBSTR tag;
	CStackBSTR html;
	RECT caret = {0};
	RECT box;
	Check(GetEditorSelection(document, &range));
	Check(range->parentElement(&parent));
	Check(parent->get_tagName(&tag));
	Check(parent->get_innerHTML(&html));
	Check(GetEditorElementRect(parent, box));
	Check(ReadEditorCaret(editor, caret));
	CheckIf(0 != lstrcmpiW(tag, L"P") || 0 != lstrcmpW(html, expected) || box.bottom <= box.top, E_FAIL);
	CheckIf(caret.top != position.top || (typed ? caret.left <= position.left : caret.left != position.left), E_FAIL);

Cleanup:
	if(FAILED(hr))
	{
		wprintf(L"FAIL expected paragraph [%ls] at Y=%ld, got [%ls] at (%ld, %ld), HRESULT 0x%08lX\n",
			expected, position.top, html ? static_cast<BSTR>(html) : L"", caret.left, caret.top, hr);
	}
	return hr;
}

static HRESULT TestDeleteLastUnit (IHTMLDocument2* document, IHTMLElement* body, HWND editor, bool lineBreak, UINT key)
{
	HRESULT hr;
	TStackRef<IOleCommandTarget> commands;
	TStackRef<IHTMLTxtRange> range;
	TStackRef<IHTMLElementCollection> paragraphs;
	TStackRef<IHTMLElement> paragraph;
	CStackBSTR markup(lineBreak ? L"<p style='margin-top:32px'><br></p>" : L"<p style='margin-top:32px'>A</p>");
	RECT first;
	RECT before;
	RECT box;
	Check(document->QueryInterface(&commands));
	Check(body->put_innerHTML(markup));
	SetFocus(editor);
	Check(GetEditorElements(document, L"p", &paragraphs));
	Check(GetEditorElement(paragraphs, 0, &paragraph));
	Check(GetEditorSelection(document, &range));
	Check(range->moveToElementText(paragraph));
	Check(range->collapse(VARIANT_TRUE));
	Check(range->select());
	// Force layout in the hidden host before querying text services.
	Check(GetEditorElementRect(paragraph, box));
	CheckIf(box.bottom <= box.top, E_FAIL);
	Check(ReadEditorCaret(editor, first));
	if(VK_BACK == key)
	{
		Check(PressEditorKey(editor, lineBreak ? VK_DOWN : VK_END, false));
	}
	Check(ReadEditorCaret(editor, before));
	if(VK_BACK == key)
	{
		CheckIf(lineBreak ? before.top <= first.top : before.left <= first.left, E_FAIL);
	}
	Check(PressEditorKey(editor, key, false));
	Check(CheckParagraphCaret(document, editor, L"\xa0", first));
	Check(commands->Exec(&CGID_MSHTML, IDM_UNDO, OLECMDEXECOPT_DONTPROMPTUSER, NULL, NULL));
	Check(CheckParagraphCaret(document, editor, lineBreak ? L"<br>" : L"A", before));
	Check(commands->Exec(&CGID_MSHTML, IDM_REDO, OLECMDEXECOPT_DONTPROMPTUSER, NULL, NULL));
	Check(CheckParagraphCaret(document, editor, L"\xa0", first));
	SendMessageW(editor, WM_CHAR, L'X', 1);
	Check(CheckParagraphCaret(document, editor, L"X", first, true));
	wprintf(L"PASS %ls removes the last %ls and restores the paragraph caret through Undo and Redo (Y=%ld, %ld, %ld)\n",
		VK_BACK == key ? L"Backspace" : L"Delete", lineBreak ? L"break" : L"character", first.top, before.top, first.top);

Cleanup:
	return hr;
}

// Select both edges of each BR through the hosted document. Text services
// report the resulting UTF-16 offset and caret position in client pixels.
static HRESULT TestSoftBreakCaret (IHTMLDocument2* document, IHTMLElement* body, HWND editor,
	PCWSTR html, LONG before, LONG breaks)
{
	HRESULT hr;
	TStackRef<IHTMLElementCollection> elements;
	TStackRef<IHTMLTxtRange> range;
	TStackRef<IMarkupServices> services;
	TStackRef<IMarkupPointer> edge;
	CStackBSTR markup(L"<style>body{margin:10px;font-size:20px;line-height:24px}</style>");
	RECT box;
	RECT previous = {0};
	LONG count;
	HDC dc = GetDC(editor);
	CheckIf(!dc, E_FAIL);
	int dpi = GetDeviceCaps(dc, LOGPIXELSX);
	ReleaseDC(editor, dc);
	CheckAlloc(markup);
	Check(markup.Append(html));
	Check(body->put_innerHTML(markup));
	Check(GetEditorElements(document, L"br", &elements));
	Check(elements->get_length(&count));
	CheckIf(count != breaks, E_FAIL);
	Check(GetEditorSelection(document, &range));
	Check(document->QueryInterface(&services));
	Check(services->CreateMarkupPointer(&edge));
	Check(GetEditorElementRect(body, box));
	for(LONG i = 0; i <= breaks; i++)
	{
		TStackRef<IHTMLElement> element;
		RECT caret;
		LONG offset;
		Check(GetEditorElement(elements, i ? i - 1 : 0, &element));
		Check(edge->MoveAdjacentToElement(element, i ? ELEM_ADJ_AfterEnd : ELEM_ADJ_BeforeBegin));
		Check(services->MoveRangeToPointers(edge, edge, range));
		Check(range->select());
		Check(ReadEditorCaret(editor, caret, &offset));
		VerifyShell(offset == before + i);
		if(i)
		{
			// DOM coordinates are CSS pixels. Text services round each edge to device pixels.
			LONG center = (caret.left + caret.right) / 2;
			VerifyShell(abs(center - MulDiv(box.left, dpi, 96)) <= 1);
			VerifyShell(abs(caret.top - previous.top - MulDiv(24, dpi, 96)) <= 1);
		}
		previous = caret;
	}

Cleanup:
	return hr;
}

static HRESULT TestEditorBreaks (IHTMLDocument2* document, IHTMLElement* body, HWND editor)
{
	HRESULT hr;
	Check(TestDeleteLastUnit(document, body, editor, true, VK_BACK));
	Check(TestDeleteLastUnit(document, body, editor, true, VK_DELETE));
	Check(TestDeleteLastUnit(document, body, editor, false, VK_BACK));
	Check(TestDeleteLastUnit(document, body, editor, false, VK_DELETE));
	Check(TestEditorSoftBreak(document, body, editor, SLP(L"test \xd83d\xde00")));
	Check(TestEditorSoftBreak(document, body, editor, SLP(L"A")));
	wprintf(L"PASS Shift+Enter keeps the caret after the break and preserves it through typing, Undo, Redo and Backspace\n");

	Check(TestSoftBreakCaret(document, body, editor, L"A<br>", 1, 1));
	Check(TestSoftBreakCaret(document, body, editor, L"A<br>Z", 1, 1));
	// Seven UTF-16 units, a paragraph separator, then one or two soft breaks.
	Check(TestSoftBreakCaret(document, body, editor, L"<p>test \xd83d\xde00</p><p><br></p>", 8, 1));
	Check(TestSoftBreakCaret(document, body, editor, L"<p>test \xd83d\xde00</p><p><br><br></p>", 8, 2));
	wprintf(L"PASS soft breaks advance the caret one UTF-16 unit and one line each\n");

Cleanup:
	return hr;
}
