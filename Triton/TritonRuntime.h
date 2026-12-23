#pragma once

#include "Library\Core\CoreDefs.h"

// Read the NT version independently of the hosting executable's manifest.
inline HRESULT GetTritonWindowsVersion (__out OSVERSIONINFOW& version)
{
	HRESULT hr;
	LONG (WINAPI* pfnRtlGetVersion)(OSVERSIONINFOW*);
	LONG status;
	HMODULE hNtDll = GetModuleHandleW(L"ntdll.dll");
	CheckIfGetLastError(!hNtDll);
	Check(TGetFunction(hNtDll, "RtlGetVersion", &pfnRtlGetVersion));
	ZeroMemory(&version, sizeof(version));
	version.dwOSVersionInfoSize = sizeof(version);
	status = pfnRtlGetVersion(&version);
	CheckIf(status < 0, HRESULT_FROM_NT(status));

Cleanup:
	return hr;
}

inline HRESULT CheckTritonRuntime ()
{
	HRESULT hr;
	OSVERSIONINFOW version;

	Check(GetTritonWindowsVersion(version));
	CheckIf(version.dwMajorVersion < 6 || (6 == version.dwMajorVersion && version.dwMinorVersion < 3),
		HRESULT_FROM_WIN32(ERROR_OLD_WIN_VERSION));

Cleanup:
	return hr;
}
