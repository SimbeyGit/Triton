# Triton and Canvas header ownership

Triton can operate as a standalone OLE control. Canvas can select Triton at
runtime. In the original Shell tree, `Canvas/CanvasBackend.cpp` loads a sibling
`Triton.dll`, resolves `GetTritonControlFactory`, and negotiates ABI version 3.
`CTridentCanvas::Initialize` can fall back to Trident under the automatic
policy. Neither the factory nor a standalone client needs a Canvas binary.

Three includes in the original Triton sources reverse that dependency at
compile time. They import definitions from `Canvas/CanvasDocumentLifecycle.h`,
`Canvas/CanvasResourceScheme.h` and `Published/CanvasAPI.h`. The standalone
copy separates the contracts below using their existing binary identities.
Original paths in this note are relative to `platform/Shell` in Subversion.

## Contracts Triton should publish

[TritonHost.h](../Published/TritonHost.h) defines the interfaces and constants
needed by a host. Canvas is one possible implementation of that host. All calls
below are synchronous on the owning single-threaded apartment.

| Original name | Standalone name | Implementation and caller |
| --- | --- | --- |
| `ICanvasDocumentLifecycle` | `ITritonDocumentLifecycle` | The host queries the Triton control. [TritonDocumentLoad.cpp](../Triton/TritonDocumentLoad.cpp) handles the notifications. |
| `ICanvasAuthoredMarkup` | `ITritonAuthoredMarkup` | The host queries the committed document. [TritonDocument.cpp](../Triton/TritonDocument.cpp) returns a consistent pair of strings. |
| `ICanvasResourceScheme` | `ITritonResourceScheme` | Triton queries an optional host capability. In Canvas, both `CTridentCanvas` and `CDefaultHandler` implement it. |
| `CGID_CanvasDialogAuthoring` and `CanvasDialogCommand` | `CGID_TritonDialogAuthoring` and `TritonDialogCommand` | The document implements the command group through `IOleCommandTarget` in [TritonEditing.cpp](../Triton/TritonEditing.cpp). Clients can query it directly. |
| `DISPID_CANVAS_ALLOWSCRIPTS` | `DISPID_TRITON_ALLOWSCRIPTS` | [TritonScript.cpp](../Triton/TritonScript.cpp) raises the event. `CTridentCanvas::Invoke` checks the event and forwards eligible calls to the application. |

### Document lifecycle

IID `2570556A-AD1F-4B5B-B645-9A88F09A138C`. After a fresh content load,
`CTridentCanvas::Invoke` passes the exact moniker accepted by
`IPersistMoniker::Load` to `OnContentQueued`. Triton matches the pending
request by identity. An internal reload must not be announced as fresh input.
This notification alone grants no permission to run scripts.

`CTridentCanvas::SetCanvasMode` calls `BeginModeChange` before entering
source or edit mode. Triton ends the interactive session and clears the
pending input marker. Each successful begin needs one `EndModeChange`,
including when the transition fails or reenters the host.

### Authored markup

IID `11CA2502-122E-45DF-A208-5530AB383833`. `CopyAuthoredMarkup` returns the
normalized root markup and corresponding Unicode source from one revision.
The caller owns both BSTRs on `S_OK`. `S_FALSE` means there is no root.
Canvas uses its older DOM and stream serialization path only when querying
the document returns `E_NOINTERFACE`. Falling back on an arbitrary copy error
could save presentation state in place of the authored document.

### Host resource scheme

IID `7AC7E3DA-496A-44D9-A487-A43DF221179D`. `CopyScheme` returns a
caller-owned BSTR containing just the scheme token. [TritonControl.cpp](../Triton/TritonControl.cpp)
queries the client site for a serialization preference.
[TritonClipboardImages.cpp](../Triton/TritonClipboardImages.cpp) queries the
extended protocol handler separately for its own namespace. Neither token
grants access to a resource. The control defines the callback contract, and
each host chooses its schemes and implements its own routing.

### Dialog authoring and script consent

The command group is `18FFCF67-7711-4D45-A1E5-9BB564D09751`. IDs 1 through 4
are Insert, Edit, Delete and Export. Preserve the VARIANT shapes described in
the header. Clients must distinguish support from enablement in `QueryStatus`.

DISPID 10051 is a custom event on the browser event connection point.
The five arguments in `rgvarg` order are a by-reference Boolean, load number,
committed URL, input and browser. Consent starts false. Triton requires
`S_OK`, `VARIANT_TRUE` and a still-current load. The grant covers classic
scripts for that load only. Resource and data services have separate contracts.

## Shared protocol and Canvas-specific API

Move the protocol types from `Published/CanvasAPI.h` into a neutral header
shared by both projects. [InternetProtocol.h](../Published/InternetProtocol.h)
shows the subset needed by Triton.

- `IInternetProtocolHandler` (IID `85B20095-3EDD-4E6B-8C39-549D39E23A74`)
  supplies `CreateStream`. Triton implements this for clipboard images.
  `ISeekableStream` already belongs to [shared/library/core](../shared/library/core/ISeekableStream.h).
- `IInternetProtocolHandlerEx` (IID `AE3037DE-FCA6-49D9-B5AE-14DE181F23E6`)
  extends that interface. Triton asks the site's `IServiceProvider` for
  the extended handler, registers a per-document image handler and unregisters
  it on teardown. When the service is absent, eligible operations can use
  inline PNG data URLs.
- `IInternetProtocolFactory` appears only as a pointer in the first extended
  method. Triton uses a forward declaration. Keep the method in its original
  slot even though Triton never calls it. In Subversion the shared header can
  also carry the full factory declaration for clients that need it.

Keep `ICanvas`, `CanvasMode`, Canvas creation and registration functions,
the toolbar DISPIDs, `DIID_DCanvasEvents`, and `IExternalLinkModifier` in
Canvas. None is necessary for standalone Triton. The existing
[TritonFactory.h](../Triton/TritonFactory.h) already owns
`ITritonCanvasCapabilities`, `ITritonContentBootstrap` and `ITritonContentPolicy`.
Its capability names describe a compatibility profile and do not require a host.

## Suggested Subversion transition

1. Give each declaration one owner. Put the five Triton contracts in
   `Published/TritonHost.h` and the protocol declarations in
   `Published/InternetProtocol.h`. Update Triton to include those headers
   directly. Remove the duplicate definitions from `CanvasAPI.h`.
2. Keep the old headers as forwarding includes, as Canvas already does for
   `CanvasAuthoredMarkup.h` and `CanvasDialogCommands.h`. Preserve existing
   source names with typedefs and constant aliases, including the four
   command values and the DISPID. Retain every IID, base interface, method
   order, calling convention, argument type and ownership rule. In particular,
   the protocol methods use plain `virtual HRESULT` in the Win32 ABI.
3. Build each project independently. Test a standalone host, a legacy Canvas
   client with the new DLL, and automatic fallback with Triton absent. Include
   moniker replacement, failed mode changes, serialization, clipboard handler
   teardown and script consent. The standalone [document tests](../tests/Triton/Milestone2/DocumentTests.cpp)
   exercise the lifecycle pair, authored strings and command discovery.
