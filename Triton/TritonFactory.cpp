#include <windows.h>
#include "Library\ActiveX\ClassFactory.h"
#include "TritonFactory.h"
#include "TritonControl.h"
#include "TritonRuntime.h"

const CLSID CLSID_TritonControl =
{
	0xe0ff6dd0, 0x6187, 0x4288, {0xa1, 0x8c, 0xe4, 0xc3, 0xf6, 0xb3, 0x5d, 0x8b}
};

BEGIN_GET_CLASS_OBJECT
	EXPORT_FACTORY(CLSID_TritonControl, CTritonControl)
END_GET_CLASS_OBJECT

IFACEMETHODIMP CTritonControl::GetCanvasCapabilities (TRITON_CANVAS_CAPABILITIES* pCapabilities)
{
	HRESULT hr;
	CheckIf(NULL == pCapabilities, E_POINTER);
	CheckIf(pCapabilities->cbSize != sizeof(*pCapabilities), E_INVALIDARG);
	pCapabilities->dwFlags = TRITON_CANVAS_OLE_SHELL | TRITON_CANVAS_DOCUMENT |
		TRITON_CANVAS_COMPLETE_INPUT | TRITON_CANVAS_AUTO_PROFILE;
	hr = S_OK;

Cleanup:
	return hr;
}

extern "C" HRESULT WINAPI GetTritonControlFactory (UINT nABIVersion, IClassFactory** ppFactory)
{
	HRESULT hr;
	HMODULE hModule;
	TStackRef<IClassFactory> srFactory;

	CheckIf(NULL == ppFactory, E_POINTER);
	*ppFactory = NULL;
	CheckIf(TRITON_CONTROL_ABI_V3 != nABIVersion, HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH));
	Check(CheckTritonRuntime());

	Check(DllGetClassObject(CLSID_TritonControl, IID_IClassFactory, reinterpret_cast<PVOID*>(&srFactory)));
	CheckIfGetLastError(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
		reinterpret_cast<PCWSTR>(&CLSID_TritonControl), &hModule));

	*ppFactory = srFactory.Detach();
	hr = S_OK;

Cleanup:
	return hr;
}
