#include <windows.h>
#include "Gumbo/gumbo.h"
#include "Library\Core\Check.h"
#include "TritonControl.h"
#include "TritonAccessibility.h"
#include "TritonElementEvents.inl"

struct CTritonAuthoredDisclosures::Change
{
	GumboNode* node;
	GumboVector original;
};

CTritonAuthoredDisclosures::CTritonAuthoredDisclosures (CTritonDomArena* arena) :
	m_arena(arena), m_committed(false)
{
}

CTritonAuthoredDisclosures::~CTritonAuthoredDisclosures ()
{
	for(sysint i = m_changes.Length(); i > 0; --i)
	{
		Change* change = m_changes[i - 1];
		GumboVector& current = change->node->v.element.attributes;
		if(m_committed)
		{
			m_arena->Free(change->original.data);
		}
		else
		{
			m_arena->Free(current.data);
			current = change->original;
		}
		__delete change;
	}
}

HRESULT CTritonAuthoredDisclosures::Close (GumboNode* node)
{
	HRESULT hr;
	const GumboVector& before = node->v.element.attributes;
	const GumboAttribute* open = gumbo_get_attribute(&before, "open");
	GumboVector next = {0};
	Change* change = NULL;
	CheckIfIgnore(!open, S_FALSE);
	next.capacity = next.length = before.length - 1;
	if(next.length)
	{
		next.data = static_cast<void**>(m_arena->Allocate(next.length * sizeof(void*)));
		CheckAlloc(next.data);
		for(UINT i = 0, j = 0; i < before.length; ++i)
		{
			if(before.data[i] != open)
			{
				next.data[j++] = before.data[i];
			}
		}
	}
	change = __new Change;
	CheckAlloc(change);
	change->node = node;
	change->original = before;
	Check(m_changes.Append(change));
	node->v.element.attributes = next;
	next.data = NULL;
	change = NULL;

Cleanup:
	m_arena->Free(next.data);
	__delete change;
	return hr;
}

HRESULT CTritonAuthoredDisclosures::Walk (GumboNode* node, TNamedMap<CHAR, const GumboNode*>& groups,
	const GumboNode* incoming, bool seed, const TMap<ULONG_PTR, bool>* incumbent)
{
	HRESULT hr = S_OK;
	if(GUMBO_NODE_ELEMENT == node->type)
	{
		PCSTR group = TritonDetailsGroup(node);
		if(group && TritonDetailsOpen(node, NULL))
		{
			const GumboNode* winner = NULL;
			bool existing = false;
			if(seed)
			{
				if(node != incoming && incumbent && S_OK == incumbent->Find(reinterpret_cast<ULONG_PTR>(node), &existing) &&
					existing && !groups.GetKeyPtr(group))
				{
					Check(groups.Add(group, node));
				}
			}
			else if(S_OK == groups.Find(group, &winner))
			{
				if(winner != node)
				{
					Check(Close(node));
				}
			}
			else
			{
				Check(groups.Add(group, node));
			}
		}
		const GumboVector& children = node->v.element.children;
		for(UINT i = 0; i < children.length; ++i)
		{
			Check(Walk(static_cast<GumboNode*>(children.data[i]), groups, incoming, seed, incumbent));
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonAuthoredDisclosures::Stage (GumboNode* root, const GumboNode* opening, const GumboNode* incoming,
	const TMap<ULONG_PTR, bool>* incumbent)
{
	HRESULT hr;
	TNamedMap<CHAR, const GumboNode*> groups(strcmp);
	PCSTR group = TritonDetailsGroup(opening);
	if(group && TritonDetailsOpen(opening, NULL))
	{
		Check(groups.Add(group, opening));
	}
	if(incumbent)
	{
		Check(Walk(root, groups, incoming, true, incumbent));
	}
	Check(Walk(root, groups, incoming, false, incumbent));

Cleanup:
	return hr;
}

VOID CTritonAuthoredDisclosures::Commit ()
{
	m_committed = true;
}

CTritonDomEvents& CTritonDocument::DomEvents ()
{
	return m_domEvents;
}

HRESULT CTritonDocument::DispatchDomEvent (sysint element, CTritonDomEvent& event)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonDocument> self(this);
	TArray<TritonEventTarget> path;
	TStackRef<IHTMLElement> object;
	TStackRef<IHTMLElement> submitter;
	TStackRef<IHTMLElement> related;
	TStackRef<IHTMLElement> source;
	TStackRef<IHTMLWindow2> window;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	if(m_domEvents.HasListeners())
	{
		// Pin the original endpoints just like the event path. An earlier
		// listener may move or detach them before the host is called.
		if(m_elementListeners && event.related)
		{
			sysint index = FindDomIdentity(event.related);
			if(index >= 0)
			{
				Check(CreateTritonElement(m_srTextContent, index, &related));
				event.relatedObject = related;
			}
		}
		if(m_elementListeners && event.source)
		{
			sysint index = FindDomIdentity(event.source);
			if(index >= 0)
			{
				Check(CreateTritonElement(m_srTextContent, index, &source));
				event.sourceObject = source;
			}
		}
		if(event.submitter)
		{
			sysint index = FindDomIdentity(event.submitter);
			if(index >= 0)
			{
				Check(CreateTritonElement(m_srTextContent, index, &submitter));
				event.submitterObject = submitter;
			}
		}
		for(sysint i = element; i >= 0; i = m_srTextContent->GetElement(i).iParent)
		{
			Check(CreateTritonElement(m_srTextContent, i, &object));
			TritonEventTarget target = {m_srTextContent->GetElement(i).editId, object};
			Check(path.Append(target));
			object.Detach();
		}
		TritonEventTarget document = {0, static_cast<CBaseUnknown*>(this)};
		Check(path.Append(document));
		Check(get_parentWindow(&window));
		TritonEventTarget windowTarget = {TritonWindowEventTarget, window};
		Check(path.Append(windowTarget));
		hr = m_domEvents.Dispatch(event, path);
		// A nested listener may have retired the initiating script. Abort
		// pending synthetic defaults without altering native cancellation.
		if(TritonEventSynthetic == event.origin && !AllowScriptDefault())
		{
			hr = E_ABORT;
		}
	}

Cleanup:
	event.relatedObject = NULL;
	event.sourceObject = NULL;
	event.submitterObject = NULL;
	for(sysint i = 0; i < path.Length(); ++i)
	{
		if(path[i].identity && path[i].identity != TritonWindowEventTarget)
		{
			path[i].object->Release();
		}
	}
	return hr;
}

sysint CTritonDocument::FindDomIdentity (ULONG identity) const
{
	if(identity)
	{
		for(sysint i = 0; i < m_srTextContent->ElementCount(); ++i)
		{
			if(m_srTextContent->GetElement(i).editId == identity)
			{
				return i;
			}
		}
	}
	return -1;
}

// Snapshot edit IDs, not element indices. A listener can rebuild the live
// tree between two boundary events, even while updating a tooltip.
static HRESULT PointerPath (CTritonTextContent* content, sysint hit, sysint modal, TArray<ULONG>& path)
{
	HRESULT hr = S_OK;
	while(hit >= 0)
	{
		const TritonStyledElement& element = content->GetElement(hit);
		Check(path.Append(element.editId));
		if(hit == modal)
		{
			break;
		}
		hit = element.iParent;
	}

Cleanup:
	return hr;
}

bool CTritonDocument::DispatchPointerMotion (sysint hit, const LPARAM* point, WPARAM keys)
{
	PointerListeners& listeners = m_pointerListeners;
	if(!listeners.Active())
	{
		return true;
	}
	if(!IsNativeDomActive())
	{
		listeners.ResetTarget();
		return true;
	}
	TStackRef<CTritonDocument> self(this);
	TStackRef<CTritonControl> control(m_pControl);
	const HWND window = control->PresentationWindow();
	const ULONG_PTR load = control->m_nDocumentLoad;
	const ULONG generation = m_domGeneration;
	const ULONG serial = ++listeners.serial;
	const sysint previous = listeners.target;
	if(!IsOrdinaryTarget(hit))
	{
		hit = -1;
	}
	listeners.target = hit;
	if(previous != hit && (listeners.enter || listeners.leave))
	{
		TArray<ULONG> from;
		TArray<ULONG> to;
		const sysint modal = ModalDialog();
		if(FAILED(PointerPath(m_srTextContent, previous, modal, from)) ||
			FAILED(PointerPath(m_srTextContent, hit, modal, to)))
		{
			return true;
		}
		sysint exits = from.Length();
		sysint entries = to.Length();
		while(exits && entries && from[exits - 1] == to[entries - 1])
		{
			--exits;
			--entries;
		}
		// Leave inside out, then enter outside in. The common ancestors
		// observe capture without becoming boundary targets themselves.
		for(sysint i = 0; i < exits + entries; ++i)
		{
			const bool leave = i < exits;
			if(leave ? !listeners.leave : !listeners.enter)
			{
				continue;
			}
			const ULONG id = leave ? from[i] : to[entries - 1 - (i - exits)];
			const sysint element = FindDomIdentity(id);
			if(!IsOrdinaryTarget(element))
			{
				continue;
			}
			CTritonDomEvent event(leave ? L"pointerleave" : L"pointerenter", TritonEventPointer, false, false);
			event.related = leave ? (to.Length() ? to[0] : 0) : (from.Length() ? from[0] : 0);
			if(point)
			{
				event.CapturePointer(*point, keys);
			}
			DispatchDomEvent(element, event);
			if(serial != listeners.serial || !control->IsCurrentPress(this, window, load, generation) || !IsNativeDomActive())
			{
				return false;
			}
		}
	}
	// The publication path remaps the hit or retires it on removal.
	if(point && listeners.move && IsOrdinaryTarget(listeners.target))
	{
		CTritonDomEvent move(L"pointermove", TritonEventPointer, true, false);
		move.CapturePointer(*point, keys);
		DispatchDomEvent(listeners.target, move);
		return serial == listeners.serial && control->IsCurrentPress(this, window, load, generation) && IsNativeDomActive();
	}
	return true;
}

sysint CTritonDocument::FocusedDomElement () const
{
	return FindDomIdentity(m_pointerState.focused);
}

// The activeElement getter also returns the body when no node has focus.
// Use its live identity for key dispatch without changing focus or tab order.
sysint CTritonDocument::KeyboardBodyTarget () const
{
	if(!m_srTextContent || !m_pControl || !m_pControl->m_fUIActive || !m_pControl->HasViewFocus() ||
		m_pControl->IsComposing())
	{
		return -1;
	}
	// GetBodyIndex can also designate a frameset. Ordinary targets must
	// be visible, in the active top-level document and inside modal scope.
	const sysint body = m_srTextContent->GetBodyIndex();
	return IsOrdinaryTarget(body) && GUMBO_TAG_BODY == m_srTextContent->GetElement(body).tag ? body : -1;
}

static bool InMovingBranch (const GumboNode* branch, const GumboNode* node)
{
	while(node && node != branch)
	{
		node = node->parent;
	}
	return node != NULL;
}

bool CTritonDocument::CanDeferFragmentMove (const GumboNode* branch) const
{
	// Even an immediate reinsert must observe loss of focus and retirement
	// of native subscriptions on detach. Follow the current links because
	// earlier moves in this batch may have changed the ancestry.
	if(m_pointerState.focused || m_pointerState.active || m_pointerState.hovered)
	{
		TritonCssPointerTargets targets = m_srTextContent->ResolvePointerTargets(m_pointerState);
		if(InMovingBranch(branch, targets.focused) || InMovingBranch(branch, targets.active) ||
			InMovingBranch(branch, targets.hovered))
		{
			return false;
		}
	}
	for(CNativeElementListener* entry = m_elementListeners; entry; entry = entry->next)
	{
		if(!entry->scope && InMovingBranch(branch, m_srTextContent->GetElement(entry->index).node))
		{
			return false;
		}
	}
	return true;
}

bool CTritonDocument::IsDisclosureLabel (sysint index) const
{
	if(index < 0 || index >= m_srTextContent->ElementCount())
	{
		return false;
	}
	const TritonStyledElement& item = m_srTextContent->GetElement(index);
	return (IsTritonSummary(item.node) && item.iParent >= 0 && m_srTextContent->GetElement(item.iParent).iSummary == index) ||
		(IsTritonDetails(item.node) && item.iSummary < 0);
}

// Specialized targets and their descendants retain their own activation
// paths. Ordinary clicks have no default action such as following a link.
bool CTritonDocument::IsOrdinaryTarget (sysint element) const
{
	if(element < 0 || element >= m_srTextContent->ElementCount() || !IsNativeDomActive() ||
		!DialogAllowsElement(element))
	{
		return false;
	}
	const TritonStyledElement& target = m_srTextContent->GetElement(element);
	if(!target.rendered || target.style.fVisibilityHidden || target.nameSpace != GUMBO_NAMESPACE_HTML)
	{
		return false;
	}
	for(sysint i = element; i >= 0; i = m_srTextContent->GetElement(i).iParent)
	{
		const TritonStyledElement& entry = m_srTextContent->GetElement(i);
		if(entry.iField >= 0 || entry.iFrame >= 0 || entry.bstrHref || GUMBO_TAG_LABEL == entry.tag ||
			(IsDisclosureLabel(i) && (i == element || IsTritonSummary(entry.node))))
		{
			return false;
		}
	}
	return true;
}

sysint CTritonDocument::RetryableImage (sysint element) const
{
	if(m_fDesignMode || !m_srTextContent->HasImageNotices() || element < 0 || element >= m_srTextContent->ElementCount())
	{
		return -1;
	}
	const TritonStyledElement& entry = m_srTextContent->GetElement(element);
	if(entry.iImage < 0 || !entry.rendered || entry.style.fVisibilityHidden || !DialogAllowsElement(element))
	{
		return -1;
	}
	return TritonResource::AutomaticLimit == m_srTextContent->Resources()->ImageFailure(entry.iImage) ? entry.iImage : -1;
}

bool CTritonDocument::CanFocusDomElement (sysint index, bool tab) const
{
	if(index < 0 || index >= m_srTextContent->ElementCount())
	{
		return false;
	}
	const TritonStyledElement& entry = m_srTextContent->GetElement(index);
	if(!entry.rendered || entry.style.fVisibilityHidden || !DialogAllowsElement(index))
	{
		return false;
	}
	if(entry.iField >= 0 && entry.iOption < 0)
	{
		const TritonFormControl& field = m_srTextContent->Forms()->Control(entry.iField);
		return field.CanFocus() && (!tab || field.tabIndex >= 0);
	}
	const GumboAttribute* tabindex = gumbo_get_attribute(&entry.node->v.element.attributes, "tabindex");
	return (entry.iFrame >= 0 || IsDisclosureLabel(index) || RetryableImage(index) >= 0 ||
		(entry.dialogMode && !tab) || entry.bstrHref || tabindex) && (!tab || !tabindex || TritonTabIndex(entry.node, 0) >= 0);
}

INT CTritonDocument::DomTabOrder (sysint index) const
{
	const TritonStyledElement& entry = m_srTextContent->GetElement(index);
	const INT order = TritonTabIndex(entry.node, 0);
	return order > 0 ? order : INT_MAX;
}

HRESULT CTritonDocument::FocusDomElement (sysint element, TritonEventOrigin origin)
{
	HRESULT hr;
	TStackRef<CTritonDocument> self(this);
	TStackRef<CTritonControl> control(m_pControl);
	const ULONG old = m_pointerState.focused;
	const ULONG next = element >= 0 && CanFocusDomElement(element, false) ? m_srTextContent->GetElement(element).editId : 0;
	const bool visible = next && (TritonEventPointer != origin ||
		(m_srTextContent->GetElement(element).iField >= 0 &&
		m_srTextContent->Forms()->Control(m_srTextContent->GetElement(element).iField).IsText()));
	const ULONG generation = m_domGeneration;
	ULONG token = 0;
	CTritonDomEvent blur(L"blur", origin, false, false);
	CTritonDomEvent focusout(L"focusout", origin, true, false);
	CTritonDomEvent focus(L"focus", origin, false, false);
	CTritonDomEvent focusin(L"focusin", origin, true, false);
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	if(old == next)
	{
		m_pointerState.focusVisible = visible;
		hr = S_FALSE;
		goto Cleanup;
	}
	token = ++m_focusRevision;
	if(control && control->m_picker.identity && control->m_picker.identity != next)
	{
		control->CloseFormPicker();
	}
	if(control && control->m_simpleSpace)
	{
		if(m_pointerState.active == control->m_simpleSpace)
		{
			m_pointerState.active = 0;
		}
		control->m_simpleSpace = 0;
	}
	{
		const sysint field = FocusedTextField();
		if(field >= 0)
		{
			Check(CommitFormTextChange(field, origin));
			CheckIfIgnore(generation != m_domGeneration || token != m_focusRevision, S_FALSE);
		}
	}
	m_pointerState.focused = 0;
	m_pointerState.focusVisible = false;
	if(old && FindDomIdentity(old) >= 0)
	{
		blur.related = focusout.related = next;
		Check(DispatchDomEvent(FindDomIdentity(old), blur));
		CheckIfIgnore(generation != m_domGeneration || token != m_focusRevision, S_FALSE);
		if(FindDomIdentity(old) >= 0)
		{
			Check(DispatchDomEvent(FindDomIdentity(old), focusout));
		}
	}
	CheckIfIgnore(generation != m_domGeneration || token != m_focusRevision, S_FALSE);
	if(CanFocusDomElement(FindDomIdentity(next), false))
	{
		m_pointerState.focused = next;
		m_pointerState.focusVisible = visible;
		focus.related = focusin.related = old;
		Check(DispatchDomEvent(FindDomIdentity(next), focus));
		if(generation == m_domGeneration && token == m_focusRevision && FindDomIdentity(next) >= 0)
		{
			Check(DispatchDomEvent(FindDomIdentity(next), focusin));
		}
	}
	hr = S_OK;

Cleanup:
	if(control && m_pControl == static_cast<CTritonControl*>(control) && control->PresentationWindow() && generation == m_domGeneration)
	{
		control->InvalidatePresentation();
		control->NotifyAccessibility(TritonAccessibleFocus);
		if(old != m_pointerState.focused)
		{
			control->m_highSurrogate = 0;
			control->StopTextServices();
			control->ResetEditCaret();
			control->QueueTextServicesUpdate();
		}
	}
	return hr;
}

IFACEMETHODIMP CTritonDocument::get_activeElement (IHTMLElement** result)
{
	HRESULT hr;
	sysint index = FocusedDomElement();
	CheckIf(!result, E_POINTER);
	*result = NULL;
	hr = index >= 0 && CanFocusDomElement(index, false) ? CreateTritonElement(m_srTextContent, index, result) : get_body(result);

Cleanup:
	return hr;
}

sysint CTritonDocument::DisclosureAt (sysint index, bool text) const
{
	for(sysint i = index; i >= 0; i = m_srTextContent->GetElement(i).iParent)
	{
		const TritonStyledElement& entry = m_srTextContent->GetElement(i);
		if(entry.bstrHref || entry.iField >= 0 || entry.iFrame >= 0 || GUMBO_TAG_LABEL == entry.tag)
		{
			break;
		}
		if(IsDisclosureLabel(i))
		{
			return (IsTritonSummary(entry.node) || (i == index && text)) ? i : -1;
		}
		if(IsTritonDetails(entry.node))
		{
			break;
		}
	}
	return -1;
}

VOID CTritonDocument::ValidateDomFocus (sysint fallback)
{
	TStackRef<CTritonDocument> self(this);
	const ULONG generation = m_domGeneration;
	const sysint focus = FocusedDomElement();
	const CTritonBoundaryIndex& boundaries = m_srTextContent->Boundaries();
	const TritonBoundaryNode* focusNode = boundaries.Resolve(m_srSelection->FocusBoundary().node);
	while(focusNode && focusNode->element < 0 && focusNode->parent >= 0)
	{
		focusNode = &boundaries.Entry(focusNode->parent);
	}
	if(fallback < 0)
	{
		for(sysint i = focus >= 0 ? focus : focusNode ? focusNode->element : -1; i >= 0; i = m_srTextContent->GetElement(i).iParent)
		{
			const TritonStyledElement& entry = m_srTextContent->GetElement(i);
			if(IsTritonDetails(entry.node) && entry.rendered && !entry.disclosureOpen)
			{
				fallback = entry.iSummary >= 0 ? entry.iSummary : i;
				break;
			}
		}
	}
	const ULONG fallbackId = fallback >= 0 ? m_srTextContent->GetElement(fallback).editId : 0;
	if(m_pointerState.focused && !CanFocusDomElement(focus, false))
	{
		if(m_pControl && m_pControl->m_hwnd && GetFocus() != m_pControl->m_hwnd &&
			IsChild(m_pControl->m_hwnd, GetFocus()))
		{
			m_pControl->FocusView();
		}
		if(generation == m_domGeneration)
		{
			FocusDomElement(FindDomIdentity(fallbackId), TritonEventNative);
		}
	}
	if(generation == m_domGeneration && m_fDesignMode)
	{
		fallback = FindDomIdentity(fallbackId);
		focusNode = boundaries.Resolve(m_srSelection->FocusBoundary().node);
		while(focusNode && focusNode->element < 0 && focusNode->parent >= 0)
		{
			focusNode = &boundaries.Entry(focusNode->parent);
		}
		if(fallback >= 0 && focusNode && focusNode->element >= 0 && !m_srTextContent->GetElement(focusNode->element).rendered)
		{
			const GumboNode* label = m_srTextContent->GetElement(fallback).node;
			sysint boundary = boundaries.Find(label);
			if(boundary >= 0)
			{
				TritonBoundary caret = boundaries.Adjacent(boundary, ELEM_ADJ_BeforeBegin);
				m_srSelection->RestoreBoundaries(caret, caret, false);
			}
		}
	}
}

VOID CTritonDocument::ResetDomInteraction ()
{
	++m_focusRevision;
	m_pointerState.focused = 0;
	m_disclosureView.Clear();
	m_disclosureToggles.Clear();
	ClearDialogs();
	m_togglePosted = false;
}

VOID CTritonDocument::QueueDisclosureToggle (ULONG identity, bool oldOpen, bool newOpen)
{
	for(sysint i = 0; i < m_disclosureToggles.Length(); ++i)
	{
		if(m_disclosureToggles[i].identity == identity)
		{
			m_disclosureToggles[i].newOpen = newOpen;
			return;
		}
	}
	if(m_pControl && m_pControl->PresentationWindow())
	{
		DisclosureToggle toggle = {identity, oldOpen, newOpen};
		if(SUCCEEDED(m_disclosureToggles.Append(toggle)))
		{
			PostInteractionEvents();
		}
	}
}

VOID CTritonDocument::DeliverDisclosureToggles ()
{
	TStackRef<CTritonDocument> self(this);
	TArray<DisclosureToggle> pending;
	const ULONG generation = m_domGeneration;
	pending.Swap(m_disclosureToggles);
	m_togglePosted = false;
	DeliverDialogEvents();
	ValidateDomFocus(-1);
	for(sysint i = 0; generation == m_domGeneration && i < pending.Length(); ++i)
	{
		const DisclosureToggle& toggle = pending[i];
		sysint index = FindDomIdentity(toggle.identity);
		if(index >= 0 && IsTritonDetails(m_srTextContent->GetElement(index).node))
		{
			CTritonDomEvent event(L"toggle", TritonEventNative, false, false);
			event.hasToggle = true;
			event.oldOpen = toggle.oldOpen;
			event.newOpen = toggle.newOpen;
			DispatchDomEvent(index, event);
			if(generation == m_domGeneration && m_pControl && m_pControl->m_accessibility)
			{
				sysint details = FindDomIdentity(toggle.identity);
				if(details >= 0)
				{
					sysint label = m_srTextContent->GetElement(details).iSummary;
					TStackRef<CTritonAccessibility> access(m_pControl->m_accessibility);
					access->RaiseDisclosureState(label >= 0 ? label : details, toggle.oldOpen, toggle.newOpen);
				}
			}
		}
	}
}

PCSTR CTritonDocument::EffectiveDisclosureOpen (const GumboNode* node) const
{
	bool open;
	if(S_OK == m_disclosureView.Find(reinterpret_cast<ULONG_PTR>(node), &open))
	{
		return open ? "" : NULL;
	}
	const GumboAttribute* attribute = gumbo_get_attribute(&node->v.element.attributes, "open");
	// The first authored open member wins even before any user action.
	if(attribute && TritonDetailsGroup(node))
	{
		sysint index = m_srTextContent->FindDomElement(node);
		if(index >= 0 && !m_srTextContent->GetElement(index).disclosureOpen)
		{
			return NULL;
		}
	}
	return attribute ? attribute->value : NULL;
}

HRESULT CTritonDocument::SetDisclosureView (sysint index, bool open, bool enforceModal)
{
	HRESULT hr;
	TStackRef<CTritonDocument> self(this);
	TStackRef<CTritonControl> control(m_pControl);
	TritonDisclosureStates staged;
	TArray<DisclosureToggle> changes;
	const TritonStyledElement& disclosure = m_srTextContent->GetElement(index);
	const GumboNode* node = disclosure.node;
	PCSTR group = TritonDetailsGroup(node);
	const ULONG focus = m_pointerState.focused;
	ULONG focusFallback = disclosure.editId;
	CheckIf(!control || !control->PresentationWindow(), OLE_E_NOCONNECTION);
	CheckIf(enforceModal && !DialogAllowsElement(index), E_ACCESSDENIED);
	CheckIfIgnore(disclosure.disclosureOpen == open, S_FALSE);
	for(sysint i = 0; i < m_disclosureView.Length(); ++i)
	{
		ULONG_PTR key = 0;
		bool value = false;
		Check(m_disclosureView.GetKeyAndValue(i, &key, &value));
		Check(staged.Add(key, value));
	}
	for(sysint i = 0; i < m_srTextContent->ElementCount(); ++i)
	{
		const TritonStyledElement& entry = m_srTextContent->GetElement(i);
		PCSTR peer = open && group && i != index ? TritonDetailsGroup(entry.node) : NULL;
		if(i == index || (peer && 0 == strcmp(peer, group)))
		{
			bool next = i == index && open;
			Check(staged.UpdateOrAdd(reinterpret_cast<ULONG_PTR>(entry.node), next, NULL));
			if(entry.disclosureOpen != next)
			{
				// A native write cannot close an open peer behind a modal.
				// No state has been published and no toggles have been queued.
				CheckIf(enforceModal && i != index && !DialogAllowsElement(i), E_ACCESSDENIED);
				DisclosureToggle change = {entry.editId, entry.disclosureOpen, next};
				Check(changes.Append(change));
				sysint focused = FindDomIdentity(focus);
				if(!next && focused > i && focused < entry.iAfter)
				{
					focusFallback = entry.editId;
				}
			}
		}
	}
	Check(UpdateViewport(m_viewWidth, m_viewHeight, &control->m_nDocumentLoad, control->m_nDocumentLoad, &staged));
	CheckIfIgnore(S_OK != hr, S_FALSE);
	m_disclosureView.Swap(staged);
	for(sysint i = 0; i < changes.Length(); ++i)
	{
		QueueDisclosureToggle(changes[i].identity, changes[i].oldOpen, changes[i].newOpen);
	}
	control->m_renderer.InvalidateLayout();
	index = FindDomIdentity(focusFallback);
	if(index >= 0 && m_srTextContent->GetElement(index).iSummary >= 0)
	{
		index = m_srTextContent->GetElement(index).iSummary;
	}
	ValidateDomFocus(index);
	control->NotifyAccessibility(TritonAccessibleDisclosure);
	control->InvalidatePresentation();

Cleanup:
	return hr;
}

HRESULT CTritonDocument::ActivateDisclosure (sysint label, TritonEventOrigin origin, const TritonMouseInput* mouse)
{
	HRESULT hr;
	TStackRef<CTritonDocument> self(this);
	ULONG identity = 0;
	sysint details;
	const ULONG generation = m_domGeneration;
	CTritonDomEvent click(L"click", origin, true, true);
	if(mouse)
	{
		click.mouse = *mouse;
	}
	CheckIfIgnore(!IsDisclosureLabel(label) || !CanFocusDomElement(label, false), S_FALSE);
	identity = m_srTextContent->GetElement(label).editId;
	Check(DispatchDomEvent(label, click));
	label = FindDomIdentity(identity);
	CheckIfIgnore(click.DefaultPrevented() || generation != m_domGeneration || !IsDisclosureLabel(label) ||
		!CanFocusDomElement(label, false), S_FALSE);
	details = IsTritonSummary(m_srTextContent->GetElement(label).node) ? m_srTextContent->GetElement(label).iParent : label;
	hr = SetDisclosureView(details, !m_srTextContent->GetElement(details).disclosureOpen);

Cleanup:
	return hr;
}

HRESULT CTritonDocument::ActivateWindowlessForm (sysint element, TritonEventOrigin origin, const TritonMouseInput* mouse)
{
	HRESULT hr;
	TStackRef<CTritonDocument> self(this);
	TStackRef<CTritonControl> control(m_pControl);
	sysint label = -1;
	sysint field = -1;
	ULONG identity = 0;
	ULONG previousRadio = 0;
	ULONG labelIdentity = 0;
	ULONG formIdentity = 0;
	const ULONG generation = m_domGeneration;
	const ULONG_PTR load = control ? control->m_nDocumentLoad : 0;
	TritonFormControl::Kind kind = TritonFormControl::Button;
	bool checked = false;
	bool indeterminate = false;
	bool changed = false;
	bool activating = false;
	CTritonDomEvent click(L"click", origin, true, true);
	if(mouse)
	{
		click.mouse = *mouse;
	}
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIfIgnore(!control || IsDesignMode() || element < 0 || !DialogAllowsElement(element), S_FALSE);
	field = m_srTextContent->FormControlAt(element, &label);
	CheckIfIgnore(field < 0 || !m_srTextContent->Forms()->Control(field).IsWindowless() ||
		!m_srTextContent->Forms()->Control(field).CanFocus(), S_FALSE);
	identity = m_srTextContent->GetElement(m_srTextContent->Forms()->Control(field).element).editId;
	for(sysint i = 0; i < m_formActivations.Length(); i++)
	{
		CheckIfIgnore(m_formActivations[i] == identity, S_FALSE);
	}
	Check(m_formActivations.Append(identity));
	activating = true;
	if(label >= 0)
	{
		CTritonDomEvent labelClick(L"click", origin, true, true);
		labelClick.mouse = click.mouse;
		labelIdentity = m_srTextContent->GetElement(label).editId;
		Check(DispatchDomEvent(element, labelClick));
		CheckIfIgnore(labelClick.DefaultPrevented() || generation != m_domGeneration || !m_pControl, S_FALSE);
		field = m_srTextContent->FormLabelControl(FindDomIdentity(labelIdentity));
		CheckIfIgnore(field < 0 || m_srTextContent->Forms()->Control(field).element != FindDomIdentity(identity), S_FALSE);
		control->FocusFormControl(field, origin);
	}
	CheckIfIgnore(generation != m_domGeneration || !m_pControl, S_FALSE);
	element = FindDomIdentity(identity);
	field = m_srTextContent->FormControlAt(element, NULL);
	CheckIfIgnore(field < 0 || !m_srTextContent->Forms()->Control(field).CanFocus(), S_FALSE);
	{
		CTritonForms* forms = m_srTextContent->Forms();
		TritonFormControl& target = forms->Control(field);
		kind = target.kind;
		if(target.form >= 0)
		{
			formIdentity = m_srTextContent->GetElement(forms->Form(target.form).element).editId;
		}
		checked = target.fChecked;
		indeterminate = target.fIndeterminate;
		if(TritonFormControl::Checkbox == kind)
		{
			target.fIndeterminate = false;
			forms->SetChecked(field, !checked);
			changed = true;
		}
		else if(TritonFormControl::Radio == kind && !checked)
		{
			for(sysint i = 0; i < forms->ControlCount(); i++)
			{
				const TritonFormControl& peer = forms->Control(i);
				if(peer.fChecked && target.IsRadioPeer(peer))
				{
					previousRadio = m_srTextContent->GetElement(peer.element).editId;
					break;
				}
			}
			forms->SetChecked(field, true);
			changed = true;
		}
	}
	hr = DispatchDomEvent(element, click);
	if(generation != m_domGeneration || m_pControl != static_cast<CTritonControl*>(control) ||
		load != control->m_nDocumentLoad || IsDesignMode())
	{
		hr = S_FALSE;
	}
	else
	{
		element = FindDomIdentity(identity);
		field = m_srTextContent->FormControlAt(element, NULL);
		if(field >= 0 && kind == m_srTextContent->Forms()->Control(field).kind)
		{
			CTritonForms* forms = m_srTextContent->Forms();
			TritonFormControl& target = forms->Control(field);
			if(FAILED(hr) || click.DefaultPrevented())
			{
				if(changed)
				{
					target.fIndeterminate = indeterminate;
					forms->SetChecked(field, checked);
					sysint peer = m_srTextContent->FormControlAt(FindDomIdentity(previousRadio), NULL);
					if(peer >= 0 && target.IsRadioPeer(forms->Control(peer)))
					{
						forms->SetChecked(peer, true);
					}
				}
			}
			else if(formIdentity != (target.form >= 0 ? m_srTextContent->GetElement(forms->Form(target.form).element).editId : 0))
			{
				hr = S_FALSE;
			}
			else if(changed)
			{
				CTritonDomEvent input(L"input", origin, true, false);
				CTritonDomEvent change(L"change", origin, true, false);
				Check(DispatchDomEvent(element, input));
				if(generation == m_domGeneration && FindDomIdentity(identity) >= 0)
				{
					hr = DispatchDomEvent(FindDomIdentity(identity), change);
				}
			}
			else if(target.CanFocus() && target.IsPicker() && TritonEventSynthetic != origin)
			{
				hr = control->DefaultFormPicker(field, origin, labelIdentity || !mouse ? NULL : &mouse->point);
			}
			else if(CanFocusDomElement(element, false))
			{
				if(target.form >= 0 && TritonFormControl::Submit == kind)
				{
					hr = forms->Submit(target.form, field, true, origin);
				}
				else if(target.form >= 0 && TritonFormControl::Reset == kind)
				{
					hr = forms->Reset(target.form, origin);
				}
				else if(target.fCaptionFromMarkup)
				{
					hr = ActivateDialogCommand(element, target, origin);
				}
			}
		}
	}

Cleanup:
	if(activating)
	{
		m_formActivations.Remove(m_formActivations.Length() - 1, NULL);
	}
	return hr;
}
