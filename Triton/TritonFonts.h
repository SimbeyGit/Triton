#pragma once

class CTritonResources;

struct TritonLoadedFont
{
	sysint resource;
	IDWriteFactory* pFactory;
	IDWriteFontFileLoader* pLoader;
	IDWriteFontCollection* pCollection;
	ULONG cbDecoded;
	WCHAR family[128];
};

HRESULT LoadTritonFont (IDWriteFactory* pFactory, CTritonResources* pResources, sysint resource, TritonLoadedFont& font,
	ULONG cbLimit = 8 * 1024 * 1024);
VOID ReleaseTritonFont (TritonLoadedFont& font);
