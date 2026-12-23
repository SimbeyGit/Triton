#pragma once

#include <urlmon.h>
#include <wininet.h>
#include "Library\Core\BaseUnknown.h"
#include "Library\Core\MemoryStream.h"
#include "Library\Util\StackBSTR.h"
#include "TritonInput.h"

bool IsTritonHttpUrl (PCWSTR pcwzUrl);
bool IsTritonCustomUrl (PCWSTR url);
bool IsTritonCustomScheme (PCWSTR scheme, UINT length);
bool HasSameTritonCustomScheme (PCWSTR origin, PCWSTR url);
bool IsTritonSameOrigin (PCWSTR first, PCWSTR second);
bool IsTritonCookieUrl (BSTR url);

// Immutable after construction on the owner STA. Workers retain only the
// language data, never a document, script runtime or Windows profile object.
class CTritonLanguages : public CBaseUnknown
{
	CStackBSTR m_tags;
	CStackBSTR m_header;

	CTritonLanguages ()
	{
	}

public:
	virtual HRESULT VirtualQueryInterface (REFIID, PVOID* object)
	{
		*object = NULL;
		return E_NOINTERFACE;
	}

	static HRESULT Capture (CTritonLanguages** result);
	static HRESULT FromTags (CMemoryStream& tags, CTritonLanguages** result);
	HRESULT Apply (HINTERNET request) const;

	PCWSTR Tags () const
	{
		return m_tags;
	}

	UINT Length () const
	{
		return SysStringLen(m_tags);
	}

	UINT Bytes () const
	{
		return static_cast<UINT>(sizeof(*this) + 2 * (sizeof(UINT) + sizeof(WCHAR))) +
			SysStringByteLen(m_tags) + SysStringByteLen(m_header);
	}
};

// A closing worker retains its charge independently of the owner STA.
class CTritonDataPool : public CBaseUnknown
{
	CTritonDataPool& operator= (const CTritonDataPool&);

public:
	volatile LONG active;
	const LONG limit;

	explicit CTritonDataPool (LONG ceiling) : active(0), limit(ceiling)
	{
	}

	virtual HRESULT VirtualQueryInterface (REFIID, PVOID* object)
	{
		*object = NULL;
		return E_NOINTERFACE;
	}
};

// Worker-visible data only. No owner, site, JSRT handle or callback.
struct TritonDataTransfer
{
	enum { Address = 1024, Headers = 2048, Reply = 4096, Upload = 8192, Download = 32768 };
	CTritonDataPool* pool;
	WCHAR headers[Headers];
	WCHAR reply[Reply];
	WCHAR reason[128];
	WCHAR redirect[Address];
	UINT units;
	UINT replyUnits;
	UINT reasonUnits;
	DWORD status;
};

class CTritonUrlLoad : public CBaseUnknown, public IBindStatusCallback
{
private:
	CTritonUrlLoad& operator= (const CTritonUrlLoad&);
	TritonDataTransfer* m_data;
	TStackRef<CTritonLanguages> m_languages;
	CStackBSTR m_bstrUrl;
	CMemoryStream m_stmBody;
	TStackRef<CMemoryStream> m_srPost;
	CStackBSTR m_bstrPostType;
	WCHAR m_wzContentType[256];
	TStackRef<IBinding> m_srBinding;
	HRESULT m_hrResult;
	DWORD m_dwStatus;
	DWORD m_dwStart;
	ULONG m_cbLimit;
	HANDLE m_hCancel;
	volatile LONG m_fDone;
	volatile LONG m_fCanceled;
	volatile LONG m_cbReceived;
	volatile LONG m_cbExpected;
	bool m_fSawData;
	bool m_fSameOriginRedirects;
	const bool m_cookies;

	HRESULT ReadDataHeaders (HINTERNET request);
	HRESULT DownloadHttp ();
	HRESULT OpenHttpRequest (HINTERNET hSession, DWORD_PTR context, HINTERNET* phConnection, HINTERNET* phRequest);
	HRESULT ReadBindingStream (IStream* pStream);
	VOID Complete (HRESULT hr);
	static DWORD WINAPI DownloadThread (PVOID pvLoad);

public:
	explicit CTritonUrlLoad (CTritonLanguages* languages = NULL, bool cookies = false, DWORD start = GetTickCount());
	virtual ~CTritonUrlLoad ();

	IMP_BASE_UNKNOWN

	BEGIN_UNK_MAP
		UNK_INTERFACE(IBindStatusCallback)
		*ppvObj = NULL;
	END_UNK_MAP

	HRESULT Start (BSTR bstrUrl, bool fHttp, bool fSameOriginRedirects = false, CMemoryStream* pPost = NULL,
		PCWSTR pcwzPostType = NULL, ULONG cbLimit = TRITON_MAX_INPUT_BYTES);
	HRESULT StartData (CTritonDataPool* pool, BSTR url, bool local, BSTR headers, CMemoryStream* post);
	HRESULT TakeData (const TritonDataTransfer** result, BSTR* text, ULONG* bytes);
	VOID Cancel ();
	bool IsReady ();
	LONG GetProgress (LONG* pcbExpected);
	HRESULT GetResult (BSTR* pbstrUrl, BSTR* pbstrSource, DWORD* pdwStatus, PFNTRITONCHARSETSNIFFER pfnSniff);
	HRESULT GetResource (CMemoryStream& body, BSTR* pbstrUrl, PWSTR pwzType, UINT cchType);

	IFACEMETHOD(OnStartBinding)(DWORD dwReserved, IBinding* pBinding);
	IFACEMETHOD(GetPriority)(LONG* pnPriority);
	IFACEMETHOD(OnLowResource)(DWORD dwReserved);
	IFACEMETHOD(OnProgress)(ULONG ulProgress, ULONG ulProgressMax, ULONG ulStatusCode, LPCWSTR pcwzStatus);
	IFACEMETHOD(OnStopBinding)(HRESULT hrStatus, LPCWSTR pcwzError);
	IFACEMETHOD(GetBindInfo)(DWORD* pgrfBINDF, BINDINFO* pBindInfo);
	IFACEMETHOD(OnDataAvailable)(DWORD grfBSCF, DWORD dwSize, FORMATETC* pFormat, STGMEDIUM* pMedium);
	IFACEMETHOD(OnObjectAvailable)(REFIID riid, IUnknown* pObject);
};
