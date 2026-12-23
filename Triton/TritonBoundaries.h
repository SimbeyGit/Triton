#pragma once

#include "Library\Core\Map.h"
#include <mshtml.h>

struct GumboInternalNode;

// A document-owned node plus a UTF-16 text offset or a gap in its child list.
// The neighboring identities let a gap survive changes to child ordinals.
struct TritonBoundary
{
	ULONG node;
	UINT offset;
	ULONG left;
	ULONG right;

	bool operator== (const TritonBoundary& other) const
	{
		return node == other.node && offset == other.offset && left == other.left && right == other.right;
	}
};

struct TritonBoundaryRange
{
	TritonBoundary first;
	TritonBoundary last;
};

struct TritonDomPoint
{
	const GumboInternalNode* node;
	UINT offset;
};

struct TritonTextRelocation
{
	ULONG node;
	UINT first;
	UINT last;
	TritonDomPoint left;
	TritonDomPoint right;
	TritonDomPoint preserved;
	bool inPlaceSplice;
};

struct TritonTextPatch
{
	TritonBoundaryRange range;
	PCWSTR original;
	PCWSTR replacement;
	UINT length;
};

struct TritonDomEditResult
{
	TritonDomPoint first;
	TritonDomPoint last;
	TritonBoundaryRange range;
};
struct TritonBoundaryNode
{
	const GumboInternalNode* dom;
	ULONG id;
	sysint parent;
	sysint after;
	sysint previous;
	sysint lastChild;
	sysint element;
	UINT ordinal;
	UINT children;
	ULONG start;
	ULONG innerStart;
	ULONG innerEnd;
	ULONG end;
	UINT textLength;
	bool text;
	bool raw;
};

// The first and last peers that replace a split or removed container.
struct TritonSplitContainer
{
	const GumboInternalNode* first;
	const GumboInternalNode* last;
};

struct TritonBoundaryChange
{
	ULONG first;
	ULONG last;
	ULONG end;
};

TritonBoundaryChange TritonFindBoundaryChange (const BYTE* previous, ULONG oldEnd, const BYTE* next, ULONG newEnd,
	ULONG first = ULONG_MAX, ULONG last = 0);

class CTritonBoundaryIndex
{
	TArray<TritonBoundaryNode> m_nodes;
	TMap<ULONG_PTR, sysint> m_dom;
	TMap<ULONG, sysint> m_ids;
	TArray<sysint> m_elements;

	TritonBoundary Gap (sysint parent, UINT ordinal, sysint left, sysint right) const;
	TritonBoundary AtGap (sysint parent, UINT ordinal) const;
	TritonBoundary OrderBoundary (const TritonBoundary& position) const;
	sysint TextStartingAt (ULONG start) const;

public:
	HRESULT Enter (const GumboInternalNode* node, sysint parent, sysint element, ULONG start, sysint& index);
	VOID Leave (sysint index, ULONG innerStart, ULONG innerEnd, ULONG end, const BYTE* markup, bool raw);
	HRESULT Assign (ULONG& serial, const CTritonBoundaryIndex* before, const TArray<sysint>* elements,
		const BYTE* oldMarkup, const BYTE* newMarkup, const TritonBoundaryChange* changes, sysint count, sysint moved);
	VOID Swap (CTritonBoundaryIndex& other);
	HRESULT SaveIdentities (TArray<ULONG>& identities) const;
	HRESULT LoadIdentities (const TArray<ULONG>& identities);
	bool IsValid (const TritonBoundary& boundary) const;
	bool FromDom (const TritonDomPoint& point, TritonBoundary& boundary) const;
	sysint Find (const GumboInternalNode* node) const;
	sysint Count () const
	{
		return m_nodes.Length();
	}
	const TritonBoundaryNode& Entry (sysint index) const
	{
		return m_nodes[index];
	}
	const TritonBoundaryNode* Resolve (ULONG id) const;
	TritonBoundary Adjacent (sysint index, ELEMENT_ADJACENCY side) const;
	TritonBoundary AtMarkup (const BYTE* markup, ULONG position, bool right) const;
	bool ToMarkup (const BYTE* markup, const TritonBoundary& boundary, ULONG& position) const;
	LONG Compare (const TritonBoundary& left, const TritonBoundary& right) const;
	bool RelocateGap (const CTritonBoundaryIndex& before, const TritonBoundary& boundary, bool right, ULONG moved,
		TritonBoundary& result) const;

#ifdef _DEBUG
	VOID Validate (const GumboInternalNode* document, ULONG markupLength, const TritonBoundaryChange* changes, sysint count) const;
#endif
};

class CTritonBoundaryRelocation
{
	const CTritonBoundaryIndex& m_before;
	const CTritonBoundaryIndex& m_after;
	const BYTE* m_previous;
	const BYTE* m_markup;
	const TritonBoundaryChange* m_changes;
	sysint m_count;
	sysint m_moved;
	bool m_direct;
	const TritonBoundaryNode* m_movedNode;
	const TArray<TritonTextRelocation>* m_text;
	const TMap<ULONG, TritonSplitContainer>* m_splitContainers;

	CTritonBoundaryRelocation& operator= (const CTritonBoundaryRelocation&);
	bool MapSplitEdge (const TritonBoundary& boundary, bool right, TritonBoundary& result) const;

public:
	CTritonBoundaryRelocation (const CTritonBoundaryIndex& before, const CTritonBoundaryIndex& after,
		const BYTE* previous, const BYTE* markup, const TritonBoundaryChange* changes, sysint count,
		sysint moved, const GumboInternalNode* movedDom, bool direct, const TArray<TritonTextRelocation>* text = NULL, const TMap<ULONG, TritonSplitContainer>* splitContainers = NULL);
	TritonBoundary Map (const TritonBoundary& boundary, bool right, bool cling = false, ULONG adjacent = 0,
		ELEMENT_ADJACENCY side = ELEM_ADJ_BeforeBegin) const;
	VOID MapRange (TritonBoundary& first, TritonBoundary& last) const;
};
