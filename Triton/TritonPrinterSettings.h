#pragma once

#include "Library\Core\CoreDefs.h"
#include "Library\Core\MemoryStream.h"
#include "Library\Util\StackBSTR.h"
#include "TritonCss.h"

struct TritonPrintSheet
{
	FLOAT width;
	FLOAT height;
	FLOAT minimumMargins[4];
};

struct TritonPageGeometry
{
	TritonPrintSheet sheet;
	FLOAT margins[4];
	FLOAT width;
	FLOAT height;
};

class CTritonPrinterSettings
{
	CStackBSTR m_queue;
	CMemoryStream m_mode;
	TritonPrintSheet m_sheet;

	CTritonPrinterSettings (const CTritonPrinterSettings&);
	CTritonPrinterSettings& operator= (const CTritonPrinterSettings&);

public:
	CTritonPrinterSettings ();
	HRESULT Resolve (BSTR queue, const DEVMODEW* requested = NULL, ULONG bytes = 0);
	HRESULT RequestMedia (FLOAT width, FLOAT height);
	HRESULT FileOutputExtension (PCWSTR* extension) const;
	PCWSTR Queue () const;
	const CMemoryStream& Mode () const;
	const TritonPrintSheet& Sheet () const;
};

HRESULT ResolveTritonPageGeometry (const TritonPrintSheet& sheet, const TritonCssPage& css, const FLOAT* margins,
	TritonPageGeometry& geometry);
HRESULT ReadTritonPrinterSheet (PCWSTR queue, const DEVMODEW* mode, ULONG bytes, TritonPrintSheet& sheet);
bool TritonSamePaper (const TritonPrintSheet& sheet, FLOAT width, FLOAT height);
