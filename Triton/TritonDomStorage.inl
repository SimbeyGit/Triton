// Included by TritonHtmlDom.cpp. The parser heap owns its original allocations.
// Only post-parse blocks enter the index. Marking can safely encounter borrowed
// parser slices, static names and shared editor attributes.
static const SIZE_T c_domLimit = 64 * 1024 * 1024;

static ULONG NewDomGeneration ()
{
	static volatile LONG next = 0;
	LONG previous;
	do
	{
		previous = InterlockedCompareExchange(&next, 0, 0);
		if(LONG_MAX == previous)
		{
			return 0;
		}
	} while(previous != InterlockedCompareExchange(&next, previous + 1, previous));
	return previous + 1;
}

CTritonDomOwner::CTritonDomOwner (CTritonDocument* owner) :
	document(owner), thread(GetCurrentThreadId()), generation(NewDomGeneration()), lastSerial(0), detachedBytes(0), groups(NULL),
	guard(NULL), metrics(), liveBytes(0), authoredBytes(0)
{
}

static TritonDomHeader& NodeHeader (const GumboNode* node)
{
	return *(reinterpret_cast<TritonDomHeader*>(const_cast<GumboNode*>(node)) - 1);
}

static LONG DomKind (const GumboNode* node)
{
	return IsElement(node) ? 1 : GUMBO_NODE_COMMENT == node->type ? 8 : GUMBO_NODE_DOCUMENT == node->type ? 9 : 3;
}

static const GumboNode* ResolveNativeNode (const GumboNode* node, const TritonNodeIdentity& key, bool fragment = false)
{
	if(NodeHeader(node).serial == key.serial && (fragment ? 11 : DomKind(node)) == key.kind)
	{
		return node;
	}
	if(IsElement(node) || GUMBO_NODE_DOCUMENT == node->type)
	{
		const GumboVector& children = IsElement(node) ? node->v.element.children : node->v.document.children;
		for(UINT i = 0; i < children.length; ++i)
		{
			const GumboNode* found = ResolveNativeNode(static_cast<const GumboNode*>(children.data[i]), key);
			if(found)
			{
				return found;
			}
		}
	}
	return NULL;
}

const GumboNode* CTritonDomOwner::Resolve (const TritonNodeIdentity& key) const
{
	if(thread != GetCurrentThreadId() || !document || generation != key.generation || !key.serial)
	{
		return NULL;
	}
	CTritonTextContent* content = document->GetTextContent();
	if(!content || content->DomArena()->owner != this)
	{
		return NULL;
	}
	const GumboNode* found = ResolveNativeNode(content->DomTree()->document, key);
	for(CTritonDomArena* group = groups; !found && group; group = group->m_next)
	{
		if(group->bindings && group->m_root)
		{
			found = ResolveNativeNode(group->m_root, key, group->m_root->type == GUMBO_NODE_DOCUMENT);
		}
	}
	return found;
}

HRESULT CTritonDomArena::Identify (const GumboNode* node, TritonNodeIdentity& key)
{
	HRESULT hr = S_OK;
	CheckIf(!owner || !node, E_UNEXPECTED);
	CheckIf(owner->thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	ULONG& serial = NodeHeader(node).serial;
	if(!serial)
	{
		CheckIf(ULONG_MAX == owner->lastSerial, HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW));
		serial = ++owner->lastSerial;
	}
	key.generation = owner->generation;
	key.serial = serial;
	key.kind = Detached() && GUMBO_NODE_DOCUMENT == node->type ? 11 : DomKind(node);

Cleanup:
	return hr;
}

struct CTritonDomArena::Block
{
	Block* next;
	BOOL marked;
	TritonDomHeader header;
};

CTritonDomArena::CTritonDomArena (HANDLE heap, SIZE_T used, CTritonDomOwner* document) :
	m_blocks(0), m_edits(0), m_next(NULL), m_root(NULL), m_tree(NULL), m_heap(heap), m_used(used),
	m_baseline(0), m_nextText(0x80000000), m_basic(!heap && document && document->guard), owner(document), bindings(NULL), checkedPins(false)
{
	DLLAddRef();
	if(Detached())
	{
		m_next = owner->groups;
		owner->groups = this;
		Debit(sizeof(*this));
	}
}

CTritonDomArena::~CTritonDomArena ()
{
	Assert(!bindings && !m_edits);
	if(Detached())
	{
		CTritonDomArena** link = &owner->groups;
		while(*link != this)
		{
			link = &(*link)->m_next;
		}
		*link = m_next;
		for(sysint i = 0; i < m_buckets.Length(); ++i)
		{
			Block* block = m_buckets[i];
			while(block)
			{
				Block* next = block->next;
				HeapFree(GetProcessHeap(), 0, block);
				block = next;
			}
		}
		owner->detachedBytes -= m_used;
	}
	else
	{
		HeapDestroy(m_heap);
	}
	DLLRelease();
}

bool CTritonDomArena::Detached () const
{
	return !m_heap;
}

VOID CTritonDomArena::SetRoot (GumboNode* root, GumboOutput* tree)
{
	m_root = root;
	m_tree = tree;
}

HRESULT CTritonDomArena::NewGroup (CTritonDomArena** group)
{
	HRESULT hr = S_OK;
	*group = NULL;
	CheckIf(!owner || owner->thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!CanAllocate(sizeof(CTritonDomArena)), E_OUTOFMEMORY);
	*group = __new CTritonDomArena(NULL, 0, owner);
	CheckAlloc(*group);
	(*group)->serialization = serialization;
	if(m_basic)
	{
		(*group)->m_basic = true;
	}

Cleanup:
	return hr;
}

bool CTritonDomArena::CanAllocate (SIZE_T bytes) const
{
	if(owner && owner->guard && !owner->guard->permit(owner->guard->context, bytes))
	{
		return false;
	}
	SIZE_T attached = m_used;
	if(Detached())
	{
		CTritonTextContent* current = owner->document ? owner->document->GetTextContent() : NULL;
		attached = current ? current->DomArena()->BytesUsed() : 0;
	}
	SIZE_T detached = owner ? owner->detachedBytes : 0;
	return attached <= c_domLimit && detached <= c_domLimit - attached && bytes <= c_domLimit - attached - detached;
}

bool CTritonDomArena::FitsProjection (SIZE_T bytes) const
{
	// A native screen projection consumes the document allowance. The
	// script bridge independently limits the live DOM additions and pins.
	return m_used <= c_domLimit && owner->detachedBytes <= c_domLimit - m_used &&
		bytes <= c_domLimit - m_used - owner->detachedBytes;
}

VOID CTritonDomArena::Debit (SIZE_T bytes)
{
	if(!Detached() && owner && owner->guard && !m_baseline)
	{
		m_baseline = m_used;
	}
	m_used += bytes;
	if(Detached())
	{
		owner->detachedBytes += bytes;
	}
	else if(m_baseline && owner)
	{
		owner->liveBytes = m_used > m_baseline ? m_used - m_baseline : 0;
	}
	if(owner && owner->guard)
	{
		owner->metrics.allocated += bytes;
		owner->metrics.peakBytes = max(owner->metrics.peakBytes, owner->detachedBytes);
		owner->metrics.peakLive = max(owner->metrics.peakLive, owner->liveBytes);
		owner->metrics.peakCharged = max(owner->metrics.peakCharged, owner->metrics.recordsHeld + owner->ScriptBytes());
	}
}

VOID CTritonDomArena::Credit (SIZE_T bytes)
{
	m_used -= bytes;
	if(Detached())
	{
		owner->detachedBytes -= bytes;
	}
	else if(m_baseline && owner)
	{
		owner->liveBytes = m_used > m_baseline ? m_used - m_baseline : 0;
	}
}

CTritonDomArena::Block** CTritonDomArena::FindBlock (const void* value)
{
	ULONG_PTR hash = reinterpret_cast<ULONG_PTR>(value) >> 3;
	hash ^= hash >> 11;
	Block** link = &m_buckets[hash & (m_buckets.Length() - 1)];
	while(*link && *link + 1 != value)
	{
		link = &(*link)->next;
	}
	return link;
}

bool CTritonDomArena::Reindex (sysint count)
{
	TArray<Block*> old;
	old.Swap(m_buckets);
	if(count)
	{
		if(!CanAllocate(count * sizeof(Block*)) || FAILED(m_buckets.Resize(count)))
		{
			old.Swap(m_buckets);
			return false;
		}
		Debit(count * sizeof(Block*));
		ZeroMemory(&m_buckets[0], count * sizeof(Block*));
		for(sysint i = 0; i < old.Length(); ++i)
		{
			Block* block = old[i];
			while(block)
			{
				Block* next = block->next;
				block->next = NULL;
				*FindBlock(block + 1) = block;
				block = next;
			}
		}
	}
	Credit(old.Length() * sizeof(Block*));
	return true;
}

PVOID CTritonDomArena::Allocate (SIZE_T size)
{
	if(size > c_domLimit || !CanAllocate(size + sizeof(Block)))
	{
		return NULL;
	}
	if(m_blocks >= 2 * static_cast<UINT>(m_buckets.Length()))
	{
		sysint count = m_buckets.Length() ? 2 * m_buckets.Length() : 8;
		if(!CanAllocate(size + sizeof(Block) + count * sizeof(Block*)) || !Reindex(count))
		{
			return NULL;
		}
	}
	Block* block = static_cast<Block*>(HeapAlloc(m_heap ? m_heap : GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(Block) + size));
	if(!block)
	{
		return NULL;
	}
	block->header.bytes = size + sizeof(Block);
	Debit(block->header.bytes);
	++m_blocks;
	*FindBlock(block + 1) = block;
	return block + 1;
}

VOID CTritonDomArena::Free (PVOID value)
{
	if(value)
	{
		Block** link = m_blocks ? FindBlock(value) : NULL;
		if(link && *link)
		{
			Block* block = *link;
			*link = block->next;
			--m_blocks;
			SIZE_T size = block->header.bytes;
			HeapFree(m_heap ? m_heap : GetProcessHeap(), 0, block);
			Credit(size);
		}
		else
		{
			// Original parser vectors and text are released only by their existing
			// explicit edit operations, never by the reachability pass.
			Assert(m_heap);
			TritonDomHeader* header = static_cast<TritonDomHeader*>(value) - 1;
			SIZE_T size = header->bytes;
			HeapFree(m_heap, 0, header);
			Credit(size);
		}
	}
}

VOID CTritonDomArena::Mark (const void* value)
{
	if(value)
	{
		Block* block = *FindBlock(value);
		if(block)
		{
			block->marked = TRUE;
		}
	}
}

VOID CTritonDomArena::Trace (const GumboNode* node)
{
	Mark(node);
	if(!IsElement(node) && GUMBO_NODE_DOCUMENT != node->type)
	{
		Mark(node->v.text.text);
		return;
	}
	if(IsElement(node))
	{
		const GumboElement& element = node->v.element;
		Mark(element.original_tag.data);
		Mark(element.attributes.data);
		for(UINT i = 0; i < element.attributes.length; ++i)
		{
			const GumboAttribute* attr = static_cast<const GumboAttribute*>(element.attributes.data[i]);
			Mark(attr);
			Mark(attr->name);
			Mark(attr->value);
		}
	}
	else
	{
		Mark(node->v.document.name);
		Mark(node->v.document.public_identifier);
		Mark(node->v.document.system_identifier);
	}
	const GumboVector& children = IsElement(node) ? node->v.element.children : node->v.document.children;
	Mark(children.data);
	for(UINT i = 0; i < children.length; ++i)
	{
		Trace(static_cast<const GumboNode*>(children.data[i]));
	}
}

VOID CTritonDomArena::Sweep ()
{
	if(!m_root || !m_buckets.Length())
	{
		return;
	}
	Mark(m_tree);
	Trace(m_root);
	for(sysint i = 0; i < m_buckets.Length(); ++i)
	{
		Block** link = &m_buckets[i];
		while(*link)
		{
			Block* block = *link;
			if(block->marked)
			{
				block->marked = FALSE;
				link = &block->next;
			}
			else
			{
				Free(block + 1);
			}
		}
	}
	// A rejected import must not leave a large, empty index on the document.
	sysint count = m_blocks ? 8 : 0;
	while(m_blocks > static_cast<UINT>(count) * 2)
	{
		count *= 2;
	}
	if(count < m_buckets.Length())
	{
		Reindex(count);
	}
}

VOID CTritonDomArena::BeginEdit ()
{
	++m_edits;
}

VOID CTritonDomArena::EndEdit ()
{
	if(0 == --m_edits)
	{
		Sweep();
	}
}
