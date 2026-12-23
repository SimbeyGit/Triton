#include <windows.h>
#include <stdio.h>
#include "Library\Core\CoreDefs.h"
#include "Library\Core\MemoryStream.h"
#include "Library\StreamCoding.h"

static HRESULT TestBase64 (const BYTE* data, INT bytes, PCSTR expected, INT length)
{
	HRESULT hr;
	CMemoryStream encoded;
	CMemoryStream decoded;
	DWORD count;
	Check(StreamCoding::EncodeBase64(data, bytes, &encoded, &count));
	CheckIf(count != static_cast<DWORD>(length) || count != encoded.DataRemaining(), E_FAIL);
	CheckIf(memcmp(encoded.GetReadPtr(), expected, length), E_FAIL);
	Check(StreamCoding::DecodeBase64(expected, length, &decoded, &count));
	CheckIf(count != static_cast<DWORD>(bytes) || count != decoded.DataRemaining(), E_FAIL);
	CheckIf(memcmp(decoded.GetReadPtr(), data, bytes), E_FAIL);

Cleanup:
	return hr;
}

int main ()
{
	static const BYTE binary[] = {0, 1, 255, 254, 253};
	BYTE all[256];
	HRESULT hr;
	for(UINT i = 0; i < ARRAYSIZE(all); ++i)
	{
		all[i] = static_cast<BYTE>(i);
	}
	Check(TestBase64(binary, 1, SLP("AA==")));
	Check(TestBase64(binary, 2, SLP("AAE=")));
	Check(TestBase64(binary, 3, SLP("AAH/")));
	Check(TestBase64(binary, 5, SLP("AAH//v0=")));
	Check(TestBase64(all, sizeof(all), SLP(
		"AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8gISIjJCUmJygpKissLS4vMDEyMzQ1Njc4"
		"OTo7PD0+P0BBQkNERUZHSElKS0xNTk9QUVJTVFVWV1hZWltcXV5fYGFiY2RlZmdoaWprbG1ub3Bx"
		"cnN0dXZ3eHl6e3x9fn+AgYKDhIWGh4iJiouMjY6PkJGSk5SVlpeYmZqbnJ2en6ChoqOkpaanqKmq"
		"q6ytrq+wsbKztLW2t7i5uru8vb6/wMHCw8TFxsfIycrLzM3Oz9DR0tPU1dbX2Nna29zd3t/g4eLj"
		"5OXm5+jp6uvs7e7v8PHy8/T19vf4+fr7/P3+/w==")));
	printf("PASS Base64 padding, binary data, all 256 byte values and multi-buffer decoding\n");

Cleanup:
	return FAILED(hr) ? 1 : 0;
}
