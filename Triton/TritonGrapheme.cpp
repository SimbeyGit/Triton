#include <windows.h>
#include "Library\Core\CoreDefs.h"
#include "TritonGrapheme.h"

enum GraphemeProperty
{
	Other, CR, LF, Control, Extend, ZWJ, Regional_Indicator, Prepend, SpacingMark, L, V, T, LV, LVT
};

enum IndicProperty
{
	IndicNone, IndicConsonant, IndicExtend, IndicLinker
};

struct GraphemeRange
{
	UINT first;
	UINT last;
	UINT property;
};

#include "TritonGraphemeData.h"

template <UINT count>
static UINT FindProperty (const GraphemeRange (&ranges)[count], UINT scalar)
{
	UINT lo = 0;
	UINT hi = count;
	while(lo < hi)
	{
		UINT i = lo + (hi - lo) / 2;
		const GraphemeRange& range = ranges[i];
		if(scalar < range.first)
		{
			hi = i;
		}
		else if(scalar > range.last)
		{
			lo = i + 1;
		}
		else
		{
			return range.property;
		}
	}
	return 0;
}

static UINT ReadScalar (PCWSTR pcwzText, UINT length, UINT& offset)
{
	UINT high = pcwzText[offset++];
	if(high >= 0xd800 && high <= 0xdbff && offset < length)
	{
		UINT low = pcwzText[offset];
		if(low >= 0xdc00 && low <= 0xdfff)
		{
			offset++;
			return 0x10000 + ((high - 0xd800) << 10) + low - 0xdc00;
		}
	}
	return high;
}

static GraphemeProperty GraphemeOf (UINT scalar)
{
	if(scalar < 0x80)
	{
		if('\r' == scalar)
		{
			return CR;
		}
		if('\n' == scalar)
		{
			return LF;
		}
		return scalar < 0x20 || 0x7f == scalar ? Control : Other;
	}
	if(scalar >= 0xac00 && scalar <= 0xd7a3)
	{
		return (scalar - 0xac00) % 28 ? LVT : LV;
	}
	return static_cast<GraphemeProperty>(FindProperty(c_graphemeRanges, scalar));
}

static bool IsControl (GraphemeProperty property)
{
	return CR == property || LF == property || Control == property;
}

static bool BreakBefore (GraphemeProperty previous, GraphemeProperty next, bool fIndicJoin, bool fEmojiJoin, bool fOddRegional)
{
	if(CR == previous && LF == next)
	{
		return false;
	}
	if(IsControl(previous) || IsControl(next))
	{
		return true;
	}
	if((L == previous && (L == next || V == next || LV == next || LVT == next)) ||
		((LV == previous || V == previous) && (V == next || T == next)) ||
		((LVT == previous || T == previous) && T == next))
	{
		return false;
	}
	return Extend != next && ZWJ != next && SpacingMark != next && Prepend != previous &&
		!fIndicJoin && !fEmojiJoin && !(fOddRegional && Regional_Indicator == next);
}

VOID CTritonGraphemeMap::Swap (CTritonGraphemeMap& other)
{
	m_boundaries.Swap(other.m_boundaries);
	SwapData(m_length, other.m_length);
}

CTritonGraphemeMap::CTritonGraphemeMap () : m_length(0)
{
}

HRESULT CTritonGraphemeMap::Build (PCWSTR pcwzText, UINT length)
{
	HRESULT hr;
	UINT offset = 0;
	GraphemeProperty previous = Other;
	bool fOddRegional = false;
	bool fPictograph = false;
	bool fJoinerAfterPictograph = false;
	IndicProperty indicState = IndicNone;
	CheckIf(!pcwzText && length, E_POINTER);
	Check(m_boundaries.Resize(length / 8 + 1));
	ZeroMemory(&m_boundaries[0], m_boundaries.Length());
	m_length = length;
	SetBoundary(0);
	while(offset < length)
	{
		UINT start = offset;
		UINT scalar = ReadScalar(pcwzText, length, offset);
		GraphemeProperty property = GraphemeOf(scalar);
		IndicProperty indic = scalar < 0x80 ? IndicNone : static_cast<IndicProperty>(FindProperty(c_indicRanges, scalar));
		bool fExtendedPictograph = scalar >= 0x80 && 0 != FindProperty(c_pictographRanges, scalar);
		if(start && BreakBefore(previous, property, IndicConsonant == indic && IndicLinker == indicState,
			fExtendedPictograph && fJoinerAfterPictograph, fOddRegional))
		{
			SetBoundary(start);
		}
		fOddRegional = Regional_Indicator == property && !fOddRegional;
		fJoinerAfterPictograph = ZWJ == property && fPictograph;
		fPictograph = fExtendedPictograph || (Extend == property && fPictograph);
		if(IndicConsonant == indic)
		{
			indicState = IndicConsonant;
		}
		else if(IndicLinker == indic && IndicNone != indicState)
		{
			indicState = IndicLinker;
		}
		else if(IndicExtend != indic)
		{
			indicState = IndicNone;
		}
		previous = property;
	}
	SetBoundary(length);
	hr = S_OK;

Cleanup:
	return hr;
}

VOID CTritonGraphemeMap::SetBoundary (UINT offset)
{
	m_boundaries[offset / 8] |= static_cast<BYTE>(1 << (offset & 7));
}

bool CTritonGraphemeMap::IsBoundary (UINT offset) const
{
	return !offset || offset == m_length || 0 != (m_boundaries[offset / 8] & (1 << (offset & 7)));
}

UINT CTritonGraphemeMap::Snap (UINT offset, bool fForward) const
{
	offset = min(offset, m_length);
	while(!IsBoundary(offset))
	{
		if(fForward)
		{
			offset++;
		}
		else
		{
			offset--;
		}
	}
	return offset;
}

UINT CTritonGraphemeMap::Move (UINT offset, bool fForward) const
{
	offset = min(offset, m_length);
	if(fForward && offset < m_length)
	{
		return Snap(offset + 1, true);
	}
	if(!fForward && offset)
	{
		return Snap(offset - 1, false);
	}
	return offset;
}

UINT CTritonGraphemeMap::MoveWord (PCWSTR text, UINT offset, bool forward) const
{
	offset = min(offset, m_length);
	bool second = false;
	while(forward ? offset < m_length : offset > 0)
	{
		WCHAR ch = text[forward ? offset : offset - 1];
		bool space = ch <= L' ' || L'\xa0' == ch;
		if(space == forward)
		{
			second = true;
		}
		else if(second)
		{
			break;
		}
		offset = Move(offset, forward);
	}
	return offset;
}

static HRESULT CollectGraphemeEdges (PCWSTR text, UINT length, CTritonGraphemeMap& map, TArray<UINT>& edges)
{
	HRESULT hr;
	Check(map.Build(text, length));
	for(UINT offset = 0; offset < length; offset = map.Move(offset, true))
	{
		Check(edges.Append(offset));
	}
	Check(edges.Append(length));

Cleanup:
	return hr;
}

static bool SameCluster (PCWSTR original, PCWSTR replacement, const TArray<UINT>& before, const TArray<UINT>& after,
	UINT left, UINT right)
{
	UINT length = before[left + 1] - before[left];
	return length == after[right + 1] - after[right] &&
		0 == memcmp(original + before[left], replacement + after[right], length * sizeof(WCHAR));
}

// Use bounded grapheme alignment to retain unchanged text in its original formatting.
HRESULT PlanTritonTextChanges (PCWSTR original, UINT length, PCWSTR replacement, UINT replacementLength,
	CTritonGraphemeMap& afterMap, TArray<TritonTextChange>& changes)
{
	HRESULT hr;
	CTritonGraphemeMap beforeMap;
	TArray<UINT> before;
	TArray<UINT> after;
	TArray<USHORT> matched;
	TritonTextChange tail;
	CheckIf(length > TritonTextChangeLimit || replacementLength > TritonTextChangeLimit,
		HRESULT_FROM_WIN32(ERROR_BUFFER_OVERFLOW));
	Check(CollectGraphemeEdges(original, length, beforeMap, before));
	Check(CollectGraphemeEdges(replacement, replacementLength, afterMap, after));
	const UINT rows = static_cast<UINT>(before.Length());
	const UINT columns = static_cast<UINT>(after.Length());
	Check(matched.Resize(rows * columns));
	ZeroMemory(&matched[0], rows * columns * sizeof(USHORT));
	// Align unchanged graphemes, including interior ones, to keep their original DOM nodes.
	for(UINT left = rows - 1; left-- > 0;)
	{
		for(UINT right = columns - 1; right-- > 0;)
		{
			matched[left * columns + right] = SameCluster(original, replacement, before, after, left, right) ?
				1 + matched[(left + 1) * columns + right + 1] :
				max(matched[(left + 1) * columns + right], matched[left * columns + right + 1]);
		}
	}
	UINT oldStart = 0;
	UINT newStart = 0;
	for(UINT left = 0, right = 0; left < rows - 1 && right < columns - 1;)
	{
		if(SameCluster(original, replacement, before, after, left, right))
		{
			if(oldStart != before[left] || newStart != after[right])
			{
				TritonTextChange change = {oldStart, before[left], newStart, after[right] - newStart};
				Check(changes.Append(change));
			}
			oldStart = before[++left];
			newStart = after[++right];
		}
		else if(matched[(left + 1) * columns + right] >= matched[left * columns + right + 1])
		{
			left++;
		}
		else
		{
			right++;
		}
	}
	tail.first = oldStart;
	tail.last = length;
	tail.replacement = newStart;
	tail.length = replacementLength - newStart;
	if(tail.first != tail.last || tail.length)
	{
		Check(changes.Append(tail));
	}

Cleanup:
	return hr;
}
