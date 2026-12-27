// A parser tree has no site, resources or script queue. Only checked copies
// in a guarded native component can reach the structural transaction.
// Keep dirty values in the same native controls used when an attached
// subtree is detached. Clones copy live state separately from attributes.
static bool HasCloneControls (const GumboNode* node)
{
	if(IsElement(node))
	{
		GumboTag tag = node->v.element.tag;
		if(tag == GUMBO_TAG_INPUT || tag == GUMBO_TAG_TEXTAREA)
		{
			return true;
		}
	}
	const GumboVector* children = DomChildren(node);
	for(UINT i = 0; children && i < children->length; ++i)
	{
		if(HasCloneControls(DomChildAt(children, i)))
		{
			return true;
		}
	}
	return false;
}

static HRESULT CopyCloneControls (CTritonTextContent* from, CTritonTextContent* to,
	const GumboNode* original, const GumboNode* copy, CTritonDomArena* arena)
{
	HRESULT hr = S_OK;
	CheckIf(!arena->Permitted(), E_ABORT);
	if(IsElement(copy) && (copy->v.element.tag == GUMBO_TAG_TEXTAREA ||
		(copy->v.element.tag == GUMBO_TAG_INPUT && LiveTag(copy))))
	{
		sysint index = from->FindDomElement(original);
		if(index >= 0)
		{
			Check(from->CopyLiveControl(*to, index, to->FindDomElement(copy)));
		}
	}
	const GumboVector* children = DomChildren(copy);
	for(UINT i = 0; children && i < children->length; ++i)
	{
		Check(CopyCloneControls(from, to, DomChildAt(DomChildren(original), i), DomChildAt(children, i), arena));
	}

Cleanup:
	return hr;
}

HRESULT CTritonDomBinding::EnsureControls (CTritonTextContent* source, const GumboNode* original)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonTextContent> projection;
	CheckIf(!m_arena->Detached() || !m_arena->Basic() || !m_arena->owner->guard, E_ACCESSDENIED);
	CheckIfIgnore(m_detached || (source && !HasCloneControls(m_node)), S_OK);
	Check(CTritonTextContent::Create(m_arena->m_root, &projection, false, CssScreen, NULL, NULL, -1, -1,
		NULL, NULL, NULL, NULL, NULL, false, m_arena));
	projection->SetDomTree(m_arena, NULL);
	if(source)
	{
		Check(CopyCloneControls(source, projection, original, m_node, m_arena));
	}
	SIZE_T bytes = projection->ProjectionPayload();
	CheckIf(!m_arena->CanAllocate(bytes), E_OUTOFMEMORY);
	m_arena->Debit(bytes);
	for(CTritonDomBinding* pin = m_arena->bindings; pin; pin = pin->m_next)
	{
		pin->m_detached.Set(projection);
	}

Cleanup:
	return hr;
}

static bool LocalInputType (PCSTR type)
{
	static const PCSTR names[] = {"text", "checkbox", "radio", "number", "search", "tel", "email", "url", "date", "button"};
	for(UINT i = 0; i < ARRAYSIZE(names); ++i)
	{
		if(!lstrcmpiA(type, names[i]))
		{
			return true;
		}
	}
	return false;
}

static bool OrdinaryAttribute (GumboTag tag, PCSTR name)
{
	return !strcmp(name, "class") || !strcmp(name, "title") || !strcmp(name, "role") || !strcmp(name, "hidden") ||
		((GUMBO_TAG_INPUT == tag || GUMBO_TAG_TEXTAREA == tag) && !strcmp(name, "placeholder")) ||
		!strcmp(name, "lang") || !strcmp(name, "dir") || !strncmp(name, "data-", 5) ||
		!strncmp(name, "aria-", 5) || (!strcmp(name, "id") && tag != GUMBO_TAG_FORM &&
		tag != GUMBO_TAG_SCRIPT && tag != GUMBO_TAG_BASE);
}

static bool ConstructionAttribute (GumboTag tag, PCSTR key, PCSTR value)
{
	if(tag == GUMBO_TAG_INPUT)
	{
		if(!strcmp(key, "type"))
		{
			return !value || LocalInputType(value);
		}
		return !strcmp(key, "checked") || !strcmp(key, "value") || !strcmp(key, "disabled") ||
			!strcmp(key, "readonly") || !strcmp(key, "placeholder");
	}
	if(tag == GUMBO_TAG_BUTTON)
	{
		return (!strcmp(key, "type") && value && !lstrcmpiA(value, "button")) || !strcmp(key, "disabled");
	}
	if(tag == GUMBO_TAG_OPTION)
	{
		return !strcmp(key, "selected") || !strcmp(key, "value") || !strcmp(key, "disabled");
	}
	return (tag == GUMBO_TAG_SELECT || tag == GUMBO_TAG_TEXTAREA) && !strcmp(key, "disabled");
}

static HRESULT CheckInertBranch (CTritonDomArena* arena, const GumboNode* node, InertSource source, UINT depth)
{
	HRESULT hr = S_OK;
	CheckIf(depth > 256 || !arena->Permitted(), E_ACCESSDENIED);
	// This grammar is exclusive to native group transfers. Validate the
	// whole branch before unlinking it, even for a move within one page.
	if(source == NativeGroupSubtree)
	{
		if(depth == 1)
		{
			CheckIf(!ChoiceTag(node, GUMBO_TAG_OPTGROUP), E_INVALIDARG);
		}
		else if(node->type == GUMBO_NODE_TEXT || node->type == GUMBO_NODE_WHITESPACE)
		{
			if(depth == 2)
			{
				for(PCSTR p = node->v.text.text; *p; ++p)
				{
					CheckIf(!strchr(" \t\n\f\r", *p), E_ACCESSDENIED);
				}
			}
		}
		else
		{
			CheckIf(depth != 2 || !ChoiceTag(node, GUMBO_TAG_OPTION), E_ACCESSDENIED);
		}
	}
	if(GUMBO_NODE_DOCUMENT == node->type)
	{
		const GumboVector& children = node->v.document.children;
		for(UINT i = 0; i < children.length; ++i)
		{
			Check(CheckInertBranch(arena, DomChildAt(&children, i), source, depth));
		}
	}
	else if(IsElement(node))
	{
		const GumboElement& e = node->v.element;
		CheckIf(e.tag_namespace != GUMBO_NAMESPACE_HTML, E_ACCESSDENIED);
		CheckIf(!LiveTag(node) && e.tag != GUMBO_TAG_FORM && e.tag != GUMBO_TAG_A &&
			!(DocumentMarkup == source && (e.tag == GUMBO_TAG_HTML || e.tag == GUMBO_TAG_HEAD ||
			e.tag == GUMBO_TAG_TITLE || e.tag == GUMBO_TAG_BODY)), E_ACCESSDENIED);
		for(UINT i = 0; i < e.attributes.length; ++i)
		{
			const GumboAttribute* attr = static_cast<const GumboAttribute*>(e.attributes.data[i]);
			if(!strcmp(attr->name, "style"))
			{
				CTritonCssSheet sheet(false, CssScreen);
				CMemoryStream safe;
				UINT index = 0;
				Check(sheet.Inline(InlineReplace, "", "", attr->value, false, index, safe));
			}
			else if(NativeSubtree == source && GUMBO_TAG_SELECT == e.tag && !strcmp(attr->name, "size"))
			{
				// Only a bounded select row count can travel with a native subtree.
				PSTR end;
				LONG rows = strtol(attr->value, &end, 10);
				CheckIf(*end || rows < 1 || rows > TritonMaxSelectRows, E_ACCESSDENIED);
			}
			else if((NativeSubtree == source || NativeOptionSubtree == source) && !strcmp(attr->name, "tabindex"))
			{
				// Allow a numeric tab stop to travel with its element. The markup
				// parser and script attribute policy remain unchanged.
				PSTR end;
				LONG value = strtol(attr->value, &end, 10);
				CheckIf(end == attr->value || *end || value < SHRT_MIN || value > SHRT_MAX, E_ACCESSDENIED);
			}
			else
			{
				// A detached select configured by a native host may rejoin the tree.
				bool multiple = !arena->owner->guard && GUMBO_TAG_SELECT == e.tag && !strcmp(attr->name, "multiple");
				bool groupAttribute = source == NativeGroupSubtree && (!strcmp(attr->name, "label") ||
					(e.tag == GUMBO_TAG_OPTGROUP && !strcmp(attr->name, "disabled")));
				// Only the option passed to select.add gets this import permission.
				const bool optionLabel = source == NativeOptionSubtree && depth == 1 &&
					e.tag == GUMBO_TAG_OPTION && !strcmp(attr->name, "label");
				CheckIf(!multiple && !groupAttribute && !optionLabel && !OrdinaryAttribute(e.tag, attr->name) &&
					!ConstructionAttribute(e.tag, attr->name, attr->value), E_ACCESSDENIED);
			}
		}
		for(UINT i = 0; i < e.children.length; ++i)
		{
			Check(CheckInertBranch(arena, DomChildAt(&e.children, i), source, depth + 1));
		}
	}

Cleanup:
	return hr;
}

static HRESULT ParseInertFragment (CTritonDomArena* arena, const GumboNode* context, BSTR text, IHTMLDOMNode** result, bool native)
{
	HRESULT hr;
	TStackRef<CTritonDomArena> storage;
	TArray<GumboNode*> children;
	GumboVector list = {0};
	GumboNode neutral = {GUMBO_NODE_ELEMENT};
	*result = NULL;
	CheckIf(!arena->owner, OLE_E_NOCONNECTION);
	if(native)
	{
		const GumboNode* root = arena->NativeFragmentRoot();
		if(root)
		{
			Check(CheckFragmentEdit(arena));
			CheckIf(!LiveContainer(context, root), E_ACCESSDENIED);
			if(context == root)
			{
				// Parse top-level siblings as ordinary HTML children. A null
				// context would invoke the whole-document parser.
				neutral.v.element.tag = GUMBO_TAG_DIV;
				neutral.v.element.tag_namespace = GUMBO_NAMESPACE_HTML;
				context = &neutral;
			}
		}
		else
		{
			CTritonDocument* document = context ? AttachedDocument(arena, context) : NULL;
			CheckIf(!document || !document->CanWriteNativeDom(), E_ACCESSDENIED);
		}
	}
	else
	{
		CheckIf(!arena->owner->guard, E_ACCESSDENIED);
	}
	if(context)
	{
		CheckIf(!IsElement(context) || context->v.element.tag_namespace != GUMBO_NAMESPACE_HTML ||
			IsTritonRawTextTag(context->v.element.tag) || IsVoidElement(context->v.element), E_ACCESSDENIED);
	}
	Check(arena->NewGroup(&storage));
	GumboNode* root = static_cast<GumboNode*>(storage->Allocate(sizeof(GumboNode)));
	CheckAlloc(root);
	root->type = GUMBO_NODE_DOCUMENT;
	storage->SetRoot(root);
	Check(ParseTritonDomChildren(storage, text, true, context, children, native));
	if(children.Length())
	{
		list.capacity = children.Length();
		list.data = static_cast<void**>(storage->Allocate(sizeof(void*) * list.capacity));
		CheckAlloc(list.data);
		for(sysint i = 0; i < children.Length(); ++i)
		{
			Check(CheckInertBranch(storage, children[i], context ? FragmentMarkup : DocumentMarkup, 1));
			list.data[list.length++] = children[i];
		}
		BindDomChildren(root, list);
	}
	Check(CreateBoundNode(storage, root, result));

Cleanup:
	return hr;
}

HRESULT ParseTritonInert (CTritonDomArena* arena, const GumboNode* context, BSTR text, IHTMLDOMNode** result)
{
	return ParseInertFragment(arena, context, text, result, false);
}

static HRESULT InsertNativeMarkup (CTritonDomArena* arena, GumboNode* parent, GumboNode* before,
	bool inner, bool replace, BSTR text)
{
	HRESULT hr;
	TritonLiveBatch batch = {0};
	TStackRef<IHTMLDOMNode> fragment;
	TStackRef<IHTMLDOMNode> container;
	TStackRef<IHTMLDOMNode> reference;
	TStackRef<ITritonDomBinding> added;
	TStackRef<ITritonDomBinding> target;
	TStackRef<ITritonDomBinding> anchor;
	Check(ParseInertFragment(arena, parent, text, &fragment, true));
	Check(fragment.QueryInterface(&added));
	// Empty outerHTML still removes the replaced node.
	CheckIfIgnore(!inner && !replace && arena->NativeFragmentRoot() &&
		!DomChildren(added->GetBinding()->Node())->length, S_OK);
	Check(CreateBoundNode(arena, parent, &container));
	Check(container.QueryInterface(&target));
	if(before)
	{
		Check(CreateBoundNode(arena, before, &reference));
		Check(reference.QueryInterface(&anchor));
	}
	CTritonDomBinding* position = anchor ? anchor->GetBinding() : NULL;
	hr = EditTritonNode(batch, target->GetBinding(), added->GetBinding(), replace ? position : NULL,
		position, inner, NULL, NativeMarkupEdit);

Cleanup:
	return hr;
}

HRESULT TritonLiveBatch::Markup (CTritonDomBinding* target, bool outer, BSTR text)
{
	HRESULT hr;
	TStackRef<IHTMLDOMNode> fragment;
	TStackRef<ITritonDomBinding> access;
	TStackRef<IHTMLDOMNode> parent;
	TStackRef<ITritonDomBinding> container;
	GumboNode* context = target->Node();
	CTritonDomArena* storage = target->Arena();
	if(outer)
	{
		context = context->parent;
		CheckIfIgnore(!context, S_OK);
		CheckIf(!IsElement(context), E_ACCESSDENIED);
		Check(CreateTritonBasicNode(storage, context, NULL, 0, false, &parent));
		Check(parent.QueryInterface(&container));
	}
	Check(ParseTritonInert(storage, context, text, &fragment));
	Check(fragment.QueryInterface(&access));
	CTritonDomBinding* replace = outer ? target : NULL;
	hr = EditTritonNode(*this, outer ? container->GetBinding() : target, access->GetBinding(),
		replace, replace, !outer, NULL);

Cleanup:
	return hr;
}

HRESULT ReadTritonMarkup (CTritonDomBinding* target, bool outer, BSTR* result, UINT limit)
{
	HRESULT hr;
	CMemoryStream stream;
	sysint unused = 0;
	CTritonDomArena* arena = target->Arena();
	GumboNode* node = target->Node();
	CTritonDocument* live = AttachedDocument(arena, node);
	if(live)
	{
		CTritonTextContent* content = live->GetTextContent();
		sysint index = content->FindDomElement(node);
		CheckIf(index < 0, E_UNEXPECTED);
		const TritonStyledElement& entry = content->GetElement(index);
		CheckIf(entry.cbMarkupEnd - entry.cbMarkupStart > limit, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	}
	if(outer)
	{
		Check(SerializeNode(node, NULL, stream, unused, arena->serialization, NULL, NULL, -1, live));
	}
	else
	{
		Check(SerializeTritonFragment(node, stream, arena->serialization, NULL, live));
	}
	CheckIf(stream.DataRemaining() > limit, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	hr = TritonUtf8ToBstr(stream.DataRemaining() ? reinterpret_cast<PCSTR>(stream.GetReadPtr()) : "",
		stream.DataRemaining(), result);

Cleanup:
	return hr;
}
