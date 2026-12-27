// A script-created component needs node adapters, not a style/layout projection.
// Use the native vectors, immutable identity prefixes and split transaction.
// A detached document container has no document metadata and represents a fragment.
UINT TritonBasicAdapterBytes ()
{
	return sizeof(CTritonBasicNode);
}

bool CTritonDomBinding::ExternallyHeld () const
{
	for(CTritonDomBinding* b = m_arena->bindings; b; b = b->m_next)
	{
		ITritonDomBinding* pin = b;
		pin->AddRef();
		if(pin->Release() > (b->scriptPin ? 1u : 0u))
		{
			return true;
		}
	}
	return false;
}

HRESULT ReadTritonNodeName (const GumboNode* node, BSTR* result, UINT limit)
{
	HRESULT hr;
	if(IsElement(node))
	{
		GumboStringPiece tag = node->v.element.original_tag;
		if(GUMBO_TAG_UNKNOWN == node->v.element.tag)
		{
			gumbo_tag_from_original_text(&tag);
		}
		else
		{
			tag.data = gumbo_normalized_tagname(node->v.element.tag);
			tag.length = TStrLenChecked(tag.data);
		}
		if(tag.length > limit)
		{
			CheckIf(tag.length > 3 * limit ||
				static_cast<UINT>(MultiByteToWideChar(CP_UTF8, 0, tag.data, tag.length, NULL, 0)) > limit,
				HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
		}
		Check(TritonUtf8ToBstr(tag.data, tag.length, result));
		if(GUMBO_NAMESPACE_HTML == node->v.element.tag_namespace)
		{
			CharUpperBuffW(*result, SysStringLen(*result));
		}
	}
	else
	{
		*result = SysAllocString(GUMBO_NODE_DOCUMENT == node->type ? L"#document-fragment" :
			GUMBO_NODE_COMMENT == node->type ? L"#comment" : L"#text");
		CheckAlloc(*result);
		hr = S_OK;
	}

Cleanup:
	return hr;
}

HRESULT CreateTritonBasicNode (CTritonDomArena* arena, GumboNode* source, BSTR value, LONG kind,
	bool deep, IHTMLDOMNode** result)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonDomArena> group;
	GumboNode* node = NULL;
	*result = NULL;
	CheckIf(!arena->owner || !arena->owner->guard, E_ACCESSDENIED);
	if(1 == kind)
	{
		hr = NewTritonElement(arena, value, result);
	}
	else if(3 == kind)
	{
		hr = CreateTritonDomText(arena, value, result);
	}
	else if(0 == kind)
	{
		CheckIf(!source, E_INVALIDARG);
		CTritonDomBinding* binding = CTritonDomBinding::Find(arena, source, IsElement(source));
		if(!binding)
		{
			binding = CTritonDomBinding::Find(arena, source);
		}
		if(binding)
		{
			SetInterface(*result, static_cast<IHTMLDOMNode*>(binding));
		}
		else
		{
			*result = __new CTritonBasicNode(arena, source);
			CheckAlloc(*result);
			hr = S_OK;
		}
	}
	else
	{
		Check(arena->NewGroup(&group));
		if(11 == kind)
		{
			node = static_cast<GumboNode*>(group->Allocate(sizeof(GumboNode)));
			CheckAlloc(node);
			node->type = GUMBO_NODE_DOCUMENT;
		}
		else
		{
			CheckIf(!source, E_INVALIDARG);
			Check(CloneDomNode(group, source, deep, true, &node, AttachedDocument(arena, source)));
		}
		group->SetRoot(node);
		Check(CreateBoundNode(group, node, result));
		if(kind < 0 && (IsElement(source) || source->type == GUMBO_NODE_DOCUMENT))
		{
			CTritonTextContent* fields = arena->Detached() ?
				(arena->bindings ? arena->bindings->Projection() : NULL) : arena->owner->document->GetTextContent();
			if(fields && fields->Forms())
			{
				TStackRef<ITritonDomBinding> binding;
				Check((*result)->QueryInterface(IID_PPV_ARGS(&binding)));
				Check(binding->GetBinding()->EnsureControls(fields, source));
			}
		}
	}

Cleanup:
	return hr;
}

// One splice for moves, removals, fragment expansion and literal text replacement.
// No parser, resource fetch, event or JS entry between changing links and commit.
static bool ChoiceTag (const GumboNode* node, GumboTag tag)
{
	return node && IsElement(node) && node->v.element.tag_namespace == GUMBO_NAMESPACE_HTML &&
		node->v.element.tag == tag;
}

static const GumboNode* OwningSelect (const GumboNode* parent)
{
	while(ChoiceTag(parent, GUMBO_TAG_OPTGROUP))
	{
		parent = parent->parent;
	}
	return ChoiceTag(parent, GUMBO_TAG_SELECT) ? parent : NULL;
}

static bool ChoiceContainer (const GumboNode* parent)
{
	const GumboNode* select = OwningSelect(parent);
	return select && LiveContainer(select->parent);
}

static void NotifyGroupChange (CTritonTextContent* content, const GumboNode* select)
{
	sysint index = content->FindDomElement(select);
	if(index >= 0 && content->GetElement(index).iField >= 0)
	{
		content->Forms()->Changed(content->GetElement(index).iField);
	}
}

HRESULT EditTritonNode (TritonLiveBatch& batch, CTritonDomBinding* target, CTritonDomBinding* added,
	CTritonDomBinding* removed, CTritonDomBinding* reference, bool replaceText, BSTR value, TritonNodeEdit edit)
{
	HRESULT hr = S_OK;
	const bool native = edit != ScriptNodeEdit;
	const bool group = edit == NativeGroupEdit;
	const bool choice = group || edit == NativeOptionEdit;
	TStackRef<CTritonDomArena> destination;
	TStackRef<CTritonDomArena> origin;
	CTritonDomMoves moves;
	CTritonDomArena* arena = NULL;
	CTritonDomArena* from = NULL;
	GumboVector old = {0};
	GumboVector other = {0};
	GumboVector next = {0};
	GumboVector left = {0};
	bool scopes = false;
	const GumboNode* changedSelect = NULL;
	const GumboNode* oldSelect = NULL;
	// Only the staged child (or its entire one-child fragment) can rejoin
	// directly. A split can rebase every binding, so flush before borrowing
	// any pointers for a different edit.
	if(batch.fragment && (!added || removed || target->Arena() != batch.arena ||
		(added != batch.fragment && added->Node()->parent != batch.fragment->Node())))
	{
		Check(batch.Flush(true));
	}
	bool returning = NULL != batch.fragment;
	arena = target->Arena();
	from = added && !returning ? added->Arena() : arena;
	// A successful commit may transfer the last binding from either arena
	// before the edit scopes can sweep their staged storage.
	destination.Set(arena);
	origin.Set(from);
	GumboNode* parent = target->Node();
	GumboNode* add = added ? added->Node() : NULL;
	if(returning && added == batch.fragment)
	{
		add = DomChildAt(DomChildren(add), 0);
	}
	GumboNode* original = add;
	GumboNode* remove = removed ? removed->Node() : NULL;
	GumboNode* before = reference ? reference->Node() : NULL;
	bool fragment = add && GUMBO_NODE_DOCUMENT == add->type;
	GumboNode* donor = fragment ? add : add ? add->parent : NULL;
	bool separate = donor && donor != parent;
	UINT depth = 0;
	bool connected = !arena->Detached();
	bool joining = connected && from != arena;
	CheckIf(!arena->owner || from->owner != static_cast<CTritonDomOwner*>(arena->owner),
		native ? E_INVALIDARG : E_ACCESSDENIED);
	CTritonDocument* live = connected || !from->Detached() ? arena->owner->document : NULL;
	if(native)
	{
		CheckIf(!arena->owner->document, OLE_E_NOCONNECTION);
		CheckIf(arena->owner->guard || arena->Basic() || from->Basic(), E_ACCESSDENIED);
		CheckIf(live && !live->CanWriteNativeDom(), E_ACCESSDENIED);
		CheckIf(connected && AttachedDocument(arena, parent) != live, OLE_E_NOCONNECTION);
		CheckIf(!from->Detached() && add && AttachedDocument(from, add) != live, OLE_E_NOCONNECTION);
		const GumboNode* staged = arena->NativeFragmentRoot();
		const GumboNode* source = from->NativeFragmentRoot();
		if(staged || source)
		{
			Check(CheckFragmentEdit(staged ? arena : from));
		}
		// The root can collect nodes for validation at insertion. Parsed
		// markup, even at the root, must pass the same branch checks as
		// an edit inside an ordinary staged element.
		bool inside = !choice && staged && (parent != staged || edit == NativeMarkupEdit);
		if(inside)
		{
			CheckIf(!LiveContainer(parent, staged), E_ACCESSDENIED);
			CheckIf(remove && !LiveBranch(arena, remove, false), E_ACCESSDENIED);
			CheckIf(replaceText && !CanReplaceLiveChildren(arena, parent), E_ACCESSDENIED);
			CheckIf(add && !LiveBranch(from, add, true), E_ACCESSDENIED);
		}
		if(!choice && source && donor && donor != source)
		{
			CheckIf(!LiveContainer(donor, source) || !LiveBranch(from, add, false), E_ACCESSDENIED);
		}
		if(group)
		{
			CheckIf(!arena->owner->document->CanWriteNativeDom(), E_ACCESSDENIED);
			CheckIf(!ChoiceTag(parent, GUMBO_TAG_SELECT) || replaceText || fragment ||
				(add && remove) || (!add && !remove), E_INVALIDARG);
			CheckIf(donor && donor != source && !ChoiceTag(donor, GUMBO_TAG_SELECT), E_INVALIDARG);
			CheckIf((connected && !ChoiceContainer(parent)) ||
				(donor && !from->Detached() && !ChoiceContainer(donor)), E_ACCESSDENIED);
			Check(CheckInertBranch(from, add ? add : remove, NativeGroupSubtree, 1));
			changedSelect = connected ? parent : NULL;
			oldSelect = separate && !from->Detached() ? donor : NULL;
		}
		else if(joining || (inside && add))
		{
			const InertSource import = edit == NativeOptionEdit ? NativeOptionSubtree : NativeSubtree;
			Check(CheckInertBranch(from, add, import, 1));
		}
	}
	else
	{
		CheckIf(!arena->owner->guard || (arena->Detached() && !arena->Basic()) ||
			(from->Detached() && !from->Basic()), E_ACCESSDENIED);
	}
	CheckIf((before && before->parent != parent) || (remove && remove->parent != parent), E_INVALIDARG);
	// Generic DOM and script edits still use the ordinary container rules.
	if(NativeOptionEdit == edit)
	{
		const GumboNode* option = replaceText ? parent : add ? add : remove;
		CheckIf(!ChoiceTag(option, GUMBO_TAG_OPTION), E_INVALIDARG);
		CheckIf(connected && !ChoiceContainer(replaceText ? parent->parent : parent), E_ACCESSDENIED);
		if(add)
		{
			CheckIf(!from->Detached() && !ChoiceContainer(donor), E_ACCESSDENIED);
			const GumboVector& children = add->v.element.children;
			for(UINT i = 0; i < children.length; ++i)
			{
				CheckIf(IsElement(DomChildAt(&children, i)), E_ACCESSDENIED);
			}
		}
	}
	if(live)
	{
		CheckIf(!choice && connected && !LiveContainer(DomChildren(parent) ? parent : parent->parent), E_ACCESSDENIED);
		CheckIf(add && (!LiveBranch(arena, add, joining || returning) ||
			(!choice && !returning && !from->Detached() && !LiveContainer(donor))), E_ACCESSDENIED);
		CheckIf(remove && !LiveBranch(arena, remove, false), E_ACCESSDENIED);
		if(replaceText && connected && DomChildren(parent))
		{
			CheckIf(!CanReplaceLiveChildren(arena, parent), E_ACCESSDENIED);
		}
	}
	if(replaceText && !DomChildren(parent))
	{
		if(connected)
		{
			Check(live->BeginLiveEdit());
			Check(batch.Flush(true));
			hr = ReplaceLiveCharacters(live, arena, parent, value, false);
			goto Cleanup;
		}
		VARIANT text = {0};
		text.vt = VT_BSTR;
		text.bstrVal = value;
		hr = target->put_nodeValue(text);
		goto Cleanup;
	}
	CheckIf(!DomChildren(parent) || (IsElement(parent) && IsVoidElement(parent->v.element)), E_INVALIDARG);
	// Clearing an already empty fragment has no children to split or
	// regroup. In particular, it need not publish preceding live moves.
	CheckIfIgnore(replaceText && !add && !connected && GUMBO_NODE_DOCUMENT == parent->type &&
		!DomChildren(parent)->length && !SysStringLen(value), S_FALSE);
	CheckIfIgnore(add && (add == before || add == remove), S_OK);
	for(GumboNode* scan = parent; scan; scan = scan->parent)
	{
		CheckIf(scan == add, E_INVALIDARG);
		++depth;
	}
	CheckIf(add && depth + TritonDomDepth(add) - (fragment ? 1 : 0) > 256, HRESULT_FROM_WIN32(ERROR_STACK_OVERFLOW));
	if(live && !native)
	{
		Check(live->BeginLiveEdit());
	}
	// Link one live element into a private empty fragment immediately, but
	// retain its live storage until a read needs projection or it rejoins.
	bool staging = !native && !connected && !from->Detached() && !remove && !before && IsElement(add) &&
		GUMBO_NODE_DOCUMENT == parent->type && !DomChildren(parent)->length &&
		target->scriptPin && !target->Projection() && !target->ExternallyHeld() && live->CanDeferFragmentMove(add);
	if(!native && (staging || (add && !fragment && !remove && (connected || !target->Projection()) &&
		(arena == from || (from->Detached() && !donor && !added->Projection() && !added->ExternallyHeld())))))
	{
		hr = RelinkNode(batch, arena, from, parent, add, before, staging ? target : NULL);
		goto Cleanup;
	}
	if(!native && connected && replaceText && !fragment)
	{
		const GumboVector* current = DomChildren(parent);
		GumboNode* child = DomChildAt(current, 0);
		if(!child || (current->length == 1 && !DomChildren(child) && !NodeHeader(child).serial))
		{
			// No exposed child can observe a split. Keep the original for
			// rollback and defer a single projection across literal updates.
			if(!batch.arena)
			{
				batch.arena = arena;
				arena->BeginEdit();
			}
			Check(batch.Touch(parent, 1));
			if(SysStringLen(value))
			{
				add = static_cast<GumboNode*>(arena->Allocate(sizeof(GumboNode)));
				CheckAlloc(add);
				add->type = GUMBO_NODE_TEXT;
				Check(arena->CopyUtf8(value, &add->v.text.text));
				add->v.text.start_pos.offset = arena->NextTextPosition();
			}
			CheckIf(!arena->Permitted(), E_ABORT);
			GumboVector& writable = MutableChildren(parent);
			if(child)
			{
				child->parent = NULL;
			}
			writable.length = add ? 1 : 0;
			writable.data[0] = add;
			IndexChildren(parent, 0);
			hr = S_FALSE;
			goto Cleanup;
		}
	}
	Check(batch.Flush(true));
	arena->BeginEdit();
	from->BeginEdit();
	scopes = true;
	if(replaceText && SysStringLen(value))
	{
		add = static_cast<GumboNode*>(arena->Allocate(sizeof(GumboNode)));
		CheckAlloc(add);
		add->type = GUMBO_NODE_TEXT;
		Check(arena->CopyUtf8(value, &add->v.text.text));
		add->v.text.start_pos.offset = arena->NextTextPosition();
	}
	old = *DomChildren(parent);
	if(joining && !fragment)
	{
		Check(moves.Join(arena, from, original, &add));
	}
	if(separate)
	{
		other = *DomChildren(donor);
		if(!fragment && other.length > 1)
		{
			left.capacity = other.length - 1;
			left.data = static_cast<void**>(from->Allocate(left.capacity * sizeof(void*)));
			CheckAlloc(left.data);
			for(UINT i = 0; i < other.length; ++i)
			{
				if(other.data[i] != original)
				{
					left.data[left.length++] = other.data[i];
				}
			}
		}
	}
	next.capacity = (replaceText ? 0 : old.length) + (fragment ? other.length : add ? 1 : 0);
	if(next.capacity)
	{
		next.data = static_cast<void**>(arena->Allocate(next.capacity * sizeof(void*)));
		CheckAlloc(next.data);
	}
	for(UINT i = 0; i <= old.length; ++i)
	{
		GumboNode* current = DomChildAt(&old, i);
		if(add && before == current)
		{
			if(fragment)
			{
				for(UINT j = 0; j < other.length; ++j)
				{
					GumboNode* child = DomChildAt(&other, j);
					if(joining)
					{
						Check(moves.Join(arena, from, child, &child));
					}
					next.data[next.length++] = child;
				}
			}
			else
			{
				next.data[next.length++] = add;
			}
		}
		if(current && current != remove && !replaceText && current != add)
		{
			next.data[next.length++] = current;
		}
	}
	for(UINT i = 0; i < old.length; ++i)
	{
		GumboNode* current = DomChildAt(&old, i);
		if(current == remove || replaceText)
		{
			current->parent = NULL;
			current->index_within_parent = 0;
		}
	}
	if(separate)
	{
		BindDomChildren(donor, left);
		if(joining && !fragment)
		{
			original->parent = NULL;
			original->index_within_parent = 0;
		}
	}
	BindDomChildren(parent, next);
	// A consumed fragment remains usable. Rebase the empty donor too, so it
	// cannot retain a projection containing the transferred controls.
	hr = moves.Split(arena, from, joining && !fragment ? original : NULL);
	if(SUCCEEDED(hr) && live)
	{
		hr = native ? live->ProjectNativeEdit(moves) : live->ProjectLiveEdit(moves);
	}
	else if(SUCCEEDED(hr))
	{
		hr = moves.Prepare(NULL);
		if(SUCCEEDED(hr))
		{
			if(arena->Permitted())
			{
				moves.Commit(NULL);
			}
			else
			{
				hr = E_ABORT;
			}
		}
	}
	if(FAILED(hr))
	{
		++arena->owner->metrics.rollbacks;
		BindDomChildren(parent, old);
		if(separate)
		{
			BindDomChildren(donor, other);
		}
		else if(add && !donor)
		{
			add->parent = NULL;
			add->index_within_parent = 0;
		}
	}

Cleanup:
	if(scopes)
	{
		if(from->Detached() && !from->bindings)
		{
			from->SetRoot(NULL);
		}
		if(arena->Detached() && !arena->bindings)
		{
			arena->SetRoot(NULL);
		}
		from->EndEdit();
		arena->EndEdit();
		// Refresh both surviving controls only after publishing the new order.
		if(SUCCEEDED(hr) && (changedSelect || oldSelect) && arena->owner->document)
		{
			TStackRef<CTritonTextContent> content(arena->owner->document->GetTextContent());
			if(changedSelect)
			{
				NotifyGroupChange(content, changedSelect);
			}
			if(oldSelect)
			{
				NotifyGroupChange(content, oldSelect);
			}
		}
	}
	return hr;
}
