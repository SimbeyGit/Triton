#include <windows.h>
#include <strsafe.h>
#include "TritonPrintDecorations.h"
#include "Library\Core\MemoryStream.h"

static HRESULT AppendDecorationText (CMemoryStream& text, PCWSTR value, UINT length)
{
	const UINT maxCharacters = 4096;
	UINT available = maxCharacters - text.TDataRemaining<WCHAR>();
	UINT count = min(length, available);
	ULONG written;
	if(count && count < length && IS_HIGH_SURROGATE(value[count - 1]))
	{
		count--;
	}
	return count ? text.TWrite(value, count, &written) : S_OK;
}

HRESULT CTritonPrintDecorations::Capture (BSTR header, BSTR footer, BSTR title, BSTR url)
{
	HRESULT hr = S_OK;
	SYSTEMTIME local;
	WCHAR text[256];
	const BSTR formats[] = {header, footer};
	const BSTR metadata[] = {title, url};
	bool fields = false;
	for(UINT i = 0; i < ARRAYSIZE(formats); i++)
	{
		UINT length = SysStringLen(formats[i]);
		CheckIf(length > 32768, E_INVALIDARG);
		if(length)
		{
			m_format[i].Attach(SysAllocStringLen(formats[i], length));
			CheckAlloc(m_format[i]);
			fields = true;
		}
	}
	CheckIfIgnore(!fields, S_OK);
	for(UINT i = 0; i < ARRAYSIZE(metadata); i++)
	{
		if(metadata[i])
		{
			m_value[i].Attach(SysAllocStringLen(metadata[i], SysStringLen(metadata[i])));
			CheckAlloc(m_value[i]);
		}
	}
	GetLocalTime(&local);
	for(UINT i = 0; i < 4; i++)
	{
		INT length = i < 2 ? GetDateFormatW(LOCALE_USER_DEFAULT, i ? DATE_LONGDATE : DATE_SHORTDATE, &local, NULL, text, ARRAYSIZE(text)) :
			GetTimeFormatW(LOCALE_USER_DEFAULT, 3 == i ? TIME_FORCE24HOURFORMAT | TIME_NOTIMEMARKER : 0, &local, NULL, text, ARRAYSIZE(text));
		CheckIfGetLastError(!length);
		m_value[2 + i].Attach(SysAllocStringLen(text, length - 1));
		CheckAlloc(m_value[2 + i]);
	}

Cleanup:
	return hr;
}

bool CTritonPrintDecorations::HasBand (UINT band) const
{
	return 0 != SysStringLen(m_format[band]);
}

HRESULT CTritonPrintDecorations::Expand (UINT band, UINT page, UINT pages, CStackBSTR (&slots)[3]) const
{
	HRESULT hr = S_OK;
	CMemoryStream text[3];
	PCWSTR format = m_format[band];
	UINT length = SysStringLen(m_format[band]);
	UINT slot = 0;
	static const WCHAR codes[] = L"wudDtT";
	for(UINT i = 0; i < length; i++)
	{
		if(L'&' == format[i] && i + 1 < length)
		{
			WCHAR token = format[i + 1];
			if(L'&' == token)
			{
				i++;
			}
			else if(L'b' == token && slot < 2)
			{
				slot++;
				i++;
				continue;
			}
			else if(L'p' == token || L'P' == token)
			{
				WCHAR number[20];
				PWSTR end;
				Check(StringCchPrintfExW(number, ARRAYSIZE(number), &end, NULL, 0, L"%u", L'p' == token ? page : pages));
				Check(AppendDecorationText(text[slot], number, static_cast<UINT>(end - number)));
				i++;
				continue;
			}
			else
			{
				UINT key = 0;
				while(key < ARRAYSIZE(m_value) && codes[key] != token)
				{
					key++;
				}
				if(key < ARRAYSIZE(m_value))
				{
					Check(AppendDecorationText(text[slot], m_value[key], SysStringLen(m_value[key])));
					i++;
					continue;
				}
			}
		}
		UINT characters = IS_HIGH_SURROGATE(format[i]) && i + 1 < length && IS_LOW_SURROGATE(format[i + 1]) ? 2 : 1;
		Check(AppendDecorationText(text[slot], format + i, characters));
		i += characters - 1;
	}
	for(UINT i = 0; i <= slot; i++)
	{
		UINT destination = 1 == slot && 1 == i ? 2 : i;
		UINT count = text[i].TDataRemaining<WCHAR>();
		if(count)
		{
			slots[destination].Attach(SysAllocStringLen(text[i].TGetReadPtr<WCHAR>(), count));
			CheckAlloc(slots[destination]);
		}
	}

Cleanup:
	return hr;
}
