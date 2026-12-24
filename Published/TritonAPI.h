#pragma once

#include "TritonPrintAPI.h"

interface IHTMLElement;

// Element event kinds are extensible DWORD values. Registration does not
// change which events the element emits or which events bubble to it.
enum TritonElementEventKind
{
	TritonEventClick = 1,
	TritonEventInput = 2,
	TritonEventChange = 3,
	TritonEventSubmit = 4,
	TritonEventReset = 5,
	TritonEventBeforeInput = 6,
	TritonEventInvalid = 7,
	TritonEventFormData = 8,
	TritonEventKeyDown = 9,
	TritonEventKeyUp = 10,
	TritonEventPointerDown = 11,
	TritonEventPointerUp = 12,
	TritonEventFocus = 13,
	TritonEventBlur = 14,
	TritonEventFocusIn = 15,
	TritonEventFocusOut = 16,
	TritonEventCompositionStart = 17,
	TritonEventCompositionUpdate = 18,
	TritonEventCompositionEnd = 19,
	TritonEventCopy = 20,
	TritonEventCut = 21,
	TritonEventPaste = 22,
	TritonEventBeforeToggle = 23,
	TritonEventToggle = 24,
	TritonEventCommand = 25,
	TritonEventCancel = 26,
	TritonEventClose = 27
};

enum TritonElementEventOptions
{
	TritonCapture = 0x01,
	TritonOnce = 0x02,
	TritonPassive = 0x04,
	TritonIncludeSynthetic = 0x08
};

enum TritonElementEventPhase
{
	TritonPhaseCapture = 1,
	TritonPhaseTarget = 2,
	TritonPhaseBubble = 3
};

enum TritonElementEventOrigin
{
	TritonOriginPointer = 1,
	TritonOriginKeyboard = 2,
	TritonOriginAccessibility = 3,
	TritonOriginNative = 4,
	TritonOriginSynthetic = 5
};

enum TritonElementEventState
{
	TritonBubbles = 0x01,
	TritonCancelable = 0x02,
	TritonDefaultPrevented = 0x04,
	TritonTrusted = 0x08
};

enum TritonElementEventActions
{
	TritonPreventDefault = 0x01,
	TritonStopPropagation = 0x02,
	TritonStopImmediate = 0x04
};

// All pointers are borrowed for the synchronous call on the owning STA.
// submitter is optional. Only S_OK with a valid action mask takes effect.
struct TritonElementEvent
{
	DWORD cbSize;
	DWORD kind;
	DWORD phase;
	DWORD origin;
	DWORD state;
	IHTMLElement* target;
	IHTMLElement* currentTarget;
	IHTMLElement* submitter;
};

// During a non-synthetic callback, the sink may use IHTMLElement::put_innerText
// on ordinary text containers in this active document. This updates the live
// view only. It grants no script, markup insertion or design-mode permissions.
interface __declspec(uuid("363D6990-6E47-41E5-840B-67D18393917A")) ITritonElementEventSink : IUnknown
{
	IFACEMETHOD(OnElementEvent)(const TritonElementEvent* info, DWORD* actions) = 0;
};

// Query the element on an active normal-mode document. The key is the
// element, event kind, sink's IUnknown and capture bit. Duplicate adds and
// absent removals return S_FALSE. Synthetic delivery requires explicit opt-in.
interface __declspec(uuid("70E8CDC5-385B-4919-B665-94041FD0606B")) ITritonElementEvents : IUnknown
{
	IFACEMETHOD(AddEventListener)(DWORD kind, ITritonElementEventSink* sink, DWORD options) = 0;
	IFACEMETHOD(RemoveEventListener)(DWORD kind, ITritonElementEventSink* sink, DWORD options) = 0;
};

extern __declspec(selectany) const IID IID_ITritonElementEventSink = __uuidof(ITritonElementEventSink);
extern __declspec(selectany) const IID IID_ITritonElementEvents = __uuidof(ITritonElementEvents);

// Optional interface on the installed IOleClientSite. Before top-level
// DocumentComplete (including LoadHtml), Triton passes the borrowed committed
// document and its load token on the UI STA. Only S_OK and a supported mask
// grant access. A missing interface, failure, S_FALSE or zero leave the existing
// native event callback rules in effect.
enum TritonNativePresentationFlags
{
	TritonPresentationInnerText = 0x01
};

// The grant covers trusted native holders of this document's COM interfaces
// for this load only. It allows IHTMLElement::put_innerText on eligible live
// containers outside callbacks. It never authorizes scripts or authored edits.
interface IHTMLDocument2;
interface __declspec(uuid("2D16D6C4-4574-4F0C-BF77-02837499AB17")) ITritonNativePresentationSite : IUnknown
{
	IFACEMETHOD(AuthorizeNativePresentation)(IHTMLDocument2* document, ULONG_PTR load, DWORD* flags) = 0;
};

extern __declspec(selectany) const IID IID_ITritonNativePresentationSite = __uuidof(ITritonNativePresentationSite);

// On the owner STA, QueryService for the site, then QueryInterface on that
// site for optional package and data capabilities. Only S_OK admits the exact
// input and load. Pointers are borrowed unless ownership is explicitly given.
interface __declspec(uuid("14947D09-1822-43D3-A1A5-9008D08F54BB")) ITritonScriptSite : IUnknown
{
	IFACEMETHOD(AdmitDocument)(IMoniker* content, PCWSTR location, PCWSTR source, UINT length, ULONG_PTR load) = 0;
	IFACEMETHOD_(VOID, ValueCommitted)(ULONG_PTR load) = 0;
};

// Optional origin grant on the admitted application site for this load only.
// S_OK returns a caller-owned canonical custom scheme://authority/ BSTR.
// Each executable file still requires independent manifest authorization.
interface __declspec(uuid("714FC2FB-EE6F-461D-88BE-1A91EA3039BE")) ITritonScriptPackageOrigin : IUnknown
{
	IFACEMETHOD(CopyPackageRoot)(ULONG_PTR load, BSTR* root) = 0;
};

// Optional, independent capability on the site forwarded by IServiceProvider.
// Only S_OK permits this exact method, resolved address and headers for this
// admitted load. Recheck on delivery and before each new hop. A local grant
// requires a host-owned, registered, nonblocking in-memory URLMON namespace
// held for the load, with no redirects, credentials or external I/O.
enum TritonDataFlags
{
	TritonDataLocal = 1, TritonDataCompletion = 2, TritonDataRedirect = 4
};

interface __declspec(uuid("C4CA9530-951A-451A-BD15-00E1254C9FDD")) ITritonDataSite : IUnknown
{
	IFACEMETHOD(AuthorizeRequest)(ULONG_PTR load, PCWSTR method, PCWSTR location, PCWSTR headers, DWORD flags) = 0;
};

// Independent, optional owner-STA service (SID == IID). Authorize each
// exact HTTPS hop, including its method. S_OK shares the Windows cookie
// store. S_FALSE starts anonymously. Failure vetoes the request. Once
// enabled, redirects and completion require S_OK. No pointers transfer.
enum TritonCookieFlags
{
	TritonCookieNavigate = 1, TritonCookieLink = 2, TritonCookieForm = 4,
	TritonCookieData = 8, TritonCookieRedirect = 16, TritonCookieCompletion = 32
};

interface __declspec(uuid("63B7BE6C-90C7-4B56-90CE-628B8E6B9158")) ITritonCookieSite : IUnknown
{
	IFACEMETHOD(AuthorizeCookieRequest)(ULONG_PTR load, ULONG_PTR initiatorLoad, PCWSTR documentUrl,
		PCWSTR method, PCWSTR destination, DWORD flags) = 0;
	// Authenticate the exact hosted input and location. NULL input denotes
	// the response to an authorized top-level navigation.
	IFACEMETHOD(AuthorizeCookieDocument)(ULONG_PTR load, IUnknown* input, PCWSTR location) = 0;
	// NULL requests a script-visible read. Only grant specific preference
	// names for writes. Cookie namespaces may span hosts, paths and ports.
	IFACEMETHOD(AuthorizeCookieAccess)(ULONG_PTR load, PCWSTR location, PCWSTR writeName) = 0;
};

// Optional on an admitted ITritonDataSite host. Called once on the owner
// STA for this load before scripts run. Return S_OK with 0 (disable data)
// or 1..3 simultaneous requests. Absence retains three. A failed or invalid
// selection prevents script startup. Capacity grants no destination rights.
interface __declspec(uuid("4939635B-CC4C-41CB-958B-DD6FC4E107C6")) ITritonRequestCapacity : IUnknown
{
	IFACEMETHOD(GetRequestCapacity)(ULONG_PTR load, UINT* slots) = 0;
};

enum TritonScriptResponse
{
	TritonScriptUnsupported, TritonScriptClassicUtf8, TritonScriptRedirect
};

// Optional capability on the admitted site only. The STA host supplies one
// bounded application-package response, with no implicit redirects or I/O.
// Authorize(NULL) checks an exact location. Authorize(text) must authenticate
// the complete decoded source against the manifest for this load. Only S_OK
// permits use. A redirect must return an absolute location and no bytes.
// Classify only JavaScript MIME types in the manifest as ClassicUtf8.
interface __declspec(uuid("7DDC833E-8877-4B46-ACEF-914E67DE0289")) ITritonScriptResources : IUnknown
{
	IFACEMETHOD(Authorize)(ULONG_PTR load, PCWSTR location, PCWSTR text, UINT units) = 0;
	IFACEMETHOD(ReadScript)(ULONG_PTR load, PCWSTR location, BYTE* utf8, UINT capacity, UINT* bytes,
		PWSTR redirect, UINT characters, TritonScriptResponse* kind) = 0;
};

enum TritonScriptFault
{
	TritonScriptHealthy, TritonScriptClosed, TritonScriptUnavailable, TritonScriptMemory,
	TritonScriptDeadline, TritonScriptQuota, TritonScriptEngine, TritonScriptTeardown
};

// A snapshot for this document on its owner STA. A zero load means no
// admission. Reserved fields preserve the original binary layout. Hosts
// must ignore their values. Revocation leaves committed native state intact.
struct TritonScriptStatus
{
	ULONG_PTR load;
	LONG fault;
	UINT scripts;
	UINT exceptions;
	UINT reserved[10];
	BOOL disposed;
	LONG reservedTail;
};

interface __declspec(uuid("7520E7E4-0E97-425B-A96E-8BF228D65F31")) ITritonScriptSession : IUnknown
{
	IFACEMETHOD(RevokeScript)() = 0;
	IFACEMETHOD(ReadScriptStatus)(TritonScriptStatus* status) = 0;
};

extern "C" HRESULT WINAPI TritonGetUserAgent (__deref_out BSTR* pbstrUserAgent);
