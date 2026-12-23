#include <windows.h>
#include <shlwapi.h>
#include <ocidl.h>
#include "TritonPrintJob.h"
#include "TritonPrintDisplay.h"
#include "TritonWindowsPrint.h"
#include "TritonWindowsPrintAbi.h"

#ifndef LOAD_LIBRARY_SEARCH_SYSTEM32
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800
#endif

typedef HRESULT (WINAPI* OpenPrintProvider)(PCWSTR, DWORD, HANDLE*);
typedef HRESULT (WINAPI* ClosePrintProvider)(HANDLE);
typedef HRESULT (WINAPI* ReleasePrintMemory)(PVOID);
typedef HRESULT (WINAPI* ModeToTicket)(HANDLE, ULONG, DEVMODEW*, INT, IStream*);
typedef HRESULT (WINAPI* ValidatePrintTicket)(HANDLE, IStream*, IStream*, INT, IStream*, BSTR*);
typedef HRESULT (WINAPI* TicketToMode)(HANDLE, IStream*, INT, INT, ULONG*, DEVMODEW**, BSTR*);
typedef HRESULT (WINAPI* CreatePrintD3D)(IUnknown*, UINT, HMODULE, UINT, const UINT*, UINT, UINT, IUnknown**, UINT*, IUnknown**);
typedef HRESULT (WINAPI* CreatePrintD2D)(IDXGIDevice*, const void*, TritonNativeDevice**);

HRESULT CreateTritonPrintTicket (const CTritonPrinterSettings& settings, IStream** result, TritonPrintSheet& sheet)
{
	HRESULT hr;
	HMODULE module = NULL;
	HANDLE provider = NULL;
	OpenPrintProvider openProvider;
	ClosePrintProvider closeProvider = NULL;
	ReleasePrintMemory releaseMemory = NULL;
	ModeToTicket modeToTicket;
	ValidatePrintTicket validate;
	TicketToMode ticketToMode;
	TStackRef<IStream> proposed, validated;
	CStackBSTR error;
	DEVMODEW* mode = NULL;
	ULONG modeBytes = 0;
	LARGE_INTEGER zero = {0};
	const INT jobScope = 2;
	const INT userDefaultMode = 0;
	module = LoadLibraryExW(L"prntvpt.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
	CheckIfGetLastError(!module);
	Check(TGetFunction(module, "PTOpenProvider", &openProvider));
	Check(TGetFunction(module, "PTCloseProvider", &closeProvider));
	Check(TGetFunction(module, "PTReleaseMemory", &releaseMemory));
	Check(TGetFunction(module, "PTConvertDevModeToPrintTicket", &modeToTicket));
	Check(TGetFunction(module, "PTMergeAndValidatePrintTicket", &validate));
	Check(TGetFunction(module, "PTConvertPrintTicketToDevMode", &ticketToMode));
	Check(openProvider(settings.Queue(), 1, &provider));
	Check(CreateStreamOnHGlobal(NULL, TRUE, &proposed));
	Check(modeToTicket(provider, settings.Mode().DataRemaining(),
		const_cast<DEVMODEW*>(reinterpret_cast<const DEVMODEW*>(settings.Mode().GetReadPtr())), jobScope, proposed));
	Check(proposed->Seek(zero, STREAM_SEEK_SET, NULL));
	Check(CreateStreamOnHGlobal(NULL, TRUE, &validated));
	Check(validate(provider, proposed, NULL, jobScope, validated, &error));
	error.Clear();
	Check(validated->Seek(zero, STREAM_SEEK_SET, NULL));
	Check(ticketToMode(provider, validated, userDefaultMode, jobScope, &modeBytes, &mode, &error));
	Check(ReadTritonPrinterSheet(settings.Queue(), mode, modeBytes, sheet));
	Check(validated->Seek(zero, STREAM_SEEK_SET, NULL));
	*result = validated.Detach();

Cleanup:
	if(mode)
	{
		releaseMemory(mode);
	}
	if(provider)
	{
		closeProvider(provider);
	}
	if(module)
	{
		FreeLibrary(module);
	}
	return hr;
}

class CTritonPackageEvents : public CBaseUnknown, public ITritonNativePrintStatus
{
	TStackRef<CTritonPrintJob> m_job;
	TStackRef<IUnknown> m_marshaler;

public:
	explicit CTritonPackageEvents (CTritonPrintJob* job) :
		m_job(job)
	{
	}

	IMP_BASE_UNKNOWN

	virtual HRESULT VirtualQueryInterface (REFIID iid, PVOID* result)
	{
		if(__uuidof(ITritonNativePrintStatus) == iid || IID_IDispatch == iid)
		{
			*result = static_cast<ITritonNativePrintStatus*>(this);
			AddRef();
			return S_OK;
		}
		if(IID_IMarshal == iid && m_marshaler)
		{
			return m_marshaler->QueryInterface(iid, result);
		}
		*result = NULL;
		return E_NOINTERFACE;
	}

	HRESULT Initialize ()
	{
		return CoCreateFreeThreadedMarshaler(GetControllingUnknown(), &m_marshaler);
	}

	IFACEMETHOD(GetTypeInfoCount)(UINT* count)
	{
		*count = 0;
		return S_OK;
	}

	IFACEMETHOD(GetTypeInfo)(UINT, LCID, ITypeInfo**)
	{
		return DISP_E_BADINDEX;
	}

	IFACEMETHOD(GetIDsOfNames)(REFIID, LPOLESTR*, UINT, LCID, DISPID*)
	{
		return DISP_E_UNKNOWNNAME;
	}

	IFACEMETHOD(Invoke)(DISPID, REFIID, LCID, WORD, DISPPARAMS*, VARIANT*, EXCEPINFO*, UINT*)
	{
		return DISP_E_MEMBERNOTFOUND;
	}

	IFACEMETHOD(PackageStatusUpdated)(TritonNativeStatus* status)
	{
		if(!status)
		{
			return E_POINTER;
		}
		HRESULT hr = status->result;
		if(NativePrintCanceled == status->completion)
		{
			hr = HRESULT_FROM_WIN32(ERROR_CANCELLED);
		}
		else if(NativePrintFailed == status->completion && SUCCEEDED(hr))
		{
			hr = E_FAIL;
		}
		m_job->UpdatePackage(status->jobId, NativePrintInProgress != status->completion, hr);
		return S_OK;
	}
};

class CTritonNativeGlyphSink : public ITritonPrintGlyphSink
{
	TritonNativeContext* m_context;

public:
	explicit CTritonNativeGlyphSink (TritonNativeContext* context) :
		m_context(context)
	{
	}

	virtual VOID DrawMonochrome (D2D1_POINT_2F baseline, const DWRITE_GLYPH_RUN* run,
		const DWRITE_GLYPH_RUN_DESCRIPTION* description, ID2D1Brush* brush, DWRITE_MEASURING_MODE mode)
	{
		m_context->DrawGlyphRun(baseline, run, description, brush, mode);
	}
};

static HRESULT RecordNativePage (TritonNativeContext* context, const CTritonPaginatedDocument& document, UINT page,
	TritonNativeCommandList** result)
{
	HRESULT hr;
	TStackRef<TritonNativeCommandList> commands;
	CTritonNativeGlyphSink glyphs(context);
	Check(context->CreateCommandList(&commands));
	context->SetTarget(commands);
	context->SetDpi(96.0f, 96.0f);
	context->BeginDraw();
	hr = DrawTritonPrintPage(document, page, context, &glyphs);
	HRESULT ended = context->EndDraw();
	context->SetTarget(NULL);
	Check(hr);
	Check(ended);
	Check(commands->Close());
	*result = commands.Detach();

Cleanup:
	return hr;
}

CTritonPrintPackageWriter::CTritonPrintPackageWriter () :
	m_d2d(NULL), m_context(NULL), m_control(NULL)
{
}

CTritonPrintPackageWriter::~CTritonPrintPackageWriter ()
{
	Reset();
}

HRESULT CTritonPrintPackageWriter::Open (IDXGIDevice* dxgi, TritonNativePackage* package)
{
	HRESULT hr;
	TStackRef<TritonNativeDevice> device;
	TStackRef<IWICImagingFactory> wic;
	const TritonNativePrintProperties properties = {0, 300.0f, 1};
	CreatePrintD2D createD2D;
	m_d2d = LoadLibraryExW(L"d2d1.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
	CheckIfGetLastError(!m_d2d);
	Check(TGetFunction(m_d2d, "D2D1CreateDevice", &createD2D));
	Check(createD2D(dxgi, NULL, &device));
	Check(device->CreateDeviceContext(0, &m_context));
	Check(CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)));
	hr = device->CreatePrintControl(wic, package, &properties, &m_control);

Cleanup:
	return hr;
}

HRESULT CTritonPrintPackageWriter::AddPage (const CTritonPaginatedDocument& document, UINT page, IStream* ticket, HANDLE cancel)
{
	HRESULT hr;
	TStackRef<TritonNativeCommandList> commands;
	const TritonPrintSheet& sheet = document.Geometry().sheet;
	const D2D1_SIZE_F pageSize = {sheet.width, sheet.height};
	Check(RecordNativePage(m_context, document, page, &commands));
	CheckIf(cancel && WAIT_OBJECT_0 == WaitForSingleObject(cancel, 0), HRESULT_FROM_WIN32(ERROR_CANCELLED));
	hr = m_control->AddPage(commands, pageSize, ticket, NULL, NULL);

Cleanup:
	return hr;
}

HRESULT CTritonPrintPackageWriter::Close ()
{
	return m_control->Close();
}

VOID CTritonPrintPackageWriter::Reset ()
{
	SafeRelease(m_control);
	SafeRelease(m_context);
	if(m_d2d)
	{
		FreeLibrary(m_d2d);
		m_d2d = NULL;
	}
}

HRESULT CTritonPrintJob::ReplayAndSubmit (PCWSTR queue, IStream* ticket, const CTritonPaginatedDocument& document)
{
	HRESULT hr;
	HMODULE d3d = NULL;
	TStackRef<IUnknown> d3dDevice;
	TStackRef<IUnknown> dxgi;
	CTritonPrintPackageWriter writer;
	TStackRef<IStream> output;
	TStackRef<ITritonNativePrintFactory> factory;
	TStackRef<TritonNativePackage> package;
	TStackRef<IConnectionPointContainer> events;
	TStackRef<IConnectionPoint> point;
	TStackRef<CTritonPackageEvents> monitor;
	DWORD cookie = 0;
	const GUID factoryClass = {0x348ef17d, 0x6c81, 0x4982, {0x92, 0xb4, 0xee, 0x18, 0x8a, 0x43, 0x86, 0x7a}};
	const GUID dxgiId = {0x54ec77fa, 0x1377, 0x44e6, {0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c}};
	const TritonPrintRange all = {1, static_cast<UINT>(document.Pages().Length())};
	const UINT rangeCount = m_ranges.Length() ? static_cast<UINT>(m_ranges.Length()) : 1;
	CreatePrintD3D createD3D;
	bool outputCreated = false;
	Check(CheckCanceled());
	d3d = LoadLibraryExW(L"d3d11.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
	CheckIfGetLastError(!d3d);
	Check(TGetFunction(d3d, "D3D11CreateDevice", &createD3D));
	// WARP, BGRA support, D3D11 SDK ABI version 7.
	Check(createD3D(NULL, 5, NULL, 0x20, NULL, 0, 7, &d3dDevice, NULL, NULL));
	Check(d3dDevice->QueryInterface(dxgiId, reinterpret_cast<PVOID*>(&dxgi)));
	Check(CheckCanceled());
	if(m_output)
	{
		Check(SHCreateStreamOnFileEx(m_output, STGM_FAILIFTHERE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE,
			FILE_ATTRIBUTE_NORMAL, TRUE, NULL, &output));
		outputCreated = true;
	}
	Check(CoCreateInstance(factoryClass, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
	Check(CheckCanceled());
	Check(factory->CreateDocumentPackageTargetForPrintJob(queue, m_name ? static_cast<BSTR>(m_name) : L"Triton document",
		output, ticket, &package));
	Check(package.QueryInterface(&events));
	Check(events->FindConnectionPoint(__uuidof(ITritonNativePrintStatus), &point));
	monitor.Attach(__new CTritonPackageEvents(this));
	CheckAlloc(monitor);
	Check(monitor->Initialize());
	Check(point->Advise(monitor.StaticCast<ITritonNativePrintStatus>(), &cookie));
	Check(writer.Open(reinterpret_cast<IDXGIDevice*>(static_cast<IUnknown*>(dxgi)), package));
	SetState(TritonPrintSubmitting);
	for(UINT i = 0; i < rangeCount; i++)
	{
		const TritonPrintRange& range = m_ranges.Length() ? m_ranges[i] : all;
		for(UINT page = range.first; page <= range.last; page++)
		{
			Check(CheckCanceled());
			Check(writer.AddPage(document, page, NULL, m_cancel));
			PageSubmitted();
		}
	}
	Check(CheckCanceled());
	Check(writer.Close());
	SetState(TritonPrintAwaitingCompletion);
	Check(WaitForPackage(true));
	if(output)
	{
		Check(output->Commit(STGC_DEFAULT));
	}
	hr = S_OK;

Cleanup:
	if(FAILED(hr) && package)
	{
		HRESULT canceled = package->Cancel();
		writer.Reset();
		if(cookie && HRESULT_FROM_WIN32(ERROR_CANCELLED) == hr)
		{
			HRESULT actual = WaitForPackage(false);
			// A job that completed before cancellation won remains successful.
			if(SUCCEEDED(actual))
			{
				hr = output ? output->Commit(STGC_DEFAULT) : S_OK;
			}
			else if(HRESULT_FROM_WIN32(ERROR_TIMEOUT) != actual)
			{
				hr = actual;
			}
			else if(FAILED(canceled))
			{
				hr = canceled;
			}
		}
	}
	if(cookie)
	{
		point->Unadvise(cookie);
	}
	monitor.Release();
	point.Release();
	events.Release();
	writer.Reset();
	package.Release();
	output.Release();
	if(FAILED(hr) && outputCreated)
	{
		DeleteFileW(m_output);
	}
	dxgi.Release();
	d3dDevice.Release();
	if(d3d)
	{
		FreeLibrary(d3d);
	}
	return hr;
}
