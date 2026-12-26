# LiveClock

A Win32 C++ host displays local time and the Windows long date in Triton.
Choose **View UTC** to open an HTML dialog with a second live clock. Choose
**Close** to return to local time. The document stays in Normal mode with
scripting disabled.

| Local time | UTC dialog |
| --- | --- |
| ![Local clock and View UTC button](../../screenshots/live-clock.png) | ![Live UTC clock in an HTML dialog](../../screenshots/live-clock-utc.png) |

## Build and run

[Build Triton](../../README.md#build) first. Open the matching sample solution
and build **Debug** or **Release** for **Win32**. Run `LiveClock.exe` beside
the corresponding `Triton.dll`.

| Visual Studio | Solution | Output folder from the repository root |
| --- | --- | --- |
| 2008 | [LiveClock.sln](LiveClock.sln) | `target\Debug` or `target\Release` |
| 2010 | [VS2010/LiveClock.sln](VS2010/LiveClock.sln) | `target\VS2010\Debug` or `target\VS2010\Release` |

The executable embeds [Clock.html](Clock.html) and reuses the StandaloneHost
icon at build time. It needs no COM registration, Canvas, SimbeyCore or Chakra.

## How it works

1. [LiveClock.cpp](LiveClock.cpp) initializes OLE on the window thread, loads
   the adjacent DLL and creates the control through `GetTritonControlFactory`.
   The host implements `IOleClientSite` and `IOleInPlaceSite` and listens for
   `DocumentComplete` before loading the HTML resource.
2. On completion, `BindDocument` uses `IHTMLDocument3::getElementById` to
   find the outputs, buttons and dialog. It registers native click listeners,
   draws the initial time and starts a one-second window timer.
3. `WM_TIMER` calls `UpdateClock` on the same thread. Each tick reads the
   system clock and calls `IHTMLElement::put_innerText` directly. The date
   changes at local midnight. These updates leave authored HTML and undo
   history intact.
4. The native `ITritonElementEventSink` handles the two buttons through
   [`ITritonHtmlDialogElement`](../../Published/TritonAPI.h). `ShowModal`
   returns immediately. While `get_open` is true the timer also updates UTC.
   The Close button calls `Close(NULL)`.
5. `Stop` cancels the timer, removes both listeners and releases the document
   interfaces before closing the OLE control and unloading the DLL.
