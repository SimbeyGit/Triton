#pragma once

enum { TRITON_MAX_INPUT_BYTES = 8 * 1024 * 1024, TRITON_DOCUMENT_TIMEOUT_MS = 30000 };

typedef UINT (*PFNTRITONCHARSETSNIFFER)(const BYTE*, ULONG);

UINT TritonHtmlCodePage (PCSTR label);
UINT TritonContentTypeCodePage (PCSTR type);
UINT SniffTritonHtmlCodePage (const BYTE* pb, ULONG cb);
HRESULT DecodeTritonText (const BYTE* pb, ULONG cb, PCWSTR pcwzContentType, BSTR* pbstrSource,
	PFNTRITONCHARSETSNIFFER pfnSniff = NULL);
