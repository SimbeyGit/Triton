#include <windows.h>
#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <strsafe.h>
#include <wincodec.h>
#include <richedit.h>
#include <richole.h>
#include <tom.h>
#include "Library\ActiveX\DLLServer.h"
#include "Library\Core\CoreDefs.h"
#include "Library\Core\StringCore.h"
#include "Library\StreamCoding.h"
#include "TritonDocument.h"
#include "TritonTransfer.h"
#include "TritonInput.h"

enum { TransferImageBytes = 16 * 1024 * 1024, TransferImagePixels = 32 * 1024 * 1024 };

static CLIPFORMAT HtmlFormat ()
{
	return static_cast<CLIPFORMAT>(RegisterClipboardFormatW(L"HTML Format"));
}

static CLIPFORMAT RtfFormat ()
{
	return static_cast<CLIPFORMAT>(RegisterClipboardFormatW(L"Rich Text Format"));
}

static CLIPFORMAT PngFormat ()
{
	return static_cast<CLIPFORMAT>(RegisterClipboardFormatW(L"PNG"));
}

static FORMATETC TransferFormat (CLIPFORMAT format, DWORD medium)
{
	FORMATETC description = {format, NULL, DVASPECT_CONTENT, -1, medium};
	return description;
}

class CTritonSelectionData : public CBaseUnknown, public IDataObject
{
	CMemoryStream m_html;
	CMemoryStream m_rtf;
	CMemoryStream m_text;
	CMemoryStream m_png;
	CMemoryStream m_dib;
	CLIPFORMAT m_htmlFormat;
	CLIPFORMAT m_rtfFormat;
	CLIPFORMAT m_pngFormat;

	HRESULT FindFormat (const FORMATETC* format, const CMemoryStream** value) const
	{
		HRESULT hr = S_OK;
		CheckIf(!format, E_POINTER);
		CheckIf(format->dwAspect != DVASPECT_CONTENT, DV_E_DVASPECT);
		CheckIf(format->lindex != -1, DV_E_LINDEX);
		CheckIf(!(format->tymed & TYMED_HGLOBAL), DV_E_TYMED);
		if(CF_UNICODETEXT == format->cfFormat && m_text.DataRemaining())
		{
			*value = &m_text;
		}
		else if(m_htmlFormat && m_html.DataRemaining() && m_htmlFormat == format->cfFormat)
		{
			*value = &m_html;
		}
		else if(m_rtfFormat && m_rtf.DataRemaining() && m_rtfFormat == format->cfFormat)
		{
			*value = &m_rtf;
		}
		else if(m_pngFormat && m_png.DataRemaining() && m_pngFormat == format->cfFormat)
		{
			*value = &m_png;
		}
		else if(CF_DIBV5 == format->cfFormat && m_dib.DataRemaining())
		{
			*value = &m_dib;
		}
		else
		{
			hr = DV_E_FORMATETC;
		}

	Cleanup:
		return hr;
	}

	HRESULT BuildHtml (BSTR markup);

public:
	CTritonSelectionData () : m_htmlFormat(HtmlFormat()), m_rtfFormat(RtfFormat()), m_pngFormat(PngFormat())
	{
		DLLAddRef();
	}

	~CTritonSelectionData ()
	{
		DLLRelease();
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(IDataObject)
		*ppvObj = NULL;
	END_UNK_MAP

	HRESULT Initialize (const CTritonTextContent& content, UINT first, UINT last, const TritonBoundaryRange& range);
	HRESULT InitializeText (BSTR text);
	HRESULT InitializeImage (IWICBitmapSource* image);
	HRESULT InitializeObject (BSTR markup, IWICBitmapSource* image);

	IFACEMETHODIMP GetData (FORMATETC* format, STGMEDIUM* medium)
	{
		HRESULT hr;
		const CMemoryStream* value;
		HGLOBAL memory = NULL;
		CheckIf(!medium, E_POINTER);
		ZeroMemory(medium, sizeof(*medium));
		Check(FindFormat(format, &value));
		memory = GlobalAlloc(GMEM_MOVEABLE, value->DataRemaining());
		CheckAlloc(memory);
		PVOID bytes = GlobalLock(memory);
		CheckIfGetLastError(!bytes);
		CopyMemory(bytes, value->GetReadPtr(), value->DataRemaining());
		GlobalUnlock(memory);
		medium->tymed = TYMED_HGLOBAL;
		medium->hGlobal = memory;
		memory = NULL;

	Cleanup:
		if(memory)
		{
			GlobalFree(memory);
		}
		return hr;
	}

	IFACEMETHODIMP GetDataHere (FORMATETC*, STGMEDIUM*)
	{
		return DATA_E_FORMATETC;
	}

	IFACEMETHODIMP QueryGetData (FORMATETC* format)
	{
		const CMemoryStream* value;
		return FindFormat(format, &value);
	}

	IFACEMETHODIMP GetCanonicalFormatEtc (FORMATETC*, FORMATETC* result)
	{
		if(!result)
		{
			return E_POINTER;
		}
		result->ptd = NULL;
		return DATA_S_SAMEFORMATETC;
	}

	IFACEMETHODIMP SetData (FORMATETC*, STGMEDIUM*, BOOL)
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP EnumFormatEtc (DWORD direction, IEnumFORMATETC** result)
	{
		HRESULT hr;
		FORMATETC formats[5];
		UINT count = 0;
		CheckIf(!result, E_POINTER);
		*result = NULL;
		CheckIf(DATADIR_GET != direction, E_NOTIMPL);
		if(m_text.DataRemaining())
		{
			formats[count++] = TransferFormat(CF_UNICODETEXT, TYMED_HGLOBAL);
		}
		if(m_htmlFormat && m_html.DataRemaining())
		{
			formats[count++] = TransferFormat(m_htmlFormat, TYMED_HGLOBAL);
		}
		if(m_rtfFormat && m_rtf.DataRemaining())
		{
			formats[count++] = TransferFormat(m_rtfFormat, TYMED_HGLOBAL);
		}
		if(m_pngFormat && m_png.DataRemaining())
		{
			formats[count++] = TransferFormat(m_pngFormat, TYMED_HGLOBAL);
		}
		if(m_dib.DataRemaining())
		{
			formats[count++] = TransferFormat(CF_DIBV5, TYMED_HGLOBAL);
		}
		hr = SHCreateStdEnumFmtEtc(count, formats, result);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP DAdvise (FORMATETC*, DWORD, IAdviseSink*, DWORD*)
	{
		return OLE_E_ADVISENOTSUPPORTED;
	}

	IFACEMETHODIMP DUnadvise (DWORD)
	{
		return OLE_E_ADVISENOTSUPPORTED;
	}

	IFACEMETHODIMP EnumDAdvise (IEnumSTATDATA** result)
	{
		if(result)
		{
			*result = NULL;
		}
		return OLE_E_ADVISENOTSUPPORTED;
	}
};

HRESULT CTritonSelectionData::BuildHtml (BSTR markup)
{
	HRESULT hr;
	CMemoryStream stream;
	PBYTE bytes;
	static const CHAR header[] = "Version:0.9\r\nStartHTML:0000000000\r\nEndHTML:0000000000\r\n"
		"StartFragment:0000000000\r\nEndFragment:0000000000\r\n";
	static const CHAR prefix[] = "<html><body><!--StartFragment-->";
	static const CHAR suffix[] = "<!--EndFragment--></body></html>";
	const ULONG startHtml = StaticLength(header);
	const ULONG startFragment = startHtml + StaticLength(prefix);
	INT length = WideCharToMultiByte(CP_UTF8, 0, markup, SysStringLen(markup), NULL, 0, NULL, NULL);
	CheckIfGetLastError(!length);
	ULONG endFragment = startFragment + length;
	ULONG endHtml = endFragment + StaticLength(suffix);
	Check(stream.WriteAdvance(&bytes, endHtml + 1));
	Check(StringCchPrintfA(reinterpret_cast<PSTR>(bytes), startHtml + 1,
		"Version:0.9\r\nStartHTML:%010lu\r\nEndHTML:%010lu\r\nStartFragment:%010lu\r\nEndFragment:%010lu\r\n",
		startHtml, endHtml, startFragment, endFragment));
	CopyMemory(bytes + startHtml, prefix, StaticLength(prefix));
	CheckIfGetLastError(!WideCharToMultiByte(CP_UTF8, 0, markup, SysStringLen(markup),
		reinterpret_cast<PSTR>(bytes + startFragment), length, NULL, NULL));
	CopyMemory(bytes + endFragment, suffix, sizeof(suffix));
	stream.Swap(m_html);

Cleanup:
	return hr;
}

static HRESULT WriteRtfText (CMemoryStream& stream, PCWSTR text, UINT count, bool fontName = false)
{
	HRESULT hr = S_OK;
	ULONG written;
	CHAR token[24];
	for(UINT i = 0; i < count; i++)
	{
		WCHAR c = text[i];
		if(!fontName && (L'\r' == c || L'\n' == c))
		{
			if(L'\r' == c && i + 1 < count && L'\n' == text[i + 1])
			{
				i++;
			}
			Check(stream.Write(SLP("\\par\r\n"), &written));
		}
		else if(!fontName && L'\t' == c)
		{
			Check(stream.Write(SLP("\\tab "), &written));
		}
		else if(L'\\' == c || L'{' == c || L'}' == c)
		{
			CHAR escaped[] = {'\\', static_cast<CHAR>(c)};
			Check(stream.Write(escaped, ARRAYSIZE(escaped), &written));
		}
		else if(c >= L' ' && c < 0x7f && (!fontName || L';' != c))
		{
			CHAR ascii = static_cast<CHAR>(c);
			Check(stream.Write(&ascii, 1, &written));
		}
		else
		{
			Check(StringCchPrintfA(token, ARRAYSIZE(token), "\\u%d?", static_cast<SHORT>(c)));
			Check(stream.Write(token, TStrLenChecked(token), &written));
		}
	}

Cleanup:
	return hr;
}

static HRESULT RtfFont (TArray<PCWSTR>& fonts, PCWSTR family, UINT& index)
{
	for(sysint i = 0; i < fonts.Length(); i++)
	{
		if(0 == lstrcmpiW(fonts[i], family))
		{
			index = static_cast<UINT>(i);
			return S_OK;
		}
	}
	index = static_cast<UINT>(fonts.Length());
	return fonts.Append(family);
}

static HRESULT RtfColor (TArray<DWORD>& colors, DWORD color, UINT& index)
{
	index = 0;
	if(color & 0xff)
	{
		for(sysint i = 0; i < colors.Length(); i++)
		{
			if(colors[i] == color)
			{
				index = static_cast<UINT>(i) + 1;
				return S_OK;
			}
		}
		index = static_cast<UINT>(colors.Length()) + 1;
		return colors.Append(color);
	}
	return S_OK;
}

static HRESULT BuildSelectionRtf (const CTritonTextContent& content, UINT first, UINT last, CMemoryStream& result)
{
	HRESULT hr;
	TArray<PCWSTR> fonts;
	TArray<DWORD> colors;
	CMemoryStream body;
	CMemoryStream rtf;
	const TArray<TritonTextSpan>& spans = content.GetStyles();
	ULONG written;
	UINT cursor = first;
	CHAR token[96];
	PCWSTR text = content.GetText();
	Check(fonts.Append(L"Segoe UI"));
	for(sysint i = 0; i < spans.Length() && spans[i].ichText < last; i++)
	{
		const TritonTextSpan& span = spans[i];
		UINT start = max(cursor, span.ichText);
		UINT end = min(last, span.ichText + span.cchText);
		if(start >= end)
		{
			continue;
		}
		Check(WriteRtfText(body, text + cursor, start - cursor));
		const TritonComputedStyle& style = content.GetElement(span.iElement).style;
		UINT face;
		UINT color;
		UINT background;
		Check(RtfFont(fonts, style.fontFamily, face));
		Check(RtfColor(colors, style.color, color));
		Check(RtfColor(colors, style.background, background));
		Check(StringCchPrintfA(token, ARRAYSIZE(token), "{\\f%u\\fs%u\\cf%u\\highlight%u%s%s%s%s%s ",
			face, static_cast<UINT>(max(1.0f, style.fontSize * 1.5f + 0.5f)), color, background,
			style.fontWeight >= 600 ? "\\b" : "", style.italic ? "\\i" : "",
			(span.decorations & 1) ? "\\ul" : "", (span.decorations & 2) ? "\\strike" : "",
			style.scriptPosition < 0 ? "\\sub" : (style.scriptPosition > 0 ? "\\super" : "")));
		Check(body.Write(token, TStrLenChecked(token), &written));
		Check(WriteRtfText(body, text + start, end - start));
		Check(body.Write(SLP("}"), &written));
		CheckIf(body.DataRemaining() > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		cursor = end;
	}
	Check(WriteRtfText(body, text + cursor, last - cursor));
	Check(rtf.Write(SLP("{\\rtf1\\ansi\\deff0\\uc1{\\fonttbl"), &written));
	for(sysint i = 0; i < fonts.Length(); i++)
	{
		Check(StringCchPrintfA(token, ARRAYSIZE(token), "{\\f%u\\fnil ", static_cast<UINT>(i)));
		Check(rtf.Write(token, TStrLenChecked(token), &written));
		Check(WriteRtfText(rtf, fonts[i], TStrLenChecked(fonts[i]), true));
		Check(rtf.Write(SLP(";}"), &written));
	}
	Check(rtf.Write(SLP("}{\\colortbl;"), &written));
	for(sysint i = 0; i < colors.Length(); i++)
	{
		DWORD color = colors[i];
		Check(StringCchPrintfA(token, ARRAYSIZE(token), "\\red%u\\green%u\\blue%u;", color >> 24, (color >> 16) & 0xff, (color >> 8) & 0xff));
		Check(rtf.Write(token, TStrLenChecked(token), &written));
	}
	Check(rtf.Write(SLP("}"), &written));
	Check(rtf.Write(body.GetReadPtr(), body.DataRemaining(), &written));
	Check(rtf.Write("}", sizeof("}"), &written));
	CheckIf(rtf.DataRemaining() > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	rtf.Swap(result);

Cleanup:
	return hr;
}

HRESULT CTritonSelectionData::Initialize (const CTritonTextContent& content, UINT first, UINT last, const TritonBoundaryRange& range)
{
	HRESULT hr;
	CStackBSTR text;
	CStackBSTR markup;
	CheckIf(0 == content.Boundaries().Compare(range.first, range.last), OLECMDERR_E_DISABLED);
	Check(GetTritonRangeText(content, first, last, &text));
	if(text)
	{
		Check(InitializeText(text));
	}
	if(m_htmlFormat && SUCCEEDED(GetTritonRangeMarkup(content, range.first, range.last, &markup, true)) && markup.Length())
	{
		Check(BuildHtml(markup));
	}
	if(m_rtfFormat)
	{
		BuildSelectionRtf(content, first, last, m_rtf);
	}

Cleanup:
	return hr;
}

HRESULT CTritonSelectionData::InitializeText (BSTR text)
{
	HRESULT hr;
	ULONG written;
	CheckIf(!text, E_INVALIDARG);
	hr = m_text.TWrite(text, SysStringLen(text) + 1, &written);

Cleanup:
	return hr;
}

HRESULT SetTritonClipboard (IDataObject* object)
{
	HRESULT hr;
	Check(OleSetClipboard(object));
	hr = OleFlushClipboard();

Cleanup:
	return hr;
}

HRESULT CopyTritonClipboardText (BSTR text)
{
	HRESULT hr;
	TStackRef<CTritonSelectionData> data;
	data.Attach(__new CTritonSelectionData);
	CheckAlloc(data);
	Check(data->InitializeText(text));
	hr = SetTritonClipboard(data);

Cleanup:
	return hr;
}

HRESULT CreateTritonSelectionData (const CTritonTextContent& content, UINT first, UINT last, IDataObject** object, const TritonBoundaryRange& range)
{
	HRESULT hr;
	TStackRef<CTritonSelectionData> selection;
	CheckIf(!object, E_POINTER);
	*object = NULL;
	selection.Attach(__new CTritonSelectionData);
	CheckAlloc(selection);
	Check(selection->Initialize(content, first, last, range));
	*object = selection.Detach();

Cleanup:
	return hr;
}

static bool HasDataFormat (IDataObject* object, CLIPFORMAT format, DWORD medium = TYMED_HGLOBAL)
{
	FORMATETC query = TransferFormat(format, medium);
	return format && S_OK == object->QueryGetData(&query);
}

bool CanReadTritonTransfer (IDataObject* object)
{
	return object && (HasDataFormat(object, HtmlFormat()) || HasDataFormat(object, RtfFormat()) ||
		HasDataFormat(object, PngFormat()) || HasDataFormat(object, CF_DIBV5) || HasDataFormat(object, CF_DIB) ||
		HasDataFormat(object, CF_BITMAP, TYMED_GDI) || HasDataFormat(object, CF_UNICODETEXT) || HasDataFormat(object, CF_TEXT));
}

bool HasTritonClipboardData ()
{
	return IsClipboardFormatAvailable(HtmlFormat()) || IsClipboardFormatAvailable(RtfFormat()) ||
		IsClipboardFormatAvailable(PngFormat()) || IsClipboardFormatAvailable(CF_DIBV5) ||
		IsClipboardFormatAvailable(CF_DIB) || IsClipboardFormatAvailable(CF_BITMAP) ||
		IsClipboardFormatAvailable(CF_UNICODETEXT) || IsClipboardFormatAvailable(CF_TEXT);
}

static PCSTR FindMarker (PCSTR bytes, SIZE_T length, PCSTR marker, UINT size)
{
	if(length >= size)
	{
		for(SIZE_T i = 0; i <= length - size; i++)
		{
			if(0 == memcmp(bytes + i, marker, size))
			{
				return bytes + i + size;
			}
		}
	}
	return NULL;
}

static bool ReadOffset (PCSTR bytes, SIZE_T length, PCSTR name, UINT size, SIZE_T& offset)
{
	PCSTR at = FindMarker(bytes, min(length, static_cast<SIZE_T>(4096)), name, size);
	PCSTR end = bytes + length;
	offset = 0;
	if(!at || at == end || *at < '0' || *at > '9')
	{
		return false;
	}
	do
	{
		offset = offset * 10 + (*at++ - '0');
		if(offset > length)
		{
			return false;
		}
	}
	while(at < end && '0' <= *at && *at <= '9');
	return at == end || '\r' == *at || '\n' == *at;
}

static HRESULT ReadHtml (PCSTR bytes, SIZE_T length, BSTR* text)
{
	HRESULT hr = S_FALSE;
	SIZE_T start;
	SIZE_T end;
	CheckIfIgnore(!length || length > TRITON_MAX_INPUT_BYTES, S_FALSE);
	if(ReadOffset(bytes, length, SLP("StartFragment:"), start) && ReadOffset(bytes, length, SLP("EndFragment:"), end) && start < end)
	{
		hr = TritonUtf8ToBstr(bytes + start, static_cast<UINT>(end - start), text);
	}
	else
	{
		PCSTR first = FindMarker(bytes, length, SLP("<!--StartFragment-->"));
		if(first)
		{
			PCSTR after = FindMarker(first, bytes + length - first, SLP("<!--EndFragment-->"));
			if(after)
			{
				hr = TritonUtf8ToBstr(first, static_cast<UINT>(after - first - StaticLength("<!--EndFragment-->")), text);
			}
		}
	}

Cleanup:
	return hr;
}

static HRESULT ReadText (const BYTE* bytes, SIZE_T size, bool unicode, BSTR* text)
{
	HRESULT hr;
	UINT count = 0;
	CheckIfIgnore(!size || size > TRITON_MAX_INPUT_BYTES, S_FALSE);
	if(unicode)
	{
		const WCHAR* wide = reinterpret_cast<PCWSTR>(bytes);
		UINT limit = static_cast<UINT>(size) / sizeof(WCHAR);
		while(count < limit && wide[count])
		{
			count++;
		}
		CheckIfIgnore(!count || count == limit, S_FALSE);
		*text = SysAllocStringLen(wide, count);
		CheckAlloc(*text);
	}
	else
	{
		while(count < size && bytes[count])
		{
			count++;
		}
		CheckIfIgnore(!count || count == size, S_FALSE);
		INT units = MultiByteToWideChar(CP_ACP, 0, reinterpret_cast<PCSTR>(bytes), count, NULL, 0);
		CheckIfGetLastError(!units);
		*text = SysAllocStringLen(NULL, units);
		CheckAlloc(*text);
		if(!MultiByteToWideChar(CP_ACP, 0, reinterpret_cast<PCSTR>(bytes), count, *text, units))
		{
			SysFreeString(*text);
			*text = NULL;
			Check(HrEnsureLastError());
		}
	}
	hr = S_OK;

Cleanup:
	return hr;
}

HRESULT ReadTritonClipboardText (BSTR* text)
{
	HRESULT hr;
	TStackRef<IDataObject> object;
	const CLIPFORMAT formats[] = {CF_UNICODETEXT, CF_TEXT};
	CheckIf(!text, E_POINTER);
	*text = NULL;
	Check(OleGetClipboard(&object));
	for(UINT i = 0; i < ARRAYSIZE(formats); i++)
	{
		FORMATETC format = TransferFormat(formats[i], TYMED_HGLOBAL);
		STGMEDIUM medium = {};
		hr = object->GetData(&format, &medium);
		if(SUCCEEDED(hr))
		{
			hr = S_FALSE;
			if(TYMED_HGLOBAL == medium.tymed && medium.hGlobal)
			{
				const BYTE* bytes = static_cast<const BYTE*>(GlobalLock(medium.hGlobal));
				if(bytes)
				{
					hr = ReadText(bytes, GlobalSize(medium.hGlobal), CF_UNICODETEXT == formats[i], text);
					GlobalUnlock(medium.hGlobal);
				}
			}
			ReleaseStgMedium(&medium);
			if(S_OK == hr || E_OUTOFMEMORY == hr)
			{
				goto Cleanup;
			}
		}
	}
	hr = S_FALSE;

Cleanup:
	return hr;
}

class CTritonRtfCallback : public CBaseUnknown, public IRichEditOleCallback
{
public:
	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		if(IID_IRichEditOleCallback == riid)
		{
			*ppvObj = static_cast<IRichEditOleCallback*>(this);
			goto exit;
		}
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHODIMP GetNewStorage (IStorage** storage)
	{
		*storage = NULL;
		return E_ACCESSDENIED;
	}

	IFACEMETHODIMP GetInPlaceContext (IOleInPlaceFrame**, IOleInPlaceUIWindow**, OLEINPLACEFRAMEINFO*)
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP ShowContainerUI (BOOL)
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP QueryInsertObject (CLSID*, IStorage*, LONG)
	{
		return E_ACCESSDENIED;
	}

	IFACEMETHODIMP DeleteObject (IOleObject*)
	{
		return S_OK;
	}

	IFACEMETHODIMP QueryAcceptData (IDataObject*, CLIPFORMAT*, DWORD, BOOL, HGLOBAL)
	{
		return E_ACCESSDENIED;
	}

	IFACEMETHODIMP ContextSensitiveHelp (BOOL)
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP GetClipboardData (CHARRANGE*, DWORD, IDataObject**)
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP GetDragDropEffect (BOOL, DWORD, DWORD*)
	{
		return E_NOTIMPL;
	}

	IFACEMETHODIMP GetContextMenu (WORD, IOleObject*, CHARRANGE*, HMENU*)
	{
		return E_NOTIMPL;
	}
};

struct TritonRtfInput
{
	const BYTE* bytes;
	SIZE_T remaining;
};

static DWORD CALLBACK StreamRtf (DWORD_PTR cookie, LPBYTE data, LONG capacity, LONG* read)
{
	TritonRtfInput* input = reinterpret_cast<TritonRtfInput*>(cookie);
	*read = static_cast<LONG>(min(input->remaining, static_cast<SIZE_T>(capacity)));
	CopyMemory(data, input->bytes, *read);
	input->bytes += *read;
	input->remaining -= *read;
	return 0;
}

static HRESULT AppendRtfRules (const CHARFORMAT2W& format, CMemoryStream& markup)
{
	HRESULT hr;
	ULONG written;
	CHAR rules[160];
	Check(markup.Write(SLP("<span style=\""), &written));
	if(format.dwEffects & CFE_BOLD)
	{
		Check(markup.Write(SLP("font-weight:bold;"), &written));
	}
	if(format.dwEffects & CFE_ITALIC)
	{
		Check(markup.Write(SLP("font-style:italic;"), &written));
	}
	if(format.dwEffects & (CFE_UNDERLINE | CFE_STRIKEOUT))
	{
		Check(markup.Write(SLP("text-decoration:"), &written));
		if(format.dwEffects & CFE_UNDERLINE)
		{
			Check(markup.Write(SLP("underline "), &written));
		}
		if(format.dwEffects & CFE_STRIKEOUT)
		{
			Check(markup.Write(SLP("line-through"), &written));
		}
		Check(markup.Write(SLP(";"), &written));
	}
	if(format.dwEffects & CFE_SUPERSCRIPT)
	{
		Check(markup.Write(SLP("vertical-align:super;"), &written));
	}
	else if(format.dwEffects & CFE_SUBSCRIPT)
	{
		Check(markup.Write(SLP("vertical-align:sub;"), &written));
	}
	if((format.dwMask & CFM_SIZE) && format.yHeight > 0)
	{
		Check(StringCchPrintfA(rules, ARRAYSIZE(rules), "font-size:%ld.%02ldpt;", format.yHeight / 20, (format.yHeight % 20) * 5));
		Check(markup.Write(rules, TStrLenChecked(rules), &written));
	}
	if((format.dwMask & CFM_COLOR) && !(format.dwEffects & CFE_AUTOCOLOR))
	{
		Check(StringCchPrintfA(rules, ARRAYSIZE(rules), "color:#%02x%02x%02x;", GetRValue(format.crTextColor),
			GetGValue(format.crTextColor), GetBValue(format.crTextColor)));
		Check(markup.Write(rules, TStrLenChecked(rules), &written));
	}
	if((format.dwMask & CFM_BACKCOLOR) && !(format.dwEffects & CFE_AUTOBACKCOLOR))
	{
		Check(StringCchPrintfA(rules, ARRAYSIZE(rules), "background-color:#%02x%02x%02x;", GetRValue(format.crBackColor),
			GetGValue(format.crBackColor), GetBValue(format.crBackColor)));
		Check(markup.Write(rules, TStrLenChecked(rules), &written));
	}
	if((format.dwMask & CFM_FACE) && *format.szFaceName)
	{
		Check(markup.Write(SLP("font-family:'"), &written));
		for(UINT i = 0; i < ARRAYSIZE(format.szFaceName) && format.szFaceName[i]; i++)
		{
			Check(StringCchPrintfA(rules, ARRAYSIZE(rules), "&#92;%04x ", static_cast<UINT>(format.szFaceName[i])));
			Check(markup.Write(rules, TStrLenChecked(rules), &written));
		}
		Check(markup.Write(SLP("';"), &written));
	}
	hr = markup.Write(SLP("\">"), &written);

Cleanup:
	return hr;
}

static HRESULT ReadRtf (const BYTE* bytes, SIZE_T size, BSTR* html)
{
	HRESULT hr;
	HMODULE module = NULL;
	HWND edit = NULL;
	TStackRef<CTritonRtfCallback> callback;
	TStackRef<IRichEditOle> ole;
	TStackRef<ITextDocument> document;
	TStackRef<ITextRange> range;
	CStackBSTR text;
	CMemoryStream markup;
	TritonRtfInput input = {bytes, size};
	EDITSTREAM source = {reinterpret_cast<DWORD_PTR>(&input), 0, StreamRtf};
	GETTEXTLENGTHEX query = {GTL_PRECISE | GTL_NUMCHARS, 1200};
	WCHAR library[MAX_PATH];
	CheckIfIgnore(size < StaticLength("{\\rtf") || size > TRITON_MAX_INPUT_BYTES ||
		memcmp(bytes, "{\\rtf", StaticLength("{\\rtf")), S_FALSE);
	UINT pathLength = GetSystemDirectoryW(library, ARRAYSIZE(library));
	CheckIfGetLastError(!pathLength);
	CheckIf(pathLength >= ARRAYSIZE(library), HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER));
	Check(StringCchCatW(library, ARRAYSIZE(library), L"\\Msftedit.dll"));
	module = LoadLibraryW(library);
	CheckIfGetLastError(!module);
	edit = CreateWindowExW(0, L"RICHEDIT50W", NULL, WS_POPUP | ES_MULTILINE, 0, 0, 1, 1, NULL, NULL, NULL, NULL);
	CheckIfGetLastError(!edit);
	callback.Attach(__new CTritonRtfCallback);
	CheckAlloc(callback);
	CheckIf(!SendMessageW(edit, EM_SETOLECALLBACK, 0, reinterpret_cast<LPARAM>(static_cast<IRichEditOleCallback*>(callback))), E_FAIL);
	SendMessageW(edit, EM_EXLIMITTEXT, 0, TRITON_MAX_INPUT_BYTES);
	SendMessageW(edit, EM_STREAMIN, SF_RTF, reinterpret_cast<LPARAM>(&source));
	CheckIfIgnore(source.dwError, S_FALSE);
	LONG length = static_cast<LONG>(SendMessageW(edit, EM_GETTEXTLENGTHEX, reinterpret_cast<WPARAM>(&query), 0));
	CheckIfIgnore(length <= 0 || length > TRITON_MAX_INPUT_BYTES, S_FALSE);
	CheckIf(!SendMessageW(edit, EM_GETOLEINTERFACE, 0, reinterpret_cast<LPARAM>(&ole)), E_NOINTERFACE);
	Check(ole.QueryInterface(&document));
	Check(document->Range(0, 0, &range));
	for(LONG position = 0; position < length;)
	{
		LONG count;
		LONG end;
		ULONG written;
		Check(range->SetRange(position, position));
		Check(range->Expand(tomCharFormat, &count));
		Check(range->GetEnd(&end));
		end = min(length, max(position + 1, end));
		Check(range->SetRange(position, end));
		text.Clear();
		Check(range->GetText(&text));
		CHARRANGE selection = {position, end};
		CHARFORMAT2W format;
		ZeroMemory(&format, sizeof(format));
		format.cbSize = sizeof(format);
		SendMessageW(edit, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&selection));
		SendMessageW(edit, EM_GETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&format));
		Check(AppendRtfRules(format, markup));
		Check(AppendTritonTextMarkup(markup, text, true));
		Check(markup.Write(SLP("</span>"), &written));
		CheckIf(markup.DataRemaining() > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		position = end;
	}
	hr = TritonUtf8ToBstr(reinterpret_cast<PCSTR>(markup.GetReadPtr()), markup.DataRemaining(), html);

Cleanup:
	range.Release();
	document.Release();
	ole.Release();
	if(edit)
	{
		DestroyWindow(edit);
	}
	if(module)
	{
		FreeLibrary(module);
	}
	return hr;
}

static HRESULT EncodePng (IWICImagingFactory* factory, IWICBitmapSource* source, CMemoryStream& output)
{
	HRESULT hr;
	UINT width;
	UINT height;
	TStackRef<IStream> stream;
	TStackRef<IWICFormatConverter> pixels;
	TStackRef<IWICBitmapEncoder> encoder;
	TStackRef<IWICBitmapFrameEncode> frame;
	WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
	HGLOBAL memory = NULL;
	PVOID bytes = NULL;
	STATSTG stat = {0};
	ULONG written;
	Check(source->GetSize(&width, &height));
	CheckIf(!width || !height || static_cast<ULONGLONG>(width) * height > TransferImagePixels, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	Check(factory->CreateFormatConverter(&pixels));
	Check(pixels->Initialize(source, format, WICBitmapDitherTypeNone, NULL, 0.0, WICBitmapPaletteTypeCustom));
	Check(CreateStreamOnHGlobal(NULL, TRUE, &stream));
	Check(factory->CreateEncoder(GUID_ContainerFormatPng, NULL, &encoder));
	Check(encoder->Initialize(stream, WICBitmapEncoderNoCache));
	Check(encoder->CreateNewFrame(&frame, NULL));
	Check(frame->Initialize(NULL));
	Check(frame->SetSize(width, height));
	Check(frame->SetPixelFormat(&format));
	Check(frame->WriteSource(pixels, NULL));
	Check(frame->Commit());
	Check(encoder->Commit());
	Check(stream->Stat(&stat, STATFLAG_NONAME));
	CheckIf(!stat.cbSize.QuadPart || stat.cbSize.QuadPart > TransferImageBytes, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	Check(GetHGlobalFromStream(stream, &memory));
	bytes = GlobalLock(memory);
	CheckIfGetLastError(!bytes);
	hr = output.Write(bytes, stat.cbSize.LowPart, &written);

Cleanup:
	if(bytes)
	{
		GlobalUnlock(memory);
	}
	return hr;
}

HRESULT CTritonSelectionData::InitializeImage (IWICBitmapSource* image)
{
	HRESULT hr;
	TStackRef<IWICImagingFactory> factory;
	TStackRef<IWICFormatConverter> pixels;
	BITMAPV5HEADER header = {0};
	UINT width;
	UINT height;
	ULONG written;
	PBYTE bytes;
	Check(image->GetSize(&width, &height));
	CheckIf(!width || !height || static_cast<ULONGLONG>(width) * height > TransferImagePixels, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	Check(CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
	Check(factory->CreateFormatConverter(&pixels));
	Check(pixels->Initialize(image, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, NULL, 0.0, WICBitmapPaletteTypeCustom));
	header.bV5Size = sizeof(header);
	header.bV5Width = width;
	header.bV5Height = -static_cast<LONG>(height);
	header.bV5Planes = 1;
	header.bV5BitCount = 32;
	header.bV5Compression = BI_BITFIELDS;
	header.bV5SizeImage = 4 * width * height;
	header.bV5RedMask = 0x00ff0000;
	header.bV5GreenMask = 0x0000ff00;
	header.bV5BlueMask = 0x000000ff;
	header.bV5AlphaMask = 0xff000000;
	header.bV5CSType = LCS_sRGB;
	header.bV5Intent = LCS_GM_IMAGES;
	Check(m_dib.Write(&header, sizeof(header), &written));
	Check(m_dib.WriteAdvance(&bytes, header.bV5SizeImage));
	Check(pixels->CopyPixels(NULL, 4 * width, header.bV5SizeImage, bytes));
	if(m_pngFormat)
	{
		EncodePng(factory, image, m_png);
	}

Cleanup:
	return hr;
}

HRESULT CopyTritonClipboardImage (IWICBitmapSource* image)
{
	HRESULT hr;
	TStackRef<CTritonSelectionData> data;
	data.Attach(__new CTritonSelectionData);
	CheckAlloc(data);
	Check(data->InitializeImage(image));
	hr = SetTritonClipboard(data);

Cleanup:
	return hr;
}

HRESULT CTritonSelectionData::InitializeObject (BSTR markup, IWICBitmapSource* image)
{
	HRESULT hr = S_OK;
	if(m_htmlFormat && SysStringLen(markup))
	{
		Check(BuildHtml(markup));
	}
	if(image)
	{
		hr = InitializeImage(image);
		CheckIf(FAILED(hr) && !m_html.DataRemaining(), hr);
		if(FAILED(hr))
		{
			m_dib.Reset();
			hr = S_OK;
		}
	}
	CheckIf(!m_html.DataRemaining() && !m_dib.DataRemaining(), OLECMDERR_E_DISABLED);

Cleanup:
	return hr;
}

HRESULT CreateTritonObjectData (BSTR markup, IWICBitmapSource* image, IDataObject** object)
{
	HRESULT hr;
	TStackRef<CTritonSelectionData> data;
	CheckIf(!object, E_POINTER);
	*object = NULL;
	data.Attach(__new CTritonSelectionData);
	CheckAlloc(data);
	Check(data->InitializeObject(markup, image));
	*object = data.Detach();

Cleanup:
	return hr;
}

static HRESULT WrapDib (const BYTE* bytes, ULONG size, CMemoryStream& bitmap)
{
	HRESULT hr;
	BITMAPINFOHEADER header;
	BITMAPFILEHEADER file = {0};
	ULONG written;
	CheckIf(size < sizeof(header), E_INVALIDARG);
	CopyMemory(&header, bytes, sizeof(header));
	CheckIf(header.biSize < sizeof(header) || header.biSize > sizeof(BITMAPV5HEADER) || header.biSize > size ||
		header.biPlanes != 1 || header.biWidth <= 0 || !header.biHeight || LONG_MIN == header.biHeight, E_INVALIDARG);
	UINT depth = header.biBitCount;
	CheckIf(1 != depth && 4 != depth && 8 != depth && 16 != depth && 24 != depth && 32 != depth, E_INVALIDARG);
	CheckIf(BI_RGB != header.biCompression && (BI_BITFIELDS != header.biCompression || (16 != depth && 32 != depth)), E_INVALIDARG);
	UINT width = static_cast<UINT>(header.biWidth);
	UINT height = static_cast<UINT>(header.biHeight < 0 ? -header.biHeight : header.biHeight);
	CheckIf(static_cast<ULONGLONG>(width) * height > TransferImagePixels, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	ULONGLONG row = ((static_cast<ULONGLONG>(width) * depth + 31) / 32) * 4;
	ULONGLONG colors = header.biClrUsed ? header.biClrUsed : (depth <= 8 ? (1u << depth) : 0);
	ULONGLONG pixel = header.biSize + colors * sizeof(RGBQUAD);
	if(BI_BITFIELDS == header.biCompression && header.biSize == sizeof(header))
	{
		pixel += 3 * sizeof(DWORD);
	}
	CheckIf(pixel > size || row * height > size - pixel, E_INVALIDARG);
	file.bfType = 0x4d42;
	file.bfSize = sizeof(file) + size;
	file.bfOffBits = sizeof(file) + static_cast<DWORD>(pixel);
	Check(bitmap.Write(&file, sizeof(file), &written));
	hr = bitmap.Write(bytes, size, &written);

Cleanup:
	return hr;
}

static HRESULT ReadImage (const STGMEDIUM& medium, CLIPFORMAT format, CMemoryStream& png)
{
	HRESULT hr;
	TStackRef<IWICImagingFactory> factory;
	TStackRef<IWICBitmap> bitmap;
	TStackRef<IWICBitmapDecoder> decoder;
	TStackRef<IWICBitmapFrameDecode> frame;
	TStackRef<IWICStream> stream;
	CMemoryStream wrapped;
	const BYTE* bytes = NULL;
	Check(CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
	if(TYMED_GDI == medium.tymed)
	{
		BITMAP info = {0};
		CheckIfGetLastError(!GetObjectW(medium.hBitmap, sizeof(info), &info));
		CheckIf(info.bmWidth <= 0 || info.bmHeight <= 0 ||
			static_cast<ULONGLONG>(info.bmWidth) * info.bmHeight > TransferImagePixels, E_INVALIDARG);
		Check(factory->CreateBitmapFromHBITMAP(medium.hBitmap, NULL, WICBitmapIgnoreAlpha, &bitmap));
		hr = EncodePng(factory, bitmap, png);
		goto Cleanup;
	}
	SIZE_T size = GlobalSize(medium.hGlobal);
	CheckIf(!size || size > TransferImageBytes, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	bytes = static_cast<const BYTE*>(GlobalLock(medium.hGlobal));
	CheckIfGetLastError(!bytes);
	Check(factory->CreateStream(&stream));
	if(CF_DIB == format || CF_DIBV5 == format)
	{
		Check(WrapDib(bytes, static_cast<ULONG>(size), wrapped));
		Check(stream->InitializeFromMemory(const_cast<PBYTE>(wrapped.GetReadPtr()), wrapped.DataRemaining()));
		Check(factory->CreateDecoderFromStream(stream, NULL, WICDecodeMetadataCacheOnDemand, &decoder));
	}
	else
	{
		Check(stream->InitializeFromMemory(const_cast<PBYTE>(bytes), static_cast<DWORD>(size)));
		Check(factory->CreateDecoderFromStream(stream, NULL, WICDecodeMetadataCacheOnDemand, &decoder));
		GUID container;
		Check(decoder->GetContainerFormat(&container));
		CheckIf(GUID_ContainerFormatPng != container, E_INVALIDARG);
	}
	Check(decoder->GetFrame(0, &frame));
	hr = EncodePng(factory, frame, png);

Cleanup:
	frame.Release();
	decoder.Release();
	stream.Release();
	if(bytes)
	{
		GlobalUnlock(medium.hGlobal);
	}
	return hr;
}

HRESULT ReadTritonTransfer (IDataObject* object, TritonTransfer& transfer)
{
	HRESULT hr = S_FALSE;
	CLIPFORMAT html = HtmlFormat();
	CLIPFORMAT rtf = RtfFormat();
	CLIPFORMAT png = PngFormat();
	const CLIPFORMAT formats[] = {html, rtf, png, CF_DIBV5, CF_DIB, CF_BITMAP, CF_UNICODETEXT, CF_TEXT};
	for(UINT i = 0; i < ARRAYSIZE(formats); i++)
	{
		CLIPFORMAT format = formats[i];
		if(!format)
		{
			continue;
		}
		DWORD type = CF_BITMAP == format ? TYMED_GDI : TYMED_HGLOBAL;
		FORMATETC query = TransferFormat(format, type);
		STGMEDIUM medium = {0};
		hr = object->GetData(&query, &medium);
		if(FAILED(hr))
		{
			if(E_OUTOFMEMORY == hr)
			{
				goto Cleanup;
			}
			continue;
		}
		hr = S_FALSE;
		if(type == medium.tymed && medium.hGlobal)
		{
			if(png == format || CF_DIBV5 == format || CF_DIB == format || CF_BITMAP == format)
			{
				hr = ReadImage(medium, format, transfer.image);
			}
			else
			{
				SIZE_T size = GlobalSize(medium.hGlobal);
				const BYTE* bytes = static_cast<const BYTE*>(GlobalLock(medium.hGlobal));
				if(bytes)
				{
					if(html == format)
					{
						hr = ReadHtml(reinterpret_cast<PCSTR>(bytes), size, &transfer.text);
					}
					else if(rtf == format)
					{
						hr = ReadRtf(bytes, size, &transfer.text);
					}
					else
					{
						hr = ReadText(bytes, size, CF_UNICODETEXT == format, &transfer.text);
					}
					GlobalUnlock(medium.hGlobal);
				}
			}
		}
		ReleaseStgMedium(&medium);
		if(S_OK == hr)
		{
			transfer.html = html == format || rtf == format;
			goto Cleanup;
		}
		CheckIf(E_OUTOFMEMORY == hr, hr);
		transfer.text.Clear();
		transfer.image.Reset();
	}
	hr = S_FALSE;

Cleanup:
	return hr;
}

HRESULT MakeTritonImageDataUrl (const CMemoryStream& png, BSTR* url)
{
	HRESULT hr;
	CMemoryStream encoded;
	ULONG written;
	CheckIf(png.DataRemaining() > 5 * 1024 * 1024, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	Check(encoded.Write(SLP("data:image/png;base64,"), &written));
	Check(StreamCoding::EncodeBase64(png.GetReadPtr(), png.DataRemaining(), &encoded, NULL));
	hr = TritonUtf8ToBstr(reinterpret_cast<PCSTR>(encoded.GetReadPtr()), encoded.DataRemaining(), url);

Cleanup:
	return hr;
}

HRESULT DecodeTritonTransferImage (BSTR url, CMemoryStream& png)
{
	HRESULT hr;
	TStackRef<IWICImagingFactory> factory;
	TStackRef<IWICStream> stream;
	TStackRef<IWICBitmapDecoder> decoder;
	TStackRef<IWICBitmapFrameDecode> frame;
	CMemoryStream bytes;
	WCHAR type[96];
	GUID container;
	Check(ReadTritonDataUrl(url, bytes, type, ARRAYSIZE(type)));
	CheckIf(0 != lstrcmpiW(type, L"image/png") || !bytes.DataRemaining() ||
		bytes.DataRemaining() > TransferImageBytes, E_INVALIDARG);
	Check(CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
	Check(factory->CreateStream(&stream));
	Check(stream->InitializeFromMemory(const_cast<PBYTE>(bytes.GetReadPtr()), bytes.DataRemaining()));
	Check(factory->CreateDecoderFromStream(stream, NULL, WICDecodeMetadataCacheOnDemand, &decoder));
	Check(decoder->GetContainerFormat(&container));
	CheckIf(GUID_ContainerFormatPng != container, E_INVALIDARG);
	Check(decoder->GetFrame(0, &frame));
	hr = EncodePng(factory, frame, png);

Cleanup:
	frame.Release();
	decoder.Release();
	stream.Release();
	return hr;
}
