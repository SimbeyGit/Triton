#include <windows.h>
#include <winspool.h>
#include <float.h>
#include <math.h>
#include <wchar.h>
#include "TritonPrinterSettings.h"

static HRESULT ResolvePrintQueue (BSTR queue, CStackBSTR& name)
{
	HRESULT hr = S_OK;
	CStackBSTR buffer;
	DWORD capacity = 0;
	if(SysStringLen(queue))
	{
		CheckIf(SysStringLen(queue) >= 32768 || wmemchr(queue, L'\0', SysStringLen(queue)), E_INVALIDARG);
		name.Attach(SysAllocStringLen(queue, SysStringLen(queue)));
		CheckAlloc(name);
		goto Cleanup;
	}
	GetDefaultPrinterW(NULL, &capacity);
	CheckIfGetLastError(!capacity);
	for(UINT retry = 0; retry < 3; retry++)
	{
		CheckIf(capacity <= 1 || capacity > 32768, E_INVALIDARG);
		DWORD allocated = capacity;
		buffer.Attach(SysAllocStringLen(NULL, capacity));
		CheckAlloc(buffer);
		if(GetDefaultPrinterW(buffer, &capacity))
		{
			const WCHAR* end = wmemchr(buffer, L'\0', allocated);
			CheckIf(!end || end == static_cast<BSTR>(buffer), E_FAIL);
			name.Attach(SysAllocStringLen(buffer, static_cast<UINT>(end - static_cast<BSTR>(buffer))));
			CheckAlloc(name);
			goto Cleanup;
		}
		CheckIfGetLastError(ERROR_INSUFFICIENT_BUFFER != GetLastError());
	}
	hr = HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);

Cleanup:
	return hr;
}

static bool ValidDeviceMode (const DEVMODEW* mode, ULONG size)
{
	return mode && size >= sizeof(DEVMODEW) && mode->dmSize >= sizeof(DEVMODEW) &&
		mode->dmSize <= size && mode->dmDriverExtra <= size - mode->dmSize;
}

CTritonPrinterSettings::CTritonPrinterSettings ()
{
	ZeroMemory(&m_sheet, sizeof(m_sheet));
}

HRESULT CTritonPrinterSettings::Resolve (BSTR queue, const DEVMODEW* requested, ULONG bytes)
{
	HRESULT hr;
	CStackBSTR name;
	CMemoryStream validated;
	CMemoryStream input;
	TritonPrintSheet sheet = {0};
	HANDLE printer = NULL;
	PBYTE storage;
	CheckIf(requested ? !ValidDeviceMode(requested, bytes) : bytes != 0, E_INVALIDARG);
	Check(ResolvePrintQueue(queue, name));
	CheckIfGetLastError(!OpenPrinterW(name, &printer, NULL));
	LONG size = DocumentPropertiesW(NULL, printer, name, NULL, NULL, 0);
	CheckIf(size < static_cast<LONG>(sizeof(DEVMODEW)) || size > 1024 * 1024, E_FAIL);
	Check(validated.WriteAdvance(&storage, size));
	DEVMODEW* mode = reinterpret_cast<DEVMODEW*>(storage);
	ZeroMemory(mode, size);
	CheckIf(IDOK != DocumentPropertiesW(NULL, printer, name, mode, NULL, DM_OUT_BUFFER) || !ValidDeviceMode(mode, size), E_FAIL);
	if(requested)
	{
		ULONG written;
		CheckIf(requested->dmSize != mode->dmSize || requested->dmDriverExtra != mode->dmDriverExtra ||
			requested->dmDriverVersion != mode->dmDriverVersion || requested->dmSpecVersion != mode->dmSpecVersion ||
			0 != wcsncmp(requested->dmDeviceName, mode->dmDeviceName, CCHDEVICENAME), E_INVALIDARG);
		Check(input.Write(requested, requested->dmSize + requested->dmDriverExtra, &written));
		DEVMODEW* options = const_cast<DEVMODEW*>(input.TGetReadPtr<DEVMODEW>());
		CheckIf(IDOK != DocumentPropertiesW(NULL, printer, name, mode, options, DM_IN_BUFFER | DM_OUT_BUFFER) ||
			!ValidDeviceMode(mode, size), E_FAIL);
	}
	Check(validated.PopWritePtr(size - mode->dmSize - mode->dmDriverExtra, NULL));
	Check(ReadTritonPrinterSheet(name, mode, validated.DataRemaining(), sheet));
	m_queue.Attach(name.Detach());
	m_mode.Swap(validated);
	m_sheet = sheet;

Cleanup:
	if(printer)
	{
		ClosePrinter(printer);
	}
	return hr;
}

HRESULT CTritonPrinterSettings::FileOutputExtension (PCWSTR* extension) const
{
	HRESULT hr;
	HANDLE printer = NULL;
	CMemoryStream storage;
	DWORD bytes = 0;
	PBYTE buffer;
	*extension = NULL;
	CheckIfGetLastError(!OpenPrinterW(m_queue, &printer, NULL));
	GetPrinterW(printer, 2, NULL, 0, &bytes);
	CheckIfGetLastError(!bytes);
	CheckIf(bytes > 1024 * 1024, E_FAIL);
	Check(storage.WriteAdvance(&buffer, bytes));
	CheckIfGetLastError(!GetPrinterW(printer, 2, buffer, bytes, &bytes));
	const PRINTER_INFO_2W* info = reinterpret_cast<const PRINTER_INFO_2W*>(buffer);
	if(info->pPortName && (0 == lstrcmpiW(info->pPortName, L"PORTPROMPT:") || 0 == lstrcmpiW(info->pPortName, L"FILE:")))
	{
		if(info->pDriverName && 0 == lstrcmpiW(info->pDriverName, L"Microsoft Print To PDF"))
		{
			*extension = L"pdf";
		}
		else if(info->pDriverName && 0 == lstrcmpiW(info->pDriverName, L"Microsoft XPS Document Writer v4"))
		{
			*extension = L"oxps";
		}
		else if(info->pDriverName && 0 == lstrcmpiW(info->pDriverName, L"Microsoft XPS Document Writer"))
		{
			*extension = L"xps";
		}
		else
		{
			*extension = L"";
		}
	}

Cleanup:
	if(printer)
	{
		ClosePrinter(printer);
	}
	return hr;
}

HRESULT ReadTritonPrinterSheet (PCWSTR queue, const DEVMODEW* mode, ULONG bytes, TritonPrintSheet& result)
{
	HRESULT hr = S_OK;
	TritonPrintSheet sheet = {0};
	HDC metrics = NULL;
	CheckIf(!ValidDeviceMode(mode, bytes), E_INVALIDARG);
	metrics = CreateICW(L"WINSPOOL", queue, NULL, mode);
	CheckIfGetLastError(!metrics);
	INT dpiX = GetDeviceCaps(metrics, LOGPIXELSX);
	INT dpiY = GetDeviceCaps(metrics, LOGPIXELSY);
	CheckIf(dpiX <= 0 || dpiY <= 0, E_FAIL);
	FLOAT scaleX = 96.0f / dpiX;
	FLOAT scaleY = 96.0f / dpiY;
	sheet.width = GetDeviceCaps(metrics, PHYSICALWIDTH) * scaleX;
	sheet.height = GetDeviceCaps(metrics, PHYSICALHEIGHT) * scaleY;
	sheet.minimumMargins[CssLeftSide] = max(0, GetDeviceCaps(metrics, PHYSICALOFFSETX)) * scaleX;
	sheet.minimumMargins[CssTop] = max(0, GetDeviceCaps(metrics, PHYSICALOFFSETY)) * scaleY;
	sheet.minimumMargins[CssRightSide] = max(0.0f, sheet.width - sheet.minimumMargins[CssLeftSide] - GetDeviceCaps(metrics, HORZRES) * scaleX);
	sheet.minimumMargins[CssBottom] = max(0.0f, sheet.height - sheet.minimumMargins[CssTop] - GetDeviceCaps(metrics, VERTRES) * scaleY);
	CheckIf(sheet.width <= 0.0f || sheet.height <= 0.0f || GetDeviceCaps(metrics, HORZRES) <= 0 || GetDeviceCaps(metrics, VERTRES) <= 0, E_FAIL);
	result = sheet;

Cleanup:
	if(metrics)
	{
		DeleteDC(metrics);
	}
	return hr;
}

bool TritonSamePaper (const TritonPrintSheet& sheet, FLOAT width, FLOAT height)
{
	// Physical GDI caps have already been rounded to printer pixels.
	return fabs(sheet.width - width) <= 1.0 && fabs(sheet.height - height) <= 1.0;
}

HRESULT CTritonPrinterSettings::RequestMedia (FLOAT width, FLOAT height)
{
	HRESULT hr = S_OK;
	CMemoryStream options;
	static const struct
	{
		SHORT paper;
		SHORT width;
		SHORT height;
	} standard[] =
	{
		{DMPAPER_LETTER, 2159, 2794}, {DMPAPER_LEGAL, 2159, 3556}, {DMPAPER_TABLOID, 2794, 4318},
		{DMPAPER_A3, 2970, 4200}, {DMPAPER_A4, 2100, 2970}, {DMPAPER_A5, 1480, 2100}
	};
	ULONG written;
	CheckIf(!m_queue || !_finite(width) || !_finite(height) || width < 1.0f || height < 1.0f ||
		width > 12384.0f || height > 12384.0f, E_INVALIDARG);
	CheckIfIgnore(TritonSamePaper(m_sheet, width, height), S_OK);
	Check(options.Write(m_mode.GetReadPtr(), m_mode.DataRemaining(), &written));
	DEVMODEW* mode = const_cast<DEVMODEW*>(options.TGetReadPtr<DEVMODEW>());
	SHORT across = static_cast<SHORT>(min(width, height) * (254.0f / 96.0f) + 0.5f);
	SHORT along = static_cast<SHORT>(max(width, height) * (254.0f / 96.0f) + 0.5f);
	CheckIf(across <= 0 || along <= 0, E_INVALIDARG);
	mode->dmFields |= DM_ORIENTATION;
	mode->dmOrientation = width > height ? DMORIENT_LANDSCAPE : DMORIENT_PORTRAIT;
	if(!TritonSamePaper(m_sheet, height, width))
	{
		SHORT paper = 0;
		for(UINT i = 0; i < ARRAYSIZE(standard); i++)
		{
			if(abs(standard[i].width - across) <= 2 && abs(standard[i].height - along) <= 2)
			{
				paper = standard[i].paper;
				break;
			}
		}
		mode->dmPaperSize = paper ? paper : DMPAPER_USER;
		mode->dmPaperWidth = across;
		mode->dmPaperLength = along;
		mode->dmFields &= ~(DM_PAPERWIDTH | DM_PAPERLENGTH | DM_FORMNAME);
		mode->dmFields |= DM_PAPERSIZE;
		if(!paper)
		{
			mode->dmFields |= DM_PAPERWIDTH | DM_PAPERLENGTH;
		}
	}
	{
		CTritonPrinterSettings validated;
		Check(validated.Resolve(m_queue, mode, options.DataRemaining()));
		CheckIf(!TritonSamePaper(validated.Sheet(), width, height), HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED));
		m_mode.Swap(validated.m_mode);
		m_sheet = validated.m_sheet;
	}

Cleanup:
	return hr;
}

PCWSTR CTritonPrinterSettings::Queue () const
{
	return m_queue;
}

const CMemoryStream& CTritonPrinterSettings::Mode () const
{
	return m_mode;
}

const TritonPrintSheet& CTritonPrinterSettings::Sheet () const
{
	return m_sheet;
}

HRESULT ResolveTritonPageGeometry (const TritonPrintSheet& sheet, const TritonCssPage& css, const FLOAT* margins,
	TritonPageGeometry& geometry)
{
	HRESULT hr = S_OK;
	TritonPageGeometry resolved = {0};
	CheckIf(!_finite(sheet.width) || !_finite(sheet.height) || sheet.width < 1.0f || sheet.height < 1.0f, E_INVALIDARG);
	resolved.sheet = sheet;
	if(css.width > 0.0f && css.height > 0.0f)
	{
		resolved.sheet.width = css.width;
		resolved.sheet.height = css.height;
	}
	if((2 == css.orientation && resolved.sheet.width < resolved.sheet.height) ||
		(1 == css.orientation && resolved.sheet.width > resolved.sheet.height))
	{
		FLOAT width = resolved.sheet.width;
		resolved.sheet.width = resolved.sheet.height;
		resolved.sheet.height = width;
	}
	bool rotated = (sheet.width > sheet.height) != (resolved.sheet.width > resolved.sheet.height);
	for(UINT side = 0; side < ARRAYSIZE(resolved.margins); side++)
	{
		UINT source = rotated ? (side + (sheet.width > sheet.height ? 1 : 3)) % 4 : side;
		FLOAT margin = margins ? margins[side] : css.margin[side];
		CheckIf(!_finite(sheet.minimumMargins[source]) || !_finite(margin) || sheet.minimumMargins[source] < 0.0f ||
			(margins && margin < 0.0f), E_INVALIDARG);
		resolved.sheet.minimumMargins[side] = sheet.minimumMargins[source];
		resolved.margins[side] = max(margin, resolved.sheet.minimumMargins[side]);
	}
	resolved.width = resolved.sheet.width - resolved.margins[CssLeftSide] - resolved.margins[CssRightSide];
	resolved.height = resolved.sheet.height - resolved.margins[CssTop] - resolved.margins[CssBottom];
	CheckIf(!_finite(resolved.width) || !_finite(resolved.height) || resolved.width < 1.0f || resolved.height < 1.0f ||
		resolved.sheet.width > 100000.0f || resolved.sheet.height > 100000.0f, E_INVALIDARG);
	geometry = resolved;

Cleanup:
	return hr;
}
