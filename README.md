# Triton

Triton is a native, embeddable HTML rendering and editing engine for Microsoft Windows, developed in C++ as an alternative to Microsoft MSHTML (Trident).

Built on Direct2D, DirectWrite and Win32 COM/OLE interfaces, Triton provides an integrated HTML document control without requiring a separate browser process or an installed Chromium-based runtime.

## Features

- Native HTML rendering and document editing
- CSS styling, including Flexbox, Grid and custom properties
- Windowless HTML form controls, inline frames and modal dialogs
- Native DOM access and C++ event handlers
- Optional JavaScript execution using the Windows Chakra runtime
- Asynchronous HTTP requests (using WinINet) and interactive HTML applications
- Document printing and print preview integration
- Clipboard, undo/redo, text selection and spelling support
- Registration-free COM hosting
- Visual Studio 2008 and 2010 build configurations

Triton can be used as an embedded HTML viewer, a rich-text document editor, or an HTML-based user interface engine for native Windows applications.

JavaScript is optional. Native applications can manipulate the DOM and register event handlers directly without loading a scripting engine.

## Screenshots

**Hosting Triton from C++.** The [StandaloneHost sample](samples/StandaloneHost/README.md)
uses native event handlers to read HTML form controls and update a postcard
without JavaScript.

![StandaloneHost displaying a greeting generated in C++](screenshots/standalone-host.jpg)

**Updating a clock from C++.** The [LiveClock sample](samples/LiveClock/README.md)
uses `WM_TIMER` and `put_innerText` to update the time every second.
Select **View UTC** to open a second clock in a modal HTML dialog.
Both clocks keep running with scripting disabled and Design mode off.

| Local time | UTC dialog |
| --- | --- |
| ![Local time and date above the View UTC button](screenshots/live-clock.png) | ![Live UTC clock in a modal HTML dialog with a Close button](screenshots/live-clock-utc.png) |

**Rendering HTML in Mail Viewer.** Triton renders the newsletter's text
and inline SVG illustration.

![A Beacon Point newsletter with a lighthouse, sailboats and walking directions](screenshots/rendering-html.jpg)

**Editing HTML in Send Mail.** The author has applied bold formatting to
the selected text in Triton's editor.

![An HTML draft with a schedule table and the words “sketchbook and a warm layer” selected while Bold is active](screenshots/editing-html.jpg)

## Windows compatibility

| Windows version | Triton support |
| --- | --- |
| Windows 11 | Full support, including scripting |
| Windows 10 | Full support, including scripting |
| Windows 8.1 | Supported without scripting |

[Windows 8.1 is the minimum version](Triton/TritonRuntime.h). Scripting
requires the [system Chakra runtime](https://blogs.windows.com/msedgedev/2015/05/18/using-chakra-for-scripting-applications-across-windows-10/)
(`chakra.dll`) introduced in Windows 10. If the runtime is unavailable,
Triton still works without scripting. Scripts are off by default. The host
must allow them for each document load through
[`DISPID_TRITON_ALLOWSCRIPTS`](Published/TritonHost.h).

## Build

Both solutions use the Win32 C++ tools and Windows SDK. They build
[zlib](shared/zlib/zlib.h) as a static library for WOFF fonts. The
[Gumbo parser](Triton/Gumbo/README.port.md), COM class factory, formatting
and Base64 helpers compile into Triton. The graphics headers are under
`tools`. Neither solution requires an external source tree.

### Visual Studio 2008

Open [Triton/Triton.sln](Triton/Triton.sln) and build **Debug | Win32** and
**Release | Win32**. To build from the command line, run these commands
from the repository root in a Visual Studio 2008 x86 command prompt.

```bat
vcbuild.exe /nologo Triton\Triton.sln "Debug|Win32"
vcbuild.exe /nologo Triton\Triton.sln "Release|Win32"
```

DLLs go to `target\Debug` and `target\Release`, import libraries to
`target\lib`, and symbols to `target\pdb`. This build requires the x86
Visual C++ 2008 runtime.

### Visual Studio 2010

Open [Triton/VS2010/Triton.sln](Triton/VS2010/Triton.sln) and build
**Debug | Win32** and **Release | Win32** with the `v100` toolset.
To build from the command line, run these commands from the repository
root in a Visual Studio 2010 x86 command prompt.

```bat
msbuild.exe Triton\VS2010\Triton.sln /p:Configuration=Debug /p:Platform=Win32
msbuild.exe Triton\VS2010\Triton.sln /p:Configuration=Release /p:Platform=Win32
```

Each configuration writes `Triton.dll`, `Triton.lib`, `Triton.pdb` and
`zlib.lib` to `target\VS2010\Debug` or `target\VS2010\Release`.
This build requires the x86 Visual C++ 2010 runtime.

## Hosting

Load the DLL into a 32-bit host on an OLE-initialized thread. Resolve
`GetTritonControlFactory` and request `TRITON_CONTROL_ABI_V3` as declared in
[TritonFactory.h](Triton/TritonFactory.h). Use the returned `IClassFactory`
to create an `IOleObject`. No COM registration is required.
[ShellTests.cpp](tests/Triton/Milestone1/ShellTests.cpp) demonstrates the
activation sequence. See [TritonAPI.h](Published/TritonAPI.h) for optional
services and [host interface ownership](docs/HostInterfaces.md) for the
contracts shared with existing hosts.

Two Win32 samples host the control with scripting disabled.

- [StandaloneHost](samples/StandaloneHost/README.md) reads a form and writes a greeting from a native click handler.
- [LiveClock](samples/LiveClock/README.md) updates the time from `WM_TIMER` using `put_innerText` and opens an HTML dialog with `ITritonHtmlDialogElement`.

## Tests

The test scripts use the Visual Studio 2008 tools and output paths. Build
both [Visual Studio 2008](#visual-studio-2008) configurations first, then
run these commands from the repository root in PowerShell. The document
test builds the executable used by the loopback test. The latter needs
Python 3 and builds a WOFF fixture from the local Consolas font.

```powershell
.\tests\Triton\RunBase64.cmd
.\tests\Triton\InteractiveHtml\RunDomEventTests.ps1
.\tests\Triton\Milestone1\Build.ps1 -DocumentLoading
python .\tests\Triton\Milestone2\RunNetwork.py
```

The shell tests include the [native DOM and dialog cases](tests/Triton/NativeEvents/NativeDom.inl).
To also check native and JavaScript event handling on a system with Chakra,
run `.\tests\Triton\Milestone1\Build.ps1 -ScriptInterop`. The script cases
run in a separate process with permission limited to the in-memory fixture.

The tests exercise both configurations. The network fixture binds to
`127.0.0.1` on an ephemeral port and tests navigation, forms, frames,
resource loading and cancellation. Test binaries and logs go under
`tests\results`.
