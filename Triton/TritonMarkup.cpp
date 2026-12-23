#include <windows.h>
#include <oleauto.h>
#include <shlwapi.h>
#include "Library\Core\CoreDefs.h"
#include "Library\Core\StringCore.h"
#include "Gumbo/gumbo.h"
#include "TritonDocument.h"

static sysint MarkupScope (const CTritonTextContent& content, ULONG position)
{
	sysint scope = content.GetBodyIndex();
	for(sysint i = scope + 1; i < content.GetElement(scope).iAfter;)
	{
		const TritonStyledElement& element = content.GetElement(i);
		if(element.cbInnerStart <= position && position <= element.cbInnerEnd &&
			element.cbInnerEnd < element.cbMarkupEnd)
		{
			scope = i++;
		}
		else
		{
			i = element.iAfter;
		}
	}
	return scope;
}

static ULONG AdjacentPosition (const TritonStyledElement& element, ELEMENT_ADJACENCY adjacency)
{
	switch(adjacency)
	{
	case ELEM_ADJ_BeforeBegin:
		return element.cbMarkupStart;
	case ELEM_ADJ_AfterBegin:
		return element.cbInnerStart;
	case ELEM_ADJ_BeforeEnd:
		return element.cbInnerEnd;
	default:
		return element.cbMarkupEnd;
	}
}

class __declspec(uuid("81A0DAF7-4EC8-485B-817D-C5AD796C11AE")) CTritonMarkupPointer :
	public CBaseUnknown, public IMarkupPointer
{
	friend class CTritonDocument;

	TStackRef<CTritonDocument> m_owner;
	TStackRef<CTritonDocument> m_document;
	CTritonMarkupPointer* m_previous;
	CTritonMarkupPointer* m_next;
	TritonBoundary m_boundary;
	ULONG m_position;
	ULONG m_adjacent;
	ELEMENT_ADJACENCY m_adjacency;
	POINTER_GRAVITY m_gravity;
	BOOL m_cling;

	HRESULT Traverse (bool right, BOOL move, MARKUP_CONTEXT_TYPE* context, IHTMLElement** element, LONG* length, OLECHAR* text);
	HRESULT Compare (IMarkupPointer* other, LONG* order);
	VOID Place (CTritonDocument* document, ULONG position, sysint adjacent = -1,
		ELEMENT_ADJACENCY adjacency = ELEM_ADJ_BeforeBegin);

public:
	CTritonMarkupPointer (CTritonDocument* owner) :
		m_owner(owner), m_previous(NULL), m_next(NULL), m_position(0), m_adjacent(0),
		m_adjacency(ELEM_ADJ_BeforeBegin), m_gravity(POINTER_GRAVITY_Left), m_cling(FALSE)
	{
		ZeroMemory(&m_boundary, sizeof(m_boundary));
	}

	~CTritonMarkupPointer ()
	{
		Unposition();
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(IMarkupPointer)
		UNK_INTERFACE(CTritonMarkupPointer)
		*ppvObj = NULL;
	END_UNK_MAP

	static HRESULT Read (IMarkupPointer* pointer, CTritonDocument* owner, bool positioned, CTritonMarkupPointer** result)
	{
		HRESULT hr;
		TStackRef<CTritonMarkupPointer> native;
		CheckIf(!pointer, E_INVALIDARG);
		Check(pointer->QueryInterface(&native));
		CheckIf(static_cast<CTritonDocument*>(native->m_owner) != owner || (positioned && !native->m_document), E_INVALIDARG);
		CheckIf(owner->m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
		*result = native.Detach();

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP OwningDoc (IHTMLDocument2** result)
	{
		return m_owner->OwningDoc(result);
	}

	IFACEMETHODIMP Gravity (POINTER_GRAVITY* result)
	{
		if(!result)
		{
			return E_POINTER;
		}
		*result = m_gravity;
		return S_OK;
	}

	IFACEMETHODIMP Cling (BOOL* result)
	{
		if(!result)
		{
			return E_POINTER;
		}
		*result = m_cling;
		return S_OK;
	}

	IFACEMETHODIMP IsPositioned (BOOL* result)
	{
		if(!result)
		{
			return E_POINTER;
		}
		*result = m_document != NULL;
		return S_OK;
	}

	IFACEMETHODIMP SetGravity (POINTER_GRAVITY gravity)
	{
		if(gravity != POINTER_GRAVITY_Left && gravity != POINTER_GRAVITY_Right)
		{
			return E_INVALIDARG;
		}
		m_gravity = gravity;
		return S_OK;
	}

	IFACEMETHODIMP SetCling (BOOL cling)
	{
		m_cling = !!cling;
		return S_OK;
	}

	IFACEMETHODIMP Unposition ()
	{
		if(m_document)
		{
			if(m_previous)
			{
				m_previous->m_next = m_next;
			}
			else
			{
				m_document->m_markupPointers = m_next;
			}
			if(m_next)
			{
				m_next->m_previous = m_previous;
			}
			m_previous = NULL;
			m_next = NULL;
			m_adjacent = 0;
			m_document.Release();
		}
		return S_OK;
	}

	IFACEMETHODIMP GetContainer (IMarkupContainer** result)
	{
		if(!result)
		{
			return E_POINTER;
		}
		*result = NULL;
		return m_document ? m_document.QueryInterface(result) : E_UNEXPECTED;
	}

	IFACEMETHOD(MoveAdjacentToElement)(IHTMLElement* element, ELEMENT_ADJACENCY adjacency);
	IFACEMETHOD(MoveToPointer)(IMarkupPointer* pointer);
	IFACEMETHOD(MoveToContainer)(IMarkupContainer* container, BOOL start);
	IFACEMETHOD(CurrentScope)(IHTMLElement** result);
	IFACEMETHOD(MoveUnit)(MOVEUNIT_ACTION action);
	IFACEMETHOD(FindText)(OLECHAR* text, DWORD flags, IMarkupPointer* matchEnd, IMarkupPointer* limit);
	IFACEMETHODIMP Left (BOOL move, MARKUP_CONTEXT_TYPE* context, IHTMLElement** element, LONG* length, OLECHAR* text)
	{
		return Traverse(false, move, context, element, length, text);
	}

	IFACEMETHODIMP Right (BOOL move, MARKUP_CONTEXT_TYPE* context, IHTMLElement** element, LONG* length, OLECHAR* text)
	{
		return Traverse(true, move, context, element, length, text);
	}

	IFACEMETHODIMP IsLeftOf (IMarkupPointer* other, BOOL* result)
	{
		HRESULT hr;
		LONG order;
		CheckIf(!result, E_POINTER);
		*result = FALSE;
		Check(Compare(other, &order));
		*result = order < 0;

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP IsLeftOfOrEqualTo (IMarkupPointer* other, BOOL* result)
	{
		HRESULT hr;
		LONG order;
		CheckIf(!result, E_POINTER);
		*result = FALSE;
		Check(Compare(other, &order));
		*result = order <= 0;

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP IsRightOf (IMarkupPointer* other, BOOL* result)
	{
		HRESULT hr;
		LONG order;
		CheckIf(!result, E_POINTER);
		*result = FALSE;
		Check(Compare(other, &order));
		*result = order > 0;

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP IsRightOfOrEqualTo (IMarkupPointer* other, BOOL* result)
	{
		HRESULT hr;
		LONG order;
		CheckIf(!result, E_POINTER);
		*result = FALSE;
		Check(Compare(other, &order));
		*result = order >= 0;

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP IsEqualTo (IMarkupPointer* other, BOOL* result)
	{
		HRESULT hr;
		LONG order;
		CheckIf(!result, E_POINTER);
		*result = FALSE;
		Check(Compare(other, &order));
		*result = order == 0;

	Cleanup:
		return hr;
	}
};

VOID CTritonMarkupPointer::Place (CTritonDocument* document, ULONG position, sysint adjacent, ELEMENT_ADJACENCY adjacency)
{
	if(static_cast<CTritonDocument*>(m_document) != document)
	{
		Unposition();
		m_document.Set(document);
		m_next = document->m_markupPointers;
		if(m_next)
		{
			m_next->m_previous = this;
		}
		document->m_markupPointers = this;
	}
	const BYTE* markup = document->m_srTextContent->Markup().GetReadPtr();
	const CTritonBoundaryIndex& boundaries = document->m_srTextContent->Boundaries();
	if(adjacent >= 0)
	{
		sysint index = boundaries.Find(document->m_srTextContent->GetElement(adjacent).node);
		m_boundary = boundaries.Adjacent(index, adjacency);
		m_adjacent = adjacency == ELEM_ADJ_AfterBegin || adjacency == ELEM_ADJ_BeforeEnd ? m_boundary.node :
			(adjacency == ELEM_ADJ_BeforeBegin ? m_boundary.right : m_boundary.left);
	}
	else
	{
		m_boundary = boundaries.AtMarkup(markup, position, POINTER_GRAVITY_Right == m_gravity);
		m_adjacent = 0;
	}
	SideAssert(boundaries.ToMarkup(markup, m_boundary, m_position));
	m_adjacency = adjacency;
}

HRESULT CTritonMarkupPointer::Compare (IMarkupPointer* other, LONG* order)
{
	HRESULT hr;
	TStackRef<CTritonMarkupPointer> native;
	Check(Read(other, m_owner, true, &native));
	CheckIf(!m_document || static_cast<CTritonDocument*>(m_document) != native->m_document, E_INVALIDARG);
	*order = m_document->m_srTextContent->Boundaries().Compare(m_boundary, native->m_boundary);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonMarkupPointer::MoveAdjacentToElement (IHTMLElement* object, ELEMENT_ADJACENCY adjacency)
{
	HRESULT hr;
	TStackRef<IHTMLDOMNode2> binding;
	TStackRef<IDispatch> owner;
	TStackRef<CTritonDocument> document;
	sysint index;
	bool scoped;
	CheckIf(!object || adjacency < ELEM_ADJ_BeforeBegin || adjacency > ELEM_ADJ_AfterEnd, E_INVALIDARG);
	Check(object->QueryInterface(&binding));
	Check(binding->get_ownerDocument(&owner));
	CheckIf(!owner, E_INVALIDARG);
	Check(owner.QueryInterface(&document));
	CheckIf(document->MarkupOwner() != static_cast<CTritonDocument*>(m_owner), E_INVALIDARG);
	Check(GetTritonMarkupElement(document->m_srTextContent, object, index, &scoped));
	CheckIf(index < 0 || (!scoped && (ELEM_ADJ_AfterBegin == adjacency || ELEM_ADJ_BeforeEnd == adjacency)), E_INVALIDARG);
	Place(document, AdjacentPosition(document->m_srTextContent->GetElement(index), adjacency), index, adjacency);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonMarkupPointer::MoveToPointer (IMarkupPointer* pointer)
{
	HRESULT hr;
	TStackRef<CTritonMarkupPointer> native;
	Check(Read(pointer, m_owner, true, &native));
	if(static_cast<CTritonMarkupPointer*>(native) != this)
	{
		Place(native->m_document, native->m_position);
		m_boundary = native->m_boundary;
		m_position = native->m_position;
		m_adjacent = native->m_adjacent;
		m_adjacency = native->m_adjacency;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonMarkupPointer::MoveToContainer (IMarkupContainer* container, BOOL start)
{
	HRESULT hr;
	TStackRef<CTritonDocument> document;
	CheckIf(!container, E_INVALIDARG);
	Check(container->QueryInterface(&document));
	CheckIf(document->MarkupOwner() != static_cast<CTritonDocument*>(m_owner), E_INVALIDARG);
	sysint index = document->m_srTextContent->GetBodyIndex();
	ELEMENT_ADJACENCY adjacency = start ? ELEM_ADJ_AfterBegin : ELEM_ADJ_BeforeEnd;
	Place(document, AdjacentPosition(document->m_srTextContent->GetElement(index), adjacency), index, adjacency);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonMarkupPointer::CurrentScope (IHTMLElement** result)
{
	if(!result)
	{
		return E_POINTER;
	}
	*result = NULL;
	if(!m_document)
	{
		return E_UNEXPECTED;
	}
	CTritonTextContent* content = m_document->m_srTextContent;
	return CreateTritonElement(content, MarkupScope(*content, m_position), result);
}

HRESULT CTritonMarkupPointer::Traverse (bool right, BOOL move, MARKUP_CONTEXT_TYPE* context,
	IHTMLElement** result, LONG* length, OLECHAR* text)
{
	HRESULT hr = S_OK;
	CheckIf(!context || (text && !length), E_POINTER);
	LONG capacity = length ? *length : 0;
	CheckIf(capacity < 0, E_INVALIDARG);
	*context = CONTEXT_TYPE_None;
	if(length)
	{
		*length = 0;
	}
	if(result)
	{
		*result = NULL;
	}
	CheckIf(!m_document, E_UNEXPECTED);
	CTritonTextContent& content = *m_document->m_srTextContent;
	sysint body = content.GetBodyIndex();
	const TritonStyledElement& bodyElement = content.GetElement(body);
	ULONG boundary = right ? bodyElement.cbInnerEnd : bodyElement.cbInnerStart;
	ULONG next = boundary;
	sysint adjacent = -1;
	MARKUP_CONTEXT_TYPE crossing = CONTEXT_TYPE_None;
	for(sysint i = body + 1; i < bodyElement.iAfter; i++)
	{
		const TritonStyledElement& element = content.GetElement(i);
		bool scoped = element.cbInnerEnd < element.cbMarkupEnd;
		ULONG leading = right ? element.cbMarkupStart : element.cbMarkupEnd;
		ULONG trailing = right ? element.cbInnerEnd : element.cbInnerStart;
		if(right ? (leading >= m_position && leading <= boundary) : (leading <= m_position && leading >= boundary))
		{
			boundary = leading;
			next = right ? (scoped ? element.cbInnerStart : element.cbMarkupEnd) :
				(scoped ? element.cbInnerEnd : element.cbMarkupStart);
			adjacent = i;
			crossing = scoped ? CONTEXT_TYPE_EnterScope : CONTEXT_TYPE_NoScope;
		}
		if(scoped && (right ? (trailing >= m_position && trailing <= boundary) :
			(trailing <= m_position && trailing >= boundary)))
		{
			boundary = trailing;
			next = right ? element.cbMarkupEnd : element.cbMarkupStart;
			adjacent = i;
			crossing = CONTEXT_TYPE_ExitScope;
		}
	}
	UINT here = content.TextOffsetAtMarkup(m_position);
	UINT there = content.TextOffsetAtMarkup(boundary);
	if((right && here < there) || (!right && there < here))
	{
		UINT count = static_cast<UINT>(capacity);
		UINT limit = right ? there - here : here - there;
		UINT actual = text ? min(count, limit) : 1;
		UINT end = content.SnapTextOffset(right ? here + actual : here - actual, !right);
		if(end == here && !text)
		{
			end = content.MoveTextOffset(here, right);
		}
		if(text)
		{
			UINT units = right ? end - here : here - end;
			if(units)
			{
				CopyMemory(text, content.GetText() + min(here, end), units * sizeof(WCHAR));
			}
		}
		if(length)
		{
			*length = right ? end - here : here - end;
		}
		if(move && end != here)
		{
			sysint scope;
			ULONG position = end == there ? boundary : content.TextMarkupOffset(end, right, &scope);
			Place(m_document, position);
		}
		*context = CONTEXT_TYPE_Text;
	}
	else if(adjacent >= 0)
	{
		if(result)
		{
			Check(CreateTritonElement(&content, adjacent, result));
		}
		if(move)
		{
			Place(m_document, next);
		}
		*context = crossing;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonMarkupPointer::MoveUnit (MOVEUNIT_ACTION action)
{
	HRESULT hr = S_OK;
	TStackRef<IHTMLTxtRange> range;
	CheckIf(!m_document, E_UNEXPECTED);
	CheckIf(action < MOVEUNIT_PREVCHAR || action > MOVEUNIT_NEXTBLOCK, E_INVALIDARG);
	CTritonTextContent& content = *m_document->m_srTextContent;
	UINT here = content.TextOffsetAtMarkup(m_position);
	UINT next = here;
	bool forward = (action <= MOVEUNIT_NEXTPROOFWORD || action >= MOVEUNIT_PREVSENTENCE) ? !!(action & 1) : !(action & 1);
	if(action <= MOVEUNIT_NEXTCLUSTEREND)
	{
		next = content.MoveTextOffset(here, forward);
	}
	else if(action <= MOVEUNIT_NEXTPROOFWORD)
	{
		next = MoveTritonWord(content, here, forward);
	}
	else if(action == MOVEUNIT_PREVSENTENCE || action == MOVEUNIT_NEXTSENTENCE)
	{
		LONG moved;
		CStackBSTR unit(SysAllocStringLen(SLP(L"sentence")));
		CheckAlloc(unit);
		Check(m_document->m_srSelection->CreateTextRange(here, here, &range));
		Check(range->move(unit, forward ? 1 : -1, &moved));
		UINT end;
		Check(m_document->m_srSelection->AccessTextRange(range, next, end, false));
	}
	else if(action == MOVEUNIT_PREVBLOCK || action == MOVEUNIT_NEXTBLOCK)
	{
		const TArray<TritonTextBlock>& blocks = content.GetBlocks();
		for(sysint i = 0; i < blocks.Length(); i++)
		{
			UINT start = blocks[i].ichText;
			if(forward && start > here)
			{
				next = start;
				break;
			}
			if(!forward && start < here)
			{
				next = start;
			}
		}
	}
	else if(action >= MOVEUNIT_NEXTURLBEGIN && action <= MOVEUNIT_PREVURLEND)
	{
		ULONG closest = forward ? ULONG_MAX : 0;
		for(sysint i = 0; i < content.ElementCount(); i++)
		{
			const TritonStyledElement& element = content.GetElement(i);
			if(GUMBO_TAG_A == element.tag && gumbo_get_attribute(&element.node->v.element.attributes, "href"))
			{
				ULONG boundary = action >= MOVEUNIT_NEXTURLEND ? element.cbInnerEnd : element.cbInnerStart;
				if(forward ? (boundary > m_position && boundary < closest) : (boundary < m_position && boundary > closest))
				{
					closest = boundary;
				}
			}
		}
		CheckIfIgnore(closest == (forward ? ULONG_MAX : 0), S_FALSE);
		Place(m_document, closest);
		goto Cleanup;
	}
	CheckIfIgnore(next == here, S_FALSE);
	sysint scope;
	Place(m_document, content.TextMarkupOffset(next, forward, &scope));

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonMarkupPointer::FindText (OLECHAR* text, DWORD flags, IMarkupPointer* matchEnd, IMarkupPointer* limit)
{
	HRESULT hr;
	TStackRef<CTritonMarkupPointer> finish;
	TStackRef<CTritonMarkupPointer> bound;
	TStackRef<IHTMLTxtRange> range;
	CStackBSTR needle;
	CheckIf(!m_document || !text || matchEnd == this, E_INVALIDARG);
	CheckIf(flags & ~TritonTextSearchFlags, E_NOTIMPL);
	if(matchEnd)
	{
		Check(Read(matchEnd, m_owner, false, &finish));
	}
	bool reverse = !!(flags & FINDTEXT_BACKWARDS);
	CTritonTextContent& content = *m_document->m_srTextContent;
	UINT start = content.TextOffsetAtMarkup(m_position);
	UINT end = reverse ? 0 : content.GetTextLength();
	if(limit)
	{
		Check(Read(limit, m_owner, true, &bound));
		CheckIf(static_cast<CTritonDocument*>(m_document) != bound->m_document, E_INVALIDARG);
		end = content.TextOffsetAtMarkup(bound->m_position);
	}
	CheckIfIgnore(reverse ? end >= start : end <= start, S_FALSE);
	needle.Attach(SysAllocString(text));
	CheckAlloc(needle);
	Check(m_document->m_srSelection->CreateTextRange(min(start, end), max(start, end), &range));
	VARIANT_BOOL found;
	Check(range->findText(needle, 0, flags, &found));
	CheckIfIgnore(!found, S_FALSE);
	Check(m_document->m_srSelection->AccessTextRange(range, start, end, false));
	sysint scope;
	Place(m_document, content.TextMarkupOffset(start, false, &scope));
	if(finish)
	{
		finish->Place(m_document, content.TextMarkupOffset(end, true, &scope));
	}

Cleanup:
	return hr;
}

CTritonDocument* CTritonDocument::MarkupOwner ()
{
	return m_srMarkupOwner ? static_cast<CTritonDocument*>(m_srMarkupOwner) : this;
}

VOID CTritonDocument::ClearMarkupPointers ()
{
	while(m_markupPointers)
	{
		m_markupPointers->Unposition();
	}
}

VOID CTritonDocument::RebaseMarkupPointers (const CTritonBoundaryRelocation& relocation, const CTritonTextContent& next)
{
	const CTritonBoundaryIndex& boundaries = next.Boundaries();
	for(CTritonMarkupPointer* pointer = m_markupPointers; pointer; pointer = pointer->m_next)
	{
		pointer->m_boundary = relocation.Map(pointer->m_boundary, POINTER_GRAVITY_Right == pointer->m_gravity,
			!!pointer->m_cling, pointer->m_adjacent, pointer->m_adjacency);
		SideAssert(next.MarkupAtBoundary(pointer->m_boundary, pointer->m_position));
		const TritonBoundaryNode* adjacent = boundaries.Resolve(pointer->m_adjacent);
		if(!adjacent || 0 != boundaries.Compare(pointer->m_boundary,
			boundaries.Adjacent(boundaries.Find(adjacent->dom), pointer->m_adjacency)))
		{
			pointer->m_adjacent = 0;
		}
	}
}


#ifdef _DEBUG
VOID CTritonDocument::ValidateMarkupPointers () const
{
	const BYTE* markup = m_srTextContent->Markup().GetReadPtr();
	CTritonMarkupPointer* previous = NULL;
	for(CTritonMarkupPointer* pointer = m_markupPointers; pointer; pointer = pointer->m_next)
	{
		Assert(pointer->m_document == this && pointer->m_previous == previous);
		Assert(m_srTextContent->Boundaries().IsValid(pointer->m_boundary));
		ULONG position = 0;
		Assert(m_srTextContent->Boundaries().ToMarkup(markup, pointer->m_boundary, position) && position == pointer->m_position);
		if(pointer->m_adjacent)
		{
			const TritonBoundaryNode* adjacent = m_srTextContent->Boundaries().Resolve(pointer->m_adjacent);
			Assert(adjacent);
			Assert(0 == m_srTextContent->Boundaries().Compare(pointer->m_boundary,
				m_srTextContent->Boundaries().Adjacent(m_srTextContent->Boundaries().Find(adjacent->dom), pointer->m_adjacency)));
		}
		previous = pointer;
	}
}
#endif

IFACEMETHODIMP CTritonDocument::OwningDoc (IHTMLDocument2** result)
{
	return QueryInterface(__uuidof(IHTMLDocument2), reinterpret_cast<PVOID*>(result));
}

IFACEMETHODIMP CTritonDocument::CreateMarkupPointer (IMarkupPointer** result)
{
	HRESULT hr = S_OK;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	*result = __new CTritonMarkupPointer(MarkupOwner());
	CheckAlloc(*result);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::CreateMarkupContainer (IMarkupContainer** result)
{
	return ParseMarkup(NULL, 0, result, NULL, NULL);
}

static const PCWSTR c_tagNames[] = {
	NULL, NULL, L"a", L"acronym", L"address", L"applet", L"area", L"b", L"base", L"basefont", L"bdo",
	L"bgsound", L"big", L"blink", L"blockquote", L"body", L"br", L"button", L"caption", L"center", L"cite",
	L"code", L"col", L"colgroup", NULL, NULL, L"dd", L"del", L"dfn", L"dir", L"div", L"dl", L"dt", L"em",
	L"embed", L"fieldset", L"font", L"form", L"frame", L"frameset", NULL, L"h1", L"h2", L"h3", L"h4", L"h5",
	L"h6", L"head", L"hr", L"html", L"i", L"iframe", L"img", L"input", L"ins", L"kbd", L"label", L"legend",
	L"li", L"link", L"listing", L"map", L"marquee", L"menu", L"meta", L"nextid", L"nobr", L"noembed", L"noframes",
	L"noscript", L"object", L"ol", L"option", L"p", L"param", L"plaintext", L"pre", L"q", L"rp", L"rt", L"ruby",
	L"s", L"samp", L"script", L"select", L"small", L"span", L"strike", L"strong", L"style", L"sub", L"sup",
	L"table", L"tbody", L"tc", L"td", L"textarea", L"tfoot", L"th", L"thead", L"title", L"tr", L"tt",
	L"u", L"ul", L"var", L"wbr", L"xmp", NULL, L"optgroup", L"abbr"
};
C_ASSERT(ARRAYSIZE(c_tagNames) == TAGID_COUNT);

IFACEMETHODIMP CTritonDocument::GetTagIDForName (BSTR name, ELEMENT_TAG_ID* result)
{
	if(!result)
	{
		return E_POINTER;
	}
	*result = TAGID_UNKNOWN;
	for(UINT i = 0; i < ARRAYSIZE(c_tagNames); i++)
	{
		if(c_tagNames[i] && 0 == lstrcmpiW(name, c_tagNames[i]))
		{
			*result = static_cast<ELEMENT_TAG_ID>(i);
			break;
		}
	}
	return S_OK;
}

IFACEMETHODIMP CTritonDocument::GetNameForTagID (ELEMENT_TAG_ID id, BSTR* name)
{
	HRESULT hr = S_OK;
	CheckIf(!name, E_POINTER);
	*name = NULL;
	CheckIf(id < 0 || id >= TAGID_COUNT || !c_tagNames[id], E_INVALIDARG);
	*name = SysAllocString(c_tagNames[id]);
	CheckAlloc(*name);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::GetElementTagId (IHTMLElement* element, ELEMENT_TAG_ID* result)
{
	HRESULT hr;
	CStackBSTR name;
	CheckIf(!element, E_INVALIDARG);
	Check(element->get_tagName(&name));
	hr = GetTagIDForName(name, result);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::IsScopedElement (IHTMLElement* element, BOOL* result)
{
	HRESULT hr;
	bool scoped;
	sysint index;
	CheckIf(!result, E_POINTER);
	*result = FALSE;
	Check(GetTritonMarkupElement(m_srTextContent, element, index, &scoped));
	*result = scoped;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::CloneElement (IHTMLElement* element, IHTMLElement** result)
{
	HRESULT hr;
	TStackRef<IHTMLDOMNode> node;
	TStackRef<IHTMLDOMNode> clone;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(!element, E_INVALIDARG);
	Check(element->QueryInterface(&node));
	Check(node->cloneNode(VARIANT_FALSE, &clone));
	hr = clone.QueryInterface(result);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::BeginUndoUnit (OLECHAR*)
{
	HRESULT hr;
	Check(CheckDomEdit());
	CheckIf(m_undoUnitDepth == UINT_MAX, E_UNEXPECTED);
	if(!m_undoUnitDepth)
	{
		EndTypingSequence();
		m_fUndoUnitRecorded = false;
	}
	m_undoUnitDepth++;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::EndUndoUnit ()
{
	HRESULT hr = S_OK;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!m_undoUnitDepth, E_UNEXPECTED);
	if(!--m_undoUnitDepth)
	{
		m_fUndoUnitRecorded = false;
		EndTypingSequence();
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::CreateElement (ELEMENT_TAG_ID id, OLECHAR* attributes, IHTMLElement** result)
{
	HRESULT hr;
	CStackBSTR name;
	TStackRef<IHTMLElement> element;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(GetNameForTagID(id, &name));
	Check(createElement(name, &element));
	if(attributes && *attributes)
	{
		Check(SetTritonMarkupAttributes(m_srTextContent, element, attributes));
	}
	*result = element.Detach();

Cleanup:
	return hr;
}

static HRESULT WriteMarkupSlice (const CTritonTextContent& content, ULONG first, ULONG last, CMemoryStream& markup)
{
	ULONG written;
	return markup.Write(content.Markup().GetReadPtr() + first, last - first, &written);
}

static HRESULT CopyMarkupSlice (const CTritonTextContent& content, ULONG first, ULONG last, BSTR* result)
{
	HRESULT hr;
	TArray<sysint> opening;
	CMemoryStream markup;
	sysint start = MarkupScope(content, first);
	sysint finish = MarkupScope(content, last);
	sysint common = start;
	while(finish < common || finish >= content.GetElement(common).iAfter)
	{
		common = content.GetElement(common).iParent;
	}
	for(sysint i = start; i != common; i = content.GetElement(i).iParent)
	{
		Check(opening.Append(i));
	}
	for(sysint i = opening.Length(); i > 0; i--)
	{
		const TritonStyledElement& element = content.GetElement(opening[i - 1]);
		Check(WriteMarkupSlice(content, element.cbMarkupStart, element.cbInnerStart, markup));
	}
	Check(WriteMarkupSlice(content, first, last, markup));
	for(sysint i = finish; i != common; i = content.GetElement(i).iParent)
	{
		const TritonStyledElement& element = content.GetElement(i);
		Check(WriteMarkupSlice(content, element.cbInnerEnd, element.cbMarkupEnd, markup));
	}
	hr = TritonUtf8ToBstr(reinterpret_cast<PCSTR>(markup.GetReadPtr()), markup.DataRemaining(), result);

Cleanup:
	return hr;
}

static bool WithinMarkup (const CTritonTextContent& content, ULONG first, ULONG last)
{
	const TritonStyledElement& body = content.GetElement(content.GetBodyIndex());
	return first >= body.cbInnerStart && first <= last && last <= body.cbInnerEnd;
}

static HRESULT SplitInlineAncestors (const CTritonTextContent& content, sysint scope, sysint common, BSTR tag,
	BSTR* result, ULONG* tagOffset)
{
	HRESULT hr;
	TArray<sysint> reopen;
	CMemoryStream closing;
	CStackBSTR markup;
	for(sysint i = scope; i != common; i = content.GetElement(i).iParent)
	{
		const TritonStyledElement& element = content.GetElement(i);
		CheckIf(GUMBO_NAMESPACE_HTML != element.nameSpace || CssInline != element.style.display, E_INVALIDARG);
		Check(WriteMarkupSlice(content, element.cbInnerEnd, element.cbMarkupEnd, closing));
		Check(reopen.Append(i));
	}
	if(tagOffset)
	{
		*tagOffset = closing.DataRemaining();
	}
	Check(TritonUtf8ToBstr(reinterpret_cast<PCSTR>(closing.GetReadPtr()), closing.DataRemaining(), &markup));
	Check(markup.AppendBSTR(tag));
	for(sysint i = reopen.Length(); i > 0; i--)
	{
		CStackBSTR opening;
		Check(GetTritonEditTag(content.DomArena()->serialization, content.GetElement(reopen[i - 1]).node, NULL, NULL, true, &opening));
		Check(markup.AppendBSTR(opening));
	}
	*result = markup.Detach();
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::InsertElement (IHTMLElement* element, IMarkupPointer* first, IMarkupPointer* last)
{
	HRESULT hr;
	TStackRef<CTritonMarkupPointer> start;
	TStackRef<CTritonMarkupPointer> end;
	CStackBSTR opening;
	CStackBSTR closing;
	CStackBSTR name;
	CStackBSTR startSplit;
	CStackBSTR endSplit;
	TArray<TritonMarkupEdit> edits;
	TritonMarkupEdit open;
	TritonMarkupEdit close;
	bool scoped;
	sysint index;
	ULONG adoptedOffset = 0;
	Check(CTritonMarkupPointer::Read(first, MarkupOwner(), true, &start));
	if(last)
	{
		Check(CTritonMarkupPointer::Read(last, MarkupOwner(), true, &end));
		CheckIf(static_cast<CTritonDocument*>(start->m_document) != end->m_document, E_INVALIDARG);
	}
	CTritonDocument& container = *start->m_document;
	CTritonTextContent& content = *container.m_srTextContent;
	ULONG left = start->m_position;
	ULONG right = end ? end->m_position : left;
	CheckIf(!WithinMarkup(content, left, right), E_INVALIDARG);
	Check(GetTritonMarkupElement(&content, element, index, &scoped, &opening));
	CheckIf(!scoped && left != right, E_INVALIDARG);
	if(left != right)
	{
		TritonBoundaryRange range = {start->m_boundary, end->m_boundary};
		Check(container.WrapDomRange(range, element));
		if(S_OK == hr)
		{
			goto Cleanup;
		}
	}
	if(scoped)
	{
		Check(element->get_tagName(&name));
		ULONG length = name.Length();
		closing.Attach(SysAllocStringLen(NULL, length + 3));
		CheckAlloc(closing);
		BSTR tag = closing;
		tag[0] = L'<';
		tag[1] = L'/';
		for(ULONG i = 0; i < length; i++)
		{
			WCHAR ch = static_cast<BSTR>(name)[i];
			tag[i + 2] = L'A' <= ch && ch <= L'Z' ? ch + (L'a' - L'A') : ch;
		}
		tag[length + 2] = L'>';
	}
	sysint leftScope = MarkupScope(content, left);
	sysint rightScope = MarkupScope(content, right);
	if(leftScope != rightScope)
	{
		sysint common = leftScope;
		while(rightScope < common || rightScope >= content.GetElement(common).iAfter)
		{
			common = content.GetElement(common).iParent;
		}
		Check(SplitInlineAncestors(content, leftScope, common, opening, &startSplit, &adoptedOffset));
		Check(SplitInlineAncestors(content, rightScope, common, closing, &endSplit, NULL));
	}
	open.first = left;
	open.last = left;
	open.markup = startSplit ? static_cast<BSTR>(startSplit) : static_cast<BSTR>(opening);
	open.keepTag = false;
	close.first = right;
	close.last = right;
	close.markup = endSplit ? static_cast<BSTR>(endSplit) : static_cast<BSTR>(closing);
	close.keepTag = false;
	Check(edits.Append(open));
	if(scoped)
	{
		Check(edits.Append(close));
	}
	hr = container.ApplyMarkupEdits(edits, element, -1, adoptedOffset);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::RemoveElement (IHTMLElement* element)
{
	HRESULT hr;
	TStackRef<IHTMLDOMNode2> node;
	TStackRef<IDispatch> owner;
	TStackRef<CTritonDocument> container;
	TArray<TritonMarkupEdit> edits;
	TritonMarkupEdit open;
	TritonMarkupEdit close;
	sysint index;
	CheckIf(!element, E_INVALIDARG);
	Check(element->QueryInterface(&node));
	Check(node->get_ownerDocument(&owner));
	CheckIf(!owner, E_INVALIDARG);
	Check(owner.QueryInterface(&container));
	CheckIf(container->MarkupOwner() != MarkupOwner(), E_INVALIDARG);
	CTritonTextContent& content = *container->m_srTextContent;
	Check(GetTritonMarkupElement(&content, element, index));
	CheckIf(index < 0, E_INVALIDARG);
	const TritonStyledElement& tag = content.GetElement(index);
	CheckIf(!WithinMarkup(content, tag.cbMarkupStart, tag.cbMarkupEnd), E_INVALIDARG);
	open.first = tag.cbMarkupStart;
	open.last = tag.cbInnerStart;
	open.markup = NULL;
	open.keepTag = false;
	close.first = tag.cbInnerEnd;
	close.last = tag.cbMarkupEnd;
	close.markup = NULL;
	close.keepTag = false;
	Check(edits.Append(open));
	if(close.first < close.last)
	{
		Check(edits.Append(close));
	}
	hr = container->ApplyMarkupEdits(edits);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::Remove (IMarkupPointer* first, IMarkupPointer* last)
{
	HRESULT hr;
	TStackRef<CTritonMarkupPointer> start;
	TStackRef<CTritonMarkupPointer> end;
	TritonBoundaryRange range;
	Check(CTritonMarkupPointer::Read(first, MarkupOwner(), true, &start));
	Check(CTritonMarkupPointer::Read(last, MarkupOwner(), true, &end));
	CheckIf(static_cast<CTritonDocument*>(start->m_document) != end->m_document, E_INVALIDARG);
	CTritonDocument& container = *start->m_document;
	CTritonTextContent& content = *container.m_srTextContent;
	ULONG left = start->m_position;
	ULONG right = end->m_position;
	CheckIf(!WithinMarkup(content, left, right), E_INVALIDARG);
	range.first = start->m_boundary;
	range.last = end->m_boundary;
	TritonBoundaryRange result;
	CheckIfIgnore(!content.Boundaries().Compare(range.first, range.last), S_OK);
	Check(container.ReplaceDomRange(range, NULL, false, result, false));
	if(S_OK == hr)
	{
		goto Cleanup;
	}
	UINT from = content.TextOffsetAtMarkup(left);
	UINT to = content.TextOffsetAtMarkup(right);
	hr = container.EditMarkup(left, right, MarkupScope(content, left), MarkupScope(content, right), NULL, false, from, to);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::InsertText (OLECHAR* text, LONG length, IMarkupPointer* target)
{
	HRESULT hr;
	TStackRef<CTritonMarkupPointer> pointer;
	CStackBSTR value;
	TritonBoundaryRange range;
	CheckIf(!text || length < -1, E_INVALIDARG);
	Check(CTritonMarkupPointer::Read(target, MarkupOwner(), true, &pointer));
	CTritonDocument& container = *pointer->m_document;
	CTritonTextContent& content = *container.m_srTextContent;
	ULONG position = pointer->m_position;
	CheckIf(!WithinMarkup(content, position, position), E_INVALIDARG);
	value.Attach(length < 0 ? SysAllocString(text) : SysAllocStringLen(text, length));
	CheckAlloc(value);
	CheckIfIgnore(!value.Length(), S_OK);
	range.first = pointer->m_boundary;
	range.last = pointer->m_boundary;
	TritonBoundaryRange result;
	Check(container.ReplaceDomRange(range, value, false, result, false));
	if(S_OK == hr)
	{
		goto Cleanup;
	}
	UINT first = content.TextOffsetAtMarkup(position);
	UINT last = first;
	sysint scope = MarkupScope(content, position);
	hr = container.EditMarkup(position, position, scope, scope, value, false, first, last);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::Copy (IMarkupPointer* first, IMarkupPointer* last, IMarkupPointer* target)
{
	return TransferMarkup(first, last, target, false);
}

IFACEMETHODIMP CTritonDocument::Move (IMarkupPointer* first, IMarkupPointer* last, IMarkupPointer* target)
{
	return TransferMarkup(first, last, target, true);
}

HRESULT CTritonDocument::TransferMarkup (IMarkupPointer* first, IMarkupPointer* last, IMarkupPointer* target, bool move)
{
	HRESULT hr;
	TStackRef<CTritonMarkupPointer> start;
	TStackRef<CTritonMarkupPointer> end;
	TStackRef<CTritonMarkupPointer> pointer;
	TStackRef<CTritonDocument> origin;
	TStackRef<CTritonDocument> destination;
	CStackBSTR fragment;
	TArray<TritonMarkupEdit> edits;
	Check(CTritonMarkupPointer::Read(first, MarkupOwner(), true, &start));
	Check(CTritonMarkupPointer::Read(last, MarkupOwner(), true, &end));
	Check(CTritonMarkupPointer::Read(target, MarkupOwner(), true, &pointer));
	origin.Set(start->m_document);
	destination.Set(pointer->m_document);
	CheckIf(static_cast<CTritonDocument*>(origin) != end->m_document, E_INVALIDARG);
	CTritonTextContent& content = *origin->m_srTextContent;
	ULONG left = start->m_position;
	ULONG right = end->m_position;
	ULONG position = pointer->m_position;
	bool same = static_cast<CTritonDocument*>(origin) == destination;
	if(move && same)
	{
		TritonBoundaryRange range = {start->m_boundary, end->m_boundary};
		Check(destination->MoveDomElementRange(range, pointer->m_boundary));
		if(S_OK == hr)
		{
			goto Cleanup;
		}
		Check(destination->MoveDomContents(range, pointer->m_boundary));
		if(S_OK == hr)
		{
			goto Cleanup;
		}
	}
	CheckIf(!WithinMarkup(content, left, right) || !WithinMarkup(*destination->m_srTextContent, position, position), E_INVALIDARG);
	CheckIfIgnore(left == right, S_OK);
	CheckIfIgnore(move && same && position >= left && position <= right, S_OK);
	Check(CopyMarkupSlice(content, left, right, &fragment));
	if(move && same)
	{
		CheckIf(MarkupScope(content, left) != MarkupScope(content, right), E_INVALIDARG);
		TritonMarkupEdit remove = {left, right, NULL, false};
		TritonMarkupEdit insert = {position, position, fragment, false};
		Check(edits.Append(position < left ? insert : remove));
		Check(edits.Append(position < left ? remove : insert));
		hr = destination->ApplyMarkupEdits(edits, NULL, position < left ? 1 : 0);
	}
	else
	{
		CTritonTextContent& output = *destination->m_srTextContent;
		sysint scope = MarkupScope(output, position);
		UINT begin = output.TextOffsetAtMarkup(position);
		UINT finish = begin;
		if(!move)
		{
			hr = destination->EditMarkup(position, position, scope, scope, fragment, true, begin, finish);
		}
		else
		{
			sysint firstScope = MarkupScope(content, left);
			sysint lastScope = MarkupScope(content, right);
			UINT from = content.TextOffsetAtMarkup(left);
			UINT to = content.TextOffsetAtMarkup(right);
			if(origin->m_srMarkupOwner)
			{
				TritonPeerMarkupEdit insert = {destination, position, position, scope, scope, fragment};
				hr = origin->EditMarkup(left, right, firstScope, lastScope, NULL, false, from, to, &insert);
			}
			else
			{
				Assert(NULL != static_cast<CTritonDocument*>(destination->m_srMarkupOwner));
				TritonPeerMarkupEdit remove = {origin, left, right, firstScope, lastScope, NULL};
				hr = destination->EditMarkup(position, position, scope, scope, fragment, true, begin, finish, &remove);
			}
		}
	}

Cleanup:
	return hr;
}

static HRESULT AbsolutifyMarkup (CTritonDocument& container, BSTR* result)
{
	HRESULT hr = S_OK;
	CMemoryStream markup;
	CStackBSTR base;
	Check(container.GetBaseUrl(&base));
	CheckIfIgnore(!base.Length(), S_FALSE);
	const CTritonTextContent& content = *container.GetTextContent();
	static const PCSTR names[] = {"href", "src", "action", "background", "poster", "cite"};
	static const PCWSTR wideNames[] = {L"href", L"src", L"action", L"background", L"poster", L"cite"};
	ULONG cursor = 0;
	for(sysint i = 0; i < content.ElementCount(); i++)
	{
		const TritonStyledElement& element = content.GetElement(i);
		const GumboVector& attributes = element.node->v.element.attributes;
		for(UINT j = 0; j < ARRAYSIZE(names); j++)
		{
			const GumboAttribute* attribute = gumbo_get_attribute(&attributes, names[j]);
			if(attribute && *attribute->value && !UrlIsA(attribute->value, URLIS_URL))
			{
				CStackBSTR relative;
				CStackBSTR name(SysAllocString(wideNames[j]));
				CStackBSTR combinedTag;
				WCHAR absolute[INTERNET_MAX_URL_LENGTH];
				DWORD capacity = ARRAYSIZE(absolute);
				CheckAlloc(name);
				Check(TritonUtf8ToBstr(attribute->value, TStrLenChecked(attribute->value), &relative));
				if(S_OK == UrlCombineW(base, relative, absolute, &capacity, 0))
				{
					CStackBSTR value(SysAllocStringLen(absolute, capacity));
					CheckAlloc(value);
					Check(GetTritonEditTag(content.DomArena()->serialization, element.node, name, value, false, &combinedTag));
					Check(WriteMarkupSlice(content, cursor, element.cbMarkupStart, markup));
					INT length = WideCharToMultiByte(CP_UTF8, 0, combinedTag, combinedTag.Length(), NULL, 0, NULL, NULL);
					CheckIfGetLastError(!length);
					PBYTE output;
					Check(markup.WriteAdvance(&output, length));
					CheckIfGetLastError(!WideCharToMultiByte(CP_UTF8, 0, combinedTag, combinedTag.Length(),
						reinterpret_cast<PSTR>(output), length, NULL, NULL));
					cursor = element.cbInnerStart;
					break;
				}
			}
		}
	}
	CheckIfIgnore(!cursor, S_FALSE);
	Check(WriteMarkupSlice(content, cursor, content.Markup().DataRemaining(), markup));
	hr = TritonUtf8ToBstr(reinterpret_cast<PCSTR>(markup.GetReadPtr()), markup.DataRemaining(), result);

Cleanup:
	return hr;
}

HRESULT CTritonDocument::ParseMarkup (BSTR html, DWORD flags, IMarkupContainer** result, IMarkupPointer* first, IMarkupPointer* last)
{
	HRESULT hr;
	TStackRef<CTritonDocument> container;
	TStackRef<CTritonMarkupPointer> start;
	TStackRef<CTritonMarkupPointer> end;
	CStackBSTR empty;
	CStackBSTR absolute;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(flags & ~PARSE_ABSOLUTIFYIE40URLS, E_INVALIDARG);
	CheckIf(first && first == last, E_INVALIDARG);
	if(first)
	{
		Check(CTritonMarkupPointer::Read(first, MarkupOwner(), false, &start));
	}
	if(last)
	{
		Check(CTritonMarkupPointer::Read(last, MarkupOwner(), false, &end));
	}
	if(!html)
	{
		empty.Attach(SysAllocStringLen(SLP(L"<!doctype html><body></body>")));
		CheckAlloc(empty);
		html = empty;
	}
	Check(Create(html, m_bstrUrl, m_fLegacyInput, &container, m_srTextContent->DomArena()->serialization, NULL, m_bstrBaseUrl));
	if(flags & PARSE_ABSOLUTIFYIE40URLS)
	{
		Check(AbsolutifyMarkup(*container, &absolute));
		if(absolute)
		{
			container.Release();
			Check(Create(absolute, m_bstrUrl, m_fLegacyInput, &container, m_srTextContent->DomArena()->serialization, NULL, m_bstrBaseUrl));
		}
	}
	container->m_srMarkupOwner.Set(MarkupOwner());
	sysint index = container->m_srTextContent->GetBodyIndex();
	const TritonStyledElement& body = container->m_srTextContent->GetElement(index);
	if(start)
	{
		start->Place(container, body.cbInnerStart, index, ELEM_ADJ_AfterBegin);
	}
	if(end)
	{
		end->Place(container, body.cbInnerEnd, index, ELEM_ADJ_BeforeEnd);
	}
	*result = static_cast<IMarkupContainer*>(container.Detach());
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::ParseString (OLECHAR* html, DWORD flags, IMarkupContainer** result, IMarkupPointer* first, IMarkupPointer* last)
{
	HRESULT hr;
	CStackBSTR source;
	CheckIf(!html, E_INVALIDARG);
	source.Attach(SysAllocString(html));
	CheckAlloc(source);
	hr = ParseMarkup(source, flags, result, first, last);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::ParseGlobal (HGLOBAL html, DWORD flags, IMarkupContainer** result, IMarkupPointer* first, IMarkupPointer* last)
{
	HRESULT hr;
	PCWSTR text = NULL;
	CStackBSTR source;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(!html, E_INVALIDARG);
	SIZE_T capacity = GlobalSize(html) / sizeof(WCHAR);
	CheckIf(!capacity, E_INVALIDARG);
	text = static_cast<PCWSTR>(GlobalLock(html));
	CheckIfGetLastError(!text);
	SIZE_T length = 0;
	while(length < capacity && length <= TRITON_MAX_INPUT_BYTES && text[length])
	{
		length++;
	}
	CheckIf(length == capacity || length > TRITON_MAX_INPUT_BYTES, E_INVALIDARG);
	source.Attach(SysAllocStringLen(text, static_cast<UINT>(length)));
	CheckAlloc(source);
	hr = ParseMarkup(source, flags, result, first, last);

Cleanup:
	if(text)
	{
		GlobalUnlock(html);
	}
	return hr;
}

IFACEMETHODIMP CTritonDocument::MovePointersToRange (IHTMLTxtRange* range, IMarkupPointer* first, IMarkupPointer* last)
{
	HRESULT hr;
	TStackRef<CTritonMarkupPointer> start;
	TStackRef<CTritonMarkupPointer> end;
	TritonBoundary left;
	TritonBoundary right;
	CheckIf(!range || !m_srSelection || (first && first == last), E_INVALIDARG);
	Check(m_srSelection->AccessBoundaries(range, left, right, false));
	if(first)
	{
		Check(CTritonMarkupPointer::Read(first, MarkupOwner(), false, &start));
	}
	if(last)
	{
		Check(CTritonMarkupPointer::Read(last, MarkupOwner(), false, &end));
	}
	ULONG from;
	ULONG to;
	CheckIf(!m_srTextContent->MarkupAtBoundary(left, from) || !m_srTextContent->MarkupAtBoundary(right, to), E_INVALIDARG);
	if(start)
	{
		start->Place(this, from);
		start->m_boundary = left;
		start->m_position = from;
	}
	if(end)
	{
		end->Place(this, to);
		end->m_boundary = right;
		end->m_position = to;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::MoveRangeToPointers (IMarkupPointer* first, IMarkupPointer* last, IHTMLTxtRange* range)
{
	HRESULT hr;
	TStackRef<CTritonMarkupPointer> start;
	TStackRef<CTritonMarkupPointer> end;
	CheckIf(!range, E_INVALIDARG);
	Check(CTritonMarkupPointer::Read(first, MarkupOwner(), true, &start));
	Check(CTritonMarkupPointer::Read(last, MarkupOwner(), true, &end));
	CheckIf(static_cast<CTritonDocument*>(start->m_document) != end->m_document, E_INVALIDARG);
	CTritonDocument& container = *start->m_document;
	CheckIf(container.m_srTextContent->Boundaries().Compare(start->m_boundary, end->m_boundary) > 0, E_INVALIDARG);
	hr = container.m_srSelection->AccessBoundaries(range, start->m_boundary, end->m_boundary, true);

Cleanup:
	return hr;
}
