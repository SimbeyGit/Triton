#pragma once

#include "TritonSpellProvider.h"

// Worker inputs own copies of text and use dictionary indices into the immutable cache.
struct TritonSpellInput
{
	BSTR text;
	INT dictionary;
	UINT first;
	UINT last;
};

struct TritonSpellFinding
{
	sysint run;
	TritonSpellIssue issue;
};

HRESULT GetTritonSpellDictionaries (const TritonSpellDictionaries** result, INT* preferred);
INT SelectTritonSpellDictionary (const TritonSpellDictionaries& dictionaries, INT preferred, PCWSTR tag);

enum { WM_TRITON_DICTIONARY_CHANGED = WM_APP + 4 };
struct TritonSpellWindow
{
	HWND hwnd;
	TritonSpellWindow* next;
};
VOID RegisterTritonSpellWindow (TritonSpellWindow& window, HWND hwnd);
VOID UnregisterTritonSpellWindow (TritonSpellWindow& window);
PCWSTR TritonSpellDictionaryTag (INT dictionary);

class CTritonSpellWork : public CBaseUnknown
{
	static DWORD WINAPI Thread (PVOID context);
	HRESULT Scan (CTritonSpellProvider& provider);
	HANDLE m_done;
	HMODULE m_module;
	volatile LONG m_cancel;
	HRESULT m_result;
	LONG m_versions[TritonSpellMaxLanguages];

public:
	TArray<TritonSpellInput> runs;
	TArray<TritonSpellFinding> findings;
	TritonSpellSuggestions suggestions;
	WCHAR word[TritonSpellWordLimit + 1];
	INT dictionary;
	bool addWord;

	CTritonSpellWork ();
	~CTritonSpellWork ();
	virtual HRESULT VirtualQueryInterface (REFIID iid, PVOID* result);
	HRESULT Start ();
	VOID Cancel ();
	HRESULT Poll ();
	bool DictionariesCurrent () const;
};
