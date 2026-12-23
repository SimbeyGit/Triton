// Stable slots belong to the runtime until successful disposal. Neither
// collection notification calls JSRT or touches a COM reference.
void CALLBACK CTritonScript::BeforeNode (JsRef, void* data)
{
	InterlockedExchange(&static_cast<Wrapper*>(data)->before, 1);
}

void CALLBACK CTritonScript::FinalNode (void* data)
{
	InterlockedExchange(&static_cast<Wrapper*>(data)->final, 1);
}

bool CTritonScript::PermitNode (void* data, SIZE_T bytes)
{
	CTritonScript* self = static_cast<CTritonScript*>(data);
	if(!self->Authorized())
	{
		return false;
	}
	const SIZE_T left = self->m.writeLimit - self->m.reservedWrites - self->m.nodeBytes;
	if(bytes > left || self->nodeOwner->ScriptBytes() > left - bytes)
	{
		return self->Latch(TritonScriptQuota);
	}
	return true;
}

bool CTritonScript::FlushLive ()
{
	if(m.batch.arena)
	{
		TritonNodeGuard guard = {this, PermitNode};
		nodeOwner->guard = &guard;
		LONGLONG start = ClockTicks();
		HRESULT hr = m.batch.Flush(Authorized());
		nodeOwner->guard = NULL;
		RecordWork(start);
		if(!Native(hr))
		{
			return Latch(TritonScriptEngine);
		}
	}
	return Authorized();
}

VOID CTritonScript::RecordWork (LONGLONG start)
{
	TritonNodeMetrics& stats = nodeOwner->metrics;
	UINT elapsed = static_cast<UINT>((ClockTicks() - start) * 1000000 / m.frequency);
	++stats.operations;
	stats.workTotal += elapsed;
	stats.workMax = max(stats.workMax, elapsed);
}

VOID CTritonScript::SweepNodes (bool disposed)
{
	TritonNodeMetrics& stats = nodeOwner->metrics;
	for(UINT i = 0; i < m.wrappersUsed; ++i)
	{
		Cell& cell = m.wrappers[i];
		if(!cell.current)
		{
			continue;
		}
		Wrapper& slot = *cell.current;
		// An element-only traversal may discard a ticket without ever
		// creating a JS object. No collection callback exists in that case.
		if(slot.key.serial && (disposed || !slot.exposed || (slot.before && slot.final)))
		{
			Assert(!slot.anchor);
			if(slot.pin)
			{
				slot.pin->scriptPin = false;
				static_cast<ITritonDomBinding*>(slot.pin)->Release();
			}
			m.detachedListeners -= slot.listeners;
			m.reservedWrites -= slot.Reserved();
			__delete cell.current;
			cell.current = NULL;
			m.nodeBytes -= cell.charge;
			cell.charge = 0;
			--m.occupied;
			++stats.reclaimed;
		}
	}
	stats.active = m.occupied;
	stats.recordsHeld = m.nodeBytes;
	stats.listeners = m.detachedListeners;
	if(disposed)
	{
		stats.pinned = 0;
	}
}

VOID CTritonScript::FinishNodes (size_t usage)
{
	// No JS frame, callback or promise checkpoint is active. Keep a justified
	// root for native access to a detached component. The reference count
	// check is limited to our own non-aggregated, owner-thread adapters.
	TritonNodeMetrics& stats = nodeOwner->metrics;
	stats.pinned = 0;
	bool detached = false;
	for(UINT i = 0; i < m.wrappersUsed; ++i)
	{
		Wrapper* slot = m.wrappers[i].current;
		if(slot && slot->pin && slot->pin->Arena()->Detached())
		{
			detached = true;
			slot->pin->Arena()->checkedPins = false;
		}
	}
	for(UINT i = 0; i < m.wrappersUsed && Live(); ++i)
	{
		if(!m.wrappers[i].current)
		{
			continue;
		}
		Wrapper& slot = *m.wrappers[i].current;
		if(slot.anchor)
		{
			CTritonDomArena* arena = slot.pin->Arena();
			bool retain = arena->Detached() && !arena->checkedPins && slot.pin->ExternallyHeld();
			arena->checkedPins = true;
			if(retain)
			{
				++stats.pinned;
			}
			else
			{
				Drop(slot.anchor);
				slot.anchor = NULL;
			}
		}
	}
	SweepNodes(false);
	bool nodePressure = m.occupied >= limits.wrappers / 2 || m.detachedListeners >= limits.listeners / 2 ||
		nodeOwner->ScriptBytes() + m.nodeBytes >= (m.writeLimit - m.reservedWrites) / 2;
	// Short turns can allocate temporary strings faster than background GC
	// reclaims them, even when there are no detached nodes.
	const size_t halfHeap = limits.heap / 2;
	if(usage < halfHeap)
	{
		m.heapCollectionThreshold = halfHeap;
	}
	if(((detached && nodePressure) || usage >= m.heapCollectionThreshold) && Live())
	{
		LONGLONG start = ClockTicks();
		JsStatus code = JsCollectGarbage(m.runtime);
		UINT elapsed = static_cast<UINT>((ClockTicks() - start) * 1000000 / m.frequency);
		++stats.collections;
		stats.gcTotal += elapsed;
		stats.gcMax = max(stats.gcMax, elapsed);
		if(Engine(code))
		{
			SweepNodes(false);
			if(Engine(JsGetRuntimeMemoryUsage(m.runtime, &stats.jsAfterCollection)))
			{
				// If the live set still fills half the heap, wait for it to
				// consume half the remaining space before collecting again.
				m.heapCollectionThreshold = halfHeap;
				if(stats.jsAfterCollection >= halfHeap)
				{
					m.heapCollectionThreshold = halfHeap + stats.jsAfterCollection / 2;
				}
			}
		}
	}
	if(!stats.jsStart && Live())
	{
		Engine(JsGetRuntimeMemoryUsage(m.runtime, &stats.jsStart));
	}
}

CTritonScript::Wrapper* CTritonScript::Slot (int ticket)
{
	if(ticket <= 0)
	{
		return NULL;
	}
	Wrapper* current = m.wrappers[(ticket - 1) % limits.wrappers].current;
	if(!current)
	{
		return NULL;
	}
	Wrapper& slot = *current;
	if(!slot.key.serial || slot.ticket != ticket || slot.before || slot.final ||
		slot.key.generation != nodeOwner->generation || nodeOwner->document != document)
	{
		return NULL;
	}
	if(slot.pin)
	{
		const TritonNodeIdentity& key = slot.pin->Identity();
		if(slot.pin->Arena()->owner != static_cast<CTritonDomOwner*>(nodeOwner) ||
			key.serial != slot.key.serial || key.kind != slot.key.kind || key.generation != slot.key.generation)
		{
			return NULL;
		}
	}
	return &slot;
}

JsRef CTritonScript::Wrap (ULONG identity)
{
	if(!identity || identity == TritonWindowEventTarget)
	{
		return Number(identity ? -1 : 0);
	}
	sysint index = document->FindDomIdentity(identity);
	CTritonTextContent* content = document->GetTextContent();
	return index < 0 ? m.undefined : WrapNode(content->DomArena(), content->GetElement(index).node, identity);
}

JsRef CTritonScript::WrapNode (CTritonDomArena* arena, GumboNode* node, ULONG identity)
{
	if(!node || !Authorized() || arena->owner != static_cast<CTritonDomOwner*>(nodeOwner))
	{
		return m.undefined;
	}
	// Traversing a provisional fragment can cross the storage boundary in
	// either direction. Always create a pin in the node's owning arena.
	if(m.batch.fragment)
	{
		if(node == m.batch.fragment->Node())
		{
			arena = m.batch.fragment->Arena();
		}
		else if(arena == m.batch.fragment->Arena())
		{
			arena = m.batch.arena;
		}
	}
	if(!arena->Detached() && GUMBO_NODE_DOCUMENT == node->type)
	{
		return Number(0);
	}
	TritonNodeIdentity key;
	if(!Native(arena->Identify(node, key)))
	{
		Latch(TritonScriptQuota);
		return m.undefined;
	}
	UINT freeIndex = m.wrappersUsed;
	for(UINT i = 0; i < m.wrappersUsed; ++i)
	{
		Wrapper* old = m.wrappers[i].current;
		if(old && old->key.serial == key.serial)
		{
			return Slot(old->ticket) ? Number(old->ticket) : m.undefined;
		}
		if(!old && freeIndex == m.wrappersUsed)
		{
			freeIndex = i;
		}
	}
	if(freeIndex == limits.wrappers)
	{
		Latch(TritonScriptQuota);
		return m.undefined;
	}
	Cell& cell = m.wrappers[freeIndex];
	UINT charge = sizeof(Wrapper) + TritonBasicAdapterBytes();
	if(cell.last > INT_MAX - static_cast<int>(limits.wrappers) || !PermitNode(this, charge))
	{
		Latch(TritonScriptQuota);
		return m.undefined;
	}
	TStackRef<ITritonDomBinding> access;
	{
		TStackRef<IHTMLDOMNode> adapter;
		TritonNodeGuard guard = {this, PermitNode};
		nodeOwner->guard = &guard;
		HRESULT hr = CreateTritonBasicNode(arena, node, NULL, 0, false, &adapter);
		nodeOwner->guard = NULL;
		if(!Native(hr) || !Native(adapter.QueryInterface(&access)))
		{
			return m.undefined;
		}
	}
	if(!arena->Detached() && !identity && 1 == key.kind && !m.batch.arena)
	{
		CTritonTextContent* content = document->GetTextContent();
		sysint index = content->FindDomElement(node);
		if(index >= 0)
		{
			identity = content->GetElement(index).editId;
		}
	}
	cell.current = __new Wrapper;
	if(!cell.current)
	{
		Latch(TritonScriptMemory);
		return m.undefined;
	}
	cell.charge = charge;
	m.nodeBytes += charge;
	Wrapper& slot = *cell.current;
	ZeroMemory(&slot, sizeof(slot));
	if(access)
	{
		slot.pin = access->GetBinding();
		slot.pin->scriptPin = true;
		access.Detach();
	}
	slot.key = key;
	slot.identity = identity;
	slot.ticket = cell.last ? cell.last + limits.wrappers : freeIndex + 1;
	cell.last = slot.ticket;
	m.wrappersUsed = max(m.wrappersUsed, freeIndex + 1);
	TritonNodeMetrics& stats = nodeOwner->metrics;
	++stats.created;
	stats.recordsHeld = m.nodeBytes;
	stats.peakCharged = max(stats.peakCharged, m.nodeBytes + nodeOwner->ScriptBytes());
	stats.active = ++m.occupied;
	stats.high = max(stats.high, stats.active);
	return Number(slot.ticket);
}

static const GumboVector* ScriptChildren (const GumboNode* node)
{
	if(GUMBO_NODE_DOCUMENT == node->type)
	{
		return &node->v.document.children;
	}
	return GUMBO_NODE_ELEMENT == node->type || GUMBO_NODE_TEMPLATE == node->type ? &node->v.element.children : NULL;
}

bool CTritonScript::ReadText (GumboNode* node, CMemoryStream& text, bool root)
{
	if(!Authorized())
	{
		return false;
	}
	const GumboVector* children = ScriptChildren(node);
	if(children)
	{
		for(UINT i = 0; i < children->length; ++i)
		{
			if(!ReadText(static_cast<GumboNode*>(children->data[i]), text, false))
			{
				return false;
			}
		}
	}
	else if(root || GUMBO_NODE_COMMENT != node->type)
	{
		ULONG bytes = TStrLenChecked(node->v.text.text);
		if(bytes > limits.strings * 3 - text.DataRemaining())
		{
			return Latch(TritonScriptQuota);
		}
		ULONG written;
		if(bytes && !Native(text.Write(node->v.text.text, bytes, &written)))
		{
			return false;
		}
	}
	return true;
}

JsRef CTritonScript::NodeText (GumboNode* node)
{
	CMemoryStream text;
	CStackBSTR value;
	if(!ReadText(node, text, true))
	{
		return m.undefined;
	}
	PCSTR data = reinterpret_cast<PCSTR>(text.GetReadPtr());
	UINT bytes = text.DataRemaining();
	if(bytes > limits.strings && static_cast<UINT>(MultiByteToWideChar(CP_UTF8, 0, data, bytes, NULL, 0)) > limits.strings)
	{
		Latch(TritonScriptQuota);
	}
	else if(!bytes || Native(TritonUtf8ToBstr(data, bytes, &value)))
	{
		return String(value);
	}
	return m.undefined;
}

static int DocumentPosition (const GumboNode* first, const GumboNode* second, int key, int ticket)
{
	if(first == second)
	{
		return 0;
	}
	const GumboNode* a = first;
	const GumboNode* b = second;
	int depth = 0;
	while(a->parent)
	{
		a = a->parent;
		++depth;
	}
	while(b->parent)
	{
		b = b->parent;
		--depth;
	}
	if(a != b)
	{
		return 1 | 32 | (key < ticket ? 4 : 2);
	}
	a = first;
	b = second;
	for(; depth > 0; --depth)
	{
		a = a->parent;
	}
	for(; depth < 0; ++depth)
	{
		b = b->parent;
	}
	if(a == b)
	{
		return a == first ? 16 | 4 : 8 | 2;
	}
	while(a->parent != b->parent)
	{
		a = a->parent;
		b = b->parent;
	}
	return a->index_within_parent < b->index_within_parent ? 4 : 2;
}

JsRef CTritonScript::NodeAccess (int op, int key, JsRef* args, UINT count)
{
	Wrapper* slot = Slot(key);
	if((key && !slot) || !Authorized())
	{
		return m.undefined;
	}
	CTritonTextContent* content = document->GetTextContent();
	CTritonDomArena* arena = slot && slot->pin ? slot->pin->Arena() : content->DomArena();
	if(BindNodeType == op)
	{
		return Number(slot ? slot->key.kind : 9);
	}
	if(BindMaterialize == op && slot && slot->pin && !slot->exposed)
	{
		JsRef object;
		slot->exposed = true;
		if(Engine(JsCreateExternalObject(slot, FinalNode, &object)) &&
			Engine(JsSetObjectBeforeCollectCallback(object, slot, BeforeNode)) && Hold(object))
		{
			slot->anchor = object;
			return object;
		}
		return m.undefined;
	}
	if(BindValidate == op && slot && slot->pin && count == 4)
	{
		void* data = NULL;
		if(Engine(JsGetExternalData(args[3], &data)) && data == slot && slot->exposed)
		{
			if(!slot->anchor && Hold(args[3]))
			{
				slot->anchor = args[3];
			}
			return Number(1);
		}
		return m.undefined;
	}
	if(BindGroupAnchor == op && slot)
	{
		if(slot->exposed && arena->Detached())
		{
			for(UINT i = 0; i < m.wrappersUsed; ++i)
			{
				Wrapper* peer = m.wrappers[i].current;
				if(peer && peer->anchor && peer->pin->Arena() == arena)
				{
					return peer->anchor;
				}
			}
		}
		return m.undefined;
	}
	if(BindComponent == op)
	{
		if(!slot || !slot->pin || (!arena->Detached() && !m.batch.fragment))
		{
			return Number(0);
		}
		GumboNode* root = slot->pin->Node();
		while(root->parent)
		{
			root = root->parent;
		}
		if(!arena->Detached())
		{
			// Script membership follows the actual links, even while the
			// subtree's storage and adapters still belong to the document.
			return Number(root == m.batch.fragment->Node() ? static_cast<int>(m.batch.fragment->Identity().serial) : 0);
		}
		TritonNodeIdentity component;
		if(Native(arena->Identify(root, component)))
		{
			return Number(static_cast<int>(component.serial));
		}
		Latch(TritonScriptQuota);
		return m.undefined;
	}
	if(BindDetachedListen == op && slot && slot->pin && count == 5)
	{
		CStackBSTR name;
		int delta;
		if(CopyString(args[3], name) && ScriptEventType(name) && Engine(JsNumberToInt(args[4], &delta)) && Authorized())
		{
			if(delta > 0)
			{
				if(m.detachedListeners + m.listenersUsed >= limits.listeners)
				{
					Latch(TritonScriptQuota);
					return m.undefined;
				}
				++slot->listeners;
				++m.detachedListeners;
			}
			else if(slot->listeners)
			{
				--slot->listeners;
				--m.detachedListeners;
			}
			return Number(1);
		}
		return m.undefined;
	}
	if(BindDispatchDepth == op && slot && slot->pin && count == 4)
	{
		int delta;
		if(Engine(JsNumberToInt(args[3], &delta)))
		{
			if(delta > 0)
			{
				if(m.depth + m.dispatchDepth >= limits.depth)
				{
					Latch(TritonScriptQuota);
					return m.undefined;
				}
				++m.dispatchDepth;
			}
			else if(!delta)
			{
				// Detached listener exceptions are reported like connected ones.
				++status.exceptions;
				status.exceptionSource = 0;
			}
			else if(m.dispatchDepth)
			{
				--m.dispatchDepth;
			}
			return Number(1);
		}
		return m.undefined;
	}
	GumboNode* node = !slot ? content->DomTree()->document :
		slot->pin ? slot->pin->Node() : const_cast<GumboNode*>(nodeOwner->Resolve(slot->key));
	if(!node || !Authorized())
	{
		return m.undefined;
	}
	if(op == BindPosition && count == 4)
	{
		int ticket;
		if(!Engine(JsNumberToInt(args[3], &ticket)))
		{
			return m.undefined;
		}
		Wrapper* peer = Slot(ticket);
		const GumboNode* other = !ticket ? content->DomTree()->document :
			peer && peer->pin ? peer->pin->Node() : NULL;
		if(!other)
		{
			return m.undefined;
		}
		return Number(DocumentPosition(node, other, key, ticket));
	}
	if(op == BindOption && slot && slot->pin && slot->key.kind == 1 && node->v.element.tag == GUMBO_TAG_OPTION)
	{
		if(!FlushLive())
		{
			return m.undefined;
		}
		if(arena->Detached() && !slot->pin->Projection())
		{
			if(!node->parent)
			{
				return m.undefined;
			}
			TritonNodeGuard check = {this, PermitNode};
			nodeOwner->guard = &check;
			HRESULT hr = slot->pin->EnsureControls();
			nodeOwner->guard = NULL;
			if(!Native(hr))
			{
				return m.undefined;
			}
		}
		CTritonTextContent* fields = arena->Detached() ? slot->pin->Projection() : document->GetTextContent();
		sysint index = fields->FindDomElement(node);
		if(index >= 0)
		{
			const TritonStyledElement& entry = fields->GetElement(index);
			if(entry.iField >= 0 && entry.iOption >= 0)
			{
				int selected;
				if(count == 4 && Engine(JsNumberToInt(args[3], &selected)) && Authorized())
				{
					return Native(fields->Forms()->SetOptionSelected(entry.iField, entry.iOption, selected != 0)) ?
						Number(1) : m.undefined;
				}
				return Number(fields->Forms()->Control(entry.iField).choices[entry.iOption]->fSelected);
			}
		}
		return m.undefined;
	}
	if(op == BindMarkup && (!slot || (slot->pin && slot->key.kind == 1)))
	{
		return Markup(slot ? slot->pin : NULL, args, count);
	}
	if(op >= BindFirst && op <= BindContains)
	{
		return Query(op, arena, node, args, count);
	}
	if(op == BindAttr && slot && slot->key.kind == 1)
	{
		return Attribute(slot->pin, args, count);
	}
	if(slot && slot->pin && slot->key.kind == 1 && (op == BindStyle || op == BindGeometry))
	{
		return op == BindStyle ? Style(slot->pin, args, count) : Geometry(slot->pin, args, count);
	}
	if(BindNodeName == op)
	{
		CStackBSTR name;
		return Native(ReadTritonNodeName(node, &name, limits.strings)) ? String(name) : m.undefined;
	}
	if(BindText == op)
	{
		return NodeText(node);
	}
	if(BindDocumentElement == op || BindBody == op)
	{
		sysint body = content->GetBodyIndex();
		return WrapNode(arena, BindDocumentElement == op ? content->DomTree()->root :
			body >= 0 ? content->GetElement(body).node : NULL);
	}
	if(BindParentNode == op)
	{
		return WrapNode(arena, node->parent);
	}
	if(op >= BindFirstChild && op <= BindPreviousSibling)
	{
		bool sibling = op == BindNextSibling || op == BindPreviousSibling;
		GumboNode* parent = sibling ? node->parent : node;
		const GumboVector* children = parent ? ScriptChildren(parent) : NULL;
		if(children && children->length)
		{
			UINT pos = sibling ? node->index_within_parent + (op == BindNextSibling ? 1 : -1) :
				op == BindFirstChild ? 0 : children->length - 1;
			while(pos < children->length)
			{
				GumboNode* item = static_cast<GumboNode*>(children->data[pos]);
				if(count == 3 || item->type == GUMBO_NODE_ELEMENT || item->type == GUMBO_NODE_TEMPLATE)
				{
					return WrapNode(arena, item);
				}
				if(!Authorized())
				{
					break;
				}
				pos += op == BindNextSibling || op == BindFirstChild ? 1 : -1;
			}
		}
		return m.undefined;
	}
	TritonNodeGuard guard = {this, PermitNode};
	CStackBSTR value;
	int flag = 0;
	if(op >= BindCreateElement && op <= BindClone)
	{
		if(m.occupied == limits.wrappers || !PermitNode(this, TritonBasicAdapterBytes() + sizeof(Wrapper)))
		{
			Latch(TritonScriptQuota);
			return m.undefined;
		}
		if(count != 4 || (BindClone == op && (!slot || !Engine(JsNumberToInt(args[3], &flag)))) ||
			(op < BindCreateFragment && !CopyString(args[3], value)) || !Authorized())
		{
			return m.undefined;
		}
		TStackRef<IHTMLDOMNode> created;
		TStackRef<ITritonDomBinding> access;
		LONG kind = BindCreateElement == op ? 1 : BindCreateText == op ? 3 : BindCreateFragment == op ? 11 : -1;
		LONGLONG start = ClockTicks();
		nodeOwner->guard = &guard;
		m.nodeBytes += TritonBasicAdapterBytes() + sizeof(Wrapper);
		nodeOwner->metrics.recordsHeld = m.nodeBytes;
		HRESULT hr = CreateTritonBasicNode(arena, node, value, kind, flag != 0, &created);
		m.nodeBytes -= TritonBasicAdapterBytes() + sizeof(Wrapper);
		nodeOwner->metrics.recordsHeld = m.nodeBytes;
		nodeOwner->guard = NULL;
		RecordWork(start);
		if(Native(hr) && Native(created.QueryInterface(&access)))
		{
			CTritonDomBinding* binding = access->GetBinding();
			return WrapNode(binding->Arena(), binding->Node());
		}
		return m.undefined;
	}
	if(slot && slot->pin && op >= BindPutText && op <= BindReplace)
	{
		Wrapper* add = NULL;
		Wrapper* remove = NULL;
		Wrapper* before = NULL;
		if(BindPutText == op)
		{
			if(count != 4 || !CopyString(args[3], value))
			{
				return m.undefined;
			}
		}
		else
		{
			int child;
			int ref;
			if(count != 5 || !Engine(JsNumberToInt(args[3], &child)) || !Engine(JsNumberToInt(args[4], &ref)))
			{
				return m.undefined;
			}
			add = Slot(child);
			before = Slot(ref);
			if((op != BindRemove && (!add || !add->pin)) || ((ref || op != BindInsert) && (!before || !before->pin)))
			{
				return m.undefined;
			}
			if(op != BindInsert)
			{
				remove = before;
			}
		}
		if(Authorized())
		{
			LONGLONG start = ClockTicks();
			nodeOwner->guard = &guard;
			HRESULT hr = EditTritonNode(m.batch, slot->pin, add ? add->pin : NULL, remove ? remove->pin : NULL,
				before ? before->pin : NULL, BindPutText == op, value);
			nodeOwner->guard = NULL;
			RecordWork(start);
			if(Native(hr))
			{
				return Number(S_FALSE == hr ? 2 : 1);
			}
		}
	}
	return m.undefined;
}
