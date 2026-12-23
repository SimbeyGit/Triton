#include <windows.h>
#include "Library\Core\CoreDefs.h"
#include "../tools/DWrite/dwrite.h"
#include "TritonResources.h"
#include "TritonFonts.h"
#include "../shared/zlib/zlib.h"

static UINT32 ReadFontWord (const BYTE* bytes)
{
	return (static_cast<UINT32>(bytes[0]) << 24) | (static_cast<UINT32>(bytes[1]) << 16) | (bytes[2] << 8) | bytes[3];
}

static VOID WriteFontWord (PBYTE bytes, UINT32 value)
{
	bytes[0] = static_cast<BYTE>(value >> 24);
	bytes[1] = static_cast<BYTE>(value >> 16);
	bytes[2] = static_cast<BYTE>(value >> 8);
	bytes[3] = static_cast<BYTE>(value);
}

static voidpf FontZAlloc (voidpf, uInt count, uInt size)
{
	return size && count <= ULONG_MAX / size ? HeapAlloc(GetProcessHeap(), 0, count * size) : NULL;
}

static void FontZFree (voidpf, voidpf address)
{
	if(address)
	{
		HeapFree(GetProcessHeap(), 0, address);
	}
}

static bool InflateFontTable (const BYTE* bytes, UINT compressed, PBYTE table, UINT length)
{
	z_stream stream = {0};
	stream.zalloc = FontZAlloc;
	stream.zfree = FontZFree;
	if(Z_OK != inflateInit(&stream))
	{
		return false;
	}
	stream.next_in = const_cast<PBYTE>(bytes);
	stream.avail_in = compressed;
	stream.next_out = table;
	stream.avail_out = length;
	bool done = Z_STREAM_END == inflate(&stream, Z_FINISH) && stream.total_in == compressed && stream.total_out == length;
	inflateEnd(&stream);
	return done;
}

static HRESULT DecodeWoff (const CMemoryStream& body, CMemoryStream& sfnt, ULONG cbLimit)
{
	HRESULT hr;
	const BYTE* data = reinterpret_cast<const BYTE*>(body.GetReadPtr());
	ULONG size = body.DataRemaining();
	PBYTE output;
	PBYTE head = NULL;
	CheckIf(size < 44 || size != ReadFontWord(data + 8), E_INVALIDARG);
	UINT32 flavor = ReadFontWord(data + 4);
	CheckIf(flavor != 0x00010000 && flavor != 0x4f54544f, E_INVALIDARG);
	UINT count = (data[12] << 8) | data[13];
	CheckIf(!count || count > 4095 || count > (size - 44) / 20 || data[14] || data[15], E_INVALIDARG);
	UINT total = ReadFontWord(data + 16);
	UINT destination = 12 + count * 16;
	CheckIf(total < destination || (total & 3), E_INVALIDARG);
	CheckIf(total > min(cbLimit, 8ul * 1024 * 1024), HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	Check(sfnt.WriteAdvance(&output, total));
	ZeroMemory(output, total);
	UINT power = 1;
	UINT selector = 0;
	while(power * 2 <= count)
	{
		power *= 2;
		selector++;
	}
	WriteFontWord(output, flavor);
	WriteFontWord(output + 4, (count << 16) | (power * 16));
	WriteFontWord(output + 8, (selector << 16) | ((count - power) * 16));
	UINT32 previousTag = 0;
	for(UINT i = 0; i < count; i++)
	{
		const BYTE* entry = data + 44 + 20 * i;
		UINT32 tag = ReadFontWord(entry);
		UINT offset = ReadFontWord(entry + 4);
		UINT compressed = ReadFontWord(entry + 8);
		UINT length = ReadFontWord(entry + 12);
		CheckIf(tag <= previousTag || (offset & 3) || offset < 44 + 20 * count || offset > size || compressed > size - offset ||
			compressed > length || length > total - destination, E_INVALIDARG);
		previousTag = tag;
		PBYTE table = output + destination;
		if(compressed == length)
		{
			CopyMemory(table, data + offset, length);
		}
		else
		{
			CheckIf(!InflateFontTable(data + offset, compressed, table, length), E_INVALIDARG);
		}
		if(0x68656164 == tag)
		{
			CheckIf(length < 12, E_INVALIDARG);
			head = table;
			WriteFontWord(head + 8, 0);
		}
		PBYTE record = output + 12 + 16 * i;
		WriteFontWord(record, tag);
		WriteFontWord(record + 4, ReadFontWord(entry + 16));
		WriteFontWord(record + 8, destination);
		WriteFontWord(record + 12, length);
		destination += (length + 3) & ~3u;
	}
	CheckIf(destination != total || !head, E_INVALIDARG);
	UINT32 checksum = 0;
	for(UINT i = 0; i < total; i += 4)
	{
		checksum += ReadFontWord(output + i);
	}
	WriteFontWord(head + 8, 0xb1b0afba - checksum);

Cleanup:
	return hr;
}

class CTritonFontData : public CBaseUnknown, public IDWriteFontFileStream
{
	TStackRef<CTritonResources> m_srResources;
	TStackRef<CMemoryStream> m_sfnt;
	sysint m_resource;

public:
	CTritonFontData (CTritonResources* pResources, sysint resource, CMemoryStream* sfnt) :
		m_srResources(pResources),
		m_sfnt(sfnt),
		m_resource(resource)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(IDWriteFontFileStream)
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHOD(ReadFileFragment)(const void** ppData, UINT64 offset, UINT64 count, void** ppContext)
	{
		HRESULT hr;
		const CMemoryStream& body = m_sfnt ? *m_sfnt : m_srResources->Get(m_resource).body;
		UINT64 length = body.DataRemaining();
		CheckIf(!ppData || !ppContext, E_POINTER);
		*ppData = NULL;
		*ppContext = NULL;
		CheckIf(offset > length || count > length - offset, E_FAIL);
		*ppData = reinterpret_cast<const BYTE*>(body.GetReadPtr()) + static_cast<ULONG>(offset);
		hr = S_OK;

	Cleanup:
		return hr;
	}

	IFACEMETHOD_(VOID, ReleaseFileFragment)(void*)
	{
	}

	IFACEMETHOD(GetFileSize)(UINT64* pSize)
	{
		if(!pSize)
		{
			return E_POINTER;
		}
		*pSize = m_sfnt ? m_sfnt->DataRemaining() : m_srResources->Get(m_resource).body.DataRemaining();
		return S_OK;
	}

	IFACEMETHOD(GetLastWriteTime)(UINT64*)
	{
		return E_NOTIMPL;
	}
};

class CTritonFontEnumerator : public CBaseUnknown, public IDWriteFontFileEnumerator
{
	TStackRef<IDWriteFontFile> m_srFile;
	UINT m_step;

public:
	CTritonFontEnumerator (IDWriteFontFile* pFile) :
		m_srFile(pFile),
		m_step(0)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(IDWriteFontFileEnumerator)
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHOD(MoveNext)(BOOL* pfCurrent)
	{
		if(!pfCurrent)
		{
			return E_POINTER;
		}
		m_step = min(2u, m_step + 1);
		*pfCurrent = 1 == m_step;
		return S_OK;
	}

	IFACEMETHOD(GetCurrentFontFile)(IDWriteFontFile** ppFile)
	{
		if(!ppFile)
		{
			return E_POINTER;
		}
		*ppFile = NULL;
		if(1 != m_step)
		{
			return E_FAIL;
		}
		m_srFile->AddRef();
		*ppFile = m_srFile;
		return S_OK;
	}
};

class CTritonFontLoader : public CBaseUnknown, public IDWriteFontFileLoader, public IDWriteFontCollectionLoader
{
	TStackRef<CTritonResources> m_srResources;
	TStackRef<CMemoryStream> m_sfnt;
	sysint m_resource;

public:
	CTritonFontLoader (CTritonResources* pResources, sysint resource, CMemoryStream* sfnt) :
		m_srResources(pResources),
		m_sfnt(sfnt),
		m_resource(resource)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(IDWriteFontFileLoader)
		UNK_INTERFACE(IDWriteFontCollectionLoader)
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHOD(CreateStreamFromKey)(const void* pKey, UINT32 keySize, IDWriteFontFileStream** ppStream)
	{
		HRESULT hr;
		CheckIf(!ppStream, E_POINTER);
		*ppStream = NULL;
		CheckIf(!pKey || keySize != sizeof(m_resource) || 0 != memcmp(pKey, &m_resource, keySize), E_INVALIDARG);
		*ppStream = __new CTritonFontData(m_srResources, m_resource, m_sfnt);
		CheckAlloc(*ppStream);
		hr = S_OK;

	Cleanup:
		return hr;
	}

	IFACEMETHOD(CreateEnumeratorFromKey)(IDWriteFactory* pFactory, const void* pKey, UINT32 keySize,
		IDWriteFontFileEnumerator** ppEnumerator)
	{
		HRESULT hr;
		TStackRef<IDWriteFontFile> srFile;
		CheckIf(!ppEnumerator, E_POINTER);
		*ppEnumerator = NULL;
		CheckIf(!pKey || keySize != sizeof(m_resource) || 0 != memcmp(pKey, &m_resource, keySize), E_INVALIDARG);
		Check(pFactory->CreateCustomFontFileReference(pKey, keySize, this, &srFile));
		*ppEnumerator = __new CTritonFontEnumerator(srFile);
		CheckAlloc(*ppEnumerator);
		hr = S_OK;

	Cleanup:
		return hr;
	}
};

HRESULT LoadTritonFont (IDWriteFactory* pFactory, CTritonResources* pResources, sysint resource, TritonLoadedFont& font, ULONG cbLimit)
{
	HRESULT hr;
	TStackRef<CTritonFontLoader> srLoader;
	TStackRef<CMemoryStream> sfnt;
	TStackRef<IDWriteFontCollection> srCollection;
	TStackRef<IDWriteFontFamily> srFamily;
	TStackRef<IDWriteLocalizedStrings> srNames;
	bool fFileRegistered = false;
	bool fCollectionRegistered = false;
	ZeroMemory(&font, sizeof(font));
	font.resource = resource;
	const CMemoryStream& body = pResources->Get(resource).body;
	if(body.DataRemaining() >= 4 && 0x774f4646 == ReadFontWord(reinterpret_cast<const BYTE*>(body.GetReadPtr())))
	{
		sfnt.Attach(__new CMemoryStream);
		CheckAlloc(sfnt);
		Check(DecodeWoff(body, *sfnt, cbLimit));
	}
	srLoader.Attach(__new CTritonFontLoader(pResources, resource, sfnt));
	CheckAlloc(srLoader);
	Check(pFactory->RegisterFontFileLoader(srLoader));
	fFileRegistered = true;
	Check(pFactory->RegisterFontCollectionLoader(srLoader));
	fCollectionRegistered = true;
	Check(pFactory->CreateCustomFontCollection(srLoader, &resource, sizeof(resource), &srCollection));
	CheckIfIgnore(!srCollection->GetFontFamilyCount(), S_FALSE);
	Check(srCollection->GetFontFamily(0, &srFamily));
	Check(srFamily->GetFamilyNames(&srNames));
	Check(srNames->GetString(0, font.family, ARRAYSIZE(font.family)));
	pFactory->AddRef();
	font.pFactory = pFactory;
	font.pLoader = srLoader;
	font.pLoader->AddRef();
	font.pCollection = srCollection.Detach();
	font.cbDecoded = sfnt ? sfnt->DataRemaining() : 0;
	fFileRegistered = false;

Cleanup:
	if(fCollectionRegistered)
	{
		pFactory->UnregisterFontCollectionLoader(srLoader);
	}
	if(fFileRegistered)
	{
		srCollection.Release();
		pFactory->UnregisterFontFileLoader(srLoader);
	}
	if(FAILED(hr) && E_OUTOFMEMORY != hr)
	{
		hr = S_FALSE;
	}
	return hr;
}

VOID ReleaseTritonFont (TritonLoadedFont& font)
{
	if(font.pCollection)
	{
		font.pCollection->Release();
		font.pFactory->UnregisterFontFileLoader(font.pLoader);
		font.pLoader->Release();
		font.pFactory->Release();
	}
}
