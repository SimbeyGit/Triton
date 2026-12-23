#include <windows.h>
#include <float.h>
#include "Library\Core\CoreDefs.h"
#include "TritonRendering.h"
#include "TritonTableBorders.h"

struct TritonTableColumn
{
	sysint iElement;
	sysint iGroup;
	FLOAT minimum;
	FLOAT preferred;
	FLOAT width;
	FLOAT left;
	bool fDefined;
	bool fPercent;
};

struct TritonTableRow
{
	sysint iFlow;
	sysint iGroup;
	TritonCssDisplay role;
	UINT endGroup;
	FLOAT height;
	FLOAT baseline;
	FLOAT top;
	UINT visual;
};

struct TritonTableCell
{
	sysint iFlow;
	UINT row;
	UINT col;
	UINT rows;
	UINT cols;
	FLOAT left;
	FLOAT right;
	FLOAT height;
	FLOAT contentHeight;
	FLOAT baseline;
	FLOAT border[4];
	sysint iLayers;
	sysint iLayersEnd;
	sysint iBox;
	sysint iPaintEnd;
	sysint iText;
	sysint iTextEnd;
};

// Occupancy is one end-row per column. Spanning cells never allocate a dense grid.
struct TritonTableGrid
{
	TArray<TritonTableColumn> columns;
	TArray<TritonTableRow> rows;
	TArray<TritonTableCell> cells;
	TArray<sysint> captions;
	TArray<UINT> visualRows;
	CTritonTableBorders borders;
	FLOAT outerBorder[4];
	UINT firstRow;
	bool fCollapsed;

	TritonTableGrid () : firstRow(0), fCollapsed(false)
	{
		ZeroMemory(outerBorder, sizeof(outerBorder));
	}

	HRESULT Read (const CTritonTextContent& content, sysint iTable);
	HRESULT AddColumns (const CTritonTextContent& content, sysint iGroup, sysint iElement);
	HRESULT AddRows (const CTritonTextContent& content, sysint first, sysint end, sysint iGroup, TritonCssDisplay role);
	HRESULT PlaceCells (const CTritonTextContent& content);
	HRESULT InitCollapsedBorders (const CTritonTextContent& content, const TritonComputedStyle& style);
	FLOAT ColumnLine (UINT line, bool fRtl) const;
	FLOAT RowLine (UINT line) const;
};

static const UINT c_maxTableColumns = 1024;
static const UINT c_maxTableColumnSpans = 1024 * 1024;

HRESULT TritonTableGrid::AddColumns (const CTritonTextContent& content, sysint iGroup, sysint iElement)
{
	HRESULT hr = S_OK;
	TritonTableColumn column = {iElement, iGroup};
	UINT span = content.GetElement(iElement < 0 ? iGroup : iElement).cTableColumns;
	CheckIfIgnore(columns.Length() + span > c_maxTableColumns, S_FALSE);
	for(UINT i = 0; i < span; i++)
	{
		Check(columns.Append(column));
	}

Cleanup:
	return hr;
}

HRESULT TritonTableGrid::AddRows (const CTritonTextContent& content, sysint first, sysint end, sysint iGroup, TritonCssDisplay role)
{
	HRESULT hr = S_OK;
	const TArray<TritonFlowItem>& flow = content.GetFlow();
	UINT start = rows.Length();
	for(sysint i = first; i < end; i = flow[i].iAfter)
	{
		const TritonFlowItem& item = flow[i];
		CheckIfIgnore(TritonFlowItem::Begin != item.kind || CssTableRow != content.GetFlowStyle(item).display, S_FALSE);
		TritonTableRow row = {i, iGroup, role};
		Check(rows.Append(row));
	}
	for(sysint i = start; i < rows.Length(); i++)
	{
		rows[i].endGroup = rows.Length();
	}

Cleanup:
	return hr;
}

HRESULT TritonTableGrid::Read (const CTritonTextContent& content, sysint iTable)
{
	HRESULT hr = S_OK;
	const TArray<TritonFlowItem>& flow = content.GetFlow();
	const TritonComputedStyle& style = content.GetFlowStyle(flow[iTable]);
	sysint end = flow[iTable].iAfter - 1;
	bool fHeader = false;
	bool fFooter = false;
	for(sysint i = iTable + 1; i < end; i = flow[i].iAfter)
	{
		const TritonFlowItem& item = flow[i];
		CheckIfIgnore(TritonFlowItem::Begin != item.kind, S_FALSE);
		TritonCssDisplay display = content.GetFlowStyle(item).display;
		switch(display)
		{
		case CssTableRow:
			{
				sysint next = item.iAfter;
				while(next < end && TritonFlowItem::Begin == flow[next].kind &&
					CssTableRow == content.GetFlowStyle(flow[next]).display)
				{
					next = flow[next].iAfter;
				}
				Check(AddRows(content, i, next, -1, CssTableRowGroup));
				CheckIfIgnore(S_FALSE == hr, S_FALSE);
				i = next - 1;
			}
			break;
		case CssTableRowGroup:
		case CssTableHeaderGroup:
		case CssTableFooterGroup:
			{
				TritonCssDisplay role = CssTableRowGroup;
				if(CssTableHeaderGroup == display && !fHeader && item.iAfter > i + 2)
				{
					fHeader = true;
					role = CssTableHeaderGroup;
				}
				else if(CssTableFooterGroup == display && !fFooter && item.iAfter > i + 2)
				{
					fFooter = true;
					role = CssTableFooterGroup;
				}
				Check(AddRows(content, i + 1, item.iAfter - 1, item.index, role));
				CheckIfIgnore(S_FALSE == hr, S_FALSE);
			}
			break;
		case CssTableColumnGroup:
			if(item.iAfter == i + 2)
			{
				Check(AddColumns(content, item.index, -1));
				CheckIfIgnore(S_FALSE == hr, S_FALSE);
			}
			else
			{
				for(sysint j = i + 1; j < item.iAfter - 1; j = flow[j].iAfter)
				{
					CheckIfIgnore(TritonFlowItem::Begin != flow[j].kind ||
						CssTableColumn != content.GetFlowStyle(flow[j]).display, S_FALSE);
					Check(AddColumns(content, item.index, flow[j].index));
					CheckIfIgnore(S_FALSE == hr, S_FALSE);
				}
			}
			break;
		case CssTableColumn:
			Check(AddColumns(content, -1, item.index));
			CheckIfIgnore(S_FALSE == hr, S_FALSE);
			break;
		case CssTableCaption:
			Check(captions.Append(i));
			break;
		default:
			// Keep the block-flow fallback for unsupported table structure or grid limits.
			hr = S_FALSE;
			goto Cleanup;
		}
	}
	static const TritonCssDisplay order[] = {CssTableHeaderGroup, CssTableRowGroup, CssTableFooterGroup};
	for(UINT pass = 0; pass < ARRAYSIZE(order); pass++)
	{
		for(sysint i = 0; i < rows.Length(); i++)
		{
			if(rows[i].role == order[pass])
			{
				rows[i].visual = visualRows.Length();
				Check(visualRows.Append(i));
			}
		}
	}
	if(visualRows.Length())
	{
		firstRow = visualRows[0];
	}
	Check(PlaceCells(content));
	CheckIfIgnore(S_FALSE == hr, S_FALSE);
	fCollapsed = style.collapseBorders && rows.Length() && columns.Length();
	if(fCollapsed)
	{
		Check(InitCollapsedBorders(content, style));
	}

Cleanup:
	return hr;
}

HRESULT TritonTableGrid::PlaceCells (const CTritonTextContent& content)
{
	HRESULT hr = S_OK;
	const TArray<TritonFlowItem>& flow = content.GetFlow();
	UINT occupiedUntil[c_maxTableColumns] = {0};
	UINT cSlots = 0;
	for(sysint row = 0; row < rows.Length(); row++)
	{
		UINT col = 0;
		sysint iRow = rows[row].iFlow;
		for(sysint i = iRow + 1; i < flow[iRow].iAfter - 1; i = flow[i].iAfter)
		{
			const TritonFlowItem& item = flow[i];
			CheckIfIgnore(TritonFlowItem::Begin != item.kind, S_FALSE);
			CheckIfIgnore(CssTableCell != content.GetFlowStyle(item).display, S_FALSE);
			UINT span = item.index < 0 ? 1 : content.GetElement(item.index).cTableColumns;
			UINT limit = rows[row].endGroup - row;
			UINT authored = item.index < 0 ? 1 : content.GetElement(item.index).cTableRows;
			UINT count = authored ? min(authored, limit) : limit;
			UINT free = 0;
			while(col + free < c_maxTableColumns && free < span)
			{
				if(occupiedUntil[col + free] > static_cast<UINT>(row))
				{
					col += free + 1;
					free = 0;
				}
				else
				{
					free++;
				}
			}
			cSlots += span + count;
			CheckIfIgnore(free != span || cSlots > c_maxTableColumnSpans, S_FALSE);
			TritonTableCell cell = {i, static_cast<UINT>(row), col, count, span};
			Check(cells.Append(cell));
			for(UINT j = col; j < col + span; j++)
			{
				occupiedUntil[j] = row + count;
			}
			col += span;
			while(columns.Length() < static_cast<sysint>(col))
			{
				TritonTableColumn empty = {-1, -1};
				Check(columns.Append(empty));
			}
		}
	}

Cleanup:
	return hr;
}

HRESULT TritonTableGrid::InitCollapsedBorders (const CTritonTextContent& content, const TritonComputedStyle& style)
{
	HRESULT hr;
	const TArray<TritonFlowItem>& flow = content.GetFlow();
	UINT cRows = rows.Length();
	UINT cCols = columns.Length();
	TritonCssSide leading = style.rtl ? CssRightSide : CssLeftSide;
	TritonCssSide trailing = style.rtl ? CssLeftSide : CssRightSide;
	Check(borders.AddBox(style, TableBorderTable, 0, 0, cRows, cCols, style.rtl));
	for(UINT i = 0; i < cRows; i++)
	{
		const TritonTableRow& row = rows[i];
		Check(borders.AddBox(content.GetFlowStyle(flow[row.iFlow]), TableBorderRow, row.visual, 0, row.visual + 1, cCols, style.rtl));
		if(row.iGroup >= 0 && (!i || rows[i - 1].iGroup != row.iGroup))
		{
			Check(borders.AddBox(content.GetElement(row.iGroup).style, TableBorderRowGroup, row.visual, 0,
				row.visual + row.endGroup - i, cCols, style.rtl));
		}
	}
	for(UINT i = 0; i < cCols; i++)
	{
		const TritonTableColumn& col = columns[i];
		if(col.iElement >= 0)
		{
			Check(borders.AddBox(content.GetElement(col.iElement).style, TableBorderColumn, 0, i, cRows, i + 1, style.rtl));
		}
		if(col.iGroup >= 0 && (!i || columns[i - 1].iGroup != col.iGroup))
		{
			UINT end = i + 1;
			while(end < cCols && columns[end].iGroup == col.iGroup)
			{
				end++;
			}
			Check(borders.AddBox(content.GetElement(col.iGroup).style, TableBorderColumnGroup, 0, i, cRows, end, style.rtl));
		}
	}
	for(sysint i = 0; i < cells.Length(); i++)
	{
		const TritonTableCell& cell = cells[i];
		UINT row = rows[cell.row].visual;
		Check(borders.AddBox(content.GetFlowStyle(flow[cell.iFlow]), TableBorderCell, row, cell.col,
			row + cell.rows, cell.col + cell.cols, style.rtl));
		Check(borders.SuppressInsideCell(row, cell.col, row + cell.rows, cell.col + cell.cols));
	}
	Check(borders.Resolve());
	outerBorder[CssTop] = 0.5f * borders.Width(false, 0, 0, cCols);
	outerBorder[CssBottom] = 0.5f * borders.Width(false, cRows, 0, cCols);
	outerBorder[leading] = 0.5f * borders.Width(true, 0, 0, 1);
	outerBorder[trailing] = 0.5f * borders.Width(true, cCols, 0, 1);
	for(sysint i = 0; i < cells.Length(); i++)
	{
		TritonTableCell& cell = cells[i];
		UINT row = rows[cell.row].visual;
		cell.border[CssTop] = 0.5f * borders.Width(false, row, cell.col, cell.col + cell.cols);
		cell.border[CssBottom] = 0.5f * borders.Width(false, row + cell.rows, cell.col, cell.col + cell.cols);
		cell.border[leading] = 0.5f * borders.Width(true, cell.col, row, row + cell.rows);
		cell.border[trailing] = 0.5f * borders.Width(true, cell.col + cell.cols, row, row + cell.rows);
	}

Cleanup:
	return hr;
}

FLOAT TritonTableGrid::ColumnLine (UINT line, bool fRtl) const
{
	if(line < static_cast<UINT>(columns.Length()))
	{
		const TritonTableColumn& col = columns[line];
		return fRtl ? col.left + col.width : col.left;
	}
	const TritonTableColumn& col = columns[columns.Length() - 1];
	return fRtl ? col.left : col.left + col.width;
}

FLOAT TritonTableGrid::RowLine (UINT line) const
{
	if(line < static_cast<UINT>(visualRows.Length()))
	{
		return rows[visualRows[line]].top;
	}
	const TritonTableRow& row = rows[visualRows[visualRows.Length() - 1]];
	return row.top + row.height;
}

static FLOAT TableInsets (const TritonComputedStyle& style, FLOAT reference, FLOAT (&border)[4], FLOAT (&inset)[4],
	const FLOAT* pCollapsed = NULL, bool fUsePadding = true)
{
	for(UINT side = 0; side < 4; side++)
	{
		border[side] = pCollapsed ? pCollapsed[side] : CssUsedBorderWidth(style, side);
		inset[side] = border[side] + (fUsePadding ? ResolveCssLength(style.padding[side], reference, 0.0f) : 0.0f);
	}
	return inset[CssLeftSide] + inset[CssRightSide];
}

static FLOAT TrackSpace (const TritonTableGrid& grid, FLOAT spacing)
{
	return grid.columns.Length() ? (grid.columns.Length() + 1) * spacing : 0.0f;
}

static VOID FlexWidthContribution (const TritonComputedStyle& style, FLOAT contentMinimum, FLOAT contentPreferred,
	FLOAT& minimum, FLOAT& preferred)
{
	FLOAT border[4];
	FLOAT inset[4];
	FLOAT extra = TableInsets(style, 0.0f, border, inset);
	FLOAT margins = ResolveCssLength(style.margin[CssLeftSide], 0.0f, 0.0f) +
		ResolveCssLength(style.margin[CssRightSide], 0.0f, 0.0f);
	FLOAT box = style.borderBox ? extra : 0.0f;
	const TritonCssLength& basis = CssAuto == style.flexBasis.unit ? style.width : style.flexBasis;
	FLOAT base = CssPixels == basis.unit ? max(0.0f, basis.value - box) : contentPreferred;
	FLOAT baseOuter = base + extra + margins;
	if(style.flexGrow == 0.0f)
	{
		minimum = min(minimum, baseOuter);
		preferred = min(preferred, baseOuter);
	}
	if(style.flexShrink == 0.0f)
	{
		minimum = max(minimum, baseOuter);
		preferred = max(preferred, baseOuter);
	}
	FLOAT minimumContent = ConstrainCssSize(0.0f, style.minWidth, style.maxWidth, -1.0f, box);
	if(CssAuto == style.minWidth.unit && CssVisibleOverflow == style.overflowX)
	{
		FLOAT measured = CssPixels == style.width.unit ? min(contentMinimum, max(0.0f, style.width.value - box)) : contentMinimum;
		minimumContent = ConstrainCssSize(measured, style.minWidth, style.maxWidth, -1.0f, box);
	}
	FLOAT maximumContent = ConstrainCssSize(FLT_MAX, style.minWidth, style.maxWidth, -1.0f, box);
	FLOAT floorWidth = minimumContent + extra + margins;
	FLOAT ceilingWidth = maximumContent + extra + margins;
	minimum = min(ceilingWidth, max(floorWidth, minimum));
	preferred = min(ceilingWidth, max(floorWidth, preferred));
}

HRESULT CTritonDisplayList::MeasureFlowWidth (const CTritonTextContent& content, const CTritonGraphics& graphics,
	IDWriteTextFormat* pFormat, sysint iBegin, IntrinsicWidth& width, const FLOAT* pCollapsedBorder)
{
	HRESULT hr = S_OK;
	const TArray<TritonFlowItem>& flow = content.GetFlow();
	const TritonComputedStyle& style = content.GetFlowStyle(flow[iBegin]);
	bool fTableMeasured = false;
	FLOAT border[4];
	FLOAT inset[4];
	FLOAT extra = TableInsets(style, 0.0f, border, inset, pCollapsedBorder);
	FLOAT authored = ResolveCssLength(style.width, 0.0f, 0.0f);
	if(!m_aIntrinsic.Length())
	{
		Check(m_aIntrinsic.Resize(flow.Length()));
		ZeroMemory(&m_aIntrinsic[0], m_aIntrinsic.Length() * sizeof(IntrinsicWidth));
	}
	width = m_aIntrinsic[iBegin];
	if(width.measured)
	{
		goto Cleanup;
	}
	if(IsCssTable(style.display))
	{
		TritonTableGrid grid;
		Check(grid.Read(content, iBegin));
		if(S_OK == hr)
		{
			FLOAT spacing = TrackSpace(grid, style.collapseBorders ? 0.0f : style.borderSpacing[0]);
			extra = TableInsets(style, 0.0f, border, inset, grid.fCollapsed ? grid.outerBorder : NULL, !style.collapseBorders);
			width.minimum = spacing;
			width.preferred = spacing;
			FLOAT trackSpace = authored - spacing - (style.borderBox ? extra : 0.0f);
			Check(MeasureTableTracks(content, graphics, pFormat, style, grid, max(0.0f, trackSpace),
				style.fixedTable && CssPixels == style.width.unit));
			for(sysint i = 0; i < grid.columns.Length(); i++)
			{
				width.minimum += grid.columns[i].minimum;
				width.preferred += grid.columns[i].preferred;
			}
			for(sysint i = 0; i < grid.captions.Length(); i++)
			{
				IntrinsicWidth caption;
				Check(MeasureFlowWidth(content, graphics, pFormat, grid.captions[i], caption));
				width.minimum = max(width.minimum, caption.minimum);
				width.preferred = max(width.preferred, caption.preferred);
			}
			fTableMeasured = true;
		}
	}
	if(!fTableMeasured)
	{
		bool fFlex = IsCssFlex(style.display);
		const TritonGridTemplate* tracks = IsCssGrid(style.display) ? style.grid[0] : NULL;
		TArray<IntrinsicWidth> columns;
		UINT cursor = 0;
		if(tracks)
		{
			Check(columns.Resize(tracks->count));
			for(UINT col = 0; col < tracks->count; ++col)
			{
				const TritonGridTrack& track = tracks->tracks[col];
				FLOAT minimum = ResolveCssLength(track.minimum, 0.0f, 0.0f);
				columns[col].minimum = max(minimum, ResolveCssLength(track.size, 0.0f, 0.0f));
				columns[col].preferred = columns[col].minimum;
			}
		}
		bool fRow = fFlex && style.flexDirection < FlexColumn;
		bool fFlexWrap = fRow && FlexNowrap != style.flexWrap;
		FLOAT gap = fRow && CssPixels == style.gap[1].unit ? style.gap[1].value : 0.0f;
		UINT items = 0;
		FLOAT inlinePreferred = 0.0f;
		bool fNoWrap = CssNowrap == style.whiteSpace || CssPre == style.whiteSpace;
		for(sysint i = iBegin + 1; i < flow[iBegin].iAfter - 1; i = flow[i].iAfter)
		{
			const TritonFlowItem& item = flow[i];
			IntrinsicWidth child = {0};
			bool fInline = IsInlineItem(content, item);
			const TritonComputedStyle* pChildStyle = TritonFlowItem::Text == item.kind ? NULL : &content.GetFlowStyle(item);
			if(pChildStyle && (CssAbsolute == pChildStyle->position || CssFixed == pChildStyle->position))
			{
				continue;
			}
			if(TritonFlowItem::Text == item.kind)
			{
				const TritonTextBlock& block = content.GetBlocks()[item.index];
				bool fSharedLine = !fFlex && !tracks && (inlinePreferred != 0.0f ||
					(item.iAfter < flow[iBegin].iAfter - 1 && IsInlineItem(content, flow[item.iAfter])));
				Check(MeasureTextWidth(content, graphics, pFormat, block, child, fSharedLine ? &inlinePreferred : NULL));
			}
			else if(item.IsInlineMargin())
			{
				child.preferred = ResolveCssLength(pChildStyle->margin[item.MarginSide()], 0.0f, 0.0f);
			}
			else if(TritonFlowItem::Begin == item.kind)
			{
				bool fBlock = !fFlex && !IsCssGrid(style.display) && CssBlock == pChildStyle->display;
				bool fColumnItem = fFlex && !fRow && !IsCssTable(pChildStyle->display);
				if(CssPixels == pChildStyle->width.unit && (fBlock || fColumnItem))
				{
					// A fixed-width block or column flex item contributes its outer width.
					// Wrapping text inside it must not widen a shrink-to-fit ancestor.
					Column unbounded = {0.0f, -1.0f, -1.0f};
					Check(MeasureBoxWidth(content, graphics, pFormat, unbounded, i, -1.0f, &child.preferred));
					child.minimum = child.preferred;
				}
				else
				{
					Check(MeasureFlowWidth(content, graphics, pFormat, i, child));
				}
			}
			else if(TritonFlowItem::Image == item.kind || TritonFlowItem::NativeWindow == item.kind)
			{
				Column unbounded = {0.0f, -1.0f, -1.0f};
				D2D1_SIZE_F size = ReplacedSize(content, content.GetElement(item.index), unbounded);
				FLOAT childBorder[4];
				FLOAT childInset[4];
				FLOAT extra = TableInsets(*pChildStyle, 0.0f, childBorder, childInset);
				FLOAT margins = ResolveCssLength(pChildStyle->margin[CssLeftSide], 0.0f, 0.0f) +
					ResolveCssLength(pChildStyle->margin[CssRightSide], 0.0f, 0.0f);
				child.minimum = max(0.0f, size.width + extra + margins);
				child.preferred = child.minimum;
				child.contentMinimum = TritonFlowItem::Image == item.kind ?
					static_cast<FLOAT>(content.Image(content.GetElement(item.index).iImage).width) : size.width;
				child.contentPreferred = size.width;
			}
			if(tracks)
			{
				if(!pChildStyle && !child.preferred)
					continue;
				UINT span = pChildStyle ? max(1U, min(tracks->count, pChildStyle->gridSpan)) : 1;
				if(pChildStyle && pChildStyle->gridColumn)
					cursor = min(tracks->count - 1, pChildStyle->gridColumn - 1);
				else if(cursor + span > tracks->count)
					cursor = 0;
				const TritonGridTrack& track = tracks->tracks[cursor];
				if(span == 1 && CssAuto == track.size.unit)
				{
					IntrinsicWidth& contribution = columns[cursor];
					if(CssAuto == track.minimum.unit)
						contribution.minimum = max(contribution.minimum, child.minimum);
					contribution.preferred = max(contribution.preferred, child.preferred);
				}
				cursor += span;
				continue;
			}
			if(fFlex)
			{
				if(TritonFlowItem::Text == item.kind && child.preferred == 0.0f)
				{
					continue;
				}
				if(fRow && pChildStyle)
				{
					FlexWidthContribution(*pChildStyle, child.contentMinimum, child.contentPreferred, child.minimum, child.preferred);
				}
				FLOAT spacing = items++ ? gap : 0.0f;
				width.minimum = fRow && !fFlexWrap ? width.minimum + child.minimum + spacing : max(width.minimum, child.minimum);
				width.preferred = fRow ? width.preferred + child.preferred + spacing : max(width.preferred, child.preferred);
				continue;
			}
			FLOAT preferred = child.preferred;
			if(!fInline)
			{
				inlinePreferred = 0.0f;
			}
			else if(TritonFlowItem::Text != item.kind)
			{
				preferred += inlinePreferred;
				inlinePreferred = preferred;
			}
			width.minimum = max(width.minimum, fInline && fNoWrap ? preferred : child.minimum);
			width.preferred = max(width.preferred, preferred);
		}
		if(tracks)
		{
			width.minimum = max(0.0f, ResolveCssLength(style.gap[1], 0.0f, 0.0f)) * (tracks->count - 1);
			width.preferred = width.minimum;
			for(UINT col = 0; col < tracks->count; ++col)
			{
				width.minimum += columns[col].minimum;
				width.preferred += columns[col].preferred;
			}
		}
	}
	FLOAT specified = style.borderBox ? authored : authored + extra;
	specified = ConstrainCssSize(specified, style.minWidth, style.maxWidth, -1.0f, 0.0f);
	FLOAT margins = CssTableCell == style.display ? 0.0f :
		ResolveCssLength(style.margin[CssLeftSide], 0.0f, 0.0f) + ResolveCssLength(style.margin[CssRightSide], 0.0f, 0.0f);
	width.contentMinimum = width.minimum;
	width.contentPreferred = width.preferred;
	width.minimum = max(0.0f, max(width.minimum + extra, specified) + margins);
	width.preferred = max(width.minimum, width.preferred + extra + margins);
	width.measured = true;
	m_aIntrinsic[iBegin] = width;
	hr = S_OK;

Cleanup:
	return hr;
}

static VOID GrowTracks (TritonTableGrid& grid, UINT start, UINT count, FLOAT minimum, FLOAT preferred,
	bool fFixed, bool fPercent)
{
	UINT cFlexible = 0;
	for(UINT j = start; j < start + count; j++)
	{
		const TritonTableColumn& column = grid.columns[j];
		minimum -= column.minimum;
		preferred -= column.preferred;
		cFlexible += !fFixed || !column.fDefined;
	}
	if(cFlexible)
	{
		FLOAT minShare = max(0.0f, minimum) / cFlexible;
		FLOAT preferredShare = max(0.0f, preferred) / cFlexible;
		for(UINT j = start; j < start + count; j++)
		{
			TritonTableColumn& column = grid.columns[j];
			if(!fFixed || !column.fDefined)
			{
				column.minimum += minShare;
				column.preferred = max(column.minimum, column.preferred + preferredShare);
				column.fDefined = true;
				column.fPercent |= fPercent;
			}
		}
	}
}

static VOID ApplyColumnGroupWidths (const CTritonTextContent& content, const TritonComputedStyle& style,
	TritonTableGrid& grid, FLOAT trackSpace, bool fFixed)
{
	UINT end = grid.columns.Length();
	for(UINT start = 0; start < end;)
	{
		sysint iGroup = grid.columns[start].iGroup;
		UINT next = start + 1;
		if(iGroup >= 0)
		{
			while(next < end && iGroup == grid.columns[next].iGroup)
			{
				next++;
			}
			const TritonCssLength& groupWidth = content.GetElement(iGroup).style.width;
			if(CssAuto != groupWidth.unit)
			{
				FLOAT gap = style.collapseBorders ? 0.0f : style.borderSpacing[0];
				FLOAT preferred = ResolveCssLength(groupWidth, trackSpace, 0.0f) - (next - start - 1) * gap;
				bool fPercent = CssPercent == groupWidth.unit;
				GrowTracks(grid, start, next - start, fPercent && !fFixed ? 0.0f : preferred, preferred, fFixed, fPercent);
			}
		}
		start = next;
	}
}

HRESULT CTritonDisplayList::MeasureTableTracks (const CTritonTextContent& content, const CTritonGraphics& graphics,
	IDWriteTextFormat* pFormat, const TritonComputedStyle& style, TritonTableGrid& grid, FLOAT trackSpace, bool fFixed)
{
	HRESULT hr = S_OK;
	const TArray<TritonFlowItem>& flow = content.GetFlow();
	for(sysint i = 0; i < grid.columns.Length(); i++)
	{
		TritonTableColumn& column = grid.columns[i];
		if(column.iElement >= 0)
		{
			const TritonCssLength& width = content.GetElement(column.iElement).style.width;
			column.fDefined = CssAuto != width.unit;
			column.fPercent = CssPercent == width.unit;
			column.preferred = ResolveCssLength(width, trackSpace, 0.0f);
			column.minimum = column.fPercent && !fFixed ? 0.0f : column.preferred;
		}
	}
	if(fFixed)
	{
		ApplyColumnGroupWidths(content, style, grid, trackSpace, true);
	}
	// Single-column constraints establish the starting widths for spanning cells.
	for(UINT pass = 0; pass < 2; pass++)
	{
		for(sysint i = 0; i < grid.cells.Length(); i++)
		{
			const TritonTableCell& cell = grid.cells[i];
			if((1 == cell.cols) != (0 == pass) || (fFixed && grid.firstRow != cell.row))
			{
				continue;
			}
			const TritonComputedStyle& cellStyle = content.GetFlowStyle(flow[cell.iFlow]);
			const FLOAT* pCollapsed = grid.fCollapsed ? cell.border : NULL;
			IntrinsicWidth width = {0};
			FLOAT declared = ResolveCssLength(cellStyle.width, trackSpace, 0.0f);
			if(CssAuto != cellStyle.width.unit)
			{
				FLOAT border[4];
				FLOAT inset[4];
				FLOAT extra = TableInsets(cellStyle, trackSpace, border, inset, pCollapsed);
				declared += cellStyle.borderBox ? 0.0f : extra;
			}
			if(fFixed)
			{
				if(CssAuto == cellStyle.width.unit)
				{
					continue;
				}
				width.minimum = declared;
			}
			else
			{
				Check(MeasureFlowWidth(content, graphics, pFormat, cell.iFlow, width, pCollapsed));
			}
			width.preferred = max(width.preferred, max(width.minimum, declared));
			FLOAT gaps = style.collapseBorders ? 0.0f : (cell.cols - 1) * style.borderSpacing[0];
			GrowTracks(grid, cell.col, cell.cols, width.minimum - gaps, width.preferred - gaps, fFixed,
				CssPercent == cellStyle.width.unit);
		}
	}
	if(!fFixed)
	{
		ApplyColumnGroupWidths(content, style, grid, trackSpace, false);
	}

Cleanup:
	return hr;
}

static FLOAT SetTrackWidths (TritonTableGrid& grid, FLOAT available, FLOAT captionMinimum, bool fSpecified, bool fFixed)
{
	FLOAT minimum = 0.0f;
	FLOAT preferred = 0.0f;
	UINT cFlexible = 0;
	for(sysint i = 0; i < grid.columns.Length(); i++)
	{
		const TritonTableColumn& column = grid.columns[i];
		minimum += column.minimum;
		preferred += column.preferred;
		cFlexible += fFixed ? !column.fDefined : !column.fPercent;
	}
	FLOAT target = fSpecified ? available : min(available, preferred);
	target = max(target, max(captionMinimum, minimum));
	FLOAT gap = preferred - minimum;
	FLOAT extra = max(0.0f, target - preferred);
	for(sysint i = 0; i < grid.columns.Length(); i++)
	{
		TritonTableColumn& column = grid.columns[i];
		column.width = column.minimum;
		if(gap > 0.0f)
		{
			column.width += min(gap, target - minimum) * ((column.preferred - column.minimum) / gap);
		}
		if(!cFlexible)
		{
			column.width += extra / grid.columns.Length();
		}
		else if(fFixed ? !column.fDefined : !column.fPercent)
		{
			column.width += extra / cFlexible;
		}
	}
	return target;
}

HRESULT CTritonDisplayList::GetBaseline (IDWriteTextLayout* pLayout, FLOAT* pBaseline, bool fLast)
{
	HRESULT hr;
	TArray<DWRITE_LINE_METRICS> lines;
	UINT count = 0;
	hr = pLayout->GetLineMetrics(NULL, 0, &count);
	if(HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) != hr)
	{
		Check(hr);
	}
	if(count)
	{
		Check(lines.Resize(count));
		Check(pLayout->GetLineMetrics(&lines[0], count, &count));
		UINT line = fLast ? count - 1 : 0;
		*pBaseline = lines[line].baseline;
		for(UINT i = 0; i < line; i++)
		{
			*pBaseline += lines[i].height;
		}
	}
	hr = S_OK;

Cleanup:
	return hr;
}

static FLOAT TableHeight (const TritonCssLength& height, FLOAT reference)
{
	return reference < 0.0f && CssPercent == height.unit ? -1.0f : ResolveCssLength(height, reference, -1.0f);
}

static FLOAT PlaceRows (TritonTableGrid& grid, const CTritonTextContent& content, FLOAT top, FLOAT gap, FLOAT minimum)
{
	const TArray<TritonFlowItem>& flow = content.GetFlow();
	FLOAT height = grid.rows.Length() ? (grid.rows.Length() + 1) * gap : 0.0f;
	for(sysint i = 0; i < grid.cells.Length(); i++)
	{
		const TritonTableCell& cell = grid.cells[i];
		const TritonTableRow& row = grid.rows[cell.row];
		const TritonComputedStyle& style = content.GetFlowStyle(flow[cell.iFlow]);
		FLOAT deficit = cell.height;
		if(CssBaseline == style.verticalAlign)
		{
			deficit = max(deficit, cell.contentHeight + row.baseline - cell.baseline);
		}
		deficit -= (cell.rows - 1) * gap;
		for(UINT j = cell.row; j < cell.row + cell.rows; j++)
		{
			deficit -= grid.rows[j].height;
		}
		if(deficit > 0.0f)
		{
			FLOAT share = deficit / cell.rows;
			for(UINT j = cell.row; j < cell.row + cell.rows; j++)
			{
				grid.rows[j].height += share;
			}
		}
	}
	for(sysint i = 0; i < grid.rows.Length(); i++)
	{
		height += grid.rows[i].height;
	}
	if(grid.rows.Length())
	{
		FLOAT extra = max(0.0f, minimum - height) / grid.rows.Length();
		top += gap;
		for(sysint i = 0; i < grid.visualRows.Length(); i++)
		{
			TritonTableRow& row = grid.rows[grid.visualRows[i]];
			row.top = top;
			row.height += extra;
			top += row.height + gap;
		}
	}
	return max(height, minimum);
}

struct TritonCellLayer
{
	sysint iPaint;
	UINT track;
	bool fColumn;
};

static DWORD ElementBackground (const CTritonTextContent& content, sysint element)
{
	return element < 0 ? 0 : content.GetElement(element).style.background;
}

static D2D1_RECT_F CollapsedEdgeBox (const TritonTableGrid& grid, const TritonTableEdge& edge, bool fRtl)
{
	FLOAT half = edge.width * 0.5f;
	UINT adjacent = edge.line ? edge.line - 1 : 0;
	FLOAT firstJoin = 0.5f * grid.borders.Width(!edge.fVertical, edge.first, adjacent, edge.line + 1);
	FLOAT endJoin = 0.5f * grid.borders.Width(!edge.fVertical, edge.end, adjacent, edge.line + 1);
	if(edge.fVertical)
	{
		FLOAT x = grid.ColumnLine(edge.line, fRtl);
		return D2D1::RectF(x - half, grid.RowLine(edge.first) - firstJoin, x + half, grid.RowLine(edge.end) + endJoin);
	}
	FLOAT y = grid.RowLine(edge.line);
	FLOAT first = grid.ColumnLine(edge.first, fRtl);
	FLOAT end = grid.ColumnLine(edge.end, fRtl);
	if(fRtl)
	{
		return D2D1::RectF(end - endJoin, y - half, first + firstJoin, y + half);
	}
	return D2D1::RectF(first - firstJoin, y - half, end + endJoin, y + half);
}

HRESULT CTritonDisplayList::ArrangeTable (const CTritonTextContent& content, const CTritonGraphics& graphics,
	IDWriteTextFormat* pFormat, const Column& column, sysint& index, FLOAT& y)
{
	HRESULT hr;
	TritonTableGrid grid;
	TArray<TritonCellLayer> layers;
	const TArray<TritonFlowItem>& flow = content.GetFlow();
	const TritonFlowItem& table = flow[index];
	const TritonComputedStyle& style = content.GetFlowStyle(table);
	FLOAT border[4];
	FLOAT inset[4];
	FLOAT gapX = style.collapseBorders ? 0.0f : style.borderSpacing[0];
	FLOAT gapY = style.collapseBorders ? 0.0f : style.borderSpacing[1];
	FLOAT marginLeft = ResolveCssLength(style.margin[CssLeftSide], column.width, 0.0f);
	FLOAT marginRight = ResolveCssLength(style.margin[CssRightSide], column.width, 0.0f);
	FLOAT height = TableHeight(style.height, column.height);
	FLOAT captionMinimum = 0.0f;
	bool fFlexWidth = column.pFlexSize && column.pFlexSize->width >= 0.0f;
	bool fSpecified = CssAuto != style.width.unit || fFlexWidth;
	bool fClip = CssHiddenOverflow == style.overflowX || CssHiddenOverflow == style.overflowY;
	Column captionColumn;
	Check(grid.Read(content, index));
	CheckIfIgnore(S_FALSE == hr, S_FALSE);
	FLOAT extraWidth = TableInsets(style, column.width, border, inset, grid.fCollapsed ? grid.outerBorder : NULL, !style.collapseBorders);
	FLOAT extraHeight = inset[CssTop] + inset[CssBottom];
	FLOAT width = ResolveCssLength(style.width, column.width, column.width - marginLeft - marginRight - extraWidth);
	if(!fSpecified && column.outerLimit > 0.0f)
	{
		width = max(0.0f, column.outerLimit - marginLeft - marginRight - extraWidth);
	}
	if(style.borderBox)
	{
		if(fSpecified)
		{
			width -= extraWidth;
		}
		if(height >= 0.0f)
		{
			height = max(0.0f, height - extraHeight);
		}
	}
	if(fFlexWidth)
	{
		width = max(0.0f, column.pFlexSize->width - extraWidth);
	}
	if(column.fContentHeight)
	{
		height = -1.0f;
	}
	if(column.pFlexSize && column.pFlexSize->height >= 0.0f)
	{
		height = max(0.0f, column.pFlexSize->height - extraHeight);
	}
	width = ConstrainCssSize(width, style.minWidth, style.maxWidth, column.width, style.borderBox ? extraWidth : 0.0f);
	if(CssAuto != style.minHeight.unit || height >= 0.0f)
	{
		height = ConstrainCssSize(max(0.0f, height), style.minHeight, style.maxHeight, column.height,
			style.borderBox ? extraHeight : 0.0f);
	}
	for(sysint i = 0; i < grid.captions.Length(); i++)
	{
		IntrinsicWidth caption;
		Check(MeasureFlowWidth(content, graphics, pFormat, grid.captions[i], caption));
		captionMinimum = max(captionMinimum, caption.minimum);
	}
	FLOAT spacing = TrackSpace(grid, gapX);
	FLOAT trackSpace = max(0.0f, width - spacing);
	FLOAT minimumWidth = ConstrainCssSize(0.0f, style.minWidth, style.maxWidth, column.width, style.borderBox ? extraWidth : 0.0f);
	bool fFixed = style.fixedTable && fSpecified;
	Check(MeasureTableTracks(content, graphics, pFormat, style, grid, trackSpace, fFixed));
	width = SetTrackWidths(grid, trackSpace, max(captionMinimum, minimumWidth) - spacing, fSpecified, fFixed) + spacing;
	FLOAT outerWidth = width + extraWidth;
	if(CssAuto == style.margin[CssLeftSide].unit && !column.pFlexSize)
	{
		marginLeft = max(0.0f, column.width - outerWidth - marginRight);
		if(CssAuto == style.margin[CssRightSide].unit)
		{
			marginLeft *= 0.5f;
		}
	}
	FLOAT x = column.x + marginLeft;
	ZeroMemory(&captionColumn, sizeof(captionColumn));
	captionColumn.x = x;
	captionColumn.width = outerWidth;
	captionColumn.height = -1.0f;
	captionColumn.pPositioning = column.pPositioning;
	for(sysint i = 0; i < grid.captions.Length(); i++)
	{
		sysint caption = grid.captions[i];
		if(!content.GetFlowStyle(flow[caption]).bottomCaption)
		{
			Check(ArrangeBox(content, graphics, pFormat, captionColumn, caption, y));
		}
	}
	FLOAT top = y;
	FLOAT trackEdge = style.rtl ? x + outerWidth - inset[CssRightSide] - gapX : x + inset[CssLeftSide] + gapX;
	for(sysint i = 0; i < grid.columns.Length(); i++)
	{
		TritonTableColumn& track = grid.columns[i];
		track.left = style.rtl ? trackEdge - track.width : trackEdge;
		trackEdge += (style.rtl ? -1.0f : 1.0f) * (track.width + gapX);
	}
	sysint iTablePaint = m_aPaint.Length();
	sysint iTableText = m_aText.Length();
	Check(BeginBoxPaint(style, style.background, fClip, !grid.fCollapsed, table.index));
	for(sysint i = 0; i < grid.rows.Length(); i++)
	{
		TritonTableRow& row = grid.rows[i];
		row.height = max(0.0f, TableHeight(content.GetFlowStyle(flow[row.iFlow]).height, height));
	}
	for(sysint i = 0; i < grid.cells.Length(); i++)
	{
		TritonTableCell& cell = grid.cells[i];
		TritonTableRow& row = grid.rows[cell.row];
		const TritonComputedStyle& cellStyle = content.GetFlowStyle(flow[cell.iFlow]);
		const TritonTableColumn& first = grid.columns[cell.col];
		const TritonTableColumn& last = grid.columns[cell.col + cell.cols - 1];
		cell.left = min(first.left, last.left);
		cell.right = max(first.left + first.width, last.left + last.width);
		FLOAT padding[4];
		FLOAT sideInsets = TableInsets(cellStyle, width, cell.border, padding, grid.fCollapsed ? cell.border : NULL);
		bool fCellClip = CssHiddenOverflow == cellStyle.overflowX || CssHiddenOverflow == cellStyle.overflowY;
		Column child = {cell.left + padding[CssLeftSide], max(0.0f, cell.right - cell.left - sideInsets), -1.0f, 0.0f, NULL,
			column.pPositioning};
		FLOAT childY = padding[CssTop];
		sysint childIndex = cell.iFlow + 1;
		cell.iLayers = layers.Length();
		for(UINT axis = 0; axis < 2; axis++)
		{
			bool fColumn = 0 == axis;
			UINT start = fColumn ? cell.col : cell.row;
			UINT count = fColumn ? cell.cols : cell.rows;
			for(UINT j = start; j < start + count; j++)
			{
				sysint group = fColumn ? grid.columns[j].iGroup : grid.rows[j].iGroup;
				sysint element = fColumn ? grid.columns[j].iElement : flow[grid.rows[j].iFlow].index;
				const DWORD colors[] = {ElementBackground(content, group), ElementBackground(content, element)};
				for(UINT k = 0; k < ARRAYSIZE(colors); k++)
				{
					if(colors[k] & 0xff)
					{
						TritonCellLayer layer = {m_aPaint.Length(), j, fColumn};
						PaintItem fill = {PaintItem::Fill, {0}, colors[k], 0};
						Check(layers.Append(layer));
						Check(m_aPaint.Append(fill));
					}
				}
			}
		}
		cell.iLayersEnd = layers.Length();
		cell.iBox = m_aPaint.Length();
		cell.iText = m_aText.Length();
		Check(BeginBoxPaint(cellStyle, cellStyle.background, fCellClip, !grid.fCollapsed, flow[cell.iFlow].index));
		Check(ArrangeFlow(content, graphics, pFormat, child, cellStyle, childIndex, childY));
		if(fCellClip)
		{
			Check(EndClip());
		}
		cell.iPaintEnd = m_aPaint.Length();
		cell.iTextEnd = m_aText.Length();
		FLOAT declared = TableHeight(cellStyle.height, height);
		if(declared >= 0.0f && !cellStyle.borderBox)
		{
			declared += padding[CssTop] + padding[CssBottom];
		}
		cell.contentHeight = childY + padding[CssBottom];
		cell.height = max(declared, cell.contentHeight);
		if(CssBaseline == cellStyle.verticalAlign)
		{
			cell.baseline = cell.height - padding[CssBottom];
			if(cell.iText < cell.iTextEnd)
			{
				const TextFragment& fragment = m_aText[cell.iText];
				Check(GetBaseline(fragment.pLayout, &cell.baseline));
				cell.baseline += fragment.y;
			}
			row.baseline = max(row.baseline, cell.baseline);
		}
		if(1 == cell.rows)
		{
			row.height = max(row.height, cell.height);
		}
	}
	FLOAT gridHeight = PlaceRows(grid, content, top + inset[CssTop], gapY, height);
	if(CssPrint == content.GetMedia())
	{
		for(sysint i = 0; i < grid.rows.Length(); i++)
		{
			const TritonTableRow& row = grid.rows[i];
			Check(RecordFragmentBand(flow[row.iFlow].index, D2D1::RectF(x, row.top, x + outerWidth, row.top + row.height)));
		}
	}
	for(sysint i = 0; i < grid.cells.Length(); i++)
	{
		const TritonTableCell& cell = grid.cells[i];
		const TritonTableRow& row = grid.rows[cell.row];
		const TritonTableRow& last = grid.rows[cell.row + cell.rows - 1];
		const TritonComputedStyle& cellStyle = content.GetFlowStyle(flow[cell.iFlow]);
		D2D1_RECT_F box = D2D1::RectF(cell.left, row.top, cell.right, last.top + last.height);
		FLOAT surplus = max(0.0f, box.bottom - box.top - cell.contentHeight);
		FLOAT dy = row.top;
		switch(cellStyle.verticalAlign)
		{
		case CssBaseline:
			dy += row.baseline - cell.baseline;
			break;
		case CssMiddleAlign:
			dy += surplus * 0.5f;
			break;
		case CssBottomAlign:
			dy += surplus;
			break;
		}
		for(sysint j = cell.iLayers; j < cell.iLayersEnd; j++)
		{
			const TritonCellLayer& layer = layers[j];
			D2D1_RECT_F rect = box;
			if(layer.fColumn)
			{
				const TritonTableColumn& track = grid.columns[layer.track];
				rect.left = track.left;
				rect.right = track.left + track.width;
			}
			else
			{
				const TritonTableRow& track = grid.rows[layer.track];
				rect.top = track.top;
				rect.bottom = track.top + track.height;
			}
			m_aPaint[layer.iPaint].rect = rect;
		}
		ShiftPaint(cell.iBox, cell.iPaintEnd, cell.iText, cell.iTextEnd, dy);
		SetBoxPaint(cell.iBox, cell.iText, cell.iTextEnd, box, cell.border,
			CssHiddenOverflow == cellStyle.overflowX || CssHiddenOverflow == cellStyle.overflowY, box.right - box.left);
	}
	y = top + gridHeight + extraHeight;
	SetBoxPaint(iTablePaint, iTableText, m_aText.Length(), D2D1::RectF(x, top, x + outerWidth, y), border, fClip, column.width);
	if(fClip)
	{
		Check(EndClip());
	}
	const TArray<TritonTableEdge>& edges = grid.borders.Edges();
	for(sysint i = 0; i < edges.Length(); i++)
	{
		const TritonTableEdge& edge = edges[i];
		TritonCssBorder modelStyle = edge.style;
		if(CssBorderInset == modelStyle)
		{
			modelStyle = CssBorderRidge;
		}
		else if(CssBorderOutset == modelStyle)
		{
			modelStyle = CssBorderGroove;
		}
		PaintItem item = {PaintItem::Border, CollapsedEdgeBox(grid, edge, style.rtl), edge.color, modelStyle * 4 + edge.side};
		Check(m_aPaint.Append(item));
	}
	for(sysint i = 0; i < grid.captions.Length(); i++)
	{
		sysint caption = grid.captions[i];
		if(content.GetFlowStyle(flow[caption]).bottomCaption)
		{
			Check(ArrangeBox(content, graphics, pFormat, captionColumn, caption, y));
		}
	}
	index = table.iAfter;
	hr = S_OK;

Cleanup:
	return hr;
}
