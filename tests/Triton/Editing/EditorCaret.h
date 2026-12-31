#pragma once

#include <msctf.h>

// Request the focused editor's caret rectangle synchronously. This exercises
// the layout used by text services without depending on the blink interval.
class CEditorCaretProbe : public CBaseUnknown, public ITfEditSession
{
public:
	TStackRef<ITfContext> m_context;
	RECT m_bounds;
	LONG m_offset;

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITfEditSession)
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHODIMP DoEditSession (TfEditCookie cookie)
	{
		HRESULT hr;
		TStackRef<ITfContextView> view;
		TStackRef<ITfRangeACP> range;
		LONG length;
		TF_SELECTION selection = {0};
		ULONG fetched;
		BOOL empty;
		BOOL clipped;
		Check(m_context->GetSelection(cookie, TF_DEFAULT_SELECTION, 1, &selection, &fetched));
		CheckIf(1 != fetched || !selection.range, E_FAIL);
		Check(selection.range->IsEmpty(cookie, &empty));
		CheckIf(!empty, E_FAIL);
		Check(selection.range->QueryInterface(IID_PPV_ARGS(&range)));
		Check(range->GetExtent(&m_offset, &length));
		Check(m_context->GetActiveView(&view));
		Check(view->GetTextExt(cookie, selection.range, &m_bounds, &clipped));
		CheckIf(clipped || IsRectEmpty(&m_bounds), E_FAIL);

	Cleanup:
		SafeRelease(selection.range);
		return hr;
	}
};

static HRESULT ReadEditorCaret (HWND editor, RECT& bounds, LONG* offset = NULL)
{
	HRESULT hr;
	TStackRef<ITfThreadMgr> manager;
	TStackRef<ITfClientId> clients;
	TStackRef<ITfDocumentMgr> focused;
	TStackRef<ITfContextView> view;
	TStackRef<CEditorCaretProbe> probe;
	const CLSID probeId = {0x99a6e184, 0xc122, 0x4503, {0x95, 0x2f, 0xa2, 0xed, 0x8a, 0xbd, 0xd4, 0x10}};
	TfClientId client;
	HWND active;
	HRESULT result;
	MSG message;
	typedef HRESULT (WINAPI* GetThreadManager)(ITfThreadMgr** manager);
	HMODULE module = GetModuleHandleW(L"msctf.dll");
	GetThreadManager get = module ? reinterpret_cast<GetThreadManager>(GetProcAddress(module, "TF_GetThreadMgr")) : NULL;
	CheckIf(!get, E_UNEXPECTED);
	// Apply posted document revisions before taking a synchronous read lock.
	for(UINT i = 0; PeekMessageW(&message, editor, 0, 0, PM_REMOVE); i++)
	{
		CheckIf(i >= 256, HRESULT_FROM_WIN32(ERROR_TIMEOUT));
		DispatchMessageW(&message);
	}
	Check(get(&manager));
	CheckIf(!manager, E_UNEXPECTED);
	Check(manager.QueryInterface(&clients));
	Check(clients->GetClientId(probeId, &client));
	Check(manager->GetFocus(&focused));
	CheckIf(!focused, E_UNEXPECTED);
	probe.Attach(__new CEditorCaretProbe);
	CheckAlloc(probe);
	Check(focused->GetTop(&probe->m_context));
	CheckIf(!probe->m_context, E_UNEXPECTED);
	Check(probe->m_context->GetActiveView(&view));
	Check(view->GetWnd(&active));
	CheckIf(active != editor, E_FAIL);
	Check(probe->m_context->RequestEditSession(client, probe, TF_ES_SYNC | TF_ES_READ, &result));
	Check(result);
	if(offset)
	{
		*offset = probe->m_offset;
	}
	bounds = probe->m_bounds;
	MapWindowPoints(NULL, editor, reinterpret_cast<POINT*>(&bounds), 2);

Cleanup:
	return hr;
}
