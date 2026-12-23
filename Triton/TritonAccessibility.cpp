#include <windows.h>
#include <oleauto.h>
#include <limits.h>
#include <math.h>
#include <UIAutomationCore.h>
#include <UIAutomationCoreApi.h>
#include "Library\ActiveX\DLLServer.h"
#include "Library\Core\CoreDefs.h"
#include "Gumbo\gumbo.h"
#include "TritonControl.h"
#include "TritonAccessibility.h"
#include "TritonUiaIds.h"

static const ProviderOptions c_tritonProviderOptions = static_cast<ProviderOptions>(ProviderOptions_ServerSideProvider | 0x20);
// PROPID_ACC_NAME is declared by the Vista SDK but its import libraries lack the definition.
static const GUID c_accessibleName = {0x608d3df8, 0x8128, 0x4aa7, {0xa4, 0x28, 0xf5, 0x5e, 0x49, 0x26, 0x72, 0x91}};

static PCSTR AccessibleAttribute (const TritonStyledElement& element, PCSTR name)
{
	const GumboAttribute* attr = gumbo_get_attribute(&element.node->v.element.attributes, name);
	return attr ? attr->value : NULL;
}

static HRESULT AccessibleString (PCWSTR value, BSTR* result)
{
	*result = SysAllocString(value);
	return *result ? S_OK : E_OUTOFMEMORY;
}

static HRESULT AccessibleAttributeText (const TritonStyledElement& element, PCSTR name, BSTR* result)
{
	PCSTR value = AccessibleAttribute(element, name);
	*result = NULL;
	return value && *value ? TritonUtf8ToBstr(value, TStrLenChecked(value), result) : S_FALSE;
}

struct TritonAccessibleRole
{
	LONG msaa;
	LONG uia;
};

static bool DisclosureState (const CTritonTextContent* content, sysint index, bool& open)
{
	CTritonDocument* document = content ? content->Document() : NULL;
	if(document && document->IsDisclosureLabel(index))
	{
		const TritonStyledElement& entry = content->GetElement(index);
		open = IsTritonDetails(entry.node) ? entry.disclosureOpen : content->GetElement(entry.iParent).disclosureOpen;
		return true;
	}
	return false;
}

static const TritonFormControl* AccessibleForm (const CTritonTextContent* content, sysint index)
{
	if(content && index >= 0)
	{
		const TritonStyledElement& element = content->GetElement(index);
		if(element.iField >= 0 && element.iOption < 0)
		{
			const TritonFormControl& field = content->Forms()->Control(element.iField);
			if(field.IsWindowless())
			{
				return &field;
			}
		}
	}
	return NULL;
}

static const TritonFormOption* AccessibleOption (const CTritonTextContent* content, sysint index)
{
	if(content && index >= 0)
	{
		const TritonStyledElement& entry = content->GetElement(index);
		if(entry.iField >= 0 && entry.iOption >= 0)
		{
			return content->Forms()->Control(entry.iField).choices[entry.iOption];
		}
	}
	return NULL;
}

static TritonAccessibleRole AccessibleRole (const CTritonTextContent& content, sysint index)
{
	const TritonStyledElement& element = content.GetElement(index);
	if(element.iFrame >= 0)
	{
		const TritonAccessibleRole pane = {ROLE_SYSTEM_PANE, UIA_GroupControlTypeId};
		return pane;
	}
	const TritonFormControl* form = AccessibleForm(&content, index);
	if(AccessibleOption(&content, index))
	{
		TritonAccessibleRole role = {ROLE_SYSTEM_LISTITEM, UIA_ListItemControlTypeId};
		return role;
	}
	if(form)
	{
		TritonAccessibleRole role = {ROLE_SYSTEM_PUSHBUTTON, UIA_ButtonControlTypeId};
		if(form->IsText())
		{
			role.msaa = ROLE_SYSTEM_TEXT;
			role.uia = UIA_EditControlTypeId;
		}
		else if(TritonFormControl::Checkbox == form->kind)
		{
			role.msaa = ROLE_SYSTEM_CHECKBUTTON;
			role.uia = UIA_CheckBoxControlTypeId;
		}
		else if(TritonFormControl::Radio == form->kind)
		{
			role.msaa = ROLE_SYSTEM_RADIOBUTTON;
			role.uia = UIA_RadioButtonControlTypeId;
		}
		else if(TritonFormControl::Select == form->kind)
		{
			role.msaa = form->IsListBox() ? ROLE_SYSTEM_LIST : ROLE_SYSTEM_COMBOBOX;
			role.uia = form->IsListBox() ? UIA_ListControlTypeId : UIA_ComboBoxControlTypeId;
		}
		return role;
	}
	static const struct
	{
		PCSTR name;
		TritonAccessibleRole role;
	} roles[] = {
		{"heading", {ROLE_SYSTEM_STATICTEXT, UIA_TextControlTypeId}},
		{"img", {ROLE_SYSTEM_GRAPHIC, UIA_ImageControlTypeId}},
		{"list", {ROLE_SYSTEM_LIST, UIA_ListControlTypeId}},
		{"listitem", {ROLE_SYSTEM_LISTITEM, UIA_ListItemControlTypeId}},
		{"table", {ROLE_SYSTEM_TABLE, UIA_TableControlTypeId}},
		{"row", {ROLE_SYSTEM_ROW, UIA_DataItemControlTypeId}},
		{"cell", {ROLE_SYSTEM_CELL, UIA_DataItemControlTypeId}},
		{"navigation", {ROLE_SYSTEM_GROUPING, UIA_GroupControlTypeId}},
		{"main", {ROLE_SYSTEM_GROUPING, UIA_GroupControlTypeId}},
		{"region", {ROLE_SYSTEM_GROUPING, UIA_GroupControlTypeId}}
	};
	PCSTR aria = AccessibleAttribute(element, "role");
	if(aria)
	{
		for(UINT i = 0; i < ARRAYSIZE(roles); i++)
		{
			if(0 == lstrcmpiA(aria, roles[i].name))
			{
				return roles[i].role;
			}
		}
		if((0 == lstrcmpiA(aria, "none") || 0 == lstrcmpiA(aria, "presentation")) && !element.bstrHref)
		{
			TritonAccessibleRole none = {0, 0};
			return none;
		}
	}
	TritonAccessibleRole role = {0, 0};
	switch(element.tag)
	{
	case GUMBO_TAG_BODY:
		role.msaa = ROLE_SYSTEM_DOCUMENT;
		role.uia = UIA_DocumentControlTypeId;
		break;
	case GUMBO_TAG_DIALOG:
		role.msaa = ROLE_SYSTEM_DIALOG;
		role.uia = UIA_WindowControlTypeId;
		break;
	case GUMBO_TAG_DETAILS:
		role.msaa = element.iSummary < 0 ? ROLE_SYSTEM_PUSHBUTTON : ROLE_SYSTEM_GROUPING;
		role.uia = element.iSummary < 0 ? UIA_ButtonControlTypeId : UIA_GroupControlTypeId;
		break;
	case GUMBO_TAG_SUMMARY:
		if(element.node == TritonSummary(element.node->parent))
		{
			role.msaa = ROLE_SYSTEM_PUSHBUTTON;
			role.uia = UIA_ButtonControlTypeId;
		}
		break;
	case GUMBO_TAG_A:
		if(element.bstrHref)
		{
			role.msaa = ROLE_SYSTEM_LINK;
			role.uia = UIA_HyperlinkControlTypeId;
		}
		break;
	case GUMBO_TAG_IMG:
	case GUMBO_TAG_SVG:
		role.msaa = ROLE_SYSTEM_GRAPHIC;
		role.uia = UIA_ImageControlTypeId;
		break;
	case GUMBO_TAG_OL:
	case GUMBO_TAG_UL:
	case GUMBO_TAG_DL:
		role.msaa = ROLE_SYSTEM_LIST;
		role.uia = UIA_ListControlTypeId;
		break;
	case GUMBO_TAG_LI:
	case GUMBO_TAG_DT:
	case GUMBO_TAG_DD:
		role.msaa = ROLE_SYSTEM_LISTITEM;
		role.uia = UIA_ListItemControlTypeId;
		break;
	case GUMBO_TAG_TABLE:
		role.msaa = ROLE_SYSTEM_TABLE;
		role.uia = UIA_TableControlTypeId;
		break;
	case GUMBO_TAG_TR:
		role.msaa = ROLE_SYSTEM_ROW;
		role.uia = UIA_DataItemControlTypeId;
		break;
	case GUMBO_TAG_TH:
		role.msaa = ROLE_SYSTEM_COLUMNHEADER;
		role.uia = UIA_HeaderItemControlTypeId;
		break;
	case GUMBO_TAG_TD:
		role.msaa = ROLE_SYSTEM_CELL;
		role.uia = UIA_DataItemControlTypeId;
		break;
	case GUMBO_TAG_P:
	case GUMBO_TAG_PRE:
	case GUMBO_TAG_H1:
	case GUMBO_TAG_H2:
	case GUMBO_TAG_H3:
	case GUMBO_TAG_H4:
	case GUMBO_TAG_H5:
	case GUMBO_TAG_H6:
		role.msaa = ROLE_SYSTEM_STATICTEXT;
		role.uia = UIA_TextControlTypeId;
		break;
	case GUMBO_TAG_BLOCKQUOTE:
	case GUMBO_TAG_NAV:
	case GUMBO_TAG_MAIN:
	case GUMBO_TAG_FORM:
		role.msaa = ROLE_SYSTEM_GROUPING;
		role.uia = UIA_GroupControlTypeId;
		break;
	default:
		if(AccessibleAttribute(element, "aria-label") || AccessibleAttribute(element, "aria-labelledby"))
		{
			role.msaa = ROLE_SYSTEM_GROUPING;
			role.uia = UIA_GroupControlTypeId;
		}
	}
	return role;
}

class __declspec(uuid("100D5D62-DF6C-4AA0-BD25-882D790D428C")) CTritonAccessibleElement :
	public CBaseUnknown, public IAccessible, public IRawElementProviderSimple, public IRawElementProviderFragment,
	public IRawElementProviderFragmentRoot, public ITextProvider, public IInvokeProvider, public IExpandCollapseProvider,
	public IToggleProvider, public ISelectionItemProvider, public IValueProvider, public ISelectionProvider
{
	friend class CTritonAccessibility;

	TStackRef<CTritonAccessibility> m_access;
	ULONG m_generation;
	ULONG m_key;
	mutable sysint m_index;

	bool IsRoot () const
	{
		return !m_key;
	}

	HRESULT Resolve (CTritonTextContent** content, sysint& index) const;
	HRESULT Child (VARIANT child, sysint& index);
	HRESULT ChildDispatch (sysint index, IDispatch** result);
	HRESULT ReturnChild (sysint index, bool self, VARIANT* result);
	HRESULT GetMsaaTypeInfo (ITypeInfo** result);
	HRESULT EmptyString (VARIANT child, BSTR* result);
	bool IsLink (const CTritonTextContent* content, sysint index) const;

public:
	CTritonAccessibleElement (CTritonAccessibility* access, ULONG key, sysint index) :
		m_access(access), m_generation(access->m_generation), m_key(key), m_index(index)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(CTritonAccessibleElement)
		UNK_INTERFACE(IAccessible)
		UNK_INTERFACE_PATH(IDispatch, IAccessible)
		UNK_INTERFACE(IRawElementProviderSimple)
		UNK_INTERFACE(IRawElementProviderFragment)
		if(IsRoot())
		{
			if(m_access->IsHost())
			{
				UNK_INTERFACE(IRawElementProviderFragmentRoot)
			}
			UNK_INTERFACE(ITextProvider)
		}
		else
		{
			UNK_INTERFACE(IInvokeProvider)
			UNK_INTERFACE(IExpandCollapseProvider)
			UNK_INTERFACE(IToggleProvider)
			UNK_INTERFACE(ISelectionItemProvider)
			UNK_INTERFACE(ISelectionProvider)
			UNK_INTERFACE(IValueProvider)
			UNK_INTERFACE(ITextProvider)
		}
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHOD(get_ProviderOptions)(ProviderOptions* result);
	IFACEMETHOD(GetPatternProvider)(PATTERNID id, IUnknown** result);
	IFACEMETHOD(GetPropertyValue)(PROPERTYID id, VARIANT* result);
	IFACEMETHOD(get_HostRawElementProvider)(IRawElementProviderSimple** result);
	IFACEMETHOD(Navigate)(NavigateDirection direction, IRawElementProviderFragment** result);
	IFACEMETHOD(GetRuntimeId)(SAFEARRAY** result);
	IFACEMETHOD(get_BoundingRectangle)(UiaRect* result);
	IFACEMETHOD(GetEmbeddedFragmentRoots)(SAFEARRAY** result);
	IFACEMETHOD(SetFocus)();
	IFACEMETHOD(get_FragmentRoot)(IRawElementProviderFragmentRoot** result);
	IFACEMETHOD(ElementProviderFromPoint)(double x, double y, IRawElementProviderFragment** result);
	IFACEMETHOD(GetFocus)(IRawElementProviderFragment** result);
	IFACEMETHOD(Invoke)();
	IFACEMETHOD(Expand)();
	IFACEMETHOD(Collapse)();
	IFACEMETHOD(get_ExpandCollapseState)(ExpandCollapseState* result);
	IFACEMETHOD(Toggle)();
	IFACEMETHOD(get_ToggleState)(ToggleState* result);
	IFACEMETHOD(Select)();
	IFACEMETHOD(AddToSelection)();
	IFACEMETHOD(RemoveFromSelection)();
	IFACEMETHOD(get_IsSelected)(BOOL* result);
	IFACEMETHOD(get_CanSelectMultiple)(BOOL* result);
	IFACEMETHOD(get_IsSelectionRequired)(BOOL* result);
	IFACEMETHOD(get_SelectionContainer)(IRawElementProviderSimple** result);
	IFACEMETHOD(SetValue)(LPCWSTR value);
	IFACEMETHOD(get_Value)(BSTR* result);
	IFACEMETHOD(get_IsReadOnly)(BOOL* result);
	IFACEMETHOD(GetSelection)(SAFEARRAY** result);
	IFACEMETHOD(GetVisibleRanges)(SAFEARRAY** result);
	IFACEMETHOD(RangeFromChild)(IRawElementProviderSimple* child, ITextRangeProvider** result);
	IFACEMETHOD(RangeFromPoint)(UiaPoint point, ITextRangeProvider** result);
	IFACEMETHOD(get_DocumentRange)(ITextRangeProvider** result);
	IFACEMETHOD(get_SupportedTextSelection)(SupportedTextSelection* result);

	IFACEMETHOD(GetTypeInfoCount)(UINT* result);
	IFACEMETHOD(GetTypeInfo)(UINT index, LCID locale, ITypeInfo** result);
	IFACEMETHOD(GetIDsOfNames)(REFIID iid, LPOLESTR* names, UINT count, LCID locale, DISPID* result);
	IFACEMETHOD(Invoke)(DISPID id, REFIID iid, LCID locale, WORD flags, DISPPARAMS* args, VARIANT* result,
		EXCEPINFO* exception, UINT* error);
	IFACEMETHOD(get_accParent)(IDispatch** result);
	IFACEMETHOD(get_accChildCount)(LONG* result);
	IFACEMETHOD(get_accChild)(VARIANT child, IDispatch** result);
	IFACEMETHOD(get_accName)(VARIANT child, BSTR* result);
	IFACEMETHOD(get_accValue)(VARIANT child, BSTR* result);
	IFACEMETHOD(get_accDescription)(VARIANT child, BSTR* result);
	IFACEMETHOD(get_accRole)(VARIANT child, VARIANT* result);
	IFACEMETHOD(get_accState)(VARIANT child, VARIANT* result);
	IFACEMETHOD(get_accHelp)(VARIANT child, BSTR* result);
	IFACEMETHOD(get_accHelpTopic)(BSTR* file, VARIANT child, LONG* topic);
	IFACEMETHOD(get_accKeyboardShortcut)(VARIANT child, BSTR* result);
	IFACEMETHOD(get_accFocus)(VARIANT* result);
	IFACEMETHOD(get_accSelection)(VARIANT* result);
	IFACEMETHOD(get_accDefaultAction)(VARIANT child, BSTR* result);
	IFACEMETHOD(accSelect)(LONG flags, VARIANT child);
	IFACEMETHOD(accLocation)(LONG* x, LONG* y, LONG* width, LONG* height, VARIANT child);
	IFACEMETHOD(accNavigate)(LONG direction, VARIANT child, VARIANT* result);
	IFACEMETHOD(accHitTest)(LONG x, LONG y, VARIANT* result);
	IFACEMETHOD(accDoDefaultAction)(VARIANT child);
	IFACEMETHOD(put_accName)(VARIANT child, BSTR value);
	IFACEMETHOD(put_accValue)(VARIANT child, BSTR value);
};

CTritonAccessibility::CTritonAccessibility (CTritonControl* control) :
	m_control(control), m_thread(GetCurrentThreadId()), m_generation(0), m_disconnecting(false), m_scope(control->m_accessibleScope)
{
	DLLAddRef();
}

CTritonAccessibility::~CTritonAccessibility ()
{
	Assert(!m_root && !m_children.Length());
	DLLRelease();
}

HRESULT CTritonAccessibility::VirtualQueryInterface (REFIID, PVOID* result)
{
	*result = NULL;
	return E_NOINTERFACE;
}

HWND CTritonAccessibility::Window () const
{
	return GetCurrentThreadId() == m_thread && m_control ? m_control->PresentationWindow() : NULL;
}

bool CTritonAccessibility::IsHost () const
{
	return !m_scope;
}

CTritonControl* CTritonAccessibility::FrameView (const CTritonTextContent& content, sysint index) const
{
	if(index >= 0)
	{
		const sysint frame = content.GetElement(index).iFrame;
		if(frame >= 0)
		{
			CTritonControl* view = content.Frame(frame).control;
			if(view && view->IsFrameContext() && !view->m_fFrameStaged && view->m_srDocument &&
				view->m_frameParent && view->m_pFrameOwner == &content)
			{
				return view;
			}
		}
	}
	return NULL;
}

CTritonControl* CTritonAccessibility::ExposedView (CTritonControl* view) const
{
	CTritonControl* exposed = view;
	while(view->IsFrameContext() && view->m_frameParent)
	{
		CTritonControl* parent = view->m_frameParent;
		CTritonDocument* document = parent->m_srDocument;
		if(!document || !Exposed(*document->GetTextContent(), view->m_frameElement))
		{
			exposed = parent;
		}
		view = parent;
	}
	return exposed;
}

HRESULT CTritonAccessibility::HostRoot (CTritonAccessibleElement** result)
{
	HRESULT hr;
	TStackRef<CTritonControl> host;
	Check(Validate(NULL));
	if(IsHost())
	{
		hr = Element(-1, result);
	}
	else
	{
		host.Set(m_control->FrameRoot());
		Check(host->EnsureAccessibility());
		hr = host->m_accessibility->Element(-1, result);
	}

Cleanup:
	return hr;
}

HRESULT CTritonAccessibility::RelatedElement (sysint index, NavigateDirection direction, CTritonAccessibleElement** result)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonControl> view;
	*result = NULL;
	Check(Validate(NULL));
	CTritonDocument* document = Document();
	CheckIfIgnore(!document, S_OK);
	CTritonTextContent* content = document->GetTextContent();
	CTritonControl* child = NULL;
	if(NavigateDirection_FirstChild == direction || NavigateDirection_LastChild == direction)
	{
		child = FrameView(*content, index);
	}
	if(NavigateDirection_Parent == direction && index == content->GetBodyIndex() && !IsHost())
	{
		view.Set(m_control->m_frameParent);
		CheckIf(!view, UIA_E_ELEMENTNOTAVAILABLE);
		Check(view->EnsureAccessibility());
		hr = view->m_accessibility->Element(m_control->m_frameElement, result);
	}
	else if(child)
	{
		view.Set(child);
		Check(view->EnsureAccessibility());
		hr = view->m_accessibility->Element(-1, result);
	}
	else
	{
		const sysint target = Navigate(*content, index, direction);
		if(target >= 0)
		{
			hr = Element(target, result);
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonAccessibility::FocusedElement (CTritonAccessibleElement** result)
{
	HRESULT hr;
	TStackRef<CTritonControl> view;
	TStackRef<CTritonAccessibility> access;
	*result = NULL;
	Check(Validate(NULL));
	CTritonControl* focus = ExposedView(m_control->FrameRoot()->FocusedView());
	if(m_control->ContainsView(focus) && focus->HasViewFocus())
	{
		view.Set(focus);
		Check(view->EnsureAccessibility());
		access.Set(view->m_accessibility);
	}
	else
	{
		access.Set(this);
	}
	const sysint index = access->Focused();
	if(index >= 0)
	{
		hr = access->Element(index, result);
	}

Cleanup:
	return hr;
}

bool CTritonAccessibility::ContainsElement (sysint index, const CTritonAccessibleElement& element) const
{
	CTritonDocument* document = Document();
	if(!document || index < 0)
	{
		return false;
	}
	sysint descendant = element.m_index;
	if(element.m_access != this)
	{
		CTritonControl* view = element.m_access->m_control;
		while(view && view->m_frameParent != m_control)
		{
			view = view->m_frameParent;
		}
		if(!view)
		{
			return false;
		}
		descendant = view->m_frameElement;
	}
	const CTritonTextContent& content = *document->GetTextContent();
	return index == content.GetBodyIndex() || (descendant >= index && descendant < content.GetElement(index).iAfter);
}

CTritonDocument* CTritonAccessibility::Document () const
{
	return Window() ? static_cast<CTritonDocument*>(m_control->m_srDocument) : NULL;
}

HRESULT CTritonAccessibility::Validate (CTritonTextContent* content) const
{
	HRESULT hr = S_OK;
	CheckIf(GetCurrentThreadId() != m_thread, RPC_E_WRONG_THREAD);
	CheckIf(!Window(), UIA_E_ELEMENTNOTAVAILABLE);
	if(content)
	{
		CTritonDocument* document = Document();
		CheckIf(!document || document->GetTextContent() != content, UIA_E_ELEMENTNOTAVAILABLE);
	}

Cleanup:
	return hr;
}

VOID CTritonAccessibility::Detach ()
{
	DisconnectProviders(true);
	m_control = NULL;
}

VOID CTritonAccessibility::ResetDocument ()
{
	m_generation++;
	DisconnectProviders(!IsHost());
}

VOID CTritonAccessibility::DisconnectProviders (bool includeRoot)
{
	typedef HRESULT (WINAPI* DisconnectProvider)(IRawElementProviderSimple*);
	HMODULE automation = GetModuleHandleW(L"UIAutomationCore.dll");
	DisconnectProvider disconnect = automation ? reinterpret_cast<DisconnectProvider>(
		GetProcAddress(automation, "UiaDisconnectProvider")) : NULL;
	TStackRef<CTritonAccessibility> keep(this);
	TStackRef<CTritonAccessibleElement> root(m_root);
	TMap<ULONG, CTritonAccessibleElement*> children;
	bool wasDisconnecting = m_disconnecting;

	// UI Automation queries the existing fragment identity while disconnecting.
	// Keep the root available to those queries and block new providers from being created.
	m_disconnecting = true;
	children.Swap(m_children);
	for(sysint i = 0; i < children.Length(); i++)
	{
		CTritonAccessibleElement* child = *children.GetValuePtr(i);
		if(disconnect)
		{
			disconnect(child);
		}
		child->Release();
	}
	if(includeRoot && root)
	{
		if(disconnect)
		{
			disconnect(root);
		}
		m_root.Release();
	}
	m_disconnecting = wasDisconnecting;
}

bool CTritonAccessibility::Exposed (const CTritonTextContent& content, sysint index) const
{
	sysint body = content.GetBodyIndex();
	if(index <= body)
	{
		return index == body;
	}
	if(index >= content.ElementCount())
	{
		return false;
	}
	const TritonStyledElement& node = content.GetElement(index);
	const TritonFormOption* option = AccessibleOption(&content, index);
	if((content.Document() && !content.Document()->DialogAllowsElement(index)) || index >= content.GetElement(body).iAfter || (!node.rendered && !option) || node.style.fVisibilityHidden ||
		(node.iFrame >= 0 && !FrameView(content, index)) || !AccessibleRole(content, index).msaa || (node.iField >= 0 && !option && !AccessibleForm(&content, index)))
	{
		return false;
	}
	for(sysint parent = index; parent >= 0; parent = content.GetElement(parent).iParent)
	{
		const TritonStyledElement& element = content.GetElement(parent);
		PCSTR ariaHidden = AccessibleAttribute(element, "aria-hidden");
		if(CssNone == element.style.display || element.style.fFlexCollapse || (element.iField >= 0 && parent != index && !option) || (element.iFrame >= 0 && parent != index) ||
			(ariaHidden && 0 == lstrcmpiA(ariaHidden, "true")))
		{
			return false;
		}
		if(parent == body)
		{
			break;
		}
	}
	return true;
}

sysint CTritonAccessibility::Parent (const CTritonTextContent& content, sysint index) const
{
	if(index <= content.GetBodyIndex())
	{
		return -1;
	}
	for(sysint parent = content.GetElement(index).iParent; parent >= 0; parent = content.GetElement(parent).iParent)
	{
		if(Exposed(content, parent))
		{
			return parent;
		}
	}
	return content.GetBodyIndex();
}

sysint CTritonAccessibility::Nearest (const CTritonTextContent& content, sysint index) const
{
	while(index >= 0)
	{
		if(Exposed(content, index))
		{
			return index;
		}
		index = content.GetElement(index).iParent;
	}
	return content.GetBodyIndex();
}

sysint CTritonAccessibility::Navigate (const CTritonTextContent& content, sysint index, NavigateDirection direction) const
{
	switch(direction)
	{
	case NavigateDirection_Parent:
		return Parent(content, index);
	case NavigateDirection_FirstChild:
	case NavigateDirection_LastChild:
	case NavigateDirection_NextSibling:
	case NavigateDirection_PreviousSibling:
		{
			bool child = NavigateDirection_FirstChild == direction || NavigateDirection_LastChild == direction;
			sysint parent = child ? index : Parent(content, index);
			if(parent < 0)
			{
				return -1;
			}
			sysint limit = content.GetElement(parent).iAfter;
			bool next = NavigateDirection_NextSibling == direction;
			sysint first = next ? content.GetElement(index).iAfter : parent + 1;
			if(NavigateDirection_PreviousSibling == direction)
			{
				limit = index;
			}
			sysint match = -1;
			for(sysint i = first; i < limit;)
			{
				if(Exposed(content, i))
				{
					match = i;
					if(next || NavigateDirection_FirstChild == direction)
					{
						break;
					}
					i = content.GetElement(i).iAfter;
				}
				else
				{
					i++;
				}
			}
			return match;
		}
	}
	return -1;
}

HRESULT CTritonAccessibility::Element (sysint index, CTritonAccessibleElement** result)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonAccessibleElement> created;
	*result = NULL;
	Check(Validate(NULL));
	CTritonDocument* document = Document();
	CTritonTextContent* content = document ? document->GetTextContent() : NULL;
	if(index < 0 || (content && index == content->GetBodyIndex()))
	{
		if(!m_root)
		{
			CheckIf(m_disconnecting, UIA_E_ELEMENTNOTAVAILABLE);
			m_root.Attach(__new CTritonAccessibleElement(this, 0, -1));
			CheckAlloc(m_root);
		}
		SetInterface(*result, static_cast<CTritonAccessibleElement*>(m_root));
	}
	else
	{
		CheckIf(m_disconnecting || !content || !Exposed(*content, index), UIA_E_ELEMENTNOTAVAILABLE);
		ULONG key = content->GetElement(index).editId;
		CTritonAccessibleElement* child;
		if(FAILED(m_children.Find(key, &child)))
		{
			created.Attach(__new CTritonAccessibleElement(this, key, index));
			CheckAlloc(created);
			Check(m_children.Add(key, created));
			child = created.Detach();
		}
		SetInterface(*result, child);
	}

Cleanup:
	return hr;
}

HRESULT CTritonAccessibility::Provider (sysint index, IRawElementProviderSimple** result)
{
	HRESULT hr;
	TStackRef<CTritonAccessibleElement> element;
	*result = NULL;
	Check(Element(index, &element));
	hr = element.QueryInterface(result);

Cleanup:
	return hr;
}

HRESULT CTritonAccessibility::ResolveProvider (IRawElementProviderSimple* provider, sysint& index)
{
	HRESULT hr;
	TStackRef<CTritonAccessibleElement> element;
	CTritonTextContent* content;
	CheckIf(!provider, E_INVALIDARG);
	Check(provider->QueryInterface(&element));
	CheckIf(static_cast<CTritonAccessibility*>(element->m_access) != this, E_INVALIDARG);
	hr = element->Resolve(&content, index);

Cleanup:
	return hr;
}

HRESULT CTritonAccessibility::TextRange (UINT first, UINT last, ITextRangeProvider** result)
{
	HRESULT hr;
	Check(Validate(NULL));
	CTritonDocument* document = Document();
	CheckIf(!document, UIA_E_ELEMENTNOTAVAILABLE);
	hr = CreateTritonAccessibleRange(this, document->GetSelection(), first, last, result);

Cleanup:
	return hr;
}

sysint CTritonAccessibility::Focused () const
{
	CTritonDocument* document = Document();
	if(!document || !m_control->HasViewFocus())
	{
		return -1;
	}
	const CTritonTextContent& content = *document->GetTextContent();
	sysint logical = document->FocusedDomElement();
	if(logical >= 0 && Exposed(content, logical))
	{
		return logical;
	}
	return content.GetBodyIndex();
}

HRESULT CTritonAccessibleElement::Resolve (CTritonTextContent** content, sysint& index) const
{
	HRESULT hr;
	*content = NULL;
	index = -1;
	Check(m_access->Validate(NULL));
	CheckIf((!IsRoot() || !m_access->IsHost()) && m_generation != m_access->m_generation, UIA_E_ELEMENTNOTAVAILABLE);
	CTritonDocument* document = m_access->Document();
	if(document)
	{
		*content = document->GetTextContent();
		index = (*content)->GetBodyIndex();
	}
	if(!IsRoot())
	{
		CheckIf(!*content, UIA_E_ELEMENTNOTAVAILABLE);
		sysint count = (*content)->GetElement(index).iAfter;
		if(m_index > index && m_index < count && (*content)->GetElement(m_index).editId == m_key)
		{
			index = m_index;
		}
		else
		{
			for(index++; index < count; index++)
			{
				if((*content)->GetElement(index).editId == m_key)
				{
					break;
				}
			}
		}
		CheckIf(index >= count || !m_access->Exposed(**content, index), UIA_E_ELEMENTNOTAVAILABLE);
		m_index = index;
	}

Cleanup:
	return hr;
}

bool CTritonAccessibleElement::IsLink (const CTritonTextContent* content, sysint index) const
{
	return content && index >= 0 && GUMBO_TAG_A == content->GetElement(index).tag && content->GetElement(index).bstrHref &&
		m_access->Document() && !m_access->Document()->IsDesignMode();
}

static HRESULT ElementText (const CTritonTextContent& content, sysint index, BSTR* result)
{
	UINT first;
	UINT last;
	content.TextBounds(index, first, last);
	return first < last ? GetTritonRangeText(content, first, last, result) : S_FALSE;
}

HRESULT CTritonAccessibility::Name (sysint index, BSTR* result)
{
	HRESULT hr = S_OK;
	*result = NULL;
	Check(Validate(NULL));
	CTritonDocument* document = Document();
	if(!document || index < 0 || index == document->GetTextContent()->GetBodyIndex())
	{
		if(document)
		{
			Check(document->GetTitle(result));
		}
		if(!SysStringLen(*result))
		{
			SysFreeString(*result);
			hr = AccessibleString(L"HTML document", result);
		}
		goto Cleanup;
	}
	{
		const CTritonTextContent& content = *document->GetTextContent();
		const TritonStyledElement& element = content.GetElement(index);
		CStackBSTR ids;
		CMemoryStream labels;
		Check(AccessibleAttributeText(element, "aria-labelledby", &ids));
		PCWSTR token = ids;
		while(token && *token)
		{
			while(*token && *token <= L' ')
			{
				token++;
			}
			PCWSTR end = token;
			while(*end > L' ')
			{
				end++;
			}
			if(end > token)
			{
				for(sysint i = 0; i < content.ElementCount(); i++)
				{
					BSTR id = content.GetElement(i).bstrId;
					if(SysStringLen(id) == static_cast<UINT>(end - token) &&
						CSTR_EQUAL == CompareStringOrdinal(id, static_cast<INT>(end - token), token, static_cast<INT>(end - token), FALSE))
					{
						CStackBSTR label;
						Check(ElementText(content, i, &label));
						if(label.Length())
						{
							ULONG written;
							if(labels.DataRemaining())
							{
								Check(labels.TWrite(L" ", 1, &written));
							}
							Check(labels.TWrite(static_cast<BSTR>(label), label.Length(), &written));
						}
						break;
					}
				}
			}
			token = end;
		}
		if(labels.DataRemaining())
		{
			*result = SysAllocStringLen(reinterpret_cast<PCWSTR>(labels.GetReadPtr()), labels.DataRemaining() / sizeof(WCHAR));
			CheckAlloc(*result);
			goto Cleanup;
		}
		Check(AccessibleAttributeText(element, "aria-label", result));
		if(*result)
		{
			goto Cleanup;
		}
		const TritonFormOption* choice = AccessibleOption(&content, index);
		if(choice)
		{
			hr = AccessibleString(choice->label, result);
			goto Cleanup;
		}
		if(element.iField >= 0 && content.Forms())
		{
			for(sysint i = content.GetBodyIndex() + 1; i < content.ElementCount(); i++)
			{
				const TritonStyledElement& label = content.GetElement(i);
				if(GUMBO_TAG_LABEL == label.tag && ((SysStringLen(label.bstrLabelFor) && element.bstrId &&
					0 == lstrcmpW(label.bstrLabelFor, element.bstrId)) ||
					(!label.bstrLabelFor && i < index && index < label.iAfter)))
				{
					Check(ElementText(content, i, result));
					if(*result)
					{
						goto Cleanup;
					}
				}
			}
			const TritonFormControl& field = content.Forms()->Control(element.iField);
			BSTR caption = field.IsSimple() && !field.IsChoice() ? field.ButtonCaption() : static_cast<BSTR>(field.caption);
			if(SysStringLen(caption))
			{
				hr = AccessibleString(caption, result);
				goto Cleanup;
			}
			Check(AccessibleAttributeText(element, "title", result));
			if(!*result && SysStringLen(field.name))
			{
				hr = AccessibleString(field.name, result);
			}
			goto Cleanup;
		}
		if(GUMBO_TAG_IMG == element.tag)
		{
			Check(AccessibleAttributeText(element, "alt", result));
		}
		TritonAccessibleRole role = AccessibleRole(content, index);
		if(!*result && ROLE_SYSTEM_PUSHBUTTON == role.msaa)
		{
			if(IsTritonDetails(element.node))
			{
				WCHAR label[64];
				const UINT length = LoadTritonDetailsLabel(label, ARRAYSIZE(label));
				*result = SysAllocStringLen(label, length);
				CheckAlloc(*result);
			}
			else
			{
				UINT first = 0, last = 0;
				content.TextBounds(index, first, last);
				const TArray<TritonTextBlock>& blocks = content.GetBlocks();
				for(sysint i = 0; i < blocks.Length(); ++i)
				{
					if(blocks[i].iElement == index && blocks[i].ichText == first)
					{
						first = min(last, first + blocks[i].markerLength);
						break;
					}
				}
				*result = SysAllocStringLen(content.GetText() ? content.GetText() + first : L"", last - first);
				CheckAlloc(*result);
			}
		}
		if(!*result && (ROLE_SYSTEM_STATICTEXT == role.msaa || ROLE_SYSTEM_LINK == role.msaa ||
			ROLE_SYSTEM_CELL == role.msaa || ROLE_SYSTEM_COLUMNHEADER == role.msaa || ROLE_SYSTEM_LISTITEM == role.msaa))
		{
			Check(ElementText(content, index, result));
		}
		if(!*result)
		{
			hr = AccessibleAttributeText(element, "title", result);
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonAccessibility::Bounds (sysint index, RECT& rect, bool& visible)
{
	HRESULT hr;
	RECT client;
	RECT clipped;
	TArray<RECT> boxes;
	SetRectEmpty(&rect);
	visible = false;
	Check(Validate(NULL));
	HWND hwnd = Window();
	CheckIf(!m_control->ViewClientRect(client), UIA_E_ELEMENTNOTAVAILABLE);
	CTritonDocument* document = Document();
	if(index < 0 || !document || index == document->GetTextContent()->GetBodyIndex())
	{
		rect = client;
	}
	else if(AccessibleOption(document->GetTextContent(), index))
	{
		OptionBounds(*document->GetTextContent(), index, rect);
	}
	else
	{
		Check(document->GetElementRects(index, false, boxes));
		FLOAT scale = m_control->m_renderer.CssToClientPixels(1.0f);
		FLOAT scrollX;
		FLOAT scrollY;
		m_control->m_renderer.ReadScroll(scrollX, scrollY);
		for(sysint i = 0; i < boxes.Length(); i++)
		{
			const RECT& clientBox = boxes[i];
			D2D1_RECT_F box = D2D1::RectF(static_cast<FLOAT>(clientBox.left), static_cast<FLOAT>(clientBox.top),
				static_cast<FLOAT>(clientBox.right), static_cast<FLOAT>(clientBox.bottom));
			m_control->m_renderer.Display().ClipToAncestors(index, box, scrollX, scrollY);
			if(box.left >= box.right || box.top >= box.bottom)
			{
				continue;
			}
			RECT pixels;
			SetRect(&pixels, static_cast<LONG>(floorf(box.left * scale)), static_cast<LONG>(floorf(box.top * scale)),
				static_cast<LONG>(ceilf(box.right * scale)), static_cast<LONG>(ceilf(box.bottom * scale)));
			UnionRect(&rect, &rect, &pixels);
		}
	}
	if(!IsHost())
	{
		D2D1_RECT_F screen;
		bool wasClipped;
		Check(m_control->ScreenViewRect(D2D1::RectF(static_cast<FLOAT>(rect.left), static_cast<FLOAT>(rect.top),
			static_cast<FLOAT>(rect.right), static_cast<FLOAT>(rect.bottom)), screen, wasClipped));
		visible = S_OK == hr && IsWindowVisible(hwnd);
		SetRect(&rect, static_cast<LONG>(floorf(screen.left)), static_cast<LONG>(floorf(screen.top)),
			static_cast<LONG>(ceilf(screen.right)), static_cast<LONG>(ceilf(screen.bottom)));
		hr = S_OK;
	}
	else
	{
		visible = IsWindowVisible(hwnd) && IntersectRect(&clipped, &rect, &client);
		if(!IsRectEmpty(&rect))
		{
			MapWindowPoints(hwnd, NULL, reinterpret_cast<POINT*>(&rect), 2);
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonAccessibility::ScreenHit (POINT point, CTritonAccessibleElement** result)
{
	HRESULT hr;
	TStackRef<CTritonControl> view;
	TStackRef<CTritonAccessibility> access;
	POINT rootPoint = point;
	*result = NULL;
	Check(Validate(NULL));
	view.Set(m_control);
	CTritonControl* root = m_control->FrameRoot();
	CheckIfGetLastError(!ScreenToClient(root->m_hwnd, &rootPoint));
	CTritonControl* hit = ExposedView(root->ViewAtPoint(rootPoint));
	CheckIfIgnore(!m_control->ContainsView(hit), S_FALSE);
	view.Set(hit);
	CheckIfIgnore(!view->ViewPoint(point), S_FALSE);
	Check(view->EnsureAccessibility());
	access.Set(view->m_accessibility);
	CTritonDocument* document = access->Document();
	sysint index = -1;
	if(document)
	{
		CTritonTextContent* content = document->GetTextContent();
		Check(view->PrepareDocumentLayout(content));
		if(S_OK == hr)
		{
			bool text;
			index = access->Nearest(*content, view->m_renderer.ElementAtPoint(content, point.x, point.y, &text));
		}
	}
	hr = access->Element(index, result);

Cleanup:
	return hr;
}

HRESULT CTritonAccessibility::TextPoint (POINT point, UINT& offset)
{
	HRESULT hr;
	Check(Validate(NULL));
	CTritonDocument* document = Document();
	CheckIf(!document, UIA_E_ELEMENTNOTAVAILABLE);
	CheckIf(!m_control->ViewPoint(point), UIA_E_INVALIDOPERATION);
	Check(m_control->PrepareDocumentLayout(document->GetTextContent()));
	hr = m_control->m_renderer.GetAccessibleTextPoint(m_control->m_hwnd, document->GetTextContent(), point, offset);

Cleanup:
	return hr;
}

HRESULT CTritonAccessibility::TextBoxes (UINT first, UINT last, TArray<TritonAccessibleTextBox>& boxes)
{
	HRESULT hr;
	Check(Validate(NULL));
	CTritonDocument* document = Document();
	CheckIf(!document, UIA_E_ELEMENTNOTAVAILABLE);
	Check(m_control->PrepareDocumentLayout(document->GetTextContent()));
	Check(m_control->m_renderer.GetAccessibleTextBoxes(m_control->m_hwnd, document->GetTextContent(), first, last, boxes));
	if(!IsHost())
	{
		hr = ProjectTextBoxes(boxes);
	}

Cleanup:
	return hr;
}

HRESULT CTritonAccessibility::ProjectTextBoxes (TArray<TritonAccessibleTextBox>& boxes)
{
	HRESULT hr = S_OK;
	for(sysint i = boxes.Length(); i > 0; i--)
	{
		TritonAccessibleTextBox& box = boxes[i - 1];
		D2D1_RECT_F screen;
		bool clipped;
		Check(m_control->ScreenViewRect(box.rect, screen, clipped));
		if(S_OK == hr)
		{
			box.rect = screen;
		}
		else
		{
			boxes.Remove(i - 1, NULL);
		}
	}
	hr = S_OK;

Cleanup:
	return hr;
}

HRESULT CTritonAccessibility::Lines (TArray<TritonLineBreak>& lines)
{
	HRESULT hr;
	Check(Validate(NULL));
	CTritonDocument* document = Document();
	CheckIf(!document, UIA_E_ELEMENTNOTAVAILABLE);
	Check(m_control->PrepareDocumentLayout(document->GetTextContent()));
	hr = m_control->m_renderer.GetAccessibleLines(m_control->m_hwnd, document->GetTextContent(), lines);

Cleanup:
	return hr;
}

HRESULT CTritonAccessibility::FormTextPoint (sysint index, POINT point, UINT& offset)
{
	HRESULT hr;
	bool trailing;
	Check(Validate(NULL));
	CTritonTextContent* content = Document()->GetTextContent();
	const TritonFormControl* form = AccessibleForm(content, index);
	CheckIf(!form || !form->IsText() || TritonFormControl::Password == form->kind, UIA_E_ELEMENTNOTAVAILABLE);
	CheckIf(!m_control->ViewPoint(point), UIA_E_INVALIDOPERATION);
	Check(m_control->PrepareDocumentLayout(content));
	Check(m_control->m_renderer.HitFormText(*form, content->GetElement(index).iField, point, offset, trailing, true));
	CheckIf(S_OK != hr, UIA_E_INVALIDOPERATION);

Cleanup:
	return hr;
}

HRESULT CTritonAccessibility::FormTextBoxes (sysint index, UINT first, UINT last, TArray<TritonAccessibleTextBox>& boxes)
{
	HRESULT hr;
	Check(Validate(NULL));
	CTritonTextContent* content = Document()->GetTextContent();
	const TritonFormControl* form = AccessibleForm(content, index);
	CheckIf(!form || !form->IsText() || TritonFormControl::Password == form->kind, UIA_E_ELEMENTNOTAVAILABLE);
	Check(m_control->PrepareDocumentLayout(content));
	Check(m_control->m_renderer.FormTextBoxes(m_control->m_hwnd, *form, content->GetElement(index).iField, first, last, boxes));
	if(!IsHost())
	{
		hr = ProjectTextBoxes(boxes);
	}

Cleanup:
	return hr;
}

HRESULT CTritonAccessibility::FormLines (sysint index, TArray<TritonLineBreak>& lines)
{
	HRESULT hr;
	Check(Validate(NULL));
	CTritonTextContent* content = Document()->GetTextContent();
	const TritonFormControl* form = AccessibleForm(content, index);
	CheckIf(!form || !form->IsText() || TritonFormControl::Password == form->kind, UIA_E_ELEMENTNOTAVAILABLE);
	Check(m_control->PrepareDocumentLayout(content));
	hr = m_control->m_renderer.ReadFormTextLines(content->GetElement(index).iField, SysStringLen(form->value), lines);

Cleanup:
	return hr;
}

HRESULT CTritonAccessibility::SelectFormText (sysint index, UINT first, UINT last)
{
	HRESULT hr;
	Check(Validate(NULL));
	CTritonTextContent* content = Document()->GetTextContent();
	const TritonFormControl* form = AccessibleForm(content, index);
	CheckIf(!form || !form->IsText() || TritonFormControl::Password == form->kind, UIA_E_ELEMENTNOTAVAILABLE);
	CheckIf(form->fDisabled, UIA_E_ELEMENTNOTENABLED);
	hr = content->Forms()->SetSelection(content->GetElement(index).iField, first, last);

Cleanup:
	return hr;
}

HRESULT CTritonAccessibility::RevealFormText (sysint index, UINT offset)
{
	HRESULT hr;
	Check(Validate(NULL));
	CTritonTextContent* content = Document()->GetTextContent();
	const TritonFormControl* form = AccessibleForm(content, index);
	CheckIf(!form || !form->IsText() || TritonFormControl::Password == form->kind, UIA_E_ELEMENTNOTAVAILABLE);
	Check(m_control->PrepareDocumentLayout(content));
	const sysint field = content->GetElement(index).iField;
	m_control->m_renderer.RevealFormControl(m_control->m_hwnd, field);
	m_control->m_renderer.RevealFormText(content->Forms()->Control(field), field, true, offset);
	m_control->InvalidatePresentation();

Cleanup:
	return hr;
}

HRESULT CTritonAccessibility::Focus (sysint index)
{
	HRESULT hr;
	TStackRef<CTritonControl> control;
	TStackRef<CTritonDocument> document;
	ULONG key = 0;
	Check(Validate(NULL));

	control.Set(m_control);
	document.Set(Document());
	HWND hwnd = Window();
	ULONG generation = m_generation;

	if(document && index >= 0)
	{
		CTritonTextContent& content = *document->GetTextContent();
		if(index != content.GetBodyIndex())
		{
			const TritonStyledElement& element = content.GetElement(index);
			if(AccessibleForm(&content, index))
			{
				CheckIf(!document->CanFocusDomElement(index, false), UIA_E_ELEMENTNOTENABLED);
				control->FocusFormControl(element.iField, TritonEventAccessibility);
				hr = S_OK;
				goto Cleanup;
			}
			CheckIf(document->IsDesignMode() || (!document->IsDisclosureLabel(index) &&
				(GUMBO_TAG_A != element.tag || !element.bstrHref)), UIA_E_INVALIDOPERATION);
			UINT first;
			UINT last;
			content.TextBounds(index, first, last);
			key = element.editId;
			if(control->m_fFrameScrolling)
			{
				Check(document->ScrollToRange(first, false, true));
			}
			CheckIf(document != Document() || hwnd != Window() || &content != document->GetTextContent(), UIA_E_ELEMENTNOTAVAILABLE);
		}
	}
	CheckIf(!control->FocusView(), UIA_E_INVALIDOPERATION);
	CheckIf(hwnd != Window() || generation != m_generation, UIA_E_ELEMENTNOTAVAILABLE);
	if(document)
	{
		hr = document->FocusDomElement(document->FindDomIdentity(key), TritonEventAccessibility);
	}
	control->NotifyAccessibility(TritonAccessibleFocus);

Cleanup:
	return hr;
}

bool CTritonAccessibility::PickerState (const CTritonTextContent* content, sysint index, bool& open) const
{
	const TritonFormControl* form = AccessibleForm(content, index);
	if(!form || (TritonFormControl::Date != form->kind && (TritonFormControl::Select != form->kind || form->IsListBox())))
	{
		return false;
	}
	open = m_control && m_control->m_picker.identity == content->GetElement(index).editId &&
		m_control->m_pickerLoad == m_control->m_nDocumentLoad;
	return true;
}

PCWSTR CTritonAccessibility::PickerValue (const TritonFormControl& field, UINT& length) const
{
	BSTR value = field.value;
	if(TritonFormControl::Select == field.kind)
	{
		const sysint selected = field.SelectedOption();
		value = selected < 0 ? NULL : static_cast<BSTR>(field.choices[selected]->label);
	}
	length = SysStringLen(value);
	if(TritonFormControl::File == field.kind)
	{
		return field.FileDisplayName(length);
	}
	return value;
}

bool CTritonAccessibility::OptionBounds (const CTritonTextContent& content, sysint index, RECT& rect)
{
	const TritonStyledElement& entry = content.GetElement(index);
	const TritonFormControl& field = content.Forms()->Control(entry.iField);
	const sysint row = field.RowForOption(entry.iOption);
	const FLOAT rowHeight = TritonChoiceRowHeight(content.GetElement(field.element).style);
	D2D1_RECT_F box = {};
	bool visible = false;
	if(field.IsListBox())
	{
		const sysint count = TritonVisibleChoiceRows(m_control->m_renderer.FormBoxHeight(entry.iField), rowHeight);
		visible = m_control->m_renderer.ChoiceRowRect(entry.iField, row - field.FirstChoiceRow(count), rowHeight, box);
	}
	else
	{
		TritonPickerView view;
		if(m_control->ReadFormPicker(view) && entry.iField == view.field && row >= view.first && row < view.first + view.visible)
		{
			const FLOAT top = view.rect.top + (row - view.first) * rowHeight;
			const FLOAT scale = m_control->m_renderer.CssToClientPixels(1.0f);
			box = D2D1::RectF(view.rect.left * scale, top * scale, view.rect.right * scale, (top + rowHeight) * scale);
			visible = true;
		}
	}
	if(visible)
	{
		SetRect(&rect, static_cast<LONG>(floorf(box.left)), static_cast<LONG>(floorf(box.top)),
			static_cast<LONG>(ceilf(box.right)), static_cast<LONG>(ceilf(box.bottom)));
	}
	return visible;
}

HRESULT CTritonAccessibility::SelectOption (sysint index, bool selected, bool add)
{
	HRESULT hr;
	TStackRef<CTritonControl> control;
	TStackRef<CTritonDocument> document;
	TStackRef<CTritonTextContent> content;
	Check(Validate(NULL));
	document.Set(Document());
	CheckIf(!document || document->IsDesignMode(), UIA_E_INVALIDOPERATION);
	control.Set(m_control);
	content.Set(document->GetTextContent());
	const TritonFormOption* option = AccessibleOption(content, index);
	CheckIf(!option, UIA_E_INVALIDOPERATION);
	const TritonStyledElement& element = content->GetElement(index);
	const TritonFormControl& field = content->Forms()->Control(element.iField);
	CheckIf(field.fDisabled || option->fDisabled, UIA_E_ELEMENTNOTENABLED);
	if(add && option->fSelected == selected)
	{
		goto Cleanup;
	}
	CheckIf(!selected && !field.fMultiple && (field.fRequired || !field.IsListBox()), UIA_E_INVALIDOPERATION);
	if(!selected && !field.fMultiple)
	{
		hr = content->Forms()->SetOptionSelected(element.iField, element.iOption, false);
	}
	else
	{
		control->CommitFormChoice(element.iField, element.iOption, TritonEventAccessibility, false, add, false);
	}

Cleanup:
	return hr;
}

HRESULT CTritonAccessibility::Activate (sysint index)
{
	HRESULT hr;
	TStackRef<CTritonControl> control;
	Check(Validate(NULL));
	CTritonDocument* document = Document();
	CheckIf(!document || document->IsDesignMode() || index <= document->GetTextContent()->GetBodyIndex(), UIA_E_INVALIDOPERATION);
	if(document->IsDisclosureLabel(index))
	{
		hr = document->ActivateDisclosure(index, TritonEventAccessibility);
		goto Cleanup;
	}
	if(AccessibleForm(document->GetTextContent(), index))
	{
		CheckIf(!document->CanFocusDomElement(index, false), UIA_E_ELEMENTNOTENABLED);
		const TritonFormControl* form = AccessibleForm(document->GetTextContent(), index);
		if(form->IsText())
		{
			hr = Focus(index);
		}
		else if(form->IsPicker())
		{
			TStackRef<CTritonDocument> active(document);
			const ULONG identity = document->GetTextContent()->GetElement(index).editId;
			Check(Focus(index));
			CheckIf(document != Document() || document->FindDomIdentity(identity) < 0, UIA_E_ELEMENTNOTAVAILABLE);
			hr = document->ActivateWindowlessForm(document->FindDomIdentity(identity), TritonEventAccessibility);
		}
		else
		{
			hr = document->ActivateWindowlessForm(index, TritonEventAccessibility);
		}
		goto Cleanup;
	}
	const TritonStyledElement& element = document->GetTextContent()->GetElement(index);
	CheckIf(GUMBO_TAG_A != element.tag || !element.bstrHref, UIA_E_INVALIDOPERATION);
	control.Set(m_control);
	hr = control->FollowLink(index);
	if(E_ABORT == hr)
	{
		hr = S_OK;
	}

Cleanup:
	return hr;
}

bool CTritonAccessibility::ActivateFocusedLink ()
{
	TStackRef<CTritonAccessibility> self(this);
	CTritonDocument* document = Document();
	sysint index = document ? document->FocusedDomElement() : -1;
	if(index < 0 || !document->GetTextContent()->GetElement(index).bstrHref)
	{
		return false;
	}
	Activate(index);
	return true;
}

VOID CTritonAccessibility::ClearLinkFocus ()
{
	CTritonDocument* document = Document();
	sysint index = document ? document->FocusedDomElement() : -1;
	if(index >= 0 && document->GetTextContent()->GetElement(index).bstrHref)
	{
		document->FocusDomElement(-1, TritonEventNative);
	}
}

VOID CTritonAccessibility::RaiseDisclosureState (sysint label, bool before, bool after)
{
	TStackRef<IRawElementProviderSimple> provider;
	if(before != after && Window() && UiaClientsAreListening() && SUCCEEDED(Provider(label, &provider)))
	{
		VARIANT oldValue = {VT_I4};
		VARIANT newValue = {VT_I4};
		oldValue.lVal = before ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed;
		newValue.lVal = after ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed;
		UiaRaiseAutomationPropertyChangedEvent(provider, UIA_ExpandCollapseExpandCollapseStatePropertyId, oldValue, newValue);
	}
}

LRESULT CTritonAccessibility::GetObject (WPARAM wParam, LPARAM lParam)
{
	TStackRef<CTritonAccessibleElement> root;
	if(FAILED(Element(-1, &root)))
	{
		return 0;
	}
	if(OBJID_CLIENT == static_cast<LONG>(lParam))
	{
		return LresultFromObject(IID_IAccessible, wParam, static_cast<IAccessible*>(root));
	}
	return UiaReturnRawElementProvider(Window(), wParam, lParam, root);
}

VOID CTritonAccessibility::RaiseEvents (UINT events)
{
	HWND hwnd = Window();
	ULONG generation = m_generation;
	if(!hwnd)
	{
		return;
	}
	if((events & (TritonAccessibleReload | TritonAccessibleText | TritonAccessibleDisclosure)) && IsWinEventHookInstalled(EVENT_OBJECT_REORDER))
	{
		NotifyWinEvent(EVENT_OBJECT_REORDER, hwnd, OBJID_CLIENT, CHILDID_SELF);
	}
	if(Window() && generation == m_generation && (events & (TritonAccessibleDisclosure | TritonAccessibleFormState)) &&
		IsWinEventHookInstalled(EVENT_OBJECT_STATECHANGE))
	{
		NotifyWinEvent(EVENT_OBJECT_STATECHANGE, hwnd, OBJID_CLIENT, CHILDID_SELF);
	}
	if(Window() && generation == m_generation && (events & (TritonAccessibleText | TritonAccessibleFormValue)) &&
		IsWinEventHookInstalled(EVENT_OBJECT_VALUECHANGE))
	{
		NotifyWinEvent(EVENT_OBJECT_VALUECHANGE, hwnd, OBJID_CLIENT, CHILDID_SELF);
	}
	if(Window() && generation == m_generation && (events & TritonAccessibleSelection) && IsWinEventHookInstalled(EVENT_OBJECT_TEXTSELECTIONCHANGED))
	{
		NotifyWinEvent(EVENT_OBJECT_TEXTSELECTIONCHANGED, hwnd, OBJID_CLIENT, CHILDID_SELF);
	}
	if(Window() && generation == m_generation && (events & TritonAccessibleFocus) && Focused() >= 0 && IsWinEventHookInstalled(EVENT_OBJECT_FOCUS))
	{
		NotifyWinEvent(EVENT_OBJECT_FOCUS, hwnd, OBJID_CLIENT, CHILDID_SELF);
	}
	if(Window() && UiaClientsAreListening() && generation == m_generation)
	{
		TStackRef<IRawElementProviderSimple> root;
		if(SUCCEEDED(Provider(-1, &root)))
		{
			if(events & (TritonAccessibleReload | TritonAccessibleText))
			{
				UiaRaiseStructureChangedEvent(root, StructureChangeType_ChildrenInvalidated, NULL, 0);
				if(Window() && generation == m_generation)
				{
					UiaRaiseAutomationEvent(root, UIA_Text_TextChangedEventId);
				}
			}
			else if(events & TritonAccessibleDisclosure)
			{
				UiaRaiseStructureChangedEvent(root, StructureChangeType_ChildrenInvalidated, NULL, 0);
			}
			if(Window() && generation == m_generation && (events & TritonAccessibleSelection))
			{
				UiaRaiseAutomationEvent(root, UIA_Text_TextSelectionChangedEventId);
			}
			if(Window() && generation == m_generation && (events & TritonAccessibleFocus))
			{
				TStackRef<IRawElementProviderSimple> focus;
				sysint index = Focused();
				if(index >= 0 && SUCCEEDED(Provider(index, &focus)))
				{
					UiaRaiseAutomationEvent(focus, UIA_AutomationFocusChangedEventId);
				}
			}
		}
	}
}

HRESULT CTritonControl::EnsureAccessibility ()
{
	HRESULT hr = S_OK;
	CheckIf(!PresentationWindow() || m_accessibilityClosing, OLE_E_NOT_INPLACEACTIVE);
	if(!m_accessibility)
	{
		m_accessibility.Attach(__new CTritonAccessibility(this));
		CheckAlloc(m_accessibility);
	}

Cleanup:
	return hr;
}

VOID CTritonControl::NotifyAccessibility (UINT events)
{
	if(PresentationWindow() && !m_accessibilityClosing && !m_fFrameStaged)
	{
		const bool reload = 0 != (events & TritonAccessibleReload);
		if(reload && m_accessibility)
		{
			m_accessibility->ResetDocument();
		}
		const bool scheduled = IsFrameContext() ?
			SUCCEEDED(QueueFrameWork(TRITON_ACCESSIBILITY_WORK, m_nDocumentLoad, 0)) :
			(m_accessibilityEvents || PostMessageW(m_hwnd, WM_TRITON_ACCESSIBILITY, 0, 0));
		if(scheduled)
		{
			m_accessibilityEvents = (reload ? 0 : m_accessibilityEvents) | events;
		}
	}
}

VOID CTritonControl::DeliverAccessibility ()
{
	const UINT events = m_accessibilityEvents;
	m_accessibilityEvents = 0;
	if(events && SUCCEEDED(EnsureAccessibility()))
	{
		TStackRef<CTritonAccessibility> access(m_accessibility);
		access->RaiseEvents(events);
	}
}

VOID CTritonControl::CloseAccessibility ()
{
	m_accessibilityClosing = true;
	m_accessibilityEvents = 0;
	if(IsFrameContext())
	{
		StopDocumentTimer(TRITON_ACCESSIBILITY_WORK);
	}
	if(m_accessibility)
	{
		HWND window = m_hwnd;
		TStackRef<CTritonAccessibility> access;
		access.Attach(m_accessibility.Detach());
		access->Detach();
		if(window && m_hwnd == window)
		{
			UiaReturnRawElementProvider(window, 0, 0, NULL);
		}
	}
}


HRESULT TritonAccessibleArray (const TArray<IUnknown*>& entries, SAFEARRAY** result)
{
	HRESULT hr = S_OK;
	SAFEARRAY* values = NULL;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	values = SafeArrayCreateVector(VT_UNKNOWN, 0, static_cast<ULONG>(entries.Length()));
	CheckAlloc(values);
	for(LONG i = 0; i < entries.Length(); i++)
	{
		Check(SafeArrayPutElement(values, &i, entries[i]));
	}
	*result = values;
	values = NULL;

Cleanup:
	if(values)
	{
		SafeArrayDestroy(values);
	}
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_ProviderOptions (ProviderOptions* result)
{
	if(!result)
	{
		return E_POINTER;
	}
	*result = c_tritonProviderOptions;
	return S_OK;
}

IFACEMETHODIMP CTritonAccessibleElement::GetPatternProvider (PATTERNID id, IUnknown** result)
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	bool open;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(Resolve(&content, index));
	const TritonFormControl* form = AccessibleForm(content, index);
	if(UIA_TextPatternId == id && content && (IsRoot() ||
		(form && form->IsText() && TritonFormControl::Password != form->kind)))
	{
		SetInterface(*result, static_cast<IUnknown*>(static_cast<ITextProvider*>(this)));
	}
	else if(UIA_InvokePatternId == id && (IsLink(content, index) || (form && ((form->IsSimple() && !form->IsChoice()) || TritonFormControl::File == form->kind))))
	{
		SetInterface(*result, static_cast<IUnknown*>(static_cast<IInvokeProvider*>(this)));
	}
	else if(UIA_ExpandCollapsePatternId == id && (DisclosureState(content, index, open) || m_access->PickerState(content, index, open)))
	{
		SetInterface(*result, static_cast<IUnknown*>(static_cast<IExpandCollapseProvider*>(this)));
	}
	else if(UIA_TogglePatternId == id && form && TritonFormControl::Checkbox == form->kind)
	{
		SetInterface(*result, static_cast<IUnknown*>(static_cast<IToggleProvider*>(this)));
	}
	else if(UIA_SelectionItemPatternId == id && ((form && TritonFormControl::Radio == form->kind) || AccessibleOption(content, index)))
	{
		SetInterface(*result, static_cast<IUnknown*>(static_cast<ISelectionItemProvider*>(this)));
	}
	else if(UIA_SelectionPatternId == id && form && TritonFormControl::Select == form->kind)
	{
		SetInterface(*result, static_cast<IUnknown*>(static_cast<ISelectionProvider*>(this)));
	}
	else if(UIA_ValuePatternId == id && form && (form->IsText() || form->IsPicker()))
	{
		SetInterface(*result, static_cast<IUnknown*>(static_cast<IValueProvider*>(this)));
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::GetPropertyValue (PROPERTYID id, VARIANT* result)
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	BOOL value = FALSE;
	bool disclosureOpen = false;
	CheckIf(!result, E_POINTER);
	VariantInit(result);
	Check(Resolve(&content, index));
	const TritonFormControl* form = AccessibleForm(content, index);
	const TritonFormOption* option = AccessibleOption(content, index);
	switch(id)
	{
	case UIA_NamePropertyId:
		Check(m_access->Name(index, &result->bstrVal));
		if(result->bstrVal)
		{
			result->vt = VT_BSTR;
		}
		hr = S_OK;
		goto Cleanup;
	case UIA_AutomationIdPropertyId:
	case UIA_HelpTextPropertyId:
		if(!IsRoot())
		{
			const TritonStyledElement& element = content->GetElement(index);
			if(UIA_AutomationIdPropertyId == id && element.bstrId)
			{
				Check(AccessibleString(element.bstrId, &result->bstrVal));
			}
			else if(UIA_HelpTextPropertyId == id)
			{
				if(IsTritonDialog(element.node))
				{
					Check(AccessibleAttributeText(element, "aria-description", &result->bstrVal));
				}
				if(!result->bstrVal)
				{
					Check(AccessibleAttributeText(element, "title", &result->bstrVal));
				}
			}
			if(result->bstrVal)
			{
				result->vt = VT_BSTR;
			}
		}
		hr = S_OK;
		goto Cleanup;
	case UIA_FrameworkIdPropertyId:
		Check(AccessibleString(L"Triton", &result->bstrVal));
		result->vt = VT_BSTR;
		goto Cleanup;
	case UIA_ControlTypePropertyId:
		result->vt = VT_I4;
		result->lVal = IsRoot() ? UIA_DocumentControlTypeId : AccessibleRole(*content, index).uia;
		goto Cleanup;
	case UIA_ToggleToggleStatePropertyId:
		if(form && TritonFormControl::Checkbox == form->kind)
		{
			result->vt = VT_I4;
			result->lVal = form->fIndeterminate ? ToggleState_Indeterminate : form->fChecked ? ToggleState_On : ToggleState_Off;
		}
		goto Cleanup;
	case UIA_SelectionItemIsSelectedPropertyId:
		if(!option && (!form || TritonFormControl::Radio != form->kind))
		{
			goto Cleanup;
		}
		value = option ? option->fSelected : form->fChecked;
		break;
	case UIA_ExpandCollapseExpandCollapseStatePropertyId:
		if(DisclosureState(content, index, disclosureOpen) || m_access->PickerState(content, index, disclosureOpen))
		{
			result->vt = VT_I4;
			result->lVal = disclosureOpen ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed;
		}
		goto Cleanup;
	case UIA_HeadingLevelPropertyId:
		if(!IsRoot())
		{
			UINT tag = content->GetElement(index).tag;
			if(tag >= GUMBO_TAG_H1 && tag <= GUMBO_TAG_H6)
			{
				result->vt = VT_I4;
				result->lVal = HeadingLevel_None + 1 + tag - GUMBO_TAG_H1;
			}
		}
		goto Cleanup;
	case UIA_IsContentElementPropertyId:
	case UIA_IsControlElementPropertyId:
		value = TRUE;
		break;
	case UIA_IsEnabledPropertyId:
		value = option ? (!option->fDisabled && !content->Forms()->Control(content->GetElement(index).iField).fDisabled) :
			(!form || !form->fDisabled);
		break;
	case UIA_IsPasswordPropertyId:
		value = form && TritonFormControl::Password == form->kind;
		break;
	case UIA_IsKeyboardFocusablePropertyId:
		value = IsRoot() || IsLink(content, index) || DisclosureState(content, index, disclosureOpen) ||
			(form && form->CanFocus() && !m_access->Document()->IsDesignMode());
		break;
	case UIA_HasKeyboardFocusPropertyId:
		value = index >= 0 && m_access->Focused() == index;
		break;
	case UIA_IsOffscreenPropertyId:
		{
			RECT bounds;
			bool visible;
			Check(m_access->Bounds(index, bounds, visible));
			value = !visible;
		}
		break;
	default:
		goto Cleanup;
	}
	result->vt = VT_BOOL;
	result->boolVal = value ? VARIANT_TRUE : VARIANT_FALSE;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_HostRawElementProvider (IRawElementProviderSimple** result)
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(Resolve(&content, index));
	if(IsRoot() && m_access->IsHost())
	{
		hr = UiaHostProviderFromHwnd(m_access->Window(), result);
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::Navigate (NavigateDirection direction, IRawElementProviderFragment** result)
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	TStackRef<CTritonAccessibleElement> element;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(Resolve(&content, index));
	CheckIf(direction < NavigateDirection_Parent || direction > NavigateDirection_LastChild, E_INVALIDARG);
	if(content)
	{
		Check(m_access->RelatedElement(index, direction, &element));
		if(element)
		{
			hr = element.QueryInterface(result);
		}
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::GetRuntimeId (SAFEARRAY** result)
{
	HRESULT hr;
	SAFEARRAY* values = NULL;
	CTritonTextContent* content;
	sysint index;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	if(m_access->m_disconnecting)
	{
		Check(m_access->Validate(NULL));
	}
	else
	{
		Check(Resolve(&content, index));
	}
	CheckIfIgnore(IsRoot() && m_access->IsHost(), S_OK);
	LONG identifiers[] = {UiaAppendRuntimeId, static_cast<LONG>(m_generation), static_cast<LONG>(m_key),
		static_cast<LONG>(m_access->m_scope)};
	const LONG count = m_access->IsHost() ? 3 : ARRAYSIZE(identifiers);
	values = SafeArrayCreateVector(VT_I4, 0, count);
	CheckAlloc(values);
	for(LONG i = 0; i < count; i++)
	{
		Check(SafeArrayPutElement(values, &i, &identifiers[i]));
	}
	*result = values;
	values = NULL;

Cleanup:
	if(values)
	{
		SafeArrayDestroy(values);
	}
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_BoundingRectangle (UiaRect* result)
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	RECT rect;
	bool visible;
	CheckIf(!result, E_POINTER);
	ZeroMemory(result, sizeof(*result));
	Check(Resolve(&content, index));
	Check(m_access->Bounds(index, rect, visible));
	result->left = rect.left;
	result->top = rect.top;
	result->width = rect.right - rect.left;
	result->height = rect.bottom - rect.top;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::GetEmbeddedFragmentRoots (SAFEARRAY** result)
{
	CTritonTextContent* content;
	sysint index;
	if(!result)
	{
		return E_POINTER;
	}
	*result = NULL;
	return Resolve(&content, index);
}

IFACEMETHODIMP CTritonAccessibleElement::SetFocus ()
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	Check(Resolve(&content, index));
	hr = m_access->Focus(index);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_FragmentRoot (IRawElementProviderFragmentRoot** result)
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	TStackRef<CTritonAccessibleElement> root;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	if(!m_access->m_disconnecting)
	{
		Check(Resolve(&content, index));
	}
	Check(m_access->HostRoot(&root));
	hr = root.QueryInterface(result);

Cleanup:
	return hr;
}

static bool ScreenCoordinates (double x, double y, POINT& point)
{
	if(!(x >= LONG_MIN && x <= LONG_MAX && y >= LONG_MIN && y <= LONG_MAX))
	{
		return false;
	}
	point.x = static_cast<LONG>(x);
	point.y = static_cast<LONG>(y);
	return true;
}

IFACEMETHODIMP CTritonAccessibleElement::ElementProviderFromPoint (double x, double y, IRawElementProviderFragment** result)
{
	HRESULT hr;
	POINT point;
	TStackRef<CTritonAccessibleElement> element;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(!ScreenCoordinates(x, y, point), E_INVALIDARG);
	Check(m_access->ScreenHit(point, &element));
	if(S_OK == hr && element)
	{
		hr = element.QueryInterface(result);
	}
	else
	{
		hr = S_OK;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::GetFocus (IRawElementProviderFragment** result)
{
	HRESULT hr;
	TStackRef<CTritonAccessibleElement> element;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(m_access->FocusedElement(&element));
	if(element)
	{
		hr = element.QueryInterface(result);
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::Invoke ()
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	Check(Resolve(&content, index));
	hr = m_access->Activate(index);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_ToggleState (ToggleState* result)
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	CheckIf(!result, E_POINTER);
	Check(Resolve(&content, index));
	const TritonFormControl* form = AccessibleForm(content, index);
	CheckIf(!form || TritonFormControl::Checkbox != form->kind, UIA_E_INVALIDOPERATION);
	*result = form->fIndeterminate ? ToggleState_Indeterminate : form->fChecked ? ToggleState_On : ToggleState_Off;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::Toggle ()
{
	HRESULT hr;
	ToggleState state;
	Check(get_ToggleState(&state));
	hr = Invoke();

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_IsSelected (BOOL* result)
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	CheckIf(!result, E_POINTER);
	Check(Resolve(&content, index));
	const TritonFormControl* form = AccessibleForm(content, index);
	const TritonFormOption* option = AccessibleOption(content, index);
	CheckIf(!option && (!form || TritonFormControl::Radio != form->kind), UIA_E_INVALIDOPERATION);
	*result = option ? option->fSelected : form->fChecked;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::Select ()
{
	HRESULT hr;
	BOOL selected;
	CTritonTextContent* content;
	sysint index;
	Check(Resolve(&content, index));
	if(AccessibleOption(content, index))
	{
		hr = m_access->SelectOption(index, true, false);
	}
	else
	{
		Check(get_IsSelected(&selected));
		hr = selected ? S_OK : Invoke();
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::AddToSelection ()
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	Check(Resolve(&content, index));
	hr = AccessibleOption(content, index) ? m_access->SelectOption(index, true, true) : Select();

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::RemoveFromSelection ()
{
	HRESULT hr;
	BOOL selected;
	CTritonTextContent* content;
	sysint index;
	Check(Resolve(&content, index));
	if(AccessibleOption(content, index))
	{
		hr = m_access->SelectOption(index, false, true);
	}
	else
	{
		Check(get_IsSelected(&selected));
		hr = selected ? UIA_E_INVALIDOPERATION : S_OK;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_SelectionContainer (IRawElementProviderSimple** result)
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(Resolve(&content, index));
	const TritonFormControl* form = AccessibleForm(content, index);
	if(AccessibleOption(content, index))
	{
		hr = m_access->Provider(content->Forms()->Control(content->GetElement(index).iField).element, result);
	}
	else
	{
		CheckIf(!form || TritonFormControl::Radio != form->kind, UIA_E_INVALIDOPERATION);
		hr = m_access->Provider(form->form >= 0 ? content->Forms()->Form(form->form).element : content->GetBodyIndex(), result);
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_CanSelectMultiple (BOOL* result)
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	CheckIf(!result, E_POINTER);
	Check(Resolve(&content, index));
	const TritonFormControl* form = AccessibleForm(content, index);
	CheckIf(!form || TritonFormControl::Select != form->kind, UIA_E_INVALIDOPERATION);
	*result = form->fMultiple;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_IsSelectionRequired (BOOL* result)
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	CheckIf(!result, E_POINTER);
	Check(Resolve(&content, index));
	const TritonFormControl* form = AccessibleForm(content, index);
	CheckIf(!form || TritonFormControl::Select != form->kind, UIA_E_INVALIDOPERATION);
	*result = form->fRequired || !form->IsListBox();

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_Value (BSTR* result)
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(Resolve(&content, index));
	const TritonFormControl* form = AccessibleForm(content, index);
	CheckIf(!form || (!form->IsText() && !form->IsPicker()), UIA_E_INVALIDOPERATION);
	CheckIf(TritonFormControl::Password == form->kind, E_ACCESSDENIED);
	UINT length;
	PCWSTR value = m_access->PickerValue(*form, length);
	*result = SysAllocStringLen(value, length);
	CheckAlloc(*result);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_IsReadOnly (BOOL* result)
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	CheckIf(!result, E_POINTER);
	Check(Resolve(&content, index));
	const TritonFormControl* form = AccessibleForm(content, index);
	CheckIf(!form || (!form->IsText() && !form->IsPicker()), UIA_E_INVALIDOPERATION);
	*result = form->IsPicker() || form->fReadOnly || form->fDisabled || m_access->Document()->IsDesignMode();

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::SetValue (LPCWSTR value)
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	CStackBSTR converted;
	CheckIf(!value, E_INVALIDARG);
	Check(Resolve(&content, index));
	const TritonFormControl* form = AccessibleForm(content, index);
	CheckIf(!form || !form->IsText() || form->fReadOnly || m_access->Document()->IsDesignMode(), UIA_E_INVALIDOPERATION);
	CheckIf(form->fDisabled, UIA_E_ELEMENTNOTENABLED);
	converted.Attach(SysAllocString(value));
	CheckAlloc(converted);
	hr = content->Forms()->SetValue(content->GetElement(index).iField, converted);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_ExpandCollapseState (ExpandCollapseState* result)
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	bool open;
	CheckIf(!result, E_POINTER);
	Check(Resolve(&content, index));
	CheckIf(!DisclosureState(content, index, open) && !m_access->PickerState(content, index, open), UIA_E_INVALIDOPERATION);
	*result = open ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::Expand ()
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	bool open;
	Check(Resolve(&content, index));
	CheckIf(!DisclosureState(content, index, open) && !m_access->PickerState(content, index, open), UIA_E_INVALIDOPERATION);
	hr = open ? S_OK : m_access->Activate(index);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::Collapse ()
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	bool open;
	Check(Resolve(&content, index));
	CheckIf(!DisclosureState(content, index, open) && !m_access->PickerState(content, index, open), UIA_E_INVALIDOPERATION);
	hr = open ? m_access->Activate(index) : S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_DocumentRange (ITextRangeProvider** result)
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(Resolve(&content, index));
	CheckIf(!content, UIA_E_ELEMENTNOTAVAILABLE);
	if(IsRoot())
	{
		TritonBoundaryRange range;
		if(content->Document() && content->Document()->ModalSelectionBounds(range))
		{
			hr = m_access->TextRange(content->TextAtBoundary(range.first), content->TextAtBoundary(range.last), result);
		}
		else
		{
			hr = m_access->TextRange(0, content->GetTextLength(), result);
		}
	}
	else
	{
		const TritonFormControl* field = AccessibleForm(content, index);
		CheckIf(!field || !field->IsText() || TritonFormControl::Password == field->kind, UIA_E_INVALIDOPERATION);
		hr = CreateTritonAccessibleRange(m_access, m_access->Document()->GetSelection(), 0, SysStringLen(field->value),
			result, content->GetElement(index).editId);
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_SupportedTextSelection (SupportedTextSelection* result)
{
	if(!result)
	{
		return E_POINTER;
	}
	*result = SupportedTextSelection_Single;
	return m_access->Validate(NULL);
}

IFACEMETHODIMP CTritonAccessibleElement::GetSelection (SAFEARRAY** result)
{
	HRESULT hr;
	TArray<IUnknown*> ranges;
	TStackRef<ITextRangeProvider> range;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CTritonTextContent* content;
	sysint index;
	Check(Resolve(&content, index));
	CTritonDocument* document = m_access->Document();
	CheckIf(!document, UIA_E_ELEMENTNOTAVAILABLE);
	CTritonSelection* selection = document->GetSelection();
	if(!IsRoot())
	{
		const TritonFormControl* field = AccessibleForm(content, index);
		if(field && TritonFormControl::Select == field->kind)
		{
			TArray<IUnknown*> chosen;
			for(sysint i = 0; SUCCEEDED(hr) && i < field->choices.Length(); ++i)
			{
				const TritonFormOption& option = *field->choices[i];
				if(option.fSelected && option.element >= 0 && m_access->Exposed(*content, option.element))
				{
					TStackRef<IRawElementProviderSimple> provider;
					hr = m_access->Provider(option.element, &provider);
					if(SUCCEEDED(hr))
					{
						hr = chosen.Append(static_cast<IRawElementProviderSimple*>(provider));
						if(SUCCEEDED(hr))
						{
							provider.Detach();
						}
					}
				}
			}
			if(SUCCEEDED(hr))
			{
				hr = TritonAccessibleArray(chosen, result);
			}
			for(sysint j = 0; j < chosen.Length(); ++j)
			{
				chosen[j]->Release();
			}
			goto Cleanup;
		}
		CheckIf(!field || !field->IsText() || TritonFormControl::Password == field->kind, UIA_E_INVALIDOPERATION);
		Check(CreateTritonAccessibleRange(m_access, selection, field->selectionStart, field->selectionEnd, &range,
			content->GetElement(index).editId));
		Check(ranges.Append(static_cast<ITextRangeProvider*>(range)));
	}
	else if(!selection->HasControls() && (selection->HasRange() || m_access->Focused() >= 0))
	{
		Check(m_access->TextRange(min(selection->Anchor(), selection->Focus()), max(selection->Anchor(), selection->Focus()), &range));
		Check(ranges.Append(static_cast<ITextRangeProvider*>(range)));
	}
	hr = TritonAccessibleArray(ranges, result);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::GetVisibleRanges (SAFEARRAY** result)
{
	HRESULT hr;
	TArray<TritonAccessibleTextBox> boxes;
	TArray<IUnknown*> ranges;
	TStackRef<ITextRangeProvider> range;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CTritonTextContent* content;
	sysint index;
	ULONG identity = 0;
	Check(Resolve(&content, index));
	CTritonDocument* document = m_access->Document();
	CheckIf(!document, UIA_E_ELEMENTNOTAVAILABLE);
	if(IsRoot())
	{
		Check(m_access->TextBoxes(0, document->GetTextContent()->GetTextLength(), boxes));
	}
	else
	{
		const TritonFormControl* field = AccessibleForm(content, index);
		CheckIf(!field || !field->IsText() || TritonFormControl::Password == field->kind, UIA_E_INVALIDOPERATION);
		identity = content->GetElement(index).editId;
		Check(m_access->FormTextBoxes(index, 0, SysStringLen(field->value), boxes));
	}
	if(!boxes.Length())
	{
		Check(CreateTritonAccessibleRange(m_access, document->GetSelection(), 0, 0, &range, identity));
		Check(ranges.Append(static_cast<ITextRangeProvider*>(range)));
		range.Detach();
	}
	for(sysint i = 0; i < boxes.Length();)
	{
		UINT first = boxes[i].first;
		UINT last = boxes[i].last;
		i++;
		while(i < boxes.Length() && boxes[i].first >= first && boxes[i].first <= last)
		{
			last = max(last, boxes[i].last);
			i++;
		}
		Check(CreateTritonAccessibleRange(m_access, document->GetSelection(), first, last, &range, identity));
		Check(ranges.Append(static_cast<ITextRangeProvider*>(range)));
		range.Detach();
	}
	hr = TritonAccessibleArray(ranges, result);

Cleanup:
	for(sysint i = 0; i < ranges.Length(); i++)
	{
		ranges[i]->Release();
	}
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::RangeFromChild (IRawElementProviderSimple* child, ITextRangeProvider** result)
{
	HRESULT hr;
	sysint index;
	UINT first;
	UINT last;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(!IsRoot(), E_INVALIDARG);
	Check(m_access->ResolveProvider(child, index));
	CTritonDocument* document = m_access->Document();
	CheckIf(!document || index <= document->GetTextContent()->GetBodyIndex(), E_INVALIDARG);
	document->GetTextContent()->TextBounds(index, first, last);
	hr = m_access->TextRange(first, last, result);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::RangeFromPoint (UiaPoint position, ITextRangeProvider** result)
{
	HRESULT hr;
	POINT point;
	UINT offset = 0;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(!ScreenCoordinates(position.x, position.y, point), E_INVALIDARG);
	if(IsRoot())
	{
		Check(m_access->TextPoint(point, offset));
		hr = m_access->TextRange(offset, offset, result);
	}
	else
	{
		CTritonTextContent* content;
		sysint index;
		Check(Resolve(&content, index));
		const TritonFormControl* field = AccessibleForm(content, index);
		CheckIf(!field || !field->IsText() || TritonFormControl::Password == field->kind, UIA_E_INVALIDOPERATION);
		Check(m_access->FormTextPoint(index, point, offset));
		hr = CreateTritonAccessibleRange(m_access, m_access->Document()->GetSelection(), offset, offset, result,
			content->GetElement(index).editId);
	}

Cleanup:
	return hr;
}

HRESULT CTritonAccessibleElement::Child (VARIANT child, sysint& index)
{
	HRESULT hr;
	CTritonTextContent* content;
	CheckIf(VT_I4 != child.vt || child.lVal < CHILDID_SELF, E_INVALIDARG);
	Check(Resolve(&content, index));
	if(CHILDID_SELF != child.lVal)
	{
		CheckIf(!content, E_INVALIDARG);
		index = m_access->Navigate(*content, index, NavigateDirection_FirstChild);
		for(LONG i = 1; index >= 0 && i < child.lVal; i++)
		{
			index = m_access->Navigate(*content, index, NavigateDirection_NextSibling);
		}
		CheckIf(index < 0, E_INVALIDARG);
	}

Cleanup:
	return hr;
}

HRESULT CTritonAccessibleElement::ChildDispatch (sysint index, IDispatch** result)
{
	HRESULT hr;
	TStackRef<CTritonAccessibleElement> element;
	Check(m_access->Element(index, &element));
	hr = element.QueryInterface(result);

Cleanup:
	return hr;
}

HRESULT CTritonAccessibleElement::ReturnChild (sysint index, bool self, VARIANT* result)
{
	HRESULT hr = S_OK;
	if(self)
	{
		result->vt = VT_I4;
		result->lVal = CHILDID_SELF;
	}
	else if(index >= 0)
	{
		Check(ChildDispatch(index, &result->pdispVal));
		result->vt = VT_DISPATCH;
	}
	else
	{
		hr = S_FALSE;
	}

Cleanup:
	return hr;
}

HRESULT CTritonAccessibleElement::GetMsaaTypeInfo (ITypeInfo** result)
{
	HRESULT hr;
	TStackRef<ITypeLib> library;
	Check(LoadRegTypeLib(LIBID_Accessibility, 1, 1, LOCALE_SYSTEM_DEFAULT, &library));
	hr = library->GetTypeInfoOfGuid(IID_IAccessible, result);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::GetTypeInfoCount (UINT* result)
{
	if(!result)
	{
		return E_POINTER;
	}
	*result = 1;
	return S_OK;
}

IFACEMETHODIMP CTritonAccessibleElement::GetTypeInfo (UINT index, LCID, ITypeInfo** result)
{
	if(!result)
	{
		return E_POINTER;
	}
	*result = NULL;
	return index ? DISP_E_BADINDEX : GetMsaaTypeInfo(result);
}

IFACEMETHODIMP CTritonAccessibleElement::GetIDsOfNames (REFIID iid, LPOLESTR* names, UINT count, LCID, DISPID* result)
{
	HRESULT hr;
	TStackRef<ITypeInfo> info;
	CheckIf(IID_NULL != iid, DISP_E_UNKNOWNINTERFACE);
	Check(GetMsaaTypeInfo(&info));
	hr = DispGetIDsOfNames(info, names, count, result);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::Invoke (DISPID id, REFIID iid, LCID, WORD flags, DISPPARAMS* args,
	VARIANT* result, EXCEPINFO* exception, UINT* error)
{
	HRESULT hr;
	TStackRef<ITypeInfo> info;
	CheckIf(IID_NULL != iid, DISP_E_UNKNOWNINTERFACE);
	Check(GetMsaaTypeInfo(&info));
	hr = DispInvoke(static_cast<IAccessible*>(this), info, id, flags, args, result, exception, error);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_accParent (IDispatch** result)
{
	HRESULT hr;
	TStackRef<IAccessible> window;
	TStackRef<CTritonAccessibleElement> parent;
	CTritonTextContent* content;
	sysint index;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(Resolve(&content, index));
	if(IsRoot() && m_access->IsHost())
	{
		Check(CreateStdAccessibleObject(m_access->Window(), OBJID_WINDOW, IID_IAccessible, reinterpret_cast<PVOID*>(&window)));
		hr = window.QueryInterface(result);
	}
	else
	{
		Check(m_access->RelatedElement(index, NavigateDirection_Parent, &parent));
		if(parent)
		{
			hr = parent.QueryInterface(result);
		}
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_accChildCount (LONG* result)
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	CheckIf(!result, E_POINTER);
	*result = 0;
	Check(Resolve(&content, index));
	if(content && m_access->FrameView(*content, index))
	{
		*result = 1;
		goto Cleanup;
	}
	if(content)
	{
		for(sysint i = m_access->Navigate(*content, index, NavigateDirection_FirstChild); i >= 0;
			i = m_access->Navigate(*content, i, NavigateDirection_NextSibling))
		{
			(*result)++;
		}
	}
	if(IsRoot() && m_access->IsHost())
	{
		for(HWND child = GetWindow(m_access->Window(), GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
		{
			if(IsWindowVisible(child))
			{
				(*result)++;
			}
		}
	}

Cleanup:
	return hr;
}

static HRESULT NativeAccessible (HWND window, VARIANT* result)
{
	HRESULT hr;
	Check(AccessibleObjectFromWindow(window, static_cast<DWORD>(OBJID_CLIENT), IID_IDispatch, reinterpret_cast<PVOID*>(&result->pdispVal)));
	result->vt = VT_DISPATCH;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_accChild (VARIANT child, IDispatch** result)
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(VT_I4 != child.vt || child.lVal < 1, E_INVALIDARG);
	Check(Resolve(&content, index));
	if(content && m_access->FrameView(*content, index))
	{
		TStackRef<CTritonAccessibleElement> document;
		CheckIf(child.lVal != 1, E_INVALIDARG);
		Check(m_access->RelatedElement(index, NavigateDirection_FirstChild, &document));
		CheckIf(!document, UIA_E_ELEMENTNOTAVAILABLE);
		hr = document.QueryInterface(result);
		goto Cleanup;
	}
	LONG remaining = child.lVal;
	if(content)
	{
		for(sysint i = m_access->Navigate(*content, index, NavigateDirection_FirstChild); i >= 0;
			i = m_access->Navigate(*content, i, NavigateDirection_NextSibling))
		{
			if(!--remaining)
			{
				hr = ChildDispatch(i, result);
				goto Cleanup;
			}
		}
	}
	if(IsRoot() && m_access->IsHost())
	{
		for(HWND child = GetWindow(m_access->Window(), GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
		{
			if(IsWindowVisible(child) && !--remaining)
			{
				hr = AccessibleObjectFromWindow(child, static_cast<DWORD>(OBJID_CLIENT), IID_IDispatch, reinterpret_cast<PVOID*>(result));
				goto Cleanup;
			}
		}
	}
	hr = E_INVALIDARG;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_accName (VARIANT child, BSTR* result)
{
	HRESULT hr;
	sysint index;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(Child(child, index));
	hr = m_access->Name(index, result);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_accValue (VARIANT child, BSTR* result)
{
	HRESULT hr;
	sysint index;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(Child(child, index));
	CTritonDocument* document = m_access->Document();
	CheckIfIgnore(!document, S_FALSE);
	const CTritonTextContent& content = *document->GetTextContent();
	const TritonStyledElement& element = content.GetElement(index);
	const TritonFormControl* form = AccessibleForm(&content, index);
	if(form && (form->IsText() || form->IsPicker()))
	{
		CheckIfIgnore(TritonFormControl::Password == form->kind, S_FALSE);
		UINT length;
		PCWSTR value = m_access->PickerValue(*form, length);
		*result = SysAllocStringLen(value, length);
		CheckAlloc(*result);
	}
	else if(index == content.GetBodyIndex())
	{
		hr = GetTritonRangeText(content, 0, content.GetTextLength(), result);
	}
	else if(GUMBO_TAG_A == element.tag && element.bstrHref)
	{
		hr = AccessibleString(element.bstrHref, result);
	}
	else
	{
		hr = S_FALSE;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_accDescription (VARIANT child, BSTR* result)
{
	HRESULT hr;
	sysint index;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(Child(child, index));
	CTritonDocument* document = m_access->Document();
	CheckIfIgnore(!document || index < 0, S_FALSE);
	hr = AccessibleAttributeText(document->GetTextContent()->GetElement(index), "aria-description", result);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_accRole (VARIANT child, VARIANT* result)
{
	HRESULT hr;
	sysint index;
	CheckIf(!result, E_POINTER);
	VariantInit(result);
	Check(Child(child, index));
	CTritonDocument* document = m_access->Document();
	result->vt = VT_I4;
	result->lVal = document && index >= 0 ? AccessibleRole(*document->GetTextContent(), index).msaa : ROLE_SYSTEM_DOCUMENT;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_accState (VARIANT child, VARIANT* result)
{
	HRESULT hr;
	sysint index;
	RECT rect;
	bool visible;
	LONG state = 0;
	bool disclosureOpen = false;
	CheckIf(!result, E_POINTER);
	VariantInit(result);
	Check(Child(child, index));
	Check(m_access->Bounds(index, rect, visible));
	CTritonDocument* document = m_access->Document();
	CTritonTextContent* content = document ? document->GetTextContent() : NULL;
	const TritonFormControl* form = AccessibleForm(content, index);
	if(!content || index == content->GetBodyIndex() || IsLink(content, index))
	{
		state |= STATE_SYSTEM_FOCUSABLE;
	}
	if(index >= 0 && index == m_access->Focused())
	{
		state |= STATE_SYSTEM_FOCUSED;
	}
	if((!document || !document->IsDesignMode()) && !form)
	{
		state |= STATE_SYSTEM_READONLY;
	}
	if(content && IsLink(content, index))
	{
		state |= STATE_SYSTEM_LINKED;
	}
	if(DisclosureState(content, index, disclosureOpen) || m_access->PickerState(content, index, disclosureOpen))
	{
		state |= STATE_SYSTEM_FOCUSABLE | (disclosureOpen ? STATE_SYSTEM_EXPANDED : STATE_SYSTEM_COLLAPSED);
	}
	if(form)
	{
		if(form->fDisabled)
		{
			state |= STATE_SYSTEM_UNAVAILABLE;
		}
		else if(!document->IsDesignMode() && form->CanFocus())
		{
			state |= STATE_SYSTEM_FOCUSABLE;
		}
		if(form->IsChoice())
		{
			state |= form->fIndeterminate && TritonFormControl::Checkbox == form->kind ? STATE_SYSTEM_MIXED :
				form->fChecked ? STATE_SYSTEM_CHECKED : 0;
		}
		if(form->fReadOnly || document->IsDesignMode())
		{
			state |= STATE_SYSTEM_READONLY;
		}
		if(TritonFormControl::Password == form->kind)
		{
			state |= STATE_SYSTEM_PROTECTED;
		}
	}
	const TritonFormOption* option = AccessibleOption(content, index);
	if(option)
	{
		const TritonFormControl& owner = content->Forms()->Control(content->GetElement(index).iField);
		state |= owner.fDisabled || option->fDisabled ? STATE_SYSTEM_UNAVAILABLE : STATE_SYSTEM_SELECTABLE;
		state |= option->fSelected ? STATE_SYSTEM_SELECTED : 0;
	}
	if(form && form->fMultiple && form->IsListBox())
	{
		state |= STATE_SYSTEM_MULTISELECTABLE | STATE_SYSTEM_EXTSELECTABLE;
	}
	if(!visible)
	{
		state |= STATE_SYSTEM_OFFSCREEN;
	}
	if(!IsWindowVisible(m_access->Window()))
	{
		state |= STATE_SYSTEM_INVISIBLE;
	}
	result->vt = VT_I4;
	result->lVal = state;

Cleanup:
	return hr;
}

HRESULT CTritonAccessibleElement::EmptyString (VARIANT child, BSTR* result)
{
	HRESULT hr;
	sysint index;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(Child(child, index));
	hr = S_FALSE;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_accHelp (VARIANT child, BSTR* result)
{
	return EmptyString(child, result);
}

IFACEMETHODIMP CTritonAccessibleElement::get_accKeyboardShortcut (VARIANT child, BSTR* result)
{
	return EmptyString(child, result);
}

IFACEMETHODIMP CTritonAccessibleElement::get_accHelpTopic (BSTR* file, VARIANT child, LONG* topic)
{
	if(!topic)
	{
		return E_POINTER;
	}
	*topic = -1;
	return EmptyString(child, file);
}

IFACEMETHODIMP CTritonAccessibleElement::get_accFocus (VARIANT* result)
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	CheckIf(!result, E_POINTER);
	VariantInit(result);
	Check(Resolve(&content, index));
	HWND focus = ::GetFocus();
	HWND window = m_access->Window();
	if(IsRoot() && m_access->IsHost() && focus && IsChild(window, focus))
	{
		hr = NativeAccessible(focus, result);
		goto Cleanup;
	}
	{
		TStackRef<CTritonAccessibleElement> focused;
		Check(m_access->FocusedElement(&focused));
		if(focused && m_access->ContainsElement(index, *focused))
		{
			if(focused == this)
			{
				hr = ReturnChild(index, true, result);
			}
			else
			{
				Check(focused.QueryInterface(&result->pdispVal));
				result->vt = VT_DISPATCH;
			}
		}
		else
		{
			hr = S_FALSE;
		}
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_accSelection (VARIANT* result)
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint index;
	CheckIf(!result, E_POINTER);
	VariantInit(result);
	Check(Resolve(&content, index));
	if(content)
	{
		CTritonSelection* selection = m_access->Document()->GetSelection();
		sysint selected = selection->SelectedControl(0);
		if(selected >= index && selected < content->GetElement(index).iAfter)
		{
			hr = ReturnChild(selected, selected == index, result);
			goto Cleanup;
		}
	}
	hr = S_FALSE;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::get_accDefaultAction (VARIANT child, BSTR* result)
{
	HRESULT hr;
	sysint index;
	bool open;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(Child(child, index));
	CTritonDocument* document = m_access->Document();
	const TritonFormControl* form = AccessibleForm(document ? document->GetTextContent() : NULL, index);
	if(document && DisclosureState(document->GetTextContent(), index, open))
	{
		hr = AccessibleString(open ? L"Collapse" : L"Expand", result);
	}
	else if(form && form->IsSimple() && !form->fDisabled && !document->IsDesignMode())
	{
		PCWSTR action = TritonFormControl::Radio == form->kind ? L"Select" : L"Press";
		if(TritonFormControl::Checkbox == form->kind)
		{
			action = form->fChecked ? L"Uncheck" : L"Check";
		}
		hr = AccessibleString(action, result);
	}
	else
	{
		hr = document && IsLink(document->GetTextContent(), index) ? AccessibleString(L"Open", result) : S_FALSE;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::accSelect (LONG flags, VARIANT child)
{
	HRESULT hr;
	sysint index;
	Check(Child(child, index));
	CheckIf(SELFLAG_TAKEFOCUS != flags, E_INVALIDARG);
	hr = m_access->Focus(index);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::accLocation (LONG* x, LONG* y, LONG* width, LONG* height, VARIANT child)
{
	HRESULT hr;
	sysint index;
	RECT rect;
	bool visible;
	CheckIf(!x || !y || !width || !height, E_POINTER);
	*x = 0;
	*y = 0;
	*width = 0;
	*height = 0;
	Check(Child(child, index));
	Check(m_access->Bounds(index, rect, visible));
	*x = rect.left;
	*y = rect.top;
	*width = rect.right - rect.left;
	*height = rect.bottom - rect.top;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::accNavigate (LONG direction, VARIANT child, VARIANT* result)
{
	HRESULT hr;
	sysint index;
	NavigateDirection nav;
	CheckIf(!result, E_POINTER);
	VariantInit(result);
	Check(Child(child, index));
	switch(direction)
	{
	case NAVDIR_FIRSTCHILD:
		nav = NavigateDirection_FirstChild;
		break;
	case NAVDIR_LASTCHILD:
		nav = NavigateDirection_LastChild;
		break;
	case NAVDIR_NEXT:
		nav = NavigateDirection_NextSibling;
		break;
	case NAVDIR_PREVIOUS:
		nav = NavigateDirection_PreviousSibling;
		break;
	default:
		hr = S_FALSE;
		goto Cleanup;
	}
	{
		TStackRef<CTritonAccessibleElement> related;
		Check(m_access->RelatedElement(index, nav, &related));
		if(related)
		{
			Check(related.QueryInterface(&result->pdispVal));
			result->vt = VT_DISPATCH;
		}
		else
		{
			hr = S_FALSE;
		}
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::accHitTest (LONG x, LONG y, VARIANT* result)
{
	HRESULT hr;
	CTritonTextContent* content;
	sysint current;
	TStackRef<CTritonAccessibleElement> hit;
	POINT point;
	point.x = x;
	point.y = y;
	CheckIf(!result, E_POINTER);
	VariantInit(result);
	Check(Resolve(&content, current));
	Check(m_access->ScreenHit(point, &hit));
	CheckIfIgnore(S_FALSE == hr || !hit, S_FALSE);
	HWND window = m_access->Window();
	HWND native = WindowFromPoint(point);
	if(IsRoot() && m_access->IsHost() && native && native != window && IsChild(window, native))
	{
		hr = NativeAccessible(native, result);
	}
	else if(m_access->ContainsElement(current, *hit))
	{
		if(hit == this)
		{
			hr = ReturnChild(current, true, result);
		}
		else
		{
			Check(hit.QueryInterface(&result->pdispVal));
			result->vt = VT_DISPATCH;
		}
	}
	else
	{
		hr = S_FALSE;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::accDoDefaultAction (VARIANT child)
{
	HRESULT hr;
	sysint index;
	Check(Child(child, index));
	hr = m_access->Activate(index);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleElement::put_accName (VARIANT, BSTR)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonAccessibleElement::put_accValue (VARIANT, BSTR)
{
	return E_NOTIMPL;
}
