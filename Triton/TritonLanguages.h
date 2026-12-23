#pragma once

#include "Library\Core\MemoryStream.h"
#include "Library\Core\StringCore.h"

namespace TritonLanguages
{
	// VS2008 ABI prefixes from windows.system.userprofile.h and
	// windows.foundation.collections.h. No projected WinRT types escape here.
	typedef void* HString;

	struct Inspectable : IUnknown
	{
		STDMETHOD(GetIids)(ULONG*, IID**) PURE;
		STDMETHOD(GetRuntimeClassName)(HString*) PURE;
		STDMETHOD(GetTrustLevel)(INT*) PURE;
	};

	struct StringView : Inspectable
	{
		STDMETHOD(GetAt)(UINT32, HString*) PURE;
		STDMETHOD(get_Size)(UINT32*) PURE;
	};

	struct __declspec(uuid("01bf4326-ed37-4e96-b0e9-c1340d1ea158")) Preferences : Inspectable
	{
		STDMETHOD(get_Calendars)(StringView**) PURE;
		STDMETHOD(get_Clocks)(StringView**) PURE;
		STDMETHOD(get_Currencies)(StringView**) PURE;
		STDMETHOD(get_Languages)(StringView**) PURE;
	};

	// Each tag occupies its exact length plus a NUL. The script bridge
	// omits the final NUL and passes the others through as data.
	inline HRESULT AppendTag (CMemoryStream& tags, UINT limit, PCWSTR value, UINT length)
	{
		HRESULT hr;
		ULONG written;
		CheckIfIgnore(!value || !length, E_UNEXPECTED);
		CheckIfIgnore(length >= limit || tags.TDataRemaining<WCHAR>() >= limit - length, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
		CheckIfIgnore(TStrCchChr(value, length, L'\0'), E_UNEXPECTED);
		hr = tags.TWrite(value, length + 1, &written);

	Cleanup:
		return hr;
	}

	inline HRESULT ReadProfile (CMemoryStream& tags, UINT limit)
	{
		HRESULT hr;
		static const WCHAR name[] = L"Windows.System.UserProfile.GlobalizationPreferences";
		HMODULE module = GetModuleHandleW(L"combase.dll");
		HRESULT (WINAPI* initialize)(INT);
		VOID (WINAPI* uninitialize)() = NULL;
		HRESULT (WINAPI* factory)(HString, REFIID, void**);
		HRESULT (WINAPI* createString)(PCWSTR, UINT32, HString*);
		HRESULT (WINAPI* deleteString)(HString) = NULL;
		PCWSTR (WINAPI* rawBuffer)(HString, UINT32*);
		bool initialized = false;
		HString className = NULL;
		HString tag = NULL;
		TStackRef<Preferences> preferences;
		TStackRef<StringView> languages;
		UINT32 count;

		CheckIfIgnore(!module, E_NOTIMPL);
		Check(TGetFunction(module, "RoInitialize", &initialize));
		Check(TGetFunction(module, "RoUninitialize", &uninitialize));
		Check(TGetFunction(module, "RoGetActivationFactory", &factory));
		Check(TGetFunction(module, "WindowsCreateString", &createString));
		Check(TGetFunction(module, "WindowsDeleteString", &deleteString));
		Check(TGetFunction(module, "WindowsGetStringRawBuffer", &rawBuffer));
		CheckNoTrace(initialize(0)); // RO_INIT_SINGLETHREADED
		initialized = true;
		Check(createString(SLP(name), &className));
		CheckNoTrace(factory(className, IID_PPV_ARGS(&preferences)));
		CheckNoTrace(preferences->get_Languages(&languages));
		CheckIfIgnore(!languages, S_FALSE);
		CheckNoTrace(languages->get_Size(&count));
		CheckIfIgnore(!count, S_FALSE);
		for(UINT32 i = 0; i < count; ++i)
		{
			UINT32 length;
			CheckNoTrace(languages->GetAt(i, &tag));
			PCWSTR value = rawBuffer(tag, &length);
			CheckNoTrace(AppendTag(tags, limit, value, length));
			deleteString(tag);
			tag = NULL;
		}
		hr = S_OK;

	Cleanup:
		if(initialized)
		{
			deleteString(tag);
			languages.Release();
			preferences.Release();
			deleteString(className);
			uninitialize();
		}
		return hr;
	}

	inline HRESULT ReadDisplay (CMemoryStream& tags, UINT limit)
	{
		HRESULT hr;
		ULONG count = 0;
		ULONG units = 0;
		WCHAR locale[LOCALE_NAME_MAX_LENGTH];
		INT length;
		if(GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, NULL, &units) && units > 2)
		{
			CheckIfIgnore(units - 1 > limit, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
			Check(tags.Reserve(units * sizeof(WCHAR)));
			ULONG available;
			PWSTR names = tags.TGetWritePtr<WCHAR>(&available);
			if(GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, names, &units) && count && units > 2)
			{
				// The Windows list ends in two NULs. Keep only the tag terminator.
				hr = tags.UpdateWritePtr((units - 1) * sizeof(WCHAR));
				goto Cleanup;
			}
		}
		length = LCIDToLocaleName(MAKELCID(GetUserDefaultUILanguage(), SORT_DEFAULT), locale, ARRAYSIZE(locale), 0);
		hr = length > 1 ? AppendTag(tags, limit, locale, length - 1) : AppendTag(tags, limit, SLP(L"und"));

	Cleanup:
		return hr;
	}

	inline HRESULT Read (CMemoryStream& tags, UINT limit)
	{
		HRESULT hr = ReadProfile(tags, limit);
		if(S_OK != hr && E_OUTOFMEMORY != hr && HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA) != hr)
		{
			// Discard partial results before trying the Win32 display list.
			tags.Reset();
			hr = ReadDisplay(tags, limit);
		}
		return hr;
	}
}
