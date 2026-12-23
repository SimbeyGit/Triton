#pragma once

#include "TritonPrintJob.h"

enum TritonPrintWindowAction
{
	TritonShowPreview, TritonShowPrintDialog, TritonShowPageSetup
};

class CTritonPrintPreferences : public CBaseUnknown
{
public:
	CStackBSTR queue;
	CMemoryStream mode;
	FLOAT margins[4];
	HRESULT Store (const CTritonPreparedPrint& settings, const FLOAT* margins);

	virtual HRESULT VirtualQueryInterface (REFIID, PVOID* result)
	{
		*result = NULL;
		return E_NOINTERFACE;
	}
};

HRESULT OpenTritonPrintPreview (CTritonPrintSnapshot* snapshot, const TritonPrintJobOptions& options,
	HWND owner, TritonPrintPreviewShow show, TritonPrintWindowAction action, CTritonPrintPreferences* preferences,
	ITritonPrintPreview** result);
