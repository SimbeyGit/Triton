#include <windows.h>
#include "Gumbo/gumbo.h"
#include "Library\Core\StringCore.h"
#include "TritonControl.h"
#include "TritonAccessibility.h"
#include "TritonDocument.h"

static bool WithinDialog (const CTritonTextContent& content, sysint element, sysint dialog)
{
	return element >= dialog && element < content.GetElement(dialog).iAfter;
}

static PCSTR DialogClosedBy (const TritonStyledElement& element)
{
	const GumboAttribute* attribute = gumbo_get_attribute(&element.node->v.element.attributes, "closedby");
	return attribute ? attribute->value : "";
}

sysint CTritonDocument::ModalDialog () const
{
	return m_srTextContent ? m_srTextContent->ActiveModalElement() : -1;
}

bool CTritonDocument::ModalSelectionBounds (TritonBoundaryRange& range) const
{
	const sysint modal = ModalDialog();
	if(modal < 0)
	{
		return false;
	}
	range.first = m_srTextContent->ElementBoundary(modal, ELEM_ADJ_AfterBegin);
	range.last = m_srTextContent->ElementBoundary(modal, ELEM_ADJ_BeforeEnd);
	return true;
}

bool CTritonDocument::DialogAllowsElement (sysint element) const
{
	const sysint modal = ModalDialog();
	return modal < 0 || WithinDialog(*m_srTextContent, element, modal);
}

PCSTR CTritonDocument::EffectiveDialogOpen (const GumboNode* node) const
{
	return TritonDialogOpenAttribute(node, &m_dialogView);
}

VOID CTritonDocument::ClearDialogs ()
{
	for(sysint i = 0; i < m_dialogStates.Length(); i++)
	{
		SysFreeString(m_dialogStates[i].result);
	}
	m_dialogStates.Clear();
	m_dialogView.Clear();
	m_dialogEvents.Clear();
	m_nextDialogLayer = TritonDialogFirstModal - 1;
	m_dialogPointerDown = 0;
	m_allowedDialogGroups = 1;
	m_nextActivationAddsDialogGroup = true;
	m_dialogHistoryActivation = false;
	++m_dialogRevision;
}

HRESULT CTritonDocument::ResetDialogPresentation ()
{
	HRESULT hr = S_OK;
	TritonDialogView authored;
	TStackRef<CTritonControl> control(m_pControl);
	if(m_dialogView.Length() && control)
	{
		Check(UpdateViewport(m_viewWidth, m_viewHeight, &control->m_nDocumentLoad, control->m_nDocumentLoad, NULL, &authored));
		CheckIf(S_OK != hr, E_ABORT);
		ClearDialogs();
		control->m_renderer.InvalidateLayout();
		control->InvalidatePresentation();
		ValidateDomFocus(-1);
	}

Cleanup:
	return hr;
}

VOID CTritonDocument::PostInteractionEvents ()
{
	if(!m_togglePosted && m_pControl && m_pControl->PresentationWindow())
	{
		if(m_pControl->IsFrameContext())
		{
			m_togglePosted = SUCCEEDED(m_pControl->QueueFrameWork(CTritonControl::TRITON_DISCLOSURE_WORK,
				m_pControl->m_nDocumentLoad, 0));
		}
		else
		{
			m_togglePosted = 0 != PostMessageW(m_pControl->m_hwnd, CTritonControl::WM_TRITON_DISCLOSURE, 0, 0);
		}
	}
}

VOID CTritonDocument::QueueDialogEvent (ULONG identity, ULONG source, bool before, bool after, bool close)
{
	if(!close)
	{
		for(sysint i = 0; i < m_dialogEvents.Length(); i++)
		{
			DialogEvent& pending = m_dialogEvents[i];
			if(!pending.close && pending.identity == identity)
			{
				pending.after = after;
				pending.source = source;
				PostInteractionEvents();
				return;
			}
		}
	}
	DialogEvent event = {identity, source, before, after, close};
	if(SUCCEEDED(m_dialogEvents.Append(event)))
	{
		PostInteractionEvents();
	}
}

VOID CTritonDocument::DeliverDialogEvents ()
{
	const ULONG generation = m_domGeneration;
	TArray<DialogEvent> pending;
	pending.Swap(m_dialogEvents);
	for(sysint i = 0; i < pending.Length() && generation == m_domGeneration && m_pControl; i++)
	{
		const DialogEvent& entry = pending[i];
		const sysint element = FindDomIdentity(entry.identity);
		if(element >= 0 && IsTritonDialog(m_srTextContent->GetElement(element).node))
		{
			CTritonDomEvent event(entry.close ? L"close" : L"toggle", TritonEventNative, false, false);
			event.hasToggle = !entry.close;
			event.oldOpen = entry.before;
			event.newOpen = entry.after;
			event.source = entry.source;
			DispatchDomEvent(element, event);
		}
	}
}

HRESULT CTritonDocument::ReadDialogResult (ULONG identity, BSTR* result) const
{
	if(!result)
	{
		return E_POINTER;
	}
	*result = NULL;
	for(sysint i = 0; i < m_dialogStates.Length(); i++)
	{
		if(m_dialogStates[i].identity == identity && m_dialogStates[i].result)
		{
			*result = SysAllocStringLen(m_dialogStates[i].result, SysStringLen(m_dialogStates[i].result));
			return *result ? S_OK : E_OUTOFMEMORY;
		}
	}
	*result = SysAllocStringLen(NULL, 0);
	return *result ? S_OK : E_OUTOFMEMORY;
}

HRESULT CTritonDocument::WriteDialogResult (ULONG identity, CStackBSTR& result)
{
	HRESULT hr = S_OK;
	sysint element = FindDomIdentity(identity);
	CheckIf(element < 0 || !IsTritonDialog(m_srTextContent->GetElement(element).node), E_INVALIDARG);
	sysint i = 0;
	while(i < m_dialogStates.Length() && m_dialogStates[i].identity != identity)
	{
		++i;
	}
	if(i == m_dialogStates.Length())
	{
		DialogState state = {identity, 0, NULL, 0, 0};
		Check(m_dialogStates.Append(state));
	}
	SysFreeString(m_dialogStates[i].result);
	m_dialogStates[i].result = result.Detach();

Cleanup:
	return hr;
}

sysint CTritonDocument::FocusDialog (sysint element, TritonEventOrigin origin)
{
	sysint candidate = element;
	sysint end = m_srTextContent->GetElement(element).iAfter;
	for(sysint i = element; i < end; i++)
	{
		if(CanFocusDomElement(i, false))
		{
			if(gumbo_get_attribute(&m_srTextContent->GetElement(i).node->v.element.attributes, "autofocus"))
			{
				candidate = i;
				break;
			}
			if(i != element && candidate == element && CanFocusDomElement(i, true))
			{
				candidate = i;
			}
		}
	}
	FocusDomElement(candidate, origin);
	return candidate;
}

HRESULT CTritonDocument::ActivateDialogCommand (sysint element, const TritonFormControl& button, TritonEventOrigin origin)
{
	HRESULT hr = S_OK;
	CStackBSTR targetId;
	CStackBSTR customCommand;
	const ULONG generation = m_domGeneration;
	const TritonStyledElement& source = m_srTextContent->GetElement(element);
	const ULONG identity = source.editId;
	const GumboVector& attributes = source.node->v.element.attributes;
	const GumboAttribute* type = gumbo_get_attribute(&attributes, "type");
	const GumboAttribute* commandFor = gumbo_get_attribute(&attributes, "commandfor");
	const GumboAttribute* command = gumbo_get_attribute(&attributes, "command");
	const bool custom = command && '-' == command->value[0] && '-' == command->value[1];
	DialogOperation operation = ShowModalDialog;
	PCWSTR keyword = NULL;
	if(!commandFor || !command)
	{
		goto Cleanup;
	}
	CheckIfIgnore(IsDesignMode() || !CanFocusDomElement(element, false), S_FALSE);
	CheckIfIgnore(button.form >= 0 && (!type || 0 != lstrcmpiA(type->value, "button")), S_FALSE);
	Check(TritonUtf8ToBstr(commandFor->value, TStrLenChecked(commandFor->value), &targetId));
	const sysint target = m_srTextContent->FindId(targetId);
	CheckIfIgnore(target < 0, S_FALSE);
	const TritonStyledElement& entry = m_srTextContent->GetElement(target);
	const ULONG targetIdentity = entry.editId;
	if(custom)
	{
		CheckIfIgnore(GUMBO_NAMESPACE_HTML != entry.node->v.element.tag_namespace, S_FALSE);
		Check(TritonUtf8ToBstr(command->value, TStrLenChecked(command->value), &customCommand));
		keyword = customCommand;
	}
	else
	{
		CheckIfIgnore(!IsTritonDialog(entry.node), S_FALSE);
		if(0 == lstrcmpiA(command->value, "show-modal"))
		{
			keyword = L"show-modal";
		}
		else if(0 == lstrcmpiA(command->value, "close"))
		{
			operation = CloseDialog;
			keyword = L"close";
		}
		else if(0 == lstrcmpiA(command->value, "request-close"))
		{
			operation = RequestDialogClose;
			keyword = L"request-close";
		}
		CheckIfIgnore(!keyword, S_FALSE);
	}
	{
		CTritonDomEvent event(L"command", origin, false, true);
		event.command = keyword;
		event.source = identity;
		Check(DispatchDomEvent(target, event));
		CheckIfIgnore(event.DefaultPrevented(), S_FALSE);
	}
	if(!custom)
	{
		CheckIfIgnore(generation != m_domGeneration || !m_pControl || IsDesignMode() ||
			FindDomIdentity(identity) != element || !CanFocusDomElement(element, false) ||
			FindDomIdentity(targetIdentity) != target || m_srTextContent->FindId(targetId) != target, S_FALSE);
		const TritonStyledElement& currentTarget = m_srTextContent->GetElement(target);
		if(ShowModalDialog == operation)
		{
			CheckIfIgnore(TritonDialogPresentation(currentTarget.node, &m_dialogView), S_FALSE);
		}
		const TritonFormControl& currentButton = m_srTextContent->Forms()->Control(m_srTextContent->GetElement(element).iField);
		BSTR value = currentButton.fHasValue ? static_cast<BSTR>(currentButton.value) : NULL;
		hr = OperateDialog(targetIdentity, operation, value, identity, origin);
	}

Cleanup:
	return hr;
}

HRESULT CTritonDocument::OperateDialog (ULONG identity, DialogOperation operation, BSTR result, ULONG source,
	TritonEventOrigin origin, bool cancelable)
{
	HRESULT hr = S_FALSE;
	TStackRef<CTritonDocument> self(this);
	TStackRef<CTritonControl> control(m_pControl);
	TritonDialogView staged;
	CStackBSTR newResult;
	const bool reflect = ReflectDialogOpen == operation || ReflectDialogClosed == operation;
	const bool opening = ShowDialog == operation || ShowModalDialog == operation || ReflectDialogOpen == operation;
	const ULONG oldFocus = m_pointerState.focused;
	const ULONG generation = m_domGeneration;
	const ULONG revision = m_dialogRevision;
	const ULONG previousDispatch = m_dialogDispatch;
	const sysint previousModal = ModalDialog();
	ULONG restore = 0;
	sysint state = 0;
	sysint element = FindDomIdentity(identity);
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!control || !control->PresentationWindow() || control->m_fChangingActivation || m_fDesignMode, OLE_E_NOT_INPLACEACTIVE);
	CheckIf(element < 0 || !IsTritonDialog(m_srTextContent->GetElement(element).node), E_INVALIDARG);
	CheckIfIgnore(previousDispatch == identity, S_FALSE);
	const GumboNode* node = m_srTextContent->GetElement(element).node;
	const UINT oldMode = TritonDialogPresentation(node, &m_dialogView);
	const bool focusWasInside = WithinDialog(*m_srTextContent, FindDomIdentity(oldFocus), element);
	UINT nextMode = TritonDialogClosed;
	if(opening)
	{
		const bool modal = ShowModalDialog == operation;
		if(oldMode)
		{
			CheckIfIgnore(!reflect && (oldMode >= TritonDialogFirstModal) != modal, E_UNEXPECTED);
			goto Cleanup;
		}
		CheckIf(m_nextDialogLayer == UINT_MAX, HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW));
		nextMode = modal ? m_nextDialogLayer + 1 : TritonDialogNonmodal;
	}
	else
	{
		CheckIfIgnore(!oldMode, S_FALSE);
		if(result)
		{
			newResult.Attach(SysAllocStringLen(result, SysStringLen(result)));
			CheckAlloc(newResult);
		}
	}
	m_dialogDispatch = identity;
	if(RequestDialogClose == operation)
	{
		CTritonDomEvent cancel(L"cancel", origin, false, cancelable);
		cancel.source = source;
		Check(DispatchDomEvent(element, cancel));
		CheckIfIgnore(cancel.DefaultPrevented(), S_FALSE);
		CheckIfIgnore(generation != m_domGeneration || revision != m_dialogRevision || FindDomIdentity(identity) != element, E_ABORT);
	}
	if(!reflect)
	{
		CTritonDomEvent before(L"beforetoggle", origin, false, opening);
		before.hasToggle = true;
		before.oldOpen = 0 != oldMode;
		before.newOpen = opening;
		before.source = source;
		Check(DispatchDomEvent(element, before));
		CheckIfIgnore(before.DefaultPrevented(), S_FALSE);
	}
	CheckIfIgnore(generation != m_domGeneration || revision != m_dialogRevision || FindDomIdentity(identity) != element ||
		m_fDesignMode || m_pControl != static_cast<CTritonControl*>(control) || !control->PresentationWindow(), E_ABORT);
	for(sysint i = 0; i < m_dialogView.Length(); i++)
	{
		ULONG_PTR key;
		UINT mode;
		Check(m_dialogView.GetKeyAndValue(i, &key, &mode));
		Check(staged.Add(key, mode));
	}
	Check(staged.UpdateOrAdd(reinterpret_cast<ULONG_PTR>(node), nextMode, NULL));
	for(; state < m_dialogStates.Length() && m_dialogStates[state].identity != identity; state++)
	{
	}
	if(state == m_dialogStates.Length())
	{
		DialogState entry = {identity, 0, NULL, 0, 0};
		Check(m_dialogStates.Append(entry));
	}
	Check(UpdateViewport(m_viewWidth, m_viewHeight, &control->m_nDocumentLoad, control->m_nDocumentLoad, NULL, &staged));
	CheckIf(S_OK != hr, E_ABORT);
	m_dialogView.Swap(staged);
	if(opening)
	{
		UINT lastGroup;
		const UINT groups = CountDialogGroups(lastGroup);
		m_dialogStates[state].restoreFocus = oldFocus;
		m_dialogStates[state].order = ++m_nextDialogLayer;
		m_dialogStates[state].group = groups < m_allowedDialogGroups ? m_nextDialogLayer : lastGroup;
		m_nextActivationAddsDialogGroup = true;
	}
	else
	{
		restore = m_dialogStates[state].restoreFocus;
		m_dialogStates[state].restoreFocus = 0;
		m_dialogStates[state].order = 0;
		m_dialogStates[state].group = 0;
		if(result)
		{
			SysFreeString(m_dialogStates[state].result);
			m_dialogStates[state].result = newResult.Detach();
		}
	}
	m_dialogDispatch = previousDispatch;
	++m_dialogRevision;
	m_dialogPointerDown = 0;
	QueueDialogEvent(identity, source, 0 != oldMode, opening, false);
	if(!opening && !reflect)
	{
		QueueDialogEvent(identity, source, true, false, true);
	}
	control->m_renderer.InvalidateLayout();
	control->InvalidatePresentation();
	const sysint currentModal = ModalDialog();
	if(currentModal != previousModal)
	{
		m_pointerListeners.ResetTarget();
		control->m_clicks.Reset();
		control->CloseFormPicker();
		control->CancelSelectionDrag();
		control->StopTextServices();
		CloseFind(false);
		if(currentModal >= 0)
		{
			TritonBoundaryRange scope;
			if(ModalSelectionBounds(scope))
			{
				m_srSelection->SetCaretBoundary(scope.first, m_srTextContent->TextAtBoundary(scope.first), false, false);
			}
		}
	}
	element = FindDomIdentity(identity);
	if(opening && !reflect && element >= 0 && CanFocusDomElement(element, false) &&
		(InScript() ? AllowScriptDefault() : control->FocusView()))
	{
		element = FindDomIdentity(identity);
		if(generation == m_domGeneration && element >= 0 && CanFocusDomElement(element, false))
		{
			FocusDialog(element, origin);
		}
	}
	else if(!opening && AllowScriptDefault() && (focusWasInside || previousModal == element || !CanFocusDomElement(FocusedDomElement(), false)))
	{
		const sysint prior = FindDomIdentity(restore);
		if(CanFocusDomElement(prior, false))
		{
			FocusDomElement(prior, origin);
		}
		else if(currentModal >= 0)
		{
			FocusDialog(currentModal, origin);
		}
		else
		{
			FocusDomElement(-1, origin);
		}
	}
	control->NotifyAccessibility(TritonAccessibleText | TritonAccessibleFocus);
	hr = S_OK;

Cleanup:
	if(m_dialogDispatch == identity)
	{
		m_dialogDispatch = previousDispatch;
	}
	return hr;
}

sysint CTritonDocument::DismissibleDialog (bool pointer) const
{
	const sysint modal = ModalDialog();
	if(modal >= 0)
	{
		PCSTR closed = DialogClosedBy(m_srTextContent->GetElement(modal));
		return (pointer ? 0 == lstrcmpiA(closed, "any") : 0 != lstrcmpiA(closed, "none")) ? modal : -1;
	}
	for(sysint i = m_srTextContent->ElementCount(); i > 0; i--)
	{
		const TritonStyledElement& entry = m_srTextContent->GetElement(i - 1);
		if(entry.dialogMode && entry.rendered)
		{
			PCSTR closed = DialogClosedBy(entry);
			return 0 == lstrcmpiA(closed, "any") || (!pointer && 0 == lstrcmpiA(closed, "closerequest")) ? i - 1 : -1;
		}
	}
	return -1;
}

VOID CTritonDocument::NotifyDialogUserActivation ()
{
	if(m_nextActivationAddsDialogGroup && m_allowedDialogGroups < UINT_MAX)
	{
		++m_allowedDialogGroups;
	}
	m_nextActivationAddsDialogGroup = false;
	m_dialogHistoryActivation = true;
}

UINT CTritonDocument::CountDialogGroups (UINT& last) const
{
	UINT count = 0;
	last = 0;
	for(sysint i = 0; i < m_dialogStates.Length(); i++)
	{
		const UINT group = m_dialogStates[i].group;
		if(group)
		{
			last = max(last, group);
			sysint previous = 0;
			while(previous < i && m_dialogStates[previous].group != group)
			{
				previous++;
			}
			count += previous == i;
		}
	}
	return count;
}

bool CTritonDocument::ProcessDialogCloseSignal ()
{
	UINT last;
	const UINT groups = CountDialogGroups(last);
	const ULONG generation = m_domGeneration;
	bool processed = false;
	ULONGLONG previous = static_cast<ULONGLONG>(m_nextDialogLayer) + 1;
	while(last && generation == m_domGeneration)
	{
		const DialogState* newest = NULL;
		for(sysint i = 0; i < m_dialogStates.Length(); i++)
		{
			const DialogState& candidate = m_dialogStates[i];
			if(candidate.group == last && candidate.order < previous && (!newest || candidate.order > newest->order))
			{
				newest = &candidate;
			}
		}
		if(!newest)
		{
			break;
		}
		previous = newest->order;
		const ULONG identity = newest->identity;
		const sysint index = FindDomIdentity(identity);
		if(index >= 0)
		{
			const TritonStyledElement& entry = m_srTextContent->GetElement(index);
			PCSTR closed = DialogClosedBy(entry);
			const bool enabled = 0 == lstrcmpiA(closed, "any") || 0 == lstrcmpiA(closed, "closerequest") ||
				(entry.dialogMode >= TritonDialogFirstModal && 0 != lstrcmpiA(closed, "none"));
			if(entry.dialogMode && entry.rendered && enabled)
			{
				processed = true;
				const bool canCancel = groups < m_allowedDialogGroups && m_dialogHistoryActivation;
				const HRESULT hr = OperateDialog(identity, RequestDialogClose, NULL, 0, TritonEventKeyboard, canCancel);
				if(S_OK != hr)
				{
					if(S_FALSE == hr && canCancel)
					{
						m_dialogHistoryActivation = false;
					}
					break;
				}
			}
		}
	}
	if(!last)
	{
		const sysint authored = DismissibleDialog(false);
		if(authored >= 0)
		{
			processed = true;
			OperateDialog(m_srTextContent->GetElement(authored).editId, RequestDialogClose, NULL, 0,
				TritonEventKeyboard, m_dialogHistoryActivation);
		}
	}
	if(generation == m_domGeneration && m_allowedDialogGroups > 1)
	{
		--m_allowedDialogGroups;
	}
	return processed;
}

bool CTritonDocument::HandleDialogEscape (LPARAM flags)
{
	const sysint dialog = DismissibleDialog(false);
	if(dialog >= 0 && !(flags & 0x40000000L))
	{
		const ULONG identity = m_srTextContent->GetElement(dialog).editId;
		// The focused element already received keydown before default handling.
		// Only use the dialog as a fallback when there was no focus target.
		if(FocusedDomElement() < 0)
		{
			CTritonDomEvent key(L"keydown", TritonEventKeyboard, true, true);
			key.CaptureKey(VK_ESCAPE, flags, m_pControl && m_pControl->IsComposing(), true);
			if(S_OK != DispatchDomEvent(dialog, key))
			{
				return true;
			}
		}
		if(dialog == DismissibleDialog(false) && identity == m_srTextContent->GetElement(dialog).editId)
		{
			return ProcessDialogCloseSignal();
		}
	}
	return dialog >= 0;
}

bool CTritonDocument::HandleDialogPointer (sysint hit, UINT message)
{
	const bool inert = !DialogAllowsElement(hit);
	if(WM_LBUTTONDOWN == message || WM_LBUTTONUP == message)
	{
		const sysint dialog = DismissibleDialog(true);
		const ULONG outside = dialog >= 0 && !WithinDialog(*m_srTextContent, hit, dialog) ?
			m_srTextContent->GetElement(dialog).editId : 0;
		if(WM_LBUTTONDOWN == message)
		{
			m_dialogPointerDown = outside;
		}
		else
		{
			const bool dismiss = outside && outside == m_dialogPointerDown;
			m_dialogPointerDown = 0;
			if(dismiss)
			{
				OperateDialog(outside, RequestDialogClose, NULL, 0, TritonEventPointer);
			}
		}
	}
	return inert;
}
