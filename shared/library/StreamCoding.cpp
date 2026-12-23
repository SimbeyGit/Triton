#include <windows.h>
#include "Core\Assert.h"
#include "Util\Formatting.h"
#include "StreamCoding.h"

namespace StreamCoding
{
	///////////////////////////////////////////////////////////////////////////
	// Abstract Base64 Encoder and Decoder
	///////////////////////////////////////////////////////////////////////////

	HRESULT WINAPI Base64Encoder (PCSTR pcszBase64, const BYTE* pcbData, INT cbData, ISequentialStream* pStream, __out_opt DWORD* pcbStream, bool fIncludePadding)
	{
		HRESULT hr = S_FALSE;
		BYTE a, b, c, d, bBuffer[4];
		INT enclen, remlen;
		ULONG cb, cbTotal = 0;

		enclen = cbData / 3;
		remlen = cbData - 3 * enclen;

		for(INT i = 0; i < enclen; i++)
		{
			a = (pcbData[0]>>2);
			b = (pcbData[0]<<4)&0x30;
			b |= (pcbData[1]>>4);
			c = (pcbData[1]<<2)&0x3c;
			c |= (pcbData[2]>>6);
			d = pcbData[2]&0x3f;
			pcbData += 3;

			bBuffer[0] = pcszBase64[a];
			bBuffer[1] = pcszBase64[b];
			bBuffer[2] = pcszBase64[c];
			bBuffer[3] = pcszBase64[d];
			Check(pStream->Write(bBuffer, sizeof(bBuffer), &cb));
			cbTotal += cb;
		}

		if(1 == remlen)
		{
			a = (pcbData[0]>>2);
			b = (pcbData[0]<<4)&0x30;

			bBuffer[0] = pcszBase64[a];
			bBuffer[1] = pcszBase64[b];

			if(fIncludePadding)
			{
				bBuffer[2] = '=';
				bBuffer[3] = '=';
				Check(pStream->Write(bBuffer, sizeof(bBuffer), &cb));
			}
			else
				Check(pStream->Write(bBuffer, 2, &cb));

			cbTotal += cb;
		}
		else if(2 == remlen)
		{
			a = (pcbData[0]>>2);
			b = (pcbData[0]<<4)&0x30;
			b |= (pcbData[1]>>4);
			c = (pcbData[1]<<2)&0x3c;

			bBuffer[0] = pcszBase64[a];
			bBuffer[1] = pcszBase64[b];
			bBuffer[2] = pcszBase64[c];

			if(fIncludePadding)
			{
				bBuffer[3] = '=';
				Check(pStream->Write(bBuffer, sizeof(bBuffer), &cb));
			}
			else
				Check(pStream->Write(bBuffer, 3, &cb));

			cbTotal += cb;
		}

		if(pcbStream)
			*pcbStream = cbTotal;

	Cleanup:
		return hr;
	}

	HRESULT WINAPI Base64Decoder (PCSTR pcszBase64, PCSTR pcszData, INT cchData, ISequentialStream* pStream, __out_opt DWORD* pcbStream)
	{
		HRESULT hr = S_FALSE;
		INT state = 0;
		CHAR chTemp = '\0';
		DWORD cbTotal = 0;
		ULONG cbBuffer = 0;
		BYTE bBuffer[64];

		for(INT i = 0; i < cchData; i++)
		{
			CHAR ch = pcszData[i];

			if('=' == ch)
				break;

			PCSTR pos = TStrChr(pcszBase64, ch);
			if(NULL == pos)
			{
				CheckIf(!Formatting::IsSpace(ch), E_INVALIDARG);
				continue;
			}

			if(0 == state)
			{
				chTemp = (CHAR)((pos - pcszBase64) << 2);
				state = 1;
			}
			else
			{
				switch(state)
				{
				case 1:
					chTemp |= (CHAR)((pos - pcszBase64) >> 4);
					bBuffer[cbBuffer++] = chTemp;
					chTemp = (CHAR)(((pos - pcszBase64) & 0x0f) << 4);
					state = 2;
					break;
				case 2:
					chTemp |= (CHAR)((pos - pcszBase64) >> 2);
					bBuffer[cbBuffer++] = chTemp;
					chTemp = (CHAR)(((pos - pcszBase64) & 0x03) << 6);
					state = 3;
					break;
				case 3:
					chTemp |= (CHAR)(pos - pcszBase64);
					bBuffer[cbBuffer++] = chTemp;
					state = 0;
					break;
				}

				if(ARRAYSIZE(bBuffer) == cbBuffer)
				{
					Check(pStream->Write(bBuffer, cbBuffer, &cbBuffer));
					cbTotal += cbBuffer;
					cbBuffer = 0;
				}
			}
		}

		if(0 < cbBuffer)
		{
			Check(pStream->Write(bBuffer, cbBuffer, &cbBuffer));
			cbTotal += cbBuffer;
		}

		if(pcbStream)
			*pcbStream = cbTotal;

	Cleanup:
		return hr;
	}

	HRESULT WINAPI EncodeBase64 (const BYTE* pcbData, INT cbData, ISequentialStream* pStream, __out_opt DWORD* pcbStream)
	{
		return Base64Encoder(Formatting::c_szBase64, pcbData, cbData, pStream, pcbStream);
	}

	HRESULT WINAPI DecodeBase64 (PCSTR pcszData, INT cchData, ISequentialStream* pStream, __out_opt DWORD* pcbStream)
	{
		return Base64Decoder(Formatting::c_szBase64, pcszData, cchData, pStream, pcbStream);
	}
}
