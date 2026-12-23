#include <windows.h>
#include <oleauto.h>
#include "Library\Core\CoreDefs.h"
#include "Library\Core\MemoryStream.h"
#include "Library\Util\TextHelpers.h"
#include "Library\Util\Formatting.h"
#include "Library\StreamCoding.h"
#include "TritonInput.h"

static const UINT c_cpWindowsLatin = 1252;

static bool IsHtmlSpace (CHAR ch)
{
	return ' ' == ch || '\t' == ch || '\r' == ch || '\n' == ch || '\f' == ch;
}

UINT TritonHtmlCodePage (PCSTR pcszLabel)
{
	static const struct
	{
		PCSTR pcszLabel;
		UINT cp;
	} encodings[] =
	{
		{"utf-8", CP_UTF8}, {"utf8", CP_UTF8}, {"utf-16", 1200}, {"utf-16le", 1200}, {"utf-16be", 1201},
		{"us-ascii", 1252}, {"iso-8859-1", 1252}, {"latin1", 1252}, {"windows-1252", 1252},
		{"windows-1250", 1250}, {"windows-1251", 1251}, {"windows-1253", 1253}, {"windows-1254", 1254},
		{"windows-1255", 1255}, {"windows-1256", 1256}, {"windows-1257", 1257}, {"windows-1258", 1258},
		{"iso-8859-2", 28592}, {"iso-8859-5", 28595}, {"iso-8859-7", 28597}, {"iso-8859-15", 28605},
		{"koi8-r", 20866}, {"shift_jis", 932}, {"shift-jis", 932}, {"windows-31j", 932}, {"euc-jp", 51932},
		{"gb2312", 936}, {"gbk", 936}, {"gb18030", 54936}, {"big5", 950}, {"euc-kr", 949}
	};
	CHAR szLabel[40];
	UINT cch = 0;
	while(IsHtmlSpace(*pcszLabel))
	{
		pcszLabel++;
	}
	while(*pcszLabel && !IsHtmlSpace(*pcszLabel))
	{
		if(cch == ARRAYSIZE(szLabel) - 1)
		{
			return 0;
		}
		szLabel[cch++] = *pcszLabel++;
	}
	szLabel[cch] = '\0';
	while(IsHtmlSpace(*pcszLabel))
	{
		pcszLabel++;
	}
	if(!*pcszLabel)
	{
		for(UINT i = 0; i < ARRAYSIZE(encodings); i++)
		{
			if(0 == lstrcmpiA(szLabel, encodings[i].pcszLabel))
			{
				return encodings[i].cp;
			}
		}
	}
	return 0;
}

UINT TritonContentTypeCodePage (PCSTR pcszType)
{
	PCSTR pcszField = TStrChr(pcszType, ';');
	while(pcszField)
	{
		pcszField++;
		while(IsHtmlSpace(*pcszField))
		{
			pcszField++;
		}
		bool fCharset = 0 != TStrMatchLeftIChecked(pcszField, SLP("charset"));
		if(fCharset)
		{
			pcszField += StaticLength("charset");
			while(IsHtmlSpace(*pcszField))
			{
				pcszField++;
			}
			fCharset = '=' == *pcszField;
		}
		if('=' == *pcszField)
		{
			pcszField++;
		}
		while(IsHtmlSpace(*pcszField))
		{
			pcszField++;
		}
		const CHAR chQuote = ('"' == *pcszField || '\'' == *pcszField) ? *pcszField++ : '\0';
		PCSTR pcszEnd = pcszField;
		while(*pcszEnd && (chQuote ? *pcszEnd != chQuote : ';' != *pcszEnd))
		{
			pcszEnd++;
		}
		CHAR szLabel[40];
		if(fCharset && pcszEnd - pcszField < ARRAYSIZE(szLabel) && (!chQuote || *pcszEnd))
		{
			CopyMemory(szLabel, pcszField, pcszEnd - pcszField);
			szLabel[pcszEnd - pcszField] = '\0';
			UINT cp = TritonHtmlCodePage(szLabel);
			if(cp)
			{
				return cp;
			}
		}
		pcszField = TStrChr(pcszEnd, ';');
	}
	return 0;
}

HRESULT DecodeTritonText (const BYTE* pb, ULONG cb, PCWSTR pcwzContentType, BSTR* pbstrSource,
	PFNTRITONCHARSETSNIFFER pfnSniff)
{
	HRESULT hr;
	UINT cp = 0;
	PWSTR pwzText = NULL;
	INT cchText = 0;
	CHAR szContentType[256];
	CheckIf(!pbstrSource, E_POINTER);
	*pbstrSource = NULL;
	if(cb)
	{
		if(cb >= 3 && 0xEF == pb[0] && 0xBB == pb[1] && 0xBF == pb[2])
		{
			cb -= 3;
			pb += 3;
			cp = CP_UTF8;
		}
		else if(cb >= 2 && ((0xFF == pb[0] && 0xFE == pb[1]) || (0xFE == pb[0] && 0xFF == pb[1])))
		{
			cp = 0xFF == pb[0] ? 1200 : 1201;
			cb -= 2;
			pb += 2;
		}
		else
		{
			if(pcwzContentType && WideCharToMultiByte(CP_UTF8, 0, pcwzContentType, -1, szContentType, ARRAYSIZE(szContentType), NULL, NULL))
			{
				cp = TritonContentTypeCodePage(szContentType);
			}
			if(!cp && pfnSniff)
			{
				cp = pfnSniff(pb, cb);
			}
			if(!cp)
			{
				cp = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, reinterpret_cast<PCSTR>(pb), cb, NULL, 0) ?
					CP_UTF8 : c_cpWindowsLatin;
			}
		}
		if(cb)
		{
			if(1200 == cp || 1201 == cp)
			{
				Check(Text::AllocateUnicodeByteOrder(pb, cb, &pwzText, &cchText, 1201 == cp));
			}
			else
			{
				Check(Text::AllocateUnicodeFromCodePage(pb, cb, &pwzText, &cchText, cp));
			}
		}
	}
	*pbstrSource = SysAllocStringLen(pwzText, cchText);
	CheckAlloc(*pbstrSource);
	hr = S_OK;

Cleanup:
	SafeDeleteArray(pwzText);
	return hr;
}

// Index by the unsigned byte after percent decoding. Non-ASCII entries default to zero.
static const BYTE c_rgbBase64Digit[256] =
{
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,	// 00
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,	// 10
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1,	// 20  + /
	1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0,	// 30  0-9
	0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,	// 40  A-O
	1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0,	// 50  P-Z
	0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,	// 60  a-o
	1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0	// 70  p-z
};

HRESULT ReadTritonDataUrl (BSTR bstrUrl, CMemoryStream& stmDecoded, PWSTR pwzTypeOut, UINT cchType, ULONG limit)
{
	HRESULT hr;
	PCWSTR pwzType;
	PCWSTR pwzData;
	WCHAR wzType[256] = {0};
	const CHAR c_szHexDigits[] = "0123456789abcdefABCDEF";
	bool fBase64 = false;
	UINT padding = 0;
	PSTR pszPayload = NULL;
	INT cbUrl;
	INT cbPayload = 0;
	PCWSTR pwzEnd;
	UINT cchUrl = SysStringLen(bstrUrl);
	CMemoryStream decoded;
	CheckIf(cchUrl > 4 * TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	CheckIf(cchUrl < StaticLength(L"data:") || !TStrMatchLeftIChecked(bstrUrl, SLP(L"data:")), INET_E_INVALID_URL);
	pwzType = bstrUrl + StaticLength(L"data:");
	pwzData = TStrChr(pwzType, L',');
	CheckIf(!pwzData, INET_E_INVALID_URL);
	CheckIf(pwzData - pwzType >= ARRAYSIZE(wzType), INET_E_INVALID_URL);
	CopyMemory(wzType, pwzType, (pwzData - pwzType) * sizeof(WCHAR));
	PCWSTR pwzSuffix = TStrRChr(wzType, L';');
	if(pwzSuffix && 0 == lstrcmpiW(pwzSuffix, L";base64"))
	{
		fBase64 = true;
		wzType[pwzSuffix - wzType] = L'\0';
	}
	pwzData++;
	pwzEnd = TStrChr(pwzData, L'#');
	if(!pwzEnd)
	{
		pwzEnd = bstrUrl + cchUrl;
	}
	if(pwzEnd != pwzData)
	{
		INT cch = static_cast<INT>(pwzEnd - pwzData);
		cbUrl = WideCharToMultiByte(CP_UTF8, 0, pwzData, cch, NULL, 0, NULL, NULL);
		CheckIfGetLastError(!cbUrl);
		CheckIf(cbUrl > 4 * TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		pszPayload = __new CHAR[cbUrl];
		CheckAlloc(pszPayload);
		CheckIfGetLastError(!WideCharToMultiByte(CP_UTF8, 0, pwzData, cch, pszPayload, cbUrl, NULL, NULL));
		for(INT i = 0; i < cbUrl; i++)
		{
			CHAR ch = pszPayload[i];
			if('%' == ch && i + 2 < cbUrl && pszPayload[i + 1] && pszPayload[i + 2] &&
				TStrChr(c_szHexDigits, pszPayload[i + 1]) && TStrChr(c_szHexDigits, pszPayload[i + 2]))
			{
				ch = static_cast<CHAR>(Formatting::THexToLong(pszPayload + i + 1, 2));
				i += 2;
			}
			if(fBase64)
			{
				if(c_rgbBase64Digit[static_cast<BYTE>(ch)])
				{
					CheckIf(padding, INET_E_INVALID_URL);
				}
				else if('=' == ch)
				{
					++padding;
					CheckIf(padding > 2, INET_E_INVALID_URL);
				}
				else
				{
					CheckIf(!IsHtmlSpace(ch), INET_E_INVALID_URL);
					continue;
				}
			}
			pszPayload[cbPayload++] = ch;
		}
	}
	if(fBase64 && cbPayload)
	{
		// The compacted payload contains only digits and optional trailing padding.
		const ULONG digits = cbPayload - padding;
		CheckIf(1 == (digits & 3) || (padding && (cbPayload & 3)), INET_E_INVALID_URL);
		CheckIf((digits * 3) / 4 > limit, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		Check(StreamCoding::DecodeBase64(pszPayload, cbPayload, &decoded, NULL));
	}
	else if(cbPayload)
	{
		ULONG written;
		CheckIf(static_cast<ULONG>(cbPayload) > limit, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		Check(decoded.Write(pszPayload, cbPayload, &written));
	}
	Check(TStrCchCpy(pwzTypeOut, cchType, wzType));
	stmDecoded.Swap(decoded);

Cleanup:
	SafeDeleteArray(pszPayload);
	return hr;
}

