#pragma once

#include "TritonSpellWork.h"
#include "TritonBoundaries.h"
#include "TritonGrapheme.h"
#include "Library\Core\MemoryStream.h"

class CTritonDocument;

bool IsTritonSpellingReplacement (PCWSTR text, UINT length);

class CTritonSpellText
{
	struct Slice
	{
		TritonBoundary start;
		UINT offset;
		UINT length;
	};
	struct Run
	{
		sysint slice;
		sysint count;
	};
	TArray<Slice> m_slices;
	TArray<Run> m_runs;
	TArray<Slice> m_pending;
	CMemoryStream m_text;
	UINT m_units;
	UINT m_first;
	UINT m_last;
	INT m_dictionary;
	bool m_selected;
	const GumboInternalNode* m_root;
	CTritonDocument& m_document;
	const TritonSpellDictionaries& m_dictionaries;
	INT m_fallback;
	INT m_override;
	TritonBoundaryRange m_scope;
	CTritonSpellText& operator= (const CTritonSpellText&);
	HRESULT FinishRun (CTritonSpellWork& work);
	HRESULT Visit (const GumboInternalNode* node, PCSTR lang, bool allowed, CTritonSpellWork& work);
	HRESULT AddText (const GumboInternalNode* node, PCSTR lang, CTritonSpellWork& work);
	const Slice& Locate (sysint run, UINT offset, bool left) const;
	HRESULT ValidateFinding (const CTritonSpellWork& work, const TritonSpellFinding& finding, ULONG& lastNode, CStackBSTR& decoded) const;
	HRESULT AddSplice (const CTritonSpellWork& work, sysint run, UINT offset, UINT end, PCWSTR replace, UINT length,
		const CTritonGraphemeMap& replacementEdges, UINT replacementStart, bool leftAffinity, TArray<TritonTextPatch>& patches) const;

public:
	UINT unavailableRuns;
	CTritonSpellText (CTritonDocument& document, const TritonSpellDictionaries& dictionaries, INT fallback,
		INT dictionary, const GumboInternalNode* root, const TritonBoundaryRange& scope);
	HRESULT Capture (CTritonSpellWork& work);
	TritonBoundary At (sysint run, UINT offset, bool left) const;
	static bool CanAdd (const CTritonSpellWork& work, const TritonSpellFinding& finding);
	HRESULT PrepareAddition (const CTritonSpellWork& work, const TritonSpellFinding& finding, CTritonSpellWork& addition) const;
	HRESULT PlanCorrections (const CTritonSpellWork& work, const TritonSpellFinding& finding, BSTR replacement,
		bool all, TArray<TritonTextPatch>& patches) const;
};
