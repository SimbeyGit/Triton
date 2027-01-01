#include <windows.h>
#include "Library\Core\CoreDefs.h"
#include "TritonRendering.h"

bool CTritonDisplayList::IsInlineItem (const CTritonTextContent& content, const TritonFlowItem& item)
{
	if(TritonFlowItem::Text == item.kind || item.IsInlineMargin())
	{
		return true;
	}
	if(TritonFlowItem::Begin == item.kind || TritonFlowItem::Image == item.kind || TritonFlowItem::NativeWindow == item.kind)
	{
		TritonCssDisplay display = content.GetFlowStyle(item).display;
		return CssInlineBlock == display || CssInlineTable == display || CssInlineFlex == display || CssInlineGrid == display ||
			(TritonFlowItem::Begin != item.kind && CssInline == display);
	}
	return false;
}

D2D1_SIZE_F CTritonDisplayList::ReplacedSize (const CTritonTextContent& content, const TritonStyledElement& element,
	const Column& column)
{
	const TritonComputedStyle& style = element.style;
	bool fImage = element.iField < 0 && element.iFrame < 0;
	D2D1_SIZE_F natural;
	if(element.iFrame >= 0)
	{
		natural = D2D1::SizeF(300.0f, 150.0f);
	}
	else if(fImage)
	{
		const TritonResource& image = content.Image(element.iImage);
		natural = D2D1::SizeF(static_cast<FLOAT>(image.width), static_cast<FLOAT>(image.height));
		if(TritonResource::NoFailure != image.imageFailure)
		{
			// A rejected image can specify a tiny tracking pixel or a very tall
			// authored box. Size the notice for its own text instead.
			if(column.width > 0.0f)
			{
				natural.width = min(natural.width, column.width);
			}
			return natural;
		}
	}
	else
	{
		const TritonFormControl& control = content.Forms()->Control(element.iField);
		FLOAT font = max(10.0f, style.fontSize);
		natural = D2D1::SizeF(control.columns * font * 0.55f + 12.0f, control.rows * (font + 4.0f) + 6.0f);
		if(TritonFormControl::Checkbox == control.kind || TritonFormControl::Radio == control.kind)
		{
			natural = D2D1::SizeF(font, font);
		}
		else if(TritonFormControl::Submit == control.kind || TritonFormControl::Reset == control.kind ||
			TritonFormControl::Button == control.kind)
		{
			natural.width = max(12.0f, static_cast<FLOAT>(SysStringLen(control.ButtonCaption())) * font * 0.6f + 4.0f);
			natural.height = max(font, ResolveCssLength(style.lineHeight, font, font * 1.25f));
		}
		else if(TritonFormControl::Select == control.kind)
		{
			UINT letters = 0;
			for(sysint i = 0; i < control.choices.Length(); i++)
			{
				letters = max(letters, SysStringLen(control.choices[i]->label));
			}
			natural.width = max(44.0f, letters * font * 0.6f + 28.0f);
			if(control.IsListBox())
			{
				natural.height = control.rows * TritonChoiceRowHeight(style);
			}
		}
	}
	FLOAT insetX = 0.0f;
	FLOAT insetY = 0.0f;
	if(style.borderBox)
	{
		for(UINT side = 0; side < 4; side++)
		{
			FLOAT inset = CssUsedBorderWidth(style, side) + ResolveCssLength(style.padding[side], column.width, 0.0f);
			if(CssTop == side || CssBottom == side)
			{
				insetY += inset;
			}
			else
			{
				insetX += inset;
			}
		}
	}
	FLOAT width = CssPercent == style.width.unit && column.width < 0.0f ? -1.0f : ResolveCssLength(style.width, column.width, -1.0f);
	FLOAT height = CssPercent == style.height.unit && column.height < 0.0f ? -1.0f :
		ResolveCssLength(style.height, column.height, -1.0f);
	if(height >= 0.0f)
	{
		height = max(0.0f, height - insetY);
	}
	if(width < 0.0f)
	{
		width = height < 0.0f || !fImage ? natural.width : height * natural.width / natural.height;
	}
	else
	{
		width = max(0.0f, width - insetX);
	}
	FLOAT sizedWidth = ConstrainCssSize(width, style.minWidth, style.maxWidth, column.width, insetX);
	if(height < 0.0f)
	{
		height = fImage ? sizedWidth * natural.height / natural.width : natural.height;
	}
	height = ConstrainCssSize(height, style.minHeight, style.maxHeight, column.height, insetY);
	return D2D1::SizeF(sizedWidth, height);
}

HRESULT CTritonDisplayList::ReadInlineLine (IDWriteTextLayout* pLayout, bool fLast, DWRITE_LINE_METRICS& line)
{
	HRESULT hr;
	UINT count = 0;
	TArray<DWRITE_LINE_METRICS> lines;
	hr = pLayout->GetLineMetrics(&line, 1, &count);
	if(HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) == hr)
	{
		Check(lines.Resize(count));
		Check(pLayout->GetLineMetrics(&lines[0], count, &count));
		line = lines[fLast ? count - 1 : 0];
	}

Cleanup:
	return hr;
}

VOID CTritonDisplayList::FinishInlineLine (TArray<InlineFragment>& fragments, FLOAT& y, FLOAT parentSize, FLOAT dx)
{
	FLOAT above = 0.0f;
	FLOAT below = 0.0f;
	FLOAT height = 0.0f;
	for(sysint i = 0; i < fragments.Length(); i++)
	{
		const InlineFragment& fragment = fragments[i];
		// CSS middle aligns to the baseline plus half the parent's x-height.
		FLOAT baseline = CssMiddleAlign == fragment.alignment ? fragment.height * 0.5f + parentSize * 0.25f : fragment.baseline;
		if(CssTopAlign == fragment.alignment || CssBottomAlign == fragment.alignment)
		{
			height = max(height, fragment.height);
		}
		else
		{
			above = max(above, max(baseline, fragment.strutBaseline));
			below = max(below, fragment.height - baseline);
		}
	}
	height = max(height, above + below);
	for(sysint i = 0; i < fragments.Length(); i++)
	{
		const InlineFragment& fragment = fragments[i];
		FLOAT dy = above - fragment.baseline;
		switch(fragment.alignment)
		{
		case CssTopAlign:
			dy = 0.0f;
			break;
		case CssMiddleAlign:
			dy = above - fragment.height * 0.5f - parentSize * 0.25f;
			break;
		case CssBottomAlign:
			dy = height - fragment.height;
			break;
		}
		OffsetPaint(fragment.firstPaint, fragment.lastPaint, fragment.firstText, fragment.lastText, dx, dy);
	}
	y += height;
	fragments.Clear();
}

HRESULT CTritonDisplayList::ArrangeInlineFlow (const CTritonTextContent& content, const CTritonGraphics& graphics,
	IDWriteTextFormat* pFormat, const Column& column, const TritonComputedStyle& parent, sysint& index, sysint end, FLOAT& y)
{
	HRESULT hr = S_OK;
	const TArray<TritonFlowItem>& flow = content.GetFlow();
	TArray<InlineFragment> fragments;
	FLOAT advance = 0.0f;
	FLOAT leadingMargin = 0.0f;
	FLOAT parentSize = parent.fontSize;
	FLOAT alignment = 0.0f;
	FLOAT dx = 0.0f;
	if(CssCenter == parent.textAlign)
	{
		alignment = 0.5f;
	}
	else if(CssRight == parent.textAlign || (CssStart == parent.textAlign && parent.rtl))
	{
		alignment = 1.0f;
	}
	UINT consumed = 0;
	while(index < end)
	{
		const TritonFlowItem& item = flow[index];
		FLOAT next;
		Column corridor = FloatColumn(column, y, parentSize, &next);
		if(!fragments.Length() && corridor.width <= 0.01f && FLT_MAX != next)
		{
			y = next;
			continue;
		}
		if(item.IsInlineMargin())
		{
			const TritonComputedStyle& style = content.GetFlowStyle(item);
			const FLOAT gap = ResolveCssLength(style.margin[item.MarginSide()], column.width, 0.0f);
			advance += gap;
			if(TritonFlowItem::InlineRightMargin == item.kind)
			{
				dx = (corridor.width - advance) * alignment;
			}
			leadingMargin = TritonFlowItem::InlineLeftMargin == item.kind ? leadingMargin + gap : 0.0f;
			index++;
			continue;
		}
		FLOAT free = max(0.01f, corridor.width - advance);
		FLOAT bottom = y;
		FLOAT trailing = 0.0f;
		InlineFragment fragment = {0};
		fragment.firstPaint = m_aPaint.Length();
		fragment.firstText = m_aText.Length();
		bool fLineEnd = false;
		if(TritonFlowItem::Text == item.kind)
		{
			TStackRef<IDWriteTextLayout> srLayout;
			DWRITE_LINE_METRICS line;
			DWRITE_TEXT_METRICS metrics;
			const TritonTextBlock& block = content.GetBlocks()[item.index];
			const TritonComputedStyle& style = content.GetElement(block.iElement).style;
			TritonTextBlock piece = block;
			piece.ichText += consumed;
			piece.cchText -= consumed;
			parentSize = style.fontSize;
			// Probe a bounded slice so a long paragraph isn't re-shaped in full at every line.
			UINT remaining = piece.cchText;
			piece.cchText = min(4096u, remaining);
			for(;;)
			{
				Check(CreateTextLayout(content, graphics, pFormat, piece, free, &srLayout, true));
				Check(ReadInlineLine(srLayout, false, line));
				if(line.length < piece.cchText || piece.cchText == remaining)
				{
					break;
				}
				piece.cchText = min(piece.cchText * 2, remaining);
				srLayout.Release();
			}
			if(fragments.Length())
			{
				FLOAT minimum;
				Check(srLayout->DetermineMinWidth(&minimum));
				// A forced break already ends this line. A wider word after it
				// must not wrap the break itself onto a second, empty line.
				if(!line.newlineLength && minimum > free && line.length < piece.cchText)
				{
					FinishInlineLine(fragments, y, parentSize, dx);
					advance = leadingMargin;
					continue;
				}
			}
			else if(FLT_MAX != next)
			{
				FLOAT minimum;
				Check(srLayout->DetermineMinWidth(&minimum));
				if(minimum > free && minimum <= column.width)
				{
					y = next;
					continue;
				}
			}
			UINT count = min(remaining, max(1u, line.length));
			// A shaping boundary can bisect an emoji sequence formatted with different runs.
			UINT snapped = content.SnapTextOffset(piece.ichText + count, false) - piece.ichText;
			if(!snapped)
			{
				snapped = content.SnapTextOffset(piece.ichText + count, true) - piece.ichText;
			}
			count = min(remaining, snapped);
			if(count != piece.cchText)
			{
				piece.cchText = count;
				srLayout.Release();
				Check(CreateTextLayout(content, graphics, pFormat, piece, free, &srLayout, true));
				Check(ReadInlineLine(srLayout, false, line));
			}
			Check(srLayout->GetMetrics(&metrics));
			FLOAT width = metrics.widthIncludingTrailingWhitespace;
			if(fragments.Length() && width > free)
			{
				FinishInlineLine(fragments, y, parentSize, dx);
				advance = leadingMargin;
				continue;
			}
			// Keep an empty line's hit area inside the column after alignment.
			FLOAT hitWidth = count == line.newlineLength ? max(0.0f, corridor.width - advance) * (1.0f - alignment) : width;
			Column slot = {corridor.x + advance, hitWidth, column.height};
			// DirectWrite adds an empty row after a terminal break. The next slice of
			// the same text block owns that row when there is more text to arrange.
			const DWRITE_LINE_METRICS* continued = count < remaining && line.length == count && line.newlineLength ? &line : NULL;
			bool trimSpacer = count == remaining && ShouldTrimTrailingBreak(content, block, item.iAfter);
			Check(AppendTextPaint(content, piece, slot, srLayout, bottom, block.ichText, continued, trimSpacer));
			advance += width;
			if(CssPre != style.whiteSpace)
			{
				trailing = width - metrics.width;
			}
			fragment.baseline = line.baseline;
			fragment.alignment = CssBaseline;
			consumed += count;
			fLineEnd = line.newlineLength != 0 || consumed < block.cchText;
			if(consumed == block.cchText)
			{
				consumed = 0;
				index++;
			}
		}
		else
		{
			const TritonComputedStyle& style = content.GetFlowStyle(item);
			FLOAT width;
			Check(MeasureBoxWidth(content, graphics, pFormat, column, index, corridor.width, &width));
			if(fragments.Length() && width > free)
			{
				FinishInlineLine(fragments, y, parentSize, dx);
				advance = leadingMargin;
				continue;
			}
			if(width > corridor.width && FLT_MAX != next && width <= column.width)
			{
				y = next;
				continue;
			}
			Column slot = {corridor.x + advance, column.width, column.height, max(0.01f, width), NULL, column.pPositioning};
			FLOAT top = ResolveCssLength(style.margin[CssTop], column.width, 0.0f);
			bottom += top;
			Check(ArrangeFlowBox(content, graphics, pFormat, slot, index, bottom));
			bottom += ResolveCssLength(style.margin[CssBottom], column.width, 0.0f);
			fragment.baseline = bottom - y;
			fragment.alignment = style.verticalAlign;
			if(TritonFlowItem::Image == item.kind && CssBaseline == fragment.alignment)
			{
				sysint wrapper = content.GetElement(item.index).iParent;
				if(wrapper >= 0)
				{
					const TritonComputedStyle& wrapperStyle = content.GetElement(wrapper).style;
					// An image-only line still reserves the parent's descent below the baseline.
					if(CssInline == wrapperStyle.display || CssBlock == wrapperStyle.display)
					{
						DWRITE_LINE_METRICS line;
						Check(MeasureInlineStrut(content, graphics, pFormat, wrapperStyle, line));
						fragment.strutBaseline = line.baseline;
						bottom += max(0.0f, line.height - line.baseline);
					}
				}
			}
			else if(TritonFlowItem::NativeWindow == item.kind && CssBaseline == fragment.alignment)
			{
				const TritonStyledElement& element = content.GetElement(item.index);
				if(element.iField >= 0)
				{
					const TritonFormControl& control = content.Forms()->Control(element.iField);
					if(!control.IsChoice() && !control.IsListBox() && TritonFormControl::TextArea != control.kind)
					{
						for(sysint i = fragment.firstPaint; i < m_aPaint.Length(); ++i)
						{
							const PaintItem& paint = m_aPaint[i];
							if(PaintItem::FormControl == paint.kind && paint.controlText)
							{
								IDWriteTextLayout* label = m_aControlText[paint.controlText - 1].layout;
								if(label)
								{
									DWRITE_LINE_METRICS line;
									DWRITE_TEXT_METRICS metrics;
									Check(ReadInlineLine(label, false, line));
									Check(label->GetMetrics(&metrics));
									fragment.baseline = paint.rect.top - y + metrics.top + line.baseline;
								}
								break;
							}
						}
					}
				}
			}
			else if(fragment.firstText < m_aText.Length() && CssVisibleOverflow == style.overflowY)
			{
				bool fLast = CssInlineBlock == style.display;
				const TextFragment& text = m_aText[fLast ? m_aText.Length() - 1 : fragment.firstText];
				DWRITE_LINE_METRICS line;
				Check(ReadInlineLine(text.pLayout, fLast, line));
				fragment.baseline = text.y - y + (fLast ? text.rHeight - line.height : 0.0f) + line.baseline;
			}
			if(CssRelative == style.position)
			{
				FLOAT dx;
				FLOAT dy;
				RelativeOffset(style, column, &dx, &dy);
				OffsetPaint(fragment.firstPaint, m_aPaint.Length(), fragment.firstText, m_aText.Length(), dx, dy);
			}
			advance += width;
		}
		leadingMargin = 0.0f;
		dx = (corridor.width - advance + trailing) * alignment;
		fragment.height = bottom - y;
		fragment.lastPaint = m_aPaint.Length();
		fragment.lastText = m_aText.Length();
		Check(fragments.Append(fragment));
		if(fLineEnd)
		{
			FinishInlineLine(fragments, y, parentSize, dx);
			advance = 0.0f;
		}
	}
	FinishInlineLine(fragments, y, parentSize, dx);

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::ArrangeVerticalFlow (const CTritonTextContent& content, const CTritonGraphics& graphics,
	IDWriteTextFormat* pFormat, const Column& column, const TritonComputedStyle& style, sysint& index, FLOAT& y)
{
	HRESULT hr = S_OK;
	const TArray<TritonFlowItem>& flow = content.GetFlow();
	bool rightToLeft = CssVerticalRight == style.writingMode;
	FLOAT blockEdge = rightToLeft ? column.x + column.width : column.x;
	FLOAT lineWidth = 0.0f;
	FLOAT advance = 0.0f;
	FLOAT usedHeight = 0.0f;
	FLOAT extent = column.height > 0.0f ? column.height : max(style.fontSize, column.width);
	UINT consumed = 0;
	while(index < flow.Length() && TritonFlowItem::End != flow[index].kind)
	{
		const TritonFlowItem& item = flow[index];
		const TritonComputedStyle& child = content.GetFlowStyle(item);
		bool inlineItem = IsInlineItem(content, item);
		if(!inlineItem && lineWidth > 0.0f)
		{
			blockEdge += rightToLeft ? -lineWidth : lineWidth;
			advance = 0.0f;
			lineWidth = 0.0f;
		}
		sysint firstFlow = index;
		sysint firstPaint = m_aPaint.Length();
		sysint firstText = m_aText.Length();
		sysint firstLayer = column.pPositioning ? column.pPositioning->layers.Length() : 0;
		sysint firstBox = column.pPositioning ? column.pPositioning->boxes.Length() : 0;
		FLOAT width;
		FLOAT height = 0.0f;
		bool endLine = !inlineItem;
		if(TritonFlowItem::Text == item.kind)
		{
			TStackRef<IDWriteTextLayout> layout;
			DWRITE_LINE_METRICS line;
			DWRITE_TEXT_METRICS metrics;
			const TritonTextBlock& block = content.GetBlocks()[item.index];
			TritonTextBlock piece = block;
			piece.ichText += consumed;
			UINT remaining = block.cchText - consumed;
			piece.cchText = min(4096u, remaining);
			FLOAT free = max(0.01f, extent - advance);
			for(;;)
			{
				Check(CreateTextLayout(content, graphics, pFormat, piece, column.width, &layout, true, free));
				Check(ReadInlineLine(layout, false, line));
				if(line.length < piece.cchText || piece.cchText == remaining)
				{
					break;
				}
				piece.cchText = min(remaining, piece.cchText * 2);
				layout.Release();
			}
			UINT end = piece.ichText + min(remaining, max(1u, line.length));
			UINT snapped = content.SnapTextOffset(end, false);
			if(snapped <= piece.ichText)
			{
				snapped = content.SnapTextOffset(end, true);
			}
			UINT count = min(remaining, snapped - piece.ichText);
			if(piece.cchText != count)
			{
				piece.cchText = count;
				layout.Release();
				Check(CreateTextLayout(content, graphics, pFormat, piece, column.width, &layout, true, free));
				Check(ReadInlineLine(layout, false, line));
			}
			width = max(0.01f, line.height);
			Check(layout->SetMaxWidth(width));
			Check(layout->GetMetrics(&metrics));
			if(advance > 0.0f && metrics.height > free)
			{
				blockEdge += rightToLeft ? -lineWidth : lineWidth;
				lineWidth = 0.0f;
				advance = 0.0f;
				continue;
			}
			Column slot = {0.0f, width, extent};
			Check(AppendTextPaint(content, piece, slot, layout, height));
			consumed += count;
			endLine = line.newlineLength != 0 || consumed < block.cchText;
			if(consumed == block.cchText)
			{
				consumed = 0;
				index++;
			}
		}
		else if(CssAbsolute == child.position || CssFixed == child.position)
		{
			Positioning* positioning = PositioningFor(column, child.position);
			PositionedBox box = {index, y + advance, blockEdge};
			CheckIf(!positioning, E_UNEXPECTED);
			Check(positioning->boxes.Append(box));
			index = item.iAfter;
			continue;
		}
		else
		{
			Check(MeasureBoxWidth(content, graphics, pFormat, column, index, column.width, &width));
			FLOAT marginTop = ResolveCssLength(child.margin[CssTop], column.width, 0.0f);
			FLOAT marginBottom = ResolveCssLength(child.margin[CssBottom], column.width, 0.0f);
			Column slot = {0.0f, column.width, extent, max(0.01f, width), NULL, column.pPositioning};
			height = marginTop;
			Check(ArrangeFlowBox(content, graphics, pFormat, slot, index, height));
			height += marginBottom;
			if(advance > 0.0f && advance + height > extent)
			{
				blockEdge += rightToLeft ? -lineWidth : lineWidth;
				advance = 0.0f;
				lineWidth = 0.0f;
			}
		}
		FLOAT left = rightToLeft ? blockEdge - width : blockEdge;
		FLOAT top = y + advance;
		if(CssRelative == child.position)
		{
			FLOAT dx;
			FLOAT dy;
			RelativeOffset(child, column, &dx, &dy);
			left += dx;
			top += dy;
		}
		OffsetPaint(firstPaint, m_aPaint.Length(), firstText, m_aText.Length(), left, top);
		if(column.pPositioning)
		{
			for(sysint i = firstBox; i < column.pPositioning->boxes.Length(); i++)
			{
				column.pPositioning->boxes[i].staticX += left;
				column.pPositioning->boxes[i].staticY += top;
			}
			if(CssRelative == child.position || child.affine.active || child.opacity < 1.0f)
			{
				PositionedLayer layer = {firstPaint, m_aPaint.Length(), firstFlow, child.zIndex};
				Check(RecordPositionedLayer(*column.pPositioning, layer, firstLayer));
			}
		}
		advance += height;
		usedHeight = max(usedHeight, advance);
		lineWidth = max(lineWidth, width);
		if(endLine)
		{
			blockEdge += rightToLeft ? -lineWidth : lineWidth;
			advance = 0.0f;
			lineWidth = 0.0f;
		}
	}
	y += usedHeight;

Cleanup:
	return hr;
}
