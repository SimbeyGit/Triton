#include <windows.h>
#include "Library\Core\StringCore.h"
#include "Gumbo/gumbo.h"
#include "TritonDocument.h"
#include "TritonSpellText.h"

static const UINT c_maximumText = 512 * 1024;

bool IsTritonSpellingReplacement (PCWSTR text, UINT length)
{
	for(UINT i = 0; i < length; i++)
	{
		WCHAR ch = text[i];
		if(ch < 0x20 || (ch >= 0xdc00 && ch <= 0xdfff))
		{
			return false;
		}
		if(ch >= 0xd800 && ch <= 0xdbff && (++i == length || text[i] < 0xdc00 || text[i] > 0xdfff))
		{
			return false;
		}
	}
	return true;
}

static bool SpellWordCharacter (WCHAR ch)
{
	WORD alpha = 0;
	WORD marks = 0;
	GetStringTypeW(CT_CTYPE1, &ch, 1, &alpha);
	GetStringTypeW(CT_CTYPE3, &ch, 1, &marks);
	return (alpha & (C1_ALPHA | C1_DIGIT)) || (marks & (C3_NONSPACING | C3_DIACRITIC)) ||
		L'\'' == ch || 0x2019 == ch || (ch >= 0xd800 && ch <= 0xdfff);
}

static bool SpellingElement (const GumboNode* node)
{
	return GUMBO_NODE_ELEMENT == node->type || GUMBO_NODE_TEMPLATE == node->type;
}

static VOID InheritSpellingAttributes (const GumboNode* node, PCSTR& lang, bool& allowed)
{
	const GumboVector& attributes = node->v.element.attributes;
	const GumboAttribute* language = gumbo_get_attribute(&attributes, "lang");
	if(language)
	{
		lang = language->value;
	}
	const GumboAttribute* checking = gumbo_get_attribute(&attributes, "spellcheck");
	if(checking)
	{
		if(0 == lstrcmpiA(checking->value, "false"))
		{
			allowed = false;
		}
		else if(!*checking->value || 0 == lstrcmpiA(checking->value, "true"))
		{
			allowed = true;
		}
	}
}

static bool HiddenContents (const TritonStyledElement& element)
{
	return CssNone == element.style.display || 0.0f == element.style.opacity ||
		gumbo_get_attribute(&element.node->v.element.attributes, "hidden");
}

CTritonSpellText::CTritonSpellText (CTritonDocument& document, const TritonSpellDictionaries& dictionaries,
	INT fallback, INT dictionary, const GumboNode* root, const TritonBoundaryRange& scope) :
	m_units(0), m_first(0), m_last(0), m_dictionary(-1), m_selected(false), m_root(root),
	m_document(document), m_dictionaries(dictionaries), m_fallback(fallback), m_override(dictionary),
	m_scope(scope), unavailableRuns(0)
{
}

HRESULT CTritonSpellText::FinishRun (CTritonSpellWork& work)
{
	HRESULT hr = S_OK;
	CStackBSTR copy;
	UINT count = m_text.TDataRemaining<WCHAR>();
	PCWSTR text = m_text.TGetReadPtr<WCHAR>();
	TritonSpellInput input;
	Run run = {m_slices.Length(), m_pending.Length()};
	CheckIfIgnore(!m_selected, S_OK);
	// Avoid reviewing a partial word at either boundary of a text selection.
	if(m_first && m_first < count && SpellWordCharacter(text[m_first - 1]) && SpellWordCharacter(text[m_first]))
	{
		while(m_first < m_last && SpellWordCharacter(text[m_first]))
		{
			m_first++;
		}
	}
	if(m_last < count && m_last && SpellWordCharacter(text[m_last]) && SpellWordCharacter(text[m_last - 1]))
	{
		while(m_last > m_first && SpellWordCharacter(text[m_last - 1]))
		{
			m_last--;
		}
	}
	CheckIfIgnore(m_first >= m_last, S_OK);
	if(m_dictionary < 0)
	{
		unavailableRuns++;
		goto Cleanup;
	}
	CheckIf(count > c_maximumText - m_units, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	copy.Attach(SysAllocStringLen(text, count));
	CheckAlloc(copy);
	input.text = copy;
	input.dictionary = m_dictionary;
	input.first = m_first;
	input.last = m_last;
	for(sysint i = 0; i < m_pending.Length(); i++)
	{
		Check(m_slices.Append(m_pending[i]));
	}
	Check(m_runs.Append(run));
	Check(work.runs.Append(input));
	copy.Detach();
	m_units += count;

Cleanup:
	m_text.Reset();
	m_pending.Clear();
	m_selected = false;
	return hr;
}

HRESULT CTritonSpellText::AddText (const GumboNode* node, PCSTR lang, CTritonSpellWork& work)
{
	HRESULT hr = S_OK;
	const CTritonBoundaryIndex& index = m_document.GetTextContent()->Boundaries();
	sysint at = index.Find(node);
	CStackBSTR value;
	WCHAR tag[TritonSpellLanguageLength] = {0};
	ULONG written;
	Slice slice;
	TritonBoundary first = {0};
	TritonBoundary last = {0};
	CheckIfIgnore(at < 0 || !index.Entry(at).textLength, S_OK);
	const TritonBoundaryNode& entry = index.Entry(at);
	INT dictionary = m_override;
	if(dictionary < 0)
	{
		if(*lang && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, lang, -1, tag, ARRAYSIZE(tag)))
		{
			dictionary = -1;
		}
		else
		{
			dictionary = SelectTritonSpellDictionary(m_dictionaries, m_fallback, tag);
		}
	}
	if(m_dictionary != dictionary)
	{
		Check(FinishRun(work));
		m_dictionary = dictionary;
	}
	CheckIf(entry.textLength > c_maximumText - m_text.TDataRemaining<WCHAR>(), HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	Check(TritonUtf8ToBstr(node->v.text.text, TStrLenChecked(node->v.text.text), &value));
	CheckIf(value.Length() != entry.textLength, E_UNEXPECTED);
	last.node = first.node = entry.id;
	last.offset = entry.textLength;
	UINT offset = m_text.TDataRemaining<WCHAR>();
	if(index.Compare(m_scope.first, last) < 0 && index.Compare(m_scope.last, first) > 0)
	{
		if(!m_selected)
		{
			m_first = offset + (entry.id == m_scope.first.node ? m_scope.first.offset : 0);
			m_selected = true;
		}
		m_last = offset + (entry.id == m_scope.last.node ? m_scope.last.offset : entry.textLength);
	}
	slice.start = first;
	slice.offset = offset;
	slice.length = value.Length();
	Check(m_pending.Append(slice));
	Check(m_text.Write(static_cast<BSTR>(value), value.Length() * sizeof(WCHAR), &written));

Cleanup:
	return hr;
}

HRESULT CTritonSpellText::Visit (const GumboNode* node, PCSTR lang, bool allowed, CTritonSpellWork& work)
{
	HRESULT hr = S_OK;
	const CTritonTextContent& content = *m_document.GetTextContent();
	if(SpellingElement(node))
	{
		const GumboElement& dom = node->v.element;
		sysint index = content.Boundaries().Find(node);
		sysint styled = index < 0 ? -1 : content.Boundaries().Entry(index).element;
		if(styled < 0 || GUMBO_NAMESPACE_HTML != dom.tag_namespace || (node != m_root && m_document.IsEditingBoundary(node)))
		{
			hr = FinishRun(work);
			goto Cleanup;
		}
		const TritonStyledElement& element = content.GetElement(styled);
		if(HiddenContents(element) || content.IsAtomicElement(styled) || IsTritonVoidNode(node) ||
			GUMBO_TAG_IFRAME == dom.tag || element.iField >= 0 || element.iOption >= 0 || GUMBO_TAG_TEXTAREA == dom.tag)
		{
			hr = FinishRun(work);
			goto Cleanup;
		}
		InheritSpellingAttributes(node, lang, allowed);
		bool separates = CssInline != element.style.display || !allowed || element.style.fVisibilityHidden;
		if(separates)
		{
			Check(FinishRun(work));
		}
		for(UINT i = 0; i < dom.children.length; i++)
		{
			const GumboNode* child = static_cast<const GumboNode*>(dom.children.data[i]);
			if(SpellingElement(child))
			{
				Check(Visit(child, lang, allowed, work));
			}
			else if(allowed && !element.style.fVisibilityHidden &&
				(GUMBO_NODE_TEXT == child->type || GUMBO_NODE_WHITESPACE == child->type || GUMBO_NODE_CDATA == child->type))
			{
				Check(AddText(child, lang, work));
			}
		}
		if(separates)
		{
			Check(FinishRun(work));
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonSpellText::Capture (CTritonSpellWork& work)
{
	HRESULT hr;
	PCSTR language = "";
	bool allowed = true;
	const CTritonTextContent& content = *m_document.GetTextContent();
	for(const GumboNode* node = m_root->parent; node && SpellingElement(node); node = node->parent)
	{
		sysint index = content.Boundaries().Find(node);
		sysint styled = index < 0 ? -1 : content.Boundaries().Entry(index).element;
		CheckIfIgnore(styled >= 0 && HiddenContents(content.GetElement(styled)), S_OK);
	}
	// Walk from nearest to farthest for the two inherited HTML attributes.
	bool hasLanguage = false;
	bool hasPermission = false;
	for(const GumboNode* node = m_root->parent; node && SpellingElement(node); node = node->parent)
	{
		const GumboVector& attributes = node->v.element.attributes;
		const GumboAttribute* lang = gumbo_get_attribute(&attributes, "lang");
		const GumboAttribute* check = gumbo_get_attribute(&attributes, "spellcheck");
		if(!hasLanguage && lang)
		{
			language = lang->value;
			hasLanguage = true;
		}
		if(!hasPermission && check)
		{
			if(0 == lstrcmpiA(check->value, "false"))
			{
				allowed = false;
				hasPermission = true;
			}
			else if(!*check->value || 0 == lstrcmpiA(check->value, "true"))
			{
				hasPermission = true;
			}
		}
	}
	Check(Visit(m_root, language, allowed, work));
	Check(FinishRun(work));

Cleanup:
	return hr;
}

const CTritonSpellText::Slice& CTritonSpellText::Locate (sysint run, UINT offset, bool left) const
{
	const Run& range = m_runs[run];
	sysint first = range.slice;
	sysint last = first + range.count - 1;
	while(first < last)
	{
		sysint middle = first + (last - first) / 2;
		const Slice& slice = m_slices[middle];
		UINT end = slice.offset + slice.length;
		if(offset < end || (left && offset == end))
		{
			last = middle;
		}
		else
		{
			first = middle + 1;
		}
	}
	return m_slices[first];
}

TritonBoundary CTritonSpellText::At (sysint run, UINT offset, bool left) const
{
	const Slice& slice = Locate(run, offset, left);
	TritonBoundary boundary = slice.start;
	boundary.offset += offset - slice.offset;
	return boundary;
}

HRESULT CTritonSpellText::ValidateFinding (const CTritonSpellWork& work, const TritonSpellFinding& finding,
	ULONG& lastNode, CStackBSTR& decoded) const
{
	HRESULT hr;
	const CTritonBoundaryIndex& positions = m_document.GetTextContent()->Boundaries();
	const TritonSpellInput& input = work.runs[finding.run];
	UINT start = finding.issue.start;
	UINT end = start + finding.issue.length;
	TritonBoundaryRange range = {At(finding.run, start, false), At(finding.run, end, true)};
	CheckIf(!positions.IsValid(range.first) || !positions.IsValid(range.last) ||
		positions.Compare(range.first, m_scope.first) < 0 || positions.Compare(range.last, m_scope.last) > 0, E_ABORT);
	Check(m_document.CheckEditRange(range));
	for(UINT offset = start; offset < end;)
	{
		const Slice& slice = Locate(finding.run, offset, false);
		const TritonBoundaryNode* entry = positions.Resolve(slice.start.node);
		CheckIf(!entry || !entry->text || entry->textLength != slice.length, E_ABORT);
		if(lastNode != entry->id)
		{
			decoded.Clear();
			Check(TritonUtf8ToBstr(entry->dom->v.text.text, TStrLenChecked(entry->dom->v.text.text), &decoded));
			lastNode = entry->id;
		}
		UINT next = min(end, slice.offset + slice.length);
		CheckIf(decoded.Length() != slice.length || memcmp(static_cast<BSTR>(decoded) + offset - slice.offset,
			input.text + offset, (next - offset) * sizeof(WCHAR)), E_ABORT);
		offset = next;
	}

Cleanup:
	return hr;
}

bool CTritonSpellText::CanAdd (const CTritonSpellWork& work, const TritonSpellFinding& finding)
{
	const TritonSpellInput& input = work.runs[finding.run];
	UINT length = finding.issue.length;
	if(input.dictionary < 0 || !length || length > TritonSpellWordLimit)
	{
		return false;
	}
	PCWSTR word = input.text + finding.issue.start;
	WORD types[TritonSpellWordLimit];
	if(!GetStringTypeW(CT_CTYPE1, word, length, types))
	{
		return false;
	}
	bool letter = false;
	for(UINT i = 0; i < length; i++)
	{
		if(types[i] & (C1_SPACE | C1_CNTRL))
		{
			return false;
		}
		letter = letter || (types[i] & C1_ALPHA) != 0;
	}
	return letter;
}

HRESULT CTritonSpellText::PrepareAddition (const CTritonSpellWork& work, const TritonSpellFinding& finding,
	CTritonSpellWork& addition) const
{
	HRESULT hr;
	ULONG lastNode = 0;
	CStackBSTR decoded;
	CheckIf(!work.DictionariesCurrent(), E_ABORT);
	CheckIf(!CanAdd(work, finding), E_INVALIDARG);
	Check(ValidateFinding(work, finding, lastNode, decoded));
	const TritonSpellInput& input = work.runs[finding.run];
	CopyMemory(addition.word, input.text + finding.issue.start, finding.issue.length * sizeof(WCHAR));
	addition.word[finding.issue.length] = 0;
	addition.dictionary = input.dictionary;
	addition.addWord = true;

Cleanup:
	return hr;
}

HRESULT CTritonSpellText::AddSplice (const CTritonSpellWork& work, sysint run, UINT offset, UINT end, PCWSTR replace,
	UINT length, const CTritonGraphemeMap& replacementEdges, UINT replacementStart, bool leftAffinity, TArray<TritonTextPatch>& patches) const
{
	HRESULT hr = S_OK;
	UINT inserted = 0;
	CheckIfIgnore(offset == end && !length, S_OK);
	do
	{
		const Slice& slice = Locate(run, offset, offset == end && leftAffinity);
		UINT next = min(end, slice.offset + slice.length);
		UINT use = length - inserted;
		if(next < end && use > next - offset)
		{
			use = replacementEdges.Snap(replacementStart + inserted + next - offset, false) - replacementStart - inserted;
		}
		TritonTextPatch patch = { {slice.start, slice.start}, work.runs[run].text + offset, replace + inserted, use };
		patch.range.first.offset += offset - slice.offset;
		patch.range.last.offset += next - slice.offset;
		Check(patches.Append(patch));
		offset = next;
		inserted += use;
	} while(offset < end);

Cleanup:
	return hr;
}

HRESULT CTritonSpellText::PlanCorrections (const CTritonSpellWork& work, const TritonSpellFinding& finding, BSTR replacement,
	bool all, TArray<TritonTextPatch>& patches) const
{
	HRESULT hr;
	CTritonGraphemeMap afterMap;
	TArray<TritonTextChange> changes;
	CStackBSTR decoded;
	ULONG lastNode = 0;
	const TritonSpellInput& input = work.runs[finding.run];
	PCWSTR original = input.text + finding.issue.start;
	Check(PlanTritonTextChanges(original, finding.issue.length, replacement, SysStringLen(replacement), afterMap, changes));
	CheckIfIgnore(!changes.Length(), S_OK);
	for(sysint i = 0; i < (all ? work.findings.Length() : 1); i++)
	{
		const TritonSpellFinding& current = all ? work.findings[i] : finding;
		const TritonSpellInput& candidate = work.runs[current.run];
		if(candidate.dictionary == input.dictionary && current.issue.length == finding.issue.length &&
			!memcmp(original, candidate.text + current.issue.start, finding.issue.length * sizeof(WCHAR)))
		{
			Check(ValidateFinding(work, current, lastNode, decoded));
			UINT offset = current.issue.start;
			for(sysint j = 0; j < changes.Length(); j++)
			{
				const TritonTextChange& change = changes[j];
				Check(AddSplice(work, current.run, offset + change.first, offset + change.last, replacement + change.replacement,
					change.length, afterMap, change.replacement, change.first != 0, patches));
			}
		}
	}

Cleanup:
	return hr;
}
