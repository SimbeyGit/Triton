#pragma once

#include "Library\Core\Array.h"

// Offsets are UTF-16 code units. The map stores Unicode extended grapheme boundaries.
class CTritonGraphemeMap
{
private:
	TArray<BYTE> m_boundaries;
	UINT m_length;

	VOID SetBoundary (UINT offset);
	bool IsBoundary (UINT offset) const;

public:
	CTritonGraphemeMap ();
	HRESULT Build (PCWSTR pcwzText, UINT length);
	VOID Swap (CTritonGraphemeMap& other);
	UINT Snap (UINT offset, bool fForward) const;
	UINT Move (UINT offset, bool fForward) const;
	UINT MoveWord (PCWSTR text, UINT offset, bool forward) const;
};

enum { TritonTextChangeLimit = 256 };
struct TritonTextChange
{
	UINT first;
	UINT last;
	UINT replacement;
	UINT length;
};

HRESULT PlanTritonTextChanges (PCWSTR original, UINT length, PCWSTR replacement, UINT replacementLength,
	CTritonGraphemeMap& afterMap, TArray<TritonTextChange>& changes);
