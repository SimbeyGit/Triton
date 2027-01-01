#include <windows.h>
#include <math.h>
#include <oleauto.h>
#include <shlwapi.h>
#include <mshtmdid.h>
#include <mshtmhst.h>
#include <mshtmcid.h>
#include "Library\Core\CoreDefs.h"
#include "Library\Core\MemoryStream.h"
#include "Library\Util\TextHelpers.h"
#include "Library\Util\Formatting.h"
#include "Gumbo/gumbo.h"
#include "Gumbo/parser.h"
#include "TritonDocument.h"
#include "TritonAccessibility.h"
#include "TritonAutomation.h"
#include "TritonInput.h"
#include "TritonInlineSpelling.h"
#include "TritonControl.h"
#include "Library\Core\ISeekableStream.h"

static const WCHAR c_wzBlankUrl[] = L"about:blank";
static const DWORD c_dwParserAllocationFailed = 0xE0000001;
static const SIZE_T c_cbParserBudget = 64 * 1024 * 1024;
static const UINT c_nMaxOpenElements = 256;
struct TritonParserHeap
{
	HANDLE hHeap;
	SIZE_T cbLive;
	TritonNodeGuard* guard;
	TritonNodeMetrics* metrics;
	CTritonDomArena* nativeArena;
};

// Include temporary parser storage in the same admission check as the
// persistent DOM copy while both heaps are live.
static bool PermitParserCopy (void* context, SIZE_T bytes)
{
	TritonParserHeap* heap = static_cast<TritonParserHeap*>(context);
	return heap->guard->permit(heap->guard->context, heap->cbLive + bytes);
}

enum { PARSER_BLOCK_HEADER = sizeof(TritonDomHeader) };
C_ASSERT(PARSER_BLOCK_HEADER == MEMORY_ALLOCATION_ALIGNMENT);

static void* AllocateParserMemory (void* pContext, size_t cb)
{
	TritonParserHeap* pHeap = static_cast<TritonParserHeap*>(pContext);
	SIZE_T* pcbBlock = NULL;
	if(cb <= c_cbParserBudget - PARSER_BLOCK_HEADER && PARSER_BLOCK_HEADER + cb <= c_cbParserBudget - pHeap->cbLive &&
		(!pHeap->guard || PermitParserCopy(pHeap, PARSER_BLOCK_HEADER + cb)) &&
		(!pHeap->nativeArena || pHeap->nativeArena->FitsProjection(pHeap->cbLive + PARSER_BLOCK_HEADER + cb)))
	{
		pcbBlock = static_cast<SIZE_T*>(HeapAlloc(pHeap->hHeap, 0, PARSER_BLOCK_HEADER + cb));
	}
	if(!pcbBlock)
	{
		RaiseException(c_dwParserAllocationFailed, EXCEPTION_NONCONTINUABLE, 0, NULL);
	}
	*pcbBlock = PARSER_BLOCK_HEADER + cb;
	reinterpret_cast<TritonDomHeader*>(pcbBlock)->serial = 0;
	pHeap->cbLive += *pcbBlock;
	if(pHeap->metrics)
	{
		pHeap->metrics->parserPeak = max(pHeap->metrics->parserPeak, pHeap->cbLive);
		pHeap->metrics->parserVolume += *pcbBlock;
	}
	return reinterpret_cast<PBYTE>(pcbBlock) + PARSER_BLOCK_HEADER;
}

static void FreeParserMemory (void* pContext, void* pMemory)
{
	if(pMemory)
	{
		TritonParserHeap* pHeap = static_cast<TritonParserHeap*>(pContext);
		SIZE_T* pcbBlock = reinterpret_cast<SIZE_T*>(static_cast<PBYTE>(pMemory) - PARSER_BLOCK_HEADER);
		pHeap->cbLive -= *pcbBlock;
		HeapFree(pHeap->hHeap, 0, pcbBlock);
	}
}

static HRESULT ParseHtml (TritonParserHeap* pHeap, PCSTR pcszUtf8, INT cchUtf8, bool fLegacyInput, GumboOutput** ppTree,
	GumboTag context = GUMBO_TAG_LAST, GumboNamespaceEnum nameSpace = GUMBO_NAMESPACE_HTML)
{
	HRESULT hr = S_OK;
	GumboOptions options = kGumboDefaultOptions;
	options.allocator = AllocateParserMemory;
	options.deallocator = FreeParserMemory;
	options.userdata = pHeap;
	options.max_errors = 0;
	options.fragment_context = context;
	options.fragment_namespace = nameSpace;

	// Gumbo assumes allocation succeeds. Recover only this allocator's signal and discard the whole heap.
	__try
	{
		*ppTree = gumbo_parse_bounded(&options, pcszUtf8, cchUtf8, c_nMaxOpenElements, fLegacyInput);
		if(!*ppTree)
		{
			hr = HRESULT_FROM_WIN32(ERROR_STACK_OVERFLOW);
		}
	}
	__except(c_dwParserAllocationFailed == GetExceptionCode() ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH)
	{
		hr = E_OUTOFMEMORY;
	}
	return hr;
}

static HRESULT CopyBstr (BSTR bstrValue, BSTR* pbstrCopy)
{
	if(!pbstrCopy)
	{
		return E_POINTER;
	}
	*pbstrCopy = SysAllocStringLen(bstrValue, SysStringLen(bstrValue));
	return *pbstrCopy ? S_OK : E_OUTOFMEMORY;
}

CTritonDocument::CTritonDocument () :
	m_rangeEditSelection(NULL),
	m_editRevision(0),
	m_nextEditRevision(0),
	m_savedEditRevision(0),
	m_nextEditNode(0),
	m_nextBoundaryId(0),
	m_lastKeyboardEdit(0),
	m_lastKeyboardTick(0),
	m_lastKeyboardCaret(),
	m_fContinueTyping(false),
	m_undoUnitDepth(0),
	m_fUndoUnitRecorded(false),
	m_pControl(NULL),
	m_script(NULL),
	m_scriptRevocation(0),
	m_cookieLoad(0),
	m_cookieChecking(false),
	m_scriptStatus(),
	m_scriptStartup(),
#ifdef TRITON_TRACE_SCRIPT_COLLECTION
	m_scriptCollection(),
#endif
	m_dwThread(GetCurrentThreadId()),
	m_nRevision(0),
	m_fDirty(false),
	m_fDesignMode(false),
	m_fPositioning(false),
	m_fQuirksMode(false),
	m_fLegacyInput(false),
	m_fEditing(false),
	m_fSpellReview(false),
	m_findDialog(NULL),
	m_findOptions(0),
	m_viewWidth(-1.0f),
	m_viewHeight(-1.0f),
	m_pointerState(),
	m_fragment(NULL),
	m_markupPointers(NULL),
	m_documentEvents(this, __uuidof(HTMLDocumentEvents2)),
	m_elementListeners(NULL),
	m_retiringListeners(false),
	m_scrollListeners(0),
	m_fieldSelectionPending(false),
	m_fieldSelectionRounds(0),
	m_watchedFragments(0),
	m_geometryCursor(0),
	m_geometryRounds(0),
	m_boundsWatches(0),
	m_layoutPending(false),
	m_boundsPending(false),
	m_domGeneration(0),
	m_focusRevision(0),
	m_nextDialogLayer(TritonDialogFirstModal - 1),
	m_dialogRevision(0),
	m_dialogDispatch(0),
	m_dialogPointerDown(0),
	m_allowedDialogGroups(1),
	m_nextActivationAddsDialogGroup(true),
	m_dialogHistoryActivation(false),
	m_togglePosted(false)
{
	ZeroMemory(&m_typing, sizeof(m_typing));
}

CTritonDocument::~CTritonDocument ()
{
	Assert(!m_script);
	Assert(!m_elementListeners);
	Assert(!m_geometryWatches.Length() && !m_watchedFragments);
	SafeDelete(m_fragment);
	ClearDialogs();
	CancelSpellingAddition();
	ClearEditStates(m_undo);
	ClearEditStates(m_redo);
	if(m_srDomOwner && m_srDomOwner->document == this)
	{
		m_srDomOwner->document = NULL;
	}
	if(m_srTextContent && m_srTextContent->Document() == this)
	{
		m_srTextContent->SetDocument(NULL);
	}
	if(m_srSelection)
	{
		m_srSelection->SetWindow(NULL);
	}
	if(m_srWindow)
	{
		m_srWindow->DetachDocument(this);
	}
}

VOID CTritonDocument::SetControl (CTritonControl* pControl)
{
	if(m_pControl != pControl)
	{
		EndInteractiveSession();
		CancelSpellingAddition();
		CloseFind(true);
	}
	m_pControl = pControl;
	if(m_srTextContent && m_srTextContent->Forms())
	{
		m_srTextContent->Forms()->SetSite(pControl);
	}
	if(m_srSelection)
	{
		m_srSelection->SetWindow(pControl ? pControl->m_hwnd : NULL);
	}
	if(!pControl)
	{
		ResetDomInteraction();
		m_srWriteBuffer.Release();
		m_documentEvents.DisconnectAll();
	}
}

VOID CTritonDocument::ApplyContent (CTritonDocument* pDocument)
{
	EndInteractiveSession();
	ResetDomInteraction();
	CancelSpellingAddition();
	CloseFind(true);
	ClearMarkupPointers();
	m_undoUnitDepth = 0;
	m_fUndoUnitRecorded = false;
	ClearEditStates(m_undo);
	ClearEditStates(m_redo);
	m_editRevision = 0;
	m_nextEditRevision = 0;
	m_nextEditNode = pDocument->m_nextEditNode;
	m_nextBoundaryId = pDocument->m_nextBoundaryId;
	m_typing.mask = 0;
	m_lastKeyboardEdit = 0;
	TStackRef<IMoniker> srPrevious;
	srPrevious.Attach(m_srMoniker.Detach());
	m_srMoniker.Attach(pDocument->m_srMoniker.Detach());
	m_bstrSource.Attach(pDocument->m_bstrSource.Detach());
	m_authoredRoot.Clear();
	m_bstrUrl.Attach(pDocument->m_bstrUrl.Detach());
	m_bstrBaseUrl.Attach(pDocument->m_bstrBaseUrl.Detach());
	m_bstrFallbackBase.Attach(pDocument->m_bstrFallbackBase.Detach());
	m_fLegacyInput = pDocument->m_fLegacyInput;
	m_viewWidth = pDocument->m_viewWidth;
	m_viewHeight = pDocument->m_viewHeight;
	m_pointerState.hovered = 0;
	m_pointerState.active = 0;
	m_bstrTitle.Attach(pDocument->m_bstrTitle.Detach());
	m_srBody.Attach(pDocument->m_srBody.Detach());
	if(m_srTextContent)
	{
		m_srTextContent->SetDocument(NULL);
		if(m_srTextContent->Forms())
		{
			m_srTextContent->Forms()->SetSite(NULL);
		}
	}
	m_srTextContent.Attach(pDocument->m_srTextContent.Detach());
	m_srTextContent->SetDocument(this);
	if(m_srDomOwner)
	{
		m_srDomOwner->document = NULL;
	}
	m_srDomOwner.Attach(pDocument->m_srDomOwner.Detach());
	m_srDomOwner->document = this;
	if(m_srTextContent && m_srTextContent->Forms())
	{
		m_srTextContent->Forms()->SetSite(m_pControl);
	}
	if(m_srSelection)
	{
		m_srSelection->SetWindow(NULL);
	}
	m_srSelection.Attach(pDocument->m_srSelection.Detach());
	m_srSelection->SetWindow(m_pControl ? m_pControl->m_hwnd : NULL);
	m_fQuirksMode = pDocument->m_fQuirksMode;
	SetDirty(false);
}

VOID CTritonDocument::SetMoniker (IMoniker* pMoniker)
{
	m_srMoniker.Set(pMoniker);
}

bool CTritonDocument::IsDesignMode () const
{
	return m_fDesignMode;
}

ULONG CTritonDocument::Revision () const
{
	return m_nRevision;
}

VOID CTritonDocument::SetLocation (BSTR bstrUrl)
{
	m_bstrUrl.Attach(bstrUrl);
}

VOID CTritonDocument::SetDirty (bool fDirty)
{
	CancelSpellingAddition();
	m_nRevision++;
	m_fDirty = fDirty;
	if(!fDirty)
	{
		m_savedEditRevision = m_editRevision;
		m_lastKeyboardEdit = 0;
	}
}

HRESULT CTritonDocument::Create (BSTR bstrSource, BSTR bstrUrl, bool fLegacyInput, CTritonDocument** ppDocument,
	const TritonSerializationPrefix& prefix, CTritonResources* pResources, BSTR fallbackBase, FLOAT width, FLOAT height, bool designMode)
{
	HRESULT hr;
	TStackRef<CTritonDocument> srDocument;
	TStackRef<CTritonDomArena> arena;
	TritonParserHeap heap = {0};
	GumboOutput* pTree = NULL;
	PSTR pszUtf8 = NULL;
	INT cchUtf8 = 0;
	UINT cchSource = SysStringLen(bstrSource);

	srDocument.Attach(__new CTritonDocument);
	CheckAlloc(srDocument);
	srDocument->m_srDomOwner.Attach(__new CTritonDomOwner(srDocument));
	CheckAlloc(srDocument->m_srDomOwner);
	CheckIf(!srDocument->m_srDomOwner->generation, HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW));
	Check(CopyBstr(bstrSource, &srDocument->m_bstrSource));
	Check(CopyBstr(bstrUrl, &srDocument->m_bstrUrl));
	if(fallbackBase)
	{
		Check(CopyBstr(fallbackBase, &srDocument->m_bstrFallbackBase));
	}
	srDocument->m_fLegacyInput = fLegacyInput;
	srDocument->m_fDesignMode = designMode;
	srDocument->m_viewWidth = width;
	srDocument->m_viewHeight = height;
	heap.hHeap = HeapCreate(0, 0, 0);
	CheckIfGetLastError(!heap.hHeap);
	if(cchSource)
	{
		cchUtf8 = WideCharToMultiByte(CP_UTF8, 0, bstrSource, cchSource, NULL, 0, NULL, NULL);
		CheckIfGetLastError(!cchUtf8);
		CheckIf(cchUtf8 > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		pszUtf8 = static_cast<PSTR>(HeapAlloc(heap.hHeap, 0, cchUtf8));
		CheckAlloc(pszUtf8);
		CheckIfGetLastError(!WideCharToMultiByte(CP_UTF8, 0, bstrSource, cchSource, pszUtf8, cchUtf8, NULL, NULL));
	}
	Check(ParseHtml(&heap, pszUtf8 ? pszUtf8 : "", cchUtf8, fLegacyInput, &pTree));
	arena.Attach(__new CTritonDomArena(heap.hHeap, heap.cbLive + cchUtf8, srDocument->m_srDomOwner));
	CheckAlloc(arena);
	arena->serialization = prefix;
	heap.hHeap = NULL;
	Check(srDocument->ReadMetadata(pTree, pResources, fallbackBase, arena, true));
	for(sysint i = 0; i < srDocument->m_srTextContent->ElementCount(); i++)
	{
		srDocument->m_srTextContent->SetEditId(i, ++srDocument->m_nextEditNode);
	}
	Check(srDocument->m_srTextContent->Boundaries().Assign(srDocument->m_nextBoundaryId, NULL, NULL, NULL, NULL, NULL, 0, -1));
	srDocument->m_srTextContent->SetDocument(srDocument);
	srDocument->m_srSelection->SetRange(0, 0, false);
	*ppDocument = srDocument.Detach();

Cleanup:
	if(heap.hHeap)
	{
		HeapDestroy(heap.hHeap);
	}
	return hr;
}

bool CTritonDocument::NeedsViewport (FLOAT width, FLOAT height) const
{
	return !m_fEditing && (m_srTextContent->NeedsButtonLabelProjection(m_fDesignMode) ||
		(m_srTextContent->HasViewportQueries() && (m_viewWidth != width || m_viewHeight != height)) ||
		((m_srTextContent->HasDisclosures() || m_srTextContent->HasImageNotices()) &&
			m_srTextContent->PointerState().focused != m_pointerState.focused) ||
		((m_srTextContent->HasPointerRules() || m_srTextContent->HasWindowlessForms()) && !(m_srTextContent->PointerState() == m_pointerState)));
}

HRESULT CTritonDocument::UpdateViewport (FLOAT width, FLOAT height, const ULONG_PTR* current, ULONG_PTR generation,
	const TritonDisclosureStates* disclosure, const TritonDialogView* dialogs)
{
	HRESULT hr;
	TStackRef<CTritonDocument> next;
	TStackRef<CTritonTextContent> content(m_srTextContent);
	TStackRef<CTritonDomArena> arena(content->DomArena());
	GumboOutput* tree = content->DomTree();
	ULONG revision = m_nRevision;
	TritonPointerState state = m_pointerState;
	const bool designMode = m_fDesignMode;
	TritonCssPointerTargets targets = content->ResolvePointerTargets(state);
	CheckIfIgnore(m_fEditing, S_FALSE);
	next.Attach(__new CTritonDocument);
	CheckAlloc(next);
	next->m_viewWidth = width;
	next->m_viewHeight = height;
	next->m_fDesignMode = designMode;
	Check(CopyBstr(m_bstrUrl, &next->m_bstrUrl));
	Check(next->ReadMetadata(tree, content->Resources(), m_bstrFallbackBase, arena, false, false, &targets,
		disclosure ? disclosure : &m_disclosureView, content, dialogs ? dialogs : &m_dialogView));
	CheckIfIgnore(*current != generation || revision != m_nRevision || m_srTextContent != static_cast<CTritonTextContent*>(content) ||
		tree != content->DomTree() || !(state == m_pointerState) || designMode != m_fDesignMode, E_ABORT);
	CheckIfIgnore((dialogs || disclosure) && !AllowScriptDefault(), E_ABORT);
	next->m_srTextContent->SetPointerState(state);
	CancelSpellingAddition();
	m_srTextContent->ReplacePresentation(*next->m_srTextContent);
	m_srSelection->RefreshProjection();
	// A field scan owns value-relative offsets. Hover and focus styling can rebuild presentation while its menu is open.
	if(m_pControl && m_pControl->m_inlineSpelling &&
		(SpellableFormField() < 0 || !m_pControl->m_inlineSpelling->IsCurrent(*this, generation)))
	{
		m_pControl->ResetInlineSpelling();
	}
	if(m_fSpellReview)
	{
		// Media queries can change which text is visible to a pending review.
		m_nRevision++;
	}
#ifdef _DEBUG
	ValidateMarkupPointers();
#endif
	m_viewWidth = width;
	m_viewHeight = height;

Cleanup:
	return hr;
}
static HRESULT BuildEditFragment (BSTR text, bool fHtml, const TritonStyledElement& context, CMemoryStream& fragment,
	CTritonDocument* transfer)
{
	HRESULT hr = S_OK;
	TritonParserHeap heap = {0};
	CMemoryStream utf8;
	PBYTE bytes;
	ULONG written;
	GumboOutput* tree = NULL;
	UINT length = SysStringLen(text);
	GumboTag tag = static_cast<GumboTag>(context.tag);
	bool html = GUMBO_NAMESPACE_HTML == context.nameSpace;
	bool raw = html && IsTritonRawTextTag(tag);
	CheckIf(length > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	if(!length)
	{
		goto Cleanup;
	}
	if(!fHtml && !raw)
	{
		bool breaks = html && GUMBO_TAG_TITLE != tag && !TritonTagStripsInitialLf(tag) &&
			CssPre != context.style.whiteSpace && CssPreWrap != context.style.whiteSpace;
		hr = AppendTritonTextMarkup(fragment, text, breaks);
		goto Cleanup;
	}
	INT count = WideCharToMultiByte(CP_UTF8, 0, text, length, NULL, 0, NULL, NULL);
	CheckIfGetLastError(!count);
	CheckIf(count > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	Check(utf8.WriteAdvance(&bytes, count + 1));
	CheckIfGetLastError(!WideCharToMultiByte(CP_UTF8, 0, text, length, reinterpret_cast<PSTR>(bytes), count, NULL, NULL));
	bytes[count] = 0;
	if(raw)
	{
		// A fragment must not terminate the raw-text element that owns it.
		CheckIf(StrStrA(reinterpret_cast<PCSTR>(bytes), "</") || memchr(bytes, 0, count), E_INVALIDARG);
		hr = fragment.Write(bytes, count, &written);
		goto Cleanup;
	}
	heap.hHeap = HeapCreate(0, 0, 0);
	CheckIfGetLastError(!heap.hHeap);
	Check(ParseHtml(&heap, reinterpret_cast<PCSTR>(bytes), count, true, &tree, tag,
		static_cast<GumboNamespaceEnum>(context.nameSpace)));
	hr = SerializeTritonFragment(tree->root, fragment, transfer->GetTextContent()->DomArena()->serialization, transfer);

Cleanup:
	if(heap.hHeap)
	{
		HeapDestroy(heap.hHeap);
	}
	return hr;
}

HRESULT ParseTritonDomChildren (CTritonDomArena* arena, BSTR text, bool html, const GumboNode* context,
	TArray<GumboNode*>& children, bool native)
{
	HRESULT hr = S_OK;
	CMemoryStream markup;
	TritonParserHeap heap = {0};
	TritonNodeGuard copy = {&heap, PermitParserCopy};
	SIZE_T reserved = 0;
	GumboOutput* tree;
	UINT length = SysStringLen(text);
	CheckIfIgnore(context && !length, S_OK);
	CheckIf(length > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	GumboTag tag = context ? context->v.element.tag : GUMBO_TAG_LAST;
	GumboNamespaceEnum nameSpace = context ? context->v.element.tag_namespace : GUMBO_NAMESPACE_HTML;
	bool raw = GUMBO_NAMESPACE_HTML == nameSpace && IsTritonRawTextTag(tag);
	if(!length)
	{
		ULONG written;
		Check(markup.Write(SLP("<!doctype html>"), &written));
	}
	else if(!html && !raw)
	{
		Check(AppendTritonTextMarkup(markup, text, GUMBO_NAMESPACE_HTML == nameSpace && GUMBO_TAG_TITLE != tag &&
			!TritonTagStripsInitialLf(tag)));
	}
	else
	{
		PBYTE utf8;
		INT size = WideCharToMultiByte(CP_UTF8, 0, text, length, NULL, 0, NULL, NULL);
		CheckIfGetLastError(!size);
		CheckIf(size > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		Check(markup.WriteAdvance(&utf8, size + 1));
		CheckIfGetLastError(!WideCharToMultiByte(CP_UTF8, 0, text, length, reinterpret_cast<PSTR>(utf8), size, NULL, NULL));
		utf8[size] = 0;
		CheckIf(raw && (StrStrA(reinterpret_cast<PCSTR>(utf8), "</") || memchr(utf8, 0, size)), E_INVALIDARG);
		Check(markup.PopWritePtr(1, NULL));
	}
	CheckIf(markup.DataRemaining() > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	heap.hHeap = HeapCreate(0, 0, 0);
	CheckIfGetLastError(!heap.hHeap);
	if(arena->owner && arena->owner->guard)
	{
		heap.guard = arena->owner->guard;
		heap.metrics = &arena->owner->metrics;
		arena->owner->guard = &copy;
	}
	else if(native)
	{
		heap.nativeArena = arena->owner->document->GetTextContent()->DomArena();
	}
	Check(ParseHtml(&heap, reinterpret_cast<PCSTR>(markup.GetReadPtr()), markup.DataRemaining(), true, &tree, tag, nameSpace));
	if(heap.nativeArena)
	{
		CheckIf(!heap.nativeArena->FitsProjection(heap.cbLive), E_OUTOFMEMORY);
		reserved = heap.cbLive;
		arena->owner->detachedBytes += reserved;
	}
	const GumboVector& source = context ? tree->root->v.element.children : tree->document->v.document.children;
	for(UINT i = 0; i < source.length; i++)
	{
		GumboNode* node;
		Check(ImportTritonDomNode(arena, static_cast<const GumboNode*>(source.data[i]), &node));
		Check(children.Append(node));
	}

Cleanup:
	if(reserved)
	{
		arena->owner->detachedBytes -= reserved;
	}
	if(heap.guard)
	{
		arena->owner->guard = heap.guard;
	}
	if(heap.hHeap)
	{
		HeapDestroy(heap.hHeap);
	}
	return hr;
}

static HRESULT AppendEditBridge (const CTritonTextContent& content, sysint first, sysint last, CMemoryStream& markup,
	TMap<sysint, ULONG>& relocated)
{
	HRESULT hr = S_OK;
	TArray<sysint> reopen;
	ULONG written;
	const BYTE* bytes = content.Markup().GetReadPtr();
	sysint common = first;
	while(last < common || last >= content.GetElement(common).iAfter)
	{
		common = content.GetElement(common).iParent;
	}
	for(sysint i = first; i != common; i = content.GetElement(i).iParent)
	{
		const TritonStyledElement& node = content.GetElement(i);
		Check(markup.Write(bytes + node.cbInnerEnd, node.cbMarkupEnd - node.cbInnerEnd, &written));
	}
	for(sysint i = last; i != common; i = content.GetElement(i).iParent)
	{
		Check(reopen.Append(i));
	}
	for(sysint i = reopen.Length(); i > 0; i--)
	{
		sysint element = reopen[i - 1];
		const TritonStyledElement& node = content.GetElement(element);
		Check(relocated.Add(element, markup.DataRemaining()));
		Check(markup.Write(bytes + node.cbMarkupStart, node.cbInnerStart - node.cbMarkupStart, &written));
	}

Cleanup:
	return hr;
}

static HRESULT MatchEditElements (const CTritonTextContent& before, const CTritonTextContent& after,
	ULONG first, ULONG last, ULONG suffix, const TMap<sysint, ULONG>& relocated, TArray<sysint>& mapping)
{
	HRESULT hr;
	TMap<ULONG, sysint> positions;
	Check(mapping.Resize(before.ElementCount()));
	for(sysint i = 0; i < after.ElementCount(); i++)
	{
		ULONG position = after.GetElement(i).sourceStart;
		if(UINT_MAX != position)
		{
			// The adoption agency can clone an explicitly opened formatting element.
			// Keep the first node at the authored tag position.
			sysint duplicate;
			if(FAILED(positions.Find(position, &duplicate)))
			{
				Check(positions.Add(position, i));
			}
		}
	}
	for(sysint i = 0; i < before.ElementCount(); i++)
	{
		const TritonStyledElement& node = before.GetElement(i);
		ULONG position;
		mapping[i] = -1;
		if(FAILED(relocated.Find(i, &position)))
		{
			position = node.cbMarkupStart;
			if(position >= first && position < last)
			{
				continue;
			}
			if(position >= last)
			{
				position = suffix + position - last;
			}
		}
		sysint index;
		if(S_OK == positions.Find(position, &index) && after.GetElement(index).tag == node.tag &&
			after.GetElement(index).nameSpace == node.nameSpace)
		{
			mapping[i] = index;
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonDocument::ReplaceBoundaryRange (const TritonBoundaryRange& range, UINT start, UINT end, BSTR text, bool html,
	TritonBoundaryRange& result)
{
	HRESULT hr;
	CStackBSTR styled;
	TritonBoundaryRange target = range;
	TritonBoundary caret = m_srSelection->FocusBoundary();
	CTritonTextContent& content = *m_srTextContent;
	const CTritonBoundaryIndex& index = content.Boundaries();
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!index.IsValid(range.first) || !index.IsValid(range.last) || index.Compare(range.first, range.last) > 0, E_INVALIDARG);
	if(!html && TypingClearPending() && !index.Compare(range.first, caret))
	{
		Check(InsertClearedText(range, text, result));
		if(S_OK == hr)
		{
			UpdateTypingPosition(caret, result.last);
			goto Cleanup;
		}
	}
	else if(!html && SysStringLen(text) && TypingStyleActive() && !index.Compare(range.first, caret))
	{
		Check(ApplyTypingStyle(text, &styled));
		text = styled;
		html = true;
	}
	if(SysStringLen(text) && PrepareEditLine(target, false))
	{
		start = content.TextAtBoundary(target.first);
		end = content.TextAtBoundary(target.last);
	}
	result = target;
	Check(ReplaceDomRange(target, text, html, result));
	if(S_FALSE == hr)
	{
		ULONG first;
		ULONG last;
		CheckIf(!content.MarkupAtBoundary(target.first, first) || !content.MarkupAtBoundary(target.last, last) || last < first,
			E_INVALIDARG);
		sysint firstScope = content.BoundaryElement(target.first);
		sysint lastScope = content.BoundaryElement(target.last);
		Check(EditMarkup(first, last, firstScope, lastScope, text, html, start, end, NULL, &result));
	}
	if(styled)
	{
		UpdateTypingPosition(caret, result.last);
	}

Cleanup:
	return hr;
}

static TritonBoundaryChange BoundaryDifference (const CMemoryStream& previous, const CMemoryStream& next,
	ULONG first = ULONG_MAX, ULONG last = 0)
{
	return TritonFindBoundaryChange(previous.GetReadPtr(), previous.DataRemaining(), next.GetReadPtr(),
		next.DataRemaining(), first, last);
}

static bool SameMarkup (const CMemoryStream& left, const CMemoryStream& right)
{
	return left.DataRemaining() == right.DataRemaining() &&
		0 == memcmp(left.GetReadPtr(), right.GetReadPtr(), left.DataRemaining());
}

HRESULT CTritonDocument::PrepareBoundaries (CTritonDocument& next, const TArray<sysint>& mapping,
	const TritonBoundaryChange* changes, sysint count, sysint moved)
{
	next.m_nextBoundaryId = m_nextBoundaryId;
	return next.m_srTextContent->Boundaries().Assign(next.m_nextBoundaryId, &m_srTextContent->Boundaries(), &mapping, m_srTextContent->Markup().GetReadPtr(),
		next.m_srTextContent->Markup().GetReadPtr(), changes, count, moved);
}

HRESULT CTritonDocument::EditMarkup (ULONG first, ULONG last, sysint startElement, sysint endElement, BSTR text, bool fHtml,
	UINT& start, UINT& end, const TritonPeerMarkupEdit* peer, TritonBoundaryRange* inserted)
{
	HRESULT hr;
	TStackRef<CTritonDocument> self(this);
	TStackRef<CTritonControl> control(m_pControl);
	TStackRef<CTritonDocument> next;
	TStackRef<CTritonResources> resources(m_srTextContent->Resources());
	CMemoryStream fragment;
	CMemoryStream markup;
	CStackBSTR source;
	TArray<sysint> mapping;
	CTritonDomMoves moves;
	TMap<sysint, ULONG> relocated;
	TritonBoundaryChange change;
	ULONG written;
	bool editing = false;
	bool resumed = false;
	const CMemoryStream& previous = m_srTextContent->Markup();
	const BYTE* bytes = previous.GetReadPtr();
	const UINT oldStart = start;
	const UINT oldRangeEnd = end;
	Check(CheckDomEdit());
	CheckIf(first > last || last > previous.DataRemaining(), E_INVALIDARG);
	ULONG_PTR generation = control ? control->m_nDocumentLoad : 0;
	m_fEditing = true;
	editing = true;
	const TritonStyledElement& context = m_srTextContent->GetElement(startElement);
	Check(BuildEditFragment(text, fHtml, context, fragment, this));
	CheckIf((control && generation != control->m_nDocumentLoad) || m_pControl != control, E_ABORT);
	ULONG fragmentSize = fragment.DataRemaining();
	CheckIfIgnore(first == last && !fragmentSize, S_OK);
	// Build and parse the replacement separately so a failed edit leaves the live document intact.
	Check(markup.Write(bytes, first, &written));
	if(fragmentSize)
	{
		if(first == context.cbInnerStart && GUMBO_NAMESPACE_HTML == context.nameSpace &&
			TritonTagStripsInitialLf(context.tag) && '\n' == *fragment.GetReadPtr())
		{
			Check(markup.Write("\n", 1, &written));
		}
		Check(markup.Write(fragment.GetReadPtr(), fragmentSize, &written));
	}
	Check(AppendEditBridge(*m_srTextContent, startElement, endElement, markup, relocated));
	ULONG suffix = markup.DataRemaining();
	Check(markup.Write(bytes + last, previous.DataRemaining() - last, &written));
	ULONG size = markup.DataRemaining();
	CheckIf(size > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	Check(TritonUtf8ToBstr(reinterpret_cast<PCSTR>(markup.GetReadPtr()), size, &source));
	if(resources && control)
	{
		control->FinishViewport();
		CheckIf(generation != control->m_nDocumentLoad || m_pControl != control, E_ABORT);
		resources->Resume(&control->m_nDocumentLoad, generation);
		resumed = true;
	}
	ULONG revision = m_nRevision;
	Check(Create(source, m_bstrUrl, m_fLegacyInput, &next, m_srTextContent->DomArena()->serialization,
		resources, m_bstrFallbackBase, m_viewWidth, m_viewHeight, m_fDesignMode));
	CheckIf((control && generation != control->m_nDocumentLoad) || revision != m_nRevision || m_pControl != control, E_ABORT);
	Check(MatchEditElements(*m_srTextContent, *next->m_srTextContent, first, last, suffix, relocated, mapping));
	CheckIf(mapping[m_srTextContent->GetBodyIndex()] != next->m_srTextContent->GetBodyIndex(), E_INVALIDARG);
	Check(m_srTextContent->CopyLiveFormState(*next->m_srTextContent, mapping));
	const CMemoryStream& canonical = next->m_srTextContent->Markup();
	change.first = first;
	change.last = last;
	change.end = suffix;
	if(!SameMarkup(markup, canonical))
	{
		change = BoundaryDifference(previous, canonical, first, last);
	}
	Check(PrepareBoundaries(*next, mapping, &change, 1));
	if(inserted)
	{
		// Keep the endpoint from the staged DOM even when the insertion contributes
		// no projected characters, as with an image or a rule.
		const CTritonBoundaryIndex& boundaries = next->m_srTextContent->Boundaries();
		inserted->first = boundaries.AtMarkup(canonical.GetReadPtr(), change.first, false);
		inserted->last = boundaries.AtMarkup(canonical.GetReadPtr(), change.end, true);
	}
	Check(moves.Replace(*m_srTextContent, *next->m_srTextContent, mapping, first, last, suffix));
	if(peer)
	{
		// The detached side is fully prepared before applying the edit to its peer.
		Assert(NULL != static_cast<CTritonDocument*>(m_srMarkupOwner));
		CTritonTextContent& peerContent = *peer->document->m_srTextContent;
		UINT peerStart = peerContent.TextOffsetAtMarkup(peer->first);
		UINT peerEnd = peerContent.TextOffsetAtMarkup(peer->last);
		Check(peer->document->EditMarkup(peer->first, peer->last, peer->firstScope, peer->lastScope,
			peer->fragment, true, peerStart, peerEnd));
	}
	Check(RecordEdit(next, mapping));
	next->m_srTextContent->DomArena()->owner.Set(m_srDomOwner);
	PublishEdit(next, mapping, source.Detach(), oldStart, oldRangeEnd, &start, &end, false, &change,
		1, NULL, -1, -1, NULL, NULL, NULL, NULL, &moves);

Cleanup:
	if(resumed)
	{
		resources->Finish();
	}
	if(editing)
	{
		m_fEditing = false;
	}
	return hr;
}

VOID CTritonDocument::PublishEdit (CTritonDocument* next, const TArray<sysint>& mapping, BSTR source,
	UINT first, UINT last, UINT* start, UINT* end, bool structural, const TritonBoundaryChange* changes, sysint count,
	IHTMLElement* adopted, sysint adoptedIndex, sysint moved, const GumboNode* movedDom,
	const TArray<TritonTextRelocation>* text, const EditState* restored, const TMap<ULONG, TritonSplitContainer>* splitContainers,
	CTritonDomMoves* moves, bool live)
{
	CancelSpellingAddition();
	CTritonControl* control = m_pControl;
	PCWSTR oldText = m_srTextContent->GetText();
	PCWSTR newText = next->m_srTextContent->GetText();
	UINT oldLength = m_srTextContent->GetTextLength();
	UINT newLength = next->m_srTextContent->GetTextLength();
	// Bound the matching text by the edited range so repeated text cannot shift its anchors.
	UINT nextStart = 0;
	while(nextStart < first && nextStart < newLength && oldText[nextStart] == newText[nextStart])
	{
		nextStart++;
	}
	UINT oldEnd = oldLength;
	UINT nextEnd = newLength;
	while(oldEnd > max(nextStart, last) && nextEnd > nextStart && oldText[oldEnd - 1] == newText[nextEnd - 1])
	{
		oldEnd--;
		nextEnd--;
	}
	if(m_srTextContent->Forms())
	{
		m_srTextContent->Forms()->SetSite(NULL);
	}
	for(sysint i = 0; i < mapping.Length(); ++i)
	{
		if(mapping[i] >= 0)
		{
			const TritonStyledElement& previous = m_srTextContent->GetElement(i);
			const TritonStyledElement& projected = next->m_srTextContent->GetElement(mapping[i]);
			if(IsTritonDetails(previous.node) && IsTritonDetails(projected.node) &&
				previous.disclosureOpen != projected.disclosureOpen)
			{
				QueueDisclosureToggle(previous.editId, previous.disclosureOpen, projected.disclosureOpen);
			}
		}
	}
	if(m_srTextContent->DomTree() != next->m_srTextContent->DomTree())
	{
		m_disclosureView.Clear();
	}
	next->m_srBody.Release();
	CTritonBoundaryRelocation relocation(m_srTextContent->Boundaries(), next->m_srTextContent->Boundaries(), m_srTextContent->Markup().GetReadPtr(),
		next->m_srTextContent->Markup().GetReadPtr(), changes, count, moved, movedDom, structural, text, splitContainers);
	RebaseMarkupPointers(relocation, *next->m_srTextContent);
	m_srSelection->Relocate(relocation);
	m_srTextContent->CommitEdit(*next->m_srTextContent, mapping);
	CNativeElementListener* retired = UnlinkElementListeners(&mapping);
	if(moves)
	{
		moves->Commit(m_srTextContent);
	}
	m_nextBoundaryId = next->m_nextBoundaryId;
	if(adopted)
	{
		AdoptTritonMarkupElement(m_srTextContent, adoptedIndex, adopted);
	}
	m_srSelection->RefreshProjection();
	if(restored)
	{
		m_srSelection->RestoreBoundaries(restored->anchor, restored->focus, restored->trailing);
		m_srSelection->RestoreControls(restored->controls);
	}
	if(!structural && start)
	{
		*start = m_srTextContent->SnapTextOffset(nextStart, false);
		*end = m_srTextContent->SnapTextOffset(max(nextStart, nextEnd), true);
	}
	if(!live)
	{
		m_bstrSource.Attach(source);
	}
	m_bstrTitle.Attach(next->m_bstrTitle.Detach());
	m_bstrBaseUrl.Attach(next->m_bstrBaseUrl.Detach());
	m_fQuirksMode = next->m_fQuirksMode;
#ifdef _DEBUG
	bool sameMarkup = count == 1 && changes[0].first == changes[0].last && changes[0].first == changes[0].end;
	m_srTextContent->Boundaries().Validate(m_srTextContent->DomTree()->document, m_srTextContent->Markup().DataRemaining(),
		changes, structural && sameMarkup ? 0 : count);
	ValidateMarkupPointers();
	m_srSelection->ValidateEditPositions();
#endif
	if(m_srTextContent->Forms())
	{
		m_srTextContent->Forms()->SetSite(control);
	}
	for(sysint i = 0; i < m_srTextContent->FrameCount(); i++)
	{
		TritonInlineFrame& frame = m_srTextContent->Frame(i);
		if(frame.control)
		{
			frame.control->m_frameElement = frame.element;
		}
	}
	if(live)
	{
		++m_nRevision;
	}
	else
	{
		SetDirty(!restored || m_editRevision != m_savedEditRevision);
	}
	if(control)
	{
		control->m_renderer.InvalidateLayout();
		control->ResetEditCaret();
		control->NotifyAccessibility(TritonAccessibleText | TritonAccessibleSelection);
		control->InvalidatePresentation();
		control->CancelSelectionDrag();
		control->DetachInlineFrames(next);
	}
	ReleaseElementListeners(retired);
}

#include "TritonLiveProjection.inl"

HRESULT CTritonDocument::CheckDomEdit () const
{
	HRESULT hr = S_OK;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!m_srMarkupOwner && (!m_pControl || m_pControl->m_fChangingActivation ||
		static_cast<CTritonDocument*>(m_pControl->m_srDocument) != this), OLE_E_NOCONNECTION);
	CheckIf(!m_fDesignMode && !m_srMarkupOwner, E_ACCESSDENIED);
	CheckIf(m_fEditing || (m_pControl && (m_pControl->m_fUpdatingViewport || m_pControl->m_srViewportResources)), E_PENDING);

Cleanup:
	return hr;
}

CTritonDocument::DomEditSnapshot::DomEditSnapshot () : m_before(NULL), m_disclosure(NULL), m_opening(false)
{
}

CTritonDocument::DomEditSnapshot::~DomEditSnapshot ()
{
	SafeDelete(m_before);
}

HRESULT CTritonDocument::DomEditSnapshot::Capture (CTritonDocument* document)
{
	return document && document->NeedsUndoSnapshot() ? document->CaptureEditState(&m_before) : S_OK;
}

VOID CTritonDocument::DomEditSnapshot::SetDisclosureChange (const GumboInternalNode* node, bool opening)
{
	m_disclosure = node;
	m_opening = opening;
}

HRESULT CTritonDocument::ProjectDomEdit (UINT first, UINT last, DomEditSnapshot& snapshot, const GumboNode* moved,
	const TArray<TritonTextRelocation>* text, TritonDomEditResult* result, const TMap<ULONG, TritonSplitContainer>* splitContainers)
{
	HRESULT hr;
	TStackRef<CTritonDocument> self(this);
	TStackRef<CTritonControl> control(m_pControl);
	TStackRef<CTritonDocument> next;
	CStackBSTR source;
	TMap<ULONG_PTR, sysint> positions;
	TArray<sysint> mapping;
	TritonBoundaryChange change;
	TritonDisclosureStates incumbent;
	TritonDisclosureStates view;
	ULONG_PTR generation = control ? control->m_nDocumentLoad : 0;
	ULONG revision = m_nRevision;
	TStackRef<CTritonTextContent> original(m_srTextContent);
	CTritonAuthoredDisclosures authored(m_srTextContent->DomArena());
	const GumboInternalNode* changed = snapshot.m_disclosure;
	const GumboInternalNode* opening = snapshot.m_opening ? changed : NULL;
	PCSTR group = TritonDetailsGroup(opening);
	m_fEditing = true;
	next.Attach(__new CTritonDocument);
	CheckAlloc(next);
	next->m_viewWidth = m_viewWidth;
	next->m_viewHeight = m_viewHeight;
	next->m_fDesignMode = m_fDesignMode;
	Check(CopyBstr(m_bstrUrl, &next->m_bstrUrl));
	for(sysint i = 0; i < m_srTextContent->ElementCount(); ++i)
	{
		const TritonStyledElement& entry = m_srTextContent->GetElement(i);
		if(IsTritonDetails(entry.node))
		{
			Check(incumbent.Add(reinterpret_cast<ULONG_PTR>(entry.node), entry.disclosureOpen));
			bool value;
			PCSTR peer = group ? TritonDetailsGroup(entry.node) : NULL;
			if(entry.node != changed && !(peer && 0 == strcmp(group, peer)) &&
				S_OK == m_disclosureView.Find(reinterpret_cast<ULONG_PTR>(entry.node), &value))
			{
				Check(view.Add(reinterpret_cast<ULONG_PTR>(entry.node), value));
			}
		}
	}
	Check(authored.Stage(m_srTextContent->DomTree()->root, opening, changed, &incumbent));
	Check(next->ReadMetadata(m_srTextContent->DomTree(), m_srTextContent->Resources(), m_bstrFallbackBase,
		m_srTextContent->DomArena(), false, true, NULL, &view));
	CheckIf((control && generation != control->m_nDocumentLoad) || revision != m_nRevision || m_pControl != control ||
		original != static_cast<CTritonTextContent*>(m_srTextContent), E_ABORT);
	const CMemoryStream& markup = next->m_srTextContent->Markup();
	CheckIf(markup.DataRemaining() > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	Check(TritonUtf8ToBstr(reinterpret_cast<PCSTR>(markup.GetReadPtr()), markup.DataRemaining(), &source));
	Check(mapping.Resize(m_srTextContent->ElementCount()));
	for(sysint i = 0; i < next->m_srTextContent->ElementCount(); i++)
	{
		Check(positions.Add(reinterpret_cast<ULONG_PTR>(next->m_srTextContent->GetElement(i).node), i));
	}
	for(sysint i = 0; i < mapping.Length(); i++)
	{
		mapping[i] = -1;
		positions.Find(reinterpret_cast<ULONG_PTR>(m_srTextContent->GetElement(i).node), &mapping[i]);
	}
	Check(m_srTextContent->CopyLiveFormState(*next->m_srTextContent, mapping));
	change = BoundaryDifference(m_srTextContent->Markup(), markup);
	Check(PrepareBoundaries(*next, mapping, &change, 1));
	if(result)
	{
		const CTritonBoundaryIndex& positions = next->m_srTextContent->Boundaries();
		CheckIf(!positions.FromDom(result->first, result->range.first) || !positions.FromDom(result->last, result->range.last),
			E_UNEXPECTED);
	}
	Check(snapshot.moves.Split(m_srTextContent->DomArena()));
	Check(snapshot.moves.Prepare(next->m_srTextContent));
	Check(RecordEdit(next, mapping, &snapshot.m_before));
	for(sysint i = view.Length(); i > 0; --i)
	{
		ULONG_PTR node = view.GetKey(i - 1);
		sysint index;
		if(S_OK != positions.Find(node, &index))
		{
			view.Remove(node, NULL);
		}
	}
	authored.Commit();
	m_disclosureView.Swap(view);
	PublishEdit(next, mapping, source.Detach(), first, last, NULL, NULL, true, &change, 1, NULL, -1, -1, moved, text, NULL, splitContainers, &snapshot.moves);

Cleanup:
	m_fEditing = false;
	return hr;
}

VOID CTritonDocument::ClearEditStates (TArray<EditState*>& states)
{
	for(sysint i = 0; i < states.Length(); i++)
	{
		SafeDelete(states[i]);
	}
	states.Clear();
}

VOID CTritonDocument::TrimEditStates (TArray<EditState*>& states)
{
	SIZE_T bytes = 0;
	sysint keep = states.Length();
	while(keep > 0 && states.Length() - keep < 64)
	{
		const EditState& state = *states[keep - 1];
		SIZE_T size = state.arena->BytesUsed() + (state.nodes.Length() + state.identities.Length()) * sizeof(ULONG);
		if(keep < states.Length() && (bytes >= 24 * 1024 * 1024 || size > 24 * 1024 * 1024 - bytes))
		{
			break;
		}
		bytes += size;
		keep--;
	}
	for(sysint i = 0; i < keep; i++)
	{
		EditState* state;
		states.Remove(0, &state);
		SafeDelete(state);
	}
}

HRESULT CTritonDocument::CaptureEditState (EditState** state) const
{
	HRESULT hr;
	EditState* snapshot = __new EditState;
	CheckAlloc(snapshot);
	Check(CloneTritonDomTree(m_srTextContent->DomTree(), &snapshot->arena, &snapshot->tree));
	snapshot->arena->serialization = m_srTextContent->DomArena()->serialization;
	Check(m_srTextContent->Boundaries().SaveIdentities(snapshot->identities));
	Check(snapshot->nodes.Resize(m_srTextContent->ElementCount()));
	for(sysint i = 0; i < snapshot->nodes.Length(); i++)
	{
		snapshot->nodes[i] = m_srTextContent->GetElement(i).editId;
	}
	if(m_rangeEditSelection)
	{
		for(sysint i = 0; i < m_rangeEditSelection->controls.Length(); i++)
		{
			Check(snapshot->controls.Append(m_rangeEditSelection->controls[i]));
		}
		snapshot->anchor = m_rangeEditSelection->anchor;
		snapshot->focus = m_rangeEditSelection->focus;
		snapshot->trailing = m_rangeEditSelection->trailing;
	}
	else
	{
		for(sysint i = 0; i < m_srSelection->ControlCount(); i++)
		{
			sysint element = m_srSelection->SelectedControl(i);
			if(element >= 0)
			{
				Check(snapshot->controls.Append(m_srTextContent->GetElement(element).editId));
			}
		}
		snapshot->anchor = m_srSelection->AnchorBoundary();
		snapshot->focus = m_srSelection->FocusBoundary();
		snapshot->trailing = m_srSelection->IsTrailing();
	}
	snapshot->revision = m_editRevision;
	*state = snapshot;
	snapshot = NULL;

Cleanup:
	SafeDelete(snapshot);
	return hr;
}

bool CTritonDocument::NeedsUndoSnapshot () const
{
	return !m_srMarkupOwner && (!m_undoUnitDepth || !m_fUndoUnitRecorded) && (!m_fContinueTyping || !m_undo.Length());
}

HRESULT CTritonDocument::RecordEdit (CTritonDocument* next, const TArray<sysint>& mapping, EditState** prepared)
{
	HRESULT hr = S_OK;
	EditState* before = NULL;
	if(NeedsUndoSnapshot())
	{
		if(prepared)
		{
			CheckIf(!*prepared, E_UNEXPECTED);
			before = *prepared;
			*prepared = NULL;
		}
		else
		{
			Check(CaptureEditState(&before));
		}
		Check(m_undo.Append(before));
		before = NULL;
		TrimEditStates(m_undo);
		m_fUndoUnitRecorded = m_undoUnitDepth != 0;
	}
	m_fContinueTyping = false;
	m_lastKeyboardEdit = 0;
	ClearEditStates(m_redo);
	CTritonTextContent& content = *next->m_srTextContent;
	for(sysint i = 0; i < content.ElementCount(); i++)
	{
		content.SetEditId(i, 0);
	}
	for(sysint i = 0; i < mapping.Length(); i++)
	{
		if(mapping[i] >= 0)
		{
			content.SetEditId(mapping[i], m_srTextContent->GetElement(i).editId);
		}
	}
	for(sysint i = 0; i < content.ElementCount(); i++)
	{
		if(!content.GetElement(i).editId)
		{
			content.SetEditId(i, ++m_nextEditNode);
		}
	}
	m_editRevision = ++m_nextEditRevision;

Cleanup:
	SafeDelete(before);
	return hr;
}

HRESULT CTritonDocument::StageCommandSource (BSTR source, CTritonDocument** next)
{
	HRESULT hr;
	TStackRef<CTritonControl> control(m_pControl);
	TStackRef<CTritonResources> resources(m_srTextContent->Resources());
	TStackRef<CTritonDocument> candidate;
	ULONG_PTR generation = control ? control->m_nDocumentLoad : 0;
	ULONG revision = m_nRevision;
	bool resumed = false;
	if(resources && control)
	{
		CheckIf(generation != control->m_nDocumentLoad || revision != m_nRevision || m_pControl != control, E_ABORT);
		resources->Resume(&control->m_nDocumentLoad, generation);
		resumed = true;
	}
	Check(Create(source, m_bstrUrl, m_fLegacyInput, &candidate, m_srTextContent->DomArena()->serialization,
		resources, m_bstrFallbackBase, m_viewWidth, m_viewHeight, m_fDesignMode));
	CheckIf((control && generation != control->m_nDocumentLoad) || revision != m_nRevision || m_pControl != control, E_ABORT);
	*next = candidate.Detach();

Cleanup:
	if(resumed)
	{
		resources->Finish();
	}
	return hr;
}

HRESULT CTritonDocument::BuildHistoryMapping (const EditState& snapshot, CTritonTextContent& next, TArray<sysint>& mapping) const
{
	HRESULT hr;
	TMap<ULONG, sysint> byId;
	CheckIf(snapshot.nodes.Length() != next.ElementCount(), E_UNEXPECTED);
	Check(mapping.Resize(m_srTextContent->ElementCount()));
	for(sysint i = 0; i < next.ElementCount(); i++)
	{
		next.SetEditId(i, snapshot.nodes[i]);
		Check(byId.Add(snapshot.nodes[i], i));
	}
	for(sysint i = 0; i < mapping.Length(); i++)
	{
		const TritonStyledElement& old = m_srTextContent->GetElement(i);
		mapping[i] = -1;
		sysint index;
		if(S_OK == byId.Find(old.editId, &index) && old.tag == next.GetElement(index).tag && old.nameSpace == next.GetElement(index).nameSpace)
		{
			mapping[i] = index;
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonDocument::ReplayEdit (bool redo)
{
	HRESULT hr;
	TStackRef<CTritonDocument> self(this);
	TStackRef<CTritonControl> control(m_pControl);
	TStackRef<CTritonDocument> next;
	TArray<sysint> mapping;
	CTritonDomMoves moves;
	EditState* current = NULL;
	EditState* restored = NULL;
	CStackBSTR source;
	TritonBoundaryChange change;
	bool editing = false;
	TArray<EditState*>& from = redo ? m_redo : m_undo;
	TArray<EditState*>& to = redo ? m_undo : m_redo;
	Check(CheckDomEdit());
	CheckIf(!from.Length(), OLECMDERR_E_DISABLED);
	m_fEditing = true;
	editing = true;
	EditState* snapshot = from[from.Length() - 1];
	next.Attach(__new CTritonDocument);
	CheckAlloc(next);
	next->m_viewWidth = m_viewWidth;
	next->m_viewHeight = m_viewHeight;
	next->m_fDesignMode = m_fDesignMode;
	Check(CopyBstr(m_bstrUrl, &next->m_bstrUrl));
	Check(next->ReadMetadata(snapshot->tree, m_srTextContent->Resources(), m_bstrFallbackBase, snapshot->arena, false));
	const CMemoryStream& markup = next->m_srTextContent->Markup();
	Check(TritonUtf8ToBstr(reinterpret_cast<PCSTR>(markup.GetReadPtr()), markup.DataRemaining(), &source));
	Check(BuildHistoryMapping(*snapshot, *next->m_srTextContent, mapping));
	CheckIf(mapping[m_srTextContent->GetBodyIndex()] != next->m_srTextContent->GetBodyIndex(), E_UNEXPECTED);
	Check(m_srTextContent->CopyLiveFormState(*next->m_srTextContent, mapping));
	change = BoundaryDifference(m_srTextContent->Markup(), markup);
	CTritonBoundaryIndex& positions = next->m_srTextContent->Boundaries();
	Check(positions.LoadIdentities(snapshot->identities));
	CheckIf(!positions.IsValid(snapshot->anchor) || !positions.IsValid(snapshot->focus), E_UNEXPECTED);
	next->m_nextBoundaryId = m_nextBoundaryId;
	Check(moves.Replace(*m_srTextContent, *next->m_srTextContent, mapping));
	Check(CaptureEditState(&current));
	Check(to.Append(current));
	current = NULL;
	from.Remove(from.Length() - 1, &restored);
	TrimEditStates(to);
	next->m_srTextContent->DomArena()->owner.Set(m_srDomOwner);
	m_editRevision = restored->revision;
	m_typing.mask = 0;
	m_lastKeyboardEdit = 0;
	PublishEdit(next, mapping, source.Detach(), m_srTextContent->GetTextLength(), 0, NULL, NULL, true,
		&change, 1, NULL, -1, -1, NULL, NULL, restored, NULL, &moves);

Cleanup:
	SafeDelete(current);
	SafeDelete(restored);
	if(editing)
	{
		m_fEditing = false;
	}
	return hr;
}

HRESULT CTritonDocument::ApplyMarkupEdits (const TArray<TritonMarkupEdit>& edits, IHTMLElement* adopted, sysint moved,
	ULONG adoptedOffset)
{
	HRESULT hr;
	TStackRef<CTritonDocument> self(this);
	TStackRef<CTritonControl> control(m_pControl);
	TStackRef<CTritonDocument> next;
	CMemoryStream output;
	TArray<ULONG> ends;
	TArray<TritonBoundaryChange> changes;
	TArray<sysint> mapping;
	CTritonDomMoves moves;
	TMap<ULONG, sysint> positions;
	CStackBSTR source;
	bool editing = false;
	ULONG cursor = 0;
	ULONG written;
	Check(CheckDomEdit());
	CheckIfIgnore(!edits.Length(), S_OK);
	m_fEditing = true;
	editing = true;
	const CMemoryStream& old = m_srTextContent->Markup();
	Check(ends.Resize(edits.Length()));
	for(sysint i = 0; i < edits.Length(); i++)
	{
		const TritonMarkupEdit& edit = edits[i];
		CheckIf(edit.first < cursor || edit.last < edit.first || edit.last > old.DataRemaining(), E_INVALIDARG);
		Check(output.Write(old.GetReadPtr() + cursor, edit.first - cursor, &written));
		UINT length = SysStringLen(edit.markup);
		if(length)
		{
			INT size = WideCharToMultiByte(CP_UTF8, 0, edit.markup, length, NULL, 0, NULL, NULL);
			CheckIfGetLastError(!size);
			CheckIf(static_cast<ULONG>(size) > TRITON_MAX_INPUT_BYTES - min(output.DataRemaining(), static_cast<ULONG>(TRITON_MAX_INPUT_BYTES)),
				HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
			PBYTE bytes;
			Check(output.WriteAdvance(&bytes, size));
			CheckIfGetLastError(!WideCharToMultiByte(CP_UTF8, 0, edit.markup, length, reinterpret_cast<PSTR>(bytes), size, NULL, NULL));
		}
		ends[i] = output.DataRemaining();
		cursor = edit.last;
	}
	Check(output.Write(old.GetReadPtr() + cursor, old.DataRemaining() - cursor, &written));
	CheckIf(output.DataRemaining() > TRITON_MAX_INPUT_BYTES, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	Check(TritonUtf8ToBstr(reinterpret_cast<PCSTR>(output.GetReadPtr()), output.DataRemaining(), &source));
	Check(StageCommandSource(source, &next));
	for(sysint i = 0; i < next->m_srTextContent->ElementCount(); i++)
	{
		const TritonStyledElement& element = next->m_srTextContent->GetElement(i);
		sysint duplicate;
		if(UINT_MAX != element.sourceStart && FAILED(positions.Find(element.sourceStart, &duplicate)))
		{
			Check(positions.Add(element.sourceStart, i));
		}
	}
	Check(mapping.Resize(m_srTextContent->ElementCount()));
	sysint splice = 0;
	for(sysint i = 0; i < mapping.Length(); i++)
	{
		const TritonStyledElement& element = m_srTextContent->GetElement(i);
		ULONG position = element.cbMarkupStart;
		while(splice < edits.Length() && edits[splice].last <= position)
		{
			splice++;
		}
		mapping[i] = -1;
		if(splice < edits.Length() && edits[splice].first <= position && !(edits[splice].keepTag && edits[splice].first == position))
		{
			if(splice != moved || element.cbMarkupEnd > edits[splice].last)
			{
				continue;
			}
			sysint insert = 1 - moved;
			ULONG destination = insert ? ends[insert - 1] + edits[insert].first - edits[insert - 1].last : edits[insert].first;
			position = destination + position - edits[moved].first;
		}
		else if(splice)
		{
			position = ends[splice - 1] + position - edits[splice - 1].last;
		}
		sysint index;
		if(S_OK == positions.Find(position, &index) && next->m_srTextContent->GetElement(index).tag == element.tag)
		{
			mapping[i] = index;
		}
	}
	CheckIf(mapping[m_srTextContent->GetBodyIndex()] != next->m_srTextContent->GetBodyIndex(), E_INVALIDARG);
	sysint adoptedIndex = -1;
	if(adopted)
	{
		Check(positions.Find(edits[0].first + adoptedOffset, &adoptedIndex));
		CheckIf(adoptedIndex < 0, E_INVALIDARG);
	}
	Check(m_srTextContent->CopyLiveFormState(*next->m_srTextContent, mapping));
	const CMemoryStream& canonical = next->m_srTextContent->Markup();
	if(SameMarkup(canonical, output))
	{
		Check(changes.Resize(edits.Length()));
		for(sysint i = 0; i < edits.Length(); i++)
		{
			TritonBoundaryChange change = {edits[i].first, edits[i].last, ends[i]};
			changes[i] = change;
		}
	}
	else
	{
		TritonBoundaryChange change = BoundaryDifference(old, canonical, edits[0].first, cursor);
		Check(changes.Append(change));
		moved = -1;
	}
	Check(PrepareBoundaries(*next, mapping, &changes[0], changes.Length(), moved));
	Check(moves.Replace(*m_srTextContent, *next->m_srTextContent, mapping, edits[0].first, cursor,
		ends[ends.Length() - 1], adopted, adoptedIndex));
	Check(RecordEdit(next, mapping));
	next->m_srTextContent->DomArena()->owner.Set(m_srDomOwner);
	PublishEdit(next, mapping, source.Detach(), m_srTextContent->GetTextLength(), 0, NULL, NULL, false,
		&changes[0], changes.Length(), adopted, adoptedIndex, moved, NULL, NULL, NULL, NULL, &moves);

Cleanup:
	if(editing)
	{
		m_fEditing = false;
	}
	return hr;
}

IFACEMETHODIMP CTritonDocument::createElement (BSTR name, IHTMLElement** element)
{
	return m_dwThread == GetCurrentThreadId() ? CreateTritonDomElement(m_fragment ? m_fragment->Arena() : m_srTextContent->DomArena(), name, element) : RPC_E_WRONG_THREAD;
}

IFACEMETHODIMP CTritonDocument::createTextNode (BSTR value, IHTMLDOMNode** text)
{
	return m_dwThread == GetCurrentThreadId() ? CreateTritonDomText(m_fragment ? m_fragment->Arena() : m_srTextContent->DomArena(), value, text) : RPC_E_WRONG_THREAD;
}

IFACEMETHODIMP CTritonDocument::createDocumentFragment (IHTMLDocument2** result)
{
	HRESULT hr;
	TStackRef<IMarkupContainer> fragment;
	TStackRef<CTritonDocument> container;
	TStackRef<CTritonDomArena> arena;
	TritonNodeIdentity key;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CTritonDomArena* source = m_fragment ? m_fragment->Arena() : m_srTextContent->DomArena();
	CheckIf(!source->owner || !source->owner->document, OLE_E_NOCONNECTION);
	CheckIf(source->owner->guard, E_ACCESSDENIED);
	Check(CreateMarkupContainer(&fragment));
	if(m_fDesignMode || (m_srMarkupOwner && !m_fragment))
	{
		// The editor expects independent markup containers and their factories.
		hr = fragment->OwningDoc(result);
		goto Cleanup;
	}
	Check(fragment.QueryInterface(&container));
	Check(source->NewGroup(&arena));
	GumboNode* root = static_cast<GumboNode*>(arena->Allocate(sizeof(GumboNode)));
	CheckAlloc(root);
	root->type = GUMBO_NODE_DOCUMENT;
	arena->SetRoot(root);
	Check(arena->Identify(root, key));
	container->m_fragment = __new CTritonFragmentNode(static_cast<IHTMLDocument2*>(container), arena, root);
	CheckAlloc(container->m_fragment);
	hr = fragment->OwningDoc(result);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::get_all (IHTMLElementCollection** result)
{
	return CreateTritonDocumentCollection(m_srTextContent, L"*", NULL, result);
}

IFACEMETHODIMP CTritonDocument::get_images (IHTMLElementCollection** result)
{
	return CreateTritonDocumentCollection(m_srTextContent, L"img", NULL, result);
}

IFACEMETHODIMP CTritonDocument::getElementsByTagName (BSTR tag, IHTMLElementCollection** result)
{
	return CreateTritonDocumentCollection(m_srTextContent, tag ? tag : L"", NULL, result);
}

IFACEMETHODIMP CTritonDocument::getElementsByName (BSTR name, IHTMLElementCollection** result)
{
	HRESULT hr;
	CStackBSTR empty;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	if(!name)
	{
		empty.Attach(SysAllocStringLen(NULL, 0));
		CheckAlloc(empty);
		name = empty;
	}
	hr = CreateTritonDocumentCollection(m_srTextContent, NULL, name, result);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::get_compatMode (BSTR* result)
{
	if(!result)
	{
		return E_POINTER;
	}
	*result = m_fQuirksMode ? SysAllocStringLen(SLP(L"BackCompat")) : SysAllocStringLen(SLP(L"CSS1Compat"));
	return *result ? S_OK : E_OUTOFMEMORY;
}

class CTritonSelectionEvent : public CBaseUnknown, public IHTMLEventObj
{
private:
	TStackRef<IHTMLElement> m_source;
	VARIANT_BOOL m_alt;
	VARIANT_BOOL m_ctrl;
	VARIANT_BOOL m_shift;
	VARIANT_BOOL m_cancelBubble;
	long m_keyCode;

	template <class T>
	static HRESULT GetValue (T* result, T value)
	{
		if(!result)
		{
			return E_POINTER;
		}
		*result = value;
		return S_OK;
	}

public:
	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(IHTMLEventObj)
		UNK_INTERFACE(IDispatch)
	END_UNK_MAP

	CTritonSelectionEvent (IHTMLElement* source) :
		m_source(source),
		m_alt(GetKeyState(VK_MENU) < 0 ? VARIANT_TRUE : VARIANT_FALSE),
		m_ctrl(GetKeyState(VK_CONTROL) < 0 ? VARIANT_TRUE : VARIANT_FALSE),
		m_shift(GetKeyState(VK_SHIFT) < 0 ? VARIANT_TRUE : VARIANT_FALSE),
		m_cancelBubble(VARIANT_FALSE),
		m_keyCode(0)
	{
	}

	IFACEMETHODIMP GetTypeInfoCount (UINT* count)
	{
		return TritonTypeInfoCount(count);
	}

	IFACEMETHODIMP GetTypeInfo (UINT index, LCID, ITypeInfo** type)
	{
		return TritonTypeInfo(__uuidof(IHTMLEventObj), index, type);
	}

	IFACEMETHODIMP GetIDsOfNames (REFIID iid, LPOLESTR* names, UINT count, LCID, DISPID* ids)
	{
		return TritonDispatchNames(__uuidof(IHTMLEventObj), iid, names, count, ids);
	}

	IFACEMETHODIMP Invoke (DISPID member, REFIID iid, LCID, WORD flags, DISPPARAMS* arguments,
		VARIANT* result, EXCEPINFO* exception, UINT* argumentError)
	{
		return TritonDispatchInvoke(static_cast<IHTMLEventObj*>(this), member, iid, flags, arguments, result, exception, argumentError);
	}

	IFACEMETHODIMP get_type (BSTR* result)
	{
		if(!result)
		{
			return E_POINTER;
		}
		*result = SysAllocStringLen(SLP(L"selectionchange"));
		return *result ? S_OK : E_OUTOFMEMORY;
	}

	IFACEMETHODIMP put_returnValue (VARIANT)
	{
		// Selection notifications are delivered after the change and cannot cancel it.
		return S_OK;
	}

	IFACEMETHODIMP get_returnValue (VARIANT* result)
	{
		if(!result)
		{
			return E_POINTER;
		}
		VariantInit(result);
		return S_OK;
	}

	IFACEMETHODIMP put_cancelBubble (VARIANT_BOOL value)
	{
		m_cancelBubble = value;
		return S_OK;
	}

	IFACEMETHODIMP put_keyCode (long value)
	{
		m_keyCode = value;
		return S_OK;
	}

	IFACEMETHODIMP get_srcElement (IHTMLElement** result)
	{
		if(!result)
		{
			return E_POINTER;
		}
		*result = NULL;
		SetInterface(*result, static_cast<IHTMLElement*>(m_source));
		return S_OK;
	}

	IFACEMETHODIMP get_altKey (VARIANT_BOOL* result)
	{
		return GetValue(result, m_alt);
	}

	IFACEMETHODIMP get_ctrlKey (VARIANT_BOOL* result)
	{
		return GetValue(result, m_ctrl);
	}

	IFACEMETHODIMP get_shiftKey (VARIANT_BOOL* result)
	{
		return GetValue(result, m_shift);
	}

	IFACEMETHODIMP get_cancelBubble (VARIANT_BOOL* result)
	{
		return GetValue(result, m_cancelBubble);
	}

	IFACEMETHODIMP get_fromElement (IHTMLElement** result)
	{
		return GetValue(result, static_cast<IHTMLElement*>(0));
	}

	IFACEMETHODIMP get_toElement (IHTMLElement** result)
	{
		return GetValue(result, static_cast<IHTMLElement*>(0));
	}

	IFACEMETHODIMP get_keyCode (long* result)
	{
		return GetValue(result, m_keyCode);
	}

	IFACEMETHODIMP get_button (long* result)
	{
		return GetValue(result, static_cast<long>(0));
	}

	IFACEMETHODIMP get_qualifier (BSTR* result)
	{
		return GetValue(result, static_cast<BSTR>(0));
	}

	IFACEMETHODIMP get_reason (long* result)
	{
		return GetValue(result, static_cast<long>(0));
	}

	IFACEMETHODIMP get_x (long* result)
	{
		return GetValue(result, static_cast<long>(0));
	}

	IFACEMETHODIMP get_y (long* result)
	{
		return GetValue(result, static_cast<long>(0));
	}

	IFACEMETHODIMP get_clientX (long* result)
	{
		return GetValue(result, static_cast<long>(0));
	}

	IFACEMETHODIMP get_clientY (long* result)
	{
		return GetValue(result, static_cast<long>(0));
	}

	IFACEMETHODIMP get_offsetX (long* result)
	{
		return GetValue(result, static_cast<long>(0));
	}

	IFACEMETHODIMP get_offsetY (long* result)
	{
		return GetValue(result, static_cast<long>(0));
	}

	IFACEMETHODIMP get_screenX (long* result)
	{
		return GetValue(result, static_cast<long>(0));
	}

	IFACEMETHODIMP get_screenY (long* result)
	{
		return GetValue(result, static_cast<long>(0));
	}

	IFACEMETHODIMP get_srcFilter (IDispatch** result)
	{
		return GetValue(result, static_cast<IDispatch*>(0));
	}
};

bool CTritonDocument::HasSelectionHost () const
{
	return m_pControl && m_pControl->PresentationWindow();
}

VOID CTritonDocument::InvalidateSelectionView ()
{
	if(m_pControl && m_pControl->IsFrameContext())
	{
		m_pControl->InvalidatePresentation();
	}
}

HRESULT CTritonDocument::FocusHostedElement (sysint element)
{
	HRESULT hr;
	TStackRef<CTritonControl> control(m_pControl);
	TStackRef<CTritonDocument> self(this);
	const ULONG identity = m_srTextContent->GetElement(element).editId;
	if(control && control->IsFrameContext())
	{
		CheckIf(!control->FocusView() || m_pControl != control, E_ABORT);
	}
	hr = FocusDomElement(FindDomIdentity(identity), TritonEventNative);

Cleanup:
	return hr;
}

VOID CTritonDocument::NotifySelectionChanged ()
{
	if(m_pControl)
	{
		m_pControl->ResetEditCaret();
		InvalidateSelectionView();
	}
	if(m_pControl && !m_rangeEditSelection)
	{
		TStackRef<CTritonDocument> self(this);
		m_pControl->NotifyAccessibility(TritonAccessibleSelection);
		if(!m_pControl)
		{
			return;
		}
		m_pControl->QueueTextServicesUpdate();
		if(m_documentEvents.HasConnections())
		{
			TStackRef<IHTMLElement> source;
			TStackRef<CTritonSelectionEvent> event;
			sysint element = m_srTextContent->BoundaryElement(m_srSelection->FocusBoundary());
			if(element >= 0)
			{
				CreateTritonElement(m_srTextContent, element, &source);
			}
			event.Attach(__new CTritonSelectionEvent(source));
			VARIANTARG argument = {VT_DISPATCH};
			argument.pdispVal = event.StaticCast<IDispatch>();
			m_documentEvents.Fire(DISPID_HTMLDOCUMENTEVENTS2_ONSELECTIONCHANGE, &argument, 1, 0);
		}
	}
}

static const GumboNode* FindHtmlChild (const GumboNode* pParent, GumboTag eTag)
{
	const GumboVector& children = pParent->v.element.children;
	for(UINT i = 0; i < children.length; i++)
	{
		const GumboNode* pNode = static_cast<const GumboNode*>(children.data[i]);
		if(GUMBO_NODE_ELEMENT == pNode->type && GUMBO_NAMESPACE_HTML == pNode->v.element.tag_namespace && eTag == pNode->v.element.tag)
		{
			return pNode;
		}
	}
	return NULL;
}

UINT SniffTritonHtmlCodePage (const BYTE* pb, ULONG cb)
{
	TritonParserHeap heap = {0};
	GumboOutput* pTree = NULL;
	UINT cp = 0;
	heap.hHeap = HeapCreate(0, 0, 0);
	if(heap.hHeap)
	{
		if(SUCCEEDED(ParseHtml(&heap, reinterpret_cast<PCSTR>(pb), min(cb, 1024), false, &pTree)))
		{
			const GumboNode* pHead = FindHtmlChild(pTree->root, GUMBO_TAG_HEAD);
			if(pHead)
			{
				const GumboVector& children = pHead->v.element.children;
				for(UINT i = 0; !cp && i < children.length; i++)
				{
					const GumboNode* pNode = static_cast<const GumboNode*>(children.data[i]);
					if(GUMBO_NODE_ELEMENT == pNode->type && GUMBO_TAG_META == pNode->v.element.tag)
					{
						const GumboVector& attrs = pNode->v.element.attributes;
						const GumboAttribute* pCharset = gumbo_get_attribute(&attrs, "charset");
						const GumboAttribute* pEquiv = gumbo_get_attribute(&attrs, "http-equiv");
						const GumboAttribute* pContent = gumbo_get_attribute(&attrs, "content");
						if(pCharset)
						{
							cp = TritonHtmlCodePage(pCharset->value);
						}
						else if(pEquiv && pContent && 0 == lstrcmpiA(pEquiv->value, "content-type"))
						{
							cp = TritonContentTypeCodePage(pContent->value);
						}
					}
				}
			}
		}
		HeapDestroy(heap.hHeap);
	}
	if(1200 == cp || 1201 == cp)
	{
		cp = CP_UTF8;
	}
	return cp;
}

HRESULT DecodeTritonHtml (const BYTE* pb, ULONG cb, PCWSTR pcwzContentType, BSTR* pbstrSource)
{
	return DecodeTritonText(pb, cb, pcwzContentType, pbstrSource, SniffTritonHtmlCodePage);
}

HRESULT CTritonDocument::ReadMetadata (GumboOutput* pDocument, CTritonResources* pResources, BSTR fallbackBase,
	CTritonDomArena* arena, bool makeBody, bool indexBoundaries, const TritonCssPointerTargets* pointerTargets,
	const TritonDisclosureStates* disclosure, const CTritonTextContent* live, const TritonDialogView* dialogs,
	ITritonProjectionStage* projection)
{
	HRESULT hr;
	CTritonAuthoredDisclosures authored(arena);
	PWSTR pwzValue = NULL;
	INT cchValue;
	BSTR documentBase = fallbackBase ? fallbackBase : static_cast<BSTR>(m_bstrUrl);
	const GumboNode* pHead = FindHtmlChild(pDocument->root, GUMBO_TAG_HEAD);
	m_fQuirksMode = GUMBO_DOCTYPE_QUIRKS == pDocument->document->v.document.doc_type_quirks_mode;
	if(pHead)
	{
		const GumboNode* pTitle = FindHtmlChild(pHead, GUMBO_TAG_TITLE);
		if(pTitle && pTitle->v.element.children.length)
		{
			CMemoryStream title;
			const GumboVector& nodes = pTitle->v.element.children;
			for(UINT i = 0; i < nodes.length; i++)
			{
				const GumboNode* pText = static_cast<const GumboNode*>(nodes.data[i]);
				if(GUMBO_NODE_TEXT == pText->type || GUMBO_NODE_WHITESPACE == pText->type)
				{
					ULONG written;
					Check(title.Write(pText->v.text.text, TStrLenChecked(pText->v.text.text), &written));
				}
			}
			Check(TritonUtf8ToBstr(reinterpret_cast<PCSTR>(title.GetReadPtr()), title.DataRemaining(), &m_bstrTitle));
		}
		const GumboVector& children = pHead->v.element.children;
		for(UINT i = 0; i < children.length; i++)
		{
			const GumboNode* pChild = static_cast<const GumboNode*>(children.data[i]);
			if(GUMBO_NODE_ELEMENT == pChild->type && GUMBO_TAG_BASE == pChild->v.element.tag)
			{
				const GumboAttribute* pHref = gumbo_get_attribute(&pChild->v.element.attributes, "href");
				if(!pHref)
				{
					continue;
				}
				if(*pHref->value)
				{
					WCHAR wzBase[4096];
					DWORD cchBase = ARRAYSIZE(wzBase);
					Check(Text::AllocateUnicodeFromCodePage(reinterpret_cast<const BYTE*>(pHref->value),
						TStrLenChecked(pHref->value), &pwzValue, &cchValue, CP_UTF8));
					if(S_OK == UrlCombineW(documentBase, pwzValue, wzBase, &cchBase, 0) &&
						!TStrMatchLeftIChecked(wzBase, SLP(L"javascript:")) && !TStrMatchLeftIChecked(wzBase, SLP(L"data:")))
					{
						m_bstrBaseUrl.Attach(SysAllocStringLen(wzBase, cchBase));
						CheckAlloc(m_bstrBaseUrl);
					}
				}
				break;
			}
		}
	}
	if(!m_bstrBaseUrl && fallbackBase)
	{
		Check(CopyBstr(fallbackBase, &m_bstrBaseUrl));
	}
	if(makeBody)
	{
		Check(authored.Stage(pDocument->root));
	}
	Check(CTritonTextContent::Create(pDocument->root, &m_srTextContent, m_fQuirksMode, CssScreen, pResources,
		m_bstrBaseUrl ? static_cast<BSTR>(m_bstrBaseUrl) : documentBase, m_viewWidth, m_viewHeight, NULL, pointerTargets, disclosure, live, dialogs,
		m_fDesignMode, arena->owner && arena->owner->guard ? arena : NULL, false, projection));
	m_srTextContent->SetDomTree(arena, pDocument);
	if(makeBody)
	{
		m_srSelection.Attach(__new CTritonSelection(m_srTextContent));
		CheckAlloc(m_srSelection);
	}
	Check(CreateTritonBody(pDocument->document, m_srTextContent, makeBody ? &m_srBody : NULL,
		indexBoundaries ? &m_srTextContent->Boundaries() : NULL));
	authored.Commit();

Cleanup:
	SafeDeleteArray(pwzValue);
	return hr;
}

HRESULT CTritonDocument::GetUrl (BSTR* pbstrUrl)
{
	return CopyBstr(m_bstrUrl, pbstrUrl);
}

HRESULT CTritonDocument::GetTitle (BSTR* pbstrTitle)
{
	return CopyBstr(m_bstrTitle, pbstrTitle);
}

HRESULT CTritonDocument::GetRelatedWindow (bool fTop, IHTMLWindow2** ppWindow)
{
	CTritonControl* pRelated = m_pControl ? (fTop ? m_pControl->FrameRoot() : m_pControl->m_frameParent) : NULL;
	CTritonDocument* document = pRelated ? static_cast<CTritonDocument*>(pRelated->m_srDocument) : NULL;
	if(pRelated && pRelated->m_srFrameRequest && m_pControl->m_fFrameStaged)
	{
		document = pRelated->m_srFrameRequest->m_srStagedDocument;
	}
	return document ? document->get_parentWindow(ppWindow) : get_parentWindow(ppWindow);
}

HRESULT CTritonDocument::GetFrameElement (IHTMLFrameBase** ppFrame)
{
	HRESULT hr = S_OK;
	TStackRef<IHTMLElement> srElement;
	CheckIf(!ppFrame, E_POINTER);
	*ppFrame = NULL;
	if(m_pControl && m_pControl->m_pFrameOwner)
	{
		Check(CreateTritonElement(m_pControl->m_pFrameOwner, m_pControl->m_frameElement, &srElement));
		hr = srElement.QueryInterface(ppFrame);
	}

Cleanup:
	return hr;
}

VOID CTritonDocument::AdoptInlineWindow (CTritonDocument* previous)
{
	if(previous && previous->m_srWindow)
	{
		m_srWindow.Set(previous->m_srWindow);
		m_srWindow->SetDocument(this);
	}
}

HRESULT CTritonDocument::ScrollViewport (LONG x, LONG y, bool relative)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonControl> control(m_pControl);
	TStackRef<CTritonTextContent> content(m_srTextContent);
	FLOAT originX = 0.0f;
	FLOAT originY = 0.0f;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	// As with scrollTo, a window without a usable viewport is a no-op.
	CheckIfIgnore(!control || control->m_srDocument != this || !content || !control->m_fFrameScrolling ||
		!control->FrameRoot()->IsBrowserVisible() || control->m_fChangingActivation || control->m_srPendingDocument ||
		control->m_modeChanges || ModalDialog() >= 0, S_OK);
	HWND window = control->PresentationWindow();
	const ULONG_PTR load = control->m_nDocumentLoad;
	UpdateWindow(window);
	CheckIf(m_pControl != control || control->m_srDocument != this || load != control->m_nDocumentLoad ||
		m_srTextContent != static_cast<CTritonTextContent*>(content) || window != control->PresentationWindow(), E_ABORT);
	Check(control->PrepareDocumentLayout(content));
	CheckIf(m_pControl != control || control->m_srDocument != this || load != control->m_nDocumentLoad ||
		m_srTextContent != static_cast<CTritonTextContent*>(content) || window != control->PresentationWindow(), E_ABORT);
	CTritonWindowRenderer& renderer = control->m_renderer;
	CheckIfIgnore(S_FALSE == hr || renderer.Display().Content() != content || !control->FrameRoot()->IsBrowserVisible() ||
		!control->m_fFrameScrolling || ModalDialog() >= 0 || (content->DomArena() && !content->DomArena()->Permitted()), S_OK);
	for(CTritonControl* frame = control; frame->m_frameParent; frame = frame->m_frameParent)
	{
		CTritonDocument* owner = frame->m_frameParent->m_srDocument;
		CheckIfIgnore(!frame->HasCurrentViewport() || !owner || !owner->DialogAllowsElement(frame->m_frameElement), S_OK);
	}

	// Read after layout has clamped the old position. Keep fractional CSS
	// pixels and avoid signed LONG arithmetic at the ends of the range.
	if(relative)
	{
		renderer.ReadScroll(originX, originY);
	}
	renderer.ScrollTo(control->m_hwnd, originX + static_cast<FLOAT>(x), originY + static_cast<FLOAT>(y));
	if(control->IsFrameContext())
	{
		control->InvalidatePresentation();
	}
	control->QueueTextServicesUpdate();

Cleanup:
	return hr;
}

HRESULT CTritonDocument::ElementScroll (sysint element, TritonScrollOperation operation, LONG& value, bool write)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonControl> control(m_pControl);
	TStackRef<CTritonTextContent> content(m_srTextContent);
	LONG input = value;
	value = 0;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIfIgnore(!control || !control->PresentationWindow() || !content || element < 0 || element >= content->ElementCount(), S_OK);
	const ULONG identity = content->GetElement(element).editId;
	Check(control->PrepareDocumentLayout(content));
	CheckIfIgnore(S_FALSE == hr, S_OK);
	CheckIf(m_pControl != control || m_srTextContent != static_cast<CTritonTextContent*>(content) || control->m_srDocument != this ||
		element >= content->ElementCount() || content->GetElement(element).editId != identity, E_ABORT);
	CTritonWindowRenderer& renderer = control->m_renderer;
	CTritonDisplayList& display = renderer.Display();
	CheckIfIgnore(display.Content() != content, S_OK);
	const TritonStyledElement& entry = content->GetElement(element);
	bool viewport = entry.node == content->DomTree()->root || (m_fQuirksMode && element == content->GetBodyIndex());
	bool vertical = TritonScrollTop == operation || TritonScrollHeight == operation;
	const TritonScrollBox* box = display.ScrollBox(element);
	bool allowed = write && DialogAllowsElement(element) && (!content->DomArena() || content->DomArena()->Permitted());
	if(TritonScrollIntoView == operation)
	{
		if(allowed)
		{
			renderer.RevealFragment(control->m_hwnd, content, element, input);
		}
	}
	else if(TritonScrollWidth == operation || TritonScrollHeight == operation)
	{
		LONG width = 0;
		LONG height = 0;
		if(viewport)
		{
			renderer.ReadScrollSize(width, height);
		}
		else if(box)
		{
			width = static_cast<LONG>(ceilf(box->length[0] + box->limit[0]));
			height = static_cast<LONG>(ceilf(box->length[1] + box->limit[1]));
		}
		else
		{
			TArray<RECT> bounds;
			Check(renderer.GetElementRects(content, element, true, bounds));
			CheckIfIgnore(!bounds.Length(), S_OK);
			RECT client = bounds[0];
			client.left += static_cast<LONG>(CssUsedBorderWidth(entry.style, CssLeftSide));
			client.right -= static_cast<LONG>(CssUsedBorderWidth(entry.style, CssRightSide));
			client.top += static_cast<LONG>(CssUsedBorderWidth(entry.style, CssTop));
			client.bottom -= static_cast<LONG>(CssUsedBorderWidth(entry.style, CssBottom));
			Check(display.ReadElementOverflow(element, client, width, height));
		}
		value = vertical ? height : width;
	}
	else if(viewport)
	{
		FLOAT x;
		FLOAT y;
		renderer.ReadScroll(x, y);
		if(allowed && control->m_fFrameScrolling && ModalDialog() < 0)
		{
			renderer.ScrollTo(control->m_hwnd, vertical ? x : input, vertical ? input : y);
			renderer.ReadScroll(x, y);
		}
		value = static_cast<LONG>(vertical ? y : x);
	}
	else if(box)
	{
		if(allowed)
		{
			display.ScrollElement(element, vertical ? box->offset[0] : input, vertical ? input : box->offset[1]);
		}
		value = static_cast<LONG>(box->offset[vertical ? 1 : 0]);
	}
	if(allowed)
	{
		control->InvalidatePresentation();
		control->QueueTextServicesUpdate();
	}

Cleanup:
	return hr;
}

HRESULT CTritonDocument::RangeFromPoint (LONG x, LONG y, TritonBoundary& boundary)
{
	HRESULT hr;
	TStackRef<CTritonControl> control(m_pControl);
	CheckIf(!control || !control->PresentationWindow(), OLE_E_NOT_INPLACEACTIVE);
	HWND window = control->PresentationWindow();
	UpdateWindow(window);
	CheckIf(m_pControl != control || window != control->PresentationWindow(), E_ABORT);
	Check(control->PrepareDocumentLayout(m_srTextContent));
	CheckIf(control->m_srDocument != this, E_ABORT);
	UINT offset;
	bool trailing;
	hr = control->HitSelectionBoundary(x, y, boundary, offset, trailing) ? S_OK : S_FALSE;

Cleanup:
	return hr;
}

HRESULT CTritonDocument::GetClippedClientRects (sysint element, TArray<RECT>& rects)
{
	HRESULT hr;
	TStackRef<CTritonControl> control(m_pControl);
	TStackRef<CTritonTextContent> content(m_srTextContent);
	RECT client;
	rects.Clear();
	CheckIf(!control || !control->PresentationWindow(), OLE_E_NOT_INPLACEACTIVE);
	CheckIf(!content || element < 0 || element >= content->ElementCount(), OLE_E_NOCONNECTION);
	CheckIf(!DialogAllowsElement(element), E_ACCESSDENIED);
	CheckIf(content->DomArena() && !content->DomArena()->Permitted(), E_ABORT);
	// PrepareContent retains the last layout while the window has no client area.
	CheckIfGetLastError(!GetClientRect(control->PresentationWindow(), &client));
	CheckIfIgnore(IsRectEmpty(&client), S_FALSE);
	const ULONG identity = content->GetElement(element).editId;
	Check(control->PrepareDocumentLayout(content));
	CheckIf(m_pControl != control || m_srTextContent != static_cast<CTritonTextContent*>(content) ||
		!IsNativeDomActive() || element >= content->ElementCount() || content->GetElement(element).editId != identity, E_ABORT);
	CheckIf(!DialogAllowsElement(element), E_ACCESSDENIED);
	hr = control->m_renderer.GetClippedClientRects(content, element, rects);

Cleanup:
	return hr;
}

HRESULT CTritonDocument::GetElementRects (sysint element, bool layout, TArray<RECT>& rects)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonControl> control(m_pControl);
	rects.Clear();
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIfIgnore(!control || !control->PresentationWindow(), S_OK);
	Check(control->PrepareDocumentLayout(m_srTextContent));
	CheckIfIgnore(S_FALSE == hr, S_OK);
	hr = control->m_renderer.GetElementRects(m_srTextContent, element, layout, rects);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::elementFromPoint (LONG x, LONG y, IHTMLElement** result)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonControl> control(m_pControl);
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIfIgnore(!control || !control->PresentationWindow(), S_OK);
	Check(control->PrepareDocumentLayout(m_srTextContent));
	CheckIfIgnore(S_FALSE == hr, S_OK);
	sysint index = control->m_renderer.ElementAtCssPoint(m_srTextContent, x, y);
	hr = CreateTritonElement(m_srTextContent, index, result);

Cleanup:
	return hr;
}

HRESULT CTritonDocument::ScrollToRange (UINT offset, bool trailing, bool top, const TritonBoundary* boundary)
{
	HRESULT hr;
	TStackRef<CTritonControl> control(m_pControl);
	CheckIf(!control || !control->PresentationWindow(), OLE_E_NOT_INPLACEACTIVE);
	CheckIfIgnore(!control->m_fFrameScrolling, S_OK);
	HWND window = control->PresentationWindow();
	UpdateWindow(window);
	CheckIf(m_pControl != control || window != control->PresentationWindow(), E_ABORT);
	Check(control->PrepareDocumentLayout(m_srTextContent));
	bool after = false;
	sysint atomic = boundary ? m_srTextContent->AtomicNeighbor(*boundary, trailing, after) : -1;
	hr = control->m_renderer.RevealCaret(control->m_hwnd, offset, trailing, top ? -1 : 1, atomic, after);
	if(S_OK == hr && control->IsFrameContext())
	{
		control->InvalidatePresentation();
	}

Cleanup:
	return hr;
}

CTritonTextContent* CTritonDocument::GetTextContent () const
{
	return m_srTextContent;
}

CTritonSelection* CTritonDocument::GetSelection () const
{
	return m_srSelection;
}

IFACEMETHODIMP CTritonDocument::get_forms (IHTMLElementCollection** ppForms)
{
	return CreateTritonFormCollection(m_srTextContent, -1, -1, ppForms);
}

IFACEMETHODIMP CTritonDocument::get_selection (IHTMLSelectionObject** ppSelection)
{
	HRESULT hr;
	CheckIf(!ppSelection, E_POINTER);
	*ppSelection = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!m_srSelection, E_UNEXPECTED);
	*ppSelection = m_srSelection;
	(*ppSelection)->AddRef();
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::CopyAuthoredMarkup (BSTR* root, BSTR* source)
{
	HRESULT hr;
	CStackBSTR markup;
	CStackBSTR original;
	sysint index;
	if(root)
	{
		*root = NULL;
	}
	if(source)
	{
		*source = NULL;
	}
	CheckIfIgnore(!root || !source, E_POINTER);
	CheckIfIgnore(root == source, E_INVALIDARG);
	CheckIfIgnore(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!m_srTextContent || !m_srTextContent->DomTree(), E_UNEXPECTED);
	CheckIfIgnore(!m_srTextContent->DomTree()->root, S_FALSE);

	// The editor publishes these normalized spans together with m_bstrSource.
	// Neither copy consults presentation state or calls out to the site.
	index = m_srTextContent->FindDomElement(m_srTextContent->DomTree()->root);
	CheckIf(index < 0, E_UNEXPECTED);
	if(m_authoredRoot)
	{
		Check(CopyBstr(m_authoredRoot, &markup));
	}
	else
	{
		Check(m_srTextContent->GetElementMarkup(index, &markup));
	}
	Check(CopyBstr(m_bstrSource, &original));
	*root = markup.Detach();
	*source = original.Detach();

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::GetSource (BSTR* pbstrSource)
{
	return CopyBstr(m_bstrSource, pbstrSource);
}

IFACEMETHODIMP CTritonDocument::GetBaseUrl (BSTR* pbstrBaseUrl)
{
	return CopyBstr(m_bstrBaseUrl ? static_cast<BSTR>(m_bstrBaseUrl) : static_cast<BSTR>(m_bstrUrl), pbstrBaseUrl);
}

IFACEMETHODIMP CTritonDocument::get_Script (IDispatch** ppScript)
{
	HRESULT hr;
	TStackRef<IHTMLWindow2> srWindow;
	CheckIf(!ppScript, E_POINTER);
	*ppScript = NULL;
	Check(get_parentWindow(&srWindow));
	*ppScript = srWindow.Detach();

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::get_body (IHTMLElement** ppBody)
{
	return m_srBody.CopyTo(ppBody);
}

IFACEMETHODIMP CTritonDocument::get_documentElement (IHTMLElement** ppRoot)
{
	if(m_srBody)
	{
		return m_srBody->get_parentElement(ppRoot);
	}
	return CreateTritonElement(m_srTextContent, 0, ppRoot);
}

IFACEMETHODIMP CTritonDocument::getElementById (BSTR bstrId, IHTMLElement** ppElement)
{
	HRESULT hr;
	CheckIf(!ppElement, E_POINTER);
	*ppElement = NULL;
	if(m_fragment)
	{
		CTritonTextContent* content;
		Check(GetFragmentQueryContent(&content));
		// Index zero is an ordinary top-level child, not the page's HTML element.
		hr = CreateTritonElement(content, content ? content->FindId(bstrId) : -1, ppElement);
		goto Cleanup;
	}
	sysint iElement = m_srTextContent->FindId(bstrId);
	if(iElement < 0)
	{
		hr = S_OK;
	}
	else if(0 == iElement)
	{
		hr = get_documentElement(ppElement);
	}
	else if(iElement == m_srTextContent->GetBodyIndex())
	{
		hr = get_body(ppElement);
	}
	else
	{
		hr = CreateTritonElement(m_srTextContent, iElement, ppElement);
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::get_parentWindow (IHTMLWindow2** ppWindow)
{
	HRESULT hr;
	CheckIf(!ppWindow, E_POINTER);
	*ppWindow = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	if(!m_srWindow)
	{
		m_srWindow.Attach(__new CTritonHtmlWindow(this));
		CheckAlloc(m_srWindow);
	}
	*ppWindow = m_srWindow.StaticCast<IHTMLWindow2>();
	(*ppWindow)->AddRef();
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::get_frames (IHTMLFramesCollection2** ppFrames)
{
	HRESULT hr;
	TStackRef<IHTMLWindow2> srWindow;
	Check(get_parentWindow(&srWindow));
	hr = srWindow->get_frames(ppFrames);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::get_title (BSTR* pbstrTitle)
{
	return GetTitle(pbstrTitle);
}

IFACEMETHODIMP CTritonDocument::get_URL (BSTR* pbstrUrl)
{
	return GetUrl(pbstrUrl);
}

IFACEMETHODIMP CTritonDocument::get_readyState (BSTR* pbstrState)
{
	if(!pbstrState)
	{
		return E_POINTER;
	}
	*pbstrState = SysAllocString(L"complete");
	return *pbstrState ? S_OK : E_OUTOFMEMORY;
}

IFACEMETHODIMP CTritonDocument::open (BSTR bstrType, VARIANT, VARIANT, VARIANT, IDispatch** ppWindow)
{
	HRESULT hr;
	TStackRef<CMemoryStream> srBuffer;
	CheckIf(!ppWindow, E_POINTER);
	*ppWindow = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!m_pControl, OLE_E_NOCONNECTION);
	CheckIf(bstrType && *bstrType && 0 != lstrcmpiW(bstrType, L"text/html"), E_NOTIMPL);
	srBuffer.Attach(__new CMemoryStream);
	CheckAlloc(srBuffer);
	Check(get_Script(ppWindow));
	m_srWriteBuffer.Attach(srBuffer.Detach());

Cleanup:
	return hr;
}

HRESULT CTritonDocument::WriteHtml (SAFEARRAY* pValues, bool fNewline)
{
	HRESULT hr;
	VARIANT* pValuesData = NULL;
	bool fLocked = false;
	LONG iFirst;
	LONG iLast;
	VARTYPE vt;
	ULONG cch = fNewline ? 1 : 0;
	PWSTR pwzWrite;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!m_pControl, OLE_E_NOCONNECTION);
	CheckIf(!pValues || 1 != SafeArrayGetDim(pValues), E_INVALIDARG);
	Check(SafeArrayGetVartype(pValues, &vt));
	CheckIf(VT_VARIANT != vt, DISP_E_TYPEMISMATCH);
	Check(SafeArrayGetLBound(pValues, 1, &iFirst));
	Check(SafeArrayGetUBound(pValues, 1, &iLast));
	Check(SafeArrayAccessData(pValues, reinterpret_cast<PVOID*>(&pValuesData)));
	fLocked = true;
	const ULONG cValues = iLast >= iFirst ? static_cast<ULONG>(iLast) - static_cast<ULONG>(iFirst) + 1 : 0;
	for(ULONG i = 0; i < cValues; i++)
	{
		CheckIf(VT_BSTR != pValuesData[i].vt, DISP_E_TYPEMISMATCH);
		UINT cchValue = SysStringLen(pValuesData[i].bstrVal);
		CheckIf(cchValue > TRITON_MAX_INPUT_BYTES - cch, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		cch += cchValue;
	}
	if(!m_srWriteBuffer)
	{
		m_srWriteBuffer.Attach(__new CMemoryStream);
		CheckAlloc(m_srWriteBuffer);
	}
	CheckIf(cch > TRITON_MAX_INPUT_BYTES - m_srWriteBuffer->DataRemaining() / sizeof(WCHAR),
		HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	if(cch)
	{
		Check(m_srWriteBuffer->TWriteAdvance(&pwzWrite, cch));
		for(ULONG i = 0; i < cValues; i++)
		{
			UINT cchValue = SysStringLen(pValuesData[i].bstrVal);
			if(cchValue)
			{
				CopyMemory(pwzWrite, pValuesData[i].bstrVal, cchValue * sizeof(WCHAR));
				pwzWrite += cchValue;
			}
		}
		if(fNewline)
		{
			*pwzWrite = L'\n';
		}
	}
	hr = S_OK;

Cleanup:
	if(fLocked)
	{
		SafeArrayUnaccessData(pValues);
	}
	return hr;
}

IFACEMETHODIMP CTritonDocument::write (SAFEARRAY* pValues)
{
	return WriteHtml(pValues, false);
}

IFACEMETHODIMP CTritonDocument::writeln (SAFEARRAY* pValues)
{
	return WriteHtml(pValues, true);
}

IFACEMETHODIMP CTritonDocument::close ()
{
	HRESULT hr = S_FALSE;
	TStackRef<CTritonDocumentRequest> srRequest;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!m_pControl, OLE_E_NOCONNECTION);
	if(m_srWriteBuffer)
	{
		srRequest.Attach(__new CTritonDocumentRequest(CTritonDocumentRequest::Html));
		CheckAlloc(srRequest);
		Check(GetUrl(&srRequest->m_bstrUrl));
		srRequest->m_bstrText.Attach(SysAllocStringLen(m_srWriteBuffer->TGetReadPtr<WCHAR>(), m_srWriteBuffer->DataRemaining() / sizeof(WCHAR)));
		CheckAlloc(srRequest->m_bstrText);
		srRequest->m_srTarget.Set(this);
		srRequest->m_fLegacyInput = true;
		Check(m_pControl->QueueDocument(srRequest));
		m_srWriteBuffer.Release();
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::get_designMode (BSTR* pbstrMode)
{
	if(!pbstrMode)
	{
		return E_POINTER;
	}
	*pbstrMode = SysAllocString(m_fDesignMode ? L"On" : L"Off");
	return *pbstrMode ? S_OK : E_OUTOFMEMORY;
}

IFACEMETHODIMP CTritonDocument::put_designMode (BSTR bstrMode)
{
	HRESULT hr;
	TStackRef<CTritonControl> control(m_pControl);
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!bstrMode || (0 != lstrcmpiW(bstrMode, L"On") && 0 != lstrcmpiW(bstrMode, L"Off")), E_INVALIDARG);
	bool design = 0 == lstrcmpiW(bstrMode, L"On");
	if(design != m_fDesignMode)
	{
		EndInteractiveSession();
		CancelSpellingAddition();
		CloseFind(false);
		if(design)
		{
			Check(ResetDialogPresentation());
			if(m_authoredRoot)
			{
				// Direct Normal -> Edit has no Source buffer. Reenter the editor
				// with the same authored input as a Source round trip.
				TStackRef<CTritonDocument> original;
				Check(Create(m_bstrSource, m_bstrUrl, m_fLegacyInput, &original, m_srTextContent->DomArena()->serialization,
					m_srTextContent->Resources(), m_bstrFallbackBase, m_viewWidth, m_viewHeight, true));
				original->SetMoniker(m_srMoniker);
				ApplyContent(original);
				if(control)
				{
					control->m_renderer.InvalidateLayout();
					control->InvalidatePresentation();
				}
			}
		}
	}
	m_fDesignMode = design;
	if(control && m_srTextContent && m_srTextContent->NeedsButtonLabelProjection(design) &&
		static_cast<CTritonDocument*>(control->m_srDocument) == this)
	{
		control->RefreshViewport();
	}
	if(control && control->PresentationWindow())
	{
		if(m_fDesignMode && control->HasViewFocus())
		{
			control->StartTextServices();
		}
		else if(!m_fDesignMode)
		{
			control->CancelObjectResize();
			control->StopTextServices();
		}
	}
	if(!m_fDesignMode && m_srSelection && m_srSelection->HasControls())
	{
		m_srSelection->SetCaret(m_srSelection->Focus(), m_srSelection->IsTrailing(), false);
	}
	if(control && static_cast<CTritonDocument*>(control->m_srDocument) == this)
	{
		if(!m_fDesignMode)
		{
			control->ResetInlineSpelling();
		}
		control->InvalidatePresentation();
		control->ResetEditCaret();
	}
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::EnumConnectionPoints (IEnumConnectionPoints** ppEnum)
{
	return m_documentEvents.EnumPoint(ppEnum);
}

IFACEMETHODIMP CTritonDocument::FindConnectionPoint (REFIID riid, IConnectionPoint** ppPoint)
{
	HRESULT hr;
	CheckIf(!ppPoint, E_POINTER);
	*ppPoint = NULL;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(__uuidof(HTMLDocumentEvents2) != riid, CONNECT_E_NOCONNECTION);
	SetInterface(*ppPoint, static_cast<IConnectionPoint*>(&m_documentEvents));
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::GetClassID (CLSID* pClassID)
{
	if(!pClassID)
	{
		return E_POINTER;
	}
	*pClassID = __uuidof(CTritonDocument);
	return S_OK;
}

IFACEMETHODIMP CTritonDocument::IsDirty ()
{
	return m_fDirty ? S_OK : S_FALSE;
}

HRESULT CTritonDocument::LoadPersisted (IUnknown* pContent, IBindCtx* pBindContext)
{
	HRESULT hr;
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!m_pControl, OLE_E_NOCONNECTION);
	hr = m_pControl->QueueContent(pContent, pBindContext, this);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::Load (IStream* pStream)
{
	if(!pStream)
	{
		return E_POINTER;
	}
	return LoadPersisted(pStream, NULL);
}

IFACEMETHODIMP CTritonDocument::Load (BOOL, IMoniker* pMoniker, IBindCtx* pBindContext, DWORD)
{
	if(!pMoniker)
	{
		return E_POINTER;
	}
	return LoadPersisted(pMoniker, pBindContext);
}

IFACEMETHODIMP CTritonDocument::Save (IStream* pStream, BOOL fClearDirty)
{
	HRESULT hr;
	const WCHAR wchBOM = 0xFEFF;
	TStackRef<CTritonDocument> srThis(this);
	CStackBSTR bstrSource;
	ULONG nRevision = m_nRevision;
	ULONG cbWritten;
	ULONG cbSource;
	CheckIf(!pStream, E_POINTER);
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	Check(GetSource(&bstrSource));
	cbSource = SysStringByteLen(bstrSource);
	Check(pStream->Write(&wchBOM, sizeof(wchBOM), &cbWritten));
	CheckIf(cbWritten != sizeof(wchBOM), STG_E_WRITEFAULT);
	if(cbSource)
	{
		Check(pStream->Write(bstrSource, cbSource, &cbWritten));
		CheckIf(cbWritten != cbSource, STG_E_WRITEFAULT);
	}
	if(fClearDirty && m_nRevision == nRevision)
	{
		SetDirty(false);
	}
	hr = S_OK;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::Save (IMoniker*, IBindCtx*, BOOL)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonDocument::SaveCompleted (IMoniker*, IBindCtx*)
{
	return E_NOTIMPL;
}

IFACEMETHODIMP CTritonDocument::GetCurMoniker (IMoniker** ppMoniker)
{
	if(!ppMoniker)
	{
		return E_POINTER;
	}
	*ppMoniker = NULL;
	if(!m_srMoniker)
	{
		return MK_E_UNAVAILABLE;
	}
	return m_srMoniker.CopyTo(ppMoniker);
}

IFACEMETHODIMP CTritonDocument::GetSizeMax (ULARGE_INTEGER* pcbSize)
{
	if(!pcbSize)
	{
		return E_POINTER;
	}
	pcbSize->QuadPart = sizeof(WCHAR) + SysStringByteLen(m_bstrSource);
	return S_OK;
}

IFACEMETHODIMP CTritonDocument::InitNew ()
{
	return LoadPersisted(NULL, NULL);
}

IFACEMETHODIMP CTritonDocument::GetTypeInfoCount (UINT* count)
{
	return TritonTypeInfoCount(count);
}

IFACEMETHODIMP CTritonDocument::GetTypeInfo (UINT index, LCID, ITypeInfo** result)
{
	return TritonTypeInfo(__uuidof(DispHTMLDocument), index, result);
}

IFACEMETHODIMP CTritonDocument::GetIDsOfNames (REFIID iid, LPOLESTR* names, UINT count, LCID, DISPID* ids)
{
	HRESULT hr = TritonDispatchNames(__uuidof(DispHTMLDocument), iid, names, count, ids);
	if(DISP_E_UNKNOWNNAME == hr)
	{
		hr = TritonDispatchNames(__uuidof(IDocumentSelector), iid, names, count, ids);
	}
	return hr;
}

IFACEMETHODIMP CTritonDocument::Invoke (DISPID member, REFIID iid, LCID, WORD flags, DISPPARAMS* arguments,
	VARIANT* result, EXCEPINFO* exception, UINT* argumentError)
{
	HRESULT hr;
	static const IID interfaces[] = {__uuidof(IHTMLDocument2), __uuidof(IHTMLDocument3), __uuidof(IHTMLDocument5), __uuidof(IDocumentSelector)};
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	hr = TritonDispatchInvoke(static_cast<IHTMLDocument2*>(this), interfaces, ARRAYSIZE(interfaces),
		member, iid, flags, arguments, result, exception, argumentError);

Cleanup:
	return hr;
}

HRESULT CTritonDocumentRequest::GetUrl (BSTR* pbstrUrl)
{
	HRESULT hr;
	TStackRef<IMoniker> srMoniker;
	LPOLESTR pwzName = NULL;
	if(Content == m_eSource && SUCCEEDED(m_srContent.QueryInterface(&srMoniker)))
	{
		m_srMoniker.Attach(srMoniker.Detach());
		if(!m_srBindContext)
		{
			Check(CreateBindCtx(0, &m_srBindContext));
		}
		Check(m_srMoniker->GetDisplayName(m_srBindContext, NULL, &pwzName));
	}
	*pbstrUrl = SysAllocString(pwzName && *pwzName ? pwzName : (m_bstrUrl ? static_cast<BSTR>(m_bstrUrl) : c_wzBlankUrl));
	CheckAlloc(*pbstrUrl);
	hr = S_OK;

Cleanup:
	CoTaskMemFree(pwzName);
	return hr;
}

static HRESULT BufferDocument (ISequentialStream* pStream, CMemoryStream& stm, const ULONG_PTR* pnCurrentLoad, ULONG_PTR nLoad)
{
	HRESULT hr;
	BYTE rgbChunk[8192];
	ULONG cbRead;
	bool fEndOfStream;
	DWORD start = GetTickCount();
	do
	{
		CheckIfIgnore(*pnCurrentLoad != nLoad, E_ABORT);
		CheckIf(GetTickCount() - start >= TRITON_DOCUMENT_TIMEOUT_MS, HRESULT_FROM_WIN32(ERROR_TIMEOUT));
		cbRead = 0;
		Check(pStream->Read(rgbChunk, sizeof(rgbChunk), &cbRead));
		fEndOfStream = S_FALSE == hr;
		CheckIfIgnore(*pnCurrentLoad != nLoad, E_ABORT);
		CheckIf(cbRead > sizeof(rgbChunk), STG_E_READFAULT);
		CheckIf(cbRead > TRITON_MAX_INPUT_BYTES - stm.DataRemaining(), HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		if(cbRead)
		{
			ULONG cbWritten;
			Check(stm.Write(rgbChunk, cbRead, &cbWritten));
		}
	} while(cbRead && !fEndOfStream);
	hr = S_OK;

Cleanup:
	return hr;
}

HRESULT CTritonDocumentRequest::ReadSource (BSTR bstrUrl, BSTR* pbstrSource,
	const ULONG_PTR* pnCurrentLoad, ULONG_PTR nLoad)
{
	HRESULT hr;
	TStackRef<ISequentialStream> srStream;
	CMemoryStream stm;
	WCHAR wzContentType[256] = {0};

	if(Html == m_eSource)
	{
		hr = CopyBstr(m_bstrText, pbstrSource);
		goto Cleanup;
	}
	if(Url == m_eSource)
	{
		if(0 == lstrcmpiW(bstrUrl, c_wzBlankUrl))
		{
			hr = CopyBstr(NULL, pbstrSource);
			goto Cleanup;
		}
		if(TStrMatchLeftIChecked(bstrUrl, SLP(L"data:")))
		{
			Check(ReadTritonDataUrl(bstrUrl, stm, wzContentType, ARRAYSIZE(wzContentType)));
			hr = DecodeTritonHtml(stm.TGetReadPtr<BYTE>(), stm.DataRemaining(), wzContentType, pbstrSource);
			goto Cleanup;
		}
		if(TStrMatchLeftIChecked(bstrUrl, SLP(L"file:")))
		{
			WCHAR wzPath[MAX_PATH];
			DWORD cchPath = ARRAYSIZE(wzPath);
			TStackRef<IStream> srFile;
			Check(PathCreateFromUrlW(bstrUrl, wzPath, &cchPath, 0));
			CheckIf(PathIsUNCW(wzPath), E_NOTIMPL);
			Check(SHCreateStreamOnFileEx(wzPath, STGM_READ | STGM_SHARE_DENY_WRITE, FILE_ATTRIBUTE_NORMAL, FALSE, NULL, &srFile));
			srStream.Set(srFile);
		}
		else
		{
			Check(INET_E_UNKNOWN_PROTOCOL);
		}
	}
	else if(m_srMoniker)
	{
		Check(m_srMoniker->BindToStorage(m_srBindContext, NULL, IID_IStream, reinterpret_cast<PVOID*>(&srStream)));
	}
	else
	{
		Check(m_srContent.QueryInterface(&srStream));
	}
	CheckIf(!srStream, E_NOINTERFACE);
	Check(BufferDocument(srStream, stm, pnCurrentLoad, nLoad));
	Check(DecodeTritonHtml(stm.TGetReadPtr<BYTE>(), stm.DataRemaining(), wzContentType, pbstrSource));
	if(m_srMoniker)
	{
		// Canvas storage monikers can carry one trailing NUL.
		UINT cch = SysStringLen(*pbstrSource);
		if(cch && !(*pbstrSource)[cch - 1])
		{
			BSTR bstrTrimmed = SysAllocStringLen(*pbstrSource, cch - 1);
			SysFreeString(*pbstrSource);
			*pbstrSource = bstrTrimmed;
			CheckAlloc(bstrTrimmed);
		}
	}
	hr = S_OK;

Cleanup:
	srStream.Release();
	return hr;
}
