#include <windows.h>
#include <oleauto.h>
#include <docobj.h>
#include <mshtmdid.h>
#include <mshtmcid.h>
#include <mshtmhst.h>
#include <float.h>
#include "Library\Core\CoreDefs.h"
#include "Library\ActiveX\DLLServer.h"
#include "Gumbo/gumbo.h"
#include "TritonDocument.h"
#include "TritonAutomation.h"
#include "TritonHtmlDom.h"
#include "TritonSelection.h"
#include "TritonTransfer.h"

HRESULT GetTritonRangeText (const CTritonTextContent& content, UINT start, UINT end, BSTR* pbstr)
{
	HRESULT hr = S_OK;
	UINT length = end - start;
	PCWSTR text = content.GetText();
	CheckIf(!pbstr, E_POINTER);
	*pbstr = NULL;
	if(start < end)
	{
		for(UINT i = start; i < end; i++)
		{
			if(L'\n' == text[i] && (i == start || L'\r' != text[i - 1]))
			{
				length++;
			}
		}
		*pbstr = SysAllocStringLen(NULL, length);
		CheckAlloc(*pbstr);
		PWSTR output = *pbstr;
		for(UINT i = start; i < end; i++)
		{
			if(L'\n' == text[i] && (i == start || L'\r' != text[i - 1]))
			{
				*output++ = L'\r';
			}
			*output++ = text[i];
		}
	}

Cleanup:
	return hr;
}

static sysint FindRangeElement (const CTritonTextContent& content, IHTMLElement* element)
{
	if(element)
	{
		for(sysint i = 0; i < content.ElementCount(); i++)
		{
			if(element == content.GetElement(i).object)
			{
				return i;
			}
		}
	}
	return -1;
}

static bool IsRangeSpace (WCHAR ch)
{
	WORD type;
	return GetStringTypeW(CT_CTYPE1, &ch, 1, &type) && (type & C1_SPACE);
}

UINT MoveTritonWord (const CTritonTextContent& content, UINT offset, bool forward)
{
	PCWSTR text = content.GetText();
	UINT length = content.GetTextLength();
	if(forward)
	{
		while(offset < length && !IsRangeSpace(text[offset]))
		{
			offset = content.MoveTextOffset(offset, true);
		}
		while(offset < length && IsRangeSpace(text[offset]))
		{
			offset = content.MoveTextOffset(offset, true);
		}
	}
	else
	{
		while(offset && IsRangeSpace(text[offset - 1]))
		{
			offset = content.MoveTextOffset(offset, false);
		}
		while(offset && !IsRangeSpace(text[offset - 1]))
		{
			offset = content.MoveTextOffset(offset, false);
		}
	}
	return offset;
}

enum TritonRangeUnit
{
	RangeCharacter, RangeWord, RangeSentence, RangeTextEdit, RangeInvalid
};

static TritonRangeUnit RangeUnit (BSTR unit)
{
	if(unit)
	{
		static const PCWSTR names[] = {L"character", L"word", L"sentence", L"textedit"};
		for(UINT i = 0; i < ARRAYSIZE(names); i++)
		{
			if(0 == lstrcmpiW(unit, names[i]))
			{
				return static_cast<TritonRangeUnit>(i);
			}
		}
	}
	return RangeInvalid;
}

static bool SentenceBoundary (PCWSTR text, UINT at)
{
	if(!at)
	{
		return true;
	}
	if(!IsRangeSpace(text[at - 1]))
	{
		return false;
	}
	if(IsRangeSpace(text[at]))
	{
		return false;
	}
	while(at && IsRangeSpace(text[at - 1]))
	{
		if(L'\n' == text[at - 1])
		{
			return true;
		}
		at--;
	}
	return !at || L'.' == text[at - 1] || L'!' == text[at - 1] || L'?' == text[at - 1] ||
		L'\x3002' == text[at - 1] || L'\xff01' == text[at - 1] || L'\xff1f' == text[at - 1];
}

static UINT MoveRangeUnit (const CTritonTextContent& content, TritonRangeUnit unit, UINT offset, bool forward)
{
	switch(unit)
	{
	case RangeWord:
		return MoveTritonWord(content, offset, forward);
	case RangeTextEdit:
		return forward ? content.GetTextLength() : 0;
	case RangeSentence:
		do
		{
			UINT next = content.MoveTextOffset(offset, forward);
			if(next == offset)
			{
				break;
			}
			offset = next;
		}
		while(!SentenceBoundary(content.GetText(), offset));
		return offset;
	default:
		return content.MoveTextOffset(offset, forward);
	}
}

class CTritonTextRange : public CBaseUnknown, public IHTMLTxtRange, public IOleCommandTarget
{
private:
	friend class CTritonSelection;
	TStackRef<CTritonSelection> m_srSelection;
	CTritonTextRange* m_previous;
	CTritonTextRange* m_next;
	UINT m_start;
	UINT m_end;
	TritonBoundary m_first;
	TritonBoundary m_last;

	VOID SetText (UINT start, UINT end);
	VOID SetEndpoints (const TritonBoundary& first, const TritonBoundary& last);
	VOID RefreshProjection ();
	HRESULT MoveBoundary (BSTR bstrUnit, LONG count, UINT& offset, LONG* pMoved);
	CTritonTextRange* FindRange (IHTMLTxtRange* range) const;
	HRESULT Replace (BSTR text, bool html);
	HRESULT ResolveEndPoints (BSTR how, IHTMLTxtRange* other, TritonBoundary** endpoint, TritonBoundary* value);
	HRESULT QueryNamed (BSTR name, DWORD flag, VARIANT_BOOL* value);

public:
	CTritonTextRange (CTritonSelection* pSelection, UINT start, UINT end) :
		m_srSelection(pSelection),
		m_previous(NULL),
		m_next(pSelection->m_ranges),
		m_start(start),
		m_end(end)
	{
		SetText(start, end);
		if(m_next)
		{
			m_next->m_previous = this;
		}
		pSelection->m_ranges = this;
	}

	virtual ~CTritonTextRange ()
	{
		if(m_previous)
		{
			m_previous->m_next = m_next;
		}
		else
		{
			m_srSelection->m_ranges = m_next;
		}
		if(m_next)
		{
			m_next->m_previous = m_previous;
		}
	}

	IMP_BASE_UNKNOWN

	BEGIN_UNK_MAP
		UNK_INTERFACE(IHTMLTxtRange)
		UNK_INTERFACE_PATH(IDispatch, IHTMLTxtRange)
		UNK_INTERFACE(IOleCommandTarget)
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHOD(GetTypeInfoCount)(UINT* pcTypeInfo);
	IFACEMETHOD(GetTypeInfo)(UINT iTypeInfo, LCID lcid, ITypeInfo** ppTypeInfo);
	IFACEMETHOD(GetIDsOfNames)(REFIID riid, LPOLESTR* ppNames, UINT cNames, LCID lcid, DISPID* pDispIDs);
	IFACEMETHOD(Invoke)(DISPID dispid, REFIID riid, LCID lcid, WORD flags, DISPPARAMS* pParams,
		VARIANT* pResult, EXCEPINFO* pException, UINT* piArgError);

	IFACEMETHOD(get_text)(BSTR* pbstrText);
	IFACEMETHOD(parentElement)(IHTMLElement** ppElement);
	IFACEMETHOD(duplicate)(IHTMLTxtRange** ppRange);
	IFACEMETHOD(collapse)(VARIANT_BOOL fStart);
	IFACEMETHOD(move)(BSTR bstrUnit, LONG count, LONG* pMoved);
	IFACEMETHOD(moveStart)(BSTR bstrUnit, LONG count, LONG* pMoved);
	IFACEMETHOD(moveEnd)(BSTR bstrUnit, LONG count, LONG* pMoved);
	IFACEMETHOD(select)();
	IFACEMETHOD(get_htmlText)(BSTR* pbstrHtml);
	IFACEMETHOD(put_text)(BSTR text);
	IFACEMETHOD(inRange)(IHTMLTxtRange* other, VARIANT_BOOL* result);
	IFACEMETHOD(isEqual)(IHTMLTxtRange* other, VARIANT_BOOL* result);
	IFACEMETHOD(scrollIntoView)(VARIANT_BOOL top);
	IFACEMETHOD(expand)(BSTR unit, VARIANT_BOOL* changed);
	IFACEMETHOD(pasteHTML)(BSTR markup);
	IFACEMETHOD(moveToElementText)(IHTMLElement* element);
	IFACEMETHOD(setEndPoint)(BSTR how, IHTMLTxtRange* other);
	IFACEMETHOD(compareEndPoints)(BSTR how, IHTMLTxtRange* other, LONG* result);
	IFACEMETHOD(findText)(BSTR text, LONG count, LONG flags, VARIANT_BOOL* found);
	IFACEMETHOD(moveToPoint)(LONG x, LONG y);
	IFACEMETHOD(getBookmark)(BSTR* token);
	IFACEMETHOD(moveToBookmark)(BSTR token, VARIANT_BOOL* restored);
	IFACEMETHOD(queryCommandSupported)(BSTR name, VARIANT_BOOL* result);
	IFACEMETHOD(queryCommandEnabled)(BSTR name, VARIANT_BOOL* result);
	IFACEMETHOD(queryCommandState)(BSTR name, VARIANT_BOOL* result);
	IFACEMETHOD(queryCommandIndeterm)(BSTR name, VARIANT_BOOL* result);
	IFACEMETHOD(queryCommandText)(BSTR name, BSTR* result);
	IFACEMETHOD(queryCommandValue)(BSTR name, VARIANT* result);
	IFACEMETHOD(execCommand)(BSTR name, VARIANT_BOOL prompt, VARIANT argument, VARIANT_BOOL* result);
	IFACEMETHOD(execCommandShowHelp)(BSTR name, VARIANT_BOOL* result);
	IFACEMETHOD(QueryStatus)(const GUID* group, ULONG count, OLECMD* commands, OLECMDTEXT* text);
	IFACEMETHOD(Exec)(const GUID* group, DWORD command, DWORD options, VARIANT* input, VARIANT* output);
};

IFACEMETHODIMP CTritonTextRange::QueryStatus (const GUID* group, ULONG count, OLECMD* commands, OLECMDTEXT* text)
{
	HRESULT hr;
	TStackRef<CTritonSelection> scope;
	CTritonDocument* document = m_srSelection->Content()->Document();
	CheckIf(!document, OLE_E_NOCONNECTION);
	Check(document->QueryStatus(group, count, commands, text));
	scope.Attach(__new CTritonSelection(m_srSelection->Content()));
	CheckAlloc(scope);
	scope->SetBoundaries(m_first, m_last, m_start, m_end, false);
	for(ULONG i = 0; i < count; i++)
	{
		commands[i].cmdf = document->EditingCommandFlags(MapTritonEditingCommand(group, commands[i].cmdID), scope);
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonTextRange::Exec (const GUID* group, DWORD command, DWORD options, VARIANT* input, VARIANT* output)
{
	HRESULT hr;
	TStackRef<CTritonDocument> document(m_srSelection->Content()->Document());
	TStackRef<CTritonTextRange> saved;
	CTritonDocument::EditState original;
	if(output)
	{
		VariantInit(output);
	}
	CheckIf(!document, OLE_E_NOCONNECTION);
	CheckIf(document->m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(group && *group != CGID_MSHTML, OLECMDERR_E_UNKNOWNGROUP);
	CheckIf(options > OLECMDEXECOPT_SHOWHELP, E_INVALIDARG);
	CheckIf(document->m_rangeEditSelection || document->m_fEditing, E_PENDING);
	command = MapTritonEditingCommand(group, command);
	if(OLECMDEXECOPT_SHOWHELP == options || IDM_UNDO == command || IDM_REDO == command ||
		IDM_SETDIRTY == command || IDM_2D_POSITION == command)
	{
		hr = document->ExecuteEditingCommand(command, options, input, output);
		goto Cleanup;
	}
	if(IDM_SELECTALL == command)
	{
		TritonBoundaryRange root;
		if(!document->ModalSelectionBounds(root))
		{
			document->GetEditingRootBounds(m_first, root);
		}
		SetEndpoints(root.first, root.last);
		hr = S_OK;
		goto Cleanup;
	}
	for(sysint i = 0; i < m_srSelection->ControlCount(); i++)
	{
		sysint index = m_srSelection->SelectedControl(i);
		if(index >= 0)
		{
			Check(original.controls.Append(m_srSelection->Content()->GetElement(index).editId));
		}
	}
	const CTritonBoundaryIndex& boundaries = m_srSelection->Content()->Boundaries();
	bool forward = boundaries.Compare(m_srSelection->m_anchorBoundary, m_srSelection->m_focusBoundary) <= 0;
	TritonBoundary first;
	TritonBoundary last;
	m_srSelection->OrderedBoundaries(first, last);
	original.anchor = m_srSelection->AnchorBoundary();
	original.focus = m_srSelection->FocusBoundary();
	original.trailing = m_srSelection->IsTrailing();
	{
		bool same = !original.controls.Length() && !boundaries.Compare(first, m_first) && !boundaries.Compare(last, m_last);
		saved.Attach(__new CTritonTextRange(m_srSelection, 0, 0));
		CheckAlloc(saved);
		saved->SetEndpoints(first, last);
		TritonTypingStyle typing = document->m_typing;
		ULONG_PTR revision = document->m_editRevision;
		document->m_rangeEditSelection = &original;
		m_srSelection->SetBoundaries(m_first, m_last, m_start, m_end, false);
		if(!same)
		{
			document->m_typing.mask = 0;
		}
		hr = document->ExecuteEditingCommand(command, options, input, output);
		if(m_srSelection->Content()->Document() == static_cast<CTritonDocument*>(document))
		{
			if(revision != document->m_editRevision && SUCCEEDED(hr))
			{
				m_start = min(m_srSelection->Anchor(), m_srSelection->Focus());
				m_end = max(m_srSelection->Anchor(), m_srSelection->Focus());
				m_srSelection->OrderedBoundaries(m_first, m_last);
			}
			m_srSelection->SetBoundaries(forward ? saved->m_first : saved->m_last, forward ? saved->m_last : saved->m_first,
				forward ? saved->m_start : saved->m_end, forward ? saved->m_end : saved->m_start, original.trailing);
			m_srSelection->RestoreControls(original.controls);
			if(!same && revision == document->m_editRevision)
			{
				document->m_typing = typing;
			}
		}
		document->m_rangeEditSelection = NULL;
		if(revision != document->m_editRevision)
		{
			document->NotifySelectionChanged();
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonTextRange::QueryNamed (BSTR name, DWORD flag, VARIANT_BOOL* result)
{
	HRESULT hr;
	OLECMD command = {TritonNamedEditingCommand(name), 0};
	CheckIf(!result, E_POINTER);
	*result = VARIANT_FALSE;
	Check(QueryStatus(&CGID_MSHTML, 1, &command, NULL));
	*result = (command.cmdf & flag) ? VARIANT_TRUE : VARIANT_FALSE;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonTextRange::queryCommandSupported (BSTR name, VARIANT_BOOL* result)
{
	return QueryNamed(name, OLECMDF_SUPPORTED, result);
}

IFACEMETHODIMP CTritonTextRange::queryCommandEnabled (BSTR name, VARIANT_BOOL* result)
{
	return QueryNamed(name, OLECMDF_ENABLED, result);
}

IFACEMETHODIMP CTritonTextRange::queryCommandState (BSTR name, VARIANT_BOOL* result)
{
	return QueryNamed(name, OLECMDF_LATCHED, result);
}

IFACEMETHODIMP CTritonTextRange::queryCommandIndeterm (BSTR name, VARIANT_BOOL* result)
{
	return QueryNamed(name, OLECMDF_NINCHED, result);
}

IFACEMETHODIMP CTritonTextRange::queryCommandText (BSTR name, BSTR* result)
{
	return TritonEditingCommandText(name, result);
}

IFACEMETHODIMP CTritonTextRange::queryCommandValue (BSTR name, VARIANT* result)
{
	HRESULT hr;
	TStackRef<CTritonSelection> scope;
	CTritonDocument* document = m_srSelection->Content()->Document();
	CheckIf(!document, OLE_E_NOCONNECTION);
	scope.Attach(__new CTritonSelection(m_srSelection->Content()));
	CheckAlloc(scope);
	scope->SetBoundaries(m_first, m_last, m_start, m_end, false);
	hr = document->EditingCommandValue(TritonNamedEditingCommand(name), result, scope);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonTextRange::execCommand (BSTR name, VARIANT_BOOL prompt, VARIANT argument, VARIANT_BOOL* result)
{
	HRESULT hr;
	CheckIf(!result, E_POINTER);
	hr = Exec(&CGID_MSHTML, TritonNamedEditingCommand(name), prompt ? OLECMDEXECOPT_PROMPTUSER : OLECMDEXECOPT_DONTPROMPTUSER,
		VT_EMPTY == argument.vt || VT_NULL == argument.vt ? NULL : &argument, NULL);
	hr = TritonEditingCommandResult(hr, result);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonTextRange::execCommandShowHelp (BSTR, VARIANT_BOOL* result)
{
	if(!result)
	{
		return E_POINTER;
	}
	*result = VARIANT_FALSE;
	return S_OK;
}

HRESULT CTritonSelection::CreateTextRange (UINT start, UINT end, IHTMLTxtRange** result)
{
	if(!result)
	{
		return E_POINTER;
	}
	*result = __new CTritonTextRange(this, start, end);
	return *result ? S_OK : E_OUTOFMEMORY;
}

HRESULT CTritonSelection::AccessTextRange (IHTMLTxtRange* range, UINT& start, UINT& end, bool write)
{
	for(CTritonTextRange* current = m_ranges; current; current = current->m_next)
	{
		if(static_cast<IHTMLTxtRange*>(current) == range)
		{
			if(write)
			{
				current->SetText(start, end);
			}
			else
			{
				start = current->m_start;
				end = current->m_end;
			}
			return S_OK;
		}
	}
	return E_INVALIDARG;
}

HRESULT CTritonSelection::AccessBoundaries (IHTMLTxtRange* range, TritonBoundary& first, TritonBoundary& last, bool write)
{
	for(CTritonTextRange* current = m_ranges; current; current = current->m_next)
	{
		if(static_cast<IHTMLTxtRange*>(current) == range)
		{
			if(write)
			{
				current->SetEndpoints(first, last);
			}
			else
			{
				first = current->m_first;
				last = current->m_last;
			}
			return S_OK;
		}
	}
	return E_INVALIDARG;
}

IFACEMETHODIMP CTritonTextRange::GetTypeInfoCount (UINT* count)
{
	return TritonTypeInfoCount(count);
}

IFACEMETHODIMP CTritonTextRange::GetTypeInfo (UINT index, LCID, ITypeInfo** result)
{
	return TritonTypeInfo(__uuidof(IHTMLTxtRange), index, result);
}

IFACEMETHODIMP CTritonTextRange::GetIDsOfNames (REFIID iid, LPOLESTR* names, UINT count, LCID, DISPID* ids)
{
	return TritonDispatchNames(__uuidof(IHTMLTxtRange), iid, names, count, ids);
}

IFACEMETHODIMP CTritonTextRange::Invoke (DISPID member, REFIID iid, LCID, WORD flags, DISPPARAMS* arguments,
	VARIANT* result, EXCEPINFO* exception, UINT* argumentError)
{
	return TritonDispatchInvoke(static_cast<IHTMLTxtRange*>(this), member, iid, flags,
		arguments, result, exception, argumentError);
}

IFACEMETHODIMP CTritonTextRange::get_text (BSTR* pbstrText)
{
	return GetTritonRangeText(*m_srSelection->Content(), m_start, m_end, pbstrText);
}

IFACEMETHODIMP CTritonTextRange::getBookmark (BSTR* token)
{
	return m_srSelection->SaveBookmark(m_first, m_last, token);
}

IFACEMETHODIMP CTritonTextRange::moveToBookmark (BSTR token, VARIANT_BOOL* restored)
{
	if(!restored)
	{
		return E_POINTER;
	}
	*restored = VARIANT_FALSE;
	const CTritonSelection::Bookmark* bookmark = m_srSelection->FindBookmark(token);
	if(bookmark)
	{
		SetEndpoints(bookmark->first, bookmark->last);
		*restored = VARIANT_TRUE;
	}
	return S_OK;
}

IFACEMETHODIMP CTritonTextRange::get_htmlText (BSTR* pbstrHtml)
{
	return GetTritonRangeMarkup(*m_srSelection->Content(), m_first, m_last, pbstrHtml);
}

HRESULT CTritonTextRange::Replace (BSTR text, bool html)
{
	HRESULT hr;
	CTritonDocument* document = m_srSelection->Content()->Document();
	CheckIf(!document, OLE_E_NOCONNECTION);
	TritonBoundaryRange range;
	TritonBoundaryRange result;
	range.first = m_first;
	range.last = m_last;
	Check(document->ReplaceBoundaryRange(range, m_start, m_end, text, html, result));
	SetEndpoints(result.first, result.last);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonTextRange::pasteHTML (BSTR markup)
{
	return Replace(markup, true);
}

IFACEMETHODIMP CTritonTextRange::put_text (BSTR text)
{
	return Replace(text, false);
}

VOID CTritonTextRange::SetText (UINT start, UINT end)
{
	const CTritonTextContent& content = *m_srSelection->Content();
	m_start = start;
	m_end = end;
	m_first = content.BoundaryAtText(start, start == end && start == content.GetTextLength());
	m_last = start == end ? m_first : content.BoundaryAtText(end, true);
}

VOID CTritonTextRange::SetEndpoints (const TritonBoundary& first, const TritonBoundary& last)
{
	m_first = first;
	m_last = last;
	RefreshProjection();
}

VOID CTritonTextRange::RefreshProjection ()
{
	const CTritonTextContent& content = *m_srSelection->Content();
	m_start = content.TextAtBoundary(m_first);
	m_end = max(m_start, content.TextAtBoundary(m_last));
}

IFACEMETHODIMP CTritonTextRange::moveToElementText (IHTMLElement* element)
{
	HRESULT hr = S_OK;
	CTritonTextContent* content = m_srSelection->Content();
	sysint index = FindRangeElement(*content, element);
	CheckIf(index < 0, E_INVALIDARG);
	const TritonStyledElement& node = content->GetElement(index);
	bool scoped = node.cbInnerEnd < node.cbMarkupEnd;
	SetEndpoints(content->ElementBoundary(index, scoped ? ELEM_ADJ_AfterBegin : ELEM_ADJ_BeforeBegin),
		content->ElementBoundary(index, scoped ? ELEM_ADJ_BeforeEnd : ELEM_ADJ_AfterEnd));
	content->TextBounds(index, m_start, m_end);

Cleanup:
	return hr;
}

CTritonTextRange* CTritonTextRange::FindRange (IHTMLTxtRange* range) const
{
	for(CTritonTextRange* current = m_srSelection->m_ranges; current; current = current->m_next)
	{
		if(range == static_cast<IHTMLTxtRange*>(current))
		{
			return current;
		}
	}
	return NULL;
}

IFACEMETHODIMP CTritonTextRange::inRange (IHTMLTxtRange* other, VARIANT_BOOL* result)
{
	HRESULT hr;
	CTritonTextRange* range = FindRange(other);
	CheckIf(!result, E_POINTER);
	*result = VARIANT_FALSE;
	CheckIf(!range, E_INVALIDARG);
	const CTritonBoundaryIndex& boundaries = m_srSelection->Content()->Boundaries();
	*result = boundaries.Compare(m_first, range->m_first) <= 0 && boundaries.Compare(m_last, range->m_last) >= 0 ?
		VARIANT_TRUE : VARIANT_FALSE;
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonTextRange::isEqual (IHTMLTxtRange* other, VARIANT_BOOL* result)
{
	HRESULT hr;
	CTritonTextRange* range = FindRange(other);
	CheckIf(!result, E_POINTER);
	*result = VARIANT_FALSE;
	CheckIf(!range, E_INVALIDARG);
	const CTritonBoundaryIndex& boundaries = m_srSelection->Content()->Boundaries();
	*result = !boundaries.Compare(m_first, range->m_first) && !boundaries.Compare(m_last, range->m_last) ?
		VARIANT_TRUE : VARIANT_FALSE;
	hr = S_OK;

Cleanup:
	return hr;
}

HRESULT CTritonTextRange::ResolveEndPoints (BSTR how, IHTMLTxtRange* other, TritonBoundary** endpoint, TritonBoundary* value)
{
	HRESULT hr = E_INVALIDARG;
	CTritonTextRange* range = FindRange(other);
	CheckIf(!range || !how, E_INVALIDARG);
	static const WCHAR* const names[] = {L"StartToStart", L"StartToEnd", L"EndToStart", L"EndToEnd"};
	for(UINT i = 0; i < ARRAYSIZE(names); i++)
	{
		if(0 == lstrcmpiW(how, names[i]))
		{
			*endpoint = i < 2 ? &m_first : &m_last;
			*value = i & 1 ? range->m_last : range->m_first;
			hr = S_OK;
			break;
		}
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonTextRange::setEndPoint (BSTR how, IHTMLTxtRange* other)
{
	HRESULT hr;
	TritonBoundary* endpoint;
	TritonBoundary value;
	Check(ResolveEndPoints(how, other, &endpoint, &value));
	*endpoint = value;
	if(m_srSelection->Content()->Boundaries().Compare(m_first, m_last) > 0)
	{
		m_first = value;
		m_last = value;
	}
	RefreshProjection();

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonTextRange::compareEndPoints (BSTR how, IHTMLTxtRange* other, LONG* result)
{
	HRESULT hr;
	TritonBoundary* endpoint;
	TritonBoundary value;
	CheckIf(!result, E_POINTER);
	*result = 0;
	Check(ResolveEndPoints(how, other, &endpoint, &value));
	*result = m_srSelection->Content()->Boundaries().Compare(*endpoint, value);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonTextRange::parentElement (IHTMLElement** ppElement)
{
	HRESULT hr;
	CTritonTextContent* content = m_srSelection->Content();
	CheckIf(!ppElement, E_POINTER);
	*ppElement = NULL;
	sysint first = content->BoundaryElement(m_first);
	sysint last = content->BoundaryElement(m_last);
	while(first >= 0 && (last < first || last >= content->GetElement(first).iAfter))
	{
		first = content->GetElement(first).iParent;
	}
	hr = first < 0 ? S_FALSE : CreateTritonElement(content, first, ppElement);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonTextRange::duplicate (IHTMLTxtRange** ppRange)
{
	HRESULT hr;
	CheckIf(!ppRange, E_POINTER);
	*ppRange = NULL;
	CTritonTextRange* range = __new CTritonTextRange(m_srSelection, m_start, m_end);
	CheckAlloc(range);
	range->m_first = m_first;
	range->m_last = m_last;
	*ppRange = range;
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonTextRange::collapse (VARIANT_BOOL fStart)
{
	if(fStart)
	{
		m_last = m_first;
		m_end = m_start;
	}
	else
	{
		m_first = m_last;
		m_start = m_end;
	}
	return S_OK;
}

IFACEMETHODIMP CTritonTextRange::scrollIntoView (VARIANT_BOOL top)
{
	CTritonDocument* document = m_srSelection->Content()->Document();
	bool alignTop = VARIANT_FALSE != top;
	return document ? document->ScrollToRange(alignTop ? m_start : m_end, !alignTop, alignTop,
		alignTop ? &m_first : &m_last) : OLE_E_NOCONNECTION;
}

IFACEMETHODIMP CTritonTextRange::moveToPoint (LONG x, LONG y)
{
	HRESULT hr;
	TritonBoundary point;
	CTritonTextContent* content = m_srSelection->Content();
	CTritonDocument* document = content->Document();
	CheckIf(!document, OLE_E_NOCONNECTION);
	Check(document->RangeFromPoint(x, y, point));
	CheckIfIgnore(S_FALSE == hr, S_FALSE);
	m_first = point;
	m_last = point;
	RefreshProjection();

Cleanup:
	return hr;
}

static bool IsWordCharacter (WCHAR ch)
{
	WORD type;
	return ch == L'_' || (GetStringTypeW(CT_CTYPE1, &ch, 1, &type) && (type & (C1_ALPHA | C1_DIGIT))) ||
		(GetStringTypeW(CT_CTYPE3, &ch, 1, &type) && (type & (C3_NONSPACING | C3_DIACRITIC)));
}

static bool IsWordCluster (const CTritonTextContent& content, UINT offset)
{
	if(UINT_MAX == content.MapTextPosition(offset, false).sourceByte)
	{
		return false;
	}
	PCWSTR text = content.GetText();
	if(IsWordCharacter(text[offset]))
	{
		return true;
	}
	if(offset && (L'\'' == text[offset] || L'\x2019' == text[offset]))
	{
		UINT previous = content.MoveTextOffset(offset, false);
		UINT next = content.MoveTextOffset(offset, true);
		return next < content.GetTextLength() && IsWordCharacter(text[previous]) && IsWordCharacter(text[next]);
	}
	return false;
}

bool CTritonSelection::SelectWord (UINT offset, bool trailing)
{
	const CTritonTextContent& content = *m_srContent;
	UINT length = content.GetTextLength();
	UINT first = content.SnapTextOffset(offset, trailing);
	if(trailing && first)
	{
		// The trailing edge belongs to the hit grapheme, even at a word boundary.
		first = content.MoveTextOffset(first, false);
	}
	if(first >= length || IsRangeSpace(content.GetText()[first]) || UINT_MAX == content.MapTextPosition(first, false).sourceByte)
	{
		return false;
	}
	UINT last = content.MoveTextOffset(first, true);
	if(IsWordCluster(content, first))
	{
		while(first)
		{
			UINT previous = content.MoveTextOffset(first, false);
			if(!IsWordCluster(content, previous))
			{
				break;
			}
			first = previous;
		}
		while(last < length && IsWordCluster(content, last))
		{
			last = content.MoveTextOffset(last, true);
		}
	}
	SetRange(first, last, true);
	return true;
}

static UINT NextKashida (PCWSTR& text, PCWSTR end, UINT& letters)
{
	while(text < end && *text != L'\x0640')
	{
		WORD kind = 0;
		if(!GetStringTypeW(CT_CTYPE3, text, 1, &kind) || !(kind & C3_NONSPACING))
		{
			letters++;
		}
		text++;
	}
	UINT count = 0;
	while(text < end && *text == L'\x0640')
	{
		count++;
		text++;
	}
	return count;
}

static bool MatchKashidas (PCWSTR source, PCWSTR end, PCWSTR needle, PCWSTR needleEnd)
{
	// With no kashidas in the document match, Trident accepts a decorated
	// search term. Explicit kashidas in the document must match the term.
	if(!TStrCchChr(source, static_cast<INT>(end - source), L'\x0640'))
	{
		return true;
	}
	UINT sourceLetters = 0;
	UINT needleLetters = 0;
	for(;;)
	{
		UINT count = NextKashida(source, end, sourceLetters);
		UINT expected = NextKashida(needle, needleEnd, needleLetters);
		if(!count)
		{
			return !expected;
		}
		if(count != expected || sourceLetters != needleLetters)
		{
			return false;
		}
	}
}

static WCHAR NextAlef (PCWSTR& text, PCWSTR end)
{
	while(text < end)
	{
		WCHAR ch = *text++;
		if(L'\x0622' == ch || L'\x0623' == ch || L'\x0625' == ch)
		{
			return ch;
		}
		if(L'\x0627' == ch)
		{
			// The exact flag distinguishes a combining mark from the
			// precomposed letter and ignores unrelated vowel marks.
			for(PCWSTR mark = text; mark < end; mark++)
			{
				WORD kind;
				switch(*mark)
				{
				case L'\x0653':
				case L'\x0654':
				case L'\x0655':
					return *mark;
				}
				if(!GetStringTypeW(CT_CTYPE3, mark, 1, &kind) || !(kind & C3_NONSPACING))
				{
					break;
				}
			}
			return ch;
		}
	}
	return 0;
}

static bool MatchAlefHamza (PCWSTR source, PCWSTR end, PCWSTR needle, PCWSTR needleEnd)
{
	for(;;)
	{
		WCHAR variant = NextAlef(source, end);
		if(variant != NextAlef(needle, needleEnd))
		{
			return false;
		}
		if(!variant)
		{
			return true;
		}
	}
}

bool FindTritonLiteral (const CTritonTextContent& content, PCWSTR text, UINT length, UINT first, UINT last, DWORD flags, UINT& match)
{
	bool reverse = 0 != (flags & FINDTEXT_BACKWARDS);
	bool matchCase = 0 != (flags & FINDTEXT_MATCHCASE);
	PCWSTR source = content.GetText();
	if(last - first < length || !length)
	{
		return false;
	}
	UINT start = reverse ? last - length : content.SnapTextOffset(first, true);
	if(reverse)
	{
		start = content.SnapTextOffset(start, false);
	}
	while(start >= first && start <= last - length)
	{
		UINT end = start + length;
		if(content.SnapTextOffset(end, false) == end &&
			(!(flags & FINDTEXT_WHOLEWORD) || ((!start || !IsWordCharacter(source[start - 1])) &&
				(end == content.GetTextLength() || !IsWordCharacter(source[end])))) &&
			CSTR_EQUAL == CompareStringOrdinal(source + start, length, text, length, !matchCase))
		{
			match = start;
			return true;
		}
		UINT next = content.MoveTextOffset(start, !reverse);
		if(start == next)
		{
			break;
		}
		start = next;
	}

	return false;
}

IFACEMETHODIMP CTritonTextRange::findText (BSTR text, LONG count, LONG flags, VARIANT_BOOL* found)
{
	HRESULT hr = S_OK;
	CheckIf(!found, E_POINTER);
	*found = VARIANT_FALSE;
	CheckIf(flags & ~TritonTextSearchFlags, E_NOTIMPL);
	UINT length = SysStringLen(text);
	CheckIfIgnore(!length, S_OK);
	const CTritonTextContent& content = *m_srSelection->Content();
	UINT first = m_start;
	UINT last = m_end;
	if(count < 0)
	{
		ULONGLONG limit = -static_cast<LONGLONG>(count);
		first = limit < last ? last - static_cast<UINT>(limit) : 0;
	}
	else if(count > 0)
	{
		last = first + min(static_cast<UINT>(count), content.GetTextLength() - first);
	}
	bool reverse = count < 0 || (flags & FINDTEXT_BACKWARDS);
	bool matchCase = 0 != (flags & FINDTEXT_MATCHCASE);
	PCWSTR source = content.GetText();
	if(!(flags & FINDTEXT_RAW))
	{
		DWORD compare = reverse ? FIND_FROMEND : FIND_FROMSTART;
		compare |= matchCase ? 0 : NORM_IGNORECASE;
		compare |= flags & FINDTEXT_MATCHDIAC ? 0 : NORM_IGNORENONSPACE;
		while(first < last)
		{
			INT matched = 0;
			INT offset = FindNLSStringEx(LOCALE_NAME_INVARIANT, compare, source + first, last - first,
				text, length, &matched, NULL, NULL, 0);
			if(offset < 0 || matched <= 0)
			{
				break;
			}
			UINT at = first + offset;
			UINT end = at + matched;
			if(at == content.SnapTextOffset(at, false) && end == content.SnapTextOffset(end, false) &&
				(!(flags & FINDTEXT_MATCHKASHIDA) || MatchKashidas(source + at, source + end, text, text + length)) &&
				(!(flags & FINDTEXT_MATCHALEFHAMZA) || MatchAlefHamza(source + at, source + end, text, text + length)) &&
				(!(flags & FINDTEXT_WHOLEWORD) || ((!at || !IsWordCharacter(source[at - 1])) &&
					(end == content.GetTextLength() || !IsWordCharacter(source[end])))))
			{
				SetText(at, end);
				*found = VARIANT_TRUE;
				break;
			}
			if(reverse)
			{
				last = content.MoveTextOffset(end, false);
			}
			else
			{
				first = content.MoveTextOffset(at, true);
			}
		}
		goto Cleanup;
	}
	UINT start;
	if(FindTritonLiteral(content, text, length, first, last, flags | (reverse ? FINDTEXT_BACKWARDS : 0), start))
	{
		SetText(start, start + length);
		*found = VARIANT_TRUE;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonTextRange::expand (BSTR unit, VARIANT_BOOL* changed)
{
	HRESULT hr = S_OK;
	CheckIf(!changed, E_POINTER);
	*changed = VARIANT_FALSE;
	TritonRangeUnit kind = RangeUnit(unit);
	CheckIf(RangeInvalid == kind, E_INVALIDARG);
	const CTritonTextContent& content = *m_srSelection->Content();
	UINT start = m_start;
	UINT end = m_end;
	if(RangeTextEdit == kind)
	{
		start = 0;
		end = content.GetTextLength();
	}
	else if(RangeCharacter == kind)
	{
		if(start == end)
		{
			end = content.MoveTextOffset(end, true);
		}
	}
	else
	{
		PCWSTR text = content.GetText();
		UINT length = content.GetTextLength();
		if(RangeWord == kind)
		{
			while(start && (start == length || !IsRangeSpace(text[start])) && !IsRangeSpace(text[start - 1]))
			{
				start = content.MoveTextOffset(start, false);
			}
			if(end == m_start || (end && end < length && !IsRangeSpace(text[end - 1])))
			{
				end = MoveTritonWord(content, end, true);
			}
		}
		else
		{
			if(!SentenceBoundary(text, start))
			{
				start = MoveRangeUnit(content, kind, start, false);
			}
			if(end == m_start || !SentenceBoundary(text, end))
			{
				end = MoveRangeUnit(content, kind, end, true);
			}
		}
	}
	if(start != m_start || end != m_end)
	{
		SetText(start, end);
		*changed = VARIANT_TRUE;
	}

Cleanup:
	return hr;
}

HRESULT CTritonTextRange::MoveBoundary (BSTR bstrUnit, LONG count, UINT& offset, LONG* pMoved)
{
	HRESULT hr = S_OK;
	CheckIf(!pMoved, E_POINTER);
	*pMoved = 0;
	TritonRangeUnit unit = RangeUnit(bstrUnit);
	CheckIf(RangeInvalid == unit, E_INVALIDARG);
	bool fForward = count > 0;
	while(*pMoved != count)
	{
		UINT next = MoveRangeUnit(*m_srSelection->Content(), unit, offset, fForward);
		if(next == offset)
		{
			break;
		}
		offset = next;
		*pMoved += fForward ? 1 : -1;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonTextRange::move (BSTR bstrUnit, LONG count, LONG* pMoved)
{
	HRESULT hr;
	UINT offset = count < 0 ? m_start : m_end;
	Check(MoveBoundary(bstrUnit, count, offset, pMoved));
	if(*pMoved)
	{
		SetText(offset, offset);
	}
	else
	{
		Check(collapse(count < 0 ? VARIANT_TRUE : VARIANT_FALSE));
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonTextRange::moveStart (BSTR bstrUnit, LONG count, LONG* pMoved)
{
	HRESULT hr;
	Check(MoveBoundary(bstrUnit, count, m_start, pMoved));
	if(*pMoved)
	{
		const CTritonTextContent& content = *m_srSelection->Content();
		m_first = content.BoundaryAtText(m_start, false);
		if(content.Boundaries().Compare(m_first, m_last) > 0)
		{
			Check(collapse(VARIANT_TRUE));
		}
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonTextRange::moveEnd (BSTR bstrUnit, LONG count, LONG* pMoved)
{
	HRESULT hr;
	Check(MoveBoundary(bstrUnit, count, m_end, pMoved));
	if(*pMoved)
	{
		const CTritonTextContent& content = *m_srSelection->Content();
		m_last = content.BoundaryAtText(m_end, true);
		if(content.Boundaries().Compare(m_first, m_last) > 0)
		{
			Check(collapse(VARIANT_FALSE));
		}
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonTextRange::select ()
{
	CTritonTextContent* content = m_srSelection->Content();
	CTritonDocument* document = content->Document();
	bool changed = content->Boundaries().Compare(m_srSelection->m_anchorBoundary, m_first) ||
		content->Boundaries().Compare(m_srSelection->m_focusBoundary, m_last) || m_srSelection->HasControls();
	m_srSelection->SetBoundaries(m_first, m_last, m_start, m_end, m_start != m_end);
	if(document && changed)
	{
		document->NotifySelectionChanged();
	}
	return S_OK;
}

CTritonSelection::CTritonSelection (CTritonTextContent* pContent) :
	m_srContent(pContent),
	m_ranges(NULL),
	m_hwnd(NULL),
	m_anchor(0),
	m_focus(0),
	m_fTrailing(false),
	m_caretColumn(FLT_MAX)
{
	ZeroMemory(&m_anchorBoundary, sizeof(m_anchorBoundary));
	ZeroMemory(&m_focusBoundary, sizeof(m_focusBoundary));
	m_bookmarkPrefix[0] = 0;
	DLLAddRef();
}

CTritonSelection::~CTritonSelection ()
{
	ClearControls();
	m_srContent.Release();
	DLLRelease();
}

HRESULT CTritonSelection::SaveBookmark (const TritonBoundary& first, const TritonBoundary& last, BSTR* token)
{
	HRESULT hr;
	CStackBSTR value;
	Bookmark entry;
	const UINT prefix = ARRAYSIZE(m_bookmarkPrefix) - 1;
	static const WCHAR digits[] = L"0123456789abcdef";
	CheckIf(!token, E_POINTER);
	*token = NULL;
	if(!m_bookmarkPrefix[0])
	{
		GUID id;
		Check(CoCreateGuid(&id));
		CheckIf(!StringFromGUID2(id, m_bookmarkPrefix, ARRAYSIZE(m_bookmarkPrefix)), E_UNEXPECTED);
	}
	value.Attach(SysAllocStringLen(NULL, prefix + 8));
	CheckAlloc(value);
	PWSTR buffer = value;
	CopyMemory(buffer, m_bookmarkPrefix, prefix * sizeof(WCHAR));
	UINT index = static_cast<UINT>(m_bookmarks.Length());
	for(UINT i = 0; i < 8; i++)
	{
		buffer[prefix + 7 - i] = digits[index & 0xf];
		index >>= 4;
	}
	entry.first = first;
	entry.last = last;
	Check(m_bookmarks.Append(entry));
	*token = value.Detach();

Cleanup:
	return hr;
}

const CTritonSelection::Bookmark* CTritonSelection::FindBookmark (BSTR token) const
{
	const UINT prefix = ARRAYSIZE(m_bookmarkPrefix) - 1;
	if(!m_bookmarkPrefix[0] || SysStringLen(token) != prefix + 8 || CSTR_EQUAL != CompareStringOrdinal(token, prefix, m_bookmarkPrefix, prefix, FALSE))
	{
		return NULL;
	}
	UINT index = 0;
	for(UINT i = prefix; i < prefix + 8; i++)
	{
		WCHAR digit = token[i];
		if(L'0' <= digit && digit <= L'9')
		{
			index = (index << 4) | (digit - L'0');
		}
		else if(L'a' <= digit && digit <= L'f')
		{
			index = (index << 4) | (digit - L'a' + 10);
		}
		else
		{
			return NULL;
		}
	}
	return index < static_cast<UINT>(m_bookmarks.Length()) ? &m_bookmarks[index] : NULL;
}

VOID CTritonSelection::SetWindow (HWND hwnd)
{
	m_hwnd = hwnd;
}

VOID CTritonSelection::Relocate (const CTritonBoundaryRelocation& relocation)
{
	const CTritonBoundaryIndex& boundaries = m_srContent->Boundaries();
	if(boundaries.Compare(m_anchorBoundary, m_focusBoundary) > 0)
	{
		relocation.MapRange(m_focusBoundary, m_anchorBoundary);
	}
	else
	{
		relocation.MapRange(m_anchorBoundary, m_focusBoundary);
	}
	for(CTritonTextRange* range = m_ranges; range; range = range->m_next)
	{
		relocation.MapRange(range->m_first, range->m_last);
	}
	for(sysint i = 0; i < m_bookmarks.Length(); i++)
	{
		relocation.MapRange(m_bookmarks[i].first, m_bookmarks[i].last);
	}
}

VOID CTritonSelection::RefreshProjection ()
{
	for(CTritonTextRange* range = m_ranges; range; range = range->m_next)
	{
		range->RefreshProjection();
	}
	m_anchor = m_srContent->TextAtBoundary(m_anchorBoundary);
	m_focus = m_srContent->TextAtBoundary(m_focusBoundary);
	m_caretColumn = FLT_MAX;
	PruneControls();
}

#ifdef _DEBUG
VOID CTritonSelection::ValidateEditPositions () const
{
	const CTritonBoundaryIndex& boundaries = m_srContent->Boundaries();
	UINT length = m_srContent->GetTextLength();
	Assert(m_anchor <= length && m_focus <= length);
	Assert(boundaries.IsValid(m_anchorBoundary) && boundaries.IsValid(m_focusBoundary));
	CTritonTextRange* previous = NULL;
	for(CTritonTextRange* range = m_ranges; range; range = range->m_next)
	{
		Assert(range->m_previous == previous && range->m_start <= range->m_end && range->m_end <= length);
		Assert(boundaries.IsValid(range->m_first) && boundaries.IsValid(range->m_last));
		Assert(boundaries.Compare(range->m_first, range->m_last) <= 0);
		previous = range;
	}
	for(sysint i = 0; i < m_bookmarks.Length(); i++)
	{
		const Bookmark& bookmark = m_bookmarks[i];
		Assert(boundaries.IsValid(bookmark.first) && boundaries.IsValid(bookmark.last));
		Assert(boundaries.Compare(bookmark.first, bookmark.last) <= 0);
	}
}
#endif

VOID CTritonSelection::SetBoundaries (const TritonBoundary& anchor, const TritonBoundary& focus, UINT first, UINT last,
	bool trailing, bool keepControls)
{
	const CTritonBoundaryIndex& boundaries = m_srContent->Boundaries();
	bool changed = !m_anchorBoundary.node || !m_focusBoundary.node ||
		boundaries.Compare(anchor, m_anchorBoundary) || boundaries.Compare(focus, m_focusBoundary) ||
		m_fTrailing != trailing || HasControls();
	if(keepControls)
	{
		PruneControls();
	}
	else
	{
		ClearControls();
	}
	m_caretColumn = FLT_MAX;
	m_anchorBoundary = anchor;
	m_focusBoundary = focus;
	m_anchor = first;
	m_focus = last;
	m_fTrailing = trailing;
	if(changed)
	{
		if(m_hwnd)
		{
			InvalidateRect(m_hwnd, NULL, FALSE);
		}
		else if(m_srContent->Document())
		{
			m_srContent->Document()->InvalidateSelectionView();
		}
	}
}

VOID CTritonSelection::SetRange (UINT anchor, UINT focus, bool trailing, bool keepControls)
{
	TritonBoundary point = m_srContent->BoundaryAtText(focus, trailing);
	TritonBoundary start = anchor == focus ? point : m_srContent->BoundaryAtText(anchor, anchor > focus);
	SetBoundaries(start, point, anchor, focus, trailing, keepControls);
}

FLOAT CTritonSelection::GetCaretColumn () const
{
	return m_caretColumn;
}

VOID CTritonSelection::SetCaretColumn (FLOAT column)
{
	m_caretColumn = column;
}

VOID CTritonSelection::SetCaretBoundary (const TritonBoundary& boundary, UINT offset, bool trailing, bool extend)
{
	SetBoundaries(extend ? m_anchorBoundary : boundary, boundary, extend ? m_anchor : offset, offset, trailing);
}

VOID CTritonSelection::SetCaret (UINT offset, bool trailing, bool extend)
{
	UINT position = m_srContent->SnapTextOffset(offset, trailing);
	SetCaretBoundary(m_srContent->BoundaryAtText(position, trailing), position, trailing, extend);
}

VOID CTritonSelection::MoveCaret (bool forward, bool extend)
{
	if(!extend && HasRange())
	{
		TritonBoundary first;
		TritonBoundary last;
		OrderedBoundaries(first, last);
		SetCaretBoundary(forward ? last : first, forward ? max(m_anchor, m_focus) : min(m_anchor, m_focus), forward, false);
	}
	else
	{
		SetCaret(m_srContent->MoveTextOffset(m_focus, forward), forward, extend);
	}
}

bool CTritonSelection::HasRange () const
{
	return m_anchorBoundary.node && 0 != m_srContent->Boundaries().Compare(m_anchorBoundary, m_focusBoundary);
}

UINT CTritonSelection::Anchor () const
{
	return m_anchor;
}

UINT CTritonSelection::Focus () const
{
	return m_focus;
}

bool CTritonSelection::IsTrailing () const
{
	return m_fTrailing;
}

const TritonBoundary& CTritonSelection::FocusBoundary () const
{
	return m_focusBoundary;
}

const TritonBoundary& CTritonSelection::AnchorBoundary () const
{
	return m_anchorBoundary;
}

VOID CTritonSelection::RestoreBoundaries (const TritonBoundary& anchor, const TritonBoundary& focus, bool trailing)
{
	Assert(m_srContent->Boundaries().IsValid(anchor));
	Assert(m_srContent->Boundaries().IsValid(focus));
	SetBoundaries(anchor, focus, m_srContent->TextAtBoundary(anchor), m_srContent->TextAtBoundary(focus), trailing);
}

VOID CTritonSelection::OrderedBoundaries (TritonBoundary& first, TritonBoundary& last) const
{
	bool forward = m_srContent->Boundaries().Compare(m_anchorBoundary, m_focusBoundary) <= 0;
	first = forward ? m_anchorBoundary : m_focusBoundary;
	last = forward ? m_focusBoundary : m_anchorBoundary;
}

sysint CTritonSelection::AtomicCaret (bool& after) const
{
	return m_srContent->AtomicNeighbor(m_focusBoundary, m_fTrailing, after);
}

bool CTritonSelection::ContainsPoint (const TritonBoundary& point, bool trailing) const
{
	TritonBoundary first;
	TritonBoundary last;
	OrderedBoundaries(first, last);
	const CTritonBoundaryIndex& boundaries = m_srContent->Boundaries();
	LONG start = boundaries.Compare(point, first);
	LONG end = boundaries.Compare(point, last);
	return (start > 0 || (start == 0 && !trailing)) && (end < 0 || (end == 0 && trailing));
}

CTritonTextContent* CTritonSelection::Content () const
{
	return m_srContent;
}

sysint CTritonSelection::EditingElement () const
{
	return m_srContent->BoundaryElement(m_focusBoundary);
}

HRESULT CTritonSelection::CopyText ()
{
	HRESULT hr;
	TStackRef<CTritonSelection> self(this);
	TStackRef<IDataObject> data;
	CTritonDocument* document = m_srContent->Document();
	CheckIf((!m_hwnd && (!document || !document->HasSelectionHost())) || (!HasRange() && !HasControls()), OLECMDERR_E_DISABLED);
	Check(GetSelectionData(&data));
	hr = SetTritonClipboard(data);

Cleanup:
	return hr;
}

HRESULT CTritonSelection::GetSelectionData (IDataObject** data)
{
	HRESULT hr;
	if(HasControls())
	{
		CTritonDocument* document = m_srContent->Document();
		CheckIf(!document, OLE_E_NOCONNECTION);
		hr = document->GetControlData(data);
	}
	else
	{
		TritonBoundaryRange range;
		OrderedBoundaries(range.first, range.last);
		hr = CreateTritonSelectionData(*m_srContent, min(m_anchor, m_focus), max(m_anchor, m_focus), data, range);
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonSelection::createRange (IDispatch** ppRange)
{
	HRESULT hr;
	TStackRef<CTritonTextRange> range;
	CheckIf(!ppRange, E_POINTER);
	*ppRange = NULL;
	if(HasControls())
	{
		hr = CreateControlRange(ppRange, true);
		goto Cleanup;
	}
	range.Attach(__new CTritonTextRange(this, min(m_anchor, m_focus), max(m_anchor, m_focus)));
	CheckAlloc(range);
	OrderedBoundaries(range->m_first, range->m_last);
	*ppRange = range.Detach();
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonSelection::empty ()
{
	SetCaretBoundary(m_focusBoundary, m_focus, m_fTrailing, false);
	return S_OK;
}

IFACEMETHODIMP CTritonSelection::clear ()
{
	if(HasControls())
	{
		CTritonDocument* document = m_srContent->Document();
		return document ? document->DeleteSelectedControls() : OLE_E_NOCONNECTION;
	}
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonSelection::get_type (BSTR* pbstrType)
{
	if(!pbstrType)
	{
		return E_POINTER;
	}
	if(HasControls())
	{
		*pbstrType = SysAllocStringLen(SLP(L"Control"));
	}
	else
	{
		*pbstrType = HasRange() ? SysAllocStringLen(SLP(L"Text")) : SysAllocStringLen(SLP(L"None"));
	}
	return *pbstrType ? S_OK : E_OUTOFMEMORY;
}

IFACEMETHODIMP CTritonSelection::GetTypeInfoCount (UINT* count)
{
	return TritonTypeInfoCount(count);
}

IFACEMETHODIMP CTritonSelection::GetTypeInfo (UINT index, LCID, ITypeInfo** result)
{
	return TritonTypeInfo(__uuidof(IHTMLSelectionObject), index, result);
}

IFACEMETHODIMP CTritonSelection::GetIDsOfNames (REFIID iid, LPOLESTR* names, UINT count, LCID, DISPID* ids)
{
	return TritonDispatchNames(__uuidof(IHTMLSelectionObject), iid, names, count, ids);
}

IFACEMETHODIMP CTritonSelection::Invoke (DISPID member, REFIID iid, LCID, WORD flags, DISPPARAMS* arguments,
	VARIANT* result, EXCEPINFO* exception, UINT* argumentError)
{
	return TritonDispatchInvoke(static_cast<IHTMLSelectionObject*>(this), member, iid, flags,
		arguments, result, exception, argumentError);
}
