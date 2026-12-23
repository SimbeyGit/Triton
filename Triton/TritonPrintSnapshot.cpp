#include <windows.h>
#include "Library\Core\StringCore.h"
#include "Gumbo/gumbo.h"
#include "TritonControl.h"
#include "TritonInput.h"

static const GumboVector* PrintChildren (const GumboNode* node)
{
	if(GUMBO_NODE_DOCUMENT == node->type)
	{
		return &node->v.document.children;
	}
	if(GUMBO_NODE_ELEMENT == node->type || GUMBO_NODE_TEMPLATE == node->type)
	{
		return &node->v.element.children;
	}
	return NULL;
}

// Work only on the deep, private print clone. Discard even the original
// opening token, which can contain a second copy of an authored default.
static void StripPrintSecrets (GumboNode* node)
{
	if(GUMBO_NODE_ELEMENT == node->type && GUMBO_TAG_INPUT == node->v.element.tag)
	{
		GumboElement& element = node->v.element;
		const GumboAttribute* type = gumbo_get_attribute(&element.attributes, "type");
		if(type && (!lstrcmpiA(type->value, "password") || !lstrcmpiA(type->value, "file")))
		{
			GumboAttribute* value = gumbo_get_attribute(&element.attributes, "value");
			if(value && value->value)
			{
				SecureZeroMemory(const_cast<PSTR>(value->value), TStrLenChecked(value->value));
			}
			if(element.original_tag.length)
			{
				SecureZeroMemory(const_cast<PSTR>(element.original_tag.data), element.original_tag.length);
				element.original_tag.length = 0;
			}
		}
	}
	const GumboVector* children = PrintChildren(node);
	if(children)
	{
		for(UINT i = 0; i < children->length; ++i)
		{
			StripPrintSecrets(static_cast<GumboNode*>(children->data[i]));
		}
	}
}

static HRESULT CaptureDisclosures (const GumboNode* source, const GumboNode* copy,
	const TritonDisclosureStates& view, TritonDisclosureStates& captured)
{
	HRESULT hr = S_OK;
	bool open;
	if(IsTritonDetails(source) && S_OK == view.Find(reinterpret_cast<ULONG_PTR>(source), &open))
	{
		Check(captured.Add(reinterpret_cast<ULONG_PTR>(copy), open));
	}
	const GumboVector* children = PrintChildren(source);
	if(children)
	{
		const GumboVector* cloned = PrintChildren(copy);
		CheckIf(!cloned || children->length != cloned->length, E_UNEXPECTED);
		for(UINT i = 0; i < children->length; ++i)
		{
			Check(CaptureDisclosures(static_cast<const GumboNode*>(children->data[i]),
				static_cast<const GumboNode*>(cloned->data[i]), view, captured));
		}
	}

Cleanup:
	return hr;
}

// Keep the cloned tree intact so the cascade still sees siblings, ancestors and
// unselected stylesheets. Select only the corresponding source tokens for flow.
static HRESULT CaptureSelection (const CTritonBoundaryIndex& index, const TritonBoundaryRange& range,
	const GumboNode* source, const GumboNode* copy, CTritonDomArena& arena, TritonPrintSelection& selection)
{
	HRESULT hr = S_OK;
	CStackBSTR decoded;
	CStackBSTR sliced;
	sysint position = index.Find(source);
	if(position >= 0)
	{
		const TritonBoundaryNode& node = index.Entry(position);
		if(node.parent >= 0)
		{
			TritonBoundary before = index.Adjacent(position, ELEM_ADJ_BeforeBegin);
			TritonBoundary after = index.Adjacent(position, ELEM_ADJ_AfterEnd);
			if(index.Compare(range.first, after) >= 0 || index.Compare(range.last, before) <= 0)
			{
				goto Cleanup;
			}
		}
		if(node.element >= 0)
		{
			selection.elements[node.element] = 1;
		}
		if(GUMBO_NODE_TEXT == source->type || GUMBO_NODE_WHITESPACE == source->type)
		{
			UINT first = range.first.node == node.id ? range.first.offset : 0;
			UINT last = range.last.node == node.id ? range.last.offset : node.textLength;
			if(first < last)
			{
				PCSTR text = copy->v.text.text;
				if(first || last != node.textLength)
				{
					Check(TritonUtf8ToBstr(text, TStrLenChecked(text), &decoded));
					CheckIf(last > SysStringLen(decoded), E_UNEXPECTED);
					sliced.Attach(SysAllocStringLen(static_cast<BSTR>(decoded) + first, last - first));
					CheckAlloc(sliced);
					Check(arena.CopyUtf8(sliced, &text));
				}
				Check(selection.text.Add(reinterpret_cast<ULONG_PTR>(copy), text));
			}
		}
	}
	if(const GumboVector* children = PrintChildren(source))
	{
		const GumboVector* next = PrintChildren(copy);
		CheckIf(!next || next->length != children->length, E_UNEXPECTED);
		for(UINT i = 0; i < children->length; i++)
		{
			Check(CaptureSelection(index, range, static_cast<const GumboNode*>(children->data[i]),
				static_cast<const GumboNode*>(next->data[i]), arena, selection));
		}
	}

Cleanup:
	return hr;
}

CTritonPrintSnapshot::CTritonPrintSnapshot () :
	m_tree(NULL),
	m_revision(0),
	m_mailCount(0),
	m_quirks(false),
	m_selection(false),
	m_live(false)
{
	ZeroMemory(&m_anchor, sizeof(m_anchor));
	ZeroMemory(&m_focus, sizeof(m_focus));
}

CTritonPrintSnapshot::~CTritonPrintSnapshot ()
{
	for(sysint i = 0; i < m_frames.Length(); i++)
	{
		m_frames[i].child->Release();
	}
}

HRESULT CTritonPrintSnapshot::VirtualQueryInterface (REFIID, PVOID* result)
{
	*result = NULL;
	return E_NOINTERFACE;
}

const CTritonPrintDecorations& CTritonPrintSnapshot::Decorations () const
{
	return m_decorations;
}

static HRESULT CaptureMailNodes (const GumboNode* node, TritonPrintSelection* selection, sysint& count)
{
	HRESULT hr = S_OK;
	const GumboVector* children = PrintChildren(node);
	if(children)
	{
		count++;
		for(UINT i = 0; i < children->length; i++)
		{
			Check(CaptureMailNodes(static_cast<const GumboNode*>(children->data[i]), selection, count));
		}
	}
	else if(selection && (GUMBO_NODE_TEXT == node->type || GUMBO_NODE_WHITESPACE == node->type))
	{
		Check(selection->text.Add(reinterpret_cast<ULONG_PTR>(node), node->v.text.text));
	}

Cleanup:
	return hr;
}

HRESULT CTritonPrintSnapshot::CaptureMailHeader (IStream* stream)
{
	HRESULT hr = S_OK;
	LARGE_INTEGER zero = {0}, original = {0};
	ULARGE_INTEGER position;
	bool restore = false;
	CStackBSTR text;
	CMemoryStream bytes;
	TArray<GumboNode*> nodes;
	STATSTG stats;
	GumboNode* body = NULL;
	const GumboVector& html = m_tree->root->v.element.children;
	CheckIfIgnore(!stream, S_OK);
	Check(stream->Seek(zero, STREAM_SEEK_CUR, &position));
	restore = true;
	original.QuadPart = position.QuadPart;
	Check(stream->Seek(zero, STREAM_SEEK_SET, NULL));
	Check(stream->Stat(&stats, STATFLAG_NONAME));
	CheckIf(stats.cbSize.QuadPart > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
	ULONG size = stats.cbSize.LowPart;
	if(size)
	{
		PBYTE buffer;
		Check(bytes.WriteAdvance(&buffer, size));
		for(ULONG offset = 0; offset < size;)
		{
			ULONG read = 0;
			Check(stream->Read(buffer + offset, size - offset, &read));
			CheckIf(!read || read > size - offset, STG_E_READFAULT);
			offset += read;
		}
		Check(DecodeTritonText(buffer, size, NULL, &text, SniffTritonHtmlCodePage));
	}
	CheckIfIgnore(!SysStringLen(text), S_OK);
	for(UINT i = 0; i < html.length; i++)
	{
		GumboNode* child = static_cast<GumboNode*>(html.data[i]);
		if(GUMBO_NODE_ELEMENT == child->type && GUMBO_TAG_BODY == child->v.element.tag)
		{
			body = child;
			break;
		}
	}
	CheckIf(!body, E_UNEXPECTED);
	Check(ParseTritonDomChildren(m_arena, text, true, body, nodes));
	for(sysint i = 0; i < nodes.Length(); i++)
	{
		Check(CaptureMailNodes(nodes[i], m_selection ? &m_selected : NULL, m_mailCount));
	}
	if(m_selection)
	{
		TStackRef<CTritonTextContent> content;
		Check(CTritonTextContent::Create(m_tree->root, &content));
		sysint start = content->GetBodyIndex() + 1;
		sysint length = m_selected.elements.Length();
		CheckIf(start <= 0 || start > length, E_UNEXPECTED);
		Check(m_selected.elements.Resize(length + m_mailCount));
		if(m_mailCount && length > start)
		{
			MoveMemory(&m_selected.elements[start + m_mailCount], &m_selected.elements[start], length - start);
		}
		if(m_mailCount)
		{
			FillMemory(&m_selected.elements[start], m_mailCount, 1);
		}
		m_selected.elements[start - 1] = 1;
	}
	if(nodes.Length())
	{
		GumboVector& previous = body->v.element.children;
		UINT added = static_cast<UINT>(nodes.Length());
		UINT total = previous.length + added;
		void** data = static_cast<void**>(m_arena->Allocate(sizeof(void*) * total));
		CheckAlloc(data);
		for(UINT i = 0; i < total; i++)
		{
			GumboNode* child = i < added ? nodes[i] : static_cast<GumboNode*>(previous.data[i - added]);
			data[i] = child;
			child->parent = body;
			child->index_within_parent = i;
		}
		m_arena->Free(previous.data);
		previous.data = data;
		previous.length = previous.capacity = total;
	}
	CheckIf(m_arena->BytesUsed() > TritonPrintSnapshotBytes, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));

Cleanup:
	if(restore)
	{
		HRESULT restored = stream->Seek(original, STREAM_SEEK_SET, NULL);
		if(SUCCEEDED(hr))
		{
			hr = restored;
		}
	}
	return hr;
}

HRESULT CTritonDocument::CapturePrintSnapshot (BOOL selectionOnly, CTritonPrintSnapshot** result)
{
	return CaptureRepresentation(selectionOnly, false, result);
}

HRESULT CTritonDocument::CaptureRepresentation (BOOL selectionOnly, bool live, CTritonPrintSnapshot** result)
{
	HRESULT hr;
	SIZE_T allowance = TritonPrintSnapshotBytes;
	UINT frames = 0;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	if(!live && m_authoredRoot)
	{
		// The current contract selects authored structure. Live structural
		// ranges have no reliable correspondence in that representation.
		TStackRef<CTritonDocument> authored;
		CheckIfIgnore(selectionOnly, E_INVALIDARG);
		Check(Create(m_bstrSource, m_bstrUrl, m_fLegacyInput, &authored, m_srTextContent->DomArena()->serialization,
			m_srTextContent->Resources(), m_bstrFallbackBase, m_viewWidth, m_viewHeight));
		Check(authored->CapturePrintTree(false, false, 0, frames, allowance, result));
		(*result)->m_revision = m_nRevision;
	}
	else
	{
		hr = CapturePrintTree(!!selectionOnly, live, 0, frames, allowance, result);
	}

Cleanup:
	return hr;
}

HRESULT CTritonDocument::CapturePrintTree (bool selectionOnly, bool live, UINT depth, UINT& frames, SIZE_T& allowance,
	CTritonPrintSnapshot** result) const
{
	HRESULT hr;
	TStackRef<CTritonPrintSnapshot> snapshot;
	TArray<sysint> mapping;
	CheckIf(!m_srTextContent || !m_srTextContent->DomTree(), E_UNEXPECTED);
	CheckIfIgnore(live && (InScript() || (m_srDomOwner && m_srDomOwner->guard)), OLECMDERR_E_DISABLED);
	const CTritonTextContent& source = *m_srTextContent;
	CheckIf(!source.ElementCount(), E_UNEXPECTED);
	CheckIf(selectionOnly && (!m_srSelection || !m_srSelection->HasRange()), E_INVALIDARG);
	CheckIf(source.DomArena()->BytesUsed() > allowance, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
	snapshot.Attach(__new CTritonPrintSnapshot);
	CheckAlloc(snapshot);
	snapshot->m_revision = m_nRevision;
	snapshot->m_quirks = m_fQuirksMode;
	snapshot->m_selection = selectionOnly;
	snapshot->m_live = live;
	if(m_srSelection && (!live || selectionOnly))
	{
		snapshot->m_anchor = m_srSelection->AnchorBoundary();
		snapshot->m_focus = m_srSelection->FocusBoundary();
	}
	PCWSTR base = m_bstrBaseUrl ? static_cast<BSTR>(m_bstrBaseUrl) : static_cast<BSTR>(m_bstrUrl);
	snapshot->m_base.Attach(SysAllocString(base ? base : L"about:blank"));
	CheckAlloc(snapshot->m_base);
	Check(CloneTritonDomTree(source.DomTree(), &snapshot->m_arena, &snapshot->m_tree));
	if(live)
	{
		StripPrintSecrets(snapshot->m_tree->document);
	}
	snapshot->m_arena->serialization = source.DomArena()->serialization;
	if(m_disclosureView.Length())
	{
		Check(CaptureDisclosures(source.DomTree()->root, snapshot->m_tree->root, m_disclosureView, snapshot->m_disclosures));
	}
	if(selectionOnly)
	{
		TritonBoundaryRange range;
		m_srSelection->OrderedBoundaries(range.first, range.last);
		const CTritonBoundaryIndex& index = source.Boundaries();
		CheckIf(!index.IsValid(range.first) || !index.IsValid(range.last), E_INVALIDARG);
		Check(snapshot->m_selected.elements.Resize(source.ElementCount()));
		ZeroMemory(&snapshot->m_selected.elements[0], source.ElementCount());
		Check(CaptureSelection(index, range, source.DomTree()->document, snapshot->m_tree->document,
			*snapshot->m_arena, snapshot->m_selected));
		if(!live && m_dialogView.Length())
		{
			Check(snapshot->m_selected.selectedDialogs.Resize(source.ElementCount()));
			for(sysint i = 0; i < source.ElementCount(); i++)
			{
				snapshot->m_selected.selectedDialogs[i] = snapshot->m_selected.elements[i] &&
					source.GetElement(i).rendered && source.GetElement(i).dialogMode != 0;
			}
		}
	}
	SIZE_T cost = snapshot->m_arena->BytesUsed();
	CheckIf(cost > allowance, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
	allowance -= cost;
	if(source.Resources())
	{
		Check(source.Resources()->CaptureForPrint(allowance, &snapshot->m_resources));
	}
	// The screen projection holds only detached form values and stable element ordinals.
	if(source.Forms() || source.FrameCount())
	{
		Check(CTritonTextContent::Create(snapshot->m_tree->root, &snapshot->m_formState, m_fQuirksMode,
			CssScreen, NULL, snapshot->m_base, m_viewWidth, m_viewHeight));
		CheckIf(source.ElementCount() != snapshot->m_formState->ElementCount(), E_UNEXPECTED);
		if(source.Forms())
		{
			Check(mapping.Resize(source.ElementCount()));
			for(sysint i = 0; i < mapping.Length(); i++)
			{
				mapping[i] = i;
				const TritonStyledElement& element = source.GetElement(i);
				if(element.iField >= 0 && element.iOption < 0)
				{
					SIZE_T size = SysStringByteLen(source.Forms()->Control(element.iField).value);
					CheckIf(size > allowance, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
					allowance -= size;
				}
			}
			Check(source.CopyLiveFormState(*snapshot->m_formState, mapping, true));
		}
	}
	if(depth < TritonMaxInlineDepth)
	{
		for(sysint i = 0; i < source.FrameCount(); i++)
		{
			const TritonInlineFrame& frame = source.Frame(i);
			if(selectionOnly && !snapshot->m_selected.elements[frame.element])
			{
				continue;
			}
			CTritonControl* control = frame.control;
			if(control && !control->m_fFrameStaged && READYSTATE_COMPLETE == control->m_eDocumentState && control->m_srDocument)
			{
				TStackRef<CTritonPrintSnapshot> child;
				TritonCapturedFrame captured = {snapshot->m_formState->GetElement(frame.element).node};
				CheckIf(frames >= TritonMaxInlineFrames, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
				frames++;
				Check(control->m_srDocument->CapturePrintTree(false, live, depth + 1, frames, allowance, &child));
				captured.child = child;
				control->m_renderer.ReadScroll(captured.scrollX, captured.scrollY);
				Check(snapshot->m_frames.Append(captured));
				child.Detach();
			}
		}
	}
	*result = snapshot.Detach();
	hr = S_OK;

Cleanup:
	return hr;
}
