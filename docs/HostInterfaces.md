# Triton host interfaces

Triton is a standalone OLE control. Hosts can include
[TritonHost.h](../Published/TritonHost.h) for document and editing contracts
and [InternetProtocol.h](../Published/InternetProtocol.h) for optional resource
handlers. Both headers match the published Shell headers in Subversion.
Neither requires Canvas headers or binaries.

## Triton contracts

Canvas is one example of a host. It can load a sibling `Triton.dll`, resolve
`GetTritonControlFactory` and negotiate ABI version 3. Its automatic selection
policy also allows fallback to Trident. Existing Canvas clients can keep the
names in the first column. Standalone hosts use the second column.
Calls below are synchronous on the owning single-threaded apartment.

| Canvas compatibility name | Triton name | Implementation and caller |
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

### Native presentation

Starting at `DocumentComplete`, a native host can call
`IHTMLElement::put_innerText` directly from the owning UI thread. Timers,
menu commands, posted completions and element event handlers all use the
same setter. It requires no site authorization, script runtime or listener.
The same behavior applies to the `innerText` property through `IDispatch`.

In Normal mode, choose an eligible text container such as `<output>`, `<span>`
or `<div>` with replaceable children. Text is literal. A null or empty BSTR
clears the content. These live changes preserve authored HTML, form state,
dirty state and undo history. Design mode continues to apply authored edits
and record undo. Script consent and access to markup or resources are separate.

Use a visible, fully loaded top-level document with settled resources, no
frames and no pending edits or undo/redo history. Avoid writes during a mode
change, navigation or a running script turn. For asynchronous work, post data
to the UI thread, discard stale results using your application's load identity,
then look up the element in the current document. A reload can reuse the same
document pointer.

Hosts that used the former presentation callback can remove it. Every native
client holding a valid element interface has the same access. Share DOM
interfaces only with trusted clients. See `TestApplicationText` and
`TestTextLifetime` in [ShellTests.cpp](../tests/Triton/Milestone1/ShellTests.cpp).

The live DOM also supports changes to text nodes, classes, selected
attributes and inline styles (`IHTMLStyle`). Use the MSHTML node interfaces
to create and move nodes within one document. The HTML setters and
`insertAdjacentHTML` accept a restricted, inert subset of markup. Check the
HRESULT for each change. For examples of accepted and rejected operations,
see [NativeDom.inl](../tests/Triton/NativeEvents/NativeDom.inl).

### HTML dialogs in Normal mode

Call `QueryInterface` on a `<dialog>` element to obtain
[`ITritonHtmlDialogElement`](../Published/TritonAPI.h). `Show` opens a
modeless dialog. `ShowModal` makes it modal within the document and returns
immediately, so the host can keep handling window messages. Read `get_open`
and `get_modal` to check its state. [LiveClock](../samples/LiveClock/README.md)
uses this pattern.

`RequestClose` lets a listener cancel the request. `Close` closes directly.
Pass a null BSTR to retain the previous return value or an empty BSTR to clear
it. Use `get_returnValue` to retrieve the result. Register `beforetoggle` and
`cancel` listeners with `TritonIncludeSynthetic` for programmatic requests.
Triton queues `toggle` and `close` events with native origin.

## Shared protocol

[InternetProtocol.h](../Published/InternetProtocol.h) declares three COM
interfaces. Their Win32 methods use plain `virtual HRESULT`. Implementations
must preserve that calling convention and method order.

- `IInternetProtocolHandler` (IID `85B20095-3EDD-4E6B-8C39-549D39E23A74`)
  supplies `CreateStream`. Triton implements this for clipboard images.
  `ISeekableStream` already belongs to [shared/library/core](../shared/library/core/ISeekableStream.h).
- `IInternetProtocolHandlerEx` (IID `AE3037DE-FCA6-49D9-B5AE-14DE181F23E6`)
  extends that interface. Triton asks the site's `IServiceProvider` for
  the extended handler, registers a per-document image handler and unregisters
  it on teardown. When the service is absent, eligible operations can use
  inline PNG data URLs.
- `IInternetProtocolFactory` (IID `F9649FDF-CEAB-40A1-9924-10C729F03284`)
  exposes `RegisterProtocol` and `UnregisterProtocol`. Hosts can obtain it
  through `IInternetProtocolHandlerEx::CreateInternetProtocolFactory`.
  Triton uses the handler directly and needs no factory implementation.

## Compatibility

[TritonFactory.h](../Triton/TritonFactory.h) defines
`ITritonCanvasCapabilities`, `ITritonContentBootstrap` and `ITritonContentPolicy`.
The Canvas name identifies a compatibility profile. The standalone
[document tests](../tests/Triton/Milestone2/DocumentTests.cpp) query that
profile and exercise the lifecycle pair, authored strings and dialog command
discovery without loading Canvas.
