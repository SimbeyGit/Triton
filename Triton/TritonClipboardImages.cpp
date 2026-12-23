#include <windows.h>
#include <ole2.h>
#include <strsafe.h>
#include "Library\Core\CoreDefs.h"
#include "Library\Core\ISeekableStream.h"
#include "Library\Core\StringCore.h"
#include "Library\Util\Formatting.h"
#include "Library\ActiveX\DLLServer.h"
#include "TritonControl.h"
#include "TritonTransfer.h"
#include "../Published/TritonHost.h"

class CTritonImageStream : public CBaseUnknown, public ISeekableStream
{
	TStackRef<IStream> m_stream;

public:
	explicit CTritonImageStream (IStream* stream) : m_stream(stream)
	{
		DLLAddRef();
	}

	~CTritonImageStream ()
	{
		m_stream.Release();
		DLLRelease();
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ISeekableStream)
		UNK_INTERFACE_PATH(ISequentialStream, ISeekableStream)
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHODIMP Read (PVOID data, ULONG size, ULONG* read)
	{
		return m_stream->Read(data, size, read);
	}

	IFACEMETHODIMP Write (const VOID*, ULONG, ULONG* written)
	{
		if(written)
		{
			*written = 0;
		}
		return STG_E_ACCESSDENIED;
	}

	IFACEMETHODIMP Seek (LARGE_INTEGER move, DWORD origin, ULARGE_INTEGER* result)
	{
		return m_stream->Seek(move, origin, result);
	}

	IFACEMETHODIMP Stat (STATSTG* stat, DWORD flags)
	{
		HRESULT hr = m_stream->Stat(stat, flags);
		if(SUCCEEDED(hr))
		{
			stat->grfMode = STGM_READ;
		}
		return hr;
	}

	IFACEMETHODIMP Duplicate (ISeekableStream** result)
	{
		HRESULT hr;
		TStackRef<IStream> copy;
		CheckIf(!result, E_POINTER);
		*result = NULL;
		Check(m_stream->Clone(&copy));
		*result = __new CTritonImageStream(copy);
		CheckAlloc(*result);

	Cleanup:
		return hr;
	}
};

class CTritonClipboardImages : public CBaseUnknown, public IInternetProtocolHandler
{
private:
	struct Image
	{
		IStream* stream;
		ULONG bytes;
	};
	TArray<Image> m_images;
	ULONG m_bytes;
	CStackBSTR m_prefix;

public:
	CTritonClipboardImages () : m_bytes(0)
	{
		DLLAddRef();
	}

	~CTritonClipboardImages ()
	{
		for(sysint i = 0; i < m_images.Length(); i++)
		{
			m_images[i].stream->Release();
		}
		DLLRelease();
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(IInternetProtocolHandler)
		*ppvObj = NULL;
	END_UNK_MAP

	HRESULT SetAuthority (PCWSTR scheme, PCWSTR authority)
	{
		HRESULT hr;
		WCHAR prefix[96];
		INT cchPrefix;
		Check(Formatting::TPrintF(prefix, ARRAYSIZE(prefix), &cchPrefix, L"%s://%s/", scheme, authority));
		m_prefix.Attach(SysAllocStringLen(prefix, cchPrefix));
		CheckAlloc(m_prefix);

	Cleanup:
		return hr;
	}

	HRESULT Add (const CMemoryStream& png, BSTR* url)
	{
		HRESULT hr;
		const ULONG size = png.DataRemaining();
		TStackRef<IStream> bytes;
		CStackBSTR address;
		WCHAR text[128];
		INT cchText;
		ULONG written;
		LARGE_INTEGER beginning = {0};
		Image item;
		CheckIf(!size || size > 48 * 1024 * 1024 - m_bytes || m_images.Length() >= 128, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		Check(Formatting::TPrintF(text, ARRAYSIZE(text), &cchText, L"%s%u.png",
			static_cast<BSTR>(m_prefix), static_cast<UINT>(m_images.Length())));
		address.Attach(SysAllocStringLen(text, cchText));
		CheckAlloc(address);
		Check(CreateStreamOnHGlobal(NULL, TRUE, &bytes));
		Check(bytes->Write(png.GetReadPtr(), size, &written));
		CheckIf(written != size, STG_E_WRITEFAULT);
		Check(bytes->Seek(beginning, STREAM_SEEK_SET, NULL));
		item.stream = bytes;
		item.bytes = size;
		Check(m_images.Append(item));
		bytes.Detach();
		m_bytes += size;
		*url = address.Detach();

	Cleanup:
		return hr;
	}

	virtual HRESULT CreateStream (PCWSTR url, DWORD, ISeekableStream** result, HANDLE* data, ULONG* size, PWSTR type, INT capacity)
	{
		HRESULT hr;
		TStackRef<IStream> copy;
		UINT index = 0;
		CheckIf(!result || !size, E_POINTER);
		*result = NULL;
		*size = 0;
		if(data)
		{
			*data = NULL;
		}
		CheckIf(!url || !TStrMatchLeftIChecked(url, static_cast<BSTR>(m_prefix), m_prefix.Length()), INET_E_RESOURCE_NOT_FOUND);
		PCWSTR at = url + m_prefix.Length();
		CheckIf(*at < L'0' || *at > L'9', INET_E_RESOURCE_NOT_FOUND);
		do
		{
			index = index * 10 + (*at++ - L'0');
			CheckIf(index >= static_cast<UINT>(m_images.Length()), INET_E_RESOURCE_NOT_FOUND);
		}
		while(L'0' <= *at && *at <= L'9');
		CheckIf(0 != lstrcmpW(at, L".png"), INET_E_RESOURCE_NOT_FOUND);
		if(type && capacity > 0)
		{
			Check(TStrCchCpy(type, capacity, L"image/png"));
		}
		Check(m_images[index].stream->Clone(&copy));
		*result = __new CTritonImageStream(copy);
		CheckAlloc(*result);
		*size = m_images[index].bytes;

	Cleanup:
		return hr;
	}
};

HRESULT CTritonControl::QueryImageScheme (IOleClientSite* site, ULONG_PTR generation,
	TStackRef<IInternetProtocolHandlerEx>& extended, CStackBSTR& scheme)
{
	HRESULT hr;
	TStackRef<IServiceProvider> services;
	TStackRef<ITritonResourceScheme> names;
	CStackBSTR token;
	hr = site->QueryInterface(IID_PPV_ARGS(&services));
	CheckIf(E_OUTOFMEMORY == hr, E_OUTOFMEMORY);
	CheckIfIgnore(S_OK != hr || !services, S_FALSE);
	CheckIf(!CurrentImageSite(site, generation), E_ABORT);
	hr = services->QueryService(__uuidof(IInternetProtocolHandlerEx), IID_PPV_ARGS(&extended));
	CheckIf(E_OUTOFMEMORY == hr, E_OUTOFMEMORY);
	CheckIfIgnore(S_OK != hr || !extended, S_FALSE);
	CheckIf(!CurrentImageSite(site, generation), E_ABORT);
	hr = extended.QueryInterface(&names);
	CheckIf(E_OUTOFMEMORY == hr, E_OUTOFMEMORY);
	CheckIfIgnore(S_OK != hr || !names, S_FALSE);
	CheckIf(!CurrentImageSite(site, generation), E_ABORT);
	hr = names->CopyScheme(&token);
	CheckIf(E_OUTOFMEMORY == hr, E_OUTOFMEMORY);
	CheckIfIgnore(S_OK != hr || SysStringByteLen(token) != token.Length() * sizeof(WCHAR) ||
		!IsTritonCustomScheme(token, token.Length()), S_FALSE);
	scheme.Attach(token.Detach());

Cleanup:
	return hr;
}

HRESULT CTritonControl::StoreTransferImage (const CMemoryStream& png, BSTR* url, bool inlineFallback)
{
	HRESULT hr;
	TStackRef<CTritonControl> root(FrameRoot());
	TStackRef<IOleClientSite> site(root->m_srClientSite);
	TStackRef<IInternetProtocolHandlerEx> extended;
	TStackRef<CTritonClipboardImages> images;
	CStackBSTR authority;
	CStackBSTR scheme;
	ULONG_PTR generation = root->m_nDocumentLoad;
	bool registering = false;
	CheckIf(ImagesIdle != root->m_imageRegistration || root->m_fChangingActivation, E_PENDING);
	if(!root->m_srImageHandler && site)
	{
		root->m_imageRegistration = ImagesRegistering;
		registering = true;
		Check(root->QueryImageScheme(site, generation, extended, scheme));
		CheckIf(!root->CurrentImageSite(site, generation), E_ABORT);
	}
	if(scheme)
	{
		GUID id;
		WCHAR guid[39];
		WCHAR host[64];
		INT cchHost;
		Check(CoCreateGuid(&id));
		CheckIf(!StringFromGUID2(id, guid, ARRAYSIZE(guid)), E_UNEXPECTED);
		guid[37] = 0;
		Check(Formatting::TPrintF(host, ARRAYSIZE(host), &cchHost, L"triton-clipboard-%s", guid + 1));
		authority.Attach(SysAllocStringLen(host, cchHost));
		CheckAlloc(authority);
		images.Attach(__new CTritonClipboardImages);
		CheckAlloc(images);
		Check(images->SetAuthority(scheme, authority));
		CheckIf(!root->CurrentImageSite(site, generation), E_ABORT);
		hr = extended->RegisterSubHandler(authority, images);
		if(S_OK == hr)
		{
			if(root->m_srImageHandler || !root->CurrentImageSite(site, generation))
			{
				extended->UnregisterSubHandler(authority);
				Check(E_ABORT);
			}
			else
			{
				root->m_srImageProtocol.Attach(extended.Detach());
				root->m_srImageHandler.Attach(images.Detach());
				root->m_imageAuthority.Attach(authority.Detach());
			}
		}
		else if(E_NOTIMPL != hr && E_NOINTERFACE != hr)
		{
			Check(hr);
		}
	}
	extended.Release();
	CheckIf(!root->CurrentImageSite(site, generation), E_ABORT);
	if(root->m_srImageHandler)
	{
		hr = static_cast<CTritonClipboardImages*>(static_cast<IInternetProtocolHandler*>(root->m_srImageHandler))->Add(png, url);
	}
	else if(inlineFallback)
	{
		hr = MakeTritonImageDataUrl(png, url);
	}
	else
	{
		hr = S_FALSE;
	}

Cleanup:
	if(registering)
	{
		root->m_imageRegistration = ImagesIdle;
	}
	return hr;
}

bool CTritonControl::CurrentImageSite (IOleClientSite* site, ULONG_PTR generation) const
{
	return ImagesCancelled != m_imageRegistration && !m_fChangingActivation &&
		generation == m_nDocumentLoad && m_srClientSite == site;
}

HRESULT CTritonControl::ExportTransferImage (PCWSTR url, BSTR* portable)
{
	HRESULT hr = S_FALSE;
	TStackRef<CTritonControl> root(FrameRoot());
	TStackRef<ISeekableStream> image;
	CMemoryStream bytes;
	ULONG size;
	ULONG read;
	PBYTE output;
	CheckIfIgnore(!root->m_srImageHandler, S_FALSE);
	hr = root->m_srImageHandler->CreateStream(url, 0, &image, NULL, &size, NULL, 0);
	CheckIfIgnore(INET_E_RESOURCE_NOT_FOUND == hr, S_FALSE);
	Check(hr);
	Check(bytes.WriteAdvance(&output, size));
	Check(image->Read(output, size, &read));
	CheckIf(read != size, STG_E_READFAULT);
	hr = MakeTritonImageDataUrl(bytes, portable);

Cleanup:
	return hr;
}

VOID CTritonControl::ReleaseTransferImages ()
{
	TStackRef<IInternetProtocolHandlerEx> protocol;
	TStackRef<IInternetProtocolHandler> handler;
	CStackBSTR authority;
	// A host call may detach and then reinstall the same site before returning.
	if(ImagesRegistering == m_imageRegistration)
	{
		m_imageRegistration = ImagesCancelled;
	}
	protocol.Attach(m_srImageProtocol.Detach());
	handler.Attach(m_srImageHandler.Detach());
	authority.Attach(m_imageAuthority.Detach());
	if(protocol)
	{
		protocol->UnregisterSubHandler(authority);
	}
}
