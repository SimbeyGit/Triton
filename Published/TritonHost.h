#pragma once

#include <objidl.h>

// Top-level DWebBrowserEvents2 callback before initial script execution.
// Invoke arguments in rgvarg order (borrowed for the synchronous call):
// [0] VT_BOOL|VT_BYREF, initially false. Set VARIANT_TRUE and return S_OK
//     to permit classic scripts for this document generation only.
// [1] VT_UI4 generation, [2] VT_BSTR committed URL, [3] VT_UNKNOWN input,
// [4] VT_DISPATCH browser. No external script or data rights are implied.
#define DISPID_TRITON_ALLOWSCRIPTS				10051

// Optional document interface. The owner STA returns two caller-owned
// BSTRs from one authored revision, without changing dirty state or running script.
interface __declspec(uuid("11CA2502-122E-45DF-A208-5530AB383833")) ITritonAuthoredMarkup : IUnknown
{
	// Normalized document element and matching Unicode source without a stream BOM.
	// Both outputs are required. S_FALSE means no root. Only S_OK transfers strings.
	IFACEMETHOD(CopyAuthoredMarkup)(BSTR* root, BSTR* source) = 0;
};

// Dialog authoring commands over the existing IOleCommandTarget.
static const GUID CGID_TritonDialogAuthoring =
	{0x18ffcf67, 0x7711, 0x4d45, {0xa1, 0xe5, 0x9b, 0xb5, 0x64, 0xd0, 0x97, 0x51}};

enum TritonDialogCommand
{
	TritonDialogInsert = 1,
	TritonDialogEdit = 2,
	TritonDialogDelete = 3,
	TritonDialogExport = 4
};

// Insert takes VT_BSTR markup at the current caret. Edit and Delete take a
// zero-based VT_ARRAY | VT_VARIANT with the retained element dispatch and
// original outer HTML. Edit adds the replacement inner HTML as its third item.
// Export returns portable body markup in a VT_BSTR without changing the selection.

// Optional interface on the hosted control. All calls are on the
// site STA. Notifications describe host operations, never authorization.
interface __declspec(uuid("2570556A-AD1F-4B5B-B645-9A88F09A138C")) ITritonDocumentLifecycle : IUnknown
{
	// The exact moniker just submitted through IPersistMoniker::Load for fresh input.
	// Ignore a notification if that request is no longer pending.
	IFACEMETHOD_(VOID, OnContentQueued)(IMoniker* content) = 0;

	// Bracket entry into Source or Edit, including synchronous callbacks
	// during serialization, window creation and failed transitions.
	IFACEMETHOD(BeginModeChange)() = 0;
	IFACEMETHOD_(VOID, EndModeChange)() = 0;
};

// Optional STA capability on a client site (serialization convention)
// or on a resource handler (its own namespace). No routing or authorization.
interface __declspec(uuid("7AC7E3DA-496A-44D9-A487-A43DF221179D")) ITritonResourceScheme : IUnknown
{
	// S_OK returns a caller-owned scheme token without delimiter or authority.
	IFACEMETHOD(CopyScheme)(BSTR* scheme) = 0;
};
