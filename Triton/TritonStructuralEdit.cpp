#include <windows.h>
#include <shlwapi.h>
#include "Library\Core\CoreDefs.h"
#include "Library\Core\StringCore.h"
#include "Gumbo/gumbo.h"
#include "TritonControl.h"
#include "TritonDocument.h"

static bool EditElement (const GumboNode* node)
{
	return GUMBO_NODE_ELEMENT == node->type || GUMBO_NODE_TEMPLATE == node->type;
}

static bool EditText (const GumboNode* node)
{
	return GUMBO_NODE_TEXT == node->type || GUMBO_NODE_WHITESPACE == node->type || GUMBO_NODE_CDATA == node->type;
}

static GumboNode* EditChild (const GumboVector& children, UINT index)
{
	return static_cast<GumboNode*>(children.data[index]);
}

static sysint StyledDomIndex (const CTritonTextContent& content, const GumboNode* node)
{
	const CTritonBoundaryIndex& positions = content.Boundaries();
	sysint index = positions.Find(node);
	return index >= 0 ? positions.Entry(index).element : -1;
}

// Explicit editable elements define independent scopes inside a design-mode document.
static INT EditPermission (const GumboNode* node)
{
	if(!EditElement(node))
	{
		return -1;
	}
	const GumboAttribute* setting = gumbo_get_attribute(&node->v.element.attributes, "contenteditable");
	if(!setting)
	{
		return -1;
	}
	if(0 == lstrcmpiA(setting->value, "false"))
	{
		return 0;
	}
	return !*setting->value || 0 == lstrcmpiA(setting->value, "true") ||
		0 == lstrcmpiA(setting->value, "plaintext-only") ? 1 : -1;
}

static bool ProtectedDom (const GumboNode* node)
{
	if(!EditElement(node))
	{
		return false;
	}
	GumboTag tag = node->v.element.tag;
	return GUMBO_NODE_TEMPLATE == node->type || GUMBO_TAG_SCRIPT == tag || GUMBO_TAG_STYLE == tag;
}

class CTritonEditContext
{
	const CTritonBoundaryIndex& m_index;
	const GumboNode* m_body;

	CTritonEditContext& operator= (const CTritonEditContext&);

	const GumboNode* RootOf (const GumboNode* node) const
	{
		const GumboNode* scope = m_body;
		for(; node && node != m_body; node = node->parent)
		{
			if(ProtectedDom(node))
			{
				return NULL;
			}
			INT permission = EditPermission(node);
			if(scope == m_body && permission >= 0)
			{
				if(!permission)
				{
					return NULL;
				}
				scope = node;
			}
		}
		return node && (scope != m_body || 0 != EditPermission(m_body)) ? scope : NULL;
	}

	bool CrossesBoundary (const GumboNode* node, const TritonBoundaryRange& range) const
	{
		const GumboVector& children = node->v.element.children;
		// Child edges are ordered. Only the part of the tree intersecting the
		// edit can contain a protected boundary that affects it.
		UINT first = 0;
		UINT last = children.length;
		while(first < last)
		{
			UINT current = first + (last - first) / 2;
			sysint index = m_index.Find(EditChild(children, current));
			if(m_index.Compare(range.first, m_index.Adjacent(index, ELEM_ADJ_AfterEnd)) >= 0)
			{
				first = current + 1;
			}
			else
			{
				last = current;
			}
		}
		for(UINT i = first; i < children.length; i++)
		{
			const GumboNode* child = EditChild(children, i);
			sysint index = m_index.Find(child);
			if(m_index.Compare(range.last, m_index.Adjacent(index, ELEM_ADJ_BeforeBegin)) <= 0)
			{
				break;
			}
			if(!EditElement(child))
			{
				continue;
			}
			if(EditPermission(child) >= 0 || ProtectedDom(child) || CrossesBoundary(child, range))
			{
				return true;
			}
		}
		return false;
	}

public:
	explicit CTritonEditContext (const CTritonTextContent& content) :
		m_index(content.Boundaries()), m_body(content.GetElement(content.GetBodyIndex()).node)
	{
	}

	const GumboNode* RootAt (const TritonBoundary& boundary) const
	{
		const TritonBoundaryNode* owner = m_index.Resolve(boundary.node);
		return owner ? RootOf(owner->dom) : NULL;
	}

	HRESULT ResolveEndpointScope (const TritonBoundaryRange& range, const GumboNode** root) const
	{
		HRESULT hr = S_OK;
		CheckIf(!m_index.IsValid(range.first) || !m_index.IsValid(range.last) || m_index.Compare(range.first, range.last) > 0,
			E_INVALIDARG);
		const GumboNode* scope = RootAt(range.first);
		CheckIf(!scope || scope != RootAt(range.last), E_ACCESSDENIED);
		*root = scope;

	Cleanup:
		return hr;
	}

	HRESULT Resolve (const TritonBoundaryRange& range, const GumboNode** root) const
	{
		HRESULT hr;
		Check(ResolveEndpointScope(range, root));
		CheckIf(CrossesBoundary(*root, range), E_ACCESSDENIED);

	Cleanup:
		return hr;
	}

	bool ContainsProtectedContent (const GumboNode* node) const
	{
		sysint entry = m_index.Find(node);
		TritonBoundaryRange range = {m_index.Adjacent(entry, ELEM_ADJ_AfterBegin),
			m_index.Adjacent(entry, ELEM_ADJ_BeforeEnd)};
		return CrossesBoundary(node, range);
	}
};

static bool PhrasingChild (const GumboNode* node)
{
	if(!EditElement(node) || GUMBO_NAMESPACE_HTML != node->v.element.tag_namespace)
	{
		return true;
	}
	switch(node->v.element.tag)
	{
	case GUMBO_TAG_ADDRESS: case GUMBO_TAG_ARTICLE: case GUMBO_TAG_ASIDE: case GUMBO_TAG_BLOCKQUOTE:
	case GUMBO_TAG_CAPTION: case GUMBO_TAG_COL: case GUMBO_TAG_COLGROUP: case GUMBO_TAG_DD: case GUMBO_TAG_DETAILS:
	case GUMBO_TAG_DIALOG:
	case GUMBO_TAG_DIV: case GUMBO_TAG_DL: case GUMBO_TAG_DT: case GUMBO_TAG_FIELDSET: case GUMBO_TAG_FIGURE:
	case GUMBO_TAG_FIGCAPTION: case GUMBO_TAG_FOOTER: case GUMBO_TAG_FORM: case GUMBO_TAG_HEADER: case GUMBO_TAG_HR:
	case GUMBO_TAG_H1: case GUMBO_TAG_H2: case GUMBO_TAG_H3: case GUMBO_TAG_H4: case GUMBO_TAG_H5: case GUMBO_TAG_H6:
	case GUMBO_TAG_LI: case GUMBO_TAG_MAIN: case GUMBO_TAG_NAV: case GUMBO_TAG_OL: case GUMBO_TAG_P:
	case GUMBO_TAG_PRE: case GUMBO_TAG_SECTION: case GUMBO_TAG_TABLE: case GUMBO_TAG_TBODY: case GUMBO_TAG_TD:
	case GUMBO_TAG_TFOOT: case GUMBO_TAG_TH: case GUMBO_TAG_THEAD: case GUMBO_TAG_TR: case GUMBO_TAG_UL:
		return false;
	}
	return true;
}

static bool PhrasingContainer (GumboTag tag)
{
	switch(tag)
	{
	case GUMBO_TAG_P: case GUMBO_TAG_H1: case GUMBO_TAG_H2: case GUMBO_TAG_H3:
	case GUMBO_TAG_H4: case GUMBO_TAG_H5: case GUMBO_TAG_H6: case GUMBO_TAG_PRE:
	case GUMBO_TAG_BUTTON: case GUMBO_TAG_SPAN: case GUMBO_TAG_B: case GUMBO_TAG_I: case GUMBO_TAG_U:
	case GUMBO_TAG_STRONG: case GUMBO_TAG_EM: case GUMBO_TAG_FONT: case GUMBO_TAG_CODE:
	case GUMBO_TAG_SUB: case GUMBO_TAG_SUP: case GUMBO_TAG_SMALL: case GUMBO_TAG_S:
		return true;
	}
	return false;
}

static bool AllowsEditChild (const GumboNode* parent, const GumboNode* child)
{
	if(IsTritonVoidNode(parent))
	{
		return false;
	}
	if(GUMBO_NAMESPACE_HTML != parent->v.element.tag_namespace)
	{
		return true;
	}
	GumboTag tag = EditElement(child) ? child->v.element.tag : GUMBO_TAG_UNKNOWN;
	bool interElement = GUMBO_NODE_WHITESPACE == child->type || GUMBO_NODE_COMMENT == child->type;
	switch(parent->v.element.tag)
	{
	case GUMBO_TAG_TABLE:
		return GUMBO_TAG_CAPTION == tag || GUMBO_TAG_COLGROUP == tag || GUMBO_TAG_THEAD == tag ||
			GUMBO_TAG_TBODY == tag || GUMBO_TAG_TFOOT == tag || interElement;
	case GUMBO_TAG_TBODY: case GUMBO_TAG_THEAD: case GUMBO_TAG_TFOOT:
		return GUMBO_TAG_TR == tag || interElement;
	case GUMBO_TAG_TR:
		return GUMBO_TAG_TD == tag || GUMBO_TAG_TH == tag || interElement;
	case GUMBO_TAG_COLGROUP:
		return GUMBO_TAG_COL == tag || interElement;
	case GUMBO_TAG_UL: case GUMBO_TAG_OL:
		return GUMBO_TAG_LI == tag || interElement;
	case GUMBO_TAG_DL:
		return GUMBO_TAG_DT == tag || GUMBO_TAG_DD == tag || GUMBO_TAG_DIV == tag || interElement;
	case GUMBO_TAG_SELECT:
		return GUMBO_TAG_OPTION == tag || GUMBO_TAG_OPTGROUP == tag || interElement;
	case GUMBO_TAG_OPTGROUP:
		return GUMBO_TAG_OPTION == tag || interElement;
	case GUMBO_TAG_TEXTAREA: case GUMBO_TAG_TITLE: case GUMBO_TAG_OPTION:
		return EditText(child);
	}
	return !PhrasingContainer(parent->v.element.tag) || PhrasingChild(child);
}

class CTritonDomTransaction
{
	struct ChildEdit
	{
		GumboNode* parent;
		GumboVector before;
	};
	struct TextEdit
	{
		GumboNode* node;
		PCSTR before;
	};
	struct ElementEdit
	{
		GumboNode* node;
		GumboTag tag;
		GumboVector attributes;
		bool replacedAttributes;
	};
	CTritonDocument& m_document;
	TStackRef<CTritonDomArena> m_arena;
	CTritonDomEditScope m_storage;
	CTritonDocument::DomEditSnapshot m_snapshot;
	TArray<ChildEdit> m_children;
	TArray<TextEdit> m_text;
	TArray<ElementEdit> m_elements;
	bool m_committed;

	static VOID Bind (GumboNode* parent, const GumboVector& children)
	{
		const GumboVector& old = parent->v.element.children;
		for(UINT i = 0; i < old.length; i++)
		{
			GumboNode* child = EditChild(old, i);
			if(child->parent == parent)
			{
				child->parent = NULL;
				child->index_within_parent = 0;
			}
		}
		parent->v.element.children = children;
		for(UINT i = 0; i < children.length; i++)
		{
			GumboNode* child = EditChild(children, i);
			child->parent = parent;
			child->index_within_parent = i;
		}
	}

public:
	TArray<TritonTextRelocation> textPositions;
	TMap<ULONG, TritonSplitContainer> splitContainers;

	explicit CTritonDomTransaction (CTritonDocument& document) :
		m_document(document), m_arena(document.GetTextContent()->DomArena()), m_storage(m_arena), m_committed(false)
	{
	}

	~CTritonDomTransaction ()
	{
		for(sysint i = m_children.Length(); i-- > 0;)
		{
			const ChildEdit& edit = m_children[i];
			if(m_committed)
			{
				m_arena->Free(edit.before.data);
			}
			else
			{
				void** discarded = edit.parent->v.element.children.data;
				Bind(edit.parent, edit.before);
				m_arena->Free(discarded);
			}
		}
		for(sysint i = m_elements.Length(); i-- > 0;)
		{
			const ElementEdit& edit = m_elements[i];
			GumboElement& element = edit.node->v.element;
			if(m_committed)
			{
				if(edit.replacedAttributes)
				{
					m_arena->Free(edit.attributes.data);
				}
			}
			else
			{
				if(edit.replacedAttributes)
				{
					m_arena->Free(element.attributes.data);
				}
				element.tag = edit.tag;
				element.attributes = edit.attributes;
			}
		}
		for(sysint i = m_text.Length(); i-- > 0;)
		{
			const TextEdit& edit = m_text[i];
			PCSTR discarded = edit.before;
			if(!m_committed)
			{
				discarded = edit.node->v.text.text;
				edit.node->v.text.text = edit.before;
			}
			m_arena->FreeNodeText(edit.node, discarded);
		}
	}

	HRESULT StageWrapper (IHTMLElement* element, GumboNode** wrapper)
	{
		return GetDetachedTritonWrapper(m_arena, element, wrapper, m_snapshot.moves);
	}

	HRESULT Begin ()
	{
		return m_snapshot.Capture(&m_document);
	}

	CTritonDomArena* Arena () const
	{
		return m_arena;
	}

	HRESULT SetChildren (GumboNode* parent, const TArray<GumboNode*>& children)
	{
		HRESULT hr = S_OK;
		GumboVector next = {0};
		const GumboVector& old = parent->v.element.children;
		ChildEdit edit = {parent, old};
		UINT count = static_cast<UINT>(children.Length());
		CheckIfIgnore(old.length == count && (!count || !memcmp(old.data, &children[0], count * sizeof(void*))), S_OK);
		if(count)
		{
			next.data = static_cast<void**>(m_arena->Allocate(count * sizeof(void*)));
			CheckAlloc(next.data);
			CopyMemory(next.data, &children[0], count * sizeof(void*));
			next.length = next.capacity = count;
		}
		Check(m_children.Append(edit));
		Bind(parent, next);
		next.data = NULL;

	Cleanup:
		m_arena->Free(next.data);
		return hr;
	}

	HRESULT SetText (GumboNode* node, BSTR value)
	{
		HRESULT hr;
		PCSTR next = NULL;
		TextEdit edit = {node, node->v.text.text};
		Check(m_arena->CopyUtf8(value, &next));
		Check(m_text.Append(edit));
		node->v.text.text = next;
		next = NULL;

	Cleanup:
		m_arena->Free(const_cast<PSTR>(next));
		return hr;
	}

	HRESULT SetElement (GumboNode* node, GumboTag tag, const TArray<GumboAttribute*>* attributes = NULL)
	{
		HRESULT hr;
		GumboVector next = {0};
		GumboElement& element = node->v.element;
		ElementEdit edit = {node, element.tag, element.attributes, NULL != attributes};
		if(attributes && attributes->Length())
		{
			UINT count = static_cast<UINT>(attributes->Length());
			next.data = static_cast<void**>(m_arena->Allocate(count * sizeof(void*)));
			CheckAlloc(next.data);
			CopyMemory(next.data, &(*attributes)[0], count * sizeof(void*));
			next.length = next.capacity = count;
		}
		Check(m_elements.Append(edit));
		element.tag = tag;
		if(attributes)
		{
			element.attributes = next;
			next.data = NULL;
		}

	Cleanup:
		m_arena->Free(next.data);
		return hr;
	}

	HRESULT CommitFormatting (UINT first, UINT last, TritonDomEditResult* result = NULL)
	{
		HRESULT hr = m_document.ProjectDomEdit(first, last, m_snapshot, NULL, &textPositions, result,
			splitContainers.Length() ? &splitContainers : NULL);
		m_committed = SUCCEEDED(hr);
		return hr;
	}

	HRESULT Commit (UINT first, UINT last, TritonDomEditResult& result, const GumboNode* moved = NULL)
	{
		HRESULT hr = m_document.ProjectDomEdit(first, last, m_snapshot, moved, &textPositions, &result);
		m_committed = SUCCEEDED(hr);
		return hr;
	}
};

static HRESULT EditTextValue (const GumboNode* node, BSTR* value)
{
	return TritonUtf8ToBstr(node->v.text.text, TStrLenChecked(node->v.text.text), value);
}

static const GumboNode* LineContainer (const CTritonTextContent& content, const GumboNode* node, const GumboNode* root);
static bool JoinableLines (const CTritonTextContent& content, const GumboNode* left, const GumboNode* right);
static HRESULT MergeDomLines (CTritonDomTransaction& edit, GumboNode* left, GumboNode* right, bool placeholders, UINT* join);

static HRESULT CollectFragmentImages (GumboNode* node, TArray<GumboAttribute*>& images)
{
	HRESULT hr = S_OK;
	CheckIfIgnore(!EditElement(node), S_OK);
	if(GUMBO_TAG_IMG == node->v.element.tag && GUMBO_NAMESPACE_HTML == node->v.element.tag_namespace)
	{
		GumboAttribute* src = gumbo_get_attribute(&node->v.element.attributes, "src");
		if(src && *src->value)
		{
			Check(images.Append(src));
		}
	}
	const GumboVector& children = node->v.element.children;
	for(UINT i = 0; i < children.length; i++)
	{
		Check(CollectFragmentImages(EditChild(children, i), images));
	}

Cleanup:
	return hr;
}

HRESULT CTritonDocument::PrepareFragmentImages (CTritonDomArena* arena, const TArray<GumboNode*>& nodes)
{
	HRESULT hr;
	TArray<GumboAttribute*> images;
	TStackRef<CTritonDocument> self(this);
	TStackRef<CTritonControl> control(m_pControl);
	TStackRef<CTritonResources> resources(m_srTextContent->Resources());
	bool resumed = false;
	bool editing = false;
	CheckIfIgnore(!control || !resources, S_OK);
	for(sysint i = 0; i < nodes.Length(); i++)
	{
		Check(CollectFragmentImages(nodes[i], images));
	}
	CheckIfIgnore(!images.Length(), S_OK);
	const ULONG_PTR generation = control->m_nDocumentLoad;
	const ULONG revision = m_nRevision;
	CheckIf(generation != control->m_nDocumentLoad || m_pControl != control || m_nRevision != revision, E_ABORT);
	// The completed document keeps its resource cache but closes the loader. Resolve
	// new local images before modifying the DOM so projection can use cached bytes.
	resources->Resume(&control->m_nDocumentLoad, generation);
	resumed = true;
	for(sysint i = 0; i < images.Length(); i++)
	{
		GumboAttribute* src = images[i];
		CStackBSTR local;
		Check(LocalizeTransferImage(src->value, &local));
		CheckIf(generation != control->m_nDocumentLoad || m_pControl != control || m_nRevision != revision, E_ABORT);
		if(S_OK == hr)
		{
			PCSTR url;
			Check(arena->CopyUtf8(local, &url));
			arena->Free(const_cast<PSTR>(src->value));
			src->value = url;
		}
		sysint index;
		PCWSTR base = m_bstrBaseUrl ? static_cast<BSTR>(m_bstrBaseUrl) : static_cast<BSTR>(m_bstrUrl);
		hr = resources->Fetch(src->value, base, &index, true, true);
		CheckIf(FAILED(hr) && E_PENDING != hr, hr);
	}
	resources->Finish();
	resumed = false;
	CheckIf(generation != control->m_nDocumentLoad || m_pControl != control || m_nRevision != revision, E_ABORT);
	hr = S_OK;

Cleanup:
	if(resumed)
	{
		resources->Finish();
	}
	if(editing)
	{
		m_fEditing = false;
	}
	return hr;
}

class CTritonRangeSplice
{
	CTritonDomTransaction& m_edit;
	const CTritonBoundaryIndex& m_index;
	const TritonBoundaryRange& m_range;
	const TArray<GumboNode*>& m_insert;
	TritonDomEditResult& m_result;

	CTritonRangeSplice& operator= (const CTritonRangeSplice&);

	HRESULT AppendInserted (GumboNode* parent, TArray<GumboNode*>& children)
	{
		HRESULT hr = S_OK;
		m_result.first.node = parent;
		m_result.first.offset = static_cast<UINT>(children.Length());
		for(sysint i = 0; i < m_insert.Length(); i++)
		{
			Check(children.Append(m_insert[i]));
		}
		m_result.last.node = parent;
		m_result.last.offset = static_cast<UINT>(children.Length());
		if(m_insert.Length() == 1 && EditText(m_insert[0]))
		{
			CStackBSTR text;
			Check(EditTextValue(m_insert[0], &text));
			m_result.first.node = m_insert[0];
			m_result.first.offset = 0;
			m_result.last.node = m_insert[0];
			m_result.last.offset = text.Length();
		}

	Cleanup:
		return hr;
	}

	HRESULT CutText (GumboNode* parent, GumboNode* node, const TritonBoundaryNode& entry, TArray<GumboNode*>& children)
	{
		HRESULT hr;
		CStackBSTR value;
		CStackBSTR part;
		TritonTextRelocation relocation = {0};
		UINT first = m_range.first.node == entry.id ? m_range.first.offset : 0;
		UINT last = m_range.last.node == entry.id ? m_range.last.offset : entry.textLength;
		bool inserts = m_range.first.node == entry.id;
		Check(EditTextValue(node, &value));
		CheckIf(last > value.Length(), E_UNEXPECTED);
		if(first)
		{
			part.Attach(SysAllocStringLen(value, first));
			CheckAlloc(part);
			Check(m_edit.SetText(node, part));
			Check(children.Append(node));
		}
		relocation.left.node = first ? node : parent;
		relocation.left.offset = first ? first : static_cast<UINT>(children.Length());
		if(inserts)
		{
			Check(AppendInserted(parent, children));
		}
		relocation.right.node = parent;
		relocation.right.offset = static_cast<UINT>(children.Length());
		if(last < value.Length())
		{
			part.Attach(SysAllocStringLen(static_cast<BSTR>(value) + last, value.Length() - last));
			CheckAlloc(part);
			GumboNode* tail = node;
			if(first)
			{
				Check(CreateTritonEditText(m_edit.Arena(), part, &tail));
			}
			else
			{
				Check(m_edit.SetText(tail, part));
			}
			Check(children.Append(tail));
			relocation.right.node = tail;
			relocation.right.offset = 0;
		}
		relocation.node = entry.id;
		relocation.first = first;
		relocation.last = last;
		Check(m_edit.textPositions.Append(relocation));

	Cleanup:
		return hr;
	}

public:
	CTritonRangeSplice (CTritonDomTransaction& edit, const CTritonBoundaryIndex& index, const TritonBoundaryRange& range,
		const TArray<GumboNode*>& insert, TritonDomEditResult& result) :
		m_edit(edit), m_index(index), m_range(range), m_insert(insert), m_result(result)
	{
	}

	HRESULT Visit (GumboNode* parent)
	{
		HRESULT hr = S_OK;
		TArray<GumboNode*> children;
		sysint owner = m_index.Find(parent);
		const GumboVector& original = parent->v.element.children;
		for(UINT i = 0; i <= original.length; i++)
		{
			if(m_range.first.node == m_index.Entry(owner).id && m_range.first.offset == i)
			{
				Check(AppendInserted(parent, children));
			}
			if(i == original.length)
			{
				break;
			}
			GumboNode* child = EditChild(original, i);
			sysint index = m_index.Find(child);
			const TritonBoundaryNode& entry = m_index.Entry(index);
			TritonBoundary before = m_index.Adjacent(index, ELEM_ADJ_BeforeBegin);
			TritonBoundary after = m_index.Adjacent(index, ELEM_ADJ_AfterEnd);
			LONG from = m_index.Compare(m_range.first, before);
			LONG to = m_index.Compare(m_range.last, after);
			if(entry.text && (m_range.first.node == entry.id || m_range.last.node == entry.id))
			{
				Check(CutText(parent, child, entry, children));
			}
			else if(from > 0 || to < 0)
			{
				if(EditElement(child) && m_index.Compare(m_range.first, after) < 0 && m_index.Compare(m_range.last, before) > 0)
				{
					Check(Visit(child));
				}
				Check(children.Append(child));
			}
		}
		Check(m_edit.SetChildren(parent, children));

	Cleanup:
		return hr;
	}
};

HRESULT CTritonDocument::ReplaceDomRange (const TritonBoundaryRange& range, BSTR text, bool html, TritonBoundaryRange& result,
	bool joinLines)
{
	HRESULT hr;
	CTritonTextContent& content = *m_srTextContent;
	const CTritonBoundaryIndex& index = content.Boundaries();
	CTritonEditContext context(content);
	CTritonDomTransaction edit(*this);
	TArray<GumboNode*> insert;
	TritonDomEditResult placed = {0};
	const GumboNode* root;
	CStackBSTR original;
	CStackBSTR revised;
	CStackBSTR normalized;
	Check(CheckDomEdit());
	Check(context.Resolve(range, &root));
	const TritonBoundaryNode& start = *index.Resolve(range.first.node);
	const GumboNode* parent = start.text ? index.Entry(start.parent).dom : start.dom;
	CheckIf(!EditElement(parent), E_ACCESSDENIED);
	UINT length = SysStringLen(text);
	bool plain = !html;
	for(UINT i = 0; plain && i < length; i++)
	{
		plain = text[i] != L'\r' && text[i] != L'\n';
	}
	sysint style = StyledDomIndex(content, parent);
	if(!html && !plain && style >= 0)
	{
		TritonCssWhitespace space = content.GetElement(style).style.whiteSpace;
		if(CssPre == space || CssPreWrap == space || CssPreLine == space)
		{
			CMemoryStream whitespace;
			ULONG written;
			for(UINT i = 0; i < length; i++)
			{
				WCHAR ch = text[i];
				if(L'\r' == ch)
				{
					ch = L'\n';
					if(i + 1 < length && L'\n' == text[i + 1])
					{
						i++;
					}
				}
				Check(whitespace.Write(&ch, sizeof(ch), &written));
			}
			normalized.Attach(SysAllocStringLen(whitespace.TGetReadPtr<WCHAR>(), whitespace.TDataRemaining<WCHAR>()));
			CheckAlloc(normalized);
			text = normalized;
			length = normalized.Length();
			plain = true;
		}
	}
	UINT first = content.TextAtBoundary(range.first);
	UINT last = content.TextAtBoundary(range.last);
	if(plain && start.text && range.first.node == range.last.node)
	{
		GumboNode* node = const_cast<GumboNode*>(start.dom);
		Check(EditTextValue(node, &original));
		UINT prefix = range.first.offset;
		UINT suffix = original.Length() - range.last.offset;
		revised.Attach(SysAllocStringLen(NULL, prefix + length + suffix));
		CheckAlloc(revised);
		WCHAR* output = revised;
		CopyMemory(output, static_cast<BSTR>(original), prefix * sizeof(WCHAR));
		if(length)
		{
			CopyMemory(output + prefix, text, length * sizeof(WCHAR));
		}
		CopyMemory(output + prefix + length, static_cast<BSTR>(original) + range.last.offset, suffix * sizeof(WCHAR));
		placed.first.node = placed.last.node = node;
		placed.first.offset = prefix;
		placed.last.offset = prefix + length;
		TritonTextRelocation relocation = {start.id, prefix, range.last.offset, placed.first, placed.last, {0}, false};
		Check(edit.textPositions.Append(relocation));
		Check(edit.Begin());
		Check(edit.SetText(node, revised));
	}
	else
	{
		if(length && plain)
		{
			GumboNode* node;
			Check(CreateTritonEditText(edit.Arena(), text, &node));
			Check(insert.Append(node));
		}
		else if(length)
		{
			Check(ParseTritonDomChildren(edit.Arena(), text, html, parent, insert));
		}
		if(html)
		{
			Check(PrepareFragmentImages(edit.Arena(), insert));
		}
		for(sysint i = 0; i < insert.Length(); i++)
		{
			if(!AllowsEditChild(parent, insert[i]))
			{
				Check(SplitEditLine(range, false, &insert, result));
				if(html && S_FALSE == hr)
				{
					hr = ReplaceDomFlowRange(range, insert, result);
				}
				goto Cleanup;
			}
		}
		Check(edit.Begin());
		CTritonRangeSplice splice(edit, index, range, insert, placed);
		GumboNode* leading = const_cast<GumboNode*>(LineContainer(content, start.dom, root));
		GumboNode* following = const_cast<GumboNode*>(LineContainer(content, index.Resolve(range.last.node)->dom, root));
		bool join = joinLines && leading != following && leading != root && following != root && JoinableLines(content, leading, following);
		if(join)
		{
			TritonBoundaryRange outer = {index.Adjacent(index.Find(leading), ELEM_ADJ_BeforeBegin),
				index.Adjacent(index.Find(following), ELEM_ADJ_AfterEnd)};
			join = SUCCEEDED(CheckEditRange(outer));
		}
		Check(splice.Visit(const_cast<GumboNode*>(root)));
		if(join)
		{
			Check(MergeDomLines(edit, leading, following, false, NULL));
		}
	}
	Check(edit.Commit(first, last, placed));
	result = placed.range;

Cleanup:
	return hr;
}

HRESULT CTritonDocument::CheckEditRange (const TritonBoundaryRange& range) const
{
	CTritonEditContext context(*m_srTextContent);
	const GumboNode* root;
	return context.Resolve(range, &root);
}

const GumboNode* CTritonDocument::EditingRoot (const TritonBoundary& boundary) const
{
	CTritonEditContext context(*m_srTextContent);
	return context.RootAt(boundary);
}

bool CTritonDocument::IsEditingBoundary (const GumboNode* node) const
{
	return EditPermission(node) >= 0 || ProtectedDom(node);
}

// All ranges are in the original tree, ordered by node and then by offset.
// Publish once so a set of disjoint changes has a single history entry.
HRESULT CTritonDocument::ApplyTextPatches (const TArray<TritonTextPatch>& patches)
{
	HRESULT hr;
	Check(CheckDomEdit());
	CheckIfIgnore(!patches.Length(), S_FALSE);
	{
		CTritonTextContent& content = *m_srTextContent;
		const CTritonBoundaryIndex& positions = content.Boundaries();
		CTritonEditContext context(content);
		CTritonDomTransaction edit(*this);
		TritonDomEditResult placed = {0};
		const GumboNode* root = NULL;
		TritonBoundary edge = patches[0].range.first;
		UINT first = content.TextAtBoundary(edge);
		UINT last = content.TextAtBoundary(patches[patches.Length() - 1].range.last);
		Check(edit.Begin());
		for(sysint i = 0; i < patches.Length();)
		{
			const TritonBoundaryNode* entry = positions.Resolve(patches[i].range.first.node);
			CStackBSTR source;
			CStackBSTR result;
			CMemoryStream text;
			UINT copied = 0;
			ULONG written;
			CheckIf(!entry || !entry->text, E_INVALIDARG);
			Check(EditTextValue(entry->dom, &source));
			do
			{
				const TritonTextPatch& patch = patches[i];
				const GumboNode* scope;
				Check(context.Resolve(patch.range, &scope));
				CheckIf((root && root != scope) || positions.Compare(edge, patch.range.first) > 0 ||
					patch.range.last.node != entry->id || patch.range.first.offset < copied ||
					patch.range.last.offset > source.Length(), E_INVALIDARG);
				root = scope;
				UINT start = patch.range.first.offset;
				UINT end = patch.range.last.offset;
				PCWSTR value = source;
				CheckIf(end > start && (!patch.original || memcmp(patch.original, value + start, (end - start) * sizeof(WCHAR))), E_ABORT);
				Check(text.Write(value + copied, (start - copied) * sizeof(WCHAR), &written));
				UINT offset = text.TDataRemaining<WCHAR>();
				if(patch.length)
				{
					Check(text.Write(patch.replacement, patch.length * sizeof(WCHAR), &written));
				}
				TritonTextRelocation relocation = {entry->id, start, end, {entry->dom, offset},
					{entry->dom, offset + patch.length}, {0}, true};
				Check(edit.textPositions.Append(relocation));
				placed.first = placed.last = relocation.right;
				copied = end;
				edge = patch.range.last;
				i++;
			} while(i < patches.Length() && patches[i].range.first.node == entry->id);
			Check(text.Write(static_cast<BSTR>(source) + copied, (source.Length() - copied) * sizeof(WCHAR), &written));
			result.Attach(SysAllocStringLen(text.TGetReadPtr<WCHAR>(), text.TDataRemaining<WCHAR>()));
			CheckAlloc(result);
			Check(edit.SetText(const_cast<GumboNode*>(entry->dom), result));
		}
		Check(edit.Commit(first, last, placed));
	}

Cleanup:
	return hr;
}

VOID CTritonDocument::GetEditingRootBounds (const TritonBoundary& caret, TritonBoundaryRange& range) const
{
	const CTritonTextContent& content = *m_srTextContent;
	const CTritonBoundaryIndex& index = content.Boundaries();
	CTritonEditContext context(content);
	const GumboNode* root = m_fDesignMode ? context.RootAt(caret) : NULL;
	if(!root)
	{
		root = content.GetElement(content.GetBodyIndex()).node;
	}
	sysint node = index.Find(root);
	range.first = index.Adjacent(node, ELEM_ADJ_AfterBegin);
	range.last = index.Adjacent(node, ELEM_ADJ_BeforeEnd);
}

HRESULT CTritonDocument::MoveDomElementRange (const TritonBoundaryRange& range, const TritonBoundary& target)
{
	HRESULT hr;
	CTritonTextContent& content = *m_srTextContent;
	const CTritonBoundaryIndex& index = content.Boundaries();
	CTritonEditContext context(content);
	CTritonDomTransaction edit(*this);
	TritonDomEditResult placed = {0};
	TArray<GumboNode*> sourceChildren;
	TArray<GumboNode*> destinationChildren;
	const GumboNode* sourceRoot;
	const GumboNode* destinationRoot;
	TritonBoundaryRange destinationRange = {target, target};
	Check(CheckDomEdit());
	Check(context.Resolve(range, &sourceRoot));
	Check(context.Resolve(destinationRange, &destinationRoot));
	CheckIf(sourceRoot != destinationRoot, E_ACCESSDENIED);
	CheckIfIgnore(range.first.node != range.last.node || range.last.offset != range.first.offset + 1, S_FALSE);
	GumboNode* source = const_cast<GumboNode*>(index.Resolve(range.first.node)->dom);
	GumboNode* destination = const_cast<GumboNode*>(index.Resolve(target.node)->dom);
	CheckIfIgnore(!EditElement(source) || !EditElement(destination), S_FALSE);
	GumboNode* child = EditChild(source->v.element.children, range.first.offset);
	CheckIfIgnore(!EditElement(child), S_FALSE);
	CheckIfIgnore(index.Compare(target, range.first) >= 0 && index.Compare(target, range.last) <= 0, S_OK);
	CheckIf(!AllowsEditChild(destination, child), E_INVALIDARG);
	const GumboVector& oldSource = source->v.element.children;
	const GumboVector& oldDestination = destination->v.element.children;
	for(UINT i = 0; i < oldDestination.length; i++)
	{
		if(i == target.offset)
		{
			placed.first.offset = static_cast<UINT>(destinationChildren.Length());
			Check(destinationChildren.Append(child));
		}
		GumboNode* sibling = EditChild(oldDestination, i);
		if(sibling != child)
		{
			Check(destinationChildren.Append(sibling));
		}
	}
	if(target.offset == oldDestination.length)
	{
		placed.first.offset = static_cast<UINT>(destinationChildren.Length());
		Check(destinationChildren.Append(child));
	}
	placed.first.node = placed.last.node = destination;
	placed.last.offset = placed.first.offset + 1;
	UINT first = min(content.TextAtBoundary(range.first), content.TextAtBoundary(target));
	UINT last = max(content.TextAtBoundary(range.last), content.TextAtBoundary(target));
	Check(edit.Begin());
	if(source != destination)
	{
		for(UINT i = 0; i < oldSource.length; i++)
		{
			GumboNode* sibling = EditChild(oldSource, i);
			if(sibling != child)
			{
				Check(sourceChildren.Append(sibling));
			}
		}
		Check(edit.SetChildren(source, sourceChildren));
	}
	Check(edit.SetChildren(destination, destinationChildren));
	Check(edit.Commit(first, last, placed, child));

Cleanup:
	return hr;
}

struct TritonDomRangeParts
{
	TArray<GumboNode*> before;
	TArray<GumboNode*> selected;
	TArray<GumboNode*> after;
};

static GumboNode* CommonEditContainer (const CTritonBoundaryIndex& index, const TritonBoundaryRange& range)
{
	sysint first = index.Find(index.Resolve(range.first.node)->dom);
	sysint last = index.Find(index.Resolve(range.last.node)->dom);
	while(!EditElement(index.Entry(first).dom) || last < first || last >= index.Entry(first).after)
	{
		first = index.Entry(first).parent;
	}
	return const_cast<GumboNode*>(index.Entry(first).dom);
}

class CTritonDomRangePartition
{
	CTritonDomTransaction& m_edit;
	const CTritonBoundaryIndex& m_index;
	const TritonBoundaryRange& m_range;
	TritonDomPoint* m_target;

	CTritonDomRangePartition& operator= (const CTritonDomRangePartition&);

	HRESULT CutText (GumboNode* node, const TritonBoundaryNode& entry, TritonDomRangeParts& parts)
	{
		HRESULT hr;
		CStackBSTR value;
		CStackBSTR part;
		UINT first = m_range.first.node == entry.id ? m_range.first.offset : 0;
		UINT last = m_range.last.node == entry.id ? m_range.last.offset : entry.textLength;
		GumboNode* selected;
		GumboNode* tail = NULL;
		TritonTextRelocation change = {entry.id, first, last, {0}, {0}, {0}, false};
		Check(EditTextValue(node, &value));
		CheckIf(first > last || last > value.Length(), E_UNEXPECTED);
		if(first == last)
		{
			hr = first ? parts.before.Append(node) : parts.after.Append(node);
			goto Cleanup;
		}
		part.Attach(SysAllocStringLen(static_cast<BSTR>(value) + first, last - first));
		CheckAlloc(part);
		Check(CreateTritonEditText(m_edit.Arena(), part, &selected));
		Check(parts.selected.Append(selected));
		if(first)
		{
			part.Attach(SysAllocStringLen(value, first));
			CheckAlloc(part);
			Check(m_edit.SetText(node, part));
			Check(parts.before.Append(node));
		}
		if(last < value.Length())
		{
			part.Attach(SysAllocStringLen(static_cast<BSTR>(value) + last, value.Length() - last));
			CheckAlloc(part);
			tail = node;
			if(first)
			{
				Check(CreateTritonEditText(m_edit.Arena(), part, &tail));
			}
			else
			{
				Check(m_edit.SetText(tail, part));
			}
			Check(parts.after.Append(tail));
		}
		change.left.node = first ? node : selected;
		change.left.offset = first;
		change.right.node = tail ? tail : selected;
		change.right.offset = tail ? 0 : last - first;
		change.preserved.node = selected;
		if(m_target && m_target->node == node && m_target->offset >= last && tail)
		{
			m_target->node = tail;
			m_target->offset -= last;
		}
		hr = m_edit.textPositions.Append(change);

	Cleanup:
		return hr;
	}

	HRESULT AppendPart (GumboNode* node, const TArray<GumboNode*>& children, TArray<GumboNode*>& output, bool clone)
	{
		HRESULT hr;
		CheckIfIgnore(!children.Length(), S_OK);
		GumboNode* part = node;
		if(clone)
		{
			Check(CloneTritonDomShell(m_edit.Arena(), node, &part));
		}
		Check(m_edit.SetChildren(part, children));
		hr = output.Append(part);

	Cleanup:
		return hr;
	}

public:
	CTritonDomRangePartition (CTritonDomTransaction& edit, const CTritonBoundaryIndex& index, const TritonBoundaryRange& range,
		TritonDomPoint* target = NULL) : m_edit(edit), m_index(index), m_range(range), m_target(target)
	{
	}

	HRESULT Collect (GumboNode* parent, TritonDomRangeParts& parts)
	{
		HRESULT hr = S_OK;
		const GumboVector children = parent->v.element.children;
		bool mapTarget = m_target && m_target->node == parent;
		UINT targetOffset = mapTarget ? m_target->offset : 0;
		for(UINT i = 0; i <= children.length; i++)
		{
			if(mapTarget && i == targetOffset)
			{
				m_target->offset = static_cast<UINT>(parts.before.Length() + parts.after.Length());
			}
			if(i == children.length)
			{
				break;
			}
			GumboNode* child = EditChild(children, i);
			sysint ordinal = m_index.Find(child);
			TritonBoundary before = m_index.Adjacent(ordinal, ELEM_ADJ_BeforeBegin);
			TritonBoundary after = m_index.Adjacent(ordinal, ELEM_ADJ_AfterEnd);
			if(m_index.Compare(after, m_range.first) <= 0)
			{
				Check(parts.before.Append(child));
			}
			else if(m_index.Compare(before, m_range.last) >= 0)
			{
				Check(parts.after.Append(child));
			}
			else if(m_index.Compare(m_range.first, before) <= 0 && m_index.Compare(after, m_range.last) <= 0)
			{
				Check(parts.selected.Append(child));
			}
			else if(m_index.Entry(ordinal).text)
			{
				Check(CutText(child, m_index.Entry(ordinal), parts));
			}
			else if(EditElement(child))
			{
				TritonDomRangeParts nested;
				Check(Collect(child, nested));
				// Keep the source ancestor on the unselected side. A new shell
				// carries the selected children without duplicating the source ID.
				Check(AppendPart(child, nested.selected, parts.selected, nested.before.Length() || nested.after.Length()));
				Check(AppendPart(child, nested.after, parts.after, nested.before.Length() > 0));
				Check(AppendPart(child, nested.before, parts.before, false));
			}
		}

	Cleanup:
		return hr;
	}
};

static HRESULT AppendEditParts (TArray<GumboNode*>& children, const TArray<GumboNode*>& parts)
{
	HRESULT hr = S_OK;
	for(sysint i = 0; i < parts.Length(); i++)
	{
		Check(children.Append(parts[i]));
	}

Cleanup:
	return hr;
}

static HRESULT CheckDomInsertion (const GumboNode* parent, const TArray<GumboNode*>& parts, const GumboNode* wrapperParent = NULL)
{
	HRESULT hr = S_OK;
	UINT depth = wrapperParent ? 1 : 0;
	for(const GumboNode* node = wrapperParent ? wrapperParent : parent; node; node = node->parent)
	{
		depth++;
	}
	for(sysint i = 0; i < parts.Length(); i++)
	{
		CheckIf(!AllowsEditChild(parent, parts[i]), E_INVALIDARG);
		CheckIf(depth + TritonDomDepth(parts[i]) > 256, HRESULT_FROM_WIN32(ERROR_STACK_OVERFLOW));
	}

Cleanup:
	return hr;
}

HRESULT CTritonDocument::MoveDomContents (const TritonBoundaryRange& range, const TritonBoundary& target)
{
	HRESULT hr;
	CTritonTextContent& content = *m_srTextContent;
	const CTritonBoundaryIndex& index = content.Boundaries();
	CTritonEditContext context(content);
	CTritonDomTransaction edit(*this);
	TritonBoundaryRange destination = {target, target};
	TritonDomRangeParts parts;
	TArray<GumboNode*> children;
	TritonDomEditResult placed = {0};
	TritonDomPoint point;
	const GumboNode* sourceRoot;
	const GumboNode* destinationRoot;
	CStackBSTR text;
	CStackBSTR prefix;
	CStackBSTR suffix;
	GumboNode* tail = NULL;
	Check(CheckDomEdit());
	Check(context.Resolve(range, &sourceRoot));
	Check(context.Resolve(destination, &destinationRoot));
	CheckIf(sourceRoot != destinationRoot, E_ACCESSDENIED);
	CheckIfIgnore(!index.Compare(range.first, range.last) ||
		(index.Compare(range.first, target) <= 0 && index.Compare(target, range.last) <= 0), S_OK);
	const TritonBoundaryNode& edge = *index.Resolve(target.node);
	// Inserting inside a text run already split by the extraction requires a
	// second relocation of that run. Keep the existing same-scope adapter for it.
	CheckIfIgnore(edge.text && target.offset && target.offset < edge.textLength &&
		(target.node == range.first.node || target.node == range.last.node), S_FALSE);
	GumboNode* source = CommonEditContainer(index, range);
	point.node = edge.dom;
	point.offset = target.offset;
	UINT first = min(content.TextAtBoundary(range.first), content.TextAtBoundary(target));
	UINT last = max(content.TextAtBoundary(range.last), content.TextAtBoundary(target));
	Check(edit.Begin());
	{
		CTritonDomRangePartition partition(edit, index, range, &point);
		Check(partition.Collect(source, parts));
	}
	CheckIfIgnore(!parts.selected.Length(), S_OK);
	Check(AppendEditParts(parts.before, parts.after));
	Check(edit.SetChildren(source, parts.before));
	GumboNode* node = const_cast<GumboNode*>(point.node);
	GumboNode* parent = node;
	UINT at = point.offset;
	if(EditText(node))
	{
		parent = node->parent;
		CheckIf(!parent, E_UNEXPECTED);
		at = node->index_within_parent;
		Check(EditTextValue(node, &text));
		CheckIf(point.offset > text.Length(), E_UNEXPECTED);
		if(point.offset)
		{
			at++;
			if(point.offset < text.Length())
			{
				prefix.Attach(SysAllocStringLen(text, point.offset));
				suffix.Attach(SysAllocStringLen(static_cast<BSTR>(text) + point.offset, text.Length() - point.offset));
				CheckAlloc(prefix);
				CheckAlloc(suffix);
				Check(edit.SetText(node, prefix));
				Check(CreateTritonEditText(edit.Arena(), suffix, &tail));
				TritonTextRelocation split = {target.node, point.offset, point.offset, {node, point.offset},
					{tail, 0}, {0}, false};
				Check(edit.textPositions.Append(split));
			}
		}
	}
	CheckIf(!EditElement(parent) || at > parent->v.element.children.length, E_UNEXPECTED);
	Check(CheckDomInsertion(parent, parts.selected));
	const GumboVector& existing = parent->v.element.children;
	for(UINT i = 0; i < at; i++)
	{
		Check(children.Append(EditChild(existing, i)));
	}
	placed.first.node = placed.last.node = parent;
	placed.first.offset = at;
	Check(AppendEditParts(children, parts.selected));
	placed.last.offset = static_cast<UINT>(children.Length());
	if(tail)
	{
		Check(children.Append(tail));
	}
	for(UINT i = at; i < existing.length; i++)
	{
		Check(children.Append(EditChild(existing, i)));
	}
	Check(edit.SetChildren(parent, children));
	hr = edit.Commit(first, last, placed);

Cleanup:
	return hr;
}

HRESULT CTritonDocument::WrapDomRange (const TritonBoundaryRange& range, IHTMLElement* element)
{
	HRESULT hr;
	CTritonTextContent& content = *m_srTextContent;
	const CTritonBoundaryIndex& index = content.Boundaries();
	CTritonEditContext context(content);
	CTritonDomTransaction edit(*this);
	TritonDomRangeParts parts;
	TritonDomEditResult placed = {0};
	const GumboNode* root;
	GumboNode* wrapper = NULL;
	Check(edit.StageWrapper(element, &wrapper));
	CheckIfIgnore(S_FALSE == hr || PhrasingChild(wrapper), S_FALSE);
	Check(CheckDomEdit());
	Check(context.Resolve(range, &root));
	GumboNode* parent = CommonEditContainer(index, range);
	CheckIf(!AllowsEditChild(parent, wrapper), E_INVALIDARG);
	const GumboVector& original = parent->v.element.children;
	for(UINT i = 0; i < original.length; i++)
	{
		GumboNode* child = EditChild(original, i);
		sysint ordinal = index.Find(child);
		if(index.Compare(range.first, index.Adjacent(ordinal, ELEM_ADJ_AfterEnd)) < 0 &&
			index.Compare(range.last, index.Adjacent(ordinal, ELEM_ADJ_BeforeBegin)) > 0)
		{
			CheckIf(!AllowsEditChild(wrapper, child), E_INVALIDARG);
		}
	}
	UINT first = content.TextAtBoundary(range.first);
	UINT last = content.TextAtBoundary(range.last);
	Check(edit.Begin());
	{
		CTritonDomRangePartition partition(edit, index, range);
		Check(partition.Collect(parent, parts));
	}
	CheckIfIgnore(!parts.selected.Length(), S_FALSE);
	Check(edit.SetChildren(wrapper, parts.selected));
	UINT depth = 0;
	for(const GumboNode* node = parent; node; node = node->parent)
	{
		depth++;
	}
	CheckIf(depth + TritonDomDepth(wrapper) > 256, HRESULT_FROM_WIN32(ERROR_STACK_OVERFLOW));
	placed.first.node = placed.last.node = parent;
	placed.first.offset = static_cast<UINT>(parts.before.Length());
	placed.last.offset = placed.first.offset + 1;
	Check(parts.before.Append(wrapper));
	Check(AppendEditParts(parts.before, parts.after));
	Check(edit.SetChildren(parent, parts.before));
	hr = edit.Commit(first, last, placed);

Cleanup:
	return hr;
}

HRESULT CTritonDocument::ReplaceDomFlowRange (const TritonBoundaryRange& range, const TArray<GumboNode*>& insertion,
	TritonBoundaryRange& result)
{
	HRESULT hr;
	CTritonTextContent& content = *m_srTextContent;
	const CTritonBoundaryIndex& index = content.Boundaries();
	CTritonDomTransaction edit(*this);
	TritonDomRangeParts parts;
	TritonDomEditResult placed = {0};
	GumboNode* parent = CommonEditContainer(index, range);
	// Insertion runs here after the shared range, protection and resource checks.
	// Let the contextual adapter handle fragments that need parser normalization.
	for(sysint i = 0; i < insertion.Length(); i++)
	{
		CheckIfIgnore(!AllowsEditChild(parent, insertion[i]), S_FALSE);
	}
	Check(CheckDomInsertion(parent, insertion));
	UINT first = content.TextAtBoundary(range.first);
	UINT last = content.TextAtBoundary(range.last);
	Check(edit.Begin());
	{
		CTritonDomRangePartition partition(edit, index, range);
		Check(partition.Collect(parent, parts));
	}
	placed.first.node = placed.last.node = parent;
	placed.first.offset = static_cast<UINT>(parts.before.Length());
	placed.last.offset = placed.first.offset + static_cast<UINT>(insertion.Length());
	for(sysint i = 0; i < edit.textPositions.Length(); i++)
	{
		TritonTextRelocation& change = edit.textPositions[i];
		if(change.left.node == change.preserved.node)
		{
			change.left = placed.first;
		}
		if(change.right.node == change.preserved.node)
		{
			change.right = placed.last;
		}
		change.preserved.node = NULL;
	}
	Check(AppendEditParts(parts.before, insertion));
	Check(AppendEditParts(parts.before, parts.after));
	Check(edit.SetChildren(parent, parts.before));
	Check(edit.Commit(first, last, placed));
	result = placed.range;

Cleanup:
	return hr;
}

static HRESULT NewEditElement (CTritonDomArena* arena, GumboTag tag, GumboNode** result)
{
	GumboNode* node = static_cast<GumboNode*>(arena->Allocate(sizeof(GumboNode)));
	if(!node)
	{
		return E_OUTOFMEMORY;
	}
	node->type = GUMBO_NODE_ELEMENT;
	node->v.element.tag = tag;
	node->v.element.tag_namespace = GUMBO_NAMESPACE_HTML;
	node->v.element.start_pos.offset = arena->NextTextPosition();
	*result = node;
	return S_OK;
}

static bool ParagraphLike (const GumboNode* node)
{
	GumboTag tag = node->v.element.tag;
	return GUMBO_TAG_P == tag || (GUMBO_TAG_H1 <= tag && tag <= GUMBO_TAG_H6) ||
		GUMBO_TAG_LI == tag || GUMBO_TAG_DT == tag || GUMBO_TAG_DD == tag;
}

static bool FlowBlock (const CTritonTextContent& content, const GumboNode* node)
{
	if(!EditElement(node))
	{
		return false;
	}
	sysint index = StyledDomIndex(content, node);
	if(index < 0)
	{
		return !PhrasingChild(node);
	}
	TritonCssDisplay display = content.GetElement(index).style.display;
	return CssBlock == display || CssListItem == display || CssTableCell == display ||
		CssTableCaption == display || CssFlex == display || CssGrid == display || !PhrasingChild(node);
}

static const GumboNode* LineContainer (const CTritonTextContent& content, const GumboNode* node, const GumboNode* root)
{
	while(node != root && !FlowBlock(content, node))
	{
		node = node->parent;
	}
	return node;
}

static UINT LineChildOffset (const TritonBoundary& boundary, const CTritonBoundaryIndex& index, const GumboNode* line, bool after)
{
	const GumboNode* node = index.Resolve(boundary.node)->dom;
	if(node == line)
	{
		return boundary.offset;
	}
	while(node->parent != line)
	{
		node = node->parent;
	}
	return node->index_within_parent + (after ? 1 : 0);
}

static HRESULT AddBlankLine (CTritonDomTransaction& edit, TArray<GumboNode*>& children)
{
	HRESULT hr;
	CStackBSTR blank(SLP(L"\xa0"));
	GumboNode* text;
	CheckAlloc(blank);
	Check(CreateTritonEditText(edit.Arena(), blank, &text));
	Check(children.Append(text));

Cleanup:
	return hr;
}

static bool HasLineMaterial (const GumboNode* node)
{
	if(EditText(node))
	{
		return *node->v.text.text && GUMBO_NODE_WHITESPACE != node->type;
	}
	if(!EditElement(node))
	{
		return false;
	}
	if(IsTritonVoidNode(node) || !PhrasingChild(node))
	{
		return true;
	}
	const GumboVector& children = node->v.element.children;
	for(UINT i = 0; i < children.length; i++)
	{
		if(HasLineMaterial(EditChild(children, i)))
		{
			return true;
		}
	}
	return false;
}

static HRESULT EnsureEditableLine (CTritonDomTransaction& edit, TArray<GumboNode*>& children, const TritonDomPoint* caret)
{
	HRESULT hr = S_OK;
	for(sysint i = 0; i < children.Length(); i++)
	{
		CheckIfIgnore(HasLineMaterial(children[i]), S_OK);
	}
	if(caret && caret->node)
	{
		GumboNode* container = const_cast<GumboNode*>(caret->node);
		TArray<GumboNode*> withPlaceholder;
		const GumboVector& current = container->v.element.children;
		for(UINT i = 0; i < current.length; i++)
		{
			Check(withPlaceholder.Append(EditChild(current, i)));
		}
		Check(AddBlankLine(edit, withPlaceholder));
		hr = edit.SetChildren(container, withPlaceholder);
	}
	else
	{
		hr = AddBlankLine(edit, children);
	}

Cleanup:
	return hr;
}

class CTritonLinePartition
{
	CTritonDomTransaction& m_edit;
	const CTritonBoundaryIndex& m_index;
	const TritonBoundaryRange& m_range;

	CTritonLinePartition& operator= (const CTritonLinePartition&);

	HRESULT PartitionText (GumboNode* node, const TritonBoundaryNode& entry, TArray<GumboNode*>& left,
		TArray<GumboNode*>& right, GumboNode* parent)
	{
		HRESULT hr;
		CStackBSTR value;
		CStackBSTR part;
		TritonTextRelocation relocation = {0};
		UINT first = entry.id == m_range.first.node ? m_range.first.offset : 0;
		UINT last = entry.id == m_range.last.node ? m_range.last.offset : entry.textLength;
		Check(EditTextValue(node, &value));
		CheckIf(last > value.Length(), E_UNEXPECTED);
		if(first)
		{
			part.Attach(SysAllocStringLen(value, first));
			CheckAlloc(part);
			Check(m_edit.SetText(node, part));
			Check(left.Append(node));
		}
		relocation.left.node = first ? node : parent;
		relocation.left.offset = first ? first : static_cast<UINT>(left.Length());
		GumboNode* tail = NULL;
		if(last < value.Length())
		{
			part.Attach(SysAllocStringLen(static_cast<BSTR>(value) + last, value.Length() - last));
			CheckAlloc(part);
			tail = node;
			if(first)
			{
				Check(CreateTritonEditText(m_edit.Arena(), part, &tail));
			}
			else
			{
				Check(m_edit.SetText(tail, part));
			}
			Check(right.Append(tail));
		}
		relocation.node = entry.id;
		relocation.first = first;
		relocation.last = last;
		relocation.right.node = tail;
		Check(m_edit.textPositions.Append(relocation));

	Cleanup:
		return hr;
	}

public:
	CTritonLinePartition (CTritonDomTransaction& edit, const CTritonBoundaryIndex& index, const TritonBoundaryRange& range) :
		m_edit(edit), m_index(index), m_range(range)
	{
	}

	HRESULT Collect (GumboNode* parent, UINT first, UINT last, TArray<GumboNode*>& left, TArray<GumboNode*>& right,
		TritonDomPoint& caret)
	{
		HRESULT hr = S_OK;
		const GumboVector& children = parent->v.element.children;
		for(UINT i = first; i < last; i++)
		{
			GumboNode* child = EditChild(children, i);
			sysint index = m_index.Find(child);
			const TritonBoundaryNode& entry = m_index.Entry(index);
			TritonBoundary before = m_index.Adjacent(index, ELEM_ADJ_BeforeBegin);
			TritonBoundary after = m_index.Adjacent(index, ELEM_ADJ_AfterEnd);
			if(entry.text && (m_range.first.node == entry.id || m_range.last.node == entry.id))
			{
				Check(PartitionText(child, entry, left, right, parent));
			}
			else if(m_index.Compare(after, m_range.first) <= 0)
			{
				Check(left.Append(child));
			}
			else if(m_index.Compare(before, m_range.last) >= 0)
			{
				Check(right.Append(child));
			}
			else if(EditElement(child))
			{
				bool keepLeft = m_index.Compare(before, m_range.first) < 0;
				bool keepRight = m_index.Compare(after, m_range.last) > 0;
				if(keepLeft || keepRight)
				{
					TArray<GumboNode*> prefix;
					TArray<GumboNode*> suffix;
					TritonDomPoint inside = {0};
					Check(Collect(child, 0, child->v.element.children.length, prefix, suffix, inside));
					if(keepLeft)
					{
						Check(m_edit.SetChildren(child, prefix));
						Check(left.Append(child));
					}
					if(keepRight)
					{
						GumboNode* tail = child;
						if(keepLeft)
						{
							Check(CloneTritonDomShell(m_edit.Arena(), child, &tail));
						}
						Check(m_edit.SetChildren(tail, suffix));
						Check(right.Append(tail));
						caret.node = inside.node && inside.node != child ? inside.node : tail;
						caret.offset = inside.offset;
					}
				}
			}
		}

	Cleanup:
		return hr;
	}
};

HRESULT CTritonDocument::SplitDomLine (const TritonBoundaryRange& range, bool trailing, TritonBoundary& caret)
{
	TritonBoundaryRange placed;
	HRESULT hr = SplitEditLine(range, trailing, NULL, placed);
	if(S_OK == hr)
	{
		caret = placed.last;
	}
	return hr;
}

HRESULT CTritonDocument::SplitEditLine (const TritonBoundaryRange& range, bool trailing, const TArray<GumboNode*>* insertion,
	TritonBoundaryRange& result)
{
	HRESULT hr;
	CTritonTextContent& content = *m_srTextContent;
	const CTritonBoundaryIndex& index = content.Boundaries();
	CTritonEditContext context(content);
	CTritonDomTransaction edit(*this);
	TritonDomEditResult placed = {0};
	TArray<GumboNode*> left;
	TArray<GumboNode*> right;
	TArray<GumboNode*> siblings;
	const GumboNode* root;
	Check(CheckDomEdit());
	Check(context.Resolve(range, &root));
	const TritonBoundaryNode& first = *index.Resolve(range.first.node);
	const TritonBoundaryNode& last = *index.Resolve(range.last.node);
	GumboNode* line = const_cast<GumboNode*>(LineContainer(content, first.dom, root));
	CheckIfIgnore(line != LineContainer(content, last.dom, root), S_FALSE);
	const TritonStyledElement& style = content.GetElement(StyledDomIndex(content, line));
	CheckIfIgnore(CssPre == style.style.whiteSpace || CssPreWrap == style.style.whiteSpace, S_FALSE);
	bool replace = line != root && ParagraphLike(line);
	GumboNode* parent = replace ? line->parent : line;
	if(insertion)
	{
		for(sysint i = 0; i < insertion->Length(); i++)
		{
			CheckIf(!AllowsEditChild(parent, (*insertion)[i]), E_INVALIDARG);
		}
	}
	const GumboVector& children = line->v.element.children;
	UINT begin = 0;
	UINT end = children.length;
	sysint atomic = -1;
	bool after = false;
	if(!replace)
	{
		begin = LineChildOffset(range.first, index, line, false);
		end = LineChildOffset(range.last, index, line, true);
		while(begin && !FlowBlock(content, EditChild(children, begin - 1)))
		{
			begin--;
		}
		while(end < children.length && !FlowBlock(content, EditChild(children, end)))
		{
			end++;
		}
		if(!index.Compare(range.first, range.last))
		{
			atomic = content.AtomicNeighbor(range.first, trailing, after);
		}
	}
	UINT textStart = content.TextAtBoundary(range.first);
	UINT textEnd = content.TextAtBoundary(range.last);
	Check(edit.Begin());
	GumboNode* leading = line;
	GumboNode* following;
	if(replace)
	{
		Check(CloneTritonDomShell(edit.Arena(), line, &following));
	}
	else
	{
		Check(NewEditElement(edit.Arena(), GUMBO_TAG_P, &leading));
		Check(NewEditElement(edit.Arena(), GUMBO_TAG_P, &following));
		CheckIfIgnore(!AllowsEditChild(parent, following), S_FALSE);
	}
	bool emptyRun = !replace && begin == end;
	bool replacesRoot = line == root && first.dom == line &&
		range.last.node == first.id && !range.first.offset && range.last.offset == children.length &&
		range.first.offset != range.last.offset;
	if(!emptyRun || atomic < 0)
	{
		CTritonLinePartition split(edit, index, range);
		Check(split.Collect(line, begin, end, left, right, placed.last));
		if(!insertion && !replacesRoot)
		{
			Check(EnsureEditableLine(edit, left, NULL));
		}
	}
	bool keepLeading = (!emptyRun || atomic < 0) && !replacesRoot && (!insertion || left.Length() || replace);
	bool keepFollowing = !insertion || right.Length();
	if(keepLeading)
	{
		Check(edit.SetChildren(leading, left));
	}
	if(!insertion)
	{
		Check(EnsureEditableLine(edit, right, &placed.last));
	}
	if(keepFollowing)
	{
		Check(edit.SetChildren(following, right));
	}
	const GumboVector& source = parent->v.element.children;
	UINT at = replace ? line->index_within_parent : begin;
	UINT skip = replace ? at + 1 : end;
	for(UINT i = 0; i < at; i++)
	{
		Check(siblings.Append(EditChild(source, i)));
	}
	if(keepLeading)
	{
		Check(siblings.Append(leading));
	}
	if(insertion)
	{
		placed.first.node = placed.last.node = parent;
		placed.first.offset = static_cast<UINT>(siblings.Length());
		for(sysint i = 0; i < insertion->Length(); i++)
		{
			Check(siblings.Append((*insertion)[i]));
		}
		placed.last.offset = static_cast<UINT>(siblings.Length());
	}
	if(keepFollowing)
	{
		Check(siblings.Append(following));
	}
	if(!insertion && emptyRun && atomic >= 0 && !after)
	{
		placed.last.node = parent;
		placed.last.offset = static_cast<UINT>(siblings.Length());
	}
	else if(!insertion && !placed.last.node)
	{
		placed.last.node = following;
		placed.last.offset = 0;
	}
	for(UINT i = skip; i < source.length; i++)
	{
		Check(siblings.Append(EditChild(source, i)));
	}
	Check(edit.SetChildren(parent, siblings));
	if(!insertion)
	{
		placed.first = placed.last;
	}
	for(sysint i = 0; i < edit.textPositions.Length(); i++)
	{
		TritonTextRelocation& relocation = edit.textPositions[i];
		if(!relocation.right.node)
		{
			relocation.right = placed.last;
		}
	}
	Check(edit.Commit(textStart, textEnd, placed));
	result = placed.range;

Cleanup:
	return hr;
}

static const GumboNode* DeletionScope (const GumboNode* node, const GumboNode* root)
{
	for(; node != root; node = node->parent)
	{
		if(EditElement(node) && GUMBO_NAMESPACE_HTML == node->v.element.tag_namespace)
		{
			GumboTag tag = node->v.element.tag;
			if(GUMBO_TAG_TD == tag || GUMBO_TAG_TH == tag || GUMBO_TAG_CAPTION == tag)
			{
				return node;
			}
		}
	}
	return root;
}

static const GumboNode* NeighborNode (const CTritonBoundaryIndex& index, const TritonBoundary& boundary,
	const GumboNode* limit, bool backwards)
{
	const TritonBoundaryNode& entry = *index.Resolve(boundary.node);
	const GumboNode* node = entry.dom;
	UINT offset = boundary.offset;
	if(entry.text)
	{
		if((backwards && offset) || (!backwards && offset < entry.textLength))
		{
			return node;
		}
		offset = node->index_within_parent + (backwards ? 0 : 1);
		node = node->parent;
	}
	while(node)
	{
		const GumboVector& children = node->v.element.children;
		while(backwards ? offset != 0 : offset < children.length)
		{
			const GumboNode* child = EditChild(children, backwards ? --offset : offset++);
			if(GUMBO_NODE_COMMENT != child->type && GUMBO_NODE_WHITESPACE != child->type)
			{
				return child;
			}
		}
		if(node == limit)
		{
			break;
		}
		offset = node->index_within_parent + (backwards ? 0 : 1);
		node = node->parent;
	}
	return NULL;
}

static bool LinePlaceholder (const GumboNode* node)
{
	if(EditText(node))
	{
		PCSTR text = node->v.text.text;
		return !*text || 0 == lstrcmpA(text, "\xc2\xa0") || GUMBO_NODE_WHITESPACE == node->type;
	}
	if(!EditElement(node))
	{
		return false;
	}
	if(ProtectedDom(node) || EditPermission(node) >= 0 || (!PhrasingChild(node) && !ParagraphLike(node)))
	{
		return false;
	}
	const GumboVector& children = node->v.element.children;
	if(!children.length)
	{
		// An explicit break is content, unlike the NBSP used for an empty line.
		switch(node->v.element.tag)
		{
		case GUMBO_TAG_BR:
		case GUMBO_TAG_IMG: case GUMBO_TAG_INPUT: case GUMBO_TAG_IFRAME: case GUMBO_TAG_OBJECT:
		case GUMBO_TAG_EMBED: case GUMBO_TAG_VIDEO: case GUMBO_TAG_AUDIO:
			return false;
		}
	}
	for(UINT i = 0; i < children.length; i++)
	{
		if(!LinePlaceholder(EditChild(children, i)))
		{
			return false;
		}
	}
	return true;
}

static TritonBoundary ElementEdge (const CTritonBoundaryIndex& index, const GumboNode* node, bool after)
{
	return index.Adjacent(index.Find(node), after ? ELEM_ADJ_AfterEnd : ELEM_ADJ_BeforeBegin);
}

static bool BlockObject (const CTritonTextContent& content, const GumboNode* node)
{
	sysint element = StyledDomIndex(content, node);
	return element >= 0 && content.IsAtomicElement(element) && FlowBlock(content, node);
}

static bool MergeableLine (const CTritonTextContent& content, const GumboNode* node)
{
	if(ParagraphLike(node))
	{
		return true;
	}
	if(GUMBO_TAG_DIV != node->v.element.tag)
	{
		return false;
	}
	const GumboVector& children = node->v.element.children;
	for(UINT i = 0; i < children.length; i++)
	{
		if(FlowBlock(content, EditChild(children, i)))
		{
			return false;
		}
	}
	return true;
}

static bool JoinableLines (const CTritonTextContent& content, const GumboNode* left, const GumboNode* right)
{
	return left->parent == right->parent && EditElement(left) && EditElement(right) &&
		MergeableLine(content, left) && MergeableLine(content, right) && left->v.element.tag == right->v.element.tag;
}

static HRESULT MergeDomLines (CTritonDomTransaction& edit, GumboNode* left, GumboNode* right, bool placeholders, UINT* join)
{
	HRESULT hr = S_OK;
	TArray<GumboNode*> merged;
	TArray<GumboNode*> siblings;
	TArray<GumboNode*> empty;
	GumboNode* parent = left->parent;
	const GumboVector& prefix = left->v.element.children;
	const GumboVector& suffix = right->v.element.children;
	bool leftBlank = placeholders && LinePlaceholder(left);
	bool rightBlank = placeholders && LinePlaceholder(right);
	if(!leftBlank || rightBlank)
	{
		for(UINT i = 0; i < prefix.length; i++)
		{
			Check(merged.Append(EditChild(prefix, i)));
		}
	}
	UINT seam = static_cast<UINT>(merged.Length());
	if(!rightBlank)
	{
		for(UINT i = 0; i < suffix.length; i++)
		{
			Check(merged.Append(EditChild(suffix, i)));
		}
	}
	const GumboVector& source = parent->v.element.children;
	for(UINT i = 0; i < source.length; i++)
	{
		if(i <= static_cast<UINT>(left->index_within_parent) || i > static_cast<UINT>(right->index_within_parent))
		{
			Check(siblings.Append(EditChild(source, i)));
		}
	}
	Check(edit.SetChildren(right, empty));
	Check(edit.SetChildren(left, merged));
	Check(edit.SetChildren(parent, siblings));
	for(sysint i = 0; i < edit.textPositions.Length(); i++)
	{
		TritonTextRelocation& relocation = edit.textPositions[i];
		TritonDomPoint* points[] = {&relocation.left, &relocation.right};
		for(UINT j = 0; j < ARRAYSIZE(points); j++)
		{
			if(points[j]->node == right)
			{
				points[j]->node = left;
				points[j]->offset += seam;
			}
		}
	}
	if(join)
	{
		*join = seam;
	}

Cleanup:
	return hr;
}

static HRESULT JoinDomLines (CTritonDocument& document, GumboNode* left, GumboNode* right, TritonBoundary& caret)
{
	HRESULT hr;
	const CTritonTextContent& content = *document.GetTextContent();
	const CTritonBoundaryIndex& index = content.Boundaries();
	CTritonDomTransaction edit(document);
	TritonBoundaryRange selection = {ElementEdge(index, left, false), ElementEdge(index, right, true)};
	TritonDomEditResult placed = {0};
	UINT first = content.TextAtBoundary(selection.first);
	UINT last = content.TextAtBoundary(selection.last);
	Check(document.CheckEditRange(selection));
	Check(edit.Begin());
	Check(MergeDomLines(edit, left, right, true, &placed.last.offset));
	placed.last.node = left;
	placed.first = placed.last;
	Check(edit.Commit(first, last, placed));
	caret = placed.range.last;

Cleanup:
	return hr;
}

HRESULT CTritonDocument::DeleteDomUnit (bool backwards, TritonBoundaryRange& range, TritonBoundary& caret)
{
	HRESULT hr;
	const CTritonTextContent& content = *m_srTextContent;
	const CTritonBoundaryIndex& index = content.Boundaries();
	CTritonEditContext context(content);
	const GumboNode* root;
	CTritonGraphemeMap clusters;
	CStackBSTR value;
	Check(CheckDomEdit());
	Check(context.Resolve(range, &root));
	const GumboNode* node = index.Resolve(range.first.node)->dom;
	const GumboNode* scope = DeletionScope(node, root);
	const GumboNode* unit = NeighborNode(index, range.first, scope, backwards);
	const GumboNode* line = LineContainer(content, node, root);
	if(unit && EditElement(unit) && GUMBO_NAMESPACE_HTML == unit->v.element.tag_namespace &&
		GUMBO_TAG_TABLE == unit->v.element.tag && (backwards || node == unit->parent))
	{
		// A search from the start of a following block can climb out of that
		// block. Only a caret on the table's own line can delete it backwards.
		CheckIfIgnore(backwards && LineContainer(content, unit->parent, root) != line, S_FALSE);
		sysint element = StyledDomIndex(content, unit);
		CheckIfIgnore(element < 0, S_FALSE);
		const TritonComputedStyle& style = content.GetElement(element).style;
		CheckIfIgnore(CssNone == style.display || style.fVisibilityHidden, S_FALSE);
		// A table is removable at its outer boundary and still editable inside its cells.
		TritonBoundaryRange table = {ElementEdge(index, unit, false), ElementEdge(index, unit, true)};
		TritonBoundaryRange removed;
		TritonDomPoint landing = {0};
		if(node == unit->parent)
		{
			const GumboNode* adjacent = NeighborNode(index, backwards ? table.first : table.last, scope, backwards);
			if(adjacent && (EditText(adjacent) || (EditElement(adjacent) && MergeableLine(content, adjacent))))
			{
				const TritonBoundaryNode& entry = index.Entry(index.Find(adjacent));
				TritonDomPoint point = {adjacent, backwards ? (entry.text ? entry.textLength : entry.children) : 0};
				TritonBoundary boundary;
				if(index.FromDom(point, boundary) && root == context.RootAt(boundary))
				{
					landing = point;
				}
			}
		}
		Check(ReplaceDomRange(table, NULL, false, removed));
		if(S_OK == hr)
		{
			caret = m_srSelection->FocusBoundary();
			if(landing.node)
			{
				TritonBoundary boundary;
				if(m_srTextContent->Boundaries().FromDom(landing, boundary))
				{
					caret = boundary;
				}
			}
		}
		goto Cleanup;
	}
	bool partOfLine = line != root && ParagraphLike(line);
	if(unit && partOfLine && LinePlaceholder(line) && !backwards)
	{
		const GumboNode* following = NeighborNode(index, ElementEdge(index, line, true), scope, false);
		if(BlockObject(content, following))
		{
			range.first = ElementEdge(index, line, false);
			range.last = ElementEdge(index, line, true);
			hr = S_FALSE;
			goto Cleanup;
		}
	}
	bool after;
	sysint atom = content.AtomicNeighbor(range.first, m_srSelection->IsTrailing(), after);
	if(atom >= 0 && after && !backwards && (!unit || FlowBlock(content, unit)) &&
		BlockObject(content, content.GetElement(atom).node))
	{
		unit = content.GetElement(atom).node;
	}
	if(unit && line != root && JoinableLines(content, line, unit))
	{
		GumboNode* left = const_cast<GumboNode*>(backwards ? unit : line);
		GumboNode* right = const_cast<GumboNode*>(backwards ? line : unit);
		hr = JoinDomLines(*this, left, right, caret);
		goto Cleanup;
	}
	if(!backwards && unit && BlockObject(content, unit))
	{
		const GumboNode* preceding = NeighborNode(index, range.first, scope, true);
		if(preceding && EditElement(preceding) && GUMBO_TAG_BR == preceding->v.element.tag && preceding->parent == unit->parent)
		{
			unit = preceding;
		}
		else if(node != unit->parent && (atom < 0 || !after))
		{
			hr = S_FALSE;
			goto Cleanup;
		}
	}
	if(unit && FlowBlock(content, unit) && !BlockObject(content, unit))
	{
		hr = S_FALSE;
		goto Cleanup;
	}
	while(unit && EditElement(unit))
	{
		CheckIf(ProtectedDom(unit) || EditPermission(unit) >= 0, E_ACCESSDENIED);
		sysint element = StyledDomIndex(content, unit);
		if(GUMBO_TAG_BR == unit->v.element.tag || (element >= 0 && content.IsAtomicElement(element)))
		{
			range.first = ElementEdge(index, unit, false);
			range.last = ElementEdge(index, unit, true);
			hr = S_FALSE;
			goto Cleanup;
		}
		const GumboVector& children = unit->v.element.children;
		unit = children.length ? EditChild(children, backwards ? children.length - 1 : 0) : NULL;
	}
	if(unit && EditText(unit))
	{
		Check(EditTextValue(unit, &value));
		UINT at = node == unit ? range.first.offset : (backwards ? value.Length() : 0);
		Check(clusters.Build(value, value.Length()));
		TritonDomPoint start = {unit, backwards ? clusters.Move(at, false) : at};
		TritonDomPoint end = {unit, backwards ? at : clusters.Move(at, true)};
		CheckIf(!index.FromDom(start, range.first) || !index.FromDom(end, range.last), E_UNEXPECTED);
	}
	hr = S_FALSE;

Cleanup:
	return hr;
}

bool CTritonDocument::CanDeleteDomUnit (const CTritonSelection& selection) const
{
	const CTritonTextContent& content = *m_srTextContent;
	const CTritonBoundaryIndex& index = content.Boundaries();
	TritonBoundaryRange range;
	selection.OrderedBoundaries(range.first, range.last);
	CTritonEditContext context(content);
	const GumboNode* root;
	if(FAILED(context.Resolve(range, &root)))
	{
		return false;
	}
	const GumboNode* scope = DeletionScope(index.Resolve(range.first.node)->dom, root);
	bool after;
	return NeighborNode(index, range.first, scope, false) || content.AtomicNeighbor(range.first, selection.IsTrailing(), after) >= 0;
}

bool CTritonDocument::PrepareEditLine (TritonBoundaryRange& range, bool deleting) const
{
	const CTritonTextContent& content = *m_srTextContent;
	const CTritonBoundaryIndex& index = content.Boundaries();
	const TritonBoundaryNode* start = index.Resolve(range.first.node);
	if(!start || (!deleting && start->text && !LinePlaceholder(start->dom)))
	{
		return false;
	}
	const GumboNode* root;
	CTritonEditContext context(content);
	if(FAILED(context.Resolve(range, &root)))
	{
		return false;
	}
	const GumboNode* line = LineContainer(content, start->dom, root);
	if(line == root || !ParagraphLike(line) || line != LineContainer(content, index.Resolve(range.last.node)->dom, root))
	{
		return false;
	}
	if(deleting)
	{
		if(!index.Compare(range.first, range.last) || NeighborNode(index, range.first, line, true) ||
			NeighborNode(index, range.last, line, false))
		{
			return false;
		}
		return true;
	}
	else if(index.Compare(range.first, range.last) || !LinePlaceholder(line))
	{
		return false;
	}
	const TritonBoundaryNode& owner = *index.Resolve(range.first.node);
	if(owner.text)
	{
		range.first.offset = 0;
		range.last.offset = owner.textLength;
	}
	else
	{
		sysint entry = index.Find(owner.dom);
		range.first = index.Adjacent(entry, ELEM_ADJ_AfterBegin);
		range.last = index.Adjacent(entry, ELEM_ADJ_BeforeEnd);
	}
	return true;
}

class CTritonInlineFormat
{
	CTritonDomTransaction& m_edit;
	const CTritonBoundaryIndex& m_index;
	const TritonBoundaryRange& m_range;
	GumboNode* m_wrapper;
	const GumboAttribute* m_href;

	CTritonInlineFormat& operator= (const CTritonInlineFormat&);

	bool Intersects (sysint entry) const
	{
		return m_index.Compare(m_range.first, m_index.Adjacent(entry, ELEM_ADJ_AfterEnd)) < 0 &&
			m_index.Compare(m_range.last, m_index.Adjacent(entry, ELEM_ADJ_BeforeBegin)) > 0;
	}

	HRESULT SetLinkAttributes (GumboNode* anchor, const GumboAttribute* href, bool cloned)
	{
		HRESULT hr;
		TArray<GumboAttribute*> revised;
		const GumboVector& attributes = anchor->v.element.attributes;
		for(UINT i = 0; i < attributes.length; i++)
		{
			GumboAttribute* attribute = static_cast<GumboAttribute*>(attributes.data[i]);
			if(lstrcmpiA(attribute->name, "href") && (!cloned || lstrcmpiA(attribute->name, "name")))
			{
				Check(revised.Append(attribute));
			}
		}
		if(href)
		{
			GumboAttribute* destination = static_cast<GumboAttribute*>(m_edit.Arena()->Allocate(sizeof(GumboAttribute)));
			CheckAlloc(destination);
			*destination = *href;
			Check(revised.Append(destination));
		}
		Check(m_edit.SetElement(anchor, GUMBO_TAG_A, &revised));

	Cleanup:
		return hr;
	}

	HRESULT Relink (GumboNode* anchor, sysint entry, TArray<GumboNode*>& revised)
	{
		HRESULT hr = S_OK;
		const GumboAttribute* previous = gumbo_get_attribute(&anchor->v.element.attributes, "href");
		TritonDomRangeParts parts;
		GumboNode* selected = anchor;
		GumboNode* tail = anchor;
		bool text = false;
		bool phrasing = true;
		CheckIfIgnore(previous && !lstrcmpA(previous->value, m_href->value), revised.Append(anchor));
		for(sysint i = entry + 1; i < m_index.Entry(entry).after; i++)
		{
			const TritonBoundaryNode& node = m_index.Entry(i);
			text |= node.text && node.textLength && Intersects(i);
			phrasing &= PhrasingChild(node.dom);
		}
		CheckIfIgnore(!text, revised.Append(anchor));
		if(m_index.Compare(m_range.first, m_index.Adjacent(entry, ELEM_ADJ_AfterBegin)) <= 0 &&
			m_index.Compare(m_index.Adjacent(entry, ELEM_ADJ_BeforeEnd), m_range.last) <= 0)
		{
			Check(SetLinkAttributes(anchor, m_href, false));
			Check(revised.Append(anchor));
			changed = true;
			goto Cleanup;
		}
		// A transparent anchor can enclose flow content. Splitting that anchor
		// must never split its paragraphs or quotes as a side effect.
		CheckIf(!phrasing, OLECMDERR_E_DISABLED);
		{
			CTritonDomRangePartition partition(m_edit, m_index, m_range);
			Check(partition.Collect(anchor, parts));
		}
		CheckIfIgnore(!parts.selected.Length(), revised.Append(anchor));
		if(parts.before.Length() || parts.after.Length())
		{
			Check(CloneTritonDomShell(m_edit.Arena(), anchor, &selected));
		}
		if(parts.before.Length())
		{
			Check(m_edit.SetChildren(anchor, parts.before));
			Check(revised.Append(anchor));
			if(parts.after.Length())
			{
				Check(CloneTritonDomShell(m_edit.Arena(), anchor, &tail));
				Check(SetLinkAttributes(tail, previous, true));
			}
		}
		Check(SetLinkAttributes(selected, m_href, selected != anchor));
		Check(m_edit.SetChildren(selected, parts.selected));
		Check(revised.Append(selected));
		if(parts.after.Length())
		{
			Check(m_edit.SetChildren(tail, parts.after));
			Check(revised.Append(tail));
		}
		if(selected != anchor)
		{
			TritonSplitContainer split = {parts.before.Length() ? anchor : selected, parts.after.Length() ? tail : selected};
			Check(m_edit.splitContainers.Add(m_index.Entry(entry).id, split));
		}
		changed = true;

	Cleanup:
		return hr;
	}

	HRESULT WrapText (GumboNode* parent, GumboNode* node, const TritonBoundaryNode& entry, TArray<GumboNode*>& result)
	{
		HRESULT hr;
		CStackBSTR value;
		CStackBSTR part;
		TArray<GumboNode*> content;
		TritonTextRelocation relocation = {0};
		UINT first = entry.id == m_range.first.node ? m_range.first.offset : 0;
		UINT last = entry.id == m_range.last.node ? m_range.last.offset : entry.textLength;
		GumboNode* shell;
		GumboNode* selected = node;
		GumboNode* tail = NULL;
		if(first == last || !AllowsEditChild(parent, m_wrapper))
		{
			hr = result.Append(node);
			goto Cleanup;
		}
		Check(EditTextValue(node, &value));
		CheckIf(last > value.Length(), E_UNEXPECTED);
		if(first)
		{
			part.Attach(SysAllocStringLen(value, first));
			CheckAlloc(part);
			Check(m_edit.SetText(node, part));
			Check(result.Append(node));
			part.Attach(SysAllocStringLen(static_cast<BSTR>(value) + first, last - first));
			CheckAlloc(part);
			Check(CreateTritonEditText(m_edit.Arena(), part, &selected));
		}
		else if(last < value.Length())
		{
			part.Attach(SysAllocStringLen(value, last));
			CheckAlloc(part);
			Check(m_edit.SetText(node, part));
		}
		Check(CloneTritonDomShell(m_edit.Arena(), m_wrapper, &shell));
		Check(content.Append(selected));
		Check(m_edit.SetChildren(shell, content));
		Check(result.Append(shell));
		if(last < value.Length())
		{
			part.Attach(SysAllocStringLen(static_cast<BSTR>(value) + last, value.Length() - last));
			CheckAlloc(part);
			Check(CreateTritonEditText(m_edit.Arena(), part, &tail));
			Check(result.Append(tail));
		}
		relocation.node = entry.id;
		relocation.first = first;
		relocation.last = last;
		relocation.left.node = node;
		relocation.left.offset = first;
		relocation.right.node = tail ? tail : selected;
		relocation.right.offset = tail ? 0 : last - first;
		relocation.preserved.node = selected;
		Check(m_edit.textPositions.Append(relocation));
		changed = true;

	Cleanup:
		return hr;
	}

public:
	bool changed;

	CTritonInlineFormat (CTritonDomTransaction& edit, const CTritonBoundaryIndex& index, const TritonBoundaryRange& range,
		GumboNode* wrapper) :
		m_edit(edit), m_index(index), m_range(range), m_wrapper(wrapper),
		m_href(GUMBO_TAG_A == wrapper->v.element.tag ? gumbo_get_attribute(&wrapper->v.element.attributes, "href") : NULL), changed(false)
	{
	}

	HRESULT Apply (GumboNode* root)
	{
		HRESULT hr;
		if(m_href)
		{
			for(const GumboNode* node = root; node && EditElement(node); node = node->parent)
			{
				if(GUMBO_NAMESPACE_HTML == node->v.element.tag_namespace && GUMBO_TAG_A == node->v.element.tag)
				{
					// An editing root within a link cannot split that link in its parent document scope.
					CheckIf(node != root, E_ACCESSDENIED);
					sysint entry = m_index.Find(node);
					CheckIf(m_index.Compare(m_range.first, m_index.Adjacent(entry, ELEM_ADJ_AfterBegin)) > 0 ||
						m_index.Compare(m_index.Adjacent(entry, ELEM_ADJ_BeforeEnd), m_range.last) > 0, OLECMDERR_E_DISABLED);
					TArray<GumboNode*> retained;
					hr = Relink(root, entry, retained);
					goto Cleanup;
				}
			}
		}
		hr = Visit(root);

	Cleanup:
		return hr;
	}

	HRESULT Visit (GumboNode* parent)
	{
		HRESULT hr = S_OK;
		TArray<GumboNode*> revised;
		const GumboVector& children = parent->v.element.children;
		for(UINT i = 0; i < children.length; i++)
		{
			GumboNode* child = EditChild(children, i);
			sysint entry = m_index.Find(child);
			if(Intersects(entry))
			{
				if(EditText(child))
				{
					Check(WrapText(parent, child, m_index.Entry(entry), revised));
					continue;
				}
				if(EditElement(child))
				{
					if(m_href && GUMBO_NAMESPACE_HTML == child->v.element.tag_namespace && GUMBO_TAG_A == child->v.element.tag)
					{
						Check(Relink(child, entry, revised));
						continue;
					}
					if(!m_href || GUMBO_NAMESPACE_HTML == child->v.element.tag_namespace)
					{
						Check(Visit(child));
					}
				}
			}
			Check(revised.Append(child));
		}
		Check(m_edit.SetChildren(parent, revised));

	Cleanup:
		return hr;
	}
};

HRESULT CTritonDocument::FormatDomRange (const TritonBoundaryRange& range, BSTR wrapper)
{
	HRESULT hr;
	CTritonTextContent& content = *m_srTextContent;
	const CTritonBoundaryIndex& index = content.Boundaries();
	CTritonEditContext context(content);
	CTritonDomTransaction edit(*this);
	TArray<GumboNode*> shells;
	const GumboNode* root;
	Check(CheckDomEdit());
	Check(context.Resolve(range, &root));
	const GumboNode* body = content.GetElement(content.GetBodyIndex()).node;
	Check(ParseTritonDomChildren(edit.Arena(), wrapper, true, body, shells));
	CheckIf(shells.Length() != 1 || !EditElement(shells[0]), E_INVALIDARG);
	UINT first = content.TextAtBoundary(range.first);
	UINT last = content.TextAtBoundary(range.last);
	Check(edit.Begin());
	{
		CTritonInlineFormat format(edit, index, range, shells[0]);
		Check(format.Apply(const_cast<GumboNode*>(root)));
		CheckIfIgnore(!format.changed, S_OK);
	}
	Check(edit.CommitFormatting(first, last));

Cleanup:
	return hr;
}

static bool IsParagraphTag (GumboTag tag)
{
	return GUMBO_TAG_P == tag || GUMBO_TAG_PRE == tag || (GUMBO_TAG_H1 <= tag && tag <= GUMBO_TAG_H6);
}

static bool IsParagraph (const CTritonTextContent& content, const GumboNode* node)
{
	GumboTag tag = node->v.element.tag;
	if(IsParagraphTag(tag))
	{
		return true;
	}
	if(GUMBO_TAG_DIV != tag)
	{
		return false;
	}
	const GumboVector& children = node->v.element.children;
	for(UINT i = 0; i < children.length; i++)
	{
		if(FlowBlock(content, EditChild(children, i)))
		{
			return false;
		}
	}
	return true;
}

static HRESULT NewFormattingElement (CTritonDomTransaction& edit, GumboTag tag, GumboNode** node)
{
	HRESULT hr = S_OK;
	*node = static_cast<GumboNode*>(edit.Arena()->Allocate(sizeof(GumboNode)));
	CheckAlloc(*node);
	(*node)->type = GUMBO_NODE_ELEMENT;
	(*node)->v.element.tag_namespace = GUMBO_NAMESPACE_HTML;
	(*node)->v.element.tag = tag;
	(*node)->v.element.start_pos.offset = edit.Arena()->NextTextPosition();

Cleanup:
	return hr;
}

static bool IsQuoteIndentation (TritonQuoteEdit quoteEdit)
{
	return TritonQuoteIndent == quoteEdit || TritonQuoteOutdent == quoteEdit;
}

static bool IsListTag (GumboTag tag)
{
	return GUMBO_TAG_OL == tag || GUMBO_TAG_UL == tag;
}

static HRESULT SetParagraphAlignment (CTritonDomTransaction& edit, GumboNode* paragraph, TritonCssAlignment alignment);

class CTritonParagraphFormat
{
	struct QuotePart
	{
		GumboNode* node;
		bool lift;
	};

	struct QuoteLift
	{
		GumboNode* quote;
		bool split;
	};

	const CTritonTextContent& m_content;
	const CTritonBoundaryIndex& m_index;
	const TritonBoundaryRange& m_range;
	CTritonEditContext m_context;
	CTritonDomTransaction* m_edit;
	GumboTag m_tag;
	bool m_caret;
	bool m_trailing;
	const GumboNode* m_unquoteRoot;
	TritonQuoteEdit m_quoteEdit;
	TritonCssAlignment m_alignment;
	bool m_snapshotPending;
	TMap<ULONG_PTR, QuoteLift> m_unquoteParts;

	CTritonParagraphFormat& operator= (const CTritonParagraphFormat&);

	bool Intersects (const TritonBoundary& first, const TritonBoundary& last) const
	{
		if(m_caret)
		{
			LONG leading = m_index.Compare(first, m_range.first);
			LONG trailing = m_index.Compare(m_range.first, last);
			return (0 == leading && 0 == trailing) ||
				(m_trailing ? leading < 0 && trailing <= 0 : leading <= 0 && trailing < 0);
		}
		return m_index.Compare(m_range.first, last) < 0 && m_index.Compare(first, m_range.last) < 0;
	}

	bool AtRunEdge (const TritonBoundary& boundary, sysint parent, UINT edge, bool trailing) const
	{
		const TritonBoundaryNode* node = m_index.Resolve(boundary.node);
		UINT offset = boundary.offset;
		while(node != &m_index.Entry(parent))
		{
			UINT limit = node->text ? node->textLength : node->children;
			if(node->parent < 0 || offset != (trailing ? limit : 0))
			{
				return false;
			}
			offset = node->ordinal + (trailing ? 1 : 0);
			node = &m_index.Entry(node->parent);
		}
		return offset == edge;
	}

	bool SelectsRun (sysint parent, UINT first, UINT last) const
	{
		// An endpoint at the first or last caret stop may be inside inline
		// formatting without selecting any of the paragraph's contents.
		return m_caret ||
			(!AtRunEdge(m_range.last, parent, first, false) && !AtRunEdge(m_range.first, parent, last, true));
	}

	bool EligibleElement (const GumboNode* node) const
	{
		if(!EditElement(node) || GUMBO_NAMESPACE_HTML != node->v.element.tag_namespace ||
			ProtectedDom(node) || EditPermission(node) >= 0 || IsTritonVoidNode(node))
		{
			return false;
		}
		sysint styled = StyledDomIndex(m_content, node);
		if(styled < 0)
		{
			return false;
		}
		const TritonStyledElement& element = m_content.GetElement(styled);
		return CssNone != element.style.display && element.iFrame < 0 && element.iField < 0;
	}

	bool SeparatesParagraphs (const GumboNode* node) const
	{
		return FlowBlock(m_content, node) || (EditElement(node) &&
			(ProtectedDom(node) || EditPermission(node) >= 0 || m_context.ContainsProtectedContent(node)));
	}

	VOID Report (GumboTag tag, bool quoted)
	{
		hasQuotedParagraph |= quoted;
		GumboTag style = quoted ? GUMBO_TAG_BLOCKQUOTE : (IsParagraphTag(tag) ? tag : GUMBO_TAG_P);
		if(GUMBO_TAG_LAST == current)
		{
			current = style;
		}
		else if(current != style)
		{
			current = GUMBO_TAG_UNKNOWN;
		}
	}

	bool WrapInQuote (bool quoted) const
	{
		return GUMBO_TAG_BLOCKQUOTE == m_tag && (TritonQuoteIndent == m_quoteEdit || !quoted);
	}

	bool AlignsPhrasingBlock (const GumboNode* node) const
	{
		return CssStart != m_alignment && PhrasingContainer(node->v.element.tag) && FlowBlock(m_content, node);
	}

	HRESULT AlignParagraph (GumboNode* paragraph, sysint entry)
	{
		HRESULT hr = S_OK;
		CheckIf(entry < 0, E_UNEXPECTED);
		{
			const TritonComputedStyle& style = m_content.GetElement(entry).style;
			TritonCssAlignment effective = CssStart == style.textAlign ? (style.rtl ? CssRight : CssLeft) : style.textAlign;
			blockState |= effective == m_alignment ? 1 : 2;
			if(m_edit)
			{
				Check(SetParagraphAlignment(*m_edit, paragraph, m_alignment));
				changed = true;
			}
		}

	Cleanup:
		return hr;
	}

	HRESULT AlignInlineRun (GumboNode* parent, UINT first, UINT last, TArray<GumboNode*>& group, TArray<GumboNode*>& revised)
	{
		HRESULT hr = S_OK;
		sysint entry = StyledDomIndex(m_content, parent);
		TritonCssDisplay display;
		GumboNode* paragraph;
		CheckIf(entry < 0, E_UNEXPECTED);
		display = m_content.GetElement(entry).style.display;
		if(!first && last == parent->v.element.children.length &&
			(ParagraphLike(parent) || AlignsPhrasingBlock(parent) || CssTableCell == display || CssTableCaption == display))
		{
			Check(AlignParagraph(parent, entry));
			Check(AppendEditParts(revised, group));
			goto Cleanup;
		}

		// Give implicit paragraphs their own alignment without changing the
		// enclosing quote or introducing default paragraph margins.
		Check(NewFormattingElement(*m_edit, GUMBO_TAG_DIV, &paragraph));
		CheckIf(!AllowsEditChild(parent, paragraph), E_INVALIDARG);
		if(!group.Length())
		{
			Check(AddBlankLine(*m_edit, group));
			caretPoint.node = paragraph;
		}
		Check(CheckDomInsertion(paragraph, group, parent));
		Check(m_edit->SetChildren(paragraph, group));
		Check(SetParagraphAlignment(*m_edit, paragraph, m_alignment));
		Check(revised.Append(paragraph));
		changed = true;

	Cleanup:
		return hr;
	}

	HRESULT AppendListItem (TArray<GumboNode*>& children, TArray<GumboNode*>& items)
	{
		HRESULT hr;
		GumboNode* item;
		bool empty = !children.Length();
		Check(NewFormattingElement(*m_edit, GUMBO_TAG_LI, &item));
		if(empty)
		{
			Check(AddBlankLine(*m_edit, children));
			caretPoint.node = item;
		}
		Check(CheckDomInsertion(item, children));
		Check(m_edit->SetChildren(item, children));
		Check(items.Append(item));

	Cleanup:
		return hr;
	}

	bool SelectsListItemContent (const GumboNode* parent) const
	{
		const GumboVector& children = parent->v.element.children;
		for(UINT i = 0; i < children.length; i++)
		{
			const GumboNode* child = EditChild(children, i);
			sysint index = m_index.Find(child);
			if(!Intersects(m_index.Adjacent(index, ELEM_ADJ_BeforeBegin), m_index.Adjacent(index, ELEM_ADJ_AfterEnd)))
			{
				continue;
			}
			const TritonBoundaryNode& entry = m_index.Entry(index);
			if(EditElement(child))
			{
				GumboTag tag = child->v.element.tag;
				if(IsListTag(tag) || GUMBO_TAG_BLOCKQUOTE == tag)
				{
					continue;
				}
				if(FlowBlock(m_content, child) && !IsParagraph(m_content, child))
				{
					if(SelectsListItemContent(child))
					{
						return true;
					}
					continue;
				}
			}
			if((HasLineMaterial(child) || m_caret) && SelectsRun(index, 0, entry.text ? entry.textLength : entry.children))
			{
				return true;
			}
		}
		return !children.length;
	}

	HRESULT VisitList (GumboNode* list, bool quoted, TArray<GumboNode*>& revised)
	{
		HRESULT hr = S_OK;
		const GumboVector children = list->v.element.children;
		GumboTag original = list->v.element.tag;
		GumboTag destination = original;
		TArray<GumboTag> destinations;
		bool split = false;
		bool keepsOriginalTag = false;
		bool usedOriginal = false;
		sysint firstPart = revised.Length();
		for(UINT i = 0; i < children.length; i++)
		{
			GumboNode* item = EditChild(children, i);
			if(EditElement(item) && GUMBO_TAG_LI == item->v.element.tag)
			{
				destination = original;
				sysint index = m_index.Find(item);
				if(EligibleElement(item) && Intersects(m_index.Adjacent(index, ELEM_ADJ_BeforeBegin), m_index.Adjacent(index, ELEM_ADJ_AfterEnd)))
				{
					if(SelectsRun(index, 0, m_index.Entry(index).children) && !m_context.ContainsProtectedContent(item) &&
						SelectsListItemContent(item))
					{
						blockState |= original == m_tag ? 1 : 2;
						destination = removeList ? GUMBO_TAG_DIV : m_tag;
					}
					else
					{
						Check(Visit(item, quoted));
					}
				}
			}
			if(m_edit)
			{
				Check(destinations.Append(destination));
			}
		}
		CheckIfIgnore(!m_edit, S_OK);
		{
			UINT firstItem = 0;
			while(firstItem < children.length)
			{
				const GumboNode* item = EditChild(children, firstItem);
				if(EditElement(item) && GUMBO_TAG_LI == item->v.element.tag)
				{
					break;
				}
				firstItem++;
			}
			for(UINT i = 0; i < firstItem && firstItem < children.length; i++)
			{
				destinations[i] = destinations[firstItem];
			}
		}
		for(UINT i = 0; i < children.length; i++)
		{
			split |= original != destinations[i];
			keepsOriginalTag |= original == destinations[i];
		}
		CheckIfIgnore(!split, revised.Append(list));
		for(UINT i = 0; i < children.length;)
		{
			destination = destinations[i];
			TArray<GumboNode*> run;
			while(i < children.length && destination == destinations[i])
			{
				GumboNode* item = EditChild(children, i);
				if(GUMBO_TAG_DIV == destination && EditElement(item) && GUMBO_TAG_LI == item->v.element.tag)
				{
					Check(m_edit->SetElement(item, GUMBO_TAG_DIV));
				}
				Check(run.Append(item));
				i++;
			}
			if(GUMBO_TAG_DIV == destination)
			{
				Check(AppendEditParts(revised, run));
				continue;
			}
			GumboNode* shell = list;
			if(usedOriginal || (keepsOriginalTag && original != destination))
			{
				Check(CloneTritonDomShell(m_edit->Arena(), list, &shell));
			}
			usedOriginal |= shell == list;
			if(destination != shell->v.element.tag)
			{
				Check(m_edit->SetElement(shell, destination));
			}
			Check(m_edit->SetChildren(shell, run));
			Check(revised.Append(shell));
		}
		if(!usedOriginal)
		{
			TArray<GumboNode*> empty;
			Check(m_edit->SetChildren(list, empty));
		}
		{
			TritonSplitContainer parts = {revised[firstPart], revised[revised.Length() - 1]};
			Check(m_edit->splitContainers.Add(m_index.Entry(m_index.Find(list)).id, parts));
		}
		changed = true;

	Cleanup:
		return hr;
	}

	HRESULT Wrap (GumboNode* parent, GumboTag tag, TArray<GumboNode*>& group, TArray<GumboNode*>& revised)
	{
		HRESULT hr = S_OK;
		GumboNode* wrapper;
		CheckIfIgnore(!group.Length(), S_OK);
		Check(NewFormattingElement(*m_edit, tag, &wrapper));
		CheckIf(!AllowsEditChild(parent, wrapper), E_INVALIDARG);
		Check(CheckDomInsertion(wrapper, group, parent));
		Check(BeginQuoteEdit());
		Check(m_edit->SetChildren(wrapper, group));
		Check(revised.Append(wrapper));
		Check(group.Resize(0));
		changed = true;

	Cleanup:
		return hr;
	}

	// A flow wrapper can be split at a paragraph boundary. Keep tables, lists,
	// layout containers and independent editing hosts intact.
	GumboNode* QuoteFor (GumboNode* parent) const
	{
		if(!m_unquoteRoot)
		{
			return NULL;
		}
		for(GumboNode* node = parent; node && node != m_unquoteRoot; node = node->parent)
		{
			sysint index = StyledDomIndex(m_content, node);
			if(!EligibleElement(node) || index < 0)
			{
				break;
			}
			GumboTag tag = node->v.element.tag;
			if(GUMBO_TAG_BLOCKQUOTE == tag)
			{
				return AllowsParagraph(node->parent) ? node : NULL;
			}
			if(GUMBO_TAG_DIV != tag)
			{
				break;
			}
			const TritonComputedStyle& style = m_content.GetElement(index).style;
			if(CssBlock != style.display || CssStatic != style.position || CssFloatNone != style.floatSide)
			{
				break;
			}
		}
		return NULL;
	}

	HRESULT BeginQuoteEdit ()
	{
		HRESULT hr = S_OK;
		if(m_snapshotPending)
		{
			Check(m_edit->Begin());
			m_snapshotPending = false;
		}

	Cleanup:
		return hr;
	}

	HRESULT MarkUnquoted (GumboNode* node, GumboNode* parent, GumboNode* quote)
	{
		HRESULT hr = S_OK;
		QuoteLift whole = {quote, false};
		QuoteLift split = {quote, true};
		CheckIfIgnore(!quote, S_OK);
		Check(BeginQuoteEdit());
		Check(m_unquoteParts.UpdateOrAdd(reinterpret_cast<ULONG_PTR>(node), whole, NULL));
		for(GumboNode* wrapper = parent; wrapper; wrapper = wrapper->parent)
		{
			ULONG_PTR key = reinterpret_cast<ULONG_PTR>(wrapper);
			if(!m_unquoteParts.HasItem(key))
			{
				Check(m_unquoteParts.Add(key, split));
			}
			if(wrapper == quote)
			{
				break;
			}
		}

	Cleanup:
		return hr;
	}

	HRESULT SplitQuoteWrapper (GumboNode* wrapper, GumboNode* quote, TArray<QuotePart>& result)
	{
		HRESULT hr = S_OK;
		TArray<QuotePart> parts;
		TArray<GumboNode*> run;
		TArray<GumboNode*> empty;
		const GumboVector children = wrapper->v.element.children;
		bool isQuote = wrapper == quote;
		bool usedOriginal = false;
		bool keepInside = false;
		sysint firstPart = result.Length();
		for(UINT i = 0; i < children.length; i++)
		{
			GumboNode* child = EditChild(children, i);
			QuoteLift target;
			bool lift = SUCCEEDED(m_unquoteParts.Find(reinterpret_cast<ULONG_PTR>(child), &target)) && target.quote == quote;
			if(lift && target.split)
			{
				Check(SplitQuoteWrapper(child, quote, parts));
			}
			else
			{
				QuotePart part = {child, lift};
				Check(parts.Append(part));
			}
		}

		// Attach collapsed inter-paragraph whitespace to an adjoining run
		// so source indentation does not leave an empty visible quote.
		sysint styled = StyledDomIndex(m_content, wrapper);
		TritonCssWhitespace space = m_content.GetElement(styled).style.whiteSpace;
		if(CssNormalSpace == space || CssNowrap == space)
		{
			sysint first = 0;
			while(first < parts.Length() && (GUMBO_NODE_WHITESPACE == parts[first].node->type ||
				GUMBO_NODE_COMMENT == parts[first].node->type))
			{
				first++;
			}
			for(sysint i = 0; i < parts.Length() && first < parts.Length(); i++)
			{
				if(GUMBO_NODE_WHITESPACE == parts[i].node->type || GUMBO_NODE_COMMENT == parts[i].node->type)
				{
					parts[i].lift = parts[i < first ? first : i - 1].lift;
				}
			}
		}
		for(sysint i = 0; i < parts.Length(); i++)
		{
			keepInside |= !parts[i].lift;
		}
		for(sysint i = 0; i < parts.Length();)
		{
			bool lift = parts[i].lift;
			if(isQuote && lift)
			{
				Check(result.Append(parts[i]));
				i++;
				continue;
			}
			Check(run.Resize(0));
			while(i < parts.Length() && lift == parts[i].lift)
			{
				Check(run.Append(parts[i].node));
				i++;
			}
			GumboNode* shell = wrapper;
			if(usedOriginal || (lift && keepInside))
			{
				Check(CloneTritonDomShell(m_edit->Arena(), wrapper, &shell));
			}
			usedOriginal |= shell == wrapper;
			Check(m_edit->SetChildren(shell, run));
			QuotePart part = {shell, lift};
			Check(result.Append(part));
		}
		if(!usedOriginal)
		{
			// The retained DOM identity of a removed shell must not still
			// expose children that now belong to another container.
			Check(m_edit->SetChildren(wrapper, empty));
		}

		if(result.Length() > firstPart && (isQuote || keepInside))
		{
			TritonSplitContainer split = {result[firstPart].node, result[result.Length() - 1].node};
			Check(m_edit->splitContainers.Add(m_index.Entry(m_index.Find(wrapper)).id, split));
		}

	Cleanup:
		return hr;
	}

	HRESULT InlineRun (GumboNode* parent, UINT first, UINT last, bool quoted, TArray<GumboNode*>& revised, TArray<GumboNode*>& pending)
	{
		HRESULT hr = S_OK;
		const GumboVector& children = parent->v.element.children;
		sysint index = m_index.Find(parent);
		TritonBoundary start = m_index.Adjacent(index, ELEM_ADJ_AfterBegin);
		TritonBoundary end = m_index.Adjacent(index, ELEM_ADJ_BeforeEnd);
		TArray<GumboNode*> group;
		bool material = false;
		if(first < last)
		{
			start = m_index.Adjacent(m_index.Find(EditChild(children, first)), ELEM_ADJ_BeforeBegin);
			end = m_index.Adjacent(m_index.Find(EditChild(children, last - 1)), ELEM_ADJ_AfterEnd);
			for(UINT i = first; !material && i < last; i++)
			{
				material = HasLineMaterial(EditChild(children, i));
			}
		}
		bool selected = (material || m_caret) && Intersects(start, end) && SelectsRun(index, first, last);
		if(selected)
		{
			Report(GUMBO_TAG_P, quoted);
			if(IsListTag(m_tag))
			{
				blockState |= 2;
			}
			if(!m_edit && CssStart != m_alignment)
			{
				Check(AlignParagraph(parent, StyledDomIndex(m_content, parent)));
			}
		}
		CheckIfIgnore(!m_edit, S_OK);
		for(UINT i = first; i < last; i++)
		{
			Check(group.Append(EditChild(children, i)));
		}
		if(CssStart != m_alignment)
		{
			Check(selected ? AlignInlineRun(parent, first, last, group, revised) : AppendEditParts(revised, group));
		}
		else if(IsListTag(m_tag))
		{
			if(selected)
			{
				Check(AppendListItem(group, pending));
			}
			else if(!material && pending.Length())
			{
				Check(AppendEditParts(pending, group));
			}
			else
			{
				Check(Wrap(parent, m_tag, pending, revised));
				Check(AppendEditParts(revised, group));
			}
		}
		else if(WrapInQuote(quoted) && (selected || (!material && pending.Length() && first < last)))
		{
			if(!group.Length())
			{
				GumboNode* paragraph;
				Check(NewFormattingElement(*m_edit, GUMBO_TAG_P, &paragraph));
				Check(AddBlankLine(*m_edit, group));
				Check(m_edit->SetChildren(paragraph, group));
				Check(group.Resize(0));
				Check(group.Append(paragraph));
				caretPoint.node = paragraph;
			}
			Check(AppendEditParts(pending, group));
		}
		else
		{
			Check(Wrap(parent, GUMBO_TAG_BLOCKQUOTE, pending, revised));
			GumboNode* unquote = selected ? QuoteFor(parent) : NULL;
			// A lifted run of bare text needs its own paragraph boundary.
			GumboTag tag = GUMBO_TAG_UNKNOWN == m_tag && unquote ? GUMBO_TAG_P : m_tag;
			if(selected && GUMBO_TAG_UNKNOWN != tag && GUMBO_TAG_BLOCKQUOTE != tag &&
				(GUMBO_TAG_P != tag || !group.Length() || unquote))
			{
				bool empty = !group.Length();
				if(empty)
				{
					Check(AddBlankLine(*m_edit, group));
				}
				Check(Wrap(parent, tag, group, revised));
				Check(MarkUnquoted(revised[revised.Length() - 1], parent, unquote));
				if(empty)
				{
					caretPoint.node = revised[revised.Length() - 1];
				}
			}
			else
			{
				Check(AppendEditParts(revised, group));
			}
		}

	Cleanup:
		return hr;
	}

public:
	GumboTag current;
	bool changed;
	bool hasQuotedParagraph;
	UINT blockState;
	bool removeList;
	TritonDomPoint caretPoint;

	CTritonParagraphFormat (const CTritonTextContent& content, const TritonBoundaryRange& range, GumboTag tag,
		CTritonDomTransaction* edit, bool trailing, const GumboNode* root, TritonQuoteEdit quoteEdit, TritonCssAlignment alignment) :
		m_content(content), m_index(content.Boundaries()), m_range(range), m_context(content), m_edit(edit), m_tag(tag),
		m_caret(0 == m_index.Compare(range.first, range.last)), m_trailing(trailing),
		m_unquoteRoot(TritonQuoteRemove == quoteEdit || TritonQuoteOutdent == quoteEdit ? root : NULL),
		m_quoteEdit(quoteEdit), m_alignment(alignment), m_snapshotPending(IsQuoteIndentation(quoteEdit)),
		current(GUMBO_TAG_LAST), changed(false), hasQuotedParagraph(false), blockState(0), removeList(false), caretPoint()
	{
	}

	HRESULT Visit (GumboNode* parent, bool quoted, TArray<QuotePart>* replacement = NULL)
	{
		HRESULT hr = S_OK;
		TArray<GumboNode*> revised;
		TArray<GumboNode*> pending;
		bool list = IsListTag(m_tag);
		GumboTag wrapper = list ? m_tag : GUMBO_TAG_BLOCKQUOTE;
		const GumboVector children = parent->v.element.children;
		bool allowsParagraph = AllowsParagraph(parent);
		bool alignsParent = AlignsPhrasingBlock(parent);
		quoted |= GUMBO_TAG_BLOCKQUOTE == parent->v.element.tag;
		if(!children.length && m_caret && (allowsParagraph || alignsParent))
		{
			Check(InlineRun(parent, 0, 0, quoted, revised, pending));
		}
		for(UINT i = 0; i < children.length;)
		{
			GumboNode* child = EditChild(children, i);
			if(!SeparatesParagraphs(child))
			{
				UINT first = i++;
				while(i < children.length && !SeparatesParagraphs(EditChild(children, i)))
				{
					i++;
				}
				if(allowsParagraph || (alignsParent && !first && i == children.length))
				{
					Check(InlineRun(parent, first, i, quoted, revised, pending));
				}
				else if(m_edit)
				{
					for(; first < i; first++)
					{
						Check(revised.Append(EditChild(children, first)));
					}
				}
				continue;
			}
			i++;
			sysint entry = m_index.Find(child);
			if(EligibleElement(child) && Intersects(m_index.Adjacent(entry, ELEM_ADJ_BeforeBegin),
				m_index.Adjacent(entry, ELEM_ADJ_AfterEnd)))
			{
				if(list && IsListTag(child->v.element.tag))
				{
					Check(Wrap(parent, wrapper, pending, revised));
					Check(VisitList(child, quoted, revised));
					continue;
				}
				bool paragraph = IsParagraph(m_content, child) || AlignsPhrasingBlock(child);
				if(paragraph && !m_context.ContainsProtectedContent(child) && SelectsRun(entry, 0, m_index.Entry(entry).children))
				{
					GumboTag old = child->v.element.tag;
					Report(old, quoted);
					if(CssStart != m_alignment)
					{
						Check(AlignParagraph(child, StyledDomIndex(m_content, child)));
					}
					else if(list)
					{
						blockState |= 2;
						if(m_edit)
						{
							TArray<GumboNode*> item;
							Check(item.Append(child));
							Check(AppendListItem(item, pending));
						}
						continue;
					}
					if(m_edit && WrapInQuote(quoted))
					{
						Check(pending.Append(child));
						continue;
					}
					if(m_edit && GUMBO_TAG_UNKNOWN != m_tag && GUMBO_TAG_BLOCKQUOTE != m_tag && old != m_tag)
					{
						Check(m_edit->SetElement(child, m_tag));
						changed = true;
					}
					if(quoted)
					{
						Check(MarkUnquoted(child, parent, QuoteFor(parent)));
					}
				}
				else if(!paragraph)
				{
					TArray<QuotePart> parts;
					Check(Visit(child, quoted, &parts));
					if(parts.Length())
					{
						Check(Wrap(parent, wrapper, pending, revised));
						// Normal clears enclosing quotes within the editing scope.
						// Carry only the already lifted runs through the next wrapper.
						GumboNode* outerQuote = TritonQuoteRemove == m_quoteEdit ? QuoteFor(parent) : NULL;
						for(sysint part = 0; part < parts.Length(); part++)
						{
							const QuotePart& placed = parts[part];
							CheckIf(!AllowsEditChild(parent, placed.node), E_INVALIDARG);
							if(placed.lift && outerQuote)
							{
								Check(MarkUnquoted(placed.node, parent, outerQuote));
							}
							Check(revised.Append(placed.node));
						}
						continue;
					}
				}
			}
			if(m_edit)
			{
				Check(Wrap(parent, wrapper, pending, revised));
				Check(revised.Append(child));
			}
		}
		if(m_edit)
		{
			Check(Wrap(parent, wrapper, pending, revised));
			Check(m_edit->SetChildren(parent, revised));
			if(replacement && GUMBO_TAG_BLOCKQUOTE == parent->v.element.tag && m_unquoteParts.HasItem(reinterpret_cast<ULONG_PTR>(parent)))
			{
				Check(SplitQuoteWrapper(parent, parent, *replacement));
				changed = true;
			}
		}

	Cleanup:
		return hr;
	}

	static bool AllowsParagraph (const GumboNode* parent)
	{
		GumboNode paragraph = {};
		paragraph.type = GUMBO_NODE_ELEMENT;
		paragraph.v.element.tag_namespace = GUMBO_NAMESPACE_HTML;
		paragraph.v.element.tag = GUMBO_TAG_P;
		return AllowsEditChild(parent, &paragraph);
	}
};

HRESULT CTritonDocument::ChangeParagraphFormat (const CTritonSelection& selection, INT tag, INT* current,
	TritonQuoteEdit quoteEdit, TritonCssAlignment alignment)
{
	HRESULT hr;
	CTritonTextContent& content = *m_srTextContent;
	CTritonEditContext context(content);
	CTritonDomTransaction edit(*this);
	TritonBoundaryRange range;
	TritonDomEditResult placed = {};
	const GumboNode* root = NULL;
	GumboTag format = static_cast<GumboTag>(tag);
	bool list = IsListTag(format);
	bool blockCommand = list || CssStart != alignment;
	selection.OrderedBoundaries(range.first, range.last);
	CheckIf(selection.HasControls() && !blockCommand, OLECMDERR_E_DISABLED);
	Check(blockCommand && !current ? context.Resolve(range, &root) : context.ResolveEndpointScope(range, &root));
	{
		CTritonParagraphFormat operation(content, range, format, current ? NULL : &edit,
			selection.IsTrailing(), root, quoteEdit, alignment);
		bool quoted = false;
		for(const GumboNode* ancestor = root->parent; ancestor && EditElement(ancestor); ancestor = ancestor->parent)
		{
			quoted |= GUMBO_TAG_BLOCKQUOTE == ancestor->v.element.tag;
		}
		if(!current)
		{
			Check(CheckDomEdit());
			if(TritonQuoteIndent == quoteEdit || list)
			{
				CTritonParagraphFormat scan(content, range, format, NULL,
					selection.IsTrailing(), root, quoteEdit, alignment);
				Check(scan.Visit(const_cast<GumboNode*>(root), quoted));
				CheckIfIgnore(!list && !scan.hasQuotedParagraph, S_FALSE);
				// Toggle off only when every selected paragraph already belongs to the requested list type.
				operation.removeList = list && 1 == scan.blockState;
			}
			// Indentation can fall through to margin adjustment. Snapshot it only for a structural edit.
			if(!IsQuoteIndentation(quoteEdit))
			{
				Check(edit.Begin());
			}
		}
		Check(operation.Visit(const_cast<GumboNode*>(root), quoted));
		if(current)
		{
			*current = blockCommand ? operation.blockState : (GUMBO_TAG_LAST == operation.current ? GUMBO_TAG_P : operation.current);
		}
		else if(operation.changed)
		{
			placed.first = placed.last = operation.caretPoint;
			Check(edit.CommitFormatting(content.TextAtBoundary(range.first), content.TextAtBoundary(range.last),
				placed.first.node ? &placed : NULL));
			if(placed.first.node)
			{
				m_srSelection->RestoreBoundaries(placed.range.first, placed.range.last, false);
			}
		}
		else if(IsQuoteIndentation(quoteEdit))
		{
			hr = S_FALSE;
		}
	}

Cleanup:
	return hr;
}

static bool IsCharacterTag (GumboTag tag)
{
	switch(tag)
	{
	case GUMBO_TAG_B: case GUMBO_TAG_STRONG: case GUMBO_TAG_I: case GUMBO_TAG_EM:
	case GUMBO_TAG_U: case GUMBO_TAG_S: case GUMBO_TAG_STRIKE: case GUMBO_TAG_FONT:
	case GUMBO_TAG_SUB: case GUMBO_TAG_SUP: case GUMBO_TAG_BIG: case GUMBO_TAG_SMALL:
	case GUMBO_TAG_MARK: case GUMBO_TAG_TT:
		return true;
	}
	return false;
}

static bool IsCharacterProperty (PCSTR name, UINT length, bool inlineElement)
{
	static const PCSTR properties[] = {"font", "color", "text-decoration", "text-shadow",
		"letter-spacing", "word-spacing", "text-transform"};
	for(UINT i = 0; i < ARRAYSIZE(properties); i++)
	{
		UINT count = TStrLenChecked(properties[i]);
		bool family = 0 == i || 2 == i;
		if(length >= count && 0 == StrCmpNIA(name, properties[i], count) &&
			(length == count || (family && '-' == name[count])))
		{
			return true;
		}
	}
	if(inlineElement)
	{
		return (length == StaticLength("vertical-align") && !StrCmpNIA(name, SLP("vertical-align"))) ||
			(length == StaticLength("background") && !StrCmpNIA(name, SLP("background"))) ||
			(length == StaticLength("background-color") && !StrCmpNIA(name, SLP("background-color"))) ||
			(length == StaticLength("line-height") && !StrCmpNIA(name, SLP("line-height")));
	}
	return false;
}

static bool FormatSpace (CHAR ch)
{
	return ' ' == ch || '\t' == ch || '\n' == ch || '\r' == ch || '\f' == ch;
}

// Find declaration boundaries without treating quoted strings, comments or function
// arguments as separators. Keep unrecognized declarations byte for byte.
static HRESULT FilterStyleDeclarations (PCSTR css, bool inlineElement, bool (*matches)(PCSTR, UINT, bool),
	CMemoryStream* kept, bool& removed, CMemoryStream* cleared)
{
	HRESULT hr = S_OK;
	removed = false;
	while(*css)
	{
		PCSTR first = css;
		PCSTR name = first;
		PCSTR colon = NULL;
		CHAR quote = 0;
		UINT depth = 0;
		for(; *css; css++)
		{
			CHAR ch = *css;
			if('\\' == ch && css[1])
			{
				css++;
			}
			else if(quote)
			{
				if(ch == quote)
				{
					quote = 0;
				}
			}
			else if('\'' == ch || '"' == ch)
			{
				quote = ch;
			}
			else if('/' == ch && '*' == css[1])
			{
				PCSTR end = StrStrA(css + 2, "*/");
				if(!end)
				{
					css += TStrLenChecked(css);
					break;
				}
				if(!colon)
				{
					bool leading = true;
					for(PCSTR p = name; p < css; p++)
					{
						leading &= FormatSpace(*p);
					}
					if(leading)
					{
						name = end + 2;
					}
				}
				css = end + 1;
			}
			else if('(' == ch)
			{
				depth++;
			}
			else if(')' == ch && depth)
			{
				depth--;
			}
			else if(!depth)
			{
				if(';' == ch)
				{
					css++;
					break;
				}
				if(':' == ch && !colon)
				{
					colon = css;
				}
			}
		}
		PCSTR endName = colon;
		while(colon && name < endName && FormatSpace(*name))
		{
			name++;
		}
		while(endName && name < endName && FormatSpace(endName[-1]))
		{
			endName--;
		}
		if(endName && name < endName && matches(name, static_cast<UINT>(endName - name), inlineElement))
		{
			removed = true;
			if(cleared)
			{
				ULONG written;
				Check(cleared->Write(first, static_cast<ULONG>(css - first), &written));
			}
		}
		else if(kept)
		{
			ULONG written;
			Check(kept->Write(first, static_cast<ULONG>(css - first), &written));
		}
	}

Cleanup:
	return hr;
}

static HRESULT FilterCharacterCss (PCSTR css, bool inlineElement, CMemoryStream* kept, bool& removed,
	CMemoryStream* cleared = NULL)
{
	return FilterStyleDeclarations(css, inlineElement, IsCharacterProperty, kept, removed, cleared);
}

static bool IsTextAlignmentProperty (PCSTR name, UINT length, bool)
{
	return length == StaticLength("text-align") && !StrCmpNIA(name, SLP("text-align"));
}

static HRESULT SetParagraphAlignment (CTritonDomTransaction& edit, GumboNode* paragraph, TritonCssAlignment alignment)
{
	HRESULT hr;
	static const struct
	{
		PCSTR declaration;
		ULONG length;
	} rules[] = {{SLP("text-align:left!important;")}, {SLP("text-align:right!important;")},
		{SLP("text-align:center!important;")}, {SLP("text-align:justify!important;")}};
	const GumboVector& attributes = paragraph->v.element.attributes;
	const GumboAttribute* oldStyle = gumbo_get_attribute(&attributes, "style");
	TArray<GumboAttribute*> revised;
	CMemoryStream css;
	ULONG written, count;
	UINT rule = alignment - CssLeft;
	GumboAttribute* style;
	PSTR value;
	CheckIf(rule >= ARRAYSIZE(rules), E_INVALIDARG);
	if(oldStyle)
	{
		bool removed;
		Check(FilterStyleDeclarations(oldStyle->value, false, IsTextAlignmentProperty, &css, removed, NULL));
		count = css.DataRemaining();
		if(count && ';' != css.GetReadPtr()[count - 1])
		{
			Check(css.Write(SLP(";"), &written));
		}
	}
	Check(css.Write(rules[rule].declaration, rules[rule].length, &written));
	count = css.DataRemaining();
	style = static_cast<GumboAttribute*>(edit.Arena()->Allocate(sizeof(GumboAttribute)));
	CheckAlloc(style);
	value = static_cast<PSTR>(edit.Arena()->Allocate(count + 1));
	CheckAlloc(value);
	CopyMemory(value, css.GetReadPtr(), count);
	value[count] = 0;
	if(oldStyle)
	{
		*style = *oldStyle;
	}
	style->name = "style";
	style->value = value;
	for(UINT i = 0; i < attributes.length; i++)
	{
		GumboAttribute* attribute = static_cast<GumboAttribute*>(attributes.data[i]);
		Check(revised.Append(oldStyle == attribute ? style : attribute));
	}
	if(!oldStyle)
	{
		Check(revised.Append(style));
	}
	Check(edit.SetElement(paragraph, paragraph->v.element.tag, &revised));

Cleanup:
	return hr;
}

static bool HasCharacterFormatting (const GumboNode* node, bool inlineElement)
{
	const GumboElement& element = node->v.element;
	bool removed = false;
	const GumboAttribute* css = gumbo_get_attribute(&element.attributes, "style");
	if(css)
	{
		FilterCharacterCss(css->value, inlineElement, NULL, removed);
	}
	return IsCharacterTag(element.tag) || removed;
}

static HRESULT StripCharacterFormatting (CTritonDomTransaction& edit, GumboNode* node, bool inlineElement, bool& unwrap)
{
	HRESULT hr = S_OK;
	TArray<GumboAttribute*> kept;
	const GumboElement& element = node->v.element;
	bool tag = IsCharacterTag(element.tag);
	bool changed = tag;
	for(UINT i = 0; i < element.attributes.length; i++)
	{
		GumboAttribute* attribute = static_cast<GumboAttribute*>(element.attributes.data[i]);
		if(0 == lstrcmpiA(attribute->name, "style"))
		{
			CMemoryStream css;
			bool removed;
			Check(FilterCharacterCss(attribute->value, inlineElement, &css, removed));
			if(removed)
			{
				changed = true;
				ULONG count = css.DataRemaining();
				PCSTR input = reinterpret_cast<PCSTR>(css.GetReadPtr());
				ULONG first = 0;
				while(first < count && (FormatSpace(input[first]) || ';' == input[first]))
				{
					first++;
				}
				if(first == count)
				{
					continue;
				}
				GumboAttribute* replacement = static_cast<GumboAttribute*>(edit.Arena()->Allocate(sizeof(GumboAttribute)));
				CheckAlloc(replacement);
				PSTR value = static_cast<PSTR>(edit.Arena()->Allocate(count + 1));
				CheckAlloc(value);
				CopyMemory(value, input, count);
				value[count] = 0;
				*replacement = *attribute;
				replacement->value = value;
				attribute = replacement;
			}
		}
		else if(GUMBO_TAG_FONT == element.tag && (!lstrcmpiA(attribute->name, "face") ||
			!lstrcmpiA(attribute->name, "size") || !lstrcmpiA(attribute->name, "color")))
		{
			continue;
		}
		Check(kept.Append(attribute));
	}
	unwrap = changed && (tag || GUMBO_TAG_SPAN == element.tag) && !kept.Length();
	if(changed && !unwrap)
	{
		Check(edit.SetElement(node, tag ? GUMBO_TAG_SPAN : element.tag, &kept));
	}

Cleanup:
	return hr;
}

static HRESULT PreserveUnselectedStyle (CTritonDomTransaction& edit, const TArray<GumboNode*>& children, const CMemoryStream& css, TArray<GumboNode*>& result)
{
	HRESULT hr = S_OK;
	TArray<GumboAttribute*> attributes;
	GumboNode* span;
	CheckIfIgnore(!children.Length(), S_OK);
	Check(NewFormattingElement(edit, GUMBO_TAG_SPAN, &span));
	GumboAttribute* attribute = static_cast<GumboAttribute*>(edit.Arena()->Allocate(sizeof(GumboAttribute)));
	CheckAlloc(attribute);
	ULONG count = css.DataRemaining();
	PSTR value = static_cast<PSTR>(edit.Arena()->Allocate(count + 1));
	CheckAlloc(value);
	CopyMemory(value, css.GetReadPtr(), count);
	value[count] = 0;
	attribute->name = "style";
	attribute->value = value;
	Check(attributes.Append(attribute));
	Check(edit.SetElement(span, GUMBO_TAG_SPAN, &attributes));
	Check(edit.SetChildren(span, children));
	Check(result.Append(span));

Cleanup:
	return hr;
}

class CTritonClearFormat
{
	CTritonDomTransaction& m_edit;
	const CTritonTextContent& m_content;
	const CTritonBoundaryIndex& m_index;
	const TritonBoundaryRange& m_range;
	CTritonEditContext m_context;

	CTritonClearFormat& operator= (const CTritonClearFormat&);

	static bool HasPhrasingContent (const GumboNode* node)
	{
		const GumboVector& children = node->v.element.children;
		for(UINT i = 0; i < children.length; i++)
		{
			const GumboNode* child = EditChild(children, i);
			if(!PhrasingChild(child) || (EditElement(child) && !HasPhrasingContent(child)))
			{
				return false;
			}
		}
		return true;
	}

	bool Eligible (const GumboNode* node) const
	{
		if(!EditElement(node) || GUMBO_NAMESPACE_HTML != node->v.element.tag_namespace || ProtectedDom(node) ||
			EditPermission(node) >= 0 || IsTritonVoidNode(node) || GUMBO_TAG_IFRAME == node->v.element.tag)
		{
			return false;
		}
		sysint index = StyledDomIndex(m_content, node);
		return index < 0 || (CssNone != m_content.GetElement(index).style.display && m_content.GetElement(index).iField < 0);
	}

	HRESULT AppendCleared (GumboNode* node, const TArray<GumboNode*>& children, bool inlineElement, TArray<GumboNode*>& result)
	{
		HRESULT hr;
		bool unwrap;
		Check(StripCharacterFormatting(m_edit, node, inlineElement, unwrap));
		if(unwrap)
		{
			Check(AppendEditParts(result, children));
			Check(m_edit.SetChildren(node, empty));
		}
		else
		{
			Check(m_edit.SetChildren(node, children));
			Check(result.Append(node));
		}

	Cleanup:
		return hr;
	}

	HRESULT ClearSubtree (GumboNode* node, TArray<GumboNode*>& result)
	{
		HRESULT hr;
		TArray<GumboNode*> revised;
		if(!Eligible(node))
		{
			hr = result.Append(node);
			goto Cleanup;
		}
		const GumboVector& children = node->v.element.children;
		for(UINT i = 0; i < children.length; i++)
		{
			Check(ClearSubtree(EditChild(children, i), revised));
		}
		hr = AppendCleared(node, revised, !FlowBlock(m_content, node), result);

	Cleanup:
		return hr;
	}

	HRESULT AppendSplit (GumboNode* node, TArray<GumboNode*>& result)
	{
		HRESULT hr;
		CTritonDomRangePartition partition(m_edit, m_index, m_range);
		TritonDomRangeParts parts;
		TArray<GumboNode*> cleared;
		GumboNode* selected = node;
		Check(partition.Collect(node, parts));
		CheckIfIgnore(!parts.selected.Length(), result.Append(node));
		bool split = parts.before.Length() || parts.after.Length();
		if(split)
		{
			Check(CloneTritonDomShell(m_edit.Arena(), node, &selected));
		}
		for(sysint i = 0; i < parts.selected.Length(); i++)
		{
			Check(ClearSubtree(parts.selected[i], cleared));
		}
		if(parts.before.Length())
		{
			Check(m_edit.SetChildren(node, parts.before));
			Check(result.Append(node));
		}
		Check(AppendCleared(selected, cleared, true, result));
		if(parts.after.Length())
		{
			GumboNode* tail = node;
			if(parts.before.Length())
			{
				Check(CloneTritonDomShell(m_edit.Arena(), node, &tail));
			}
			Check(m_edit.SetChildren(tail, parts.after));
			Check(result.Append(tail));
		}
		changed = true;

	Cleanup:
		return hr;
	}

	HRESULT ClearPartOfElement (GumboNode* node, bool inlineElement)
	{
		HRESULT hr;
		const GumboAttribute* style = gumbo_get_attribute(&node->v.element.attributes, "style");
		CMemoryStream cleared;
		CTritonDomRangePartition partition(m_edit, m_index, m_range);
		TritonDomRangeParts parts;
		TArray<GumboNode*> revised;
		bool changed, unwrap;
		CheckIfIgnore(!style, S_OK);
		Check(FilterCharacterCss(style->value, inlineElement, NULL, changed, &cleared));
		CheckIfIgnore(!changed, S_OK);
		Check(partition.Collect(node, parts));
		CheckIfIgnore(!parts.selected.Length(), S_OK);
		Check(PreserveUnselectedStyle(m_edit, parts.before, cleared, revised));
		for(sysint i = 0; i < parts.selected.Length(); i++)
		{
			Check(ClearSubtree(parts.selected[i], revised));
		}
		Check(PreserveUnselectedStyle(m_edit, parts.after, cleared, revised));
		Check(StripCharacterFormatting(m_edit, node, inlineElement, unwrap));
		Check(m_edit.SetChildren(node, revised));
		this->changed = true;

	Cleanup:
		return hr;
	}

	TArray<GumboNode*> empty;

public:
	bool changed;

	CTritonClearFormat (CTritonDomTransaction& edit, const CTritonTextContent& content, const TritonBoundaryRange& range) :
		m_edit(edit), m_content(content), m_index(content.Boundaries()), m_range(range), m_context(content), changed(false)
	{
	}

	HRESULT Visit (GumboNode* parent)
	{
		HRESULT hr = S_OK;
		TArray<GumboNode*> revised;
		const GumboVector children = parent->v.element.children;
		for(UINT i = 0; i < children.length; i++)
		{
			GumboNode* child = EditChild(children, i);
			sysint entry = m_index.Find(child);
			if(Eligible(child) && m_index.Compare(m_range.first, m_index.Adjacent(entry, ELEM_ADJ_AfterEnd)) < 0 &&
				m_index.Compare(m_index.Adjacent(entry, ELEM_ADJ_BeforeBegin), m_range.last) < 0)
			{
				bool inlineElement = !FlowBlock(m_content, child);
				if(HasCharacterFormatting(child, inlineElement) && !m_context.ContainsProtectedContent(child))
				{
					bool whole = m_index.Compare(m_range.first, m_index.Adjacent(entry, ELEM_ADJ_AfterBegin)) <= 0 &&
						m_index.Compare(m_index.Adjacent(entry, ELEM_ADJ_BeforeEnd), m_range.last) <= 0;
					if(whole)
					{
						Check(ClearSubtree(child, revised));
						changed = true;
						continue;
					}
					GumboTag tag = child->v.element.tag;
					if(inlineElement && (IsCharacterTag(tag) || GUMBO_TAG_SPAN == tag || !HasPhrasingContent(child)))
					{
						Check(AppendSplit(child, revised));
						continue;
					}
					if(inlineElement || IsParagraph(m_content, child))
					{
						// Preserve the semantic element and keep its old character style on the unselected runs.
						Check(ClearPartOfElement(child, inlineElement));
						Check(revised.Append(child));
						continue;
					}
				}
				Check(Visit(child));
			}
			Check(revised.Append(child));
		}
		Check(m_edit.SetChildren(parent, revised));

	Cleanup:
		return hr;
	}
};

HRESULT CTritonDocument::ClearDomFormatting (const TritonBoundaryRange& range)
{
	HRESULT hr;
	CTritonTextContent& content = *m_srTextContent;
	CTritonEditContext context(content);
	CTritonDomTransaction edit(*this);
	CTritonClearFormat operation(edit, content, range);
	const GumboNode* root;
	Check(CheckDomEdit());
	Check(context.ResolveEndpointScope(range, &root));
	Check(edit.Begin());
	Check(operation.Visit(const_cast<GumboNode*>(root)));
	if(operation.changed)
	{
		Check(edit.CommitFormatting(content.TextAtBoundary(range.first), content.TextAtBoundary(range.last)));
	}

Cleanup:
	return hr;
}

HRESULT CTritonDocument::InsertClearedText (const TritonBoundaryRange& range, BSTR text, TritonBoundaryRange& result)
{
	HRESULT hr;
	CTritonTextContent& content = *m_srTextContent;
	const CTritonBoundaryIndex& index = content.Boundaries();
	CTritonEditContext context(content);
	CTritonDomTransaction edit(*this);
	const GumboNode* root;
	GumboNode* outer = NULL;
	GumboNode* inserted;
	TArray<GumboNode*> revised, left, right, wrapped, empty;
	TritonDomPoint trailing = {};
	TritonDomEditResult placed = {};
	CTritonLinePartition partition(edit, index, range);
	GumboVector original;
	CMemoryStream cleared;
	bool blockStyle = false;
	bool unwrap;
	CheckIfIgnore(index.Compare(range.first, range.last) || !SysStringLen(text), S_FALSE);
	for(UINT i = 0; i < SysStringLen(text); i++)
	{
		CheckIfIgnore(L'\r' == text[i] || L'\n' == text[i], S_FALSE);
	}
	Check(CheckDomEdit());
	Check(context.Resolve(range, &root));
	GumboNode* owner = const_cast<GumboNode*>(index.Resolve(range.first.node)->dom);
	if(EditText(owner))
	{
		owner = owner->parent;
	}
	GumboNode* line = owner;
	for(; line != root && !FlowBlock(content, line); line = line->parent)
	{
		if(HasCharacterFormatting(line, true))
		{
			outer = line;
		}
	}
	if(line != root && IsParagraph(content, line))
	{
		const GumboAttribute* style = gumbo_get_attribute(&line->v.element.attributes, "style");
		if(style)
		{
			Check(FilterCharacterCss(style->value, false, NULL, blockStyle, &cleared));
		}
	}
	CheckIfIgnore(!outer && !blockStyle, S_FALSE);

	GumboNode* parent = blockStyle ? line : outer->parent;
	const GumboNode* contextEnd = blockStyle ? line : parent;
	UINT split = blockStyle ? 0 : outer->index_within_parent;
	original = parent->v.element.children;
	UINT offset = content.TextAtBoundary(range.first);
	Check(edit.Begin());
	if(1 == SysStringLen(text) && L' ' == text[0])
	{
		CStackBSTR space(SLP(L"\xa0"));
		CheckAlloc(space);
		Check(CreateTritonEditText(edit.Arena(), space, &inserted));
	}
	else
	{
		Check(CreateTritonEditText(edit.Arena(), text, &inserted));
	}
	placed.first.node = placed.last.node = inserted;
	placed.last.offset = SysStringLen(text);
	// Retain semantic inline ancestors, including links, on the inserted text.
	for(GumboNode* node = owner; node != contextEnd; node = node->parent)
	{
		GumboNode* shell;
		bool unwrap;
		Check(CloneTritonDomShell(edit.Arena(), node, &shell));
		Check(StripCharacterFormatting(edit, shell, true, unwrap));
		if(!unwrap)
		{
			Check(wrapped.Resize(0));
			Check(wrapped.Append(inserted));
			Check(edit.SetChildren(shell, wrapped));
			inserted = shell;
		}
	}
	if(blockStyle)
	{
		Check(partition.Collect(line, 0, original.length, left, right, trailing));
		Check(PreserveUnselectedStyle(edit, left, cleared, revised));
		Check(revised.Append(inserted));
		Check(PreserveUnselectedStyle(edit, right, cleared, revised));
		Check(StripCharacterFormatting(edit, line, false, unwrap));
	}
	else
	{
		Check(partition.Collect(outer, 0, outer->v.element.children.length, left, right, trailing));
		for(UINT i = 0; i < split; i++)
		{
			Check(revised.Append(EditChild(original, i)));
		}
		if(left.Length())
		{
			Check(edit.SetChildren(outer, left));
			Check(revised.Append(outer));
		}
		Check(revised.Append(inserted));
		if(right.Length())
		{
			GumboNode* tail = outer;
			if(left.Length())
			{
				Check(CloneTritonDomShell(edit.Arena(), outer, &tail));
			}
			Check(edit.SetChildren(tail, right));
			Check(revised.Append(tail));
		}
		else if(!left.Length())
		{
			Check(edit.SetChildren(outer, empty));
		}
		for(UINT i = split + 1; i < original.length; i++)
		{
			Check(revised.Append(EditChild(original, i)));
		}
	}
	Check(CheckDomInsertion(parent, revised));
	Check(edit.SetChildren(parent, revised));
	Check(edit.Commit(offset, offset, placed));
	result = placed.range;

Cleanup:
	return hr;
}
