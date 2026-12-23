// Row-major Grid uses the same measured border boxes and positioning scopes
// as Flex. Only the placement and track sizing steps are specific to Grid.
struct GridAxisTrack
{
	FLOAT size;
	FLOAT fraction;
	FLOAT start;
	bool flexible;
	bool intrinsic;
	bool automatic;
};

struct GridPlacement
{
	sysint index;
	UINT column;
	UINT row;
	UINT span;
	FLOAT width;
	FLOAT height;
	FLOAT margin[4];
	INT order;
};

static bool GridOrder (const GridPlacement& a, const GridPlacement& b, bool*)
{
	return a.order < b.order;
}

static GridAxisTrack GridTrack (const TritonGridTemplate* spec, UINT index, FLOAT reference)
{
	GridAxisTrack result = {};
	if(spec && (spec->automatic || index < spec->count))
	{
		const TritonGridTrack& track = spec->tracks[spec->automatic ? 0 : index];
		result.size = max(0.0f, DefiniteSize(track.minimum, reference));
		result.fraction = track.fraction;
		result.flexible = track.fraction > 0.0f;
		FLOAT definite = DefiniteSize(track.size, reference);
		result.automatic = !result.flexible && definite < 0.0f;
		result.intrinsic = result.automatic || (result.flexible && CssAuto == track.minimum.unit);
		result.size = max(result.size, definite);
	}
	else
	{
		result.intrinsic = true;
		result.automatic = true;
	}
	return result;
}

static FLOAT DistributeGrid (TArray<GridAxisTrack>& tracks, FLOAT gap, FLOAT available, bool stretch)
{
	FLOAT free = available - gap * (tracks.Length() - 1);
	FLOAT fractions = 0.0f;
	UINT automatic = 0;
	for(sysint i = 0; i < tracks.Length(); ++i)
	{
		const GridAxisTrack& track = tracks[i];
		if(track.flexible)
			fractions += track.fraction;
		else
			free -= track.size;
		if(track.automatic)
			++automatic;
	}
	// Freeze undersized tracks before redistributing the remaining fractions.
	FLOAT unit = 0.0f;
	if(available >= 0.0f && fractions > 0.0f)
	{
		for(UINT pass = 0; pass <= 64; ++pass)
		{
			unit = max(0.0f, free) / max(1.0f, fractions);
			bool frozen = false;
			for(sysint i = 0; i < tracks.Length(); ++i)
			{
				GridAxisTrack& track = tracks[i];
				if(track.flexible && track.fraction * unit < track.size)
				{
					track.flexible = false;
					fractions -= track.fraction;
					free -= track.size;
					frozen = true;
				}
			}
			if(!frozen)
				break;
		}
	}
	else if(available < 0.0f)
	{
		for(sysint i = 0; i < tracks.Length(); ++i)
		{
			if(tracks[i].flexible)
				unit = max(unit, tracks[i].size / tracks[i].fraction);
		}
	}
	FLOAT cursor = 0.0f;
	for(sysint i = 0; i < tracks.Length(); ++i)
	{
		GridAxisTrack& track = tracks[i];
		track.start = cursor;
		if(track.flexible)
			track.size = max(track.size, unit * track.fraction);
		else if(track.automatic && stretch && fractions <= 0.0f && free > 0.0f)
			track.size += free / automatic;
		cursor += track.size + gap;
	}
	return cursor - gap;
}

HRESULT CTritonDisplayList::ArrangeGrid (const CTritonTextContent& content, const CTritonGraphics& graphics,
	IDWriteTextFormat* format, const Column& column, const TritonComputedStyle& style, sysint& index, FLOAT& y)
{
	HRESULT hr = S_OK;
	const TArray<TritonFlowItem>& flow = content.GetFlow();
	TArray<GridPlacement> items;
	TArray<GridAxisTrack> columns;
	TArray<GridAxisTrack> rows;
	const TritonGridTemplate* horizontal = style.grid[0];
	const TritonGridTemplate* vertical = style.grid[1];
	UINT count = horizontal ? horizontal->count : 1;
	UINT cursor = 0;
	UINT row = 0;
	UINT occupied = 0;
	FLOAT gap = max(0.0f, DefiniteSize(style.gap[1], column.width));
	FLOAT lineGap = max(0.0f, DefiniteSize(style.gap[0], column.height));
	TritonComputedStyle anonymous;
	Positioning layers;
	MakeAnonymousStyle(anonymous, style, CssBlock);
	if(horizontal && horizontal->automatic)
	{
		FLOAT base = max(1.0f, GridTrack(horizontal, 0, column.width).size);
		count = static_cast<UINT>(max(1.0f, min(64.0f, (column.width + gap) / (base + gap))));
	}
	for(; index < flow.Length() && flow[index].kind != TritonFlowItem::End; index = flow[index].iAfter)
	{
		const TritonFlowItem& item = flow[index];
		bool text = TritonFlowItem::Text == item.kind;
		if(text && IsFlexWhitespace(content.GetBlocks()[item.index], content.GetText()))
			continue;
		const TritonComputedStyle& child = text ? anonymous : content.GetFlowStyle(item);
		if(CssAbsolute == child.position || CssFixed == child.position)
		{
			PositionedBox box = {index, y, column.x};
			Check(PositioningFor(column, child.position)->boxes.Append(box));
			continue;
		}
		CheckIf(items.Length() >= 4096, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		GridPlacement cell = {index};
		cell.order = child.order;
		Check(items.Append(cell));
	}
	if(items.Length() > 1)
	{
		TArray<GridPlacement> scratch;
		Check(scratch.Resize(items.Length()));
		TMergeSort(&items[0], items.Length(), &scratch[0], GridOrder, static_cast<bool*>(NULL));
	}
	for(sysint i = 0; i < items.Length(); ++i)
	{
		GridPlacement& cell = items[i];
		const TritonFlowItem& item = flow[cell.index];
		const TritonComputedStyle& child = item.kind == TritonFlowItem::Text ? anonymous : content.GetFlowStyle(item);
		UINT start = child.gridColumn ? min(child.gridColumn - 1, count - 1) : cursor;
		UINT span = min(max(1U, child.gridSpan), count);
		if(start < cursor || (!child.gridColumn && start + span > count))
		{
			++row;
			if(!child.gridColumn)
				start = 0;
		}
		cell.column = start;
		cell.span = min(count - start, span);
		cell.row = row;
		cursor = start + cell.span;
		occupied = max(occupied, cursor);
	}
	if(horizontal && 1 == horizontal->automatic)
		count = max(1U, occupied);
	for(UINT i = 0; i < count; ++i)
	{
		Check(columns.Append(GridTrack(horizontal, i, column.width)));
	}
	UINT lines = max(vertical ? vertical->count : 0, items.Length() ? row + 1 : 0);
	for(UINT i = 0; i < lines; ++i)
	{
		Check(rows.Append(GridTrack(vertical, i, column.height)));
	}
	for(sysint i = 0; i < items.Length(); ++i)
	{
		const GridPlacement& cell = items[i];
		GridAxisTrack& track = columns[cell.column];
		if(!track.intrinsic || cell.span != 1)
			continue;
		const TritonFlowItem& item = flow[cell.index];
		IntrinsicWidth width = {};
		if(item.kind == TritonFlowItem::Text)
		{
			Check(MeasureTextWidth(content, graphics, format, content.GetBlocks()[item.index], width));
		}
		else if(item.kind == TritonFlowItem::Begin)
		{
			Check(MeasureFlowWidth(content, graphics, format, cell.index, width));
		}
		else
		{
			Check(MeasureBoxWidth(content, graphics, format, column, cell.index, column.width, &width.minimum));
			width.preferred = width.minimum;
		}
		track.size = max(track.size, track.automatic && count > 1 ? width.preferred : width.minimum);
	}
	FLOAT extent = DistributeGrid(columns, gap, column.width,
		FlexStart == style.justifyContent || FlexStretch == style.justifyContent);
	FLOAT unused;
	FLOAT offset = FlexOffset(style.justifyContent, max(0.0f, column.width - extent), count, &unused);
	for(sysint i = 0; i < items.Length(); ++i)
	{
		GridPlacement& cell = items[i];
		const GridAxisTrack& last = columns[cell.column + cell.span - 1];
		FLOAT width = last.start + last.size - columns[cell.column].start + (cell.span - 1) * unused;
		const TritonFlowItem& item = flow[cell.index];
		const TritonComputedStyle& child = item.kind == TritonFlowItem::Text ? anonymous : content.GetFlowStyle(item);
		Column slot = {0.0f, width, -1.0f, 0.0f, NULL, column.pPositioning};
		for(UINT side = 0; side < 4; ++side)
			cell.margin[side] = ResolveCssLength(child.margin[side], width, 0.0f);
		FLOAT outer = width;
		if(CssAuto != child.width.unit || item.kind == TritonFlowItem::Image || item.kind == TritonFlowItem::NativeWindow)
		{
			Check(MeasureBoxWidth(content, graphics, format, slot, cell.index, width, &outer));
		}
		cell.width = max(0.0f, outer - cell.margin[CssLeftSide] - cell.margin[CssRightSide]);
		D2D1_SIZE_F size = {cell.width, -1.0f};
		FlexMeasurement measurement;
		Check(MeasureFlexItem(content, graphics, format, slot, cell.index, size, false, measurement));
		cell.height = measurement.measuredHeight;
		GridAxisTrack& track = rows[cell.row];
		if(track.intrinsic || (track.flexible && column.height < 0.0f))
			track.size = max(track.size, cell.height + cell.margin[CssTop] + cell.margin[CssBottom]);
	}
	if(lines)
	{
		FLOAT height = DistributeGrid(rows, lineGap, column.height, FlexStretch == style.alignContent);
		FLOAT rowSpacing;
		FLOAT rowOffset = FlexOffset(style.alignContent, max(0.0f, column.height - height), lines, &rowSpacing);
		for(sysint i = 0; i < items.Length(); ++i)
		{
			const GridPlacement& cell = items[i];
			const GridAxisTrack& last = columns[cell.column + cell.span - 1];
			FLOAT width = last.start + last.size - columns[cell.column].start + (cell.span - 1) * unused;
			const GridAxisTrack& line = rows[cell.row];
			FLOAT x = offset + columns[cell.column].start + cell.column * unused;
			x = column.x + (style.rtl ? column.width - x - width : x);
			sysint childIndex = cell.index;
			const TritonFlowItem& item = flow[childIndex];
			FLOAT top = y + rowOffset + line.start + cell.row * rowSpacing + cell.margin[CssTop];
			Column slot = {x, width, line.size, 0.0f, NULL, column.pPositioning};
			if(item.kind == TritonFlowItem::Text)
			{
				Check(ArrangeText(content, graphics, format, content.GetBlocks()[item.index], slot, top));
				continue;
			}
			const TritonComputedStyle& child = content.GetFlowStyle(item);
			TritonFlexAlign align = FlexAuto == child.alignSelf ? style.alignItems : child.alignSelf;
			FLOAT room = max(0.0f, line.size - cell.margin[CssTop] - cell.margin[CssBottom]);
			FLOAT spacing;
			top += FlexOffset(align, max(0.0f, room - cell.height), 1, &spacing);
			bool stretch = FlexStretch == align && CssAuto == child.height.unit && item.kind == TritonFlowItem::Begin;
			D2D1_SIZE_F size = {cell.width, stretch ? room : -1.0f};
			slot.pFlexSize = &size;
			sysint firstText = m_aText.Length();
			PositionedLayer layer = {m_aPaint.Length(), 0, i, child.zIndex};
			Check(ArrangeFlowBox(content, graphics, format, slot, childIndex, top));
			layer.end = m_aPaint.Length();
			if(CssRelative == child.position)
			{
				FLOAT dx;
				FLOAT dy;
				RelativeOffset(child, slot, &dx, &dy);
				OffsetPaint(layer.first, layer.end, firstText, m_aText.Length(), dx, dy);
			}
			if(child.zIndex && layer.end > layer.first)
			{
				Check(layers.layers.Append(layer));
			}
		}
		y += height;
		Check(OrderPositioned(layers));
	}

Cleanup:
	return hr;
}
