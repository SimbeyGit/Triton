#include <windows.h>
#include <ole2.h>
#include <strsafe.h>
#include "Library\Core\StringCore.h"
#include "TritonSpellProvider.h"

// Prefixes of the spellcheck.h interfaces. The VC9 SDK predates these declarations.
namespace
{
	enum CorrectiveAction
	{
		ActionNone, ActionSuggestions, ActionReplace, ActionDelete
	};

	MIDL_INTERFACE("B7C82D61-FBE8-4B47-9B27-6C0D2E0DE0A3") ISpellingError : public IUnknown
	{
		virtual HRESULT STDMETHODCALLTYPE get_StartIndex (ULONG* index) = 0;
		virtual HRESULT STDMETHODCALLTYPE get_Length (ULONG* length) = 0;
		virtual HRESULT STDMETHODCALLTYPE get_CorrectiveAction (CorrectiveAction* action) = 0;
		virtual HRESULT STDMETHODCALLTYPE get_Replacement (PWSTR* replacement) = 0;
	};

	MIDL_INTERFACE("803E3BD4-2828-4410-8290-418D1D73C762") IEnumSpellingError : public IUnknown
	{
		virtual HRESULT STDMETHODCALLTYPE Next (ISpellingError** error) = 0;
	};

	MIDL_INTERFACE("B6FD0B71-E2BC-4653-8D05-F197E412770B") ISpellChecker : public IUnknown
	{
		virtual HRESULT STDMETHODCALLTYPE get_LanguageTag (PWSTR* tag) = 0;
		virtual HRESULT STDMETHODCALLTYPE CheckText (PCWSTR text, IEnumSpellingError** errors) = 0;
		virtual HRESULT STDMETHODCALLTYPE Suggest (PCWSTR word, IEnumString** words) = 0;
		virtual HRESULT STDMETHODCALLTYPE Add (PCWSTR word) = 0;
	};

	MIDL_INTERFACE("8E018A9D-2415-4677-BF08-794EA61F94BB") ISpellCheckerFactory : public IUnknown
	{
		virtual HRESULT STDMETHODCALLTYPE get_SupportedLanguages (IEnumString** languages) = 0;
		virtual HRESULT STDMETHODCALLTYPE IsSupported (PCWSTR tag, BOOL* supported) = 0;
		virtual HRESULT STDMETHODCALLTYPE CreateSpellChecker (PCWSTR tag, ISpellChecker** checker) = 0;
	};

	struct __declspec(uuid("7AB36653-1796-484B-BDFA-E74F1DB7C1DC")) SpellCheckerFactory;

	class CWindowsSpellProvider : public CTritonSpellProvider
	{
		TStackRef<ISpellCheckerFactory> m_factory;
		TStackRef<ISpellChecker> m_checker;
		WCHAR m_tag[TritonSpellLanguageLength];

	public:
		HRESULT Initialize ()
		{
			m_tag[0] = 0;
			return CoCreateInstance(__uuidof(SpellCheckerFactory), NULL, CLSCTX_INPROC_SERVER,
				__uuidof(ISpellCheckerFactory), reinterpret_cast<PVOID*>(&m_factory));
		}

		virtual HRESULT ReadDictionaries (TritonSpellDictionaries& dictionaries)
		{
			HRESULT hr;
			TStackRef<IEnumString> languages;
			PWSTR tag = NULL;
			Check(m_factory->get_SupportedLanguages(&languages));
			while(dictionaries.count < TritonSpellMaxLanguages)
			{
				Check(languages->Next(1, &tag, NULL));
				if(S_FALSE == hr)
				{
					break;
				}
				Check(dictionaries.Add(tag));
				CoTaskMemFree(tag);
				tag = NULL;
			}
			hr = S_OK;

		Cleanup:
			CoTaskMemFree(tag);
			return hr;
		}

		virtual HRESULT UseDictionary (PCWSTR tag)
		{
			HRESULT hr;
			TStackRef<ISpellChecker> checker;
			CheckIfIgnore(m_checker && 0 == lstrcmpiW(tag, m_tag), S_OK);
			Check(m_factory->CreateSpellChecker(tag, &checker));
			Check(TStrCchCpy(m_tag, ARRAYSIZE(m_tag), tag));
			m_checker = checker;

		Cleanup:
			return hr;
		}

		virtual HRESULT CheckText (PCWSTR text, const volatile LONG& cancel, TArray<TritonSpellIssue>& issues)
		{
			HRESULT hr;
			TStackRef<IEnumSpellingError> errors;
			PWSTR preferred = NULL;
			Check(m_checker->CheckText(text, &errors));
			while(!cancel)
			{
				TStackRef<ISpellingError> error;
				TritonSpellIssue issue = {0};
				CorrectiveAction action;
				ULONG start;
				ULONG length;
				Check(errors->Next(&error));
				if(S_FALSE == hr)
				{
					break;
				}
				Check(error->get_StartIndex(&start));
				Check(error->get_Length(&length));
				Check(error->get_CorrectiveAction(&action));
				if(ActionNone == action)
				{
					continue;
				}
				issue.start = start;
				issue.length = length;
				issue.hasReplacement = ActionReplace == action || ActionDelete == action;
				if(ActionReplace == action)
				{
					Check(error->get_Replacement(&preferred));
					Check(TStrCchCpy(issue.replacement, ARRAYSIZE(issue.replacement), preferred));
					CoTaskMemFree(preferred);
					preferred = NULL;
				}
				CheckIf(issues.Length() >= TritonSpellIssueLimit, HRESULT_FROM_WIN32(ERROR_BUFFER_OVERFLOW));
				Check(issues.Append(issue));
			}
			hr = cancel ? HRESULT_FROM_WIN32(ERROR_CANCELLED) : S_OK;

		Cleanup:
			CoTaskMemFree(preferred);
			return hr;
		}

		virtual HRESULT AddWord (PCWSTR word)
		{
			return m_checker->Add(word);
		}

		virtual HRESULT Suggest (PCWSTR word, TritonSpellSuggestions& suggestions)
		{
			HRESULT hr;
			TStackRef<IEnumString> words;
			PWSTR candidate = NULL;
			Check(m_checker->Suggest(word, &words));
			while(suggestions.count < TritonSpellSuggestionLimit)
			{
				Check(words->Next(1, &candidate, NULL));
				if(S_FALSE == hr)
				{
					break;
				}
				if(SUCCEEDED(TStrCchCpy(suggestions.words[suggestions.count], TritonSpellWordLimit + 1, candidate)))
				{
					suggestions.count++;
				}
				CoTaskMemFree(candidate);
				candidate = NULL;
			}
			hr = S_OK;

		Cleanup:
			CoTaskMemFree(candidate);
			return hr;
		}
	};
}

HRESULT CreateTritonSpellProvider (CTritonSpellProvider** result)
{
	HRESULT hr;
	TStackRef<CWindowsSpellProvider> provider;
	provider.Attach(__new CWindowsSpellProvider);
	CheckAlloc(provider);
	Check(provider->Initialize());
	*result = provider.Detach();

Cleanup:
	return hr;
}
