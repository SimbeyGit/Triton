// An edit can produce multiple disconnected trees. Prepare one independently
// owned copy per retained component, including its COM-facing projection. No
// binding changes until the editor has accepted its projection and history.
struct CTritonDomMoves::Group
{
	TStackRef<CTritonDomArena> arena;
	TStackRef<CTritonTextContent> projection;
	const GumboNode* source;
	SIZE_T projectionBytes;

	HRESULT ChargeProjection ()
	{
		HRESULT hr = S_OK;
		SIZE_T bytes = projection->ProjectionPayload();
		if(bytes > projectionBytes)
		{
			CheckIf(!arena->CanAllocate(bytes - projectionBytes), E_OUTOFMEMORY);
			arena->Debit(bytes - projectionBytes);
			projectionBytes = bytes;
		}

	Cleanup:
		return hr;
	}
};

struct CTritonDomMoves::Move
{
	TStackRef<ITritonDomBinding> pin;
	TStackRef<ITritonDomBinding> light;
	TStackRef<CTritonTextContent> fields;
	sysint field;
	Group* group;
	GumboNode* node;
	ULONG serial;
	sysint index;
};

CTritonDomMoves::~CTritonDomMoves ()
{
	for(sysint i = 0; i < m_moves.Length(); ++i)
	{
		__delete m_moves[i];
	}
	for(sysint i = 0; i < m_groups.Length(); ++i)
	{
		__delete m_groups[i];
	}
	if(m_owner)
	{
		m_owner->detachedBytes -= m_charge;
	}
}

HRESULT CTritonDomMoves::Reserve (CTritonDomArena* arena, SIZE_T bytes)
{
	HRESULT hr = S_OK;
	if(!m_owner)
	{
		m_owner.Set(arena->owner);
	}
	CheckIf(!m_owner || m_owner != static_cast<CTritonDomOwner*>(arena->owner), E_INVALIDARG);
	CheckIf(!arena->CanAllocate(bytes), E_OUTOFMEMORY);
	m_owner->detachedBytes += bytes;
	if(m_owner->guard)
	{
		m_owner->metrics.allocated += bytes;
		m_owner->metrics.peakBytes = max(m_owner->metrics.peakBytes, m_owner->detachedBytes);
		m_owner->metrics.peakCharged = max(m_owner->metrics.peakCharged, m_owner->metrics.recordsHeld + m_owner->ScriptBytes());
	}
	m_charge += bytes;

Cleanup:
	return hr;
}

// Whole-tree edits rebuild the parser storage. Use the editor's element
// mapping, the original text-span rule and the saved history boundaries.
// A restored node with no surviving counterpart gets a fresh native key.
GumboNode* CTritonDomMoves::Successor (const GumboNode* node) const
{
	if(!m_before)
	{
		return NULL;
	}
	if(GUMBO_NODE_DOCUMENT == node->type)
	{
		return m_after->DomTree()->document;
	}
	sysint index = m_before->m_boundaries.Find(node);
	if(index < 0)
	{
		return NULL;
	}
	const TritonBoundaryNode& old = m_before->m_boundaries.Entry(index);
	if(IsElement(node))
	{
		sysint dst = old.element >= 0 ? (*m_mapping)[old.element] : -1;
		return dst >= 0 ? m_after->GetElement(dst).node : NULL;
	}
	if(ULONG_MAX == m_first)
	{
		const TritonBoundaryNode* restored = m_after->m_boundaries.Resolve(old.id);
		return restored && node->type == restored->dom->type ? const_cast<GumboNode*>(restored->dom) : NULL;
	}
	CTritonTextContent::TextMarkup span;
	if(GUMBO_NODE_COMMENT != node->type && S_OK == m_before->m_aTextMarkup.Find(node->v.text.start_pos.offset, &span) &&
		span.node == node && (span.start < m_first || span.start >= m_last))
	{
		ULONG position = span.start < m_last ? span.start : m_suffix + span.start - m_last;
		if(S_OK == m_after->m_aTextMarkup.Find(position, &span))
		{
			return span.node;
		}
	}
	return NULL;
}

bool CTritonDomMoves::Includes (const GumboNode* parent, const GumboNode* child) const
{
	// Unwrapping can leave an old vector pointing at an already moved child.
	return child->parent == parent && !Successor(child);
}

HRESULT CTritonDomMoves::Replace (CTritonTextContent& before, CTritonTextContent& after, const TArray<sysint>& mapping,
	ULONG first, ULONG last, ULONG suffix, IHTMLElement* adopted, sysint adoptedIndex)
{
	HRESULT hr;
	m_before = &before;
	m_after = &after;
	m_mapping = &mapping;
	m_first = first;
	m_last = last;
	m_suffix = suffix;
	for(sysint i = 0; i < before.m_boundaries.Count(); ++i)
	{
		const GumboNode* node = before.m_boundaries.Entry(i).dom;
		if(!IsElement(node) && GUMBO_NODE_DOCUMENT != node->type && NodeHeader(node).serial)
		{
			GumboNode* next = Successor(node);
			if(next)
			{
				Check(Pair(NULL, before.DomArena(), NULL, node, next));
			}
		}
	}
	Check(Split(before.DomArena()));
	if(adopted)
	{
		// The markup service inserts the validated tag around a range. Its
		// former children are separate components, even for a collapsed range.
		CTritonHtmlElement* element = static_cast<CTritonHtmlElement*>(static_cast<CTritonHtmlElementBase*>(adopted));
		CTritonDomArena* arena = element->Arena();
		CheckIf(!arena->Detached() || arena->owner != static_cast<CTritonDomOwner*>(before.DomArena()->owner) ||
			element->Node()->parent || adoptedIndex < 0, E_INVALIDARG);
		Check(Stage(arena, NULL, element->Node(), true));
		Check(element->m_srContent->CopyLiveControl(after, element->m_iElement, adoptedIndex));
	}
	Check(Prepare(&after));
	CheckIf(after.DomArena()->BytesUsed() > c_domLimit - before.DomArena()->owner->detachedBytes, E_OUTOFMEMORY);

Cleanup:
	return hr;
}

HRESULT CTritonDomMoves::Pair (Group* group, CTritonDomArena* first, CTritonDomArena* second,
	const GumboNode* source, GumboNode* copy)
{
	HRESULT hr = S_OK;
	Move* item = NULL;
	CheckIf(!first->Permitted(), E_ABORT);
	// No native adapter or wrapper can exist for an unidentified node.
	bool identified = 0 != NodeHeader(source).serial;
	CTritonDomBinding* binding = identified ? CTritonDomBinding::Find(first, source) : NULL;
	if(identified && !binding && second)
	{
		binding = CTritonDomBinding::Find(second, source);
	}
	CTritonDomBinding* light = NULL;
	if(identified && first->owner && IsElement(source))
	{
		light = CTritonDomBinding::Find(first, source, true);
		if(!light && second)
		{
			light = CTritonDomBinding::Find(second, source, true);
		}
	}
	// A history arena can be retried after a failed replay. Only write to
	// unpublished, disposable copies here. Stage surviving character keys.
	bool historyTarget = m_before && !group;
	if(!historyTarget)
	{
		NodeHeader(copy).serial = NodeHeader(source).serial;
	}
	CTritonTextContent* fields = NULL;
	sysint field = -1;
	if(IsElement(source))
	{
		GumboTag tag = source->v.element.tag;
		if(GUMBO_TAG_INPUT == tag || GUMBO_TAG_BUTTON == tag || GUMBO_TAG_TEXTAREA == tag ||
			GUMBO_TAG_SELECT == tag || GUMBO_TAG_OPTION == tag)
		{
			CTritonDomArena* origin = first;
			for(UINT i = 0; i < 2 && origin; ++i)
			{
				if(origin->Detached())
				{
					fields = origin->bindings ? origin->bindings->Projection() : NULL;
				}
				else
				{
					fields = origin->owner->document->GetTextContent();
				}
				field = fields ? fields->FindDomElement(source) : -1;
				if(field >= 0)
				{
					break;
				}
				origin = second;
			}
		}
	}
	if(binding || light || field >= 0 || historyTarget)
	{
		Check(Reserve(first, sizeof(Move) + sizeof(Move*)));
		item = __new Move;
		CheckAlloc(item);
		item->pin.Set(static_cast<ITritonDomBinding*>(binding));
		item->light.Set(static_cast<ITritonDomBinding*>(light));
		item->fields.Set(fields);
		item->field = field;
		item->group = group;
		item->node = copy;
		item->serial = NodeHeader(source).serial;
		item->index = -1;
		Check(m_moves.Append(item));
		item = NULL;
	}
	if(IsElement(source) || GUMBO_NODE_DOCUMENT == source->type)
	{
		const GumboVector& children = *DomChildren(source);
		UINT position = 0;
		for(UINT i = 0; i < children.length; ++i)
		{
			GumboNode* child = DomChildAt(&children, i);
			if(!group || Includes(source, child))
			{
				Check(Pair(group, first, second, child, DomChildAt(DomChildren(copy), position)));
				++position;
			}
		}
	}

Cleanup:
	SafeDelete(item);
	return hr;
}

HRESULT CTritonDomMoves::Join (CTritonDomArena* destination, CTritonDomArena* origin, GumboNode* child, GumboNode** copy)
{
	HRESULT hr;
	CheckIf(!destination->owner || origin->owner != static_cast<CTritonDomOwner*>(destination->owner), E_INVALIDARG);
	Check(ImportTritonDomNode(destination, child, copy));
	hr = Pair(NULL, origin, NULL, child, *copy);

Cleanup:
	return hr;
}

HRESULT CTritonDomMoves::Stage (CTritonDomArena* first, CTritonDomArena* second, const GumboNode* skip, bool shell)
{
	HRESULT hr = S_OK;
	Group* candidate = NULL;
	for(CTritonDomBinding* binding = first->bindings; binding; binding = binding->m_next)
	{
		CheckIf(!first->Permitted(), E_ABORT);
		const GumboNode* root = binding->Node();
		if(Successor(root))
		{
			continue;
		}
		while(root->parent && (!shell || root->parent != skip) && !Successor(root->parent))
		{
			root = root->parent;
		}
		if(root == skip || (!first->Detached() && GUMBO_NODE_DOCUMENT == root->type))
		{
			continue;
		}
		sysint i = 0;
		while(i < m_groups.Length() && m_groups[i]->source != root)
		{
			++i;
		}
		if(i != m_groups.Length())
		{
			continue;
		}
		Check(Reserve(first, sizeof(Group) + sizeof(Group*)));
		candidate = __new Group;
		CheckAlloc(candidate);
		candidate->source = root;
		candidate->projectionBytes = 0;
		Check(first->NewGroup(&candidate->arena));
		GumboNode* copy;
		Check(CloneDomNode(candidate->arena, root, true, true, &copy, NULL, this));
		candidate->arena->SetRoot(copy);
		sysint start = m_moves.Length();
		Check(Pair(candidate, first, second, root, copy));
		bool projection = !first->owner->guard && !first->Basic();
		for(sysint j = start; j < m_moves.Length() && !projection; ++j)
		{
			Move& move = *m_moves[j];
			projection = move.field >= 0 || (move.pin && IsElement(move.node));
		}
		if(projection && (IsElement(copy) || GUMBO_NODE_DOCUMENT == copy->type))
		{
			// Detached live projections share the DOM allowance regardless of
			// which adapter requested the move. Editor snapshots stay separate.
			bool live = first->owner->guard ||
				(first->owner->document && first->owner->document->CanWriteNativeDom());
			Check(CTritonTextContent::Create(copy, &candidate->projection, false, CssScreen, NULL, NULL, -1, -1,
				NULL, NULL, NULL, NULL, NULL, false, live ? first : NULL));
			candidate->projection->SetDomTree(candidate->arena, NULL);
			if(live)
			{
				Check(candidate->ChargeProjection());
			}
		}
		Check(m_groups.Append(candidate));
		candidate = NULL;
	}

Cleanup:
	SafeDelete(candidate);
	return hr;
}

HRESULT CTritonDomMoves::Split (CTritonDomArena* first, CTritonDomArena* second, const GumboNode* skip)
{
	HRESULT hr;
	Check(Stage(first, second, skip));
	if(second && second != first)
	{
		Check(Stage(second, first, skip));
	}

Cleanup:
	return hr;
}

HRESULT CTritonDomMoves::Prepare (CTritonTextContent* content)
{
	HRESULT hr = S_OK;
	for(sysint i = 0; i < m_moves.Length(); ++i)
	{
		CheckIf(m_owner->guard && !m_owner->guard->permit(m_owner->guard->context, 0), E_ABORT);
		Move& move = *m_moves[i];
		if(IsElement(move.node) && (move.pin || move.field >= 0) && (!move.group || move.group->projection))
		{
			CTritonTextContent* next = move.group ? static_cast<CTritonTextContent*>(move.group->projection) : content;
			CheckIf(!next, E_UNEXPECTED);
			move.index = next->FindDomElement(move.node);
			CheckIf(move.index < 0, E_UNEXPECTED);
			if(move.field >= 0)
			{
				// A live split or join transfers identity to a new arena.
				Check(move.fields->CopyLiveControl(*next, move.field, move.index,
					m_before ? CTritonTextContent::CopyValues : CTritonTextContent::PreserveIdentity));
			}
		}
	}
	// A select constructed off-document has no live projection mapping.
	// Pair recorded its children in tree order, including unpinned options.
	for(sysint i = 0; i < m_moves.Length(); ++i)
	{
		const Move& move = *m_moves[i];
		if(!move.group || move.field < 0 || move.index < 0 || !IsElement(move.node) ||
			move.node->v.element.tag != GUMBO_TAG_SELECT)
		{
			continue;
		}
		CTritonTextContent* next = move.group->projection;
		const sysint source = move.fields->GetElement(move.field).iField;
		if(source < 0 || next->GetElement(move.index).iField < 0)
		{
			continue;
		}
		const TritonFormControl& old = move.fields->Forms()->Control(source);
		TritonFormControl& field = next->Forms()->Control(next->GetElement(move.index).iField);
		if(!field.fMultiple && (old.fMultiple || field.choices.Length() != old.choices.Length()))
		{
			sysint retained = -1;
			const sysint selected = old.fMultiple ? -1 : old.SelectedOption();
			for(sysint j = i + 1; selected >= 0 && j < m_moves.Length(); ++j)
			{
				const Move& option = *m_moves[j];
				if(option.group == move.group && option.fields == static_cast<CTritonTextContent*>(move.fields) &&
					option.field == old.choices[selected]->element)
				{
					retained = option.index;
					break;
				}
			}
			field.ReconcileChoices(old, retained);
		}
	}
	// Include retained overrides, even for an option detached from its select.
	for(sysint i = 0; i < m_groups.Length(); ++i)
	{
		Group* group = m_groups[i];
		if(group->projectionBytes)
		{
			Check(group->ChargeProjection());
		}
	}

Cleanup:
	return hr;
}

VOID CTritonDomMoves::Commit (CTritonTextContent* content, CTritonDomArena* destination)
{
	for(sysint i = 0; i < m_moves.Length(); ++i)
	{
		Move& move = *m_moves[i];
		NodeHeader(move.node).serial = move.serial;
		CTritonDomArena* arena = move.group ? static_cast<CTritonDomArena*>(move.group->arena) :
			destination ? destination : content->DomArena();
		if(move.light)
		{
			CTritonDomBinding* light = move.light->GetBinding();
			light->Bind(arena, move.node);
			light->m_detached.Set(move.group ? static_cast<CTritonTextContent*>(move.group->projection) : NULL);
		}
		if(!move.pin)
		{
			continue;
		}
		CTritonDomBinding* binding = move.pin->GetBinding();
		if(binding->Arena()->Detached() && !binding->Arena()->Basic())
		{
			binding->Arena()->SetRoot(NULL);
		}
		if(IsElement(move.node))
		{
			CTritonTextContent* next = move.group ? static_cast<CTritonTextContent*>(move.group->projection) : content;
			CTritonHtmlElement* element = static_cast<CTritonHtmlElement*>(binding);
			element->Rebase(next, move.index, arena, move.node);
			next->SetElementObject(move.index, element);
		}
		else
		{
			binding->Bind(arena, move.node);
		}
		if(move.group)
		{
			binding->m_detached.Set(move.group->projection);
		}
	}
}
