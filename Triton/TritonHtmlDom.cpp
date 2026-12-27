#include <windows.h>
#include <oleauto.h>
#include <limits.h>
#include <wchar.h>
#include <mshtmdid.h>
#include <shlwapi.h>
#include "Library\Core\CoreDefs.h"
#include "Library\ActiveX\DLLServer.h"
#include "Library\Core\MemoryStream.h"
#include "Library\Util\TextHelpers.h"
#include "Library\Util\Formatting.h"
#include "Gumbo/gumbo.h"
#include "TritonHtmlDom.h"
#include "TritonFormInterfaces.h"
#include "TritonEditingResources.h"
#include "TritonTextContent.h"
#include "TritonDocument.h"
#include "TritonAutomation.h"

HRESULT CTritonDomArena::CopyUtf8 (BSTR value, PCSTR* utf8)
{
	HRESULT hr;
	UINT length = SysStringLen(value);
	PSTR text = NULL;
	CheckIf(length > TRITON_MAX_INPUT_BYTES, E_INVALIDARG);
	INT size = length ? WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, length, NULL, 0, NULL, NULL) : 0;
	CheckIfGetLastError(length && !size);
	text = static_cast<PSTR>(Allocate(size + 1));
	CheckAlloc(text);
	if(length)
	{
		CheckIfGetLastError(!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, length, text, size, NULL, NULL));
		CheckIf(memchr(text, 0, size) != NULL, E_INVALIDARG);
	}
	*utf8 = text;
	text = NULL;
	hr = S_OK;

Cleanup:
	Free(text);
	return hr;
}

UINT CTritonDomArena::NextTextPosition ()
{
	return m_nextText++;
}

VOID CTritonTextContent::SetDomTree (CTritonDomArena* arena, GumboOutput* tree)
{
	m_srDomArena.Set(arena);
	m_pDomTree = tree;
	if(tree)
	{
		arena->SetRoot(tree->document, tree);
	}
}

static HRESULT AppendMarkup (CMemoryStream& stm, PCSTR pcszText, ULONG cb)
{
	ULONG cbWritten;
	return cb ? stm.Write(pcszText, cb, &cbWritten) : S_OK;
}

static HRESULT AppendMarkup (CMemoryStream& stm, PCSTR pcszText)
{
	return AppendMarkup(stm, pcszText, TStrLenChecked(pcszText));
}

static HRESULT AppendEscapedMarkup (CMemoryStream& stm, PCSTR pcszText, PCSTR end, CHAR quote)
{
	HRESULT hr;
	PCSTR pcszStart = pcszText;
	for(PCSTR pcsz = pcszText; pcsz < end; pcsz++)
	{
		PCSTR pcszEscape = NULL;
		switch(*pcsz)
		{
		case '&':
			pcszEscape = "&amp;";
			break;
		case '<':
			pcszEscape = "&lt;";
			break;
		case '>':
			pcszEscape = "&gt;";
			break;
		case '"':
			if(quote)
			{
				pcszEscape = "&quot;";
			}
			break;
		case '\'':
			if('\'' == quote)
			{
				pcszEscape = "&#39;";
			}
			break;
		}
		if(pcszEscape)
		{
			Check(AppendMarkup(stm, pcszStart, static_cast<ULONG>(pcsz - pcszStart)));
			Check(AppendMarkup(stm, pcszEscape));
			pcszStart = pcsz + 1;
		}
	}
	hr = AppendMarkup(stm, pcszStart, static_cast<ULONG>(end - pcszStart));

Cleanup:
	return hr;
}

static HRESULT AppendEscapedMarkup (CMemoryStream& stm, PCSTR text, bool attribute)
{
	return AppendEscapedMarkup(stm, text, text + TStrLenChecked(text), attribute ? '"' : 0);
}

// Only the site's chosen resource addresses receive double quotes.
static HRESULT AppendResourceCss (CMemoryStream& markup, PCSTR css, bool attribute, const TritonSerializationPrefix& prefix)
{
	HRESULT hr;
	CHAR url[2048];
	PCSTR end = css + TStrLenChecked(css);
	PCSTR token;
	PCSTR cursor = css;

	CheckIfIgnore(!prefix.length || !FindTritonCssResourceUrl(cursor, end, token, url, ARRAYSIZE(url),
		prefix.bytes, prefix.length), S_FALSE);
	if(attribute)
	{
		Check(AppendMarkup(markup, "='"));
	}
	do
	{
		Check(attribute ? AppendEscapedMarkup(markup, css, token, '\'') : AppendMarkup(markup, css, static_cast<ULONG>(token - css)));
		Check(AppendMarkup(markup, "url(\""));
		Check(AppendMarkup(markup, url));
		Check(AppendMarkup(markup, "\")"));
		css = cursor;
	} while(FindTritonCssResourceUrl(cursor, end, token, url, ARRAYSIZE(url), prefix.bytes, prefix.length));
	Check(attribute ? AppendEscapedMarkup(markup, css, end, '\'') : AppendMarkup(markup, css, static_cast<ULONG>(end - css)));
	if(attribute)
	{
		Check(AppendMarkup(markup, "'"));
	}

Cleanup:
	return hr;
}

static bool IsElement (const GumboNode* pNode)
{
	return GUMBO_NODE_ELEMENT == pNode->type || GUMBO_NODE_TEMPLATE == pNode->type;
}

#include "TritonDomStorage.inl"

static bool IsVoidElement (const GumboElement& element)
{
	if(GUMBO_NAMESPACE_HTML != element.tag_namespace)
	{
		return false;
	}
	switch(element.tag)
	{
	case GUMBO_TAG_AREA:
	case GUMBO_TAG_BASE:
	case GUMBO_TAG_BR:
	case GUMBO_TAG_COL:
	case GUMBO_TAG_EMBED:
	case GUMBO_TAG_FRAME:
	case GUMBO_TAG_HR:
	case GUMBO_TAG_IMG:
	case GUMBO_TAG_INPUT:
	case GUMBO_TAG_LINK:
	case GUMBO_TAG_META:
	case GUMBO_TAG_PARAM:
	case GUMBO_TAG_SOURCE:
	case GUMBO_TAG_TRACK:
	case GUMBO_TAG_WBR:
		return true;
	}
	return false;
}

bool IsTritonVoidNode (const GumboNode* node)
{
	return IsElement(node) && IsVoidElement(node->v.element);
}

bool IsTritonRawTextTag (INT tag)
{
	switch(tag)
	{
	case GUMBO_TAG_SCRIPT:
	case GUMBO_TAG_STYLE:
	case GUMBO_TAG_XMP:
	case GUMBO_TAG_IFRAME:
	case GUMBO_TAG_NOEMBED:
	case GUMBO_TAG_NOFRAMES:
	case GUMBO_TAG_PLAINTEXT:
		return true;
	}
	return false;
}

bool TritonTagStripsInitialLf (INT tag)
{
	return GUMBO_TAG_PRE == tag || GUMBO_TAG_LISTING == tag || GUMBO_TAG_TEXTAREA == tag;
}

static HRESULT AppendElementTag (CMemoryStream& stm, const GumboElement& element, const TritonSerializationPrefix& prefix, bool fClosing,
	bool effectiveOpen = false, PCSTR open = NULL)
{
	HRESULT hr;
	GumboStringPiece name = element.original_tag;
	if(GUMBO_TAG_UNKNOWN == element.tag)
	{
		gumbo_tag_from_original_text(&name);
	}
	else
	{
		name.data = gumbo_normalized_tagname(element.tag);
		name.length = TStrLenChecked(name.data);
	}
	Check(AppendMarkup(stm, fClosing ? "</" : "<"));
	Check(AppendMarkup(stm, name.data, static_cast<ULONG>(name.length)));
	if(!fClosing)
	{
		for(UINT i = 0; i < element.attributes.length; i++)
		{
			const GumboAttribute* pAttr = static_cast<const GumboAttribute*>(element.attributes.data[i]);
			PCSTR value = pAttr->value;
			if(effectiveOpen && GUMBO_ATTR_NAMESPACE_NONE == pAttr->attr_namespace && 0 == lstrcmpA(pAttr->name, "open"))
			{
				if(!open)
				{
					continue;
				}
				value = open;
				open = NULL;
			}
			Check(AppendMarkup(stm, " "));
			switch(pAttr->attr_namespace)
			{
			case GUMBO_ATTR_NAMESPACE_XLINK:
				Check(AppendMarkup(stm, "xlink:"));
				break;
			case GUMBO_ATTR_NAMESPACE_XML:
				Check(AppendMarkup(stm, "xml:"));
				break;
			case GUMBO_ATTR_NAMESPACE_XMLNS:
				if(0 != lstrcmpA(pAttr->name, "xmlns"))
				{
					Check(AppendMarkup(stm, "xmlns:"));
				}
				break;
			}
			Check(AppendMarkup(stm, pAttr->name));
			if(GUMBO_ATTR_NAMESPACE_NONE == pAttr->attr_namespace && 0 == lstrcmpA(pAttr->name, "style"))
			{
				Check(AppendResourceCss(stm, pAttr->value, true, prefix));
				if(S_OK == hr)
				{
					continue;
				}
			}
			Check(AppendMarkup(stm, "=\""));
			Check(AppendEscapedMarkup(stm, value, true));
			Check(AppendMarkup(stm, "\""));
		}
		if(effectiveOpen && open)
		{
			Check(AppendMarkup(stm, " open=\""));
			Check(AppendEscapedMarkup(stm, open, true));
			Check(AppendMarkup(stm, "\""));
		}
	}
	hr = AppendMarkup(stm, ">");

Cleanup:
	return hr;
}

HRESULT GetTritonEditTag (const TritonSerializationPrefix& prefix, const GumboNode* node, BSTR attribute, BSTR value, bool omitId, BSTR* markup)
{
	HRESULT hr;
	GumboElement element = node->v.element;
	GumboAttribute changed;
	TArray<void*> attributes;
	CMemoryStream stream;
	PSTR utf8 = NULL;
	CHAR name[24];
	const GumboVector& authored = node->v.element.attributes;
	ZeroMemory(&changed, sizeof(changed));
	if(attribute)
	{
		CheckIfGetLastError(!WideCharToMultiByte(CP_UTF8, 0, attribute, -1, name, ARRAYSIZE(name), NULL, NULL));
		INT length = WideCharToMultiByte(CP_UTF8, 0, value ? value : L"", -1, NULL, 0, NULL, NULL);
		CheckIfGetLastError(!length);
		utf8 = __new CHAR[length];
		CheckAlloc(utf8);
		CheckIfGetLastError(!WideCharToMultiByte(CP_UTF8, 0, value ? value : L"", -1, utf8, length, NULL, NULL));
		changed.name = name;
		changed.value = utf8;
	}
	for(UINT i = 0; i < authored.length; i++)
	{
		GumboAttribute* original = static_cast<GumboAttribute*>(authored.data[i]);
		if((omitId && 0 == lstrcmpiA(original->name, "id")) || (attribute && 0 == lstrcmpiA(original->name, name)))
		{
			continue;
		}
		Check(attributes.Append(original));
	}
	if(attribute)
	{
		Check(attributes.Append(&changed));
	}
	element.attributes.data = attributes.Length() ? &attributes[0] : NULL;
	element.attributes.length = attributes.Length();
	Check(AppendElementTag(stream, element, prefix, false));
	hr = TritonUtf8ToBstr(reinterpret_cast<PCSTR>(stream.GetReadPtr()), stream.DataRemaining(), markup);

Cleanup:
	SafeDeleteArray(utf8);
	return hr;
}

static HRESULT AppendTransferImageTag (CMemoryStream& markup, const GumboNode* node, BSTR url, const TritonSerializationPrefix& prefix)
{
	HRESULT hr;
	CStackBSTR src(SLP(L"src"));
	CStackBSTR tag;
	PBYTE bytes;
	CheckAlloc(src);
	Check(GetTritonEditTag(prefix, node, src, url, false, &tag));
	INT count = WideCharToMultiByte(CP_UTF8, 0, tag, tag.Length(), NULL, 0, NULL, NULL);
	CheckIfGetLastError(!count);
	Check(markup.WriteAdvance(&bytes, count));
	CheckIfGetLastError(!WideCharToMultiByte(CP_UTF8, 0, tag, tag.Length(), reinterpret_cast<PSTR>(bytes), count, NULL, NULL));

Cleanup:
	return hr;
}

static bool EffectiveOpen (const CTritonDocument* live, const GumboNode* node, PCSTR& value)
{
	if(live && IsTritonDialog(node))
	{
		value = live->EffectiveDialogOpen(node);
		return true;
	}
	if(live && IsTritonDetails(node))
	{
		value = live->EffectiveDisclosureOpen(node);
		return true;
	}
	return false;
}

static HRESULT SerializeNode (const GumboNode* pNode, CTritonTextContent* pContent, CMemoryStream& stm, sysint& iNext,
	const TritonSerializationPrefix& prefix,
	CTritonDocument* transfer = NULL, CTritonBoundaryIndex* boundaries = NULL, sysint parent = -1,
	const CTritonDocument* live = NULL)
{
	HRESULT hr;
	sysint boundary = -1;
	ULONG start = stm.DataRemaining();
	ULONG innerStart = start;
	ULONG innerEnd = start;
	bool raw = false;
	if(boundaries)
	{
		CheckIf(pContent && pContent->DomArena() && !pContent->DomArena()->Permitted(), E_ABORT);
		Check(boundaries->Enter(pNode, parent, IsElement(pNode) ? iNext : -1, start, boundary));
	}
	if(IsElement(pNode))
	{
		const GumboElement& element = pNode->v.element;
		if(transfer && GUMBO_NAMESPACE_HTML == element.tag_namespace && GUMBO_TAG_IMG == element.tag)
		{
			const GumboAttribute* src = gumbo_get_attribute(&element.attributes, "src");
			if(src)
			{
				CStackBSTR local;
				Check(transfer->LocalizeTransferImage(src->value, &local));
				if(local)
				{
					hr = AppendTransferImageTag(stm, pNode, local, prefix);
					goto Cleanup;
				}
			}
		}
		sysint iElement = iNext++;
		PCSTR open = NULL;
		const bool effective = EffectiveOpen(live, pNode, open);
		Check(AppendElementTag(stm, element, prefix, false, effective, open));
		innerStart = stm.DataRemaining();
		innerEnd = innerStart;
		if(!IsVoidElement(element))
		{
			if(GUMBO_NAMESPACE_HTML == element.tag_namespace && TritonTagStripsInitialLf(element.tag) && element.children.length)
			{
				const GumboNode* first = static_cast<const GumboNode*>(element.children.data[0]);
				if((GUMBO_NODE_TEXT == first->type || GUMBO_NODE_WHITESPACE == first->type) && '\n' == *first->v.text.text)
				{
					Check(AppendMarkup(stm, "\n", 1));
				}
			}
			for(UINT i = 0; i < element.children.length; i++)
			{
				Check(SerializeNode(static_cast<const GumboNode*>(element.children.data[i]), pContent, stm, iNext, prefix, transfer,
					boundaries, boundary, live));
			}
			innerEnd = stm.DataRemaining();
			Check(AppendElementTag(stm, element, prefix, true));
		}
		if(pContent)
		{
			pContent->SetElementMarkup(iElement, start, innerStart, innerEnd, stm.DataRemaining());
		}
	}
	else if(GUMBO_NODE_COMMENT == pNode->type)
	{
		Check(AppendMarkup(stm, "<!--"));
		Check(AppendMarkup(stm, pNode->v.text.text));
		Check(AppendMarkup(stm, "-->"));
		innerEnd = stm.DataRemaining();
	}
	else
	{
		const GumboNode* container = pNode->parent;
		raw = container && IsElement(container) && GUMBO_NAMESPACE_HTML == container->v.element.tag_namespace &&
			IsTritonRawTextTag(container->v.element.tag);
		if(raw && GUMBO_TAG_STYLE == container->v.element.tag)
		{
			Check(AppendResourceCss(stm, pNode->v.text.text, false, prefix));
		}
		else
		{
			hr = S_FALSE;
		}
		if(S_FALSE == hr)
		{
			Check(raw ? AppendMarkup(stm, pNode->v.text.text) : AppendEscapedMarkup(stm, pNode->v.text.text, false));
		}
		if(pContent)
		{
			Check(pContent->AddTextMarkup(const_cast<GumboNode*>(pNode), start, stm.DataRemaining(), raw));
		}
		innerEnd = stm.DataRemaining();
	}
	if(boundaries)
	{
		boundaries->Leave(boundary, innerStart, innerEnd, stm.DataRemaining(), stm.GetReadPtr(), raw);
	}
	hr = S_OK;

Cleanup:
	return hr;
}

HRESULT SerializeTritonLiveElement (const GumboNode* node, const CTritonDocument& document, CMemoryStream& markup)
{
	sysint next = 0;
	return SerializeNode(node, NULL, markup, next, document.GetTextContent()->DomArena()->serialization, NULL, NULL, -1, &document);
}

HRESULT SerializeTritonFragment (const GumboNode* root, CMemoryStream& markup, const TritonSerializationPrefix& prefix,
	CTritonDocument* transfer, const CTritonDocument* live)
{
	HRESULT hr = S_OK;
	sysint unused = 0;
	const GumboVector& children = root->v.element.children;
	for(UINT i = 0; i < children.length; i++)
	{
		const GumboNode* node = static_cast<const GumboNode*>(children.data[i]);
		Check(SerializeNode(node, NULL, markup, unused, prefix, transfer, NULL, -1, live));
	}

Cleanup:
	return hr;
}

HRESULT AppendTritonTextMarkup (CMemoryStream& markup, BSTR text, bool fBreaks)
{
	HRESULT hr = S_OK;
	CMemoryStream utf8;
	PSTR bytes;
	UINT length = SysStringLen(text);
	if(length)
	{
		INT cb = WideCharToMultiByte(CP_UTF8, 0, text, length, NULL, 0, NULL, NULL);
		CheckIfGetLastError(!cb);
		Check(utf8.WriteAdvance(reinterpret_cast<PBYTE*>(&bytes), cb + 1));
		CheckIfGetLastError(!WideCharToMultiByte(CP_UTF8, 0, text, length, bytes, cb, NULL, NULL));
		bytes[cb] = '\0';
		PCSTR start = bytes;
		for(INT i = 0; i < cb; i++)
		{
			if(!bytes[i] || '\r' == bytes[i] || '\n' == bytes[i])
			{
				CHAR marker = bytes[i];
				bytes[i] = '\0';
				Check(AppendEscapedMarkup(markup, start, false));
				Check(AppendMarkup(markup, marker ? (fBreaks ? "<br>" : "\n") : "&#xfffd;"));
				if('\r' == marker && '\n' == bytes[i + 1])
				{
					i++;
				}
				start = bytes + i + 1;
			}
		}
		hr = AppendEscapedMarkup(markup, start, false);
	}

Cleanup:
	return hr;
}

HRESULT GetTritonRangeMarkup (const CTritonTextContent& content, const TritonBoundary& start, const TritonBoundary& end,
	BSTR* html, bool portable)
{
	HRESULT hr;
	CMemoryStream fragment;
	TArray<sysint> opening;
	sysint startElement;
	sysint endElement;
	ULONG written;
	CheckIf(!html, E_POINTER);
	*html = NULL;
	ULONG first;
	ULONG last;
	CheckIf(!content.MarkupAtBoundary(start, first) || !content.MarkupAtBoundary(end, last) || last < first, E_INVALIDARG);
	if(first == last)
	{
		*html = SysAllocStringLen(NULL, 0);
		CheckAlloc(*html);
		hr = S_OK;
		goto Cleanup;
	}
	startElement = content.BoundaryElement(start);
	endElement = content.BoundaryElement(end);
	const BYTE* bytes = content.Markup().GetReadPtr();
	sysint context = startElement;
	while(endElement < context || endElement >= content.GetElement(context).iAfter)
	{
		context = content.GetElement(context).iParent;
	}
	while(content.GetElement(context).iParent >= 0 && GUMBO_TAG_BODY != content.GetElement(context).tag &&
		CssInline == content.GetElement(context).style.display)
	{
		context = content.GetElement(context).iParent;
	}
	for(sysint i = startElement; i != context; i = content.GetElement(i).iParent)
	{
		Check(opening.Append(i));
	}
	for(sysint i = opening.Length(); i > 0; i--)
	{
		const TritonStyledElement& element = content.GetElement(opening[i - 1]);
		Check(fragment.Write(bytes + element.cbMarkupStart, element.cbInnerStart - element.cbMarkupStart, &written));
	}
	CTritonDocument* document = portable ? content.Document() : NULL;
	if(document)
	{
		for(sysint i = 0; i < content.ElementCount(); i++)
		{
			const TritonStyledElement& element = content.GetElement(i);
			if(element.cbMarkupStart >= last)
			{
				break;
			}
			if(GUMBO_TAG_IMG == element.tag && element.cbMarkupStart >= first && element.cbMarkupEnd <= last)
			{
				const GumboAttribute* src = gumbo_get_attribute(&element.node->v.element.attributes, "src");
				CStackBSTR exported;
				if(src)
				{
					Check(document->ExportTransferImage(src->value, &exported));
				}
				if(exported)
				{
					Check(fragment.Write(bytes + first, element.cbMarkupStart - first, &written));
					Check(AppendTransferImageTag(fragment, element.node, exported, content.DomArena()->serialization));
					first = element.cbMarkupEnd;
				}
			}
		}
	}
	Check(fragment.Write(bytes + first, last - first, &written));
	for(sysint i = endElement; i != context; i = content.GetElement(i).iParent)
	{
		const TritonStyledElement& element = content.GetElement(i);
		Check(fragment.Write(bytes + element.cbInnerEnd, element.cbMarkupEnd - element.cbInnerEnd, &written));
	}
	hr = TritonUtf8ToBstr(reinterpret_cast<PCSTR>(fragment.GetReadPtr()), fragment.DataRemaining(), html);

Cleanup:
	return hr;
}

static HRESULT CopyElementString (BSTR bstrValue, BSTR* pbstrValue)
{
	if(!pbstrValue)
	{
		return E_POINTER;
	}
	*pbstrValue = SysAllocStringLen(bstrValue, SysStringLen(bstrValue));
	return *pbstrValue ? S_OK : E_OUTOFMEMORY;
}

static HRESULT AssignString (CStackBSTR& destination, BSTR value)
{
	HRESULT hr;
	BSTR copy;
	Check(CopyElementString(value, &copy));
	destination.Attach(copy);

Cleanup:
	return hr;
}

static HRESULT InlineFrameWindow (const TritonInlineFrame& frame, IHTMLWindow2** window)
{
	HRESULT hr = S_OK;
	TStackRef<IDispatch> dispatch;
	TStackRef<IHTMLDocument2> document;
	CheckIf(!window, E_POINTER);
	*window = NULL;
	if(frame.browser)
	{
		Check(frame.browser->get_Document(&dispatch));
		if(dispatch)
		{
			Check(dispatch.QueryInterface(&document));
			hr = document->get_parentWindow(window);
		}
	}

Cleanup:
	return hr;
}

static CTritonDocument* AttachedDocument (CTritonDomArena* arena, const GumboNode* node);
static HRESULT CreateBoundNode (CTritonDomArena* arena, GumboNode* node, IHTMLDOMNode** result);
static HRESULT ReadDomAttribute (const GumboNode* node, BSTR name, LONG flags, VARIANT* value, const CTritonDocument* live);
static HRESULT WriteDomAttribute (CTritonDomArena* arena, GumboNode* node, BSTR name, BSTR value, LONG flags, VARIANT_BOOL* removed, TritonLiveBatch* batch = NULL, bool typedEdit = false);
static HRESULT ReplaceDomMarkup (CTritonDomArena* arena, GumboNode* node, PCWSTR placement, BSTR value, bool html);

class CTritonHtmlElement : public CBaseUnknown, public CTritonHtmlElementBase, public CTritonHtmlElement2Base, public CTritonDomBinding,
	public CTritonHtmlControlElementBase, public CTritonHtmlElement3Base, public IElementSelector,
	public ITritonElementMatcher, public ITritonAttributeSource, public ITritonTextControl2, public ITritonControlValidity3,
	public ITritonControlConstraints, public ITritonCustomValidity,
	public CTritonFrameBase, public CTritonFrameBase2, public CTritonIFrameElementBase, public CTritonIFrameElement2Base,
	public CTritonIFrameElement3Base,
	public CTritonHTMLFormElementBase, public CTritonHTMLInputElementBase, public CTritonHTMLTextAreaElementBase,
	public CTritonHTMLSelectElementBase, public CTritonHTMLButtonElementBase, public CTritonHTMLOptionElementBase,
	public IHTMLOptionElement3,
	public ITritonElementEvents, public ITritonElementView3, public ITritonHtmlDialogElement, public ITritonHtmlDetailsElement,
	public ITritonHtmlFormElement, public ITritonFormDataSource2
{
private:
	friend class CTritonFormCollection;
	friend class CTritonDomMoves;
	friend class CTritonStyle;
	IHTMLStyle* m_inlineStyle;
	TStackRef<CTritonTextContent> m_srContent;
	sysint m_iElement;

	HRESULT LiveTarget (CTritonDocument** document, bool write)
	{
		HRESULT hr = S_OK;
		CheckIf(!m_arena->owner || m_arena->owner->thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
		*document = AttachedDocument(m_arena, m_node);
		CheckIf(!*document || (*document)->GetTextContent() != static_cast<CTritonTextContent*>(m_srContent) ||
			(*document)->FindDomIdentity(Entry().editId) != m_iElement, OLE_E_NOCONNECTION);
		CheckIf(!(*document)->IsNativeDomActive(), OLE_E_NOT_INPLACEACTIVE);
		CheckIf(write && !(*document)->CanWriteNativeDom(), E_ACCESSDENIED);

	Cleanup:
		return hr;
	}

	HRESULT CheckQueryAccess () const
	{
		if(!m_arena->owner || m_arena->owner->thread != GetCurrentThreadId())
		{
			return RPC_E_WRONG_THREAD;
		}
		CTritonDocument* document = m_arena->owner->document;
		return document ? document->CheckSelectorAccess(m_srContent) : OLE_E_NOCONNECTION;
	}

	enum Constraint { RequiredRule, MinLengthRule, MaxLengthRule, MinRule, MaxRule, StepRule };
	HRESULT CheckValidationControl (bool write);
	HRESULT CheckConstraint (Constraint rule, bool write);
	HRESULT ReadLengthLimit (Constraint rule, LONG* value);
	HRESULT ReadRangeRule (Constraint rule, BSTR* value);
	HRESULT WriteConstraint (Constraint rule, LONG number, BSTR range);

	// The element's own get_length serves IHTMLFormElement and
	// IHTMLSelectElement. Give the tokens a separate vtable while
	// keeping the element's controlling IUnknown and lifetime.
	class CClassList : public ITritonClassList3
	{
		HRESULT CheckWriteAccess ();
		HRESULT ChangeMany (ULONG count, BSTR const* tokens, bool add);
		HRESULT ReadToken (BSTR token, CStackBSTR& classes, bool& found, bool write);
		HRESULT Enumerate (LONG* count, LONG index, BSTR* token);
		HRESULT Commit (BSTR classes, BSTR oldToken, BSTR newToken);

	public:
		CTritonHtmlElement* element;

		IFACEMETHODIMP QueryInterface (REFIID riid, PVOID* result)
		{
			return element->QueryInterface(riid, result);
		}

		IFACEMETHODIMP_(ULONG) AddRef ()
		{
			return element->AddRef();
		}

		IFACEMETHODIMP_(ULONG) Release ()
		{
			return element->Release();
		}

		IFACEMETHOD(Contains)(BSTR token, VARIANT_BOOL* present);
		IFACEMETHOD(Add)(BSTR token);
		IFACEMETHOD(Remove)(BSTR token);
		IFACEMETHOD(Toggle)(BSTR token, const VARIANT_BOOL* force, VARIANT_BOOL* present);
		IFACEMETHOD(get_length)(LONG* count);
		IFACEMETHOD(item)(LONG index, BSTR* token);
		IFACEMETHOD(Replace)(BSTR oldToken, BSTR newToken, VARIANT_BOOL* replaced);
		IFACEMETHOD(AddMany)(ULONG count, BSTR const* tokens);
		IFACEMETHOD(RemoveMany)(ULONG count, BSTR const* tokens);
	} m_classes;

	HRESULT FindBySelector (BSTR selector, IHTMLElement** result, CTritonDocument::ElementQuery mode);

	HRESULT ResolveSubmitter (IHTMLElement* submitter, bool write, sysint& field)
	{
		HRESULT hr;
		CTritonDocument* document;
		field = -1;
		Check(LiveTarget(&document, write));
		if(submitter)
		{
			// Resolving a caller-supplied interface can reenter the host.
			TStackRef<CTritonTextContent> content(m_srContent);
			sysint index = -1;
			Check(GetTritonMarkupElement(content, submitter, index));
			Check(LiveTarget(&document, write));
			CheckIfIgnore(content != static_cast<CTritonTextContent*>(m_srContent), E_ABORT);
			CheckIf(index < 0 || content->GetElement(index).iOption >= 0, E_INVALIDARG);
			field = content->GetElement(index).iField;
			CheckIf(field < 0, E_INVALIDARG);
		}

	Cleanup:
		return hr;
	}

	HRESULT RunValidity (VARIANT_BOOL* valid, bool interactive)
	{
		HRESULT hr;
		TStackRef<CTritonHtmlElement> self(this);
		CTritonDocument* document;
		CheckIf(!valid, E_POINTER);
		*valid = VARIANT_FALSE;
		Check(LiveTarget(&document, true));
		hr = m_srContent->Forms()->CheckValidity(Entry().iForm, Entry().iField, interactive, valid);

	Cleanup:
		return hr;
	}

	HRESULT DialogCommand (CTritonDocument::DialogOperation operation, BSTR result = NULL)
	{
		HRESULT hr;
		TStackRef<CTritonHtmlElement> self(this);
		CTritonDocument* document;
		Check(LiveTarget(&document, true));
		CheckIf(SysStringByteLen(result) > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		hr = document->OperateDialog(Entry().editId, operation, result, 0, TritonEventSynthetic);

	Cleanup:
		return hr;
	}

	HRESULT ReadOpenState (VARIANT_BOOL* value, UINT minimum)
	{
		HRESULT hr;
		CTritonDocument* document;
		CheckIf(!value, E_POINTER);
		*value = VARIANT_FALSE;
		Check(LiveTarget(&document, false));
		const bool open = IsTritonDetails(m_node) ? Entry().disclosureOpen : Entry().dialogMode >= minimum;
		*value = open ? VARIANT_TRUE : VARIANT_FALSE;

	Cleanup:
		return hr;
	}

	HRESULT EditChoice (CTritonDomBinding* added, GumboNode* option);
	HRESULT SetChoiceFlag (bool enabled);
	HRESULT WriteChoiceAttribute (PCWSTR key, BSTR value, bool clear);

	HRESULT CheckFieldAccess (bool write = true) const
	{
		HRESULT hr = S_OK;
		CheckIf(!m_arena->owner || m_arena->owner->thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
		CTritonDocument* document = m_arena->owner->document;
		CheckIf(!document, OLE_E_NOCONNECTION);
		CheckIf(!m_arena->Detached() && (AttachedDocument(m_arena, m_node) != document ||
			document->GetTextContent() != static_cast<CTritonTextContent*>(m_srContent)), OLE_E_NOCONNECTION);
		CheckIf(write && !document->CanWriteNativeDom(), E_ACCESSDENIED);

	Cleanup:
		return hr;
	}

	HRESULT ClientDimension (LONG* value, bool width);
	HRESULT ElementRects (bool layout, TArray<RECT>& rects);
	sysint OffsetParent ();
	HRESULT InvokeGeometry (DISPID id, WORD flags, DISPPARAMS* args, VARIANT* result);
	HRESULT ReadScroll (TritonScrollOperation operation, LONG* value);
	REFGUID AutomationType () const;

	const TritonStyledElement& Entry () const
	{
		return m_srContent->GetElement(m_iElement);
	}

	TritonFormControl& Field () const
	{
		return m_srContent->Forms()->Control(Entry().iField);
	}

	// Native overrides can change validity without changing the current
	// control value (radio group, step base or dropdown placeholder).
	HRESULT SetConstraintProperty (TritonFormString& property, BSTR value, bool affectsValidity)
	{
		HRESULT hr;
		Check(property.SetOverride(value));
		if(affectsValidity && Entry().iField >= 0)
		{
			m_srContent->Forms()->Changed(Entry().iField);
		}

	Cleanup:
		return hr;
	}

	TritonForm& Form () const
	{
		return const_cast<TritonForm&>(m_srContent->Forms()->Form(Entry().iForm));
	}

	TritonFormOption& Option () const
	{
		return m_srContent->Option(m_iElement);
	}

public:
	IFACEMETHOD(get_offsetLeft)(LONG* value);
	IFACEMETHOD(scrollIntoView)(VARIANT top);
	IFACEMETHOD(ScrollIntoViewNearest)();
	IFACEMETHOD(GetClippedClientRect)(IHTMLRect** result);
	IFACEMETHOD(GetClippedClientRects)(IHTMLRectCollection** result);
	IFACEMETHOD(put_scrollLeft)(LONG value);
	IFACEMETHOD(put_scrollTop)(LONG value);
	IFACEMETHOD(get_scrollLeft)(LONG* value);
	IFACEMETHOD(get_scrollTop)(LONG* value);
	IFACEMETHOD(get_scrollWidth)(LONG* value);
	IFACEMETHOD(get_scrollHeight)(LONG* value);
	IFACEMETHOD(get_offsetTop)(LONG* value);
	IFACEMETHOD(get_offsetWidth)(LONG* value);
	IFACEMETHOD(get_offsetHeight)(LONG* value);
	IFACEMETHOD(get_clientLeft)(LONG* value);
	IFACEMETHOD(get_clientTop)(LONG* value);
	IFACEMETHOD(get_clientWidth)(LONG* value);
	IFACEMETHOD(get_clientHeight)(LONG* value);
	IFACEMETHOD(get_offsetParent)(IHTMLElement** result);
	IFACEMETHOD(getClientRects)(IHTMLRectCollection** result);
	IFACEMETHOD(getBoundingClientRect)(IHTMLRect** result);

	CTritonHtmlElement (CTritonTextContent* pContent, sysint iElement) :
		CTritonDomBinding(pContent->DomArena(), pContent->GetElement(iElement).node), m_inlineStyle(NULL), m_srContent(pContent), m_iElement(iElement)
	{
		m_classes.element = this;
		if(m_arena->Detached())
		{
			m_detached.Set(pContent);
		}
	}

	~CTritonHtmlElement ()
	{
		m_srContent->SetElementObject(m_iElement, NULL);
	}

	VOID Rebase (CTritonTextContent* content, sysint index, CTritonDomArena* arena, GumboNode* node)
	{
		if(m_srContent->GetElement(m_iElement).object == static_cast<IHTMLElement*>(this))
		{
			m_srContent->SetElementObject(m_iElement, NULL);
		}
		m_srContent.Set(content);
		m_iElement = index;
		Bind(arena, node);
	}

	IMP_BASE_UNKNOWN

	IFACEMETHODIMP AddEventListener (DWORD kind, ITritonElementEventSink* sink, DWORD options)
	{
		TStackRef<CTritonHtmlElement> self(this);
		return CTritonDocument::ChangeElementListener(*this, kind, sink, options, true);
	}

	IFACEMETHODIMP RemoveEventListener (DWORD kind, ITritonElementEventSink* sink, DWORD options)
	{
		TStackRef<CTritonHtmlElement> self(this);
		return CTritonDocument::ChangeElementListener(*this, kind, sink, options, false);
	}

	BEGIN_UNK_MAP
		UNK_INTERFACE_PATH(IDispatch, CTritonHtmlElementBase)
		UNK_INTERFACE_PATH(IHTMLElement, CTritonHtmlElementBase)
		UNK_INTERFACE_PATH(IHTMLElement2, CTritonHtmlElement2Base)
		UNK_INTERFACE(ITritonElementEvents)
		UNK_INTERFACE(ITritonElementView)
		UNK_INTERFACE(ITritonElementView2)
		UNK_INTERFACE(ITritonElementView3)
		UNK_INTERFACE(IElementSelector)
		UNK_INTERFACE(ITritonElementMatcher)
		if(GUMBO_NAMESPACE_HTML == Entry().nameSpace)
		{
			UNK_INTERFACE(ITritonAttributeSource)
			UNK_EXPOSE_OBJECT(IID_ITritonClassList, static_cast<ITritonClassList*>(&m_classes))
			UNK_EXPOSE_OBJECT(IID_ITritonClassList2, static_cast<ITritonClassList2*>(&m_classes))
			UNK_EXPOSE_OBJECT(IID_ITritonClassList3, static_cast<ITritonClassList3*>(&m_classes))
		}
		if(Entry().iField >= 0 && Entry().iOption < 0)
		{
			UNK_INTERFACE(ITritonControlValidity)
			UNK_INTERFACE(ITritonControlValidity2)
			UNK_INTERFACE(ITritonControlValidity3)
			if(Field().SupportsValidation())
			{
				UNK_INTERFACE(ITritonControlConstraints)
				UNK_INTERFACE(ITritonCustomValidity)
			}
			if(Field().IsText())
			{
				UNK_INTERFACE(ITritonTextControl)
				if(TritonFormControl::Password != Field().kind)
				{
					UNK_INTERFACE(ITritonTextControl2)
				}
			}
		}
		if(IsTritonDialog(m_node))
		{
			UNK_INTERFACE(ITritonHtmlDialogElement)
		}
		else if(IsTritonDetails(m_node))
		{
			UNK_INTERFACE(ITritonHtmlDetailsElement)
		}
		UNK_INTERFACE(IHTMLDOMNode)
		UNK_INTERFACE(IHTMLDOMNode2)
		UNK_INTERFACE(ITritonDomBinding)
		if(GUMBO_TAG_IMG == Entry().tag || GUMBO_TAG_SVG == Entry().tag)
		{
			UNK_INTERFACE_PATH(IHTMLControlElement, CTritonHtmlControlElementBase)
		}
		if(Entry().iFrame >= 0)
		{
			UNK_INTERFACE_PATH(IHTMLFrameBase, CTritonFrameBase)
			UNK_INTERFACE_PATH(IHTMLFrameBase2, CTritonFrameBase2)
			UNK_INTERFACE_PATH(IHTMLIFrameElement, CTritonIFrameElementBase)
			UNK_INTERFACE_PATH(IHTMLIFrameElement2, CTritonIFrameElement2Base)
			UNK_INTERFACE_PATH(IHTMLIFrameElement3, CTritonIFrameElement3Base)
		}
		if(GUMBO_TAG_FORM == Entry().tag && Entry().iForm >= 0)
		{
			UNK_INTERFACE_PATH(IHTMLFormElement, CTritonHTMLFormElementBase)
			UNK_INTERFACE(ITritonHtmlFormElement)
			UNK_INTERFACE(ITritonFormDataSource)
			UNK_INTERFACE(ITritonFormDataSource2)
		}
		if(Entry().iField >= 0)
		{
			switch(Entry().tag)
			{
			case GUMBO_TAG_INPUT:
				UNK_INTERFACE_PATH(IHTMLInputElement, CTritonHTMLInputElementBase)
				break;
			case GUMBO_TAG_TEXTAREA:
				UNK_INTERFACE_PATH(IHTMLTextAreaElement, CTritonHTMLTextAreaElementBase)
				break;
			case GUMBO_TAG_SELECT:
				UNK_INTERFACE_PATH(IHTMLSelectElement, CTritonHTMLSelectElementBase)
				break;
			case GUMBO_TAG_BUTTON:
				UNK_INTERFACE_PATH(IHTMLButtonElement, CTritonHTMLButtonElementBase)
				break;
			}
		}
		if(Entry().iOption >= 0)
		{
			UNK_INTERFACE_PATH(IHTMLOptionElement, CTritonHTMLOptionElementBase)
			UNK_INTERFACE(IHTMLOptionElement3)
			UNK_INTERFACE_PATH(IHTMLElement3, CTritonHtmlElement3Base)
		}
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHODIMP get_open (VARIANT_BOOL* value)
	{
		return ReadOpenState(value, TritonDialogNonmodal);
	}

	IFACEMETHODIMP put_open (VARIANT_BOOL value)
	{
		HRESULT hr;
		TStackRef<CTritonHtmlElement> self(this);
		CTritonDocument* document;
		Check(LiveTarget(&document, true));
		if(IsTritonDetails(m_node))
		{
			hr = document->SetDisclosureView(m_iElement, value != VARIANT_FALSE, true);
		}
		else
		{
			hr = document->OperateDialog(Entry().editId, value ? CTritonDocument::ReflectDialogOpen :
				CTritonDocument::ReflectDialogClosed, NULL, 0, TritonEventSynthetic);
		}

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP get_modal (VARIANT_BOOL* value)
	{
		return ReadOpenState(value, TritonDialogFirstModal);
	}

	IFACEMETHODIMP get_returnValue (BSTR* value)
	{
		HRESULT hr;
		CTritonDocument* document;
		CheckIf(!value, E_POINTER);
		*value = NULL;
		Check(LiveTarget(&document, false));
		hr = document->ReadDialogResult(Entry().editId, value);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP put_returnValue (BSTR value)
	{
		HRESULT hr;
		CTritonDocument* document;
		CStackBSTR copy;
		Check(LiveTarget(&document, true));
		CheckIf(SysStringByteLen(value) > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		copy.Attach(SysAllocStringLen(value, SysStringLen(value)));
		CheckAlloc(copy);
		hr = document->WriteDialogResult(Entry().editId, copy);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP Show ()
	{
		return DialogCommand(CTritonDocument::ShowDialog);
	}

	IFACEMETHODIMP ShowModal ()
	{
		return DialogCommand(CTritonDocument::ShowModalDialog);
	}

	IFACEMETHODIMP Close (BSTR result)
	{
		return DialogCommand(CTritonDocument::CloseDialog, result);
	}

	IFACEMETHODIMP RequestClose (BSTR result)
	{
		return DialogCommand(CTritonDocument::RequestDialogClose, result);
	}

	IFACEMETHOD(GetAttributeNames)(ITritonAttributeNameSnapshot** names);

	IFACEMETHODIMP getAttribute (BSTR name, LONG flags, VARIANT* value)
	{
		return ReadDomAttribute(m_node, name, flags, value, AttachedDocument(m_arena, m_node));
	}

	IFACEMETHODIMP setAttribute (BSTR name, VARIANT value, LONG flags)
	{
		HRESULT hr;
		VARIANT converted = {0};
		Check(VariantChangeType(&converted, &value, VARIANT_NOVALUEPROP, VT_BSTR));
		hr = WriteDomAttribute(m_arena, m_node, name, converted.bstrVal, flags, NULL);

	Cleanup:
		VariantClear(&converted);
		return hr;
	}

	IFACEMETHODIMP removeAttribute (BSTR name, LONG flags, VARIANT_BOOL* removed)
	{
		return removed ? WriteDomAttribute(m_arena, m_node, name, NULL, flags, removed) : E_POINTER;
	}

	IFACEMETHODIMP createControlRange (IDispatch** result)
	{
		HRESULT hr;
		CheckIf(!result, E_POINTER);
		*result = NULL;
		CTritonDocument* document = m_srContent->Document();
		CheckIf(!document, OLE_E_NOCONNECTION);
		hr = document->GetSelection()->CreateControlRange(result);

	Cleanup:
		return hr;
	}

	IFACEMETHOD(get_tabIndex)(short* value);
	IFACEMETHOD(put_tabIndex)(short value);
	IFACEMETHOD(contains)(IHTMLElement* other, VARIANT_BOOL* result);
	IFACEMETHOD(Matches)(BSTR selector, VARIANT_BOOL* result);
	IFACEMETHOD(Closest)(BSTR selector, IHTMLElement** result);
	IFACEMETHOD(querySelector)(BSTR selector, IHTMLElement** result);
	IFACEMETHOD(querySelectorAll)(BSTR selector, IHTMLDOMChildrenCollection** result);

	IFACEMETHODIMP get_title (BSTR* value)
	{
		if(!m_arena->owner || m_arena->owner->thread != GetCurrentThreadId())
		{
			return RPC_E_WRONG_THREAD;
		}
		return GetAttributeString("title", value);
	}

	IFACEMETHODIMP put_title (BSTR value)
	{
		CStackBSTR name(SLP(L"title"));
		return name ? WriteDomAttribute(m_arena, m_node, name, value, 0, NULL) : E_OUTOFMEMORY;
	}

	IFACEMETHODIMP get_id (BSTR* pbstrId)
	{
		return GetAttributeString("id", pbstrId);
	}

	IFACEMETHODIMP put_id (BSTR value)
	{
		CStackBSTR name(SLP(L"id"));
		return name ? WriteDomAttribute(m_arena, m_node, name, value, 0, NULL) : E_OUTOFMEMORY;
	}

	IFACEMETHODIMP get_className (BSTR* pbstrClass)
	{
		return GetAttributeString("class", pbstrClass);
	}

	IFACEMETHODIMP put_className (BSTR value)
	{
		CStackBSTR name(SLP(L"class"));
		return name ? WriteDomAttribute(m_arena, m_node, name, value, 0, NULL) : E_OUTOFMEMORY;
	}

	HRESULT GetAttributeString (PCSTR name, BSTR* value) const
	{
		const GumboAttribute* attribute = gumbo_get_attribute(&m_node->v.element.attributes, name);
		return value ? TritonUtf8ToBstr(attribute ? attribute->value : NULL,
			attribute ? TStrLenChecked(attribute->value) : 0, value) : E_POINTER;
	}

	IFACEMETHODIMP get_tagName (BSTR* pbstrTag)
	{
		HRESULT hr;
		WCHAR wzTag[64];
		const TritonStyledElement& entry = m_srContent->GetElement(m_iElement);
		CheckIf(!pbstrTag, E_POINTER);
		if(entry.bstrTag)
		{
			hr = CopyElementString(entry.bstrTag, pbstrTag);
		}
		else
		{
			CheckIfGetLastError(!MultiByteToWideChar(CP_UTF8, 0, gumbo_normalized_tagname(static_cast<GumboTag>(entry.tag)),
				-1, wzTag, ARRAYSIZE(wzTag)));
			*pbstrTag = SysAllocString(CharUpperW(wzTag));
			CheckAlloc(*pbstrTag);
			hr = S_OK;
		}

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP get_parentElement (IHTMLElement** ppParent)
	{
		HRESULT hr;
		TStackRef<IHTMLDOMNode> parent;
		CheckIf(!ppParent, E_POINTER);
		*ppParent = NULL;
		Check(get_parentNode(&parent));
		if(parent && IsElement(m_node->parent))
		{
			hr = parent.QueryInterface(ppParent);
		}

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP get_outerHTML (BSTR* pbstrHtml)
	{
		return GetDomMarkup(pbstrHtml, false);
	}

	IFACEMETHODIMP get_innerHTML (BSTR* markup)
	{
		return GetDomMarkup(markup, true);
	}

	HRESULT GetDomMarkup (BSTR* markup, bool inner)
	{
		HRESULT hr;
		CMemoryStream stream;
		sysint unused = 0;
		CheckIf(!markup, E_POINTER);
		*markup = NULL;
		const CTritonDocument* live = AttachedDocument(m_arena, m_node);
		if(inner)
		{
			Check(SerializeTritonFragment(m_node, stream, m_arena->serialization, NULL, live));
		}
		else
		{
			Check(SerializeNode(m_node, NULL, stream, unused, m_arena->serialization, NULL, NULL, -1, live));
		}
		hr = TritonUtf8ToBstr(reinterpret_cast<PCSTR>(stream.GetReadPtr()), stream.DataRemaining(), markup);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP put_innerHTML (BSTR markup)
	{
		return ReplaceDomMarkup(m_arena, m_node, NULL, markup, true);
	}

	IFACEMETHODIMP put_innerText (BSTR text)
	{
		// Reject cross-thread callers before entering the arena edit scope.
		if(!m_arena->owner || m_arena->owner->thread != GetCurrentThreadId())
		{
			return RPC_E_WRONG_THREAD;
		}
		return ReplaceDomMarkup(m_arena, m_node, NULL, text, false);
	}

	IFACEMETHODIMP get_innerText (BSTR* text)
	{
		HRESULT hr;
		TStackRef<CTritonTextContent> detached;
		CTritonTextContent* content = m_srContent;
		sysint index = m_iElement;
		UINT first;
		UINT last;
		if(!m_srContent->Document())
		{
			Check(CTritonTextContent::Create(m_node, &detached));
			content = detached;
			index = 0;
		}
		content->TextBounds(index, first, last);
		hr = first == last ? CopyElementString(NULL, text) : GetTritonRangeText(*content, first, last, text);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP put_outerHTML (BSTR markup)
	{
		return ReplaceDomMarkup(m_arena, m_node, L"replace", markup, true);
	}

	IFACEMETHODIMP insertAdjacentHTML (BSTR placement, BSTR markup)
	{
		if(!placement || 0 == lstrcmpiW(placement, L"replace"))
		{
			return E_INVALIDARG;
		}
		return ReplaceDomMarkup(m_arena, m_node, placement, markup, true);
	}

	IFACEMETHODIMP insertAdjacentText (BSTR placement, BSTR text)
	{
		if(!placement || 0 == lstrcmpiW(placement, L"replace"))
		{
			return E_INVALIDARG;
		}
		return ReplaceDomMarkup(m_arena, m_node, placement, text, false);
	}

	IFACEMETHOD(get_style)(IHTMLStyle** result);

	IFACEMETHODIMP get_currentStyle (IHTMLCurrentStyle** ppStyle)
	{
		return CreateTritonCurrentStyle(m_srContent->GetElement(m_iElement).style, ppStyle);
	}

	IFACEMETHODIMP get_name (BSTR* value)
	{
		if(Entry().iFrame >= 0)
		{
			return CopyElementString(m_srContent->Frame(Entry().iFrame).name, value);
		}
		return CopyElementString(Entry().iForm >= 0 ? Form().name : Field().name, value);
	}

	IFACEMETHODIMP put_name (BSTR value)
	{
		if(Entry().iFrame >= 0)
		{
			return AssignString(m_srContent->Frame(Entry().iFrame).name, value);
		}
		if(Entry().iForm >= 0)
		{
			return Form().name.SetOverride(value);
		}
		return SetConstraintProperty(Field().name, value, TritonFormControl::Radio == Field().kind);
	}

	IFACEMETHODIMP get_src (BSTR* value)
	{
		return CopyElementString(m_srContent->Frame(Entry().iFrame).src, value);
	}

	IFACEMETHODIMP put_src (BSTR value)
	{
		HRESULT hr;
		TritonInlineFrame& frame = m_srContent->Frame(Entry().iFrame);
		CStackBSTR resolved;
		CStackBSTR source;
		WCHAR url[4096];
		DWORD length = ARRAYSIZE(url);
		Check(AssignString(source, value));
		if(frame.browser && !frame.srcdoc)
		{
			PCWSTR target = SysStringLen(value) ? value : L"about:blank";
			Check(UrlCombineW(frame.base, target, url, &length, 0));
			resolved.Attach(SysAllocStringLen(url, length));
			CheckAlloc(resolved);
			Check(frame.browser->Navigate(resolved, NULL, NULL, NULL, NULL));
		}
		frame.src.Attach(source.Detach());

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP get_contentWindow (IHTMLWindow2** window)
	{
		return InlineFrameWindow(m_srContent->Frame(Entry().iFrame), window);
	}

	IFACEMETHODIMP get_contentDocument (IDispatch** document)
	{
		if(!document)
		{
			return E_POINTER;
		}
		*document = NULL;
		const TritonInlineFrame& frame = m_srContent->Frame(Entry().iFrame);
		return frame.browser ? frame.browser->get_Document(document) : S_OK;
	}

	IFACEMETHODIMP get_readyState (BSTR* value)
	{
		HRESULT hr;
		READYSTATE state = READYSTATE_UNINITIALIZED;
		const TritonInlineFrame& frame = m_srContent->Frame(Entry().iFrame);
		if(frame.browser)
		{
			Check(frame.browser->get_ReadyState(&state));
		}
		hr = CopyElementString(READYSTATE_COMPLETE == state ? L"complete" : L"loading", value);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP get_scrolling (BSTR* value)
	{
		return CopyElementString(m_srContent->Frame(Entry().iFrame).scrolling, value);
	}

	IFACEMETHODIMP get_height (VARIANT* value)
	{
		return GetInlineFrameDimension(m_srContent->Frame(Entry().iFrame).height, value);
	}

	IFACEMETHODIMP get_width (VARIANT* value)
	{
		return GetInlineFrameDimension(m_srContent->Frame(Entry().iFrame).width, value);
	}

	IFACEMETHODIMP put_height (VARIANT value)
	{
		return PutInlineFrameDimension(SLP(L"height"), value);
	}

	IFACEMETHODIMP put_width (VARIANT value)
	{
		return PutInlineFrameDimension(SLP(L"width"), value);
	}

	IFACEMETHODIMP get_longDesc (BSTR* value)
	{
		return GetAttributeString("longdesc", value);
	}

	IFACEMETHODIMP put_longDesc (BSTR value)
	{
		CStackBSTR name(SLP(L"longdesc"));
		return name ? WriteDomAttribute(m_arena, m_node, name, value, 0, NULL) : E_OUTOFMEMORY;
	}

	IFACEMETHODIMP get_frameBorder (BSTR* value)
	{
		return GetAttributeString("frameborder", value);
	}

	IFACEMETHODIMP put_frameBorder (BSTR value)
	{
		CStackBSTR name(SLP(L"frameborder"));
		return name ? WriteDomAttribute(m_arena, m_node, name, value, 0, NULL) : E_OUTOFMEMORY;
	}

	HRESULT PutInlineFrameDimension (PCWSTR attribute, UINT length, VARIANT value)
	{
		HRESULT hr;
		VARIANT text = {0};
		CStackBSTR name(attribute, length);
		CheckAlloc(name);
		Check(VariantChangeTypeEx(&text, &value, LOCALE_INVARIANT, VARIANT_NOVALUEPROP, VT_BSTR));
		hr = WriteDomAttribute(m_arena, m_node, name, text.bstrVal, 0, NULL);

	Cleanup:
		VariantClear(&text);
		return hr;
	}

	static HRESULT GetInlineFrameDimension (BSTR dimension, VARIANT* value)
	{
		HRESULT hr;
		CheckIf(!value, E_POINTER);
		VariantInit(value);
		Check(CopyElementString(dimension, &value->bstrVal));
		value->vt = VT_BSTR;

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP get_value (BSTR* value)
	{
		if(Entry().iOption >= 0)
		{
			return CopyElementString(Option().value, value);
		}
		if(TritonFormControl::Select == Field().kind)
		{
			for(sysint i = 0; i < Field().choices.Length(); i++)
			{
				if(Field().choices[i]->fSelected)
				{
					return CopyElementString(Field().choices[i]->value, value);
				}
			}
			return CopyElementString(NULL, value);
		}
		return CopyElementString(Field().value, value);
	}

	IFACEMETHODIMP put_value (BSTR value)
	{
		if(Entry().iOption >= 0)
		{
			return SetConstraintProperty(Option().value, value, 0 == Entry().iOption);
		}
		return m_srContent->Forms()->SetValue(Entry().iField, value);
	}

	IFACEMETHODIMP get_type (BSTR* value)
	{
		return CopyElementString(Field().type, value);
	}

	IFACEMETHODIMP get_form (IHTMLFormElement** ppForm)
	{
		HRESULT hr = S_OK;
		TStackRef<IHTMLElement> srElement;
		CheckIf(!ppForm, E_POINTER);
		*ppForm = NULL;
		if(Entry().iField >= 0 && Field().form >= 0)
		{
			Check(CreateTritonElement(m_srContent, m_srContent->Forms()->Form(Field().form).element, &srElement));
			hr = srElement.QueryInterface(ppForm);
		}

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP get_disabled (VARIANT_BOOL* value)
	{
		if(!m_arena->owner || m_arena->owner->thread != GetCurrentThreadId())
		{
			return RPC_E_WRONG_THREAD;
		}
		if(!value)
		{
			return E_POINTER;
		}
		if(Entry().iOption >= 0)
		{
			*value = gumbo_get_attribute(&m_node->v.element.attributes, "disabled") ? VARIANT_TRUE : VARIANT_FALSE;
		}
		else
		{
			*value = Field().fDisabled ? VARIANT_TRUE : VARIANT_FALSE;
		}
		return S_OK;
	}

	IFACEMETHODIMP get_isDisabled (VARIANT_BOOL* value)
	{
		if(!m_arena->owner || m_arena->owner->thread != GetCurrentThreadId())
		{
			return RPC_E_WRONG_THREAD;
		}
		if(!value)
		{
			return E_POINTER;
		}
		*value = (Option().fDisabled || (Entry().iField >= 0 && Field().fDisabled)) ? VARIANT_TRUE : VARIANT_FALSE;
		return S_OK;
	}

	IFACEMETHODIMP put_disabled (VARIANT_BOOL value)
	{
		if(!m_arena->owner || m_arena->owner->thread != GetCurrentThreadId())
		{
			return RPC_E_WRONG_THREAD;
		}
		if(Entry().iOption >= 0)
		{
			return SetChoiceFlag(VARIANT_FALSE != value);
		}
		Field().SetDisabled(VARIANT_FALSE != value);
		m_srContent->Forms()->Changed(Entry().iField);
		return S_OK;
	}

	IFACEMETHODIMP get_readOnly (VARIANT_BOOL* value)
	{
		if(!value)
		{
			return E_POINTER;
		}
		*value = Field().fReadOnly ? VARIANT_TRUE : VARIANT_FALSE;
		return S_OK;
	}

	IFACEMETHODIMP put_readOnly (VARIANT_BOOL value)
	{
		Field().fReadOnlyOverride = true;
		Field().fReadOnly = VARIANT_FALSE != value;
		m_srContent->Forms()->Changed(Entry().iField);
		return S_OK;
	}

	IFACEMETHODIMP get_checked (VARIANT_BOOL* value)
	{
		if(!value)
		{
			return E_POINTER;
		}
		*value = Field().fChecked ? VARIANT_TRUE : VARIANT_FALSE;
		return S_OK;
	}

	IFACEMETHODIMP put_checked (VARIANT_BOOL value)
	{
		m_srContent->Forms()->SetChecked(Entry().iField, VARIANT_FALSE != value);
		return S_OK;
	}

	IFACEMETHODIMP get_indeterminate (VARIANT_BOOL* value)
	{
		if(!value)
		{
			return E_POINTER;
		}
		*value = Field().fIndeterminate ? VARIANT_TRUE : VARIANT_FALSE;
		return S_OK;
	}

	IFACEMETHODIMP put_indeterminate (VARIANT_BOOL value)
	{
		Field().fIndeterminate = VARIANT_FALSE != value;
		m_srContent->Forms()->Changed(Entry().iField);
		return S_OK;
	}

	IFACEMETHODIMP get_defaultChecked (VARIANT_BOOL* value)
	{
		if(!value)
		{
			return E_POINTER;
		}
		*value = Field().fDefaultChecked ? VARIANT_TRUE : VARIANT_FALSE;
		return S_OK;
	}

	IFACEMETHODIMP put_defaultChecked (VARIANT_BOOL value)
	{
		Field().fDefaultCheckedOverride = true;
		Field().fDefaultChecked = VARIANT_FALSE != value;
		return S_OK;
	}

	IFACEMETHODIMP get_defaultValue (BSTR* value)
	{
		return CopyElementString(Field().defaultValue, value);
	}

	IFACEMETHODIMP put_defaultValue (BSTR value)
	{
		return SetConstraintProperty(Field().defaultValue, value, Field().IsNumber() || TritonFormControl::Date == Field().kind);
	}

	IFACEMETHOD(add)(IHTMLElement* element, VARIANT before);
	IFACEMETHOD(remove)(LONG index);
	IFACEMETHOD(put_text)(BSTR value);

	IFACEMETHOD(put_length)(LONG length);
	IFACEMETHOD(get_size)(LONG* value);
	IFACEMETHOD(put_size)(LONG value);

	IFACEMETHODIMP put_multiple (VARIANT_BOOL value)
	{
		return SetChoiceFlag(VARIANT_FALSE != value);
	}

	IFACEMETHODIMP get_multiple (VARIANT_BOOL* value)
	{
		if(!value)
		{
			return E_POINTER;
		}
		*value = Field().fMultiple ? VARIANT_TRUE : VARIANT_FALSE;
		return S_OK;
	}

	IFACEMETHODIMP get_selectedIndex (LONG* value)
	{
		if(!value)
		{
			return E_POINTER;
		}
		*value = -1;
		for(sysint i = 0; i < Field().choices.Length(); i++)
		{
			if(Field().choices[i]->fSelected)
			{
				*value = static_cast<LONG>(i);
				break;
			}
		}
		return S_OK;
	}

	IFACEMETHODIMP put_selectedIndex (LONG option)
	{
		return m_srContent->Forms()->SetSelectedIndex(Entry().iField, option);
	}

	IFACEMETHODIMP get_selected (VARIANT_BOOL* value)
	{
		if(!value)
		{
			return E_POINTER;
		}
		*value = Option().fSelected ? VARIANT_TRUE : VARIANT_FALSE;
		return S_OK;
	}

	IFACEMETHODIMP put_selected (VARIANT_BOOL value)
	{
		HRESULT hr;
		if(Entry().iField < 0)
		{
			Check(CheckFieldAccess());
			Option().fSelected = VARIANT_FALSE != value;
		}
		else
		{
			hr = m_srContent->Forms()->SetOptionSelected(Entry().iField, Entry().iOption, VARIANT_FALSE != value);
		}

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP get_defaultSelected (VARIANT_BOOL* value)
	{
		if(!value)
		{
			return E_POINTER;
		}
		*value = Option().fDefaultSelected ? VARIANT_TRUE : VARIANT_FALSE;
		return S_OK;
	}

	IFACEMETHODIMP put_defaultSelected (VARIANT_BOOL value)
	{
		HRESULT hr;
		Check(CheckFieldAccess());
		Option().fDefaultSelected = VARIANT_FALSE != value;
		Option().fDefaultSelectedOverride = true;

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP get_text (BSTR* value)
	{
		return Option().Text(m_node, value);
	}

	IFACEMETHODIMP get_label (BSTR* value)
	{
		HRESULT hr;
		CheckIf(!value, E_POINTER);
		*value = NULL;
		Check(CheckQueryAccess());
		// The form model already resolves an absent label to the option text.
		hr = CopyElementString(Option().label, value);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP put_label (BSTR value)
	{
		HRESULT hr;
		CStackBSTR name(SLP(L"label"));
		Check(CheckFieldAccess());
		CheckAlloc(name);
		hr = WriteDomAttribute(m_arena, m_node, name, value, 0, NULL);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP get_index (LONG* value)
	{
		if(!value)
		{
			return E_POINTER;
		}
		*value = Entry().iField < 0 ? 0 : static_cast<LONG>(Entry().iOption);
		return S_OK;
	}

	IFACEMETHODIMP focus ()
	{
		if(Entry().iField >= 0 && Entry().iOption < 0)
		{
			m_srContent->Forms()->Focus(Entry().iField);
			return S_OK;
		}
		CTritonDocument* document = m_srContent->Document();
		return document && document->CanFocusDomElement(m_iElement, false) ?
			document->FocusHostedElement(m_iElement) : E_NOTIMPL;
	}

	IFACEMETHODIMP blur ()
	{
		CTritonDocument* document = m_srContent->Document();
		return document && document->FocusedDomElement() == m_iElement ?
			document->FocusDomElement(-1, TritonEventNative) : S_FALSE;
	}

	IFACEMETHODIMP click ()
	{
		HRESULT hr;
		CTritonDocument* document;
		CheckIf(!m_arena->owner || m_arena->owner->thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
		document = m_srContent->Document();
		if(document && document->IsDisclosureLabel(m_iElement))
		{
			hr = document->ActivateDisclosure(m_iElement, TritonEventSynthetic);
			goto Cleanup;
		}
		if(document)
		{
			sysint field = m_srContent->FormControlAt(m_iElement, NULL);
			if(field >= 0 && m_srContent->Forms()->Control(field).IsWindowless())
			{
				hr = document->ActivateWindowlessForm(m_iElement, TritonEventSynthetic);
				goto Cleanup;
			}
		}
		Check(LiveTarget(&document, true));
		CheckIfIgnore(!document->IsOrdinaryTarget(m_iElement), S_FALSE);
		{
			CTritonDomEvent event(L"click", TritonEventSynthetic, true, true);
			hr = document->DispatchDomEvent(m_iElement, event);
		}

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP get_selectionStart (LONG* value)
	{
		HRESULT hr;
		CheckIf(!value, E_POINTER);
		Check(CheckFieldAccess(false));
		*value = Field().selectionStart;

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP put_selectionStart (LONG value)
	{
		HRESULT hr;
		Check(CheckFieldAccess());
		DWORD start = max(0L, value);
		hr = m_srContent->Forms()->SetSelection(Entry().iField, start, max(start, Field().selectionEnd), Field().selectionBackward);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP get_selectionEnd (LONG* value)
	{
		HRESULT hr;
		CheckIf(!value, E_POINTER);
		Check(CheckFieldAccess(false));
		*value = Field().selectionEnd;

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP put_selectionEnd (LONG value)
	{
		HRESULT hr;
		Check(CheckFieldAccess());
		hr = m_srContent->Forms()->SetSelection(Entry().iField, Field().selectionStart, max(0L, value), Field().selectionBackward);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP get_selectionDirection (BSTR* value)
	{
		HRESULT hr;
		CheckIf(!value, E_POINTER);
		*value = NULL;
		Check(CheckFieldAccess(false));
		*value = SysAllocString(Field().selectionBackward ? L"backward" : L"forward");
		CheckAlloc(*value);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP put_selectionDirection (BSTR value)
	{
		HRESULT hr;
		Check(CheckFieldAccess());
		hr = setSelectionRange(Field().selectionStart, Field().selectionEnd, value);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP setSelectionRange (LONG start, LONG end, BSTR direction)
	{
		HRESULT hr;
		Check(CheckFieldAccess());
		const UINT length = SysStringLen(direction);
		const bool backward = length == StaticLength(L"backward") && !lstrcmpW(direction, L"backward");
		CheckIf(length && !backward && !(length == StaticLength(L"forward") && !lstrcmpW(direction, L"forward")) &&
			!(length == StaticLength(L"none") && !lstrcmpW(direction, L"none")), E_INVALIDARG);
		hr = m_srContent->Forms()->SetSelection(Entry().iField, max(0L, start), max(0L, end), backward);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP ReplaceSelection (BSTR text)
	{
		HRESULT hr;
		CTritonDocument* document;
		TStackRef<CTritonForms> forms;
		Check(LiveTarget(&document, true));
		CheckIf(!m_arena->Permitted(), E_ABORT);
		CheckIf(!document->DialogAllowsElement(m_iElement), E_ACCESSDENIED);
		CheckIf(Entry().iField < 0 || Entry().iOption >= 0, E_INVALIDARG);
		CheckIf(SysStringByteLen(text) % sizeof(WCHAR), E_INVALIDARG);
		forms.Set(m_srContent->Forms());
		const TritonFormControl& field = forms->Control(Entry().iField);
		hr = forms->ReplaceText(Entry().iField, field.selectionStart, field.selectionEnd,
			text, SysStringLen(text), CTritonForms::NativeReplacement);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP select ()
	{
		HRESULT hr;
		Check(focus());
		hr = m_srContent->Forms()->SetSelection(Entry().iField, 0, Field().value.Length());

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP get_action (BSTR* value)
	{
		return CopyElementString(Form().options.action, value);
	}

	IFACEMETHODIMP put_action (BSTR value)
	{
		return Form().options.action.SetOverride(value);
	}

	IFACEMETHODIMP get_method (BSTR* value)
	{
		return CopyElementString(Form().options.method, value);
	}

	IFACEMETHODIMP put_method (BSTR value)
	{
		return Form().options.method.SetOverride(value);
	}

	IFACEMETHODIMP get_encoding (BSTR* value)
	{
		return CopyElementString(Form().options.enctype, value);
	}

	IFACEMETHODIMP put_encoding (BSTR value)
	{
		return Form().options.enctype.SetOverride(value);
	}

	IFACEMETHODIMP get_target (BSTR* value)
	{
		return CopyElementString(Form().options.target, value);
	}

	IFACEMETHODIMP put_target (BSTR value)
	{
		return Form().options.target.SetOverride(value);
	}

	IFACEMETHODIMP get_required (VARIANT_BOOL* value)
	{
		HRESULT hr;
		CheckIf(!value, E_POINTER);
		*value = VARIANT_FALSE;
		Check(CheckConstraint(RequiredRule, false));
		*value = Field().fRequired ? VARIANT_TRUE : VARIANT_FALSE;

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP put_required (VARIANT_BOOL value)
	{
		return WriteConstraint(RequiredRule, value, NULL);
	}

	IFACEMETHODIMP get_minLength (LONG* value)
	{
		return ReadLengthLimit(MinLengthRule, value);
	}

	IFACEMETHODIMP put_minLength (LONG value)
	{
		return WriteConstraint(MinLengthRule, value, NULL);
	}

	IFACEMETHODIMP get_maxLength (LONG* value)
	{
		return ReadLengthLimit(MaxLengthRule, value);
	}

	IFACEMETHODIMP put_maxLength (LONG value)
	{
		return WriteConstraint(MaxLengthRule, value, NULL);
	}

	IFACEMETHODIMP get_min (BSTR* value)
	{
		return ReadRangeRule(MinRule, value);
	}

	IFACEMETHODIMP put_min (BSTR value)
	{
		return WriteConstraint(MinRule, 0, value);
	}

	IFACEMETHODIMP get_max (BSTR* value)
	{
		return ReadRangeRule(MaxRule, value);
	}

	IFACEMETHODIMP put_max (BSTR value)
	{
		return WriteConstraint(MaxRule, 0, value);
	}

	IFACEMETHODIMP get_step (BSTR* value)
	{
		return ReadRangeRule(StepRule, value);
	}

	IFACEMETHODIMP put_step (BSTR value)
	{
		return WriteConstraint(StepRule, 0, value);
	}

	IFACEMETHODIMP SetCustomValidity (BSTR message)
	{
		HRESULT hr;
		Check(CheckValidationControl(true));
		const UINT length = SysStringLen(message);
		CheckIf(length > TritonMaxFieldLength, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		CheckIf(SysStringByteLen(message) != length * sizeof(WCHAR) ||
			(length && wmemchr(message, L'\0', length)), E_INVALIDARG);
		CStackBSTR& error = Field().customError;
		const UINT before = error.Length();
		if(length)
		{
			if(length > before)
			{
				const SIZE_T growth = (length - before) * sizeof(WCHAR);
				CheckIf(!m_arena->FitsProjection(m_srContent->ProjectionPayload() + growth),
					HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
			}
			Check(AssignString(error, message));
		}
		else
		{
			error.Clear();
		}
		// Only a change in presence can affect selectors or rendering.
		if((0 == before) != (0 == length))
		{
			m_srContent->Forms()->Changed(Entry().iField);
		}

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP GetCustomValidity (BSTR* message)
	{
		HRESULT hr;
		CheckIf(!message, E_POINTER);
		*message = NULL;
		Check(CheckValidationControl(false));
		hr = CopyElementString(Field().customError, message);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP GetValidity (VARIANT_BOOL* willValidate, DWORD* reasons)
	{
		HRESULT hr;
		CTritonDocument* document;
		TritonControlValidity result;
		if(willValidate)
		{
			*willValidate = VARIANT_FALSE;
		}
		if(reasons)
		{
			*reasons = 0;
		}
		CheckIf(!willValidate || !reasons, E_POINTER);
		Check(LiveTarget(&document, false));
		{
			CTritonFormValidation validation(m_srContent->Forms());
			Check(validation.Evaluate(Entry().iField, result));
		}
		*willValidate = result.eligible ? VARIANT_TRUE : VARIANT_FALSE;
		*reasons = result.reasons;

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP GetValidationMessage (BSTR* message)
	{
		HRESULT hr;
		static const struct
		{
			DWORD reason;
			UINT resource;
		} priority[] =
		{
			{TritonValidityValueMissing, IDS_TRITON_FIELD_REQUIRED},
			{TritonValidityBadInput, IDS_TRITON_FIELD_BAD_INPUT},
			{TritonValidityTypeMismatch, IDS_TRITON_FIELD_TYPE},
			{TritonValidityTooShort, IDS_TRITON_FIELD_SHORT},
			{TritonValidityTooLong, IDS_TRITON_FIELD_LONG},
			{TritonValidityRangeUnderflow, IDS_TRITON_FIELD_MIN},
			{TritonValidityRangeOverflow, IDS_TRITON_FIELD_MAX},
			{TritonValidityStepMismatch, IDS_TRITON_FIELD_STEP}
		};
		VARIANT_BOOL eligible;
		DWORD reasons;
		CheckIf(!message, E_POINTER);
		*message = NULL;
		Check(GetValidity(&eligible, &reasons));
		if(!eligible || !reasons)
		{
			hr = CopyElementString(NULL, message);
		}
		else if(reasons & TritonValidityCustomError)
		{
			hr = CopyElementString(Field().customError, message);
		}
		else
		{
			hr = E_UNEXPECTED;
			for(UINT i = 0; i < ARRAYSIZE(priority); ++i)
			{
				if(reasons & priority[i].reason)
				{
					UINT resource = priority[i].resource;
					if(TritonValidityBadInput == priority[i].reason && TritonFormControl::Date == Field().kind)
					{
						resource = IDS_TRITON_FIELD_DATE;
					}
					else if(TritonValidityTypeMismatch == priority[i].reason && !lstrcmpiW(Field().type, L"url"))
					{
						resource = IDS_TRITON_FIELD_URL;
					}
					PCWSTR text = NULL;
					const int length = LoadStringW(CDLLServer::m_pThis->m_hModule, resource,
						reinterpret_cast<PWSTR>(&text), 0);
					CheckIf(!length, HRESULT_FROM_WIN32(ERROR_RESOURCE_NAME_NOT_FOUND));
					*message = SysAllocStringLen(text, length);
					CheckAlloc(*message);
					hr = S_OK;
					break;
				}
			}
		}

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP CheckControlValidity (VARIANT_BOOL* valid)
	{
		return RunValidity(valid, false);
	}

	IFACEMETHODIMP ReportControlValidity (VARIANT_BOOL* valid)
	{
		return RunValidity(valid, true);
	}

	IFACEMETHODIMP CheckValidity (VARIANT_BOOL* valid)
	{
		return RunValidity(valid, false);
	}

	IFACEMETHODIMP ReportValidity (VARIANT_BOOL* valid)
	{
		return RunValidity(valid, true);
	}

	IFACEMETHODIMP GetFormDataSnapshot (IHTMLElement* submitter, ITritonFormDataSnapshot** snapshot)
	{
		HRESULT hr;
		TStackRef<CTritonHtmlElement> self(this);
		sysint field;
		CheckIf(!snapshot, E_POINTER);
		*snapshot = NULL;
		Check(ResolveSubmitter(submitter, false, field));
		hr = m_srContent->Forms()->GetFormDataSnapshot(Entry().iForm, field, snapshot);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP GetSubmittingFormDataSnapshot (ITritonFormDataSnapshot** snapshot)
	{
		HRESULT hr;
		CTritonDocument* document;
		CTritonFormData* data;
		CheckIf(!snapshot, E_POINTER);
		*snapshot = NULL;
		Check(LiveTarget(&document, false));
		data = document->DomEvents().SubmittingData(Entry().editId);
		CheckIfIgnore(!data, S_FALSE);
		hr = data->CopySnapshot(snapshot);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP RequestSubmit (IHTMLElement* submitter)
	{
		HRESULT hr;
		TStackRef<CTritonHtmlElement> self(this);
		sysint field;
		Check(ResolveSubmitter(submitter, true, field));
		// Submit verifies the button type and form owner, then applies its
		// validation, method, destination and data overrides.
		hr = m_srContent->Forms()->Submit(Entry().iForm, field, true, TritonEventSynthetic);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP submit ()
	{
		return m_srContent->Forms()->Submit(Entry().iForm, -1, false);
	}

	IFACEMETHODIMP reset ()
	{
		return m_srContent->Forms()->Reset(Entry().iForm);
	}

	IFACEMETHODIMP get_elements (IDispatch** ppElements);
	IFACEMETHODIMP get_options (IDispatch** ppOptions);
	IFACEMETHODIMP get_length (LONG* value);
	IFACEMETHODIMP get__newEnum (IUnknown** ppEnum);
	IFACEMETHODIMP item (VARIANT name, VARIANT ordinal, IDispatch** ppElement);
	HRESULT InvokeFormMember (DISPID id, WORD flags, DISPPARAMS* params, VARIANT* result);
	HRESULT InvokeInlineFrameMember (DISPID id, WORD flags, DISPPARAMS* params, VARIANT* result);

	IFACEMETHODIMP GetTypeInfoCount (UINT* pcTypeInfo);
	IFACEMETHODIMP GetTypeInfo (UINT, LCID, ITypeInfo** ppTypeInfo);
	IFACEMETHODIMP GetIDsOfNames (REFIID riid, LPOLESTR* ppwzNames, UINT cNames, LCID, DISPID* pDispIDs);
	IFACEMETHODIMP Invoke (DISPID dispid, REFIID riid, LCID, WORD wFlags, DISPPARAMS* pParams,
		VARIANT* pvResult, EXCEPINFO*, UINT*);
};

CTritonDomBinding::CTritonDomBinding (CTritonDomArena* arena, GumboNode* node) :
	m_node(NULL), m_next(NULL), scriptPin(false), lightweight(false)
{
	Bind(arena, node);
}

CTritonDomBinding::~CTritonDomBinding ()
{
	Unbind();
}

VOID CTritonDomBinding::Unbind ()
{
	if(m_arena)
	{
		CTritonDomBinding** link = &m_arena->bindings;
		while(*link != this)
		{
			link = &(*link)->m_next;
		}
		*link = m_next;
	}
}

VOID CTritonDomBinding::Bind (CTritonDomArena* arena, GumboNode* node)
{
	if(!(m_arena == arena) || m_node != node)
	{
		if(m_node && node && arena && m_arena->owner == static_cast<CTritonDomOwner*>(arena->owner))
		{
			NodeHeader(node).serial = NodeHeader(m_node).serial;
		}
		Unbind();
		m_arena.Set(arena);
		m_node = node;
		if(node && arena && arena->owner)
		{
			m_identity.generation = arena->owner->generation;
			m_identity.serial = NodeHeader(node).serial;
			m_identity.kind = arena->Detached() && GUMBO_NODE_DOCUMENT == node->type ? 11 : DomKind(node);
			Assert(m_identity.serial);
		}
		m_next = arena ? arena->bindings : NULL;
		m_detached.Set(m_next && arena->Detached() ? m_next->Projection() : NULL);
		if(arena)
		{
			arena->bindings = this;
		}
	}
}

CTritonDomBinding* CTritonDomBinding::Find (CTritonDomArena* arena, const GumboNode* node, bool light)
{
	for(CTritonDomBinding* binding = arena ? arena->bindings : NULL; binding; binding = binding->m_next)
	{
		if(binding->m_node == node && binding->lightweight == light)
		{
			return binding;
		}
	}
	return NULL;
}

IFACEMETHODIMP_(CTritonDomBinding*) CTritonDomBinding::GetBinding ()
{
	return this;
}

DISPID CTritonDomBinding::DomDispId (PCWSTR name)
{
	static const struct
	{
		PCWSTR name;
		DISPID id;
	} members[] = {
		{L"appendChild", DISPID_IHTMLDOMNODE_APPENDCHILD},
		{L"insertBefore", DISPID_IHTMLDOMNODE_INSERTBEFORE},
		{L"replaceChild", DISPID_IHTMLDOMNODE_REPLACECHILD},
		{L"removeChild", DISPID_IHTMLDOMNODE_REMOVECHILD},
		{L"cloneNode", DISPID_IHTMLDOMNODE_CLONENODE},
		{L"nodeValue", DISPID_IHTMLDOMNODE_NODEVALUE},
		{L"nodeType", DISPID_IHTMLDOMNODE_NODETYPE},
		{L"nodeName", DISPID_IHTMLDOMNODE_NODENAME},
		{L"parentNode", DISPID_IHTMLDOMNODE_PARENTNODE},
		{L"firstChild", DISPID_IHTMLDOMNODE_FIRSTCHILD},
		{L"lastChild", DISPID_IHTMLDOMNODE_LASTCHILD},
		{L"previousSibling", DISPID_IHTMLDOMNODE_PREVIOUSSIBLING},
		{L"nextSibling", DISPID_IHTMLDOMNODE_NEXTSIBLING},
		{L"childNodes", DISPID_IHTMLDOMNODE_CHILDNODES},
		{L"ownerDocument", DISPID_IHTMLDOMNODE2_OWNERDOCUMENT}
	};
	for(UINT i = 0; i < ARRAYSIZE(members); i++)
	{
		if(0 == lstrcmpiW(name, members[i].name))
		{
			return members[i].id;
		}
	}
	return DISPID_UNKNOWN;
}

static HRESULT GetNodeArgument (const VARIANT& argument, IHTMLDOMNode** node)
{
	IUnknown* object = VT_DISPATCH == argument.vt ? argument.pdispVal : (VT_UNKNOWN == argument.vt ? argument.punkVal : NULL);
	return object ? object->QueryInterface(node) : DISP_E_TYPEMISMATCH;
}

HRESULT CTritonDomBinding::InvokeDom (DISPID id, WORD flags, DISPPARAMS* args, VARIANT* result)
{
	HRESULT hr;
	TStackRef<IHTMLDOMNode> first;
	TStackRef<IHTMLDOMNode> second;
	TStackRef<IHTMLDOMNode> node;
	VARIANT missing = {0};
	CheckIf(!args, E_POINTER);
	if(DISPID_IHTMLDOMNODE_NODEVALUE == id && (flags & DISPATCH_PROPERTYPUT))
	{
		CheckIf(args->cArgs != 1 || !args->rgvarg, DISP_E_BADPARAMCOUNT);
		hr = put_nodeValue(args->rgvarg[0]);
		goto Cleanup;
	}
	if(flags & DISPATCH_METHOD)
	{
		if(DISPID_IHTMLDOMNODE_CLONENODE == id)
		{
			CheckIf(args->cArgs != 1 || !args->rgvarg, DISP_E_BADPARAMCOUNT);
			CheckIf(VT_BOOL != args->rgvarg[0].vt, DISP_E_TYPEMISMATCH);
			Check(cloneNode(args->rgvarg[0].boolVal, &node));
		}
		else if(DISPID_IHTMLDOMNODE_APPENDCHILD == id || DISPID_IHTMLDOMNODE_REMOVECHILD == id ||
			DISPID_IHTMLDOMNODE_INSERTBEFORE == id || DISPID_IHTMLDOMNODE_REPLACECHILD == id)
		{
			UINT required = DISPID_IHTMLDOMNODE_REPLACECHILD == id ? 2 : 1;
			UINT maximum = DISPID_IHTMLDOMNODE_INSERTBEFORE == id ? 2 : required;
			CheckIf(!args->rgvarg || args->cArgs < required || args->cArgs > maximum, DISP_E_BADPARAMCOUNT);
			Check(GetNodeArgument(args->rgvarg[args->cArgs - 1], &first));
			switch(id)
			{
			case DISPID_IHTMLDOMNODE_APPENDCHILD:
				Check(appendChild(first, &node));
				break;
			case DISPID_IHTMLDOMNODE_REMOVECHILD:
				Check(removeChild(first, &node));
				break;
			case DISPID_IHTMLDOMNODE_INSERTBEFORE:
				Check(insertBefore(first, args->cArgs == 2 ? args->rgvarg[0] : missing, &node));
				break;
			default:
				Check(GetNodeArgument(args->rgvarg[0], &second));
				Check(replaceChild(first, second, &node));
				break;
			}
		}
		else
		{
			hr = DISP_E_MEMBERNOTFOUND;
			goto Cleanup;
		}
		if(result)
		{
			VariantInit(result);
			result->vt = VT_DISPATCH;
			result->pdispVal = node.Detach();
		}
		goto Cleanup;
	}
	CheckIf(!(flags & DISPATCH_PROPERTYGET), DISP_E_MEMBERNOTFOUND);
	CheckIf(!result, E_POINTER);
	CheckIf(args->cArgs, DISP_E_BADPARAMCOUNT);
	VariantInit(result);
	switch(id)
	{
	case DISPID_IHTMLDOMNODE_NODEVALUE:
		hr = get_nodeValue(result);
		goto Cleanup;
	case DISPID_IHTMLDOMNODE_NODETYPE:
		Check(get_nodeType(&result->lVal));
		result->vt = VT_I4;
		goto Cleanup;
	case DISPID_IHTMLDOMNODE_NODENAME:
		Check(get_nodeName(&result->bstrVal));
		result->vt = VT_BSTR;
		goto Cleanup;
	case DISPID_IHTMLDOMNODE_CHILDNODES:
		Check(get_childNodes(&result->pdispVal));
		result->vt = VT_DISPATCH;
		goto Cleanup;
	case DISPID_IHTMLDOMNODE2_OWNERDOCUMENT:
		Check(get_ownerDocument(&result->pdispVal));
		result->vt = VT_DISPATCH;
		goto Cleanup;
	case DISPID_IHTMLDOMNODE_PARENTNODE:
		Check(get_parentNode(&node));
		break;
	case DISPID_IHTMLDOMNODE_FIRSTCHILD:
		Check(get_firstChild(&node));
		break;
	case DISPID_IHTMLDOMNODE_LASTCHILD:
		Check(get_lastChild(&node));
		break;
	case DISPID_IHTMLDOMNODE_PREVIOUSSIBLING:
		Check(get_previousSibling(&node));
		break;
	case DISPID_IHTMLDOMNODE_NEXTSIBLING:
		Check(get_nextSibling(&node));
		break;
	default:
		hr = DISP_E_MEMBERNOTFOUND;
		goto Cleanup;
	}
	result->vt = VT_DISPATCH;
	result->pdispVal = node.Detach();

Cleanup:
	return hr;
}

static CTritonDocument* AttachedDocument (CTritonDomArena* arena, const GumboNode* node)
{
	CTritonDocument* document = arena->owner ? arena->owner->document : NULL;
	if(document && document->GetTextContent()->DomArena() == arena)
	{
		while(node->parent)
		{
			node = node->parent;
		}
		if(node == document->GetTextContent()->DomTree()->document)
		{
			return document;
		}
	}
	return NULL;
}

static const GumboVector* DomChildren (const GumboNode* node)
{
	return GUMBO_NODE_DOCUMENT == node->type ? &node->v.document.children : IsElement(node) ? &node->v.element.children : NULL;
}

static GumboNode* DomChildAt (const GumboVector* children, size_t index)
{
	return children && index < children->length ? static_cast<GumboNode*>(children->data[index]) : NULL;
}

static bool ChoiceTag (const GumboNode* node, GumboTag tag);
static bool NativeTextTarget (CTritonDomArena* arena, const GumboNode* node, const GumboNode* fragment = NULL);
static bool LiveContainer (const GumboNode* node, const GumboNode* fragment = NULL);

// Only a detached native group can represent a staged fragment. A retired
// page also has a document node, and script groups use basic adapters.
const GumboNode* CTritonDomArena::NativeFragmentRoot () const
{
	return Detached() && !Basic() && m_root && GUMBO_NODE_DOCUMENT == m_root->type ? m_root : NULL;
}

static HRESULT CheckFragmentEdit (CTritonDomArena* arena)
{
	HRESULT hr = S_OK;
	CheckIf(!arena->owner || arena->owner->thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CTritonDocument* document = arena->owner->document;
	CTritonTextContent* content = document ? document->GetTextContent() : NULL;
	CheckIf(!content || !content->DomArena() ||
		content->DomArena()->owner != static_cast<CTritonDomOwner*>(arena->owner), OLE_E_NOCONNECTION);
	CheckIf(!document->CanWriteNativeDom(), E_ACCESSDENIED);

Cleanup:
	return hr;
}

// Attribute and character edits can change data cached by the detached
// projection. Publish all bindings together, or let the caller undo the edit.
static HRESULT RefreshFragment (CTritonDomArena* arena)
{
	HRESULT hr;
	CTritonDomMoves moves;
	Check(moves.Split(arena));
	Check(moves.Prepare(NULL));
	moves.Commit(NULL);

Cleanup:
	return hr;
}

static HRESULT ReplaceLiveCharacters (CTritonDocument* document, CTritonDomArena* arena, GumboNode* node,
	BSTR value, bool native)
{
	HRESULT hr;
	CTritonDomEditScope storage(arena);
	CTritonDomMoves moves;
	PCSTR replacement;
	PCSTR previous = node->v.text.text;
	Check(arena->CopyUtf8(value, &replacement));
	CheckIf(!arena->Permitted(), E_ABORT);
	node->v.text.text = replacement;
	hr = native ? document->ProjectNativeEdit(moves) : document->ProjectLiveEdit(moves);
	if(FAILED(hr))
	{
		node->v.text.text = previous;
	}

Cleanup:
	return hr;
}

static HRESULT CheckMutation (CTritonDomArena* arena, GumboNode* node, CTritonDocument** document,
	bool* live = NULL, const GumboNode** fragment = NULL)
{
	HRESULT hr = S_OK;
	CheckIf(!arena->owner || arena->owner->thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	*document = AttachedDocument(arena, node);
	if(*document)
	{
		if(live && (*document)->CanWriteNativeDom())
		{
			*live = true;
		}
		else
		{
			Check((*document)->CheckDomEdit());
		}
	}
	else
	{
		CheckIf(!arena->owner->document, OLE_E_NOCONNECTION);
		while(node->parent)
		{
			node = node->parent;
		}
		if(GUMBO_NODE_DOCUMENT == node->type && !arena->Basic())
		{
			CheckIf(!fragment || arena->NativeFragmentRoot() != node, OLE_E_NOCONNECTION);
			Check(CheckFragmentEdit(arena));
			*fragment = node;
		}
	}

Cleanup:
	return hr;
}

static VOID BindDomChildren (GumboNode* parent, const GumboVector& children)
{
	if(GUMBO_NODE_DOCUMENT == parent->type)
	{
		parent->v.document.children = children;
	}
	else
	{
		parent->v.element.children = children;
	}
	for(UINT i = 0; i < children.length; i++)
	{
		GumboNode* child = static_cast<GumboNode*>(children.data[i]);
		child->parent = parent;
		child->index_within_parent = i;
	}
}

UINT TritonDomDepth (const GumboNode* node)
{
	UINT depth = 1;
	const GumboVector* children = DomChildren(node);
	if(children)
	{
		for(UINT i = 0; i < children->length; i++)
		{
			UINT child = TritonDomDepth(DomChildAt(children, i));
			depth = max(depth, child + 1);
		}
	}
	return depth;
}

static VOID IncludeDomTextBounds (const CTritonTextContent& content, const GumboNode* node, UINT& first, UINT& last)
{
	if(node)
	{
		sysint element = content.FindDomElement(node);
		if(element >= 0)
		{
			UINT start;
			UINT end;
			content.TextBounds(element, start, end);
			first = min(first, start);
			last = max(last, end);
		}
	}
}

static HRESULT CloneDomNode (CTritonDomArena* arena, const GumboNode* source, bool deep, bool copyText,
	GumboNode** result, const CTritonDocument* live = NULL, const CTritonDomMoves* filter = NULL);

#include "TritonDomMoves.inl"

static HRESULT MutateDomChildren (CTritonDomArena* arena, GumboNode* parent, GumboNode* add, GumboNode* remove,
	GumboNode* before, CTritonDomArena* source = NULL)
{
	HRESULT hr;
	CTritonDomEditScope destinationScope(arena);
	CTritonDomArena* from = source ? source : arena;
	CTritonDomEditScope sourceScope(from);
	CTritonDocument::DomEditSnapshot snapshot;
	CTritonDocument* document = NULL;
	CTritonDocument* origin = NULL;
	GumboVector next = {0};
	GumboVector other = {0};
	GumboVector current;
	GumboVector previousOrigin = {0};
	GumboNode* oldParent = add ? add->parent : NULL;
	GumboNode* original = add;
	bool joined = false;
	bool separate = oldParent && oldParent != parent;
	CheckIf(!arena->owner || from->owner != static_cast<CTritonDomOwner*>(arena->owner), E_INVALIDARG);
	CheckIf(arena->Basic() || from->Basic(), E_ACCESSDENIED);
	CheckIf(!IsElement(parent) || IsVoidElement(parent->v.element), E_INVALIDARG);
	CheckIf((remove && remove->parent != parent) || (before && before->parent != parent), E_INVALIDARG);
	CheckIf(oldParent && !IsElement(oldParent), E_INVALIDARG);
	Check(CheckMutation(arena, parent, &document));
	if(separate)
	{
		Check(CheckMutation(from, oldParent, &origin));
	}
	if(add)
	{
		CheckIf(add->type == GUMBO_NODE_DOCUMENT, E_INVALIDARG);
		UINT ancestors = 0;
		for(GumboNode* ancestor = parent; ancestor; ancestor = ancestor->parent)
		{
			CheckIf(add == ancestor, E_INVALIDARG);
			ancestors++;
		}
		CheckIf(ancestors + TritonDomDepth(add) > 256, HRESULT_FROM_WIN32(ERROR_STACK_OVERFLOW));
		CheckIfIgnore(add == before || add == remove, S_OK);
	}
	if(document && add && from != arena)
	{
		CheckIf(!from->Detached(), E_INVALIDARG);
		Check(snapshot.moves.Join(arena, from, add, &add));
		joined = true;
	}
	if(!document)
	{
		document = origin;
	}
	if(document)
	{
		const CTritonTextContent& content = *document->GetTextContent();
		sysint body = content.GetBodyIndex();
		CheckIf(body >= 0 && (content.GetElement(body).node == remove || content.GetElement(body).node == add), E_INVALIDARG);
	}
	current = parent->v.element.children;
	next.capacity = current.length + (add ? 1 : 0);
	if(next.capacity)
	{
		next.data = static_cast<void**>(arena->Allocate(next.capacity * sizeof(void*)));
		CheckAlloc(next.data);
	}
	for(UINT i = 0; i < current.length; i++)
	{
		GumboNode* child = DomChildAt(&current, i);
		if(add && child == before)
		{
			next.data[next.length++] = add;
		}
		if(child != add && child != remove)
		{
			next.data[next.length++] = child;
		}
	}
	if(add && !before)
	{
		next.data[next.length++] = add;
	}
	if(separate)
	{
		previousOrigin = oldParent->v.element.children;
		other.capacity = previousOrigin.length - 1;
		if(other.capacity)
		{
			other.data = static_cast<void**>(from->Allocate(other.capacity * sizeof(void*)));
			CheckAlloc(other.data);
		}
		for(UINT i = 0; i < previousOrigin.length; i++)
		{
			if(previousOrigin.data[i] != original)
			{
				other.data[other.length++] = previousOrigin.data[i];
			}
		}
	}
	UINT first = 0;
	UINT last = 0;
	if(document)
	{
		const CTritonTextContent& content = *document->GetTextContent();
		first = content.GetTextLength();
		IncludeDomTextBounds(content, remove, first, last);
		IncludeDomTextBounds(content, add, first, last);
		if(!remove)
		{
			UINT start = first;
			UINT finish = last;
			IncludeDomTextBounds(content, before ? before : parent, start, finish);
			UINT at = before ? start : finish;
			first = min(first, at);
			last = max(last, at);
		}
		last = max(first, last);
	}
	Check(snapshot.Capture(document));
	if(separate)
	{
		BindDomChildren(oldParent, other);
		if(joined)
		{
			original->parent = NULL;
			original->index_within_parent = 0;
		}
	}
	BindDomChildren(parent, next);
	if(remove)
	{
		remove->parent = NULL;
		remove->index_within_parent = 0;
	}
	hr = snapshot.moves.Split(arena, from, joined ? original : NULL);
	if(SUCCEEDED(hr))
	{
		if(document)
		{
			hr = document->ProjectDomEdit(first, last, snapshot, oldParent && from == arena ? add : NULL);
		}
		else
		{
			hr = snapshot.moves.Prepare(NULL);
			if(SUCCEEDED(hr))
			{
				snapshot.moves.Commit(NULL);
			}
		}
	}
	if(FAILED(hr))
	{
		BindDomChildren(parent, current);
		if(separate)
		{
			BindDomChildren(oldParent, previousOrigin);
		}
		else if(add && !oldParent)
		{
			add->parent = NULL;
			add->index_within_parent = 0;
		}
	}
	else
	{
		arena->Free(current.data);
		from->Free(previousOrigin.data);
		next.data = NULL;
		other.data = NULL;
	}

Cleanup:
	arena->Free(next.data);
	from->Free(other.data);
	return hr;
}

HRESULT CTritonDomBinding::ChangeChildren (IHTMLDOMNode* add, IHTMLDOMNode* remove, IHTMLDOMNode* before)
{
	HRESULT hr;
	TStackRef<ITritonDomBinding> added;
	TStackRef<ITritonDomBinding> removed;
	TStackRef<ITritonDomBinding> reference;
	TStackRef<CTritonDomArena> arena(m_arena);
	GumboNode* parent = m_node;
	CheckIf(!arena->owner || arena->owner->thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	if(add)
	{
		Check(add->QueryInterface(&added));
	}
	if(remove)
	{
		Check(remove->QueryInterface(&removed));
	}
	if(before)
	{
		Check(before->QueryInterface(&reference));
	}
	CheckIfIgnore(m_arena != static_cast<CTritonDomArena*>(arena) || parent != m_node, E_ABORT);
	CTritonDomBinding* child = added ? added->GetBinding() : NULL;
	CTritonDomBinding* oldChild = removed ? removed->GetBinding() : NULL;
	CTritonDomBinding* anchor = reference ? reference->GetBinding() : NULL;
	CheckIf((child && child->Arena()->owner != static_cast<CTritonDomOwner*>(arena->owner)) ||
		(oldChild && oldChild->Arena() != arena) || (anchor && anchor->Arena() != arena), E_INVALIDARG);
	CTritonDocument* document = AttachedDocument(arena, parent);
	// A group has no option index. Only direct removal by identity gets
	// the select edit path. Generic insertion and replacement stay guarded.
	if(!child && oldChild && !anchor && ChoiceTag(parent, GUMBO_TAG_SELECT) &&
		ChoiceTag(oldChild->Node(), GUMBO_TAG_OPTGROUP) && (arena->Detached() || (document && document->CanWriteNativeDom())))
	{
		TritonLiveBatch batch = {0};
		hr = EditTritonNode(batch, this, NULL, oldChild, NULL, false, NULL, NativeGroupEdit);
		goto Cleanup;
	}
	if((document && document->CanWriteNativeDom()) || arena->NativeFragmentRoot() ||
		(child && child->Arena()->NativeFragmentRoot()))
	{
		TritonLiveBatch batch = {0};
		hr = EditTritonNode(batch, this, child, oldChild, anchor, false, NULL, NativeNodeEdit);
		goto Cleanup;
	}
	hr = MutateDomChildren(arena, parent, child ? child->Node() : NULL, oldChild ? oldChild->Node() : NULL,
		anchor ? anchor->Node() : NULL, child ? child->Arena() : static_cast<CTritonDomArena*>(arena));

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDomBinding::appendChild (IHTMLDOMNode* child, IHTMLDOMNode** result)
{
	HRESULT hr;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(!child, E_INVALIDARG);
	Check(ChangeChildren(child, NULL, NULL));
	SetInterface(*result, child);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDomBinding::insertBefore (IHTMLDOMNode* child, VARIANT before, IHTMLDOMNode** result)
{
	HRESULT hr;
	TStackRef<IHTMLDOMNode> reference;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(!child, E_INVALIDARG);
	if(VT_DISPATCH == before.vt && before.pdispVal)
	{
		Check(before.pdispVal->QueryInterface(&reference));
	}
	else if(VT_UNKNOWN == before.vt && before.punkVal)
	{
		Check(before.punkVal->QueryInterface(&reference));
	}
	else
	{
		CheckIf(VT_EMPTY != before.vt && VT_NULL != before.vt && VT_DISPATCH != before.vt && VT_UNKNOWN != before.vt &&
			(VT_ERROR != before.vt || DISP_E_PARAMNOTFOUND != before.scode), DISP_E_TYPEMISMATCH);
	}
	Check(ChangeChildren(child, NULL, reference));
	SetInterface(*result, child);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDomBinding::removeChild (IHTMLDOMNode* child, IHTMLDOMNode** result)
{
	HRESULT hr;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(!child, E_INVALIDARG);
	Check(ChangeChildren(NULL, child, NULL));
	SetInterface(*result, child);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDomBinding::replaceChild (IHTMLDOMNode* child, IHTMLDOMNode* oldChild, IHTMLDOMNode** result)
{
	HRESULT hr;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(!child || !oldChild, E_INVALIDARG);
	Check(ChangeChildren(child, oldChild, oldChild));
	SetInterface(*result, oldChild);

Cleanup:
	return hr;
}

static HRESULT CopyDomBytes (CTritonDomArena* arena, PCSTR bytes, SIZE_T length, PCSTR* result)
{
	PSTR copy = static_cast<PSTR>(arena->Allocate(length + 1));
	if(!copy)
	{
		return E_OUTOFMEMORY;
	}
	if(length)
	{
		CopyMemory(copy, bytes, length);
	}
	*result = copy;
	return S_OK;
}

static PSTR DomNodeTail (GumboNode* node)
{
	return reinterpret_cast<PSTR>(node + 1);
}

VOID CTritonDomArena::FreeNodeText (GumboNode* node, PCSTR text)
{
	// A clone's inline text stays charged to the node until the node itself is reclaimed.
	if(text != DomNodeTail(node))
	{
		Free(const_cast<PSTR>(text));
	}
}

static HRESULT CloneDomNode (CTritonDomArena* arena, const GumboNode* source, bool deep, bool copyText,
	GumboNode** result, const CTritonDocument* live, const CTritonDomMoves* filter)
{
	HRESULT hr = S_OK;
	// A short opening token or initial text can share its node's allocation.
	// Never embed vectors or shared attribute strings. Their owners can
	// change independently. Large text stays separately reclaimable on edit.
	bool elementNode = IsElement(source);
	bool textNode = !elementNode && GUMBO_NODE_DOCUMENT != source->type;
	SIZE_T length = elementNode ? source->v.element.original_tag.length :
		(textNode ? TStrLenChecked(source->v.text.text) : 0);
	SIZE_T tail = (elementNode && length <= 64) || (textNode && length <= 32) ? length + 1 : 0;
	GumboNode* node = static_cast<GumboNode*>(arena->Allocate(sizeof(GumboNode) + tail));
	CheckAlloc(node);
	*node = *source;
	node->parent = NULL;
	node->index_within_parent = 0;
	if(tail)
	{
		PSTR bytes = DomNodeTail(node);
		if(length)
			CopyMemory(bytes, elementNode ? source->v.element.original_tag.data : source->v.text.text, length);
		bytes[length] = 0;
		if(elementNode)
			node->v.element.original_tag.data = bytes;
		else
			node->v.text.text = bytes;
	}
	if(GUMBO_NODE_DOCUMENT == source->type)
	{
		CheckIf(!arena->Detached(), E_INVALIDARG);
		ZeroMemory(&node->v.document, sizeof(node->v.document));
	}
	else if(IsElement(source))
	{
		const GumboVector& attrs = source->v.element.attributes;
		if(attrs.length)
		{
			node->v.element.attributes.data = static_cast<void**>(arena->Allocate(attrs.length * sizeof(void*)));
			CheckAlloc(node->v.element.attributes.data);
			CopyMemory(node->v.element.attributes.data, attrs.data, attrs.length * sizeof(void*));
			node->v.element.attributes.capacity = attrs.length;
		}
		else
		{
			ZeroMemory(&node->v.element.attributes, sizeof(node->v.element.attributes));
		}
		if(copyText)
		{
			GumboElement& element = node->v.element;
			if(!tail)
			{
				Check(CopyDomBytes(arena, element.original_tag.data, length, &element.original_tag.data));
			}
			ZeroMemory(&element.original_end_tag, sizeof(element.original_end_tag));
			element.start_pos.offset = arena->NextTextPosition();
			for(UINT i = 0; i < attrs.length; i++)
			{
				GumboAttribute* attribute = static_cast<GumboAttribute*>(arena->Allocate(sizeof(GumboAttribute)));
				CheckAlloc(attribute);
				const GumboAttribute* old = static_cast<const GumboAttribute*>(attrs.data[i]);
				attribute->attr_namespace = old->attr_namespace;
				Check(CopyDomBytes(arena, old->name, TStrLenChecked(old->name), &attribute->name));
				Check(CopyDomBytes(arena, old->value, TStrLenChecked(old->value), &attribute->value));
				element.attributes.data[i] = attribute;
			}
		}
		// Only DOM clones capture reflected attributes. Editor imports and splits
		// copy the authored attributes and never inherit presentation state.
		PCSTR open = NULL;
		if(EffectiveOpen(live, source, open))
		{
			const GumboAttribute* original = gumbo_get_attribute(&attrs, "open");
			if(open != (original ? original->value : NULL))
			{
				CStackBSTR name(SLP(L"open"));
				CStackBSTR value;
				VARIANT_BOOL removed;
				CheckAlloc(name);
				if(open)
				{
					Check(TritonUtf8ToBstr(open, TStrLenChecked(open), &value));
				}
				Check(WriteDomAttribute(arena, node, name, value, 0, open ? NULL : &removed));
			}
		}
	}
	if(IsElement(source) || GUMBO_NODE_DOCUMENT == source->type)
	{
		const GumboVector& children = *DomChildren(source);
		GumboVector copied = {0};
		if(deep && children.length)
		{
			copied.data = static_cast<void**>(arena->Allocate(children.length * sizeof(void*)));
			CheckAlloc(copied.data);
			copied.capacity = children.length;
			for(UINT i = 0; i < children.length; i++)
			{
				GumboNode* child;
				GumboNode* original = DomChildAt(&children, i);
				if(filter && !filter->Includes(source, original))
				{
					continue;
				}
				Check(CloneDomNode(arena, original, true, copyText, &child, live, filter));
				copied.data[copied.length++] = child;
			}
		}
		BindDomChildren(node, copied);
	}
	else
	{
		node->v.text.start_pos.offset = arena->NextTextPosition();
		if(!tail)
		{
			Check(CopyDomBytes(arena, source->v.text.text, length, &node->v.text.text));
		}
		if(copyText)
		{
			ZeroMemory(&node->v.text.original_text, sizeof(node->v.text.original_text));
		}
	}
	*result = node;

Cleanup:
	return hr;
}

HRESULT ImportTritonDomNode (CTritonDomArena* arena, const GumboNode* source, GumboNode** node)
{
	return CloneDomNode(arena, source, true, true, node);
}

HRESULT CloneTritonDomTree (const GumboOutput* source, CTritonDomArena** result, GumboOutput** tree)
{
	HRESULT hr;
	TStackRef<CTritonDomArena> arena;
	HANDLE heap = HeapCreate(0, 0, 0);

	CheckIfGetLastError(!heap);
	arena.Attach(__new CTritonDomArena(heap, 0, NULL));
	CheckAlloc(arena);
	heap = NULL;

	GumboOutput* copy = static_cast<GumboOutput*>(arena->Allocate(sizeof(GumboOutput)));
	CheckAlloc(copy);

	GumboNode* document = static_cast<GumboNode*>(arena->Allocate(sizeof(GumboNode)));
	CheckAlloc(document);
	*document = *source->document;
	copy->document = document;

	GumboDocument& metadata = document->v.document;
	PCSTR* fields[] = {&metadata.name, &metadata.public_identifier, &metadata.system_identifier};

	for(UINT i = 0; i < ARRAYSIZE(fields); i++)
	{
		if(*fields[i])
		{
			Check(CopyDomBytes(arena, *fields[i], TStrLenChecked(*fields[i]), fields[i]));
		}
	}

	const GumboVector& children = source->document->v.document.children;
	metadata.children.data = static_cast<void**>(arena->Allocate(children.length * sizeof(void*)));
	CheckAlloc(metadata.children.data);
	metadata.children.capacity = children.length;
	for(UINT i = 0; i < children.length; i++)
	{
		GumboNode* old = DomChildAt(&children, i);
		GumboNode* child;
		Check(ImportTritonDomNode(arena, old, &child));
		metadata.children.data[i] = child;
		child->parent = document;
		child->index_within_parent = i;
		if(old == source->root)
		{
			copy->root = child;
		}
	}
	CheckIf(!copy->root, E_UNEXPECTED);
	*tree = copy;
	*result = arena.Detach();
	hr = S_OK;

Cleanup:
	if(heap)
	{
		HeapDestroy(heap);
	}
	return hr;
}

HRESULT CloneTritonDomShell (CTritonDomArena* arena, const GumboNode* source, GumboNode** result)
{
	HRESULT hr;
	GumboNode* shell;
	Check(CloneDomNode(arena, source, false, false, &shell));
	shell->v.element.start_pos.offset = arena->NextTextPosition();
	GumboVector& attributes = shell->v.element.attributes;
	UINT kept = 0;
	for(UINT i = 0; i < attributes.length; i++)
	{
		GumboAttribute* attribute = static_cast<GumboAttribute*>(attributes.data[i]);
		if(0 != lstrcmpiA(attribute->name, "id"))
		{
			attributes.data[kept++] = attribute;
		}
	}
	attributes.length = kept;
	*result = shell;

Cleanup:
	return hr;
}

HRESULT CreateTritonEditText (CTritonDomArena* arena, BSTR value, GumboNode** result)
{
	HRESULT hr;
	GumboNode* node = static_cast<GumboNode*>(arena->Allocate(sizeof(GumboNode)));
	CheckAlloc(node);
	node->type = GUMBO_NODE_TEXT;
	node->v.text.start_pos.offset = arena->NextTextPosition();
	Check(arena->CopyUtf8(value, &node->v.text.text));
	*result = node;
	node = NULL;

Cleanup:
	arena->Free(node);
	return hr;
}

IFACEMETHODIMP CTritonDomBinding::cloneNode (VARIANT_BOOL deep, IHTMLDOMNode** result)
{
	HRESULT hr;
	TStackRef<CTritonDomArena> group;
	GumboNode* clone;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(m_arena->NewGroup(&group));
	Check(CloneDomNode(group, m_node, deep != VARIANT_FALSE, true, &clone, AttachedDocument(m_arena, m_node)));
	group->SetRoot(clone);
	hr = CreateBoundNode(group, clone, result);

Cleanup:
	return hr;
}

static HRESULT InsertNativeMarkup (CTritonDomArena* arena, GumboNode* parent, GumboNode* before,
	bool inner, bool replace, BSTR text);

static HRESULT ReplaceDomMarkup (CTritonDomArena* arena, GumboNode* node, PCWSTR placement, BSTR value, bool html)
{
	HRESULT hr;
	if(!arena->owner || arena->owner->thread != GetCurrentThreadId())
	{
		return RPC_E_WRONG_THREAD;
	}
	CTritonDomEditScope storage(arena);
	CTritonDocument::DomEditSnapshot snapshot;
	TArray<GumboNode*> children;
	CTritonDocument* document;
	GumboNode* parent = node;
	GumboVector previous;
	GumboVector replacement = {0};
	UINT index = 0;
	UINT remove = 0;
	bool atEnd = false;
	if(!placement)
	{
		remove = node->v.element.children.length;
	}
	else if(0 == lstrcmpiW(placement, L"beforeend"))
	{
		index = node->v.element.children.length;
		atEnd = true;
	}
	else if(0 != lstrcmpiW(placement, L"afterbegin"))
	{
		parent = node->parent;
		// A top-level staged sibling has a document node as its parent.
		CheckIf(!parent || (!IsElement(parent) && parent != arena->NativeFragmentRoot()), E_INVALIDARG);
		index = static_cast<UINT>(node->index_within_parent);
		if(0 == lstrcmpiW(placement, L"replace"))
		{
			CheckIf(GUMBO_TAG_BODY == node->v.element.tag || GUMBO_TAG_FRAMESET == node->v.element.tag, E_INVALIDARG);
			remove = 1;
		}
		else if(0 == lstrcmpiW(placement, L"afterend"))
		{
			index++;
			atEnd = true;
		}
		else if(0 != lstrcmpiW(placement, L"beforebegin"))
		{
			hr = E_INVALIDARG;
			goto Cleanup;
		}
	}
	CheckIf(IsElement(parent) && IsVoidElement(parent->v.element), E_INVALIDARG);
	bool nativeLive = false;
	const GumboNode* fragment = NULL;
	Check(CheckMutation(arena, parent, &document, &nativeLive, &fragment));
	if((nativeLive || fragment) && html)
	{
		GumboNode* before = placement ? DomChildAt(DomChildren(parent), index) : NULL;
		hr = InsertNativeMarkup(arena, parent, before, !placement, placement && remove != 0, value);
		goto Cleanup;
	}
	CheckIf((nativeLive || fragment) && !NativeTextTarget(arena, parent, fragment), E_ACCESSDENIED);
	if((nativeLive || fragment) && placement)
	{
		// Adjacent text is one literal node, even for markup and line feeds.
		CheckIfIgnore(!SysStringLen(value), S_OK);
		CheckIf(SysStringLen(value) > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		GumboNode* text = static_cast<GumboNode*>(arena->Allocate(sizeof(GumboNode)));
		CheckAlloc(text);
		text->type = GUMBO_NODE_TEXT;
		text->v.text.start_pos.offset = arena->NextTextPosition();
		Check(arena->CopyUtf8(value, &text->v.text.text));
		Check(children.Append(text));
	}
	else
	{
		Check(ParseTritonDomChildren(arena, value, html, parent, children, NULL != fragment));
	}
	CheckIfIgnore(!children.Length() && !remove, S_OK);
	UINT depth = 0;
	for(GumboNode* ancestor = parent; ancestor; ancestor = ancestor->parent)
	{
		depth++;
	}
	for(sysint i = 0; i < children.Length(); i++)
	{
		CheckIf(TritonDomDepth(children[i]) + depth > 256, HRESULT_FROM_WIN32(ERROR_STACK_OVERFLOW));
	}
	previous = *DomChildren(parent);
	replacement.length = previous.length - remove + children.Length();
	if(replacement.length)
	{
		replacement.capacity = replacement.length;
		replacement.data = static_cast<void**>(arena->Allocate(replacement.length * sizeof(void*)));
		CheckAlloc(replacement.data);
		if(index)
		{
			CopyMemory(replacement.data, previous.data, index * sizeof(void*));
		}
		if(children.Length())
		{
			CopyMemory(replacement.data + index, &children[0], children.Length() * sizeof(void*));
		}
		if(previous.length > index + remove)
		{
			CopyMemory(replacement.data + index + children.Length(), previous.data + index + remove,
				(previous.length - index - remove) * sizeof(void*));
		}
	}
	UINT first = 0;
	UINT last = 0;
	if(document && !nativeLive)
	{
		const CTritonTextContent& content = *document->GetTextContent();
		content.TextBounds(content.FindDomElement(node), first, last);
		if(!remove)
		{
			first = last = atEnd ? last : first;
		}
		Check(snapshot.Capture(document));
	}
	for(UINT i = index; i < index + remove; i++)
	{
		GumboNode* child = DomChildAt(&previous, i);
		child->parent = NULL;
		child->index_within_parent = 0;
	}
	BindDomChildren(parent, replacement);
	if(document && !nativeLive)
	{
		hr = document->ProjectDomEdit(first, last, snapshot);
	}
	else
	{
		hr = snapshot.moves.Split(arena);
		if(SUCCEEDED(hr) && nativeLive)
		{
			hr = document->ProjectNativeEdit(snapshot.moves);
		}
		else if(SUCCEEDED(hr))
		{
			hr = snapshot.moves.Prepare(NULL);
			if(SUCCEEDED(hr))
			{
				snapshot.moves.Commit(NULL);
			}
		}
	}
	if(FAILED(hr))
	{
		BindDomChildren(parent, previous);
	}
	else
	{
		arena->Free(previous.data);
		replacement.data = NULL;
	}

Cleanup:
	arena->Free(replacement.data);
	return hr;
}

IFACEMETHODIMP CTritonDomBinding::removeNode (VARIANT_BOOL deep, IHTMLDOMNode** result)
{
	HRESULT hr;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(!m_arena->owner || m_arena->owner->thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(m_node->parent && !IsElement(m_node->parent), E_INVALIDARG);
	CTritonDocument* document = AttachedDocument(m_arena, m_node);
	if(deep && m_node->parent && ((document && document->CanWriteNativeDom()) || m_arena->NativeFragmentRoot()))
	{
		TStackRef<IHTMLDOMNode> parent;
		Check(get_parentNode(&parent));
		CheckIf(!parent, E_INVALIDARG);
		hr = parent->removeChild(this, result);
		goto Cleanup;
	}
	const GumboVector* children = DomChildren(m_node);
	CheckIf(!deep && children && children->length, E_NOTIMPL);
	if(m_node->parent)
	{
		Check(MutateDomChildren(m_arena, m_node->parent, NULL, m_node, NULL));
	}
	SetInterface(*result, static_cast<IHTMLDOMNode*>(this));
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDomBinding::swapNode (IHTMLDOMNode*, IHTMLDOMNode** result)
{
	if(result)
	{
		*result = NULL;
	}
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonDomBinding::replaceNode (IHTMLDOMNode* child, IHTMLDOMNode** result)
{
	HRESULT hr;
	TStackRef<IHTMLDOMNode> parent;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(get_parentNode(&parent));
	CheckIf(!parent, E_INVALIDARG);
	hr = parent->replaceChild(child, this, result);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDomBinding::get_nodeType (LONG* type)
{
	if(!type)
	{
		return E_POINTER;
	}
	*type = m_identity.kind;
	return S_OK;
}

IFACEMETHODIMP CTritonDomBinding::get_nodeName (BSTR* name)
{
	HRESULT hr;
	TStackRef<IHTMLElement> element;
	CheckIf(!name, E_POINTER);
	*name = NULL;
	if(m_arena->Basic() || lightweight || m_identity.kind == 11)
	{
		hr = ReadTritonNodeName(m_node, name);
		goto Cleanup;
	}
	if(IsElement(m_node))
	{
		Check(static_cast<IHTMLDOMNode*>(this)->QueryInterface(&element));
		hr = element->get_tagName(name);
	}
	else
	{
		*name = SysAllocString(GUMBO_NODE_COMMENT == m_node->type ? L"#comment" : L"#text");
		CheckAlloc(*name);
		hr = S_OK;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDomBinding::get_nodeValue (VARIANT* value)
{
	HRESULT hr = S_OK;
	CheckIf(!value, E_POINTER);
	VariantInit(value);
	value->vt = VT_NULL;
	if(!DomChildren(m_node))
	{
		Check(TritonUtf8ToBstr(m_node->v.text.text, TStrLenChecked(m_node->v.text.text), &value->bstrVal));
		value->vt = VT_BSTR;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDomBinding::put_nodeValue (VARIANT value)
{
	HRESULT hr;
	if(!m_arena->owner || m_arena->owner->thread != GetCurrentThreadId())
	{
		return RPC_E_WRONG_THREAD;
	}
	CTritonDomEditScope storage(m_arena);
	CTritonDocument::DomEditSnapshot snapshot;
	CTritonDocument* document = NULL;
	VARIANT converted = {0};
	PCSTR text;
	CheckIfIgnore(DomChildren(m_node), S_OK);
	CheckIf(m_arena->Basic() && !m_arena->owner->guard, E_ACCESSDENIED);
	bool native = false;
	const GumboNode* fragment = NULL;
	Check(CheckMutation(m_arena, m_node, &document, &native, &fragment));
	if(native || fragment)
	{
		CheckIf((m_node->type != GUMBO_NODE_TEXT && m_node->type != GUMBO_NODE_WHITESPACE) ||
			!LiveContainer(m_node->parent, fragment), E_ACCESSDENIED);
	}
	if(VT_NULL != value.vt && VT_EMPTY != value.vt)
	{
		Check(VariantChangeType(&converted, &value, VARIANT_NOVALUEPROP, VT_BSTR));
	}
	if(native)
	{
		hr = ReplaceLiveCharacters(document, m_arena, m_node, converted.bstrVal, true);
		goto Cleanup;
	}
	Check(snapshot.Capture(document));
	Check(m_arena->CopyUtf8(converted.bstrVal, &text));
	PCSTR previous = m_node->v.text.text;
	UINT sourcePosition = m_node->v.text.start_pos.offset;
	UINT first = 0;
	UINT last = 0;
	if(document)
	{
		document->GetTextContent()->TextNodeBounds(sourcePosition, first, last);
	}
	CheckIf(!m_arena->Permitted(), E_ABORT);
	m_node->v.text.text = text;
	m_node->v.text.start_pos.offset = m_arena->NextTextPosition();
	if(fragment)
	{
		hr = RefreshFragment(m_arena);
	}
	else
	{
		hr = document ? document->ProjectDomEdit(first, last, snapshot) : S_OK;
	}
	if(FAILED(hr))
	{
		m_node->v.text.text = previous;
		m_node->v.text.start_pos.offset = sourcePosition;
		m_arena->Free(const_cast<PSTR>(text));
	}

Cleanup:
	VariantClear(&converted);
	return hr;
}

IFACEMETHODIMP CTritonDomBinding::get_parentNode (IHTMLDOMNode** result)
{
	return CreateBoundNode(m_arena, m_node->parent && (IsElement(m_node->parent) || m_arena->Detached()) ? m_node->parent : NULL, result);
}

IFACEMETHODIMP CTritonDomBinding::hasChildNodes (VARIANT_BOOL* children)
{
	if(!children)
	{
		return E_POINTER;
	}
	const GumboVector* list = DomChildren(m_node);
	*children = list && list->length ? VARIANT_TRUE : VARIANT_FALSE;
	return S_OK;
}

IFACEMETHODIMP CTritonDomBinding::get_firstChild (IHTMLDOMNode** result)
{
	return CreateBoundNode(m_arena, DomChildAt(DomChildren(m_node), 0), result);
}

IFACEMETHODIMP CTritonDomBinding::get_lastChild (IHTMLDOMNode** result)
{
	const GumboVector* list = DomChildren(m_node);
	return CreateBoundNode(m_arena, list && list->length ? DomChildAt(list, list->length - 1) : NULL, result);
}

HRESULT CTritonDomBinding::GetSibling (bool next, IHTMLDOMNode** result)
{
	GumboNode* parent = m_node->parent;
	GumboNode* sibling = NULL;
	if(parent && (next || m_node->index_within_parent))
	{
		const GumboVector* list = GUMBO_NODE_DOCUMENT == parent->type ? &parent->v.document.children : DomChildren(parent);
		sibling = DomChildAt(list, next ? m_node->index_within_parent + 1 : m_node->index_within_parent - 1);
	}
	return CreateBoundNode(m_arena, sibling, result);
}

IFACEMETHODIMP CTritonDomBinding::get_previousSibling (IHTMLDOMNode** result)
{
	return GetSibling(false, result);
}

IFACEMETHODIMP CTritonDomBinding::get_nextSibling (IHTMLDOMNode** result)
{
	return GetSibling(true, result);
}

IFACEMETHODIMP CTritonDomBinding::get_ownerDocument (IDispatch** document)
{
	if(!document)
	{
		return E_POINTER;
	}
	*document = NULL;
	CTritonDocument* owner = m_arena->owner ? m_arena->owner->document : NULL;
	return owner ? owner->QueryInterface(IID_IDispatch, reinterpret_cast<PVOID*>(document)) : S_OK;
}

IFACEMETHODIMP CTritonDomBinding::get_attributes (IDispatch** attributes)
{
	if(!attributes)
	{
		return E_POINTER;
	}
	*attributes = NULL;
	return IsElement(m_node) ? E_NOTIMPL : S_OK;
}

class CTritonDomChildren : public CBaseUnknown, public IHTMLDOMChildrenCollection
{
private:
	TStackRef<ITritonDomBinding> m_parent;
	// childNodes follows its parent. A selector snapshot instead pins each
	// matching identity, never indices which could point at replacement nodes.
	TArray<IHTMLElement*> m_matches;
	DWORD m_thread;

public:
	explicit CTritonDomChildren (ITritonDomBinding* parent) : m_parent(parent), m_thread(GetCurrentThreadId())
	{
	}

	~CTritonDomChildren ()
	{
		for(sysint i = 0; i < m_matches.Length(); ++i)
		{
			m_matches[i]->Release();
		}
	}

	HRESULT AddMatch (CTritonTextContent* content, sysint index)
	{
		HRESULT hr;
		TStackRef<IHTMLElement> element;
		CheckIf(m_matches.Length() >= 4096, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
		Check(CreateTritonElement(content, index, &element));
		Check(m_matches.Append(element));
		element.Detach();

	Cleanup:
		return hr;
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(IHTMLDOMChildrenCollection)
		UNK_INTERFACE_PATH(IDispatch, IHTMLDOMChildrenCollection)
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHODIMP get_length (LONG* length)
	{
		if(!length)
		{
			return E_POINTER;
		}
		if(!m_parent)
		{
			if(m_thread != GetCurrentThreadId())
			{
				return RPC_E_WRONG_THREAD;
			}
			*length = static_cast<LONG>(m_matches.Length());
			return S_OK;
		}
		const GumboVector* list = DomChildren(m_parent->GetBinding()->m_node);
		*length = list ? list->length : 0;
		return S_OK;
	}

	HRESULT At (LONG index, IDispatch** result)
	{
		HRESULT hr;
		TStackRef<IHTMLDOMNode> child;
		CheckIf(!result, E_POINTER);
		*result = NULL;
		CheckIf(index < 0, DISP_E_BADINDEX);
		if(!m_parent)
		{
			CheckIf(m_thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
			if(index < m_matches.Length())
			{
				SetInterface(*result, static_cast<IDispatch*>(m_matches[index]));
			}
			hr = S_OK;
			goto Cleanup;
		}
		CTritonDomBinding* parent = m_parent->GetBinding();
		Check(CreateBoundNode(parent->m_arena, DomChildAt(DomChildren(parent->m_node), index), &child));
		if(child)
		{
			*result = child.Detach();
		}

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP item (LONG index, IDispatch** result)
	{
		return At(index, result);
	}

	IFACEMETHOD(get__newEnum)(IUnknown** result);

	IFACEMETHODIMP GetTypeInfoCount (UINT* count)
	{
		return TritonTypeInfoCount(count);
	}

	IFACEMETHODIMP GetTypeInfo (UINT index, LCID, ITypeInfo** result)
	{
		return TritonTypeInfo(__uuidof(IHTMLDOMChildrenCollection), index, result);
	}

	IFACEMETHODIMP GetIDsOfNames (REFIID iid, LPOLESTR* names, UINT count, LCID, DISPID* ids)
	{
		return TritonDispatchNames(__uuidof(IHTMLDOMChildrenCollection), iid, names, count, ids);
	}

	IFACEMETHODIMP Invoke (DISPID member, REFIID iid, LCID, WORD flags, DISPPARAMS* arguments,
		VARIANT* result, EXCEPINFO* exception, UINT* argumentError)
	{
		return TritonDispatchInvoke(static_cast<IHTMLDOMChildrenCollection*>(this), member, iid, flags,
			arguments, result, exception, argumentError);
	}
};

HRESULT CTritonDocument::CheckSelectorAccess (CTritonTextContent* content) const
{
	HRESULT hr = S_OK;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!content || !content->DomArena() || !m_srDomOwner || !m_srTextContent || m_fragment ||
		content->DomArena()->owner != static_cast<CTritonDomOwner*>(m_srDomOwner) ||
		m_srDomOwner->document != this, OLE_E_NOCONNECTION);
	const bool attached = !content->DomArena()->Detached();
	CheckIf(attached && content != static_cast<CTritonTextContent*>(m_srTextContent), OLE_E_NOCONNECTION);
	CheckIf(!IsNativeDomActive() || m_srDomOwner->guard, E_ACCESSDENIED);

Cleanup:
	return hr;
}

// Fragment splices can replace the arena and projection. Resolve both
// from the binding on each call. A new empty fragment has no projection.
HRESULT CTritonDocument::GetFragmentQueryContent (CTritonTextContent** content) const
{
	HRESULT hr;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CTritonDomArena* arena = m_fragment->Arena();
	CTritonDocument* owner = arena->owner ? arena->owner->document : NULL;
	CheckIf(!owner || owner->m_srDomOwner != static_cast<CTritonDomOwner*>(arena->owner) ||
		!arena->Detached(), OLE_E_NOCONNECTION);
	// Validate the active load even when there is nothing to search.
	Check(owner->CheckSelectorAccess(owner->m_srTextContent));
	*content = m_fragment->Projection();
	CheckIf(*content && (*content)->DomArena() != arena, OLE_E_NOCONNECTION);

Cleanup:
	return hr;
}

// The projected elements form a preorder array. iAfter bounds a subtree
// even when a descendant is hidden. Each match uses the same CSS engine,
// live pseudo-class state and matching budget as the script query bridge.
HRESULT CTritonDocument::QueryElements (CTritonTextContent* content, sysint root, BSTR selector,
	IHTMLElement** first, IHTMLDOMChildrenCollection** all, ElementQuery mode)
{
	HRESULT hr;
	TStackRef<CTritonDomChildren> matches;
	TritonCssFormStates states;
	CHAR query[4097];
	UINT budget = 65536;
	if(m_fragment)
	{
		Check(GetFragmentQueryContent(&content));
	}
	else
	{
		Check(CheckSelectorAccess(content));
	}
	const bool attached = content && !content->DomArena()->Detached();
	UINT units = SysStringLen(selector);
	CheckIf(!units || units > 4096, E_INVALIDARG);
	int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, selector, units, query, 4096, NULL, NULL);
	CheckIf(!bytes || memchr(query, 0, bytes), E_INVALIDARG);
	query[bytes] = 0;
	{
		TritonCssPointerTargets targets = {0};
		if(attached)
		{
			targets = content->ResolvePointerTargets(m_pointerState);
		}
		CTritonCssSheet sheet(false, CssScreen, -1, -1, attached ? &targets : NULL);
		Check(sheet.CompileQuery(query, query + bytes));
		if(strchr(query, ':'))
		{
			if(attached)
			{
				sheet.SetDisclosureStates(&m_disclosureView);
				sheet.SetDialogView(&m_dialogView);
			}
			if(content && content->Forms())
			{
				Check(content->CollectFormStates(states));
				sheet.SetFormStates(&states);
			}
		}
		if(all)
		{
			matches.Attach(__new CTritonDomChildren(NULL));
			CheckAlloc(matches);
		}
		// The fragment node supplies scope but is never a candidate. Its
		// detached content has no parser tree, even when it has children.
		const sysint end = !content ? 0 : root >= 0 ? content->GetElement(root).iAfter : content->ElementCount();
		const GumboNode* scope = m_fragment ? m_fragment->Node() :
			root >= 0 ? content->GetElement(root).node : content->DomTree()->root;
		// Descendants use preorder. Matches tests only the receiver and
		// Closest follows parents with one shared budget and fixed scope.
		sysint i = mode == QueryDescendants ? root + 1 : root;
		while(i >= 0 && i < end)
		{
			bool found = sheet.QueryMatches(content->GetElement(i).node, scope, budget);
			CheckIf(!budget, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
			if(found)
			{
				if(first)
				{
					hr = CreateTritonElement(content, i, first);
					goto Cleanup;
				}
				Check(matches->AddMatch(content, i));
			}
			if(mode == QuerySelf)
			{
				break;
			}
			i = mode == QueryClosest ? content->GetElement(i).iParent : i + 1;
		}
		if(all)
		{
			*all = matches.Detach();
		}
	}
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::querySelector (BSTR selector, IHTMLElement** result)
{
	if(!result)
	{
		return E_POINTER;
	}
	*result = NULL;
	return QueryElements(m_srTextContent, -1, selector, result, NULL);
}

IFACEMETHODIMP CTritonDocument::querySelectorAll (BSTR selector, IHTMLDOMChildrenCollection** result)
{
	if(!result)
	{
		return E_POINTER;
	}
	*result = NULL;
	return QueryElements(m_srTextContent, -1, selector, NULL, result);
}

// A retained snapshot owns just the copied names. It never reads the
// element again, even if the document changes mode or navigates.
class CTritonAttributeNameSnapshot : public CBaseUnknown, public ITritonAttributeNameSnapshot
{
	TArray<BSTR> m_names;
	DWORD m_thread;

public:
	CTritonAttributeNameSnapshot () : m_thread(GetCurrentThreadId())
	{
	}

	~CTritonAttributeNameSnapshot ()
	{
		for(sysint i = 0; i < m_names.Length(); ++i)
		{
			SysFreeString(m_names[i]);
		}
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonAttributeNameSnapshot)
		*ppvObj = NULL;
	END_UNK_MAP

	HRESULT Capture (const GumboNode* node)
	{
		HRESULT hr = S_OK;
		const UINT count = node->v.element.attributes.length;
		UINT remaining = TRITON_MAX_INPUT_BYTES;
		CheckIf(count > 4096, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
		if(count)
		{
			Check(m_names.Reserve(count));
		}
		for(UINT i = 0; i < count; ++i)
		{
			CStackBSTR name;
			Check(TritonStoredAttributeName(node, i, &name, remaining));
			CheckIf(!name, E_UNEXPECTED);
			remaining -= SysStringByteLen(name);
			Check(m_names.Append(name));
			name.Detach();
		}

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP get_length (LONG* count)
	{
		HRESULT hr = S_OK;
		CheckIf(!count, E_POINTER);
		*count = 0;
		CheckIf(m_thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
		*count = static_cast<LONG>(m_names.Length());

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP item (LONG index, BSTR* name)
	{
		HRESULT hr = S_OK;
		BSTR stored;
		CheckIf(!name, E_POINTER);
		*name = NULL;
		CheckIf(m_thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
		stored = index >= 0 && index < m_names.Length() ? m_names[index] : NULL;
		*name = SysAllocStringLen(stored, SysStringLen(stored));
		CheckAlloc(*name);

	Cleanup:
		return hr;
	}
};

IFACEMETHODIMP CTritonHtmlElement::GetAttributeNames (ITritonAttributeNameSnapshot** names)
{
	HRESULT hr;
	TStackRef<CTritonAttributeNameSnapshot> snapshot;
	CheckIf(!names, E_POINTER);
	*names = NULL;
	Check(CheckQueryAccess());
	CheckIf(GUMBO_NAMESPACE_HTML != m_node->v.element.tag_namespace, E_ACCESSDENIED);
	snapshot.Attach(__new CTritonAttributeNameSnapshot);
	CheckAlloc(snapshot);
	Check(snapshot->Capture(m_node));
	*names = snapshot.Detach();

Cleanup:
	return hr;
}

enum { MaxClassTokens = 4096 };

static bool ClassTokenSpace (WCHAR ch)
{
	return L' ' == ch || L'\t' == ch || L'\n' == ch || L'\r' == ch || L'\f' == ch;
}

static bool NextClassToken (PWSTR& cursor, PWSTR& start)
{
	while(ClassTokenSpace(*cursor))
	{
		++cursor;
	}
	start = cursor;
	while(*cursor && !ClassTokenSpace(*cursor))
	{
		++cursor;
	}
	return cursor != start;
}

static HRESULT ValidateClassToken (BSTR token)
{
	HRESULT hr = S_OK;
	const UINT length = SysStringLen(token);
	CheckIf(!length || length > TRITON_MAX_INPUT_BYTES, E_INVALIDARG);
	for(UINT i = 0; i < length; ++i)
	{
		CheckIf(!token[i] || ClassTokenSpace(token[i]), E_INVALIDARG);
	}
	CheckIf(!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, token, length, NULL, 0, NULL, NULL), E_INVALIDARG);

Cleanup:
	return hr;
}

HRESULT CTritonHtmlElement::CClassList::CheckWriteAccess ()
{
	HRESULT hr = S_OK;
	CheckIf(!element->m_arena->owner->document->CanWriteNativeDom() || element->m_arena->Basic() ||
		GUMBO_NAMESPACE_HTML != element->m_node->v.element.tag_namespace, E_ACCESSDENIED);

Cleanup:
	return hr;
}

HRESULT CTritonHtmlElement::CClassList::ReadToken (BSTR token, CStackBSTR& classes, bool& found, bool write)
{
	HRESULT hr;
	PWSTR cursor;
	PWSTR start;
	UINT length;
	Check(element->CheckQueryAccess());
	Check(ValidateClassToken(token));
	length = SysStringLen(token);
	if(write)
	{
		Check(CheckWriteAccess());
	}
	Check(element->get_className(&classes));
	cursor = classes;
	found = false;
	while(NextClassToken(cursor, start))
	{
		if(static_cast<UINT>(cursor - start) == length && !memcmp(start, token, length * sizeof(WCHAR)))
		{
			found = true;
			break;
		}
	}

Cleanup:
	return hr;
}

// Spans borrow the private className copy and the input BSTRs
// until this call finishes. No token list survives a change to the DOM.
struct TritonClassToken
{
	PCWSTR text;
	UINT length;
};

static HRESULT CollectClassTokens (BSTR classes, BSTR oldToken, BSTR newToken,
	TArray<TritonClassToken>& ordered, const TNamedMapW<bool>* removed = NULL)
{
	HRESULT hr = S_OK;
	TNamedMapW<bool> seen;
	PWSTR cursor = classes;
	PWSTR start;
	bool substituted = false;
	while(NextClassToken(cursor, start))
	{
		TritonClassToken token = {start, static_cast<UINT>(cursor - start)};
		if(*cursor)
		{
			*cursor++ = 0;
		}
		if(removed && removed->HasItem(start))
		{
			continue;
		}
		// Substitution before deduplication keeps whichever position
		// appeared first, even when the new token is already present.
		if(oldToken && !TStrCmpAssert(start, oldToken))
		{
			if(!newToken || substituted)
			{
				continue;
			}
			token.text = newToken;
			token.length = SysStringLen(newToken);
			substituted = true;
		}
		if(!seen.HasItem(token.text))
		{
			CheckIf(ordered.Length() >= MaxClassTokens, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
			Check(seen.Add(token.text, true));
			Check(ordered.Append(token));
		}
	}
	if(!oldToken && newToken)
	{
		// Toggle already checked that the appended token was absent.
		TritonClassToken token = {newToken, SysStringLen(newToken)};
		CheckIf(ordered.Length() >= MaxClassTokens, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
		Check(ordered.Append(token));
	}

Cleanup:
	return hr;
}

HRESULT CTritonHtmlElement::CClassList::Enumerate (LONG* count, LONG index, BSTR* token)
{
	HRESULT hr;
	CStackBSTR classes;
	TArray<TritonClassToken> ordered;
	Check(element->CheckQueryAccess());
	Check(element->get_className(&classes));
	Check(CollectClassTokens(classes, NULL, NULL, ordered));
	if(count)
	{
		*count = static_cast<LONG>(ordered.Length());
	}
	else
	{
		// Even item(0) checks the entire list before publishing a result.
		*token = index >= 0 && index < ordered.Length() ?
			SysAllocStringLen(ordered[index].text, ordered[index].length) : SysAllocStringLen(NULL, 0);
		CheckAlloc(*token);
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::CClassList::get_length (LONG* count)
{
	if(!count)
	{
		return E_POINTER;
	}
	*count = 0;
	return Enumerate(count, 0, NULL);
}

IFACEMETHODIMP CTritonHtmlElement::CClassList::item (LONG index, BSTR* token)
{
	if(!token)
	{
		return E_POINTER;
	}
	*token = NULL;
	return Enumerate(NULL, index, token);
}

static HRESULT WriteClassTokens (IHTMLElement* element, const TArray<TritonClassToken>& ordered)
{
	HRESULT hr;
	CStackBSTR changed;
	UINT length = 0;
	UINT used = 0;
	for(sysint i = 0; i < ordered.Length(); ++i)
	{
		length += ordered[i].length + (i ? 1 : 0);
		CheckIf(length > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	}
	changed.Attach(SysAllocStringLen(NULL, length));
	CheckAlloc(changed);
	for(sysint i = 0; i < ordered.Length(); ++i)
	{
		if(i)
		{
			changed[used++] = L' ';
		}
		CopyMemory(static_cast<BSTR>(changed) + used, ordered[i].text, ordered[i].length * sizeof(WCHAR));
		used += ordered[i].length;
	}
	hr = element->put_className(changed);

Cleanup:
	return hr;
}

HRESULT CTritonHtmlElement::CClassList::Commit (BSTR classes, BSTR oldToken, BSTR newToken)
{
	HRESULT hr;
	TArray<TritonClassToken> ordered;
	Check(CollectClassTokens(classes, oldToken, newToken, ordered));
	hr = WriteClassTokens(element, ordered);

Cleanup:
	return hr;
}

// Decide membership before normalizing or enforcing the result quota.
// Even an over-limit raw className can have a no-op or a valid reduction.
static bool ClassBatchChanges (BSTR classes, TNamedMapW<bool>& requested, bool add)
{
	PWSTR cursor = classes;
	PWSTR start;
	while(NextClassToken(cursor, start))
	{
		WCHAR separator = *cursor;
		*cursor = 0;
		if(add)
		{
			// Leave only the missing names for the ordered append below.
			requested.Remove(start, NULL);
		}
		else if(requested.HasItem(start))
		{
			*cursor = separator;
			return true;
		}
		*cursor = separator;
	}
	return add && requested.Length() > 0;
}

HRESULT CTritonHtmlElement::CClassList::ChangeMany (ULONG count, BSTR const* tokens, bool add)
{
	HRESULT hr;
	TStackRef<CTritonHtmlElement> self(element);
	TNamedMapW<bool> requested;
	TArray<TritonClassToken> ordered;
	CStackBSTR classes;
	UINT remaining = TRITON_MAX_INPUT_BYTES;
	Check(element->CheckQueryAccess());
	Check(CheckWriteAccess());
	CheckIfIgnore(!count, S_OK);
	CheckIf(!tokens, E_POINTER);
	CheckIf(count > MaxClassTokens, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
	for(ULONG i = 0; i < count; ++i)
	{
		CheckIf(SysStringByteLen(tokens[i]) % sizeof(WCHAR), E_INVALIDARG);
		UINT length = SysStringLen(tokens[i]);
		CheckIf(length > remaining, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		remaining -= length;
		Check(ValidateClassToken(tokens[i]));
		if(!requested.HasItem(tokens[i]))
		{
			Check(requested.Add(tokens[i], true));
		}
	}
	Check(element->get_className(&classes));
	CheckIfIgnore(!ClassBatchChanges(classes, requested, add), S_OK);
	Check(CollectClassTokens(classes, NULL, NULL, ordered, add ? NULL : &requested));
	if(add)
	{
		for(ULONG i = 0; i < count; ++i)
		{
			if(S_OK == requested.Remove(tokens[i], NULL))
			{
				TritonClassToken token = {tokens[i], SysStringLen(tokens[i])};
				CheckIf(ordered.Length() >= MaxClassTokens, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
				Check(ordered.Append(token));
			}
		}
	}
	hr = WriteClassTokens(element, ordered);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::CClassList::AddMany (ULONG count, BSTR const* tokens)
{
	return ChangeMany(count, tokens, true);
}

IFACEMETHODIMP CTritonHtmlElement::CClassList::RemoveMany (ULONG count, BSTR const* tokens)
{
	return ChangeMany(count, tokens, false);
}

IFACEMETHODIMP CTritonHtmlElement::CClassList::Contains (BSTR token, VARIANT_BOOL* present)
{
	HRESULT hr;
	CStackBSTR classes;
	bool found;
	CheckIf(!present, E_POINTER);
	*present = VARIANT_FALSE;
	Check(ReadToken(token, classes, found, false));
	*present = found ? VARIANT_TRUE : VARIANT_FALSE;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::CClassList::Add (BSTR token)
{
	const VARIANT_BOOL force = VARIANT_TRUE;
	VARIANT_BOOL present;
	return Toggle(token, &force, &present);
}

IFACEMETHODIMP CTritonHtmlElement::CClassList::Remove (BSTR token)
{
	const VARIANT_BOOL force = VARIANT_FALSE;
	VARIANT_BOOL present;
	return Toggle(token, &force, &present);
}

IFACEMETHODIMP CTritonHtmlElement::CClassList::Toggle (BSTR token, const VARIANT_BOOL* force, VARIANT_BOOL* present)
{
	HRESULT hr;
	TStackRef<CTritonHtmlElement> self(element);
	CStackBSTR classes;
	const bool requested = force && VARIANT_FALSE != *force;
	bool found;
	bool add;
	CheckIf(!present, E_POINTER);
	*present = VARIANT_FALSE;
	Check(ReadToken(token, classes, found, true));
	add = force ? requested : !found;
	if(add != found)
	{
		Check(Commit(classes, add ? NULL : token, add ? token : NULL));
	}
	*present = add ? VARIANT_TRUE : VARIANT_FALSE;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::CClassList::Replace (BSTR oldToken, BSTR newToken, VARIANT_BOOL* replaced)
{
	HRESULT hr;
	TStackRef<CTritonHtmlElement> self(element);
	CStackBSTR classes;
	bool found;
	CheckIf(!replaced, E_POINTER);
	*replaced = VARIANT_FALSE;
	Check(ReadToken(oldToken, classes, found, true));
	Check(ValidateClassToken(newToken));
	if(found)
	{
		if(TStrCmpAssert(oldToken, newToken))
		{
			Check(Commit(classes, oldToken, newToken));
		}
		*replaced = VARIANT_TRUE;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::Matches (BSTR selector, VARIANT_BOOL* result)
{
	HRESULT hr;
	TStackRef<IHTMLElement> match;
	CheckIf(!result, E_POINTER);
	*result = VARIANT_FALSE;
	Check(FindBySelector(selector, &match, CTritonDocument::QuerySelf));
	*result = match ? VARIANT_TRUE : VARIANT_FALSE;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::Closest (BSTR selector, IHTMLElement** result)
{
	return FindBySelector(selector, result, CTritonDocument::QueryClosest);
}

IFACEMETHODIMP CTritonHtmlElement::contains (IHTMLElement* other, VARIANT_BOOL* result)
{
	HRESULT hr;
	TStackRef<CTritonHtmlElement> self(this);
	TStackRef<ITritonDomBinding> binding;
	CheckIf(!result, E_POINTER);
	*result = VARIANT_FALSE;
	Check(CheckQueryAccess());
	if(other)
	{
		// QueryInterface may call back into the host and replace the document.
		hr = other->QueryInterface(&binding);
		CheckIfIgnore(E_NOINTERFACE == hr, S_OK);
		Check(hr);
		CTritonDomBinding* target = binding->GetBinding();
		Check(CheckQueryAccess());
		if(target && target->Arena() == static_cast<CTritonDomArena*>(m_arena))
		{
			for(const GumboNode* node = target->Node(); node; node = node->parent)
			{
				if(node == m_node)
				{
					*result = VARIANT_TRUE;
					break;
				}
			}
		}
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::querySelector (BSTR selector, IHTMLElement** result)
{
	return FindBySelector(selector, result, CTritonDocument::QueryDescendants);
}

HRESULT CTritonHtmlElement::FindBySelector (BSTR selector, IHTMLElement** result, CTritonDocument::ElementQuery mode)
{
	if(!result)
	{
		return E_POINTER;
	}
	*result = NULL;
	if(!m_arena->owner || m_arena->owner->thread != GetCurrentThreadId())
	{
		return RPC_E_WRONG_THREAD;
	}
	CTritonDocument* document = m_arena->owner->document;
	return document ? document->QueryElements(m_srContent, m_iElement, selector, result, NULL, mode) : OLE_E_NOCONNECTION;
}

IFACEMETHODIMP CTritonHtmlElement::querySelectorAll (BSTR selector, IHTMLDOMChildrenCollection** result)
{
	if(!result)
	{
		return E_POINTER;
	}
	*result = NULL;
	if(!m_arena->owner || m_arena->owner->thread != GetCurrentThreadId())
	{
		return RPC_E_WRONG_THREAD;
	}
	CTritonDocument* document = m_arena->owner->document;
	return document ? document->QueryElements(m_srContent, m_iElement, selector, NULL, result) : OLE_E_NOCONNECTION;
}

IFACEMETHODIMP CTritonDomBinding::get_childNodes (IDispatch** children)
{
	if(!children)
	{
		return E_POINTER;
	}
	*children = __new CTritonDomChildren(this);
	return *children ? S_OK : E_OUTOFMEMORY;
}

IFACEMETHODIMP CTritonFragmentNode::GetTypeInfoCount (UINT* count)
{
	return TritonTypeInfoCount(count);
}

IFACEMETHODIMP CTritonFragmentNode::GetTypeInfo (UINT index, LCID, ITypeInfo** result)
{
	return TritonTypeInfo(__uuidof(IHTMLDOMNode), index, result);
}

IFACEMETHODIMP CTritonFragmentNode::GetIDsOfNames (REFIID iid, LPOLESTR* names, UINT count, LCID, DISPID* ids)
{
	return TritonDispatchNames(__uuidof(IHTMLDOMNode), iid, names, count, ids);
}

IFACEMETHODIMP CTritonFragmentNode::Invoke (DISPID id, REFIID iid, LCID, WORD flags, DISPPARAMS* args, VARIANT* result,
	EXCEPINFO* exception, UINT* error)
{
	return TritonDispatchInvoke(static_cast<IHTMLDOMNode*>(this), id, iid, flags, args, result, exception, error);
}

class CTritonBasicNode : public CBaseUnknown, public CTritonDomBinding, public IHTMLDOMTextNode
{
public:
	CTritonBasicNode (CTritonDomArena* arena, GumboNode* node) : CTritonDomBinding(arena, node)
	{
		lightweight = IsElement(node);
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(IHTMLDOMNode)
		UNK_INTERFACE(IHTMLDOMNode2)
		if(!DomChildren(m_node) && GUMBO_NODE_COMMENT != m_node->type)
		{
			UNK_INTERFACE(IHTMLDOMTextNode)
		}
		UNK_INTERFACE(ITritonDomBinding)
		UNK_INTERFACE_PATH(IDispatch, IHTMLDOMNode)
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHODIMP put_data (BSTR data)
	{
		VARIANT value = {0};
		value.vt = VT_BSTR;
		value.bstrVal = data;
		return put_nodeValue(value);
	}

	IFACEMETHODIMP get_data (BSTR* data)
	{
		return data ? TritonUtf8ToBstr(m_node->v.text.text, TStrLenChecked(m_node->v.text.text), data) : E_POINTER;
	}

	IFACEMETHODIMP toString (BSTR* data)
	{
		return get_data(data);
	}

	IFACEMETHODIMP get_length (LONG* length)
	{
		HRESULT hr;
		CStackBSTR text;
		CheckIf(!length, E_POINTER);
		Check(get_data(&text));
		*length = text.Length();

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP splitText (LONG offset, IHTMLDOMNode** result)
	{
		HRESULT hr;
		CTritonDomEditScope storage(m_arena);
		CTritonDocument* document;
		CStackBSTR data;
		CStackBSTR prefix;
		CStackBSTR suffix;
		TStackRef<IHTMLDOMNode> tail;
		TStackRef<ITritonDomBinding> binding;
		PCSTR first = NULL;
		CheckIf(!result, E_POINTER);
		*result = NULL;
		CheckIf(m_arena->Basic(), E_ACCESSDENIED);
		Check(get_data(&data));
		CheckIf(offset < 0 || static_cast<UINT>(offset) > data.Length(), E_INVALIDARG);
		Check(CheckMutation(m_arena, m_node, &document));
		prefix.Attach(SysAllocStringLen(data, offset));
		CheckAlloc(prefix);
		suffix.Attach(SysAllocStringLen(static_cast<BSTR>(data) + offset, data.Length() - offset));
		CheckAlloc(suffix);
		Check(CreateTritonDomText(m_arena, suffix, &tail));
		Check(tail.QueryInterface(&binding));
		Check(m_arena->CopyUtf8(prefix, &first));
		PCSTR previous = m_node->v.text.text;
		m_node->v.text.text = first;
		if(m_node->parent)
		{
			GumboNode* parent = m_node->parent;
			GumboNode* before = DomChildAt(DomChildren(parent), m_node->index_within_parent + 1);
			hr = MutateDomChildren(m_arena, parent, binding->GetBinding()->Node(), NULL, before, binding->GetBinding()->Arena());
		}
		if(FAILED(hr))
		{
			m_node->v.text.text = previous;
		}
		else
		{
			*result = tail.Detach();
			first = NULL;
		}

	Cleanup:
		m_arena->Free(const_cast<PSTR>(first));
		return hr;
	}

	IFACEMETHODIMP GetTypeInfoCount (UINT* count)
	{
		return TritonTypeInfoCount(count);
	}

	REFGUID AutomationType () const
	{
		return DomChildren(m_node) || GUMBO_NODE_COMMENT == m_node->type ? __uuidof(IHTMLDOMNode) : __uuidof(DispHTMLDOMTextNode);
	}

	IFACEMETHODIMP GetTypeInfo (UINT index, LCID, ITypeInfo** result)
	{
		return TritonTypeInfo(AutomationType(), index, result);
	}

	IFACEMETHODIMP GetIDsOfNames (REFIID iid, LPOLESTR* names, UINT count, LCID, DISPID* ids)
	{
		return TritonDispatchNames(AutomationType(), iid, names, count, ids);
	}

	IFACEMETHODIMP Invoke (DISPID member, REFIID iid, LCID, WORD flags, DISPPARAMS* arguments, VARIANT* result,
		EXCEPINFO* exception, UINT* argumentError)
	{
		static const IID interfaces[] = {__uuidof(IHTMLDOMTextNode), __uuidof(IHTMLDOMNode), __uuidof(IHTMLDOMNode2)};
		return TritonDispatchInvoke(static_cast<IHTMLDOMNode*>(this), interfaces, ARRAYSIZE(interfaces),
			member, iid, flags, arguments, result, exception, argumentError);
	}
};

static HRESULT CreateBoundNode (CTritonDomArena* arena, GumboNode* node, IHTMLDOMNode** result)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonTextContent> content;
	TStackRef<IHTMLElement> element;
	CMemoryStream markup;
	sysint index = 0;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIfIgnore(!node, S_OK);
	CTritonDomBinding* binding = CTritonDomBinding::Find(arena, node);
	bool projected = arena->Basic() && arena->bindings && arena->bindings->Projection();
	if(!binding && arena->Basic() && !projected)
	{
		binding = CTritonDomBinding::Find(arena, node, true);
	}
	if(binding)
	{
		SetInterface(*result, static_cast<IHTMLDOMNode*>(binding));
	}
	else if(IsElement(node) && (!arena->Basic() || projected))
	{
		CTritonDocument* document = AttachedDocument(arena, node);
		if(document)
		{
			content.Set(document->GetTextContent());
			index = content->FindDomElement(node);
			CheckIf(index < 0, E_UNEXPECTED);
		}
		else if(arena->Detached() && arena->bindings && arena->bindings->Projection())
		{
			content.Set(arena->bindings->Projection());
			index = content->FindDomElement(node);
			CheckIf(index < 0, E_UNEXPECTED);
		}
		else
		{
			Check(CTritonTextContent::Create(node, &content));
			content->SetDomTree(arena, NULL);
			sysint next = 0;
			Check(SerializeNode(node, content, markup, next, arena->serialization));
			content->SetMarkup(markup);
		}
		Check(CreateTritonElement(content, index, &element));
		hr = element.QueryInterface(result);
	}
	else
	{
		TritonNodeIdentity identity;
		Check(arena->Identify(node, identity));
		*result = __new CTritonBasicNode(arena, node);
		CheckAlloc(*result);
	}

Cleanup:
	return hr;
}

static HRESULT ReadDomName (BSTR name, bool tag, CHAR (&utf8)[4096])
{
	HRESULT hr = S_OK;
	UINT length = SysStringLen(name);
	CheckIf(!length || length > 1023, E_INVALIDARG);
	for(UINT i = 0; i < length; i++)
	{
		WCHAR ch = name[i];
		bool letter = (L'a' <= ch && ch <= L'z') || (L'A' <= ch && ch <= L'Z') || ch >= 0x80;
		CheckIf((tag && !i && !letter) || (!letter && !(L'0' <= ch && ch <= L'9') &&
			L'-' != ch && L'_' != ch && L':' != ch && L'.' != ch), E_INVALIDARG);
	}
	INT bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name, length, utf8, ARRAYSIZE(utf8) - 1, NULL, NULL);
	CheckIfGetLastError(!bytes);
	utf8[bytes] = 0;

Cleanup:
	return hr;
}

static HRESULT NewTritonElement (CTritonDomArena* owner, BSTR name, IHTMLDOMNode** element)
{
	HRESULT hr;
	TStackRef<CTritonDomArena> arena;
	CHAR utf8[4096];
	CheckIf(!element, E_POINTER);
	*element = NULL;
	Check(ReadDomName(name, true, utf8));
	Check(owner->NewGroup(&arena));
	INT length = TStrLenChecked(utf8);
	PSTR tag = static_cast<PSTR>(arena->Allocate(length + 3));
	CheckAlloc(tag);
	tag[0] = '<';
	for(INT i = 0; i < length; i++)
	{
		CHAR ch = utf8[i];
		tag[i + 1] = 'A' <= ch && ch <= 'Z' ? ch + ('a' - 'A') : ch;
	}
	tag[length + 1] = '>';
	GumboNode* node = static_cast<GumboNode*>(arena->Allocate(sizeof(GumboNode)));
	CheckAlloc(node);
	node->v.element.tag = gumbo_tagn_enum(tag + 1, length);
	node->type = GUMBO_TAG_TEMPLATE == node->v.element.tag ? GUMBO_NODE_TEMPLATE : GUMBO_NODE_ELEMENT;
	node->v.element.original_tag.data = tag;
	node->v.element.original_tag.length = length + 2;
	node->v.element.start_pos.offset = arena->NextTextPosition();
	arena->SetRoot(node);
	hr = CreateBoundNode(arena, node, element);

Cleanup:
	return hr;
}

HRESULT CreateTritonDomElement (CTritonDomArena* owner, BSTR name, IHTMLElement** element)
{
	HRESULT hr;
	TStackRef<IHTMLDOMNode> wrapper;
	CheckIf(!element, E_POINTER);
	*element = NULL;
	Check(NewTritonElement(owner, name, &wrapper));
	hr = wrapper.QueryInterface(element);

Cleanup:
	return hr;
}

HRESULT CreateTritonDomText (CTritonDomArena* owner, BSTR value, IHTMLDOMNode** text)
{
	HRESULT hr;
	TStackRef<CTritonDomArena> arena;
	CheckIf(!text, E_POINTER);
	*text = NULL;
	Check(owner->NewGroup(&arena));
	GumboNode* node = static_cast<GumboNode*>(arena->Allocate(sizeof(GumboNode)));
	CheckAlloc(node);
	node->type = GUMBO_NODE_TEXT;
	node->v.text.start_pos.offset = arena->NextTextPosition();
	Check(arena->CopyUtf8(value, &node->v.text.text));
	arena->SetRoot(node);
	hr = CreateBoundNode(arena, node, text);

Cleanup:
	return hr;
}

#include "TritonLiveTree.inl"
enum InertSource { DocumentMarkup, FragmentMarkup, NativeSubtree, NativeGroupSubtree, NativeOptionSubtree };
static HRESULT CheckInertBranch (CTritonDomArena* arena, const GumboNode* node, InertSource source, UINT depth);
#include "TritonDetached.inl"
#include "TritonInertMarkup.inl"

HRESULT CTritonHtmlElement::CheckValidationControl (bool write)
{
	HRESULT hr;
	CTritonDocument* document;
	Check(LiveTarget(&document, write));
	CheckIf(Entry().iField < 0 || Entry().iOption >= 0 || !Field().SupportsValidation(), E_INVALIDARG);

Cleanup:
	return hr;
}

HRESULT CTritonHtmlElement::CheckConstraint (Constraint rule, bool write)
{
	HRESULT hr;
	Check(CheckValidationControl(write));
	if(MinLengthRule == rule || MaxLengthRule == rule)
	{
		CheckIf(!Field().IsText(), E_INVALIDARG);
	}
	else if(RequiredRule != rule)
	{
		CheckIf(!Field().IsNumber() && TritonFormControl::Date != Field().kind, E_INVALIDARG);
	}

Cleanup:
	return hr;
}

HRESULT CTritonHtmlElement::ReadLengthLimit (Constraint rule, LONG* value)
{
	HRESULT hr;
	CheckIf(!value, E_POINTER);
	*value = -1;
	Check(CheckConstraint(rule, false));
	*value = TritonTextLimit(m_node, MaxLengthRule == rule);

Cleanup:
	return hr;
}

HRESULT CTritonHtmlElement::ReadRangeRule (Constraint rule, BSTR* value)
{
	HRESULT hr;
	CheckIf(!value, E_POINTER);
	*value = NULL;
	Check(CheckConstraint(rule, false));
	const TritonFormControl& field = Field();
	hr = CopyElementString(MinRule == rule ? field.minimum : MaxRule == rule ? field.maximum : field.step, value);

Cleanup:
	return hr;
}

HRESULT CTritonHtmlElement::WriteConstraint (Constraint rule, LONG number, BSTR range)
{
	HRESULT hr;
	static const struct
	{
		PCWSTR name;
		INT length;
	} names[] =
	{
		{SLP(L"required")}, {SLP(L"minlength")}, {SLP(L"maxlength")},
		{SLP(L"min")}, {SLP(L"max")}, {SLP(L"step")}
	};
	TStackRef<CTritonHtmlElement> self(this);
	CStackBSTR key(names[rule].name, names[rule].length);
	CStackBSTR text;
	VARIANT_BOOL removed;
	bool clear;
	Check(CheckConstraint(rule, true));
	CheckAlloc(key);
	if(RequiredRule == rule)
	{
		clear = VARIANT_FALSE == number;
		// Presence alone sets this Boolean attribute.
		CheckIfIgnore(Field().fRequired == !clear, S_OK);
	}
	else if(MinLengthRule == rule || MaxLengthRule == rule)
	{
		CheckIf(number < -1 || number > TritonMaxFieldLength, E_INVALIDARG);
		clear = -1 == number;
		if(!clear)
		{
			WCHAR buffer[8];
			INT length;
			Check(Formatting::TPrintF(buffer, ARRAYSIZE(buffer), &length, L"%d", static_cast<INT>(number)));
			text.Attach(SysAllocStringLen(buffer, length));
			CheckAlloc(text);
		}
	}
	else
	{
		clear = !SysStringLen(range);
		CheckIf(SysStringLen(range) > TritonMaxFieldLength, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		CheckIf(!clear && !Field().ValidRangeConstraint(range, StepRule == rule), E_INVALIDARG);
	}
	// Reparse the rule and restore surviving field state before styling.
	// Only the checked, fixed property names above can enter this path.
	hr = WriteDomAttribute(m_arena, m_node, key, rule >= MinRule ? range : static_cast<BSTR>(text),
		0, clear ? &removed : NULL, NULL, true);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::get_tabIndex (short* value)
{
	HRESULT hr;
	CheckIf(!value, E_POINTER);
	*value = -1;
	Check(CheckQueryAccess());
	const bool natural = Entry().iFrame >= 0 || Entry().bstrHref ||
		(Entry().iField >= 0 && Entry().iOption < 0 && Field().kind != TritonFormControl::Hidden) ||
		(IsTritonSummary(m_node) && TritonSummary(m_node->parent) == m_node) ||
		(IsTritonDetails(m_node) && !TritonSummary(m_node));
	*value = TritonTabIndex(m_node, natural ? 0 : -1);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::put_tabIndex (short value)
{
	HRESULT hr;
	TStackRef<CTritonHtmlElement> self(this);
	WCHAR buffer[8];
	INT length;
	CStackBSTR name(SLP(L"tabindex"));
	CStackBSTR text;
	Check(CheckQueryAccess());
	CheckIf(!m_arena->owner->document->CanWriteNativeDom() || m_arena->Basic(), E_ACCESSDENIED);
	CheckIf(Entry().iOption >= 0 || (!LiveTag(m_node) && Entry().iField < 0 && !Entry().bstrHref &&
		!IsTritonSummary(m_node) && !IsTritonDetails(m_node) && !IsTritonDialog(m_node)), E_ACCESSDENIED);
	CheckAlloc(name);
	Check(Formatting::TPrintF(buffer, ARRAYSIZE(buffer), &length, L"%d", static_cast<INT>(value)));
	text.Attach(SysAllocStringLen(buffer, length));
	CheckAlloc(text);
	// Reproject the attribute, including CSS and form state, in one live edit.
	hr = WriteDomAttribute(m_arena, m_node, name, text, 0, NULL, NULL, true);

Cleanup:
	return hr;
}

// Prepare all new bindings and form state before publishing a choice edit.
// A detached select has a private projection and no live document to refresh.
static HRESULT PublishChoices (CTritonDomArena* arena)
{
	HRESULT hr;
	CTritonDomMoves moves;
	Check(moves.Split(arena));
	if(arena->Detached())
	{
		Check(moves.Prepare(NULL));
		moves.Commit(NULL);
	}
	else
	{
		hr = arena->owner->document->ProjectNativeEdit(moves);
	}

Cleanup:
	return hr;
}

// Only the typed choice setters supply attribute names and values here.
// Rebuild the live or detached select before committing its new attributes.
HRESULT CTritonHtmlElement::WriteChoiceAttribute (PCWSTR key, BSTR value, bool clear)
{
	HRESULT hr;
	TStackRef<CTritonHtmlElement> self(this);
	TritonLiveBatch batch = {0};
	VARIANT_BOOL removed;
	CStackBSTR name(key);
	CheckAlloc(name);
	{
		CTritonDomArena* arena = m_arena;
		CTritonDomEditScope storage(arena);
		GumboNode* node = m_node;
		GumboVector original = node->v.element.attributes;
		Check(WriteDomAttribute(arena, node, name, value, 0, clear ? &removed : NULL, &batch));
		hr = PublishChoices(arena);
		if(FAILED(hr))
		{
			node->v.element.attributes = original;
			goto Cleanup;
		}
	}
	if(Entry().iField >= 0)
	{
		m_srContent->Forms()->Changed(Entry().iField);
	}

Cleanup:
	return hr;
}

HRESULT CTritonHtmlElement::SetChoiceFlag (bool enabled)
{
	HRESULT hr;
	Check(CheckFieldAccess());
	const bool option = Entry().iOption >= 0;
	CheckIf(!ChoiceTag(m_node, option ? GUMBO_TAG_OPTION : GUMBO_TAG_SELECT), E_INVALIDARG);
	CheckIf(!m_arena->Detached() && !ChoiceContainer(option ? m_node->parent : m_node), E_ACCESSDENIED);
	CheckIfIgnore(enabled == (NULL != gumbo_get_attribute(&m_node->v.element.attributes, option ? "disabled" : "multiple")), S_OK);
	hr = WriteChoiceAttribute(option ? L"disabled" : L"multiple", NULL, !enabled);

Cleanup:
	return hr;
}

// IHTMLInputElement shares these signatures. Its size denotes a text width.
IFACEMETHODIMP CTritonHtmlElement::get_size (LONG* value)
{
	HRESULT hr;
	CheckIf(!value, E_POINTER);
	*value = 0;
	Check(CheckFieldAccess(false));
	CheckIf(Entry().tag != GUMBO_TAG_SELECT, E_NOTIMPL);
	CheckIf(!m_arena->owner->document->IsNativeDomActive(), OLE_E_NOT_INPLACEACTIVE);
	*value = Field().rows;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::put_size (LONG value)
{
	HRESULT hr;
	CStackBSTR text;
	Check(CheckFieldAccess());
	CheckIf(!ChoiceTag(m_node, GUMBO_TAG_SELECT), E_NOTIMPL);
	CheckIf(value < 0 || value > TritonMaxSelectRows, E_INVALIDARG);
	CheckIf(!m_arena->Detached() && !ChoiceContainer(m_node), E_ACCESSDENIED);
	// Explicit size=1 and an absent size look alike until multiple changes.
	// Zero removes the attribute so the mode determines the default again.
	const GumboAttribute* attr = gumbo_get_attribute(&m_node->v.element.attributes, "size");
	if(value)
	{
		WCHAR buffer[8];
		INT length;
		Check(Formatting::TPrintF(buffer, ARRAYSIZE(buffer), &length, L"%d", static_cast<INT>(value)));
		if(attr)
		{
			CStackBSTR current;
			Check(TritonUtf8ToBstr(attr->value, TStrLenChecked(attr->value), &current));
			CheckIfIgnore(!lstrcmpW(current, buffer), S_OK);
		}
		text.Attach(SysAllocStringLen(buffer, length));
		CheckAlloc(text);
	}
	else
	{
		CheckIfIgnore(!attr, S_OK);
	}
	hr = WriteChoiceAttribute(L"size", text, !value);

Cleanup:
	return hr;
}

// Trim the flattened tail in one pass, retaining optgroups, whitespace,
// non-option children and every surviving identity. Touch saves the original
// vectors for rollback if validation or projection fails.
static HRESULT TrimChoices (TritonLiveBatch& batch, GumboNode* parent, LONG& keep)
{
	HRESULT hr = S_OK;
	GumboVector& children = MutableChildren(parent);
	UINT write = 0;
	for(UINT i = 0; i < children.length; ++i)
	{
		GumboNode* child = DomChildAt(&children, i);
		if(ChoiceTag(child, GUMBO_TAG_OPTGROUP))
		{
			Check(TrimChoices(batch, child, keep));
		}
		else if(ChoiceTag(child, GUMBO_TAG_OPTION))
		{
			if(!keep)
			{
				CheckIf(!LiveBranch(batch.arena, child, false), E_ACCESSDENIED);
				if(i == write)
				{
					Check(batch.Touch(parent, children.length));
				}
				child->parent = NULL;
				child->index_within_parent = 0;
				continue;
			}
			--keep;
		}
		children.data[write++] = child;
	}
	children.length = write;
	IndexChildren(parent, 0);

Cleanup:
	return hr;
}

static HRESULT ResizeChoices (CTritonDomArena* arena, GumboNode* select, LONG count, LONG length)
{
	HRESULT hr;
	CTritonDomEditScope storage(arena);
	TritonLiveBatch batch = {0};
	batch.arena = arena;
	if(length < count)
	{
		Check(TrimChoices(batch, select, length));
	}
	else
	{
		GumboVector& children = MutableChildren(select);
		UINT depth = 1;
		for(GumboNode* parent = select; parent; parent = parent->parent)
		{
			++depth;
		}
		CheckIf(depth > 256, HRESULT_FROM_WIN32(ERROR_STACK_OVERFLOW));
		Check(batch.Touch(select, children.length + length - count));
		for(LONG i = count; i < length; ++i)
		{
			GumboNode* option = static_cast<GumboNode*>(arena->Allocate(sizeof(GumboNode)));
			CheckAlloc(option);
			option->type = GUMBO_NODE_ELEMENT;
			option->v.element.tag = GUMBO_TAG_OPTION;
			option->v.element.start_pos.offset = arena->NextTextPosition();
			option->parent = select;
			option->index_within_parent = children.length;
			children.data[children.length++] = option;
		}
	}
	hr = PublishChoices(arena);

Cleanup:
	if(FAILED(hr))
	{
		for(TritonLiveBatch::Saved* item = batch.saved; item; item = item->next)
		{
			BindDomChildren(item->parent, item->original);
		}
	}
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::put_length (LONG length)
{
	HRESULT hr;
	TStackRef<CTritonHtmlElement> self(this);
	Check(CheckFieldAccess());
	CheckIf(Entry().tag != GUMBO_TAG_SELECT, E_NOTIMPL);
	CheckIf(length < 0, E_INVALIDARG);
	CheckIf(length > TritonMaxOptions, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	CheckIf(!m_arena->Detached() && !ChoiceContainer(m_node), E_ACCESSDENIED);
	LONG count = static_cast<LONG>(Field().choices.Length());
	CheckIfIgnore(length == count, S_OK);
	Check(ResizeChoices(m_arena, m_node, count, length));
	m_srContent->Forms()->Changed(Entry().iField);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::put_text (BSTR value)
{
	HRESULT hr;
	TStackRef<CTritonHtmlElement> self(this);
	TritonLiveBatch batch = {0};
	Check(CheckFieldAccess());
	CheckIf(SysStringLen(value) > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	hr = EditTritonNode(batch, this, NULL, NULL, NULL, true, value, NativeOptionEdit);

Cleanup:
	return hr;
}

// Numeric indices always count options. An individual option joins the
// anchor's group, while a whole group goes before that group.
HRESULT CTritonHtmlElement::EditChoice (CTritonDomBinding* added, GumboNode* option)
{
	HRESULT hr;
	TStackRef<IHTMLDOMNode> container;
	TStackRef<IHTMLDOMNode> node;
	TStackRef<ITritonDomBinding> parent;
	TStackRef<ITritonDomBinding> position;
	CTritonDomBinding* target = this;
	CTritonDomBinding* anchor = NULL;
	TritonLiveBatch batch = {0};
	const bool group = added && ChoiceTag(added->Node(), GUMBO_TAG_OPTGROUP);
	if(option)
	{
		if(group)
		{
			if(ChoiceTag(option, GUMBO_TAG_OPTION) && ChoiceTag(option->parent, GUMBO_TAG_OPTGROUP))
			{
				option = option->parent;
			}
			CheckIf(option->parent != m_node || (!ChoiceTag(option, GUMBO_TAG_OPTION) &&
				!ChoiceTag(option, GUMBO_TAG_OPTGROUP)), E_INVALIDARG);
		}
		else
		{
			CheckIf(!ChoiceTag(option, GUMBO_TAG_OPTION) || OwningSelect(option->parent) != m_node, E_INVALIDARG);
		}
		Check(CreateBoundNode(m_arena, option, &node));
		Check(node.QueryInterface(&position));
		anchor = position->GetBinding();
		if(option->parent != m_node)
		{
			Check(CreateBoundNode(m_arena, option->parent, &container));
			Check(container.QueryInterface(&parent));
			target = parent->GetBinding();
		}
	}
	Check(EditTritonNode(batch, target, added, added ? NULL : anchor, added ? anchor : NULL,
		false, NULL, group ? NativeGroupEdit : NativeOptionEdit));
	// Group transactions refresh both selects after publishing the move.
	if(!group)
	{
		m_srContent->Forms()->Changed(Entry().iField);
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::add (IHTMLElement* element, VARIANT before)
{
	HRESULT hr;
	TStackRef<CTritonHtmlElement> self(this);
	TStackRef<ITritonDomBinding> child;
	TStackRef<ITritonDomBinding> reference;
	GumboNode* option = NULL;
	LONG index = -1;
	Check(CheckFieldAccess());
	CheckIf(!element, E_INVALIDARG);
	Check(element->QueryInterface(&child));
	switch(before.vt)
	{
	case VT_EMPTY:
	case VT_NULL:
		break;
	case VT_ERROR:
		CheckIf(before.scode != DISP_E_PARAMNOTFOUND, DISP_E_TYPEMISMATCH);
		break;
	case VT_I2:
	case VT_I4:
		index = before.vt == VT_I2 ? before.iVal : before.lVal;
		break;
	case VT_DISPATCH:
	case VT_UNKNOWN:
		{
			IUnknown* object = before.vt == VT_DISPATCH ? before.pdispVal : before.punkVal;
			if(object)
			{
				Check(object->QueryInterface(&reference));
			}
		}
		break;
	default:
		Check(DISP_E_TYPEMISMATCH);
	}
	// QueryInterface on host-provided arguments may reenter the document.
	Check(CheckFieldAccess());
	if(reference)
	{
		CheckIf(reference->GetBinding()->Arena() != static_cast<CTritonDomArena*>(m_arena), E_INVALIDARG);
		option = reference->GetBinding()->Node();
	}
	else if(index >= 0 && index < Field().choices.Length())
	{
		option = m_srContent->GetElement(Field().choices[index]->element).node;
	}
	hr = EditChoice(child->GetBinding(), option);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::remove (LONG index)
{
	HRESULT hr;
	TStackRef<CTritonHtmlElement> self(this);
	Check(CheckFieldAccess());
	CheckIfIgnore(index < 0 || index >= Field().choices.Length(), S_FALSE);
	hr = EditChoice(NULL, m_srContent->GetElement(Field().choices[index]->element).node);

Cleanup:
	return hr;
}

static HRESULT AttributeName (BSTR name, LONG flags, CHAR (&utf8)[4096])
{
	HRESULT hr;
	Check(ReadDomName(name, false, utf8));
	if(!(flags & 1))
	{
		if(0 == lstrcmpiA(utf8, "className"))
		{
			CopyMemory(utf8, "class", sizeof("class"));
		}
		for(PSTR ch = utf8; *ch; ch++)
		{
			if('A' <= *ch && *ch <= 'Z')
			{
				*ch += 'a' - 'A';
			}
		}
	}

Cleanup:
	return hr;
}

static UINT FindDomAttribute (const GumboVector& attributes, PCSTR name, LONG flags)
{
	for(UINT i = 0; i < attributes.length; i++)
	{
		const GumboAttribute* attribute = static_cast<const GumboAttribute*>(attributes.data[i]);
		if(0 == ((flags & 1) ? lstrcmpA(attribute->name, name) : lstrcmpiA(attribute->name, name)))
		{
			return i;
		}
	}
	return attributes.length;
}

static HRESULT ReadDomAttribute (const GumboNode* node, BSTR name, LONG flags, VARIANT* value, const CTritonDocument* live)
{
	HRESULT hr;
	CHAR utf8[4096];
	CheckIf(!value, E_POINTER);
	VariantInit(value);
	value->vt = VT_NULL;
	Check(AttributeName(name, flags, utf8));
	PCSTR open = NULL;
	if(0 == lstrcmpA(utf8, "open") && EffectiveOpen(live, node, open))
	{
		if(open)
		{
			Check(TritonUtf8ToBstr(open, TStrLenChecked(open), &value->bstrVal));
			value->vt = VT_BSTR;
		}
		goto Cleanup;
	}
	const GumboVector& attributes = node->v.element.attributes;
	UINT index = FindDomAttribute(attributes, utf8, flags);
	if(index < attributes.length)
	{
		const GumboAttribute* attribute = static_cast<const GumboAttribute*>(attributes.data[index]);
		Check(TritonUtf8ToBstr(attribute->value, TStrLenChecked(attribute->value), &value->bstrVal));
		value->vt = VT_BSTR;
	}

Cleanup:
	return hr;
}

HRESULT TritonLiveBatch::Attribute (CTritonDomBinding* target, BSTR name, BSTR value, bool style)
{
	HRESULT hr;
	CTritonDomArena* storage = target->Arena();
	GumboNode* node = target->Node();
	VARIANT_BOOL removed;
	CHAR key[4096];
	CheckIf(!storage->owner || !storage->owner->guard || !IsElement(node) ||
		node->v.element.tag_namespace != GUMBO_NAMESPACE_HTML, E_ACCESSDENIED);
	Check(ReadDomName(name, false, key));
	// New capabilities require an explicit decision. Never forward an
	// unrestricted script attribute name through the editor's COM setter.
	if(style)
	{
		CheckIf(strcmp(key, "style"), E_ACCESSDENIED);
	}
	else
	{
		const GumboElement& element = node->v.element;
		if(!OrdinaryAttribute(element.tag, key))
		{
			const GumboAttribute* current = gumbo_get_attribute(&element.attributes, "type");
			bool input = element.tag == GUMBO_TAG_INPUT;
			CheckIf(input && current && !LocalInputType(current->value), E_ACCESSDENIED);
			bool type = input && !strcmp(key, "type");
			bool address = (element.tag == GUMBO_TAG_A || element.tag == GUMBO_TAG_BASE) && !strcmp(key, "href");
			CheckIf(!type && !storage->Detached(), E_ACCESSDENIED);
			if(!address && !(input && !strcmp(key, "name")))
			{
				CHAR text[32] = {0};
				if(value && !strcmp(key, "type"))
				{
					CheckIf(!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, -1, text,
						ARRAYSIZE(text), NULL, NULL), E_ACCESSDENIED);
				}
				CheckIf(!ConstructionAttribute(element.tag, key, value ? text : NULL), E_ACCESSDENIED);
			}
		}
	}
	if(value)
	{
		for(UINT i = 0; i < SysStringLen(value); ++i)
		{
			CheckIf(!value[i], E_INVALIDARG);
		}
	}
	const GumboAttribute* existing = gumbo_get_attribute(&node->v.element.attributes, key);
	CheckIfIgnore(!value && !existing, S_OK);
	if(existing && value)
	{
		CStackBSTR previous;
		UINT bytes = TStrLenChecked(existing->value);
		if(bytes <= SysStringLen(value) * 3)
		{
			Check(TritonUtf8ToBstr(existing->value, bytes, &previous));
			CheckIfIgnore(SysStringLen(value) == previous.Length() &&
				!memcmp(previous, value, SysStringByteLen(value)), S_OK);
		}
	}
	if(!storage->Detached())
	{
		Check(storage->owner->document->BeginLiveEdit());
		Check(TouchAttributes(storage, node));
	}
	{
		CTritonDomEditScope transaction(storage);
		GumboVector saved = node->v.element.attributes;
		CTritonTextContent* fields = storage->Detached() ? target->Projection() : storage->owner->document->GetTextContent();
		if(fields && value && !strcmp(key, "type") && node->v.element.tag == GUMBO_TAG_INPUT &&
			(!lstrcmpiW(value, L"checkbox") || !lstrcmpiW(value, L"radio")))
		{
			sysint index = fields->FindDomElement(node);
			if(index >= 0 && fields->GetElement(index).iField >= 0)
			{
				const TritonFormControl& old = fields->Forms()->Control(fields->GetElement(index).iField);
				if(old.IsText() && old.kind != TritonFormControl::Password && SysStringLen(old.value))
				{
					CStackBSTR attr(SLP(L"value"));
					CheckAlloc(attr);
					Check(WriteDomAttribute(storage, node, attr, old.value, 1, NULL, this));
				}
			}
		}
		hr = WriteDomAttribute(storage, node, name, value, 1, value ? NULL : &removed, this);
		if(SUCCEEDED(hr) && storage->Detached() && fields && !style && !OrdinaryAttribute(node->v.element.tag, key))
		{
			// Stage a fresh control projection before releasing the old kind.
			CTritonDomMoves moves;
			hr = moves.Split(storage, NULL, NULL);
			if(SUCCEEDED(hr))
			{
				hr = moves.Prepare(NULL);
			}
			if(SUCCEEDED(hr) && storage->Permitted())
			{
				moves.Commit(NULL);
			}
			else if(SUCCEEDED(hr))
			{
				hr = E_ABORT;
			}
		}
		if(FAILED(hr))
		{
			node->v.element.attributes = saved;
		}
	}

Cleanup:
	return hr;
}

HRESULT TritonStyleInput (BSTR value, CMemoryStream& buffer)
{
	HRESULT hr;
	UINT units = SysStringLen(value);
	CheckIf(units > 32768, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	int bytes = units ? WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, units, NULL, 0, NULL, NULL) : 0;
	CheckIf((!bytes && units) || bytes > 32768, E_INVALIDARG);
	PBYTE target;
	Check(buffer.WriteAdvance(&target, bytes + 1));
	if(bytes)
	{
		CheckIf(bytes != WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, units, reinterpret_cast<PSTR>(target),
			bytes, NULL, NULL) || memchr(target, 0, bytes), E_INVALIDARG);
	}
	target[bytes] = 0;

Cleanup:
	return hr;
}

static HRESULT TransformInline (TritonInlineOperation operation, PCSTR source, PCSTR name, BSTR value,
	BSTR* result, bool important = false, LONG* position = NULL)
{
	HRESULT hr;
	CMemoryStream input;
	CMemoryStream output;
	CTritonCssSheet sheet(false, CssScreen);
	UINT index = position ? static_cast<UINT>(*position) : 0;
	if(result)
	{
		*result = NULL;
	}
	Check(TritonStyleInput(value, input));
	Check(sheet.Inline(operation, source, name, reinterpret_cast<PCSTR>(input.GetReadPtr()), important, index, output));
	if(InlineCount == operation)
	{
		*position = static_cast<LONG>(index);
		goto Cleanup;
	}
	CheckIfIgnore(S_FALSE == hr, S_FALSE);
	CheckIf(output.DataRemaining() > 32768, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	hr = TritonUtf8ToBstr(output.DataRemaining() ? reinterpret_cast<PCSTR>(output.GetReadPtr()) : "",
		output.DataRemaining(), result);

Cleanup:
	return hr;
}

static HRESULT WriteDomAttribute (CTritonDomArena* arena, GumboNode* node, BSTR name, BSTR value, LONG flags,
	VARIANT_BOOL* removed, TritonLiveBatch* batch, bool typedEdit)
{
	HRESULT hr;
	if(!arena->owner || arena->owner->thread != GetCurrentThreadId())
	{
		return RPC_E_WRONG_THREAD;
	}
	CTritonDomEditScope storage(arena);
	CTritonDocument::DomEditSnapshot snapshot;
	bool native = false;
	bool detachedLabel = false;
	const GumboNode* changedSelect = NULL;
	CStackBSTR validated;
	CHAR utf8[4096];
	CTritonDocument* document;
	GumboVector changed = {0};
	GumboVector previous;
	GumboAttribute* replacement = NULL;
	PCSTR text = NULL;
	PSTR key = NULL;
	if(removed)
	{
		*removed = VARIANT_FALSE;
	}
	Check(AttributeName(name, flags, utf8));
	document = NULL;
	const GumboNode* fragment = NULL;
	if(!batch)
	{
		Check(CheckMutation(arena, node, &document, &native, &fragment));
		const bool optionLabel = ChoiceTag(node, GUMBO_TAG_OPTION) && !strcmp(utf8, "label");
		if(fragment)
		{
			// CTritonStyle already validated the complete declaration list.
			// Keep raw style attributes and other typed exceptions out of fragments.
			const bool validatedStyle = typedEdit && !strcmp(utf8, "style");
			CheckIf(!LiveContainer(node, fragment) ||
				(!validatedStyle && !OrdinaryAttribute(node->v.element.tag, utf8)), E_ACCESSDENIED);
		}
		else if(optionLabel && !document && arena->Detached() && !arena->Basic() && !arena->owner->document->IsDesignMode())
		{
			// Named and typed writes must refresh the same detached option.
			Check(CheckFragmentEdit(arena));
			detachedLabel = true;
		}
		if(native)
		{
			CheckIf(node->v.element.tag_namespace != GUMBO_NAMESPACE_HTML, E_ACCESSDENIED);
			if(!strcmp(utf8, "style"))
			{
				if(!typedEdit && !removed)
				{
					Check(TransformInline(InlineReplace, "", "", value, &validated));
					value = validated;
				}
			}
			else if(optionLabel)
			{
				CheckIf(!ChoiceContainer(node->parent), E_ACCESSDENIED);
				changedSelect = OwningSelect(node->parent);
			}
			else if(ChoiceTag(node, GUMBO_TAG_OPTGROUP) && (!strcmp(utf8, "label") || !strcmp(utf8, "disabled")))
			{
				// Only native edits on direct groups may change the owning select this way.
				CheckIf(!ChoiceTag(node->parent, GUMBO_TAG_SELECT) || !ChoiceContainer(node->parent), E_ACCESSDENIED);
				changedSelect = node->parent;
			}
			else
			{
				// Only typed setters supply these fixed names and checked values.
				const bool checked = typedEdit && (!strcmp(utf8, "tabindex") || !strcmp(utf8, "required") ||
					!strcmp(utf8, "minlength") || !strcmp(utf8, "maxlength") || !strcmp(utf8, "min") ||
					!strcmp(utf8, "max") || !strcmp(utf8, "step"));
				CheckIf(!checked && !OrdinaryAttribute(node->v.element.tag, utf8), E_ACCESSDENIED);
			}
		}
		if(optionLabel && (native || detachedLabel) && !removed)
		{
			CheckIf(SysStringByteLen(value) % sizeof(WCHAR), E_INVALIDARG);
			CheckIf(SysStringLen(value) > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		}
	}
	previous = node->v.element.attributes;
	UINT index = FindDomAttribute(previous, utf8, flags);
	CheckIfIgnore(removed && index == previous.length, S_OK);
	if((native || fragment || detachedLabel) && !removed && index < previous.length)
	{
		const GumboAttribute* old = static_cast<const GumboAttribute*>(previous.data[index]);
		CStackBSTR current;
		Check(TritonUtf8ToBstr(old->value, TStrLenChecked(old->value), &current));
		CheckIfIgnore(current.Length() == SysStringLen(value) &&
			(!current.Length() || !memcmp(current, value, SysStringByteLen(value))), S_OK);
	}
	changed.length = previous.length;
	if(removed)
	{
		changed.length--;
	}
	else if(index == previous.length)
	{
		changed.length++;
	}
	changed.capacity = changed.length;
	if(changed.length)
	{
		changed.data = static_cast<void**>(arena->Allocate(changed.length * sizeof(void*)));
		CheckAlloc(changed.data);
	}
	if(!removed)
	{
		replacement = static_cast<GumboAttribute*>(arena->Allocate(sizeof(GumboAttribute)));
		CheckAlloc(replacement);
		if(index < previous.length)
		{
			*replacement = *static_cast<const GumboAttribute*>(previous.data[index]);
		}
		else
		{
			INT length = TStrLenChecked(utf8) + 1;
			key = static_cast<PSTR>(arena->Allocate(length));
			CheckAlloc(key);
			CopyMemory(key, utf8, length);
			replacement->name = key;
		}
		Check(arena->CopyUtf8(value, &text));
		replacement->value = text;
	}
	UINT i = 0;
	for(UINT j = 0; j < previous.length; j++)
	{
		if(j != index)
		{
			changed.data[i++] = previous.data[j];
		}
		else if(replacement)
		{
			changed.data[i++] = replacement;
		}
	}
	if(index == previous.length)
	{
		changed.data[i] = replacement;
	}
	CheckIf(batch && !arena->Permitted(), E_ABORT);
	if(!native)
	{
		Check(snapshot.Capture(document));
	}
	if(document && IsTritonDetails(node) && (0 == lstrcmpiA(utf8, "open") || 0 == lstrcmpiA(utf8, "name")))
	{
		snapshot.SetDisclosureChange(node, !removed && 0 == lstrcmpiA(utf8, "open") && index == previous.length);
	}
	node->v.element.attributes = changed;
	if(detachedLabel)
	{
		hr = PublishChoices(arena);
	}
	else if(fragment)
	{
		hr = RefreshFragment(arena);
	}
	else if(native)
	{
		hr = document->ProjectNativeEdit(snapshot.moves);
	}
	else
	{
		hr = document ? document->ProjectDomEdit(document->GetTextContent()->GetTextLength(), 0, snapshot) : S_OK;
	}
	if(FAILED(hr))
	{
		node->v.element.attributes = previous;
	}
	else
	{
		if(!batch)
		{
			arena->Free(previous.data);
		}
		changed.data = NULL;
		replacement = NULL;
		text = NULL;
		key = NULL;
		if(removed)
		{
			*removed = VARIANT_TRUE;
		}
		if(changedSelect && arena->owner->document == document)
		{
			TStackRef<CTritonTextContent> content(document->GetTextContent());
			NotifyGroupChange(content, changedSelect);
		}
	}

Cleanup:
	arena->Free(changed.data);
	arena->Free(replacement);
	arena->Free(const_cast<PSTR>(text));
	arena->Free(key);
	return hr;
}

HRESULT CreateTritonElement (CTritonTextContent* pContent, sysint iElement, IHTMLElement** ppElement)
{
	HRESULT hr = S_OK;
	CheckIf(!ppElement, E_POINTER);
	*ppElement = NULL;
	if(pContent && iElement >= 0)
	{
		IHTMLElement* object = pContent->GetElement(iElement).object;
		if(object)
		{
			SetInterface(*ppElement, object);
		}
		else
		{
			CTritonDomBinding* binding = CTritonDomBinding::Find(pContent->DomArena(), pContent->GetElement(iElement).node);
			if(binding)
			{
				Check(static_cast<IHTMLDOMNode*>(binding)->QueryInterface(ppElement));
			}
			else
			{
				TritonNodeIdentity identity;
				Check(pContent->DomArena()->Identify(pContent->GetElement(iElement).node, identity));
				*ppElement = __new CTritonHtmlElement(pContent, iElement);
				CheckAlloc(*ppElement);
			}
			pContent->SetElementObject(iElement, *ppElement);
		}
	}

Cleanup:
	return hr;
}

#include "TritonStyle.inl"

static VOID RebaseTritonElement (IHTMLElement* element, CTritonTextContent* content, sysint index, CTritonDomArena* arena, GumboNode* node)
{
	static_cast<CTritonHtmlElement*>(static_cast<CTritonHtmlElementBase*>(element))->Rebase(content, index, arena, node);
}

HRESULT GetDetachedTritonWrapper (CTritonDomArena* arena, IHTMLElement* element, GumboNode** wrapper, CTritonDomMoves& moves)
{
	HRESULT hr;
	TStackRef<ITritonDomBinding> binding;
	Check(element->QueryInterface(&binding));
	CTritonDomBinding* current = binding->GetBinding();
	GumboNode* node = current->Node();
	CheckIfIgnore(!current->Arena()->Detached() || !IsElement(node) || node->parent || node->v.element.children.length, S_FALSE);
	hr = moves.Join(arena, current->Arena(), node, wrapper);

Cleanup:
	return hr;
}

HRESULT GetTritonMarkupElement (CTritonTextContent* content, IHTMLElement* element, sysint& index, bool* scoped, BSTR* opening)
{
	HRESULT hr;
	TStackRef<ITritonDomBinding> binding;
	CheckIf(!element, E_INVALIDARG);
	Check(element->QueryInterface(&binding));
	CTritonDomBinding* nodeBinding = binding->GetBinding();
	GumboNode* node = nodeBinding->Node();
	CheckIf(!IsElement(node), E_INVALIDARG);
	CheckIf(!content->DomArena()->owner || content->DomArena()->owner->Resolve(nodeBinding->Identity()) != node, E_INVALIDARG);
	index = content->FindDomElement(node);
	if(scoped)
	{
		*scoped = !IsVoidElement(node->v.element);
	}
	if(opening)
	{
		CheckIf(index >= 0 || node->parent ||
			static_cast<CTritonDomOwner*>(nodeBinding->Arena()->owner) != content->DomArena()->owner, E_INVALIDARG);
		Check(GetTritonEditTag(content->DomArena()->serialization, node, NULL, NULL, false, opening));
	}

Cleanup:
	return hr;
}

VOID AdoptTritonMarkupElement (CTritonTextContent* content, sysint index, IHTMLElement* element)
{
	RebaseTritonElement(element, content, index, content->DomArena(), content->GetElement(index).node);
	content->SetElementObject(index, element);
}

HRESULT SetTritonMarkupAttributes (CTritonTextContent* content, IHTMLElement* element, PCWSTR attributes)
{
	HRESULT hr;
	TArray<GumboNode*> children;
	TStackRef<ITritonDomBinding> binding;
	CStackBSTR html;
	Check(element->QueryInterface(&binding));
	CTritonDomBinding* target = binding->GetBinding();
	UINT length = TStrLenChecked(attributes);
	CheckIf(length > TRITON_MAX_INPUT_BYTES, E_INVALIDARG);
	html.Attach(SysAllocStringLen(NULL, length + StaticLength(L"<div ></div>")));
	CheckAlloc(html);
	BSTR text = html;
	CopyMemory(text, L"<div ", StaticLength(L"<div ") * sizeof(WCHAR));
	CopyMemory(text + StaticLength(L"<div "), attributes, length * sizeof(WCHAR));
	CopyMemory(text + StaticLength(L"<div ") + length, L"></div>", StaticLength(L"></div>") * sizeof(WCHAR));
	{
		CTritonDomEditScope storage(target->Arena());
		Check(ParseTritonDomChildren(target->Arena(), html, true, content->GetElement(content->GetBodyIndex()).node, children));
		CheckIf(children.Length() != 1 || !IsElement(children[0]) || children[0]->v.element.tag != GUMBO_TAG_DIV ||
			children[0]->v.element.children.length, E_INVALIDARG);
		target->Node()->v.element.attributes = children[0]->v.element.attributes;
	}

Cleanup:
	return hr;
}

VOID CTritonTextContent::CommitEdit (CTritonTextContent& next, const TArray<sysint>& mapping)
{
	CTritonDomArena* beforeArena = DomArena();
	CTritonDomArena* afterArena = next.DomArena();
	for(sysint i = 0; i < mapping.Length(); i++)
	{
		TritonStyledElement& before = m_aElements[i];
		sysint dst = mapping[i];
		if(dst >= 0)
		{
			TritonStyledElement& after = next.m_aElements[dst];
			if(before.dialogMode == after.dialogMode)
			{
				CopyMemory(after.scrollOffset, before.scrollOffset, sizeof(after.scrollOffset));
			}
			if(beforeArena != afterArena)
			{
				NodeHeader(after.node).serial = NodeHeader(before.node).serial;
			}
			if(before.object)
			{
				IHTMLElement* object = before.object;
				RebaseTritonElement(object, this, dst, afterArena, after.node);
				after.object = object;
			}
			if(before.iFrame >= 0 && after.iFrame >= 0)
			{
				TritonInlineFrame*& retained = m_frames[before.iFrame];
				TritonInlineFrame*& staged = next.m_frames[after.iFrame];
				retained->width.Attach(staged->width.Detach());
				retained->height.Attach(staged->height.Detach());
				SwapData(retained, staged);
				staged->element = dst;
			}
		}
		else
		{
			if(before.iParent >= 0 && mapping[before.iParent] >= 0)
			{
				before.iParent = -1;
				if(beforeArena != afterArena)
				{
					before.node->parent = NULL;
				}
			}
			if(before.object)
			{
				IHTMLElement* object = before.object;
				RebaseTritonElement(object, &next, i, beforeArena, before.node);
				before.object = object;
			}
		}
	}
	// Live imports have already staged their adapters in CTritonDomMoves.
	// Survivors were mapped above. Avoid a binding-list search per element.
	bool staged = afterArena->owner && afterArena->owner->guard;
	for(sysint i = 0; !staged && i < next.m_aElements.Length(); i++)
	{
		TritonStyledElement& after = next.m_aElements[i];
		if(!after.object)
		{
			CTritonDomBinding* binding = CTritonDomBinding::Find(afterArena, after.node);
			if(binding)
			{
				CTritonHtmlElement* element = static_cast<CTritonHtmlElement*>(binding);
				element->Rebase(this, i, afterArena, after.node);
				after.object = element;
			}
		}
	}
	m_boundaries.Swap(next.m_boundaries);
	SwapPresentation(next);
	m_frames.Swap(next.m_frames);
	m_freeOptions.Swap(next.m_freeOptions);
	TStackRef<CTritonForms> previous;
	previous.Attach(m_srForms.Detach());
	m_srForms.Attach(next.m_srForms.Detach());
	next.m_srForms.Attach(previous.Detach());
	BSTR base = m_baseTarget.Detach();
	m_baseTarget.Attach(next.m_baseTarget.Detach());
	next.m_baseTarget.Attach(base);
}

HRESULT CreateTritonBody (const GumboNode* document, CTritonTextContent* pContent, IHTMLElement** ppBody,
	CTritonBoundaryIndex* boundaries)
{
	HRESULT hr;
	CMemoryStream stm;
	sysint iNext = 0;
	const GumboDocument& data = document->v.document;
	sysint root = -1;
	if(boundaries)
	{
		Check(boundaries->Enter(document, -1, -1, 0, root));
	}
	if(data.has_doctype)
	{
		Check(AppendMarkup(stm, "<!doctype "));
		Check(AppendMarkup(stm, data.name));
		if(data.public_identifier && *data.public_identifier)
		{
			Check(AppendMarkup(stm, " PUBLIC \""));
			Check(AppendMarkup(stm, data.public_identifier));
			Check(AppendMarkup(stm, "\""));
		}
		if(data.system_identifier && *data.system_identifier)
		{
			Check(AppendMarkup(stm, data.public_identifier && *data.public_identifier ? " \"" : " SYSTEM \""));
			Check(AppendMarkup(stm, data.system_identifier));
			Check(AppendMarkup(stm, "\""));
		}
		Check(AppendMarkup(stm, ">"));
	}
	ULONG inner = stm.DataRemaining();
	for(UINT i = 0; i < data.children.length; i++)
	{
		Check(SerializeNode(static_cast<const GumboNode*>(data.children.data[i]), pContent, stm, iNext,
			pContent->DomArena()->serialization, NULL, boundaries, root));
	}
	if(boundaries)
	{
		boundaries->Leave(root, inner, stm.DataRemaining(), stm.DataRemaining(), stm.GetReadPtr(), false);
	}
	pContent->SetMarkup(stm);
	hr = ppBody ? CreateTritonElement(pContent, pContent->GetBodyIndex(), ppBody) : S_OK;

Cleanup:
	return hr;
}

class CTritonFormCollection : public CBaseUnknown, public IHTMLElementCollection
{
	TStackRef<CTritonTextContent> m_srContent;
	TStackRef<CTritonHtmlElement> m_select;
	TStackRef<CTritonDomOwner> m_srDocument;
	ULONG m_revision;
	TArray<IHTMLElement*> m_elements;
	CStackBSTR m_tag;
	CStackBSTR m_name;

	HRESULT ReadDocumentElements (CTritonTextContent* content, ULONG revision)
	{
		HRESULT hr = S_OK;
		TArray<IHTMLElement*> elements;
		const bool all = m_tag && 0 == lstrcmpW(m_tag, L"*");
		for(sysint i = 0; i < content->ElementCount(); i++)
		{
			const TritonStyledElement& entry = content->GetElement(i);
			CStackBSTR match;
			if(m_name)
			{
				const GumboAttribute* name = gumbo_get_attribute(&entry.node->v.element.attributes, "name");
				if(!name)
				{
					continue;
				}
				Check(TritonUtf8ToBstr(name->value, TStrLenChecked(name->value), &match));
				if(0 != lstrcmpW(match, m_name))
				{
					continue;
				}
			}
			else if(!all)
			{
				PCWSTR tag = entry.bstrTag;
				if(!tag)
				{
					PCSTR name = gumbo_normalized_tagname(static_cast<GumboTag>(entry.tag));
					Check(TritonUtf8ToBstr(name, TStrLenChecked(name), &match));
					tag = match;
				}
				if(0 != lstrcmpiW(tag, m_tag))
				{
					continue;
				}
			}
			TStackRef<IHTMLElement> element;
			Check(CreateTritonElement(content, i, &element));
			Check(elements.Append(element));
			element.Detach();
		}
		m_elements.Swap(elements);
		m_srContent.Set(content);
		m_revision = revision;

	Cleanup:
		for(sysint i = 0; i < elements.Length(); i++)
		{
			elements[i]->Release();
		}
		return hr;
	}

	HRESULT Refresh ()
	{
		HRESULT hr = S_OK;
		if(m_select && (static_cast<CTritonTextContent*>(m_select->m_srContent) != m_srContent ||
			(m_srContent->Document() && m_srContent->Document()->Revision() != m_revision)))
		{
			// Rebuild a retained options collection only after publication.
			TStackRef<CTritonFormCollection> updated;
			updated.Attach(__new CTritonFormCollection(m_select->m_srContent));
			CheckAlloc(updated);
			Check(updated->Initialize(-1, m_select->Entry().iField));
			m_elements.Swap(updated->m_elements);
			m_srContent.Set(m_select->m_srContent);
			m_revision = updated->m_revision;
		}
		CTritonDocument* document = m_srDocument ? m_srDocument->document : NULL;
		CTritonTextContent* content = document ? document->GetTextContent() : NULL;
		if(content && (content != m_srContent || document->Revision() != m_revision))
		{
			hr = ReadDocumentElements(content, document->Revision());
		}

	Cleanup:
		return hr;
	}

	HRESULT AppendElement (sysint index)
	{
		HRESULT hr;
		TStackRef<IHTMLElement> element;
		Check(CreateTritonElement(m_srContent, index, &element));
		Check(m_elements.Append(element));
		element.Detach();

	Cleanup:
		return hr;
	}

public:
	explicit CTritonFormCollection (CTritonTextContent* pContent) : m_srContent(pContent), m_revision(0)
	{
	}

	virtual ~CTritonFormCollection ()
	{
		for(sysint i = 0; i < m_elements.Length(); i++)
		{
			m_elements[i]->Release();
		}
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(IHTMLElementCollection)
		UNK_INTERFACE_PATH(IDispatch, IHTMLElementCollection)
		*ppvObj = NULL;
	END_UNK_MAP

	HRESULT Initialize (sysint form, sysint select)
	{
		HRESULT hr = S_OK;
		CTritonForms* pForms = m_srContent->Forms();
		if(pForms && select >= 0)
		{
			TStackRef<IHTMLElement> element;
			Check(CreateTritonElement(m_srContent, pForms->Control(select).element, &element));
			m_select.Set(static_cast<CTritonHtmlElement*>(static_cast<CTritonHtmlElementBase*>(static_cast<IHTMLElement*>(element))));
			m_revision = m_srContent->Document() ? m_srContent->Document()->Revision() : 0;
			const TArray<TritonFormOption*>& choices = pForms->Control(select).choices;
			for(sysint i = 0; i < choices.Length(); i++)
			{
				if(choices[i]->element >= 0)
				{
					Check(AppendElement(choices[i]->element));
				}
			}
		}
		else if(pForms && form >= 0)
		{
			for(sysint i = 0; i < pForms->ControlCount(); i++)
			{
				const TritonFormControl& field = pForms->Control(i);
				if(field.form == form)
				{
					Check(AppendElement(field.element));
				}
			}
		}
		else if(pForms)
		{
			for(sysint i = 0; i < pForms->FormCount(); i++)
			{
				Check(AppendElement(pForms->Form(i).element));
			}
		}

	Cleanup:
		return hr;
	}

	HRESULT InitializeDocument (PCWSTR tag, BSTR name)
	{
		HRESULT hr;
		if(tag)
		{
			m_tag.Attach(SysAllocString(tag));
			CheckAlloc(m_tag);
		}
		else
		{
			Check(AssignString(m_name, name));
		}
		m_srDocument.Set(m_srContent->DomArena()->owner);
		hr = ReadDocumentElements(m_srContent, m_srDocument && m_srDocument->document ? m_srDocument->document->Revision() : 0);

	Cleanup:
		return hr;
	}

	HRESULT At (LONG index, IDispatch** ppElement)
	{
		HRESULT hr;
		*ppElement = NULL;
		Check(Refresh());
		if(index >= 0 && index < m_elements.Length())
		{
			SetInterface(*ppElement, static_cast<IDispatch*>(m_elements[index]));
		}

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP get_length (LONG* value)
	{
		HRESULT hr;
		CheckIf(!value, E_POINTER);
		*value = 0;
		Check(Refresh());
		*value = static_cast<LONG>(m_elements.Length());

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP item (VARIANT name, VARIANT ordinal, IDispatch** ppElement)
	{
		HRESULT hr = S_OK;
		CheckIf(!ppElement, E_POINTER);
		*ppElement = NULL;
		Check(Refresh());
		if(VT_I4 == name.vt || VT_I2 == name.vt)
		{
			hr = At(VT_I4 == name.vt ? name.lVal : name.iVal, ppElement);
		}
		else if(VT_BSTR == name.vt && name.bstrVal && m_elements.Length())
		{
			LONG match = VT_I4 == ordinal.vt ? ordinal.lVal : (VT_I2 == ordinal.vt ? ordinal.iVal : 0);
			for(sysint i = 0; i < m_elements.Length(); i++)
			{
				const CTritonHtmlElement* object = static_cast<CTritonHtmlElement*>(static_cast<CTritonHtmlElementBase*>(m_elements[i]));
				const TritonStyledElement& element = object->Entry();
				BSTR label = NULL;
				if(element.iForm >= 0)
				{
					label = object->Form().name;
				}
				else if(element.iField >= 0)
				{
					label = object->Field().name;
				}
				CStackBSTR attributeName;
				if(!label && m_srDocument && gumbo_get_attribute(&element.node->v.element.attributes, "name"))
				{
					Check(object->GetAttributeString("name", &attributeName));
					label = attributeName;
				}
				if((element.bstrId && 0 == lstrcmpW(name.bstrVal, element.bstrId)) ||
					(label && 0 == lstrcmpW(name.bstrVal, label)))
				{
					if(!match--)
					{
						hr = At(static_cast<LONG>(i), ppElement);
						break;
					}
				}
			}
		}
		else
		{
			hr = DISP_E_TYPEMISMATCH;
		}

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP toString (BSTR* value)
	{
		HRESULT hr;
		CheckIf(!value, E_POINTER);
		*value = SysAllocString(L"[object]");
		CheckAlloc(*value);
		hr = S_OK;

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP put_length (LONG length)
	{
		return m_select ? m_select->put_length(length) : E_NOTIMPL;
	}

	IFACEMETHODIMP tags (VARIANT, IDispatch** ppElements)
	{
		if(ppElements)
		{
			*ppElements = NULL;
		}
		return E_NOTIMPL;
	}

	IFACEMETHODIMP get__newEnum (IUnknown** ppEnum);

	IFACEMETHODIMP GetTypeInfoCount (UINT* count)
	{
		return TritonTypeInfoCount(count);
	}

	IFACEMETHODIMP GetTypeInfo (UINT index, LCID, ITypeInfo** result)
	{
		return TritonTypeInfo(__uuidof(IHTMLElementCollection), index, result);
	}

	IFACEMETHODIMP GetIDsOfNames (REFIID iid, LPOLESTR* names, UINT count, LCID, DISPID* ids)
	{
		return TritonDispatchNames(__uuidof(IHTMLElementCollection), iid, names, count, ids);
	}

	IFACEMETHODIMP Invoke (DISPID member, REFIID iid, LCID, WORD flags, DISPPARAMS* arguments,
		VARIANT* result, EXCEPINFO* exception, UINT* argumentError)
	{
		return TritonDispatchInvoke(static_cast<IHTMLElementCollection*>(this), member, iid, flags,
			arguments, result, exception, argumentError);
	}
};

template <typename TCollection>
class CTritonCollectionEnum : public CBaseUnknown, public IEnumVARIANT
{
	TStackRef<TCollection> m_srCollection;
	LONG m_index;

public:
	CTritonCollectionEnum (TCollection* collection, LONG index) : m_srCollection(collection), m_index(index)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(IEnumVARIANT)
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHODIMP Next (ULONG count, VARIANT* values, ULONG* fetched)
	{
		HRESULT hr = S_OK;
		ULONG i = 0;
		LONG length;
		if(fetched)
		{
			*fetched = 0;
		}
		CheckIf(!values || (!fetched && count != 1), E_POINTER);
		Check(m_srCollection->get_length(&length));
		for(; i < count && m_index < length; i++)
		{
			VariantInit(&values[i]);
			Check(m_srCollection->At(m_index, &values[i].pdispVal));
			values[i].vt = VT_DISPATCH;
			m_index++;
		}
		hr = i == count ? S_OK : S_FALSE;

	Cleanup:
		if(fetched)
		{
			*fetched = i;
		}
		return hr;
	}

	IFACEMETHODIMP Skip (ULONG count)
	{
		LONG length = 0;
		m_srCollection->get_length(&length);
		ULONG remaining = length > m_index ? length - m_index : 0;
		m_index += min(count, remaining);
		return count <= remaining ? S_OK : S_FALSE;
	}

	IFACEMETHODIMP Reset ()
	{
		m_index = 0;
		return S_OK;
	}

	IFACEMETHODIMP Clone (IEnumVARIANT** ppEnum)
	{
		if(!ppEnum)
		{
			return E_POINTER;
		}
		*ppEnum = __new CTritonCollectionEnum<TCollection>(m_srCollection, m_index);
		return *ppEnum ? S_OK : E_OUTOFMEMORY;
	}
};

static RECT UnionGeometry (const TArray<RECT>& rects)
{
	RECT result = {0};
	if(rects.Length())
	{
		result = rects[0];
		for(sysint i = 1; i < rects.Length(); i++)
		{
			result.left = min(result.left, rects[i].left);
			result.top = min(result.top, rects[i].top);
			result.right = max(result.right, rects[i].right);
			result.bottom = max(result.bottom, rects[i].bottom);
		}
	}
	return result;
}

class CTritonHtmlRect : public CBaseUnknown, public IHTMLRect
{
	RECT m_rect;

public:
	CTritonHtmlRect (const RECT& rect) : m_rect(rect)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(IHTMLRect)
		UNK_INTERFACE_PATH(IDispatch, IHTMLRect)
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHODIMP put_left (LONG value)
	{
		m_rect.left = value;
		return S_OK;
	}

	IFACEMETHODIMP get_left (LONG* value)
	{
		if(!value)
		{
			return E_POINTER;
		}
		*value = m_rect.left;
		return S_OK;
	}

	IFACEMETHODIMP put_top (LONG value)
	{
		m_rect.top = value;
		return S_OK;
	}

	IFACEMETHODIMP get_top (LONG* value)
	{
		if(!value)
		{
			return E_POINTER;
		}
		*value = m_rect.top;
		return S_OK;
	}

	IFACEMETHODIMP put_right (LONG value)
	{
		m_rect.right = value;
		return S_OK;
	}

	IFACEMETHODIMP get_right (LONG* value)
	{
		if(!value)
		{
			return E_POINTER;
		}
		*value = m_rect.right;
		return S_OK;
	}

	IFACEMETHODIMP put_bottom (LONG value)
	{
		m_rect.bottom = value;
		return S_OK;
	}

	IFACEMETHODIMP get_bottom (LONG* value)
	{
		if(!value)
		{
			return E_POINTER;
		}
		*value = m_rect.bottom;
		return S_OK;
	}

	IFACEMETHODIMP GetTypeInfoCount (UINT* count)
	{
		return TritonTypeInfoCount(count);
	}

	IFACEMETHODIMP GetTypeInfo (UINT index, LCID, ITypeInfo** result)
	{
		return TritonTypeInfo(__uuidof(IHTMLRect), index, result);
	}

	IFACEMETHODIMP GetIDsOfNames (REFIID iid, LPOLESTR* names, UINT count, LCID, DISPID* ids)
	{
		return TritonDispatchNames(__uuidof(IHTMLRect), iid, names, count, ids);
	}

	IFACEMETHODIMP Invoke (DISPID member, REFIID iid, LCID, WORD flags, DISPPARAMS* arguments,
		VARIANT* result, EXCEPINFO* exception, UINT* argumentError)
	{
		return TritonDispatchInvoke(static_cast<IHTMLRect*>(this), member, iid, flags,
			arguments, result, exception, argumentError);
	}
};

class CTritonRectCollection : public CBaseUnknown, public IHTMLRectCollection
{
public:
	TArray<RECT> rects;

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(IHTMLRectCollection)
		UNK_INTERFACE_PATH(IDispatch, IHTMLRectCollection)
		*ppvObj = NULL;
	END_UNK_MAP

	HRESULT At (LONG index, IDispatch** result)
	{
		HRESULT hr = S_OK;
		*result = NULL;
		CheckIf(index < 0 || index >= rects.Length(), DISP_E_BADINDEX);
		*result = static_cast<IHTMLRect*>(__new CTritonHtmlRect(rects[index]));
		CheckAlloc(*result);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP get_length (LONG* length)
	{
		if(!length)
		{
			return E_POINTER;
		}
		*length = static_cast<LONG>(rects.Length());
		return S_OK;
	}

	IFACEMETHODIMP get__newEnum (IUnknown** result)
	{
		if(!result)
		{
			return E_POINTER;
		}
		*result = static_cast<IEnumVARIANT*>(__new CTritonCollectionEnum<CTritonRectCollection>(this, 0));
		return *result ? S_OK : E_OUTOFMEMORY;
	}

	IFACEMETHODIMP item (VARIANT* index, VARIANT* result)
	{
		HRESULT hr;
		VARIANT number = {0};
		CheckIf(!index || !result, E_POINTER);
		VariantInit(result);
		Check(VariantChangeType(&number, index, 0, VT_I4));
		Check(At(number.lVal, &result->pdispVal));
		result->vt = VT_DISPATCH;

	Cleanup:
		VariantClear(&number);
		return hr;
	}

	IFACEMETHODIMP GetTypeInfoCount (UINT* count)
	{
		return TritonTypeInfoCount(count);
	}

	IFACEMETHODIMP GetTypeInfo (UINT index, LCID, ITypeInfo** result)
	{
		return TritonTypeInfo(__uuidof(IHTMLRectCollection), index, result);
	}

	IFACEMETHODIMP GetIDsOfNames (REFIID iid, LPOLESTR* names, UINT count, LCID, DISPID* ids)
	{
		return TritonDispatchNames(__uuidof(IHTMLRectCollection), iid, names, count, ids);
	}

	IFACEMETHODIMP Invoke (DISPID member, REFIID iid, LCID, WORD flags, DISPPARAMS* arguments,
		VARIANT* result, EXCEPINFO* exception, UINT* argumentError)
	{
		return TritonDispatchInvoke(static_cast<IHTMLRectCollection*>(this), member, iid, flags,
			arguments, result, exception, argumentError);
	}
};

HRESULT CTritonHtmlElement::ElementRects (bool layout, TArray<RECT>& rects)
{
	CTritonDocument* document = m_srContent->Document();
	return document ? document->GetElementRects(m_iElement, layout, rects) : S_OK;
}

sysint CTritonHtmlElement::OffsetParent ()
{
	sysint body = m_srContent->GetBodyIndex();
	if(m_iElement == body || CssFixed == Entry().style.position)
	{
		return -1;
	}
	for(sysint index = Entry().iParent; index >= 0; index = m_srContent->GetElement(index).iParent)
	{
		const TritonStyledElement& parent = m_srContent->GetElement(index);
		if(index == body || CssStatic != parent.style.position ||
			(CssStatic == Entry().style.position && (GUMBO_TAG_TABLE == parent.tag ||
			GUMBO_TAG_TD == parent.tag || GUMBO_TAG_TH == parent.tag)))
		{
			return index;
		}
	}
	return -1;
}

IFACEMETHODIMP CTritonHtmlElement::get_offsetParent (IHTMLElement** result)
{
	if(!result)
	{
		return E_POINTER;
	}
	*result = NULL;
	sysint parent = OffsetParent();
	return parent >= 0 && m_srContent->Document() ? CreateTritonElement(m_srContent, parent, result) : S_OK;
}

HRESULT CTritonHtmlElement::ReadScroll (TritonScrollOperation operation, LONG* value)
{
	HRESULT hr = S_OK;
	CTritonDocument* document = m_srContent->Document();
	CheckIf(!value, E_POINTER);
	*value = 0;
	if(document)
	{
		hr = document->ElementScroll(m_iElement, operation, *value, false);
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::get_scrollLeft (LONG* value)
{
	return ReadScroll(TritonScrollLeft, value);
}

IFACEMETHODIMP CTritonHtmlElement::get_scrollTop (LONG* value)
{
	return ReadScroll(TritonScrollTop, value);
}

IFACEMETHODIMP CTritonHtmlElement::get_scrollWidth (LONG* value)
{
	return ReadScroll(TritonScrollWidth, value);
}

IFACEMETHODIMP CTritonHtmlElement::get_scrollHeight (LONG* value)
{
	return ReadScroll(TritonScrollHeight, value);
}

IFACEMETHODIMP CTritonHtmlElement::put_scrollLeft (LONG value)
{
	CTritonDocument* document = m_srContent->Document();
	return document ? document->ElementScroll(m_iElement, TritonScrollLeft, value, true) : S_OK;
}

IFACEMETHODIMP CTritonHtmlElement::put_scrollTop (LONG value)
{
	CTritonDocument* document = m_srContent->Document();
	return document ? document->ElementScroll(m_iElement, TritonScrollTop, value, true) : S_OK;
}

IFACEMETHODIMP CTritonHtmlElement::ScrollIntoViewNearest ()
{
	HRESULT hr;
	CTritonDocument* document;
	// Zero selects nearest in the renderer. The legacy VARIANT path would
	// coerce it to VARIANT_FALSE and align the bottom edge instead.
	LONG align = 0;
	Check(LiveTarget(&document, true));
	CheckIf(!document->DialogAllowsElement(m_iElement), E_ACCESSDENIED);
	hr = document->ElementScroll(m_iElement, TritonScrollIntoView, align, true);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::scrollIntoView (VARIANT top)
{
	HRESULT hr = S_OK;
	VARIANT converted;
	LONG align = -1;
	VariantInit(&converted);
	if(VT_EMPTY != top.vt && VT_ERROR != top.vt)
	{
		Check(VariantChangeType(&converted, &top, VARIANT_NOVALUEPROP, VT_BOOL));
		align = converted.boolVal ? -1 : 1;
	}
	CTritonDocument* document = m_srContent->Document();
	if(document)
	{
		hr = document->ElementScroll(m_iElement, TritonScrollIntoView, align, true);
	}

Cleanup:
	VariantClear(&converted);
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::get_offsetLeft (LONG* value)
{
	HRESULT hr;
	TArray<RECT> rects;
	RECT bounds;
	TArray<RECT> parentRects;
	RECT parent;
	CheckIf(!value, E_POINTER);
	*value = 0;
	Check(ElementRects(true, rects));
	CheckIfIgnore(!rects.Length(), S_OK);
	bounds = UnionGeometry(rects);
	sysint index = OffsetParent();
	LONG border = 0;
	if(index >= 0)
	{
		Check(m_srContent->Document()->GetElementRects(index, true, parentRects));
		border = static_cast<LONG>(CssUsedBorderWidth(m_srContent->GetElement(index).style, CssLeftSide));
	}
	parent = UnionGeometry(parentRects);
	*value = bounds.left - parent.left - border;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::get_offsetTop (LONG* value)
{
	HRESULT hr;
	TArray<RECT> rects;
	RECT bounds;
	TArray<RECT> parentRects;
	RECT parent;
	CheckIf(!value, E_POINTER);
	*value = 0;
	Check(ElementRects(true, rects));
	CheckIfIgnore(!rects.Length(), S_OK);
	bounds = UnionGeometry(rects);
	sysint index = OffsetParent();
	LONG border = 0;
	if(index >= 0)
	{
		Check(m_srContent->Document()->GetElementRects(index, true, parentRects));
		border = static_cast<LONG>(CssUsedBorderWidth(m_srContent->GetElement(index).style, CssTop));
	}
	parent = UnionGeometry(parentRects);
	*value = bounds.top - parent.top - border;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::get_offsetWidth (LONG* value)
{
	HRESULT hr;
	TArray<RECT> rects;
	RECT bounds;
	CheckIf(!value, E_POINTER);
	*value = 0;
	Check(ElementRects(true, rects));
	CheckIfIgnore(!rects.Length(), S_OK);
	bounds = UnionGeometry(rects);
	*value = bounds.right - bounds.left;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::get_offsetHeight (LONG* value)
{
	HRESULT hr;
	TArray<RECT> rects;
	RECT bounds;
	CheckIf(!value, E_POINTER);
	*value = 0;
	Check(ElementRects(true, rects));
	CheckIfIgnore(!rects.Length(), S_OK);
	bounds = UnionGeometry(rects);
	*value = bounds.bottom - bounds.top;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::get_clientLeft (LONG* value)
{
	if(!value)
	{
		return E_POINTER;
	}
	*value = static_cast<LONG>(CssUsedBorderWidth(Entry().style, CssLeftSide));
	return S_OK;
}

IFACEMETHODIMP CTritonHtmlElement::get_clientTop (LONG* value)
{
	if(!value)
	{
		return E_POINTER;
	}
	*value = static_cast<LONG>(CssUsedBorderWidth(Entry().style, CssTop));
	return S_OK;
}

HRESULT CTritonDocument::GetElementClientSize (sysint element, SIZE& size)
{
	HRESULT hr;
	TArray<RECT> rects;
	RECT bounds;
	size.cx = 0;
	size.cy = 0;
	Check(GetElementRects(element, true, rects));
	CheckIfIgnore(!rects.Length(), S_OK);
	bounds = UnionGeometry(rects);
	const TritonComputedStyle& style = m_srTextContent->GetElement(element).style;
	const LONG horizontal = static_cast<LONG>(CssUsedBorderWidth(style, CssLeftSide) + CssUsedBorderWidth(style, CssRightSide));
	const LONG vertical = static_cast<LONG>(CssUsedBorderWidth(style, CssTop) + CssUsedBorderWidth(style, CssBottom));
	size.cx = max(0L, bounds.right - bounds.left - horizontal);
	size.cy = max(0L, bounds.bottom - bounds.top - vertical);

Cleanup:
	return hr;
}

VOID CTritonDocument::ReleaseFragments (GeometryWatch& watch)
{
	Assert(m_watchedFragments >= watch.fragmentCount);
	m_watchedFragments -= watch.fragmentCount;
	SafeDeleteArray(watch.fragments);
	watch.fragmentCount = 0;
}

HRESULT CTritonDocument::UpdateFragments (GeometryWatch& watch, const TArray<RECT>& rects, bool& changed)
{
	HRESULT hr = S_OK;
	const sysint count = rects.Length();
	const sysint remaining = MaxWatchedFragments - (m_watchedFragments - watch.fragmentCount);
	// A failed measurement leaves the last successful baseline intact.
	CheckIfIgnore(count > remaining, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
	if(count != watch.fragmentCount)
	{
		RECT* replacement = NULL;
		if(count)
		{
			replacement = __new RECT[count];
			CheckAlloc(replacement);
		}
		ReleaseFragments(watch);
		watch.fragments = replacement;
		watch.fragmentCount = count;
		m_watchedFragments += count;
		changed = watch.valid;
	}
	else if(watch.valid)
	{
		for(sysint i = 0; i < count; ++i)
		{
			if(!EqualRect(&watch.fragments[i], &rects[i]))
			{
				changed = true;
				break;
			}
		}
	}
	if(count && (!watch.valid || changed))
	{
		CopyMemory(watch.fragments, rects.GetItemPtr(0), count * sizeof(RECT));
	}
	watch.valid = true;

Cleanup:
	return hr;
}

HRESULT CTritonDocument::MeasureGeometry (GeometryWatch& watch, GeometrySample& sample, bool& changed)
{
	HRESULT hr = S_OK;
	changed = false;
	if(TritonEventResize == watch.kind)
	{
		SIZE size;
		Check(GetElementClientSize(watch.element, size));
		changed = watch.valid && (watch.size.cx != size.cx || watch.size.cy != size.cy);
		watch.size = size;
	}
	else
	{
		TArray<RECT>& rects = sample.rects;
		if(TritonEventClippedBoundsChange == watch.kind || TritonEventClippedFragmentsChange == watch.kind)
		{
			if(!DialogAllowsElement(watch.element))
			{
				// The clipped read is unavailable behind a modal. Resume with
				// a silent baseline instead of reporting the blocked changes.
				ReleaseFragments(watch);
				watch.valid = false;
				sample.clippedIdentity = 0;
				goto Cleanup;
			}
			if(sample.clippedIdentity != watch.identity)
			{
				sample.clippedIdentity = 0;
				Check(GetClippedClientRects(watch.element, rects));
				sample.clippedIdentity = watch.identity;
			}
			if(TritonEventClippedFragmentsChange == watch.kind)
			{
				hr = UpdateFragments(watch, rects, changed);
				goto Cleanup;
			}
		}
		else
		{
			sample.clippedIdentity = 0;
			Check(GetElementRects(watch.element, false, rects));
		}
		// Clipping discards zero-area fragments. Ordinary bounds retain
		// them, so box presence can change even with four zero edges.
		const RECT bounds = UnionGeometry(rects);
		const bool hasBox = rects.Length() != 0;
		changed = watch.valid && (watch.hasBox != hasBox || !EqualRect(&watch.bounds, &bounds));
		watch.bounds = bounds;
		watch.hasBox = hasBox;
	}
	watch.valid = true;

Cleanup:
	return hr;
}

HRESULT CTritonHtmlElement::ClientDimension (LONG* value, bool width)
{
	HRESULT hr = S_OK;
	CTritonDocument* document = m_srContent->Document();
	SIZE size = {0};
	CheckIf(!value, E_POINTER);
	*value = 0;
	if(document)
	{
		Check(document->GetElementClientSize(m_iElement, size));
		*value = width ? size.cx : size.cy;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::get_clientWidth (LONG* value)
{
	return ClientDimension(value, true);
}

IFACEMETHODIMP CTritonHtmlElement::get_clientHeight (LONG* value)
{
	return ClientDimension(value, false);
}

IFACEMETHODIMP CTritonHtmlElement::getClientRects (IHTMLRectCollection** result)
{
	HRESULT hr;
	TStackRef<CTritonRectCollection> collection;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	collection.Attach(__new CTritonRectCollection);
	CheckAlloc(collection);
	Check(ElementRects(false, collection->rects));
	*result = collection.Detach();

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::GetClippedClientRect (IHTMLRect** result)
{
	HRESULT hr;
	CTritonDocument* document;
	TArray<RECT> rects;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(LiveTarget(&document, false));
	Check(document->GetClippedClientRects(m_iElement, rects));
	CheckIfIgnore(!rects.Length(), S_FALSE);
	*result = __new CTritonHtmlRect(UnionGeometry(rects));
	CheckAlloc(*result);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::GetClippedClientRects (IHTMLRectCollection** result)
{
	HRESULT hr;
	CTritonDocument* document;
	TStackRef<CTritonRectCollection> collection;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(LiveTarget(&document, false));
	collection.Attach(__new CTritonRectCollection);
	CheckAlloc(collection);
	Check(document->GetClippedClientRects(m_iElement, collection->rects));
	// The renderer can return S_FALSE for an empty clip. A valid collection
	// read still succeeds and returns a snapshot with zero entries.
	*result = collection.Detach();
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::getBoundingClientRect (IHTMLRect** result)
{
	HRESULT hr;
	TArray<RECT> rects;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(ElementRects(false, rects));
	*result = __new CTritonHtmlRect(UnionGeometry(rects));
	CheckAlloc(*result);

Cleanup:
	return hr;
}

static const struct
{
	PCWSTR name;
	DISPID id;
} c_geometryMembers[] = {
	{L"offsetLeft", DISPID_IHTMLELEMENT_OFFSETLEFT},
	{L"scrollIntoView", DISPID_IHTMLELEMENT_SCROLLINTOVIEW},
	{L"scrollLeft", DISPID_IHTMLELEMENT2_SCROLLLEFT},
	{L"scrollTop", DISPID_IHTMLELEMENT2_SCROLLTOP},
	{L"scrollWidth", DISPID_IHTMLELEMENT2_SCROLLWIDTH},
	{L"scrollHeight", DISPID_IHTMLELEMENT2_SCROLLHEIGHT},
	{L"offsetTop", DISPID_IHTMLELEMENT_OFFSETTOP},
	{L"offsetWidth", DISPID_IHTMLELEMENT_OFFSETWIDTH},
	{L"offsetHeight", DISPID_IHTMLELEMENT_OFFSETHEIGHT},
	{L"clientLeft", DISPID_IHTMLELEMENT2_CLIENTLEFT},
	{L"clientTop", DISPID_IHTMLELEMENT2_CLIENTTOP},
	{L"clientWidth", DISPID_IHTMLELEMENT2_CLIENTWIDTH},
	{L"clientHeight", DISPID_IHTMLELEMENT2_CLIENTHEIGHT},
	{L"offsetParent", DISPID_IHTMLELEMENT_OFFSETPARENT},
	{L"getClientRects", DISPID_IHTMLELEMENT2_GETCLIENTRECTS},
	{L"getBoundingClientRect", DISPID_IHTMLELEMENT2_GETBOUNDINGCLIENTRECT}
};

HRESULT CTritonHtmlElement::InvokeGeometry (DISPID id, WORD flags, DISPPARAMS* args, VARIANT* result)
{
	HRESULT hr;
	bool method = DISPID_IHTMLELEMENT2_GETBOUNDINGCLIENTRECT == id || DISPID_IHTMLELEMENT2_GETCLIENTRECTS == id;
	if(id == DISPID_IHTMLELEMENT_SCROLLINTOVIEW && (flags & DISPATCH_METHOD))
	{
		VARIANT empty;
		VariantInit(&empty);
		CheckIf(args->cArgs > 1, DISP_E_BADPARAMCOUNT);
		hr = scrollIntoView(args->cArgs ? args->rgvarg[0] : empty);
		goto Cleanup;
	}
	if((id == DISPID_IHTMLELEMENT2_SCROLLLEFT || id == DISPID_IHTMLELEMENT2_SCROLLTOP) && (flags & DISPATCH_PROPERTYPUT))
	{
		VARIANT number;
		VariantInit(&number);
		CheckIf(1 != args->cArgs, DISP_E_BADPARAMCOUNT);
		Check(VariantChangeType(&number, args->rgvarg, VARIANT_NOVALUEPROP, VT_I4));
		hr = id == DISPID_IHTMLELEMENT2_SCROLLLEFT ? put_scrollLeft(number.lVal) : put_scrollTop(number.lVal);
		goto Cleanup;
	}
	CheckIf(!(flags & (method ? DISPATCH_METHOD : DISPATCH_PROPERTYGET)), DISP_E_MEMBERNOTFOUND);
	CheckIf(args->cArgs, DISP_E_BADPARAMCOUNT);
	CheckIf(!result, E_POINTER);
	VariantInit(result);
	switch(id)
	{
	case DISPID_IHTMLELEMENT_OFFSETLEFT:
		Check(get_offsetLeft(&result->lVal));
		break;
	case DISPID_IHTMLELEMENT2_SCROLLLEFT:
		Check(get_scrollLeft(&result->lVal));
		break;
	case DISPID_IHTMLELEMENT2_SCROLLTOP:
		Check(get_scrollTop(&result->lVal));
		break;
	case DISPID_IHTMLELEMENT2_SCROLLWIDTH:
		Check(get_scrollWidth(&result->lVal));
		break;
	case DISPID_IHTMLELEMENT2_SCROLLHEIGHT:
		Check(get_scrollHeight(&result->lVal));
		break;
	case DISPID_IHTMLELEMENT_OFFSETTOP:
		Check(get_offsetTop(&result->lVal));
		break;
	case DISPID_IHTMLELEMENT_OFFSETWIDTH:
		Check(get_offsetWidth(&result->lVal));
		break;
	case DISPID_IHTMLELEMENT_OFFSETHEIGHT:
		Check(get_offsetHeight(&result->lVal));
		break;
	case DISPID_IHTMLELEMENT2_CLIENTLEFT:
		Check(get_clientLeft(&result->lVal));
		break;
	case DISPID_IHTMLELEMENT2_CLIENTTOP:
		Check(get_clientTop(&result->lVal));
		break;
	case DISPID_IHTMLELEMENT2_CLIENTWIDTH:
		Check(get_clientWidth(&result->lVal));
		break;
	case DISPID_IHTMLELEMENT2_CLIENTHEIGHT:
		Check(get_clientHeight(&result->lVal));
		break;
	case DISPID_IHTMLELEMENT_OFFSETPARENT:
		{
			TStackRef<IHTMLElement> parent;
			Check(get_offsetParent(&parent));
			result->pdispVal = parent.Detach();
		}
		result->vt = VT_DISPATCH;
		goto Cleanup;
	case DISPID_IHTMLELEMENT2_GETCLIENTRECTS:
		{
			TStackRef<IHTMLRectCollection> collection;
			Check(getClientRects(&collection));
			result->pdispVal = collection.Detach();
		}
		result->vt = VT_DISPATCH;
		goto Cleanup;
	case DISPID_IHTMLELEMENT2_GETBOUNDINGCLIENTRECT:
		{
			TStackRef<IHTMLRect> rect;
			Check(getBoundingClientRect(&rect));
			result->pdispVal = rect.Detach();
		}
		result->vt = VT_DISPATCH;
		goto Cleanup;
	default:
		Check(E_UNEXPECTED);
	}
	result->vt = VT_I4;

Cleanup:
	return hr;
} 

IFACEMETHODIMP CTritonFormCollection::get__newEnum (IUnknown** ppEnum)
{
	if(!ppEnum)
	{
		return E_POINTER;
	}
	*ppEnum = static_cast<IEnumVARIANT*>(__new CTritonCollectionEnum<CTritonFormCollection>(this, 0));
	return *ppEnum ? S_OK : E_OUTOFMEMORY;
}

IFACEMETHODIMP CTritonDomChildren::get__newEnum (IUnknown** result)
{
	if(!result)
	{
		return E_POINTER;
	}
	*result = static_cast<IEnumVARIANT*>(__new CTritonCollectionEnum<CTritonDomChildren>(this, 0));
	return *result ? S_OK : E_OUTOFMEMORY;
}

HRESULT CreateTritonFormCollection (CTritonTextContent* pContent, sysint form, sysint select, IHTMLElementCollection** ppCollection)
{
	HRESULT hr;
	TStackRef<CTritonFormCollection> srCollection;
	CheckIf(!ppCollection, E_POINTER);
	*ppCollection = NULL;
	srCollection.Attach(__new CTritonFormCollection(pContent));
	CheckAlloc(srCollection);
	Check(srCollection->Initialize(form, select));
	*ppCollection = srCollection.Detach();

Cleanup:
	return hr;
}

HRESULT CreateTritonDocumentCollection (CTritonTextContent* content, PCWSTR tag, BSTR name, IHTMLElementCollection** result)
{
	HRESULT hr;
	TStackRef<CTritonFormCollection> collection;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(!content, OLE_E_NOCONNECTION);
	collection.Attach(__new CTritonFormCollection(content));
	CheckAlloc(collection);
	Check(collection->InitializeDocument(tag, name));
	*result = collection.Detach();

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::get_elements (IDispatch** ppElements)
{
	HRESULT hr;
	TStackRef<IHTMLElementCollection> srCollection;
	CheckIf(!ppElements, E_POINTER);
	*ppElements = NULL;
	Check(CreateTritonFormCollection(m_srContent, Entry().iForm, -1, &srCollection));
	*ppElements = srCollection.Detach();

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::get_options (IDispatch** ppOptions)
{
	HRESULT hr;
	TStackRef<IHTMLElementCollection> srCollection;
	CheckIf(!ppOptions, E_POINTER);
	*ppOptions = NULL;
	Check(CreateTritonFormCollection(m_srContent, -1, Entry().iField, &srCollection));
	*ppOptions = srCollection.Detach();

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::get_length (LONG* value)
{
	HRESULT hr;
	TStackRef<IDispatch> srDispatch;
	TStackRef<IHTMLElementCollection> srCollection;
	Check(Entry().iForm >= 0 ? get_elements(&srDispatch) : get_options(&srDispatch));
	Check(srDispatch.QueryInterface(&srCollection));
	hr = srCollection->get_length(value);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::get__newEnum (IUnknown** ppEnum)
{
	HRESULT hr;
	TStackRef<IDispatch> srDispatch;
	TStackRef<IHTMLElementCollection> srCollection;
	Check(Entry().iForm >= 0 ? get_elements(&srDispatch) : get_options(&srDispatch));
	Check(srDispatch.QueryInterface(&srCollection));
	hr = srCollection->get__newEnum(ppEnum);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::item (VARIANT name, VARIANT ordinal, IDispatch** ppElement)
{
	HRESULT hr;
	TStackRef<IDispatch> srDispatch;
	TStackRef<IHTMLElementCollection> srCollection;
	Check(Entry().iForm >= 0 ? get_elements(&srDispatch) : get_options(&srDispatch));
	Check(srDispatch.QueryInterface(&srCollection));
	hr = srCollection->item(name, ordinal, ppElement);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::GetTypeInfoCount (UINT* pcTypeInfo)
{
	return TritonTypeInfoCount(pcTypeInfo);
}

IFACEMETHODIMP CTritonHtmlElement::GetTypeInfo (UINT index, LCID, ITypeInfo** ppTypeInfo)
{
	return TritonTypeInfo(AutomationType(), index, ppTypeInfo);
}

REFGUID CTritonHtmlElement::AutomationType () const
{
	if(Entry().iFrame >= 0)
	{
		return __uuidof(DispHTMLIFrame);
	}
	if(Entry().iForm >= 0)
	{
		return __uuidof(DispHTMLFormElement);
	}
	if(Entry().iOption >= 0)
	{
		return __uuidof(DispHTMLOptionElement);
	}
	if(Entry().iField >= 0)
	{
		switch(Entry().tag)
		{
		case GUMBO_TAG_INPUT:
			return __uuidof(DispHTMLInputElement);
		case GUMBO_TAG_TEXTAREA:
			return __uuidof(DispHTMLTextAreaElement);
		case GUMBO_TAG_SELECT:
			return __uuidof(DispHTMLSelectElement);
		case GUMBO_TAG_BUTTON:
			return __uuidof(DispHTMLButtonElement);
		}
	}
	return __uuidof(DispHTMLGenericElement);
}

enum TritonFormDispatch
{
	TritonSelectionStart = DISPID_INPUT + 0x100,
	TritonSelectionEnd,
	TritonSelectionRange,
	TritonSelectionDirection
};

static const struct
{
	PCWSTR name;
	DISPID id;
	UINT tags;
} c_formMembers[] =
{
	{L"name", DISPID_IHTMLFORMELEMENT_NAME, 1 | 2},
	{L"value", DISPID_IHTMLINPUTELEMENT_VALUE, 2 | 4},
	{L"type", DISPID_IHTMLINPUTELEMENT_TYPE, 2},
	{L"form", DISPID_IHTMLINPUTELEMENT_FORM, 2 | 4},
	{L"disabled", DISPID_IHTMLINPUTELEMENT_DISABLED, 2 | 4},
	{L"isDisabled", DISPID_IHTMLELEMENT3_ISDISABLED, 4},
	{L"readOnly", DISPID_IHTMLINPUTELEMENT_READONLY, 2},
	{L"checked", DISPID_IHTMLINPUTELEMENT_CHECKED, 2},
	{L"indeterminate", DISPID_IHTMLINPUTELEMENT_INDETERMINATE, 2},
	{L"focus", DISPID_IHTMLELEMENT2_FOCUS, 2},
	{L"select", DISPID_IHTMLINPUTELEMENT_SELECT, 2},
	{L"selectionStart", TritonSelectionStart, 2},
	{L"selectionEnd", TritonSelectionEnd, 2},
	{L"setSelectionRange", TritonSelectionRange, 2},
	{L"selectionDirection", TritonSelectionDirection, 2},
	{L"selectedIndex", DISPID_IHTMLSELECTELEMENT_SELECTEDINDEX, 8},
	{L"options", DISPID_IHTMLSELECTELEMENT_OPTIONS, 8},
	{L"action", DISPID_IHTMLFORMELEMENT_ACTION, 1},
	{L"method", DISPID_IHTMLFORMELEMENT_METHOD, 1},
	{L"encoding", DISPID_IHTMLFORMELEMENT_ENCODING, 1},
	{L"enctype", DISPID_IHTMLFORMELEMENT_ENCODING, 1},
	{L"target", DISPID_IHTMLFORMELEMENT_TARGET, 1},
	{L"submit", DISPID_IHTMLFORMELEMENT_SUBMIT, 1},
	{L"reset", DISPID_IHTMLFORMELEMENT_RESET, 1},
	{L"elements", DISPID_IHTMLFORMELEMENT_ELEMENTS, 1},
	{L"length", DISPID_COLLECTION, 1 | 8}
};

static const struct
{
	PCWSTR name;
	DISPID id;
} c_inlineFrameMembers[] =
{
	{L"name", DISPID_IHTMLFRAMEBASE_NAME},
	{L"src", DISPID_IHTMLFRAMEBASE_SRC},
	{L"contentWindow", DISPID_IHTMLFRAMEBASE2_CONTENTWINDOW},
	{L"contentDocument", DISPID_IHTMLIFRAMEELEMENT3_CONTENTDOCUMENT},
	{L"readyState", DISPID_IHTMLFRAMEBASE2_READYSTATE},
	{L"scrolling", DISPID_IHTMLFRAMEBASE_SCROLLING},
	{L"height", DISPID_IHTMLIFRAMEELEMENT2_HEIGHT},
	{L"width", DISPID_IHTMLIFRAMEELEMENT2_WIDTH}
};

static UINT FormDispatchMask (const TritonStyledElement& element)
{
	if(element.iForm >= 0)
	{
		return 1;
	}
	if(element.iOption >= 0)
	{
		return 4;
	}
	if(element.iField >= 0)
	{
		return GUMBO_TAG_SELECT == element.tag ? 2 | 8 : 2;
	}
	return 0;
}

IFACEMETHODIMP CTritonHtmlElement::GetIDsOfNames (REFIID riid, LPOLESTR* ppwzNames, UINT cNames, LCID, DISPID* pDispIDs)
{
	HRESULT hr;
	hr = TritonDispatchNames(AutomationType(), riid, ppwzNames, cNames, pDispIDs);
	if(DISP_E_UNKNOWNNAME == hr)
	{
		hr = TritonDispatchNames(__uuidof(IElementSelector), riid, ppwzNames, cNames, pDispIDs);
	}
	if(DISP_E_UNKNOWNNAME != hr)
	{
		goto Cleanup;
	}
	CheckIf(cNames != 1, DISP_E_UNKNOWNNAME);
	for(UINT i = 0; i < ARRAYSIZE(c_geometryMembers); i++)
	{
		if(0 == lstrcmpiW(*ppwzNames, c_geometryMembers[i].name))
		{
			*pDispIDs = c_geometryMembers[i].id;
			hr = S_OK;
			goto Cleanup;
		}
	}
	if(Entry().iFrame >= 0)
	{
		for(UINT i = 0; i < ARRAYSIZE(c_inlineFrameMembers); i++)
		{
			if(0 == lstrcmpiW(*ppwzNames, c_inlineFrameMembers[i].name))
			{
				*pDispIDs = c_inlineFrameMembers[i].id;
				hr = S_OK;
				goto Cleanup;
			}
		}
	}
	if(0 == lstrcmpiW(*ppwzNames, L"outerHTML"))
	{
		*pDispIDs = DISPID_IHTMLELEMENT_OUTERHTML;
		hr = S_OK;
	}
	else if(0 == lstrcmpiW(*ppwzNames, L"innerHTML"))
	{
		*pDispIDs = DISPID_IHTMLELEMENT_INNERHTML;
		hr = S_OK;
	}
	else if(0 == lstrcmpiW(*ppwzNames, L"innerText"))
	{
		*pDispIDs = DISPID_IHTMLELEMENT_INNERTEXT;
		hr = S_OK;
	}
	else if(0 == lstrcmpiW(*ppwzNames, L"tagName"))
	{
		*pDispIDs = DISPID_IHTMLELEMENT_TAGNAME;
		hr = S_OK;
	}
	else if(0 == lstrcmpiW(*ppwzNames, L"currentStyle"))
	{
		*pDispIDs = DISPID_IHTMLELEMENT2_CURRENTSTYLE;
		hr = S_OK;
	}
	else
	{
		*pDispIDs = DISPID_UNKNOWN;
		hr = DISP_E_UNKNOWNNAME;
		UINT tags = FormDispatchMask(Entry());
		for(UINT i = 0; i < ARRAYSIZE(c_formMembers); i++)
		{
			if((tags & c_formMembers[i].tags) && 0 == lstrcmpiW(*ppwzNames, c_formMembers[i].name))
			{
				*pDispIDs = c_formMembers[i].id;
				hr = S_OK;
				break;
			}
		}
		if(DISPID_UNKNOWN == *pDispIDs)
		{
			*pDispIDs = DomDispId(*ppwzNames);
			if(DISPID_UNKNOWN != *pDispIDs)
			{
				hr = S_OK;
			}
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonHtmlElement::InvokeInlineFrameMember (DISPID id, WORD flags, DISPPARAMS* params, VARIANT* result)
{
	HRESULT hr;
	if((DISPATCH_PROPERTYPUT & flags) && (DISPID_IHTMLFRAMEBASE_NAME == id || DISPID_IHTMLFRAMEBASE_SRC == id))
	{
		CheckIf(params->cArgs != 1 || params->cNamedArgs != 1 || !params->rgdispidNamedArgs ||
			DISPID_PROPERTYPUT != params->rgdispidNamedArgs[0] || !params->rgvarg, DISP_E_BADPARAMCOUNT);
		CheckIf(VT_BSTR != params->rgvarg[0].vt, DISP_E_TYPEMISMATCH);
		hr = DISPID_IHTMLFRAMEBASE_NAME == id ? put_name(params->rgvarg[0].bstrVal) : put_src(params->rgvarg[0].bstrVal);
		goto Cleanup;
	}
	CheckIf(!(DISPATCH_PROPERTYGET & flags), DISP_E_MEMBERNOTFOUND);
	CheckIf(!result, E_POINTER);
	CheckIf(params->cArgs, DISP_E_BADPARAMCOUNT);
	VariantInit(result);
	switch(id)
	{
	case DISPID_IHTMLFRAMEBASE2_CONTENTWINDOW:
		{
			TStackRef<IHTMLWindow2> window;
			Check(get_contentWindow(&window));
			result->vt = VT_DISPATCH;
			result->pdispVal = window.Detach();
			goto Cleanup;
		}
	case DISPID_IHTMLIFRAMEELEMENT3_CONTENTDOCUMENT:
		Check(get_contentDocument(&result->pdispVal));
		result->vt = VT_DISPATCH;
		goto Cleanup;
	case DISPID_IHTMLIFRAMEELEMENT2_HEIGHT:
		hr = get_height(result);
		goto Cleanup;
	case DISPID_IHTMLIFRAMEELEMENT2_WIDTH:
		hr = get_width(result);
		goto Cleanup;
	case DISPID_IHTMLFRAMEBASE_NAME:
		Check(get_name(&result->bstrVal));
		break;
	case DISPID_IHTMLFRAMEBASE_SRC:
		Check(get_src(&result->bstrVal));
		break;
	case DISPID_IHTMLFRAMEBASE2_READYSTATE:
		Check(get_readyState(&result->bstrVal));
		break;
	case DISPID_IHTMLFRAMEBASE_SCROLLING:
		Check(get_scrolling(&result->bstrVal));
		break;
	default:
		Check(DISP_E_MEMBERNOTFOUND);
	}
	result->vt = VT_BSTR;

Cleanup:
	return hr;
}

HRESULT CTritonHtmlElement::InvokeFormMember (DISPID id, WORD flags, DISPPARAMS* params, VARIANT* result)
{
	HRESULT hr;
	VARIANT* args = params->rgvarg;
	if(id >= TritonSelectionStart && id <= TritonSelectionDirection)
	{
		CheckIf(Entry().iField < 0 || !Field().IsText(), DISP_E_MEMBERNOTFOUND);
	}
	if(flags & DISPATCH_METHOD)
	{
		if(TritonSelectionRange == id)
		{
			CheckIf(!args || (params->cArgs != 2 && params->cArgs != 3), DISP_E_BADPARAMCOUNT);
			UINT end = params->cArgs - 2;
			CheckIf(VT_I4 != args[end].vt || VT_I4 != args[end + 1].vt || (end && VT_BSTR != args[0].vt), DISP_E_TYPEMISMATCH);
			hr = setSelectionRange(args[end + 1].lVal, args[end].lVal, end ? args[0].bstrVal : NULL);
			goto Cleanup;
		}
		CheckIf(params->cArgs, DISP_E_BADPARAMCOUNT);
		switch(id)
		{
		case DISPID_IHTMLFORMELEMENT_SUBMIT:
			hr = submit();
			break;
		case DISPID_IHTMLFORMELEMENT_RESET:
			hr = reset();
			break;
		case DISPID_IHTMLINPUTELEMENT_SELECT:
			hr = select();
			break;
		case DISPID_IHTMLELEMENT2_FOCUS:
			hr = focus();
			break;
		default:
			hr = DISP_E_MEMBERNOTFOUND;
			break;
		}
		goto Cleanup;
	}
	if(flags & DISPATCH_PROPERTYPUT)
	{
		CheckIf(!args || params->cArgs != 1 || params->cNamedArgs != 1 || !params->rgdispidNamedArgs ||
			DISPID_PROPERTYPUT != params->rgdispidNamedArgs[0], DISP_E_BADPARAMCOUNT);
		if(TritonSelectionStart == id || TritonSelectionEnd == id || DISPID_IHTMLSELECTELEMENT_SELECTEDINDEX == id)
		{
			CheckIf(VT_I4 != args[0].vt, DISP_E_TYPEMISMATCH);
			if(DISPID_IHTMLSELECTELEMENT_SELECTEDINDEX == id)
			{
				hr = put_selectedIndex(args[0].lVal);
			}
			else
			{
				hr = TritonSelectionStart == id ? put_selectionStart(args[0].lVal) : put_selectionEnd(args[0].lVal);
			}
		}
		else if(TritonSelectionDirection == id)
		{
			CheckIf(VT_BSTR != args[0].vt, DISP_E_TYPEMISMATCH);
			hr = put_selectionDirection(args[0].bstrVal);
		}
		else if(DISPID_IHTMLINPUTELEMENT_DISABLED == id || DISPID_IHTMLINPUTELEMENT_CHECKED == id ||
			DISPID_IHTMLINPUTELEMENT_READONLY == id || DISPID_IHTMLINPUTELEMENT_INDETERMINATE == id)
		{
			CheckIf(VT_BOOL != args[0].vt, DISP_E_TYPEMISMATCH);
			if(DISPID_IHTMLINPUTELEMENT_DISABLED == id)
			{
				hr = put_disabled(args[0].boolVal);
			}
			else if(DISPID_IHTMLINPUTELEMENT_CHECKED == id)
			{
				hr = put_checked(args[0].boolVal);
			}
			else if(DISPID_IHTMLINPUTELEMENT_INDETERMINATE == id)
			{
				hr = put_indeterminate(args[0].boolVal);
			}
			else
			{
				hr = put_readOnly(args[0].boolVal);
			}
		}
		else
		{
			CheckIf(VT_BSTR != args[0].vt, DISP_E_TYPEMISMATCH);
			switch(id)
			{
			case DISPID_IHTMLINPUTELEMENT_VALUE:
				hr = put_value(args[0].bstrVal);
				break;
			case DISPID_IHTMLFORMELEMENT_NAME:
				hr = put_name(args[0].bstrVal);
				break;
			case DISPID_IHTMLFORMELEMENT_ACTION:
				hr = put_action(args[0].bstrVal);
				break;
			case DISPID_IHTMLFORMELEMENT_METHOD:
				hr = put_method(args[0].bstrVal);
				break;
			case DISPID_IHTMLFORMELEMENT_ENCODING:
				hr = put_encoding(args[0].bstrVal);
				break;
			case DISPID_IHTMLFORMELEMENT_TARGET:
				hr = put_target(args[0].bstrVal);
				break;
			default:
				hr = DISP_E_MEMBERNOTFOUND;
				break;
			}
		}
		goto Cleanup;
	}
	CheckIf(!(flags & DISPATCH_PROPERTYGET), DISP_E_MEMBERNOTFOUND);
	CheckIf(params->cArgs, DISP_E_BADPARAMCOUNT);
	CheckIf(!result, E_POINTER);
	VariantInit(result);
	switch(id)
	{
	case DISPID_IHTMLINPUTELEMENT_FORM:
		{
			TStackRef<IHTMLFormElement> srForm;
			Check(get_form(&srForm));
			result->vt = VT_DISPATCH;
			result->pdispVal = srForm.Detach();
		}
		break;
	case DISPID_IHTMLFORMELEMENT_ELEMENTS:

		Check(Entry().iForm >= 0 ? get_elements(&result->pdispVal) : get_options(&result->pdispVal));
		result->vt = VT_DISPATCH;
		break;
	case DISPID_COLLECTION:
	case DISPID_IHTMLSELECTELEMENT_SELECTEDINDEX:
		Check(DISPID_COLLECTION == id ? get_length(&result->lVal) : get_selectedIndex(&result->lVal));
		result->vt = VT_I4;
		break;
	case TritonSelectionStart:
	case TritonSelectionEnd:
		Check(TritonSelectionStart == id ? get_selectionStart(&result->lVal) : get_selectionEnd(&result->lVal));
		result->vt = VT_I4;
		break;
	case TritonSelectionDirection:
		Check(get_selectionDirection(&result->bstrVal));
		result->vt = VT_BSTR;
		break;
	case DISPID_IHTMLELEMENT3_ISDISABLED:
		Check(get_isDisabled(&result->boolVal));
		result->vt = VT_BOOL;
		break;
	case DISPID_IHTMLINPUTELEMENT_DISABLED:
	case DISPID_IHTMLINPUTELEMENT_CHECKED:
	case DISPID_IHTMLINPUTELEMENT_INDETERMINATE:
	case DISPID_IHTMLINPUTELEMENT_READONLY:
		if(DISPID_IHTMLINPUTELEMENT_DISABLED == id)
		{
			Check(get_disabled(&result->boolVal));
		}
		else if(DISPID_IHTMLINPUTELEMENT_CHECKED == id)
		{
			Check(get_checked(&result->boolVal));
		}
		else if(DISPID_IHTMLINPUTELEMENT_INDETERMINATE == id)
		{
			Check(get_indeterminate(&result->boolVal));
		}
		else
		{
			Check(get_readOnly(&result->boolVal));
		}
		result->vt = VT_BOOL;
		break;
	default:
		switch(id)
		{
		case DISPID_IHTMLINPUTELEMENT_VALUE:
			hr = get_value(&result->bstrVal);
			break;
		case DISPID_IHTMLINPUTELEMENT_TYPE:
			hr = get_type(&result->bstrVal);
			break;
		case DISPID_IHTMLFORMELEMENT_NAME:
			hr = get_name(&result->bstrVal);
			break;
		case DISPID_IHTMLFORMELEMENT_ACTION:
			hr = get_action(&result->bstrVal);
			break;
		case DISPID_IHTMLFORMELEMENT_METHOD:
			hr = get_method(&result->bstrVal);
			break;
		case DISPID_IHTMLFORMELEMENT_ENCODING:
			hr = get_encoding(&result->bstrVal);
			break;
		case DISPID_IHTMLFORMELEMENT_TARGET:
			hr = get_target(&result->bstrVal);
			break;
		default:
			hr = DISP_E_MEMBERNOTFOUND;
			break;
		}
		if(SUCCEEDED(hr))
		{
			result->vt = VT_BSTR;
		}
		break;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlElement::Invoke (DISPID dispid, REFIID riid, LCID, WORD wFlags, DISPPARAMS* pParams,
	VARIANT* pvResult, EXCEPINFO* exception, UINT* argumentError)
{
	HRESULT hr;
	static const IID interfaces[] = {
		__uuidof(IHTMLElement), __uuidof(IHTMLElement2), __uuidof(IElementSelector),
		__uuidof(IHTMLDOMNode), __uuidof(IHTMLDOMNode2),
		__uuidof(IHTMLIFrameElement3), __uuidof(IHTMLFrameBase), __uuidof(IHTMLFrameBase2),
		__uuidof(IHTMLIFrameElement), __uuidof(IHTMLIFrameElement2),
		__uuidof(IHTMLFormElement), __uuidof(IHTMLInputElement), __uuidof(IHTMLSelectElement),
		__uuidof(IHTMLTextAreaElement), __uuidof(IHTMLButtonElement), __uuidof(IHTMLOptionElement),
		__uuidof(IHTMLOptionElement3)
	};
	CheckIf(IID_NULL != riid, DISP_E_UNKNOWNINTERFACE);
	CheckIf(!pParams, E_POINTER);
	hr = TritonDispatchInvoke(static_cast<IHTMLElement*>(this), interfaces, ARRAYSIZE(interfaces),
		dispid, riid, wFlags, pParams, pvResult, exception, argumentError);
	if(DISP_E_MEMBERNOTFOUND != hr)
	{
		goto Cleanup;
	}
	for(UINT i = 0; i < ARRAYSIZE(c_geometryMembers); i++)
	{
		if(dispid == c_geometryMembers[i].id)
		{
			hr = InvokeGeometry(dispid, wFlags, pParams, pvResult);
			goto Cleanup;
		}
	}
	if(Entry().iFrame >= 0)
	{
		for(UINT i = 0; i < ARRAYSIZE(c_inlineFrameMembers); i++)
		{
			if(c_inlineFrameMembers[i].id == dispid)
			{
				hr = InvokeInlineFrameMember(dispid, wFlags, pParams, pvResult);
				goto Cleanup;
			}
		}
	}
	UINT tags = FormDispatchMask(Entry());
	for(UINT i = 0; i < ARRAYSIZE(c_formMembers); i++)
	{
		if(c_formMembers[i].id == dispid && (tags & c_formMembers[i].tags))
		{
			hr = InvokeFormMember(dispid, wFlags, pParams, pvResult);
			goto Cleanup;
		}
	}
	if((DISPID_IHTMLDOMNODE_NODEVALUE == dispid && (wFlags & DISPATCH_PROPERTYPUT)) ||
		((wFlags & DISPATCH_METHOD) && !(wFlags & DISPATCH_PROPERTYGET)))
	{
		hr = InvokeDom(dispid, wFlags, pParams, pvResult);
		goto Cleanup;
	}
	if(DISPATCH_PROPERTYPUT & wFlags)
	{
		CheckIf(DISPID_IHTMLELEMENT_OUTERHTML != dispid && DISPID_IHTMLELEMENT_INNERHTML != dispid &&
			DISPID_IHTMLELEMENT_INNERTEXT != dispid, DISP_E_MEMBERNOTFOUND);
		CheckIf(pParams->cArgs != 1 || pParams->cNamedArgs != 1 || !pParams->rgdispidNamedArgs ||
			DISPID_PROPERTYPUT != pParams->rgdispidNamedArgs[0] || !pParams->rgvarg, DISP_E_BADPARAMCOUNT);
		CheckIf(VT_BSTR != pParams->rgvarg[0].vt, DISP_E_TYPEMISMATCH);
		BSTR value = pParams->rgvarg[0].bstrVal;
		if(DISPID_IHTMLELEMENT_OUTERHTML == dispid)
		{
			hr = put_outerHTML(value);
		}
		else if(DISPID_IHTMLELEMENT_INNERHTML == dispid)
		{
			hr = put_innerHTML(value);
		}
		else
		{
			hr = put_innerText(value);
		}
		goto Cleanup;
	}
	CheckIf(!pvResult, E_POINTER);
	VariantInit(pvResult);
	CheckIf(!(DISPATCH_PROPERTYGET & wFlags), DISP_E_MEMBERNOTFOUND);
	CheckIf(pParams->cArgs, DISP_E_BADPARAMCOUNT);
	switch(dispid)
	{
	case DISPID_IHTMLELEMENT2_CURRENTSTYLE:
		{
			TStackRef<IHTMLCurrentStyle> srStyle;
			Check(get_currentStyle(&srStyle));
			pvResult->vt = VT_DISPATCH;
			pvResult->pdispVal = srStyle.Detach();
		}
		goto Cleanup;
	case DISPID_IHTMLELEMENT_OUTERHTML:
		Check(get_outerHTML(&pvResult->bstrVal));
		break;
	case DISPID_IHTMLELEMENT_INNERHTML:
		Check(get_innerHTML(&pvResult->bstrVal));
		break;
	case DISPID_IHTMLELEMENT_INNERTEXT:
		Check(get_innerText(&pvResult->bstrVal));
		break;
	case DISPID_IHTMLELEMENT_TAGNAME:
		Check(get_tagName(&pvResult->bstrVal));
		break;
	default:
		hr = InvokeDom(dispid, wFlags, pParams, pvResult);
		goto Cleanup;
	}
	pvResult->vt = VT_BSTR;

Cleanup:
	return hr;
}

CTritonHtmlWindow::CTritonHtmlWindow (CTritonDocument* pDocument) :
	m_dwThread(GetCurrentThreadId()),
	m_pDocument(pDocument),
	m_nNextProperty(0x10000)
{
}

CTritonHtmlWindow::~CTritonHtmlWindow ()
{
	for(sysint i = 0; i < m_aProperties.Length(); i++)
	{
		SysFreeString(m_aProperties[i].bstrName);
		SafeRelease(m_aProperties[i].pObject);
	}
}

VOID CTritonHtmlWindow::DetachDocument (CTritonDocument* pDocument)
{
	if(m_pDocument == pDocument)
	{
		m_pDocument = NULL;
	}
}

VOID CTritonHtmlWindow::SetDocument (CTritonDocument* pDocument)
{
	m_pDocument = pDocument;
}

IFACEMETHODIMP CTritonHtmlWindow::get_document (IHTMLDocument2** ppDocument)
{
	if(!ppDocument)
	{
		return E_POINTER;
	}
	*ppDocument = NULL;
	if(!m_pDocument)
	{
		return OLE_E_NOCONNECTION;
	}
	return m_pDocument->QueryInterface(__uuidof(IHTMLDocument2), reinterpret_cast<PVOID*>(ppDocument));
}

IFACEMETHODIMP CTritonHtmlWindow::get_self (IHTMLWindow2** ppWindow)
{
	return QueryInterface(__uuidof(IHTMLWindow2), reinterpret_cast<PVOID*>(ppWindow));
}

IFACEMETHODIMP CTritonHtmlWindow::get_window (IHTMLWindow2** ppWindow)
{
	return get_self(ppWindow);
}

IFACEMETHODIMP CTritonHtmlWindow::get_top (IHTMLWindow2** ppWindow)
{
	return m_pDocument ? m_pDocument->GetRelatedWindow(true, ppWindow) : get_self(ppWindow);
}

IFACEMETHODIMP CTritonHtmlWindow::get_parent (IHTMLWindow2** ppWindow)
{
	return m_pDocument ? m_pDocument->GetRelatedWindow(false, ppWindow) : get_self(ppWindow);
}

IFACEMETHODIMP CTritonHtmlWindow::get_frames (IHTMLFramesCollection2** ppFrames)
{
	return QueryInterface(__uuidof(IHTMLFramesCollection2), reinterpret_cast<PVOID*>(ppFrames));
}

IFACEMETHODIMP CTritonHtmlWindow::get_frameElement (IHTMLFrameBase** ppFrame)
{
	if(!ppFrame)
	{
		return E_POINTER;
	}
	*ppFrame = NULL;
	return m_pDocument ? m_pDocument->GetFrameElement(ppFrame) : S_OK;
}

IFACEMETHODIMP CTritonHtmlWindow::get_name (BSTR* value)
{
	HRESULT hr;
	TStackRef<IHTMLFrameBase> frame;
	Check(get_frameElement(&frame));
	hr = frame ? frame->get_name(value) : CopyElementString(m_name, value);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlWindow::put_name (BSTR value)
{
	HRESULT hr;
	TStackRef<IHTMLFrameBase> frame;
	Check(get_frameElement(&frame));
	hr = frame ? frame->put_name(value) : AssignString(m_name, value);

Cleanup:
	return hr;
}

HRESULT CTritonHtmlWindow::ScrollViewport (LONG x, LONG y, bool relative)
{
	HRESULT hr = S_OK;
	// The window holds a weak document pointer. Pin its current target on
	// the owning thread before painting can navigate or detach the view.
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	if(m_pDocument)
	{
		TStackRef<CTritonDocument> document(m_pDocument);
		hr = document->ScrollViewport(x, y, relative);
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlWindow::scroll (LONG x, LONG y)
{
	return scrollTo(x, y);
}

IFACEMETHODIMP CTritonHtmlWindow::scrollBy (LONG x, LONG y)
{
	return ScrollViewport(x, y, true);
}

IFACEMETHODIMP CTritonHtmlWindow::scrollTo (LONG x, LONG y)
{
	return ScrollViewport(x, y, false);
}

IFACEMETHODIMP CTritonHtmlWindow::item (VARIANT* index, VARIANT* result)
{
	HRESULT hr;
	sysint match = -1;
	TStackRef<IHTMLWindow2> window;
	CheckIf(!index || !result, E_POINTER);
	VariantInit(result);
	CheckIf(!m_pDocument, OLE_E_NOCONNECTION);
	CTritonTextContent* content = m_pDocument->GetTextContent();
	if(VT_I4 == index->vt || VT_I2 == index->vt)
	{
		match = VT_I4 == index->vt ? index->lVal : index->iVal;
	}
	else if(VT_BSTR == index->vt && SysStringLen(index->bstrVal))
	{
		for(sysint i = 0; i < content->FrameCount(); i++)
		{
			const TritonInlineFrame& frame = content->Frame(i);
			BSTR id = content->GetElement(frame.element).bstrId;
			if((frame.name && 0 == lstrcmpW(frame.name, index->bstrVal)) || (id && 0 == lstrcmpW(id, index->bstrVal)))
			{
				match = i;
				break;
			}
		}
	}
	CheckIf(match < 0 || match >= content->FrameCount(), DISP_E_BADINDEX);
	Check(InlineFrameWindow(content->Frame(match), &window));
	result->vt = VT_DISPATCH;
	result->pdispVal = window.Detach();

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlWindow::get_length (LONG* pcFrames)
{
	if(!pcFrames)
	{
		return E_POINTER;
	}
	*pcFrames = m_pDocument ? static_cast<LONG>(m_pDocument->GetTextContent()->FrameCount()) : 0;
	return S_OK;
}

IFACEMETHODIMP CTritonHtmlWindow::GetTypeInfoCount (UINT* count)
{
	return TritonTypeInfoCount(count);
}

IFACEMETHODIMP CTritonHtmlWindow::GetTypeInfo (UINT index, LCID, ITypeInfo** result)
{
	return TritonTypeInfo(__uuidof(DispHTMLWindow2), index, result);
}

IFACEMETHODIMP CTritonHtmlWindow::GetIDsOfNames (REFIID iid, LPOLESTR* names, UINT count, LCID, DISPID* ids)
{
	HRESULT hr = TritonDispatchNames(__uuidof(DispHTMLWindow2), iid, names, count, ids);
	if(DISP_E_UNKNOWNNAME == hr && 1 == count)
	{
		hr = GetDispID(names[0], fdexNameCaseInsensitive, ids);
		if(DISP_E_UNKNOWNNAME == hr && m_pDocument)
		{
			hr = m_pDocument->ResolveScript(names[0], ids);
		}
	}
	return hr;
}

IFACEMETHODIMP CTritonHtmlWindow::Invoke (DISPID member, REFIID iid, LCID lcid, WORD flags, DISPPARAMS* arguments,
	VARIANT* result, EXCEPINFO* exception, UINT* argumentError)
{
	HRESULT hr;
	static const IID interfaces[] = {__uuidof(IHTMLWindow2), __uuidof(IHTMLWindow4), __uuidof(IHTMLFramesCollection2)};
	CheckIf(IID_NULL != iid, DISP_E_UNKNOWNINTERFACE);
	if(FindProperty(member) >= 0)
	{
		hr = InvokeEx(member, lcid, flags, arguments, result, exception, NULL);
	}
	else
	{
		if(m_pDocument && member > 0x60000000 && member < 0x70000000)
		{
			hr = m_pDocument->InvokeScript(member, flags, arguments, result);
			if(DISP_E_MEMBERNOTFOUND != hr)
			{
				goto Cleanup;
			}
		}
		hr = TritonDispatchInvoke(static_cast<IHTMLWindow2*>(this), interfaces, ARRAYSIZE(interfaces),
			member, iid, flags, arguments, result, exception, argumentError);
	}

Cleanup:
	return hr;
}

sysint CTritonHtmlWindow::FindProperty (DISPID dispid)
{
	for(sysint i = 0; i < m_aProperties.Length(); i++)
	{
		if(dispid == m_aProperties[i].dispid)
		{
			return i;
		}
	}
	return -1;
}

IFACEMETHODIMP CTritonHtmlWindow::GetDispID (BSTR bstrName, DWORD dwFlags, DISPID* pDispID)
{
	HRESULT hr;
	HostProperty prop = {0};
	CheckIf(!pDispID || !bstrName, E_POINTER);
	hr = TritonDispatchNames(__uuidof(DispHTMLWindow2), IID_NULL, &bstrName, 1, pDispID);
	if(DISP_E_UNKNOWNNAME != hr)
	{
		goto Cleanup;
	}
	for(sysint i = 0; i < m_aProperties.Length(); i++)
	{
		const HostProperty& entry = m_aProperties[i];
		INT nCompare = dwFlags & fdexNameCaseInsensitive ? lstrcmpiW(entry.bstrName, bstrName) : lstrcmpW(entry.bstrName, bstrName);
		if(!nCompare)
		{
			*pDispID = entry.dispid;
			hr = S_OK;
			goto Cleanup;
		}
	}
	CheckIf(!(dwFlags & fdexNameEnsure), DISP_E_UNKNOWNNAME);
	CheckIf(m_nNextProperty == LONG_MAX, E_OUTOFMEMORY);
	prop.bstrName = SysAllocStringLen(bstrName, SysStringLen(bstrName));
	CheckAlloc(prop.bstrName);
	prop.dispid = m_nNextProperty;
	Check(m_aProperties.Append(prop));
	*pDispID = m_nNextProperty++;
	prop.bstrName = NULL;

Cleanup:
	SysFreeString(prop.bstrName);
	return hr;
}

IFACEMETHODIMP CTritonHtmlWindow::InvokeEx (DISPID dispid, LCID lcid, WORD wFlags, DISPPARAMS* pParams, VARIANT* pvResult,
	EXCEPINFO* exception, IServiceProvider*)
{
	HRESULT hr;
	TStackRef<IDispatch> srPrevious;
	sysint idx = FindProperty(dispid);
	if(idx < 0)
	{
		hr = Invoke(dispid, IID_NULL, lcid, wFlags, pParams, pvResult, exception, NULL);
		goto Cleanup;
	}
	CheckIf(!pParams, E_POINTER);
	if(DISPATCH_PROPERTYPUT & wFlags || DISPATCH_PROPERTYPUTREF & wFlags)
	{
		CheckIf(1 != pParams->cArgs || !pParams->rgvarg, DISP_E_BADPARAMCOUNT);
		CheckIf(VT_DISPATCH != pParams->rgvarg[0].vt, DISP_E_TYPEMISMATCH);
		srPrevious.Attach(m_aProperties[idx].pObject);
		SetInterface(m_aProperties[idx].pObject, pParams->rgvarg[0].pdispVal);
		hr = S_OK;
	}
	else if(DISPATCH_PROPERTYGET & wFlags)
	{
		CheckIf(pParams->cArgs, DISP_E_BADPARAMCOUNT);
		CheckIf(!pvResult, E_POINTER);
		VariantInit(pvResult);
		pvResult->vt = VT_DISPATCH;
		SetInterface(pvResult->pdispVal, m_aProperties[idx].pObject);
		hr = S_OK;
	}
	else
	{
		hr = DISP_E_MEMBERNOTFOUND;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlWindow::DeleteMemberByName (BSTR bstrName, DWORD dwFlags)
{
	HRESULT hr;
	DISPID dispid;
	Check(GetDispID(bstrName, dwFlags & ~fdexNameEnsure, &dispid));
	hr = DeleteMemberByDispID(dispid);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlWindow::DeleteMemberByDispID (DISPID dispid)
{
	HRESULT hr;
	HostProperty prop;
	sysint idx = FindProperty(dispid);
	CheckIf(idx < 0, DISP_E_MEMBERNOTFOUND);
	m_aProperties.Remove(idx, &prop);
	SysFreeString(prop.bstrName);
	SafeRelease(prop.pObject);
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlWindow::GetMemberProperties (DISPID dispid, DWORD dwFetch, DWORD* pdwFlags)
{
	HRESULT hr;
	CheckIf(!pdwFlags, E_POINTER);
	*pdwFlags = 0;
	CheckIf(FindProperty(dispid) < 0, DISP_E_MEMBERNOTFOUND);
	*pdwFlags = dwFetch & (fdexPropCanGet | fdexPropCanPut | fdexPropCanPutRef);
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlWindow::GetMemberName (DISPID dispid, BSTR* pbstrName)
{
	HRESULT hr;
	sysint idx = FindProperty(dispid);
	CheckIf(!pbstrName, E_POINTER);
	*pbstrName = NULL;
	CheckIf(idx < 0, DISP_E_MEMBERNOTFOUND);
	*pbstrName = SysAllocString(m_aProperties[idx].bstrName);
	CheckAlloc(*pbstrName);
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonHtmlWindow::GetNextDispID (DWORD, DISPID dispid, DISPID* pNext)
{
	if(!pNext)
	{
		return E_POINTER;
	}
	*pNext = DISPID_UNKNOWN;
	for(sysint i = 0; i < m_aProperties.Length(); i++)
	{
		if(m_aProperties[i].dispid > dispid)
		{
			*pNext = m_aProperties[i].dispid;
			return S_OK;
		}
	}
	return S_FALSE;
}

IFACEMETHODIMP CTritonHtmlWindow::GetNameSpaceParent (IUnknown** ppParent)
{
	if(!ppParent)
	{
		return E_POINTER;
	}
	*ppParent = NULL;
	return S_FALSE;
}
