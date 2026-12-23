#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <mshtmcid.h>
#include <mshtmhst.h>
#include <shlwapi.h>
#include "Library\Core\CoreDefs.h"
#include "Library\Core\StringCore.h"
#include "Library\Util\Formatting.h"
#include "Gumbo\gumbo.h"
#include "TritonControl.h"
#include "TritonInlineSpelling.h"
#include "TritonTransfer.h"

namespace
{
	enum MenuCommand
	{
		OpenLink = 1, CopyLinkAddress, MenuCopyImage, CopyImageAddress, SaveImage, Back, Forward, RefreshPage,
		SpellAddWord = 0x5fff, SpellSuggestionFirst = 0x6000
	};

	struct MenuEntry
	{
		UINT command;
		PCWSTR label;
	};

	const MenuEntry editHistory[] = {{IDM_UNDO, L"&Undo"}, {IDM_REDO, L"&Redo"}};
	const MenuEntry editClipboard[] = {
		{IDM_CUT, L"Cu&t"}, {IDM_COPY, L"&Copy"}, {IDM_PASTE, L"&Paste"}, {IDM_DELETE, L"&Delete"}
	};
	const MenuEntry copySelection = {IDM_COPY, L"&Copy"};
	const MenuEntry selectAll = {IDM_SELECTALL, L"Select A&ll"};

	HRESULT SeparateMenuGroup (HMENU menu)
	{
		HRESULT hr = S_OK;
		INT count = GetMenuItemCount(menu);
		CheckIfGetLastError(count < 0);
		if(count && !(GetMenuState(menu, count - 1, MF_BYPOSITION) & MF_SEPARATOR))
		{
			CheckIfGetLastError(!AppendMenuW(menu, MF_SEPARATOR, 0, NULL));
		}

	Cleanup:
		return hr;
	}

	HRESULT AddSpellingItems (HMENU menu, const TritonSpellSuggestions& suggestions, PCWSTR dictionary)
	{
		HRESULT hr = S_OK;
		for(UINT i = 0; i < suggestions.count; i++)
		{
			WCHAR label[2 * TritonSpellWordLimit + 1];
			PWSTR next = label;
			for(PCWSTR text = suggestions.words[i]; *text; text++)
			{
				if(L'&' == *text)
				{
					*next++ = L'&';
				}
				*next++ = *text;
			}
			*next = 0;
			CheckIfGetLastError(!AppendMenuW(menu, MF_STRING, SpellSuggestionFirst + i, label));
		}
		if(dictionary)
		{
			WCHAR label[TritonSpellLanguageLength + 26];
			Check(Formatting::TPrintF(label, ARRAYSIZE(label), NULL, L"Add to Dictionary (%s)", dictionary));
			CheckIfGetLastError(!AppendMenuW(menu, MF_STRING, SpellAddWord, label));
		}
		if(suggestions.count || dictionary)
		{
			Check(SeparateMenuGroup(menu));
		}

	Cleanup:
		return hr;
	}

	HRESULT AddEditItem (HMENU menu, IOleCommandTarget* target, const MenuEntry& item)
	{
		HRESULT hr;
		OLECMD command = {item.command, 0};
		Check(target->QueryStatus(&CGID_MSHTML, 1, &command, NULL));
		UINT state = command.cmdf & OLECMDF_ENABLED ? MF_ENABLED : MF_GRAYED;
		CheckIfGetLastError(!AppendMenuW(menu, MF_STRING | state, item.command, item.label));

	Cleanup:
		return hr;
	}

	HRESULT ResolveAddress (CTritonDocument* document, BSTR url, BSTR* result, bool link)
	{
		HRESULT hr = S_OK;
		CStackBSTR base;
		CheckIfIgnore(!SysStringLen(url), S_FALSE);
		if(UrlIsW(url, URLIS_URL))
		{
			*result = SysAllocStringLen(url, SysStringLen(url));
		}
		else
		{
			if(link && L'#' == *url)
			{
				Check(document->GetUrl(&base));
			}
			else
			{
				Check(document->GetBaseUrl(&base));
			}
			WCHAR combined[4096];
			DWORD length = ARRAYSIZE(combined);
			Check(UrlCombineW(base, url, combined, &length, URL_DONT_ESCAPE_EXTRA_INFO));
			*result = SysAllocStringLen(combined, length);
		}
		CheckAlloc(*result);

	Cleanup:
		return hr;
	}

	PCWSTR ImageExtension (const TritonResource& image)
	{
		const BYTE* bytes = image.body.GetReadPtr();
		ULONG size = image.body.DataRemaining();
		if(image.srSvg)
		{
			return L"svg";
		}
		if(size >= 8 && 0 == memcmp(bytes, "\x89PNG\r\n\x1a\n", 8))
		{
			return L"png";
		}
		if(size >= 3 && 0 == memcmp(bytes, "\xff\xd8\xff", 3))
		{
			return L"jpg";
		}
		if(size >= 6 && 0 == memcmp(bytes, "GIF8", 4))
		{
			return L"gif";
		}
		if(size >= 2 && 'B' == bytes[0] && 'M' == bytes[1])
		{
			return L"bmp";
		}
		if(size >= 4 && (0 == memcmp(bytes, "II\x2a\0", 4) || 0 == memcmp(bytes, "MM\0\x2a", 4)))
		{
			return L"tif";
		}
		if(size >= 4 && 0 == memcmp(bytes, "\0\0\x01\0", 4))
		{
			return L"ico";
		}
		return L"img";
	}

	HRESULT SaveContextImage (HWND window, const TritonResource& image)
	{
		HRESULT hr;
		CMemoryStream snapshot;
		HANDLE file = INVALID_HANDLE_VALUE;
		ULONG written;
		WCHAR path[MAX_PATH] = {0};
		PCWSTR extension = ImageExtension(image);
		OPENFILENAMEW dialog = {sizeof(dialog)};
		Check(snapshot.Write(image.body.GetReadPtr(), image.body.DataRemaining(), &written));
		wsprintfW(path, L"image.%s", extension);
		dialog.hwndOwner = GetAncestor(window, GA_ROOT);
		dialog.lpstrFilter = L"Image files\0*.*\0";
		dialog.lpstrDefExt = extension;
		dialog.lpstrFile = path;
		dialog.nMaxFile = ARRAYSIZE(path);
		dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
		CheckIfIgnore(!GetSaveFileNameW(&dialog) || !IsWindow(window), S_FALSE);
		file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
		CheckIfGetLastError(INVALID_HANDLE_VALUE == file);
		CheckIfGetLastError(!WriteFile(file, snapshot.GetReadPtr(), snapshot.DataRemaining(), &written, NULL));
		CheckIf(written != snapshot.DataRemaining(), STG_E_WRITEFAULT);

	Cleanup:
		SafeCloseFileHandle(file);
		return hr;
	}
}

bool CTritonControl::IsContextMenuCurrent (HWND window, CTritonDocument* document, ULONG_PTR load, ULONG revision, bool edit) const
{
	return PresentationWindow() == window && m_nDocumentLoad == load && document == static_cast<CTritonDocument*>(m_srDocument) &&
		document->m_nRevision == revision && edit == document->IsDesignMode();
}

HRESULT CTritonControl::ShowContextMenu (LPARAM position, bool resumedSpelling)
{
	HRESULT hr;
	TStackRef<CTritonControl> self(this);
	TStackRef<CTritonDocument> document(m_srDocument);
	TStackRef<IOleClientSite> site(FrameRoot()->m_srClientSite);
	TStackRef<IDocHostUIHandler> handler;
	TStackRef<IHTMLElement> hit;
	CStackBSTR linkAddress;
	CStackBSTR imageAddress;
	HMENU menu = NULL;
	HWND window = PresentationWindow();
	ULONG_PTR generation = m_nDocumentLoad;
	RECT bounds;
	POINT point = {GET_X_LPARAM(position), GET_Y_LPARAM(position)};
	POINT screen = point;
	bool showing = false;
	bool keyboard = -1 == point.x && -1 == point.y;
	bool text = false;
	sysint element = -1;
	sysint imageIndex = -1;
	sysint spellMark = -1;
	sysint formField = -1;
	ULONG formRevision = 0;
	TritonBoundary anchorBoundary;
	TritonBoundary focusBoundary;
	TStackRef<CTritonInlineSpelling> spelling;
	TritonSpellSuggestions suggestions;
	suggestions.count = 0;
	CheckIfIgnore(!window || !document || m_fShowingContextMenu, S_FALSE);
	if(m_inlineSpelling && !resumedSpelling)
	{
		m_inlineSpelling->CancelMenu();
	}
	m_fShowingContextMenu = true;
	showing = true;
	UpdateWindow(window);
	CheckIf(PresentationWindow() != window || m_nDocumentLoad != generation || document != static_cast<CTritonDocument*>(m_srDocument), E_ABORT);
	ULONG revision = document->m_nRevision;
	bool edit = document->IsDesignMode();
	CTritonTextContent* content = document->GetTextContent();
	CTritonSelection* selection = document->GetSelection();
	bool selected;
	CheckIf(!ViewClientRect(bounds), OLE_E_NOT_INPLACEACTIVE);
	if(keyboard)
	{
		point.x = bounds.left + 4;
		point.y = bounds.top + 4;
		formField = document->FocusedTextField();
		if(formField >= 0)
		{
			const TritonFormControl& field = content->Forms()->Control(formField);
			RECT caret;
			if(m_renderer.FormTextRect(field, formField, field.selectionBackward ? field.selectionStart : field.selectionEnd,
				field.textTrailing, caret))
			{
				point.x = caret.left;
				point.y = caret.bottom;
			}
		}
		else
		{
			m_renderer.CaretPoint(content, selection->Focus(), selection->IsTrailing(), point);
		}
		point.x = min(max(point.x, bounds.left), max(bounds.left, bounds.right - 1));
		point.y = min(max(point.y, bounds.top), max(bounds.top, bounds.bottom - 1));
		screen = point;
		CheckIf(!ToScreenPoint(screen), E_ABORT);
		element = selection->EditingElement();
		selected = selection->HasRange();
	}
	else
	{
		CheckIf(!ToLocalPoint(point, true), E_ABORT);
		CheckIfIgnore(!PtInRect(&bounds, point), S_FALSE);
		element = m_renderer.ElementAtPoint(content, point.x, point.y, &text);
		if(!edit && element >= 0)
		{
			sysint field = content->GetElement(element).iField;
			if(field >= 0 && content->Forms()->Control(field).IsText())
			{
				FocusFormControl(field, TritonEventPointer);
				CheckIf(!IsContextMenuCurrent(window, document, generation, revision, edit), E_ABORT);
				formField = document->FocusedTextField() == field ? field : -1;
			}
		}
		LPARAM local = MAKELPARAM(point.x, point.y);
		selected = text && PointInSelection(local);
		if(element >= 0 && selection->IsSelectedControl(element))
		{
			selected = true;
		}
		if(edit && !selected && SelectAtPoint(local, false))
		{
			document->NotifySelectionChanged();
			CheckIf(!IsContextMenuCurrent(window, document, generation, revision, edit), E_ABORT);
		}
	}
	if(formField >= 0)
	{
		const TritonFormControl& field = content->Forms()->Control(formField);
		element = field.element;
		selected = field.selectionStart != field.selectionEnd;
		formRevision = field.textRevision;
	}
	UINT focus = selection->Focus();
	anchorBoundary = selection->AnchorBoundary();
	focusBoundary = selection->FocusBoundary();
	sysint link = content->LinkElement(element);
	DWORD kind = selected ? CONTEXT_MENU_TEXTSELECT : CONTEXT_MENU_DEFAULT;
	if(element >= 0)
	{
		const TritonStyledElement& entry = content->GetElement(element);
		imageIndex = entry.iImage;
		if(-1 != imageIndex || GUMBO_TAG_IMG == entry.tag)
		{
			kind = CONTEXT_MENU_IMAGE;
		}
		else if(link >= 0 && !selected)
		{
			kind = CONTEXT_MENU_ANCHOR;
		}
		else if(entry.iField >= 0 && !selected)
		{
			kind = CONTEXT_MENU_CONTROL;
		}
	}
	if(!resumedSpelling && site && SUCCEEDED(site.QueryInterface(&handler)))
	{
		CheckIf(!IsContextMenuCurrent(window, document, generation, revision, edit), E_ABORT);
		Check(CreateTritonElement(content, element >= 0 ? element : content->GetBodyIndex(), &hit));
		hr = handler->ShowContextMenu(kind, &screen, static_cast<IOleCommandTarget*>(document), hit);
		CheckIfIgnore(S_OK == hr, S_OK);
	}
	CheckIf(!IsContextMenuCurrent(window, document, generation, revision, edit) ||
		!(anchorBoundary == selection->AnchorBoundary()) || !(focusBoundary == selection->FocusBoundary()), E_ABORT);
	CheckIf(formField >= 0 && (document->FocusedTextField() != formField ||
		content->Forms()->Control(formField).textRevision != formRevision), E_ABORT);

	if((edit && (keyboard || text)) || formField >= 0)
	{
		UpdateInlineSpelling();
		spelling.Set(m_inlineSpelling);
		if(spelling)
		{
			UINT offset = focus;
			BOOL trailing = selection->IsTrailing();
			bool found = keyboard;
			if(formField >= 0)
			{
				const TritonFormControl& field = content->Forms()->Control(formField);
				offset = field.selectionBackward ? field.selectionStart : field.selectionEnd;
				bool after = field.textTrailing;
				found = keyboard || S_OK == m_renderer.HitFormText(field, formField, point, offset, after, true);
				trailing = after;
			}
			else if(!keyboard)
			{
				found = S_OK == m_renderer.HitTestCaret(content, point.x, point.y, &offset, &trailing, true);
			}
			if(found)
			{
				spellMark = spelling->FindMark(offset, FALSE != trailing);
				if(keyboard && spellMark < 0)
				{
					spellMark = spelling->FindMark(offset, FALSE == trailing);
				}
				bool ready = spelling->PrepareMenu(spellMark, position, resumedSpelling);
				if(spelling->NeedsTimer() && FAILED(StartDocumentTimer(TRITON_SPELL_TIMER, 30)))
				{
					spelling->CancelMenu();
					ready = true;
				}
				CheckIfIgnore(!ready, S_FALSE);
				spelling->GetSuggestions(spellMark, suggestions);
			}
		}
	}
	const TritonResource* image = -1 != imageIndex ? &content->Image(imageIndex) : NULL;
	if(link >= 0)
	{
		ResolveAddress(document, content->GetElement(link).bstrHref, &linkAddress, true);
	}
	if(CONTEXT_MENU_IMAGE == kind && element >= 0)
	{
		const GumboAttribute* src = gumbo_get_attribute(&content->GetElement(element).node->v.element.attributes, "src");
		if(src && *src->value)
		{
			CStackBSTR authored;
			Check(TritonUtf8ToBstr(src->value, TStrLenChecked(src->value), &authored));
			ResolveAddress(document, authored, &imageAddress, false);
		}
	}
	menu = CreatePopupMenu();
	CheckAlloc(menu);
	Check(AddSpellingItems(menu, suggestions, spelling ? spelling->AdditionDictionary(spellMark) : NULL));
	if(linkAddress)
	{
		PCWSTR address = static_cast<BSTR>(linkAddress);
		bool canOpen = false;
		if(TStrMatchLeftIChecked(address, SLP(L"mailto:")))
		{
			canOpen = !m_fFrameSandboxed;
		}
		else if(!TStrMatchLeftIChecked(address, SLP(L"javascript:")))
		{
			CTritonControl* destination;
			BSTR target = content->GetElement(link).bstrTarget;
			canOpen = SUCCEEDED(ResolveNavigationTarget(target ? target : content->BaseTarget(), &destination)) &&
				SUCCEEDED(destination->CheckInlineFrameUrl(address));
		}
		if(!edit && canOpen)
		{
			CheckIfGetLastError(!AppendMenuW(menu, MF_STRING, OpenLink, L"&Open Link"));
		}
		CheckIfGetLastError(!AppendMenuW(menu, MF_STRING, CopyLinkAddress, L"Copy Link &Address"));
	}
	if(image && image->srImage)
	{
		CheckIfGetLastError(!AppendMenuW(menu, MF_STRING, MenuCopyImage, L"Copy &Image"));
	}
	if(image && image->body.DataRemaining())
	{
		CheckIfGetLastError(!AppendMenuW(menu, MF_STRING, SaveImage, L"Sa&ve Image As..."));
	}
	if(imageAddress)
	{
		CheckIfGetLastError(!AppendMenuW(menu, MF_STRING, CopyImageAddress, L"Copy Ima&ge Address"));
	}
	Check(SeparateMenuGroup(menu));
	if(edit || formField >= 0)
	{
		for(UINT i = 0; i < ARRAYSIZE(editHistory); i++)
		{
			Check(AddEditItem(menu, document, editHistory[i]));
		}
		Check(SeparateMenuGroup(menu));
		for(UINT i = 0; i < ARRAYSIZE(editClipboard); i++)
		{
			Check(AddEditItem(menu, document, editClipboard[i]));
		}
	}
	else if(selected)
	{
		Check(AddEditItem(menu, document, copySelection));
	}
	else if(!linkAddress && CONTEXT_MENU_IMAGE != kind)
	{
		CheckIfGetLastError(!AppendMenuW(menu, MF_STRING | (m_iHistory > 0 ? MF_ENABLED : MF_GRAYED), Back, L"&Back"));
		CheckIfGetLastError(!AppendMenuW(menu, MF_STRING | (m_iHistory + 1 < m_aHistory.Length() ? MF_ENABLED : MF_GRAYED),
			Forward, L"&Forward"));
		CheckIfGetLastError(!AppendMenuW(menu, MF_STRING | (m_iHistory >= 0 ? MF_ENABLED : MF_GRAYED), RefreshPage, L"&Refresh"));
	}
	Check(SeparateMenuGroup(menu));
	Check(AddEditItem(menu, document, selectAll));
	UINT flags = TPM_RETURNCMD | TPM_RIGHTBUTTON | (GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN);
	UINT command = TrackPopupMenuEx(menu, flags, screen.x, screen.y, window, NULL);
	CheckIfIgnore(!command, S_FALSE);
	CheckIf(!IsContextMenuCurrent(window, document, generation, revision, edit) ||
		!(anchorBoundary == selection->AnchorBoundary()) || !(focusBoundary == selection->FocusBoundary()), E_ABORT);
	CheckIf(formField >= 0 && (document->FocusedTextField() != formField ||
		content->Forms()->Control(formField).textRevision != formRevision), E_ABORT);
	if(SpellAddWord == command)
	{
		CheckIf(!(spelling == static_cast<CTritonInlineSpelling*>(m_inlineSpelling)), E_ABORT);
		Check(StartDocumentTimer(TRITON_SPELL_TIMER, 30));
		hr = spelling->AddWord(spellMark);
		if(FAILED(hr) && E_ABORT != hr)
		{
			MessageBoxW(GetAncestor(window, GA_ROOT), L"The word could not be added to the dictionary.", L"Check Spelling", MB_OK | MB_ICONWARNING);
		}
		goto Cleanup;
	}
	if(command >= SpellSuggestionFirst && command < SpellSuggestionFirst + suggestions.count)
	{
		CheckIf(!(spelling == static_cast<CTritonInlineSpelling*>(m_inlineSpelling)), E_ABORT);
		hr = spelling->Correct(spellMark, suggestions.words[command - SpellSuggestionFirst]);
		goto Cleanup;
	}
	switch(command)
	{
	case OpenLink:
		hr = FollowLink(link);
		break;
	case CopyLinkAddress:
		hr = CopyTritonClipboardText(linkAddress);
		break;
	case MenuCopyImage:
		hr = CopyTritonClipboardImage(content->Image(imageIndex).srImage);
		break;
	case CopyImageAddress:
		hr = CopyTritonClipboardText(imageAddress);
		break;
	case SaveImage:
		hr = SaveContextImage(window, content->Image(imageIndex));
		break;
	case Back:
		hr = GoBack();
		break;
	case Forward:
		hr = GoForward();
		break;
	case RefreshPage:
		hr = Refresh();
		break;
	default:
		hr = document->Exec(&CGID_MSHTML, command, OLECMDEXECOPT_DONTPROMPTUSER, NULL, NULL);
		break;
	}

Cleanup:
	if(menu)
	{
		DestroyMenu(menu);
	}
	if(showing)
	{
		m_fShowingContextMenu = false;
	}
	return hr;
}
