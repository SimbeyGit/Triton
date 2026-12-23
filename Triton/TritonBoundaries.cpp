#include <windows.h>
#include "Library\Core\CoreDefs.h"
#include "Gumbo/gumbo.h"
#include "TritonBoundaries.h"

TritonBoundaryChange TritonFindBoundaryChange (const BYTE* previous, ULONG oldEnd, const BYTE* next, ULONG newEnd,
	ULONG first, ULONG last)
{
	ULONG prefix = 0;
	while(prefix < min(first, min(oldEnd, newEnd)) && previous[prefix] == next[prefix])
	{
		prefix++;
	}
	while(oldEnd > max(prefix, last) && newEnd > prefix && previous[oldEnd - 1] == next[newEnd - 1])
	{
		oldEnd--;
		newEnd--;
	}
	TritonBoundaryChange change = {prefix, oldEnd, newEnd};
	return change;
}

static ULONG NextTextByte (const BYTE* markup, ULONG position, ULONG end, bool raw, UINT& units)
{
	BYTE lead = markup[position++];
	units = lead >= 0xf0 ? 2 : 1;
	if(!raw && '&' == lead)
	{
		while(position < end && ';' != markup[position++])
		{
		}
	}
	else
	{
		while(position < end && (markup[position] & 0xc0) == 0x80)
		{
			position++;
		}
	}
	return position;
}

HRESULT CTritonBoundaryIndex::Enter (const GumboNode* node, sysint parent, sysint element, ULONG start, sysint& index)
{
	HRESULT hr;
	TritonBoundaryNode entry = {0};
	entry.dom = node;
	entry.parent = parent;
	entry.element = element;
	entry.start = start;
	entry.text = GUMBO_NODE_TEXT == node->type || GUMBO_NODE_WHITESPACE == node->type || GUMBO_NODE_CDATA == node->type;
	entry.ordinal = parent >= 0 ? m_nodes[parent].children : 0;
	entry.previous = parent >= 0 ? m_nodes[parent].lastChild : -1;
	entry.lastChild = -1;
	index = m_nodes.Length();
	Check(m_nodes.Append(entry));
	Check(m_dom.Add(reinterpret_cast<ULONG_PTR>(node), index));
	if(element >= 0)
	{
		Assert(element == m_elements.Length());
		Check(m_elements.Append(index));
	}
	if(parent >= 0)
	{
		m_nodes[parent].lastChild = index;
		m_nodes[parent].children++;
	}

Cleanup:
	return hr;
}

VOID CTritonBoundaryIndex::Leave (sysint index, ULONG innerStart, ULONG innerEnd, ULONG end, const BYTE* markup, bool raw)
{
	TritonBoundaryNode& node = m_nodes[index];
	node.after = m_nodes.Length();
	node.innerStart = innerStart;
	node.innerEnd = innerEnd;
	node.end = end;
	node.raw = raw;
	if(node.text)
	{
		for(ULONG at = node.start; at < end;)
		{
			UINT units;
			at = NextTextByte(markup, at, end, raw, units);
			node.textLength += units;
		}
	}
}

static bool TranslateSpan (ULONG first, ULONG last, const TritonBoundaryChange* changes, sysint count, sysint moved,
	ULONG& translated)
{
	ULONG oldEnd = 0;
	ULONG newEnd = 0;
	for(sysint i = 0; i < count; i++)
	{
		const TritonBoundaryChange& change = changes[i];
		if(last <= change.first)
		{
			break;
		}
		if(first < change.last || first < change.first)
		{
			if(i == moved && first >= change.first && last <= change.last)
			{
				sysint insert = 1 - moved;
				ULONG destination = changes[insert].first;
				if(insert)
				{
					destination = changes[0].end + destination - changes[0].last;
				}
				translated = destination + first - change.first;
				return true;
			}
			return false;
		}
		oldEnd = change.last;
		newEnd = change.end;
	}
	translated = newEnd + first - oldEnd;
	return true;
}

sysint CTritonBoundaryIndex::TextStartingAt (ULONG start) const
{
	sysint first = 0;
	sysint last = m_nodes.Length();
	while(first < last)
	{
		sysint middle = first + (last - first) / 2;
		if(m_nodes[middle].start < start)
		{
			first = middle + 1;
		}
		else
		{
			last = middle;
		}
	}
	for(; first < m_nodes.Length() && m_nodes[first].start == start; first++)
	{
		if(m_nodes[first].text)
		{
			return first;
		}
	}
	return -1;
}

HRESULT CTritonBoundaryIndex::Assign (ULONG& serial, const CTritonBoundaryIndex* before, const TArray<sysint>* elements,
	const BYTE* oldMarkup, const BYTE* newMarkup, const TritonBoundaryChange* changes, sysint count, sysint moved)
{
	HRESULT hr = S_OK;
	m_ids.Clear();
	for(sysint i = 0; i < m_nodes.Length(); i++)
	{
		m_nodes[i].id = 0;
	}
	if(before)
	{
		m_nodes[0].id = before->m_nodes[0].id;
		for(sysint i = 1; i < before->m_nodes.Length(); i++)
		{
			const TritonBoundaryNode& old = before->m_nodes[i];
			sysint index = Find(old.dom);
			if(index < 0 && old.element >= 0 && elements && (*elements)[old.element] >= 0)
			{
				index = m_elements[(*elements)[old.element]];
			}
			if(index < 0 && old.text && old.start < old.end && count)
			{
				ULONG target;
				if(TranslateSpan(old.start, old.end, changes, count, moved, target))
				{
					index = TextStartingAt(target);
					if(index >= 0)
					{
						const TritonBoundaryNode& next = m_nodes[index];
						if(next.end - next.start != old.end - old.start ||
							memcmp(oldMarkup + old.start, newMarkup + next.start, old.end - old.start))
						{
							index = -1;
						}
					}
				}
			}
			if(index >= 0 && !m_nodes[index].id)
			{
				m_nodes[index].id = old.id;
			}
		}
	}
	for(sysint i = 0; i < m_nodes.Length(); i++)
	{
		TritonBoundaryNode& entry = m_nodes[i];
		if(!entry.id)
		{
			CheckIf(serial == ULONG_MAX, HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW));
			entry.id = ++serial;
		}
		Check(m_ids.Add(entry.id, i));
	}

Cleanup:
	return hr;
}

VOID CTritonBoundaryIndex::Swap (CTritonBoundaryIndex& other)
{
	m_nodes.Swap(other.m_nodes);
	m_dom.Swap(other.m_dom);
	m_ids.Swap(other.m_ids);
	m_elements.Swap(other.m_elements);
}

sysint CTritonBoundaryIndex::Find (const GumboNode* node) const
{
	sysint index;
	return S_OK == m_dom.Find(reinterpret_cast<ULONG_PTR>(node), &index) ? index : -1;
}

const TritonBoundaryNode* CTritonBoundaryIndex::Resolve (ULONG id) const
{
	sysint index;
	return id && S_OK == m_ids.Find(id, &index) ? &m_nodes[index] : NULL;
}

TritonBoundary CTritonBoundaryIndex::Gap (sysint parent, UINT ordinal, sysint left, sysint right) const
{
	TritonBoundary boundary = {m_nodes[parent].id, ordinal, left >= 0 ? m_nodes[left].id : 0,
		right >= 0 ? m_nodes[right].id : 0};
	return boundary;
}

TritonBoundary CTritonBoundaryIndex::AtGap (sysint parent, UINT ordinal) const
{
	if(ordinal == m_nodes[parent].children)
	{
		return Gap(parent, ordinal, m_nodes[parent].lastChild, -1);
	}
	sysint left = -1;
	sysint right = parent + 1;
	for(UINT i = 0; i < ordinal && right < m_nodes[parent].after; i++)
	{
		left = right;
		right = m_nodes[right].after;
	}
	return Gap(parent, ordinal, left, right < m_nodes[parent].after ? right : -1);
}

bool CTritonBoundaryIndex::FromDom (const TritonDomPoint& point, TritonBoundary& boundary) const
{
	sysint index = Find(point.node);
	if(index < 0)
	{
		return false;
	}
	const TritonBoundaryNode& node = m_nodes[index];
	if(point.offset > (node.text ? node.textLength : node.children))
	{
		return false;
	}
	if(node.text)
	{
		TritonBoundary text = {node.id, point.offset, 0, 0};
		boundary = text;
	}
	else
	{
		boundary = AtGap(index, point.offset);
	}
	return true;
}

TritonBoundary CTritonBoundaryIndex::Adjacent (sysint index, ELEMENT_ADJACENCY side) const
{
	const TritonBoundaryNode& node = m_nodes[index];
	if(ELEM_ADJ_AfterBegin == side || ELEM_ADJ_BeforeEnd == side)
	{
		return AtGap(index, ELEM_ADJ_AfterBegin == side ? 0 : node.children);
	}
	if(ELEM_ADJ_AfterEnd == side)
	{
		return Gap(node.parent, node.ordinal + 1, index, node.after < m_nodes[node.parent].after ? node.after : -1);
	}
	return Gap(node.parent, node.ordinal, node.previous, index);
}

TritonBoundary CTritonBoundaryIndex::AtMarkup (const BYTE* markup, ULONG position, bool right) const
{
	sysint parent = 0;
	for(;;)
	{
		sysint left = -1;
		sysint index = parent + 1;
		while(index < m_nodes[parent].after && m_nodes[index].end <= position)
		{
			left = index;
			index = m_nodes[index].after;
		}
		if(index >= m_nodes[parent].after)
		{
			return Gap(parent, m_nodes[parent].children, left, -1);
		}
		const TritonBoundaryNode& node = m_nodes[index];
		if(position <= node.start)
		{
			return Gap(parent, node.ordinal, left, index);
		}
		if(node.text)
		{
			TritonBoundary boundary = {node.id, 0, 0, 0};
			for(ULONG at = node.start; at < position;)
			{
				UINT units;
				at = NextTextByte(markup, at, node.end, node.raw, units);
				if(at > position && !right)
				{
					break;
				}
				boundary.offset += units;
			}
			return boundary;
		}
		if(node.element < 0 || node.innerEnd == node.end)
		{
			return right ? Adjacent(index, ELEM_ADJ_AfterEnd) : Gap(parent, node.ordinal, left, index);
		}
		if(position < node.innerStart)
		{
			return right ? AtGap(index, 0) : Gap(parent, node.ordinal, left, index);
		}
		if(position > node.innerEnd)
		{
			return right ? Adjacent(index, ELEM_ADJ_AfterEnd) : AtGap(index, node.children);
		}
		parent = index;
	}
}

bool CTritonBoundaryIndex::ToMarkup (const BYTE* markup, const TritonBoundary& boundary, ULONG& position) const
{
	const TritonBoundaryNode* node = Resolve(boundary.node);
	if(!node)
	{
		return false;
	}
	if(node->text)
	{
		position = node->start;
		UINT offset = 0;
		while(position < node->end && offset < boundary.offset)
		{
			UINT units;
			position = NextTextByte(markup, position, node->end, node->raw, units);
			offset += units;
		}
		return offset == boundary.offset;
	}
	if(!boundary.offset)
	{
		position = node->innerStart;
		return true;
	}
	if(boundary.offset == node->children)
	{
		position = node->innerEnd;
		return true;
	}
	const TritonBoundaryNode* right = Resolve(boundary.right);
	if(!right)
	{
		return false;
	}
	position = right->start;
	return true;
}

TritonBoundary CTritonBoundaryIndex::OrderBoundary (const TritonBoundary& position) const
{
	const TritonBoundaryNode* node = Resolve(position.node);
	if(node && node->text && node->textLength && (!position.offset || position.offset == node->textLength))
	{
		return Adjacent(Find(node->dom), position.offset ? ELEM_ADJ_AfterEnd : ELEM_ADJ_BeforeBegin);
	}
	return position;
}

LONG CTritonBoundaryIndex::Compare (const TritonBoundary& firstPosition, const TritonBoundary& lastPosition) const
{
	TritonBoundary left = OrderBoundary(firstPosition);
	TritonBoundary right = OrderBoundary(lastPosition);
	if(left.node == right.node)
	{
		return left.offset < right.offset ? -1 : (left.offset > right.offset ? 1 : 0);
	}
	sysint first = 0;
	sysint second = 0;
	SideAssertHr(m_ids.Find(left.node, &first));
	SideAssertHr(m_ids.Find(right.node, &second));
	if(first > second)
	{
		return -Compare(right, left);
	}
	if(second >= m_nodes[first].after)
	{
		return -1;
	}
	while(m_nodes[second].parent != first)
	{
		second = m_nodes[second].parent;
	}
	return left.offset <= m_nodes[second].ordinal ? -1 : 1;
}

bool CTritonBoundaryIndex::RelocateGap (const CTritonBoundaryIndex& before, const TritonBoundary& boundary,
	bool right, ULONG moved, TritonBoundary& result) const
{
	const TritonBoundaryNode* old = before.Resolve(boundary.node);
	const TritonBoundaryNode* parent = Resolve(boundary.node);
	if(!old || !parent || old->text || parent->text)
	{
		return false;
	}
	sysint parentIndex = Find(parent->dom);
	// An adjacent child can survive inside a newly inserted wrapper. Follow
	// its edge through that wrapper while keeping moves to an existing
	// container on the normal relocation path.
	ULONG neighbor = right ? boundary.right : boundary.left;
	const TritonBoundaryNode* wrapped = neighbor != moved ? Resolve(neighbor) : NULL;
	if(wrapped && wrapped->parent >= 0 && wrapped->parent != parentIndex)
	{
		for(sysint ancestor = wrapped->parent; ancestor >= 0 && !before.Resolve(m_nodes[ancestor].id);
			ancestor = m_nodes[ancestor].parent)
		{
			if(m_nodes[ancestor].parent == parentIndex)
			{
				result = Adjacent(Find(wrapped->dom), right ? ELEM_ADJ_BeforeBegin : ELEM_ADJ_AfterEnd);
				return true;
			}
		}
	}
	const TritonBoundaryNode* leftChild = NULL;
	const TritonBoundaryNode* rightChild = NULL;
	for(sysint i = before.Find(old->dom) + 1; i < old->after; i = before.m_nodes[i].after)
	{
		const TritonBoundaryNode& source = before.m_nodes[i];
		const TritonBoundaryNode* child = source.id != moved ? Resolve(source.id) : NULL;
		if(child && child->parent == parentIndex)
		{
			if(source.ordinal < boundary.offset)
			{
				leftChild = child;
			}
			else
			{
				rightChild = child;
				break;
			}
		}
	}
	if(leftChild && rightChild && leftChild->ordinal >= rightChild->ordinal)
	{
		return false;
	}
	UINT offset = right ? (rightChild ? rightChild->ordinal : parent->children) : (leftChild ? leftChild->ordinal + 1 : 0);
	result = AtGap(parentIndex, offset);
	return true;
}

static ULONG BoundaryChangeStart (const TritonBoundaryChange* changes, sysint index)
{
	return index ? changes[index - 1].end + changes[index].first - changes[index - 1].last : changes[index].first;
}

static ULONG TranslatePosition (ULONG position, bool right, const TritonBoundaryChange* changes, sysint count)
{
	ULONG oldEnd = 0;
	ULONG newEnd = 0;
	for(sysint i = 0; i < count; i++)
	{
		const TritonBoundaryChange& edit = changes[i];
		if(position < edit.first || (position == edit.first && !right))
		{
			break;
		}
		if(position < edit.last)
		{
			return right ? edit.end : BoundaryChangeStart(changes, i);
		}
		oldEnd = edit.last;
		newEnd = edit.end;
	}
	return newEnd + position - oldEnd;
}

CTritonBoundaryRelocation::CTritonBoundaryRelocation (const CTritonBoundaryIndex& before, const CTritonBoundaryIndex& after,
	const BYTE* previous, const BYTE* markup, const TritonBoundaryChange* changes, sysint count,
	sysint moved, const GumboNode* movedDom, bool direct, const TArray<TritonTextRelocation>* text, const TMap<ULONG, TritonSplitContainer>* splitContainers) :
	m_before(before), m_after(after), m_previous(previous), m_markup(markup), m_changes(changes),
	m_count(count), m_moved(moved), m_direct(direct), m_movedNode(NULL), m_text(text), m_splitContainers(splitContainers)
{
	sysint index = movedDom ? before.Find(movedDom) : -1;
	if(index >= 0)
	{
		m_movedNode = &before.Entry(index);
	}
}

bool CTritonBoundaryRelocation::MapSplitEdge (const TritonBoundary& boundary, bool right, TritonBoundary& result) const
{
	bool splitOwner = FALSE != m_splitContainers->HasItem(boundary.node);
	for(UINT attempt = 0; attempt < (splitOwner ? 2U : 1U); attempt++)
	{
		ULONG neighbor = right ? boundary.right : boundary.left;
		TritonSplitContainer split;
		const GumboNode* edge = NULL;
		if(SUCCEEDED(m_splitContainers->Find(neighbor, &split)))
		{
			edge = right ? split.first : split.last;
		}
		else if(splitOwner)
		{
			const TritonBoundaryNode* surviving = m_after.Resolve(neighbor);
			edge = surviving ? surviving->dom : NULL;
		}
		if(edge)
		{
			sysint index = m_after.Find(edge);
			if(index >= 0)
			{
				result = m_after.Adjacent(index, right ? ELEM_ADJ_BeforeBegin : ELEM_ADJ_AfterEnd);
				return true;
			}
		}
		right = !right;
	}
	return false;
}

TritonBoundary CTritonBoundaryRelocation::Map (const TritonBoundary& boundary, bool right, bool cling, ULONG adjacent,
	ELEMENT_ADJACENCY side) const
{
	const TritonBoundaryNode* old = m_before.Resolve(boundary.node);
	ULONG position;
	if(!old || !m_before.ToMarkup(m_previous, boundary, position))
	{
		return boundary;
	}
	if(m_text && old->text)
	{
		const TritonTextRelocation* preceding = NULL;
		for(sysint i = 0; i < m_text->Length(); i++)
		{
			const TritonTextRelocation& edit = (*m_text)[i];
			if(edit.node != boundary.node)
			{
				continue;
			}
			if(edit.inPlaceSplice && boundary.offset > edit.last)
			{
				preceding = &edit;
				continue;
			}
			TritonDomPoint point = edit.left;
			if(boundary.offset < edit.first)
			{
				point.offset -= edit.first - boundary.offset;
			}
			else if(boundary.offset > edit.last)
			{
				point = edit.right;
				point.offset += boundary.offset - edit.last;
			}
			else if(edit.preserved.node)
			{
				point = edit.preserved;
				point.offset += boundary.offset - edit.first;
			}
			else if(right || (boundary.offset == edit.last && edit.first != edit.last))
			{
				point = edit.right;
			}
			TritonBoundary mapped;
			bool valid = m_after.FromDom(point, mapped);
			Assert(valid);
			if(valid)
			{
				return mapped;
			}
			break;
		}
		if(preceding)
		{
			TritonDomPoint point = preceding->right;
			point.offset += boundary.offset - preceding->last;
			TritonBoundary mapped;
			if(m_after.FromDom(point, mapped))
			{
				return mapped;
			}
		}
	}
	else if(m_text)
	{
		// Formatting can wrap a neighboring text node. Follow its preserved
		// edge even when the node no longer has the same immediate parent.
		ULONG neighbor = right ? boundary.right : boundary.left;
		for(sysint i = 0; i < m_text->Length(); i++)
		{
			const TritonTextRelocation& edit = (*m_text)[i];
			if(edit.node == neighbor && edit.preserved.node)
			{
				const TritonBoundaryNode* text = m_before.Resolve(neighbor);
				TritonBoundary edge = {neighbor, right ? 0 : text->textLength, 0, 0};
				return Map(edge, right, cling);
			}
		}
	}
	TritonBoundary split;
	if(!old->text && m_splitContainers && MapSplitEdge(boundary, right, split))
	{
		return split;
	}
	const TritonBoundaryNode* surviving = m_after.Resolve(boundary.node);
	const TritonBoundaryNode* oldAdjacent = m_before.Resolve(adjacent);
	const TritonBoundaryNode* newAdjacent = m_after.Resolve(adjacent);
	bool movedBytes = m_moved >= 0 && position >= m_changes[m_moved].first && position <= m_changes[m_moved].last;
	bool movedBoundary = m_movedNode && old->start >= m_movedNode->start && old->end <= m_movedNode->end;
	if(cling && newAdjacent &&
		(movedBytes || (m_movedNode && oldAdjacent && oldAdjacent->start >= m_movedNode->start && oldAdjacent->end <= m_movedNode->end)))
	{
		return m_after.Adjacent(m_after.Find(newAdjacent->dom), side);
	}
	if(surviving && old->text && (!(movedBytes || movedBoundary) || cling))
	{
		if(old->end - old->start == surviving->end - surviving->start &&
			0 == memcmp(m_previous + old->start, m_markup + surviving->start, old->end - old->start))
		{
			return boundary;
		}
		if(m_direct && !movedBoundary)
		{
			TritonBoundaryChange text = TritonFindBoundaryChange(m_previous + old->start, old->end - old->start,
				m_markup + surviving->start, surviving->end - surviving->start);
			position = surviving->start + TranslatePosition(position - old->start, right, &text, 1);
			return m_after.AtMarkup(m_markup, position, right);
		}
	}
	TritonBoundary relocated;
	if(m_direct && (!movedBoundary || cling) &&
		m_after.RelocateGap(m_before, boundary, right, m_movedNode ? m_movedNode->id : 0, relocated))
	{
		return relocated;
	}
	if(m_direct && !surviving)
	{
		// Use the closest surviving DOM container when a subtree disappears.
		// A coincident serialized offset can belong to another container.
		for(const TritonBoundaryNode* child = old; child->parent >= 0; child = &m_before.Entry(child->parent))
		{
			TritonBoundary gap = m_before.Adjacent(m_before.Find(child->dom), ELEM_ADJ_BeforeBegin);
			if(m_after.RelocateGap(m_before, gap, right, m_movedNode ? m_movedNode->id : 0, relocated))
			{
				return relocated;
			}
		}
	}
	if(movedBytes && cling)
	{
		position = BoundaryChangeStart(m_changes, 1 - m_moved) + position - m_changes[m_moved].first;
	}
	else
	{
		position = TranslatePosition(movedBoundary && !cling ? m_movedNode->start : position, right, m_changes, m_count);
	}
	return m_after.AtMarkup(m_markup, position, right);
}

VOID CTritonBoundaryRelocation::MapRange (TritonBoundary& first, TritonBoundary& last) const
{
	bool collapsed = 0 == m_before.Compare(first, last);
	const TritonBoundaryNode* owner = m_before.Resolve(first.node);
	// A direct child edit can insert or move siblings into the starting gap.
	// Keep the start against the first surviving child on the selected side.
	bool right = collapsed || (m_direct && owner && !owner->text);
	ULONG position;
	if(!right && m_before.ToMarkup(m_previous, first, position))
	{
		for(sysint i = 0; i < m_count; i++)
		{
			if(m_changes[i].first == position && m_changes[i].last == position)
			{
				right = true;
				break;
			}
		}
	}
	first = Map(first, right, true);
	last = collapsed ? first : Map(last, false, true);
	if(m_after.Compare(first, last) > 0)
	{
		last = first;
	}
}

HRESULT CTritonBoundaryIndex::SaveIdentities (TArray<ULONG>& identities) const
{
	HRESULT hr;
	Check(identities.Resize(m_nodes.Length()));
	for(sysint i = 0; i < m_nodes.Length(); i++)
	{
		identities[i] = m_nodes[i].id;
	}

Cleanup:
	return hr;
}

HRESULT CTritonBoundaryIndex::LoadIdentities (const TArray<ULONG>& identities)
{
	HRESULT hr = S_OK;
	CheckIf(identities.Length() != m_nodes.Length(), E_UNEXPECTED);
	m_ids.Clear();
	for(sysint i = 0; i < m_nodes.Length(); i++)
	{
		Check(m_ids.Add(identities[i], i));
		m_nodes[i].id = identities[i];
	}

Cleanup:
	return hr;
}

bool CTritonBoundaryIndex::IsValid (const TritonBoundary& boundary) const
{
	const TritonBoundaryNode* node = Resolve(boundary.node);
	if(!node)
	{
		return false;
	}
	if(node->text)
	{
		return boundary.offset <= node->textLength && !boundary.left && !boundary.right;
	}
	if(boundary.offset > node->children)
	{
		return false;
	}
	TritonBoundary expected = AtGap(Find(node->dom), boundary.offset);
	return expected.left == boundary.left && expected.right == boundary.right;
}

#ifdef _DEBUG
VOID CTritonBoundaryIndex::Validate (const GumboNode* document, ULONG markupLength,
	const TritonBoundaryChange* changes, sysint count) const
{
	Assert(m_nodes.Length() && m_nodes[0].dom == document && m_nodes[0].after == m_nodes.Length());
	Assert(m_dom.Length() == m_nodes.Length() && m_ids.Length() == m_nodes.Length());
	sysint edit = 0;
	for(sysint i = 0; i < m_nodes.Length();)
	{
		const TritonBoundaryNode& node = m_nodes[i];
		Assert(i < node.after && node.after <= m_nodes.Length());
		if(count)
		{
			while(edit < count && changes[edit].end < node.start)
			{
				edit++;
			}
			ULONG start = edit < count ? changes[edit].first : markupLength;
			if(edit && edit < count)
			{
				start = changes[edit - 1].end + start - changes[edit - 1].last;
			}
			if(edit == count || node.end < start)
			{
				i = node.after;
				continue;
			}
		}
		Assert(Find(node.dom) == i && Resolve(node.id) == &node);
		Assert(node.start <= node.innerStart && node.innerStart <= node.innerEnd &&
			node.innerEnd <= node.end && node.end <= markupLength);
		if(i)
		{
			Assert(node.parent >= 0 && node.parent < i);
			const TritonBoundaryNode& parent = m_nodes[node.parent];
			Assert(node.dom->parent == parent.dom && i < parent.after && node.after <= parent.after);
			Assert(node.start >= parent.innerStart && node.end <= parent.innerEnd);
		}
		if(GUMBO_NODE_DOCUMENT == node.dom->type || node.element >= 0)
		{
			const GumboVector& children = node.element >= 0 ? node.dom->v.element.children : node.dom->v.document.children;
			Assert(node.children == children.length);
			UINT ordinal = 0;
			sysint previous = -1;
			for(sysint child = i + 1; child < node.after; child = m_nodes[child].after)
			{
				Assert(m_nodes[child].parent == i && m_nodes[child].ordinal == ordinal && ordinal < children.length);
				Assert(children.data[ordinal] == m_nodes[child].dom && m_nodes[child].dom->index_within_parent == ordinal);
				Assert(m_nodes[child].previous == previous);
				previous = child;
				ordinal++;
			}
			Assert(ordinal == children.length && node.lastChild == previous);
		}
		i++;
	}
}
#endif
