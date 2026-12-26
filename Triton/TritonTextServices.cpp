#include <windows.h>
#include <imm.h>
#include <msctf.h>
#include <textstor.h>
#include <math.h>
#include "Library\ActiveX\DLLServer.h"
#include "Library\Core\CoreDefs.h"
#include "TritonControl.h"

#pragma comment(lib, "imm32.lib")

static const TsViewCookie TritonTextView = 0;

typedef HRESULT (WINAPI* PFNGETTHREADMANAGER)(ITfThreadMgr** manager);

// TSF writes to a UTF-16 view while it owns the lock. Apply committed
// text on the window queue, outside the lock and outside composition.
class CTritonTextServices : public CBaseUnknown, public ITextStoreACP, public ITfContextOwnerCompositionSink
{
	CTritonControl* m_control;
	TStackRef<CTritonDocument> m_document;
	TStackRef<ITfThreadMgr> m_manager;
	TStackRef<ITfDocumentMgr> m_context;
	TStackRef<ITfDocumentMgr> m_previous;
	TStackRef<ITextStoreACPSink> m_sink;
	TStackRef<IUnknown> m_sinkIdentity;
	TfClientId m_client;
	HWND m_window;
	DWORD m_lock;
	DWORD m_nextLock;
	DWORD m_mask;
	ULONG m_revision;
	const ULONG m_formIdentity;
	const ULONG m_generation;
	const ULONG_PTR m_load;
	bool m_associated;
	bool m_composing;
	bool m_compositionStarted;
	bool m_compositionUpdated;
	bool m_compositionEnded;
	bool m_selectionPending;
	bool m_pumping;
	TS_SELECTION_ACP m_selection;
	TS_SELECTION_ACP m_reportedSelection;
	CStackBSTR m_snapshot;
	CStackBSTR m_pending;
	CTritonTextServices& operator= (const CTritonTextServices&);

	sysint FormIndex () const
	{
		sysint index = m_formIdentity && m_generation == m_document->m_domGeneration ? m_document->FocusedTextField() : -1;
		if(index >= 0 && m_document->FindDomIdentity(m_formIdentity) == m_document->FocusedDomElement())
		{
			return index;
		}
		return -1;
	}

	HRESULT SendFormComposition (PCWSTR type, bool cancelable, bool provisional = false, BSTR committed = NULL)
	{
		HRESULT hr = S_FALSE;
		TStackRef<CTritonControl> control(m_control);
		TStackRef<CTritonForms> forms(m_document->GetTextContent()->Forms());
		CTritonDomEvent event(type, TritonEventNative, true, cancelable);
		CStackBSTR text;
		BSTR value;
		const sysint field = FormIndex();
		CheckIfIgnore(!control || field < 0, S_FALSE);
		if(provisional && m_pending)
		{
			const TS_TEXTCHANGE change = Difference(m_snapshot, SysStringLen(m_snapshot), m_pending, SysStringLen(m_pending));
			text.Attach(SysAllocStringLen(static_cast<BSTR>(m_pending) + change.acpStart, change.acpNewEnd - change.acpStart));
			CheckAlloc(text);
		}
		value = committed ? committed : static_cast<BSTR>(text);
		event.data = value;
		event.dataLength = SysStringLen(value);
		hr = control->DispatchFormEvent(*forms, forms->Control(field).element, event);

	Cleanup:
		return hr;
	}

	const TritonFormControl* Form () const
	{
		const sysint field = FormIndex();
		return field >= 0 ? &m_document->GetTextContent()->Forms()->Control(field) : NULL;
	}

	ULONG Revision () const
	{
		const TritonFormControl* form = Form();
		return form ? form->textRevision : m_document->m_nRevision;
	}

	bool IsCurrent () const
	{
		return m_control && m_window == m_control->PresentationWindow() && m_control->HasViewFocus() &&
			m_load == m_control->m_nDocumentLoad && m_generation == m_document->m_domGeneration &&
			m_document == static_cast<CTritonDocument*>(m_control->m_srDocument) &&
			(m_formIdentity ? FormIndex() >= 0 : m_document->IsDesignMode());
	}

	PCWSTR TargetText () const
	{
		const TritonFormControl* form = Form();
		return form ? static_cast<BSTR>(form->value) : m_formIdentity ? L"" : m_document->GetTextContent()->GetText();
	}

	UINT TargetLength () const
	{
		const TritonFormControl* form = Form();
		return form ? SysStringLen(form->value) : m_formIdentity ? 0 : m_document->GetTextContent()->GetTextLength();
	}

	PCWSTR Text () const
	{
		return m_pending ? static_cast<BSTR>(m_pending) : TargetText();
	}

	LONG Length () const
	{
		return m_pending ? SysStringLen(m_pending) : TargetLength();
	}

	bool IsRange (LONG start, LONG end) const
	{
		return start >= 0 && start <= end && end <= Length();
	}

	TS_SELECTION_ACP Selection () const
	{
		if(m_selectionPending)
		{
			return m_selection;
		}
		if(const TritonFormControl* form = Form())
		{
			TS_SELECTION_ACP result = {form->selectionStart, form->selectionEnd, {form->selectionBackward ? TS_AE_START : TS_AE_END, FALSE}};
			return result;
		}
		CTritonSelection* selection = m_document->GetSelection();
		UINT anchor = selection->Anchor();
		UINT focus = selection->Focus();
		TS_SELECTION_ACP result = {min(anchor, focus), max(anchor, focus), {focus < anchor ? TS_AE_START : TS_AE_END, FALSE}};
		return result;
	}

	static TS_TEXTCHANGE Difference (PCWSTR oldText, UINT oldLength, PCWSTR newText, UINT newLength)
	{
		UINT first = 0;
		while(first < oldLength && first < newLength && oldText[first] == newText[first])
		{
			first++;
		}
		while(oldLength > first && newLength > first && oldText[oldLength - 1] == newText[newLength - 1])
		{
			oldLength--;
			newLength--;
		}
		TS_TEXTCHANGE change = {first, oldLength, newLength};
		return change;
	}

	VOID PostUpdate ()
	{
		if(IsCurrent())
		{
			m_control->QueueTextServicesUpdate();
			m_control->InvalidatePresentation();
		}
	}

	VOID ReportChanges ()
	{
		if(!IsCurrent() || m_pending || m_composing)
		{
			return;
		}
		TStackRef<ITextStoreACPSink> sink(m_sink);
		if(m_revision != Revision())
		{
			TS_TEXTCHANGE change = Difference(m_snapshot, m_snapshot.Length(), TargetText(), TargetLength());
			BSTR snapshot = SysAllocStringLen(TargetText(), TargetLength());
			if(snapshot)
			{
				m_snapshot.Attach(snapshot);
				m_revision = Revision();
				if(sink && (m_mask & TS_AS_TEXT_CHANGE) && (change.acpStart != change.acpOldEnd || change.acpStart != change.acpNewEnd))
				{
					sink->OnTextChange(0, &change);
				}
			}
		}
		if(sink && IsCurrent() && (m_mask & TS_AS_SEL_CHANGE))
		{
			TS_SELECTION_ACP current = Selection();
			if(current.acpStart != m_reportedSelection.acpStart || current.acpEnd != m_reportedSelection.acpEnd ||
				current.style.ase != m_reportedSelection.style.ase)
			{
				m_reportedSelection = current;
				sink->OnSelectionChange();
			}
		}
		if(sink && IsCurrent() && (m_mask & TS_AS_LAYOUT_CHANGE))
		{
			sink->OnLayoutChange(TS_LC_CHANGE, TritonTextView);
		}
	}

public:
	CTritonTextServices (CTritonControl* control, CTritonDocument* document, HWND window, ULONG formIdentity) :
		m_control(control), m_document(document), m_client(TF_CLIENTID_NULL), m_window(window), m_lock(0), m_nextLock(0),
		m_mask(0), m_revision(0), m_formIdentity(formIdentity), m_generation(document->m_domGeneration),
		m_load(control->m_nDocumentLoad), m_associated(false),
		m_composing(false), m_compositionStarted(false), m_compositionUpdated(false), m_compositionEnded(false),
		m_selectionPending(false), m_pumping(false)
	{
		m_revision = Revision();
		ZeroMemory(&m_selection, sizeof(m_selection));
		m_reportedSelection = Selection();
		DLLAddRef();
	}

	~CTritonTextServices ()
	{
		DLLRelease();
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITextStoreACP)
		UNK_INTERFACE(ITfContextOwnerCompositionSink)
		*ppvObj = NULL;
	END_UNK_MAP

	HRESULT Initialize ()
	{
		HRESULT hr;
		TStackRef<ITfContext> textContext;
		TStackRef<ITfThreadMgr> manager;
		TStackRef<ITfDocumentMgr> context;
		TStackRef<ITfDocumentMgr> previous;
		TfEditCookie cookie;
		m_snapshot.Attach(SysAllocStringLen(Text(), Length()));
		CheckAlloc(m_snapshot);
		HMODULE msctf = GetModuleHandleW(L"msctf.dll");
		PFNGETTHREADMANAGER getManager = msctf ? reinterpret_cast<PFNGETTHREADMANAGER>(GetProcAddress(msctf, "TF_GetThreadMgr")) : NULL;
		if(getManager)
		{
			getManager(&m_manager);
		}
		if(!m_manager)
		{
			Check(CoCreateInstance(CLSID_TF_ThreadMgr, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&m_manager)));
		}
		Check(m_manager->Activate(&m_client));
		Check(m_manager->CreateDocumentMgr(&m_context));
		Check(m_context->CreateContext(m_client, 0, static_cast<ITextStoreACP*>(this), &textContext, &cookie));
		manager.Set(m_manager);
		context.Set(m_context);
		Check(context->Push(textContext));
		CheckIf(!IsCurrent(), E_ABORT);
		Check(manager->AssociateFocus(m_window, context, &previous));
		if(!IsCurrent())
		{
			TStackRef<ITfDocumentMgr> focused;
			if(SUCCEEDED(manager->GetFocus(&focused)) && focused == static_cast<ITfDocumentMgr*>(context))
			{
				TStackRef<ITfDocumentMgr> replaced;
				manager->AssociateFocus(m_window, previous, &replaced);
				manager->SetFocus(previous);
			}
			Check(E_ABORT);
		}
		m_previous.Set(previous);
		m_associated = true;
		hr = manager->SetFocus(context);

	Cleanup:
		return hr;
	}

	VOID Detach ()
	{
		m_control = NULL;
		if(m_associated)
		{
			TStackRef<ITfDocumentMgr> replaced;
			TStackRef<ITfDocumentMgr> focused;
			m_manager->AssociateFocus(m_window, m_previous, &replaced);
			if(SUCCEEDED(m_manager->GetFocus(&focused)) && focused == static_cast<ITfDocumentMgr*>(m_context))
			{
				m_manager->SetFocus(m_previous);
			}
			m_associated = false;
		}
		if(m_context)
		{
			m_context->Pop(TF_POPF_ALL);
		}
		m_sink.Release();
		m_sinkIdentity.Release();
		m_previous.Release();
		m_context.Release();
		if(TF_CLIENTID_NULL != m_client)
		{
			m_manager->Deactivate();
			m_client = TF_CLIENTID_NULL;
		}
		m_manager.Release();
	}

	bool IsComposing () const
	{
		return m_composing && IsCurrent();
	}

	bool HasInput () const
	{
		return m_composing || m_pending;
	}

	bool IsAttached () const
	{
		return IsCurrent();
	}

	bool OfferKey (UINT message, WPARAM wp, LPARAM lp)
	{
		TStackRef<ITfKeystrokeMgr> manager;
		BOOL consumed = FALSE;
		if(!IsCurrent() || FAILED(m_manager.QueryInterface(&manager)))
		{
			return false;
		}
		if(WM_KEYDOWN == message)
		{
			if(SUCCEEDED(manager->TestKeyDown(wp, lp, &consumed)) && consumed)
			{
				consumed = FALSE;
				manager->KeyDown(wp, lp, &consumed);
			}
		}
		else if(SUCCEEDED(manager->TestKeyUp(wp, lp, &consumed)) && consumed)
		{
			consumed = FALSE;
			manager->KeyUp(wp, lp, &consumed);
		}
		return FALSE != consumed;
	}

	VOID Preview (TritonSelectionGeometry& geometry) const
	{
		if(m_composing && m_pending && IsCurrent() && m_revision == Revision())
		{
			TS_TEXTCHANGE change = Difference(m_snapshot, SysStringLen(m_snapshot), m_pending, SysStringLen(m_pending));
			geometry.composition = static_cast<BSTR>(m_pending) + change.acpStart;
			geometry.compositionStart = change.acpStart;
			geometry.compositionLength = change.acpNewEnd - change.acpStart;
			geometry.compositionCursor = max(0L, min(change.acpNewEnd, Selection().acpEnd) - change.acpStart);
		}
	}

	VOID PreviewForm (TritonSelectionGeometry& geometry, CStackBSTR& scratch) const
	{
		if(m_formIdentity && m_composing && m_pending && IsCurrent() && m_revision == Revision())
		{
			TS_TEXTCHANGE change = Difference(m_snapshot, SysStringLen(m_snapshot), m_pending, SysStringLen(m_pending));
			scratch.Attach(SysAllocStringLen(m_pending, SysStringLen(m_pending)));
			geometry.formComposition = scratch;
			geometry.formCompositionStart = change.acpStart;
			geometry.formCompositionEnd = change.acpNewEnd;
			geometry.formCompositionCaret = Selection().acpEnd;
		}
	}

	VOID Pump ()
	{
		if(!IsCurrent() || m_lock || m_pumping)
		{
			return;
		}
		m_pumping = true;
		if(m_revision != Revision())
		{
			const bool retireFormContext = m_composing && m_formIdentity;
			m_pending.Clear();
			m_composing = m_compositionStarted = m_compositionUpdated = m_compositionEnded = false;
			m_selectionPending = false;
			if(retireFormContext)
			{
				TStackRef<CTritonControl> control(m_control);
				control->StopTextServices();
				control->StartTextServices();
				m_pumping = false;
				return;
			}
			ReportChanges();
		}
		if(IsCurrent() && m_nextLock && m_sink)
		{
			DWORD flags = m_nextLock;
			HRESULT result;
			m_nextLock = 0;
			RequestLock(flags, &result);
		}
		if(IsCurrent() && m_compositionStarted)
		{
			m_compositionStarted = false;
			if(S_OK != SendFormComposition(L"compositionstart", true) || !IsCurrent() || m_revision != Revision())
			{
				if(IsCurrent())
				{
					TStackRef<CTritonControl> control(m_control);
					control->StopTextServices();
					control->StartTextServices();
				}
				m_pumping = false;
				return;
			}
		}
		if(IsCurrent() && m_compositionUpdated)
		{
			m_compositionUpdated = false;
			SendFormComposition(L"compositionupdate", false, true);
			if(!IsCurrent() || m_revision != Revision())
			{
				m_pumping = false;
				PostUpdate();
				return;
			}
		}
		if(IsCurrent() && !m_composing && (m_pending || m_selectionPending))
		{
			const bool composition = m_compositionEnded;
			m_compositionEnded = false;
			CStackBSTR committed;
			CStackBSTR pending(m_pending.Detach());
			const bool hadText = !!pending;
			TS_SELECTION_ACP selection = m_selection;
			bool select = m_selectionPending;
			m_selectionPending = false;
			if(pending)
			{
				TS_TEXTCHANGE change = Difference(m_snapshot, m_snapshot.Length(), pending, pending.Length());
				if(change.acpStart != change.acpOldEnd || change.acpStart != change.acpNewEnd)
				{
					if(m_formIdentity)
					{
						CTritonGraphemeMap map;
						if(SUCCEEDED(map.Build(m_snapshot, m_snapshot.Length())))
						{
							UINT start = map.Snap(change.acpStart, false);
							UINT end = map.Snap(change.acpOldEnd, true);
							UINT count = change.acpNewEnd - start + (end - change.acpOldEnd);
							if(composition)
							{
								committed.Attach(SysAllocStringLen(static_cast<BSTR>(pending) + change.acpStart,
									change.acpNewEnd - change.acpStart));
							}
							m_document->ReplaceFormText(FormIndex(), start, end, static_cast<BSTR>(pending) + start, count, TritonEventNative,
								composition ? L"insertCompositionText" : L"insertText", composition);
						}
					}
					else
					{
						CTritonTextContent* content = m_document->GetTextContent();
						UINT start = content->SnapTextOffset(change.acpStart, false);
						UINT end = content->SnapTextOffset(change.acpOldEnd, true);
						UINT count = change.acpNewEnd - start + (end - change.acpOldEnd);
						CStackBSTR insertion(SysAllocStringLen(static_cast<BSTR>(pending) + start, count));
						if(insertion)
						{
							m_document->CommitTextInput(start, end, insertion);
						}
					}
				}
				m_snapshot.Attach(pending.Detach());
				if(m_formIdentity)
				{
					m_revision = Revision() - 1;
					select = select && m_snapshot.Length() == TargetLength() &&
						0 == memcmp(static_cast<BSTR>(m_snapshot), TargetText(), TargetLength() * sizeof(WCHAR));
				}
			}
			if(select && IsCurrent() && m_formIdentity)
			{
				const sysint index = FormIndex();
				m_document->GetTextContent()->Forms()->SetSelection(index, selection.acpStart, selection.acpEnd,
					TS_AE_START == selection.style.ase, TS_AE_END == selection.style.ase);
			}
			else if(select && !hadText && !m_formIdentity && IsCurrent())
			{
				CTritonSelection* caret = m_document->GetSelection();
				bool backwards = TS_AE_START == selection.style.ase;
				UINT start = caret->Content()->SnapTextOffset(selection.acpStart, false);
				UINT end = caret->Content()->SnapTextOffset(selection.acpEnd, true);
				caret->SetRange(backwards ? end : start, backwards ? start : end, !backwards);
				m_document->NotifySelectionChanged();
			}
			if(composition && IsCurrent())
			{
				SendFormComposition(L"compositionend", false, false, committed);
			}
		}
		if(IsCurrent() && m_compositionEnded)
		{
			m_compositionEnded = false;
			SendFormComposition(L"compositionend", false);
		}
		ReportChanges();
		m_pumping = false;
	}

	VOID KeepFocus ()
	{
		TStackRef<ITfDocumentMgr> focused;
		if(m_associated && IsCurrent() && GetFocus() == m_window &&
			SUCCEEDED(m_manager->GetFocus(&focused)) && focused != static_cast<ITfDocumentMgr*>(m_context))
		{
			m_manager->SetFocus(m_context);
		}
	}

	IFACEMETHODIMP AdviseSink (REFIID iid, IUnknown* unknown, DWORD mask)
	{
		HRESULT hr;
		TStackRef<IUnknown> identity;
		TStackRef<ITextStoreACPSink> sink;
		CheckIf(!unknown || IID_ITextStoreACPSink != iid, E_INVALIDARG);
		Check(unknown->QueryInterface(&identity));
		CheckIf(m_sinkIdentity && m_sinkIdentity != static_cast<IUnknown*>(identity), CONNECT_E_ADVISELIMIT);
		Check(unknown->QueryInterface(&sink));
		m_sink.Set(sink);
		m_sinkIdentity.Set(identity);
		m_mask = mask;

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP UnadviseSink (IUnknown* unknown)
	{
		HRESULT hr;
		TStackRef<IUnknown> identity;
		CheckIf(!unknown || !m_sinkIdentity, CONNECT_E_NOCONNECTION);
		Check(unknown->QueryInterface(&identity));
		CheckIf(m_sinkIdentity != static_cast<IUnknown*>(identity), CONNECT_E_NOCONNECTION);
		m_sinkIdentity.Release();
		m_sink.Release();
		m_mask = 0;

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP RequestLock (DWORD flags, HRESULT* result)
	{
		HRESULT hr = S_OK;
		TStackRef<ITextStoreACPSink> sink(m_sink);
		CheckIf(!result, E_POINTER);
		*result = E_FAIL;
		CheckIf(!sink || !IsCurrent(), E_UNEXPECTED);
		if(m_lock || m_revision != Revision())
		{
			if(flags & TS_LF_SYNC)
			{
				*result = TS_E_SYNCHRONOUS;
			}
			else
			{
				m_nextLock |= flags & TS_LF_READWRITE;
				*result = TS_S_ASYNC;
			}
			PostUpdate();
		}
		else
		{
			m_lock = flags & TS_LF_READWRITE;
			*result = sink->OnLockGranted(flags);
			m_lock = 0;
			if(m_nextLock || m_pending || m_selectionPending)
			{
				PostUpdate();
			}
		}

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP GetStatus (TS_STATUS* status)
	{
		if(!status)
		{
			return E_POINTER;
		}
		const TritonFormControl* form = Form();
		status->dwDynamicFlags = IsCurrent() && (!form || !form->fReadOnly) ? 0 : TS_SD_READONLY;
		status->dwStaticFlags = TS_SS_NOHIDDENTEXT;
		return S_OK;
	}

	IFACEMETHODIMP QueryInsert (LONG start, LONG end, ULONG count, LONG* first, LONG* last)
	{
		HRESULT hr = S_OK;
		CheckIf(!first || !last, E_POINTER);
		CheckIf(!IsRange(start, end), TS_E_INVALIDPOS);
		const TritonFormControl* form = Form();
		const LONG limit = form ? form->maxLength : TRITON_MAX_INPUT_BYTES;
		CheckIf(count > static_cast<ULONG>(max(0L, limit - (Length() - (end - start)))), TS_E_FORMAT);
		*first = start;
		*last = end;

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP GetSelection (ULONG index, ULONG count, TS_SELECTION_ACP* selection, ULONG* read)
	{
		HRESULT hr = S_OK;
		CheckIf(!read || (count && !selection), E_POINTER);
		*read = 0;
		CheckIf(!m_lock, TS_E_NOLOCK);
		if((TS_DEFAULT_SELECTION == index || !index) && count)
		{
			*selection = Selection();
			*read = 1;
		}

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP SetSelection (ULONG count, const TS_SELECTION_ACP* selection)
	{
		HRESULT hr = S_OK;
		CheckIf(!selection, E_POINTER);
		CheckIf(TS_LF_READWRITE != m_lock, TS_E_NOLOCK);
		CheckIf(count != 1 || !IsRange(selection->acpStart, selection->acpEnd), TS_E_INVALIDPOS);
		m_selection = *selection;
		m_selectionPending = true;

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP GetText (LONG start, LONG end, WCHAR* plain, ULONG capacity, ULONG* copied,
		TS_RUNINFO* runs, ULONG runCapacity, ULONG* runCount, LONG* next)
	{
		HRESULT hr = S_OK;
		CheckIf(!copied || !runCount || !next || (capacity && !plain) || (runCapacity && !runs), E_POINTER);
		CheckIf(!m_lock, TS_E_NOLOCK);
		if(-1 == end)
		{
			end = Length();
		}
		CheckIf(!IsRange(start, end), TS_E_INVALIDPOS);
		ULONG count = static_cast<ULONG>(end - start);
		*copied = min(count, capacity);
		if(*copied)
		{
			CopyMemory(plain, Text() + start, *copied * sizeof(WCHAR));
		}
		ULONG advanced = capacity ? *copied : (runCapacity ? count : 0);
		*runCount = 0;
		if(runCapacity && advanced)
		{
			runs[0].uCount = advanced;
			runs[0].type = TS_RT_PLAIN;
			*runCount = 1;
		}
		*next = start + advanced;

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP SetText (DWORD, LONG start, LONG end, const WCHAR* text, ULONG count, TS_TEXTCHANGE* change)
	{
		HRESULT hr;
		CStackBSTR next;
		LONG first;
		LONG last;
		CheckIf((count && !text) || !change, E_POINTER);
		CheckIf(TS_LF_READWRITE != m_lock, TS_E_NOLOCK);
		CheckIf(!IsCurrent(), TS_E_READONLY);
		const TritonFormControl* form = Form();
		CheckIf(form && form->fReadOnly, TS_E_READONLY);
		Check(QueryInsert(start, end, count, &first, &last));
		const LONG length = Length();
		next.Attach(SysAllocStringLen(NULL, length - (end - start) + count));
		CheckAlloc(next);
		BSTR output = next;
		CopyMemory(output, Text(), start * sizeof(WCHAR));
		if(count)
		{
			CopyMemory(output + start, text, count * sizeof(WCHAR));
		}
		CopyMemory(output + start + count, Text() + end, (length - end) * sizeof(WCHAR));
		m_pending.Attach(next.Detach());
		change->acpStart = start;
		change->acpOldEnd = end;
		change->acpNewEnd = start + count;
		m_selection.acpStart = change->acpNewEnd;
		m_selection.acpEnd = change->acpNewEnd;
		m_selection.style.ase = TS_AE_END;
		m_selection.style.fInterimChar = FALSE;
		m_selectionPending = true;

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP InsertTextAtSelection (DWORD flags, const WCHAR* text, ULONG count, LONG* start, LONG* end, TS_TEXTCHANGE* change)
	{
		HRESULT hr = S_OK;
		TS_SELECTION_ACP selection;
		CheckIf(!m_lock, TS_E_NOLOCK);
		selection = Selection();
		if(flags & TS_IAS_QUERYONLY)
		{
			Check(QueryInsert(selection.acpStart, selection.acpEnd, count, start, end));
		}
		else
		{
			Check(SetText(0, selection.acpStart, selection.acpEnd, text, count, change));
			if(start)
			{
				*start = change->acpStart;
			}
			if(end)
			{
				*end = change->acpNewEnd;
			}
		}

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP GetFormattedText (LONG, LONG, IDataObject** result)
	{
		*result = NULL;
		return E_NOTIMPL;
	}

	IFACEMETHODIMP GetEmbedded (LONG, REFGUID, REFIID, IUnknown** result)
	{
		*result = NULL;
		return TS_E_NOOBJECT;
	}

	IFACEMETHODIMP QueryInsertEmbedded (const GUID*, const FORMATETC*, BOOL* insertable)
	{
		*insertable = FALSE;
		return S_OK;
	}

	IFACEMETHODIMP InsertEmbedded (DWORD, LONG, LONG, IDataObject*, TS_TEXTCHANGE*)
	{
		return TS_E_FORMAT;
	}

	IFACEMETHODIMP InsertEmbeddedAtSelection (DWORD, IDataObject*, LONG*, LONG*, TS_TEXTCHANGE*)
	{
		return TS_E_FORMAT;
	}

	IFACEMETHODIMP RequestSupportedAttrs (DWORD, ULONG, const TS_ATTRID*)
	{
		return S_OK;
	}

	IFACEMETHODIMP RequestAttrsAtPosition (LONG, ULONG, const TS_ATTRID*, DWORD)
	{
		return S_OK;
	}

	IFACEMETHODIMP RequestAttrsTransitioningAtPosition (LONG, ULONG, const TS_ATTRID*, DWORD)
	{
		return S_OK;
	}

	IFACEMETHODIMP FindNextAttrTransition (LONG, LONG halt, ULONG, const TS_ATTRID*, DWORD, LONG* next, BOOL* found, LONG* offset)
	{
		*next = halt;
		*found = FALSE;
		*offset = 0;
		return S_OK;
	}

	IFACEMETHODIMP RetrieveRequestedAttrs (ULONG, TS_ATTRVAL*, ULONG* count)
	{
		*count = 0;
		return S_OK;
	}

	IFACEMETHODIMP GetEndACP (LONG* end)
	{
		if(!m_lock)
		{
			return TS_E_NOLOCK;
		}
		*end = Length();
		return S_OK;
	}

	IFACEMETHODIMP GetActiveView (TsViewCookie* view)
	{
		*view = TritonTextView;
		return S_OK;
	}

	IFACEMETHODIMP GetACPFromPoint (TsViewCookie view, const POINT* screen, DWORD flags, LONG* position)
	{
		HRESULT hr;
		POINT point;
		CheckIf(!m_lock, TS_E_NOLOCK);
		CheckIf(!IsCurrent() || TritonTextView != view || !screen || !position, E_INVALIDARG);
		point = *screen;
		UINT offset;
		BOOL after;
		CheckIf(m_control->m_renderer.Display().Content() != m_document->GetTextContent(), TS_E_NOLAYOUT);
		CheckIf(!m_control->ViewPoint(point), TS_E_INVALIDPOINT);
		if(const TritonFormControl* form = Form())
		{
			bool trailing;
			Check(m_control->m_renderer.HitFormText(*form, FormIndex(), point, offset, trailing, 0 != (flags & GXFPF_NEAREST)));
		}
		else
		{
			Check(m_control->m_renderer.HitTestCaret(m_document->GetTextContent(), point.x, point.y, &offset, &after,
				!(flags & GXFPF_NEAREST)));
		}
		CheckIf(S_OK != hr, TS_E_INVALIDPOINT);
		*position = min(static_cast<LONG>(offset), Length());

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP GetTextExt (TsViewCookie view, LONG start, LONG end, RECT* rect, BOOL* clipped)
	{
		HRESULT hr = S_OK;
		RECT last;
		D2D1_RECT_F screen;
		bool wasClipped;
		CheckIf(!rect || !clipped, E_POINTER);
		SetRectEmpty(rect);
		*clipped = FALSE;
		CheckIf(!m_lock, TS_E_NOLOCK);
		CheckIf(!IsCurrent() || TritonTextView != view, E_INVALIDARG);
		CheckIf(!IsRange(start, end), TS_E_INVALIDPOS);
		CTritonTextContent* content = m_document->GetTextContent();
		CheckIf(m_control->m_renderer.Display().Content() != content, TS_E_NOLAYOUT);
		if(m_pending)
		{
			TS_TEXTCHANGE change = Difference(m_snapshot, m_snapshot.Length(), m_pending, m_pending.Length());
			if(end >= change.acpStart && start <= change.acpNewEnd)
			{
				start = change.acpStart;
				end = change.acpStart;
			}
			else if(start > change.acpNewEnd)
			{
				start += change.acpOldEnd - change.acpNewEnd;
				end += change.acpOldEnd - change.acpNewEnd;
			}
		}
		if(const TritonFormControl* form = Form())
		{
			CheckIf(!m_control->m_renderer.FormTextRect(*form, FormIndex(), start, false, *rect), TS_E_NOLAYOUT);
			if(end > start && m_control->m_renderer.FormTextRect(*form, FormIndex(), end, true, last))
			{
				UnionRect(rect, rect, &last);
			}
		}
		else
		{
			if(!m_control->m_renderer.CaretClientRect(content, start, false, *rect))
			{
				CheckIf(content->GetTextLength(), TS_E_NOLAYOUT);
				SetRect(rect, 2, 2, 3, 2 + max(12u, m_control->m_renderer.FormFontHeight()));
			}
			if(end > start && m_control->m_renderer.CaretClientRect(content, end, true, last))
			{
				UnionRect(rect, rect, &last);
			}
		}
		Check(m_control->ScreenViewRect(D2D1::RectF(static_cast<FLOAT>(rect->left), static_cast<FLOAT>(rect->top),
			static_cast<FLOAT>(rect->right), static_cast<FLOAT>(rect->bottom)), screen, wasClipped));
		*clipped = wasClipped;
		SetRect(rect, static_cast<LONG>(floorf(screen.left)), static_cast<LONG>(floorf(screen.top)),
			static_cast<LONG>(ceilf(screen.right)), static_cast<LONG>(ceilf(screen.bottom)));
		hr = S_OK;

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP GetScreenExt (TsViewCookie view, RECT* rect)
	{
		HRESULT hr;
		RECT local;
		D2D1_RECT_F screen;
		bool clipped;
		CheckIf(!rect, E_POINTER);
		SetRectEmpty(rect);
		CheckIf(!IsCurrent() || TritonTextView != view, E_INVALIDARG);
		CheckIf(!m_control->ViewClientRect(local), TS_E_NOLAYOUT);
		Check(m_control->ScreenViewRect(D2D1::RectF(0.0f, 0.0f, static_cast<FLOAT>(local.right),
			static_cast<FLOAT>(local.bottom)), screen, clipped));
		CheckIf(S_OK != hr, TS_E_NOLAYOUT);
		SetRect(rect, static_cast<LONG>(floorf(screen.left)), static_cast<LONG>(floorf(screen.top)),
			static_cast<LONG>(ceilf(screen.right)), static_cast<LONG>(ceilf(screen.bottom)));

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP GetWnd (TsViewCookie view, HWND* window)
	{
		*window = IsCurrent() && TritonTextView == view ? m_window : NULL;
		return *window ? S_OK : E_INVALIDARG;
	}

	IFACEMETHODIMP OnStartComposition (ITfCompositionView*, BOOL* accept)
	{
		*accept = IsCurrent() && !m_composing;
		if(*accept)
		{
			m_composing = true;
			m_compositionStarted = m_formIdentity != 0;
			PostUpdate();
		}
		return S_OK;
	}

	IFACEMETHODIMP OnUpdateComposition (ITfCompositionView*, ITfRange*)
	{
		m_compositionUpdated = m_formIdentity != 0;
		PostUpdate();
		return S_OK;
	}

	IFACEMETHODIMP OnEndComposition (ITfCompositionView*)
	{
		m_composing = false;
		m_compositionEnded = m_formIdentity != 0;
		PostUpdate();
		return S_OK;
	}
};

static CTritonTextServices* TextServices (IUnknown* unknown)
{
	return static_cast<CTritonTextServices*>(static_cast<ITextStoreACP*>(unknown));
}

bool CTritonControl::IsComposing () const
{
	return m_fImeComposing || (m_textServices && TextServices(m_textServices)->IsComposing());
}

VOID CTritonControl::QueueTextServicesUpdate ()
{
	HWND window = PresentationWindow();
	if(window && HasViewFocus())
	{
		PostMessageW(window, WM_TRITON_TEXT_SERVICES, 0, 0);
	}
}

VOID CTritonControl::StartTextServices ()
{
	if(m_textServices && !TextServices(m_textServices)->IsAttached())
	{
		StopTextServices();
	}
	const HWND window = PresentationWindow();
	if(!m_textServices && !m_fChangingActivation && window && HasViewFocus() && m_srDocument && READYSTATE_COMPLETE == m_eDocumentState)
	{
		const sysint index = m_srDocument->FocusedTextField();
		ULONG identity = 0;
		if(index >= 0)
		{
			const CTritonTextContent* content = m_srDocument->GetTextContent();
			const TritonFormControl& form = content->Forms()->Control(index);
			if(TritonFormControl::Password == form.kind)
			{
				return;
			}
			identity = content->GetElement(form.element).editId;
		}
		else if(!m_srDocument->IsDesignMode())
		{
			return;
		}
		TStackRef<CTritonTextServices> store;
		store.Attach(__new CTritonTextServices(this, m_srDocument, window, identity));
		if(store)
		{
			m_textServices.Set(store.StaticCast<ITextStoreACP>());
			if(FAILED(store->Initialize()) && m_textServices == store.StaticCast<ITextStoreACP>())
			{
				StopTextServices();
			}
		}
	}
}

VOID CTritonControl::StopTextServices ()
{
	TStackRef<IUnknown> store;
	store.Attach(m_textServices.Detach());
	CancelFormIme();
	m_fImeComposing = false;
	m_imeField = 0;
	m_textServiceScan = 0;
	m_imeText.Clear();
	if(store)
	{
		TextServices(store)->Detach();
	}
}

VOID CTritonControl::CancelFormIme ()
{
	if(m_fImeComposing)
	{
		const HWND window = PresentationWindow();
		m_fImeComposing = false;
		m_imeField = 0;
		m_imeText.Clear();
		HIMC context = window ? ImmGetContext(window) : NULL;
		if(context)
		{
			ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
			ImmReleaseContext(window, context);
		}
	}
}

bool CTritonControl::OfferTextServiceKey (UINT message, WPARAM wp, LPARAM lp)
{
	if(WM_KEYDOWN == message)
	{
		m_textServiceScan = 0;
		StartTextServices();
	}
	// Sent menu/test accelerators have no physical scan code.
	if(!(lp & 0x00ff0000))
	{
		return false;
	}
	TStackRef<IUnknown> store(m_textServices);
	if(store && TextServices(store)->OfferKey(message, wp, lp))
	{
		if(WM_KEYDOWN == message && HasViewFocus())
		{
			m_textServiceScan = lp & 0x01ff0000;
		}
		return true;
	}
	return false;
}

VOID CTritonControl::UpdateTextServices ()
{
	TStackRef<CTritonControl> self(this);
	if(m_fImeComposing && m_imeField)
	{
		CTritonDocument* document = m_srDocument;
		const sysint field = document ? document->FocusedTextField() : -1;
		if(field < 0 || document->FindDomIdentity(m_imeField) != document->FocusedDomElement() ||
			document->GetTextContent()->Forms()->Control(field).textRevision != m_imeRevision)
		{
			CancelFormIme();
		}
	}
	StartTextServices();
	TStackRef<IUnknown> store(m_textServices);
	if(store)
	{
		CTritonTextServices* services = TextServices(store);
		services->KeepFocus();
		services->Pump();
	}
}

VOID CTritonControl::ReadComposition (TritonSelectionGeometry& geometry)
{
	if(m_fImeComposing && m_srDocument && m_imeRevision == m_srDocument->m_nRevision)
	{
		geometry.composition = m_imeText;
		geometry.compositionLength = m_imeText.Length();
		geometry.compositionStart = m_imeStart;
		geometry.compositionCursor = m_imeCursor;
	}
	else if(m_textServices)
	{
		TextServices(m_textServices)->Preview(geometry);
	}
}

VOID CTritonControl::ReadFormComposition (TritonSelectionGeometry& geometry, CStackBSTR& scratch)
{
	CTritonTextContent* content = m_srDocument->GetTextContent();
	const sysint index = geometry.formField - 1;
	const TritonFormControl& field = content->Forms()->Control(index);
	if(m_fImeComposing && m_imeText && m_imeRevision == field.textRevision &&
		m_imeField == content->GetElement(field.element).editId && m_imeEnd <= SysStringLen(field.value))
	{
		const UINT inserted = m_imeText.Length();
		const UINT tail = SysStringLen(field.value) - m_imeEnd;
		scratch.Attach(SysAllocStringLen(NULL, m_imeStart + inserted + tail));
		if(scratch)
		{
			BSTR value = scratch;
			CopyMemory(value, static_cast<BSTR>(field.value), m_imeStart * sizeof(WCHAR));
			CopyMemory(value + m_imeStart, static_cast<BSTR>(m_imeText), inserted * sizeof(WCHAR));
			CopyMemory(value + m_imeStart + inserted, static_cast<BSTR>(field.value) + m_imeEnd, tail * sizeof(WCHAR));
			geometry.formComposition = scratch;
			geometry.formCompositionStart = m_imeStart;
			geometry.formCompositionEnd = m_imeStart + inserted;
			geometry.formCompositionCaret = m_imeStart + min(inserted, m_imeCursor);
		}
	}
	else if(m_textServices)
	{
		TextServices(m_textServices)->PreviewForm(geometry, scratch);
	}
}

static VOID ReadImmString (HIMC context, DWORD kind, CStackBSTR& text)
{
	LONG bytes = ImmGetCompositionStringW(context, kind, NULL, 0);
	text.Clear();
	if(bytes > 0 && bytes <= TRITON_MAX_INPUT_BYTES && (bytes % sizeof(WCHAR)) == 0)
	{
		text.Attach(SysAllocStringLen(NULL, bytes / sizeof(WCHAR)));
		if(text && bytes != ImmGetCompositionStringW(context, kind, text, bytes))
		{
			text.Clear();
		}
	}
}

bool CTritonControl::HandleIme (UINT message, WPARAM wp, LPARAM lp)
{
	TStackRef<CTritonControl> self(this);
	TStackRef<CTritonDocument> document(m_srDocument);
	HWND window = PresentationWindow();
	const ULONG_PTR load = m_nDocumentLoad;
	const sysint index = document ? document->FocusedTextField() : -1;
	if(!window || !HasViewFocus() || !document || (!document->IsDesignMode() && index < 0))
	{
		return false;
	}
	if(m_textServices && TextServices(m_textServices)->HasInput())
	{
		return WM_IME_NOTIFY != message;
	}
	// A queued result from a cancelled composition must never edit a newly focused viewport.
	if(WM_IME_COMPOSITION == message && (lp & GCS_RESULTSTR) && !m_fImeComposing)
	{
		return true;
	}
	if(WM_IME_ENDCOMPOSITION == message)
	{
		const bool notify = m_fImeComposing && index >= 0;
		m_fImeComposing = false;
		m_imeText.Clear();
		if(notify)
		{
			TStackRef<CTritonForms> forms(document->GetTextContent()->Forms());
			CTritonDomEvent end(L"compositionend", TritonEventNative, true, false);
			DispatchFormEvent(*forms, forms->Control(index).element, end);
		}
		InvalidatePresentation();
		return true;
	}
	if(WM_IME_NOTIFY == message && IMN_OPENCANDIDATE != wp && IMN_CHANGECANDIDATE != wp)
	{
		return false;
	}
	HIMC context = ImmGetContext(window);
	if(!context)
	{
		return false;
	}
	TStackRef<CTritonTextContent> content(document->GetTextContent());
	const TritonFormControl* field = index >= 0 ? &content->Forms()->Control(index) : NULL;
	const ULONG identity = field ? content->GetElement(field->element).editId : 0;
	const ULONG revision = field ? field->textRevision : document->m_nRevision;
	const ULONG generation = document->m_domGeneration;
	CTritonSelection* selection = field ? NULL : document->GetSelection();
	const bool start = !m_fImeComposing && WM_IME_NOTIFY != message;
	if(start)
	{
		m_fImeComposing = true;
		m_imeField = identity;
		m_imeRevision = revision;
		m_imeStart = field ? field->selectionStart : min(selection->Anchor(), selection->Focus());
		m_imeEnd = field ? field->selectionEnd : max(selection->Anchor(), selection->Focus());
		m_imeCursor = 0;
	}
	POINT point = {4, 18};
	if(field)
	{
		RECT caret;
		if(m_renderer.FormTextRect(*field, index, m_fImeComposing ? m_imeStart : field->selectionEnd, false, caret))
		{
			point.x = caret.left;
			point.y = caret.bottom;
		}
	}
	else
	{
		m_renderer.CaretPoint(document->GetTextContent(), m_fImeComposing ? m_imeStart : selection->Focus(), false, point);
	}
	D2D1_RECT_F screen;
	bool clipped;
	if(S_OK == ScreenViewRect(D2D1::RectF(static_cast<FLOAT>(point.x), static_cast<FLOAT>(point.y - 1),
		static_cast<FLOAT>(point.x + 1), static_cast<FLOAT>(point.y)), screen, clipped))
	{
		point.x = static_cast<LONG>(screen.left);
		point.y = static_cast<LONG>(screen.bottom);
		if(ScreenToClient(window, &point))
		{
			CANDIDATEFORM candidate = {0};
			candidate.dwStyle = CFS_CANDIDATEPOS;
			candidate.ptCurrentPos = point;
			ImmSetCandidateWindow(context, &candidate);
		}
	}
	CStackBSTR result;
	if(WM_IME_COMPOSITION == message)
	{
		if(lp & GCS_RESULTSTR)
		{
			ReadImmString(context, GCS_RESULTSTR, result);
			m_fImeComposing = false;
			m_imeText.Clear();
		}
		else if(lp & GCS_COMPSTR)
		{
			ReadImmString(context, GCS_COMPSTR, m_imeText);
		}
		else if(!lp)
		{
			m_imeText.Clear();
		}
		if(lp & GCS_CURSORPOS)
		{
			m_imeCursor = max(0L, ImmGetCompositionStringW(context, GCS_CURSORPOS, NULL, 0));
		}
	}
	ImmReleaseContext(window, context);
	if(field && start)
	{
		CTritonDomEvent begin(L"compositionstart", TritonEventNative, true, true);
		if(S_OK != DispatchFormEvent(*content->Forms(), field->element, begin) || index != document->FocusedTextField() ||
			generation != document->m_domGeneration || revision != field->textRevision)
		{
			if(window == PresentationWindow() && load == m_nDocumentLoad && m_fImeComposing)
			{
				HIMC cancel = ImmGetContext(window);
				if(cancel)
				{
					ImmNotifyIME(cancel, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
					ImmReleaseContext(window, cancel);
				}
				m_fImeComposing = false;
				m_imeText.Clear();
			}
			return true;
		}
	}
	if(field && WM_IME_COMPOSITION == message && !result && (lp & GCS_COMPSTR))
	{
		CStackBSTR update(SysAllocStringLen(m_imeText, m_imeText.Length()));
		CTritonDomEvent event(L"compositionupdate", TritonEventNative, true, false);
		event.data = update;
		event.dataLength = update.Length();
		DispatchFormEvent(*content->Forms(), field->element, event);
	}
	if(result && HasViewFocus() && PresentationWindow() == window && load == m_nDocumentLoad && m_srDocument == static_cast<CTritonDocument*>(document) &&
		m_imeRevision == revision && generation == document->m_domGeneration && m_imeField == identity &&
		(!field || field->textRevision == revision))
	{
		if(identity && document->FocusedTextField() == index)
		{
			document->ReplaceFormText(index, m_imeStart, m_imeEnd, result, result.Length(), TritonEventNative, L"insertCompositionText", true);
			if(window == PresentationWindow() && load == m_nDocumentLoad && generation == document->m_domGeneration && document->FocusedTextField() == index)
			{
				CTritonDomEvent end(L"compositionend", TritonEventNative, true, false);
				end.data = result;
				end.dataLength = result.Length();
				DispatchFormEvent(*content->Forms(), field->element, end);
			}
		}
		else if(!identity && m_imeRevision == document->m_nRevision)
		{
			document->CommitTextInput(m_imeStart, m_imeEnd, result);
		}
	}
	InvalidatePresentation();
	return WM_IME_NOTIFY != message;
}
