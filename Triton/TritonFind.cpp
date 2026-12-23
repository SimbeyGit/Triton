#include <windows.h>
#include <ole2.h>
#include <commctrl.h>
#include <mshtmcid.h>
#include "Library\ActiveX\DLLServer.h"
#include "Library\Util\Formatting.h"
#include "Gumbo/gumbo.h"
#include "TritonControl.h"
#include "TritonEditingResources.h"
#include "TritonSpellText.h"

namespace
{
	const UINT c_findLimit = TritonTextChangeLimit;
	const UINT c_replaceAllLimit = 2048;
	const sysint c_findPatchLimit = 16 * c_replaceAllLimit;

	bool FindAuthoredText (const CTritonTextContent& content, UINT start, UINT length, TritonBoundaryRange& range)
	{
		range.first = content.BoundaryAtText(start, false);
		range.last = content.BoundaryAtText(start + length, true);
		for(UINT i = start; i < start + length; i++)
		{
			WCHAR ch = content.GetText()[i];
			TritonDomPosition origin = content.MapTextPosition(i, false);
			if(ch < 0x20 || ch == 0xfffc || origin.sourceByte == UINT_MAX || origin.iElement < 0 ||
				content.GetElement(origin.iElement).style.fVisibilityHidden)
			{
				return false;
			}
			sysint count = 0;
			const TritonSpaceSource* sources = L' ' == ch ? content.CollapsedSpaceAt(i, count) : NULL;
			for(sysint j = 0; j < count; j++)
			{
				TritonBoundaryRange source;
				if(!content.SpaceSourceRange(sources[j], source))
				{
					return false;
				}
				if(i + 1 == start + length)
				{
					range.last = source.last;
				}
			}
		}
		const CTritonBoundaryIndex& index = content.Boundaries();
		return index.IsValid(range.first) && index.IsValid(range.last) && index.Compare(range.first, range.last) < 0;
	}

	class CFindPatchBatch
	{
		TArray<BSTR> m_originals;
		ULONG m_lastTextNode;

	public:
		TArray<TritonTextPatch> patches;

		CFindPatchBatch () : m_lastTextNode(0)
		{
		}

		~CFindPatchBatch ()
		{
			for(sysint i = 0; i < m_originals.Length(); i++)
			{
				SysFreeString(m_originals[i]);
			}
		}

		HRESULT Append (TritonTextPatch& patch, const TritonBoundaryNode& node, bool normalized)
		{
			HRESULT hr;
			CStackBSTR raw;
			if(normalized)
			{
				if(!m_originals.Length() || m_lastTextNode != node.id)
				{
					PCSTR bytes = node.dom->v.text.text;
					Check(TritonUtf8ToBstr(bytes, TStrLenChecked(bytes), &raw));
					Check(m_originals.Append(raw));
					raw.Detach();
					m_lastTextNode = node.id;
				}
				BSTR original = m_originals[m_originals.Length() - 1];
				CheckIf(SysStringLen(original) < patch.range.last.offset, E_ABORT);
				patch.original = original + patch.range.first.offset;
			}
			Check(patches.Append(patch));

		Cleanup:
			return hr;
		}
	};

	struct FindSourceSpan
	{
		TritonBoundaryRange range;
		UINT units;
		bool normalized;
	};

	HRESULT AppendFindSpan (TArray<FindSourceSpan>& spans, const TritonBoundaryRange& range, UINT units, bool normalized)
	{
		HRESULT hr;
		sysint last = spans.Length() - 1;
		if(last >= 0 && spans[last].range.last == range.first)
		{
			spans[last].range.last = range.last;
			spans[last].units += units;
			spans[last].normalized |= normalized;
			hr = S_OK;
		}
		else
		{
			FindSourceSpan span = {range, units, normalized};
			CheckIf(spans.Length() >= c_findPatchLimit, HRESULT_FROM_WIN32(ERROR_BUFFER_OVERFLOW));
			Check(spans.Append(span));
		}

	Cleanup:
		return hr;
	}

	HRESULT CollectFindSpans (const CTritonTextContent& content, UINT first, UINT last, bool left, TArray<FindSourceSpan>& spans)
	{
		HRESULT hr = S_OK;
		if(first == last)
		{
			TritonBoundary at = content.BoundaryAtText(first, left);
			sysint count = 0;
			const TritonSpaceSource* sources = left && first && L' ' == content.GetText()[first - 1] ?
				content.CollapsedSpaceAt(first - 1, count) : NULL;
			if(count)
			{
				TritonBoundaryRange source;
				CheckIf(!content.SpaceSourceRange(sources[count - 1], source), E_ABORT);
				at = source.last;
			}
			TritonBoundaryRange range = {at, at};
			Check(AppendFindSpan(spans, range, 0, false));
		}
		for(UINT i = first; i < last; i++)
		{
			sysint count = 0;
			const TritonSpaceSource* sources = L' ' == content.GetText()[i] ? content.CollapsedSpaceAt(i, count) : NULL;
			if(count)
			{
				for(sysint j = 0; j < count; j++)
				{
					TritonBoundaryRange range;
					CheckIf(!content.SpaceSourceRange(sources[j], range), E_ABORT);
					Check(AppendFindSpan(spans, range, j ? 0 : 1, true));
				}
			}
			else
			{
				TritonBoundaryRange range = {content.BoundaryAtText(i, false), content.BoundaryAtText(i + 1, true)};
				CheckIf(range.first.node != range.last.node || range.first.offset + 1 != range.last.offset, E_ABORT);
				Check(AppendFindSpan(spans, range, 1, false));
			}
		}

	Cleanup:
		return hr;
	}

	HRESULT PlanMatch (const CTritonTextContent& content, UINT start, UINT length, PCWSTR replacement,
		UINT replacementLength, CFindPatchBatch& batch)
	{
		HRESULT hr;
		CTritonGraphemeMap edges;
		TArray<TritonTextChange> changes;
		TArray<FindSourceSpan> spans;
		Check(PlanTritonTextChanges(content.GetText() + start, length, replacement, replacementLength, edges, changes));
		for(sysint i = 0; i < changes.Length(); i++)
		{
			const TritonTextChange& change = changes[i];
			spans.Clear();
			Check(CollectFindSpans(content, start + change.first, start + change.last, change.first != 0, spans));
			// A collapsed space counts once for distributing replacement text across styles.
			// Extra authored units may require deletion in nodes with no projected characters.
			sysint last = spans.Length() - 1;
			while(last > 0 && !spans[last].units)
			{
				last--;
			}
			UINT written = 0;
			UINT read = start + change.first;
			for(sysint j = 0; j < spans.Length(); j++)
			{
				const FindSourceSpan& span = spans[j];
				const TritonBoundaryNode* node = content.Boundaries().Resolve(span.range.first.node);
				CheckIf(!node || !node->text, E_ABORT);
				UINT offset = change.replacement + written;
				UINT count = j > last ? 0 : change.length - written;
				if(j < last && count > span.units)
				{
					count = edges.Snap(offset + span.units, false) - offset;
				}
				TritonTextPatch patch = {span.range, content.GetText() + read, replacement + offset, count};
				CheckIf(batch.patches.Length() >= c_findPatchLimit, HRESULT_FROM_WIN32(ERROR_BUFFER_OVERFLOW));
				Check(batch.Append(patch, *node, span.normalized));
				read += span.units;
				written += count;
			}
		}

	Cleanup:
		return hr;
	}
}

class CTritonFindSession : public CBaseUnknown
{
	TStackRef<CTritonDocument> m_document;
	CTritonControl* m_root;
	HWND m_dialog;
	TStackRef<IHTMLTxtRange> m_scope;
	TStackRef<IHTMLTxtRange> m_editOrigin;
	TritonBoundaryRange m_match;
	ULONG m_matchRevision;
	bool m_replace;
	bool m_hasMatch;
	bool m_accelerator;

	VOID Status (PCWSTR message)
	{
		if(m_dialog)
		{
			SetDlgItemTextW(m_dialog, IDC_TRITON_FIND_STATUS, message);
			NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, GetDlgItem(m_dialog, IDC_TRITON_FIND_STATUS), OBJID_CLIENT, CHILDID_SELF);
		}
	}

	HRESULT Bounds (bool edit, TritonBoundaryRange& scope)
	{
		HRESULT hr = S_OK;
		const CTritonTextContent& content = *m_document->GetTextContent();
		const CTritonBoundaryIndex& index = content.Boundaries();
		CTritonSelection* selection = m_document->GetSelection();
		if(!m_document->ModalSelectionBounds(scope))
		{
			scope.first = content.ElementBoundary(content.GetBodyIndex(), ELEM_ADJ_AfterBegin);
			scope.last = content.ElementBoundary(content.GetBodyIndex(), ELEM_ADJ_BeforeEnd);
		}
		bool scoped = m_document->m_findScope != NULL;
		TritonBoundaryRange chosen;
		if(scoped)
		{
			Check(selection->AccessBoundaries(m_document->m_findScope, chosen.first, chosen.last, false));
			CheckIf(!index.IsValid(chosen.first) || !index.IsValid(chosen.last), E_ABORT);
		}
		if(edit)
		{
			TritonBoundary origin = selection->FocusBoundary();
			TritonBoundary unused;
			if(m_editOrigin)
			{
				Check(selection->AccessBoundaries(m_editOrigin, origin, unused, false));
			}
			Check(m_document->CheckDomEdit());
			CheckIf(!m_document->EditingRoot(origin), OLECMDERR_E_DISABLED);
			m_document->GetEditingRootBounds(origin, scope);
		}
		if(scoped)
		{
			if(index.Compare(chosen.first, scope.first) > 0)
			{
				scope.first = chosen.first;
			}
			if(index.Compare(chosen.last, scope.last) < 0)
			{
				scope.last = chosen.last;
			}
		}
		CheckIfIgnore(index.Compare(scope.first, scope.last) >= 0, S_FALSE);

	Cleanup:
		return hr;
	}

	bool Candidate (const TritonBoundaryRange& scope, UINT& first, UINT& last, bool backward, bool edit,
		UINT& match, TritonBoundaryRange& range)
	{
		const CTritonTextContent& content = *m_document->GetTextContent();
		const CTritonBoundaryIndex& index = content.Boundaries();
		UINT length = m_document->m_findQuery.Length();
		DWORD flags = m_document->m_findOptions | (backward ? FINDTEXT_BACKWARDS : 0);
		while(first < last && FindTritonLiteral(content, m_document->m_findQuery, length, first, last, flags, match))
		{
			if(FindAuthoredText(content, match, length, range) && index.Compare(range.first, scope.first) >= 0 &&
				index.Compare(range.last, scope.last) <= 0 && (!edit || S_OK == m_document->CheckEditRange(range)))
			{
				return true;
			}
			if(backward)
			{
				last = content.MoveTextOffset(match + length, false);
			}
			else
			{
				first = content.MoveTextOffset(match, true);
			}
		}
		return false;
	}

	HRESULT Search (bool backward, bool edit, const TritonBoundary* continuation = NULL)
	{
		HRESULT hr;
		TritonBoundaryRange scope;
		TritonBoundaryRange found;
		CheckIfIgnore(!m_document->m_findQuery.Length(), S_FALSE);
		hr = Bounds(edit, scope);
		Check(hr);
		if(S_OK == hr)
		{
			const CTritonTextContent& content = *m_document->GetTextContent();
			TritonBoundaryRange selected;
			CTritonSelection* selection = m_document->GetSelection();
			selection->OrderedBoundaries(selected.first, selected.last);
			UINT first = content.TextAtBoundary(scope.first);
			UINT last = content.TextAtBoundary(scope.last);
			TritonBoundary start = continuation ? *continuation : (backward ? selected.first : selected.last);
			UINT at = min(last, max(first, content.TextAtBoundary(start)));
			UINT low = backward ? first : at;
			UINT high = backward ? at : last;
			UINT match = 0;
			bool wrapped = !Candidate(scope, low, high, backward, edit, match, found);
			if(wrapped)
			{
				UINT overlap = m_document->m_findQuery.Length() - 1;
				low = backward ? at - min(at - first, overlap) : first;
				high = backward ? last : at + min(last - at, overlap);
			}
			if(!wrapped || Candidate(scope, low, high, backward, edit, match, found))
			{
				m_hasMatch = true;
				m_match = found;
				m_matchRevision = m_document->Revision();
				selection->RestoreBoundaries(found.first, found.last, true);
				Status(wrapped ? (backward ? L"Continued from the end." : L"Continued from the beginning.") : L"Match found.");
				m_document->ScrollToRange(match, false, false, &found.first);
				m_document->NotifySelectionChanged();
				hr = S_OK;
				goto Cleanup;
			}
		}
		m_hasMatch = false;
		Status(L"No matches.");
		hr = S_FALSE;

	Cleanup:
		return hr;
	}

	HRESULT Rewrite (bool all)
	{
		HRESULT hr;
		TritonBoundaryRange scope;
		TStackRef<IHTMLTxtRange> resume;
		CFindPatchBatch batch;
		CheckIfIgnore(!m_replace || !m_document->m_findQuery.Length(), S_FALSE);
		hr = Bounds(true, scope);
		Check(hr);
		CheckIfIgnore(S_FALSE == hr, S_FALSE);
		const CTritonTextContent& content = *m_document->GetTextContent();
		CTritonSelection& selection = *m_document->GetSelection();
		UINT first = content.TextAtBoundary(scope.first);
		UINT last = content.TextAtBoundary(scope.last);
		UINT length = m_document->m_findQuery.Length();
		UINT match;
		UINT count = 0;
		ULONG revision = m_document->Revision();
		PCWSTR replacement = m_document->m_findReplacement ? static_cast<BSTR>(m_document->m_findReplacement) : L"";
		if(!all)
		{
			TritonBoundaryRange selected;
			selection.OrderedBoundaries(selected.first, selected.last);
			if(!m_hasMatch || m_matchRevision != revision || !(selected.first == m_match.first) || !(selected.last == m_match.last))
			{
				hr = Search(false, true);
				goto Cleanup;
			}
			first = content.TextAtBoundary(m_match.first);
			last = content.TextAtBoundary(m_match.last);
		}
		while(first < last)
		{
			TritonBoundaryRange range;
			if(!Candidate(scope, first, last, false, true, match, range))
			{
				break;
			}
			UINT limit = match + length;
			sysint previous = batch.patches.Length();
			Check(PlanMatch(content, match, length, replacement, m_document->m_findReplacement.Length(), batch));
			if(previous != batch.patches.Length())
			{
				CheckIf(++count > c_replaceAllLimit,
					HRESULT_FROM_WIN32(ERROR_BUFFER_OVERFLOW));
			}
			first = limit;
			if(!all)
			{
				Check(selection.CreateTextRange(limit, limit, &resume));
				Check(selection.AccessBoundaries(resume, range.last, range.last, true));
				break;
			}
		}
		CheckIf(m_document->Revision() != revision, E_ABORT);
		if(count)
		{
			m_document->EndTypingSequence();
			Check(m_document->ApplyTextPatches(batch.patches));
		}
		m_hasMatch = false;
		if(resume && m_dialog)
		{
			TritonBoundary edge, unused;
			Check(selection.AccessBoundaries(resume, unused, edge, false));
			Check(Search(false, true, &edge));
		}
		if(m_dialog && (all || count))
		{
			WCHAR message[80];
			Check(Formatting::TPrintF(message, ARRAYSIZE(message), NULL, count == 1 ? L"%u replacement." : L"%u replacements.", count));
			Status(message);
		}
		hr = S_OK;

	Cleanup:
		return hr;
	}

	VOID UpdateActions ()
	{
		bool query = m_document->m_findQuery.Length() != 0;
		EnableWindow(GetDlgItem(m_dialog, IDC_TRITON_FIND_NEXT), query);
		EnableWindow(GetDlgItem(m_dialog, IDC_TRITON_FIND_PREVIOUS), query);
		EnableWindow(GetDlgItem(m_dialog, IDC_TRITON_FIND_REPLACE), query && m_replace);
		EnableWindow(GetDlgItem(m_dialog, IDC_TRITON_FIND_REPLACE_ALL), query && m_replace);
	}

	VOID SetMode (bool replace)
	{
		m_replace = replace && m_document->IsDesignMode();
		CheckRadioButton(m_dialog, IDC_TRITON_FIND_MODE, IDC_TRITON_REPLACE_MODE,
			m_replace ? IDC_TRITON_REPLACE_MODE : IDC_TRITON_FIND_MODE);
		const INT controls[] = {IDC_TRITON_FIND_REPLACEMENT_LABEL, IDC_TRITON_FIND_REPLACEMENT,
			IDC_TRITON_FIND_REPLACE, IDC_TRITON_FIND_REPLACE_ALL};
		for(UINT i = 0; i < ARRAYSIZE(controls); i++)
		{
			ShowWindow(GetDlgItem(m_dialog, controls[i]), m_replace ? SW_SHOW : SW_HIDE);
		}
		UpdateActions();
	}

	VOID ReadInput (UINT command)
	{
		if(IDC_TRITON_FIND_TEXT == command || IDC_TRITON_FIND_REPLACEMENT == command)
		{
			WCHAR value[c_findLimit + 1];
			UINT length = GetDlgItemTextW(m_dialog, command, value, ARRAYSIZE(value));
			CStackBSTR& destination = IDC_TRITON_FIND_TEXT == command ? m_document->m_findQuery : m_document->m_findReplacement;
			destination.Attach(SysAllocStringLen(value, length));
		}
		m_document->m_findOptions = (IsDlgButtonChecked(m_dialog, IDC_TRITON_FIND_CASE) ? FINDTEXT_MATCHCASE : 0) |
			(IsDlgButtonChecked(m_dialog, IDC_TRITON_FIND_WORD) ? FINDTEXT_WHOLEWORD : 0);
		if(IDC_TRITON_FIND_SELECTION == command)
		{
			if(IsDlgButtonChecked(m_dialog, IDC_TRITON_FIND_SELECTION))
			{
				m_document->m_findScope.Set(m_scope);
			}
			else
			{
				m_document->m_findScope.Release();
			}
		}
		if(IDC_TRITON_FIND_REPLACEMENT != command)
		{
			m_hasMatch = false;
		}
		Status(L"");
		UpdateActions();
	}

	VOID Close ()
	{
		HWND editor = m_document->m_pControl ? m_document->m_pControl->PresentationWindow() : NULL;
		DestroyWindow(m_dialog);
		if(IsWindow(editor) && IsWindowEnabled(editor) && GetAncestor(editor, GA_ROOT) == GetForegroundWindow())
		{
			SetFocus(editor);
		}
	}

	static LRESULT CALLBACK InputProc (HWND window, UINT msg, WPARAM key, LPARAM detail, UINT_PTR, DWORD_PTR context)
	{
		CTritonFindSession* session = reinterpret_cast<CTritonFindSession*>(context);
		TStackRef<CTritonFindSession> self(session);
		HWND dialog = session->m_dialog;
		if(WM_KEYDOWN == msg)
		{
			bool backward = GetKeyState(VK_SHIFT) < 0;
			if(VK_TAB == key)
			{
				SetFocus(GetNextDlgTabItem(dialog, window, backward));
				return 0;
			}
			if(VK_ESCAPE == key)
			{
				session->Close();
				return 0;
			}
			if(VK_F3 == key || (VK_RETURN == key && (GetDlgCtrlID(window) == IDC_TRITON_FIND_TEXT ||
				GetDlgCtrlID(window) == IDC_TRITON_FIND_REPLACEMENT)))
			{
				SendMessageW(dialog, WM_COMMAND, backward ? IDC_TRITON_FIND_PREVIOUS : IDC_TRITON_FIND_NEXT, 0);
				return 0;
			}
			if(('F' == key || 'H' == key) && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0)
			{
				session->Activate('H' == key);
				return 0;
			}
			if(VK_RETURN == key && !(SendMessageW(window, WM_GETDLGCODE, 0, 0) & DLGC_WANTALLKEYS))
			{
				SendMessageW(window, BM_CLICK, 0, 0);
				return 0;
			}
		}
		if(WM_SYSCHAR == msg && !session->m_accelerator)
		{
			MSG message = {window, msg, key, detail, static_cast<DWORD>(GetMessageTime()), {0, 0}};
			session->m_accelerator = true;
			bool handled = 0 != IsDialogMessageW(dialog, &message);
			session->m_accelerator = false;
			if(handled)
			{
				return 0;
			}
		}
		if(WM_CHAR == msg && (VK_TAB == key || VK_ESCAPE == key || VK_RETURN == key || 6 == key || (8 == key && GetKeyState(VK_CONTROL) < 0)))
		{
			return 0;
		}
		return DefSubclassProc(window, msg, key, detail);
	}

	static INT_PTR CALLBACK DialogProc (HWND window, UINT msg, WPARAM wp, LPARAM lp)
	{
		CTritonFindSession* session = reinterpret_cast<CTritonFindSession*>(GetWindowLongPtrW(window, DWLP_USER));
		if(WM_INITDIALOG == msg)
		{
			session = reinterpret_cast<CTritonFindSession*>(lp);
			session->AddRef();
			session->m_dialog = window;
			session->m_document->m_findDialog = window;
			session->m_root->m_findWindow = window;
			SetWindowLongPtrW(window, DWLP_USER, reinterpret_cast<LONG_PTR>(session));
			for(HWND child = GetWindow(window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
			{
				SetWindowSubclass(child, InputProc, 0, reinterpret_cast<DWORD_PTR>(session));
			}
			SendDlgItemMessageW(window, IDC_TRITON_FIND_TEXT, EM_LIMITTEXT, c_findLimit, 0);
			SendDlgItemMessageW(window, IDC_TRITON_FIND_REPLACEMENT, EM_LIMITTEXT, c_findLimit, 0);
			DWORD options = session->m_document->m_findOptions;
			CheckDlgButton(window, IDC_TRITON_FIND_CASE, options & FINDTEXT_MATCHCASE ? BST_CHECKED : BST_UNCHECKED);
			CheckDlgButton(window, IDC_TRITON_FIND_WORD, options & FINDTEXT_WHOLEWORD ? BST_CHECKED : BST_UNCHECKED);
			if(session->m_document->m_findQuery)
			{
				SetDlgItemTextW(window, IDC_TRITON_FIND_TEXT, session->m_document->m_findQuery);
			}
			if(session->m_document->m_findReplacement)
			{
				SetDlgItemTextW(window, IDC_TRITON_FIND_REPLACEMENT, session->m_document->m_findReplacement);
			}
			EnableWindow(GetDlgItem(window, IDC_TRITON_REPLACE_MODE), session->m_document->IsDesignMode());
			EnableWindow(GetDlgItem(window, IDC_TRITON_FIND_SELECTION), session->m_scope != NULL);
			CheckDlgButton(window, IDC_TRITON_FIND_SELECTION, session->m_document->m_findScope ? BST_CHECKED : BST_UNCHECKED);
			session->SetMode(session->m_replace);
			return TRUE;
		}
		if(!session)
		{
			return FALSE;
		}
		TStackRef<CTritonFindSession> self(session);
		switch(msg)
		{
		case WM_COMMAND:
		{
			UINT command = LOWORD(wp);
			HRESULT hr = S_OK;
			switch(command)
			{
			case IDCANCEL:
				session->Close();
				break;
			case IDC_TRITON_FIND_MODE:
			case IDC_TRITON_REPLACE_MODE:
				session->SetMode(IDC_TRITON_REPLACE_MODE == command);
				break;
			case IDC_TRITON_FIND_TEXT:
			case IDC_TRITON_FIND_REPLACEMENT:
				if(EN_CHANGE == HIWORD(wp))
				{
					session->ReadInput(command);
				}
				break;
			case IDC_TRITON_FIND_CASE:
			case IDC_TRITON_FIND_WORD:
			case IDC_TRITON_FIND_SELECTION:
				session->ReadInput(command);
				break;
			case IDC_TRITON_FIND_NEXT:
			case IDC_TRITON_FIND_PREVIOUS:
				hr = session->Repeat(IDC_TRITON_FIND_PREVIOUS == command);
				break;
			case IDC_TRITON_FIND_REPLACE:
			case IDC_TRITON_FIND_REPLACE_ALL:
				if(IsTritonSpellingReplacement(session->m_document->m_findReplacement, session->m_document->m_findReplacement.Length()))
				{
					hr = session->Rewrite(IDC_TRITON_FIND_REPLACE_ALL == command);
				}
				break;
			default:
				return FALSE;
			}
			if(FAILED(hr))
			{
				session->Status(HRESULT_FROM_WIN32(ERROR_BUFFER_OVERFLOW) == hr ? L"Too many replacements. Narrow the search and try again." :
					L"The operation could not be completed in the current scope.");
			}
			return TRUE;
		}
		case WM_CLOSE:
			session->Close();
			return TRUE;
		case WM_NCDESTROY:
			session->m_root->m_findWindow = NULL;
			session->m_document->m_findDialog = NULL;
			session->m_dialog = NULL;
			SetWindowLongPtrW(window, DWLP_USER, 0);
			session->Release();
			break;
		}
		return FALSE;
	}

public:
	explicit CTritonFindSession (CTritonDocument& document) :
		m_document(&document), m_root(document.m_pControl->FrameRoot()), m_dialog(NULL),
		m_match(), m_matchRevision(0), m_replace(false), m_hasMatch(false), m_accelerator(false)
	{
		DLLAddRef();
	}

	~CTritonFindSession ()
	{
		DLLRelease();
	}

	virtual HRESULT VirtualQueryInterface (REFIID, PVOID* result)
	{
		*result = NULL;
		return E_NOINTERFACE;
	}

	static CTritonFindSession* FromWindow (HWND dialog)
	{
		return reinterpret_cast<CTritonFindSession*>(GetWindowLongPtrW(dialog, DWLP_USER));
	}

	VOID Activate (bool replace)
	{
		SetMode(replace);
		ShowWindow(m_dialog, SW_SHOW);
		SetActiveWindow(m_dialog);
		SetFocus(GetDlgItem(m_dialog, IDC_TRITON_FIND_TEXT));
		SendDlgItemMessageW(m_dialog, IDC_TRITON_FIND_TEXT, EM_SETSEL, 0, -1);
	}

	HRESULT Open (bool replace)
	{
		HRESULT hr = S_OK;
		CTritonSelection& selection = *m_document->GetSelection();
		if(m_document->IsDesignMode())
		{
			TritonBoundary origin = selection.FocusBoundary();
			Check(selection.CreateTextRange(selection.Focus(), selection.Focus(), &m_editOrigin));
			Check(selection.AccessBoundaries(m_editOrigin, origin, origin, true));
		}
		UINT first = min(selection.Anchor(), selection.Focus());
		UINT last = max(selection.Anchor(), selection.Focus());
		if(m_document->m_findScope)
		{
			m_scope.Set(m_document->m_findScope);
		}
		else if(selection.HasRange() && !selection.HasControls() && last > first)
		{
			TritonBoundaryRange scope;
			CStackBSTR seed;
			selection.OrderedBoundaries(scope.first, scope.last);
			Check(selection.CreateTextRange(first, last, &m_scope));
			Check(selection.AccessBoundaries(m_scope, scope.first, scope.last, true));
			if(last - first <= c_findLimit && SUCCEEDED(m_scope->get_text(&seed)) &&
				seed.Length() && seed.Length() <= c_findLimit && IsTritonSpellingReplacement(seed, seed.Length()))
			{
				m_document->m_findQuery.Attach(seed.Detach());
			}
		}
		if(m_root->m_findWindow)
		{
			DestroyWindow(m_root->m_findWindow);
		}
		m_replace = replace;
		CheckIfGetLastError(!CreateDialogParamW(m_document->m_pControl->m_hInstance, MAKEINTRESOURCEW(IDD_TRITON_FIND),
			GetAncestor(m_document->m_pControl->PresentationWindow(), GA_ROOT), DialogProc, reinterpret_cast<LPARAM>(this)));
		Activate(replace);

	Cleanup:
		return hr;
	}

	HRESULT Repeat (bool backward)
	{
		if(!IsTritonSpellingReplacement(m_document->m_findQuery, m_document->m_findQuery.Length()))
		{
			Status(L"Enter a valid single-line search term.");
			return S_FALSE;
		}
		return Search(backward, false);
	}
};

DWORD CTritonDocument::FindCommandFlags (DWORD command) const
{
	bool ready = m_pControl && m_pControl->PresentationWindow() && m_srSelection && !m_fEditing &&
		m_pControl->m_eDocumentState == READYSTATE_COMPLETE && !m_fSpellReview;
	return OLECMDF_SUPPORTED | (ready && (IDM_FIND == command || m_fDesignMode) ? OLECMDF_ENABLED : 0);
}

HRESULT CTritonDocument::ExecuteFindCommand (DWORD command, DWORD options, VARIANT* input, VARIANT* output)
{
	HRESULT hr;
	TStackRef<CTritonFindSession> session;
	CheckIf(OLECMDEXECOPT_SHOWHELP == options, OLECMDERR_E_NOHELP);
	CheckIf((OLECMDEXECOPT_PROMPTUSER != options && OLECMDEXECOPT_DODEFAULT != options) || input || output, E_INVALIDARG);
	CheckIf(!(FindCommandFlags(command) & OLECMDF_ENABLED), OLECMDERR_E_DISABLED);
	if(m_findDialog)
	{
		session.Set(CTritonFindSession::FromWindow(m_findDialog));
		if(session)
		{
			session->Activate(IDM_REPLACE == command);
			hr = S_OK;
			goto Cleanup;
		}
	}
	session.Attach(__new CTritonFindSession(*this));
	CheckAlloc(session);
	hr = session->Open(IDM_REPLACE == command);

Cleanup:
	return hr;
}

HRESULT CTritonDocument::RepeatFind (bool backward)
{
	HRESULT hr;
	TStackRef<CTritonFindSession> session;
	CheckIf(!(FindCommandFlags(IDM_FIND) & OLECMDF_ENABLED), OLECMDERR_E_DISABLED);
	if(!m_findQuery.Length())
	{
		hr = ExecuteFindCommand(IDM_FIND, OLECMDEXECOPT_DODEFAULT, NULL, NULL);
		goto Cleanup;
	}
	if(m_findDialog)
	{
		session.Set(CTritonFindSession::FromWindow(m_findDialog));
	}
	if(!session)
	{
		session.Attach(__new CTritonFindSession(*this));
		CheckAlloc(session);
	}
	hr = session->Repeat(backward);

Cleanup:
	return hr;
}

VOID CTritonDocument::CloseFind (bool discard)
{
	m_findScope.Release();
	if(m_findDialog)
	{
		DestroyWindow(m_findDialog);
	}
	if(discard)
	{
		m_findQuery.Clear();
		m_findReplacement.Clear();
		m_findOptions = 0;
	}
}
