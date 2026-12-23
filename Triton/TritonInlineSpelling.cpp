#include <windows.h>
#include "Library\Core\StringCore.h"
#include "TritonControl.h"
#include "TritonInlineSpelling.h"

static const DWORD c_spellDebounce = 300;
static const DWORD c_spellWorkerTimeout = 30000;
static const DWORD c_spellMenuDelay = 350;

static const GumboInternalNode* SpellRoot (const CTritonDocument& document)
{
	const CTritonTextContent& content = *document.GetTextContent();
	const GumboInternalNode* root = document.EditingRoot(document.GetSelection()->FocusBoundary());
	if(!root)
	{
		root = document.EditingRoot(content.ElementBoundary(content.GetBodyIndex(), ELEM_ADJ_AfterBegin));
	}
	return root;
}

CTritonInlineSpelling::CTritonInlineSpelling (CTritonDocument& document, ULONG_PTR load) :
	m_document(&document), m_content(document.GetTextContent()), m_revision(document.Revision()), m_load(load),
	m_formField(document.SpellableFormField()), m_formRevision(m_formField < 0 ? 0 : m_content->Forms()->Control(m_formField).textRevision),
	m_root(document.IsDesignMode() ? SpellRoot(document) : NULL), m_mapping(NULL), m_suggestionMark(-1), m_suggestionResult(S_FALSE),
	m_started(GetTickCount()), m_scanComplete(!m_root && m_formField < 0), m_menuPending(false), m_menuStarted(0), m_menuPosition(0),
	m_menuFocus(NULL), m_menuFieldFirst(0), m_menuFieldLast(0)
{
	if(m_root)
	{
		const CTritonBoundaryIndex& index = m_content->Boundaries();
		sysint root = index.Find(m_root);
		m_scope.first = index.Adjacent(root, ELEM_ADJ_AfterBegin);
		m_scope.last = index.Adjacent(root, ELEM_ADJ_BeforeEnd);
	}
}

CTritonInlineSpelling::~CTritonInlineSpelling ()
{
	Cancel();
	SafeDelete(m_mapping);
}

HRESULT CTritonInlineSpelling::VirtualQueryInterface (REFIID, PVOID* result)
{
	*result = NULL;
	return E_NOINTERFACE;
}

VOID CTritonInlineSpelling::Cancel ()
{
	if(m_scan && !m_scanComplete)
	{
		m_scan->Cancel();
	}
	if(m_suggest && E_PENDING == m_suggestionResult)
	{
		m_suggest->Cancel();
	}
	if(m_addition)
	{
		m_document->CancelSpellingAddition(m_addition);
	}
	m_menuPending = false;
}

bool CTritonInlineSpelling::IsCurrent (const CTritonDocument& document, ULONG_PTR load) const
{
	if(m_document != &document || load != m_load || document.GetTextContent() != m_content ||
		document.Revision() != m_revision || (m_scan && !m_scan->DictionariesCurrent()))
	{
		return false;
	}
	if(m_formField >= 0)
	{
		return document.SpellableFormField() == m_formField && m_content->Forms()->Control(m_formField).textRevision == m_formRevision;
	}
	return document.IsDesignMode() && SpellRoot(document) == m_root;
}

bool CTritonInlineSpelling::NeedsTimer () const
{
	return !m_scanComplete || E_PENDING == m_suggestionResult || m_menuPending || m_addition;
}

HRESULT CTritonInlineSpelling::StartScan ()
{
	HRESULT hr;
	const TritonSpellDictionaries* dictionaries;
	INT fallback;
	Check(GetTritonSpellDictionaries(&dictionaries, &fallback));
	m_scan.Attach(__new CTritonSpellWork);
	CheckAlloc(m_scan);
	if(m_formField >= 0)
	{
		PCSTR language;
		CheckIfIgnore(m_document->SpellableFormField(&language) != m_formField, S_FALSE);
		WCHAR tag[LOCALE_NAME_MAX_LENGTH] = {};
		CheckIfIgnore(*language && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, language, -1, tag, ARRAYSIZE(tag)), S_FALSE);
		const INT dictionary = SelectTritonSpellDictionary(*dictionaries, fallback, tag);
		CheckIfIgnore(dictionary < 0, S_FALSE);
		BSTR value = m_content->Forms()->Control(m_formField).value;
		CStackBSTR copy(value, SysStringLen(value));
		CheckAlloc(copy);
		TritonSpellInput run = {copy, dictionary, 0, copy.Length()};
		Check(m_scan->runs.Append(run));
		copy.Detach();
	}
	else
	{
		Check(m_document->CheckDomEdit());
		m_mapping = __new CTritonSpellText(*m_document, *dictionaries, fallback, -1, m_root, m_scope);
		CheckAlloc(m_mapping);
		Check(m_mapping->Capture(*m_scan));
	}
	CheckIfIgnore(!m_scan->runs.Length(), S_FALSE);
	hr = m_scan->Start();

Cleanup:
	if(S_OK != hr)
	{
		m_scan.Release();
		SafeDelete(m_mapping);
	}
	return hr;
}

HRESULT CTritonInlineSpelling::CollectMarks ()
{
	HRESULT hr = S_OK;
	sysint origin = 0;
	UINT previous = 0;
	CTritonGraphemeMap graphemes;
	const UINT length = m_formField >= 0 ? m_scan->runs[0].last : m_content->GetTextLength();
	if(m_formField >= 0)
	{
		Check(graphemes.Build(m_scan->runs[0].text, length));
	}
	for(sysint i = 0; i < m_scan->findings.Length(); i++)
	{
		const TritonSpellFinding& finding = m_scan->findings[i];
		const TritonSpellIssue& issue = finding.issue;
		TritonTextPaintRange range = {issue.start, issue.start + issue.length};
		if(m_formField < 0)
		{
			TritonBoundary first = m_mapping->At(finding.run, issue.start, false);
			TritonBoundary last = m_mapping->At(finding.run, issue.start + issue.length, true);
			range.first = m_content->ProjectOrderedTextBoundary(first, origin);
			range.last = m_content->ProjectOrderedTextBoundary(last, origin);
		}
		if(range.first < range.last && range.last <= length && range.first >= previous &&
			(m_formField < 0 || (range.first == graphemes.Snap(range.first, false) && range.last == graphemes.Snap(range.last, true))))
		{
			Check(m_findings.Append(i));
			Check(m_ranges.Append(range));
			previous = range.last;
		}
	}

Cleanup:
	if(FAILED(hr))
	{
		m_findings.Clear();
		m_ranges.Clear();
	}
	return hr;
}

VOID CTritonInlineSpelling::Poll (bool& repaint)
{
	DWORD elapsed = GetTickCount() - m_started;
	if(!m_scanComplete && elapsed >= c_spellDebounce)
	{
		if(elapsed >= c_spellWorkerTimeout)
		{
			if(m_scan)
			{
				m_scan->Cancel();
				m_scan.Release();
			}
			SafeDelete(m_mapping);
			m_scanComplete = true;
		}
		else if(m_scan)
		{
			HRESULT hr = m_scan->Poll();
			if(E_PENDING != hr)
			{
				m_scanComplete = true;
				repaint = SUCCEEDED(hr) && SUCCEEDED(CollectMarks()) && m_ranges.Length();
				if(!repaint)
				{
					m_scan.Release();
					SafeDelete(m_mapping);
				}
			}
		}
		else
		{
			HRESULT hr = StartScan();
			m_scanComplete = S_OK != hr && E_PENDING != hr && HRESULT_FROM_WIN32(ERROR_BUSY) != hr;
		}
	}
	if(E_PENDING == m_suggestionResult)
	{
		m_suggestionResult = m_suggest->Poll();
		if(E_PENDING == m_suggestionResult && GetTickCount() - m_menuStarted >= c_spellWorkerTimeout)
		{
			m_suggest->Cancel();
			m_suggest.Release();
			m_suggestionResult = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
		}
	}
}

VOID CTritonInlineSpelling::SetGeometry (TritonSelectionGeometry& geometry) const
{
	if(m_ranges.Length())
	{
		if(m_formField >= 0)
		{
			geometry.formSpelling = &m_ranges;
		}
		else
		{
			geometry.spelling = &m_ranges;
		}
	}
}

sysint CTritonInlineSpelling::FindMark (UINT offset, bool trailing) const
{
	sysint first = 0;
	sysint end = m_ranges.Length();
	while(first < end)
	{
		sysint middle = first + (end - first) / 2;
		if(m_ranges[middle].last < offset || (m_ranges[middle].last == offset && !trailing))
		{
			first = middle + 1;
		}
		else
		{
			end = middle;
		}
	}
	if(first < m_ranges.Length() && (m_ranges[first].first < offset || (!trailing && m_ranges[first].first == offset)))
	{
		return first;
	}
	return -1;
}

HRESULT CTritonInlineSpelling::StartSuggestions (sysint mark)
{
	HRESULT hr;
	const TritonSpellFinding& finding = m_scan->findings[m_findings[mark]];
	const TritonSpellInput& input = m_scan->runs[finding.run];
	if(m_suggest && E_PENDING == m_suggestionResult)
	{
		m_suggest->Cancel();
	}
	m_suggest.Attach(__new CTritonSpellWork);
	m_suggestionMark = mark;
	m_menuStarted = GetTickCount();
	CheckAlloc(m_suggest);
	m_suggest->dictionary = input.dictionary;
	CopyMemory(m_suggest->word, input.text + finding.issue.start, finding.issue.length * sizeof(WCHAR));
	m_suggest->word[finding.issue.length] = 0;
	Check(m_suggest->Start());
	m_suggestionResult = E_PENDING;

Cleanup:
	if(FAILED(hr))
	{
		m_suggest.Release();
		m_suggestionResult = hr;
	}
	return hr;
}

VOID CTritonInlineSpelling::CancelMenu ()
{
	m_menuPending = false;
}

bool CTritonInlineSpelling::PrepareMenu (sysint mark, LPARAM position, bool resumed)
{
	if(mark >= 0 && !resumed)
	{
		if(mark != m_suggestionMark)
		{
			StartSuggestions(mark);
		}
		if(E_PENDING == m_suggestionResult && GetTickCount() - m_menuStarted < c_spellMenuDelay)
		{
			const CTritonSelection& selection = *m_document->GetSelection();
			m_menuPosition = position;
			m_menuFocus = GetFocus();
			m_menuAnchor = selection.AnchorBoundary();
			m_menuCaret = selection.FocusBoundary();
			if(m_formField >= 0)
			{
				const TritonFormControl& field = m_content->Forms()->Control(m_formField);
				m_menuFieldFirst = field.selectionStart;
				m_menuFieldLast = field.selectionEnd;
			}
			m_menuPending = true;
			return false;
		}
	}
	return true;
}

bool CTritonInlineSpelling::ReadyToShowMenu (LPARAM& position)
{
	if(!m_menuPending)
	{
		return false;
	}
	const CTritonSelection& selection = *m_document->GetSelection();
	if(m_formField >= 0)
	{
		const TritonFormControl& field = m_content->Forms()->Control(m_formField);
		if(field.selectionStart != m_menuFieldFirst || field.selectionEnd != m_menuFieldLast)
		{
			m_menuPending = false;
			return false;
		}
	}
	if(GetFocus() != m_menuFocus || !(selection.AnchorBoundary() == m_menuAnchor) ||
		!(selection.FocusBoundary() == m_menuCaret))
	{
		m_menuPending = false;
		return false;
	}
	if(E_PENDING == m_suggestionResult && GetTickCount() - m_menuStarted < c_spellMenuDelay)
	{
		return false;
	}
	m_menuPending = false;
	position = m_menuPosition;
	return true;
}

static VOID AddSpellingSuggestion (const TritonSpellFinding& finding, const TritonSpellInput& input,
	PCWSTR candidate, TritonSpellSuggestions& output)
{
	UINT length = TStrLenChecked(candidate);
	if(!length || length > TritonSpellWordLimit || output.count == TritonSpellSuggestionLimit ||
		!IsTritonSpellingReplacement(candidate, length) ||
		(finding.issue.length == length && !memcmp(input.text + finding.issue.start, candidate, length * sizeof(WCHAR))))
	{
		return;
	}
	for(UINT i = 0; i < output.count; i++)
	{
		if(0 == lstrcmpW(output.words[i], candidate))
		{
			return;
		}
	}
	CopyMemory(output.words[output.count], candidate, (length + 1) * sizeof(WCHAR));
	output.count++;
}

VOID CTritonInlineSpelling::GetSuggestions (sysint mark, TritonSpellSuggestions& suggestions) const
{
	suggestions.count = 0;
	if(mark >= 0)
	{
		const TritonSpellFinding& finding = m_scan->findings[m_findings[mark]];
		const TritonSpellInput& input = m_scan->runs[finding.run];
		if(finding.issue.hasReplacement)
		{
			AddSpellingSuggestion(finding, input, finding.issue.replacement, suggestions);
		}
		if(mark == m_suggestionMark && m_suggest && S_OK == m_suggestionResult)
		{
			for(UINT i = 0; i < m_suggest->suggestions.count; i++)
			{
				AddSpellingSuggestion(finding, input, m_suggest->suggestions.words[i], suggestions);
			}
		}
	}
}

PCWSTR CTritonInlineSpelling::AdditionDictionary (sysint mark) const
{
	if(m_formField >= 0 || m_addition || !IsCurrent(*m_document, m_load) || mark < 0 || mark >= m_findings.Length())
	{
		return NULL;
	}
	const TritonSpellFinding& finding = m_scan->findings[m_findings[mark]];
	return CTritonSpellText::CanAdd(*m_scan, finding) ? TritonSpellDictionaryTag(m_scan->runs[finding.run].dictionary) : NULL;
}

HRESULT CTritonInlineSpelling::AddWord (sysint mark)
{
	HRESULT hr;
	TStackRef<CTritonSpellWork> addition;
	CheckIf(!AdditionDictionary(mark), E_ABORT);
	addition.Attach(__new CTritonSpellWork);
	CheckAlloc(addition);
	Check(m_mapping->PrepareAddition(*m_scan, m_scan->findings[m_findings[mark]], *addition));
	Check(m_document->StartSpellingAddition(*addition));
	m_addition.Attach(addition.Detach());

Cleanup:
	return hr;
}

HRESULT CTritonInlineSpelling::PollAddition ()
{
	HRESULT hr = m_addition ? m_addition->Poll() : S_FALSE;
	if(m_addition && E_PENDING != hr)
	{
		m_document->CancelSpellingAddition(m_addition);
		m_addition.Release();
	}
	return hr;
}

HRESULT CTritonInlineSpelling::Correct (sysint mark, PCWSTR replacement)
{
	HRESULT hr;
	TArray<TritonTextPatch> patches;
	CStackBSTR value(replacement, TStrLenChecked(replacement));
	CheckIf(!IsCurrent(*m_document, m_load) || mark < 0 || mark >= m_findings.Length(), E_ABORT);
	CheckAlloc(value);
	if(m_formField >= 0)
	{
		const TritonTextPaintRange& range = m_ranges[mark];
		hr = m_document->ReplaceFormText(m_formField, range.first, range.last, value, value.Length(), TritonEventNative, L"insertReplacementText");
		goto Cleanup;
	}
	Check(m_mapping->PlanCorrections(*m_scan, m_scan->findings[m_findings[mark]], value, false, patches));
	CheckIfIgnore(!patches.Length(), S_FALSE);
	m_document->EndTypingSequence();
	hr = m_document->ApplyTextPatches(patches);

Cleanup:
	return hr;
}

VOID CTritonControl::ResetInlineSpelling ()
{
	StopDocumentTimer(TRITON_SPELL_TIMER);
	if(m_inlineSpelling)
	{
		m_inlineSpelling->Cancel();
		m_inlineSpelling.Release();
	}
}

VOID CTritonControl::UpdateInlineSpelling ()
{
	if(!PresentationWindow() || !m_srDocument || (!m_srDocument->IsDesignMode() && m_srDocument->SpellableFormField() < 0))
	{
		if(m_inlineSpelling)
		{
			ResetInlineSpelling();
		}
		return;
	}
	if(m_inlineSpelling && !m_inlineSpelling->IsCurrent(*m_srDocument, m_nDocumentLoad))
	{
		ResetInlineSpelling();
	}
	if(!m_inlineSpelling)
	{
		m_inlineSpelling.Attach(__new CTritonInlineSpelling(*m_srDocument, m_nDocumentLoad));
		if(m_inlineSpelling && m_inlineSpelling->NeedsTimer() && FAILED(StartDocumentTimer(TRITON_SPELL_TIMER, 30)))
		{
			ResetInlineSpelling();
		}
	}
}

VOID CTritonControl::PollInlineSpelling ()
{
	TStackRef<CTritonControl> self(this);
	bool repaint = false;
	LPARAM position;
	UpdateInlineSpelling();
	if(m_inlineSpelling)
	{
		m_inlineSpelling->Poll(repaint);
		HRESULT addition = m_inlineSpelling->PollAddition();
		bool show = m_inlineSpelling->ReadyToShowMenu(position);
		if(!m_inlineSpelling->NeedsTimer())
		{
			StopDocumentTimer(TRITON_SPELL_TIMER);
		}
		if(repaint)
		{
			InvalidatePresentation();
		}
		if(FAILED(addition) && E_PENDING != addition)
		{
			MessageBoxW(GetAncestor(PresentationWindow(), GA_ROOT), L"The word could not be added to the dictionary.", L"Check Spelling", MB_OK | MB_ICONWARNING);
		}
		else if(show)
		{
			ShowContextMenu(position, true);
		}
	}
}
