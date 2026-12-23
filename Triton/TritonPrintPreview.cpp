#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include "Library\ActiveX\DLLServer.h"
#include "Library\Util\Formatting.h"
#include "TritonPrintPreview.h"
#include "TritonPrintManager.h"
#include "TritonPrintResources.h"

HRESULT CTritonPrintPreferences::Store (const CTritonPreparedPrint& settings, const FLOAT* values)
{
	HRESULT hr;
	CStackBSTR name(static_cast<BSTR>(settings.queue));
	CMemoryStream saved;
	ULONG written;
	CheckAlloc(name);
	Check(saved.Write(settings.mode.GetReadPtr(), settings.mode.DataRemaining(), &written));
	mode.Swap(saved);
	queue.Attach(name.Detach());
	CopyMemory(margins, values, sizeof(margins));

Cleanup:
	return hr;
}

namespace
{
	enum
	{
		PreviewPrint = 100, PreviewSetup, PreviewPrevious, PreviewNext, PreviewTimer = 1, PreviewMaxRanges = 64
	};

	enum
	{
		PreviewToolbarInset = 8,
		PreviewButtonWidth = 94,
		PreviewButtonGap = 6,
		PreviewButtonHeight = 27,
		PreviewStatusLeft = PreviewToolbarInset + 4 * (PreviewButtonWidth + PreviewButtonGap) + 6
	};

	static bool IsPrintOwnerOnCurrentThread (HWND owner)
	{
		DWORD process = 0;
		DWORD thread = GetWindowThreadProcessId(owner, &process);
		return process == GetCurrentProcessId() && thread == GetCurrentThreadId();
	}

	struct PrintOwnerLease
	{
		HWND window;
		HWND focus;
		UINT users;
		bool enabled;

		static LRESULT CALLBACK Watch (HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR ref)
		{
			if(WM_DESTROY == message || WM_NCDESTROY == message)
			{
				PrintOwnerLease* lease = reinterpret_cast<PrintOwnerLease*>(ref);
				lease->window = NULL;
				lease->focus = NULL;
				RemoveWindowSubclass(hwnd, Watch, id);
			}
			return DefSubclassProc(hwnd, message, wParam, lParam);
		}

		static HRESULT Acquire (HWND owner, PrintOwnerLease** result)
		{
			HRESULT hr = S_OK;
			DWORD_PTR existing = 0;
			PrintOwnerLease* lease = NULL;
			if(!owner)
			{
				goto Cleanup;
			}
			CheckIf(!IsPrintOwnerOnCurrentThread(owner), E_INVALIDARG);
			if(GetWindowSubclass(owner, Watch, 1, &existing))
			{
				lease = reinterpret_cast<PrintOwnerLease*>(existing);
				lease->users++;
			}
			else
			{
				lease = __new PrintOwnerLease;
				CheckAlloc(lease);
				lease->window = owner;
				lease->focus = GetFocus();
				lease->users = 1;
				lease->enabled = !!IsWindowEnabled(owner);
				if(!SetWindowSubclass(owner, Watch, 1, reinterpret_cast<DWORD_PTR>(lease)))
				{
					__delete lease;
					Check(E_FAIL);
				}
			}
			*result = lease;
			if(lease->enabled && 1 == lease->users)
			{
				EnableWindow(owner, FALSE);
			}

		Cleanup:
			return hr;
		}

		VOID Release (HWND foregroundPreview)
		{
			if(!--users)
			{
				if(window && IsPrintOwnerOnCurrentThread(window))
				{
					RemoveWindowSubclass(window, Watch, 1);
					if(enabled)
					{
						EnableWindow(window, TRUE);
						if(IsPrintOwnerOnCurrentThread(window) && IsWindowEnabled(window))
						{
							if(foregroundPreview && foregroundPreview == GetForegroundWindow())
							{
								SetForegroundWindow(window);
							}
							if(GetForegroundWindow() == window && (focus == window || IsChild(window, focus)))
							{
								SetFocus(focus);
							}
						}
					}
				}
				__delete this;
			}
		}
	};

	struct PrintDialogSettings
	{
		CStackBSTR queue;
		CMemoryStream mode;
		TArray<TritonPrintRange> ranges;
		FLOAT margins[4];
		bool setup;

		PrintDialogSettings () :
			setup(false)
		{
			ZeroMemory(margins, sizeof(margins));
		}
	};

	static HRESULT InitDialogBlocks (const CTritonPreparedPrint& config, HGLOBAL& mode, HGLOBAL& names)
	{
		HRESULT hr = S_OK;
		static const WCHAR driver[] = L"WINSPOOL";
		UINT count = SysStringLen(config.queue);
		ULONG modeBytes = config.mode.DataRemaining();
		UINT offset = sizeof(DEVNAMES) / sizeof(WCHAR);
		CheckIf(count + offset + ARRAYSIZE(driver) + 2 > USHRT_MAX, E_INVALIDARG);
		mode = GlobalAlloc(GMEM_MOVEABLE, modeBytes);
		CheckAlloc(mode);
		PVOID memory = GlobalLock(mode);
		CheckIfGetLastError(!memory);
		CopyMemory(memory, config.mode.GetReadPtr(), modeBytes);
		GlobalUnlock(mode);
		names = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DEVNAMES) + (ARRAYSIZE(driver) + count + 2) * sizeof(WCHAR));
		CheckAlloc(names);
		DEVNAMES* values = static_cast<DEVNAMES*>(GlobalLock(names));
		CheckIfGetLastError(!values);
		PWSTR buffer = reinterpret_cast<PWSTR>(values);
		values->wDriverOffset = static_cast<WORD>(offset);
		CopyMemory(buffer + offset, driver, sizeof(driver));
		offset += ARRAYSIZE(driver);
		values->wDeviceOffset = static_cast<WORD>(offset);
		CopyMemory(buffer + offset, static_cast<BSTR>(config.queue), (count + 1) * sizeof(WCHAR));
		values->wOutputOffset = static_cast<WORD>(offset + count + 1);
		GlobalUnlock(names);

	Cleanup:
		return hr;
	}

	static HRESULT ReadDialogBlocks (HGLOBAL mode, HGLOBAL names, PrintDialogSettings& result)
	{
		HRESULT hr;
		ULONG written;
		const DEVMODEW* source = static_cast<const DEVMODEW*>(GlobalLock(mode));
		const DEVNAMES* name = static_cast<const DEVNAMES*>(GlobalLock(names));
		SIZE_T length = GlobalSize(names) / sizeof(WCHAR);
		CheckIf(!source || !name || length <= name->wDeviceOffset || GlobalSize(mode) < sizeof(DEVMODEW), E_INVALIDARG);
		PCWSTR start = reinterpret_cast<PCWSTR>(name) + name->wDeviceOffset;
		PCWSTR end = start;
		while(end < reinterpret_cast<PCWSTR>(name) + length && *end)
		{
			end++;
		}
		CheckIf(end >= reinterpret_cast<PCWSTR>(name) + length || end == start, E_INVALIDARG);
		result.queue.Attach(SysAllocStringLen(start, static_cast<UINT>(end - start)));
		CheckAlloc(result.queue);
		UINT bytes = source->dmSize + source->dmDriverExtra;
		CheckIf(bytes < sizeof(DEVMODEW) || bytes > GlobalSize(mode), E_INVALIDARG);
		Check(result.mode.Write(source, bytes, &written));

	Cleanup:
		if(source)
		{
			GlobalUnlock(mode);
		}
		if(name)
		{
			GlobalUnlock(names);
		}
		return hr;
	}

	static HRESULT ShowPrintDialog (HWND window, const CTritonPreparedPrint& config, const TArray<TritonPrintRange>& ranges,
		bool rangesValid, PrintDialogSettings& result)
	{
		HRESULT hr;
		PRINTDLGEXW dialog = {sizeof(dialog)};
		PRINTPAGERANGE selections[PreviewMaxRanges];
		CheckIf(ranges.Length() > ARRAYSIZE(selections) && rangesValid, E_INVALIDARG);
		Check(InitDialogBlocks(config, dialog.hDevMode, dialog.hDevNames));
		dialog.hwndOwner = window;
		dialog.Flags = PD_USEDEVMODECOPIESANDCOLLATE | PD_NOSELECTION | PD_NOCURRENTPAGE | PD_HIDEPRINTTOFILE;
		dialog.nStartPage = START_PAGE_GENERAL;
		dialog.nCopies = 1;
		dialog.nMinPage = 1;
		dialog.nMaxPage = static_cast<DWORD>(config.pages->Pages().Length());
		dialog.nMaxPageRanges = ARRAYSIZE(selections);
		dialog.lpPageRanges = selections;
		if(rangesValid && ranges.Length())
		{
			dialog.Flags |= PD_PAGENUMS;
			dialog.nPageRanges = static_cast<DWORD>(ranges.Length());
			for(DWORD i = 0; i < dialog.nPageRanges; i++)
			{
				selections[i].nFromPage = ranges[i].first;
				selections[i].nToPage = ranges[i].last;
			}
		}
		Check(PrintDlgExW(&dialog));
		CheckIfIgnore(PD_RESULT_CANCEL == dialog.dwResultAction, S_FALSE);
		Check(ReadDialogBlocks(dialog.hDevMode, dialog.hDevNames, result));
		if(dialog.Flags & PD_PAGENUMS)
		{
			for(DWORD i = 0; i < dialog.nPageRanges; i++)
			{
				TritonPrintRange range = {selections[i].nFromPage, selections[i].nToPage};
				Check(result.ranges.Append(range));
			}
		}
		result.setup = PD_RESULT_APPLY == dialog.dwResultAction;

	Cleanup:
		if(dialog.hDevMode)
		{
			GlobalFree(dialog.hDevMode);
		}
		if(dialog.hDevNames)
		{
			GlobalFree(dialog.hDevNames);
		}
		return hr;
	}

	static HRESULT ShowPageSetup (HWND window, const CTritonPreparedPrint& config, PrintDialogSettings& result)
	{
		HRESULT hr;
		PAGESETUPDLGW dialog = {sizeof(dialog)};
		const FLOAT* margins = config.pages->Geometry().margins;
		const FLOAT units = 1000.0f / 96.0f;
		Check(InitDialogBlocks(config, dialog.hDevMode, dialog.hDevNames));
		dialog.hwndOwner = window;
		dialog.Flags = PSD_MARGINS | PSD_INTHOUSANDTHSOFINCHES;
		SetRect(&dialog.rtMargin, static_cast<LONG>(margins[CssLeftSide] * units + 0.5f),
			static_cast<LONG>(margins[CssTop] * units + 0.5f), static_cast<LONG>(margins[CssRightSide] * units + 0.5f),
			static_cast<LONG>(margins[CssBottom] * units + 0.5f));
		if(!PageSetupDlgW(&dialog))
		{
			DWORD error = CommDlgExtendedError();
			hr = error ? HRESULT_FROM_WIN32(error) : S_FALSE;
			goto Cleanup;
		}
		Check(ReadDialogBlocks(dialog.hDevMode, dialog.hDevNames, result));
		result.margins[CssLeftSide] = dialog.rtMargin.left / units;
		result.margins[CssTop] = dialog.rtMargin.top / units;
		result.margins[CssRightSide] = dialog.rtMargin.right / units;
		result.margins[CssBottom] = dialog.rtMargin.bottom / units;
		result.setup = true;

	Cleanup:
		if(dialog.hDevMode)
		{
			GlobalFree(dialog.hDevMode);
		}
		if(dialog.hDevNames)
		{
			GlobalFree(dialog.hDevNames);
		}
		return hr;
	}

	static HRESULT SelectPrintFile (HWND owner, PCWSTR extension, CStackBSTR& name)
	{
		HRESULT hr = S_OK;
		WCHAR path[MAX_PATH] = L"";
		OPENFILENAMEW save = {sizeof(save)};
		save.hwndOwner = owner;
		save.lpstrTitle = L"Save Print Output As";
		save.lpstrFilter = L"All files\0*.*\0";
		save.lpstrDefExt = extension;
		save.lpstrFile = path;
		save.nMaxFile = ARRAYSIZE(path);
		save.Flags = OFN_EXPLORER | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_NOREADONLYRETURN;
		for(;;)
		{
			if(!GetSaveFileNameW(&save))
			{
				DWORD error = CommDlgExtendedError();
				hr = error ? HRESULT_FROM_WIN32(error) : S_FALSE;
				goto Cleanup;
			}
			if(INVALID_FILE_ATTRIBUTES == GetFileAttributesW(path))
			{
				break;
			}
			MessageBoxW(owner, L"Choose a new file name for the print output.", L"Printing", MB_OK | MB_ICONINFORMATION);
		}
		name.Attach(SysAllocString(path));
		CheckAlloc(name);

	Cleanup:
		return hr;
	}
}

class CTritonPrintPreview : public CBaseUnknown, public ITritonPrintPreview, public ITritonPreviewLayoutInternal
{
	DWORD m_thread;
	HWND m_window;
	HWND m_statusLabel;
	PrintOwnerLease* m_owner;
	TritonPrintWindowAction m_action;
	TritonPrintPreviewState m_state;
	HRESULT m_result;
	UINT m_generation;
	UINT m_page;
	bool m_validRanges;
	bool m_submit;
	bool m_changeRanges;
	bool m_changeMargins;
	TStackRef<CTritonPrintSnapshot> m_snapshot;
	TStackRef<CTritonPreparedPrint> m_committed;
	TStackRef<CTritonPrintJob> m_task;
	TStackRef<CTritonPrintPreferences> m_preferences;
	CTritonPrintManagerSession* m_systemPrint;
	bool m_triedSystemPrint;
	TArray<TritonPrintRange> m_ranges;
	TArray<TritonPrintRange> m_pendingRanges;
	FLOAT m_margins[4];
	FLOAT m_pendingMargins[4];
	bool m_explicitMargins;
	CStackBSTR m_jobName;
	CStackBSTR m_outputPath;
	CMemoryStream m_bitmap;
	UINT m_bitmapWidth;
	UINT m_bitmapHeight;

	static LRESULT CALLBACK WindowProc (HWND window, UINT message, WPARAM wParam, LPARAM lParam)
	{
		CTritonPrintPreview* preview = reinterpret_cast<CTritonPrintPreview*>(GetWindowLongPtrW(window, GWLP_USERDATA));
		if(WM_NCCREATE == message)
		{
			preview = static_cast<CTritonPrintPreview*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
			preview->m_window = window;
			preview->AddRef();
			SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(preview));
		}
		return preview ? preview->Dispatch(window, message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
	}

	VOID ReleaseOwner (HWND foregroundPreview)
	{
		PrintOwnerLease* lease = m_owner;
		m_owner = NULL;
		if(lease)
		{
			lease->Release(foregroundPreview);
		}
	}

	HRESULT CloseWindow ()
	{
		HRESULT hr = S_OK;
		HWND window = m_window;
		CheckIfIgnore(!window, S_FALSE);
		// Let Windows activate the owner while the preview still owns the foreground.
		ReleaseOwner(window);
		if(m_window == window)
		{
			CheckIfGetLastError(!DestroyWindow(window));
		}

	Cleanup:
		return hr;
	}

	HWND PrintDialogOwner () const
	{
		if(TritonShowPrintDialog == m_action && !m_owner)
		{
			HWND owner = GetWindow(m_window, GW_OWNER);
			if(owner && IsPrintOwnerOnCurrentThread(owner) && IsWindowVisible(owner) && IsWindowEnabled(owner))
			{
				return owner;
			}
		}
		return m_window;
	}

	VOID UpdateControls ()
	{
		if(!m_window)
		{
			return;
		}
		WCHAR text[512] = {};
		bool ready = m_committed && !m_task;
		UINT count = m_committed ? static_cast<UINT>(m_committed->pages->Pages().Length()) : 0;
		if(FAILED(m_result) && E_PENDING != m_result && m_validRanges)
		{
			Formatting::TPrintF(text, ARRAYSIZE(text), NULL, L"Print settings failed (0x%.8X)", static_cast<ULONG>(m_result));
		}
		else if(m_task)
		{
			TStrCchCpy(text, ARRAYSIZE(text), L"Preparing pages...");
		}
		else if(ready)
		{
			if(FAILED(Formatting::TPrintF(text, ARRAYSIZE(text), NULL, L"%u / %u%s   %s", m_page, count,
				m_validRanges ? L"" : L"   (choose a new page range)", static_cast<BSTR>(m_committed->queue))))
			{
				text[ARRAYSIZE(text) - 1] = 0;
			}
		}
		SetWindowTextW(m_statusLabel, text);
		EnableWindow(GetDlgItem(m_window, PreviewPrint), ready);
		EnableWindow(GetDlgItem(m_window, PreviewSetup), ready);
		EnableWindow(GetDlgItem(m_window, PreviewPrevious), ready && m_page > 1);
		EnableWindow(GetDlgItem(m_window, PreviewNext), ready && m_page < count);
		InvalidateRect(m_window, NULL, TRUE);
	}

	HRESULT UpdateBitmap ()
	{
		HRESULT hr;
		TStackRef<IWICBitmapSource> image;
		UINT width, height;
		PBYTE pixels;
		CMemoryStream bitmap;
		Check(m_committed->pages->RasterizePage(m_page, 96, &image));
		Check(image->GetSize(&width, &height));
		Check(bitmap.WriteAdvance(&pixels, width * height * 4));
		Check(image->CopyPixels(NULL, width * 4, width * height * 4, pixels));
		m_bitmap.Swap(bitmap);
		m_bitmapWidth = width;
		m_bitmapHeight = height;

	Cleanup:
		return hr;
	}

	VOID Paint ()
	{
		PAINTSTRUCT paint;
		HDC dc = BeginPaint(m_window, &paint);
		if(dc)
		{
			FillRect(dc, &paint.rcPaint, GetSysColorBrush(COLOR_APPWORKSPACE));
		}
		if(m_bitmap.DataRemaining() && dc)
		{
			RECT client;
			BITMAPINFO info = {0};
			GetClientRect(m_window, &client);
			INT availableWidth = max(1, client.right - 24);
			INT availableHeight = max(1, client.bottom - 54);
			INT width = max(1, min(availableWidth, MulDiv(availableHeight, m_bitmapWidth, m_bitmapHeight)));
			INT height = max(1, MulDiv(width, m_bitmapHeight, m_bitmapWidth));
			info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
			info.bmiHeader.biWidth = m_bitmapWidth;
			info.bmiHeader.biHeight = -static_cast<LONG>(m_bitmapHeight);
			info.bmiHeader.biPlanes = 1;
			info.bmiHeader.biBitCount = 32;
			info.bmiHeader.biCompression = BI_RGB;
			SetStretchBltMode(dc, HALFTONE);
			StretchDIBits(dc, (client.right - width) / 2, 44, width, height, 0, 0, m_bitmapWidth, m_bitmapHeight,
				m_bitmap.GetReadPtr(), &info, DIB_RGB_COLORS, SRCCOPY);
		}
		EndPaint(m_window, &paint);
	}

	VOID Resize ()
	{
		RECT client;
		if(m_statusLabel && GetClientRect(m_window, &client))
		{
			SetWindowPos(m_statusLabel, NULL, PreviewStatusLeft, PreviewToolbarInset,
				max(0, client.right - PreviewStatusLeft - PreviewToolbarInset), PreviewButtonHeight,
				SWP_NOZORDER | SWP_NOACTIVATE);
		}
		InvalidateRect(m_window, NULL, FALSE);
	}

	HRESULT Submit ()
	{
		HRESULT hr;
		TStackRef<ITritonPrintJob> job;
		CStackBSTR output;
		BSTR path = NULL;
		if(m_committed->fileExtension)
		{
			if(!m_outputPath)
			{
				Check(SelectPrintFile(PrintDialogOwner(), m_committed->fileExtension, output));
				if(S_FALSE == hr)
				{
					if(TritonShowPrintDialog == m_action && m_window)
					{
						CloseWindow();
					}
					goto Cleanup;
				}
			}
			CheckIfIgnore(!m_window, S_FALSE);
			path = output ? static_cast<BSTR>(output) : static_cast<BSTR>(m_outputPath);
		}
		Check(QueueCommitted(path, &job));
		if(TritonShowPrintDialog == m_action && m_window)
		{
			Check(CloseWindow());
		}

	Cleanup:
		return hr;
	}

	HRESULT Reconfigure (PrintDialogSettings& settings, bool setup)
	{
		HRESULT hr;
		TritonPrintJobOptions options = {sizeof(options)};
		options.printer = settings.queue;
		options.name = m_jobName;
		if(setup || m_explicitMargins)
		{
			options.flags |= TritonPrintExplicitMargins;
			CopyMemory(options.margins, setup ? settings.margins : m_margins, sizeof(m_margins));
		}
		m_changeRanges = !setup;
		m_changeMargins = setup;
		m_submit = !setup && !settings.setup;
		m_pendingRanges.Swap(settings.ranges);
		CopyMemory(m_pendingMargins, settings.margins, sizeof(m_pendingMargins));
		hr = Prepare(options, settings.mode.TGetReadPtr<DEVMODEW>(), settings.mode.DataRemaining());
		return hr;
	}

	VOID ExplainInvalidRanges ()
	{
		WCHAR ranges[192] = L"", text[384];
		PWSTR end = ranges;
		size_t remaining = ARRAYSIZE(ranges);
		for(INT i = 0; i < m_ranges.Length(); i++)
		{
			const TritonPrintRange& range = m_ranges[i];
			INT cch;

			if(remaining < 28)
			{
				TStrCchCpy(end, remaining, L", ...");
				break;
			}

			PCWSTR comma = i ? L", " : L"";
			if(range.first == range.last)
			{
				Formatting::TPrintF(end, remaining, &cch, L"%ls%u", comma, range.first);
			}
			else
			{
				Formatting::TPrintF(end, remaining, &cch, L"%ls%u-%u", comma, range.first, range.last);
			}

			end += cch;
			remaining -= cch;
		}
		if(SUCCEEDED(Formatting::TPrintF(text, ARRAYSIZE(text), NULL,
			L"This layout has %u pages. The requested range (%s) is outside it.\n"
			L"Choose a new range or explicitly select all pages.", static_cast<UINT>(m_committed->pages->Pages().Length()), ranges)))
		{
			MessageBoxW(m_window, text, L"Print Preview", MB_OK | MB_ICONINFORMATION);
		}
	}

	HRESULT Dialog (bool setup)
	{
		HRESULT hr;
		PrintDialogSettings settings;
		CheckIfIgnore(!m_committed || m_task, S_FALSE);
		if(setup)
		{
			Check(ShowPageSetup(m_window, *m_committed, settings));
		}
		else
		{
			if(!m_validRanges)
			{
				ExplainInvalidRanges();
				CheckIfIgnore(!m_window, S_FALSE);
			}
			if(TritonShowPrintDialog == m_action && m_owner && m_owner->window &&
				m_owner->enabled && 1 == m_owner->users && IsWindowVisible(m_owner->window))
			{
				// The common dialog manages modality and activation for the actual application window.
				ReleaseOwner(NULL);
				CheckIfIgnore(!m_window, S_FALSE);
			}
			if(TritonShowPrintDialog == m_action && !m_triedSystemPrint && !m_ranges.Length() && !m_outputPath &&
				(!m_preferences || !m_preferences->queue) && PrintDialogOwner() != m_window)
			{
				m_triedSystemPrint = true;
				HWND window = m_window;
				TStackRef<CTritonPreparedPrint> initial(m_committed);
				TStackRef<CTritonPrintSnapshot> snapshot(m_snapshot);
				CTritonPrintManagerSession* session = NULL;
				hr = OpenTritonPrintManager(PrintDialogOwner(), snapshot, initial->sheet, m_jobName,
					m_explicitMargins ? m_margins : NULL, &session);
				if(m_window != window)
				{
					CloseTritonPrintManager(session);
					hr = S_FALSE;
					goto Cleanup;
				}
				if(SUCCEEDED(hr))
				{
					m_systemPrint = session;
					goto Cleanup;
				}
				if(HRESULT_FROM_WIN32(ERROR_CANCELLED) == hr || E_ABORT == hr)
				{
					CloseWindow();
					hr = S_FALSE;
					goto Cleanup;
				}
			}
			Check(ShowPrintDialog(PrintDialogOwner(), *m_committed, m_ranges, m_validRanges, settings));
		}
		CheckIfIgnore(!m_window, S_FALSE);
		if(S_FALSE == hr)
		{
			if(TritonShowPreview != m_action)
			{
				CloseWindow();
			}
		}
		else
		{
			hr = Reconfigure(settings, setup);
		}

	Cleanup:
		return hr;
	}

	VOID Poll ()
	{
		if(m_systemPrint)
		{
			bool fallback = false;
			HRESULT result = PollTritonPrintManager(m_systemPrint, fallback);
			if(E_PENDING != result)
			{
				CTritonPrintManagerSession* session = m_systemPrint;
				m_systemPrint = NULL;
				CloseTritonPrintManager(session);
				if(fallback && m_window)
				{
					result = Dialog(false);
					if(SUCCEEDED(result))
					{
						return;
					}
				}
				if(FAILED(result) && m_window)
				{
					PCWSTR message = HRESULT_FROM_WIN32(ERROR_INVALID_INDEX) == result ?
						L"The requested page range is outside the final layout. Reopen Print and confirm a valid range." :
						L"Unable to submit the print request.";
					MessageBoxW(PrintDialogOwner(), message, L"Printing", MB_OK | MB_ICONWARNING);
				}
				if(m_window)
				{
					CloseWindow();
				}
			}
			return;
		}
		TritonPrintJobStatusInternal status = {sizeof(status)};
		if(!m_task || FAILED(m_task->GetStatus(&status)) || status.state < TritonPrintCompleted)
		{
			return;
		}
		TStackRef<CTritonPreparedPrint> next;
		bool first = !m_committed;
		HRESULT hr = status.result;
		if(SUCCEEDED(hr) && S_OK != m_task->GetPrepared(&next))
		{
			hr = E_UNEXPECTED;
		}
		m_task.Release();
		m_result = hr;
		if(SUCCEEDED(hr))
		{
			if(first || static_cast<CTritonPaginatedDocument*>(next->pages) != static_cast<CTritonPaginatedDocument*>(m_committed->pages))
			{
				m_generation++;
				m_bitmap.Reset();
			}
			m_committed.Set(next);
			if(m_changeRanges)
			{
				m_ranges.Swap(m_pendingRanges);
			}
			if(m_changeMargins)
			{
				CopyMemory(m_margins, m_pendingMargins, sizeof(m_margins));
				m_explicitMargins = true;
				if(m_preferences)
				{
					hr = m_preferences->Store(*m_committed, m_margins);
				}
			}
			m_page = min(m_page, static_cast<UINT>(m_committed->pages->Pages().Length()));
			m_validRanges = SUCCEEDED(m_committed->pages->ValidateRanges(m_ranges.Length() ? &m_ranges[0] : NULL,
				static_cast<UINT>(m_ranges.Length())));
			m_result = m_validRanges ? S_OK : HRESULT_FROM_WIN32(ERROR_INVALID_INDEX);
			if(TritonShowPreview == m_action && !m_bitmap.DataRemaining())
			{
				hr = UpdateBitmap();
				if(FAILED(hr))
				{
					m_result = hr;
				}
			}
		}
		m_state = m_committed ? TritonPrintPreviewReady : TritonPrintPreviewFailed;
		UpdateControls();
		if(SUCCEEDED(hr) && first && TritonShowPreview != m_action)
		{
			m_result = Dialog(TritonShowPageSetup == m_action);
		}
		else if(SUCCEEDED(hr) && m_submit)
		{
			m_submit = false;
			if(m_validRanges)
			{
				m_result = Submit();
			}
			else if(m_window)
			{
				if(TritonShowPrintDialog == m_action)
				{
					if(!m_owner)
					{
						hr = PrintOwnerLease::Acquire(GetWindow(m_window, GW_OWNER), &m_owner);
						if(FAILED(hr))
						{
							m_result = hr;
						}
					}
					if(SUCCEEDED(hr) && m_window)
					{
						m_action = TritonShowPreview;
						ShowWindow(m_window, SW_SHOWNORMAL);
					}
				}
				if(SUCCEEDED(hr) && m_window)
				{
					ExplainInvalidRanges();
				}
			}
		}
		else if(!first && SUCCEEDED(hr) && (TritonShowPrintDialog == m_action ||
			(m_changeMargins && TritonShowPageSetup == m_action)))
		{
			CloseWindow();
		}
		if(FAILED(m_result) && m_window && TritonShowPreview != m_action && !m_task)
		{
			MessageBoxW(PrintDialogOwner(), L"Unable to prepare the print request.", L"Printing", MB_OK | MB_ICONWARNING);
			if(m_window)
			{
				CloseWindow();
			}
		}
	}

	LRESULT Dispatch (HWND window, UINT message, WPARAM wParam, LPARAM lParam)
	{
		TStackRef<CTritonPrintPreview> keep(this);
		switch(message)
		{
		case WM_CLOSE:
			CloseWindow();
			return 0;
		case WM_TIMER:
			Poll();
			return 0;
		case WM_SIZE:
			Resize();
			return 0;
		case WM_ERASEBKGND:
			return 1;
		case WM_PAINT:
			Paint();
			return 0;
		case WM_COMMAND:
			if(LOWORD(wParam) == PreviewPrint || LOWORD(wParam) == PreviewSetup)
			{
				HRESULT changed = Dialog(LOWORD(wParam) == PreviewSetup);
				if(FAILED(changed))
				{
					m_result = changed;
				}
				UpdateControls();
				return 0;
			}
			if(m_committed && (LOWORD(wParam) == PreviewPrevious || LOWORD(wParam) == PreviewNext))
			{
				UINT pages = static_cast<UINT>(m_committed->pages->Pages().Length());
				UINT page = LOWORD(wParam) == PreviewNext ? min(pages, m_page + 1) : max(1U, m_page - 1);
				if(page != m_page)
				{
					m_page = page;
					m_result = UpdateBitmap();
					UpdateControls();
				}
				return 0;
			}
			break;
		case WM_NCDESTROY:
			{
				CMemoryStream empty;
				m_bitmap.Swap(empty);
			}
			KillTimer(window, PreviewTimer);
			if(m_systemPrint)
			{
				CTritonPrintManagerSession* session = m_systemPrint;
				m_systemPrint = NULL;
				CloseTritonPrintManager(session);
			}
			if(m_task)
			{
				m_task->Cancel();
				m_task.Release();
			}
			m_snapshot.Release();
			m_committed.Release();
			m_preferences.Release();
			SetWindowLongPtrW(window, GWLP_USERDATA, 0);
			m_window = NULL;
			m_statusLabel = NULL;
			m_state = TritonPrintPreviewClosed;
			ReleaseOwner(NULL);
			Release();
			break;
		}
		return DefWindowProcW(window, message, wParam, lParam);
	}

	HRESULT Prepare (const TritonPrintJobOptions& options, const DEVMODEW* mode = NULL, ULONG modeSize = 0)
	{
		HRESULT hr;
		TStackRef<CTritonPrintJob> task;
		task.Attach(__new CTritonPrintJob);
		CheckAlloc(task);
		Check(task->Start(&options, m_snapshot, true, m_committed, mode, modeSize));
		m_task.Set(task);
		m_state = m_committed ? TritonPrintPreviewRepaginating : TritonPrintPreviewInitializing;
		m_result = E_PENDING;
		UpdateControls();

	Cleanup:
		return hr;
	}

public:
	CTritonPrintPreview () :
		m_thread(GetCurrentThreadId()), m_window(NULL), m_statusLabel(NULL), m_owner(NULL), m_action(TritonShowPreview),
		m_state(TritonPrintPreviewInitializing), m_result(E_PENDING), m_generation(0), m_page(1), m_validRanges(true),
		m_submit(false), m_changeRanges(false), m_changeMargins(false), m_systemPrint(NULL), m_triedSystemPrint(false),
		m_explicitMargins(false), m_bitmapWidth(0), m_bitmapHeight(0)
	{
		ZeroMemory(m_margins, sizeof(m_margins));
		ZeroMemory(m_pendingMargins, sizeof(m_pendingMargins));
		DLLAddRef();
	}

	~CTritonPrintPreview ()
	{
		DLLRelease();
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonPrintPreview)
		UNK_INTERFACE(ITritonPreviewLayoutInternal)
		*ppvObj = NULL;
	END_UNK_MAP

	HRESULT Open (CTritonPrintSnapshot* snapshot, const TritonPrintJobOptions& options, HWND owner,
		TritonPrintPreviewShow show, TritonPrintWindowAction action, CTritonPrintPreferences* preferences)
	{
		HRESULT hr;
		HMODULE module;
		WNDCLASSEXW cls = {sizeof(cls)};
		TritonPrintJobOptions request = options;
		const DEVMODEW* priorMode = NULL;
		ULONG priorBytes = 0;
		CheckIf(owner && !IsPrintOwnerOnCurrentThread(owner), E_INVALIDARG);
		m_action = action;
		m_snapshot.Set(snapshot);
		m_preferences.Set(preferences);
		if(preferences && preferences->queue && !SysStringLen(request.printer))
		{
			request.printer = preferences->queue;
			priorMode = preferences->mode.TGetReadPtr<DEVMODEW>();
			priorBytes = preferences->mode.DataRemaining();
			if(!(request.flags & TritonPrintExplicitMargins))
			{
				request.flags |= TritonPrintExplicitMargins;
				CopyMemory(request.margins, preferences->margins, sizeof(request.margins));
			}
		}
		m_explicitMargins = 0x0 != (request.flags & TritonPrintExplicitMargins);
		CopyMemory(m_margins, request.margins, sizeof(m_margins));
		if(SysStringLen(request.name))
		{
			m_jobName.Attach(SysAllocStringLen(request.name, SysStringLen(request.name)));
			CheckAlloc(m_jobName);
		}
		if(SysStringLen(request.outputPath))
		{
			m_outputPath.Attach(SysAllocStringLen(request.outputPath, SysStringLen(request.outputPath)));
			CheckAlloc(m_outputPath);
		}
		for(UINT i = 0; i < request.rangeCount; i++)
		{
			Check(m_ranges.Append(request.ranges[i]));
		}
		CheckIfGetLastError(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
			reinterpret_cast<PCWSTR>(&WindowProc), &module));
		cls.hInstance = module;
		cls.lpszClassName = L"Simbey.Triton.PrintPreview";
		cls.lpfnWndProc = WindowProc;
		cls.hCursor = LoadCursorW(NULL, IDC_ARROW);
		cls.hIcon = static_cast<HICON>(LoadImageW(module, MAKEINTRESOURCEW(IDI_TRITON_PRINT), IMAGE_ICON,
			GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_SHARED));
		cls.hIconSm = static_cast<HICON>(LoadImageW(module, MAKEINTRESOURCEW(IDI_TRITON_PRINT), IMAGE_ICON,
			GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
		if(!RegisterClassExW(&cls))
		{
			CheckIfGetLastError(ERROR_CLASS_ALREADY_EXISTS != GetLastError());
		}
		CheckIfGetLastError(!CreateWindowExW(WS_EX_APPWINDOW, cls.lpszClassName, L"Print Preview", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
			CW_USEDEFAULT, CW_USEDEFAULT, 940, 850, owner, NULL, module, this));
		const PCWSTR buttons[] = {L"Print...", L"Page Setup...", L"Previous", L"Next"};
		for(UINT i = 0; i < ARRAYSIZE(buttons); i++)
		{
			CheckIfGetLastError(!CreateWindowExW(0, L"BUTTON", buttons[i], WS_CHILD | WS_VISIBLE | WS_TABSTOP,
				PreviewToolbarInset + i * (PreviewButtonWidth + PreviewButtonGap), PreviewToolbarInset,
				PreviewButtonWidth, PreviewButtonHeight, m_window, reinterpret_cast<HMENU>(PreviewPrint + i), module, NULL));
		}
		m_statusLabel = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
			PreviewStatusLeft, PreviewToolbarInset, 0, PreviewButtonHeight, m_window, NULL, module, NULL);
		CheckIfGetLastError(!m_statusLabel);
		Resize();
		Check(PrintOwnerLease::Acquire(owner, &m_owner));
		CheckIf(!m_window, OLE_E_NOCONNECTION);
		CheckIfGetLastError(!SetTimer(m_window, PreviewTimer, 30, NULL));
		Check(Prepare(request, priorMode, priorBytes));
		if(TritonShowPreview == action)
		{
			ShowWindow(m_window, TritonPrintPreviewMaximized == show ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
		}

	Cleanup:
		if(FAILED(hr) && m_window)
		{
			CloseWindow();
		}
		return hr;
	}

	IFACEMETHOD(GetStatus)(TritonPrintPreviewStatus* status)
	{
		HRESULT hr = S_OK;
		CheckIf(m_thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
		CheckIf(!status, E_POINTER);
		CheckIf(status->cbSize < sizeof(TritonPrintPreviewStatus), E_INVALIDARG);
		status->state = m_state;
		status->result = m_result;
		status->generation = m_generation;
		status->pageCount = m_committed ? static_cast<UINT>(m_committed->pages->Pages().Length()) : 0;
		status->window = m_window;

	Cleanup:
		return hr;
	}

	IFACEMETHOD(Close)()
	{
		HRESULT hr = S_OK;
		CheckIf(m_thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
		hr = CloseWindow();

	Cleanup:
		return hr;
	}

	IFACEMETHOD(GetLayout)(CTritonPaginatedDocument** document)
	{
		HRESULT hr = S_OK;
		CheckIf(m_thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
		CheckIf(!document, E_POINTER);
		*document = NULL;
		CheckIf(!m_committed, E_PENDING);
		*document = m_committed->pages;
		(*document)->AddRef();

	Cleanup:
		return hr;
	}

	IFACEMETHOD(QueueCommitted)(BSTR outputPath, ITritonPrintJob** result)
	{
		HRESULT hr;
		TStackRef<CTritonPrintJob> job;
		TritonPrintJobOptions options = {sizeof(options)};
		CheckIf(!result, E_POINTER);
		*result = NULL;
		CheckIf(m_thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
		CheckIf(!m_committed || m_task, E_PENDING);
		options.name = m_jobName;
		options.ranges = m_ranges.Length() ? &m_ranges[0] : NULL;
		options.rangeCount = static_cast<UINT>(m_ranges.Length());
		options.outputPath = outputPath;
		Check(CTritonPrintJob::ValidateOptions(&options));
		Check(m_committed->pages->ValidateRanges(options.ranges, options.rangeCount));
		job.Attach(__new CTritonPrintJob);
		CheckAlloc(job);
		Check(job->Start(&options, NULL, false, m_committed));
		*result = job.Detach();

	Cleanup:
		return hr;
	}
};

HRESULT OpenTritonPrintPreview (CTritonPrintSnapshot* snapshot, const TritonPrintJobOptions& options,
	HWND owner, TritonPrintPreviewShow show, TritonPrintWindowAction action, CTritonPrintPreferences* preferences,
	ITritonPrintPreview** result)
{
	HRESULT hr;
	TStackRef<CTritonPrintPreview> preview;
	preview.Attach(__new CTritonPrintPreview);
	CheckAlloc(preview);
	Check(preview->Open(snapshot, options, owner, show, action, preferences));
	if(result)
	{
		*result = preview.Detach();
	}

Cleanup:
	return hr;
}
