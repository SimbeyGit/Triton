#pragma once

#include "TritonPagination.h"

// Internal contract for the direct job pipeline. All pointers are borrowed
// during StartPrintJob. Only the optional test/output destination uses a path.
struct TritonPrintJobOptions
{
	UINT cbSize;
	DWORD flags;
	BSTR printer;
	BSTR name;
	BSTR outputPath;
	UINT rangeCount;
	const TritonPrintRange* ranges;
	FLOAT paperWidth;
	FLOAT paperHeight;
	UINT orientation;
	FLOAT margins[4];
	BSTR header;
	BSTR footer;
	IStream* mailHeader;
};

struct TritonPrintJobStatusInternal
{
	UINT cbSize;
	TritonPrintJobState state;
	HRESULT result;
	DWORD nativeJobId;
	UINT pageCount;
	UINT submitted;
	TritonPageGeometry geometry;
};

interface __declspec(uuid("B7A35180-A223-4405-B5BC-21C0F72A2653")) ITritonPrintJobInternal : IUnknown
{
	IFACEMETHOD(GetStatus)(TritonPrintJobStatusInternal* status) = 0;
	IFACEMETHOD(Cancel)() = 0;
	IFACEMETHOD(GetPrinterName)(BSTR* name) = 0;
};

class CTritonPreparedPrint : public CBaseUnknown
{
public:
	CStackBSTR queue;
	CMemoryStream mode;
	TStackRef<IStream> ticket;
	TStackRef<CTritonPaginatedDocument> pages;
	TritonPrintSheet sheet;
	PCWSTR fileExtension; // Static extension, or NULL for a printer that sends its own output.

	virtual HRESULT VirtualQueryInterface (REFIID, PVOID* result)
	{
		*result = NULL;
		return E_NOINTERFACE;
	}
};

class CTritonPrintJob : public CBaseUnknown, public ITritonPrintJobInternal, public ITritonPrintJob
{
	CRITICAL_SECTION m_lock;
	bool m_lockReady;
	HANDLE m_cancel;
	HANDLE m_packageDone;
	HMODULE m_module;
	TritonPrintJobStatusInternal m_status;
	HRESULT m_packageResult;
	bool m_packageEnded;
	CStackBSTR m_printer;
	CStackBSTR m_name;
	CStackBSTR m_output;
	CStackBSTR m_destination;
	TArray<TritonPrintRange> m_ranges;
	FLOAT m_margins[4];
	FLOAT m_width;
	FLOAT m_height;
	UINT m_orientation;
	DWORD m_flags;
	bool m_prepareOnly;
	TStackRef<CTritonPrintSnapshot> m_snapshot;
	TStackRef<CTritonPreparedPrint> m_prior;
	TStackRef<CTritonPreparedPrint> m_prepared;
	CMemoryStream m_driverMode;

	static DWORD WINAPI Thread (PVOID object);
	HRESULT Run ();
	HRESULT Prepare (CTritonPreparedPrint** result);
	VOID Finish (HRESULT result);
	HRESULT ResolveDestination (const CTritonPrinterSettings& settings);
	HRESULT RequestedPaper (const TritonPrintSheet& sheet, D2D1_SIZE_F& size) const;
	HRESULT ReplayAndSubmit (PCWSTR queue, IStream* ticket, const CTritonPaginatedDocument& document);

public:
	CTritonPrintJob ();
	~CTritonPrintJob ();

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonPrintJobInternal)
		UNK_INTERFACE(ITritonPrintJob)
		*ppvObj = NULL;
	END_UNK_MAP

	static HRESULT ValidateOptions (const TritonPrintJobOptions* options);
	HRESULT Start (const TritonPrintJobOptions* options, CTritonPrintSnapshot* snapshot, bool prepareOnly = false,
		CTritonPreparedPrint* prior = NULL, const DEVMODEW* mode = NULL, ULONG modeSize = 0);
	IFACEMETHOD(GetStatus)(TritonPrintJobStatusInternal* status);
	IFACEMETHOD(GetStatus)(TritonPrintJobStatus* status);
	IFACEMETHOD(Cancel)();
	IFACEMETHOD(GetPrinterName)(BSTR* name);
	HRESULT GetPrepared (CTritonPreparedPrint** prepared);

	HRESULT CheckCanceled () const;
	VOID SetState (TritonPrintJobState state, const CTritonPaginatedDocument* document = NULL);
	VOID PageSubmitted ();
	VOID UpdatePackage (DWORD id, bool terminal, HRESULT result);
	HRESULT WaitForPackage (bool cancelable) const;
};

HRESULT NormalizeTritonPrintOptions (const TritonPrintOptions* source, TritonPrintJobOptions& target);
