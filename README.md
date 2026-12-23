# Triton

Triton is a Win32 HTML document control. It builds as `Triton.dll` and
supports OLE hosting, browser automation, editing and printing.

## Build

Open [Triton.sln](Triton/Triton.sln) in Visual Studio 2008 with the Win32
C++ tools and Windows SDK installed. Build **Debug | Win32** and
**Release | Win32** before running the tests. From a Visual Studio 2008 x86
command prompt at the repository root, run

```bat
vcbuild.exe /nologo Triton\Triton.sln "Debug|Win32"
vcbuild.exe /nologo Triton\Triton.sln "Release|Win32"
```

The solution builds [zlib](shared/zlib/zlib.h) as a static library for WOFF
fonts. The [Gumbo parser](Triton/Gumbo/README.port.md), COM class factory,
formatting and Base64 helpers compile into Triton. The graphics headers used
with this SDK are under `tools`. The build requires no external source tree.

DLLs go to `target\Debug` and `target\Release`, import libraries to
`target\lib`, and symbols to `target\pdb`. The control checks for Windows 8.1
or later and uses the matching x86 Visual C++ 2008 runtime.

## Hosting

Load the DLL into a 32-bit host on an OLE-initialized thread. Resolve
`GetTritonControlFactory` and request `TRITON_CONTROL_ABI_V3` as declared in
[TritonFactory.h](Triton/TritonFactory.h). Use the returned `IClassFactory`
to create an `IOleObject`. No COM registration is required.
[ShellTests.cpp](tests/Triton/Milestone1/ShellTests.cpp) demonstrates the
activation sequence. See [TritonAPI.h](Published/TritonAPI.h) for optional
services and [host interface ownership](docs/HostInterfaces.md) for the
contracts shared with existing hosts.

## Tests

Run these commands from the repository root in PowerShell. The document test
builds the executable used by the loopback test. The latter needs Python 3
and builds a WOFF fixture from the local Consolas font.

```powershell
.\tests\Triton\RunBase64.cmd
.\tests\Triton\InteractiveHtml\RunDomEventTests.ps1
.\tests\Triton\Milestone1\Build.ps1 -DocumentLoading
python .\tests\Triton\Milestone2\RunNetwork.py
```

The tests exercise both configurations. The network fixture binds to
`127.0.0.1` on an ephemeral port and tests navigation, forms, frames,
resource loading and cancellation. Test binaries and logs go under
`tests\results`.
