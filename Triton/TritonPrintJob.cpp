#include <windows.h>
#include <float.h>
#include <wchar.h>
#include <shlwapi.h>
#include "Library\ActiveX\DLLServer.h"
#include "TritonDocument.h"
#include "TritonPrintJob.h"
#include "TritonWindowsPrint.h"

static LONG g_printWorkers = 0;
static const HRESULT c_printCanceled = HRESULT_FROM_WIN32(ERROR_CANCELLED);

CTritonPrintJob::CTritonPrintJob () :
	m_lockReady(false),
	m_cancel(NULL),
	m_packageDone(NULL),
	m_module(NULL),
	m_packageResult(E_PENDING),
	m_packageEnded(false),
	m_width(0.0f),
	m_height(0.0f),
	m_orientation(0),
	m_flags(0),
	m_prepareOnly(false)
{
	DLLAddRef();
	ZeroMemory(&m_status, sizeof(m_status));
	ZeroMemory(m_margins, sizeof(m_margins));
	m_status.cbSize = sizeof(m_status);
	m_status.state = TritonPrintAccepted;
	m_status.result = E_PENDING;
}

CTritonPrintJob::~CTritonPrintJob ()
{
	if(m_cancel)
	{
		CloseHandle(m_cancel);
	}
	if(m_packageDone)
	{
		CloseHandle(m_packageDone);
	}
	if(m_lockReady)
	{
		DeleteCriticalSection(&m_lock);
	}
	DLLRelease();
}

HRESULT CTritonPrintJob::ValidateOptions (const TritonPrintJobOptions* options)
{
	HRESULT hr = S_OK;
	if(options)
	{
		CheckIf(options->cbSize < sizeof(TritonPrintJobOptions) ||
			(options->flags & ~(TritonPrintSelectionOnly | TritonPrintExplicitMargins)) || options->orientation > 2 ||
			options->rangeCount > TritonPrintMaxPages || (options->rangeCount && !options->ranges), E_INVALIDARG);
		const BSTR strings[] = {options->printer, options->name, options->outputPath};
		for(UINT i = 0; i < ARRAYSIZE(strings); i++)
		{
			UINT length = SysStringLen(strings[i]);
			CheckIf(length >= 32768 || (length && wmemchr(strings[i], L'\0', length)), E_INVALIDARG);
		}
		UINT pathLength = SysStringLen(options->outputPath);
		if(pathLength)
		{
			PCWSTR path = options->outputPath;
			bool driveRooted = pathLength > 3 && path[1] == L':' && (path[2] == L'\\' || path[2] == L'/');
			CheckIf((!driveRooted && !PathIsUNCW(path)) || !GetFullPathNameW(path, 0, NULL, NULL), E_INVALIDARG);
		}
		CheckIf(!_finite(options->paperWidth) || !_finite(options->paperHeight) || options->paperWidth < 0.0f ||
			options->paperHeight < 0.0f || (!options->paperWidth != !options->paperHeight), E_INVALIDARG);
		CheckIf(SysStringLen(options->header) > 32768 || SysStringLen(options->footer) > 32768, E_INVALIDARG);
		if(options->flags & TritonPrintExplicitMargins)
		{
			for(UINT i = 0; i < ARRAYSIZE(options->margins); i++)
			{
				CheckIf(!_finite(options->margins[i]) || options->margins[i] < 0.0f, E_INVALIDARG);
			}
		}
		for(UINT i = 0; i < options->rangeCount; i++)
		{
			const TritonPrintRange& range = options->ranges[i];
			CheckIf(!range.first || range.last < range.first ||
				(i && options->ranges[i - 1].last >= range.first), E_INVALIDARG);
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonDocument::StartPrintJob (const TritonPrintJobOptions* options, ITritonPrintJobInternal** result)
{
	return StartRepresentation(options, false, result);
}

HRESULT CTritonDocument::StartRepresentation (const TritonPrintJobOptions* options, bool live, ITritonPrintJobInternal** result)
{
	HRESULT hr;
	TStackRef<CTritonPrintSnapshot> snapshot;
	TStackRef<CTritonPrintJob> job;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(CaptureConfiguredPrint(options, &snapshot, live));
	job.Attach(__new CTritonPrintJob);
	CheckAlloc(job);
	Check(job->Start(options, snapshot));
	*result = job.Detach();

Cleanup:
	return hr;
}

HRESULT NormalizeTritonPrintOptions (const TritonPrintOptions* source, TritonPrintJobOptions& target)
{
	HRESULT hr;
	ZeroMemory(&target, sizeof(target));
	target.cbSize = sizeof(target);
	if(source)
	{
		CheckIf(source->cbSize < FIELD_OFFSET(TritonPrintOptions, outputPath), E_INVALIDARG);
		target.flags = source->flags;
		target.printer = source->printer;
		target.name = source->jobName;
		target.header = source->header;
		target.footer = source->footer;
		target.mailHeader = source->mailHeader;
		target.rangeCount = source->rangeCount;
		target.ranges = source->ranges;
		target.paperWidth = source->paperWidth;
		target.paperHeight = source->paperHeight;
		target.orientation = source->orientation;
		CopyMemory(target.margins, source->margins, sizeof(target.margins));
		if(source->cbSize >= sizeof(TritonPrintOptions))
		{
			target.outputPath = source->outputPath;
		}
	}
	hr = CTritonPrintJob::ValidateOptions(&target);

Cleanup:
	return hr;
}

HRESULT CTritonDocument::CaptureConfiguredPrint (const TritonPrintJobOptions* options, CTritonPrintSnapshot** result, bool live)
{
	HRESULT hr;
	TStackRef<CTritonPrintSnapshot> snapshot;
	*result = NULL;
	Check(CTritonPrintJob::ValidateOptions(options));
	Check(CaptureRepresentation(options && (options->flags & TritonPrintSelectionOnly), live, &snapshot));
	if(options)
	{
		Check(snapshot->m_decorations.Capture(options->header, options->footer, m_bstrTitle, m_bstrUrl));
		Check(snapshot->CaptureMailHeader(options->mailHeader));
	}
	*result = snapshot.Detach();

Cleanup:
	return hr;
}

HRESULT CTritonDocument::PrintDirect (const TritonPrintOptions* options, ITritonPrintJob** result)
{
	return PrintRepresentation(options, false, result);
}

HRESULT CTritonDocument::PrintRepresentation (const TritonPrintOptions* options, bool live, ITritonPrintJob** result)
{
	HRESULT hr;
	TStackRef<ITritonPrintJobInternal> job;
	TritonPrintJobOptions request;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(NormalizeTritonPrintOptions(options, request));
	Check(StartRepresentation(&request, live, &job));
	hr = job.QueryInterface(result);

Cleanup:
	return hr;
}

HRESULT CTritonPrintJob::Start (const TritonPrintJobOptions* options, CTritonPrintSnapshot* snapshot, bool prepareOnly,
	CTritonPreparedPrint* prior, const DEVMODEW* mode, ULONG modeSize)
{
	HRESULT hr;
	HANDLE thread = NULL;
	bool reserved = false;
	CheckIfGetLastError(!InitializeCriticalSectionAndSpinCount(&m_lock, 1000));
	m_lockReady = true;
	if(options)
	{
		const BSTR strings[] = {options->printer, options->name, options->outputPath};
		BSTR* targets[] = {&m_printer, &m_name, &m_output};
		for(UINT i = 0; i < ARRAYSIZE(strings); i++)
		{
			if(SysStringLen(strings[i]))
			{
				*targets[i] = SysAllocStringLen(strings[i], SysStringLen(strings[i]));
				CheckAlloc(*targets[i]);
			}
		}
		for(UINT i = 0; i < options->rangeCount; i++)
		{
			Check(m_ranges.Append(options->ranges[i]));
		}
		CopyMemory(m_margins, options->margins, sizeof(m_margins));
		m_flags = options->flags;
		m_width = options->paperWidth;
		m_height = options->paperHeight;
		m_orientation = options->orientation;
	}
	m_snapshot.Set(snapshot);
	m_prepareOnly = prepareOnly;
	m_prior.Set(prior);
	if(mode && modeSize)
	{
		ULONG written;
		Check(m_driverMode.Write(mode, modeSize, &written));
	}
	m_cancel = CreateEventW(NULL, TRUE, FALSE, NULL);
	CheckIfGetLastError(!m_cancel);
	m_packageDone = CreateEventW(NULL, TRUE, FALSE, NULL);
	CheckIfGetLastError(!m_packageDone);
	CheckIfGetLastError(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<PCWSTR>(&Thread), &m_module));
	reserved = true;
	CheckIf(InterlockedIncrement(&g_printWorkers) > 8, HRESULT_FROM_WIN32(ERROR_BUSY));
	AddRef();
	thread = CreateThread(NULL, 0, Thread, this, 0, NULL);
	if(!thread)
	{
		hr = HrEnsureLastError();
		Release();
		goto Cleanup;
	}
	CloseHandle(thread);
	hr = S_OK;

Cleanup:
	if(FAILED(hr))
	{
		if(reserved)
		{
			InterlockedDecrement(&g_printWorkers);
		}
		if(m_module)
		{
			FreeLibrary(m_module);
			m_module = NULL;
		}
	}
	return hr;
}

DWORD WINAPI CTritonPrintJob::Thread (PVOID object)
{
	CTritonPrintJob* job = static_cast<CTritonPrintJob*>(object);
	HMODULE module = job->m_module;
	HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
	if(SUCCEEDED(hr))
	{
		hr = job->Run();
		job->m_snapshot.Release();
		CoUninitialize();
	}
	else
	{
		job->m_snapshot.Release();
	}
	job->Finish(hr);
	InterlockedDecrement(&g_printWorkers);
	job->Release();
	FreeLibraryAndExitThread(module, 0);
}

HRESULT CTritonPrintJob::ResolveDestination (const CTritonPrinterSettings& settings)
{
	HRESULT hr = S_OK;
	CStackBSTR queue(settings.Queue());
	CheckAlloc(queue);
	EnterCriticalSection(&m_lock);
	m_destination.Attach(queue.Detach());
	LeaveCriticalSection(&m_lock);

Cleanup:
	return hr;
}

HRESULT CTritonPrintJob::RequestedPaper (const TritonPrintSheet& sheet, D2D1_SIZE_F& size) const
{
	HRESULT hr;
	TritonCssPage media;
	TritonPageGeometry requested;
	Check(m_snapshot->ReadPageSettings(sheet, media));
	if(m_width)
	{
		media.width = m_width;
		media.height = m_height;
		media.orientation = 0;
	}
	if(m_orientation)
	{
		media.orientation = m_orientation;
	}
	// Extract the paper request alone. Margins are evaluated against the final
	// device geometry below, after the driver and ticket have both validated.
	for(UINT i = 0; i < ARRAYSIZE(media.margin); i++)
	{
		media.margin[i] = -1.0f;
	}
	Check(ResolveTritonPageGeometry(sheet, media, NULL, requested));
	size.width = requested.sheet.width;
	size.height = requested.sheet.height;

Cleanup:
	return hr;
}

static bool SamePrintGeometry (const TritonPrintSheet& left, const TritonPrintSheet& right)
{
	return left.width == right.width && left.height == right.height &&
		0 == memcmp(left.minimumMargins, right.minimumMargins, sizeof(left.minimumMargins));
}

HRESULT CTritonPrintJob::Prepare (CTritonPreparedPrint** result)
{
	HRESULT hr;
	CTritonPrinterSettings settings;
	D2D1_SIZE_F requested = {0}, finalRequest;
	TStackRef<CTritonPreparedPrint> prepared;
	const FLOAT* margins = (m_flags & TritonPrintExplicitMargins) ? m_margins : NULL;
	bool supplied = 0 != m_driverMode.DataRemaining();
	Check(settings.Resolve(m_printer, supplied ? m_driverMode.TGetReadPtr<DEVMODEW>() : NULL, m_driverMode.DataRemaining()));
	Check(ResolveDestination(settings));
	Check(CheckCanceled());
	prepared.Attach(__new CTritonPreparedPrint);
	CheckAlloc(prepared);
	if(!supplied)
	{
		Check(RequestedPaper(settings.Sheet(), requested));
		Check(settings.RequestMedia(requested.width, requested.height));
	}
	Check(CreateTritonPrintTicket(settings, &prepared->ticket, prepared->sheet));
	CheckIf(!TritonSamePaper(prepared->sheet, settings.Sheet().width, settings.Sheet().height),
		HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED));
	if(!supplied)
	{
		Check(RequestedPaper(prepared->sheet, finalRequest));
		CheckIf(!TritonSamePaper(prepared->sheet, requested.width, requested.height) ||
			!TritonSamePaper(prepared->sheet, finalRequest.width, finalRequest.height), HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED));
	}
	Check(CheckCanceled());
	Check(settings.FileOutputExtension(&prepared->fileExtension));
	prepared->queue.Attach(SysAllocString(settings.Queue()));
	CheckAlloc(prepared->queue);
	ULONG written;
	Check(prepared->mode.Write(settings.Mode().GetReadPtr(), settings.Mode().DataRemaining(), &written));
	TritonCssPage css;
	TritonPageGeometry geometry;
	Check(m_snapshot->ReadPageSettings(prepared->sheet, css));
	css.width = css.height = 0.0f;
	css.orientation = 0;
	Check(ResolveTritonPageGeometry(prepared->sheet, css, margins, geometry));
	if(m_prior && SamePrintGeometry(prepared->sheet, m_prior->sheet) &&
		0 == memcmp(geometry.margins, m_prior->pages->Geometry().margins, sizeof(geometry.margins)))
	{
		prepared->pages.Set(m_prior->pages);
	}
	else
	{
		Check(m_snapshot->PaginateForDevice(prepared->sheet, margins, &prepared->pages));
	}
	*result = prepared.Detach();

Cleanup:
	return hr;
}

HRESULT CTritonPrintJob::Run ()
{
	HRESULT hr;
	TStackRef<CTritonPreparedPrint> prepared;
	TStackRef<IStream> ticket;
	LARGE_INTEGER zero = {0};
	Check(CheckCanceled());
	SetState(TritonPrintPreparing);
	if(m_snapshot)
	{
		Check(Prepare(&prepared));
	}
	else
	{
		CheckIf(!m_prior, E_UNEXPECTED);
		prepared.Set(m_prior);
		CStackBSTR name(static_cast<BSTR>(prepared->queue));
		CheckAlloc(name);
		EnterCriticalSection(&m_lock);
		m_destination.Attach(name.Detach());
		LeaveCriticalSection(&m_lock);
	}
	SetState(TritonPrintPreparing, prepared->pages);
	if(m_prepareOnly)
	{
		EnterCriticalSection(&m_lock);
		m_prepared.Set(prepared);
		LeaveCriticalSection(&m_lock);
		goto Cleanup;
	}
	Check(prepared->pages->ValidateRanges(m_ranges.Length() ? &m_ranges[0] : NULL, static_cast<UINT>(m_ranges.Length())));
	CheckIf(prepared->fileExtension && !m_output, HRESULT_FROM_WIN32(ERROR_INVALID_NAME));
	Check(CheckCanceled());
	Check(prepared->ticket->Clone(&ticket));
	Check(ticket->Seek(zero, STREAM_SEEK_SET, NULL));
	hr = ReplayAndSubmit(prepared->queue, ticket, *prepared->pages);

Cleanup:
	return hr;
}

HRESULT CTritonPrintJob::GetPrepared (CTritonPreparedPrint** prepared)
{
	HRESULT hr = S_FALSE;
	*prepared = NULL;
	EnterCriticalSection(&m_lock);
	if(m_prepared && TritonPrintCompleted == m_status.state)
	{
		*prepared = m_prepared;
		(*prepared)->AddRef();
		hr = S_OK;
	}
	LeaveCriticalSection(&m_lock);
	return hr;
}

HRESULT CTritonPrintJob::GetStatus (TritonPrintJobStatus* status)
{
	HRESULT hr;
	TritonPrintJobStatusInternal current = {sizeof(current)};
	CheckIf(!status, E_POINTER);
	CheckIf(status->cbSize < sizeof(TritonPrintJobStatus), E_INVALIDARG);
	Check(GetStatus(&current));
	status->state = current.state;
	status->result = current.result;
	status->nativeJobId = current.nativeJobId;
	status->pageCount = current.pageCount;
	status->submitted = current.submitted;

Cleanup:
	return hr;
}
HRESULT CTritonPrintJob::GetStatus (TritonPrintJobStatusInternal* status)
{
	HRESULT hr = S_OK;
	CheckIf(!status, E_POINTER);
	CheckIf(status->cbSize < sizeof(TritonPrintJobStatusInternal), E_INVALIDARG);
	EnterCriticalSection(&m_lock);
	*status = m_status;
	LeaveCriticalSection(&m_lock);

Cleanup:
	return hr;
}

HRESULT CTritonPrintJob::GetPrinterName (BSTR* name)
{
	HRESULT hr = S_FALSE;
	CheckIf(!name, E_POINTER);
	*name = NULL;
	EnterCriticalSection(&m_lock);
	if(m_destination)
	{
		*name = SysAllocStringLen(m_destination, SysStringLen(m_destination));
		hr = *name ? S_OK : E_OUTOFMEMORY;
	}
	LeaveCriticalSection(&m_lock);

Cleanup:
	return hr;
}

HRESULT CTritonPrintJob::Cancel ()
{
	HRESULT hr = S_FALSE;
	EnterCriticalSection(&m_lock);
	if(m_status.state < TritonPrintCompleted && WAIT_TIMEOUT == WaitForSingleObject(m_cancel, 0))
	{
		hr = SetEvent(m_cancel) ? S_OK : HrEnsureLastError();
	}
	LeaveCriticalSection(&m_lock);
	return hr;
}

HRESULT CTritonPrintJob::CheckCanceled () const
{
	return WAIT_OBJECT_0 == WaitForSingleObject(m_cancel, 0) ? c_printCanceled : S_OK;
}

VOID CTritonPrintJob::SetState (TritonPrintJobState state, const CTritonPaginatedDocument* document)
{
	EnterCriticalSection(&m_lock);
	m_status.state = state;
	if(document)
	{
		m_status.pageCount = static_cast<UINT>(document->Pages().Length());
		m_status.geometry = document->Geometry();
	}
	LeaveCriticalSection(&m_lock);
}

VOID CTritonPrintJob::PageSubmitted ()
{
	EnterCriticalSection(&m_lock);
	m_status.submitted++;
	LeaveCriticalSection(&m_lock);
}

VOID CTritonPrintJob::UpdatePackage (DWORD id, bool terminal, HRESULT result)
{
	EnterCriticalSection(&m_lock);
	if(id)
	{
		m_status.nativeJobId = id;
	}
	if(terminal && !m_packageEnded)
	{
		m_packageEnded = true;
		m_packageResult = result;
		SetEvent(m_packageDone);
	}
	LeaveCriticalSection(&m_lock);
}

HRESULT CTritonPrintJob::WaitForPackage (bool cancelable) const
{
	HRESULT hr;
	const HANDLE events[] = {m_packageDone, m_cancel};
	DWORD result = WaitForMultipleObjects(cancelable ? 2 : 1, events, FALSE, cancelable ? 120000 : 5000);
	switch(result)
	{
	case WAIT_OBJECT_0:
		hr = m_packageResult;
		break;
	case WAIT_OBJECT_0 + 1:
		hr = c_printCanceled;
		break;
	case WAIT_TIMEOUT:
		hr = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
		break;
	default:
		hr = HrEnsureLastError();
		break;
	}
	return hr;
}

VOID CTritonPrintJob::Finish (HRESULT result)
{
	EnterCriticalSection(&m_lock);
	m_status.result = result;
	m_status.state = c_printCanceled == result ? TritonPrintCanceled :
		(SUCCEEDED(result) ? TritonPrintCompleted : TritonPrintFailed);
	LeaveCriticalSection(&m_lock);
}
