#include <windows.h>
#include "Library\Core\CoreDefs.h"
#include "Library\MergeSort.h"
#include "TritonTableBorders.h"

bool CTritonTableBorders::ByPosition (const Candidate& a, const Candidate& b, void*)
{
	if(a.edge.fVertical != b.edge.fVertical)
	{
		return a.edge.fVertical < b.edge.fVertical;
	}
	if(a.edge.line != b.edge.line)
	{
		return a.edge.line < b.edge.line;
	}
	return a.edge.first < b.edge.first;
}

bool CTritonTableBorders::Wins (const Candidate& a, const Candidate& b)
{
	if((CssBorderHidden == a.edge.style) != (CssBorderHidden == b.edge.style))
	{
		return CssBorderHidden == a.edge.style;
	}
	if(a.edge.width != b.edge.width)
	{
		return a.edge.width > b.edge.width;
	}
	if(a.edge.style != b.edge.style)
	{
		return a.edge.style > b.edge.style;
	}
	if(a.owner != b.owner)
	{
		return a.owner > b.owner;
	}
	if(a.col != b.col)
	{
		// Columns are numbered from the leading side in either writing direction.
		return a.col < b.col;
	}
	return a.row < b.row;
}

HRESULT CTritonTableBorders::Add (bool fVertical, UINT line, UINT first, UINT end, TritonCssSide side, TritonCssBorder style,
	FLOAT width, DWORD color, TritonTableBorderOwner owner, UINT row, UINT col)
{
	if(first >= end || (width <= 0.0f && CssBorderHidden != style))
	{
		return S_OK;
	}
	Candidate candidate = {{line, first, end, width, color, style, side, fVertical}, owner, row, col};
	return m_candidates.Append(candidate);
}

HRESULT CTritonTableBorders::AddBox (const TritonComputedStyle& style, TritonTableBorderOwner owner, UINT row, UINT col,
	UINT afterRow, UINT afterCol, bool fRtl)
{
	HRESULT hr;
	TritonCssSide leading = fRtl ? CssRightSide : CssLeftSide;
	TritonCssSide trailing = fRtl ? CssLeftSide : CssRightSide;
	Check(Add(false, row, col, afterCol, CssTop, style.borderStyle[CssTop], CssUsedBorderWidth(style, CssTop),
		style.borderColor[CssTop], owner, row, col));
	Check(Add(false, afterRow, col, afterCol, CssBottom, style.borderStyle[CssBottom], CssUsedBorderWidth(style, CssBottom),
		style.borderColor[CssBottom], owner, row, col));
	Check(Add(true, col, row, afterRow, leading, style.borderStyle[leading], CssUsedBorderWidth(style, leading),
		style.borderColor[leading], owner, row, col));
	Check(Add(true, afterCol, row, afterRow, trailing, style.borderStyle[trailing], CssUsedBorderWidth(style, trailing),
		style.borderColor[trailing], owner, row, col));

Cleanup:
	return hr;
}

HRESULT CTritonTableBorders::SuppressInsideCell (UINT row, UINT col, UINT afterRow, UINT afterCol)
{
	HRESULT hr = S_OK;
	for(UINT i = row + 1; i < afterRow; i++)
	{
		Check(Add(false, i, col, afterCol, CssTop, CssBorderHidden, 0.0f, 0, TableBorderCell, row, col));
	}
	for(UINT i = col + 1; i < afterCol; i++)
	{
		Check(Add(true, i, row, afterRow, CssLeftSide, CssBorderHidden, 0.0f, 0, TableBorderCell, row, col));
	}

Cleanup:
	return hr;
}

HRESULT CTritonTableBorders::AppendEdge (const Candidate& winner, UINT first, UINT end)
{
	TritonTableEdge edge = winner.edge;
	if(CssBorderHidden == edge.style)
	{
		return S_OK;
	}
	if(m_edges.Length())
	{
		TritonTableEdge& last = m_edges[m_edges.Length() - 1];
		if(edge.fVertical == last.fVertical && edge.line == last.line && first == last.end &&
			edge.style == last.style && edge.width == last.width && edge.color == last.color && edge.side == last.side)
		{
			last.end = end;
			return S_OK;
		}
	}
	edge.first = first;
	edge.end = end;
	return m_edges.Append(edge);
}

HRESULT CTritonTableBorders::Resolve ()
{
	HRESULT hr = S_OK;
	TArray<sysint> active;
	if(m_candidates.Length() > 1)
	{
		TArray<Candidate> scratch;
		Check(scratch.Resize(m_candidates.Length()));
		TMergeSort(&m_candidates[0], m_candidates.Length(), &scratch[0], ByPosition, static_cast<void*>(NULL));
	}
	for(sysint i = 0; i < m_candidates.Length();)
	{
		const TritonTableEdge& line = m_candidates[i].edge;
		sysint end = i + 1;
		while(end < m_candidates.Length() && m_candidates[end].edge.fVertical == line.fVertical &&
			m_candidates[end].edge.line == line.line)
		{
			end++;
		}
		UINT at = line.first;
		while(i < end || active.Length())
		{
			if(!active.Length() && i < end)
			{
				at = m_candidates[i].edge.first;
			}
			while(i < end && m_candidates[i].edge.first == at)
			{
				Check(active.Append(i));
				i++;
			}
			UINT next = i < end ? m_candidates[i].edge.first : UINT_MAX;
			sysint winner = active[0];
			for(sysint j = 0; j < active.Length(); j++)
			{
				const Candidate& candidate = m_candidates[active[j]];
				next = min(next, candidate.edge.end);
				if(Wins(candidate, m_candidates[winner]))
				{
					winner = active[j];
				}
			}
			Check(AppendEdge(m_candidates[winner], at, next));
			for(sysint j = active.Length(); j-- > 0;)
			{
				if(m_candidates[active[j]].edge.end == next)
				{
					active[j] = active[active.Length() - 1];
					Check(active.Truncate(active.Length() - 1));
				}
			}
			at = next;
		}
	}
	m_candidates.Clear();

Cleanup:
	return hr;
}

FLOAT CTritonTableBorders::Width (bool fVertical, UINT line, UINT first, UINT end) const
{
	sysint lo = 0;
	sysint hi = m_edges.Length();
	while(lo < hi)
	{
		sysint mid = lo + (hi - lo) / 2;
		const TritonTableEdge& edge = m_edges[mid];
		if(edge.fVertical < fVertical || (edge.fVertical == fVertical &&
			(edge.line < line || (edge.line == line && edge.end <= first))))
		{
			lo = mid + 1;
		}
		else
		{
			hi = mid;
		}
	}
	FLOAT width = 0.0f;
	for(sysint i = lo; i < m_edges.Length(); i++)
	{
		const TritonTableEdge& edge = m_edges[i];
		if(edge.fVertical != fVertical || edge.line != line || edge.first >= end)
		{
			break;
		}
		width = max(width, edge.width);
	}
	return width;
}

const TArray<TritonTableEdge>& CTritonTableBorders::Edges () const
{
	return m_edges;
}
