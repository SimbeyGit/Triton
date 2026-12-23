#include <windows.h>
#include <ole2.h>
#include <strsafe.h>
#include "Library\ActiveX\DLLServer.h"
#include "Library\Util\StackBSTR.h"
#include "TritonGrapheme.h"
#include "TritonSpellWork.h"
#include "TritonDocument.h"

static TritonSpellDictionaries g_dictionaries;
static INT g_preferred = -1;
static HRESULT g_dictionaryResult = E_PENDING;
static LONG g_dictionaryState = 0;
static LONG g_spellingWorkers = 0;
static LONG g_dictionaryVersions[TritonSpellMaxLanguages];
static SRWLOCK g_spellWindowsLock = SRWLOCK_INIT;
static TritonSpellWindow* g_spellWindows;

VOID RegisterTritonSpellWindow (TritonSpellWindow& window, HWND hwnd)
{
	AcquireSRWLockExclusive(&g_spellWindowsLock);
	window.hwnd = hwnd;
	window.next = g_spellWindows;
	g_spellWindows = &window;
	ReleaseSRWLockExclusive(&g_spellWindowsLock);
}

VOID UnregisterTritonSpellWindow (TritonSpellWindow& window)
{
	AcquireSRWLockExclusive(&g_spellWindowsLock);
	for(TritonSpellWindow** link = &g_spellWindows; *link; link = &(*link)->next)
	{
		if(*link == &window)
		{
			*link = window.next;
			break;
		}
	}
	ReleaseSRWLockExclusive(&g_spellWindowsLock);
}

PCWSTR TritonSpellDictionaryTag (INT dictionary)
{
	return g_dictionaries.tags[dictionary];
}

static VOID NotifyDictionaryChange (INT dictionary)
{
	InterlockedIncrement(&g_dictionaryVersions[dictionary]);
	AcquireSRWLockShared(&g_spellWindowsLock);
	for(const TritonSpellWindow* window = g_spellWindows; window; window = window->next)
	{
		PostMessageW(window->hwnd, WM_TRITON_DICTIONARY_CHANGED, 0, 0);
	}
	ReleaseSRWLockShared(&g_spellWindowsLock);
}

INT TritonSpellDictionaries::Find (PCWSTR tag) const
{
	for(UINT i = 0; i < count; i++)
	{
		if(CSTR_EQUAL == CompareStringOrdinal(tag, -1, tags[i], -1, TRUE))
		{
			return static_cast<INT>(i);
		}
	}
	return -1;
}

HRESULT TritonSpellDictionaries::Add (PCWSTR tag)
{
	HRESULT hr = S_OK;
	CheckIfIgnore(Find(tag) >= 0, S_OK);
	CheckIf(count >= TritonSpellMaxLanguages, HRESULT_FROM_WIN32(ERROR_BUFFER_OVERFLOW));
	Check(TStrCchCpy(tags[count], TritonSpellLanguageLength, tag));
	count++;

Cleanup:
	return hr;
}

static bool SamePrimaryLanguage (PCWSTR a, PCWSTR b)
{
	INT length = 0;
	while(a[length] && a[length] != L'-' && b[length] && b[length] != L'-')
	{
		length++;
	}
	return length > 0 && (!a[length] || a[length] == L'-') && (!b[length] || b[length] == L'-') &&
		CSTR_EQUAL == CompareStringOrdinal(a, length, b, length, TRUE);
}

INT SelectTritonSpellDictionary (const TritonSpellDictionaries& dictionaries, INT preferred, PCWSTR tag)
{
	if(!*tag)
	{
		return preferred;
	}
	INT exact = dictionaries.Find(tag);
	if(exact >= 0 || wcschr(tag, L'-'))
	{
		return exact;
	}
	if(preferred >= 0 && SamePrimaryLanguage(tag, dictionaries.tags[preferred]))
	{
		return preferred;
	}
	INT match = -1;
	for(UINT i = 0; i < dictionaries.count; i++)
	{
		if(SamePrimaryLanguage(tag, dictionaries.tags[i]))
		{
			if(match >= 0)
			{
				return -1;
			}
			match = i;
		}
	}
	return match;
}

static HRESULT LoadDictionaries ()
{
	HRESULT hr;
	TStackRef<CTritonSpellProvider> provider;
	WCHAR locale[TritonSpellLanguageLength] = {0};
	Check(CreateTritonSpellProvider(&provider));
	Check(provider->ReadDictionaries(g_dictionaries));
	CheckIf(!g_dictionaries.count, HRESULT_FROM_WIN32(ERROR_NOT_FOUND));
	if(GetUserDefaultLocaleName(locale, ARRAYSIZE(locale)))
	{
		g_preferred = g_dictionaries.Find(locale);
		if(g_preferred < 0)
		{
			for(UINT i = 0; i < g_dictionaries.count; i++)
			{
				if(SamePrimaryLanguage(locale, g_dictionaries.tags[i]))
				{
					g_preferred = i;
					break;
				}
			}
		}
	}
	// With no installed match for the user's language, the dialog offers an explicit choice.

Cleanup:
	return hr;
}

static DWORD WINAPI DictionaryThread (PVOID context)
{
	HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
	if(SUCCEEDED(hr))
	{
		hr = LoadDictionaries();
		CoUninitialize();
	}
	g_dictionaryResult = hr;
	InterlockedExchange(&g_dictionaryState, 2);
	DLLRelease();
	FreeLibraryAndExitThread(static_cast<HMODULE>(context), 0);
}

HRESULT GetTritonSpellDictionaries (const TritonSpellDictionaries** result, INT* preferred)
{
	HRESULT hr = E_PENDING;
	LONG state = InterlockedCompareExchange(&g_dictionaryState, 1, 0);
	if(!state)
	{
		HMODULE module;
		if(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<PCWSTR>(&DictionaryThread), &module))
		{
			DLLAddRef();
			HANDLE thread = CreateThread(NULL, 0, DictionaryThread, module, 0, NULL);
			if(thread)
			{
				CloseHandle(thread);
			}
			else
			{
				hr = HrEnsureLastError();
				DLLRelease();
				FreeLibrary(module);
			}
		}
		else
		{
			hr = HrEnsureLastError();
		}
		if(E_PENDING != hr)
		{
			InterlockedExchange(&g_dictionaryState, 0);
		}
	}
	else if(2 == state)
	{
		hr = g_dictionaryResult;
		if(SUCCEEDED(hr))
		{
			*result = &g_dictionaries;
			*preferred = g_preferred;
		}
	}
	return hr;
}

CTritonSpellWork::CTritonSpellWork () : m_done(NULL), m_module(NULL), m_cancel(0), m_result(E_PENDING), dictionary(-1), addWord(false)
{
	DLLAddRef();
	word[0] = 0;
	suggestions.count = 0;
}

CTritonSpellWork::~CTritonSpellWork ()
{
	for(sysint i = 0; i < runs.Length(); i++)
	{
		SysFreeString(runs[i].text);
	}
	if(m_done)
	{
		CloseHandle(m_done);
	}
	DLLRelease();
}

HRESULT CTritonSpellWork::VirtualQueryInterface (REFIID, PVOID* result)
{
	*result = NULL;
	return E_NOINTERFACE;
}

HRESULT CTritonDocument::StartSpellingAddition (CTritonSpellWork& addition)
{
	HRESULT hr;
	CheckIf(m_spellAddition && E_PENDING == m_spellAddition->Poll(), HRESULT_FROM_WIN32(ERROR_BUSY));
	Check(addition.Start());
	m_spellAddition.Set(&addition);

Cleanup:
	return hr;
}

VOID CTritonDocument::CancelSpellingAddition (CTritonSpellWork* addition)
{
	if(m_spellAddition && (!addition || m_spellAddition == addition))
	{
		m_spellAddition->Cancel();
		m_spellAddition.Release();
	}
}

HRESULT CTritonSpellWork::Start ()
{
	HRESULT hr;
	HANDLE thread;
	bool counted = false;
	FillMemory(m_versions, sizeof(m_versions), 0xff);
	if(dictionary >= 0)
	{
		m_versions[dictionary] = InterlockedCompareExchange(&g_dictionaryVersions[dictionary], 0, 0);
	}
	for(sysint i = 0; i < runs.Length(); i++)
	{
		INT language = runs[i].dictionary;
		if(language >= 0)
		{
			m_versions[language] = InterlockedCompareExchange(&g_dictionaryVersions[language], 0, 0);
		}
	}
	m_done = CreateEventW(NULL, TRUE, FALSE, NULL);
	CheckIfGetLastError(!m_done);
	CheckIfGetLastError(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<PCWSTR>(&Thread), &m_module));
	counted = true;
	CheckIf(InterlockedIncrement(&g_spellingWorkers) > 8, HRESULT_FROM_WIN32(ERROR_BUSY));
	AddRef();
	thread = CreateThread(NULL, 0, Thread, this, 0, NULL);
	if(!thread)
	{
		hr = HrEnsureLastError();
		Release();
		goto Cleanup;
	}
	CloseHandle(thread);
	hr = S_OK;

Cleanup:
	if(FAILED(hr))
	{
		if(counted)
		{
			InterlockedDecrement(&g_spellingWorkers);
		}
		if(m_module)
		{
			FreeLibrary(m_module);
			m_module = NULL;
		}
	}
	return hr;
}

VOID CTritonSpellWork::Cancel ()
{
	InterlockedExchange(&m_cancel, 1);
}

HRESULT CTritonSpellWork::Poll ()
{
	return WAIT_OBJECT_0 == WaitForSingleObject(m_done, 0) ? m_result : E_PENDING;
}

bool CTritonSpellWork::DictionariesCurrent () const
{
	for(UINT i = 0; i < ARRAYSIZE(m_versions); i++)
	{
		if(m_versions[i] != -1 && m_versions[i] != InterlockedCompareExchange(&g_dictionaryVersions[i], 0, 0))
		{
			return false;
		}
	}
	return true;
}

static bool SpellSeparator (WCHAR ch)
{
	return L' ' == ch || L'\t' == ch || L'\r' == ch || L'\n' == ch || 0x00a0 == ch;
}

HRESULT CTritonSpellWork::Scan (CTritonSpellProvider& provider)
{
	HRESULT hr = S_OK;
	for(sysint i = 0; i < runs.Length(); i++)
	{
		const TritonSpellInput& run = runs[i];
		if(run.dictionary < 0 || run.first >= run.last)
		{
			continue;
		}
		Check(provider.UseDictionary(g_dictionaries.tags[run.dictionary]));
		CTritonGraphemeMap graphemes;
		Check(graphemes.Build(run.text, SysStringLen(run.text)));
		for(UINT first = run.first; first < run.last;)
		{
			CheckIf(m_cancel, HRESULT_FROM_WIN32(ERROR_CANCELLED));
			UINT last = first + min(8192u, run.last - first);
			if(last < run.last)
			{
				while(last > first && !SpellSeparator(run.text[last - 1]))
				{
					last--;
				}
				if(last == first)
				{
					// A single token larger than the provider chunk cannot be reviewed.
					while(first < run.last && !SpellSeparator(run.text[first]))
					{
						first++;
					}
					continue;
				}
			}
			CStackBSTR chunk(run.text + first, last - first);
			TArray<TritonSpellIssue> issues;
			CheckAlloc(chunk);
			Check(provider.CheckText(chunk, m_cancel, issues));
			UINT previous = first;
			for(sysint j = 0; j < issues.Length(); j++)
			{
				TritonSpellFinding finding = {i, issues[j]};
				TritonSpellIssue& issue = finding.issue;
				if(!issue.length || issue.length > TritonSpellWordLimit || issue.start >= last - first ||
					issue.length > last - first - issue.start)
				{
					continue;
				}
				issue.start += first;
				UINT end = issue.start + issue.length;
				if(issue.start < previous || issue.start != graphemes.Snap(issue.start, false) || end != graphemes.Snap(end, true))
				{
					continue;
				}
				CheckIf(findings.Length() >= TritonSpellIssueLimit, HRESULT_FROM_WIN32(ERROR_BUFFER_OVERFLOW));
				Check(findings.Append(finding));
				previous = end;
			}
			first = last;
		}
	}

Cleanup:
	return hr;
}

DWORD WINAPI CTritonSpellWork::Thread (PVOID context)
{
	CTritonSpellWork* work = static_cast<CTritonSpellWork*>(context);
	HMODULE module = work->m_module;
	HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
	if(SUCCEEDED(hr))
	{
		{
			TStackRef<CTritonSpellProvider> provider;
			hr = work->m_cancel ? HRESULT_FROM_WIN32(ERROR_CANCELLED) : CreateTritonSpellProvider(&provider);
			if(SUCCEEDED(hr))
			{
				if(work->dictionary < 0)
				{
					hr = work->Scan(*provider);
				}
				else
				{
					hr = provider->UseDictionary(g_dictionaries.tags[work->dictionary]);
					if(SUCCEEDED(hr))
					{
						if(work->m_cancel || !work->DictionariesCurrent())
						{
							hr = HRESULT_FROM_WIN32(ERROR_CANCELLED);
						}
						else if(work->addWord)
						{
							hr = provider->AddWord(work->word);
							if(SUCCEEDED(hr))
							{
								NotifyDictionaryChange(work->dictionary);
							}
						}
						else
						{
							hr = provider->Suggest(work->word, work->suggestions);
						}
					}
				}
			}
		}
		CoUninitialize();
	}
	work->m_result = hr;
	InterlockedDecrement(&g_spellingWorkers);
	SetEvent(work->m_done);
	work->Release();
	FreeLibraryAndExitThread(module, 0);
}
