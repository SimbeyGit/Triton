#pragma once

#include <wincodec.h>
#include "Library\Core\Array.h"

#include "TritonUrlLoad.h"

class CTritonSvg;

struct TritonResource
{
	enum ImageFailure
	{
		NoFailure, AutomaticLimit, FileLimit, DocumentLimit, DimensionLimit, PixelLimit
	};


	CStackBSTR url;
	CStackBSTR finalUrl;
	CMemoryStream body;
	TStackRef<CTritonUrlLoad> srLoad;
	TStackRef<IWICBitmapSource> srImage;
	TStackRef<CTritonSvg> srSvg;
	HRESULT status;
	WCHAR type[256];
	UINT width;
	UINT height;
	ULONG reservedBytes;
	ULONG expectedBytes;
	ImageFailure imageFailure;
	bool fImageRequest;
	bool fDecodedImage;
	bool fFetching;

	TritonResource ();
	~TritonResource ();
};

class CTritonResources : public CBaseUnknown
{
	TArray<TritonResource*> m_aResources;
	TStackRef<IWICImagingFactory> m_srWic;
	TStackRef<CTritonLanguages> m_languages;
	CStackBSTR m_origin;
	const ULONG_PTR* m_pGeneration;
	ULONG_PTR m_generation;
	ULONG_PTR m_epoch;
	DWORD m_start;
	ULONG m_bytes;
	ULONG m_reservedBytes;
	ULONG m_pixels;
	bool m_fNetwork;
	bool m_fExternalResources;
	bool m_fFinished;
	ULONG m_printDataBudget;
	ULONG m_printPixelBudget;
	bool m_fPrintCopy;
	TritonResource* m_retryImage;
	DWORD m_previousStart;

	bool IsCurrent (ULONG_PTR epoch) const;
	HRESULT Open (TritonResource& item, ULONG_PTR epoch);
	HRESULT Read (TritonResource& item, ULONG_PTR epoch);
	VOID EndTransfer (TritonResource& item, HRESULT status);
	HRESULT DecodeImage (TritonResource& item);

public:
	CTritonResources ();
	virtual ~CTritonResources ();

	virtual HRESULT VirtualQueryInterface (REFIID, PVOID* ppvObject)
	{
		*ppvObject = NULL;
		return E_NOINTERFACE;
	}

	HRESULT Initialize (PCWSTR origin, bool fNetwork,
		const ULONG_PTR* pGeneration, ULONG_PTR generation, bool fExternalResources = false, CTritonLanguages* languages = NULL);
	HRESULT GetLanguages (CTritonLanguages** result);
	HRESULT Fetch (PCSTR utf8Url, PCWSTR base, sysint* pIndex, bool localOnly = false, bool imageRequest = false);
	HRESULT Image (PCSTR utf8Url, PCWSTR base, sysint* pIndex, bool placeholder = false);
	TritonResource::ImageFailure ImageFailure (sysint index) const;
	bool BeginImageRetry (sysint index);
	bool RetryingImage () const
	{
		return NULL != m_retryImage;
	}
	const TritonResource& Get (sysint index) const;
	HRESULT CaptureForPrint (SIZE_T& allowance, CTritonResources** result) const;
	VOID SetPrintDataBudget (ULONG budget);
	ULONG PrintDataBudget () const;
	VOID SetPrintPixelBudget (ULONG budget);
	ULONG DecodedPixels () const;
	bool CheckResponseBudget (UINT additionalRequests, UINT additionalBytes, UINT* available = NULL) const;
	bool ReadyToRetry () const;
	VOID Resume (const ULONG_PTR* current, ULONG_PTR generation);
	VOID Finish ();
	bool Finished () const
	{
		return m_fFinished;
	}
};

HRESULT ReadTritonDataUrl (BSTR bstrUrl, CMemoryStream& body, PWSTR pwzType, UINT cchType, ULONG limit = TRITON_MAX_INPUT_BYTES);
