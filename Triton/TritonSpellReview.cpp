#include <windows.h>
#include "Library\Core\StringCore.h"
#include "Library\Util\Formatting.h"
#include "TritonControl.h"
#include "TritonDocument.h"
#include "TritonEditingResources.h"
#include "TritonSpellText.h"

static const UINT_PTR c_spellTimer = 1;
static const DWORD c_spellTimeout = 30000;

static HRESULT CaptureSpellScope (const CTritonDocument& document, TritonBoundaryRange& scope, ULONG& rootId)
{
	HRESULT hr;
	const CTritonSelection& selection = *document.GetSelection();
	const CTritonTextContent& content = *document.GetTextContent();
	const CTritonBoundaryIndex& index = content.Boundaries();
	TritonBoundary caret = selection.FocusBoundary();
	const GumboInternalNode* root = document.EditingRoot(caret);
	if(!root && selection.HasRange())
	{
		caret = selection.AnchorBoundary();
		root = document.EditingRoot(caret);
	}
	CheckIf(!root || selection.HasControls(), OLECMDERR_E_DISABLED);
	rootId = index.Entry(index.Find(root)).id;
	document.GetEditingRootBounds(caret, scope);
	if(selection.HasRange())
	{
		TritonBoundaryRange chosen;
		selection.OrderedBoundaries(chosen.first, chosen.last);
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
	hr = S_OK;

Cleanup:
	return hr;
}

namespace
{
	class CSpellReview
	{
		struct SkippedWord
		{
			WCHAR word[TritonSpellWordLimit + 1];
			UINT length;
			INT dictionary;
		};
		CTritonDocument& m_document;
		HWND m_owner;
		HWND m_dialog;
		ULONG m_revision;
		ULONG m_root;
		const TritonSpellDictionaries* m_dictionaries;
		INT m_defaultDictionary;
		INT m_dictionary;
		CSpellReview& operator= (const CSpellReview&);
		TStackRef<IHTMLTxtRange> m_scope;
		TStackRef<IHTMLTxtRange> m_progress;
		TStackRef<CTritonSpellWork> m_scan;
		TStackRef<CTritonSpellWork> m_suggest;
		TStackRef<CTritonSpellWork> m_addition;
		CStackBSTR m_additionStatus;
		CTritonSpellText* m_mapping;
		TArray<SkippedWord> m_skipped;
		sysint m_index;
		HRESULT m_result;
		DWORD m_waitStart;
		bool m_changed;
		bool m_ready;

		VOID Status (PCWSTR message)
		{
			SetDlgItemTextW(m_dialog, IDC_TRITON_SPELL_STATUS, m_additionStatus ? static_cast<BSTR>(m_additionStatus) : message);
		}

		VOID Actions (bool available)
		{
			const INT controls[] = {IDC_TRITON_SPELL_REPLACEMENT, IDC_TRITON_SPELL_SUGGESTIONS,
				IDC_TRITON_SPELL_IGNORE, IDC_TRITON_SPELL_IGNORE_ALL, IDC_TRITON_SPELL_CHANGE, IDC_TRITON_SPELL_CHANGE_ALL};
			for(UINT i = 0; i < ARRAYSIZE(controls); i++)
			{
				EnableWindow(GetDlgItem(m_dialog, controls[i]), available);
			}
			EnableWindow(GetDlgItem(m_dialog, IDC_TRITON_SPELL_ADD), FALSE);
			if(!available)
			{
				SetDlgItemTextW(m_dialog, IDC_TRITON_SPELL_WORD, L"");
				SetDlgItemTextW(m_dialog, IDC_TRITON_SPELL_CONTEXT, L"");
				SetDlgItemTextW(m_dialog, IDC_TRITON_SPELL_REPLACEMENT, L"");
				SendDlgItemMessageW(m_dialog, IDC_TRITON_SPELL_SUGGESTIONS, LB_RESETCONTENT, 0, 0);
			}
		}

		VOID CancelWork ()
		{
			if(m_addition)
			{
				m_document.CancelSpellingAddition(m_addition);
				m_addition.Release();
			}
			if(m_scan)
			{
				m_scan->Cancel();
				m_scan.Release();
			}
			if(m_suggest)
			{
				m_suggest->Cancel();
				m_suggest.Release();
			}
		}

		VOID Complete (HRESULT result)
		{
			CancelWork();
			m_result = result;
			EndDialog(m_dialog, 1);
		}

		HRESULT CheckCurrent () const
		{
			HRESULT hr = S_OK;
			CheckIf(!IsWindow(m_owner) || FAILED(m_document.CheckDomEdit()) || m_revision != m_document.Revision(), E_ABORT);
			const TritonBoundaryNode* root = m_document.GetTextContent()->Boundaries().Resolve(m_root);
			CheckIf(!root || root->text, E_ABORT);
		Cleanup:
			return hr;
		}

		VOID ReportFailure (HRESULT failure)
		{
			CancelWork();
			Actions(false);
			m_ready = false;
			m_result = failure;
			Status(OLECMDERR_E_DISABLED == failure ? L"No Windows spelling dictionaries are available." :
				L"Spelling could not be checked.");
		}

		HRESULT StartScan ()
		{
			HRESULT hr;
			TritonBoundaryRange scope;
			const TritonBoundaryNode* root;
			CancelWork();
			SafeDelete(m_mapping);
			m_ready = false;
			m_result = S_FALSE;
			Actions(false);
			Status(L"Checking spelling...");
			Check(CheckCurrent());
			Check(m_document.GetSelection()->AccessBoundaries(m_scope, scope.first, scope.last, false));
			root = m_document.GetTextContent()->Boundaries().Resolve(m_root);
			m_mapping = __new CTritonSpellText(m_document, *m_dictionaries, m_defaultDictionary, m_dictionary, root->dom, scope);
			CheckAlloc(m_mapping);
			m_scan.Attach(__new CTritonSpellWork);
			CheckAlloc(m_scan);
			Check(m_mapping->Capture(*m_scan));
			m_index = 0;
			m_waitStart = GetTickCount();
			if(m_scan->runs.Length())
			{
				Check(m_scan->Start());
			}
			else
			{
				m_ready = true;
				ShowNext();
			}
		Cleanup:
			return hr;
		}

		bool IgnoreWord (const TritonSpellFinding& finding) const
		{
			const TritonSpellInput& input = m_scan->runs[finding.run];
			PCWSTR text = input.text + finding.issue.start;
			for(sysint i = 0; i < m_skipped.Length(); i++)
			{
				const SkippedWord& skip = m_skipped[i];
				if(skip.dictionary == input.dictionary && skip.length == finding.issue.length &&
					0 == memcmp(text, skip.word, skip.length * sizeof(WCHAR)))
				{
					return true;
				}
			}
			return false;
		}

		VOID ShowFinding (const TritonSpellFinding& finding)
		{
			const TritonSpellInput& input = m_scan->runs[finding.run];
			const TritonSpellIssue& issue = finding.issue;
			WCHAR word[TritonSpellWordLimit + 1];
			WCHAR label[TritonSpellWordLimit + TritonSpellLanguageLength + 4];
			CopyMemory(word, input.text + issue.start, issue.length * sizeof(WCHAR));
			word[issue.length] = 0;
			HRESULT hr = Formatting::TPrintF(label, ARRAYSIZE(label), NULL, L"%s (%s)", word, m_dictionaries->tags[input.dictionary]);
			SetDlgItemTextW(m_dialog, IDC_TRITON_SPELL_WORD, SUCCEEDED(hr) ? label : word);
			UINT end = issue.start + issue.length;
			UINT first = issue.start - min(64u, issue.start - input.first);
			UINT last = end + min(64u, input.last - end);
			if(first < issue.start && input.text[first] >= 0xdc00 && input.text[first] <= 0xdfff)
			{
				first++;
			}
			if(last > end && input.text[last - 1] >= 0xd800 && input.text[last - 1] <= 0xdbff)
			{
				last--;
			}
			CStackBSTR context(input.text + first, last - first);
			SetDlgItemTextW(m_dialog, IDC_TRITON_SPELL_CONTEXT, context ? static_cast<BSTR>(context) : word);
			SendDlgItemMessageW(m_dialog, IDC_TRITON_SPELL_CONTEXT, EM_SETSEL, issue.start - first, end - first);
			SendDlgItemMessageW(m_dialog, IDC_TRITON_SPELL_CONTEXT, EM_SCROLLCARET, 0, 0);
			SetDlgItemTextW(m_dialog, IDC_TRITON_SPELL_REPLACEMENT, issue.hasReplacement ? issue.replacement : word);
			SendDlgItemMessageW(m_dialog, IDC_TRITON_SPELL_SUGGESTIONS, LB_RESETCONTENT, 0, 0);
			Actions(true);
			EnableWindow(GetDlgItem(m_dialog, IDC_TRITON_SPELL_ADD), CTritonSpellText::CanAdd(*m_scan, finding));
			Status(L"Loading suggestions...");
			if(m_suggest)
			{
				m_suggest->Cancel();
			}
			m_suggest.Attach(__new CTritonSpellWork);
			if(m_suggest)
			{
				CopyMemory(m_suggest->word, word, (issue.length + 1) * sizeof(WCHAR));
				m_suggest->dictionary = input.dictionary;
				if(SUCCEEDED(m_suggest->Start()))
				{
					m_waitStart = GetTickCount();
					return;
				}
				m_suggest.Release();
			}
			Status(L"Suggestions are unavailable. You can enter a replacement.");
		}

		VOID ShowNext ()
		{
			const CTritonBoundaryIndex& index = m_document.GetTextContent()->Boundaries();
			TritonBoundary progress;
			TritonBoundary unused;
			if(FAILED(m_document.GetSelection()->AccessBoundaries(m_progress, progress, unused, false)))
			{
				Complete(E_ABORT);
				return;
			}
			for(; m_index < m_scan->findings.Length(); m_index++)
			{
				const TritonSpellFinding& finding = m_scan->findings[m_index];
				if(index.Compare(m_mapping->At(finding.run, finding.issue.start, false), progress) >= 0 && !IgnoreWord(finding))
				{
					ShowFinding(finding);
					return;
				}
			}
			if(m_suggest)
			{
				m_suggest->Cancel();
				m_suggest.Release();
			}
			Actions(false);
			Status(m_mapping->unavailableRuns ? L"Some text needs a dictionary. Select one to check it." : L"Spelling review complete.");
		}

		VOID Poll ()
		{
			HRESULT hr = CheckCurrent();
			if(FAILED(hr))
			{
				Complete(hr);
				return;
			}
			bool timedOut = GetTickCount() - m_waitStart >= c_spellTimeout;
			if(m_addition)
			{
				hr = m_addition->Poll();
				if(E_PENDING == hr)
				{
					return;
				}
				EnableWindow(GetDlgItem(m_dialog, IDC_TRITON_SPELL_LANGUAGE), TRUE);
				if(SUCCEEDED(hr))
				{
					WCHAR message[TritonSpellWordLimit + TritonSpellLanguageLength + 32];
					INT cchMessage;
					if(SUCCEEDED(Formatting::TPrintF(message, ARRAYSIZE(message), &cchMessage, L"Added %s (%s).",
						m_addition->word, m_dictionaries->tags[m_addition->dictionary])))
					{
						m_additionStatus.Attach(SysAllocStringLen(message, cchMessage));
					}
					hr = StartScan();
					if(FAILED(hr))
					{
						ReportFailure(hr);
					}
				}
				else
				{
					m_document.CancelSpellingAddition(m_addition);
					m_addition.Release();
					m_additionStatus.Attach(SysAllocString(L"The word could not be added to the dictionary."));
					ShowFinding(m_scan->findings[m_index]);
					Status(L"The word could not be added to the dictionary.");
				}
				return;
			}
			if(m_scan && !m_scan->DictionariesCurrent())
			{
				hr = StartScan();
				if(FAILED(hr))
				{
					ReportFailure(hr);
				}
				return;
			}
			if(!m_dictionaries && E_PENDING == m_result)
			{
				hr = GetTritonSpellDictionaries(&m_dictionaries, &m_defaultDictionary);
				if(E_PENDING == hr && !timedOut)
				{
					return;
				}
				if(FAILED(hr))
				{
					ReportFailure(E_PENDING == hr ? HRESULT_FROM_WIN32(ERROR_TIMEOUT) : OLECMDERR_E_DISABLED);
					return;
				}
				SendDlgItemMessageW(m_dialog, IDC_TRITON_SPELL_LANGUAGE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Automatic (document language)"));
				for(UINT i = 0; i < m_dictionaries->count; i++)
				{
					SendDlgItemMessageW(m_dialog, IDC_TRITON_SPELL_LANGUAGE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m_dictionaries->tags[i]));
				}
				SendDlgItemMessageW(m_dialog, IDC_TRITON_SPELL_LANGUAGE, CB_SETCURSEL, 0, 0);
				EnableWindow(GetDlgItem(m_dialog, IDC_TRITON_SPELL_LANGUAGE), TRUE);
				hr = StartScan();
				if(FAILED(hr))
				{
					ReportFailure(hr);
				}
			}
			else if(m_scan && !m_ready)
			{
				hr = m_scan->Poll();
				if(SUCCEEDED(hr))
				{
					m_ready = true;
					ShowNext();
				}
				else if(E_PENDING != hr || timedOut)
				{
					ReportFailure(E_PENDING == hr ? HRESULT_FROM_WIN32(ERROR_TIMEOUT) : hr);
				}
			}
			else if(m_suggest)
			{
				hr = m_suggest->Poll();
				if(E_PENDING == hr && !timedOut)
				{
					return;
				}
				if(SUCCEEDED(hr))
				{
					for(UINT i = 0; i < m_suggest->suggestions.count; i++)
					{
						SendDlgItemMessageW(m_dialog, IDC_TRITON_SPELL_SUGGESTIONS, LB_ADDSTRING, 0,
							reinterpret_cast<LPARAM>(m_suggest->suggestions.words[i]));
					}
					Status(m_suggest->suggestions.count ? L"" : L"No suggestions. You can enter a replacement.");
				}
				else
				{
					m_suggest->Cancel();
					Status(L"Suggestions are unavailable. You can enter a replacement.");
				}
				m_suggest.Release();
			}
		}

		HRESULT SetProgress (const TritonBoundary& at)
		{
			TritonBoundary first = at;
			TritonBoundary last = at;
			return m_document.GetSelection()->AccessBoundaries(m_progress, first, last, true);
		}

		HRESULT Change (const TritonSpellFinding& current, bool all)
		{
			HRESULT hr;
			TArray<TritonTextPatch> patches;
			WCHAR replacement[TritonSpellWordLimit + 1];
			UINT length = GetDlgItemTextW(m_dialog, IDC_TRITON_SPELL_REPLACEMENT, replacement, ARRAYSIZE(replacement));
			CStackBSTR value(replacement, length);
			CheckAlloc(value);
			if(!IsTritonSpellingReplacement(value, length))
			{
				Status(L"Enter a valid single-line replacement.");
				hr = S_FALSE;
				goto Cleanup;
			}
			Check(m_mapping->PlanCorrections(*m_scan, current, value, all, patches));
			Check(SetProgress(m_mapping->At(current.run, current.issue.start + current.issue.length, true)));
			if(!patches.Length())
			{
				m_index++;
				ShowNext();
				hr = S_OK;
				goto Cleanup;
			}
			Check(m_document.ApplyTextPatches(patches));
			m_changed = true;
			m_revision = m_document.Revision();
			Check(StartScan());
		Cleanup:
			return hr;
		}

		HRESULT HandleAction (UINT command)
		{
			HRESULT hr;
			Check(CheckCurrent());
			CheckIfIgnore(m_addition || !m_ready || !m_scan->DictionariesCurrent() || m_index >= m_scan->findings.Length(), S_FALSE);
			m_additionStatus.Clear();
			const TritonSpellFinding& finding = m_scan->findings[m_index];
			if(IDC_TRITON_SPELL_ADD == command)
			{
				TStackRef<CTritonSpellWork> addition;
				addition.Attach(__new CTritonSpellWork);
				hr = addition ? m_mapping->PrepareAddition(*m_scan, finding, *addition) : E_OUTOFMEMORY;
				if(SUCCEEDED(hr))
				{
					hr = m_document.StartSpellingAddition(*addition);
				}
				if(SUCCEEDED(hr))
				{
					m_addition.Attach(addition.Detach());
					const INT controls[] = {IDC_TRITON_SPELL_IGNORE, IDC_TRITON_SPELL_IGNORE_ALL,
						IDC_TRITON_SPELL_CHANGE, IDC_TRITON_SPELL_CHANGE_ALL, IDC_TRITON_SPELL_ADD, IDC_TRITON_SPELL_LANGUAGE};
					for(UINT i = 0; i < ARRAYSIZE(controls); i++)
					{
						EnableWindow(GetDlgItem(m_dialog, controls[i]), FALSE);
					}
					Status(L"Adding word to the dictionary...");
				}
				else
				{
					Status(L"The word could not be added to the dictionary.");
					hr = S_FALSE;
				}
				goto Cleanup;
			}
			if(IDC_TRITON_SPELL_CHANGE == command || IDC_TRITON_SPELL_CHANGE_ALL == command)
			{
				hr = Change(finding, IDC_TRITON_SPELL_CHANGE_ALL == command);
				goto Cleanup;
			}
			if(IDC_TRITON_SPELL_IGNORE_ALL == command)
			{
				SkippedWord skip = {0};
				const TritonSpellInput& input = m_scan->runs[finding.run];
				skip.dictionary = input.dictionary;
				skip.length = finding.issue.length;
				CopyMemory(skip.word, input.text + finding.issue.start, skip.length * sizeof(WCHAR));
				CheckIf(m_skipped.Length() >= TritonSpellIssueLimit, HRESULT_FROM_WIN32(ERROR_BUFFER_OVERFLOW));
				Check(m_skipped.Append(skip));
			}
			Check(SetProgress(m_mapping->At(finding.run, finding.issue.start + finding.issue.length, true)));
			m_index++;
			ShowNext();
		Cleanup:
			return hr;
		}

		HRESULT SelectDictionary ()
		{
			HRESULT hr;
			TritonBoundaryRange scope;
			LRESULT select = SendDlgItemMessageW(m_dialog, IDC_TRITON_SPELL_LANGUAGE, CB_GETCURSEL, 0, 0);
			CheckIfIgnore(CB_ERR == select, S_FALSE);
			Check(CheckCurrent());
			m_dictionary = static_cast<INT>(select) - 1;
			Check(m_document.GetSelection()->AccessBoundaries(m_scope, scope.first, scope.last, false));
			Check(SetProgress(scope.first));
			Check(StartScan());
		Cleanup:
			return hr;
		}

		VOID SelectSuggestion ()
		{
			HWND suggestions = GetDlgItem(m_dialog, IDC_TRITON_SPELL_SUGGESTIONS);
			LRESULT selected = SendMessageW(suggestions, LB_GETCURSEL, 0, 0);
			if(LB_ERR != selected)
			{
				WCHAR word[TritonSpellWordLimit + 1];
				if(LB_ERR != SendMessageW(suggestions, LB_GETTEXT, selected, reinterpret_cast<LPARAM>(word)))
				{
					SetDlgItemTextW(m_dialog, IDC_TRITON_SPELL_REPLACEMENT, word);
				}
			}
		}

		static INT_PTR CALLBACK Dialog (HWND window, UINT message, WPARAM wParam, LPARAM lParam)
		{
			CSpellReview* review = reinterpret_cast<CSpellReview*>(GetWindowLongPtrW(window, DWLP_USER));
			if(WM_INITDIALOG == message)
			{
				review = reinterpret_cast<CSpellReview*>(lParam);
				SetWindowLongPtrW(window, DWLP_USER, lParam);
				review->m_dialog = window;
				review->Actions(false);
				review->Status(L"Looking for installed dictionaries...");
				EnableWindow(GetDlgItem(window, IDC_TRITON_SPELL_LANGUAGE), FALSE);
				SendDlgItemMessageW(window, IDC_TRITON_SPELL_REPLACEMENT, EM_SETLIMITTEXT, TritonSpellWordLimit, 0);
				if(!SetTimer(window, c_spellTimer, 30, NULL))
				{
					review->Complete(HrEnsureLastError());
				}
				return TRUE;
			}
			if(!review)
			{
				return FALSE;
			}
			switch(message)
			{
			case WM_TIMER:
				if(c_spellTimer == wParam)
				{
					review->Poll();
					return TRUE;
				}
				break;
			case WM_COMMAND:
			{
				UINT command = LOWORD(wParam);
				HRESULT hr = S_OK;
				if(IDCANCEL == command)
				{
					review->Close();
					return TRUE;
				}
				if(IDC_TRITON_SPELL_LANGUAGE == command && CBN_SELCHANGE == HIWORD(wParam))
				{
					hr = review->SelectDictionary();
				}
				else if(IDC_TRITON_SPELL_SUGGESTIONS == command && LBN_SELCHANGE == HIWORD(wParam))
				{
					review->SelectSuggestion();
				}
				else if((IDC_TRITON_SPELL_ADD == command || (command >= IDC_TRITON_SPELL_IGNORE && command <= IDC_TRITON_SPELL_CHANGE_ALL)) &&
					BN_CLICKED == HIWORD(wParam))
				{
					hr = review->HandleAction(command);
				}
				if(E_ABORT == hr)
				{
					review->Complete(hr);
				}
				else if(FAILED(hr))
				{
					review->ReportFailure(hr);
				}
				return TRUE;
			}
			case WM_CLOSE:
				review->Close();
				return TRUE;
			case WM_DESTROY:
				KillTimer(window, c_spellTimer);
				SetWindowLongPtrW(window, DWLP_USER, 0);
				break;
			}
			return FALSE;
		}

		VOID Close ()
		{
			HRESULT hr = CheckCurrent();
			if(SUCCEEDED(hr))
			{
				hr = m_changed ? S_OK : (E_PENDING == m_result ? S_FALSE : m_result);
			}
			Complete(hr);
		}

	public:
		CSpellReview (CTritonDocument& document, HWND owner, ULONG root) :
			m_document(document), m_owner(owner), m_dialog(NULL), m_revision(document.Revision()), m_root(root),
			m_dictionaries(NULL), m_defaultDictionary(-1), m_dictionary(-1), m_mapping(NULL), m_index(0),
			m_result(E_PENDING), m_waitStart(GetTickCount()), m_changed(false), m_ready(false)
		{
		}

		~CSpellReview ()
		{
			CancelWork();
			SafeDelete(m_mapping);
		}

		HRESULT Run (HINSTANCE module, TritonBoundaryRange& scope)
		{
			HRESULT hr;
			CTritonSelection& selection = *m_document.GetSelection();
			Check(selection.CreateTextRange(0, 0, &m_scope));
			Check(selection.CreateTextRange(0, 0, &m_progress));
			Check(selection.AccessBoundaries(m_scope, scope.first, scope.last, true));
			Check(SetProgress(scope.first));
			INT_PTR result = DialogBoxParamW(module, MAKEINTRESOURCEW(IDD_TRITON_SPELLING), m_owner, Dialog, reinterpret_cast<LPARAM>(this));
			CheckIfGetLastError(-1 == result);
			Check(CheckCurrent());
			hr = E_PENDING == m_result ? E_ABORT : m_result;
		Cleanup:
			return hr;
		}
	};
}

DWORD CTritonDocument::SpellCommandFlags () const
{
	DWORD flags = OLECMDF_SUPPORTED;
	TritonBoundaryRange scope;
	ULONG root;
	if(!m_fSpellReview && m_srSelection && m_srTextContent->GetTextLength() && SUCCEEDED(CheckDomEdit()) &&
		S_OK == CaptureSpellScope(*this, scope, root))
	{
		const TritonSpellDictionaries* dictionaries;
		INT preferred;
		HRESULT status = GetTritonSpellDictionaries(&dictionaries, &preferred);
		if(SUCCEEDED(status) || E_PENDING == status)
		{
			flags |= OLECMDF_ENABLED;
		}
	}
	return flags;
}

HRESULT CTritonDocument::ExecuteSpellCommand (DWORD options, VARIANT* input, VARIANT* output)
{
	HRESULT hr;
	TStackRef<CTritonDocument> document(this);
	TritonBoundaryRange scope;
	ULONG root;
	HWND owner;
	DWORD process = 0;
	CheckIf(OLECMDEXECOPT_SHOWHELP == options, OLECMDERR_E_NOHELP);
	CheckIf((OLECMDEXECOPT_DODEFAULT != options && OLECMDEXECOPT_PROMPTUSER != options) || input || output, E_INVALIDARG);
	CheckIf(!(SpellCommandFlags() & OLECMDF_ENABLED), OLECMDERR_E_DISABLED);
	Check(CaptureSpellScope(*this, scope, root));
	CheckIfIgnore(S_FALSE == hr, S_FALSE);
	owner = GetAncestor(m_pControl->PresentationWindow(), GA_ROOT);
	CheckIf(!owner || GetWindowThreadProcessId(owner, &process) != GetCurrentThreadId() || process != GetCurrentProcessId() ||
		!IsWindowEnabled(owner), OLECMDERR_E_DISABLED);
	{
		CSpellReview review(*this, owner, root);
		m_fSpellReview = true;
		hr = review.Run(m_pControl->m_hInstance, scope);
		m_fSpellReview = false;
	}

Cleanup:
	return hr;
}
