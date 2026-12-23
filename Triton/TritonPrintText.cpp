#include <windows.h>
#include "TritonPrintDisplay.h"

class CTritonTextEffect : public CBaseUnknown
{
	CTritonTextEffect& operator= (const CTritonTextEffect&);

public:
	const DWORD color;
	const FLOAT baselineShift;

	explicit CTritonTextEffect (const TritonTextColor& style) :
		color(style.color),
		baselineShift(style.baselineShift)
	{
	}

	virtual HRESULT VirtualQueryInterface (REFIID, PVOID* result)
	{
		*result = NULL;
		return E_NOINTERFACE;
	}
};

HRESULT PrepareTritonTextEffects (IDWriteTextLayout* layout, const TritonTextColor* colors, sysint count)
{
	HRESULT hr = S_OK;
	for(sysint i = 0; i < count; i++)
	{
		TStackRef<CTritonTextEffect> ink;
		ink.Attach(__new CTritonTextEffect(colors[i]));
		CheckAlloc(ink);
		Check(layout->SetDrawingEffect(ink, colors[i].range));
	}

Cleanup:
	return hr;
}

class CTritonTextRenderer : public CBaseUnknown, public IDWriteTextRenderer
{
	ID2D1RenderTarget* m_target;
	IDWriteFactory2* m_write;
	ID2D1SolidColorBrush* m_brush;
	ITritonPrintGlyphSink* m_glyphSink;
	TritonTextPaintRange m_range;

	HRESULT Foreground (IUnknown* effect, TStackRef<ID2D1SolidColorBrush>& brush)
	{
		HRESULT hr = S_OK;
		if(effect)
		{
			DWORD value = static_cast<CTritonTextEffect*>(effect)->color;
			hr = m_target->CreateSolidColorBrush(D2D1::ColorF(value >> 8, (value & 0xff) / 255.0f), &brush);
		}
		else
		{
			brush.Set(m_brush);
		}
		return hr;
	}

	VOID Monochrome (D2D1_POINT_2F origin, const DWRITE_GLYPH_RUN* run, const DWRITE_GLYPH_RUN_DESCRIPTION* description,
		ID2D1Brush* brush, DWRITE_MEASURING_MODE mode)
	{
		if(m_glyphSink)
		{
			m_glyphSink->DrawMonochrome(origin, run, description, brush, mode);
		}
		else
		{
			m_target->DrawGlyphRun(origin, run, brush, mode);
		}
	}

	HRESULT Layer (const DWRITE_COLOR_GLYPH_RUN& layer, ID2D1Brush* brush)
	{
		HRESULT hr;
		TStackRef<ID2D1Factory> factory;
		TStackRef<ID2D1PathGeometry> path;
		TStackRef<ID2D1GeometrySink> sink;
		TStackRef<ID2D1SolidColorBrush> ink;
		const DWRITE_GLYPH_RUN& run = layer.glyphRun;
		D2D1_MATRIX_3X2_F previous;
		m_target->GetFactory(&factory);
		Check(factory->CreatePathGeometry(&path));
		Check(path->Open(&sink));
		Check(run.fontFace->GetGlyphRunOutline(run.fontEmSize, run.glyphIndices, run.glyphAdvances, run.glyphOffsets,
			run.glyphCount, run.isSideways, run.bidiLevel & 1, sink));
		Check(sink->Close());
		if(0xffff != layer.paletteIndex)
		{
			const DWRITE_COLOR_F& color = layer.runColor;
			Check(m_target->CreateSolidColorBrush(D2D1::ColorF(color.r, color.g, color.b, color.a), &ink));
			brush = ink;
		}
		m_target->GetTransform(&previous);
		m_target->SetTransform(D2D1::Matrix3x2F::Translation(layer.baselineOriginX, layer.baselineOriginY) *
			*D2D1::Matrix3x2F::ReinterpretBaseType(&previous));
		m_target->FillGeometry(path, brush);
		m_target->SetTransform(previous);

	Cleanup:
		return hr;
	}

	HRESULT Rule (FLOAT x, FLOAT y, FLOAT width, FLOAT offset, FLOAT thickness, DWRITE_READING_DIRECTION direction, IUnknown* effect)
	{
		HRESULT hr;
		TStackRef<ID2D1SolidColorBrush> brush;
		if(effect)
			y += static_cast<CTritonTextEffect*>(effect)->baselineShift;
		D2D1_RECT_F rect = {x, y + offset, x + width, y + offset + thickness};
		Check(Foreground(effect, brush));
		switch(direction)
		{
		case DWRITE_READING_DIRECTION_RIGHT_TO_LEFT:
			rect.left -= width;
			rect.right -= width;
			break;
		case DWRITE_READING_DIRECTION_TOP_TO_BOTTOM:
			rect = D2D1::RectF(x - offset - thickness, y, x - offset, y + width);
			break;
		case DWRITE_READING_DIRECTION_BOTTOM_TO_TOP:
			rect = D2D1::RectF(x - offset - thickness, y - width, x - offset, y);
			break;
		}
		m_target->FillRectangle(rect, brush);

	Cleanup:
		return hr;
	}

public:
	CTritonTextRenderer (ID2D1RenderTarget* target, IDWriteFactory2* write, ID2D1SolidColorBrush* brush,
		ITritonPrintGlyphSink* glyphSink, const TritonTextPaintRange& range) :
		m_target(target),
		m_write(write),
		m_brush(brush),
		m_glyphSink(glyphSink),
		m_range(range)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(IDWriteTextRenderer)
		UNK_INTERFACE(IDWritePixelSnapping)
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHOD(IsPixelSnappingDisabled)(PVOID, BOOL* disabled)
	{
		*disabled = TRUE;
		return S_OK;
	}

	IFACEMETHOD(GetCurrentTransform)(PVOID, DWRITE_MATRIX* transform)
	{
		D2D1_MATRIX_3X2_F matrix;
		m_target->GetTransform(&matrix);
		CopyMemory(transform, &matrix, sizeof(matrix));
		return S_OK;
	}

	IFACEMETHOD(GetPixelsPerDip)(PVOID, FLOAT* scale)
	{
		FLOAT x, y;
		m_target->GetDpi(&x, &y);
		*scale = x / 96.0f;
		return S_OK;
	}

	IFACEMETHOD(DrawGlyphRun)(PVOID, FLOAT x, FLOAT y, DWRITE_MEASURING_MODE mode, const DWRITE_GLYPH_RUN* run,
		const DWRITE_GLYPH_RUN_DESCRIPTION* description, IUnknown* effect)
	{
		HRESULT hr;
		TStackRef<IDWriteColorGlyphRunEnumerator> layers;
		TStackRef<ID2D1SolidColorBrush> brush;
		CheckIfIgnore(description && (description->textPosition >= m_range.last ||
			description->textPosition + description->stringLength <= m_range.first), S_OK);
		Check(Foreground(effect, brush));
		if(effect)
			y += static_cast<CTritonTextEffect*>(effect)->baselineShift;
		hr = m_write ? m_write->TranslateColorGlyphRun(x, y, run, description, mode, NULL, 0, &layers) : DWRITE_E_NOCOLOR;
		if(DWRITE_E_NOCOLOR == hr)
		{
			Monochrome(D2D1::Point2F(x, y), run, description, brush, mode);
			hr = S_OK;
		}
		else
		{
			Check(hr);
			BOOL more;
			for(;;)
			{
				Check(layers->MoveNext(&more));
				if(!more)
				{
					break;
				}
				const DWRITE_COLOR_GLYPH_RUN* layer;
				Check(layers->GetCurrentRun(&layer));
				if(0xffff == layer->paletteIndex)
				{
					Monochrome(D2D1::Point2F(layer->baselineOriginX, layer->baselineOriginY),
						&layer->glyphRun, layer->glyphRunDescription, brush, mode);
				}
				else
				{
					Check(Layer(*layer, brush));
				}
			}
		}

	Cleanup:
		return hr;
	}

	IFACEMETHOD(DrawUnderline)(PVOID, FLOAT x, FLOAT y, const DWRITE_UNDERLINE* line, IUnknown* effect)
	{
		return Rule(x, y, line->width, line->offset, line->thickness, line->readingDirection, effect);
	}

	IFACEMETHOD(DrawStrikethrough)(PVOID, FLOAT x, FLOAT y, const DWRITE_STRIKETHROUGH* line, IUnknown* effect)
	{
		return Rule(x, y, line->width, line->offset, line->thickness, line->readingDirection, effect);
	}

	IFACEMETHOD(DrawInlineObject)(PVOID context, FLOAT x, FLOAT y, IDWriteInlineObject* object, BOOL sideways, BOOL rtl,
		IUnknown* effect)
	{
		return object->Draw(context, this, x, y, sideways, rtl, effect);
	}
};

HRESULT DrawTritonTextRuns (ID2D1RenderTarget* target, IDWriteFactory2* write, IDWriteTextLayout* layout,
	D2D1_POINT_2F origin, ID2D1SolidColorBrush* brush, ITritonPrintGlyphSink* glyphSink, const TritonTextPaintRange& range)
{
	HRESULT hr;
	TStackRef<CTritonTextRenderer> renderer;
	renderer.Attach(__new CTritonTextRenderer(target, write, brush, glyphSink, range));
	CheckAlloc(renderer);
	hr = layout->Draw(NULL, renderer, origin.x, origin.y);

Cleanup:
	return hr;
}
