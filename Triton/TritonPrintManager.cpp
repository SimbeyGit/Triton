#include <windows.h>
#include <math.h>
#include <xmllite.h>
#include "Library\ActiveX\DLLServer.h"
#include "Library\Util\Formatting.h"
#include "..\tools\D3D\D3D11.h"
#include "TritonPagination.h"
#include "TritonWindowsPrint.h"
#include "TritonWindowsPrintAbi.h"
#include "TritonPrintManager.h"
#include "TritonPrintManagerAbi.h"

#ifndef LOAD_LIBRARY_SEARCH_SYSTEM32
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800
#endif

namespace
{
	enum PmAsyncStatus {PmStarted, PmCompleted, PmCanceled, PmError};
	enum PmTaskCompletion {PmAbandoned, PmTaskCanceled, PmFailed, PmSubmitted};
	enum PmAcceptance {PmOpen, PmDetached, PmAccepted, PmSubmissionFinished};
	enum PmOrientation {PmPortrait = 3, PmPortraitFlipped, PmLandscape, PmLandscapeFlipped};

	const WCHAR managerClass[] = L"Windows.Graphics.Printing.PrintManager";
	const WCHAR pageInfoClass[] = L"Windows.Graphics.Printing.PrintPageInfo";
	const WCHAR standardOptionsClass[] = L"Windows.Graphics.Printing.StandardPrintTaskOptions";
	const WCHAR optionDetailsClass[] = L"Windows.Graphics.Printing.OptionDetails.PrintTaskOptionDetails";
	const HRESULT invalidRange = HRESULT_FROM_WIN32(ERROR_INVALID_INDEX);
	const HRESULT unsupported = HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
	const DWORD callbackDrainTimeout = 1000;

	typedef HRESULT (WINAPI* RoInitializeProc)(INT);
	typedef VOID (WINAPI* RoUninitializeProc)();
	typedef HRESULT (WINAPI* GetActivationFactoryProc)(TritonPmHString, REFIID, void**);
	typedef HRESULT (WINAPI* ActivateInstanceProc)(TritonPmHString, ITritonPmInspectable**);
	typedef HRESULT (WINAPI* OpenRandomStreamProc)(IUnknown*, REFIID, void**);
	typedef HRESULT (WINAPI* CreateStringProc)(PCWSTR, UINT32, TritonPmHString*);
	typedef HRESULT (WINAPI* DeleteStringProc)(TritonPmHString);
	typedef HRESULT (WINAPI* CreatePreviewDeviceProc)(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT,
		const D3D_FEATURE_LEVEL*, UINT, UINT, ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);

	struct PmRuntime
	{
		GetActivationFactoryProc factory;
		ActivateInstanceProc activate;
		CreateStringProc createString;
		DeleteStringProc deleteString;
		OpenRandomStreamProc openStream;

		HRESULT Factory (PCWSTR name, UINT32 length, REFIID iid, void** result) const
		{
			HRESULT hr;
			TritonPmHString value = NULL;
			Check(createString(name, length, &value));
			hr = factory(value, iid, result);

		Cleanup:
			if(value)
			{
				deleteString(value);
			}
			return hr;
		}

		HRESULT PageInfo (ITritonPmPageInfo** result) const
		{
			HRESULT hr;
			TritonPmHString name = NULL;
			TStackRef<ITritonPmInspectable> info;
			Check(createString(SLP(pageInfoClass), &name));
			Check(activate(name, &info));
			hr = info.QueryInterface(result);

		Cleanup:
			if(name)
			{
				deleteString(name);
			}
			return hr;
		}
	};

	static VOID TraceResult (PCWSTR action, HRESULT result)
	{
		WCHAR text[180];
		if(SUCCEEDED(Formatting::TPrintF(text, ARRAYSIZE(text), NULL, L"Triton PrintManager: %s (0x%.8X)\n",
			action, static_cast<ULONG>(result))))
		{
			OutputDebugStringW(text);
		}
	}

	static bool IsElevatedProcess ()
	{
		HANDLE token;
		TOKEN_ELEVATION elevation = {0};
		if(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
		{
			DWORD bytes;
			GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &bytes);
			CloseHandle(token);
		}
		return 0 != elevation.TokenIsElevated;
	}

	static HRESULT ReadSheet (ITritonPmPrintOptions* options, UINT pageNumber, TritonPmPageDescription& page,
		TritonPrintSheet& sheet)
	{
		HRESULT hr;
		Check(options->GetPageDescription(pageNumber, &page));
		// The one-DIP tolerance also accommodates rounding of driver imageable caps.
		CheckIf(!(page.width >= 192 && page.width <= 2400 && page.height >= 192 && page.height <= 2400 &&
			page.imageableX >= -1 && page.imageableY >= -1 &&
			page.imageableWidth >= 1 && page.imageableHeight >= 1 &&
			page.imageableX + page.imageableWidth <= page.width + 1 &&
			page.imageableY + page.imageableHeight <= page.height + 1 && page.dpiX && page.dpiY), E_INVALIDARG);
		sheet.width = page.width;
		sheet.height = page.height;
		sheet.minimumMargins[CssLeftSide] = max(0.0f, page.imageableX);
		sheet.minimumMargins[CssTop] = max(0.0f, page.imageableY);
		sheet.minimumMargins[CssRightSide] = max(0.0f, page.width - page.imageableX - page.imageableWidth);
		sheet.minimumMargins[CssBottom] = max(0.0f, page.height - page.imageableY - page.imageableHeight);

	Cleanup:
		return hr;
	}

	static bool SameSheet (const TritonPrintSheet& first, const TritonPrintSheet& second)
	{
		return first.width == second.width && first.height == second.height &&
			0 == memcmp(first.minimumMargins, second.minimumMargins, sizeof(first.minimumMargins));
	}

	static HRESULT InitialStock (CTritonPrintSnapshot* snapshot, const TritonPrintSheet& sheet, INT& media, INT& orientation)
	{
		HRESULT hr;
		TritonCssPage css;
		static const struct
		{
			INT size;
			INT widthTenthsMm;
			INT heightTenthsMm;
		} stocks[] = {{11, 2970, 4200}, {12, 2100, 2970}, {13, 1480, 2100},
			{111, 2159, 3556}, {113, 2159, 2794}, {130, 2794, 4318}};
		Check(snapshot->ReadPageSettings(sheet, css));
		orientation = css.orientation || css.width ? (sheet.width > sheet.height ? PmLandscape : PmPortrait) : 0;
		media = 0;
		if(css.width && css.height)
		{
			const FLOAT shortSide = min(sheet.width, sheet.height);
			const FLOAT longSide = max(sheet.width, sheet.height);
			for(UINT i = 0; i < ARRAYSIZE(stocks); i++)
			{
				const FLOAT dips = 96.0f / 254.0f;
				if(fabs(shortSide - stocks[i].widthTenthsMm * dips) <= 1 &&
					fabs(longSide - stocks[i].heightTenthsMm * dips) <= 1)
				{
					media = stocks[i].size;
					break;
				}
			}
			CheckIf(!media, unsupported);
		}

	Cleanup:
		return hr;
	}

	static HRESULT ReadRanges (ITritonPmInspectable* options, const CTritonPaginatedDocument& layout,
		TArray<TritonPrintRange>& ranges)
	{
		HRESULT hr;
		TStackRef<ITritonPmPrintOptions2> selection;
		TStackRef<ITritonPmPageRanges> vector;
		UINT32 count;
		Check(options->QueryInterface(IID_PPV_ARGS(&selection)));
		Check(selection->get_CustomPageRanges(&vector));
		CheckIf(!vector, E_UNEXPECTED);
		Check(vector->get_Size(&count));
		CheckIf(count > 64, invalidRange);
		for(UINT32 i = 0; i < count; i++)
		{
			TStackRef<ITritonPmPageRange> selected;
			INT first, last;
			Check(vector->GetAt(i, &selected));
			Check(selected->get_FirstPageNumber(&first));
			Check(selected->get_LastPageNumber(&last));
			CheckIf(first < 1 || last < first, invalidRange);
			TritonPrintRange range = {static_cast<UINT>(first), static_cast<UINT>(last)};
			Check(ranges.Append(range));
		}
		if(!count)
		{
			TritonPrintRange all = {1, static_cast<UINT>(layout.Pages().Length())};
			Check(ranges.Append(all));
		}
		hr = layout.ValidateRanges(&ranges[0], static_cast<UINT>(ranges.Length()));

	Cleanup:
		return hr;
	}

	static HRESULT ValidateTicket (IStream* ticket, const TritonPrintSheet& sheet, INT orientation)
	{
		HRESULT hr;
		TStackRef<IXmlReader> reader;
		XmlNodeType node;
		INT width = 0, height = 0;
		INT* dimension = NULL;
		bool media = false, oriented = false, orientationFeature = false, value = false;
		static const WCHAR framework[] = L"http://schemas.microsoft.com/windows/2003/08/printing/printschemaframework";
		static const PCWSTR orientations[] = {L"Portrait", L"ReversePortrait", L"Landscape", L"ReverseLandscape"};
		LARGE_INTEGER zero = {0};
		STATSTG stat;
		CheckIf(orientation < PmPortrait || orientation > PmLandscapeFlipped, unsupported);
		Check(ticket->Stat(&stat, STATFLAG_NONAME));
		CheckIf(stat.cbSize.QuadPart > 65536, unsupported);
		Check(CreateXmlReader(IID_PPV_ARGS(&reader), NULL));
		Check(reader->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit));
		Check(ticket->Seek(zero, STREAM_SEEK_SET, NULL));
		Check(reader->SetInput(ticket));
		while(S_OK == (hr = reader->Read(&node)))
		{
			UINT depth;
			Check(reader->GetDepth(&depth));
			CheckIf(depth > 16, unsupported);
			if(XmlNodeType_Element == node || XmlNodeType_EndElement == node)
			{
				PCWSTR local, uri;
				Check(reader->GetLocalName(&local, NULL));
				Check(reader->GetNamespaceUri(&uri, NULL));
				if(0 != wcscmp(uri, framework))
				{
					continue;
				}
				bool feature = depth == 1 && 0 == wcscmp(local, L"Feature");
				bool option = depth == 2 && 0 == wcscmp(local, L"Option");
				bool property = depth == 3 && 0 == wcscmp(local, L"ScoredProperty");
				if(depth == 4 && dimension && 0 == wcscmp(local, L"Value"))
				{
					value = XmlNodeType_Element == node;
				}
				if(XmlNodeType_EndElement == node)
				{
					if(feature)
					{
						media = orientationFeature = false;
					}
					if(property)
					{
						dimension = NULL;
					}
				}
				else if((feature || option || property) && S_OK == reader->MoveToAttributeByName(L"name", NULL))
				{
					PCWSTR qualified;
					Check(reader->GetValue(&qualified, NULL));
					PCWSTR colon = wcschr(qualified, L':');
					PCWSTR name = colon ? colon + 1 : qualified;
					if(feature)
					{
						media = 0 == wcscmp(name, L"PageMediaSize");
						orientationFeature = 0 == wcscmp(name, L"PageOrientation");
					}
					else if(option && orientationFeature)
					{
						oriented = 0 == wcscmp(name, orientations[orientation - PmPortrait]);
					}
					else if(property && media)
					{
						if(0 == wcscmp(name, L"MediaSizeWidth"))
						{
							dimension = &width;
						}
						else if(0 == wcscmp(name, L"MediaSizeHeight"))
						{
							dimension = &height;
						}
					}
					Check(reader->MoveToElement());
				}
			}
			else if(value && dimension && XmlNodeType_Text == node)
			{
				PCWSTR number;
				Check(reader->GetValue(&number, NULL));
				INT parsed = 0;
				while(*number >= L'0' && *number <= L'9' && parsed < 1000000)
				{
					parsed = parsed * 10 + (*number++ - L'0');
				}
				CheckIf(*number || parsed <= 0 || *dimension, unsupported);
				*dimension = parsed;
			}
		}
		Check(hr);
		const FLOAT dips = 96.0f / 25400.0f;
		bool landscape = PmLandscape == orientation || PmLandscapeFlipped == orientation;
		CheckIf(!oriented || !width || !height ||
			!TritonSamePaper(sheet, (landscape ? height : width) * dips, (landscape ? width : height) * dips), unsupported);
		hr = ticket->Seek(zero, STREAM_SEEK_SET, NULL);

	Cleanup:
		return hr;
	}
}

namespace
{
	class CTritonPmDocument : public CBaseUnknown, public ITritonPmAsyncCompleted, public ITritonPmPrintRequestedHandler, public ITritonPmPrintSourceHandler,
		public ITritonPmPrintCompletedHandler, public ITritonPmOptionChanged, public ITritonPmBeginValidation,
		public ITritonPmPrintDocumentSource, public ITritonPmDocumentPages, public ITritonPmPreviewPages
	{
		PmRuntime m_runtime;
		HMODULE m_d3dModule;
		HMODULE m_shcore;
		TStackRef<ID3D11Device> m_device;
		TStackRef<IUnknown> m_marshaler;
		TStackRef<CTritonPrintSnapshot> m_snapshot;
		HANDLE m_released;
		TritonPmHString m_title;
		TritonPmHString m_customRanges;
		TritonPmHString m_invalidRangeText;
		FLOAT m_margins[4];
		bool m_explicitMargins;
		INT m_media;
		INT m_orientation;

		CRITICAL_SECTION m_lock;
		TStackRef<ITritonPmPrintTask> m_task;
		TritonPmEventToken m_completedToken;
		TStackRef<ITritonPmTaskDetails> m_details;
		TritonPmEventToken m_changedToken;
		TritonPmEventToken m_validationToken;
		TStackRef<ITritonPmDxgiPreviewTarget> m_target;
		TStackRef<CTritonPaginatedDocument> m_layout;
		UINT m_request;
		UINT m_generation;
		UINT m_publishing;
		LONG m_acceptance;
		LONG m_enteredPreview;
		LONG m_completion;
		LONG m_failure;
		LONG m_uiResult;
		LONG m_rangeError;
		bool m_disconnectAfterSubmission;

		HRESULT Configure (ITritonPmPrintTask* task)
		{
			HRESULT hr;
			TStackRef<ITritonPmInspectable> options;
			TStackRef<ITritonPmPrintOptions2> ranges;
			TStackRef<ITritonPmPageRangeOptions> flags;
			TStackRef<ITritonPmPrintUIOptions> ui;
			TStackRef<ITritonPmStringVector> displayed;
			TStackRef<ITritonPmPrintStock> stock;
			UINT32 index;
			BYTE found;
			Check(task->get_Options(&options));
			Check(options.QueryInterface(&ranges));
			Check(ranges->get_PageRangeOptions(&flags));
			Check(flags->put_AllowAllPages(1));
			Check(flags->put_AllowCurrentPage(0));
			Check(flags->put_AllowCustomSetOfPages(1));
			Check(options.QueryInterface(&ui));
			Check(ui->get_DisplayedOptions(&displayed));
			Check(displayed->IndexOf(m_customRanges, &index, &found));
			if(!found)
			{
				Check(displayed->Append(m_customRanges));
			}
			if(m_media || m_orientation)
			{
				Check(options.QueryInterface(&stock));
				if(m_media)
				{
					Check(stock->put_MediaSize(m_media));
				}
				if(m_orientation)
				{
					Check(stock->put_Orientation(m_orientation));
				}
			}
			Check(TrackOptions(options));

		Cleanup:
			return hr;
		}

		HRESULT TrackOptions (ITritonPmInspectable* options)
		{
			HRESULT hr;
			TStackRef<ITritonPmPrintOptions> core;
			TStackRef<ITritonPmTaskDetailsFactory> factory;
			TStackRef<ITritonPmTaskDetails> details;
			TritonPmEventToken changed = 0, validation = 0;
			bool changedRegistered = false, validationRegistered = false;
			Check(options->QueryInterface(IID_PPV_ARGS(&core)));
			Check(m_runtime.Factory(SLP(optionDetailsClass), IID_PPV_ARGS(&factory)));
			Check(factory->GetFromPrintTaskOptions(core, &details));
			Check(details->add_OptionChanged(this, &changed));
			changedRegistered = true;
			Check(details->add_BeginValidation(this, &validation));
			validationRegistered = true;
			EnterCriticalSection(&m_lock);
			if(m_task && IsOpen())
			{
				m_details.Set(details);
				m_changedToken = changed;
				m_validationToken = validation;
				changedRegistered = validationRegistered = false;
			}
			LeaveCriticalSection(&m_lock);

		Cleanup:
			if(validationRegistered)
			{
				details->remove_BeginValidation(validation);
			}
			if(changedRegistered)
			{
				details->remove_OptionChanged(changed);
			}
			return hr;
		}

		HRESULT UpdateRangeError (ITritonPmTaskDetails* details, ITritonPmInspectable* options, const CTritonPaginatedDocument& layout)
		{
			HRESULT hr;
			TArray<TritonPrintRange> ranges;
			TStackRef<ITritonPmOptionMap> map;
			TStackRef<ITritonPmOptionDetails> rangeOption;
			hr = ReadRanges(options, layout, ranges);
			CheckIf(FAILED(hr) && invalidRange != hr, hr);
			LONG error = FAILED(hr) ? 1 : 0;
			LONG prior = InterlockedExchange(&m_rangeError, error);
			CheckIfIgnore(error == prior, S_OK);
			Check(details->get_Options(&map));
			Check(map->Lookup(m_customRanges, &rangeOption));
			hr = rangeOption->put_ErrorText(error ? m_invalidRangeText : NULL);

		Cleanup:
			if(FAILED(hr))
			{
				TraceResult(L"update page range validation", hr);
			}
			return hr;
		}

		HRESULT ValidateLiveRange (ITritonPmTaskDetails* details)
		{
			HRESULT hr = S_OK;
			TStackRef<ITritonPmPrintTask> task;
			TStackRef<ITritonPmInspectable> options;
			TStackRef<CTritonPaginatedDocument> layout;
			EnterCriticalSection(&m_lock);
			task.Set(m_task);
			layout.Set(m_layout);
			LeaveCriticalSection(&m_lock);
			if(task && layout && IsOpen())
			{
				Check(task->get_Options(&options));
				hr = UpdateRangeError(details, options, *layout);
			}

		Cleanup:
			return hr;
		}

		HRESULT Layout (const TritonPrintSheet& sheet, CTritonPaginatedDocument** result)
		{
			HRESULT hr = S_OK;
			EnterCriticalSection(&m_lock);
			if(m_layout && SameSheet(m_layout->Geometry().sheet, sheet))
			{
				m_layout.CopyTo(result);
			}
			LeaveCriticalSection(&m_lock);
			if(!*result)
			{
				hr = m_snapshot->PaginateForDevice(sheet, m_explicitMargins ? m_margins : NULL, result);
			}
			return hr;
		}

		HRESULT CaptureTicket (ITritonPmInspectable* options, const TritonPmPageDescription& page,
			const TritonPrintSheet& sheet, IStream** result)
		{
			HRESULT hr;
			TStackRef<ITritonPmPageInfo> info;
			TStackRef<ITritonPmPrintStock> stock;
			TStackRef<ITritonPmPageTicket> ticketOptions;
			TStackRef<IUnknown> random;
			TStackRef<IStream> stream;
			D2D1_SIZE_F size = {page.width, page.height};
			INT media, orientation;
			Check(options->QueryInterface(IID_PPV_ARGS(&stock)));
			Check(options->QueryInterface(IID_PPV_ARGS(&ticketOptions)));
			Check(stock->get_MediaSize(&media));
			Check(stock->get_Orientation(&orientation));
			Check(m_runtime.PageInfo(&info));
			Check(info->put_MediaSize(media));
			Check(info->put_PageSize(size));
			Check(info->put_Orientation(orientation));
			Check(info->put_DpiX(page.dpiX));
			Check(info->put_DpiY(page.dpiY));
			Check(ticketOptions->GetPagePrintTicket(info, &random));
			CheckIf(!random, unsupported);
			Check(m_runtime.openStream(random, IID_PPV_ARGS(&stream)));
			Check(ValidateTicket(stream, sheet, orientation));
			*result = stream.Detach();

		Cleanup:
			return hr;
		}

		VOID RevokeTask ()
		{
			TStackRef<ITritonPmPrintTask> task;
			TStackRef<ITritonPmTaskDetails> details;
			EnterCriticalSection(&m_lock);
			task.Attach(m_task.Detach());
			details.Attach(m_details.Detach());
			TritonPmEventToken token = m_completedToken;
			TritonPmEventToken changed = m_changedToken;
			TritonPmEventToken validation = m_validationToken;
			LeaveCriticalSection(&m_lock);
			if(details)
			{
				details->remove_BeginValidation(validation);
				details->remove_OptionChanged(changed);
			}
			if(task)
			{
				task->remove_Completed(token);
			}
		}

		LONG SubmissionState ()
		{
			return InterlockedCompareExchange(&m_acceptance, PmOpen, PmOpen);
		}

		bool IsOpen ()
		{
			return PmOpen == SubmissionState();
		}

		VOID DisconnectCallbacks ()
		{
			// The broker can retain marshaled callback references after the
			// task and event registrations have been released.
			HRESULT hr = CoDisconnectObject(GetControllingUnknown(), 0);
			if(FAILED(hr) && CO_E_OBJNOTCONNECTED != hr)
			{
				TraceResult(L"disconnect print callbacks", hr);
			}
		}

	public:
		explicit CTritonPmDocument (CTritonPrintSnapshot* snapshot) :
			m_d3dModule(NULL), m_shcore(NULL), m_snapshot(snapshot), m_released(NULL), m_title(NULL), m_customRanges(NULL), m_invalidRangeText(NULL),
			m_explicitMargins(false), m_media(0), m_orientation(0), m_completedToken(0), m_changedToken(0), m_validationToken(0), m_request(0),
			m_generation(0), m_publishing(0), m_acceptance(PmOpen), m_enteredPreview(0), m_completion(-1), m_failure(S_OK),
			m_uiResult(E_PENDING), m_rangeError(0), m_disconnectAfterSubmission(false)
		{
			InitializeCriticalSection(&m_lock);
			DLLAddRef();
		}

		~CTritonPmDocument ()
		{
			m_device.Release();
			if(m_d3dModule)
			{
				FreeLibrary(m_d3dModule);
			}
			if(m_shcore)
			{
				FreeLibrary(m_shcore);
			}
			if(m_title)
			{
				m_runtime.deleteString(m_title);
			}
			if(m_customRanges)
			{
				m_runtime.deleteString(m_customRanges);
			}
			if(m_invalidRangeText)
			{
				m_runtime.deleteString(m_invalidRangeText);
			}
			DeleteCriticalSection(&m_lock);
		}

		IFACEMETHOD(QueryInterface)(REFIID iid, PVOID* result)
		{
			return CBaseUnknown::QueryInterface(iid, result);
		}

		IFACEMETHOD_(ULONG, AddRef)()
		{
			return CBaseUnknown::AddRef();
		}

		IFACEMETHOD_(ULONG, Release)()
		{
			HANDLE released = m_released;
			ULONG refs = CBaseUnknown::Release();
			if(!refs)
			{
				if(released)
				{
					SetEvent(released);
					CloseHandle(released);
				}
				DLLRelease();
			}
			return refs;
		}

		BEGIN_UNK_MAP
			UNK_INTERFACE(ITritonPmAsyncCompleted)
			UNK_INTERFACE(ITritonPmPrintRequestedHandler)
			UNK_INTERFACE(ITritonPmPrintSourceHandler)
			UNK_INTERFACE(ITritonPmPrintCompletedHandler)
			UNK_INTERFACE(ITritonPmOptionChanged)
			UNK_INTERFACE(ITritonPmBeginValidation)
			UNK_INTERFACE(ITritonPmPrintDocumentSource)
			UNK_INTERFACE_PATH(ITritonPmInspectable, ITritonPmPrintDocumentSource)
			UNK_INTERFACE(ITritonPmDocumentPages)
			UNK_INTERFACE(ITritonPmPreviewPages)
			if(IID_IMarshal == riid && m_marshaler)
			{
				return m_marshaler->QueryInterface(riid, ppvObj);
			}
			*ppvObj = NULL;
		END_UNK_MAP

		HRESULT Initialize (const PmRuntime& runtime, BSTR title, const FLOAT* margins, const TritonPrintSheet& sheet)
		{
			HRESULT hr;
			TStackRef<ITritonPmPageInfo> pageInfo;
			TStackRef<ITritonPmStandardOptions3> names;
			TStackRef<ITritonPmTaskDetailsFactory> details;
			CreatePreviewDeviceProc createDevice;
			m_runtime = runtime;
			if(margins)
			{
				m_explicitMargins = true;
				CopyMemory(m_margins, margins, sizeof(m_margins));
			}
			Check(InitialStock(m_snapshot, sheet, m_media, m_orientation));
			m_released = CreateEventW(NULL, TRUE, FALSE, NULL);
			CheckIfGetLastError(!m_released);
			Check(CoCreateFreeThreadedMarshaler(GetControllingUnknown(), &m_marshaler));
			Check(m_runtime.Factory(SLP(standardOptionsClass), IID_PPV_ARGS(&names)));
			Check(m_runtime.Factory(SLP(optionDetailsClass), IID_PPV_ARGS(&details)));
			Check(names->get_CustomPageRanges(&m_customRanges));
			Check(m_runtime.createString(SLP(L"Choose a page range within the new page count."), &m_invalidRangeText));
			Check(m_runtime.PageInfo(&pageInfo));
			m_shcore = LoadLibraryExW(L"shcore.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
			CheckIfGetLastError(!m_shcore);
			Check(TGetFunction(m_shcore, "CreateStreamOverRandomAccessStream", &m_runtime.openStream));
			if(SysStringLen(title))
			{
				Check(m_runtime.createString(title, SysStringLen(title), &m_title));
			}
			else
			{
				Check(m_runtime.createString(SLP(L"Triton document"), &m_title));
			}
			m_d3dModule = LoadLibraryExW(L"d3d11.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
			CheckIfGetLastError(!m_d3dModule);
			Check(TGetFunction(m_d3dModule, "D3D11CreateDevice", &createDevice));
			hr = createDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, NULL, 0,
				D3D11_SDK_VERSION, &m_device, NULL, NULL);

		Cleanup:
			return hr;
		}

		LONG Completion ()
		{
			return InterlockedCompareExchange(&m_completion, -1, -1);
		}

		HRESULT Failure ()
		{
			return InterlockedCompareExchange(&m_failure, S_OK, S_OK);
		}

		HRESULT UIResult ()
		{
			return InterlockedCompareExchange(&m_uiResult, E_PENDING, E_PENDING);
		}

		bool Accepted ()
		{
			LONG state = SubmissionState();
			return PmAccepted == state || PmSubmissionFinished == state;
		}

		bool TryFallback ()
		{
			EnterCriticalSection(&m_lock);
			bool fallback = !m_enteredPreview && PmTaskCanceled != Completion() &&
				PmOpen == InterlockedCompareExchange(&m_acceptance, PmDetached, PmOpen);
			LeaveCriticalSection(&m_lock);
			return fallback;
		}

		VOID Detach ()
		{
			InterlockedCompareExchange(&m_acceptance, PmDetached, PmOpen);
			// Windows holds the document source while MakeDocument runs. The
			// window's event subscriptions can end independently of submission.
			RevokeTask();
			TStackRef<ITritonPmDxgiPreviewTarget> target;
			EnterCriticalSection(&m_lock);
			target.Attach(m_target.Detach());
			++m_request;
			LeaveCriticalSection(&m_lock);
		}

		HANDLE DisconnectWhenIdle ()
		{
			HANDLE released = NULL;
			EnterCriticalSection(&m_lock);
			bool submitting = PmAccepted == SubmissionState();
			m_disconnectAfterSubmission = submitting;
			LeaveCriticalSection(&m_lock);
			// A terminal task may still be unwinding MakeDocument. Allow that
			// callback to return before collecting the retired source.
			if(m_released && (!submitting || Completion() >= 0))
			{
				HANDLE process = GetCurrentProcess();
				DuplicateHandle(process, m_released, process, &released, SYNCHRONIZE, FALSE, 0);
			}
			if(!submitting)
			{
				DisconnectCallbacks();
			}
			return released;
		}

		IFACEMETHOD(GetIids)(ULONG* count, IID** result)
		{
			HRESULT hr = S_OK;
			*count = 0;
			*result = static_cast<IID*>(CoTaskMemAlloc(sizeof(IID)));
			CheckAlloc(*result);
			**result = __uuidof(ITritonPmPrintDocumentSource);
			*count = 1;

		Cleanup:
			return hr;
		}

		IFACEMETHOD(GetRuntimeClassName)(TritonPmHString* name)
		{
			*name = NULL;
			return S_OK;
		}

		IFACEMETHOD(GetTrustLevel)(INT* value)
		{
			*value = 0;
			return S_OK;
		}

		IFACEMETHOD(Invoke)(ITritonPmPrintManager*, ITritonPmPrintRequestedArgs* args)
		{
			HRESULT hr;
			TStackRef<ITritonPmPrintRequest> request;
			TStackRef<ITritonPmPrintTask> task;
			TritonPmEventToken token = 0;
			CheckIf(!IsOpen(), E_ABORT);
			TraceResult(L"task requested", S_OK);
			Check(args->get_Request(&request));
			Check(request->CreatePrintTask(m_title, this, &task));
			Check(task->add_Completed(this, &token));
			EnterCriticalSection(&m_lock);
			bool track = IsOpen() && Completion() < 0 && !m_task;
			if(track)
			{
				m_task.Set(task);
				m_completedToken = token;
			}
			LeaveCriticalSection(&m_lock);
			if(!track)
			{
				task->remove_Completed(token);
				Check(E_ABORT);
			}
			Check(Configure(task));

		Cleanup:
			if(FAILED(hr) && E_ABORT != hr)
			{
				InterlockedCompareExchange(&m_failure, hr, S_OK);
				TraceResult(L"create task", hr);
			}
			return hr;
		}

		IFACEMETHOD(Invoke)(ITritonPmPrintSourceArgs* args)
		{
			HRESULT hr;
			CheckIf(!IsOpen(), E_ABORT);
			TraceResult(L"source requested", S_OK);
			Check(Failure());
			hr = args->SetSource(this);
			TraceResult(L"publish source", hr);

		Cleanup:
			if(FAILED(hr) && E_ABORT != hr)
			{
				InterlockedCompareExchange(&m_failure, hr, S_OK);
				TraceResult(L"set document source", hr);
			}
			return hr;
		}

		IFACEMETHOD(Invoke)(ITritonPmAsyncBool* operation, INT status)
		{
			HRESULT hr = E_FAIL;
			if(PmCompleted == status)
			{
				BYTE shown = 0;
				Check(operation->GetResults(&shown));
				hr = shown ? S_OK : S_FALSE;
			}
			else if(PmCanceled == status)
			{
				hr = HRESULT_FROM_WIN32(ERROR_CANCELLED);
			}
			else
			{
				HRESULT failure = E_FAIL;
				TStackRef<ITritonPmAsyncInfo> async;
				Check(operation->QueryInterface(IID_PPV_ARGS(&async)));
				Check(async->get_ErrorCode(&failure));
				hr = FAILED(failure) ? failure : E_FAIL;
			}

		Cleanup:
			InterlockedExchange(&m_uiResult, hr);
			TraceResult(L"show print UI", hr);
			return S_OK;
		}

		IFACEMETHOD(Invoke)(ITritonPmPrintTask*, ITritonPmPrintCompletedArgs* args)
		{
			HRESULT hr;
			INT completion;
			Check(args->get_Completion(&completion));
			TraceResult(L"task completion", completion);
			// The owning apartment removes the event subscriptions during teardown.
			InterlockedExchange(&m_completion, completion);

		Cleanup:
			return hr;
		}

		IFACEMETHOD(Invoke)(ITritonPmTaskDetails* details, ITritonPmOptionChangedArgs*)
		{
			return ValidateLiveRange(details);
		}

		IFACEMETHOD(Invoke)(ITritonPmTaskDetails* details, ITritonPmInspectable*)
		{
			return ValidateLiveRange(details);
		}

		IFACEMETHOD(GetPreviewPageCollection)(TritonNativePackage* package, ITritonPmPreviewPages** result)
		{
			HRESULT hr;
			TStackRef<ITritonPmDxgiPreviewTarget> target;
			TStackRef<ITritonPmDxgiPreviewTarget> prior;
			*result = NULL;
			Check(package->GetPackageTarget(__uuidof(ITritonPmDxgiPreviewTarget), IID_PPV_ARGS(&target)));
			EnterCriticalSection(&m_lock);
			if(IsOpen())
			{
				prior.Attach(m_target.Detach());
				m_target.Set(target);
				++m_generation;
				++m_request;
				m_enteredPreview = 1;
				SetInterface(*result, static_cast<ITritonPmPreviewPages*>(this));
			}
			LeaveCriticalSection(&m_lock);
			CheckIf(!*result, E_ABORT);

		Cleanup:
			TraceResult(L"get preview collection", hr);
			return hr;
		}

		IFACEMETHOD(Paginate)(UINT32, ITritonPmInspectable* options)
		{
			HRESULT hr;
			TStackRef<ITritonPmPrintOptions> core;
			TStackRef<ITritonPmDxgiPreviewTarget> target;
			TStackRef<CTritonPaginatedDocument> layout, oldLayout;
			TStackRef<ITritonPmTaskDetails> details;
			TritonPmPageDescription description = {0};
			TritonPrintSheet sheet;
			UINT publish = 0;
			EnterCriticalSection(&m_lock);
			UINT request = ++m_request;
			target.Set(m_target);
			LeaveCriticalSection(&m_lock);
			CheckIf(!target, E_ABORT);
			Check(options->QueryInterface(IID_PPV_ARGS(&core)));
			Check(ReadSheet(core, 1, description, sheet));
			Check(Layout(sheet, &layout));
			EnterCriticalSection(&m_lock);
			bool current = request == m_request && IsOpen();
			if(current)
			{
				details.Set(m_details);
				if(!m_layout || !SameSheet(m_layout->Geometry().sheet, sheet))
				{
					oldLayout.Attach(m_layout.Detach());
					m_layout.Set(layout);
					++m_generation;
				}
				if(m_publishing != m_generation)
				{
					publish = m_publishing = m_generation;
				}
			}
			LeaveCriticalSection(&m_lock);
			// A paper preset can trigger multiple initial Paginate calls. A
			// second invalidation would discard the pending preview exchange.
			CheckIfIgnore(!publish, S_OK);
			Check(target->InvalidatePreview());
			hr = target->SetJobPageCount(0, static_cast<UINT32>(layout->Pages().Length()));
			if(SUCCEEDED(hr))
			{
				WCHAR message[108];
				if(SUCCEEDED(Formatting::TPrintF(message, ARRAYSIZE(message), NULL, L"preview %u x %u DIPs, %u pages",
					static_cast<UINT>(sheet.width), static_cast<UINT>(sheet.height), static_cast<UINT>(layout->Pages().Length()))))
				{
					TraceResult(message, hr);
				}
				if(details)
				{
					UpdateRangeError(details, options, *layout);
				}
			}

		Cleanup:
			if(FAILED(hr))
			{
				EnterCriticalSection(&m_lock);
				if(publish == m_publishing)
				{
					m_publishing = 0;
				}
				LeaveCriticalSection(&m_lock);
				TraceResult(L"paginate preview", hr);
			}
			return hr;
		}

		IFACEMETHOD(MakePage)(UINT32 page, FLOAT width, FLOAT height)
		{
			HRESULT hr;
			TStackRef<ITritonPmDxgiPreviewTarget> target;
			TStackRef<CTritonPaginatedDocument> layout;
			TStackRef<IWICBitmapSource> bitmap;
			TStackRef<ID3D11Texture2D> texture;
			TStackRef<IDXGISurface> surface;
			D3D11_TEXTURE2D_DESC desc = {0};
			D3D11_SUBRESOURCE_DATA source = {0};
			CMemoryStream pixels;
			BYTE* buffer = NULL;
			EnterCriticalSection(&m_lock);
			UINT generation = m_generation;
			target.Set(m_target);
			layout.Set(m_layout);
			LeaveCriticalSection(&m_lock);
			TraceResult(L"request preview page", page);
			if(UINT_MAX == page)
			{
				page = 1;
			}
			CheckIf(!layout || !target, E_ABORT);
			CheckIfIgnore(!page || page > static_cast<UINT32>(layout->Pages().Length()), S_OK);
			CheckIf(!(width > 0 && height > 0), E_INVALIDARG);
			const TritonPrintSheet& sheet = layout->Geometry().sheet;
			UINT dpi = static_cast<UINT>(max(96.0f, min(192.0f, 96.0f * min(width / sheet.width, height / sheet.height))));
			Check(layout->RasterizePage(page, dpi, &bitmap));
			Check(bitmap->GetSize(&desc.Width, &desc.Height));
			desc.MipLevels = 1;
			desc.ArraySize = 1;
			desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
			desc.SampleDesc.Count = 1;
			desc.Usage = D3D11_USAGE_DEFAULT;
			desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
			source.SysMemPitch = desc.Width * 4;
			UINT bytes = source.SysMemPitch * desc.Height;
			Check(pixels.WriteAdvance(&buffer, bytes));
			Check(bitmap->CopyPixels(NULL, source.SysMemPitch, bytes, buffer));
			source.pSysMem = buffer;
			Check(m_device->CreateTexture2D(&desc, &source, &texture));
			Check(texture.QueryInterface(&surface));
			EnterCriticalSection(&m_lock);
			bool current = generation == m_generation && IsOpen();
			LeaveCriticalSection(&m_lock);
			CheckIfIgnore(!current, S_OK);
			hr = target->DrawPage(page, surface, static_cast<FLOAT>(dpi), static_cast<FLOAT>(dpi));
			WCHAR message[128];
			if(SUCCEEDED(Formatting::TPrintF(message, ARRAYSIZE(message), NULL,
				L"deliver preview page %u, view %.1f x %.1f, surface %u x %u at %u dpi",
				page, width, height, desc.Width, desc.Height, dpi)))
			{
				TraceResult(message, hr);
			}

		Cleanup:
			if(FAILED(hr) && E_ABORT != hr)
			{
				TraceResult(L"draw preview page", hr);
			}
			return hr;
		}

		IFACEMETHOD(MakeDocument)(ITritonPmInspectable* options, TritonNativePackage* package)
		{
			HRESULT hr;
			TStackRef<CTritonPmDocument> keep(this);
			CheckIf(PmOpen != InterlockedCompareExchange(&m_acceptance, PmAccepted, PmOpen), E_ABORT);
			hr = SubmitDocument(options, package);
			EnterCriticalSection(&m_lock);
			InterlockedExchange(&m_acceptance, PmSubmissionFinished);
			bool disconnect = m_disconnectAfterSubmission;
			LeaveCriticalSection(&m_lock);
			if(disconnect)
			{
				DisconnectCallbacks();
			}

		Cleanup:
			return hr;
		}

	private:
		HRESULT SubmitDocument (ITritonPmInspectable* options, TritonNativePackage* package)
		{
			HRESULT hr;
			TStackRef<ITritonPmPrintOptions> core;
			TStackRef<CTritonPaginatedDocument> layout;
			TStackRef<IDXGIDevice> dxgi;
			TStackRef<IStream> ticket;
			CTritonPrintPackageWriter writer;
			TArray<TritonPrintRange> ranges;
			TritonPmPageDescription description = {0};
			TritonPrintSheet sheet;
			UINT selected = 0;
			Check(options->QueryInterface(IID_PPV_ARGS(&core)));
			Check(ReadSheet(core, 1, description, sheet));
			Check(Layout(sheet, &layout));
			Check(ReadRanges(options, *layout, ranges));
			Check(CaptureTicket(options, description, sheet, &ticket));
			for(sysint i = 0; i < ranges.Length(); i++)
			{
				selected += ranges[i].last - ranges[i].first + 1;
			}
			// Validate every output slot before handing a page to Windows.
			for(UINT slot = 2; slot <= selected; slot++)
			{
				TritonPmPageDescription other = {0};
				TritonPrintSheet otherSheet;
				Check(ReadSheet(core, slot, other, otherSheet));
				CheckIf(!SameSheet(sheet, otherSheet) || description.dpiX != other.dpiX || description.dpiY != other.dpiY, unsupported);
			}
			Check(m_device.QueryInterface(&dxgi));
			Check(writer.Open(dxgi, package));
			for(sysint i = 0; i < ranges.Length(); i++)
			{
				for(UINT page = ranges[i].first; page <= ranges[i].last; page++)
				{
					LARGE_INTEGER zero = {0};
					Check(ticket->Seek(zero, STREAM_SEEK_SET, NULL));
					Check(writer.AddPage(*layout, page, ticket));
				}
			}
			hr = writer.Close();

		Cleanup:
			if(FAILED(hr))
			{
				InterlockedCompareExchange(&m_failure, hr, S_OK);
				package->Cancel();
			}
			TraceResult(L"submit document", hr);
			return hr;
		}
	};
}


class CTritonPrintManagerSession
{
	TStackRef<CTritonPmDocument> m_document;
	TStackRef<ITritonPmAsyncBool> m_operation;
	TStackRef<ITritonPmPrintManager> m_manager;
	RoUninitializeProc m_uninitialize;
	TritonPmEventToken m_requestedToken;
	bool m_subscribed;
	bool m_shown;

public:
	CTritonPrintManagerSession () :
		m_uninitialize(NULL), m_requestedToken(0), m_subscribed(false), m_shown(false)
	{
	}

	~CTritonPrintManagerSession ()
	{
		if(m_document)
		{
			m_document->Detach();
		}
		if(m_subscribed)
		{
			m_manager->remove_PrintTaskRequested(m_requestedToken);
		}
		if(m_operation)
		{
			TStackRef<ITritonPmAsyncInfo> async;
			if(SUCCEEDED(m_operation.QueryInterface(&async)))
			{
				INT status;
				if(SUCCEEDED(async->get_Status(&status)))
				{
					HRESULT hr = S_OK;
					if(PmStarted == status && !m_document->Accepted())
					{
						async->Cancel();
						hr = async->get_Status(&status);
					}
					if(SUCCEEDED(hr) && PmStarted != status)
					{
						async->Close();
					}
				}
			}
		}
		m_operation.Release();
		m_manager.Release();
		if(m_document)
		{
			HANDLE released = m_subscribed ? m_document->DisconnectWhenIdle() : NULL;
			ULONG refs = m_document.Detach()->Release();
			if(released)
			{
				if(refs)
				{
					// COM defers disconnection for a call that is still returning.
					DWORD index;
					HRESULT hr = CoWaitForMultipleHandles(0, callbackDrainTimeout, 1, &released, &index);
					if(FAILED(hr))
					{
						TraceResult(L"drain retired print callbacks", hr);
					}
				}
				CloseHandle(released);
			}
		}
		if(m_uninitialize)
		{
			m_uninitialize();
		}
	}

	HRESULT Open (HWND owner, CTritonPrintSnapshot* snapshot, const TritonPrintSheet& sheet, BSTR title, const FLOAT* margins)
	{
		HRESULT hr;
		PmRuntime runtime = {0};
		RoInitializeProc initialize;
		RoUninitializeProc uninitialize;
		TStackRef<ITritonPmSupport> support;
		TStackRef<ITritonPmPrintManagerInterop> interop;
		BYTE supported = 0;
		DWORD process = 0;
		HMODULE combase = GetModuleHandleW(L"combase.dll");
		CheckIf(!IsWindowVisible(owner) || !IsWindowEnabled(owner) ||
			GetWindowThreadProcessId(owner, &process) != GetCurrentThreadId() || process != GetCurrentProcessId(), unsupported);
		// The desktop broker can leave the async request pending without
		// delivering a task or showing a picker to a high-integrity caller.
		CheckIf(IsElevatedProcess(), unsupported);
		CheckIfGetLastError(!combase);
		Check(TGetFunction(combase, "RoInitialize", &initialize));
		Check(TGetFunction(combase, "RoUninitialize", &uninitialize));
		Check(TGetFunction(combase, "RoGetActivationFactory", &runtime.factory));
		Check(TGetFunction(combase, "RoActivateInstance", &runtime.activate));
		Check(TGetFunction(combase, "WindowsCreateString", &runtime.createString));
		Check(TGetFunction(combase, "WindowsDeleteString", &runtime.deleteString));
		Check(initialize(0)); // RO_INIT_SINGLETHREADED
		m_uninitialize = uninitialize;
		Check(runtime.Factory(SLP(managerClass), IID_PPV_ARGS(&support)));
		Check(support->IsSupported(&supported));
		CheckIf(!supported, unsupported);
		Check(runtime.Factory(SLP(managerClass), IID_PPV_ARGS(&interop)));
		Check(interop->GetForWindow(owner, IID_PPV_ARGS(&m_manager)));
		m_document.Attach(__new CTritonPmDocument(snapshot));
		CheckAlloc(m_document);
		Check(m_document->Initialize(runtime, title, margins, sheet));
		Check(m_manager->add_PrintTaskRequested(m_document, &m_requestedToken));
		m_subscribed = true;
		Check(interop->ShowPrintUIForWindowAsync(owner, IID_PPV_ARGS(&m_operation)));
		// Query the operation after launch. If it cannot be monitored, Windows
		// may already own the interaction and it is unsafe to open a second UI.
		hr = m_operation->put_Completed(m_document);
		if(FAILED(hr))
		{
			m_shown = true;
			TraceResult(L"query interaction status", hr);
			hr = S_OK;
		}

	Cleanup:
		TraceResult(L"start interaction", hr);
		return hr;
	}

	HRESULT Poll (bool& fallback)
	{
		HRESULT hr = E_PENDING;
		LONG completion = m_document->Completion();
		HRESULT failure = m_document->Failure();
		fallback = false;
		if(!m_shown)
		{
			HRESULT launch = m_document->UIResult();
			if(E_PENDING == launch)
			{
				hr = E_PENDING;
				goto Cleanup;
			}
			if(S_OK == launch)
			{
				m_shown = true;
			}
			else
			{
				completion = m_document->Completion();
				// GetResults(false) includes a user-declined interaction on
				// some hosts. Fall back only on a definite startup error.
				fallback = FAILED(launch) && HRESULT_FROM_WIN32(ERROR_CANCELLED) != launch && E_ABORT != launch &&
					m_document->TryFallback();
				TraceResult(fallback ? L"use common print dialog" : L"interaction ended", launch);
				hr = fallback ? launch : S_FALSE;
				goto Cleanup;
			}
		}
		if(PmSubmitted == completion)
		{
			hr = failure;
		}
		else if(FAILED(failure) && (completion >= 0 || !m_document->Accepted()))
		{
			hr = failure;
		}
		else if(PmFailed == completion)
		{
			hr = E_FAIL;
		}
		else if(PmAbandoned == completion || PmTaskCanceled == completion)
		{
			hr = S_FALSE;
		}

	Cleanup:
		return hr;
	}
};

HRESULT OpenTritonPrintManager (HWND owner, CTritonPrintSnapshot* snapshot, const TritonPrintSheet& initialSheet,
	BSTR name, const FLOAT* margins, CTritonPrintManagerSession** result)
{
	HRESULT hr;
	CTritonPrintManagerSession* session = __new CTritonPrintManagerSession;
	CheckAlloc(session);
	Check(session->Open(owner, snapshot, initialSheet, name, margins));
	*result = session;
	session = NULL;

Cleanup:
	__delete session;
	return hr;
}

HRESULT PollTritonPrintManager (CTritonPrintManagerSession* session, bool& fallback)
{
	return session->Poll(fallback);
}

VOID CloseTritonPrintManager (CTritonPrintManagerSession* session)
{
	__delete session;
}

