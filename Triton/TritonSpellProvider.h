#pragma once

#include "Library\Core\BaseUnknown.h"
#include "Library\Core\Array.h"

enum
{
	TritonSpellLanguageLength = 85,
	TritonSpellMaxLanguages = 128,
	TritonSpellWordLimit = 256,
	TritonSpellSuggestionLimit = 12,
	TritonSpellIssueLimit = 2048
};

struct TritonSpellDictionaries
{
	UINT count;
	WCHAR tags[TritonSpellMaxLanguages][TritonSpellLanguageLength];

	INT Find (PCWSTR tag) const;
	HRESULT Add (PCWSTR tag);
};

struct TritonSpellIssue
{
	UINT start;
	UINT length;
	bool hasReplacement;
	WCHAR replacement[TritonSpellWordLimit + 1];
};

struct TritonSpellSuggestions
{
	UINT count;
	WCHAR words[TritonSpellSuggestionLimit][TritonSpellWordLimit + 1];
};

class CTritonSpellProvider : public CBaseUnknown
{
public:
	virtual HRESULT VirtualQueryInterface (REFIID, PVOID* result)
	{
		*result = NULL;
		return E_NOINTERFACE;
	}

	virtual HRESULT ReadDictionaries (TritonSpellDictionaries& dictionaries) = 0;
	virtual HRESULT UseDictionary (PCWSTR tag) = 0;
	virtual HRESULT CheckText (PCWSTR text, const volatile LONG& cancel, TArray<TritonSpellIssue>& issues) = 0;
	virtual HRESULT Suggest (PCWSTR word, TritonSpellSuggestions& suggestions) = 0;
	virtual HRESULT AddWord (PCWSTR word) = 0;
};

HRESULT CreateTritonSpellProvider (CTritonSpellProvider** result);
