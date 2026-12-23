#pragma once

#include "TritonRendering.h"

struct TritonGradientGeometry
{
	D2D1_POINT_2F start;
	D2D1_POINT_2F end;
	FLOAT radiusX;
	FLOAT radiusY;
	bool fWrap;
};

HRESULT ResolveTritonGradient (const D2D1_RECT_F& rect, const TritonBackgroundLayer& layer,
	const TArray<TritonGradientStop>& authored, DWORD currentColor, FLOAT fontSize, TritonGradientGeometry& geometry,
	TArray<D2D1_GRADIENT_STOP>& stops);
