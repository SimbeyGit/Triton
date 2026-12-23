#pragma once

#include "Library\Core\CoreDefs.h"
#include "Library\Util\StackBSTR.h"

class CTritonPrintDecorations
{
	CStackBSTR m_format[2];
	CStackBSTR m_value[6];

public:
	HRESULT Capture (BSTR header, BSTR footer, BSTR title, BSTR url);
	bool HasBand (UINT band) const;
	HRESULT Expand (UINT band, UINT page, UINT pages, CStackBSTR (&slots)[3]) const;
};
