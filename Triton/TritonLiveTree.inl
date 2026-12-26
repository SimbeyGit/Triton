// Keep the native links authoritative during a script turn. Save each
// touched parent's original vector once. The edit scope keeps both versions
// alive until an observable operation or the turn boundary needs projection.
struct TritonLiveBatch::Saved
{
	Saved* next;
	GumboNode* parent;
	GumboVector original;
	bool attributes;
};

static GumboVector& MutableChildren (GumboNode* parent)
{
	return GUMBO_NODE_DOCUMENT == parent->type ? parent->v.document.children : parent->v.element.children;
}

static HRESULT ReserveChildren (CTritonDomArena* storage, GumboVector& current, UINT count, bool copy)
{
	HRESULT hr = S_OK;
	if(copy || count > current.capacity)
	{
		UINT capacity = max(current.length, 4u);
		if(count > capacity)
		{
			capacity = max(count, capacity * 2);
		}
		void** data = static_cast<void**>(storage->Allocate(capacity * sizeof(void*)));
		CheckAlloc(data);
		if(current.length)
		{
			CopyMemory(data, current.data, current.length * sizeof(void*));
		}
		current.data = data;
		current.capacity = capacity;
	}

Cleanup:
	return hr;
}

HRESULT TritonLiveBatch::Touch (GumboNode* parent, UINT capacity)
{
	HRESULT hr;
	GumboVector& current = MutableChildren(parent);
	Saved* item = saved;
	while(item && (item->attributes || item->parent != parent))
	{
		item = item->next;
	}
	if(!item)
	{
		item = static_cast<Saved*>(arena->Allocate(sizeof(Saved)));
		CheckAlloc(item);
		item->parent = parent;
		item->attributes = false;
		item->original = current;
		item->next = saved;
		saved = item;
	}
	hr = ReserveChildren(arena, current, capacity, current.data == item->original.data);

Cleanup:
	return hr;
}

HRESULT TritonLiveBatch::TouchAttributes (CTritonDomArena* storage, GumboNode* node)
{
	HRESULT hr = S_OK;
	if(!arena)
	{
		arena = storage;
		arena->BeginEdit();
	}
	CheckIf(arena != storage, E_UNEXPECTED);
	Saved* item = saved;
	while(item && (!item->attributes || item->parent != node))
	{
		item = item->next;
	}
	if(!item)
	{
		item = static_cast<Saved*>(arena->Allocate(sizeof(Saved)));
		CheckAlloc(item);
		item->parent = node;
		item->attributes = true;
		item->original = node->v.element.attributes;
		item->next = saved;
		saved = item;
	}

Cleanup:
	return hr;
}

// Stage only an opening tag. If its byte extent moves, the normal transaction
// must rebuild the boundary map and relocate retained selections and ranges.
HRESULT TritonLiveBatch::TryAttributeUpdate ()
{
	HRESULT hr = S_FALSE;
	CMemoryStream tag;
	const GumboAttribute* before = NULL;
	const GumboAttribute* after = NULL;
	CheckIfIgnore(!saved || saved->next || !saved->attributes, S_FALSE);
	const GumboVector& current = saved->parent->v.element.attributes;
	CheckIfIgnore(current.length != saved->original.length || current.length > 64, S_FALSE);
	for(UINT i = 0; i < current.length; ++i)
	{
		if(current.data[i] != saved->original.data[i])
		{
			CheckIfIgnore(before, S_FALSE);
			before = static_cast<const GumboAttribute*>(saved->original.data[i]);
			after = static_cast<const GumboAttribute*>(current.data[i]);
		}
	}
	CheckIfIgnore(!before || before->attr_namespace != GUMBO_ATTR_NAMESPACE_NONE ||
		after->attr_namespace != GUMBO_ATTR_NAMESPACE_NONE || strcmp(before->name, after->name) ||
		(strcmp(after->name, "style") && strncmp(after->name, SLP("data-"))), S_FALSE);
	CTritonDocument* document = arena->owner->document;
	CheckIf(!document, E_ABORT);
	CTritonTextContent* content = document->GetTextContent();
	CheckIf(!content || content->DomArena() != arena, E_ABORT);
	sysint index = content->FindDomElement(saved->parent);
	CheckIfIgnore(index < 0, S_FALSE);
	const TritonStyledElement& entry = content->GetElement(index);
	CheckIfIgnore(entry.cbInnerStart - entry.cbMarkupStart > 4096, S_FALSE);
	INT length = TStrLenChecked(before->value);
	CheckIfIgnore(length != TStrLenChecked(after->value), S_FALSE);
	Check(AppendElementTag(tag, saved->parent->v.element, arena->serialization, false));
	CheckIfIgnore(tag.DataRemaining() != entry.cbInnerStart - entry.cbMarkupStart, S_FALSE);
	hr = document->UpdateLiveAttribute(arena, index, after->name, before->value, after->value, length, tag);

Cleanup:
	return hr;
}

HRESULT TritonLiveBatch::Flush (bool publish)
{
	HRESULT hr = S_OK;
	if(arena)
	{
		CTritonDomMoves moves;
		if(publish && arena->Permitted())
		{
			if(fragment)
			{
				// The subtree stayed detached. Give it independent storage and
				// transfer its bindings and controls in the normal transaction.
				hr = moves.Split(fragment->Arena(), arena, NULL);
			}
			else
			{
				hr = TryAttributeUpdate();
			}
			if(SUCCEEDED(hr) && (fragment || S_FALSE == hr))
			{
				hr = arena->owner->document->ProjectLiveEdit(moves);
			}
		}
		else
		{
			hr = E_ABORT;
		}
		if(FAILED(hr))
		{
			if(fragment)
			{
				GumboVector& children = MutableChildren(fragment->Node());
				children.data[0] = NULL;
				children.length = 0;
			}
			// Only private, previously disconnected imports may be batched.
			// A failed publication retires the realm before further calls.
			for(Saved* item = saved; item; item = item->next)
			{
				if(item->attributes)
				{
					item->parent->v.element.attributes = item->original;
				}
				else
				{
					BindDomChildren(item->parent, item->original);
				}
			}
			++arena->owner->metrics.rollbacks;
			if(E_OUTOFMEMORY != hr)
			{
				// Never continue a realm whose provisional imports were undone.
				hr = HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA);
			}
		}
		fragment = NULL;
		saved = NULL;
		arena->EndEdit();
		arena = NULL;
	}
	return hr;
}

// Only ordinary HTML content and complete supported controls can cross the
// live boundary. No raw-text contexts, executable content, resource elements,
// top-layer state, foreign content or new navigations.
static bool LiveTag (const GumboNode* node)
{
	if(!IsElement(node))
	{
		return true;
	}
	const GumboElement& e = node->v.element;
	if(GUMBO_NAMESPACE_HTML != e.tag_namespace)
	{
		return false;
	}
	switch(e.tag)
	{
	case GUMBO_TAG_DIV:
	case GUMBO_TAG_SPAN:
	case GUMBO_TAG_P:
	case GUMBO_TAG_B:
	case GUMBO_TAG_I:
	case GUMBO_TAG_U:
	case GUMBO_TAG_S:
	case GUMBO_TAG_STRONG:
	case GUMBO_TAG_EM:
	case GUMBO_TAG_CODE:
	case GUMBO_TAG_SMALL:
	case GUMBO_TAG_BR:
	case GUMBO_TAG_HR:
	case GUMBO_TAG_PRE:
	case GUMBO_TAG_BLOCKQUOTE:
	case GUMBO_TAG_OL:
	case GUMBO_TAG_UL:
	case GUMBO_TAG_LI:
	case GUMBO_TAG_DL:
	case GUMBO_TAG_DT:
	case GUMBO_TAG_DD:
	case GUMBO_TAG_SECTION:
	case GUMBO_TAG_ARTICLE:
	case GUMBO_TAG_ASIDE:
	case GUMBO_TAG_HEADER:
	case GUMBO_TAG_MAIN:
	case GUMBO_TAG_FOOTER:
	case GUMBO_TAG_NAV:
	case GUMBO_TAG_H1:
	case GUMBO_TAG_H2:
	case GUMBO_TAG_H3:
	case GUMBO_TAG_H4:
	case GUMBO_TAG_H5:
	case GUMBO_TAG_H6:
	case GUMBO_TAG_LABEL:
	case GUMBO_TAG_TABLE:
	case GUMBO_TAG_CAPTION:
	case GUMBO_TAG_COLGROUP:
	case GUMBO_TAG_COL:
	case GUMBO_TAG_THEAD:
	case GUMBO_TAG_TFOOT:
	case GUMBO_TAG_TBODY:
	case GUMBO_TAG_TR:
	case GUMBO_TAG_TD:
	case GUMBO_TAG_TH:
	case GUMBO_TAG_BUTTON:
	case GUMBO_TAG_FIELDSET:
	case GUMBO_TAG_LEGEND:
	case GUMBO_TAG_SELECT:
	case GUMBO_TAG_OPTION:
	case GUMBO_TAG_OPTGROUP:
	case GUMBO_TAG_TEXTAREA:
		return true;
	case GUMBO_TAG_INPUT:
		{
			const GumboAttribute* type = gumbo_get_attribute(&e.attributes, "type");
			return !type || (lstrcmpiA(type->value, "file") && lstrcmpiA(type->value, "password") &&
				lstrcmpiA(type->value, "image"));
		}
	}
	return false;
}

static bool LiveContainer (const GumboNode* node, const GumboNode* fragment)
{
	for(; node; node = node->parent)
	{
		if(node == fragment)
		{
			return true;
		}
		if(!IsElement(node) || (fragment && !LiveTag(node)))
		{
			return false;
		}
		GumboTag tag = node->v.element.tag;
		// Permit ordinary siblings of the body. Head, body and html
		// themselves still fail the branch removal and import checks.
		if(GUMBO_TAG_BODY == tag || GUMBO_TAG_HTML == tag)
		{
			return true;
		}
		if(GUMBO_TAG_FORM == tag || GUMBO_TAG_DIALOG == tag || GUMBO_TAG_DETAILS == tag)
		{
			continue;
		}
		if(!LiveTag(node) || tag == GUMBO_TAG_SELECT || tag == GUMBO_TAG_TEXTAREA || tag == GUMBO_TAG_OPTION)
		{
			return false;
		}
	}
	return false;
}

static bool LiveBranch (CTritonDomArena* arena, const GumboNode* node, bool importing)
{
	if(!arena->Permitted() || !LiveTag(node))
	{
		return false;
	}
	if(importing && IsElement(node))
	{
		const GumboVector& attrs = node->v.element.attributes;
		for(UINT i = 0; i < attrs.length; ++i)
		{
			PCSTR name = static_cast<GumboAttribute*>(attrs.data[i])->name;
			if(!strncmp(name, "on", 2) || !strcmp(name, "src") || !strcmp(name, "href") ||
				!strcmp(name, "form") || !strcmp(name, "srcset") ||
				!strcmp(name, "formaction") || !strcmp(name, "background"))
			{
				return false;
			}
		}
	}
	const GumboVector* children = DomChildren(node);
	for(UINT i = 0; children && i < children->length; ++i)
	{
		if(!LiveBranch(arena, DomChildAt(children, i), importing))
		{
			return false;
		}
	}
	return true;
}

static bool CanReplaceLiveChildren (CTritonDomArena* arena, const GumboNode* node)
{
	const GumboVector* children = DomChildren(node);
	for(UINT i = 0; i < children->length; ++i)
	{
		if(!LiveBranch(arena, DomChildAt(children, i), false))
		{
			return false;
		}
	}
	return true;
}

static bool NativeTextTarget (CTritonDomArena* arena, const GumboNode* node, const GumboNode* fragment)
{
	if(node == fragment)
	{
		return CanReplaceLiveChildren(arena, node);
	}
	// Allow output as a text destination without extending script import permissions.
	if(GUMBO_NAMESPACE_HTML == node->v.element.tag_namespace && GUMBO_TAG_OUTPUT == node->v.element.tag)
	{
		return LiveContainer(node->parent) && CanReplaceLiveChildren(arena, node);
	}
	return LiveTag(node) && LiveContainer(node, fragment) && CanReplaceLiveChildren(arena, node);
}

static VOID IndexChildren (GumboNode* parent, UINT start)
{
	GumboVector& children = MutableChildren(parent);
	for(UINT i = start; i < children.length; ++i)
	{
		GumboNode* child = DomChildAt(&children, i);
		child->index_within_parent = i;
		child->parent = parent;
	}
}

// Pure relinks and imports without external observers need no component
// rebuild. A geometric buffer gives repeated appends amortized growth.
static HRESULT RelinkNode (TritonLiveBatch& batch, CTritonDomArena* arena, CTritonDomArena* from,
	GumboNode* parent, GumboNode* add, GumboNode* before, CTritonDomBinding* staging)
{
	HRESULT hr;
	CTritonDomMoves moves;
	GumboNode* donor = add->parent;
	bool connected = !arena->Detached();
	GumboVector& children = MutableChildren(parent);
	UINT at = before ? before->index_within_parent : children.length;
	UINT start = at;
	if(connected || staging)
	{
		if(!batch.arena)
		{
			batch.arena = staging ? from : arena;
			batch.arena->BeginEdit();
		}
		if(staging)
		{
			// The fragment owns its vector. Only the live parent needs a
			// saved vector, even when the same fragment is used repeatedly.
			Check(ReserveChildren(arena, children, 1, false));
		}
		else
		{
			Check(batch.Touch(parent, children.length + 1));
		}
		if(donor && donor != parent && !batch.fragment)
		{
			Check(batch.Touch(donor, MutableChildren(donor).length));
		}
	}
	else
	{
		void** previous = children.data;
		Check(ReserveChildren(arena, children, children.length + 1, false));
		if(children.data != previous)
		{
			arena->Free(previous);
		}
	}
	if(arena != from && !staging)
	{
		Check(moves.Join(arena, from, add, &add));
	}
	CheckIf(!arena->Permitted(), E_ABORT);
	if(donor)
	{
		GumboVector& old = MutableChildren(donor);
		UINT index = add->index_within_parent;
		--old.length;
		MoveMemory(old.data + index, old.data + index + 1, (old.length - index) * sizeof(void*));
		old.data[old.length] = NULL;
		if(donor == parent)
		{
			start = min(index, start);
			if(index < at)
			{
				--at;
			}
		}
		else
		{
			IndexChildren(donor, index);
		}
	}
	MoveMemory(children.data + at + 1, children.data + at, (children.length - at) * sizeof(void*));
	children.data[at] = add;
	++children.length;
	IndexChildren(parent, start);
	batch.fragment = staging;
	moves.Commit(NULL, arena);
	++arena->owner->metrics.relinks;
	hr = S_OK;

Cleanup:
	if(!connected && FAILED(hr))
	{
		// Successful joins own every imported block. Only a failed import
		// needs a reachability pass over the detached destination.
		arena->BeginEdit();
		arena->EndEdit();
	}
	return hr;
}
