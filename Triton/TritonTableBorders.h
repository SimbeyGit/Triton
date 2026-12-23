#pragma once

#include "TritonCss.h"

enum TritonTableBorderOwner
{
	TableBorderTable, TableBorderColumnGroup, TableBorderColumn, TableBorderRowGroup, TableBorderRow, TableBorderCell
};

struct TritonTableEdge
{
	UINT line;
	UINT first;
	UINT end;
	FLOAT width;
	DWORD color;
	TritonCssBorder style;
	TritonCssSide side;
	bool fVertical;
};

// Each edge covers a range of tracks. Resolve only the runs that have a border candidate.
class CTritonTableBorders
{
	struct Candidate
	{
		TritonTableEdge edge;
		TritonTableBorderOwner owner;
		UINT row;
		UINT col;
	};

	TArray<Candidate> m_candidates;
	TArray<TritonTableEdge> m_edges;

	static bool ByPosition (const Candidate& a, const Candidate& b, void*);
	static bool Wins (const Candidate& a, const Candidate& b);
	HRESULT Add (bool fVertical, UINT line, UINT first, UINT end, TritonCssSide side, TritonCssBorder style,
		FLOAT width, DWORD color, TritonTableBorderOwner owner, UINT row, UINT col);
	HRESULT AppendEdge (const Candidate& winner, UINT first, UINT end);

public:
	HRESULT AddBox (const TritonComputedStyle& style, TritonTableBorderOwner owner, UINT row, UINT col,
		UINT afterRow, UINT afterCol, bool fRtl);
	HRESULT SuppressInsideCell (UINT row, UINT col, UINT afterRow, UINT afterCol);
	HRESULT Resolve ();
	FLOAT Width (bool fVertical, UINT line, UINT first, UINT end) const;
	const TArray<TritonTableEdge>& Edges () const;
};
