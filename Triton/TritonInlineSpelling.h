#pragma once

#include "TritonSpellText.h"
#include "TritonRendering.h"

class CTritonInlineSpelling : public CBaseUnknown
{
	TStackRef<CTritonDocument> m_document;
	const CTritonTextContent* m_content;
	ULONG m_revision;
	ULONG_PTR m_load;
	sysint m_formField;
	ULONG m_formRevision;
	const GumboInternalNode* m_root;
	TritonBoundaryRange m_scope;
	CTritonSpellText* m_mapping;
	TStackRef<CTritonSpellWork> m_scan;
	TArray<sysint> m_findings;
	TArray<TritonTextPaintRange> m_ranges;
	TStackRef<CTritonSpellWork> m_suggest;
	TStackRef<CTritonSpellWork> m_addition;
	sysint m_suggestionMark;
	HRESULT m_suggestionResult;
	DWORD m_started;
	bool m_scanComplete;
	bool m_menuPending;
	DWORD m_menuStarted;
	LPARAM m_menuPosition;
	HWND m_menuFocus;
	TritonBoundary m_menuAnchor;
	TritonBoundary m_menuCaret;
	DWORD m_menuFieldFirst;
	DWORD m_menuFieldLast;

	CTritonInlineSpelling& operator= (const CTritonInlineSpelling&);
	HRESULT StartScan ();
	HRESULT CollectMarks ();
	HRESULT StartSuggestions (sysint mark);

public:
	CTritonInlineSpelling (CTritonDocument& document, ULONG_PTR load);
	~CTritonInlineSpelling ();
	virtual HRESULT VirtualQueryInterface (REFIID iid, PVOID* result);
	VOID Cancel ();
	bool IsCurrent (const CTritonDocument& document, ULONG_PTR load) const;
	bool NeedsTimer () const;
	VOID Poll (bool& repaint);
	HRESULT PollAddition ();
	VOID SetGeometry (TritonSelectionGeometry& geometry) const;
	sysint FindMark (UINT offset, bool trailing) const;
	VOID CancelMenu ();
	bool ReadyToShowMenu (LPARAM& position);
	bool PrepareMenu (sysint mark, LPARAM position, bool resumed);
	VOID GetSuggestions (sysint mark, TritonSpellSuggestions& suggestions) const;
	PCWSTR AdditionDictionary (sysint mark) const;
	HRESULT AddWord (sysint mark);
	HRESULT Correct (sysint mark, PCWSTR replacement);
};
