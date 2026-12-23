#include <windows.h>
#include <mshtmhst.h>
#include <mshtmcid.h>
#include "TritonControl.h"
#include "TritonPrintPreview.h"

HRESULT CTritonControl::PrintDirect (const TritonPrintOptions* options, ITritonPrintJob** job)
{
	HRESULT hr;
	TStackRef<CTritonDocument> document;
	CheckIf(!job, E_POINTER);
	*job = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	document.Set(m_srDocument);
	CheckIf(!document, OLECMDERR_E_DISABLED);
	hr = document->PrintDirect(options, job);

Cleanup:
	return hr;
}

HRESULT CTritonControl::ShowPrintPreview (const TritonPrintPreviewOptions* options, ITritonPrintPreview** preview)
{
	HRESULT hr;
	TStackRef<CTritonDocument> document;
	CheckIf(!preview, E_POINTER);
	*preview = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	document.Set(m_srDocument);
	CheckIf(!document, OLECMDERR_E_DISABLED);
	hr = document->ShowPrintPreview(options, preview);

Cleanup:
	return hr;
}

HRESULT CTritonControl::LivePrintDocument (CTritonDocument** result)
{
	HRESULT hr;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIfIgnore(!m_hwnd || !m_srClientSite || !m_srDocument || m_srPendingDocument || m_modeChanges ||
		m_fChangingActivation || m_frameParent || READYSTATE_COMPLETE != m_eDocumentState ||
		m_srDocument->IsDesignMode() || m_srDocument->InScript(), OLECMDERR_E_DISABLED);
	*result = m_srDocument;
	(*result)->AddRef();
	hr = S_OK;

Cleanup:
	return hr;
}

HRESULT CTritonControl::PrintLive (const TritonPrintOptions* options, ITritonPrintJob** job)
{
	HRESULT hr;
	TStackRef<CTritonDocument> document;
	CheckIf(!job, E_POINTER);
	*job = NULL;
	Check(LivePrintDocument(&document));
	hr = document->PrintRepresentation(options, true, job);

Cleanup:
	return hr;
}

HRESULT CTritonControl::PreviewLive (const TritonPrintPreviewOptions* options, ITritonPrintPreview** preview)
{
	HRESULT hr;
	TStackRef<CTritonDocument> document;
	CheckIf(!preview, E_POINTER);
	*preview = NULL;
	Check(LivePrintDocument(&document));
	hr = document->PreviewRepresentation(options, true, preview);

Cleanup:
	return hr;
}

HRESULT CTritonDocument::ShowPrintPreview (const TritonPrintPreviewOptions* options, ITritonPrintPreview** preview)
{
	return PreviewRepresentation(options, false, preview);
}

HRESULT CTritonDocument::PreviewRepresentation (const TritonPrintPreviewOptions* options, bool live, ITritonPrintPreview** preview)
{
	HRESULT hr;
	TritonPrintJobOptions request;
	TStackRef<CTritonPrintSnapshot> snapshot;
	CheckIf(!preview, E_POINTER);
	*preview = NULL;
	CheckIf(options && (options->cbSize < sizeof(TritonPrintPreviewOptions) || options->flags ||
		(TritonPrintPreviewNormal != options->show && TritonPrintPreviewMaximized != options->show)), E_INVALIDARG);
	Check(NormalizeTritonPrintOptions(options ? options->options : NULL, request));
	Check(CaptureConfiguredPrint(&request, &snapshot, live));
	hr = OpenTritonPrintPreview(snapshot, request, options ? options->owner : NULL,
		options ? options->show : TritonPrintPreviewNormal, TritonShowPreview, NULL, preview);

Cleanup:
	return hr;
}

static HRESULT CaptureLegacyArguments (VARIANT* input, TritonPrintJobOptions& options, VARIANT (&values)[3],
	TStackRef<IStream>& mail, SAFEARRAY*& transferred)
{
	HRESULT hr = S_OK;
	CheckIfIgnore(!input || VT_EMPTY == input->vt || VT_NULL == input->vt, S_OK);
	bool historical = (VT_ARRAY | VT_BYREF) == input->vt;
	SAFEARRAY* array = NULL;
	switch(input->vt)
	{
	case VT_ARRAY | VT_BYREF:
	case VT_ARRAY | VT_VARIANT:
		array = input->parray;
		break;
	case VT_ARRAY | VT_VARIANT | VT_BYREF:
		array = input->pparray ? *input->pparray : NULL;
		break;
	default:
		Check(DISP_E_TYPEMISMATCH);
	}
	CheckIf(!array || SafeArrayGetDim(array) != 1 || !(array->fFeatures & FADF_VARIANT) ||
		array->rgsabound[0].cElements != 3 || (historical && array->cLocks), E_INVALIDARG);
	LONG first = array->rgsabound[0].lLbound;
	CheckIf(first > LONG_MAX - 2, E_INVALIDARG);
	for(UINT i = 0; i < ARRAYSIZE(values); i++)
	{
		LONG index = first + i;
		Check(SafeArrayGetElement(array, &index, &values[i]));
	}
	CheckIf((VT_EMPTY != values[0].vt && VT_NULL != values[0].vt && VT_BSTR != values[0].vt) ||
		(VT_EMPTY != values[1].vt && VT_NULL != values[1].vt && VT_BSTR != values[1].vt), DISP_E_TYPEMISMATCH);
	options.header = VT_BSTR == values[0].vt ? values[0].bstrVal : NULL;
	options.footer = VT_BSTR == values[1].vt ? values[1].bstrVal : NULL;
	if(VT_UNKNOWN == values[2].vt || VT_DISPATCH == values[2].vt)
	{
		if(values[2].punkVal)
		{
			Check(values[2].punkVal->QueryInterface(&mail));
			options.mailHeader = mail;
		}
	}
	else
	{
		CheckIf(VT_EMPTY != values[2].vt && VT_NULL != values[2].vt, DISP_E_TYPEMISMATCH);
	}
	if(historical)
	{
		transferred = array;
	}

Cleanup:
	return hr;
}

HRESULT CTritonDocument::ExecutePrintCommand (DWORD command, DWORD execution, VARIANT* input, VARIANT* output)
{
	HRESULT hr;
	TritonPrintJobOptions request = {sizeof(request)};
	VARIANT values[3] = {0};
	SAFEARRAY* transferred = NULL;
	TStackRef<IStream> mail;
	TStackRef<CTritonPrintSnapshot> snapshot;
	TStackRef<CTritonPrintJob> job;
	TStackRef<CTritonPrintPreferences> preferences;
	TStackRef<ITritonPrintPreview> preview;
	HWND owner = m_pControl ? GetAncestor(m_pControl->m_hwnd, GA_ROOT) : NULL;
	CheckIf(OLECMDEXECOPT_SHOWHELP == execution || execution > OLECMDEXECOPT_SHOWHELP, OLECMDERR_E_NOTSUPPORTED);
	Check(CaptureLegacyArguments(input, request, values, mail, transferred));
	Check(CaptureConfiguredPrint(&request, &snapshot));
	if(m_srPrintPreferences)
	{
		preferences.Set(static_cast<CTritonPrintPreferences*>(static_cast<IUnknown*>(m_srPrintPreferences)));
	}
	else
	{
		preferences.Attach(__new CTritonPrintPreferences);
		CheckAlloc(preferences);
		m_srPrintPreferences.Set(preferences);
	}
	if(OLECMDID_PRINT == command && OLECMDEXECOPT_DONTPROMPTUSER == execution)
	{
		const DEVMODEW* mode = NULL;
		ULONG modeSize = 0;
		if(preferences->queue)
		{
			request.printer = preferences->queue;
			mode = preferences->mode.TGetReadPtr<DEVMODEW>();
			modeSize = preferences->mode.DataRemaining();
			request.flags |= TritonPrintExplicitMargins;
			CopyMemory(request.margins, preferences->margins, sizeof(request.margins));
		}
		job.Attach(__new CTritonPrintJob);
		CheckAlloc(job);
		Check(job->Start(&request, snapshot, false, NULL, mode, modeSize));
	}
	else
	{
		TritonPrintWindowAction action = OLECMDID_PAGESETUP == command ? TritonShowPageSetup :
			(OLECMDID_PRINT == command ? TritonShowPrintDialog : TritonShowPreview);
		Check(OpenTritonPrintPreview(snapshot, request, owner, TritonPrintPreviewNormal, action, preferences,
			output && OLECMDID_PRINTPREVIEW == command ? &preview : NULL));
		if(preview)
		{
			output->vt = VT_UNKNOWN;
			output->punkVal = preview.Detach();
		}
	}
	if(transferred)
	{
		SafeArrayDestroy(transferred);
		VariantInit(input);
	}
	hr = S_OK;

Cleanup:
	for(UINT i = 0; i < ARRAYSIZE(values); i++)
	{
		VariantClear(&values[i]);
	}
	return hr;
}
