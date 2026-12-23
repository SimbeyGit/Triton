#pragma once

#include "TritonRendering.h"
#include "TritonGradient.h"

class CTritonPaginatedDocument;
class CTritonPrintView;
class CTritonPrintRecorder;
struct DWRITE_GLYPH_RUN_DESCRIPTION;

// Target-independent paint operations. The document owns their backing
// layouts, paths, bitmaps and form presentation for the lifetime of the list.
class CTritonPrintDisplay
{
	friend class CTritonPrintRecorder;

	struct Command
	{
		enum Kind
		{
			Transform, Text, Box, RoundedBorder, Dot, Image, Svg, Gradient, Clip, EndClip,
			RoundedClip, EndRoundedClip, Opacity, EndOpacity
		};

		Kind kind;
		D2D1_RECT_F rect;
		DWORD color;
		FLOAT value;
		union
		{
			struct
			{
				IDWriteTextLayout* layout;
				const TritonTextColor* overrides;
				sysint count;
				TritonTextPaintRange range;
			} text;
			FLOAT strokeWidth;
			IWICBitmapSource* image;
			const CTritonSvg* svg;
			D2D1_MATRIX_3X2_F transform;
			struct
			{
				TritonGradientGeometry geometry;
				sysint first;
				UINT count;
				bool radial;
			} gradient;
		} data;
	};

	TArray<Command> m_commands;
	TArray<sysint> m_pages;
	TArray<D2D1_GRADIENT_STOP> m_stops;
	TArray<IDWriteTextLayout*> m_labels;

public:
	~CTritonPrintDisplay ();
	HRESULT Build (const CTritonPaginatedDocument& document);
	HRESULT Replay (UINT page, ITritonRenderSink& sink) const;
};

class ITritonPrintGlyphSink
{
public:
	virtual VOID DrawMonochrome (D2D1_POINT_2F baseline, const DWRITE_GLYPH_RUN* run,
		const DWRITE_GLYPH_RUN_DESCRIPTION* description, ID2D1Brush* brush, DWRITE_MEASURING_MODE mode) = 0;
};

HRESULT DrawTritonPrintPage (const CTritonPaginatedDocument& document, UINT page, ID2D1RenderTarget* target,
	ITritonPrintGlyphSink* glyphSink = NULL);

HRESULT DrawTritonTextRuns (ID2D1RenderTarget* target, IDWriteFactory2* write, IDWriteTextLayout* layout,
	D2D1_POINT_2F origin, ID2D1SolidColorBrush* brush, ITritonPrintGlyphSink* glyphSink, const TritonTextPaintRange& range);
HRESULT PrepareTritonTextEffects (IDWriteTextLayout* layout, const TritonTextColor* colors, sysint count);
