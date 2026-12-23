#include <windows.h>
#include <float.h>
#include <math.h>
#include "Library\Core\CoreDefs.h"
#include "Library\MergeSort.h"
#include "TritonRendering.h"

// Adding padding and borders can round down at a power-of-two boundary.
// Keep the measured text width available when layout subtracts the insets.
static FLOAT IntrinsicFlexWidth (FLOAT content, FLOAT inset)
{
	FLOAT width = content + inset;
	if(width - inset < content)
	{
		width += width * FLT_EPSILON;
	}
	return width;
}

struct CTritonDisplayList::FlexAxes
{
	bool fColumn;
	bool fMainReverse;
	bool fCrossReverse;
	bool fCrossLogicalReverse;
	bool fWrap;
	UINT mainStart;
	UINT mainEnd;
	UINT crossStart;
	UINT crossEnd;
	FLOAT main;
	FLOAT cross;
	FLOAT mainGap;
	FLOAT crossGap;
};

struct CTritonDisplayList::FlexItem
{
	sysint flow;
	const TritonComputedStyle* pStyle;
	TritonFlexAlign align;
	FLOAT margin[4];
	FLOAT inset;
	FLOAT crossInset;
	FLOAT base;
	FLOAT minimum;
	FLOAT maximum;
	FLOAT hypothetical;
	FLOAT target;
	FLOAT violation;
	FLOAT crossSize;
	FLOAT crossMinimum;
	FLOAT crossMaximum;
	FLOAT baseline;
	FLOAT strut;
	bool fStrut;
	bool fCrossAuto;
	bool fText;
	bool fFrozen;
};

struct CTritonDisplayList::FlexLine
{
	sysint first;
	sysint end;
	sysint itemCount;
	FLOAT hypothetical;
	FLOAT crossSize;
	FLOAT baseline;
	FLOAT lastDescent;
};

static FLOAT DefiniteSize (const TritonCssLength& length, FLOAT reference)
{
	return (CssPercent == length.unit && reference < 0.0f) || length.unit >= CssContentSize ?
		-1.0f : ResolveCssLength(length, reference, -1.0f);
}

static FLOAT BorderSize (FLOAT value, FLOAT inset, bool fBorderBox)
{
	return fBorderBox ? max(inset, value) : value + inset;
}

static FLOAT MainOrCross (bool fColumn, const D2D1_SIZE_F& size, bool fMain)
{
	return fColumn == fMain ? size.height : size.width;
}

static bool IsFlexWhitespace (const TritonTextBlock& block, PCWSTR text)
{
	for(UINT i = block.ichText; i < block.ichText + block.cchText; i++)
	{
		WCHAR ch = text[i];
		if(L' ' != ch && L'\t' != ch && L'\r' != ch && L'\n' != ch && L'\f' != ch)
		{
			return false;
		}
	}
	return true;
}

static TritonFlexAlign AxisAlign (TritonFlexAlign align, bool fLogicalReversed, bool fPhysicalReversed, bool fHorizontal)
{
	switch(align)
	{
	case FlexLogicalStart:
	case FlexSelfStart:
		return fLogicalReversed ? FlexEnd : FlexStart;
	case FlexLogicalEnd:
	case FlexSelfEnd:
		return fLogicalReversed ? FlexStart : FlexEnd;
	case FlexLeft:
		return fHorizontal && fPhysicalReversed ? FlexEnd : FlexStart;
	case FlexRight:
		return !fHorizontal || fPhysicalReversed ? FlexStart : FlexEnd;
	}
	return align;
}

static FLOAT FlexOffset (TritonFlexAlign align, FLOAT free, sysint count, FLOAT* pSpacing)
{
	*pSpacing = 0.0f;
	switch(align)
	{
	case FlexEnd:
		return free;
	case FlexCenter:
		return free * 0.5f;
	case FlexSpaceBetween:
		if(count > 1)
		{
			*pSpacing = max(0.0f, free) / (count - 1);
		}
		break;
	case FlexSpaceAround:
		*pSpacing = max(0.0f, free) / count;
		return *pSpacing * 0.5f;
	case FlexSpaceEvenly:
		*pSpacing = max(0.0f, free) / (count + 1);
		return *pSpacing;
	}
	return 0.0f;
}

bool CTritonDisplayList::FlexOrder (const FlexItem& a, const FlexItem& b, bool*)
{
	return a.pStyle->order < b.pStyle->order;
}

HRESULT CTritonDisplayList::MeasureFlexItem (const CTritonTextContent& content, const CTritonGraphics& graphics,
	IDWriteTextFormat* pFormat, const Column& column, sysint index, const D2D1_SIZE_F& size, bool fContentHeight,
	FlexMeasurement& measurement)
{
	HRESULT hr = S_OK;
	CTritonDisplayList probe;
	Positioning root;
	Positioning fixed;
	Column slot = {0.0f, column.width, column.height, 0.0f, NULL, &root, NULL, &size, fContentHeight};
	const TritonFlowItem& item = content.GetFlow()[index];
	FLOAT height = 0.0f;
	if(!m_pFlexMeasurements->Length())
	{
		Check(m_pFlexMeasurements->Resize(content.GetFlow().Length()));
		ZeroMemory(&(*m_pFlexMeasurements)[0], m_pFlexMeasurements->Length() * sizeof(FlexMeasurements));
	}
	FlexMeasurements& cached = (*m_pFlexMeasurements)[index];
	for(UINT i = 0; i < ARRAYSIZE(cached.recent); i++)
	{
		const FlexMeasurement& value = cached.recent[i];
		if(value.fValid && value.size.width == size.width && value.size.height == size.height &&
			value.width == column.width && value.height == column.height && value.fContentHeight == fContentHeight)
		{
			measurement = value;
			goto Cleanup;
		}
	}
	probe.m_pFlexMeasurements = m_pFlexMeasurements;
	probe.m_pFixed = &fixed;
	if(TritonFlowItem::Text == item.kind)
	{
		slot.width = size.width;
		Check(probe.ArrangeText(content, graphics, pFormat, content.GetBlocks()[item.index], slot, height));
	}
	else
	{
		Check(probe.ArrangeFlowBox(content, graphics, pFormat, slot, index, height));
	}
	{
		FLOAT baseline = height;
		FLOAT lastBaseline = height;
		if(probe.m_aText.Length())
		{
			const TextFragment& text = probe.m_aText[0];
			const TextFragment& last = probe.m_aText[probe.m_aText.Length() - 1];
			Check(GetBaseline(text.pLayout, &baseline));
			Check(GetBaseline(last.pLayout, &lastBaseline, true));
			baseline += text.y;
			lastBaseline += last.y;
		}
		FlexMeasurement value = {size, column.width, column.height, height, baseline, lastBaseline, fContentHeight, true};
		cached.recent[1] = cached.recent[0];
		cached.recent[0] = value;
		measurement = value;
	}

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::SizeFlexItem (const CTritonTextContent& content, const CTritonGraphics& graphics,
	IDWriteTextFormat* pFormat, const Column& column, const FlexAxes& axes, FlexItem& item)
{
	HRESULT hr;
	const TritonComputedStyle& style = *item.pStyle;
	const TritonFlowItem& flowItem = content.GetFlow()[item.flow];
	bool fImage = TritonFlowItem::Image == flowItem.kind;
	bool fControl = TritonFlowItem::NativeWindow == flowItem.kind;
	FLOAT widths[4];
	for(UINT i = 0; i < 4; i++)
	{
		item.margin[i] = ResolveCssLength(style.margin[i], column.width, 0.0f);
		widths[i] = ResolveCssLength(style.padding[i], column.width, 0.0f) + CssUsedBorderWidth(style, i);
	}
	D2D1_SIZE_F inset = {widths[CssLeftSide] + widths[CssRightSide], widths[CssTop] + widths[CssBottom]};
	item.inset = MainOrCross(axes.fColumn, inset, true);
	FLOAT crossInset = MainOrCross(axes.fColumn, inset, false);
	item.crossInset = crossInset;
	FLOAT specified = DefiniteSize(axes.fColumn ? style.height : style.width, axes.main);
	FLOAT cross = DefiniteSize(axes.fColumn ? style.width : style.height, axes.cross);
	FLOAT maximum = DefiniteSize(axes.fColumn ? style.maxHeight : style.maxWidth, axes.main);
	FLOAT minimum = DefiniteSize(axes.fColumn ? style.minHeight : style.minWidth, axes.main);
	FLOAT crossMin = DefiniteSize(axes.fColumn ? style.minWidth : style.minHeight, axes.cross);
	FLOAT crossMax = DefiniteSize(axes.fColumn ? style.maxWidth : style.maxHeight, axes.cross);
	item.crossMinimum = crossMin < 0.0f ? crossInset : BorderSize(crossMin, crossInset, style.borderBox);
	item.crossMaximum = crossMax < 0.0f ? FLT_MAX : max(item.crossMinimum, BorderSize(crossMax, crossInset, style.borderBox));
	item.crossSize = cross < 0.0f ? -1.0f : min(item.crossMaximum,
		max(item.crossMinimum, BorderSize(cross, crossInset, style.borderBox)));
	item.fCrossAuto = cross < 0.0f;
	FLOAT crossRoom = max(0.0f, axes.cross - item.margin[axes.crossStart] - item.margin[axes.crossEnd]);
	IntrinsicWidth intrinsic = {0};
	if(item.fText)
	{
		Check(MeasureTextWidth(content, graphics, pFormat, content.GetBlocks()[flowItem.index], intrinsic));
		intrinsic.contentMinimum = intrinsic.minimum;
		intrinsic.contentPreferred = intrinsic.preferred;
	}
	else if(!fImage && !fControl)
	{
		Check(MeasureFlowWidth(content, graphics, pFormat, item.flow, intrinsic));
	}
	FLOAT minContent;
	FLOAT maxContent;
	if(fControl)
	{
		Column unbounded = {0.0f, -1.0f, -1.0f};
		D2D1_SIZE_F size = ReplacedSize(content, content.GetElement(flowItem.index), unbounded);
		minContent = maxContent = (axes.fColumn ? size.height : size.width) + item.inset;
		if(axes.fColumn && item.fCrossAuto)
		{
			item.crossSize = min(item.crossMaximum, max(item.crossMinimum, size.width + crossInset));
		}
	}
	else if(fImage)
	{
		const TritonResource& image = content.Image(content.GetElement(flowItem.index).iImage);
		FLOAT mainSize = static_cast<FLOAT>(axes.fColumn ? image.height : image.width);
		FLOAT crossSize = static_cast<FLOAT>(axes.fColumn ? image.width : image.height);
		minContent = mainSize + item.inset;
		maxContent = minContent;
		if(!item.fCrossAuto)
		{
			FLOAT transferred = max(0.0f, item.crossSize - crossInset) * mainSize / crossSize + item.inset;
			minContent = min(minContent, transferred);
			maxContent = transferred;
		}
		if(axes.fColumn && item.fCrossAuto)
		{
			item.crossSize = min(item.crossMaximum, max(item.crossMinimum, crossSize + crossInset));
		}
	}
	else if(!axes.fColumn)
	{
		minContent = IntrinsicFlexWidth(intrinsic.contentMinimum, item.inset);
		maxContent = IntrinsicFlexWidth(intrinsic.contentPreferred, item.inset);
	}
	else
	{
		if(item.fCrossAuto)
		{
			FLOAT fit = max(IntrinsicFlexWidth(intrinsic.contentMinimum, crossInset),
				min(crossRoom, IntrinsicFlexWidth(intrinsic.contentPreferred, crossInset)));
			if(!axes.fWrap && FlexStretch == item.align && CssAuto != style.margin[axes.crossStart].unit &&
				CssAuto != style.margin[axes.crossEnd].unit)
			{
				fit = crossRoom;
			}
			item.crossSize = min(item.crossMaximum, max(item.crossMinimum, fit));
		}
		D2D1_SIZE_F size = {item.crossSize, -1.0f};
		FlexMeasurement measure;
		Check(MeasureFlexItem(content, graphics, pFormat, column, item.flow, size, true, measure));
		minContent = measure.measuredHeight;
		maxContent = minContent;
	}
	{
		const TritonCssLength& basis = style.flexBasis;
		FLOAT resolved = DefiniteSize(basis, axes.main);
		if(resolved >= 0.0f)
		{
			// The flex base can be smaller than its insets. The hypothetical size floors it.
			item.base = style.borderBox ? resolved : resolved + item.inset;
		}
		else if(CssAuto == basis.unit && specified >= 0.0f)
		{
			item.base = style.borderBox ? specified : specified + item.inset;
		}
		else if(CssMinContentSize == basis.unit)
		{
			item.base = minContent;
		}
		else if(CssFitContentSize == basis.unit && axes.main >= 0.0f)
		{
			item.base = min(maxContent, max(minContent, axes.main - item.margin[axes.mainStart] - item.margin[axes.mainEnd]));
		}
		else
		{
			item.base = maxContent;
		}
		item.maximum = maximum < 0.0f ? FLT_MAX : BorderSize(maximum, item.inset, style.borderBox);
		if(minimum >= 0.0f)
		{
			item.minimum = BorderSize(minimum, item.inset, style.borderBox);
		}
		else if(CssAuto == (axes.fColumn ? style.minHeight : style.minWidth).unit && CssVisibleOverflow == style.overflowX)
		{
			FLOAT automatic = specified < 0.0f ? minContent : min(minContent, BorderSize(specified, item.inset, style.borderBox));
			item.minimum = min(item.maximum, automatic);
		}
		item.minimum = max(item.inset, item.minimum);
		item.maximum = max(item.minimum, item.maximum);
		item.hypothetical = min(item.maximum, max(item.minimum, item.base));
	}
	hr = S_OK;

Cleanup:
	return hr;
}

VOID CTritonDisplayList::ResolveFlexLine (TArray<FlexItem>& items, const FlexLine& line, FLOAT available)
{
	bool fGrow = line.hypothetical < available;
	double remaining = available - line.hypothetical;
	for(sysint i = line.first; i < line.end; i++)
	{
		FlexItem& item = items[i];
		FLOAT factor = fGrow ? item.pStyle->flexGrow : item.pStyle->flexShrink;
		item.fFrozen = item.fStrut || factor == 0.0f || (fGrow ? item.base > item.hypothetical : item.base < item.hypothetical);
		item.target = item.fFrozen ? item.hypothetical : item.base;
		remaining += item.hypothetical - item.target;
	}
	double initialFree = remaining;
	for(;;)
	{
		double factors = 0.0;
		double scaled = 0.0;
		for(sysint i = line.first; i < line.end; i++)
		{
			const FlexItem& item = items[i];
			if(!item.fFrozen)
			{
				FLOAT factor = fGrow ? item.pStyle->flexGrow : item.pStyle->flexShrink;
				factors += factor;
				scaled += fGrow ? factor : factor * max(0.0f, item.base - item.inset);
			}
		}
		if(factors <= 0.0)
		{
			break;
		}
		double free = remaining;
		if(factors < 1.0 && fabs(initialFree * factors) < fabs(free))
		{
			free = initialFree * factors;
		}
		double totalViolation = 0.0;
		for(sysint i = line.first; i < line.end; i++)
		{
			FlexItem& item = items[i];
			if(!item.fFrozen)
			{
				FLOAT factor = fGrow ? item.pStyle->flexGrow : item.pStyle->flexShrink * max(0.0f, item.base - item.inset);
				FLOAT target = item.base;
				if(scaled > 0.0 && (fGrow ? free > 0.0 : free < 0.0))
				{
					target += static_cast<FLOAT>(free * (factor / scaled));
				}
				item.target = min(item.maximum, max(item.minimum, target));
				item.violation = item.target - target;
				totalViolation += item.violation;
			}
		}
		if(fabs(totalViolation) < 0.000001)
		{
			break;
		}
		for(sysint i = line.first; i < line.end; i++)
		{
			FlexItem& item = items[i];
			if(!item.fFrozen && (totalViolation > 0.0 ? item.violation > 0.0f : item.violation < 0.0f))
			{
				item.fFrozen = true;
				remaining -= item.target - item.base;
			}
		}
	}
}

#include "TritonGridLayout.inl"

HRESULT CTritonDisplayList::ArrangeFlex (const CTritonTextContent& content, const CTritonGraphics& graphics,
	IDWriteTextFormat* pFormat, const Column& column, const TritonComputedStyle& style, sysint& index, FLOAT& y,
	FLOAT minHeight, FLOAT maxHeight)
{
	HRESULT hr = S_OK;
	const TArray<TritonFlowItem>& flow = content.GetFlow();
	TArray<FlexItem> items;
	TArray<FlexItem> scratch;
	TArray<FlexLine> lines;
	TArray<sysint> positioned;
	Positioning itemLayers;
	TritonComputedStyle anonymous;
	MakeAnonymousStyle(anonymous, style, CssBlock);
	FlexAxes axes;
	axes.fColumn = style.flexDirection >= FlexColumn;
	bool fReverse = FlexRowReverse == style.flexDirection || FlexColumnReverse == style.flexDirection;
	axes.fMainReverse = fReverse != (!axes.fColumn && style.rtl);
	axes.fWrap = FlexNowrap != style.flexWrap;
	axes.fCrossLogicalReverse = FlexWrapReverse == style.flexWrap;
	axes.fCrossReverse = axes.fCrossLogicalReverse != (axes.fColumn && style.rtl);
	axes.mainStart = axes.fColumn ? (axes.fMainReverse ? CssBottom : CssTop) : (axes.fMainReverse ? CssRightSide : CssLeftSide);
	axes.mainEnd = (axes.mainStart + 2) % 4;
	axes.crossStart = axes.fColumn ? (axes.fCrossReverse ? CssRightSide : CssLeftSide) : (axes.fCrossReverse ? CssBottom : CssTop);
	axes.crossEnd = (axes.crossStart + 2) % 4;
	axes.main = axes.fColumn ? column.height : column.width;
	axes.cross = axes.fColumn ? column.width : column.height;
	axes.mainGap = max(0.0f, DefiniteSize(style.gap[axes.fColumn ? 0 : 1], axes.main));
	axes.crossGap = max(0.0f, DefiniteSize(style.gap[axes.fColumn ? 1 : 0], axes.cross));
	FLOAT lineLimit = axes.main < 0.0f ? maxHeight : axes.main;
	FLOAT mainSize = axes.main;
	FLOAT crossSize = axes.cross;
	FLOAT totalCross = 0.0f;
	TritonFlexAlign justify = AxisAlign(style.justifyContent, fReverse, axes.fMainReverse, !axes.fColumn);
	TritonFlexAlign alignContent = AxisAlign(style.alignContent, axes.fCrossLogicalReverse, axes.fCrossReverse, axes.fColumn);
	FLOAT top = y;
	bool fHasCollapsed = false;
	for(; index < flow.Length() && TritonFlowItem::End != flow[index].kind; index = flow[index].iAfter)
	{
		const TritonFlowItem& item = flow[index];
		FlexItem box = {0};
		box.flow = index;
		box.fText = TritonFlowItem::Text == item.kind;
		box.pStyle = box.fText ? &anonymous : &content.GetFlowStyle(item);
		if(box.fText && IsFlexWhitespace(content.GetBlocks()[item.index], content.GetText()))
		{
			continue;
		}
		if(CssAbsolute == box.pStyle->position || CssFixed == box.pStyle->position)
		{
			Check(positioned.Append(index));
			continue;
		}
		TritonFlexAlign align = FlexAuto == box.pStyle->alignSelf ? style.alignItems : box.pStyle->alignSelf;
		if(axes.fColumn && (FlexSelfStart == align || FlexSelfEnd == align))
		{
			align = AxisAlign(align, axes.fCrossReverse != box.pStyle->rtl, axes.fCrossReverse, true);
		}
		box.align = AxisAlign(align, axes.fCrossLogicalReverse, axes.fCrossReverse, axes.fColumn);
		if(axes.fColumn && (FlexBaseline == box.align || FlexLastBaseline == box.align))
		{
			box.align = FlexLastBaseline == box.align ? FlexEnd : FlexStart;
		}
		Check(SizeFlexItem(content, graphics, pFormat, column, axes, box));
		Check(items.Append(box));
		fHasCollapsed |= !box.fText && box.pStyle->fFlexCollapse;
	}
	if(items.Length() > 1)
	{
		Check(scratch.Resize(items.Length()));
		TMergeSort(&items[0], items.Length(), &scratch[0], FlexOrder, static_cast<bool*>(NULL));
	}
	for(bool fStruts = false;; fStruts = true)
	{
		lines.Clear();
		mainSize = axes.main;
		totalCross = 0.0f;
		for(sysint i = 0; i < items.Length();)
		{
			FlexLine line = {i, i};
			do
			{
				const FlexItem& item = items[i];
				if(item.fStrut)
				{
					i++;
					continue;
				}
				FLOAT extent = item.hypothetical + item.margin[axes.mainStart] + item.margin[axes.mainEnd];
				FLOAT sum = line.hypothetical + (line.itemCount ? axes.mainGap : 0.0f) + extent;
				if(axes.fWrap && line.itemCount && sum > lineLimit + 0.0001f)
				{
					break;
				}
				line.hypothetical = sum;
				line.itemCount++;
				i++;
			} while(i < items.Length());
			line.end = i;
			Check(lines.Append(line));
			if(axes.main < 0.0f)
			{
				mainSize = max(mainSize, line.hypothetical);
			}
		}
		if(axes.main < 0.0f)
		{
			mainSize = max(minHeight, min(maxHeight, max(0.0f, mainSize)));
		}
		for(sysint i = 0; i < lines.Length(); i++)
		{
			FlexLine& line = lines[i];
			ResolveFlexLine(items, line, mainSize);
			FLOAT descent = 0.0f;
			FLOAT lastAscent = 0.0f;
			for(sysint j = line.first; j < line.end; j++)
			{
				FlexItem& item = items[j];
				if(item.fStrut)
				{
					line.crossSize = max(line.crossSize, item.strut);
					continue;
				}
				const TritonComputedStyle& childStyle = *item.pStyle;
				const TritonFlowItem& child = flow[item.flow];
				bool fImage = TritonFlowItem::Image == child.kind;
				bool fEarlyStretch = !axes.fWrap && axes.cross >= 0.0f && FlexStretch == item.align && item.fCrossAuto &&
					CssAuto != childStyle.margin[axes.crossStart].unit && CssAuto != childStyle.margin[axes.crossEnd].unit;
				if(!axes.fColumn && !fEarlyStretch)
				{
					D2D1_SIZE_F size = {item.target, -1.0f};
					FlexMeasurement measure;
					Check(MeasureFlexItem(content, graphics, pFormat, column, item.flow, size, false, measure));
					item.crossSize = min(item.crossMaximum, max(item.crossMinimum, measure.measuredHeight));
					FLOAT baseline = FlexLastBaseline == item.align ? measure.lastBaseline : measure.baseline;
					item.baseline = axes.fCrossReverse ? item.crossSize - baseline : baseline;
				}
				else if(axes.fColumn && fImage && item.fCrossAuto && FlexStretch != item.align)
				{
					const TritonResource& image = content.Image(content.GetElement(child.index).iImage);
					item.crossSize = min(item.crossMaximum, max(item.crossMinimum,
						max(0.0f, item.target - item.inset) * image.width / image.height + item.crossInset));
				}
				FLOAT before = item.margin[axes.crossStart];
				FLOAT after = item.margin[axes.crossEnd];
				if(CssAuto != childStyle.margin[axes.crossStart].unit && CssAuto != childStyle.margin[axes.crossEnd].unit)
				{
					if(FlexBaseline == item.align)
					{
						line.baseline = max(line.baseline, item.baseline + before);
						descent = max(descent, item.crossSize - item.baseline + after);
					}
					else if(FlexLastBaseline == item.align)
					{
						lastAscent = max(lastAscent, item.baseline + before);
						line.lastDescent = max(line.lastDescent, item.crossSize - item.baseline + after);
					}
				}
				line.crossSize = max(line.crossSize, item.crossSize + before + after);
			}
			line.crossSize = max(line.crossSize, line.baseline + descent);
			line.crossSize = max(line.crossSize, lastAscent + line.lastDescent);
			if(!axes.fWrap && axes.cross >= 0.0f)
			{
				line.crossSize = axes.cross;
			}
			else if(!axes.fWrap)
			{
				line.crossSize = max(minHeight, min(maxHeight, line.crossSize));
			}
			totalCross += line.crossSize + (i ? axes.crossGap : 0.0f);
		}
		if(!fHasCollapsed || fStruts)
		{
			break;
		}
		for(sysint i = 0; i < lines.Length(); i++)
		{
			const FlexLine& line = lines[i];
			for(sysint j = line.first; j < line.end; j++)
			{
				FlexItem& item = items[j];
				if(!item.fText && item.pStyle->fFlexCollapse)
				{
					item.fStrut = true;
					item.hypothetical = 0.0f;
					item.strut = line.crossSize;
				}
			}
		}
		}
		if(axes.cross < 0.0f)
		{
			crossSize = max(minHeight, min(maxHeight, totalCross));
	}
	itemLayers.firstPaint = m_aPaint.Length();
	if(lines.Length())
	{
		FLOAT lineSpacing = 0.0f;
		FLOAT extra = crossSize - totalCross;
		FLOAT stretch = axes.fWrap && FlexStretch == alignContent ? max(0.0f, extra) / lines.Length() : 0.0f;
		FLOAT crossCursor = axes.fWrap ? FlexOffset(alignContent, extra, lines.Length(), &lineSpacing) : 0.0f;
		for(sysint i = 0; i < lines.Length(); i++)
		{
			const FlexLine& line = lines[i];
			FLOAT lineCross = line.crossSize + stretch;
			if(!axes.fColumn && CssPrint == content.GetMedia())
			{
				FLOAT start = top + (axes.fCrossReverse ? crossSize - crossCursor - lineCross : crossCursor);
				Check(RecordFragmentBand(-1, D2D1::RectF(column.x, start, column.x + column.width, start + lineCross)));
			}
			FLOAT mainRoom = mainSize - axes.mainGap * max(static_cast<sysint>(0), line.itemCount - 1);
			UINT autoMargins = 0;
			for(sysint j = line.first; j < line.end; j++)
			{
				const FlexItem& item = items[j];
				if(item.fStrut)
				{
					continue;
				}
				mainRoom -= item.target + item.margin[axes.mainStart] + item.margin[axes.mainEnd];
				autoMargins += CssAuto == item.pStyle->margin[axes.mainStart].unit;
				autoMargins += CssAuto == item.pStyle->margin[axes.mainEnd].unit;
			}
			FLOAT shared = autoMargins ? max(0.0f, mainRoom) / autoMargins : 0.0f;
			FLOAT mainSpacing = 0.0f;
			FLOAT mainCursor = shared > 0.0f || !line.itemCount ? 0.0f : FlexOffset(justify, mainRoom, line.itemCount, &mainSpacing);
			for(sysint j = line.first; j < line.end; j++)
			{
				const FlexItem& item = items[j];
				if(item.fStrut)
				{
					continue;
				}
				const TritonComputedStyle& childStyle = *item.pStyle;
				UINT mainStart = axes.mainStart;
				UINT mainEnd = axes.mainEnd;
				UINT crossStart = axes.crossStart;
				UINT crossEnd = axes.crossEnd;
				bool fAutoBefore = CssAuto == childStyle.margin[crossStart].unit;
				bool fAutoAfter = CssAuto == childStyle.margin[crossEnd].unit;
				bool fStretch = !item.fText && FlexStretch == item.align && item.fCrossAuto && !fAutoBefore && !fAutoAfter;
				FLOAT crossExtent = item.crossSize;
				if(fStretch)
				{
					crossExtent = min(item.crossMaximum, max(item.crossMinimum, lineCross - item.margin[crossStart] - item.margin[crossEnd]));
				}
				FLOAT free = lineCross - crossExtent - item.margin[crossStart] - item.margin[crossEnd];
				FLOAT adjustment = 0.0f;
				if(fAutoBefore || fAutoAfter)
				{
					if(free > 0.0f && fAutoBefore)
					{
						adjustment = fAutoAfter ? free * 0.5f : free;
					}
				}
				else if(FlexBaseline == item.align)
				{
					adjustment = line.baseline - item.baseline - item.margin[crossStart];
				}
				else if(FlexLastBaseline == item.align)
				{
					adjustment = lineCross - line.lastDescent - item.baseline - item.margin[crossStart];
				}
				else
				{
					FLOAT unused;
					adjustment = FlexOffset(item.align, free, 1, &unused);
				}
				FLOAT along = mainCursor + item.margin[mainStart] + (CssAuto == childStyle.margin[mainStart].unit ? shared : 0.0f);
				FLOAT across = crossCursor + item.margin[crossStart] + adjustment;
				if(axes.fMainReverse)
				{
					along = mainSize - along - item.target;
				}
				if(axes.fCrossReverse)
				{
					across = crossSize - across - crossExtent;
				}
				FLOAT x = column.x + (axes.fColumn ? across : along);
				FLOAT childY = top + (axes.fColumn ? along : across);
				D2D1_SIZE_F size = {axes.fColumn ? crossExtent : item.target, axes.fColumn ? item.target : (fStretch ? crossExtent : -1.0f)};
				if(item.fText)
				{
					Column slot = {x, size.width, -1.0f};
					Check(ArrangeText(content, graphics, pFormat, content.GetBlocks()[flow[item.flow].index], slot, childY));
				}
				else
				{
					Column slot = {x - item.margin[CssLeftSide], column.width, column.height, 0.0f, NULL, column.pPositioning, NULL, &size};
					slot.fIndefiniteFlexHeight = axes.fColumn && axes.main < 0.0f &&
						DefiniteSize(childStyle.flexBasis, axes.main) < 0.0f &&
						(CssAuto != childStyle.flexBasis.unit || DefiniteSize(childStyle.height, axes.main) < 0.0f);
					sysint child = item.flow;
					sysint firstText = m_aText.Length();
					PositionedLayer layer = {m_aPaint.Length(), 0, j, childStyle.zIndex};
					Check(ArrangeFlowBox(content, graphics, pFormat, slot, child, childY));
					layer.end = m_aPaint.Length();
					if(CssRelative == childStyle.position)
					{
						FLOAT dx;
						FLOAT dy;
						RelativeOffset(childStyle, column, &dx, &dy);
						OffsetPaint(layer.first, layer.end, firstText, m_aText.Length(), dx, dy);
					}
					if(childStyle.zIndex && layer.end > layer.first)
					{
						Check(itemLayers.layers.Append(layer));
					}
				}
				mainCursor += item.target + item.margin[mainStart] + item.margin[mainEnd] + axes.mainGap + mainSpacing;
				mainCursor += (CssAuto == childStyle.margin[mainStart].unit ? shared : 0.0f) +
					(CssAuto == childStyle.margin[mainEnd].unit ? shared : 0.0f);
			}
			crossCursor += lineCross + axes.crossGap + lineSpacing;
		}
	}
	Check(OrderPositioned(itemLayers));
	for(sysint i = 0; i < positioned.Length(); i++)
	{
		sysint child = positioned[i];
		const TritonComputedStyle& childStyle = content.GetFlowStyle(flow[child]);
		Positioning* pScope = PositioningFor(column, childStyle.position);
		PositionedBox box = {child, top, column.x};
		bool fStaticX = CssAuto == childStyle.inset[CssLeftSide].unit && CssAuto == childStyle.inset[CssRightSide].unit;
		bool fStaticY = CssAuto == childStyle.inset[CssTop].unit && CssAuto == childStyle.inset[CssBottom].unit;
		if(fStaticX || fStaticY)
		{
			FLOAT outerWidth;
			Check(MeasureBoxWidth(content, graphics, pFormat, column, child, column.width, &outerWidth));
			FLOAT margins = ResolveCssLength(childStyle.margin[CssLeftSide], column.width, 0.0f) +
				ResolveCssLength(childStyle.margin[CssRightSide], column.width, 0.0f);
			D2D1_SIZE_F size = {max(0.0f, outerWidth - margins), -1.0f};
			FlexMeasurement measure;
			Check(MeasureFlexItem(content, graphics, pFormat, column, child, size, false, measure));
			FLOAT outerHeight = measure.measuredHeight + ResolveCssLength(childStyle.margin[CssTop], column.width, 0.0f) +
				ResolveCssLength(childStyle.margin[CssBottom], column.width, 0.0f);
			FLOAT main = axes.fColumn ? outerHeight : outerWidth;
			FLOAT cross = axes.fColumn ? outerWidth : outerHeight;
			TritonFlexAlign childAlign = FlexAuto == childStyle.alignSelf ? style.alignItems : childStyle.alignSelf;
			childAlign = AxisAlign(childAlign, axes.fCrossLogicalReverse, axes.fCrossReverse, axes.fColumn);
			FLOAT unused;
			FLOAT along = FlexOffset(justify, mainSize - main, 1, &unused);
			FLOAT across = FlexOffset(childAlign, crossSize - cross, 1, &unused);
			if(axes.fMainReverse)
			{
				along = mainSize - along - main;
			}
			if(axes.fCrossReverse)
			{
				across = crossSize - across - cross;
			}
			box.staticX += axes.fColumn ? across : along;
			box.staticY += axes.fColumn ? along : across;
		}
		Check(pScope->boxes.Append(box));
	}
	y += axes.fColumn ? mainSize : crossSize;
	hr = S_OK;

Cleanup:
	return hr;
}
