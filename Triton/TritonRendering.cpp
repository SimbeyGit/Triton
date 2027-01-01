#include <windows.h>
#include "TritonPagination.h"
#include "TritonPrintDisplay.h"
#include <float.h>
#include <math.h>
#include "Library\Core\CoreDefs.h"
#include "Gumbo/gumbo.h"
#include "TritonRendering.h"
#include "TritonHtmlDom.h"
#include "TritonSvg.h"
#include "TritonGradient.h"
#include "../tools/D2D/d2derr.h"

#ifndef LOAD_LIBRARY_SEARCH_SYSTEM32
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800
#endif

CTritonGraphics::CTritonGraphics () : m_hD2D(NULL), m_hDWrite(NULL)
{
}

CTritonGraphics::~CTritonGraphics ()
{
	m_srFallback.Release();
	m_srDWrite.Release();
	m_srD2D.Release();
	if(m_hDWrite)
	{
		FreeLibrary(m_hDWrite);
	}
	if(m_hD2D)
	{
		FreeLibrary(m_hD2D);
	}
}

HRESULT CTritonGraphics::Initialize (bool multithreaded)
{
	HRESULT hr = S_OK;
	HRESULT (WINAPI* pfnCreateD2D)(D2D1_FACTORY_TYPE, REFIID, const D2D1_FACTORY_OPTIONS*, PVOID*);
	HRESULT (WINAPI* pfnCreateDWrite)(DWRITE_FACTORY_TYPE, REFIID, IUnknown**);
	TStackRef<ID2D1Factory> srD2D;
	TStackRef<IDWriteFactory2> srDWrite;
	TStackRef<IDWriteFontFallback> srFallback;
	if(!m_srD2D)
	{
		if(!m_hD2D)
		{
			m_hD2D = LoadLibraryExW(L"d2d1.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
			CheckIfGetLastError(!m_hD2D);
		}
		if(!m_hDWrite)
		{
			m_hDWrite = LoadLibraryExW(L"dwrite.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
			CheckIfGetLastError(!m_hDWrite);
		}
		Check(TGetFunction(m_hD2D, "D2D1CreateFactory", &pfnCreateD2D));
		Check(TGetFunction(m_hDWrite, "DWriteCreateFactory", &pfnCreateDWrite));
		Check(pfnCreateD2D(multithreaded ? D2D1_FACTORY_TYPE_MULTI_THREADED : D2D1_FACTORY_TYPE_SINGLE_THREADED,
			__uuidof(ID2D1Factory), NULL, reinterpret_cast<PVOID*>(&srD2D)));
		Check(pfnCreateDWrite(DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory2), reinterpret_cast<IUnknown**>(&srDWrite)));
		Check(srDWrite->GetSystemFontFallback(&srFallback));
		m_srD2D.Attach(srD2D.Detach());
		m_srDWrite.Attach(srDWrite.Detach());
		m_srFallback.Attach(srFallback.Detach());
	}

Cleanup:
	return hr;
}

ID2D1Factory* CTritonGraphics::D2D () const
{
	return m_srD2D;
}

IDWriteFactory2* CTritonGraphics::DWrite () const
{
	return m_srDWrite;
}

IDWriteFontFallback* CTritonGraphics::FontFallback () const
{
	return m_srFallback;
}

CTritonDisplayList::CTritonDisplayList () : m_viewObserver(NULL), m_rHeight(0.0f), m_background(0), m_pFixed(NULL), m_pFlexMeasurements(NULL)
{
	m_emptyCaret = D2D1::RectF();
}

CTritonDisplayList::~CTritonDisplayList ()
{
	Clear();
}

VOID CTritonDisplayList::Clear ()
{
	for(sysint i = 0; i < m_aText.Length(); i++)
	{
		m_aText[i].pLayout->Release();
	}
	m_aText.Clear();
	for(sysint i = 0; i < m_aControlText.Length(); ++i)
	{
		// Empty picker labels still occupy a row but have no text layout.
		if(m_aControlText[i].layout)
		{
			m_aControlText[i].layout->Release();
		}
	}
	m_aControlText.Clear();
	m_aTextOrder.Clear();
	for(sysint i = 0; i < m_aFonts.Length(); i++)
	{
		ReleaseTritonFont(m_aFonts[i]);
	}
	m_aFonts.Clear();
	m_aColors.Clear();
	m_aPaint.Clear();
	m_aBackgroundStyles.Clear();
	m_scrollBoxes.Clear();
	m_aIntrinsic.Clear();
	m_srContent.Release();
	m_rHeight = 0.0f;
	m_background = 0;
	m_emptyCaret = D2D1::RectF();
}

HRESULT CTritonDisplayList::Build (CTritonTextContent* pContent, const CTritonGraphics& graphics, const TritonLayoutContext& context)
{
	HRESULT hr;
	CTritonDisplayList display;
	CheckIf(!(context.rWidth > 0.0f) || !(context.rPadding >= 0.0f), E_INVALIDARG);
	if(pContent)
	{
		CheckIf(pContent->GetMedia() != context.media, E_INVALIDARG);
		Check(display.Arrange(pContent, graphics, context));
	}
	m_aText.Swap(display.m_aText);
	m_aControlText.Swap(display.m_aControlText);
	m_aTextOrder.Swap(display.m_aTextOrder);
	m_aColors.Swap(display.m_aColors);
	m_aPaint.Swap(display.m_aPaint);
	m_scrollBoxes.Swap(display.m_scrollBoxes);
	m_aBackgroundStyles.Swap(display.m_aBackgroundStyles);
	m_aFonts.Swap(display.m_aFonts);
	m_srContent.Set(pContent);
	// Resolve clip indices only after stacking order and fixed layers are final.
	if(m_scrollBoxes.Length())
	{
		for(sysint i = 0; i < m_aPaint.Length(); ++i)
		{
			const PaintItem& item = m_aPaint[i];
			if(item.kind == PaintItem::BeginClip && item.index)
			{
				m_scrollBoxes[item.index - 1].clip = i;
			}
		}
	}
	for(sysint i = 0; i < m_scrollBoxes.Length(); ++i)
	{
		CommitScroll(m_scrollBoxes[i], TritonEventSynthetic);
	}
	m_rHeight = display.m_rHeight;
	m_background = display.m_background;
	m_emptyCaret = display.m_emptyCaret;
	hr = S_OK;

Cleanup:
	return hr;
}

static FLOAT ScriptBaselineShift (const TritonComputedStyle& style)
{
	if(style.scriptPosition)
		return style.fontSize * (style.scriptPosition < 0 ? 0.19f : -0.30f);
	return 0.0f;
}

static HRESULT ApplyRunStyle (IDWriteFactory* factory, IDWriteTextLayout* pLayout, const TritonComputedStyle& style, UINT decorations,
	const DWRITE_TEXT_RANGE& range, bool horizontal)
{
	HRESULT hr;
	Check(pLayout->SetFontFamilyName(style.fontFamily, range));
	Check(pLayout->SetFontWeight(static_cast<DWRITE_FONT_WEIGHT>(style.fontWeight), range));
	Check(pLayout->SetFontStyle(style.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, range));
	// Scale and move horizontal script runs independently of OpenType glyph coverage.
	FLOAT scale = horizontal && style.scriptPosition ? 0.72f : 1.0f;
	Check(pLayout->SetFontSize(max(0.01f, style.fontSize * scale), range));
	Check(pLayout->SetUnderline(0 != (decorations & 1), range));
	Check(pLayout->SetStrikethrough(0 != (decorations & 2), range));
	if(!horizontal && style.scriptPosition)
	{
		TStackRef<IDWriteTypography> typography;
		DWRITE_FONT_FEATURE feature = {style.scriptPosition > 0 ? DWRITE_FONT_FEATURE_TAG_SUPERSCRIPT : DWRITE_FONT_FEATURE_TAG_SUBSCRIPT, 1};
		Check(factory->CreateTypography(&typography));
		Check(typography->AddFontFeature(feature));
		Check(pLayout->SetTypography(typography, range));
	}

Cleanup:
	return hr;
}

static DWRITE_TEXT_ALIGNMENT TextAlignment (const TritonComputedStyle& style)
{
	switch(style.textAlign)
	{
	case CssLeft:
		return style.rtl ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING;
	case CssRight:
		return style.rtl ? DWRITE_TEXT_ALIGNMENT_LEADING : DWRITE_TEXT_ALIGNMENT_TRAILING;
	case CssCenter:
		return DWRITE_TEXT_ALIGNMENT_CENTER;
	case CssJustify:
		// DirectWrite added DWRITE_TEXT_ALIGNMENT_JUSTIFIED after the base header in this checkout.
		return static_cast<DWRITE_TEXT_ALIGNMENT>(3);
	}
	return DWRITE_TEXT_ALIGNMENT_LEADING;
}

static HRESULT SetLineHeight (IDWriteTextLayout* pLayout, FLOAT height)
{
	HRESULT hr;
	UINT count = 0;
	TArray<DWRITE_LINE_METRICS> lines;
	hr = pLayout->GetLineMetrics(NULL, 0, &count);
	if(HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) != hr)
	{
		Check(hr);
	}
	if(count)
	{
		Check(lines.Resize(count));
		Check(pLayout->GetLineMetrics(&lines[0], count, &count));
		FLOAT baseline = max(0.0f, lines[0].baseline + (height - lines[0].height) / 2.0f);
		Check(pLayout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, max(0.01f, height), baseline));
	}
	hr = S_OK;

Cleanup:
	return hr;
}

static HRESULT ReserveScriptLineSpace (IDWriteTextLayout* layout, FLOAT scriptSize)
{
	HRESULT hr;
	TArray<DWRITE_LINE_METRICS> lines;
	UINT count = 0;
	FLOAT above = scriptSize * 0.95f;
	FLOAT below = scriptSize * 0.32f;
	hr = layout->GetLineMetrics(NULL, 0, &count);
	if(HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) != hr)
		Check(hr);
	if(count)
	{
		Check(lines.Resize(count));
		Check(layout->GetLineMetrics(&lines[0], count, &count));
		bool extra = false;
		for(UINT i = 0; i < count; i++)
		{
			extra |= above > lines[i].baseline || below > lines[i].height - lines[i].baseline;
			above = max(above, lines[i].baseline);
			below = max(below, lines[i].height - lines[i].baseline);
		}
		if(extra)
			Check(layout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, above + below, above));
	}
	hr = S_OK;

Cleanup:
	return hr;
}

static HRESULT GetRangeMetrics (IDWriteTextLayout* pLayout, const DWRITE_TEXT_RANGE& range, FLOAT x, FLOAT y,
	TArray<DWRITE_HIT_TEST_METRICS>& positions)
{
	HRESULT hr;
	UINT cPositions = 0;
	hr = pLayout->HitTestTextRange(range.startPosition, range.length, x, y, NULL, 0, &cPositions);
	if(HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) != hr)
	{
		Check(hr);
	}
	if(cPositions)
	{
		Check(positions.Resize(cPositions));
		Check(pLayout->HitTestTextRange(range.startPosition, range.length, x, y, &positions[0], cPositions, &cPositions));
	}
	else
	{
		positions.Clear();
	}
	hr = S_OK;

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::PaintInlineBackground (IDWriteTextLayout* pLayout, const DWRITE_TEXT_RANGE& range, FLOAT x, FLOAT y, DWORD color)
{
	HRESULT hr;
	TArray<DWRITE_HIT_TEST_METRICS> positions;
	Check(GetRangeMetrics(pLayout, range, x, y, positions));
	for(sysint i = 0; i < positions.Length(); i++)
	{
		const DWRITE_HIT_TEST_METRICS& hit = positions[i];
		PaintItem item = {PaintItem::Fill, {hit.left, hit.top, hit.left + hit.width, hit.top + hit.height}, color, 0};
		Check(m_aPaint.Append(item));
	}
	hr = S_OK;

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::CreateTextLayout (const CTritonTextContent& content, const CTritonGraphics& graphics,
	IDWriteTextFormat* pFormat, const TritonTextBlock& block, FLOAT width, IDWriteTextLayout** ppLayout, bool fLinePiece, FLOAT verticalHeight)
{
	HRESULT hr;
	TStackRef<IDWriteTextLayout> srLayout;
	TStackRef<IDWriteTextLayout2> srLayout2;
	FLOAT scriptSize = 0.0f;
	bool horizontal = verticalHeight <= 0.0f;
	const TritonComputedStyle& style = content.GetElement(block.iElement).style;
	const TArray<TritonTextSpan>& spans = content.GetStyles();
	Check(graphics.DWrite()->CreateTextLayout(content.GetText() + block.ichText, block.cchText, pFormat,
		max(0.01f, width), verticalHeight > 0.0f ? verticalHeight : FLT_MAX, &srLayout));
	Check(srLayout.QueryInterface(&srLayout2));
	Check(srLayout2->SetFontFallback(graphics.FontFallback()));
	if(verticalHeight > 0.0f)
	{
		Check(srLayout->SetReadingDirection(style.rtl && !style.fUpright ? DWRITE_READING_DIRECTION_BOTTOM_TO_TOP :
			DWRITE_READING_DIRECTION_TOP_TO_BOTTOM));
		Check(srLayout->SetFlowDirection(CssVerticalRight == style.writingMode ? DWRITE_FLOW_DIRECTION_RIGHT_TO_LEFT :
			DWRITE_FLOW_DIRECTION_LEFT_TO_RIGHT));
		Check(srLayout2->SetVerticalGlyphOrientation(style.fUpright ? DWRITE_VERTICAL_GLYPH_ORIENTATION_STACKED :
			DWRITE_VERTICAL_GLYPH_ORIENTATION_DEFAULT));
	}
	else
	{
		Check(srLayout->SetReadingDirection(style.rtl ? DWRITE_READING_DIRECTION_RIGHT_TO_LEFT : DWRITE_READING_DIRECTION_LEFT_TO_RIGHT));
	}
	// Horizontal inline pieces are positioned as a group once the line is complete.
	DWRITE_TEXT_ALIGNMENT origin = horizontal && style.rtl ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING;
	Check(srLayout->SetTextAlignment(fLinePiece ? origin : TextAlignment(style)));
	if(CssPre == style.whiteSpace || CssNowrap == style.whiteSpace)
	{
		Check(srLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
	}
	for(sysint i = 0; i < block.cStyles; i++)
	{
		const TritonTextSpan& span = spans[block.iFirstStyle + i];
		UINT first = max(span.ichText, block.ichText);
		UINT last = min(span.ichText + span.cchText, block.ichText + block.cchText);
		if(first < last)
		{
			DWRITE_TEXT_RANGE range = {first - block.ichText, last - first};
			const TritonComputedStyle& run = content.GetSpanStyle(span);
			Check(ApplyRunStyle(graphics.DWrite(), srLayout, run, span.decorations, range, horizontal));
			if(horizontal && run.scriptPosition)
				scriptSize = max(scriptSize, run.fontSize);
			if(run.fontResource >= 0)
			{
				Check(UseFont(content, graphics, srLayout, run.fontResource, range));
			}
		}
	}
	if(CssAuto != style.lineHeight.unit)
	{
		Check(SetLineHeight(srLayout, ResolveCssLength(style.lineHeight, style.fontSize, style.fontSize)));
	}
	else if(scriptSize > 0.0f)
	{
		Check(ReserveScriptLineSpace(srLayout, scriptSize));
	}
	*ppLayout = srLayout.Detach();

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::UseFont (const CTritonTextContent& content, const CTritonGraphics& graphics,
	IDWriteTextLayout* pLayout, sysint resource, const DWRITE_TEXT_RANGE& range)
{
	HRESULT hr;
	const ULONG cbFontBudget = 32 * 1024 * 1024;
	ULONG cbDecoded = 0;
	sysint i = 0;
	for(; i < m_aFonts.Length(); i++)
	{
		if(m_aFonts[i].resource == resource)
		{
			break;
		}
		cbDecoded += m_aFonts[i].cbDecoded;
	}
	if(i == m_aFonts.Length())
	{
		TritonLoadedFont font;
		Check(LoadTritonFont(graphics.DWrite(), content.Resources(), resource, font, cbFontBudget - cbDecoded));
		hr = m_aFonts.Append(font);
		if(FAILED(hr))
		{
			ReleaseTritonFont(font);
			goto Cleanup;
		}
	}
	if(m_aFonts[i].pCollection)
	{
		Check(pLayout->SetFontCollection(m_aFonts[i].pCollection, range));
		hr = pLayout->SetFontFamilyName(m_aFonts[i].family, range);
	}
	else
	{
		hr = pLayout->SetFontFamilyName(L"Segoe UI", range);
	}

Cleanup:
	return hr;
}

// A non-replaced inline wrapper contributes its font metrics even if it contains
// just an image. Measure a space without adding any text to the document.
HRESULT CTritonDisplayList::MeasureInlineStrut (const CTritonTextContent& content, const CTritonGraphics& graphics,
	IDWriteTextFormat* pFormat, const TritonComputedStyle& style, DWRITE_LINE_METRICS& line)
{
	HRESULT hr;
	TStackRef<IDWriteTextLayout> layout;
	DWRITE_TEXT_RANGE range = {0, StaticLength(L" ")};
	Check(graphics.DWrite()->CreateTextLayout(SLP(L" "), pFormat, FLT_MAX, FLT_MAX, &layout));
	Check(ApplyRunStyle(graphics.DWrite(), layout, style, 0, range, true));
	if(style.fontResource >= 0)
	{
		Check(UseFont(content, graphics, layout, style.fontResource, range));
	}
	if(CssAuto != style.lineHeight.unit)
	{
		Check(SetLineHeight(layout, ResolveCssLength(style.lineHeight, style.fontSize, style.fontSize)));
	}
	Check(ReadInlineLine(layout, false, line));

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::MeasureTextWidth (const CTritonTextContent& content, const CTritonGraphics& graphics,
	IDWriteTextFormat* pFormat, const TritonTextBlock& block, IntrinsicWidth& width, FLOAT* pInlineAdvance)
{
	HRESULT hr;
	TStackRef<IDWriteTextLayout> srLayout;
	DWRITE_TEXT_METRICS metrics;
	const TritonComputedStyle& style = content.GetElement(block.iElement).style;
	Check(CreateTextLayout(content, graphics, pFormat, block, FLT_MAX, &srLayout));
	// Measure at x=0. Centering or right-aligning in an unbounded layout
	// can put both ends of a line at the same floating-point coordinate.
	Check(srLayout->SetTextAlignment(style.rtl ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING));
	Check(srLayout->GetMetrics(&metrics));
	width.preferred = metrics.widthIncludingTrailingWhitespace;
	width.minimum = width.preferred;
	if(CssNowrap != style.whiteSpace && CssPre != style.whiteSpace)
	{
		Check(srLayout->DetermineMinWidth(&width.minimum));
	}
	if(pInlineAdvance)
	{
		if(metrics.lineCount <= 1)
		{
			width.preferred += *pInlineAdvance;
			*pInlineAdvance = width.preferred;
		}
		else
		{
			// Only the first line shares space with a preceding image or inline box.
			// Carry the final line forward for any following inline content.
			TArray<DWRITE_CLUSTER_METRICS> clusters;
			UINT count = 0;
			FLOAT advance = *pInlineAdvance;
			Check(clusters.Resize(block.cchText));
			Check(srLayout->GetClusterMetrics(&clusters[0], block.cchText, &count));
			for(UINT i = 0; i < count; i++)
			{
				if(clusters[i].isNewline)
				{
					width.preferred = max(width.preferred, advance);
					advance = 0.0f;
				}
				else
				{
					advance += clusters[i].width;
				}
			}
			*pInlineAdvance = advance;
		}
	}

Cleanup:
	return hr;
}

bool CTritonDisplayList::ShouldTrimTrailingBreak (const CTritonTextContent& content, const TritonTextBlock& block, sysint next)
{
	if(!block.cchText || !block.cStyles || L'\n' != content.GetText()[block.ichText + block.cchText - 1])
	{
		return false;
	}
	const TritonTextSpan& last = content.GetStyles()[block.iFirstStyle + block.cStyles - 1];
	if(GUMBO_TAG_BR != content.GetElement(last.iElement).tag)
	{
		return false;
	}
	// A terminal BR ends the current line. Following in-flow content supplies
	// the next row. At the end of the document the trailing row can host a caret.
	const TArray<TritonFlowItem>& flow = content.GetFlow();
	while(next < flow.Length())
	{
		const TritonFlowItem& item = flow[next];
		if(TritonFlowItem::End != item.kind)
		{
			if(TritonFlowItem::Text == item.kind)
			{
				return true;
			}
			const TritonComputedStyle& style = content.GetFlowStyle(item);
			if(CssFloatNone == style.floatSide && CssAbsolute != style.position && CssFixed != style.position)
			{
				return true;
			}
		}
		next = item.iAfter;
	}
	return false;
}

HRESULT CTritonDisplayList::ArrangeText (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* pFormat,
	const TritonTextBlock& block, const Column& column, FLOAT& y, bool fTrimSpacer)
{
	HRESULT hr;
	TStackRef<IDWriteTextLayout> srLayout;
	TritonTextBlock text = block;
	const TritonStyledElement& element = content.GetElement(block.iElement);
	bool outsideMarker = CssHorizontal == element.style.writingMode && block.markerLength;
	if(outsideMarker)
	{
		text.ichText += block.markerLength;
		text.cchText -= block.markerLength;
	}
	if(text.cchText)
	{
		Check(CreateTextLayout(content, graphics, pFormat, text, column.width, &srLayout));
	}
	if(outsideMarker)
	{
		TritonTextBlock marker = block;
		TStackRef<IDWriteTextLayout> markerLayout;
		DWRITE_TEXT_METRICS metrics;
		Column outside = column;
		FLOAT markerY = y;
		marker.cchText = block.markerLength;
		Check(CreateTextLayout(content, graphics, pFormat, marker, 4096.0f, &markerLayout, true));
		Check(markerLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
		Check(markerLayout->GetMetrics(&metrics));
		outside.width = max(0.01f, metrics.widthIncludingTrailingWhitespace);
		outside.x = element.style.rtl ? column.x + column.width : column.x - outside.width;
		Check(markerLayout->SetMaxWidth(outside.width));
		if(srLayout)
		{
			DWRITE_LINE_METRICS first;
			DWRITE_LINE_METRICS markerLine;
			Check(ReadInlineLine(srLayout, false, first));
			Check(ReadInlineLine(markerLayout, false, markerLine));
			markerY += first.baseline - markerLine.baseline;
		}
		// Preserve projected marker offsets for selection, while starting each text line inside the list indent.
		Check(AppendTextPaint(content, marker, outside, markerLayout, markerY, block.ichText));
		if(!srLayout)
		{
			y = markerY;
		}
	}
	if(srLayout)
	{
		hr = AppendTextPaint(content, text, column, srLayout, y, block.ichText, NULL, fTrimSpacer);
	}
	else
	{
		hr = S_OK;
	}

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::AppendTextPaint (const CTritonTextContent& content, const TritonTextBlock& block, const Column& column,
	IDWriteTextLayout* pLayout, FLOAT& y, UINT blockStart, const DWRITE_LINE_METRICS* pContinuedLine, bool fTrimSpacer)
{
	HRESULT hr;
	const TritonComputedStyle& style = content.GetElement(block.iElement).style;
	const TArray<TritonTextSpan>& spans = content.GetStyles();
	sysint iFirstColor = m_aColors.Length();
	DWRITE_TEXT_METRICS metrics;
	Check(pLayout->GetMetrics(&metrics));
	FLOAT height = pContinuedLine ? pContinuedLine->height : metrics.height;
	UINT trimmedBreak = pContinuedLine ? pContinuedLine->newlineLength : 0;
	if(fTrimSpacer && metrics.lineCount > 1)
	{
		DWRITE_LINE_METRICS last;
		Check(ReadInlineLine(pLayout, true, last));
		if(!last.length)
		{
			height -= last.height;
			trimmedBreak = 1; // A BR contributes one projected LF.
		}
	}
	for(sysint i = 0; i < block.cStyles; i++)
	{
		const TritonTextSpan& span = spans[block.iFirstStyle + i];
		UINT first = max(span.ichText, block.ichText);
		UINT last = min(span.ichText + span.cchText, block.ichText + block.cchText);
		if(first >= last)
		{
			continue;
		}
		DWRITE_TEXT_RANGE range = {first - block.ichText, last - first};
		const TritonComputedStyle& run = content.GetSpanStyle(span);
		FLOAT shift = CssHorizontal == style.writingMode ? ScriptBaselineShift(run) : 0.0f;
		if(run.color != style.color || shift)
		{
			TritonTextColor color = {range, run.color, shift};
			Check(m_aColors.Append(color));
		}
		for(sysint iElement = span.iElement; iElement >= 0;)
		{
			const TritonStyledElement& element = content.GetElement(iElement);
			if(CssInline != element.style.display)
			{
				break;
			}
			if(element.style.background & 0xff)
			{
				Check(PaintInlineBackground(pLayout, range, column.x, y, element.style.background));
				break;
			}
			iElement = element.iParent;
		}
	}
	{
		FLOAT width = max(column.width, metrics.left + metrics.widthIncludingTrailingWhitespace);
		TextFragment text = {pLayout, block.ichText, block.cchText, column.x, y, width, height,
			style.color, iFirstColor, m_aColors.Length() - iFirstColor, {-FLT_MAX, -FLT_MAX, FLT_MAX, FLT_MAX}};
		text.iElement = block.iElement;
		text.blockStart = UINT_MAX == blockStart ? block.ichText : blockStart;
		text.trimmedBreak = trimmedBreak;
		text.fContinuesBlock = NULL != pContinuedLine;
		PaintItem item = {PaintItem::Text, {0}, 0, m_aText.Length()};
		Check(m_aPaint.Append(item));
		Check(m_aText.Append(text));
		pLayout->AddRef();
	}
	y += height;
	hr = S_OK;

Cleanup:
	return hr;
}

struct AdjoiningMargins
{
	FLOAT positive;
	FLOAT negative;

	VOID Include (FLOAT margin)
	{
		positive = max(positive, margin);
		negative = min(negative, margin);
	}

	FLOAT Size () const
	{
		return positive + negative;
	}

	VOID Clear ()
	{
		positive = 0.0f;
		negative = 0.0f;
	}
};

HRESULT CTritonDisplayList::ArrangeFlow (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* pFormat,
	const Column& column, const TritonComputedStyle& parent, sysint& index, FLOAT& y, sysint limit)
{
	HRESULT hr = S_OK;
	const TArray<TritonFlowItem>& flow = content.GetFlow();
	const sysint endFlow = limit < 0 ? flow.Length() : limit;
	TArray<FloatBox> floats;
	Column flowColumn = column;
	if(!flowColumn.pFloats)
	{
		flowColumn.pFloats = &floats;
	}
	AdjoiningMargins margins = {0};
	while(index < endFlow && TritonFlowItem::End != flow[index].kind)
	{
		const TritonFlowItem& item = flow[index];
		if(IsInlineItem(content, item))
		{
			bool fAtomic = false;
			sysint end = index;
			while(end < endFlow && IsInlineItem(content, flow[end]))
			{
				fAtomic |= TritonFlowItem::Text != flow[end].kind;
				end = flow[end].iAfter;
			}
			if(fAtomic || flowColumn.pFloats->Length())
			{
				y += margins.Size();
				margins.Clear();
				Check(ArrangeInlineFlow(content, graphics, pFormat, flowColumn, parent, index, end, y));
				continue;
			}
		}
		if(TritonFlowItem::Text == item.kind)
		{
			y += margins.Size();
			margins.Clear();
			const TritonTextBlock& block = content.GetBlocks()[item.index];
			Check(ArrangeText(content, graphics, pFormat, block, column, y, ShouldTrimTrailingBreak(content, block, item.iAfter)));
			index++;
		}
		else
		{
			const TritonComputedStyle& style = content.GetFlowStyle(item);
			if(CssAbsolute == style.position || CssFixed == style.position)
			{
				Positioning* pPositioning = PositioningFor(column, style.position);
				PositionedBox queued = {index, y + margins.Size(), column.x};
				CheckIf(!pPositioning, E_UNEXPECTED);
				Check(pPositioning->boxes.Append(queued));
				index = item.iAfter;
				continue;
			}
			if(CssFloatNone != style.clearSides)
			{
				for(sysint i = 0; i < flowColumn.pFloats->Length(); i++)
				{
					const FloatBox& box = (*flowColumn.pFloats)[i];
					if(style.clearSides & box.side)
					{
						y = max(y, box.rect.bottom);
					}
				}
			}
			if(CssFloatNone != style.floatSide)
			{
				Check(ArrangeFloat(content, graphics, pFormat, flowColumn, index, y + margins.Size()));
				continue;
			}
			margins.Include(ResolveCssLength(style.margin[CssTop], column.width, 0.0f));
			FLOAT top = y + margins.Size();
			FLOAT bottom = top;
			sysint iFlow = index;
			sysint iFirstText = m_aText.Length();
			PositionedLayer layer = {m_aPaint.Length(), 0, iFlow, style.zIndex};
			sysint firstLayer = column.pPositioning ? column.pPositioning->layers.Length() : 0;
			Check(ArrangeFlowBox(content, graphics, pFormat, flowColumn, index, bottom));
			layer.end = m_aPaint.Length();
			if(CssRelative == style.position)
			{
				FLOAT dx;
				FLOAT dy;
				RelativeOffset(style, column, &dx, &dy);
				OffsetPaint(layer.first, layer.end, iFirstText, m_aText.Length(), dx, dy);
			}
			if(column.pPositioning && (CssRelative == style.position || style.affine.active || style.opacity < 1.0f))
			{
				Check(RecordPositionedLayer(*column.pPositioning, layer, firstLayer));
			}
			// An empty block without vertical extent or a new formatting context
			// leaves the margins on both sides in the same collapsing group.
			bool fAdjoining = top == bottom && TritonFlowItem::Begin == item.kind && index == iFlow + 2 &&
				CssBlock == style.display && CssVisibleOverflow == style.overflowX && CssFloatNone == style.clearSides &&
				CssHorizontal == style.writingMode && item.index != 0 && item.index != content.GetBodyIndex();
			if(!fAdjoining)
			{
				y = bottom;
				margins.Clear();
			}
			margins.Include(ResolveCssLength(style.margin[CssBottom], column.width, 0.0f));
		}
	}
	y += margins.Size();
	for(sysint i = 0; i < floats.Length(); i++)
	{
		y = max(y, floats[i].rect.bottom);
	}

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::ArrangeFlowBox (const CTritonTextContent& content, const CTritonGraphics& graphics,
	IDWriteTextFormat* pFormat, const Column& column, sysint& index, FLOAT& y)
{
	HRESULT hr;
	const TritonFlowItem& item = content.GetFlow()[index];
	const TritonComputedStyle& style = content.GetFlowStyle(item);
	bool fOpacity = style.opacity < 1.0f;
	sysint iFirstText = m_aText.Length();
	if(fOpacity)
	{
		PaintItem group = {PaintItem::BeginOpacity, {0}, 0, 0, false, style.opacity};
		Check(m_aPaint.Append(group));
	}
	sysint iFirstPaint = m_aPaint.Length();
	if(TritonFlowItem::Begin == item.kind && IsCssTable(style.display))
	{
		Check(ArrangeTable(content, graphics, pFormat, column, index, y));
		if(S_FALSE == hr)
		{
			Check(ArrangeBox(content, graphics, pFormat, column, index, y));
		}
	}
	else
	{
		Check(ArrangeBox(content, graphics, pFormat, column, index, y));
	}
	if(iFirstPaint < m_aPaint.Length() && style.affine.active)
	{
		const D2D1_RECT_F& box = m_aPaint[iFirstPaint].rect;
		FLOAT width = box.right - box.left;
		FLOAT height = box.bottom - box.top;
		FLOAT centerX = box.left + ResolveCssLength(style.transformOrigin[0], width, width * 0.5f);
		FLOAT centerY = box.top + ResolveCssLength(style.transformOrigin[1], height, height * 0.5f);
		const FLOAT* m = style.affine.m;
		FLOAT x = m[4] + width * style.affine.relative[TritonCssAffine::Width][0] + height * style.affine.relative[TritonCssAffine::Height][0];
		FLOAT y = m[5] + width * style.affine.relative[TritonCssAffine::Width][1] + height * style.affine.relative[TritonCssAffine::Height][1];
		D2D1::Matrix3x2F local(m[0], m[1], m[2], m[3], x + centerX - (m[0] * centerX + m[2] * centerY),
			y + centerY - (m[1] * centerX + m[3] * centerY));
		for(sysint i = iFirstPaint; i < m_aPaint.Length(); i++)
		{
			PaintItem& paint = m_aPaint[i];
			paint.affine = paint.fAffine ? *D2D1::Matrix3x2F::ReinterpretBaseType(&paint.affine) * local : local;
			paint.fAffine = true;
		}
		for(sysint i = iFirstText; i < m_aText.Length(); i++)
		{
			TextFragment& text = m_aText[i];
			text.affine = text.fAffine ? *D2D1::Matrix3x2F::ReinterpretBaseType(&text.affine) * local : local;
			text.fAffine = true;
		}
	}
	if(fOpacity)
	{
		PaintItem group = {PaintItem::EndOpacity, {0}, 0, 0};
		Check(m_aPaint.Append(group));
	}

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::ArrangeBox (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* pFormat,
	const Column& column, sysint& index, FLOAT& y)
{
	HRESULT hr;
	const TritonFlowItem& box = content.GetFlow()[index++];
	const TritonComputedStyle& style = content.GetFlowStyle(box);
	Positioning positioning;
	Column child = {};
	bool fRule = TritonFlowItem::Rule == box.kind;
	bool fImage = TritonFlowItem::Image == box.kind;
	bool fControl = TritonFlowItem::NativeWindow == box.kind;
	FLOAT border[4];
	FLOAT inset[4];
	for(UINT i = 0; i < 4; i++)
	{
		border[i] = CssUsedBorderWidth(style, i);
		inset[i] = border[i] + ResolveCssLength(style.padding[i], column.width, 0.0f);
	}
	FLOAT marginLeft = ResolveCssLength(style.margin[CssLeftSide], column.width, 0.0f);
	FLOAT marginRight = ResolveCssLength(style.margin[CssRightSide], column.width, 0.0f);
	FLOAT extraWidth = inset[CssLeftSide] + inset[CssRightSide];
	FLOAT autoWidth = max(0.0f, column.width - marginLeft - marginRight - extraWidth);
	if(column.outerLimit > 0.0f)
	{
		autoWidth = max(0.0f, column.outerLimit - marginLeft - marginRight - extraWidth);
	}
	FLOAT width = ResolveCssLength(style.width, column.width, autoWidth);
	if(style.width.unit >= CssMinContentSize && !column.pFlexSize && TritonFlowItem::Begin == box.kind)
	{
		FLOAT outer;
		Check(MeasureBoxWidth(content, graphics, pFormat, column, index - 1, column.width, &outer));
		width = max(0.0f, outer - marginLeft - marginRight - extraWidth);
	}
	if(style.borderBox && CssAuto != style.width.unit && style.width.unit < CssMinContentSize)
	{
		width = max(0.0f, width - extraWidth);
	}
	width = ConstrainCssSize(width, style.minWidth, style.maxWidth, column.width, style.borderBox ? extraWidth : 0.0f);
	FLOAT height = CssPercent == style.height.unit && column.height < 0.0f ? -1.0f :
		ResolveCssLength(style.height, column.height, -1.0f);
	if(height >= 0.0f && style.borderBox)
	{
		height = max(0.0f, height - inset[CssTop] - inset[CssBottom]);
	}
	if(column.pOuterHeight)
	{
		FLOAT margins = ResolveCssLength(style.margin[CssTop], column.width, 0.0f) +
			ResolveCssLength(style.margin[CssBottom], column.width, 0.0f);
		height = max(0.0f, *column.pOuterHeight - margins - inset[CssTop] - inset[CssBottom]);
	}
	if(fImage || fControl)
	{
		D2D1_SIZE_F size = ReplacedSize(content, content.GetElement(box.index), column);
		width = size.width;
		height = size.height;
	}
	if(column.fContentHeight && !fImage && !fControl)
	{
		height = -1.0f;
	}
	if(column.pFlexSize)
	{
		const D2D1_SIZE_F& size = *column.pFlexSize;
		if(size.width >= 0.0f)
		{
			width = max(0.0f, size.width - extraWidth);
		}
		if(size.height >= 0.0f)
		{
			height = max(0.0f, size.height - inset[CssTop] - inset[CssBottom]);
		}
		if(fImage && (size.width < 0.0f || size.height < 0.0f))
		{
			const TritonResource& image = content.Image(content.GetElement(box.index).iImage);
			if(size.width >= 0.0f && (CssAuto == style.height.unit || (CssPercent == style.height.unit && column.height < 0.0f)))
			{
				height = width * image.height / image.width;
			}
			else if(size.height >= 0.0f && CssAuto == style.width.unit)
			{
				width = height * image.width / image.height;
			}
		}
	}
	if(IsCssItemContainer(style.display) && height >= 0.0f && (!column.pFlexSize || column.pFlexSize->height < 0.0f))
	{
		height = ConstrainCssSize(height, style.minHeight, style.maxHeight, column.height,
			style.borderBox ? inset[CssTop] + inset[CssBottom] : 0.0f);
	}
	// Resolve auto margins from the final border box. Even width:auto
	// can leave space when max-width limits the content.
	if(CssAuto == style.margin[CssLeftSide].unit && column.outerLimit <= 0.0f && !column.pFlexSize)
	{
		FLOAT remainder = max(0.0f, column.width - width - extraWidth - marginRight);
		marginLeft = CssAuto == style.margin[CssRightSide].unit ? remainder / 2.0f : remainder;
	}
	FLOAT x = column.x + marginLeft;
	FLOAT rRight = x + width + extraWidth;
	FLOAT top = y;
	FLOAT rContentY = y + inset[CssTop];
	child.x = x + inset[CssLeftSide];
	child.width = width;
	child.height = column.fIndefiniteFlexHeight ? -1.0f : height;
	child.pFloats = column.pFloats;
	child.pPositioning = column.pPositioning;
	if(box.index == content.GetBodyIndex() && !content.GetTextLength())
	{
		FLOAT lineHeight = max(1.0f, ResolveCssLength(style.lineHeight, style.fontSize, style.fontSize * 1.2f));
		FLOAT caretX = child.x;
		if(CssCenter == style.textAlign)
		{
			caretX += width * 0.5f;
		}
		else if(CssRight == style.textAlign || (style.rtl && CssLeft != style.textAlign))
		{
			caretX += max(0.0f, width - 1.0f);
		}
		m_emptyCaret = D2D1::RectF(caretX, rContentY, caretX + 1.0f, rContentY + lineHeight);
	}
	bool fPositioned = CssStatic != style.position || style.affine.active;
	sysint iPaint = m_aPaint.Length();
	sysint iFirstText = m_aText.Length();
	DWORD background = style.background;
	if(box.index == 0 || (box.index == content.GetBodyIndex() && !(content.GetElement(0).style.background & 0xff)))
	{
		background = 0;
	}
	const bool scrolls = CssScreen == content.GetMedia() && CssVisibleOverflow != style.overflowX && box.index > 0 &&
		TritonFlowItem::Begin == box.kind && box.index != content.GetBodyIndex();
	bool fClip = CssHiddenOverflow == style.overflowX || CssHiddenOverflow == style.overflowY || scrolls;
	const sysint fieldIndex = fControl ? content.GetElement(box.index).iField : -1;
	Check(BeginBoxPaint(style, background, fClip, true, box.index,
		fieldIndex >= 0 && content.Forms()->Control(fieldIndex).IsWindowless() && style.borderRadius.value > 0.0f));
	if(fClip || column.pFlexSize || IsCssItemContainer(style.display) || CssInlineBlock == style.display || CssFloatNone != style.floatSide ||
		CssAbsolute == style.position || CssFixed == style.position)
	{
		child.pFloats = NULL;
	}
	if(fPositioned)
	{
		positioning.firstPaint = m_aPaint.Length();
		positioning.parent = column.pPositioning;
		positioning.containsFixed = style.affine.active;
		child.pPositioning = &positioning;
	}
	const sysint firstLayer = child.pPositioning ? child.pPositioning->layers.Length() : 0;
	if(fImage)
	{
		sysint image = content.GetElement(box.index).iImage;
		PaintItem paint = {PaintItem::Image, {child.x, rContentY, child.x + width, rContentY + height},
			image < -1 ? style.color : 0x000000ff, image};
		paint.hitElement = box.index + 1;
		if(image >= 0 && TritonResource::NoFailure != content.Image(image).imageFailure)
		{
			Check(PrepareImageNotice(content, graphics.DWrite(), paint));
		}
		Check(m_aPaint.Append(paint));
	}
	else if(fControl)
	{
		const TritonStyledElement& element = content.GetElement(box.index);
		bool fFrame = element.iFrame >= 0;
		PaintItem paint = {fFrame ? PaintItem::InlineFrame : PaintItem::FormControl,
			{child.x, rContentY, child.x + width, rContentY + height}, 0, fFrame ? element.iFrame : element.iField};
		paint.hitElement = box.index + 1;
		if(!fFrame)
		{
			const TritonFormControl& field = content.Forms()->Control(element.iField);
			if(field.IsSimple())
			{
				Check(PrepareControlText(content, graphics, field, style, width, height, paint.controlText));
			}
			else if(field.IsText())
			{
				Check(PrepareFormText(content, graphics, field, style,
					field.IsNumber() && !style.appearanceNone ? max(1.0f, width - 17.0f) : width, height, paint.controlText));
			}
			else if(field.IsPicker())
			{
				Check(PreparePickerLabels(content, graphics, field, paint));
			}
		}
		Check(m_aPaint.Append(paint));
	}
	else if(!fRule)
	{
		const TArray<TritonFlowItem>& flow = content.GetFlow();
		if(IsCssGrid(style.display))
		{
			Check(ArrangeGrid(content, graphics, pFormat, child, style, index, rContentY));
		}
		else if(CssHorizontal != style.writingMode && !IsCssFlex(style.display) && index + 2 == box.iAfter &&
			TritonFlowItem::Text == flow[index].kind && TritonFlowItem::End == flow[index + 1].kind)
		{
			TStackRef<IDWriteTextLayout> layout;
			const TritonTextBlock& block = content.GetBlocks()[flow[index].index];
			FLOAT extent = height > 0.0f ? height : max(style.fontSize, width);
			Check(CreateTextLayout(content, graphics, pFormat, block, width, &layout, false, extent));
			Check(AppendTextPaint(content, block, child, layout, rContentY));
			index++;
		}
		else if(CssHorizontal != style.writingMode && !IsCssFlex(style.display))
		{
			Check(ArrangeVerticalFlow(content, graphics, pFormat, child, style, index, rContentY));
		}
		else if(IsCssFlex(style.display))
		{
			FLOAT insetHeight = style.borderBox ? inset[CssTop] + inset[CssBottom] : 0.0f;
			FLOAT minimum = column.fContentHeight ? 0.0f : ConstrainCssSize(0.0f, style.minHeight, style.maxHeight, column.height, insetHeight);
			FLOAT maximum = column.fContentHeight ? FLT_MAX : ConstrainCssSize(FLT_MAX, style.minHeight, style.maxHeight, column.height, insetHeight);
			Check(ArrangeFlex(content, graphics, pFormat, child, style, index, rContentY, minimum, maximum));
		}
		else
		{
			Check(ArrangeFlow(content, graphics, pFormat, child, style, index, rContentY));
		}
		index++;
	}
	else if(height < 0.0f && !border[CssTop] && !border[CssBottom])
	{
		height = 1.0f;
		m_aPaint[iPaint].color = style.background ? style.background : style.color;
	}
	FLOAT usedHeight = height < 0.0f ? rContentY - top - inset[CssTop] : height;
	if(!column.fContentHeight && (!column.pFlexSize || column.pFlexSize->height < 0.0f))
	{
		usedHeight = ConstrainCssSize(usedHeight, style.minHeight, style.maxHeight, column.height,
			style.borderBox ? inset[CssTop] + inset[CssBottom] : 0.0f);
	}
	y = top + inset[CssTop] + usedHeight + inset[CssBottom];
	bool fShareLayers = fPositioned && column.pPositioning && !column.pFlexSize && !style.affine.active &&
		style.opacity >= 1.0f && CssFixed != style.position && !style.fExplicitZIndex;
	if(fPositioned)
	{
		positioning.rect = D2D1::RectF(x + border[CssLeftSide], top + border[CssTop], rRight - border[CssRightSide], y - border[CssBottom]);
		Check(ArrangePositioned(content, graphics, pFormat, positioning, false, !fShareLayers));
	}
	if(scrolls)
	{
		Check(ArrangeScrollBox(content, box.index, iPaint + 5, iFirstText,
			D2D1::RectF(x + border[CssLeftSide], top + border[CssTop], rRight - border[CssRightSide], y - border[CssBottom]),
			rContentY + inset[CssBottom] - border[CssBottom]));
	}
	SetBoxPaint(iPaint, iFirstText, m_aText.Length(), D2D1::RectF(x, top, rRight, y), border, fClip, column.width);
	// A static scroller shares its parent's positioning scope. Keep the
	// scroll clip on layers hoisted from this box, without capturing earlier
	// siblings or changing the containing block for absolute descendants.
	if(((fShareLayers && fClip) || (scrolls && !fPositioned)) && child.pPositioning &&
		child.pPositioning->layers.Length() > firstLayer)
	{
		const PaintItem clip = m_aPaint[iPaint + 5];
		Check(ClipPositionedLayers(*child.pPositioning, firstLayer, clip));
	}
	if(fShareLayers)
	{
		for(sysint i = 0; i < positioning.layers.Length(); i++)
		{
			Check(column.pPositioning->layers.Append(positioning.layers[i]));
		}
	}
	if(fClip)
	{
		Check(EndClip());
	}

Cleanup:
	return hr;
}

struct TritonCaptionRun
{
	const TritonComputedStyle* style;
	DWRITE_TEXT_RANGE range;
	UINT decorations;
};

static HRESULT CollectCaptionRuns (const CTritonTextContent& content, const GumboNode* node, sysint element,
	sysint& next, CMemoryStream& caption, bool& space, UINT decorations, TArray<TritonCaptionRun>& runs)
{
	HRESULT hr = S_OK;
	if(GUMBO_NODE_ELEMENT == node->type || GUMBO_NODE_TEMPLATE == node->type)
	{
		const TritonStyledElement& entry = content.GetElement(next);
		CheckIf(entry.node != node, E_UNEXPECTED);
		element = next++;
		if(CssNone == entry.style.display || GUMBO_NODE_TEMPLATE == node->type ||
			GUMBO_TAG_SCRIPT == entry.tag || GUMBO_TAG_STYLE == entry.tag)
		{
			next = entry.iAfter;
			goto Cleanup;
		}
		if(GUMBO_TAG_BR == entry.tag)
		{
			space = caption.DataRemaining() != 0;
		}
		decorations |= entry.style.underline ? 1 : 0;
		decorations |= entry.style.strike ? 2 : 0;
		const GumboVector& children = node->v.element.children;
		for(UINT i = 0; i < children.length; i++)
		{
			Check(CollectCaptionRuns(content, static_cast<const GumboNode*>(children.data[i]), element, next, caption, space,
				decorations, runs));
		}
	}
	else if(GUMBO_NODE_TEXT == node->type || GUMBO_NODE_WHITESPACE == node->type || GUMBO_NODE_CDATA == node->type)
	{
		CStackBSTR text;
		const UINT start = caption.TDataRemaining<WCHAR>();
		const TritonComputedStyle& style = content.GetElement(element).style;
		if(!style.fVisibilityHidden)
		{
			Check(TritonUtf8ToBstr(node->v.text.text, TStrLenChecked(node->v.text.text), &text));
			for(UINT i = 0, length = text.Length(); i < length; i++)
			{
				WCHAR ch = text[i];
				if(L' ' == ch || L'\t' == ch || L'\r' == ch || L'\n' == ch || L'\f' == ch)
				{
					space = caption.DataRemaining() != 0;
				}
				else
				{
					ULONG written;
					if(space)
					{
						Check(caption.TWrite(L" ", 1, &written));
						space = false;
					}
					Check(caption.TWrite(&ch, 1, &written));
				}
			}
			UINT length = caption.TDataRemaining<WCHAR>() - start;
			if(length)
			{
				TritonCaptionRun run = {&style, {start, length}, decorations};
				Check(runs.Append(run));
			}
		}
	}

Cleanup:
	return hr;
}

FLOAT TritonChoiceRowHeight (const TritonComputedStyle& style)
{
	return max(16.0f, ResolveCssLength(style.lineHeight, style.fontSize, style.fontSize * 1.25f) + 4.0f);
}

sysint TritonVisibleChoiceRows (FLOAT height, FLOAT rowHeight)
{
	// Subtracting laid-out coordinates can round an integral row count down.
	return max(1, static_cast<sysint>((height + 0.01f) / rowHeight));
}

bool MoveTritonDate (SYSTEMTIME& date, INT months, INT days)
{
	SYSTEMTIME next = date;
	FILETIME file = {};
	next.wDay = 1;
	const INT month = (date.wYear - 1601) * 12 + date.wMonth - 1 + months;
	if(month < 0 || month >= (10000 - 1601) * 12)
	{
		return false;
	}
	next.wYear = static_cast<WORD>(1601 + month / 12);
	next.wMonth = static_cast<WORD>(1 + month % 12);
	for(next.wDay = date.wDay; next.wDay && !SystemTimeToFileTime(&next, &file); --next.wDay)
	{
	}
	if(!next.wDay)
	{
		return false;
	}
	const LONGLONG day = 864000000000LL;
	ULARGE_INTEGER ticks;
	ticks.LowPart = file.dwLowDateTime;
	ticks.HighPart = file.dwHighDateTime;
	const LONGLONG moved = static_cast<LONGLONG>(ticks.QuadPart) + days * day;
	if(moved < 0)
	{
		return false;
	}
	ticks.QuadPart = moved;
	file.dwLowDateTime = ticks.LowPart;
	file.dwHighDateTime = ticks.HighPart;
	if(!FileTimeToSystemTime(&file, &next) || next.wYear > 9999)
	{
		return false;
	}
	date = next;
	return true;
}

bool TritonDateValue (const SYSTEMTIME& date, CStackBSTR& value)
{
	WCHAR text[16];
	const INT length = GetDateFormatW(LOCALE_INVARIANT, 0, &date, L"yyyy-MM-dd", text, ARRAYSIZE(text));
	if(!length)
	{
		return false;
	}
	value.Attach(SysAllocStringLen(text, length - 1));
	return value != NULL;
}

D2D1_RECT_F TritonCalendarCell (const D2D1_RECT_F& rect, sysint cell)
{
	const FLOAT width = (rect.right - rect.left) / 7.0f;
	const FLOAT height = (rect.bottom - rect.top) / 9.0f;
	if(cell < 3)
	{
		const FLOAT left = 1 == cell ? rect.right - width : (2 == cell ? rect.left + width : rect.left);
		return D2D1::RectF(left, rect.top, 2 == cell ? rect.right - width : left + width, rect.top + height);
	}
	if(cell >= 52)
	{
		const FLOAT center = (rect.left + rect.right) * 0.5f;
		return D2D1::RectF(52 == cell ? rect.left : center, rect.bottom - height, 52 == cell ? center : rect.right, rect.bottom);
	}
	const FLOAT left = rect.left + ((cell - 3) % 7) * width;
	const FLOAT top = rect.top + (1 + (cell - 3) / 7) * height;
	return D2D1::RectF(left, top, left + width, top + height);
}

bool TritonCalendarDate (const SYSTEMTIME& month, sysint cell, SYSTEMTIME& date)
{
	date = month;
	date.wDay = 1;
	return cell >= 10 && cell < 52 && MoveTritonDate(date, 0, 0) &&
		MoveTritonDate(date, 0, static_cast<INT>(cell - 10) - date.wDayOfWeek);
}

static HRESULT MakePickerLabel (IDWriteFactory* write, const TritonComputedStyle& style, PCWSTR text, UINT length,
	FLOAT width, FLOAT height, bool center, bool heading, IDWriteTextLayout** result)
{
	HRESULT hr;
	TStackRef<IDWriteTextFormat> format;
	CheckIfIgnore(!length || width <= 0.0f || height <= 0.0f, S_FALSE);
	Check(write->CreateTextFormat(style.fontFamily, NULL, static_cast<DWRITE_FONT_WEIGHT>(heading ? 700 : style.fontWeight),
		style.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
		style.fontSize, L"", &format));
	Check(format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
	Check(format->SetTextAlignment(center ? DWRITE_TEXT_ALIGNMENT_CENTER : TextAlignment(style)));
	Check(format->SetReadingDirection(style.rtl ? DWRITE_READING_DIRECTION_RIGHT_TO_LEFT : DWRITE_READING_DIRECTION_LEFT_TO_RIGHT));
	Check(format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER));
	Check(write->CreateTextLayout(text, length, format, width, height, result));

Cleanup:
	return hr;
}

static PCWSTR PickerLabel (const TritonFormControl& field, sysint option, UINT& length)
{
	BSTR text = field.value;
	if(TritonFormControl::Select == field.kind)
	{
		text = option >= 0 ? static_cast<BSTR>(field.choices[option]->label) : NULL;
	}
	if(TritonFormControl::Date == field.kind && !SysStringLen(text))
	{
		length = StaticLength(L"yyyy-mm-dd");
		return L"yyyy-mm-dd";
	}
	length = SysStringLen(text);
	return text;
}

static const TritonComputedStyle& PickerChoiceStyle (const CTritonTextContent& content, const TritonFormOption& option,
	const TritonComputedStyle& style)
{
	return option.element >= 0 ? content.GetElement(option.element).style : style;
}

HRESULT CTritonDisplayList::PrepareImageNotice (const CTritonTextContent& content, IDWriteFactory* write, PaintItem& item)
{
	HRESULT hr;
	TStackRef<IDWriteTextFormat> format;
	TStackRef<IDWriteTextLayout> layout;
	const FLOAT width = item.rect.right - item.rect.left;
	const FLOAT height = item.rect.bottom - item.rect.top;
	const TritonResource& image = content.Image(item.index);
	const TritonResource::ImageFailure reason = content.Resources()->ImageFailure(item.index);
	PCWSTR label;
	UINT length;
	WCHAR buffer[96];
	CheckIfIgnore(width <= 0.0f || height <= 0.0f, S_FALSE);
	if(TritonResource::AutomaticLimit == reason && content.AllowsImageRetry())
	{
		if(image.expectedBytes)
		{
			const ULONG tenths = (image.expectedBytes * 10 + 524288) / 1048576;
			length = wsprintfW(buffer, L"Image exceeds 16 MiB\nShow image (%u.%u MiB)", tenths / 10, tenths % 10);
			label = buffer;
		}
		else
		{
			label = L"Image exceeds 16 MiB\nShow image";
			length = StaticLength(L"Image exceeds 16 MiB\nShow image");
		}
	}
	else if(TritonResource::DocumentLimit == reason || TritonResource::PixelLimit == reason)
	{
		label = L"Image not displayed\nDocument image budget exceeded";
		length = StaticLength(L"Image not displayed\nDocument image budget exceeded");
	}
	else if(TritonResource::DimensionLimit == reason)
	{
		label = L"Image not displayed\nWidth or height exceeds 8,192 px";
		length = StaticLength(L"Image not displayed\nWidth or height exceeds 8,192 px");
	}
	else if(TritonResource::FileLimit == reason)
	{
		label = L"Image not displayed\nFile exceeds 32 MiB";
		length = StaticLength(L"Image not displayed\nFile exceeds 32 MiB");
	}
	else
	{
		label = L"Image exceeds 16 MiB\nOpen in Normal mode to load";
		length = StaticLength(L"Image exceeds 16 MiB\nOpen in Normal mode to load");
	}
	Check(write->CreateTextFormat(L"Segoe UI", NULL, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
		DWRITE_FONT_STRETCH_NORMAL, 13.0f, L"", &format));
	Check(format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER));
	Check(format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER));
	Check(write->CreateTextLayout(label, length, format, width, height, &layout));
	{
		ControlText notice = {layout, 0, 0};
		Check(m_aControlText.Append(notice));
		layout.Detach();
		item.controlText = m_aControlText.Length();
	}

Cleanup:
	return hr;
}

VOID CTritonDisplayList::ReplayImageNotice (ITritonRenderSink& sink, const PaintItem& item) const
{
	const bool action = m_srContent->AllowsImageRetry() &&
		TritonResource::AutomaticLimit == m_srContent->Resources()->ImageFailure(item.index);
	const TritonPointerState& pointer = m_srContent->PointerState();
	const bool focus = action && pointer.focused && pointer.focused == m_srContent->GetElement(item.hitElement - 1).editId;
	const DWORD ink = action ? 0x094985ff : 0x41464cff;
	const FLOAT border = focus ? 3.0f : 1.0f;
	const D2D1_RECT_F& box = item.rect;
	sink.FillBox(box, focus ? ink : (action ? 0x628cc2ff : 0x979da4ff));
	if(box.right - box.left > 2 * border && box.bottom - box.top > 2 * border)
	{
		sink.FillBox(D2D1::RectF(box.left + border, box.top + border, box.right - border, box.bottom - border),
			action ? 0xecf5ffff : 0xf4f5f6ff);
	}
	sink.PushClip(box);
	sink.DrawTextFragment(box.left, box.top, m_aControlText[item.controlText - 1].layout, ink, NULL, 0);
	sink.PopClip();
}

HRESULT CTritonDisplayList::PrepareFileLabels (const CTritonTextContent& content, const CTritonGraphics& graphics,
	const TritonFormControl& field, PaintItem& item)
{
	HRESULT hr;
	TStackRef<IDWriteTextLayout> button;
	TStackRef<IDWriteTextLayout> file;
	DWRITE_TEXT_METRICS metrics = {};
	UINT length;
	const TritonComputedStyle& style = content.GetElement(field.element).style;
	const TritonComputedStyle& selector = content.FileSelectorStyle(field.element);
	const FLOAT width = item.rect.right - item.rect.left;
	const FLOAT height = item.rect.bottom - item.rect.top;
	const FLOAT padding = max(0.0f, ResolveCssLength(selector.padding[CssLeftSide], width, 0.0f)) +
		max(0.0f, ResolveCssLength(selector.padding[CssRightSide], width, 0.0f)) +
		CssUsedBorderWidth(selector, CssLeftSide) + CssUsedBorderWidth(selector, CssRightSide);
	CheckIfIgnore(width <= 0.0f || height <= 0.0f, S_FALSE);
	if(CssNone != selector.display)
	{
		Check(MakePickerLabel(graphics.DWrite(), selector, SLP(L"Choose File..."), width, height, true, false, &button));
		Check(button->GetMetrics(&metrics));
		item.fileButtonWidth = min(width, ConstrainCssSize(ResolveCssLength(selector.width, width,
			metrics.width + padding), selector.minWidth, selector.maxWidth, width, 0.0f));
		Check(button->SetMaxWidth(max(1.0f, item.fileButtonWidth)));
		if(selector.fontResource >= 0)
		{
			const DWRITE_TEXT_RANGE range = {0, StaticLength(L"Choose File...")};
			Check(UseFont(content, graphics, button, selector.fontResource, range));
		}
	}
	PCWSTR label = field.FileDisplayName(length);
	if(!length)
	{
		label = L"No file chosen";
		length = StaticLength(L"No file chosen");
	}
	Check(MakePickerLabel(graphics.DWrite(), style, label, length, width - item.fileButtonWidth - 6.0f,
		height, false, false, &file));
	item.controlText = m_aControlText.Length() + 1;
	{
		const ControlText labels[] = {{button, 0, 0}, {file, 0, 0}};
		Check(m_aControlText.Append(labels[0]));
		button.Detach();
		Check(m_aControlText.Append(labels[1]));
		file.Detach();
	}

Cleanup:
	return hr;
}

VOID CTritonDisplayList::ReplayFilePicker (ITritonRenderSink& sink, const PaintItem& item, const TritonFormControl& field) const
{
	if(!item.controlText)
	{
		return;
	}
	const TritonComputedStyle& style = m_srContent->GetElement(field.element).style;
	const TritonComputedStyle& selector = m_srContent->FileSelectorStyle(field.element);
	const D2D1_RECT_F& box = item.rect;
	D2D1_RECT_F button = box;
	if(style.rtl)
	{
		button.left = box.right - item.fileButtonWidth;
	}
	else
	{
		button.right = box.left + item.fileButtonWidth;
	}
	sink.PushClip(box);
	IDWriteTextLayout* buttonLayout = m_aControlText[item.controlText - 1].layout;
	IDWriteTextLayout* filename = m_aControlText[item.controlText].layout;
	if(buttonLayout && button.right > button.left)
	{
		const FLOAT radius = ResolveCssLength(selector.borderRadius, button.bottom - button.top, 0.0f);
		sink.PushRoundedClip(button, radius);
		sink.FillBox(button, selector.background);
		const FLOAT top = CssUsedBorderWidth(selector, CssTop);
		const FLOAT bottom = CssUsedBorderWidth(selector, CssBottom);
		const FLOAT left = CssUsedBorderWidth(selector, CssLeftSide);
		const FLOAT right = CssUsedBorderWidth(selector, CssRightSide);
		sink.FillBox(D2D1::RectF(button.left, button.top, button.right, button.top + top), selector.borderColor[CssTop]);
		sink.FillBox(D2D1::RectF(button.left, button.bottom - bottom, button.right, button.bottom), selector.borderColor[CssBottom]);
		sink.FillBox(D2D1::RectF(button.left, button.top, button.left + left, button.bottom), selector.borderColor[CssLeftSide]);
		sink.FillBox(D2D1::RectF(button.right - right, button.top, button.right, button.bottom), selector.borderColor[CssRightSide]);
		sink.DrawTextFragment(button.left, button.top, buttonLayout, selector.color, NULL, 0);
		sink.PopRoundedClip();
	}
	if(filename)
	{
		sink.DrawTextFragment(style.rtl ? box.left : button.right + 6.0f, box.top, filename, style.color, NULL, 0);
	}
	sink.PopClip();
}

HRESULT CTritonDisplayList::PreparePickerLabels (const CTritonTextContent& content, const CTritonGraphics& graphics,
	const TritonFormControl& field, PaintItem& item)
{
	HRESULT hr = S_OK;
	if(TritonFormControl::File == field.kind)
	{
		return PrepareFileLabels(content, graphics, field, item);
	}
	const TritonComputedStyle& style = content.GetElement(field.element).style;
	const FLOAT width = item.rect.right - item.rect.left;
	const FLOAT height = item.rect.bottom - item.rect.top;
	const FLOAT rowHeight = TritonChoiceRowHeight(style);
	const sysint start = field.IsListBox() ? field.FirstChoiceRow(TritonVisibleChoiceRows(height, rowHeight)) : 0;
	item.pickerFirstRow = start;
	item.pickerRows = field.IsListBox() ? min(field.choiceRows.Length() - start,
		static_cast<sysint>(ceil(max(0.0f, height - 0.01f) / rowHeight))) : 1;
	item.controlText = m_aControlText.Length() + 1;
	for(sysint row = 0; row < item.pickerRows; ++row)
	{
		const sysint option = field.IsListBox() ? field.choiceRows[start + row] : field.SelectedOption();
		const bool heading = field.IsListBox() && option < 0;
		const sysint index = heading ? -option - 1 : option;
		const TritonFormOption* choice = index >= 0 ? field.choices[index] : NULL;
		const TritonComputedStyle& labelStyle = choice ? PickerChoiceStyle(content, *choice, style) : style;
		TStackRef<IDWriteTextLayout> layout;
		UINT length = 0;
		PCWSTR text = PickerLabel(field, index, length);
		if(heading)
		{
			text = choice->group;
			length = SysStringLen(choice->group);
		}
		const FLOAT inset = field.IsListBox() ? (choice->grouped && !heading ? 12.0f : 4.0f) :
			(style.appearanceNone ? 3.0f : 21.0f);
		Check(MakePickerLabel(graphics.DWrite(), labelStyle, text, length, width - inset - 4.0f,
			field.IsListBox() ? rowHeight : height, false, heading, &layout));
		ControlText prepared = {layout, 0, 0};
		Check(m_aControlText.Append(prepared));
		layout.Detach();
	}
	if(!item.pickerRows)
	{
		item.controlText = 0;
	}

Cleanup:
	return hr;
}

static DWORD PickerSystemColor (INT index)
{
	const COLORREF color = GetSysColor(index);
	return (static_cast<DWORD>(GetRValue(color)) << 24) | (static_cast<DWORD>(GetGValue(color)) << 16) |
		(static_cast<DWORD>(GetBValue(color)) << 8) | 0xff;
}

static VOID PaintPickerChevron (ITritonRenderSink& sink, FLOAT x, FLOAT y, DWORD ink, bool up)
{
	for(INT i = -3; i <= 3; ++i)
	{
		const FLOAT top = y + (up ? 3 - abs(i) : abs(i));
		sink.FillBox(D2D1::RectF(x + i, top, x + i + 1.0f, top + 1.0f), ink);
	}
}

VOID CTritonDisplayList::ReplayPickerControl (ITritonRenderSink& sink, const PaintItem& item, const TritonFormControl& field,
	bool interactive) const
{
	if(TritonFormControl::File == field.kind)
	{
		ReplayFilePicker(sink, item, field);
		return;
	}
	const D2D1_RECT_F& rect = item.rect;
	const TritonComputedStyle& style = m_srContent->GetElement(field.element).style;
	const FLOAT rowHeight = TritonChoiceRowHeight(style);
	const bool list = field.IsListBox();
	sink.PushClip(rect);
	for(sysint i = 0; i < item.pickerRows; ++i)
	{
		const sysint option = list ? field.choiceRows[item.pickerFirstRow + i] : field.SelectedOption();
		const bool heading = list && option < 0;
		const sysint index = heading ? -option - 1 : option;
		const TritonFormOption* choice = index >= 0 ? field.choices[index] : NULL;
		const TritonComputedStyle& label = choice ? PickerChoiceStyle(*m_srContent, *choice, style) : style;
		const bool selected = list && !heading && choice->fSelected;
		const bool disabled = field.fDisabled || (choice && choice->fDisabled);
		const FLOAT top = list ? rect.top + i * rowHeight : rect.top;
		const D2D1_RECT_F row = D2D1::RectF(rect.left, top, rect.right, list ? top + rowHeight : rect.bottom);
		DWORD ink = disabled ? PickerSystemColor(COLOR_GRAYTEXT) : label.color;
		if(selected)
		{
			sink.FillBox(row, PickerSystemColor(COLOR_HIGHLIGHT));
			ink = PickerSystemColor(COLOR_HIGHLIGHTTEXT);
		}
		else if(list && (label.background & 0xff))
		{
			sink.FillBox(row, label.background);
		}
		const ControlText& text = m_aControlText[item.controlText + i - 1];
		if(text.layout)
		{
			const FLOAT inset = list && choice->grouped && !heading ? 12.0f : 4.0f;
			const FLOAT x = rect.left + (style.rtl && !list && !style.appearanceNone ?
				21.0f : inset);
			sink.DrawTextFragment(x, top, text.layout, ink, NULL, 0);
		}
		if(interactive && list && !heading && option == field.choiceCursor &&
			ink)
		{
			sink.FillBox(D2D1::RectF(row.left, row.bottom - 1.0f, row.right, row.bottom), ink);
		}
	}
	if(!style.appearanceNone && !list)
	{
		const FLOAT x = style.rtl ? rect.left + 9.0f : rect.right - 10.0f;
		const FLOAT y = (rect.top + rect.bottom) * 0.5f - 1.0f;
		PaintPickerChevron(sink, x, y, style.color, false);
	}
	if(interactive && list && field.choiceRows.Length() > item.pickerRows && item.pickerRows > 0)
	{
		const FLOAT span = rect.bottom - rect.top;
		const FLOAT top = rect.top + span * item.pickerFirstRow / field.choiceRows.Length();
		const FLOAT thumb = max(6.0f, span * item.pickerRows / field.choiceRows.Length());
		const FLOAT x = style.rtl ? rect.left : rect.right - 3.0f;
		sink.FillBox(D2D1::RectF(x, top, x + 3.0f, min(rect.bottom, top + thumb)), PickerSystemColor(COLOR_GRAYTEXT));
	}
	sink.PopClip();
}

static VOID PaintPickerLabel (ITritonRenderSink& sink, IDWriteFactory* write, const TritonComputedStyle& style,
	const D2D1_RECT_F& rect, PCWSTR text, UINT length, DWORD ink, bool center, bool heading, FLOAT inset)
{
	TStackRef<IDWriteTextLayout> layout;
	if(S_OK == MakePickerLabel(write, style, text, length, rect.right - rect.left - inset - 3.0f,
		rect.bottom - rect.top, center, heading, &layout))
	{
		sink.DrawTextFragment(rect.left + inset, rect.top, layout, ink, NULL, 0);
	}
}

VOID CTritonDisplayList::ReplayPickerView (ITritonRenderSink& sink, IDWriteFactory* write, const TritonPickerView& view) const
{
	const TritonFormControl& field = m_srContent->Forms()->Control(view.field);
	const TritonComputedStyle& style = m_srContent->GetElement(field.element).style;
	const DWORD background = (style.background & 0xff) ? style.background : PickerSystemColor(COLOR_WINDOW);
	const DWORD edge = PickerSystemColor(COLOR_GRAYTEXT);
	const DWORD highlight = PickerSystemColor(COLOR_HIGHLIGHT);
	const DWORD highlighted = PickerSystemColor(COLOR_HIGHLIGHTTEXT);
	const D2D1_RECT_F& rect = view.rect;
	sink.FillBox(D2D1::RectF(rect.left - 1.0f, rect.top - 1.0f, rect.right + 1.0f, rect.bottom + 1.0f), edge);
	sink.FillBox(rect, background);
	sink.PushClip(rect);
	if(TritonFormControl::Select == field.kind)
	{
		for(sysint i = 0; i < view.visible && view.first + i < field.choiceRows.Length(); ++i)
		{
			const sysint option = field.choiceRows[view.first + i];
			const bool heading = option < 0;
			const TritonFormOption& choice = *field.choices[heading ? -option - 1 : option];
			const TritonComputedStyle& label = PickerChoiceStyle(*m_srContent, choice, style);
			const FLOAT top = rect.top + i * view.rowHeight;
			const D2D1_RECT_F row = D2D1::RectF(rect.left, top, rect.right, top + view.rowHeight);
			const bool hot = !heading && !choice.fDisabled && (view.hot >= 0 ? view.hot == i : option == view.cursor);
			if(hot)
			{
				sink.FillBox(row, highlight);
			}
			else if(label.background & 0xff)
			{
				sink.FillBox(row, label.background);
			}
			PaintPickerLabel(sink, write, label, row, heading ? static_cast<BSTR>(choice.group) : static_cast<BSTR>(choice.label),
				heading ? SysStringLen(choice.group) : SysStringLen(choice.label), hot ? highlighted : (choice.fDisabled ? edge : label.color),
				false, heading, !heading && choice.grouped ? 12.0f : 4.0f);
		}
		if(field.choiceRows.Length() > view.visible)
		{
			const FLOAT span = rect.bottom - rect.top;
			const FLOAT top = rect.top + span * view.first / field.choiceRows.Length();
			const FLOAT thumb = max(6.0f, span * view.visible / field.choiceRows.Length());
			sink.FillBox(D2D1::RectF(rect.right - 3.0f, top, rect.right, min(rect.bottom, top + thumb)), edge);
		}
	}
	else
	{
		for(sysint cell = 0; cell < 54; ++cell)
		{
			WCHAR label[96];
			INT count = 0;
			bool enabled = true;
			bool cursor = false;
			bool strong = cell < 10;
			SYSTEMTIME date;
			CStackBSTR value;
			if(TritonCalendarDate(view.date, cell, date))
			{
				count = GetDateFormatW(LOCALE_INVARIANT, 0, &date, L"d", label, ARRAYSIZE(label));
				enabled = TritonDateValue(date, value) && field.ValidDate(value);
				cursor = date.wMonth == view.date.wMonth && date.wDay == view.date.wDay;
				strong = value && field.value && 0 == lstrcmpW(value, field.value);
			}
			else if(2 == cell)
			{
				count = GetDateFormatW(LOCALE_USER_DEFAULT, 0, &view.date, L"MMMM yyyy", label, ARRAYSIZE(label));
			}
			else if(cell >= 3 && cell <= 9)
			{
				ZeroMemory(&date, sizeof(date));
				date.wYear = 2024;
				date.wMonth = 1;
				date.wDay = static_cast<WORD>(cell + 4);
				count = GetDateFormatW(LOCALE_USER_DEFAULT, 0, &date, L"ddd", label, ARRAYSIZE(label));
			}
			else if(cell < 2 || cell >= 52)
			{
				PCWSTR command = 0 == cell ? L" 39" : (1 == cell ? L" 3a" : (52 == cell ? L"Clear" : L"Today"));
				if(53 == cell)
				{
					GetLocalTime(&date);
					enabled = TritonDateValue(date, value) && field.ValidDate(value);
				}
				else if(52 == cell)
				{
					enabled = !field.fRequired;
				}
				lstrcpyW(label, command);
				count = cell < 2 ? 2 : 6;
			}
			if(count > 1)
			{
				const bool hot = enabled && (view.hot == cell || cursor);
				const D2D1_RECT_F row = TritonCalendarCell(rect, cell);
				if(hot)
				{
					sink.FillBox(row, highlight);
				}
				PaintPickerLabel(sink, write, style, row, label, count - 1, hot ? highlighted : (enabled ? style.color : edge),
					true, strong, 2.0f);
			}
		}
	}
	sink.PopClip();
}

HRESULT CTritonDisplayList::PrepareControlText (const CTritonTextContent& content, const CTritonGraphics& graphics,
	const TritonFormControl& field, const TritonComputedStyle& style, FLOAT width, FLOAT height, sysint& index)
{
	HRESULT hr = S_OK;
	TStackRef<IDWriteTextFormat> format;
	TStackRef<IDWriteTextLayout> layout;
	CMemoryStream caption;
	TArray<TritonCaptionRun> runs;
	ControlText paint = {NULL, m_aColors.Length(), 0};
	const bool choice = field.IsChoice();
	PCWSTR label = choice ? L"\x2713" : field.ButtonCaption();
	UINT length = choice ? 1 : SysStringLen(field.ButtonCaption());
	FLOAT fontSize = choice ? max(1.0f, min(width, height) * 0.9f) : style.fontSize;
	index = 0;
	CheckIfIgnore((choice && (TritonFormControl::Radio == field.kind || style.appearanceNone)) ||
		width <= 0.0f || height <= 0.0f, S_FALSE);
	if(field.fCaptionFromMarkup)
	{
		sysint next = field.element;
		bool space = false;
		Check(CollectCaptionRuns(content, content.GetElement(field.element).node, next, next, caption, space, 0, runs));
		label = caption.TGetReadPtr<WCHAR>();
		length = caption.TDataRemaining<WCHAR>();
	}
	CheckIfIgnore(!length, S_FALSE);
	Check(graphics.DWrite()->CreateTextFormat(choice ? L"Segoe UI Symbol" : style.fontFamily, NULL,
		static_cast<DWRITE_FONT_WEIGHT>(choice ? 700 : style.fontWeight), style.italic && !choice ?
		DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, fontSize, L"", &format));
	Check(format->SetTextAlignment(choice ? DWRITE_TEXT_ALIGNMENT_CENTER : TextAlignment(style)));
	Check(format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER));
	Check(format->SetReadingDirection(style.rtl && !choice ? DWRITE_READING_DIRECTION_RIGHT_TO_LEFT : DWRITE_READING_DIRECTION_LEFT_TO_RIGHT));
	Check(graphics.DWrite()->CreateTextLayout(label, length, format, width, height, &layout));
	if(!choice && style.fontResource >= 0)
	{
		const DWRITE_TEXT_RANGE range = {0, length};
		Check(UseFont(content, graphics, layout, style.fontResource, range));
	}
	for(sysint i = 0; i < runs.Length(); i++)
	{
		const TritonCaptionRun& run = runs[i];
		Check(ApplyRunStyle(graphics.DWrite(), layout, *run.style, run.decorations, run.range, true));
		if(run.style->fontResource >= 0)
		{
			Check(UseFont(content, graphics, layout, run.style->fontResource, run.range));
		}
		if(run.style->color != style.color)
		{
			TritonTextColor color = {run.range, run.style->color, 0.0f};
			Check(m_aColors.Append(color));
		}
	}
	paint.layout = layout;
	paint.colors = static_cast<UINT>(m_aColors.Length() - paint.firstColor);
	Check(m_aControlText.Append(paint));
	layout.Detach();
	index = m_aControlText.Length();

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::PrepareFormText (const CTritonTextContent& content, const CTritonGraphics& graphics,
	const TritonFormControl& field, const TritonComputedStyle& style, FLOAT width, FLOAT height, sysint& index)
{
	HRESULT hr;
	TStackRef<IDWriteTextLayout> layout;
	index = 0;
	const TritonComputedStyle& textStyle = !SysStringLen(field.value) && SysStringLen(field.placeholder) ?
		content.FormPlaceholderStyle(field.element) : style;
	Check(CreateFormTextLayout(content, graphics, field, textStyle, width, height, NULL, &layout));
	if(layout)
	{
		ControlText prepared = {layout, 0, 0};
		Check(m_aControlText.Append(prepared));
		layout.Detach();
		index = m_aControlText.Length();
	}

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::CreateFormTextLayout (const CTritonTextContent& content, const CTritonGraphics& graphics,
	const TritonFormControl& field, const TritonComputedStyle& style, FLOAT width, FLOAT height, BSTR overrideText, IDWriteTextLayout** result)
{
	HRESULT hr;
	TStackRef<IDWriteTextFormat> format;
	TStackRef<IDWriteTextLayout> layout;
	TStackRef<IDWriteTextLayout2> layout2;
	CStackBSTR password;
	const bool multiline = TritonFormControl::TextArea == field.kind;
	const bool empty = !overrideText && !SysStringLen(field.value);
	BSTR text = overrideText ? overrideText : empty ? static_cast<BSTR>(field.placeholder) : static_cast<BSTR>(field.value);
	UINT length = SysStringLen(text);
	*result = NULL;
	CheckIfIgnore(width <= 0.0f || height <= 0.0f, S_FALSE);
	if(!empty && TritonFormControl::Password == field.kind)
	{
		password.Attach(SysAllocStringLen(NULL, length));
		CheckAlloc(password);
		for(UINT i = 0; i < length; i++)
		{
			password[i] = L'\x2022';
		}
		text = password;
	}
	Check(graphics.DWrite()->CreateTextFormat(style.fontFamily, NULL, static_cast<DWRITE_FONT_WEIGHT>(style.fontWeight),
		style.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, style.fontSize, L"", &format));
	Check(format->SetTextAlignment(TextAlignment(style)));
	Check(format->SetReadingDirection(style.rtl ? DWRITE_READING_DIRECTION_RIGHT_TO_LEFT : DWRITE_READING_DIRECTION_LEFT_TO_RIGHT));
	Check(format->SetParagraphAlignment(multiline ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR : DWRITE_PARAGRAPH_ALIGNMENT_CENTER));
	Check(format->SetWordWrapping(multiline ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP));
	Check(graphics.DWrite()->CreateTextLayout(text ? text : L"", length, format, width, multiline ? FLT_MAX : height, &layout));
	Check(layout.QueryInterface(&layout2));
	Check(layout2->SetFontFallback(graphics.FontFallback()));
	if(style.fontResource >= 0 && length)
	{
		const DWRITE_TEXT_RANGE range = {0, length};
		Check(UseFont(content, graphics, layout, style.fontResource, range));
	}
	if(multiline && CssAuto != style.lineHeight.unit)
	{
		Check(SetLineHeight(layout, ResolveCssLength(style.lineHeight, style.fontSize, style.fontSize)));
	}
	*result = layout.Detach();

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::BeginBoxPaint (const TritonComputedStyle& style, DWORD background, bool fClip, bool fDrawBorder,
	sysint element, bool fRoundBorder)
{
	HRESULT hr;
	PaintItem fill = {PaintItem::Fill, {0}, background, 0};
	fill.hitElement = max(static_cast<sysint>(0), element + 1);
	if(style.backgroundCount || style.borderRadius.value > 0.0f || style.fShadow || CssBackgroundBorderBox != style.backgroundColorClip ||
		(CssBorderNone != style.outlineStyle && CssBorderHidden != style.outlineStyle && style.outlineWidth > 0.0f))
	{
		fill.kind = PaintItem::Background;
		fill.index = m_aBackgroundStyles.Length();
		BackgroundPaint paint = {&style};
		Check(m_aBackgroundStyles.Append(paint));
	}
	Check(m_aPaint.Append(fill));
	fill.hitElement = 0;
	fill.kind = PaintItem::Border;
	fill.fRoundBorder = fRoundBorder;
	for(UINT i = 0; i < 4; i++)
	{
		fill.color = fDrawBorder ? style.borderColor[i] : 0;
		fill.index = 4 * style.borderStyle[i] + i;
		Check(m_aPaint.Append(fill));
	}
	if(fClip)
	{
		PaintItem clip = {PaintItem::BeginClip, {0}, 0, 0};
		Check(m_aPaint.Append(clip));
	}

Cleanup:
	return hr;
}

VOID CTritonDisplayList::SetBoxPaint (sysint iPaint, sysint iFirstText, sysint iLastText, const D2D1_RECT_F& rect,
	const FLOAT* border, bool fClip, FLOAT containingWidth)
{
	m_aPaint[iPaint].rect = rect;
	if(PaintItem::Background == m_aPaint[iPaint].kind)
	{
		BackgroundPaint& paint = m_aBackgroundStyles[m_aPaint[iPaint].index];
		for(UINT i = 0; i < 4; i++)
		{
			paint.paddingBox[i] = border[i];
			paint.contentBox[i] = border[i] + ResolveCssLength(paint.pStyle->padding[i], containingWidth, 0.0f);
		}
	}
	PaintItem& top = m_aPaint[iPaint + 1];
	if(PaintItem::Background == m_aPaint[iPaint].kind && (top.color & 0xff) && CssBorderSolid == top.index / 4 &&
		border[CssTop] > 0.0f)
	{
		const TritonComputedStyle& style = *m_aBackgroundStyles[m_aPaint[iPaint].index].pStyle;
		const FLOAT size = min(rect.right - rect.left, rect.bottom - rect.top);
		const FLOAT radius = min(size * 0.5f, ResolveCssLength(style.borderRadius, size, 0.0f));
		bool uniform = radius > 0.0f;
		for(UINT side = 1; uniform && side < 4; ++side)
		{
			const PaintItem& edge = m_aPaint[iPaint + 1 + side];
			uniform = border[side] == border[CssTop] && edge.color == top.color && CssBorderSolid == edge.index / 4;
		}
		if(uniform)
		{
			top.kind = PaintItem::RoundedBorder;
			top.strokeWidth = border[CssTop];
			top.cornerRadius = radius;
			for(UINT side = 2; side <= 4; ++side)
			{
				m_aPaint[iPaint + side].color = 0;
			}
		}
	}
	top.rect = PaintItem::RoundedBorder == top.kind ? rect : D2D1::RectF(rect.left, rect.top, rect.right, rect.top + border[CssTop]);
	m_aPaint[iPaint + 2].rect = D2D1::RectF(rect.right - border[CssRightSide], rect.top, rect.right, rect.bottom);
	m_aPaint[iPaint + 3].rect = D2D1::RectF(rect.left, rect.bottom - border[CssBottom], rect.right, rect.bottom);
	m_aPaint[iPaint + 4].rect = D2D1::RectF(rect.left, rect.top, rect.left + border[CssLeftSide], rect.bottom);
	if(fClip)
	{
		D2D1_RECT_F clip = D2D1::RectF(rect.left + border[CssLeftSide], rect.top + border[CssTop],
			rect.right - border[CssRightSide], rect.bottom - border[CssBottom]);
		m_aPaint[iPaint + 5].rect = clip;
		for(sysint i = iFirstText; i < iLastText; i++)
		{
			D2D1_RECT_F& rc = m_aText[i].clip;
			rc.left = max(rc.left, clip.left);
			rc.top = max(rc.top, clip.top);
			rc.right = min(rc.right, clip.right);
			rc.bottom = min(rc.bottom, clip.bottom);
		}
	}
}

HRESULT CTritonDisplayList::EndClip ()
{
	PaintItem item = {PaintItem::EndClip, {0}, 0, 0};
	return m_aPaint.Append(item);
}

VOID CTritonDisplayList::ShiftPaint (sysint iFirstPaint, sysint iLastPaint, sysint iFirstText, sysint iLastText, FLOAT dy)
{
	OffsetPaint(iFirstPaint, iLastPaint, iFirstText, iLastText, 0.0f, dy);
}

VOID CTritonDisplayList::OffsetPaint (sysint iFirstPaint, sysint iLastPaint, sysint iFirstText, sysint iLastText, FLOAT dx, FLOAT dy)
{
	for(sysint i = iFirstPaint; i < iLastPaint; i++)
	{
		m_aPaint[i].rect.left += dx;
		m_aPaint[i].rect.right += dx;
		m_aPaint[i].rect.top += dy;
		m_aPaint[i].rect.bottom += dy;
		if(m_aPaint[i].fAffine)
		{
			D2D1_MATRIX_3X2_F& matrix = m_aPaint[i].affine;
			matrix._31 += dx - (dx * matrix._11 + dy * matrix._21);
			matrix._32 += dy - (dx * matrix._12 + dy * matrix._22);
		}
	}
	for(sysint i = iFirstText; i < iLastText; i++)
	{
		m_aText[i].x += dx;
		m_aText[i].y += dy;
		m_aText[i].clip.left += dx;
		m_aText[i].clip.right += dx;
		m_aText[i].clip.top += dy;
		m_aText[i].clip.bottom += dy;
		if(m_aText[i].fAffine)
		{
			D2D1_MATRIX_3X2_F& matrix = m_aText[i].affine;
			matrix._31 += dx - (dx * matrix._11 + dy * matrix._21);
			matrix._32 += dy - (dx * matrix._12 + dy * matrix._22);
		}
	}
}

HRESULT CTritonDisplayList::Arrange (const CTritonTextContent* pContent, const CTritonGraphics& graphics, const TritonLayoutContext& context)
{
	HRESULT hr;
	TStackRef<IDWriteTextFormat> srFormat;
	Positioning root;
	Positioning fixed;
	TArray<FlexMeasurements> flexMeasurements;
	WCHAR wzLocale[LOCALE_NAME_MAX_LENGTH];
	Column column = {context.rPadding, max(0.01f, context.rWidth - 2.0f * context.rPadding),
		context.rHeight < 0.0f ? -1.0f : max(0.0f, context.rHeight - 2.0f * context.rPadding)};
	FLOAT y = context.rPadding;
	FLOAT viewHeight = context.rViewportHeight > 0.0f ? context.rViewportHeight : max(0.0f, context.rHeight);
	sysint i = 0;
	DWORD background = pContent->GetElement(0).style.background;
	if(!(background & 0xff) && pContent->GetBodyIndex() >= 0)
	{
		background = pContent->GetElement(pContent->GetBodyIndex()).style.background;
	}
	m_background = background;
	root.rect = D2D1::RectF(column.x, y, column.x + column.width, y + viewHeight);
	root.firstPaint = 0;
	fixed.rect = root.rect;
	m_pFixed = &fixed;
	m_pFlexMeasurements = &flexMeasurements;
	column.pPositioning = &root;
	if(!GetUserDefaultLocaleName(wzLocale, ARRAYSIZE(wzLocale)))
	{
		CopyMemory(wzLocale, L"en-US", sizeof(L"en-US"));
	}
	Check(graphics.DWrite()->CreateTextFormat(L"Segoe UI", NULL, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
		DWRITE_FONT_STRETCH_NORMAL, 16.0f, wzLocale, &srFormat));
	Check(ArrangeFlow(*pContent, graphics, srFormat, column, pContent->GetElement(0).style, i, y, pContent->NormalFlowEnd()));
	Check(ArrangePositioned(*pContent, graphics, srFormat, root, false));
	fixed.firstPaint = m_aPaint.Length();
	Check(ArrangePositioned(*pContent, graphics, srFormat, fixed, true));
	Check(ArrangeTopLayer(*pContent, graphics, srFormat, fixed.rect));
	for(i = 0; i < m_aPaint.Length(); i++)
	{
		if(PaintItem::Text == m_aPaint[i].kind)
		{
			Check(m_aTextOrder.Append(m_aPaint[i].index));
		}
	}
	for(i = 0; i < m_aText.Length(); i++)
	{
		const TextFragment& text = m_aText[i];
		if(!text.fFixed)
		{
			y = max(y, min(text.y + text.rHeight, text.clip.bottom));
		}
	}
	m_rHeight = y + context.rPadding;
	hr = S_OK;

Cleanup:
	m_pFixed = NULL;
	m_pFlexMeasurements = NULL;
	return hr;
}

static DWORD ShadeBorder (DWORD color, bool fLight)
{
	DWORD shade = color & 0xff;
	for(UINT shift = 8; shift <= 24; shift += 8)
	{
		DWORD component = (color >> shift) & 0xff;
		component = fLight ? component + (255 - component) / 3 : component * 2 / 3;
		shade |= component << shift;
	}
	return shade;
}

static D2D1_RECT_F BorderRect (bool fVertical, FLOAT alongStart, FLOAT alongEnd, FLOAT acrossStart, FLOAT acrossEnd)
{
	return fVertical ? D2D1::RectF(acrossStart, alongStart, acrossEnd, alongEnd) :
		D2D1::RectF(alongStart, acrossStart, alongEnd, acrossEnd);
}

static VOID ReplayBorder (ITritonRenderSink& sink, const D2D1_RECT_F& rect, DWORD color, TritonCssBorder style, UINT side,
	FLOAT rTop, FLOAT rBottom, FLOAT rRight)
{
	bool fVertical = CssLeftSide == side || CssRightSide == side;
	FLOAT start = fVertical ? rect.top : rect.left;
	FLOAT end = fVertical ? rect.bottom : rect.right;
	FLOAT first = fVertical ? rect.left : rect.top;
	FLOAT last = fVertical ? rect.right : rect.bottom;
	FLOAT width = last - first;
	if(CssBorderDashed == style || CssBorderDotted == style)
	{
		bool fDot = CssBorderDotted == style;
		FLOAT mark = fDot ? width : width * 3.0f;
		FLOAT period = mark + max(width, 1.0f);
		FLOAT visibleStart = max(start, fVertical ? rTop : 0.0f);
		FLOAT visibleEnd = min(end, fVertical ? rBottom : rRight);
		FLOAT i = start + floorf((visibleStart - start) / period) * period;
		for(; i < visibleEnd; i += period)
		{
			D2D1_RECT_F segment = BorderRect(fVertical, i, min(end, i + mark), first, last);
			if(fDot)
			{
				sink.FillDot(segment, color);
			}
			else
			{
				sink.FillBox(segment, color);
			}
			if(i + period <= i)
			{
				break;
			}
		}
	}
	else if(CssBorderDouble == style)
	{
		FLOAT stroke = width / 3.0f;
		sink.FillBox(BorderRect(fVertical, start, end, first, first + stroke), color);
		sink.FillBox(BorderRect(fVertical, start, end, last - stroke, last), color);
	}
	else if(CssBorderGroove == style || CssBorderRidge == style || CssBorderInset == style || CssBorderOutset == style)
	{
		bool fLight = (CssTop == side || CssLeftSide == side) == (CssBorderRidge == style || CssBorderOutset == style);
		if(CssBorderGroove == style || CssBorderRidge == style)
		{
			FLOAT middle = first + width * 0.5f;
			sink.FillBox(BorderRect(fVertical, start, end, first, middle), ShadeBorder(color, fLight));
			sink.FillBox(BorderRect(fVertical, start, end, middle, last), ShadeBorder(color, !fLight));
		}
		else
		{
			sink.FillBox(rect, ShadeBorder(color, fLight));
		}
	}
	else if(CssBorderSolid == style)
	{
		sink.FillBox(rect, color);
	}
}

VOID CTritonDisplayList::ReplayImage (ITritonRenderSink& sink, const D2D1_RECT_F& rect, const TritonResource& image, DWORD color)
{
	if(image.srSvg)
	{
		sink.DrawSvg(rect, *static_cast<CTritonSvg*>(image.srSvg), color);
	}
	else if(image.srImage)
	{
		sink.DrawImage(rect, image.srImage);
	}
}

VOID CTritonDisplayList::ReplaySimpleForm (ITritonRenderSink& sink, const PaintItem& item, const TritonFormControl& field) const
{
	const TritonComputedStyle& style = m_srContent->GetElement(field.element).style;
	const D2D1_RECT_F& rect = item.rect;
	if(field.IsChoice())
	{
		if(style.appearanceNone || (!field.fChecked && !field.fIndeterminate))
		{
			return;
		}
		const FLOAT size = min(rect.right - rect.left, rect.bottom - rect.top);
		const FLOAT x = (rect.left + rect.right) * 0.5f;
		const FLOAT y = (rect.top + rect.bottom) * 0.5f;
		DWORD ink = field.fDisabled ? style.color : style.accentColor;
		if(field.fIndeterminate)
		{
			sink.FillBox(D2D1::RectF(x - size * 0.28f, y - size * 0.08f, x + size * 0.28f, y + size * 0.08f), ink);
		}
		else if(TritonFormControl::Radio == field.kind)
		{
			const FLOAT radius = size * 0.27f;
			sink.FillDot(D2D1::RectF(x - radius, y - radius, x + radius, y + radius), ink);
		}
		else if(item.controlText)
		{
			sink.DrawTextFragment(rect.left, rect.top, m_aControlText[item.controlText - 1].layout, ink, NULL, 0);
		}
	}
	else if(item.controlText)
	{
		sink.PushClip(rect);
		const ControlText& text = m_aControlText[item.controlText - 1];
		sink.DrawTextFragment(rect.left, rect.top, text.layout, style.color, text.colors ? &m_aColors[text.firstColor] : NULL, text.colors);
		sink.PopClip();
	}
}

static bool FormCaretMetrics (IDWriteTextLayout* layout, UINT offset, bool trailing, FLOAT& x, FLOAT& y,
	DWRITE_HIT_TEST_METRICS& hit)
{
	return SUCCEEDED(layout->HitTestTextPosition(offset && trailing ? offset - 1 : offset, offset && trailing, &x, &y, &hit));
}

static VOID ReplayFormTextRange (ITritonRenderSink& sink, IDWriteTextLayout* layout, UINT first, UINT count, FLOAT x, FLOAT y,
	bool spelling, DWORD color = 0)
{
	TArray<DWRITE_HIT_TEST_METRICS> boxes;
	UINT needed = 0;
	layout->HitTestTextRange(first, count, x, y, NULL, 0, &needed);
	if(needed && SUCCEEDED(boxes.Resize(needed)) &&
		SUCCEEDED(layout->HitTestTextRange(first, count, x, y, &boxes[0], needed, &needed)))
	{
		for(UINT i = 0; i < needed; i++)
		{
			const DWRITE_HIT_TEST_METRICS& box = boxes[i];
			const D2D1_RECT_F geometry = D2D1::RectF(box.left, box.top, box.left + max(1.0f, box.width), box.top + box.height);
			if(spelling)
			{
				sink.DrawSpellingMark(geometry, CssHorizontal);
			}
			else
			{
				sink.FillBox(geometry, color);
			}
		}
	}
}

static VOID InsetNumberText (const TritonFormControl& field, const TritonComputedStyle& style, D2D1_RECT_F& rect)
{
	if(field.IsNumber() && !style.appearanceNone && rect.right - rect.left >= 17.0f)
	{
		if(style.rtl)
		{
			rect.left += 17.0f;
		}
		else
		{
			rect.right -= 17.0f;
		}
	}
}

VOID CTritonDisplayList::ReplayFormText (ITritonRenderSink& sink, const PaintItem& item, const TritonFormControl& field,
	const TritonSelectionGeometry* selection) const
{
	if(!item.controlText)
	{
		return;
	}
	const TritonComputedStyle& style = m_srContent->GetElement(field.element).style;
	D2D1_RECT_F rect = item.rect;
	InsetNumberText(field, style, rect);
	const bool active = selection && selection->formField == item.index + 1;
	const bool composing = active && selection->formCompositionLayout;
	FLOAT x = rect.left - (CssScreen == m_srContent->GetMedia() ? field.textScrollX : 0.0f);
	FLOAT y = rect.top - (CssScreen == m_srContent->GetMedia() ? field.textScrollY : 0.0f);
	IDWriteTextLayout* layout = composing ? selection->formCompositionLayout : m_aControlText[item.controlText - 1].layout;
	const UINT first = composing ? selection->formCompositionCaret : field.selectionStart;
	const UINT length = composing ? 0 : field.selectionEnd - first;
	const DWORD ink = composing || SysStringLen(field.value) ? style.color : m_srContent->FormPlaceholderStyle(field.element).color;
	const TritonComputedStyle& selectionStyle = m_srContent->FormSelectionStyle(field.element);
	const TritonTextColor selected = {{first, length}, selectionStyle.color, 0.0f};
	FLOAT caretX = 0.0f;
	FLOAT caretY = 0.0f;
	DWRITE_HIT_TEST_METRICS caret = {};
	const bool caretGeometry = active && !length && FormCaretMetrics(layout, first, !composing && field.textTrailing, caretX, caretY, caret);
	if(composing && caretGeometry)
	{
		x += min(0.0f, rect.right - (x + caretX + 1.0f));
		y += min(0.0f, rect.bottom - (y + caretY + caret.height));
	}
	sink.PushClip(rect);
	if(active && length)
	{
		ReplayFormTextRange(sink, layout, first, length, x, y, false, selectionStyle.background);
	}
	const bool overrideColor = active && length && selectionStyle.color != ink;
	sink.DrawTextFragment(x, y, layout, ink, overrideColor ? &selected : NULL, overrideColor ? 1 : 0);
	if(active && !composing && selection->formSpelling)
	{
		const TArray<TritonTextPaintRange>& ranges = *selection->formSpelling;
		for(sysint i = 0; i < ranges.Length(); i++)
		{
			ReplayFormTextRange(sink, layout, ranges[i].first, ranges[i].last - ranges[i].first, x, y, true);
		}
	}
	if(caretGeometry && (composing || selection->formCaret))
	{
		sink.FillBox(D2D1::RectF(x + caretX, y + caretY, x + caretX + 1.0f, y + caretY + caret.height), style.color);
	}
	sink.PopClip();
}

VOID CTritonDisplayList::ReplaySpelling (ITritonRenderSink& sink, const TextFragment& text,
	const TArray<TritonTextPaintRange>& spelling) const
{
	sysint first = 0;
	sysint last = spelling.Length();
	while(first < last)
	{
		sysint middle = first + (last - first) / 2;
		if(spelling[middle].last <= text.ichText)
		{
			first = middle + 1;
		}
		else
		{
			last = middle;
		}
	}
	UINT end = text.ichText + text.cchText;
	TArray<DWRITE_HIT_TEST_METRICS> positions;
	TritonWritingMode mode = m_srContent->GetElement(text.iElement).style.writingMode;
	for(sysint i = first; i < spelling.Length() && spelling[i].first < end; i++)
	{
		UINT start = max(text.ichText, spelling[i].first);
		DWRITE_TEXT_RANGE range = {start - text.ichText, min(end, spelling[i].last) - start};
		if(SUCCEEDED(GetRangeMetrics(text.pLayout, range, text.x, text.y, positions)))
		{
			for(sysint j = 0; j < positions.Length(); j++)
			{
				const DWRITE_HIT_TEST_METRICS& hit = positions[j];
				if(hit.isText && hit.width > 0.0f && hit.height > 0.0f)
				{
					sink.DrawSpellingMark(D2D1::RectF(hit.left, hit.top, hit.left + hit.width, hit.top + hit.height), mode);
				}
			}
		}
	}
}

VOID CTritonDisplayList::Replay (ITritonRenderSink& sink, FLOAT rTop, FLOAT rBottom,
	const TArray<TritonSelectionBox>* pSelection, FLOAT rRight, ULONG selectionFirst, ULONG selectionLast, TritonReplayLayer layer,
	sysint scope, const TArray<TritonTextPaintRange>* spelling, const TritonSelectionGeometry* textTarget) const
{
	sysint scopeEnd = scope >= 0 ? m_srContent->GetElement(scope).iAfter : 0;
	for(sysint i = 0; i < m_aPaint.Length(); i++)
	{
		const PaintItem& item = m_aPaint[i];
		if(TritonReplayAll != layer && (TritonReplayFixed == layer) != item.fFixed)
		{
			continue;
		}
		if(scope >= 0)
		{
			sysint owner = PaintItem::Text == item.kind ? m_aText[item.index].iElement : item.hitElement - 1;
			if(owner >= 0 && (owner < scope || owner >= scopeEnd))
			{
				continue;
			}
		}
		FLOAT top = item.fFixed ? 0.0f : rTop;
		FLOAT bottom = item.fFixed ? rBottom - rTop : rBottom;
		sink.SetFixed(item.fFixed);
		sink.SetAffine(item.fAffine ? &item.affine : NULL);
		switch(item.kind)
		{
		case PaintItem::Text:
			{
				const TextFragment& text = m_aText[item.index];
				if(item.fAffine || (text.y < bottom && text.y + text.rHeight > top))
				{
					if(pSelection)
					{
						sysint lo = 0;
						sysint hi = pSelection->Length();
						while(lo < hi)
						{
							sysint mid = lo + (hi - lo) / 2;
							if((*pSelection)[mid].iFragment < item.index)
							{
								lo = mid + 1;
							}
							else
							{
								hi = mid;
							}
						}
						while(lo < pSelection->Length() && (*pSelection)[lo].iFragment == item.index)
						{
							sink.FillBox((*pSelection)[lo++].rect, 0x3295ff80);
						}
					}
					const TritonTextColor* overrides = text.cColors ? &m_aColors[text.iFirstColor] : NULL;
					if(!item.fAffine && (text.y < top || text.y + text.rHeight > bottom) &&
						CssHorizontal == m_srContent->GetElement(text.iElement).style.writingMode)
					{
						sink.DrawTextFragmentInBand(text.x, text.y, text.pLayout, text.color, overrides, text.cColors, top, bottom);
					}
					else
					{
						sink.DrawTextFragment(text.x, text.y, text.pLayout, text.color, overrides, text.cColors);
					}
					if(spelling)
					{
						ReplaySpelling(sink, text, *spelling);
					}
				}
			}
			break;
		case PaintItem::ScrollTrack:
		case PaintItem::ScrollThumb:
		case PaintItem::Fill:
		case PaintItem::Border:
			if((item.color & 0xff) && item.rect.left < item.rect.right && item.rect.top < item.rect.bottom &&
				(item.fAffine || (item.rect.top < bottom && item.rect.bottom > top)))
			{
				if(PaintItem::Border == item.kind)
				{
					const UINT side = item.index % 4;
					if(item.fRoundBorder)
					{
						const PaintItem& background = m_aPaint[i - side - 1];
						Assert(PaintItem::Background == background.kind);
						const D2D1_RECT_F& box = background.rect;
						const TritonComputedStyle& style = *m_aBackgroundStyles[background.index].pStyle;
						const FLOAT size = min(box.right - box.left, box.bottom - box.top);
						sink.PushRoundedClip(box, min(size * 0.5f, ResolveCssLength(style.borderRadius, size, 0.0f)));
					}
					ReplayBorder(sink, item.rect, item.color, static_cast<TritonCssBorder>(item.index / 4),
						side, item.fAffine ? item.rect.top : top, item.fAffine ? item.rect.bottom : bottom,
						item.fAffine ? item.rect.right : rRight);
					if(item.fRoundBorder)
					{
						sink.PopRoundedClip();
					}
				}
				else
				{
					sink.FillBox(item.rect, item.color);
				}
			}
			break;
		case PaintItem::RoundedBorder:
			if(item.fAffine || (item.rect.top < bottom && item.rect.bottom > top))
			{
				sink.StrokeRoundedBox(item.rect, item.cornerRadius, item.strokeWidth, item.color);
			}
			break;
		case PaintItem::BeginClip:
			sink.PushClip(item.rect);
			break;
		case PaintItem::EndClip:
			sink.PopClip();
			break;
		case PaintItem::Image:
			if(item.fAffine || (item.rect.top < bottom && item.rect.bottom > top))
			{
				if(item.controlText)
				{
					ReplayImageNotice(sink, item);
				}
				else
				{
					ReplayImage(sink, item.rect, m_srContent->Image(item.index), item.color);
				}
			}
			break;
		case PaintItem::FormControl:
			if(item.fAffine || (item.rect.top < bottom && item.rect.bottom > top))
			{
				const TritonFormControl& field = m_srContent->Forms()->Control(item.index);
				if(field.IsSimple())
				{
					ReplaySimpleForm(sink, item, field);
				}
				else if(field.IsText())
				{
					ReplayFormText(sink, item, field, textTarget);
					const TritonComputedStyle& style = m_srContent->GetElement(field.element).style;
					if(field.IsNumber() && !style.appearanceNone && item.rect.right - item.rect.left >= 17.0f)
					{
						const FLOAT x = style.rtl ? item.rect.left + 8.0f : item.rect.right - 8.0f;
						const FLOAT center = (item.rect.top + item.rect.bottom) * 0.5f;
						PaintPickerChevron(sink, x, center - 5.0f, style.color, true);
						PaintPickerChevron(sink, x, center + 2.0f, style.color, false);
					}
				}
				else
				{
					ReplayPickerControl(sink, item, field, NULL != textTarget);
				}
			}
			break;
		case PaintItem::InlineFrame:
			if((item.fAffine || (item.rect.top < bottom && item.rect.bottom > top)) &&
				!sink.DrawInlineFrame(m_srContent->Frame(item.index).element, item.rect))
			{
				sink.FillBox(item.rect, 0x808080ff);
				D2D1_RECT_F interior = D2D1::RectF(item.rect.left + 1.0f, item.rect.top + 1.0f,
					item.rect.right - 1.0f, item.rect.bottom - 1.0f);
				if(interior.right > interior.left && interior.bottom > interior.top)
				{
					sink.FillBox(interior, 0xffffffff);
				}
			}
			break;
		case PaintItem::Background:
			if(item.fAffine || (item.rect.top < bottom && item.rect.bottom > top))
			{
				ReplayBackground(sink, item, item.fAffine ? item.rect.top : top,
					item.fAffine ? item.rect.bottom : bottom, item.fAffine ? item.rect.right : rRight);
				const TritonComputedStyle& style = *m_aBackgroundStyles[item.index].pStyle;
				FLOAT width = style.outlineWidth;
				if(width > 0.0f && CssBorderNone != style.outlineStyle && CssBorderHidden != style.outlineStyle)
				{
					const D2D1_RECT_F& box = item.rect;
					const D2D1_RECT_F edges[] = {D2D1::RectF(box.left - width, box.top - width, box.right + width, box.top),
						D2D1::RectF(box.right, box.top, box.right + width, box.bottom),
						D2D1::RectF(box.left - width, box.bottom, box.right + width, box.bottom + width),
						D2D1::RectF(box.left - width, box.top, box.left, box.bottom)};
					for(UINT side = 0; side < ARRAYSIZE(edges); ++side)
					{
						ReplayBorder(sink, edges[side], style.outlineColor, style.outlineStyle, side,
							edges[side].top, edges[side].bottom, edges[side].right);
					}
				}
			}
			break;
		case PaintItem::BeginOpacity:
			sink.PushOpacity(item.opacity);
			break;
		case PaintItem::EndOpacity:
			sink.PopOpacity();
			break;
		}
		if(selectionFirst < selectionLast && AtomicPaint(item) &&
			(item.fAffine || (item.rect.top < bottom && item.rect.bottom > top)))
		{
			const TritonStyledElement& element = m_srContent->GetElement(item.hitElement - 1);
			if(selectionFirst <= element.cbMarkupStart && element.cbMarkupEnd <= selectionLast)
			{
				sink.FillBox(item.rect, 0x3295ff80);
			}
		}
	}
	sink.SetAffine(NULL);
}

static D2D1_RECT_F AffineBounds (const D2D1_RECT_F& rect, const D2D1_MATRIX_3X2_F& matrix)
{
	const D2D1::Matrix3x2F& affine = *D2D1::Matrix3x2F::ReinterpretBaseType(&matrix);
	D2D1_POINT_2F points[] = {affine.TransformPoint(D2D1::Point2F(rect.left, rect.top)),
		affine.TransformPoint(D2D1::Point2F(rect.right, rect.top)),
		affine.TransformPoint(D2D1::Point2F(rect.left, rect.bottom)),
		affine.TransformPoint(D2D1::Point2F(rect.right, rect.bottom))};
	D2D1_RECT_F result = {points[0].x, points[0].y, points[0].x, points[0].y};
	for(UINT i = 1; i < ARRAYSIZE(points); i++)
	{
		result.left = min(result.left, points[i].x);
		result.top = min(result.top, points[i].y);
		result.right = max(result.right, points[i].x);
		result.bottom = max(result.bottom, points[i].y);
	}
	return result;
}

static bool MapFromAffine (const D2D1_MATRIX_3X2_F& matrix, D2D1_POINT_2F& point)
{
	FLOAT determinant = matrix._11 * matrix._22 - matrix._12 * matrix._21;
	if(0.0f == determinant)
	{
		return false;
	}
	FLOAT localX = point.x - matrix._31;
	FLOAT localY = point.y - matrix._32;
	point.x = (localX * matrix._22 - localY * matrix._21) / determinant;
	point.y = (localY * matrix._11 - localX * matrix._12) / determinant;
	return true;
}

HRESULT CTritonDisplayList::HitTestCaret (FLOAT x, FLOAT y, UINT* pichText, BOOL* pfTrailing, FLOAT scroll, bool fExact, FLOAT scrollX) const
{
	HRESULT hr = S_FALSE;
	const TextFragment* pBest = NULL;
	D2D1_POINT_2F bestPoint = D2D1::Point2F();
	FLOAT bestDistance = FLT_MAX;
	FLOAT bestVertical = FLT_MAX;
	for(sysint i = m_aTextOrder.Length(); i-- > 0;)
	{
		const TextFragment& text = m_aText[m_aTextOrder[i]];
		FLOAT top = max(text.y, text.clip.top);
		FLOAT bottom = min(text.y + text.rHeight, text.clip.bottom);
		FLOAT left = max(text.x, text.clip.left);
		FLOAT right = min(text.x + text.rWidth, text.clip.right);
		if(top < bottom && left < right)
		{
			D2D1_POINT_2F point = D2D1::Point2F(text.fFixed ? x - scrollX : x, text.fFixed ? y - scroll : y);
			if(text.fAffine && !MapFromAffine(text.affine, point))
			{
				continue;
			}
			FLOAT dy = max(0.0f, max(top - point.y, point.y - bottom));
			FLOAT dx = max(0.0f, max(left - point.x, point.x - right));
			FLOAT distance = dy * dy + dx * dx;
			// In whitespace, resolve the visual line before resolving a column on it.
			if(dy < bestVertical || (dy == bestVertical && distance < bestDistance))
			{
				bestVertical = dy;
				bestDistance = distance;
				bestPoint = point;
				pBest = &text;
			}
		}
	}
	if(pBest && (!fExact || 0.0f == bestDistance))
	{
		BOOL fInside;
		DWRITE_HIT_TEST_METRICS hit;
		FLOAT clampedX = min(pBest->clip.right, max(pBest->clip.left, bestPoint.x));
		FLOAT clampedY = min(pBest->clip.bottom, max(pBest->clip.top, bestPoint.y));
		if(pBest->trimmedBreak && clampedY >= pBest->y + pBest->rHeight)
		{
			clampedY = pBest->y + pBest->rHeight - min(0.5f, pBest->rHeight * 0.5f);
		}
		Check(pBest->pLayout->HitTestPoint(clampedX - pBest->x, clampedY - pBest->y, pfTrailing, &fInside, &hit));
		CheckIf(fExact && !fInside, S_FALSE);
		*pichText = min(pBest->CaretEnd(), pBest->ichText + hit.textPosition + (*pfTrailing ? hit.length : 0));
		if(pBest->trimmedBreak && *pichText == pBest->ichText)
		{
			*pfTrailing = FALSE;
		}
	}
	else if(!pBest && !fExact && m_emptyCaret.bottom > m_emptyCaret.top)
	{
		*pichText = 0;
		*pfTrailing = FALSE;
		hr = S_OK;
	}

Cleanup:
	return hr;
}

static VOID ClipBox (D2D1_RECT_F& rect, const D2D1_RECT_F& clip)
{
	rect.left = max(rect.left, clip.left);
	rect.top = max(rect.top, clip.top);
	rect.right = min(rect.right, clip.right);
	rect.bottom = min(rect.bottom, clip.bottom);
}

sysint CTritonDisplayList::ElementAtPoint (FLOAT x, FLOAT y, FLOAT scrollX, FLOAT scrollY, bool* text) const
{
	UINT clipDepth = 0;
	UINT outsideDepth = 0;
	sysint element = -1;
	*text = false;
	for(sysint i = 0; i < m_aPaint.Length(); i++)
	{
		const PaintItem& item = m_aPaint[i];
		D2D1_RECT_F bounds = item.rect;
		const TextFragment* fragment = PaintItem::Text == item.kind ? &m_aText[item.index] : NULL;
		if(fragment)
		{
			bounds = D2D1::RectF(fragment->x, fragment->y, fragment->x + fragment->rWidth, fragment->y + fragment->rHeight);
			ClipBox(bounds, fragment->clip);
		}
		FLOAT dx = item.fFixed ? 0.0f : scrollX;
		FLOAT dy = item.fFixed ? 0.0f : scrollY;
		D2D1_POINT_2F point = D2D1::Point2F(x + dx, y + dy);
		bool inside = (!item.fAffine || MapFromAffine(item.affine, point)) &&
			point.x >= bounds.left && point.x < bounds.right && point.y >= bounds.top && point.y < bounds.bottom;
		if(PaintItem::BeginClip == item.kind)
		{
			clipDepth++;
			if(!inside && !outsideDepth)
			{
				outsideDepth = clipDepth;
			}
		}
		else if(PaintItem::EndClip == item.kind && clipDepth)
		{
			if(clipDepth == outsideDepth)
			{
				outsideDepth = 0;
			}
			clipDepth--;
		}
		else if(inside && !outsideDepth)
		{
			if(fragment)
			{
				DWRITE_HIT_TEST_METRICS hit;
				BOOL trailing;
				BOOL glyph;
				if(SUCCEEDED(fragment->pLayout->HitTestPoint(point.x - fragment->x, point.y - fragment->y,
					&trailing, &glyph, &hit)) && glyph)
				{
					UINT offset = min(fragment->CaretEnd(), fragment->ichText + hit.textPosition + (trailing ? hit.length : 0));
					const sysint hitElement = m_srContent->MapTextPosition(offset, FALSE != trailing).iElement;
					if(hitElement >= 0 && !m_srContent->GetElement(hitElement).style.fPointerEventsNone)
					{
						element = hitElement;
						*text = true;
					}
				}
			}
			else if(item.hitElement && !m_srContent->GetElement(item.hitElement - 1).style.fPointerEventsNone)
			{
				element = item.hitElement - 1;
				*text = false;
			}
		}
	}
	return element;
}

HRESULT CTritonDisplayList::GetSelectionBoxes (UINT start, UINT end, FLOAT top, FLOAT bottom, TArray<TritonSelectionBox>& boxes) const
{
	HRESULT hr = S_OK;
	TArray<DWRITE_HIT_TEST_METRICS> positions;
	boxes.Clear();
	for(sysint i = 0; i < m_aText.Length(); i++)
	{
		const TextFragment& text = m_aText[i];
		UINT first = max(start, text.ichText);
		UINT last = min(end, text.ichText + text.cchText);
		FLOAT viewTop = text.fFixed ? 0.0f : top;
		FLOAT viewBottom = text.fFixed ? bottom - top : bottom;
		if(first < last && text.y < viewBottom && text.y + text.rHeight > viewTop)
		{
			DWRITE_TEXT_RANGE range = {first - text.ichText, last - first};
			Check(GetRangeMetrics(text.pLayout, range, text.x, text.y, positions));
			for(sysint j = 0; j < positions.Length(); j++)
			{
				const DWRITE_HIT_TEST_METRICS& hit = positions[j];
				TritonSelectionBox box = {i, {hit.left, hit.top, hit.left + hit.width, hit.top + hit.height}};
				ClipBox(box.rect, text.clip);
				if(box.rect.left < box.rect.right && box.rect.top < box.rect.bottom)
				{
					Check(boxes.Append(box));
				}
			}
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::GetAccessibleTextBoxes (UINT first, UINT last, const D2D1_RECT_F& viewport, FLOAT scrollX, FLOAT scrollY,
	TArray<TritonAccessibleTextBox>& boxes) const
{
	HRESULT hr = S_OK;
	TArray<DWRITE_HIT_TEST_METRICS> positions;
	boxes.Clear();
	for(sysint i = 0; i < m_aText.Length(); i++)
	{
		const TextFragment& text = m_aText[i];
		UINT start = max(first, text.ichText);
		UINT end = min(last, text.ichText + text.cchText);
		if(start >= end)
		{
			continue;
		}
		FLOAT x = text.fFixed ? 0.0f : scrollX;
		FLOAT y = text.fFixed ? 0.0f : scrollY;
		D2D1_RECT_F bounds = D2D1::RectF(text.x, text.y, text.x + text.rWidth, text.y + text.rHeight);
		ClipBox(bounds, text.clip);
		if(text.fAffine)
		{
			bounds = AffineBounds(bounds, text.affine);
		}
		D2D1_RECT_F clip = D2D1::RectF(viewport.left + x, viewport.top + y, viewport.right + x, viewport.bottom + y);
		ClipBox(bounds, clip);
		if(bounds.left >= bounds.right || bounds.top >= bounds.bottom)
		{
			continue;
		}
		DWRITE_TEXT_RANGE range = {start - text.ichText, end - start};
		Check(GetRangeMetrics(text.pLayout, range, text.x, text.y, positions));
		for(sysint j = 0; j < positions.Length(); j++)
		{
			const DWRITE_HIT_TEST_METRICS& hit = positions[j];
			D2D1_RECT_F rect = D2D1::RectF(hit.left, hit.top, hit.left + hit.width, hit.top + hit.height);
			ClipBox(rect, text.clip);
			if(rect.left >= rect.right || rect.top >= rect.bottom)
			{
				continue;
			}
			if(text.fAffine)
			{
				rect = AffineBounds(rect, text.affine);
			}
			ClipBox(rect, clip);
			if(rect.left < rect.right && rect.top < rect.bottom)
			{
				TritonAccessibleTextBox box;
				box.first = max(start, text.ichText + hit.textPosition);
				box.last = min(end, text.ichText + hit.textPosition + hit.length);
				box.rect = D2D1::RectF(rect.left - x, rect.top - y, rect.right - x, rect.bottom - y);
				Check(boxes.Append(box));
			}
		}
	}

Cleanup:
	return hr;
}

sysint CTritonDisplayList::CaretFragment (UINT offset, bool trailing) const
{
	sysint match = -1;
	sysint spacerEnd = -1;
	for(sysint i = 0; i < m_aText.Length(); i++)
	{
		const TextFragment& text = m_aText[i];
		if(offset >= text.ichText && offset <= text.CaretEnd())
		{
			match = i;
			if(trailing ? offset > text.ichText : offset < text.ichText + text.cchText)
			{
				break;
			}
		}
		else if(text.trimmedBreak && !text.fContinuesBlock && offset == text.ichText + text.cchText)
		{
			spacerEnd = i;
		}
	}
	return match >= 0 ? match : spacerEnd;
}

HRESULT CTritonDisplayList::GetCaretBox (UINT offset, bool fTrailing, D2D1_RECT_F* pRect, bool* pfFixed,
	sysint rule, bool afterAtomic, bool clipped) const
{
	HRESULT hr = S_FALSE;
	D2D1_RECT_F ruleBox;
	bool fixed;
	if(rule >= 0 && GetObjectBox(rule, ruleBox, fixed))
	{
		const TritonComputedStyle& style = m_srContent->GetElement(rule).style;
		FLOAT height = max(1.0f, ResolveCssLength(style.lineHeight, style.fontSize, style.fontSize * 1.2f));
		FLOAT top = max(0.0f, (ruleBox.top + ruleBox.bottom - height) * 0.5f);
		FLOAT x = afterAtomic != style.rtl ? ruleBox.right : max(0.0f, ruleBox.left - 1.0f);
		*pRect = D2D1::RectF(x, top, x + 1.0f, top + height);
		if(pfFixed)
		{
			*pfFixed = fixed;
		}
		hr = S_OK;
		goto Cleanup;
	}
	sysint match = CaretFragment(offset, fTrailing);
	if(match < 0 && !offset && m_emptyCaret.bottom > m_emptyCaret.top)
	{
		*pRect = m_emptyCaret;
		if(pfFixed)
		{
			*pfFixed = false;
		}
		hr = S_OK;
		goto Cleanup;
	}
	CheckIfIgnore(match < 0, S_FALSE);
	const TextFragment& text = m_aText[match];
	offset = min(offset, text.CaretEnd());
	UINT local = offset - text.ichText;
	BOOL edge = local && L'\n' != m_srContent->GetText()[offset - 1] && (fTrailing || local == text.cchText);
	DWRITE_HIT_TEST_METRICS hit;
	FLOAT x;
	FLOAT y;
	Check(text.pLayout->HitTestTextPosition(local - (edge ? 1 : 0), edge, &x, &y, &hit));
	x += text.x;
	y += text.y;
	*pRect = D2D1::RectF(x - 0.5f, y, x + 0.5f, y + hit.height);
	if(pfFixed)
	{
		*pfFixed = text.fFixed;
	}
	if(clipped)
	{
		ClipBox(*pRect, text.clip);
	}
	if(text.fAffine && pRect->left < pRect->right && pRect->top < pRect->bottom)
	{
		*pRect = AffineBounds(*pRect, text.affine);
	}
	hr = pRect->left < pRect->right && pRect->top < pRect->bottom ? S_OK : S_FALSE;

Cleanup:
	return hr;
}

bool CTritonDisplayList::AtomicPaint (const PaintItem& item) const
{
	if(!item.hitElement || !m_srContent->IsAtomicElement(item.hitElement - 1))
	{
		return false;
	}
	const TritonStyledElement& element = m_srContent->GetElement(item.hitElement - 1);
	if(element.iImage != -1 || element.iField >= 0 || element.iFrame >= 0)
	{
		return PaintItem::Image == item.kind || PaintItem::FormControl == item.kind || PaintItem::InlineFrame == item.kind;
	}
	return PaintItem::Fill == item.kind || PaintItem::Background == item.kind;
}

bool CTritonDisplayList::GetObjectBox (sysint element, D2D1_RECT_F& rect, bool& fixed) const
{
	if(!m_srContent || element < 0 || element >= m_srContent->ElementCount())
	{
		return false;
	}
	for(sysint i = m_aPaint.Length(); i-- > 0;)
	{
		const PaintItem& item = m_aPaint[i];
		if(item.hitElement == element + 1 && AtomicPaint(item))
		{
			rect = item.fAffine ? AffineBounds(item.rect, item.affine) : item.rect;
			fixed = item.fFixed;
			return true;
		}
	}
	return false;
}

sysint CTritonDisplayList::AtomicAtPoint (FLOAT x, FLOAT y, FLOAT scrollX, FLOAT scrollY, bool& after) const
{
	sysint match = -1;
	FLOAT nearest = FLT_MAX;
	for(sysint i = 0; m_srContent && i < m_aPaint.Length(); i++)
	{
		const PaintItem& item = m_aPaint[i];
		if(!AtomicPaint(item) || m_srContent->GetElement(item.hitElement - 1).style.fPointerEventsNone)
		{
			continue;
		}
		D2D1_RECT_F rect = item.fAffine ? AffineBounds(item.rect, item.affine) : item.rect;
		ClipToAncestors(item.hitElement - 1, rect, 0.0f, 0.0f);
		FLOAT localX = x + (item.fFixed ? 0.0f : scrollX);
		FLOAT localY = y + (item.fFixed ? 0.0f : scrollY);
		if(rect.left >= rect.right || localY < rect.top || localY >= rect.bottom)
		{
			continue;
		}
		FLOAT distance = max(0.0f, max(rect.left - localX, localX - rect.right));
		if(distance < nearest)
		{
			nearest = distance;
			match = item.hitElement - 1;
			after = (localX >= (rect.left + rect.right) * 0.5f) != m_srContent->GetElement(match).style.rtl;
		}
	}
	return match;
}

static HRESULT AppendClientRect (TArray<RECT>& rects, D2D1_RECT_F box, FLOAT x, FLOAT y, const D2D1_RECT_F* clip)
{
	HRESULT hr = S_OK;
	RECT rect;
	box.left -= x;
	box.right -= x;
	box.top -= y;
	box.bottom -= y;
	if(clip)
	{
		// Reject empty intersections before rounding. Two touching fractional
		// edges must not produce a one-pixel rectangle.
		ClipBox(box, *clip);
		CheckIfIgnore(box.left >= box.right || box.top >= box.bottom, S_OK);
	}
	SetRect(&rect, static_cast<LONG>(floorf(box.left)), static_cast<LONG>(floorf(box.top)),
		static_cast<LONG>(ceilf(box.right)), static_cast<LONG>(ceilf(box.bottom)));
	hr = rects.Append(rect);

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::GetElementRects (sysint element, FLOAT scrollX, FLOAT scrollY, bool layout, TArray<RECT>& rects,
	const D2D1_RECT_F* clip) const
{
	HRESULT hr = S_OK;
	TArray<DWRITE_HIT_TEST_METRICS> positions;
	rects.Clear();
	CheckIf(!m_srContent || element < 0 || element >= m_srContent->ElementCount(), E_INVALIDARG);
	const TritonStyledElement& node = m_srContent->GetElement(element);
	if(layout && m_scrollBoxes.Length())
	{
		// offset* reports layout positions. Client rectangles include all ancestor scrolling.
		for(sysint i = node.iParent; i >= 0; i = m_srContent->GetElement(i).iParent)
		{
			const TritonScrollBox* parent = ScrollBox(i);
			if(parent)
			{
				scrollX -= parent->offset[0];
				scrollY -= parent->offset[1];
			}
		}
	}
	bool hasBox = false;
	// Authored block and replaced boxes have their border rectangle on the first paint item.
	for(sysint i = 0; i < m_aPaint.Length(); i++)
	{
		const PaintItem& item = m_aPaint[i];
		if(item.hitElement == element + 1 && (PaintItem::Fill == item.kind || PaintItem::Background == item.kind))
		{
			hasBox = true;
			D2D1_RECT_F box = !layout && item.fAffine ? AffineBounds(item.rect, item.affine) : item.rect;
			Check(AppendClientRect(rects, box, item.fFixed && !layout ? 0.0f : scrollX, item.fFixed && !layout ? 0.0f : scrollY, clip));
		}
	}
	// A fully clipped block still owns its box. Do not fall back to its text.
	CheckIfIgnore(hasBox, S_OK);
	UINT first;
	UINT last;
	m_srContent->TextBounds(element, first, last);
	// Inline elements can have a fragment on each rendered line.
	for(sysint i = 0; i < m_aText.Length(); i++)
	{
		const TextFragment& text = m_aText[i];
		UINT start = max(first, text.ichText);
		UINT end = min(last, text.ichText + text.cchText);
		if(start < end)
		{
			DWRITE_TEXT_RANGE span = {start - text.ichText, end - start};
			Check(GetRangeMetrics(text.pLayout, span, text.x, text.y, positions));
			for(sysint j = 0; j < positions.Length(); j++)
			{
				const DWRITE_HIT_TEST_METRICS& hit = positions[j];
				D2D1_RECT_F box = D2D1::RectF(hit.left, hit.top, hit.left + hit.width, hit.top + hit.height);
				if(!layout && text.fAffine)
				{
					box = AffineBounds(box, text.affine);
				}
				Check(AppendClientRect(rects, box, text.fFixed && !layout ? 0.0f : scrollX, text.fFixed && !layout ? 0.0f : scrollY, clip));
			}
		}
	}
	for(sysint i = 0; i < m_aPaint.Length(); i++)
	{
		const PaintItem& item = m_aPaint[i];
		if(PaintItem::Image == item.kind && item.hitElement > element + 1 && item.hitElement <= node.iAfter)
		{
			D2D1_RECT_F box = !layout && item.fAffine ? AffineBounds(item.rect, item.affine) : item.rect;
			Check(AppendClientRect(rects, box, item.fFixed && !layout ? 0.0f : scrollX, item.fFixed && !layout ? 0.0f : scrollY, clip));
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::NavigateCaret (UINT key, FLOAT scrollX, FLOAT scrollY, FLOAT pageHeight, UINT& offset,
	bool& trailing, FLOAT& column, sysint* atomic, bool* after) const
{
	HRESULT hr;
	D2D1_RECT_F caret;
	bool fixed;
	TArray<DWRITE_LINE_METRICS> lines;
	FLOAT best = FLT_MAX;
	UINT chosen = offset;
	bool chosenTrailing = trailing;
	sysint chosenObject = -1;
	bool objectAfter = false;
	Check(GetCaretBox(offset, trailing, &caret, &fixed, atomic ? *atomic : -1, after && *after, false));
	CheckIfIgnore(S_OK != hr, S_FALSE);
	FLOAT x = (caret.left + caret.right) * 0.5f - (fixed ? 0.0f : scrollX);
	FLOAT y = (caret.top + caret.bottom) * 0.5f - (fixed ? 0.0f : scrollY);
	bool vertical = VK_UP == key || VK_DOWN == key || VK_PRIOR == key || VK_NEXT == key;
	bool forward = VK_DOWN == key || VK_NEXT == key || VK_RIGHT == key || VK_END == key;
	bool edge = VK_HOME == key || VK_END == key;
	if(vertical && FLT_MAX == column)
	{
		column = x;
	}
	FLOAT targetY = y;
	sysint current = CaretFragment(offset, trailing);
	sysint scope = current >= 0 ? ScrollParent(m_aText[current].iElement) : -1;
	bool sameBlock = false;
	if(VK_PRIOR == key || VK_NEXT == key)
	{
		const TritonScrollBox* parent = scope >= 0 ? ScrollBox(scope) : NULL;
		if(parent)
		{
			pageHeight = parent->length[1];
		}
		targetY += forward ? pageHeight : -pageHeight;
	}
	for(sysint i = 0; i < m_aText.Length(); i++)
	{
		const TextFragment& text = m_aText[i];
		FLOAT dx = text.fFixed ? 0.0f : scrollX;
		FLOAT dy = text.fFixed ? 0.0f : scrollY;
		D2D1_RECT_F fragment = D2D1::RectF(text.x, text.y, text.x + text.rWidth, text.y + text.rHeight);
		if(text.fAffine)
		{
			fragment = AffineBounds(fragment, text.affine);
		}
		if(!vertical && (i != current || y < fragment.top - dy || y >= fragment.bottom - dy))
		{
			continue;
		}
		UINT count = 0;
		text.pLayout->GetLineMetrics(NULL, 0, &count);
		if(!count)
		{
			continue;
		}
		Check(lines.Resize(count));
		Check(text.pLayout->GetLineMetrics(&lines[0], count, &count));
		UINT first = text.ichText;
		FLOAT top = text.y;
		bool local = scope >= 0 && ScrollParent(text.iElement) == scope;
		for(UINT j = 0; j < text.VisibleLineCount(count); j++)
		{
			const DWRITE_LINE_METRICS& line = lines[j];
			UINT last = min(text.ichText + text.cchText, first + line.length - line.newlineLength);
			D2D1_RECT_F box = D2D1::RectF(text.x, top, text.x + text.rWidth, top + line.height);
			FLOAT localY = top + line.height * 0.5f;
			top += line.height;
			if(!local)
			{
				ClipBox(box, text.clip);
			}
			if(box.left < box.right && box.top < box.bottom)
			{
				if(text.fAffine)
				{
					box = AffineBounds(box, text.affine);
				}
				FLOAT lineY = (box.top + box.bottom) * 0.5f - dy;
				if(vertical)
				{
					FLOAT distanceY = lineY - y;
					if((forward ? distanceY > 1.0f : distanceY < -1.0f) &&
						!(y >= box.top - dy && y < box.bottom - dy))
					{
						FLOAT distanceX = max(0.0f, max(box.left - dx - column, column - box.right + dx));
						FLOAT cost = max(lineY - targetY, targetY - lineY) * 4.0f + distanceX * 0.01f;
						D2D1_POINT_2F point = D2D1::Point2F(column + dx, lineY + dy);
						bool prefer = (VK_UP == key || VK_DOWN == key) && current >= 0 && text.blockStart == m_aText[current].blockStart;
						if((prefer != sameBlock ? prefer : cost < best) && (!text.fAffine || MapFromAffine(text.affine, point)))
						{
							DWRITE_HIT_TEST_METRICS hit;
							BOOL after;
							BOOL inside;
							Check(text.pLayout->HitTestPoint(point.x - text.x, localY - text.y, &after, &inside, &hit));
							UINT position = min(text.CaretEnd(), text.ichText + hit.textPosition + (after ? hit.length : 0));
							chosenTrailing = FALSE != after && (!text.trimmedBreak || position != text.ichText);
							chosen = m_srContent->SnapTextOffset(position, chosenTrailing);
							best = cost;
							sameBlock = prefer;
						}
					}
				}
				else if(y >= box.top - dy && y < box.bottom - dy)
				{
					for(UINT at = first; at <= last;)
					{
						for(UINT side = 0; side < 2; side++)
						{
							if(0 == side ? at == last : at == first)
							{
								continue;
							}
							DWRITE_HIT_TEST_METRICS hit;
							D2D1_POINT_2F point;
							Check(text.pLayout->HitTestTextPosition(at - text.ichText - side, side, &point.x, &point.y, &hit));
							point.x += text.x;
							point.y += text.y + hit.height * 0.5f;
							if(text.fAffine)
							{
								point = D2D1::Matrix3x2F::ReinterpretBaseType(&text.affine)->TransformPoint(point);
							}
							FLOAT position = point.x - dx;
							FLOAT distance = forward ? position - x : x - position;
							FLOAT cost = edge ? (forward ? -position : position) : distance;
							if((edge || distance > 0.5f) && position >= box.left - dx - 0.5f &&
								position <= box.right - dx + 0.5f && cost < best)
							{
								chosen = at;
								chosenTrailing = 0 != side;
								best = cost;
							}
						}
						UINT next = m_srContent->MoveTextOffset(at, true);
						if(next <= at)
						{
							break;
						}
						at = next;
					}
				}
			}
			first += line.length;
		}
	}
	if(atomic && after && (vertical || (edge && *atomic >= 0)))
	{
		for(sysint i = 0; i < m_aPaint.Length(); i++)
		{
			const PaintItem& item = m_aPaint[i];
			if(!AtomicPaint(item))
			{
				continue;
			}
			sysint element = item.hitElement - 1;
			D2D1_RECT_F rect = item.fAffine ? AffineBounds(item.rect, item.affine) : item.rect;
			FLOAT dx = item.fFixed ? 0.0f : scrollX;
			FLOAT lineY = (rect.top + rect.bottom) * 0.5f - (item.fFixed ? 0.0f : scrollY);
			FLOAT distanceY = lineY - y;
			if(vertical ? (forward ? distanceY <= 1.0f : distanceY >= -1.0f) : element != *atomic)
			{
				continue;
			}
			FLOAT distanceX = max(0.0f, max(rect.left - dx - column, column - rect.right + dx));
			FLOAT cost = max(lineY - targetY, targetY - lineY) * 4.0f + distanceX * 0.01f;
			if(edge || cost < best)
			{
				bool rightEdge = vertical ? column >= (rect.left + rect.right) * 0.5f - dx : forward;
				best = cost;
				chosenObject = element;
				objectAfter = rightEdge != m_srContent->GetElement(element).style.rtl;
			}
		}
	}
	CheckIfIgnore(FLT_MAX == best, S_FALSE);
	offset = chosen;
	trailing = chosenTrailing;
	if(atomic && after)
	{
		*atomic = chosenObject;
		*after = objectAfter;
	}
	hr = S_OK;

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::GetLineBreaks (TArray<TritonLineBreak>& breaks) const
{
	HRESULT hr = S_OK;
	TArray<DWRITE_LINE_METRICS> lines;
	breaks.Clear();
	for(sysint i = 0; i < m_aText.Length(); i++)
	{
		const TextFragment& text = m_aText[i];
		UINT count = 0;
		hr = text.pLayout->GetLineMetrics(NULL, 0, &count);
		if(HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) != hr)
		{
			Check(hr);
		}
		if(count)
		{
			Check(lines.Resize(count));
			Check(text.pLayout->GetLineMetrics(&lines[0], count, &count));
			count = text.VisibleLineCount(count);
			UINT offset = text.ichText;
			for(UINT j = 0; j < count; j++)
			{
				offset += lines[j].length;
				if(offset == m_srContent->SnapTextOffset(offset, false))
				{
					TritonLineBreak line = {offset, j + 1 == count && !text.fContinuesBlock};
					Check(breaks.Append(line));
				}
			}
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::RecordFragmentBand (sysint element, const D2D1_RECT_F& rect)
{
	PaintItem band = {PaintItem::FragmentBand, rect, 0, 0};
	band.hitElement = max(static_cast<sysint>(0), element + 1);
	return m_aPaint.Append(band);
}

HRESULT CTritonDisplayList::GetPrintUnits (TArray<TritonPrintUnit>& units) const
{
	HRESULT hr = S_OK;
	TArray<DWRITE_LINE_METRICS> lines;
	TArray<D2D1_RECT_F> clips;
	for(sysint i = 0; i < m_aPaint.Length(); i++)
	{
		const PaintItem& paint = m_aPaint[i];
		if(paint.fFixed)
		{
			continue;
		}
		if(PaintItem::BeginClip == paint.kind)
		{
			D2D1_RECT_F clip = paint.rect;
			if(clips.Length())
			{
				ClipBox(clip, clips[clips.Length() - 1]);
			}
			Check(clips.Append(clip));
			continue;
		}
		if(PaintItem::EndClip == paint.kind)
		{
			if(clips.Length())
			{
				clips.Remove(clips.Length() - 1, NULL);
			}
			continue;
		}
		if(PaintItem::Text == paint.kind)
		{
			const TextFragment& text = m_aText[paint.index];
			UINT count = 0;
			hr = text.pLayout->GetLineMetrics(NULL, 0, &count);
			if(HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) != hr)
			{
				Check(hr);
			}
			CheckIf(text.VisibleLineCount(count) > static_cast<UINT>(TritonPrintMaxUnits - units.Length()), HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
			if(count)
			{
				Check(lines.Resize(count));
				Check(text.pLayout->GetLineMetrics(&lines[0], count, &count));
			}
			FLOAT y = text.y;
			UINT offset = text.ichText;
			const TritonComputedStyle& style = m_srContent->GetElement(text.iElement).style;
			for(UINT j = 0; j < text.VisibleLineCount(count); j++)
			{
				D2D1_RECT_F bounds = {text.x, y, text.x + text.rWidth, y + lines[j].height};
				UINT length = lines[j].length;
				if(CssHorizontal != style.writingMode)
				{
					// A vertical set of lines shares one block-axis opportunity.
					bounds.top = text.y;
					bounds.bottom = text.y + text.rHeight;
				}
				ClipBox(bounds, text.clip);
				if(bounds.bottom >= bounds.top)
				{
					TritonPrintUnit unit = {bounds, text.iElement, offset, length, TritonPrintUnit::Line};
					Check(units.Append(unit));
				}
				y += lines[j].height;
				offset += length;
			}
			hr = S_OK;
		}
		else if(paint.hitElement || PaintItem::FragmentBand == paint.kind)
		{
			const bool atom = PaintItem::Image == paint.kind || PaintItem::FormControl == paint.kind ||
				PaintItem::InlineFrame == paint.kind ||
				(paint.hitElement && GUMBO_TAG_HR == m_srContent->GetElement(paint.hitElement - 1).tag);
			TritonPrintUnit unit = {paint.rect, paint.hitElement - 1, 0, 0,
				PaintItem::FragmentBand == paint.kind ? TritonPrintUnit::KeepBand : atom ? TritonPrintUnit::Atom : TritonPrintUnit::Box};
			if(clips.Length())
			{
				ClipBox(unit.bounds, clips[clips.Length() - 1]);
			}
			CheckIf(units.Length() >= TritonPrintMaxUnits, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
			if(unit.bounds.bottom >= unit.bounds.top)
			{
				Check(units.Append(unit));
			}
		}
	}

Cleanup:
	return hr;
}

const CTritonTextContent* CTritonDisplayList::Content () const
{
	return m_srContent;
}

HRESULT CTritonDisplayList::HitTest (FLOAT x, FLOAT y, UINT* pichText, BOOL* pfTrailing) const
{
	HRESULT hr = S_FALSE;
	CheckIf(!pichText || !pfTrailing, E_POINTER);
	*pichText = 0;
	*pfTrailing = FALSE;
	for(sysint i = m_aTextOrder.Length(); i-- > 0;)
	{
		const TextFragment& text = m_aText[m_aTextOrder[i]];
		if(y >= text.y && y < text.y + text.rHeight && x >= text.clip.left && x < text.clip.right &&
			y >= text.clip.top && y < text.clip.bottom)
		{
			BOOL fInside;
			DWRITE_HIT_TEST_METRICS metrics;
			Check(text.pLayout->HitTestPoint(x - text.x, y - text.y, pfTrailing, &fInside, &metrics));
			if(fInside)
			{
				*pichText = text.ichText + metrics.textPosition;
				hr = S_OK;
				break;
			}
			hr = S_FALSE;
		}
	}

Cleanup:
	return hr;
}

FLOAT CTritonDisplayList::GetHeight () const
{
	return m_rHeight;
}

static D2D1_RECT_F ScrollThumbBox (const D2D1_RECT_F& track, const TritonScrollBox& box, UINT axis)
{
	FLOAT span = axis ? track.bottom - track.top : track.right - track.left;
	FLOAT size = min(span, max(12.0f, span * box.length[axis] / (box.length[axis] + box.limit[axis])));
	FLOAT start = box.limit[axis] > 0.0f ? (span - size) * box.offset[axis] / box.limit[axis] : 0.0f;
	if(axis)
	{
		start += track.top;
		return D2D1::RectF(track.left + 2, start, track.right - 2, start + size);
	}
	start += track.left;
	return D2D1::RectF(start, track.top + 2, start + size, track.bottom - 2);
}

HRESULT CTritonDisplayList::ArrangeScrollBox (const CTritonTextContent& content, sysint element, sysint clip,
	sysint firstText, const D2D1_RECT_F& client, FLOAT bottom)
{
	HRESULT hr = S_OK;
	const TritonStyledElement& entry = content.GetElement(element);
	const TritonCssOverflow mode[] = {entry.style.overflowX, entry.style.overflowY};
	TritonScrollBox box = {element};
	FLOAT right = client.right;
	UINT depth = 0;
	// A nested clip contributes its box, never its private scrollable area.
	for(sysint i = clip + 1; i < m_aPaint.Length(); ++i)
	{
		CheckIf(!(i % 64) && content.DomArena() && !content.DomArena()->Permitted(), E_ABORT);
		const PaintItem& item = m_aPaint[i];
		if(item.kind == PaintItem::BeginClip)
		{
			++depth;
		}
		else if(item.kind == PaintItem::EndClip && depth)
		{
			--depth;
		}
		else if(!depth && !item.fFixed)
		{
			D2D1_RECT_F rect = item.rect;
			if(item.kind == PaintItem::Text)
			{
				const TextFragment& text = m_aText[item.index];
				rect = D2D1::RectF(text.x, text.y, text.x + text.rWidth, text.y + text.rHeight);
			}
			if(item.fAffine)
			{
				rect = AffineBounds(rect, item.affine);
			}
			right = max(right, rect.right);
			bottom = max(bottom, rect.bottom);
		}
	}
	box.length[0] = max(0.0f, client.right - client.left);
	box.length[1] = max(0.0f, client.bottom - client.top);
	box.limit[0] = max(0.0f, right - client.right);
	box.limit[1] = max(0.0f, bottom - client.bottom);
	for(UINT axis = 0; axis < 2; ++axis)
	{
		box.offset[axis] = min(box.limit[axis], entry.scrollOffset[axis]);
		box.bar[axis] = CssScrollOverflow == mode[axis] || (CssAutoOverflow == mode[axis] && box.limit[axis] > 0.0f);
	}
	Check(m_scrollBoxes.Append(box));
	m_aPaint[clip].index = m_scrollBoxes.Length();
	if(box.offset[0] || box.offset[1])
	{
		OffsetPaint(clip + 1, m_aPaint.Length(), firstText, m_aText.Length(), -box.offset[0], -box.offset[1]);
	}
	for(UINT axis = 0; axis < 2; ++axis)
	{
		const FLOAT thickness = 12.0f;
		FLOAT corner = box.bar[1 - axis] ? thickness : 0.0f;
		if(box.bar[axis] && box.length[axis] > corner && box.length[1 - axis] >= thickness)
		{
			PaintItem track = {PaintItem::ScrollTrack, {0}, 0xe4e7ebef, static_cast<sysint>(axis)};
			track.rect = axis ? D2D1::RectF(client.right - thickness, client.top, client.right, client.bottom - corner) :
				D2D1::RectF(client.left, client.bottom - thickness, client.right - corner, client.bottom);
			track.hitElement = element + 1;
			Check(m_aPaint.Append(track));
			track.kind = PaintItem::ScrollThumb;
			track.color = box.limit[axis] > 0.0f ? 0x626d79ff : 0xbfc4caff;
			track.rect = ScrollThumbBox(track.rect, box, axis);
			Check(m_aPaint.Append(track));
		}
	}

Cleanup:
	return hr;
}

const TritonScrollBox* CTritonDisplayList::ScrollBox (sysint element) const
{
	for(sysint i = 0; i < m_scrollBoxes.Length(); ++i)
	{
		if(m_scrollBoxes[i].element == element)
		{
			return &m_scrollBoxes[i];
		}
	}
	return NULL;
}

const CTritonDisplayList::PaintItem* CTritonDisplayList::ScrollClip (sysint element) const
{
	const TritonScrollBox* box = ScrollBox(element);
	return box && box->clip ? &m_aPaint[box->clip] : NULL;
}

sysint CTritonDisplayList::ScrollParent (sysint element) const
{
	if(m_scrollBoxes.Length() && element >= 0 && element < m_srContent->ElementCount())
	{
		while((element = m_srContent->GetElement(element).iParent) >= 0)
		{
			if(ScrollBox(element))
			{
				return element;
			}
		}
	}
	return -1;
}

VOID CTritonDisplayList::ClipToAncestors (sysint element, D2D1_RECT_F& target, FLOAT scrollX, FLOAT scrollY) const
{
	for(sysint i = ScrollParent(element); i >= 0; i = ScrollParent(i))
	{
		const PaintItem* clip = ScrollClip(i);
		if(clip)
		{
			D2D1_RECT_F bounds = clip->fAffine ? AffineBounds(clip->rect, clip->affine) : clip->rect;
			if(!clip->fFixed)
			{
				bounds.left -= scrollX;
				bounds.right -= scrollX;
				bounds.top -= scrollY;
				bounds.bottom -= scrollY;
			}
			ClipBox(target, bounds);
		}
	}
}

VOID CTritonDisplayList::SetViewObserver (ITritonViewObserver* observer)
{
	m_viewObserver = observer;
}

VOID CTritonDisplayList::NotifyLayout ()
{
	if(m_viewObserver && m_srContent)
	{
		m_viewObserver->LayoutChanged(m_srContent);
	}
}

VOID CTritonDisplayList::NotifyScroll (sysint element, FLOAT oldX, FLOAT oldY, FLOAT x, FLOAT y, TritonEventOrigin origin)
{
	if(m_viewObserver && m_srContent && (oldX != x || oldY != y))
	{
		// Fractional movement can change a rounded rectangle edge without
		// changing the integer scroll offsets exposed by IHTMLElement2.
		POINT before = {static_cast<LONG>(oldX), static_cast<LONG>(oldY)};
		POINT after = {static_cast<LONG>(x), static_cast<LONG>(y)};
		m_viewObserver->ScrollChanged(m_srContent, element, before, before.x != after.x || before.y != after.y, origin);
	}
}

VOID CTritonDisplayList::CommitScroll (const TritonScrollBox& box, TritonEventOrigin origin)
{
	const FLOAT* previous = m_srContent->GetElement(box.element).scrollOffset;
	NotifyScroll(box.element, previous[0], previous[1], box.offset[0], box.offset[1], origin);
	m_srContent->SetScrollOffset(box.element, 0, box.offset[0]);
	m_srContent->SetScrollOffset(box.element, 1, box.offset[1]);
}

bool CTritonDisplayList::ScrollElement (sysint element, FLOAT x, FLOAT y, TritonEventOrigin origin)
{
	const PaintItem* clip = ScrollClip(element);
	if(!clip || (m_srContent->DomArena() && !m_srContent->DomArena()->Permitted()))
	{
		return false;
	}
	TritonScrollBox& box = m_scrollBoxes[clip->index - 1];
	x = min(box.limit[0], max(0.0f, x));
	y = min(box.limit[1], max(0.0f, y));
	FLOAT dx = box.offset[0] - x;
	FLOAT dy = box.offset[1] - y;
	if(!dx && !dy)
	{
		return false;
	}
	// Translate the retained subtree as one non-allocating change. Recompute text
	// intersections from the clip stack so a previously invisible run can return.
	box.offset[0] = x;
	box.offset[1] = y;
	CommitScroll(box, origin);
	D2D1_RECT_F clips[512];
	UINT depth = 0;
	UINT active = 0;
	for(sysint i = 0; i < m_aPaint.Length(); ++i)
	{
		PaintItem& item = m_aPaint[i];
		if(item.kind == PaintItem::EndClip && depth)
		{
			if(depth == active)
			{
				active = 0;
			}
			--depth;
			continue;
		}
		if(active)
		{
			if(item.hitElement == element + 1 && item.kind == PaintItem::ScrollThumb)
			{
				item.rect = ScrollThumbBox(m_aPaint[i - 1].rect, box, static_cast<UINT>(item.index));
			}
			else if(item.hitElement != element + 1 || item.kind != PaintItem::ScrollTrack)
			{
				bool text = item.kind == PaintItem::Text;
				OffsetPaint(i, i + 1, text ? item.index : 0, text ? item.index + 1 : 0, dx, dy);
				if(text && depth && depth <= ARRAYSIZE(clips))
				{
					m_aText[item.index].clip = clips[depth - 1];
				}
			}
		}
		if(item.kind == PaintItem::BeginClip)
		{
			if(depth < ARRAYSIZE(clips))
			{
				clips[depth] = item.rect;
				if(depth)
				{
					ClipBox(clips[depth], clips[depth - 1]);
				}
			}
			++depth;
			// Positioned descendants can be hoisted into separate stacking layers.
			// Each copy of their owner's clip carries the same scroll box index.
			if(item.index == clip->index)
			{
				active = depth;
			}
		}
	}
	return true;
}

bool CTritonDisplayList::ScrollbarPoint (sysint element, UINT axis, FLOAT x, FLOAT y, FLOAT scrollX, FLOAT scrollY,
	bool captured, FLOAT& position, FLOAT& start, FLOAT& size, FLOAT& travel) const
{
	for(sysint i = 0; i + 1 < m_aPaint.Length(); ++i)
	{
		const PaintItem& item = m_aPaint[i];
		if(item.kind == PaintItem::ScrollTrack && item.hitElement == element + 1 && item.index == static_cast<sysint>(axis))
		{
			D2D1_POINT_2F pt = D2D1::Point2F(item.fFixed ? x : x + scrollX, item.fFixed ? y : y + scrollY);
			const D2D1_RECT_F& r = item.rect;
			const D2D1_RECT_F& thumb = m_aPaint[i + 1].rect;
			if((item.fAffine && !MapFromAffine(item.affine, pt)) ||
				(!captured && (pt.x < r.left || pt.x >= r.right || pt.y < r.top || pt.y >= r.bottom)))
			{
				return false;
			}
			position = axis ? pt.y - r.top : pt.x - r.left;
			start = axis ? thumb.top - r.top : thumb.left - r.left;
			size = axis ? thumb.bottom - thumb.top : thumb.right - thumb.left;
			travel = (axis ? r.bottom - r.top : r.right - r.left) - size;
			return true;
		}
	}
	return false;
}

bool CTritonDisplayList::RevealAncestors (sysint element, D2D1_RECT_F& target, INT align)
{
	bool moved = false;
	if(!m_scrollBoxes.Length() || element < 0 || element >= m_srContent->ElementCount())
	{
		return false;
	}
	for(sysint i = m_srContent->GetElement(element).iParent; i >= 0; i = m_srContent->GetElement(i).iParent)
	{
		const TritonScrollBox* box = ScrollBox(i);
		const PaintItem* clip = box ? ScrollClip(i) : NULL;
		if(clip)
		{
			D2D1_RECT_F bounds = clip->fAffine ? AffineBounds(clip->rect, clip->affine) : clip->rect;
			FLOAT x = box->offset[0];
			FLOAT y = box->offset[1];
			FLOAT sx = box->length[0] > 0 ? (bounds.right - bounds.left) / box->length[0] : 1;
			FLOAT sy = box->length[1] > 0 ? (bounds.bottom - bounds.top) / box->length[1] : 1;
			if(sx <= 0 || sy <= 0)
			{
				continue;
			}
			FLOAT left = target.left - bounds.left;
			FLOAT right = target.right - bounds.right;
			FLOAT top = target.top - bounds.top;
			FLOAT bottom = target.bottom - bounds.bottom;
			FLOAT dx = min(max(0.0f, min(left, right)), max(left, right));
			FLOAT dy = align < 0 ? top : align > 0 ? bottom : min(max(0.0f, min(top, bottom)), max(top, bottom));
			if(ScrollElement(i, x + dx / sx, y + dy / sy))
			{
				target.left += (x - box->offset[0]) * sx;
				target.right += (x - box->offset[0]) * sx;
				target.top += (y - box->offset[1]) * sy;
				target.bottom += (y - box->offset[1]) * sy;
				moved = true;
			}
			ClipBox(target, bounds);
		}
		if(CssFixed == m_srContent->GetElement(i).style.position)
		{
			break;
		}
	}
	return moved;
}

HRESULT CTritonDisplayList::ReadElementOverflow (sysint index, const RECT& client, LONG& width, LONG& height) const
{
	HRESULT hr = S_OK;
	width = client.right - client.left;
	height = client.bottom - client.top;
	CheckIf(!m_srContent || index < 0 || index >= m_srContent->ElementCount(), E_INVALIDARG);
	UINT first;
	UINT last;
	m_srContent->TextBounds(index, first, last);
	for(sysint i = 0; i < m_aPaint.Length(); ++i)
	{
		const PaintItem& item = m_aPaint[i];
		CheckIf(!(i % 64) && !m_srContent->DomArena()->Permitted(), E_ABORT);
		if(item.fFixed)
		{
			continue;
		}
		D2D1_RECT_F box = item.rect;
		if(item.kind == PaintItem::Text)
		{
			const TextFragment& run = m_aText[item.index];
			if(run.ichText < first || run.ichText + run.cchText > last)
			{
				continue;
			}
			box = D2D1::RectF(run.x, run.y, run.x + run.rWidth, run.y + run.rHeight);
		}
		else
		{
			sysint parent = item.hitElement - 1;
			if(parent <= index || parent >= m_srContent->ElementCount())
			{
				continue;
			}
			while(parent > index)
			{
				parent = m_srContent->GetElement(parent).iParent;
			}
			if(parent != index)
			{
				continue;
			}
		}
		if(item.fAffine)
		{
			box = AffineBounds(box, item.affine);
		}
		width = max(width, static_cast<LONG>(ceilf(box.right)) - client.left);
		height = max(height, static_cast<LONG>(ceilf(box.bottom)) - client.top);
	}

Cleanup:
	return hr;
}

D2D1_SIZE_F CTritonDisplayList::GetScrollExtent () const
{
	D2D1_SIZE_F extent = D2D1::SizeF(0.0f, m_rHeight);
	D2D1_RECT_F limits[512];
	sysint depth = 0;
	for(sysint i = 0; i < m_aPaint.Length(); i++)
	{
		const PaintItem& item = m_aPaint[i];
		D2D1_RECT_F rect = item.rect;
		if(PaintItem::Text == item.kind)
		{
			const TextFragment& text = m_aText[item.index];
			rect = D2D1::RectF(text.x, text.y, text.x + text.rWidth, text.y + text.rHeight);
			ClipBox(rect, text.clip);
		}
		if(item.fAffine)
		{
			rect = AffineBounds(rect, item.affine);
		}
		if(0 < depth && depth <= static_cast<sysint>(ARRAYSIZE(limits)))
		{
			ClipBox(rect, limits[depth - 1]);
		}
		if(PaintItem::BeginClip == item.kind)
		{
			if(depth < static_cast<sysint>(ARRAYSIZE(limits)))
			{
				limits[depth] = rect;
			}
			depth++;
		}
		else if(PaintItem::EndClip == item.kind)
		{
			depth = max(0, depth - 1);
		}
		else if(!item.fFixed && rect.left <= rect.right && rect.top <= rect.bottom)
		{
			extent.width = max(extent.width, rect.right);
			extent.height = max(extent.height, rect.bottom);
		}
	}
	return extent;
}

HRESULT CTritonDisplayList::GetWindowBoxes (TArray<TritonFormBox>& boxes, bool fFrames) const
{
	HRESULT hr = S_OK;
	TArray<D2D1_RECT_F> clips;
	boxes.Clear();
	for(sysint i = 0; i < m_aPaint.Length(); i++)
	{
		const PaintItem& item = m_aPaint[i];
		if(PaintItem::BeginClip == item.kind)
		{
			D2D1_RECT_F clip = item.rect;
			if(item.fAffine)
			{
				clip = AffineBounds(clip, item.affine);
			}
			if(clips.Length())
			{
				ClipBox(clip, clips[clips.Length() - 1]);
			}
			Check(clips.Append(clip));
		}
		else if(PaintItem::EndClip == item.kind && clips.Length())
		{
			clips.Remove(clips.Length() - 1, NULL);
		}
		else if((fFrames ? PaintItem::InlineFrame : PaintItem::FormControl) == item.kind)
		{
			TritonFormBox box = {item.index, item.rect, item.rect, item.fFixed};
			if(item.fAffine)
			{
				box.rect = AffineBounds(box.rect, item.affine);
				box.clip = box.rect;
			}
			if(clips.Length())
			{
				ClipBox(box.clip, clips[clips.Length() - 1]);
			}
			Check(boxes.Append(box));
		}
	}

Cleanup:
	return hr;
}

bool CTritonDisplayList::GetFormTextBox (sysint field, TritonFormTextBox& box, bool text) const
{
	for(sysint i = 0; i < m_aPaint.Length(); i++)
	{
		const PaintItem& item = m_aPaint[i];
		if(PaintItem::FormControl == item.kind && item.index == field && (!text || item.controlText))
		{
			box.layout = item.controlText ? m_aControlText[item.controlText - 1].layout : NULL;
			box.rect = item.rect;
			if(text)
			{
				InsetNumberText(m_srContent->Forms()->Control(field), m_srContent->GetElement(
					m_srContent->Forms()->Control(field).element).style, box.rect);
			}
			box.affine = item.affine;
			box.transformed = item.fAffine;
			box.fixed = item.fFixed;
			return true;
		}
	}
	return false;
}

HRESULT CTritonDisplayList::PrepareFormComposition (const CTritonGraphics& graphics, const TritonSelectionGeometry& geometry,
	IDWriteTextLayout** result)
{
	HRESULT hr;
	TritonFormTextBox box;
	TStackRef<IDWriteTextLayout> layout;
	const sysint index = geometry.formField - 1;
	*result = NULL;
	CheckIfIgnore(!geometry.formComposition || !m_srContent || !GetFormTextBox(index, box), S_FALSE);
	{
		const TritonFormControl& field = m_srContent->Forms()->Control(index);
		const TritonComputedStyle& style = m_srContent->GetElement(field.element).style;
		Check(CreateFormTextLayout(*m_srContent, graphics, field, style, box.rect.right - box.rect.left, box.rect.bottom - box.rect.top,
			geometry.formComposition, &layout));
		if(layout && geometry.formCompositionEnd > geometry.formCompositionStart)
		{
			const DWRITE_TEXT_RANGE range = {geometry.formCompositionStart, geometry.formCompositionEnd - geometry.formCompositionStart};
			Check(layout->SetUnderline(TRUE, range));
		}
		*result = layout.Detach();
	}

Cleanup:
	return hr;
}

DWORD CTritonDisplayList::GetBackground () const
{
	return m_background;
}

bool CTritonDisplayList::HasText () const
{
	return 0 < m_aText.Length();
}

CTritonTargetBitmaps::CTritonTargetBitmaps () : m_bytes(0)
{
}

CTritonTargetBitmaps::~CTritonTargetBitmaps ()
{
	Clear();
}

ID2D1Bitmap* CTritonTargetBitmaps::Find (IWICBitmapSource* source) const
{
	for(sysint i = 0; i < m_entries.Length(); i++)
	{
		if(m_entries[i].source == source)
		{
			return m_entries[i].bitmap;
		}
	}
	return NULL;
}

bool CTritonTargetBitmaps::Remember (IWICBitmapSource* source, ID2D1Bitmap* bitmap)
{
	const ULONG limit = 32 * 1024 * 1024;
	D2D1_SIZE_U size = bitmap->GetPixelSize();
	ULONGLONG bytes = static_cast<ULONGLONG>(size.width) * size.height * 4;
	if(m_entries.Length() >= 64 || bytes > limit - m_bytes)
	{
		return false;
	}
	Entry entry = {source, bitmap};
	if(FAILED(m_entries.Append(entry)))
	{
		return false;
	}
	source->AddRef();
	bitmap->AddRef();
	m_bytes += static_cast<ULONG>(bytes);
	return true;
}

VOID CTritonTargetBitmaps::Clear ()
{
	for(sysint i = 0; i < m_entries.Length(); i++)
	{
		m_entries[i].bitmap->Release();
		m_entries[i].source->Release();
	}
	m_entries.Clear();
	m_bytes = 0;
}

VOID TransformTritonViewportClip (const D2D1_RECT_F& rect, const D2D1_MATRIX_3X2_F& matrix, TritonViewportClip& clip)
{
	const D2D1::Matrix3x2F& affine = *D2D1::Matrix3x2F::ReinterpretBaseType(&matrix);
	const bool reflected = matrix._11 * matrix._22 < matrix._12 * matrix._21;
	clip.points[0] = affine.TransformPoint(D2D1::Point2F(rect.left, rect.top));
	clip.points[reflected ? 3 : 1] = affine.TransformPoint(D2D1::Point2F(rect.right, rect.top));
	clip.points[2] = affine.TransformPoint(D2D1::Point2F(rect.right, rect.bottom));
	clip.points[reflected ? 1 : 3] = affine.TransformPoint(D2D1::Point2F(rect.left, rect.bottom));
}

static D2D1_RECT_F IntersectTransformedRect (const D2D1_RECT_F& rect, const D2D1_MATRIX_3X2_F& matrix, const D2D1_RECT_F& clip)
{
	const D2D1_RECT_F bounds = AffineBounds(rect, matrix);
	return D2D1::RectF(max(clip.left, bounds.left), max(clip.top, bounds.top),
		min(clip.right, bounds.right), min(clip.bottom, bounds.bottom));
}

static D2D1_COLOR_F ViewportBackground (DWORD value)
{
	D2D1_COLOR_F color = D2D1::ColorF(value >> 8, (value & 0xff) / 255.0f);
	color.r = 1.0f - (1.0f - color.r) * color.a;
	color.g = 1.0f - (1.0f - color.g) * color.a;
	color.b = 1.0f - (1.0f - color.b) * color.a;
	color.a = 1.0f;
	return color;
}

class CTritonD2DRenderSink;
static VOID ReplayScreenViewport (CTritonD2DRenderSink& sink, ID2D1RenderTarget* target, ID2D1SolidColorBrush* brush,
	IDWriteFactory* write, const CTritonDisplayList& display, FLOAT scrollX, FLOAT scrollY, FLOAT width, FLOAT height,
	const TArray<TritonSelectionBox>& boxes, const TritonSelectionGeometry* selection, bool local);

class CTritonD2DRenderSink : public ITritonRenderSink
{
private:
	struct BitmapCache
	{
		IWICBitmapSource* pImage;
		ID2D1Bitmap* pBitmap;
	};
	ID2D1RenderTarget* m_pTarget;
	ID2D1SolidColorBrush* m_pTextBrush;
	IDWriteFactory* m_pWrite;
	FLOAT m_rScroll;
	FLOAT m_rOriginalScroll;
	FLOAT m_scrollX;
	FLOAT m_originalScrollX;
	D2D1_DRAW_TEXT_OPTIONS m_eTextOptions;
	HRESULT m_hr;
	bool m_fAffine;
	bool m_print;
	ITritonPrintGlyphSink* m_printGlyphSink;
	CTritonTargetBitmaps* m_cachedBitmaps;
	TArray<BitmapCache> m_bitmaps;
	ID2D1Layer* m_layers[512];
	UINT m_cLayers;
	UINT m_cSkippedLayers;
	bool m_clipLayers[512];
	UINT m_cClips;
	UINT m_cSkippedClips;
	ITritonFramePresenter* m_presenter;
	const CTritonTextContent* m_content;
	D2D1::Matrix3x2F m_toRoot;
	D2D1_RECT_F m_viewClip;
	D2D1_RECT_F m_clipBounds[512];
	TArray<TritonViewportClip>& m_rotatedClips;
	CTritonD2DRenderSink& operator= (const CTritonD2DRenderSink&);

	const D2D1_RECT_F& RootClip () const
	{
		return m_cClips ? m_clipBounds[m_cClips - 1] : m_viewClip;
	}

	D2D1_RECT_F Offset (const D2D1_RECT_F& rect) const
	{
		return D2D1::RectF(rect.left - m_scrollX, rect.top - m_rScroll, rect.right - m_scrollX, rect.bottom - m_rScroll);
	}

	VOID PushEffect (FLOAT opacity, const D2D1_RECT_F* pRect, FLOAT radius)
	{
		if(m_cLayers == ARRAYSIZE(m_layers) || FAILED(m_hr))
		{
			m_cSkippedLayers++;
			return;
		}
		TStackRef<ID2D1Layer> srLayer;
		TStackRef<ID2D1RoundedRectangleGeometry> srGeometry;
		m_hr = m_pTarget->CreateLayer(&srLayer);
		if(SUCCEEDED(m_hr) && pRect)
		{
			TStackRef<ID2D1Factory> srFactory;
			m_pTarget->GetFactory(&srFactory);
			m_hr = srFactory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(Offset(*pRect), radius, radius), &srGeometry);
		}
		if(SUCCEEDED(m_hr))
		{
			D2D1_LAYER_PARAMETERS params = D2D1::LayerParameters(D2D1::InfiniteRect(), srGeometry,
				D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), opacity);
			m_pTarget->PushLayer(params, srLayer);
			m_layers[m_cLayers++] = srLayer.Detach();
		}
		else
		{
			m_cSkippedLayers++;
		}
	}

	VOID PopEffect ()
	{
		if(m_cSkippedLayers)
		{
			m_cSkippedLayers--;
		}
		else
		{
			m_pTarget->PopLayer();
			m_layers[--m_cLayers]->Release();
		}
	}

public:
	CTritonD2DRenderSink (ID2D1RenderTarget* pTarget, ID2D1SolidColorBrush* pTextBrush, IDWriteFactory* pWrite,
		FLOAT rScroll, bool fColorFonts, FLOAT scrollX, CTritonTargetBitmaps* cachedBitmaps, TArray<TritonViewportClip>& rotatedClips,
		bool print = false, ITritonPrintGlyphSink* glyphSink = NULL, ITritonFramePresenter* presenter = NULL,
		const CTritonTextContent* content = NULL, const TritonFrameViewport* viewport = NULL) :
		m_pTarget(pTarget),
		m_pTextBrush(pTextBrush),
		m_pWrite(pWrite),
		m_rScroll(rScroll),
		m_rOriginalScroll(rScroll),
		m_scrollX(scrollX),
		m_originalScrollX(scrollX),
		m_eTextOptions(fColorFonts ? D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT : D2D1_DRAW_TEXT_OPTIONS_NONE),
		m_hr(S_OK),
		m_fAffine(false),
		m_print(print),
		m_printGlyphSink(glyphSink),
		m_cachedBitmaps(cachedBitmaps),
		m_cLayers(0),
		m_cSkippedLayers(0),
		m_cClips(0),
		m_cSkippedClips(0),
		m_presenter(presenter),
		m_content(content),
		m_toRoot(D2D1::Matrix3x2F::Identity()),
		m_rotatedClips(rotatedClips)
	{
		if(viewport)
		{
			m_toRoot = *D2D1::Matrix3x2F::ReinterpretBaseType(&viewport->toRoot);
			m_viewClip = viewport->rootClip;
		}
		else
		{
			D2D1_SIZE_F size = pTarget->GetSize();
			m_viewClip = D2D1::RectF(0.0f, 0.0f, size.width, size.height);
		}
	}

	~CTritonD2DRenderSink ()
	{
		for(sysint i = 0; i < m_bitmaps.Length(); i++)
		{
			m_bitmaps[i].pBitmap->Release();
		}
	}

	static D2D1_COLOR_F Color (DWORD value)
	{
		return D2D1::ColorF(value >> 8, (value & 0xff) / 255.0f);
	}

	virtual VOID DrawTextFragment (FLOAT x, FLOAT y, IDWriteTextLayout* pLayout, DWORD color,
		const TritonTextColor* pOverrides, sysint cOverrides)
	{
		if(FAILED(m_hr))
		{
			return;
		}
		for(sysint i = 0; i < cOverrides; i++)
		{
			if(pOverrides[i].baselineShift)
			{
				const TritonTextPaintRange range = {0, UINT_MAX};
				IDWriteFactory2* write = (m_eTextOptions & D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT) ?
					static_cast<IDWriteFactory2*>(m_pWrite) : NULL;
				m_hr = PrepareTritonTextEffects(pLayout, pOverrides, cOverrides);
				if(SUCCEEDED(m_hr))
				{
					m_pTextBrush->SetColor(Color(color));
					m_hr = DrawTritonTextRuns(m_pTarget, write, pLayout, D2D1::Point2F(x - m_scrollX, y - m_rScroll),
						m_pTextBrush, NULL, range);
				}
				for(sysint j = 0; j < cOverrides; j++)
					pLayout->SetDrawingEffect(NULL, pOverrides[j].range);
				return;
			}
		}
		sysint i = 0;
		for(; i < cOverrides; i++)
		{
			TStackRef<ID2D1SolidColorBrush> srBrush;
			m_hr = m_pTarget->CreateSolidColorBrush(Color(pOverrides[i].color), &srBrush);
			if(SUCCEEDED(m_hr))
			{
				m_hr = pLayout->SetDrawingEffect(srBrush, pOverrides[i].range);
			}
			if(FAILED(m_hr))
			{
				break;
			}
		}
		if(SUCCEEDED(m_hr))
		{
			m_pTextBrush->SetColor(Color(color));
			m_pTarget->DrawTextLayout(D2D1::Point2F(x - m_scrollX, y - m_rScroll), pLayout, m_pTextBrush, m_eTextOptions);
		}
		while(i-- > 0)
		{
			pLayout->SetDrawingEffect(NULL, pOverrides[i].range);
		}
	}

	virtual VOID DrawTextRuns (FLOAT x, FLOAT y, IDWriteTextLayout* layout, DWORD color,
		const TritonTextColor*, sysint, const TritonTextPaintRange& range)
	{
		if(SUCCEEDED(m_hr) && m_print)
		{
			m_pTextBrush->SetColor(Color(color));
			m_hr = DrawTritonTextRuns(m_pTarget, static_cast<IDWriteFactory2*>(m_pWrite), layout,
				D2D1::Point2F(x, y), m_pTextBrush, m_printGlyphSink, range);
		}
	}

	virtual VOID FillBox (const D2D1_RECT_F& rect, DWORD color)
	{
		m_pTextBrush->SetColor(Color(color));
		m_pTarget->FillRectangle(Offset(rect), m_pTextBrush);
	}

	virtual VOID DrawSpellingMark (const D2D1_RECT_F& rect, TritonWritingMode mode)
	{
		D2D1_RECT_F bounds = Offset(rect);
		bool vertical = CssHorizontal != mode;
		FLOAT start = vertical ? bounds.top : bounds.left;
		FLOAT end = vertical ? bounds.bottom : bounds.right;
		if(!m_fAffine)
		{
			D2D1_SIZE_F size = m_pTarget->GetSize();
			start = max(0.0f, start);
			end = min(vertical ? size.height : size.width, end);
		}
		FLOAT baseline = vertical ? (CssVerticalRight == mode ? bounds.right - 1.5f : bounds.left + 1.5f) : bounds.bottom - 1.5f;
		FLOAT step = max(2.0f, (end - start) / 2048.0f);
		FLOAT from = baseline - 0.65f;
		FLOAT to = baseline + 0.65f;
		m_pTextBrush->SetColor(Color(0xc21920ff));
		for(FLOAT at = start; at < end;)
		{
			FLOAT next = min(at + step, end);
			if(next <= at)
			{
				break;
			}
			FLOAT edge = from + (to - from) * (next - at) / step;
			D2D1_POINT_2F a = vertical ? D2D1::Point2F(from, at) : D2D1::Point2F(at, from);
			D2D1_POINT_2F b = vertical ? D2D1::Point2F(edge, next) : D2D1::Point2F(next, edge);
			m_pTarget->DrawLine(a, b, m_pTextBrush, 1.0f);
			at = next;
			FLOAT previous = from;
			from = to;
			to = previous;
		}
	}

	virtual VOID DrawImage (const D2D1_RECT_F& rect, IWICBitmapSource* pImage)
	{
		if(SUCCEEDED(m_hr))
		{
			if(m_cachedBitmaps)
			{
				ID2D1Bitmap* bitmap = m_cachedBitmaps->Find(pImage);
				if(bitmap)
				{
					m_pTarget->DrawBitmap(bitmap, Offset(rect));
					return;
				}
			}
			for(sysint i = 0; i < m_bitmaps.Length(); i++)
			{
				if(m_bitmaps[i].pImage == pImage)
				{
					m_pTarget->DrawBitmap(m_bitmaps[i].pBitmap, Offset(rect));
					return;
				}
			}
			TStackRef<ID2D1Bitmap> srBitmap;
			m_hr = m_pTarget->CreateBitmapFromWicBitmap(pImage, NULL, &srBitmap);
			if(SUCCEEDED(m_hr))
			{
				m_pTarget->DrawBitmap(srBitmap, Offset(rect));
				if(!m_cachedBitmaps || !m_cachedBitmaps->Remember(pImage, srBitmap))
				{
					BitmapCache entry = {pImage, srBitmap};
					if(SUCCEEDED(m_bitmaps.Append(entry)))
					{
						srBitmap.Detach();
					}
				}
			}
		}
	}

	virtual VOID DrawSvg (const D2D1_RECT_F& rect, const CTritonSvg& svg, DWORD color)
	{
		if(SUCCEEDED(m_hr))
		{
			m_hr = svg.Draw(m_pTarget, m_pWrite, Offset(rect), color);
		}
	}


	virtual VOID FillGradient (const D2D1_RECT_F& rect, const TritonGradientGeometry& geometry,
		const D2D1_GRADIENT_STOP* pStops, UINT count, bool fRadial)
	{
		if(FAILED(m_hr))
		{
			return;
		}
		D2D1_RECT_F box = Offset(rect);
		if(1 == count)
		{
			m_pTextBrush->SetColor(pStops[0].color);
			m_pTarget->FillRectangle(box, m_pTextBrush);
			return;
		}
		TStackRef<ID2D1GradientStopCollection> srStops;
		m_hr = m_pTarget->CreateGradientStopCollection(pStops, count, D2D1_GAMMA_2_2,
			geometry.fWrap ? D2D1_EXTEND_MODE_WRAP : D2D1_EXTEND_MODE_CLAMP, &srStops);
		if(SUCCEEDED(m_hr))
		{
			D2D1_POINT_2F start = D2D1::Point2F(geometry.start.x - m_scrollX, geometry.start.y - m_rScroll);
			if(fRadial)
			{
				TStackRef<ID2D1RadialGradientBrush> srBrush;
				D2D1_RADIAL_GRADIENT_BRUSH_PROPERTIES properties = D2D1::RadialGradientBrushProperties(start,
					D2D1::Point2F(), geometry.radiusX, geometry.radiusY);
				m_hr = m_pTarget->CreateRadialGradientBrush(properties, srStops, &srBrush);
				if(SUCCEEDED(m_hr))
				{
					m_pTarget->FillRectangle(box, srBrush);
				}
			}
			else
			{
				TStackRef<ID2D1LinearGradientBrush> srBrush;
				D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES properties = D2D1::LinearGradientBrushProperties(start,
					D2D1::Point2F(geometry.end.x - m_scrollX, geometry.end.y - m_rScroll));
				m_hr = m_pTarget->CreateLinearGradientBrush(properties, srStops, &srBrush);
				if(SUCCEEDED(m_hr))
				{
					m_pTarget->FillRectangle(box, srBrush);
				}
			}
		}
	}

	virtual VOID PushOpacity (FLOAT opacity)
	{
		PushEffect(opacity, NULL, 0.0f);
	}

	virtual VOID PopOpacity ()
	{
		PopEffect();
	}

	virtual VOID PushRoundedClip (const D2D1_RECT_F& rect, FLOAT radius)
	{
		PushEffect(1.0f, &rect, radius);
	}

	virtual VOID PopRoundedClip ()
	{
		PopEffect();
	}

	virtual VOID StrokeRoundedBox (const D2D1_RECT_F& rect, FLOAT radius, FLOAT width, DWORD color)
	{
		D2D1_RECT_F box = Offset(rect);
		const FLOAT inset = min(width * 0.5f, min(box.right - box.left, box.bottom - box.top) * 0.5f);
		box.left += inset;
		box.top += inset;
		box.right -= inset;
		box.bottom -= inset;
		const FLOAT middleRadius = max(0.0f, radius - inset);
		m_pTextBrush->SetColor(Color(color));
		m_pTarget->DrawRoundedRectangle(D2D1::RoundedRect(box, middleRadius, middleRadius), m_pTextBrush, width);
	}

	virtual VOID FillDot (const D2D1_RECT_F& rect, DWORD color)
	{
		D2D1_RECT_F bounds = Offset(rect);
		D2D1_ELLIPSE dot = D2D1::Ellipse(D2D1::Point2F((bounds.left + bounds.right) * 0.5f, (bounds.top + bounds.bottom) * 0.5f),
			(bounds.right - bounds.left) * 0.5f, (bounds.bottom - bounds.top) * 0.5f);
		m_pTextBrush->SetColor(Color(color));
		m_pTarget->FillEllipse(dot, m_pTextBrush);
	}

	virtual bool DrawInlineFrame (sysint element, const D2D1_RECT_F& rect)
	{
		if(!m_presenter || !m_content || FAILED(m_hr))
		{
			return false;
		}
		TritonFrameViewport viewport;
		viewport.width = rect.right - rect.left;
		viewport.height = rect.bottom - rect.top;
		if(viewport.width <= 0.0f || viewport.height <= 0.0f)
		{
			return true;
		}
		D2D1::Matrix3x2F parent;
		m_pTarget->GetTransform(&parent);
		const D2D1_RECT_F box = Offset(rect);
		viewport.toRoot = D2D1::Matrix3x2F::Translation(box.left, box.top) * parent;
		viewport.rootClip = IntersectTransformedRect(box, parent, RootClip());
		const D2D1_MATRIX_3X2_F& matrix = viewport.toRoot;
		const FLOAT determinant = matrix._11 * matrix._22 - matrix._12 * matrix._21;
		if(viewport.rootClip.left >= viewport.rootClip.right || viewport.rootClip.top >= viewport.rootClip.bottom ||
			0.0f == determinant)
		{
			return true;
		}
		viewport.fromRoot = D2D1::Matrix3x2F(matrix._22 / determinant, -matrix._12 / determinant,
			-matrix._21 / determinant, matrix._11 / determinant,
			(matrix._21 * matrix._32 - matrix._22 * matrix._31) / determinant,
			(matrix._12 * matrix._31 - matrix._11 * matrix._32) / determinant);
		const CTritonDisplayList* display = NULL;
		FLOAT scrollX = 0.0f;
		FLOAT scrollY = 0.0f;
		TritonViewportPaint paint;
		PushClip(rect);
		if(FAILED(m_hr) || S_OK != m_presenter->PrepareFrame(*m_content, element, viewport, m_rotatedClips,
			&display, scrollX, scrollY, paint) || !display)
		{
			PopClip();
			return false;
		}
		if(SUCCEEDED(m_hr))
		{
			m_pTextBrush->SetColor(ViewportBackground(display->GetBackground()));
			m_pTarget->FillRectangle(box, m_pTextBrush);
			m_pTarget->SetTransform(viewport.toRoot);
			CTritonD2DRenderSink child(m_pTarget, m_pTextBrush, m_pWrite, scrollY,
				0 != (m_eTextOptions & D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT), scrollX, m_cachedBitmaps, m_rotatedClips,
				false, NULL, m_presenter, display->Content(), &viewport);
			TArray<TritonSelectionBox> boxes;
			const TritonSelectionGeometry& selection = paint.selection;
			if(selection.anchor != selection.focus)
			{
				display->GetSelectionBoxes(min(selection.anchor, selection.focus), max(selection.anchor, selection.focus),
					scrollY, scrollY + viewport.height, boxes);
			}
			ReplayScreenViewport(child, m_pTarget, m_pTextBrush, m_pWrite, *display, scrollX, scrollY,
				viewport.width, viewport.height, boxes, &selection, true);
			child.SetFixed(true);
			child.SetAffine(NULL);
			for(UINT axis = 0; axis < ARRAYSIZE(paint.scrollbars); axis++)
			{
				const TritonViewportScrollbar& bar = paint.scrollbars[axis];
				if(bar.limit > 0.0f)
				{
					child.FillBox(bar.track, 0xededede8);
					child.FillBox(bar.thumb, 0x808080ee);
				}
			}
			m_hr = child.Status();
			m_pTarget->SetTransform(parent);
		}
		PopClip();
		return true;
	}

	virtual VOID PushClip (const D2D1_RECT_F& rect)
	{
		if(m_cClips == ARRAYSIZE(m_clipLayers))
		{
			m_cSkippedClips++;
			m_hr = E_FAIL;
			return;
		}
		D2D1_MATRIX_3X2_F matrix;
		m_pTarget->GetTransform(&matrix);
		bool transformed = matrix._12 != 0.0f || matrix._21 != 0.0f;
		if(m_presenter)
		{
			const D2D1_RECT_F box = Offset(rect);
			m_clipBounds[m_cClips] = IntersectTransformedRect(box, matrix, RootClip());
			if(transformed)
			{
				TritonViewportClip clip;
				TransformTritonViewportClip(box, matrix, clip);
				const HRESULT hr = m_rotatedClips.Append(clip);
				if(FAILED(hr))
				{
					m_hr = hr;
					m_cSkippedClips++;
					return;
				}
			}
		}
		m_clipLayers[m_cClips++] = transformed;
		if(transformed)
		{
			PushEffect(1.0f, &rect, 0.0f);
		}
		else
		{
			m_pTarget->PushAxisAlignedClip(Offset(rect), D2D1_ANTIALIAS_MODE_ALIASED);
		}
	}

	virtual VOID PopClip ()
	{
		if(m_cSkippedClips)
		{
			m_cSkippedClips--;
		}
		else if(m_clipLayers[--m_cClips])
		{
			if(m_presenter)
			{
				m_rotatedClips.Remove(m_rotatedClips.Length() - 1, NULL);
			}
			PopEffect();
		}
		else
		{
			m_pTarget->PopAxisAlignedClip();
		}
	}

	virtual VOID SetFixed (bool fFixed)
	{
		m_rScroll = fFixed ? 0.0f : m_rOriginalScroll;
		m_scrollX = fFixed ? 0.0f : m_originalScrollX;
	}

	virtual VOID SetAffine (const D2D1_MATRIX_3X2_F* affine)
	{
		if(affine)
		{
			D2D1::Matrix3x2F matrix = *D2D1::Matrix3x2F::ReinterpretBaseType(affine);
			matrix._31 += m_scrollX * matrix._11 + m_rScroll * matrix._21 - m_scrollX;
			matrix._32 += m_scrollX * matrix._12 + m_rScroll * matrix._22 - m_rScroll;
			m_pTarget->SetTransform(matrix * m_toRoot);
		}
		else if(m_fAffine)
		{
			m_pTarget->SetTransform(m_toRoot);
		}
		m_fAffine = NULL != affine;
	}

	HRESULT Status () const
	{
		return m_hr;
	}
};

HRESULT DrawTritonPrintPage (const CTritonPaginatedDocument& document, UINT page, ID2D1RenderTarget* target,
	ITritonPrintGlyphSink* glyphSink)
{
	HRESULT hr;
	TStackRef<ID2D1SolidColorBrush> brush;
	Check(target->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::Black), &brush));
	{
		TArray<TritonViewportClip> clips;
		CTritonD2DRenderSink sink(target, brush, document.PrintWrite(), 0.0f, true, 0.0f, NULL, clips, true, glyphSink);
		target->SetTransform(D2D1::IdentityMatrix());
		target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
		Check(document.ReplayPage(page, sink));
		hr = sink.Status();
	}

Cleanup:
	return hr;
}

UINT TritonResizeHandle (const RECT& bounds, UINT index, RECT& handle)
{
	static const UINT edges[] = {TritonResizeWidth, TritonResizeHeight, TritonResizeWidth | TritonResizeHeight};
	if(index >= ARRAYSIZE(edges))
	{
		return 0;
	}
	UINT edge = edges[index];
	LONG x = edge & TritonResizeWidth ? bounds.right : bounds.left + (bounds.right - bounds.left) / 2;
	LONG y = edge & TritonResizeHeight ? bounds.bottom : bounds.top + (bounds.bottom - bounds.top) / 2;
	SetRect(&handle, x - 3, y - 3, x + 4, y + 4);
	return edge;
}

static VOID DrawObjectOutlines (ID2D1RenderTarget* target, ID2D1SolidColorBrush* brush, const TritonSelectionGeometry& selection, bool local)
{
	FLOAT dpiX;
	FLOAT dpiY;
	target->GetDpi(&dpiX, &dpiY);
	FLOAT x = local ? 1.0f : 96.0f / dpiX;
	FLOAT y = local ? 1.0f : 96.0f / dpiY;
	COLORREF accent = GetSysColor(COLOR_HIGHLIGHT);
	D2D1_COLOR_F previous = brush->GetColor();
	brush->SetColor(D2D1::ColorF(GetRValue(accent) / 255.0f, GetGValue(accent) / 255.0f, GetBValue(accent) / 255.0f));
	for(UINT i = 0; i < selection.objectCount; i++)
	{
		const RECT& box = selection.objectOutlines[i];
		target->DrawRectangle(D2D1::RectF(box.left * x, box.top * y, box.right * x, box.bottom * y), brush, x);
		if(selection.resizeHandles)
		{
			RECT handle;
			for(UINT j = 0; TritonResizeHandle(box, j, handle); j++)
			{
				target->FillRectangle(D2D1::RectF(handle.left * x, handle.top * y, handle.right * x, handle.bottom * y), brush);
			}
		}
	}
	brush->SetColor(previous);
}

static VOID DrawComposition (ID2D1RenderTarget* target, ID2D1SolidColorBrush* brush, IDWriteFactory* write,
	const CTritonDisplayList& display, const TritonSelectionGeometry& selection, FLOAT scrollX, FLOAT scrollY)
{
	TStackRef<IDWriteTextFormat> format;
	TStackRef<IDWriteTextLayout> layout;
	D2D1_RECT_F caret = D2D1::RectF(3.0f, 3.0f, 4.0f, 20.0f);
	bool fixed = false;
	display.GetCaretBox(selection.compositionStart, false, &caret, &fixed);
	FLOAT height = max(12.0f, caret.bottom - caret.top);
	if(!fixed)
	{
		caret.left -= scrollX;
		caret.top -= scrollY;
	}
	FLOAT width = max(2.0f, target->GetSize().width - max(0.0f, caret.left));
	if(FAILED(write->CreateTextFormat(L"Segoe UI", NULL, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
		DWRITE_FONT_STRETCH_NORMAL, height * 0.8f, L"", &format)) ||
		FAILED(write->CreateTextLayout(selection.composition, selection.compositionLength, format, width, height, &layout)))
	{
		return;
	}
	DWRITE_TEXT_RANGE underline = {0, selection.compositionLength};
	layout->SetUnderline(TRUE, underline);
	DWRITE_TEXT_METRICS metrics;
	if(FAILED(layout->GetMetrics(&metrics)))
	{
		return;
	}
	D2D1_COLOR_F previous = brush->GetColor();
	brush->SetColor(D2D1::ColorF(D2D1::ColorF::White));
	target->FillRectangle(D2D1::RectF(caret.left, caret.top, caret.left + metrics.widthIncludingTrailingWhitespace + 2.0f,
		caret.top + metrics.height), brush);
	brush->SetColor(D2D1::ColorF(D2D1::ColorF::Black));
	target->DrawTextLayout(D2D1::Point2F(caret.left, caret.top), layout, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
	FLOAT x;
	FLOAT y;
	DWRITE_HIT_TEST_METRICS hit;
	UINT cursor = min(selection.compositionLength, selection.compositionCursor);
	if(SUCCEEDED(layout->HitTestTextPosition(cursor, FALSE, &x, &y, &hit)))
	{
		target->FillRectangle(D2D1::RectF(caret.left + x, caret.top + y, caret.left + x + 1.0f, caret.top + y + hit.height), brush);
	}
	brush->SetColor(previous);
}

static VOID ReplayScreenViewport (CTritonD2DRenderSink& sink, ID2D1RenderTarget* pTarget, ID2D1SolidColorBrush* pTextBrush,
	IDWriteFactory* pWrite, const CTritonDisplayList& display, FLOAT scrollX, FLOAT rScroll, FLOAT width, FLOAT height,
	const TArray<TritonSelectionBox>& boxes, const TritonSelectionGeometry* pSelection, bool local)
{
	display.Replay(sink, rScroll, rScroll + height, &boxes, width + scrollX,
		pSelection ? pSelection->markupFirst : 0, pSelection ? pSelection->markupLast : 0, TritonReplayAll, -1,
		pSelection ? pSelection->spelling : NULL, pSelection);
	if(pSelection && pSelection->objectCount)
	{
		DrawObjectOutlines(pTarget, pTextBrush, *pSelection, local);
	}
	else if(pSelection && pSelection->compositionLength && pWrite)
	{
		DrawComposition(pTarget, pTextBrush, pWrite, display, *pSelection, scrollX, rScroll);
	}
	else if(pSelection && pSelection->caret && pSelection->markupFirst == pSelection->markupLast && pSelection->anchor == pSelection->focus)
	{
		D2D1_RECT_F caret;
		bool fFixed;
		if(S_OK == display.GetCaretBox(pSelection->focus, pSelection->trailing, &caret, &fFixed,
			pSelection->atomicCaret - 1, pSelection->afterAtomic))
		{
			sink.SetFixed(fFixed);
			sink.FillBox(caret, 0x000000ff);
		}
	}
	if(pSelection && pSelection->picker && pWrite)
	{
		sink.SetFixed(true);
		sink.SetAffine(NULL);
		display.ReplayPickerView(sink, pWrite, *pSelection->picker);
	}
}

static HRESULT DrawDisplayList (ID2D1RenderTarget* pTarget, ID2D1SolidColorBrush* pTextBrush,
	const CTritonDisplayList& display, FLOAT rScroll, bool fColorFonts, const TritonSelectionGeometry* pSelection, IDWriteFactory* pWrite,
	FLOAT scrollX, CTritonTargetBitmaps* bitmaps, ITritonFramePresenter* presenter = NULL)
{
	HRESULT hr;
	TArray<TritonSelectionBox> boxes;
	TArray<TritonViewportClip> clips;
	CTritonD2DRenderSink sink(pTarget, pTextBrush, pWrite, rScroll, fColorFonts, scrollX, bitmaps, clips,
		false, NULL, presenter, display.Content());
	D2D1_SIZE_F size = pTarget->GetSize();
	const D2D1_COLOR_F background = ViewportBackground(display.GetBackground());
	if(pSelection && pSelection->anchor != pSelection->focus)
	{
		Check(display.GetSelectionBoxes(min(pSelection->anchor, pSelection->focus),
			max(pSelection->anchor, pSelection->focus), rScroll, rScroll + size.height, boxes));
	}
	pTarget->BeginDraw();
	pTarget->Clear(background);
	pTarget->PushAxisAlignedClip(D2D1::RectF(0.0f, 0.0f, size.width, size.height), D2D1_ANTIALIAS_MODE_ALIASED);
	if(presenter)
	{
		presenter->BeginFrameReplay();
	}
	ReplayScreenViewport(sink, pTarget, pTextBrush, pWrite, display, scrollX, rScroll, size.width, size.height, boxes, pSelection, false);
	pTarget->PopAxisAlignedClip();
	hr = pTarget->EndDraw();
	if(SUCCEEDED(hr))
	{
		hr = sink.Status();
	}

Cleanup:
	return hr;
}

HRESULT DrawTritonDisplayList (ID2D1RenderTarget* pTarget, ID2D1SolidColorBrush* pTextBrush,
	const CTritonDisplayList& display, FLOAT rScroll, bool fColorFonts, const TritonSelectionGeometry* pSelection,
	IDWriteFactory* pWrite, FLOAT scrollX)
{
	return DrawDisplayList(pTarget, pTextBrush, display, rScroll, fColorFonts, pSelection, pWrite, scrollX, NULL);
}

UINT CTritonWindowRenderer::GetWindowDpi (HWND hwnd)
{
	if(!m_fDpiApisResolved)
	{
		HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
		if(!hUser32 || FAILED(TGetFunction(hUser32, "GetDpiForWindow", &m_pfnGetDpiForWindow)))
		{
			m_hShcore = LoadLibraryExW(L"shcore.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
			if(m_hShcore)
			{
				TGetFunction(m_hShcore, "GetDpiForMonitor", &m_pfnGetDpiForMonitor);
			}
		}
		m_fDpiApisResolved = true;
	}
	if(m_pfnGetDpiForWindow)
	{
		UINT dpi = m_pfnGetDpiForWindow(hwnd);
		if(dpi)
		{
			return dpi;
		}
	}
	else if(m_pfnGetDpiForMonitor)
	{
		// Per-monitor DPI v1 notifies the top-level host. Resolve the effective
		// monitor DPI when the child next paints, even without a child notification.
		const INT nEffectiveDpi = 0;
		UINT x;
		UINT y;
		HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
		if(SUCCEEDED(m_pfnGetDpiForMonitor(monitor, nEffectiveDpi, &x, &y)) && x)
		{
			return x;
		}
	}
	HDC hdc = GetDC(hwnd);
	if(hdc)
	{
		INT dpi = GetDeviceCaps(hdc, LOGPIXELSX);
		ReleaseDC(hwnd, hdc);
		if(dpi > 0)
		{
			return dpi;
		}
	}
	return 96;
}

CTritonWindowRenderer::CTritonWindowRenderer () :
	m_rWidth(0.0f),
	m_rViewHeight(0.0f),
	m_scrollWidth(0.0f),
	m_scrollHeight(0.0f),
	m_scrollX(0.0f),
	m_rScroll(0.0f),
	m_dpi(0),
	m_dpiOverride(0),
	m_hShcore(NULL),
	m_pfnGetDpiForWindow(NULL),
	m_pfnGetDpiForMonitor(NULL),
	m_fDpiApisResolved(false),
	m_fSoftware(false),
	m_fRendered(false),
	m_recoveryPaints(0),
	m_fRetryPending(false)
{
}

CTritonWindowRenderer::~CTritonWindowRenderer ()
{
	if(m_hShcore)
	{
		FreeLibrary(m_hShcore);
	}
}

HRESULT CTritonWindowRenderer::Initialize ()
{
	return m_graphics.Initialize();
}

VOID CTritonWindowRenderer::DiscardTarget ()
{
	m_bitmaps.Clear();
	m_srTextBrush.Release();
	m_srTarget.Release();
}

VOID CTritonWindowRenderer::ResetWindow ()
{
	DiscardTarget();
	m_display.Clear();
	m_rWidth = 0.0f;
	m_rViewHeight = 0.0f;
	m_scrollWidth = 0.0f;
	m_scrollHeight = 0.0f;
	m_scrollX = 0.0f;
	m_rScroll = 0.0f;
	m_dpi = 0;
	m_dpiOverride = 0;
	m_fSoftware = false;
	m_fRendered = false;
	m_recoveryPaints = 0;
	m_fRetryPending = false;
}

VOID CTritonWindowRenderer::DocumentChanged (HWND hwnd)
{
	m_bitmaps.Clear();
	m_scrollX = 0.0f;
	m_rScroll = 0.0f;
	m_fRendered = false;
	m_recoveryPaints = 0;
	if(hwnd)
	{
		InvalidateRect(hwnd, NULL, FALSE);
	}
}

VOID CTritonWindowRenderer::InvalidateLayout ()
{
	m_bitmaps.Clear();
	m_display.Clear();
}

VOID CTritonWindowRenderer::ReadViewport (HWND hwnd, FLOAT& width, FLOAT& height)
{
	RECT client = {0};
	RECT window = {0};
	width = -1.0f;
	height = -1.0f;
	if(hwnd && GetWindowRect(hwnd, &window) && GetClientRect(hwnd, &client) && client.right > 0 && client.bottom > 0)
	{
		FLOAT scale = 96.0f / (m_dpiOverride ? m_dpiOverride : GetWindowDpi(hwnd));
		width = (window.right - window.left) * scale;
		height = (window.bottom - window.top) * scale;
	}
}

VOID CTritonWindowRenderer::DpiChanged (HWND hwnd, UINT dpi)
{
	m_dpiOverride = dpi;
	m_fRendered = false;
	m_recoveryPaints = 0;
	InvalidateRect(hwnd, NULL, FALSE);
}

VOID CTritonWindowRenderer::DisplayChanged (HWND hwnd)
{
	DiscardTarget();
	m_fRendered = false;
	m_fSoftware = false;
	m_recoveryPaints = 0;
	InvalidateRect(hwnd, NULL, FALSE);
}

VOID CTritonWindowRenderer::RetryPaint (HWND hwnd)
{
	KillTimer(hwnd, RetryTimer);
	if(m_fRetryPending)
	{
		m_fRetryPending = false;
		if(IsWindowVisible(hwnd))
		{
			InvalidateRect(hwnd, NULL, FALSE);
		}
	}
}

HRESULT CTritonWindowRenderer::PrepareTarget (HWND hwnd, const D2D1_SIZE_U& size)
{
	HRESULT hr = S_OK;
	if(!m_srTarget)
	{
		D2D1_RENDER_TARGET_PROPERTIES properties = D2D1::RenderTargetProperties(
			m_fSoftware ? D2D1_RENDER_TARGET_TYPE_SOFTWARE : D2D1_RENDER_TARGET_TYPE_HARDWARE);
		// On child HWNDs, synchronized hardware presentation retained a DWM
		// Event per window even after releasing the target and factory.
		D2D1_HWND_RENDER_TARGET_PROPERTIES window = D2D1::HwndRenderTargetProperties(hwnd, size,
			!m_fSoftware && (GetWindowLongW(hwnd, GWL_STYLE) & WS_CHILD) ?
			D2D1_PRESENT_OPTIONS_IMMEDIATELY : D2D1_PRESENT_OPTIONS_NONE);
		hr = m_graphics.D2D()->CreateHwndRenderTarget(&properties, &window, &m_srTarget);
		if(FAILED(hr) && !m_fSoftware)
		{
			m_fSoftware = true;
			properties.type = D2D1_RENDER_TARGET_TYPE_SOFTWARE;
			window.presentOptions = D2D1_PRESENT_OPTIONS_NONE;
			hr = m_graphics.D2D()->CreateHwndRenderTarget(&properties, &window, &m_srTarget);
		}
		Check(hr);
		Check(m_srTarget->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::Black), &m_srTextBrush));
		OutputDebugStringA(m_fSoftware ? "Triton: Direct2D software HWND target\r\n" : "Triton: Direct2D hardware HWND target\r\n");
	}
	else
	{
		D2D1_SIZE_U current = m_srTarget->GetPixelSize();
		if(current.width != size.width || current.height != size.height)
		{
			Check(m_srTarget->Resize(&size));
		}
	}
	m_srTarget->SetDpi(static_cast<FLOAT>(m_dpi), static_cast<FLOAT>(m_dpi));

Cleanup:
	return hr;
}

HRESULT CTritonWindowRenderer::DrawFrame (ID2D1RenderTarget* pTarget, ID2D1SolidColorBrush* pBrush,
	const CTritonDisplayList& display, FLOAT rScroll, const TritonSelectionGeometry* pSelection)
{
	return DrawDisplayList(pTarget, pBrush, display, rScroll, true, pSelection, m_graphics.DWrite(), m_scrollX, &m_bitmaps);
}

HRESULT CTritonWindowRenderer::Draw (HWND hwnd, const D2D1_SIZE_U& size, const TritonSelectionGeometry* pSelection,
	ITritonFramePresenter* presenter)
{
	HRESULT hr;
	TritonSelectionGeometry composition;
	TStackRef<IDWriteTextLayout> preview;
	if(pSelection && pSelection->formComposition &&
		S_OK == m_display.PrepareFormComposition(m_graphics, *pSelection, &preview))
	{
		composition = *pSelection;
		composition.formCompositionLayout = preview;
		pSelection = &composition;
	}
	for(UINT i = 0;; i++)
	{
		hr = PrepareTarget(hwnd, size);
		if(SUCCEEDED(hr))
		{
			if(m_fRendered && (D2D1_WINDOW_STATE_OCCLUDED & m_srTarget->CheckWindowState()))
			{
				hr = S_FALSE;
			}
			else
			{
				if(presenter)
				{
					hr = DrawDisplayList(m_srTarget, m_srTextBrush, m_display, m_rScroll, true, pSelection,
						m_graphics.DWrite(), m_scrollX, &m_bitmaps, presenter);
				}
				else
				{
					hr = DrawFrame(m_srTarget, m_srTextBrush, m_display, m_rScroll, pSelection);
				}
				if(SUCCEEDED(hr))
				{
					// Consume the state from EndDraw so the next check observes current occlusion.
					m_srTarget->CheckWindowState();
				}
			}
		}
		if(SUCCEEDED(hr))
		{
			break;
		}
		DiscardTarget();
		m_fRendered = false;
		if(i >= 2 || (m_fSoftware && 0 != i))
		{
			break;
		}
		if(D2DERR_RECREATE_TARGET != hr || i)
		{
			m_fSoftware = true;
		}
	}
	return hr;
}

HRESULT CTritonWindowRenderer::HitTestCaret (CTritonTextContent* pContent, INT x, INT y, UINT* pOffset, BOOL* pfTrailing, bool fExact) const
{
	if(!m_dpi || m_display.Content() != pContent)
	{
		return S_FALSE;
	}
	FLOAT scale = 96.0f / m_dpi;
	return m_display.HitTestCaret(x * scale + m_scrollX, y * scale + m_rScroll,
		pOffset, pfTrailing, m_rScroll, fExact, m_scrollX);
}

sysint CTritonWindowRenderer::ElementAtPoint (CTritonTextContent* content, INT x, INT y, bool* text) const
{
	*text = false;
	if(!m_dpi || m_display.Content() != content)
	{
		return -1;
	}
	FLOAT scale = 96.0f / m_dpi;
	return m_display.ElementAtPoint(x * scale, y * scale, m_scrollX, m_rScroll, text);
}

sysint CTritonWindowRenderer::ElementAtCssPoint (CTritonTextContent* content, LONG x, LONG y) const
{
	bool text;
	if(m_display.Content() != content || x < 0 || y < 0 || x >= m_rWidth || y >= m_rViewHeight)
	{
		return -1;
	}
	return m_display.ElementAtPoint(static_cast<FLOAT>(x), static_cast<FLOAT>(y), m_scrollX, m_rScroll, &text);
}

HRESULT CTritonWindowRenderer::GetClippedClientRects (CTritonTextContent* content, sysint element, TArray<RECT>& rects) const
{
	HRESULT hr;
	D2D1_RECT_F clip = D2D1::RectF(0.0f, 0.0f, m_rWidth, m_rViewHeight);
	CheckIf(m_display.Content() != content, E_ABORT);
	// Combine the viewport and ancestor clips once. Apply the intersection
	// to each fragment separately so gaps between lines stay empty.
	m_display.ClipToAncestors(element, clip, m_scrollX, m_rScroll);
	CheckIfIgnore(clip.left >= clip.right || clip.top >= clip.bottom, S_FALSE);
	hr = m_display.GetElementRects(element, m_scrollX, m_rScroll, false, rects, &clip);

Cleanup:
	return hr;
}

HRESULT CTritonWindowRenderer::GetElementRects (CTritonTextContent* content, sysint element, bool layout, TArray<RECT>& rects) const
{
	HRESULT hr = S_OK;
	rects.Clear();
	if(m_display.Content() == content)
	{
		hr = m_display.GetElementRects(element, layout ? 0.0f : m_scrollX, layout ? 0.0f : m_rScroll, layout, rects);
	}
	return hr;
}

UINT CTritonWindowRenderer::LayoutDpi (HWND hwnd)
{
	return m_dpiOverride ? m_dpiOverride : GetWindowDpi(hwnd);
}

HRESULT CTritonWindowRenderer::GetAccessibleTextBoxes (HWND hwnd, CTritonTextContent* content, UINT first, UINT last,
	TArray<TritonAccessibleTextBox>& boxes)
{
	HRESULT hr;
	POINT origin = {0};
	D2D1_RECT_F viewport;
	if(hwnd)
	{
		Check(PrepareContent(hwnd, content));
		CheckIfGetLastError(!ClientToScreen(hwnd, &origin));
	}
	CheckIfIgnore(m_display.Content() != content, S_OK);
	viewport = D2D1::RectF(0.0f, 0.0f, m_rWidth, m_rViewHeight);
	Check(m_display.GetAccessibleTextBoxes(first, last, viewport, m_scrollX, m_rScroll, boxes));
	FLOAT scale = hwnd ? LayoutDpi(hwnd) / 96.0f : 1.0f;
	for(sysint i = 0; i < boxes.Length(); i++)
	{
		D2D1_RECT_F& rect = boxes[i].rect;
		rect.left = origin.x + rect.left * scale;
		rect.top = origin.y + rect.top * scale;
		rect.right = origin.x + rect.right * scale;
		rect.bottom = origin.y + rect.bottom * scale;
	}

Cleanup:
	return hr;
}

HRESULT CTritonWindowRenderer::GetAccessibleLines (HWND hwnd, CTritonTextContent* content, TArray<TritonLineBreak>& lines)
{
	HRESULT hr = S_OK;
	if(hwnd)
	{
		Check(PrepareContent(hwnd, content));
	}
	if(m_display.Content() == content)
	{
		hr = m_display.GetLineBreaks(lines);
	}

Cleanup:
	return hr;
}

HRESULT CTritonWindowRenderer::GetAccessibleTextPoint (HWND hwnd, CTritonTextContent* content, POINT point, UINT& offset)
{
	HRESULT hr = S_OK;
	BOOL trailing;
	if(hwnd)
	{
		Check(PrepareContent(hwnd, content));
	}
	CheckIfIgnore(m_display.Content() != content, S_FALSE);
	FLOAT scale = hwnd ? 96.0f / LayoutDpi(hwnd) : 1.0f;
	hr = m_display.HitTestCaret(point.x * scale + m_scrollX, point.y * scale + m_rScroll,
		&offset, &trailing, m_rScroll, false, m_scrollX);

Cleanup:
	return hr;
}

bool CTritonWindowRenderer::CaretPoint (CTritonTextContent* content, UINT offset, bool trailing, POINT& point) const
{
	RECT rect;
	if(!CaretClientRect(content, offset, trailing, rect))
	{
		return false;
	}
	point.x = rect.right;
	point.y = rect.bottom;
	return true;
}

bool CTritonWindowRenderer::CaretClientRect (CTritonTextContent* content, UINT offset, bool trailing, RECT& rect,
	sysint rule, bool afterAtomic) const
{
	D2D1_RECT_F caret;
	bool fixed;
	if(!m_dpi || m_display.Content() != content || S_OK != m_display.GetCaretBox(offset, trailing, &caret, &fixed, rule, afterAtomic))
	{
		return false;
	}
	FLOAT scale = m_dpi / 96.0f;
	FLOAT x = fixed ? 0.0f : m_scrollX;
	FLOAT y = fixed ? 0.0f : m_rScroll;
	rect.left = static_cast<LONG>((caret.left - x) * scale);
	rect.top = static_cast<LONG>((caret.top - y) * scale);
	rect.right = max(rect.left + 1, static_cast<LONG>((caret.right - x) * scale));
	rect.bottom = max(rect.top + 1, static_cast<LONG>((caret.bottom - y) * scale));
	return true;
}

HRESULT CTritonWindowRenderer::NavigateCaret (UINT key, UINT& offset, bool& trailing, FLOAT& column, sysint& atomic, bool& after) const
{
	return m_display.NavigateCaret(key, m_scrollX, m_rScroll, m_rViewHeight, offset, trailing, column, &atomic, &after);
}

HRESULT CTritonWindowRenderer::RevealCaret (HWND hwnd, UINT offset, bool trailing, INT align, sysint rule, bool afterAtomic)
{
	HRESULT hr;
	D2D1_RECT_F caret;
	bool fixed;
	Check(m_display.GetCaretBox(offset, trailing, &caret, &fixed, rule, afterAtomic, false));
	CheckIfIgnore(S_OK != hr || !m_display.Content(), S_FALSE);
	sysint element = rule >= 0 ? rule : m_display.Content()->MapTextPosition(offset, trailing).iElement;
	if(m_display.RevealAncestors(element, caret, align) && hwnd)
	{
		InvalidateRect(hwnd, NULL, FALSE);
	}
	CheckIfIgnore(fixed, S_FALSE);
	FLOAT x = max(caret.right - m_rWidth, min(caret.left, m_scrollX));
	FLOAT y = max(caret.bottom - m_rViewHeight, min(caret.top, m_rScroll));
	if(align < 0)
	{
		y = caret.top;
	}
	else if(align > 0)
	{
		y = caret.bottom - m_rViewHeight;
	}
	ScrollTo(hwnd, x, y);

Cleanup:
	return hr;
}

sysint CTritonWindowRenderer::AtomicAtPoint (CTritonTextContent* content, INT x, INT y, bool& after) const
{
	if(!m_dpi || m_display.Content() != content)
	{
		return -1;
	}
	FLOAT scale = 96.0f / m_dpi;
	return m_display.AtomicAtPoint(x * scale, y * scale, m_scrollX, m_rScroll, after);
}

bool CTritonWindowRenderer::ObjectClientRect (sysint element, RECT& rect) const
{
	D2D1_RECT_F box;
	bool fixed;
	if(!m_dpi || !m_display.GetObjectBox(element, box, fixed))
	{
		return false;
	}
	FLOAT zoom = m_dpi / 96.0f;
	FLOAT x = fixed ? 0.0f : m_scrollX;
	FLOAT y = fixed ? 0.0f : m_rScroll;
	SetRect(&rect, static_cast<LONG>((box.left - x) * zoom), static_cast<LONG>((box.top - y) * zoom),
		static_cast<LONG>((box.right - x) * zoom + 0.5f), static_cast<LONG>((box.bottom - y) * zoom + 0.5f));
	return !IsRectEmpty(&rect);
}

bool CTritonWindowRenderer::ObjectCssSize (sysint element, INT& width, INT& height) const
{
	D2D1_RECT_F box;
	bool fixed;
	if(!m_display.GetObjectBox(element, box, fixed))
	{
		return false;
	}
	width = static_cast<INT>(box.right - box.left + 0.5f);
	height = static_cast<INT>(box.bottom - box.top + 0.5f);
	return true;
}

HRESULT CTritonWindowRenderer::RevealObject (HWND hwnd, sysint element, bool top)
{
	D2D1_RECT_F box;
	bool fixed;
	if(!m_display.GetObjectBox(element, box, fixed))
	{
		return S_FALSE;
	}
	if(m_display.RevealAncestors(element, box, top ? -1 : 1) && hwnd)
	{
		InvalidateRect(hwnd, NULL, FALSE);
	}
	if(!fixed)
	{
		FLOAT x = max(box.right - m_rWidth, min(box.left, m_scrollX));
		ScrollTo(hwnd, x, top ? box.top : box.bottom - m_rViewHeight);
	}
	return S_OK;
}

VOID CTritonWindowRenderer::RevealFragment (HWND hwnd, CTritonTextContent* content, sysint element, INT align)
{
	bool fixed = false;
	for(sysint i = element; i >= 0; i = content->GetElement(i).iParent)
	{
		if(CssFixed == content->GetElement(i).style.position)
		{
			fixed = true;
			break;
		}
	}
	// Use the first rendered box in document coordinates, including transforms.
	TArray<RECT> rects;
	if(m_display.Content() == content && SUCCEEDED(m_display.GetElementRects(element, 0.0f, 0.0f, false, rects)) && rects.Length())
	{
		D2D1_RECT_F box = D2D1::RectF(static_cast<FLOAT>(rects[0].left), static_cast<FLOAT>(rects[0].top),
			static_cast<FLOAT>(rects[0].right), static_cast<FLOAT>(rects[0].bottom));
		if(m_display.RevealAncestors(element, box, align) && hwnd)
		{
			InvalidateRect(hwnd, NULL, FALSE);
		}
		if(fixed)
		{
			return;
		}
		FLOAT left = box.left;
		FLOAT right = box.right - m_rWidth;
		// Align the block start and move horizontally only as far as necessary.
		FLOAT x = min(max(m_scrollX, min(left, right)), max(left, right));
		FLOAT bottom = box.bottom - m_rViewHeight;
		FLOAT y = align < 0 ? box.top : align > 0 ? bottom : min(max(m_rScroll, min(box.top, bottom)), max(box.top, bottom));
		ScrollTo(hwnd, x, y);
	}
}

INT CTritonWindowRenderer::ClientPixelsToCss (LONG pixels) const
{
	return m_dpi ? MulDiv(pixels, 96, m_dpi) : pixels;
}

HRESULT CTritonWindowRenderer::PrepareContent (HWND hwnd, CTritonTextContent* pContent)
{
	HRESULT hr = S_OK;
	RECT client;
	CheckIfGetLastError(!GetClientRect(hwnd, &client));
	if(client.right > 0 && client.bottom > 0)
	{
		UINT dpi = m_dpiOverride ? m_dpiOverride : GetWindowDpi(hwnd);
		FLOAT scale = 96.0f / dpi;
		Check(PrepareViewport(pContent, client.right * scale, client.bottom * scale, m_graphics));
		if(m_dpi != dpi)
		{
			m_dpi = dpi;
			m_fRendered = false;
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonWindowRenderer::PrepareViewport (CTritonTextContent* content, FLOAT width, FLOAT height, const CTritonGraphics& graphics)
{
	HRESULT hr = S_OK;
	if(!m_dpi)
	{
		m_dpi = 96;
	}
	if(m_rWidth != width || m_rViewHeight != height || m_display.Content() != content)
	{
		if(m_display.Content() != content)
		{
			m_bitmaps.Clear();
		}
		const TritonLayoutContext context = {width, -1.0f, 0.0f, CssScreen, height};
		Check(m_display.Build(content, graphics, context));
		if(content && content->DomArena() && content->DomArena()->owner && content->DomArena()->owner->guard)
		{
			++content->DomArena()->owner->metrics.layoutBuilds;
		}
		m_rWidth = width;
		m_rViewHeight = height;
		const D2D1_SIZE_F extent = m_display.GetScrollExtent();
		m_scrollWidth = extent.width;
		m_scrollHeight = extent.height;
		SetScrollPosition(m_scrollX, m_rScroll, TritonEventSynthetic);
		m_display.NotifyLayout();
	}

Cleanup:
	return hr;
}


const CTritonGraphics& CTritonWindowRenderer::Graphics () const
{
	return m_graphics;
}

CTritonDisplayList& CTritonWindowRenderer::Display ()
{
	return m_display;
}

VOID CTritonWindowRenderer::Paint (HWND hwnd, CTritonTextContent* pContent, const TritonSelectionGeometry* pSelection,
	ITritonFramePresenter* presenter)
{
	PAINTSTRUCT paint = {0};
	HDC hdc = BeginPaint(hwnd, &paint);
	RECT client;
	if(hdc && GetClientRect(hwnd, &client) && client.right > 0 && client.bottom > 0)
	{
		HRESULT hr = PrepareContent(hwnd, pContent);
		if(SUCCEEDED(hr))
		{
			hr = Draw(hwnd, D2D1::SizeU(client.right, client.bottom), pSelection, presenter);
			if(SUCCEEDED(hr))
			{
				m_recoveryPaints = 0;
				if(m_fRetryPending)
				{
					KillTimer(hwnd, RetryTimer);
					m_fRetryPending = false;
				}
			}
			else if(!m_fRetryPending && m_recoveryPaints < 3 && IsWindowVisible(hwnd) &&
				SetTimer(hwnd, RetryTimer, 150, NULL))
			{
				// A transient loss can outlast the immediate retries. Bound the delayed retries.
				m_fRetryPending = true;
				m_recoveryPaints++;
			}
			if(S_OK == hr && !m_fRendered)
			{
				m_fRendered = true;
				if(m_display.HasText())
				{
					OutputDebugStringA("Triton: document text drawn\r\n");
				}
			}
		}
		if(FAILED(hr))
		{
			FillRect(hdc, &paint.rcPaint, GetSysColorBrush(COLOR_WINDOW));
		}
	}
	EndPaint(hwnd, &paint);
}

VOID CTritonWindowRenderer::SetScrollPosition (FLOAT x, FLOAT y, TritonEventOrigin origin)
{
	x = min(max(0.0f, x), max(0.0f, m_scrollWidth - m_rWidth));
	y = min(max(0.0f, y), max(0.0f, m_scrollHeight - m_rViewHeight));
	m_display.NotifyScroll(-1, m_scrollX, m_rScroll, x, y, origin);
	m_scrollX = x;
	m_rScroll = y;
}

bool CTritonWindowRenderer::ScrollWheel (HWND hwnd, SHORT nDelta, bool horizontal)
{
	FLOAT& position = horizontal ? m_scrollX : m_rScroll;
	FLOAT previous = position;
	UINT cLines = 3;
	SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &cLines, 0);
	FLOAT page = horizontal ? m_rWidth : m_rViewHeight;
	FLOAT step = WHEEL_PAGESCROLL == cLines ? page : cLines * 16.0f;
	FLOAT next = position + (horizontal ? nDelta : -nDelta) * step / WHEEL_DELTA;
	SetScrollPosition(horizontal ? next : m_scrollX, horizontal ? m_rScroll : next, TritonEventPointer);
	if(position != previous)
	{
		if(hwnd)
		{
			InvalidateRect(hwnd, NULL, FALSE);
		}
		return true;
	}
	return false;
}

VOID CTritonWindowRenderer::ReadScrollSize (LONG& width, LONG& height) const
{
	width = static_cast<LONG>(ceilf(max(m_scrollWidth, m_rWidth)));
	height = static_cast<LONG>(ceilf(max(m_scrollHeight, m_rViewHeight)));
}

VOID CTritonWindowRenderer::ReadScroll (FLOAT& x, FLOAT& y) const
{
	x = m_scrollX;
	y = m_rScroll;
}

VOID CTritonWindowRenderer::ScrollTo (HWND hwnd, FLOAT x, FLOAT y, TritonEventOrigin origin)
{
	FLOAT previousX = m_scrollX;
	FLOAT previous = m_rScroll;
	SetScrollPosition(x, y, origin);
	if(hwnd && (m_scrollX != previousX || m_rScroll != previous))
	{
		InvalidateRect(hwnd, NULL, FALSE);
	}
}

static FLOAT SelectionScrollStep (FLOAT point, FLOAT first, FLOAT last)
{
	const FLOAT beyond = point < first ? point - first : point >= last ? point - last + 1.0f : 0.0f;
	if(!beyond)
	{
		return 0.0f;
	}
	const FLOAT step = min(48.0f, max(3.0f, fabsf(beyond) * 0.30f));
	return beyond < 0.0f ? -step : step;
}

bool CTritonDisplayList::ScrollDrag (sysint element, FLOAT x, FLOAT y, FLOAT scrollX, FLOAT scrollY)
{
	for(sysint i = ScrollParent(element); i >= 0; i = ScrollParent(i))
	{
		const PaintItem* clip = ScrollClip(i);
		const TritonScrollBox* box = ScrollBox(i);
		if(clip && box)
		{
			D2D1_POINT_2F point = D2D1::Point2F(clip->fFixed ? x : x + scrollX, clip->fFixed ? y : y + scrollY);
			if(clip->fAffine && !MapFromAffine(clip->affine, point))
			{
				continue;
			}
			FLOAT dx = box->bar[0] ? SelectionScrollStep(point.x, clip->rect.left, clip->rect.right) : 0.0f;
			FLOAT dy = box->bar[1] ? SelectionScrollStep(point.y, clip->rect.top, clip->rect.bottom) : 0.0f;
			if((dx || dy) && ScrollElement(i, box->offset[0] + dx, box->offset[1] + dy, TritonEventPointer))
			{
				return true;
			}
		}
	}
	return false;
}

bool CTritonWindowRenderer::ScrollSelection (HWND hwnd, POINT point)
{
	RECT client = {0};
	if(hwnd && !GetClientRect(hwnd, &client))
	{
		return false;
	}
	const FLOAT scale = 1.0f / CssToClientPixels(1.0f);
	const FLOAT x = m_scrollX;
	const FLOAT y = m_rScroll;
	ScrollTo(hwnd, x + SelectionScrollStep(point.x * scale, 0.0f, hwnd ? client.right * scale : m_rWidth),
		y + SelectionScrollStep(point.y * scale, 0.0f, hwnd ? client.bottom * scale : m_rViewHeight), TritonEventPointer);
	return x != m_scrollX || y != m_rScroll;
}

VOID CTritonWindowRenderer::ReadViewportScrollbars (TritonViewportScrollbar (&bars)[2]) const
{
	const FLOAT length[] = {m_rWidth, m_rViewHeight};
	const FLOAT extent[] = {m_scrollWidth, m_scrollHeight};
	const FLOAT offset[] = {m_scrollX, m_rScroll};
	const FLOAT thickness = 12.0f;
	ZeroMemory(bars, sizeof(bars));
	for(UINT axis = 0; axis < ARRAYSIZE(bars); axis++)
	{
		const UINT crossAxis = 1 - axis;
		const FLOAT limit = extent[axis] - length[axis];
		const FLOAT end = length[axis] - (extent[crossAxis] > length[crossAxis] ? thickness : 0.0f);
		const FLOAT cross = length[crossAxis] - thickness;
		if(limit <= 0.0f || end <= 0.0f || cross < 0.0f)
		{
			continue;
		}
		const FLOAT size = min(end, max(12.0f, end * length[axis] / extent[axis]));
		const FLOAT start = (end - size) * offset[axis] / limit;
		TritonViewportScrollbar& bar = bars[axis];
		bar.limit = limit;
		if(axis)
		{
			bar.track = D2D1::RectF(cross, 0.0f, m_rWidth, end);
			bar.thumb = D2D1::RectF(cross + 2.0f, start, m_rWidth - 2.0f, start + size);
		}
		else
		{
			bar.track = D2D1::RectF(0.0f, cross, end, m_rViewHeight);
			bar.thumb = D2D1::RectF(start, cross + 2.0f, start + size, m_rViewHeight - 2.0f);
		}
	}
}

VOID CTritonWindowRenderer::UpdateScrollBars (HWND hwnd)
{
	SCROLLINFO info = {sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS};
	info.nMax = static_cast<INT>(min(m_scrollWidth, 1000000.0f));
	info.nPage = static_cast<UINT>(m_rWidth) + 1;
	info.nPos = static_cast<INT>(m_scrollX);
	SetScrollInfo(hwnd, SB_HORZ, &info, TRUE);
	info.nMax = static_cast<INT>(min(m_scrollHeight, 1000000.0f));
	info.nPage = static_cast<UINT>(m_rViewHeight) + 1;
	info.nPos = static_cast<INT>(m_rScroll);
	SetScrollInfo(hwnd, SB_VERT, &info, TRUE);
}

VOID CTritonWindowRenderer::ScrollBar (HWND hwnd, bool horizontal, UINT command, TritonEventOrigin origin)
{
	FLOAT position = horizontal ? m_scrollX : m_rScroll;
	FLOAT page = horizontal ? m_rWidth : m_rViewHeight;
	SCROLLINFO info = {sizeof(info), SIF_TRACKPOS};
	switch(command)
	{
	case SB_LINEUP:
		position -= 16.0f;
		break;
	case SB_LINEDOWN:
		position += 16.0f;
		break;
	case SB_PAGEUP:
		position -= page;
		break;
	case SB_PAGEDOWN:
		position += page;
		break;
	case SB_TOP:
		position = 0.0f;
		break;
	case SB_BOTTOM:
		position = horizontal ? m_scrollWidth : m_scrollHeight;
		break;
	case SB_THUMBPOSITION:
	case SB_THUMBTRACK:
		if(GetScrollInfo(hwnd, horizontal ? SB_HORZ : SB_VERT, &info))
		{
			position = static_cast<FLOAT>(info.nTrackPos);
		}
		break;
	}
	ScrollTo(hwnd, horizontal ? position : m_scrollX, horizontal ? m_rScroll : position, origin);
}

HRESULT CTritonWindowRenderer::GetEmbeddedWindows (HWND hwnd, TArray<TritonFormBox>& boxes)
{
	HRESULT hr;
	RECT client;
	FLOAT scale = (m_dpi ? m_dpi : GetWindowDpi(hwnd)) / 96.0f;
	if(hwnd)
	{
		CheckIfGetLastError(!GetClientRect(hwnd, &client));
	}
	else
	{
		SetRect(&client, 0, 0, static_cast<LONG>(m_rWidth), static_cast<LONG>(m_rViewHeight));
	}
	Check(m_display.GetWindowBoxes(boxes));
	for(sysint i = 0; i < boxes.Length(); i++)
	{
		TritonFormBox& box = boxes[i];
		FLOAT scroll = box.fFixed ? 0.0f : m_rScroll;
		FLOAT scrollX = box.fFixed ? 0.0f : m_scrollX;
		D2D1_RECT_F* rects[] = {&box.rect, &box.clip};
		for(UINT j = 0; j < ARRAYSIZE(rects); j++)
		{
			D2D1_RECT_F& rect = *rects[j];
			rect = D2D1::RectF((rect.left - scrollX) * scale, (rect.top - scroll) * scale,
				(rect.right - scrollX) * scale, (rect.bottom - scroll) * scale);
		}
		ClipBox(box.clip, D2D1::RectF(0.0f, 0.0f, static_cast<FLOAT>(client.right), static_cast<FLOAT>(client.bottom)));
	}

Cleanup:
	return hr;
}

VOID CTritonWindowRenderer::RevealFormControl (HWND hwnd, sysint field)
{
	TArray<TritonFormBox> boxes;
	if(SUCCEEDED(m_display.GetWindowBoxes(boxes)))
	{
		for(sysint i = 0; i < boxes.Length(); i++)
		{
			TritonFormBox& box = boxes[i];
			if(box.field == field && m_display.Content())
			{
				const sysint element = m_display.Content()->Forms()->Control(field).element;
				if(m_display.RevealAncestors(element, box.rect, 0) && hwnd)
				{
					InvalidateRect(hwnd, NULL, FALSE);
				}
			}
			if(box.field == field && !box.fFixed)
			{
				FLOAT y = box.rect.bottom > m_rScroll + m_rViewHeight ? box.rect.bottom - m_rViewHeight : m_rScroll;
				FLOAT x = box.rect.right > m_scrollX + m_rWidth ? box.rect.right - m_rWidth : m_scrollX;
				SetScrollPosition(min(x, box.rect.left), min(y, box.rect.top), TritonEventSynthetic);
				if(hwnd)
				{
					InvalidateRect(hwnd, NULL, FALSE);
				}
				break;
			}
		}
	}
}

FLOAT CTritonWindowRenderer::CssToClientPixels (FLOAT length) const
{
	return m_dpi ? length * m_dpi / 96.0f : length;
}

bool CTritonWindowRenderer::HitFormBox (sysint field, LPARAM at, D2D1_POINT_2F& relative, D2D1_RECT_F& rect) const
{
	TritonFormTextBox box;
	if(!m_display.GetFormTextBox(field, box, false))
	{
		return false;
	}
	const FLOAT scale = m_dpi ? 96.0f / m_dpi : 1.0f;
	D2D1_POINT_2F point = {static_cast<SHORT>(LOWORD(at)) * scale, static_cast<SHORT>(HIWORD(at)) * scale};
	if(!box.fixed)
	{
		point.x += m_scrollX;
		point.y += m_rScroll;
	}
	if(box.transformed && !MapFromAffine(box.affine, point))
	{
		return false;
	}
	rect = box.rect;
	relative = D2D1::Point2F(point.x - rect.left, point.y - rect.top);
	return point.x >= rect.left && point.x < rect.right && point.y >= rect.top && point.y < rect.bottom;
}

FLOAT CTritonWindowRenderer::FormBoxHeight (sysint field) const
{
	TritonFormTextBox box;
	return m_display.GetFormTextBox(field, box, false) ? box.rect.bottom - box.rect.top : 0.0f;
}

bool CTritonWindowRenderer::ChoiceRowRect (sysint field, sysint row, FLOAT height, D2D1_RECT_F& rect) const
{
	TritonFormTextBox box;
	if(!m_display.GetFormTextBox(field, box, false) || row < 0)
	{
		return false;
	}
	rect = box.rect;
	rect.top += row * height;
	rect.bottom = min(rect.bottom, rect.top + height);
	if(rect.bottom <= rect.top)
	{
		return false;
	}
	if(box.transformed)
	{
		rect = AffineBounds(rect, box.affine);
	}
	const FLOAT x = box.fixed ? 0.0f : m_scrollX;
	const FLOAT y = box.fixed ? 0.0f : m_rScroll;
	rect = D2D1::RectF(CssToClientPixels(rect.left - x), CssToClientPixels(rect.top - y),
		CssToClientPixels(rect.right - x), CssToClientPixels(rect.bottom - y));
	return true;
}

static bool MapFormPoint (const TritonFormTextBox& box, POINT at, FLOAT scale, FLOAT scrollX, FLOAT scrollY, D2D1_POINT_2F& point)
{
	point = D2D1::Point2F(at.x * scale, at.y * scale);
	if(!box.fixed)
	{
		point.x += scrollX;
		point.y += scrollY;
	}
	return !box.transformed || MapFromAffine(box.affine, point);
}

bool CTritonWindowRenderer::ScrollFormSelection (TritonFormControl& field, sysint index, POINT at) const
{
	TritonFormTextBox box;
	D2D1_POINT_2F point;
	const FLOAT scale = 1.0f / CssToClientPixels(1.0f);
	if(!m_display.GetFormTextBox(index, box) || !MapFormPoint(box, at, scale, m_scrollX, m_rScroll, point))
	{
		return false;
	}
	const FLOAT dx = SelectionScrollStep(point.x, box.rect.left, box.rect.right);
	const FLOAT dy = SelectionScrollStep(point.y, box.rect.top, box.rect.bottom);
	if(!dx && !dy)
	{
		return false;
	}
	const FLOAT x = field.textScrollX;
	const FLOAT y = field.textScrollY;
	field.textScrollX += dx;
	field.textScrollY += dy;
	RevealFormText(field, index, false);
	return x != field.textScrollX || y != field.textScrollY;
}

HRESULT CTritonWindowRenderer::HitFormText (const TritonFormControl& field, sysint index, POINT at, UINT& offset, bool& trailing,
	bool nearest) const
{
	HRESULT hr;
	TritonFormTextBox box;
	BOOL after;
	BOOL inside;
	DWRITE_HIT_TEST_METRICS hit;
	D2D1_POINT_2F point;
	const FLOAT scale = 1.0f / CssToClientPixels(1.0f);
	CheckIfIgnore(!m_display.GetFormTextBox(index, box) || !MapFormPoint(box, at, scale, m_scrollX, m_rScroll, point), S_FALSE);
	CheckIfIgnore(!nearest && (point.x < box.rect.left || point.x > box.rect.right ||
		point.y < box.rect.top || point.y > box.rect.bottom), S_FALSE);
	const FLOAT x = max(box.rect.left, min(point.x, box.rect.right)) - box.rect.left + field.textScrollX;
	const FLOAT y = max(box.rect.top, min(point.y, box.rect.bottom - 0.01f)) - box.rect.top + field.textScrollY;
	Check(box.layout->HitTestPoint(x, y,
		&after, &inside, &hit));
	offset = min(hit.textPosition + (after ? hit.length : 0), SysStringLen(field.value));
	trailing = after != FALSE;

Cleanup:
	return hr;
}

bool CTritonWindowRenderer::FormTextRect (const TritonFormControl& field, sysint index, UINT offset, bool trailing, RECT& rect) const
{
	TritonFormTextBox box;
	DWRITE_HIT_TEST_METRICS hit;
	FLOAT x, y;
	if(!m_display.GetFormTextBox(index, box) || !FormCaretMetrics(box.layout, offset, trailing, x, y, hit))
	{
		return false;
	}
	x += box.rect.left - field.textScrollX;
	y += box.rect.top - field.textScrollY;
	D2D1_RECT_F bounds = D2D1::RectF(x, y, x + 1.0f, y + hit.height);
	ClipBox(bounds, box.rect);
	if(box.transformed)
	{
		bounds = AffineBounds(bounds, box.affine);
	}
	FLOAT scale = m_dpi ? m_dpi / 96.0f : 1.0f;
	FLOAT scrollX = box.fixed ? 0.0f : m_scrollX;
	FLOAT scrollY = box.fixed ? 0.0f : m_rScroll;
	SetRect(&rect, static_cast<LONG>(floor((bounds.left - scrollX) * scale)), static_cast<LONG>(floor((bounds.top - scrollY) * scale)),
		static_cast<LONG>(ceil((bounds.right - scrollX) * scale)), static_cast<LONG>(ceil((bounds.bottom - scrollY) * scale)));
	return true;
}

HRESULT CTritonWindowRenderer::MoveFormText (const TritonFormControl& field, sysint index, UINT key, UINT& offset, bool& trailing,
	FLOAT& column) const
{
	HRESULT hr;
	TritonFormTextBox box;
	DWRITE_HIT_TEST_METRICS current;
	DWRITE_HIT_TEST_METRICS next;
	FLOAT x, y;
	BOOL after;
	BOOL inside;
	CheckIfIgnore(!m_display.GetFormTextBox(index, box) || !FormCaretMetrics(box.layout, offset, trailing, x, y, current), S_FALSE);
	if(VK_LEFT == key || VK_RIGHT == key)
	{
		const bool right = VK_RIGHT == key;
		Check(box.layout->HitTestPoint(x + (right ? 0.1f : -0.1f), y + current.height * 0.5f, &after, &inside, &next));
		CheckIfIgnore(!inside || next.width <= 0.0f || next.top != current.top, S_FALSE);
		const bool atEnd = right != (0 != (next.bidiLevel & 1));
		const UINT neighbor = min(next.textPosition + (atEnd ? next.length : 0), SysStringLen(field.value));
		CheckIfIgnore(neighbor == offset && atEnd == trailing, S_FALSE);
		offset = neighbor;
		trailing = atEnd;
		column = -1.0f;
		goto Cleanup;
	}
	if(VK_HOME == key || VK_END == key)
	{
		x = VK_HOME == key ? -FLT_MAX : FLT_MAX;
		y += current.height * 0.5f;
		column = -1.0f;
	}
	else
	{
		if(column < 0.0f)
		{
			column = x;
		}
		x = column;
		y += VK_UP == key ? -1.0f : current.height + 1.0f;
	}
	Check(box.layout->HitTestPoint(x, y, &after, &inside, &next));
	CheckIfIgnore((VK_UP == key || VK_DOWN == key) && next.top == current.top, S_FALSE);
	offset = min(next.textPosition + (after ? next.length : 0), SysStringLen(field.value));
	trailing = after != FALSE;
	if(offset && trailing && L'\n' == static_cast<BSTR>(field.value)[offset - 1] && VK_END == key)
	{
		offset--;
	}

Cleanup:
	return hr;
}

VOID CTritonWindowRenderer::RevealFormText (TritonFormControl& field, sysint index, bool caret, UINT offset) const
{
	TritonFormTextBox box;
	DWRITE_TEXT_METRICS metrics;
	if(!m_display.GetFormTextBox(index, box) || FAILED(box.layout->GetMetrics(&metrics)))
	{
		return;
	}
	const FLOAT width = box.rect.right - box.rect.left;
	const FLOAT height = box.rect.bottom - box.rect.top;
	const FLOAT left = min(0.0f, metrics.left);
	const FLOAT right = max(0.0f, metrics.left + metrics.widthIncludingTrailingWhitespace + 1.0f - width);
	const FLOAT bottom = max(0.0f, metrics.top + metrics.height - height);
	if(caret)
	{
		FLOAT x, y;
		DWRITE_HIT_TEST_METRICS hit;
		const bool selection = UINT_MAX == offset;
		if(selection)
		{
			offset = field.selectionBackward ? field.selectionStart : field.selectionEnd;
		}
		if(FormCaretMetrics(box.layout, offset, selection && field.textTrailing, x, y, hit))
		{
			field.textScrollX = max(x + 1.0f - width, min(field.textScrollX, x));
			field.textScrollY = max(y + hit.height - height, min(field.textScrollY, y));
		}
	}
	field.textScrollX = max(left, min(right, field.textScrollX));
	field.textScrollY = max(0.0f, min(bottom, field.textScrollY));
}

bool CTritonWindowRenderer::ScrollFormText (TritonFormControl& field, sysint index, SHORT delta) const
{
	TritonFormTextBox box;
	if(!m_display.GetFormTextBox(index, box))
	{
		return false;
	}
	UINT lines = 3;
	SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
	const FLOAT before = field.textScrollY;
	const FLOAT step = WHEEL_PAGESCROLL == lines ? box.rect.bottom - box.rect.top : lines * 16.0f;
	field.textScrollY -= delta * step / WHEEL_DELTA;
	RevealFormText(field, index, false);
	return before != field.textScrollY;
}

HRESULT CTritonWindowRenderer::ReadFormTextLines (sysint index, UINT length, TArray<TritonLineBreak>& lines) const
{
	HRESULT hr;
	TritonFormTextBox box;
	TArray<DWRITE_LINE_METRICS> metrics;
	UINT needed = 0;
	UINT offset = 0;
	lines.Clear();
	CheckIf(!m_display.GetFormTextBox(index, box), E_FAIL);
	box.layout->GetLineMetrics(NULL, 0, &needed);
	if(needed && length)
	{
		Check(metrics.Resize(needed));
		Check(box.layout->GetLineMetrics(&metrics[0], needed, &needed));
		for(UINT i = 0; i < needed; i++)
		{
			TritonLineBreak line = {min(offset, length), i > 0 && metrics[i - 1].newlineLength != 0};
			Check(lines.Append(line));
			offset += metrics[i].length;
		}
	}
	hr = S_OK;

Cleanup:
	return hr;
}

HRESULT CTritonWindowRenderer::FormTextBoxes (HWND hwnd, const TritonFormControl& field, sysint index, UINT first, UINT last,
	TArray<TritonAccessibleTextBox>& boxes) const
{
	HRESULT hr = S_OK;
	TritonFormTextBox box;
	TArray<DWRITE_HIT_TEST_METRICS> metrics;
	UINT needed = 0;
	POINT screen = {};
	RECT client;
	boxes.Clear();
	CheckIf(!m_display.GetFormTextBox(index, box), E_FAIL);
	CheckIfIgnore(first >= last, S_OK);
	if(hwnd)
	{
		CheckIfGetLastError(!ClientToScreen(hwnd, &screen) || !GetClientRect(hwnd, &client));
	}
	else
	{
		SetRect(&client, 0, 0, static_cast<LONG>(m_rWidth), static_cast<LONG>(m_rViewHeight));
	}
	box.layout->HitTestTextRange(first, last - first, box.rect.left - field.textScrollX, box.rect.top - field.textScrollY,
		NULL, 0, &needed);
	if(needed)
	{
		Check(metrics.Resize(needed));
		Check(box.layout->HitTestTextRange(first, last - first, box.rect.left - field.textScrollX, box.rect.top - field.textScrollY,
			&metrics[0], needed, &needed));
		const FLOAT scale = m_dpi ? m_dpi / 96.0f : 1.0f;
		const FLOAT x = box.fixed ? 0.0f : m_scrollX;
		const FLOAT y = box.fixed ? 0.0f : m_rScroll;
		for(UINT i = 0; i < needed; i++)
		{
			const DWRITE_HIT_TEST_METRICS& hit = metrics[i];
			D2D1_RECT_F rect = D2D1::RectF(hit.left, hit.top, hit.left + hit.width, hit.top + hit.height);
			ClipBox(rect, box.rect);
			if(rect.left < rect.right && rect.top < rect.bottom)
			{
				if(box.transformed)
				{
					rect = AffineBounds(rect, box.affine);
				}
				rect = D2D1::RectF((rect.left - x) * scale, (rect.top - y) * scale,
					(rect.right - x) * scale, (rect.bottom - y) * scale);
				ClipBox(rect, D2D1::RectF(0.0f, 0.0f, static_cast<FLOAT>(client.right), static_cast<FLOAT>(client.bottom)));
				if(rect.left < rect.right && rect.top < rect.bottom)
				{
					rect.left += screen.x;
					rect.right += screen.x;
					rect.top += screen.y;
					rect.bottom += screen.y;
					TritonAccessibleTextBox visible = {hit.textPosition, hit.textPosition + hit.length, rect};
					Check(boxes.Append(visible));
				}
			}
		}
	}

Cleanup:
	return hr;
}

UINT CTritonWindowRenderer::FormFontHeight () const
{
	return MulDiv(16, m_dpi ? m_dpi : 96, 96);
}
