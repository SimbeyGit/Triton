#ifndef	_H_STREAMCODING
#define	_H_STREAMCODING

namespace StreamCoding
{
	HRESULT WINAPI Base64Encoder (PCSTR pcszBase64 /* Must be 64 characters! */, const BYTE* pcbData, INT cbData, ISequentialStream* pStream, __out_opt DWORD* pcbStream, bool fIncludePadding = true);
	HRESULT WINAPI Base64Decoder (PCSTR pcszBase64 /* Must be 64 characters! */, PCSTR pcszData, INT cchData, ISequentialStream* pStream, __out_opt DWORD* pcbStream);

	HRESULT WINAPI EncodeBase64 (const BYTE* pcbData, INT cbData, ISequentialStream* pStream, __out_opt DWORD* pcbStream);
	HRESULT WINAPI DecodeBase64 (PCSTR pcszData, INT cchData, ISequentialStream* pStream, __out_opt DWORD* pcbStream);
};

#endif
