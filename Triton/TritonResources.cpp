#include <windows.h>
#include <shlwapi.h>
#include "Library\Core\CoreDefs.h"
#include "TritonResources.h"
#include "TritonSvg.h"

static const UINT c_maxDocumentRequests = 96;
static const ULONG c_maxResourceBytes = 8 * 1024 * 1024;
static const ULONG c_maxAutomaticImageBytes = 16 * 1024 * 1024;
static const ULONG c_maxDocumentResourceBytes = 32 * 1024 * 1024;
// Cached raster images use 32 bits per pixel, allowing 128 MiB per document.
static const ULONG c_maxImagePixels = 32 * 1024 * 1024;
static const DWORD c_resourceDeadline = 10000;

TritonResource::TritonResource () :
	status(E_PENDING),
	width(0),
	height(0),
	reservedBytes(0),
	expectedBytes(0),
	imageFailure(NoFailure),
	fImageRequest(false),
	fDecodedImage(false),
	fFetching(false)
{
	type[0] = L'\0';
}

TritonResource::~TritonResource ()
{
	if(srLoad)
	{
		srLoad->Cancel();
	}
}

CTritonResources::CTritonResources () :
	m_pGeneration(NULL),
	m_generation(0),
	m_epoch(0),
	m_start(GetTickCount()),
	m_bytes(0),
	m_reservedBytes(0),
	m_pixels(0),
	m_fNetwork(false),
	m_fExternalResources(false),
	m_fFinished(false),
	m_printDataBudget(0),
	m_printPixelBudget(c_maxImagePixels),
	m_fPrintCopy(false),
	m_retryImage(NULL),
	m_previousStart(0)
{
}

CTritonResources::~CTritonResources ()
{
	for(sysint i = 0; i < m_aResources.Length(); i++)
	{
		__delete m_aResources[i];
	}
}

HRESULT CTritonResources::Initialize (PCWSTR origin, bool fNetwork,
	const ULONG_PTR* pGeneration, ULONG_PTR generation, bool fExternalResources, CTritonLanguages* languages)
{
	m_origin.Attach(SysAllocString(origin));
	m_languages.Set(languages);
	m_fNetwork = fNetwork;
	m_fExternalResources = fExternalResources;
	m_pGeneration = pGeneration;
	m_generation = generation;
	return m_origin ? S_OK : E_OUTOFMEMORY;
}

HRESULT CTritonResources::GetLanguages (CTritonLanguages** result)
{
	HRESULT hr;
	// A local document needs no profile lookup until its first authorized
	// HTTP resource or script startup. Activation can reenter the owner STA.
	if(!m_languages)
	{
		TStackRef<CTritonLanguages> snapshot;
		Check(CTritonLanguages::Capture(&snapshot));
		if(!m_languages)
		{
			m_languages.Attach(snapshot.Detach());
		}
	}
	hr = m_languages.CopyTo(result);

Cleanup:
	return hr;
}

bool CTritonResources::IsCurrent (ULONG_PTR epoch) const
{
	return !m_fFinished && m_epoch == epoch && (!m_pGeneration || *m_pGeneration == m_generation);
}

HRESULT CTritonResources::Open (TritonResource& item, ULONG_PTR epoch)
{
	HRESULT hr;
	TStackRef<CTritonUrlLoad> load;
	TStackRef<CTritonLanguages> languages;
	bool fHttp = IsTritonHttpUrl(item.url);

	if(TStrMatchLeftIChecked(static_cast<BSTR>(item.url), SLP(L"data:")))
	{
		hr = ReadTritonDataUrl(item.url, item.body, item.type, ARRAYSIZE(item.type), item.reservedBytes);
		goto Cleanup;
	}

	// Only the host-approved document origin can admit a custom namespace.
	// An authored BASE or the Show Images policy cannot grant another namespace.
	if(fHttp)
	{
		CheckIf(!m_fExternalResources && (!m_fNetwork || !IsTritonSameOrigin(m_origin, item.url)), E_ACCESSDENIED);
		Check(GetLanguages(&languages));
		CheckIfIgnore(!IsCurrent(epoch), E_ABORT);
	}
	else
	{
		CheckIf(!HasSameTritonCustomScheme(m_origin, item.url), E_ACCESSDENIED);
	}

	load.Attach(__new CTritonUrlLoad(languages));
	CheckAlloc(load);
	hr = load->Start(item.url, fHttp, !fHttp || !m_fExternalResources, NULL, NULL, item.reservedBytes);
	if(HRESULT_FROM_WIN32(ERROR_BUSY) == hr)
	{
		hr = E_PENDING;
		goto Cleanup;
	}
	// URLMON can report an oversize stream synchronously during BindToStorage.
	if(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) == hr)
	{
		LONG expected;
		load->GetProgress(&expected);
		item.expectedBytes = static_cast<ULONG>(expected);
	}
	Check(hr);
	CheckIfIgnore(!IsCurrent(epoch), E_ABORT);
	item.srLoad.Attach(load.Detach());
	hr = fHttp ? E_PENDING : Read(item, epoch);

Cleanup:
	if(load)
		load->Cancel();
	return hr;
}

HRESULT CTritonResources::Read (TritonResource& item, ULONG_PTR epoch)
{
	HRESULT hr = E_PENDING;
	CheckIfIgnore(!IsCurrent(epoch), E_ABORT);
	CheckIf(GetTickCount() - m_start >= c_resourceDeadline, HRESULT_FROM_WIN32(ERROR_TIMEOUT));
	if(item.srLoad && item.srLoad->IsReady())
	{
		hr = item.srLoad->GetResource(item.body, &item.finalUrl, item.type, ARRAYSIZE(item.type));
		if(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) == hr)
		{
			LONG expected;
			item.srLoad->GetProgress(&expected);
			item.expectedBytes = static_cast<ULONG>(expected);
		}
	}

Cleanup:
	return hr;
}

VOID CTritonResources::EndTransfer (TritonResource& item, HRESULT status)
{
	TStackRef<CTritonUrlLoad> load;
	load.Attach(item.srLoad.Detach());
	if(S_OK == status)
	{
		Assert(item.body.DataRemaining() <= item.reservedBytes);
		m_bytes += item.body.DataRemaining();
	}
	else
	{
		CMemoryStream empty;
		item.body.Swap(empty);
		item.finalUrl.Clear();
		item.type[0] = L'\0';
	}
	m_reservedBytes -= item.reservedBytes;
	item.reservedBytes = 0;
	item.status = status;
	if(load)
	{
		load->Cancel();
	}
}

HRESULT CTritonResources::CaptureForPrint (SIZE_T& allowance, CTritonResources** result) const
{
	HRESULT hr;
	TStackRef<CTritonResources> copy;
	TritonResource* entry = NULL;
	copy.Attach(__new CTritonResources);
	CheckAlloc(copy);
	for(sysint i = 0; i < m_aResources.Length(); i++)
	{
		const TritonResource& source = *m_aResources[i];
		if(S_OK != source.status)
		{
			continue;
		}
		ULONG size = source.body.DataRemaining();
		SIZE_T cost = sizeof(TritonResource) + size +
			(sizeof(WCHAR) * (SysStringLen(source.url) + SysStringLen(source.finalUrl) + 2));
		CheckIf(cost > allowance, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
		entry = __new TritonResource;
		CheckAlloc(entry);
		entry->url.Attach(SysAllocStringLen(source.url, SysStringLen(source.url)));
		CheckAlloc(entry->url);
		if(source.finalUrl)
		{
			entry->finalUrl.Attach(SysAllocStringLen(source.finalUrl, SysStringLen(source.finalUrl)));
			CheckAlloc(entry->finalUrl);
		}
		CopyMemory(entry->type, source.type, sizeof(entry->type));
		ULONG written;
		Check(entry->body.Write(source.body.GetReadPtr(), size, &written));
		entry->fImageRequest = source.fImageRequest;
		entry->status = S_OK;
		Check(copy->m_aResources.Append(entry));
		entry = NULL;
		allowance -= cost;
	}
	copy->Finish();
	copy->m_fPrintCopy = true;
	for(sysint i = 0; i < copy->m_aResources.Length(); i++)
	{
		copy->m_bytes += copy->m_aResources[i]->body.DataRemaining();
	}
	*result = copy.Detach();
	hr = S_OK;

Cleanup:
	__delete entry;
	return hr;
}

VOID CTritonResources::SetPrintDataBudget (ULONG budget)
{
	m_printDataBudget = budget;
}

ULONG CTritonResources::PrintDataBudget () const
{
	return m_printDataBudget;
}

VOID CTritonResources::SetPrintPixelBudget (ULONG budget)
{
	m_printPixelBudget = min(budget, c_maxImagePixels);
}

ULONG CTritonResources::DecodedPixels () const
{
	return m_pixels;
}

HRESULT CTritonResources::Fetch (PCSTR utf8Url, PCWSTR base, sysint* pIndex, bool localOnly, bool imageRequest)
{
	HRESULT hr;
	WCHAR url[4096];
	WCHAR combined[4096];
	DWORD length = ARRAYSIZE(combined);
	CStackBSTR embedded;
	PCWSTR resolved = combined;
	const ULONG automatic = imageRequest ? c_maxAutomaticImageBytes : c_maxResourceBytes;
	TritonResource* pNew = NULL;
	TritonResource* pItem = NULL;
	ULONG_PTR epoch = m_epoch;
	*pIndex = -1;
	CheckIfIgnore(m_pGeneration && *m_pGeneration != m_generation, E_ABORT);
	CheckIfIgnore(!utf8Url || !*utf8Url, S_FALSE);
	if(TStrMatchLeftIChecked(utf8Url, SLP("data:")))
	{
		INT count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8Url, -1, NULL, 0);
		CheckIfIgnore(!count || static_cast<ULONG>(count) > 3 * automatic, S_FALSE);
		embedded.Attach(SysAllocStringLen(NULL, count - 1));
		CheckAlloc(embedded);
		CheckIfIgnore(!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8Url, -1, embedded, count), S_FALSE);
		resolved = embedded;
	}
	else
	{
		CheckIfIgnore(!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8Url, -1, url, ARRAYSIZE(url)), S_FALSE);
		if(TStrStr(url, L"://"))
		{
			resolved = url;
		}
		else
		{
			CheckIfIgnore(!base || !*base || FAILED(UrlCombineW(base, url, combined, &length, URL_DONT_ESCAPE_EXTRA_INFO)), S_FALSE);
		}
	}
	CheckIfIgnore(localOnly && IsTritonHttpUrl(resolved), S_FALSE);
	for(sysint i = 0; i < m_aResources.Length(); i++)
	{
		// Keep small, successful bodies reusable (including print snapshots).
		// Larger images and rejected requests belong to their own allowance.
		const TritonResource& cached = *m_aResources[i];
		const bool shared = S_OK == cached.status && cached.body.DataRemaining() <= c_maxResourceBytes;
		if((shared || imageRequest == cached.fImageRequest) &&
			CSTR_EQUAL == CompareStringOrdinal(resolved, -1, cached.url, -1, FALSE))
		{
			pItem = m_aResources[i];
			*pIndex = i;
			break;
		}
	}
	if(!pItem)
	{
		if(m_fFinished && m_printDataBudget && embedded && m_aResources.Length() < c_maxDocumentRequests)
		{
			pNew = __new TritonResource;
			CheckAlloc(pNew);
			pNew->fImageRequest = imageRequest;
			pNew->url.Attach(embedded.Detach());
			const ULONG limit = min(automatic, min(c_maxDocumentResourceBytes - m_bytes, m_printDataBudget));
			CheckIfIgnore(!limit, S_FALSE);
			hr = ReadTritonDataUrl(pNew->url, pNew->body, pNew->type, ARRAYSIZE(pNew->type), limit);
			if(E_OUTOFMEMORY != hr)
			{
				pNew->status = S_OK == hr ? S_OK : S_FALSE;
				Check(m_aResources.Append(pNew));
				*pIndex = m_aResources.Length() - 1;
				pItem = pNew;
				pNew = NULL;
				m_bytes += pItem->body.DataRemaining();
				m_printDataBudget -= pItem->body.DataRemaining();
				hr = pItem->status;
			}
			goto Cleanup;
		}
		CheckIfIgnore(m_fFinished || m_retryImage || m_aResources.Length() >= c_maxDocumentRequests || GetTickCount() - m_start >= c_resourceDeadline, S_FALSE);
		pNew = __new TritonResource;
		CheckAlloc(pNew);
		pNew->fImageRequest = imageRequest;
		pNew->url.Attach(embedded ? embedded.Detach() : SysAllocString(resolved));
		CheckAlloc(pNew->url);
		Check(m_aResources.Append(pNew));
		*pIndex = m_aResources.Length() - 1;
		pItem = pNew;
		pNew = NULL;
	}
	if(E_PENDING != pItem->status)
	{
		hr = pItem->status;
		goto Cleanup;
	}
	CheckIfIgnore(m_fFinished || (m_retryImage && m_retryImage != pItem), S_FALSE);
	CheckIfIgnore(pItem->fFetching, E_PENDING);
	pItem->fFetching = true;
	if(GetTickCount() - m_start >= c_resourceDeadline)
	{
		hr = S_FALSE;
	}
	else if(pItem->reservedBytes)
	{
		hr = Read(*pItem, epoch);
	}
	else
	{
		const ULONG remaining = c_maxDocumentResourceBytes - m_bytes;
		const ULONG limit = m_retryImage == pItem ? remaining : min(automatic, remaining);
		if(limit > remaining - m_reservedBytes)
		{
			// A pending transfer owns the allowance. Retry when its actual byte count is known.
			hr = E_PENDING;
		}
		else if(limit)
		{
			pItem->reservedBytes = limit;
			m_reservedBytes += limit;
			hr = Open(*pItem, epoch);
		}
		else
		{
			hr = HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
		}
	}
	pItem->fFetching = false;
	if(!IsCurrent(epoch))
	{
		EndTransfer(*pItem, TritonResource::AutomaticLimit == pItem->imageFailure ? S_FALSE : E_PENDING);
		hr = E_ABORT;
	}
	else if(E_PENDING != hr)
	{
		if(imageRequest)
		{
			pItem->imageFailure = TritonResource::NoFailure;
			if(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) == hr)
			{
				const ULONG available = c_maxDocumentResourceBytes - m_bytes;
				if(pItem->expectedBytes > c_maxDocumentResourceBytes ||
					(m_retryImage == pItem && available == c_maxDocumentResourceBytes))
				{
					pItem->imageFailure = TritonResource::FileLimit;
				}
				else if(m_retryImage == pItem || available <= automatic || pItem->expectedBytes > available)
				{
					pItem->imageFailure = TritonResource::DocumentLimit;
				}
				else
				{
					pItem->imageFailure = TritonResource::AutomaticLimit;
				}
			}
		}
		if(FAILED(hr) && E_OUTOFMEMORY != hr && E_ABORT != hr)
		{
			hr = S_FALSE;
		}
		EndTransfer(*pItem, hr);
		if(!IsCurrent(epoch))
		{
			hr = E_ABORT;
		}
	}
	else if(!pItem->srLoad)
	{
		EndTransfer(*pItem, E_PENDING);
	}

Cleanup:
	SafeDelete(pNew);
	return hr;
}

HRESULT CTritonResources::DecodeImage (TritonResource& item)
{
	HRESULT hr;
	TStackRef<IWICStream> srStream;
	TStackRef<IWICBitmapDecoder> srDecoder;
	TStackRef<IWICBitmapFrameDecode> srFrame;
	TStackRef<IWICFormatConverter> srConverter;
	TStackRef<IWICBitmap> srBitmap;
	UINT width;
	UINT height;
	if(!m_srWic)
	{
		Check(CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&m_srWic)));
	}
	Check(m_srWic->CreateStream(&srStream));
	// WIC's read stream accepts a mutable pointer but does not own or change the encoded bytes.
	Check(srStream->InitializeFromMemory(const_cast<BYTE*>(item.body.TGetReadPtr<BYTE>()), item.body.DataRemaining()));
	Check(m_srWic->CreateDecoderFromStream(srStream, NULL, WICDecodeMetadataCacheOnDemand, &srDecoder));
	Check(srDecoder->GetFrame(0, &srFrame));
	Check(srFrame->GetSize(&width, &height));
	CheckIfIgnore(!width || !height, S_FALSE);
	if(width > 8192 || height > 8192)
	{
		item.imageFailure = TritonResource::DimensionLimit;
		hr = S_FALSE;
		goto Cleanup;
	}
	if(width * height > m_printPixelBudget - m_pixels)
	{
		item.imageFailure = TritonResource::PixelLimit;
		hr = m_fPrintCopy ? HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA) : S_FALSE;
		goto Cleanup;
	}
	Check(m_srWic->CreateFormatConverter(&srConverter));
	Check(srConverter->Initialize(srFrame, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, NULL,
		0.0, WICBitmapPaletteTypeCustom));
	Check(m_srWic->CreateBitmapFromSource(srConverter, WICBitmapCacheOnLoad, &srBitmap));
	item.srImage.Set(srBitmap);
	item.width = width;
	item.height = height;
	m_pixels += width * height;

Cleanup:
	return hr;
}

HRESULT CTritonResources::Image (PCSTR utf8Url, PCWSTR base, sysint* pIndex, bool placeholder)
{
	HRESULT hr;
	Check(Fetch(utf8Url, base, pIndex, false, true));
	CheckIfIgnore(S_FALSE == hr, S_FALSE);
	TritonResource& item = *m_aResources[*pIndex];
	if(!item.fDecodedImage)
	{
		PCWSTR type = item.type;
		bool fSvg = 0 != TStrMatchLeftIChecked(type, SLP(L"image/svg+xml"));
		if(!fSvg && item.body.DataRemaining())
		{
			hr = DecodeImage(item);
			CheckIf(E_OUTOFMEMORY == hr || HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA) == hr, hr);
		}
		if(!item.srImage && TritonResource::NoFailure == item.imageFailure && item.body.DataRemaining())
		{
			Check(CTritonSvg::FromXml(item.body.TGetReadPtr<BYTE>(), item.body.DataRemaining(), &item.srSvg));
			if(item.srSvg)
			{
				item.width = item.srSvg->Width();
				item.height = item.srSvg->Height();
			}
		}
		item.fDecodedImage = true;
	}
	hr = item.srImage || item.srSvg ? S_OK : S_FALSE;

Cleanup:
	// Only an HTML image gets a layout box. CSS, SVG and print callers still
	// see a missing image, never a successful fetch or a synthetic bitmap.
	if(S_FALSE == hr && placeholder && *pIndex >= 0 && !m_fPrintCopy)
	{
		TritonResource& failed = *m_aResources[*pIndex];
		if(TritonResource::NoFailure != failed.imageFailure)
		{
			failed.width = 264;
			failed.height = 64;
			hr = S_OK;
		}
	}
	if(S_OK != hr)
	{
		*pIndex = -1;
	}
	return hr;
}

TritonResource::ImageFailure CTritonResources::ImageFailure (sysint index) const
{
	const TritonResource& item = Get(index);
	if(TritonResource::AutomaticLimit == item.imageFailure)
	{
		const ULONG remaining = c_maxDocumentResourceBytes - m_bytes;
		if(remaining <= c_maxAutomaticImageBytes || item.expectedBytes > remaining)
		{
			return TritonResource::DocumentLimit;
		}
		if(m_pixels == m_printPixelBudget)
		{
			return TritonResource::PixelLimit;
		}
	}
	return item.imageFailure;
}

bool CTritonResources::BeginImageRetry (sysint index)
{
	if(!m_fFinished || m_fPrintCopy || m_retryImage || index < 0 || index >= m_aResources.Length())
	{
		return false;
	}
	TritonResource* item = m_aResources[index];
	if(TritonResource::AutomaticLimit != ImageFailure(index) || S_FALSE != item->status)
	{
		return false;
	}
	m_retryImage = item;
	m_previousStart = m_start;
	item->status = E_PENDING;
	return true;
}

const TritonResource& CTritonResources::Get (sysint index) const
{
	return *m_aResources[index];
}

bool CTritonResources::ReadyToRetry () const
{
	if(GetTickCount() - m_start >= c_resourceDeadline)
	{
		return true;
	}
	for(sysint i = 0; i < m_aResources.Length(); i++)
	{
		TritonResource& item = *m_aResources[i];
		if(item.srLoad && !item.srLoad->IsReady())
		{
			return false;
		}
	}
	return true;
}

// Additional, caller-owned responses may use only the remaining document
// allowance. They never join the image/style cache or restart its deadline.
bool CTritonResources::CheckResponseBudget (UINT additionalRequests, UINT additionalBytes, UINT* available) const
{
	if(!m_fFinished || m_fPrintCopy || GetTickCount() - m_start >= c_resourceDeadline ||
		additionalRequests > c_maxDocumentRequests || static_cast<UINT>(m_aResources.Length()) > c_maxDocumentRequests - additionalRequests ||
		m_bytes > c_maxDocumentResourceBytes || additionalBytes > c_maxDocumentResourceBytes - m_bytes)
	{
		return false;
	}
	if(available)
	{
		*available = min(c_maxResourceBytes, c_maxDocumentResourceBytes - m_bytes - additionalBytes);
	}
	return true;
}

VOID CTritonResources::Finish ()
{
	TStackRef<IWICImagingFactory> wic;
	wic.Attach(m_srWic.Detach());
	// Detach the exception before cancellation can call back into the host.
	// Never extend other callers' original resource deadline.
	TritonResource* retry = m_retryImage;
	if(retry)
	{
		m_retryImage = NULL;
		m_start = m_previousStart;
	}
	m_pGeneration = NULL;
	m_fFinished = true;
	ULONG_PTR epoch = ++m_epoch;
	for(sysint i = 0; i < m_aResources.Length() && m_epoch == epoch; i++)
	{
		TritonResource& item = *m_aResources[i];
		if(E_PENDING == item.status && !item.fFetching && (item.reservedBytes || retry == &item))
		{
			EndTransfer(item, retry == &item ? S_FALSE : E_PENDING);
		}
	}
}

VOID CTritonResources::Resume (const ULONG_PTR* current, ULONG_PTR generation)
{
	m_pGeneration = current;
	m_generation = generation;
	m_start = GetTickCount();
	m_fFinished = false;
	++m_epoch;
}
