#include <windows.h>
#include <float.h>
#include "Library\MergeSort.h"
#include "Gumbo\gumbo.h"
#include "TritonHtmlDom.h"
#include "TritonPagination.h"
#include "TritonPrintDisplay.h"

static HRESULT CopyPrintedForms (const CTritonTextContent& source, CTritonTextContent& target, sysint mailCount)
{
	HRESULT hr;
	TArray<sysint> mapping;

	CheckIf(source.ElementCount() + mailCount != target.ElementCount(), E_UNEXPECTED);
	Check(mapping.Resize(source.ElementCount()));
	for(sysint i = 0; i < mapping.Length(); i++)
	{
		mapping[i] = i > source.GetBodyIndex() ? i + mailCount : i;
	}
	hr = source.CopyLiveFormState(target, mapping);

Cleanup:
	return hr;
}

CTritonPrintView::~CTritonPrintView ()
{
	for(sysint i = 0; i < m_frames.Length(); i++)
	{
		__delete m_frames[i].view;
	}
}

HRESULT CTritonPaginatedDocument::VirtualQueryInterface (REFIID, PVOID* result)
{
	*result = NULL;
	return E_NOINTERFACE;
}

HRESULT CTritonPrintSnapshot::ReadPageSettings (const TritonPrintSheet& sheet, TritonCssPage& css) const
{
	HRESULT hr;
	CTritonCssSheet cascade(m_quirks, CssPrint, sheet.width, sheet.height);
	TStackRef<CTritonResources> resources;
	if(m_resources)
	{
		SIZE_T allowance = TritonPrintSnapshotBytes;
		Check(m_resources->CaptureForPrint(allowance, &resources));
		resources->SetPrintDataBudget(static_cast<ULONG>(allowance));
	}
	Check(cascade.Read(m_tree->root, resources, m_base));
	css = cascade.Page();

Cleanup:
	return hr;
}

HRESULT CTritonPrintSnapshot::Paginate (const TritonPrintSheet& sheet, const FLOAT* margins, CTritonPaginatedDocument** result)
{
	return PreparePages(sheet, margins, false, result);
}

HRESULT CTritonPrintSnapshot::PaginateForDevice (const TritonPrintSheet& sheet, const FLOAT* margins, CTritonPaginatedDocument** result)
{
	return PreparePages(sheet, margins, true, result);
}

HRESULT CTritonPrintSnapshot::PreparePages (const TritonPrintSheet& sheet, const FLOAT* margins, bool device,
	CTritonPaginatedDocument** result)
{
	HRESULT hr;
	TStackRef<CTritonPaginatedDocument> document;
	TritonCssPage css;
	SIZE_T allowance = TritonPrintSnapshotBytes;
	ULONG pixels = TritonPrintMaxDecodedPixels;
	D2D1_SIZE_F content, media;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(ReadPageSettings(sheet, css));
	if(device)
	{
		css.width = 0.0f;
		css.height = 0.0f;
		css.orientation = 0;
	}
	document.Attach(__new CTritonPaginatedDocument);
	CheckAlloc(document);
	document->m_snapshot.Set(this);
	Check(ResolveTritonPageGeometry(sheet, css, margins, document->m_geometry));
	for(UINT band = 0; band < 2; band++)
	{
		document->m_bands[band] = m_decorations.HasBand(band) ? 20.0f : 0.0f;
		document->m_geometry.height -= document->m_bands[band];
	}
	CheckIf(document->m_geometry.height < 1.0f, E_INVALIDARG);
	Check(document->m_graphics.Initialize(true));
	content.width = document->m_geometry.width;
	content.height = document->m_geometry.height;
	media.width = document->m_geometry.sheet.width;
	media.height = document->m_geometry.sheet.height;
	Check(document->BuildView(*this, document->m_view, content, media, allowance, pixels));
	Check(document->BuildPages());
	document->m_semantics = __new CTritonPrintDisplay;
	CheckAlloc(document->m_semantics);
	Check(document->m_semantics->Build(*document));
	*result = document.Detach();
	hr = S_OK;

Cleanup:
	return hr;
}

CTritonPaginatedDocument::CTritonPaginatedDocument () :
	m_semantics(NULL)
{
	ZeroMemory(m_bands, sizeof(m_bands));
}

CTritonPaginatedDocument::~CTritonPaginatedDocument ()
{
	__delete m_semantics;
}

HRESULT CTritonPaginatedDocument::ReplayPage (UINT page, ITritonRenderSink& sink) const
{
	return m_semantics->Replay(page, sink);
}

const CTritonPrintDecorations& CTritonPaginatedDocument::Decorations () const
{
	return m_snapshot->Decorations();
}

D2D1_RECT_F CTritonPaginatedDocument::DecorationBand (UINT band) const
{
	FLOAT left = m_geometry.margins[CssLeftSide];
	FLOAT y = band ? m_geometry.sheet.height - m_geometry.margins[CssBottom] - m_bands[1] : m_geometry.margins[CssTop];
	return D2D1::RectF(left, y, left + m_geometry.width, y + m_bands[band]);
}

HRESULT CTritonPaginatedDocument::GetDecoration (UINT band, UINT page, D2D1_RECT_F& bounds, CStackBSTR (&slots)[3]) const
{
	HRESULT hr;
	CheckIf(band > 1 || !page || page > static_cast<UINT>(m_pages.Length()), E_INVALIDARG);
	bounds = DecorationBand(band);
	hr = Decorations().Expand(band, page, static_cast<UINT>(m_pages.Length()), slots);

Cleanup:
	return hr;
}
HRESULT CTritonPaginatedDocument::BuildView (const CTritonPrintSnapshot& snapshot, CTritonPrintView& view,
	const D2D1_SIZE_F& area, const D2D1_SIZE_F& media, SIZE_T& allowance, ULONG& pixels)
{
	HRESULT hr;
	TStackRef<CTritonTextContent> content;
	TStackRef<CTritonResources> resources;
	TArray<TritonFormBox> windows;
	CTritonPrintView* pending = NULL;
	const TritonPrintSelection* selection = snapshot.m_selection ? &snapshot.m_selected : NULL;
	const TritonLayoutContext layout = {area.width, -1.0f, 0.0f, CssPrint, area.height};
	if(snapshot.m_resources)
	{
		Check(snapshot.m_resources->CaptureForPrint(allowance, &resources));
		resources->SetPrintDataBudget(static_cast<ULONG>(allowance));
		resources->SetPrintPixelBudget(pixels);
	}
	Check(CTritonTextContent::Create(snapshot.m_tree->root, &content, snapshot.m_quirks, CssPrint,
		resources, snapshot.m_base, media.width, media.height, selection, NULL, &snapshot.m_disclosures, snapshot.m_formState,
		NULL, false, NULL, snapshot.m_live));
	if(resources)
	{
		allowance = resources->PrintDataBudget();
		resources->SetPrintDataBudget(0);
		pixels -= resources->DecodedPixels();
	}
	if(snapshot.m_formState && snapshot.m_formState->Forms())
	{
		Check(CopyPrintedForms(*snapshot.m_formState, *content, snapshot.m_mailCount));
	}
	Check(view.m_display.Build(content, m_graphics, layout));
	if(snapshot.m_frames.Length())
	{
		Check(view.m_display.GetWindowBoxes(windows, true));
		for(sysint i = 0; i < windows.Length(); i++)
		{
			const TritonFormBox& box = windows[i];
			const TritonInlineFrame& frame = content->Frame(box.field);
			const GumboNode* node = content->GetElement(frame.element).node;
			FLOAT childWidth = box.rect.right - box.rect.left;
			FLOAT childHeight = box.rect.bottom - box.rect.top;
			if(childWidth <= 0.0f || childHeight <= 0.0f)
			{
				continue;
			}
			for(sysint j = 0; j < snapshot.m_frames.Length(); j++)
			{
				const TritonCapturedFrame& frameState = snapshot.m_frames[j];
				if(node == frameState.node)
				{
					pending = __new CTritonPrintView;
					CheckAlloc(pending);
					D2D1_SIZE_F viewport = {childWidth, childHeight};
					Check(BuildView(*frameState.child, *pending, viewport, viewport, allowance, pixels));
					D2D1_SIZE_F extent = pending->m_display.GetScrollExtent();
					TritonPrintedFrame printed = {frame.element, box.rect, box.clip,
						min(frameState.scrollX, max(0.0f, extent.width - childWidth)),
						min(frameState.scrollY, max(0.0f, extent.height - childHeight)), box.fFixed, pending};
					Check(view.m_frames.Append(printed));
					pending = NULL;
					break;
				}
			}
		}
	}
	hr = S_OK;

Cleanup:
	__delete pending;
	return hr;
}

namespace
{
	struct PrintBoundary
	{
		FLOAT y;
		INT hard;
		INT keep;
		TritonPageBreak force;
		bool avoid;
	};

	struct PrintOpportunity
	{
		FLOAT y;
		bool hard;
		bool keep;
		TritonPageBreak force;
	};

	struct PrintContext
	{
		D2D1_RECT_F bounds;
		sysint firstLine;
		sysint lineCount;
		bool visible;
	};

	struct PrintHeader
	{
		TritonPrintRepeat repeat;
		FLOAT tableEnd;
	};

	struct PrintOrder
	{
		FLOAT y;
		sysint unit;
	};

	static bool BeforeBoundary (const PrintBoundary& a, const PrintBoundary& b, bool*)
	{
		return a.y < b.y;
	}

	static bool BeforeUnit (const PrintOrder& a, const PrintOrder& b, bool*)
	{
		return a.y < b.y;
	}

	static VOID ExtendContext (PrintContext& context, const D2D1_RECT_F& rect)
	{
		if(context.visible)
		{
			context.bounds.left = min(context.bounds.left, rect.left);
			context.bounds.top = min(context.bounds.top, rect.top);
			context.bounds.right = max(context.bounds.right, rect.right);
			context.bounds.bottom = max(context.bounds.bottom, rect.bottom);
		}
		else
		{
			context.bounds = rect;
			context.visible = true;
		}
	}

	static HRESULT AddInterval (TArray<PrintBoundary>& points, FLOAT from, FLOAT to, bool hard, bool keep)
	{
		HRESULT hr;
		PrintBoundary first = {from, hard && to > from ? 1 : 0, keep && to > from ? 1 : 0};
		PrintBoundary last = {to, -first.hard, -first.keep};
		Check(points.Append(first));
		hr = points.Append(last);

	Cleanup:
		return hr;
	}

	static HRESULT CollectContexts (const CTritonTextContent& content, const TArray<PrintContext>& contexts,
		const TArray<TritonPrintUnit>& units, const TArray<PrintOrder>& lines, TArray<PrintBoundary>& points,
		TArray<PrintHeader>& headers, sysint element, sysint table, FLOAT pageHeight)
	{
		HRESULT hr = S_OK;
		const TritonStyledElement& node = content.GetElement(element);
		const PrintContext& context = contexts[element];
		if(!context.visible)
		{
			goto Cleanup;
		}
		const TritonComputedStyle& style = node.style;
		const D2D1_RECT_F& box = context.bounds;
		if(IsCssTable(style.display))
		{
			table = element;
		}
		if(CssTableHeaderGroup == style.display && table >= 0 && box.bottom > box.top && box.bottom - box.top < pageHeight)
		{
			PrintHeader header = {{element, box, 0.0f}, contexts[table].bounds.bottom};
			Check(headers.Append(header));
		}
		bool keep = PageBreakAvoid == style.breakInside;
		Check(AddInterval(points, box.top, box.bottom, false, keep && box.bottom - box.top <= pageHeight));
		if(style.breakBefore != PageBreakAuto)
		{
			PrintBoundary before = {box.top, 0, 0, style.breakBefore, PageBreakAvoid == style.breakBefore};
			Check(points.Append(before));
		}
		if(context.lineCount > 1)
		{
			sysint start = context.firstLine;
			sysint end = start + context.lineCount - 1;
			FLOAT first = units[lines[start].unit].bounds.top;
			FLOAT last = units[lines[end].unit].bounds.bottom;
			FLOAT orphans = units[lines[min(end, start + static_cast<sysint>(style.orphans) - 1)].unit].bounds.bottom;
			FLOAT widows = units[lines[max(start, end - static_cast<sysint>(style.widows) + 1)].unit].bounds.top;
			Check(AddInterval(points, first, orphans, false, orphans - first <= pageHeight));
			Check(AddInterval(points, widows, last, false, last - widows <= pageHeight));
		}
		for(sysint child = element + 1; child < node.iAfter; child = content.GetElement(child).iAfter)
		{
			Check(CollectContexts(content, contexts, units, lines, points, headers, child, table, pageHeight));
		}
		if(style.breakAfter != PageBreakAuto)
		{
			PrintBoundary after = {box.bottom, 0, 0, style.breakAfter, PageBreakAvoid == style.breakAfter};
			Check(points.Append(after));
		}

	Cleanup:
		return hr;
	}

	static bool BeforeLine (const PrintOrder& a, const PrintOrder& b, const TArray<TritonPrintUnit>* units)
	{
		sysint ownerA = (*units)[a.unit].element;
		sysint ownerB = (*units)[b.unit].element;
		return ownerA != ownerB ? ownerA < ownerB : a.y < b.y;
	}

	static HRESULT BuildOpportunities (const CTritonTextContent& content, TArray<TritonPrintUnit>& units,
		FLOAT height, FLOAT extent, TArray<PrintOpportunity>& breaks, TArray<PrintHeader>& headers,
		TArray<PrintOrder>& order)
	{
		HRESULT hr;
		TArray<PrintBoundary> points, sorted;
		TArray<PrintContext> contexts;
		TArray<PrintOrder> lines, scratch;
		Check(contexts.Resize(content.ElementCount()));
		ZeroMemory(&contexts[0], contexts.Length() * sizeof(PrintContext));
		Check(order.Resize(units.Length()));
		for(sysint i = 0; i < units.Length(); i++)
		{
			TritonPrintUnit& unit = units[i];
			D2D1_RECT_F& rect = unit.bounds;
			CheckIf(!_finite(rect.top) || !_finite(rect.bottom) || !_finite(rect.left) || !_finite(rect.right), E_INVALIDARG);
			rect.top = max(0.0f, rect.top);
			rect.bottom = max(rect.top, rect.bottom);
			order[i].y = rect.top;
			order[i].unit = i;
			if(unit.element >= 0)
			{
				ExtendContext(contexts[unit.element], rect);
			}
			bool atomic = TritonPrintUnit::Line == unit.kind || TritonPrintUnit::Atom == unit.kind;
			Check(AddInterval(points, rect.top, rect.bottom, atomic,
				TritonPrintUnit::KeepBand == unit.kind && rect.bottom - rect.top <= height));
			if(TritonPrintUnit::Line == unit.kind)
			{
				Check(lines.Append(order[i]));
			}
		}
		Check(scratch.Resize(order.Length()));
		if(order.Length())
		{
			TMergeSort(&order[0], order.Length(), &scratch[0], BeforeUnit, static_cast<bool*>(NULL));
		}
		if(lines.Length())
		{
			TMergeSort(&lines[0], lines.Length(), &scratch[0], BeforeLine, static_cast<const TArray<TritonPrintUnit>*>(&units));
			for(sysint i = 0; i < lines.Length(); i++)
			{
				PrintContext& owner = contexts[units[lines[i].unit].element];
				if(!owner.lineCount++)
				{
					owner.firstLine = i;
				}
			}
		}
		for(sysint i = contexts.Length(); i-- > 0;)
		{
			sysint parent = content.GetElement(i).iParent;
			if(parent >= 0 && contexts[i].visible)
			{
				ExtendContext(contexts[parent], contexts[i].bounds);
			}
		}
		Check(CollectContexts(content, contexts, units, lines, points, headers, 0, -1, height));
		Check(AddInterval(points, 0.0f, extent, false, false));
		Check(sorted.Resize(points.Length()));
		TMergeSort(&points[0], points.Length(), &sorted[0], BeforeBoundary, static_cast<bool*>(NULL));
		INT hard = 0;
		INT keep = 0;
		for(sysint i = 0; i < points.Length();)
		{
			PrintOpportunity cut = {points[i].y, false, false, PageBreakAuto};
			INT startHard = 0;
			INT startKeep = 0;
			do
			{
				const PrintBoundary& point = points[i++];
				hard += min(point.hard, 0);
				keep += min(point.keep, 0);
				startHard += max(point.hard, 0);
				startKeep += max(point.keep, 0);
				cut.keep |= point.avoid;
				if(point.force >= PageBreakPage)
				{
					cut.force = point.force;
				}
			} while(i < points.Length() && points[i].y == cut.y);
			cut.hard = hard > 0;
			cut.keep |= keep > 0;
			hard += startHard;
			keep += startKeep;
			Check(breaks.Append(cut));
		}
		CheckIf(hard || keep, E_UNEXPECTED);
		hr = S_OK;

	Cleanup:
		return hr;
	}

	static FLOAT ChooseBreak (const TArray<PrintOpportunity>& cuts, sysint next, FLOAT cursor, FLOAT limit, FLOAT extent)
	{
		FLOAT allowed = cursor;
		FLOAT fallback = cursor;
		for(sysint i = next; i < cuts.Length() && cuts[i].y <= limit; i++)
		{
			const PrintOpportunity& cut = cuts[i];
			if(cut.force >= PageBreakPage && cut.y < extent)
			{
				return cut.y;
			}
			if(!cut.hard)
			{
				fallback = cut.y;
				if(!cut.keep)
				{
					allowed = cut.y;
				}
			}
		}
		// On an empty page relax soft keeps, then consume an oversized hard unit.
		return allowed > cursor ? allowed : fallback;
	}

	static bool WrongSide (TritonPageBreak force, sysint pages)
	{
		return (PageBreakLeft == force && 0 == pages % 2) || (PageBreakRight == force && 0 != pages % 2);
	}
}

HRESULT CTritonPaginatedDocument::BuildPages ()
{
	HRESULT hr;
	TArray<PrintOpportunity> breaks;
	TArray<PrintHeader> headers;
	TArray<PrintOrder> order;
	TArray<sysint> active;
	Check(m_view.Display().GetPrintUnits(m_units));
	FLOAT extent = max(0.0f, m_view.Display().GetHeight());
	for(sysint i = 0; i < m_units.Length(); i++)
	{
		extent = max(extent, m_units[i].bounds.bottom);
	}
	CheckIf(!_finite(extent), E_INVALIDARG);
	const FLOAT height = m_geometry.height;
	Check(BuildOpportunities(*m_view.Display().Content(), m_units, height, extent, breaks, headers, order));
	FLOAT cursor = 0.0f;
	sysint next = 0;
	sysint source = 0;
	ULONG work = 0;
	do
	{
		TritonPageBreak side = PageBreakAuto;
		while(next < breaks.Length() && breaks[next].y <= cursor)
		{
			if(breaks[next].y == cursor)
			{
				side = breaks[next].force;
			}
			next++;
		}
		if(WrongSide(side, m_pages.Length()))
		{
			TritonPrintedPage blank = {cursor, cursor, 0.0f, m_fragments.Length(), 0, m_repeats.Length(), 0, true};
			blank.nextSource = source;
			blank.openUnits = active.Length();
			CheckIf(m_pages.Length() >= TritonPrintMaxPages, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
			Check(m_pages.Append(blank));
		}
		TritonPrintedPage page = {cursor, cursor, 0.0f, m_fragments.Length(), 0, m_repeats.Length(), 0, false};
		CheckIf(m_pages.Length() >= TritonPrintMaxPages || static_cast<ULONG>(headers.Length()) > 16777216UL - work,
			HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
		work += headers.Length();
		for(sysint i = 0; i < headers.Length(); i++)
		{
			const PrintHeader& header = headers[i];
			FLOAT length = header.repeat.source.bottom - header.repeat.source.top;
			if(cursor >= header.repeat.source.bottom && cursor < header.tableEnd && page.repeatedHeight + length < height)
			{
				TritonPrintRepeat band = header.repeat;
				band.destination = page.repeatedHeight;
				Check(m_repeats.Append(band));
				page.repeatedHeight += length;
			}
		}
		FLOAT limit = min(extent, cursor + height - page.repeatedHeight);
		page.to = ChooseBreak(breaks, next, cursor, limit, extent);
		if(page.to <= cursor && page.repeatedHeight > 0.0f)
		{
			Check(m_repeats.Resize(page.firstRepeat));
			page.repeatedHeight = 0.0f;
			limit = min(extent, cursor + height);
			page.to = ChooseBreak(breaks, next, cursor, limit, extent);
		}
		if(page.to <= cursor)
		{
			page.to = limit;
			CheckIf(page.to <= cursor && cursor < extent, HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW));
		}
		while(source < order.Length() && (order[source].y < page.to || (page.to == extent && order[source].y == extent)))
		{
			Check(active.Append(order[source++].unit));
		}
		sysint remaining = 0;
		for(sysint i = 0; i < active.Length(); i++)
		{
			sysint index = active[i];
			const D2D1_RECT_F& bounds = m_units[index].bounds;
			FLOAT from = max(cursor, bounds.top);
			FLOAT to = min(page.to, bounds.bottom);
			if(to > from || (bounds.bottom == bounds.top && from == to))
			{
				TritonPrintFragment fragment = {index, from - bounds.top, to - bounds.top};
				CheckIf(m_fragments.Length() >= TritonPrintMaxFragments, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
				Check(m_fragments.Append(fragment));
			}
			if(bounds.bottom > page.to)
			{
				active[remaining++] = index;
			}
		}
		Check(active.Resize(remaining));
		page.fragmentCount = m_fragments.Length() - page.firstFragment;
		page.repeatCount = m_repeats.Length() - page.firstRepeat;
		page.nextSource = source;
		page.openUnits = remaining;
		Check(m_pages.Append(page));
		cursor = page.to;
	} while(cursor < extent);
	hr = S_OK;

Cleanup:
	return hr;
}

const TritonPageGeometry& CTritonPaginatedDocument::Geometry () const
{
	return m_geometry;
}

const CTritonPrintView& CTritonPaginatedDocument::View () const
{
	return m_view;
}

const TArray<TritonPrintUnit>& CTritonPaginatedDocument::Units () const
{
	return m_units;
}

const TArray<TritonPrintedPage>& CTritonPaginatedDocument::Pages () const
{
	return m_pages;
}

const TArray<TritonPrintFragment>& CTritonPaginatedDocument::Fragments () const
{
	return m_fragments;
}

const TArray<TritonPrintRepeat>& CTritonPaginatedDocument::Repeats () const
{
	return m_repeats;
}

HRESULT CTritonPaginatedDocument::GetPageRegions (UINT page, TArray<TritonPrintRegion>& regions) const
{
	HRESULT hr = S_OK;
	TArray<TritonPrintRegion> result;
	CheckIf(!page || page > static_cast<UINT>(m_pages.Length()), E_INVALIDARG);
	const TritonPrintedPage& record = m_pages[page - 1];
	if(!record.blank)
	{
		const FLOAT left = m_geometry.margins[CssLeftSide];
		const FLOAT top = m_geometry.margins[CssTop] + m_bands[0];
		const FLOAT right = left + m_geometry.width;
		for(sysint i = 0; i < record.repeatCount; i++)
		{
			const TritonPrintRepeat& repeat = m_repeats[record.firstRepeat + i];
			D2D1_RECT_F rect = repeat.source;
			rect.left = max(0.0f, rect.left);
			rect.right = min(m_geometry.width, rect.right);
			TritonPrintRegion header = {rect, {left + rect.left, top + repeat.destination,
				left + rect.right, top + repeat.destination + rect.bottom - rect.top}, repeat.element, TritonPrintRegion::RepeatedHeader};
			Check(result.Append(header));
		}
		TritonPrintRegion flow = {{0.0f, record.from, m_geometry.width, record.to},
			{left, top + record.repeatedHeight, right, top + record.repeatedHeight + record.to - record.from}, -1, TritonPrintRegion::Flow};
		Check(result.Append(flow));
		TritonPrintRegion fixed = {{0.0f, 0.0f, m_geometry.width, m_geometry.height},
			{left, top, right, top + m_geometry.height}, -1, TritonPrintRegion::Fixed};
		Check(result.Append(fixed));
	}
	regions.Swap(result);
	hr = S_OK;

Cleanup:
	return hr;
}

HRESULT CTritonPaginatedDocument::ValidateRanges (const TritonPrintRange* ranges, UINT count) const
{
	HRESULT hr = S_OK;
	CheckIf((count && !ranges) || count > TritonPrintMaxPages, E_INVALIDARG);
	for(UINT i = 0; i < count; i++)
	{
		CheckIf(!ranges[i].first || ranges[i].last < ranges[i].first, E_INVALIDARG);
		CheckIf(ranges[i].last > static_cast<UINT>(m_pages.Length()), HRESULT_FROM_WIN32(ERROR_INVALID_INDEX));
	}

Cleanup:
	return hr;
}
