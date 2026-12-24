# Standalone Win32 host

[StandaloneHost.cpp](StandaloneHost.cpp) hosts `Triton.dll` in a single Win32
window using the Windows SDK and Triton's public headers. No registration,
Canvas, SimbeyCore, or JavaScript engine is required.

![The native host displaying Bonjour, Camille! on a postcard](../../screenshots/standalone-host.jpg)

## Build and run

First [build Triton](../../README.md#build) with the same Visual Studio version
and Win32 configuration as the sample. The sample solutions build only the
EXE and place it beside the corresponding DLL. Choose **Debug** or **Release**.

| Visual Studio | Sample solution | Output folder |
| --- | --- | --- |
| 2008 | [StandaloneHost.sln](StandaloneHost.sln) | `target\Debug` or `target\Release` |
| 2010 | [VS2010/StandaloneHost.sln](VS2010/StandaloneHost.sln) | `target\VS2010\Debug` or `target\VS2010\Release` |

Alternatively, run the matching command from the repository root in a
Visual Studio x86 command prompt. Replace `Debug` with `Release` as needed.

```bat
rem Visual Studio 2008
vcbuild.exe /nologo samples\StandaloneHost\StandaloneHost.sln "Debug|Win32"

rem Visual Studio 2010
msbuild.exe samples\StandaloneHost\VS2010\StandaloneHost.sln /p:Configuration=Debug /p:Platform=Win32
```

Run `StandaloneHost.exe`. Enter a name, choose a greeting, and click
**Display Greeting**. Try toggling the checkbox and clicking again.
**Reset** restores the defaults and clears the postcard.

## How the host works

1. `wWinMain` initializes OLE on the UI thread and loads the DLL beside the
   EXE. `Host::Start` resolves [GetTritonControlFactory](../../Triton/TritonFactory.h),
   requests `TRITON_CONTROL_ABI_V3`, and creates an `IOleObject`.
2. The host implements `IOleClientSite` and `IOleInPlaceSite` directly.
   `SetClientSite` and `DoVerb(OLEIVERB_UIACTIVATE)` activate the control.
   On `WM_SIZE`, `IOleInPlaceObject::SetObjectRects` fits it to the client area.
3. The host subscribes to `DWebBrowserEvents2` through `IDispatch` before
   calling `ITritonDocumentLoader::LoadHtml`. The [embedded HTML](Greeting.html)
   contains the CSS, Flexbox layout, windowless controls, and inline SVG.
   Loading is asynchronous. Script permission stays denied.
4. On `DocumentComplete`, `BindDocument` gets the document through
   `IWebBrowser2` and looks up elements with `IHTMLDocument3::getElementById`.
   Each button exposes [ITritonElementEvents](../../Published/TritonAPI.h).
   Both register the host as their `ITritonElementEventSink` for `TritonEventClick`.
5. `OnElementEvent` uses the registered button's `currentTarget` ID to choose
   the native handler. C++ reads the input, select, and checkbox and writes
   plain text to the postcard's `<output>` element using `IHTMLElement::put_innerText`.
   Reset clears the same element. This sample uses the default permission
   for non-synthetic event callbacks. For updates from timers, menu commands
   or posted completions, see [Native presentation](../../docs/HostInterfaces.md#native-presentation).
6. `Host::Stop` removes the click listeners, releases the DOM interfaces,
   disconnects browser events, and deactivates and closes the control.
   The window releases the host before the UI thread uninitializes OLE.
