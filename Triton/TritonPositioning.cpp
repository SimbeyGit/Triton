#include <windows.h>
#include "Library\Core\CoreDefs.h"
#include "Library\MergeSort.h"
#include "TritonRendering.h"

HRESULT CTritonDisplayList::MeasureBoxWidth (const CTritonTextContent& content, const CTritonGraphics& graphics,
	IDWriteTextFormat* pFormat, const Column& column, sysint index, FLOAT available, FLOAT* pWidth)
{
	HRESULT hr;
	IntrinsicWidth intrinsic;
	const TritonFlowItem& item = content.GetFlow()[index];
	const TritonComputedStyle& style = content.GetFlowStyle(item);
	FLOAT margins = ResolveCssLength(style.margin[CssLeftSide], column.width, 0.0f) +
		ResolveCssLength(style.margin[CssRightSide], column.width, 0.0f);
	FLOAT extra = ResolveCssLength(style.padding[CssLeftSide], column.width, 0.0f) +
		ResolveCssLength(style.padding[CssRightSide], column.width, 0.0f) +
		CssUsedBorderWidth(style, CssLeftSide) + CssUsedBorderWidth(style, CssRightSide);
	if(TritonFlowItem::Image == item.kind || TritonFlowItem::NativeWindow == item.kind)
	{
		*pWidth = margins + extra + ReplacedSize(content, content.GetElement(item.index), column).width;
	}
	else if(CssAuto == style.width.unit || style.width.unit >= CssMinContentSize)
	{
		Check(MeasureFlowWidth(content, graphics, pFormat, index, intrinsic));
		FLOAT shrinkToFit = max(intrinsic.minimum, min(intrinsic.preferred, available));
		if(CssMinContentSize == style.width.unit)
			shrinkToFit = intrinsic.minimum;
		else if(CssMaxContentSize == style.width.unit)
			shrinkToFit = intrinsic.preferred;
		FLOAT inset = style.borderBox ? extra : 0.0f;
		*pWidth = margins + extra + ConstrainCssSize(max(0.0f, shrinkToFit - margins - extra), style.minWidth,
			style.maxWidth, column.width, inset);
		if(IsCssTable(style.display))
		{
			*pWidth = max(intrinsic.minimum, *pWidth);
		}
	}
	else
	{
		FLOAT resolved = ResolveCssLength(style.width, column.width, 0.0f);
		FLOAT inset = style.borderBox ? extra : 0.0f;
		*pWidth = margins + extra + ConstrainCssSize(max(0.0f, resolved - inset), style.minWidth, style.maxWidth, column.width, inset);
	}
	hr = S_OK;

Cleanup:
	return hr;
}

CTritonDisplayList::Column CTritonDisplayList::FloatColumn (const Column& column, FLOAT y, FLOAT height, FLOAT* pNext)
{
	Column result = column;
	FLOAT left = column.x;
	FLOAT right = column.x + column.width;
	*pNext = FLT_MAX;
	if(column.pFloats)
	{
		for(sysint i = 0; i < column.pFloats->Length(); i++)
		{
			const FloatBox& box = (*column.pFloats)[i];
			if(box.rect.top < y + height && y < box.rect.bottom)
			{
				*pNext = min(*pNext, box.rect.bottom);
				if(CssFloatLeft == box.side)
				{
					left = max(left, box.rect.right);
				}
				else
				{
					right = min(right, box.rect.left);
				}
			}
		}
	}
	result.x = left;
	result.width = max(0.0f, right - left);
	return result;
}

HRESULT CTritonDisplayList::ArrangeFloat (const CTritonTextContent& content, const CTritonGraphics& graphics,
	IDWriteTextFormat* pFormat, const Column& column, sysint& index, FLOAT y)
{
	HRESULT hr;
	const TritonComputedStyle& style = content.GetFlowStyle(content.GetFlow()[index]);
	Column slot;
	FLOAT width;
	FLOAT next;
	FLOAT bottom;
	FLOAT exactHeight = 1.0f;
	Check(MeasureBoxWidth(content, graphics, pFormat, column, index, column.width, &width));
	for(sysint i = 0; i < column.pFloats->Length(); i++)
	{
		y = max(y, (*column.pFloats)[i].rect.top);
	}
	for(;;)
	{
		slot = FloatColumn(column, y, exactHeight, &next);
		if(width <= slot.width || FLT_MAX == next)
		{
			break;
		}
		y = next;
	}
	if(CssFloatRight == style.floatSide)
	{
		slot.x += slot.width - width;
	}
	slot.width = column.width;
	slot.outerLimit = width;
	slot.pFloats = NULL;
	bottom = y + ResolveCssLength(style.margin[CssTop], column.width, 0.0f);
	Check(ArrangeFlowBox(content, graphics, pFormat, slot, index, bottom));
	bottom += ResolveCssLength(style.margin[CssBottom], column.width, 0.0f);
	{
		FloatBox exclusion = {{slot.x, y, slot.x + max(0.0f, width), bottom}, style.floatSide};
		Check(column.pFloats->Append(exclusion));
	}

Cleanup:
	return hr;
}

VOID CTritonDisplayList::RelativeOffset (const TritonComputedStyle& style, const Column& column, FLOAT* pX, FLOAT* pY)
{
	*pX = CssAuto != style.inset[CssLeftSide].unit ?
		ResolveCssLength(style.inset[CssLeftSide], column.width, 0.0f) :
		-ResolveCssLength(style.inset[CssRightSide], column.width, 0.0f);
	FLOAT height = max(0.0f, column.height);
	*pY = CssAuto != style.inset[CssTop].unit ?
		ResolveCssLength(style.inset[CssTop], height, 0.0f) :
		-ResolveCssLength(style.inset[CssBottom], height, 0.0f);
}

bool CTritonDisplayList::PaintOrder (const PositionedLayer& a, const PositionedLayer& b, bool* pPositionOrder)
{
	if(*pPositionOrder)
	{
		return a.first < b.first;
	}
	if(a.zIndex != b.zIndex)
	{
		return a.zIndex < b.zIndex;
	}
	return a.flow != b.flow ? a.flow < b.flow : a.first < b.first;
}

HRESULT CTritonDisplayList::RecordPositionedLayer (Positioning& scope, const PositionedLayer& layer, sysint firstChild)
{
	HRESULT hr = S_OK;
	sysint endChild = scope.layers.Length();
	sysint first = layer.first;
	TArray<PositionedLayer> scratch;
	bool fPositionOrder = true;
	if(endChild - firstChild > 1)
	{
		Check(scratch.Resize(endChild - firstChild));
		TMergeSort(&scope.layers[firstChild], endChild - firstChild, &scratch[0], PaintOrder, &fPositionOrder);
	}
	for(sysint i = firstChild; i < endChild; i++)
	{
		const PositionedLayer child = scope.layers[i];
		Assert(child.first >= first && child.end <= layer.end);
		if(first < child.first)
		{
			PositionedLayer segment = {first, child.first, layer.flow, layer.zIndex};
			Check(scope.layers.Append(segment));
		}
		first = child.end;
	}
	if(first < layer.end)
	{
		PositionedLayer segment = {first, layer.end, layer.flow, layer.zIndex};
		Check(scope.layers.Append(segment));
	}

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::ClipPositionedLayers (Positioning& scope, sysint firstLayer, const PaintItem& clip)
{
	HRESULT hr;
	TArray<PositionedLayer> scratch;
	const sysint count = scope.layers.Length() - firstLayer;
	sysint from = m_aPaint.Length();
	sysint to = from + 2 * count;
	bool byPosition = true;
	PaintItem close = {PaintItem::EndClip, {0}, 0, 0};
	Check(scratch.Resize(count));
	TMergeSort(&scope.layers[firstLayer], count, &scratch[0], PaintOrder, &byPosition);
	Check(m_aPaint.Resize(to));
	// Hoisted layers are replayed outside the box's normal paint sequence.
	// Give each layer the same overflow clip before sharing the stacking order.
	for(sysint i = count; i-- > 0;)
	{
		PositionedLayer& layer = scope.layers[firstLayer + i];
		Assert(layer.end <= from);
		sysint tail = from - layer.end;
		sysint length = layer.end - layer.first;
		if(tail)
		{
			to -= tail;
			MoveMemory(&m_aPaint[to], &m_aPaint[layer.end], tail * sizeof(PaintItem));
		}
		sysint end = to;
		m_aPaint[--to] = close;
		to -= length;
		MoveMemory(&m_aPaint[to], &m_aPaint[layer.first], length * sizeof(PaintItem));
		m_aPaint[--to] = clip;
		from = layer.first;
		layer.first = to;
		layer.end = end;
	}
	Assert(from == to);
	hr = S_OK;

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::OrderPositioned (Positioning& scope)
{
	HRESULT hr;
	TArray<PositionedLayer> scratch;
	TArray<PaintItem> ordered;
	sysint length = m_aPaint.Length();
	sysint start = scope.firstPaint;
	bool fPositionOrder = false;
	if(!scope.layers.Length())
	{
		return S_OK;
	}
	Check(scratch.Resize(scope.layers.Length()));
	Check(ordered.Resize(length - start));
	TMergeSort(&scope.layers[0], scope.layers.Length(), &scratch[0], PaintOrder, &fPositionOrder);
	sysint written = 0;
	for(sysint i = 0; i < scope.layers.Length() && scope.layers[i].zIndex < 0; i++)
	{
		const PositionedLayer& layer = scope.layers[i];
		for(sysint j = layer.first; j < layer.end; j++)
		{
			ordered[written++] = m_aPaint[j];
		}
	}
	fPositionOrder = true;
	TMergeSort(&scope.layers[0], scope.layers.Length(), &scratch[0], PaintOrder, &fPositionOrder);
	for(sysint i = 0; i < scope.layers.Length(); i++)
	{
		const PositionedLayer& layer = scope.layers[i];
		for(; start < layer.first; start++)
		{
			ordered[written++] = m_aPaint[start];
		}
		start = layer.end;
	}
	for(; start < length; start++)
	{
		ordered[written++] = m_aPaint[start];
	}
	fPositionOrder = false;
	TMergeSort(&scope.layers[0], scope.layers.Length(), &scratch[0], PaintOrder, &fPositionOrder);
	for(sysint i = 0; i < scope.layers.Length(); i++)
	{
		const PositionedLayer& layer = scope.layers[i];
		if(layer.zIndex >= 0)
		{
			for(sysint j = layer.first; j < layer.end; j++)
			{
				ordered[written++] = m_aPaint[j];
			}
		}
	}
	Assert(written == ordered.Length());
	if(written)
	{
		CopyMemory(&m_aPaint[scope.firstPaint], &ordered[0], written * sizeof(PaintItem));
	}
	hr = S_OK;

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::ArrangePositioned (const CTritonTextContent& content, const CTritonGraphics& graphics,
	IDWriteTextFormat* pFormat, Positioning& scope, bool fFixed, bool fOrder)
{
	HRESULT hr;
	const TArray<TritonFlowItem>& flow = content.GetFlow();
	for(sysint i = 0; i < scope.boxes.Length(); i++)
	{
		const PositionedBox placed = scope.boxes[i];
		const TritonComputedStyle& style = content.GetFlowStyle(flow[placed.flow]);
		FLOAT width = scope.rect.right - scope.rect.left;
		FLOAT height = scope.rect.bottom - scope.rect.top;
		FLOAT left = ResolveCssLength(style.inset[CssLeftSide], width, 0.0f);
		FLOAT right = ResolveCssLength(style.inset[CssRightSide], width, 0.0f);
		FLOAT top = ResolveCssLength(style.inset[CssTop], height, 0.0f);
		FLOAT bottom = ResolveCssLength(style.inset[CssBottom], height, 0.0f);
		FLOAT consumedWidth;
		Column slot = {scope.rect.left, width, height, 0.0f, NULL, &scope};
		if(TritonFlowItem::Image != flow[placed.flow].kind && TritonFlowItem::NativeWindow != flow[placed.flow].kind && CssAuto == style.width.unit &&
			CssAuto != style.inset[CssLeftSide].unit && CssAuto != style.inset[CssRightSide].unit)
		{
			consumedWidth = max(0.01f, width - left - right);
		}
		else
		{
			Check(MeasureBoxWidth(content, graphics, pFormat, slot, placed.flow, max(0.0f, width - left - right), &consumedWidth));
		}
		slot.outerLimit = consumedWidth;
		if(CssAuto != style.inset[CssLeftSide].unit)
		{
			slot.x += left;
			if(CssAuto != style.inset[CssRightSide].unit && CssAuto == style.margin[CssLeftSide].unit)
			{
				const FLOAT remainder = max(0.0f, width - left - right - consumedWidth);
				slot.x += CssAuto == style.margin[CssRightSide].unit ? remainder * 0.5f : remainder;
			}
		}
		else if(CssAuto != style.inset[CssRightSide].unit)
		{
			slot.x = scope.rect.right - right - consumedWidth;
		}
		else
		{
			slot.x = placed.staticX;
		}
		FLOAT start = CssAuto != style.inset[CssTop].unit ? scope.rect.top + top : placed.staticY;
		FLOAT end = start + ResolveCssLength(style.margin[CssTop], width, 0.0f);
		FLOAT outerHeight = height - top - bottom;
		if(CssAuto == style.height.unit && CssAuto != style.inset[CssTop].unit && CssAuto != style.inset[CssBottom].unit)
		{
			slot.pOuterHeight = &outerHeight;
		}
		sysint firstText = m_aText.Length();
		PositionedLayer layer = {m_aPaint.Length(), 0, placed.flow, style.zIndex};
		sysint index = placed.flow;
		sysint firstLayer = scope.layers.Length();
		Check(ArrangeFlowBox(content, graphics, pFormat, slot, index, end));
		end += ResolveCssLength(style.margin[CssBottom], width, 0.0f);
		layer.end = m_aPaint.Length();
		if(CssAuto == style.inset[CssTop].unit && CssAuto != style.inset[CssBottom].unit)
		{
			ShiftPaint(layer.first, layer.end, firstText, m_aText.Length(), scope.rect.bottom - bottom - end);
		}
		if(fFixed)
		{
			for(sysint j = layer.first; j < layer.end; j++)
			{
				m_aPaint[j].fFixed = true;
			}
			for(sysint j = firstText; j < m_aText.Length(); j++)
			{
				m_aText[j].fFixed = true;
			}
		}
		Check(RecordPositionedLayer(scope, layer, firstLayer));
	}
	hr = fOrder ? OrderPositioned(scope) : S_OK;

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::ArrangeBackdrop (const TritonComputedStyle& style, const D2D1_RECT_F& viewport)
{
	HRESULT hr = S_OK;
	if(CssNone == style.display || style.fVisibilityHidden)
	{
		return hr;
	}
	const FLOAT availableWidth = viewport.right - viewport.left;
	const FLOAT availableHeight = viewport.bottom - viewport.top;
	const FLOAT left = ResolveCssLength(style.inset[CssLeftSide], availableWidth, 0.0f);
	const FLOAT right = ResolveCssLength(style.inset[CssRightSide], availableWidth, 0.0f);
	const FLOAT top = ResolveCssLength(style.inset[CssTop], availableHeight, 0.0f);
	const FLOAT bottom = ResolveCssLength(style.inset[CssBottom], availableHeight, 0.0f);
	const FLOAT width = max(0.0f, ResolveCssLength(style.width, availableWidth, availableWidth - left - right));
	const FLOAT height = max(0.0f, ResolveCssLength(style.height, availableHeight, availableHeight - top - bottom));
	FLOAT x = viewport.left + left;
	FLOAT y = viewport.top + top;
	if(CssAuto == style.inset[CssLeftSide].unit && CssAuto != style.inset[CssRightSide].unit)
	{
		x = viewport.right - right - width;
	}
	if(CssAuto == style.inset[CssTop].unit && CssAuto != style.inset[CssBottom].unit)
	{
		y = viewport.bottom - bottom - height;
	}
	const D2D1_RECT_F bounds = D2D1::RectF(x, y, x + width, y + height);
	const FLOAT borders[] = {CssUsedBorderWidth(style, CssTop), CssUsedBorderWidth(style, CssRightSide),
		CssUsedBorderWidth(style, CssBottom), CssUsedBorderWidth(style, CssLeftSide)};
	const sysint first = m_aPaint.Length();
	if(style.opacity < 1.0f)
	{
		PaintItem begin = {PaintItem::BeginOpacity, bounds, 0, 0, true, style.opacity};
		Check(m_aPaint.Append(begin));
	}
	const sysint box = m_aPaint.Length();
	Check(BeginBoxPaint(style, style.background, false, true, -1));
	SetBoxPaint(box, 0, 0, bounds, borders, false, availableWidth);
	for(sysint i = first; i < m_aPaint.Length(); i++)
	{
		m_aPaint[i].fFixed = true;
	}
	if(style.opacity < 1.0f)
	{
		PaintItem end = {PaintItem::EndOpacity, bounds, 0, 0, true};
		Check(m_aPaint.Append(end));
	}

Cleanup:
	return hr;
}

HRESULT CTritonDisplayList::ArrangeTopLayer (const CTritonTextContent& content, const CTritonGraphics& graphics,
	IDWriteTextFormat* format, const D2D1_RECT_F& viewport)
{
	HRESULT hr = S_OK;
	const TArray<TritonFlowItem>& flow = content.GetFlow();
	TArray<sysint> order;
	const FLOAT width = viewport.right - viewport.left;
	const FLOAT height = viewport.bottom - viewport.top;
	Positioning* previousFixed = m_pFixed;
	for(sysint i = content.NormalFlowEnd(); i < flow.Length(); i = flow[i].iAfter)
	{
		const UINT sequence = content.GetElement(flow[i].index).dialogMode;
		sysint position = order.Length();
		Check(order.Append(i));
		while(position > 0 && content.GetElement(flow[order[position - 1]].index).dialogMode > sequence)
		{
			order[position] = order[position - 1];
			position--;
		}
		order[position] = i;
	}
	for(sysint i = 0; i < order.Length(); i++)
	{
		sysint index = order[i];
		const sysint element = flow[index].index;
		const TritonComputedStyle& style = content.GetElement(element).style;
		Check(ArrangeBackdrop(content.DialogBackdrop(element), viewport));
		Positioning containing;
		Positioning fixed;
		containing.rect = fixed.rect = viewport;
		containing.firstPaint = m_aPaint.Length();
		m_pFixed = &fixed;
		Column slot = {viewport.left, width, height, 0.0f, NULL, &containing};
		const FLOAT left = ResolveCssLength(style.inset[CssLeftSide], width, 0.0f);
		const FLOAT right = ResolveCssLength(style.inset[CssRightSide], width, 0.0f);
		const FLOAT top = ResolveCssLength(style.inset[CssTop], height, 0.0f);
		const FLOAT bottom = ResolveCssLength(style.inset[CssBottom], height, 0.0f);
		const bool leftAuto = CssAuto == style.inset[CssLeftSide].unit;
		const bool rightAuto = CssAuto == style.inset[CssRightSide].unit;
		const bool topAuto = CssAuto == style.inset[CssTop].unit;
		const bool bottomAuto = CssAuto == style.inset[CssBottom].unit;
		const FLOAT available = max(1.0f, width - left - right);
		FLOAT used;
		Check(MeasureBoxWidth(content, graphics, format, slot, index, available, &used));
		if(!leftAuto && !rightAuto && CssAuto == style.width.unit)
		{
			used = available;
		}
		slot.outerLimit = used;
		slot.x += left;
		if(leftAuto && !rightAuto)
		{
			slot.x = viewport.right - right - used;
		}
		else if(leftAuto == rightAuto && CssAuto == style.margin[CssLeftSide].unit &&
			CssAuto == style.margin[CssRightSide].unit)
		{
			slot.x += max(0.0f, (available - used) * 0.5f);
		}
		FLOAT y = viewport.top + top + ResolveCssLength(style.margin[CssTop], width, 0.0f);
		const FLOAT start = y;
		const sysint firstText = m_aText.Length();
		Check(ArrangeFlowBox(content, graphics, format, slot, index, y));
		Check(ArrangePositioned(content, graphics, format, containing, false));
		const sysint fixedStart = m_aPaint.Length();
		const sysint fixedText = m_aText.Length();
		fixed.firstPaint = fixedStart;
		Check(ArrangePositioned(content, graphics, format, fixed, true));
		FLOAT shift = 0.0f;
		const FLOAT remaining = height - top - bottom - (y - start);
		if(topAuto && !bottomAuto)
		{
			shift = remaining;
		}
		else if(topAuto == bottomAuto && CssAuto == style.margin[CssTop].unit &&
			CssAuto == style.margin[CssBottom].unit)
		{
			shift = max(0.0f, remaining * 0.5f);
		}
		ShiftPaint(containing.firstPaint, fixedStart, firstText, fixedText, shift);
		if(CssFixed == style.position)
		{
			for(sysint j = containing.firstPaint; j < fixedStart; j++)
			{
				m_aPaint[j].fFixed = true;
			}
			for(sysint j = firstText; j < fixedText; j++)
			{
				m_aText[j].fFixed = true;
			}
		}
	}

Cleanup:
	m_pFixed = previousFixed;
	return hr;
}

CTritonDisplayList::Positioning* CTritonDisplayList::PositioningFor (const Column& column, TritonCssPosition position) const
{
	if(CssFixed != position)
	{
		return column.pPositioning;
	}
	for(Positioning* scope = column.pPositioning; scope; scope = scope->parent)
	{
		if(scope->containsFixed)
		{
			return scope;
		}
	}
	return m_pFixed;
}
