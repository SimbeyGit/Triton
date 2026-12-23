#pragma once

#include <ObjIdl.h>

// Revision 3 pairs live DOM markup with an explicit authored document reader.
// Older hosts would persist presentation state through get_outerHTML.
enum { TRITON_CONTROL_ABI_V3 = 3 };

enum TritonCanvasCapability
{
	TRITON_CANVAS_OLE_SHELL = 0x00000001,
	TRITON_CANVAS_DOCUMENT = 0x00000002,
	TRITON_CANVAS_AUTO_PROFILE = 0x00000004,
	TRITON_CANVAS_COMPLETE_INPUT = 0x00000008
};

struct TRITON_CANVAS_CAPABILITIES
{
	UINT cbSize;
	DWORD dwFlags;
};

interface __declspec(uuid("C1652A27-3889-4D26-9D40-C2B137C691CF")) ITritonCanvasCapabilities : IUnknown
{
	IFACEMETHOD(GetCanvasCapabilities)(TRITON_CANVAS_CAPABILITIES* pCapabilities) = 0;
};

// Loading and browser events run on the control's owning STA after activation.
interface __declspec(uuid("2FE2F1C0-D825-4F20-853A-A47ACE83D725")) ITritonDocumentLoader : IUnknown
{
	IFACEMETHOD(LoadHtml)(PCWSTR pcwzHtml, UINT cchHtml, PCWSTR pcwzBaseUrl) = 0;
	IFACEMETHOD(LoadContent)(IUnknown* pContent) = 0;
};

// A committed document retains its source and metadata independently of the control.
interface __declspec(uuid("A6EBEF7C-D028-4501-86F4-7A7C90705CBC")) ITritonDocument : IUnknown
{
	IFACEMETHOD(GetSource)(BSTR* pbstrSource) = 0;
	IFACEMETHOD(GetBaseUrl)(BSTR* pbstrBaseUrl) = 0;
};

// Optional metadata on a host-supplied content moniker.
interface __declspec(uuid("B7AE449A-E67F-4C84-86D5-0D7A3BF6AD35")) ITritonContentPolicy : IUnknown
{
	IFACEMETHOD_(BOOL, AllowsExternalResources)(VOID) = 0;
};

// The site can identify a blank navigation used to begin a shared persistence load.
interface __declspec(uuid("B1F26A74-76B5-4E92-9EC3-2894C1D90F62")) ITritonContentBootstrap : IUnknown
{
	IFACEMETHOD_(BOOL, IsContentBootstrap)(VOID) = 0;
};

// Resolve this entry point by name and use the returned factory on the host STA.
typedef HRESULT (WINAPI* PFNGETTRITONCONTROLFACTORY)(UINT nABIVersion, IClassFactory** ppFactory);

extern "C" HRESULT WINAPI GetTritonControlFactory (UINT nABIVersion, IClassFactory** ppFactory);
