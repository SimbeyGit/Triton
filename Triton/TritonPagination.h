#pragma once

#include "TritonPrinterSettings.h"
#include "TritonRendering.h"
#include "TritonPrintDecorations.h"
#include "..\Published\TritonPrintAPI.h"

class CTritonPrintSnapshot;
class CTritonPaginatedDocument;
struct TritonPrintJobOptions;
struct ITritonPrintJobInternal;

interface __declspec(uuid("1BB4FAEB-9287-42D9-9BFB-6979C33C17D0")) ITritonPreviewLayoutInternal : IUnknown
{
	IFACEMETHOD(GetLayout)(CTritonPaginatedDocument** document) = 0;
	IFACEMETHOD(QueueCommitted)(BSTR outputPath, ITritonPrintJob** job) = 0;
};

// Internal handoff from the owning Canvas STA. This is separate from the Canvas ABI.
interface __declspec(uuid("DA273296-8792-4882-9F52-C02589B3D415")) ITritonPrintSourceInternal : IUnknown
{
	IFACEMETHOD(CapturePrintSnapshot)(BOOL selectionOnly, CTritonPrintSnapshot** result) = 0;
	IFACEMETHOD(StartPrintJob)(const TritonPrintJobOptions* options, ITritonPrintJobInternal** result) = 0;
};

enum
{
	TritonPrintSnapshotBytes = 64 * 1024 * 1024,
	TritonPrintMaxDecodedPixels = 32 * 1024 * 1024,
	TritonPrintMaxPages = 4096,
	TritonPrintMaxUnits = 262144,
	TritonPrintMaxFragments = 1048576
};

struct TritonCapturedFrame
{
	const GumboInternalNode* node;
	CTritonPrintSnapshot* child;
	FLOAT scrollX;
	FLOAT scrollY;
};

class CTritonPrintSnapshot : public CBaseUnknown
{
	friend class CTritonDocument;
	friend class CTritonPaginatedDocument;

	TStackRef<CTritonDomArena> m_arena;
	GumboInternalOutput* m_tree;
	TStackRef<CTritonResources> m_resources;
	TStackRef<CTritonTextContent> m_formState;
	CStackBSTR m_base;
	CTritonPrintDecorations m_decorations;
	TArray<TritonCapturedFrame> m_frames;
	TritonPrintSelection m_selected;
	TritonDisclosureStates m_disclosures;
	TritonBoundary m_anchor;
	TritonBoundary m_focus;
	ULONG m_revision;
	sysint m_mailCount;
	bool m_quirks;
	bool m_selection;
	bool m_live;

	CTritonPrintSnapshot ();

public:
	virtual ~CTritonPrintSnapshot ();
	virtual HRESULT VirtualQueryInterface (REFIID, PVOID* result);
	virtual HRESULT Paginate (const TritonPrintSheet& sheet, const FLOAT* margins, CTritonPaginatedDocument** result);
	virtual HRESULT ReadPageSettings (const TritonPrintSheet& sheet, TritonCssPage& css) const;
	virtual HRESULT PaginateForDevice (const TritonPrintSheet& sheet, const FLOAT* margins, CTritonPaginatedDocument** result);
	const CTritonPrintDecorations& Decorations () const;

private:
	HRESULT CaptureMailHeader (IStream* stream);
	HRESULT PreparePages (const TritonPrintSheet& sheet, const FLOAT* margins, bool device, CTritonPaginatedDocument** result);
};

struct TritonPrintUnit
{
	enum Kind
	{
		Box, Atom, Line, KeepBand
	};

	D2D1_RECT_F bounds;
	sysint element;
	UINT first;
	UINT length;
	Kind kind;
};

struct TritonPrintedFrame
{
	sysint element;
	D2D1_RECT_F bounds;
	D2D1_RECT_F clip;
	FLOAT scrollX;
	FLOAT scrollY;
	bool fixed;
	class CTritonPrintView* view;
};

class CTritonPrintView
{
	friend class CTritonPaginatedDocument;
	CTritonDisplayList m_display;
	TArray<TritonPrintedFrame> m_frames;

public:
	~CTritonPrintView ();

	const CTritonDisplayList& Display () const
	{
		return m_display;
	}

	const TArray<TritonPrintedFrame>& Frames () const
	{
		return m_frames;
	}
};

struct TritonPrintFragment
{
	sysint unit;
	FLOAT from;
	FLOAT to;
};

struct TritonPrintRepeat
{
	sysint element;
	D2D1_RECT_F source;
	FLOAT destination;
};

struct TritonPrintedPage
{
	FLOAT from;
	FLOAT to;
	FLOAT repeatedHeight;
	sysint firstFragment;
	sysint fragmentCount;
	sysint firstRepeat;
	sysint repeatCount;
	bool blank;
	sysint nextSource;
	sysint openUnits;
};

struct TritonPrintRegion
{
	enum Kind
	{
		RepeatedHeader, Flow, Fixed
	};

	D2D1_RECT_F source;
	D2D1_RECT_F destination;
	sysint element;
	Kind kind;
};

class CTritonPaginatedDocument : public CBaseUnknown
{
	friend class CTritonPrintSnapshot;

	TStackRef<CTritonPrintSnapshot> m_snapshot;
	CTritonGraphics m_graphics;
	CTritonPrintView m_view;
	TritonPageGeometry m_geometry;
	FLOAT m_bands[2];
	TArray<TritonPrintUnit> m_units;
	TArray<TritonPrintedPage> m_pages;
	TArray<TritonPrintFragment> m_fragments;
	TArray<TritonPrintRepeat> m_repeats;
	class CTritonPrintDisplay* m_semantics;

	HRESULT BuildView (const CTritonPrintSnapshot& snapshot, CTritonPrintView& view, const D2D1_SIZE_F& area,
		const D2D1_SIZE_F& media, SIZE_T& allowance, ULONG& pixels);
	HRESULT BuildPages ();

public:
	CTritonPaginatedDocument ();
	virtual ~CTritonPaginatedDocument ();
	virtual HRESULT VirtualQueryInterface (REFIID, PVOID* result);
	virtual const TritonPageGeometry& Geometry () const;
	virtual const CTritonPrintView& View () const;
	virtual const TArray<TritonPrintUnit>& Units () const;
	virtual const TArray<TritonPrintedPage>& Pages () const;
	virtual const TArray<TritonPrintFragment>& Fragments () const;
	virtual const TArray<TritonPrintRepeat>& Repeats () const;
	virtual HRESULT GetPageRegions (UINT page, TArray<TritonPrintRegion>& regions) const;
	virtual HRESULT ValidateRanges (const TritonPrintRange* ranges, UINT count) const;
	virtual HRESULT ReplayPage (UINT page, ITritonRenderSink& sink) const;
	virtual HRESULT RasterizePage (UINT page, UINT dpi, IWICBitmapSource** result) const;
	virtual HRESULT GetDecoration (UINT band, UINT page, D2D1_RECT_F& bounds, CStackBSTR (&slots)[3]) const;
	const CTritonPrintDecorations& Decorations () const;
	D2D1_RECT_F DecorationBand (UINT band) const;
	IDWriteFactory2* PrintWrite () const
	{
		return m_graphics.DWrite();
	}
};
