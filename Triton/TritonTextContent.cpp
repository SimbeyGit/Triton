#include <windows.h>
#include <oleauto.h>
#include <shlwapi.h>
#include "Library\Core\CoreDefs.h"
#include "Library\Core\StringCore.h"
#include "Library\Util\TextHelpers.h"
#include "Gumbo/gumbo.h"
#include "TritonTextContent.h"
#include "TritonHtmlDom.h"
#include "TritonSvg.h"

CTritonDomArena* CTritonTextContent::DomArena () const
{
	return static_cast<CTritonDomArena*>(static_cast<IUnknown*>(m_srDomArena));
}

static bool IsStyledElement (const GumboNode* pNode)
{
	return GUMBO_NODE_ELEMENT == pNode->type || GUMBO_NODE_TEMPLATE == pNode->type;
}

static HRESULT TritonUtf8ToBstr (PCSTR pcsz, UINT cb, BSTR* pbstr, UINT maxBytes)
{
	HRESULT hr;
	INT cch = 0;
	*pbstr = NULL;
	if(cb)
	{
		cch = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, pcsz, cb, NULL, 0);
		CheckIfGetLastError(!cch);
	}
	CheckIf(static_cast<UINT>(cch) > maxBytes / sizeof(WCHAR), HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
	*pbstr = SysAllocStringLen(NULL, cch);
	CheckAlloc(*pbstr);
	if(cch)
	{
		CheckIfGetLastError(!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, pcsz, cb, *pbstr, cch));
	}
	hr = S_OK;

Cleanup:
	return hr;
}

HRESULT TritonUtf8ToBstr (PCSTR pcsz, UINT cb, BSTR* pbstr)
{
	return TritonUtf8ToBstr(pcsz, cb, pbstr, MAXDWORD);
}

// Both native snapshots and the script bridge enumerate the stored keys.
// Named reads may additionally resolve aliases or effective presentation state.
HRESULT TritonStoredAttributeName (const GumboNode* node, UINT index, BSTR* name, UINT maxBytes)
{
	*name = NULL;
	if(!IsStyledElement(node) || index >= node->v.element.attributes.length)
	{
		return S_FALSE;
	}
	PCSTR key = static_cast<const GumboAttribute*>(node->v.element.attributes.data[index])->name;
	return TritonUtf8ToBstr(key, TStrLenChecked(key), name, maxBytes);
}

static HRESULT ReadAttribute (const GumboElement& element, PCSTR name, BSTR* pbstr)
{
	const GumboAttribute* pAttribute = gumbo_get_attribute(&element.attributes, name);
	return pAttribute ? TritonUtf8ToBstr(pAttribute->value, TStrLenChecked(pAttribute->value), pbstr) : S_OK;
}

static UINT ReadTableSpan (const GumboElement& element, PCSTR name, UINT limit, bool fAllowZero)
{
	const GumboAttribute* pAttribute = gumbo_get_attribute(&element.attributes, name);
	if(!pAttribute)
	{
		return 1;
	}
	PCSTR p = pAttribute->value;
	while(' ' == *p || '\t' == *p || '\r' == *p || '\n' == *p || '\f' == *p)
	{
		p++;
	}
	if('+' == *p)
	{
		p++;
	}
	if(*p < '0' || *p > '9')
	{
		return 1;
	}
	UINT value = 0;
	while(*p >= '0' && *p <= '9' && value < limit)
	{
		value = value * 10 + *p++ - '0';
	}
	return value || fAllowZero ? min(value, limit) : 1;
}

CTritonTextContent::CTritonTextContent (TritonCssMedia media) :
	m_pDocument(NULL),
	m_pDomTree(NULL),
	m_media(media),
	m_normalFlow(0),
	m_modalElement(-1),
	m_hasOpenDialogs(false),
	m_readingTopLayer(-1),
	m_disclosureStates(NULL),
	m_buildGuard(NULL),
	m_dialogView(NULL),
	m_fViewportQueries(false),
	m_fPointerRules(false),
	m_dependencies(0),
	m_hasDisclosures(false),
	m_hasImageNotices(false),
	m_hasWindowlessForms(false),
	m_hasButtonLabels(false),
	m_designMode(false),
	m_pointerState(),
	m_ichBlock(0),
	m_ichLine(0),
	m_iBlockStyle(0),
	m_cBlockMarker(0),
	m_iPendingSpace(-1),
	m_spaceDecorations(0),
	m_fLiteralSpace(false),
	m_iBody(-1),
	m_fTableFlow(false),
	m_fFilteredTableText(false),
	m_fAfterInlineBox(false)
{
}

CTritonTextContent::~CTritonTextContent ()
{
	for(sysint i = 0; i < m_freeOptions.Length(); ++i)
	{
		__delete m_freeOptions[i];
	}
	for(sysint i = 0; i < m_frames.Length(); i++)
	{
		__delete m_frames[i];
	}
	for(sysint i = 0; i < m_aInlineImages.Length(); i++)
	{
		__delete m_aInlineImages[i];
	}
	for(sysint i = 0; i < m_aElements.Length(); i++)
	{
		SysFreeString(m_aElements[i].bstrId);
		SysFreeString(m_aElements[i].bstrTag);
		SysFreeString(m_aElements[i].bstrClass);
		SysFreeString(m_aElements[i].bstrBackground);
		SysFreeString(m_aElements[i].bstrLabelFor);
		SysFreeString(m_aElements[i].bstrHref);
		SysFreeString(m_aElements[i].bstrTarget);
	}
}

HRESULT CTritonTextContent::Create (const GumboNode* pRoot, CTritonTextContent** ppContent, bool fQuirks, TritonCssMedia media,
	CTritonResources* pResources, PCWSTR base, FLOAT viewWidth, FLOAT viewHeight, const TritonPrintSelection* selection,
	const TritonCssPointerTargets* pointerTargets, const TritonDisclosureStates* disclosure, const CTritonTextContent* live,
	const TritonDialogView* dialogs, bool designMode, CTritonDomArena* guard, bool omitDialogs, ITritonProjectionStage* projection)
{
	HRESULT hr;
	TStackRef<CTritonTextContent> srContent;
	CTritonCssSheet sheet(fQuirks, media, viewWidth, viewHeight, pointerTargets);
	TritonDisclosureStates effective;
	TritonCssFormStates forms;
	sysint iNext = 0;
	INT nMarker = 1;
	srContent.Attach(__new CTritonTextContent(media));
	CheckAlloc(srContent);
	srContent->m_srResources.Set(pResources);
	srContent->m_buildGuard = guard;
	if(GUMBO_NODE_DOCUMENT == pRoot->type)
	{
		// A detached fragment needs native control records for retained COM
		// elements, but has no layout, stylesheet or browsing context.
		const GumboVector& children = pRoot->v.document.children;
		for(UINT i = 0; i < children.length; ++i)
		{
			Check(srContent->ReadStyles(static_cast<GumboNode*>(children.data[i]), -1));
		}
		srContent->m_buildGuard = NULL;
		*ppContent = srContent.Detach();
		hr = S_OK;
		goto Cleanup;
	}
	srContent->m_pBase = base;
	srContent->m_printSelection = selection;
	srContent->m_designMode = CssScreen == media && designMode;
	Check(ProjectTritonDisclosureStates(pRoot, disclosure, effective));
	srContent->m_hasDisclosures = effective.Length() != 0;
	sheet.SetDisclosureStates(&effective);
	sheet.SetDialogView(dialogs);
	srContent->m_dialogView = dialogs;
	srContent->m_disclosureStates = &effective;
	Check(sheet.Read(pRoot, pResources, base));
	Check(srContent->ReadStyles(pRoot, -1));
	if(srContent->m_srForms)
	{
		srContent->m_srForms->ResolveOwners(*srContent);
	}
	if(projection)
	{
		Check(projection->Prepare(live, srContent));
		live = NULL;
	}
	const CTritonTextContent* formSource = live ? live : static_cast<CTritonTextContent*>(srContent);
	if(formSource->m_srForms)
	{
		Check(formSource->CollectFormStates(forms));
		sheet.SetFormStates(&forms);
	}
	Check(srContent->ReadComputedStyles(sheet, omitDialogs));
	Check(srContent->ReadFlow(pRoot, iNext, 0, 0, 0, nMarker, sheet));
	Check(srContent->FinishBlock(0));
	srContent->m_normalFlow = srContent->m_aFlow.Length();
	for(sysint layer = 0; layer < srContent->m_pendingTopLayer.Length(); layer++)
	{
		iNext = srContent->m_pendingTopLayer[layer];
		srContent->m_readingTopLayer = iNext;
		Check(srContent->ReadFlow(srContent->m_aElements[iNext].node, iNext, 0, 0, 0, nMarker, sheet));
		Check(srContent->FinishBlock(0));
	}
	srContent->m_pendingTopLayer.Clear();
	srContent->m_readingTopLayer = -1;
	if(srContent->m_fTableFlow)
	{
		Check(srContent->FixTableFlow());
	}
	Check(srContent->m_graphemes.Build(srContent->GetText(), srContent->GetTextLength()));
	sheet.TakeBackgrounds(srContent->m_aBackgrounds, srContent->m_aStops);
	sheet.TakeStorage(srContent->m_cssStorage);
	srContent->m_fViewportQueries = sheet.HasViewportQueries();
	srContent->m_fPointerRules = sheet.HasPointerRules();
	srContent->m_dependencies = sheet.Dependencies();
	srContent->m_pBase = NULL;
	srContent->m_printSelection = NULL;
	srContent->m_disclosureStates = NULL;
	srContent->m_dialogView = NULL;
	srContent->m_buildGuard = NULL;
	*ppContent = srContent.Detach();

Cleanup:
	return hr;
}

// Logical payload of the primary native projections. Counts exclude spare
// vector capacity, allocator headers, resource caches and renderer objects.
SIZE_T CTritonTextContent::ProjectionPayload () const
{
	SIZE_T bytes = sizeof(*this) + m_stmText.DataRemaining() + m_stmMarkup.DataRemaining() +
		sizeof(TritonStyledElement) * m_aElements.Length() + sizeof(TritonTextBlock) * m_aBlocks.Length() +
		sizeof(TritonTextSpan) * m_aStyles.Length() + sizeof(TritonFlowItem) * m_aFlow.Length() +
		sizeof(TritonComputedStyle) * m_aAnonymousStyles.Length() + sizeof(TextOrigin) * m_aOrigins.Length() +
		sizeof(TritonBoundaryNode) * m_boundaries.Count() + m_cssStorage.Size();
	for(sysint i = 0; i < m_freeOptions.Length(); ++i)
	{
		bytes += m_freeOptions[i]->Payload();
	}
	if(m_srForms)
	{
		for(sysint i = 0; i < m_srForms->ControlCount(); ++i)
		{
			const TritonFormControl& field = m_srForms->Control(i);
			bytes += sizeof(field) + SysStringByteLen(field.value) + SysStringByteLen(field.defaultValue) + field.name.OverrideBytes();
			bytes += SysStringByteLen(field.customError);
			for(sysint j = 0; j < field.choices.Length(); ++j)
			{
				bytes += field.choices[j]->Payload();
			}
		}
		for(sysint i = 0; i < m_srForms->FormCount(); ++i)
		{
			const TritonForm& form = m_srForms->Form(i);
			bytes += sizeof(form) + form.name.OverrideBytes() + form.options.action.OverrideBytes() +
				form.options.method.OverrideBytes() + form.options.enctype.OverrideBytes() + form.options.target.OverrideBytes();
		}
	}
	return bytes;
}

bool CTritonTextContent::HasViewportQueries () const
{
	return m_fViewportQueries;
}

bool CTritonTextContent::HasPointerRules () const
{
	return m_fPointerRules;
}

bool CTritonTextContent::HasDisclosures () const
{
	return m_hasDisclosures;
}

bool CTritonTextContent::HasWindowlessForms () const
{
	return m_hasWindowlessForms;
}

bool CTritonTextContent::NeedsButtonLabelProjection (bool designMode) const
{
	return (m_hasButtonLabels || m_hasImageNotices) && m_designMode != designMode;
}

bool CTritonTextContent::ProjectsButtonLabel (sysint element) const
{
	const sysint field = m_aElements[element].iField;
	return m_designMode && field >= 0 && m_srForms->Control(field).element == element &&
		m_srForms->Control(field).fCaptionFromMarkup;
}

const TritonPointerState& CTritonTextContent::PointerState () const
{
	return m_pointerState;
}

VOID CTritonTextContent::SetPointerState (const TritonPointerState& state)
{
	m_pointerState = state;
}

TritonCssPointerTargets CTritonTextContent::ResolvePointerTargets (const TritonPointerState& state) const
{
	TritonCssPointerTargets targets = {};
	targets.focusVisible = state.focusVisible;
	for(sysint i = 0; i < m_aElements.Length() &&
		((state.hovered && !targets.hovered) || (state.active && !targets.active) || (state.focused && !targets.focused)); i++)
	{
		const TritonStyledElement& element = m_aElements[i];
		if(state.hovered && state.hovered == element.editId)
		{
			targets.hovered = element.node;
		}
		if(state.active && state.active == element.editId)
		{
			targets.active = element.node;
		}
		if(state.focused && state.focused == element.editId)
		{
			targets.focused = element.node;
		}
	}
	return targets;
}

VOID CTritonTextContent::ReplacePresentation (CTritonTextContent& next)
{
	Assert(m_aElements.Length() == next.m_aElements.Length());
	for(sysint i = 0; i < m_aElements.Length(); i++)
	{
		next.m_aElements[i].object = m_aElements[i].object;
		next.m_aElements[i].editId = m_aElements[i].editId;
		if(next.m_aElements[i].dialogMode == m_aElements[i].dialogMode)
		{
			CopyMemory(next.m_aElements[i].scrollOffset, m_aElements[i].scrollOffset, sizeof(m_aElements[i].scrollOffset));
		}
		m_aElements[i].object = NULL;
	}
	SwapPresentation(next);
}

VOID CTritonTextContent::SwapPresentation (CTritonTextContent& next)
{
	// Computed lengths, templates and custom properties belong to the styles.
	m_cssStorage.Swap(next.m_cssStorage);
	m_stmText.Swap(next.m_stmText);
	m_stmMarkup.Swap(next.m_stmMarkup);
	m_aElements.Swap(next.m_aElements);
	m_aBlocks.Swap(next.m_aBlocks);
	m_aStyles.Swap(next.m_aStyles);
	m_aFlow.Swap(next.m_aFlow);
	m_aAnonymousStyles.Swap(next.m_aAnonymousStyles);
	m_aBackgrounds.Swap(next.m_aBackgrounds);
	m_aStops.Swap(next.m_aStops);
	m_aInlineImages.Swap(next.m_aInlineImages);
	m_aOrigins.Swap(next.m_aOrigins);
	m_aCollapsedSpaces.Swap(next.m_aCollapsedSpaces);
	m_aSpaceSources.Swap(next.m_aSpaceSources);
	m_aTextMarkup.Swap(next.m_aTextMarkup);
	m_graphemes.Swap(next.m_graphemes);
	SwapData(m_fViewportQueries, next.m_fViewportQueries);
	SwapData(m_fPointerRules, next.m_fPointerRules);
	SwapData(m_dependencies, next.m_dependencies);
	SwapData(m_hasDisclosures, next.m_hasDisclosures);
	SwapData(m_hasImageNotices, next.m_hasImageNotices);
	SwapData(m_normalFlow, next.m_normalFlow);
	SwapData(m_modalElement, next.m_modalElement);
	SwapData(m_hasOpenDialogs, next.m_hasOpenDialogs);
	SwapData(m_hasWindowlessForms, next.m_hasWindowlessForms);
	SwapData(m_hasButtonLabels, next.m_hasButtonLabels);
	SwapData(m_designMode, next.m_designMode);
	SwapData(m_pointerState, next.m_pointerState);
	SwapData(m_iBody, next.m_iBody);
	IUnknown* arena = m_srDomArena.Detach();
	m_srDomArena.Attach(next.m_srDomArena.Detach());
	next.m_srDomArena.Attach(arena);
	SwapData(m_pDomTree, next.m_pDomTree);
}

VOID CTritonTextContent::SetDocument (CTritonDocument* document)
{
	m_pDocument = document;
}

CTritonDocument* CTritonTextContent::Document () const
{
	return m_pDocument;
}

GumboInternalOutput* CTritonTextContent::DomTree () const
{
	return m_pDomTree;
}

sysint CTritonTextContent::FindDomElement (const GumboInternalNode* node) const
{
	for(sysint i = 0; i < m_aElements.Length(); i++)
	{
		if(m_aElements[i].node == node)
		{
			return i;
		}
	}
	return -1;
}

sysint CTritonTextContent::ElementCount () const
{
	return m_aElements.Length();
}

VOID CTritonTextContent::SetElementObject (sysint index, IHTMLElement* object)
{
	m_aElements[index].object = object;
}

VOID CTritonTextContent::SetEditId (sysint index, ULONG id)
{
	m_aElements[index].editId = id;
}

TritonFormOption& CTritonTextContent::Option (sysint element) const
{
	const TritonStyledElement& entry = m_aElements[element];
	return entry.iField < 0 ? *m_freeOptions[entry.iOption] : *m_srForms->Control(entry.iField).choices[entry.iOption];
}

HRESULT CTritonTextContent::CopyLiveFormState (CTritonTextContent& next, const TArray<sysint>& mapping, bool forPrint) const
{
	HRESULT hr = S_OK;
	if((m_srForms || m_freeOptions.Length()) && (next.m_srForms || next.m_freeOptions.Length()))
	{
		for(sysint i = 0; i < mapping.Length(); i++)
		{
			// Only a surviving live node owns its runtime defaults. Editor
			// mappings can pair different nodes, even when their IDs match.
			const sysint index = mapping[i];
			const bool same = index >= 0 && m_aElements[i].node == next.m_aElements[index].node;
			Check(CopyLiveControl(next, i, index, forPrint ? PrintValues : (same ? PreserveIdentity : CopyValues)));
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonTextContent::CopyLiveControl (CTritonTextContent& next, sysint i, sysint index, FormStateCopy mode) const
{
	HRESULT hr = S_OK;
	const bool forPrint = PrintValues == mode;
	CheckIfIgnore(index < 0, S_OK);
	const TritonStyledElement& before = m_aElements[i];
	const TritonStyledElement& after = next.m_aElements[index];
	if(before.iOption >= 0 && after.iOption >= 0)
	{
		const TritonFormOption& original = Option(i);
		TritonFormOption& option = next.Option(index);
		option.fSelected = original.fSelected;
		if(PreserveIdentity == mode && before.iField >= 0 && after.iField >= 0)
		{
			const TritonFormControl& old = m_srForms->Control(before.iField);
			TritonFormControl& field = next.m_srForms->Control(after.iField);
			if(m_aElements[old.element].node == next.m_aElements[field.element].node)
			{
				if(old.choiceCursor == before.iOption)
				{
					field.choiceCursor = after.iOption;
				}
				if(old.choiceAnchor == before.iOption)
				{
					field.choiceAnchor = after.iOption;
				}
			}
		}
		if(!forPrint)
		{
			Check(option.value.CopyOverride(original.value));
		}
		if(PreserveIdentity == mode && original.fDefaultSelectedOverride)
		{
			option.fDefaultSelectedOverride = true;
			option.fDefaultSelected = original.fDefaultSelected;
		}
		goto Cleanup;
	}
	CheckIfIgnore(!m_srForms || !next.m_srForms, S_OK);
	if(PreserveIdentity == mode && before.iForm >= 0 && after.iForm >= 0)
	{
		Check(next.m_srForms->CopyFormOverrides(after.iForm, m_srForms->Form(before.iForm)));
	}
	if(before.iField < 0 || after.iField < 0)
	{
		goto Cleanup;
	}
	const TritonFormControl& oldField = m_srForms->Control(before.iField);
	TritonFormControl& field = next.m_srForms->Control(after.iField);
	// Recompute inherited disabled state in the new tree. Only explicit
	// property writes should take precedence over newly parsed attributes.
	if(!forPrint && before.iOption < 0 && after.iOption < 0)
	{
		if(PreserveIdentity == mode)
		{
			Check(field.name.CopyOverride(oldField.name));
			Check(field.defaultValue.CopyOverride(oldField.defaultValue));
			// A heading or disabled-state edit keeps the list scrolled to the same row.
			if(field.IsListBox() && oldField.IsListBox() && field.choiceRows.Length() == oldField.choiceRows.Length())
			{
				field.choiceFirstRow = oldField.choiceFirstRow;
			}
			if(oldField.customError)
			{
				BSTR message = SysAllocStringLen(oldField.customError, SysStringLen(oldField.customError));
				CheckAlloc(message);
				field.customError.Attach(message);
			}
			if(oldField.fDefaultCheckedOverride)
			{
				field.fDefaultCheckedOverride = true;
				field.fDefaultChecked = oldField.fDefaultChecked;
			}
		}
		if(oldField.fDisabledOverride)
		{
			field.SetDisabled(oldField.fOwnDisabled);
		}
		if(oldField.fReadOnlyOverride)
		{
			field.fReadOnlyOverride = true;
			field.fReadOnly = oldField.fReadOnly;
		}
	}
	if(!forPrint && (next.m_buildGuard || (next.DomArena() && next.DomArena()->owner && next.DomArena()->owner->guard)) &&
		(oldField.kind == TritonFormControl::Checkbox || oldField.kind == TritonFormControl::Radio) &&
		(field.kind == TritonFormControl::Checkbox || field.kind == TritonFormControl::Radio))
	{
		field.fChecked = oldField.fChecked;
		field.fIndeterminate = oldField.fIndeterminate;
	}
	else if(oldField.kind == field.kind && 0 == lstrcmpW(oldField.type, field.type))
	{
		const bool omitFile = forPrint && TritonFormControl::File == oldField.kind;
		const UINT length = omitFile ? 0 : SysStringLen(oldField.value);
		const bool mask = forPrint && TritonFormControl::Password == oldField.kind;
		BSTR value = SysAllocStringLen(mask || omitFile ? NULL : static_cast<BSTR>(oldField.value), length);
		CheckAlloc(value);
		if(mask)
		{
			for(UINT j = 0; j < length; j++)
			{
				value[j] = 0x2022;
			}
		}
		if(forPrint)
		{
			field.fDisabled = oldField.fDisabled;
			field.fReadOnly = oldField.fReadOnly;
		}
		field.value.Attach(value);
		if(!forPrint && oldField.filePath)
		{
			BSTR file = SysAllocStringLen(oldField.filePath, SysStringLen(oldField.filePath));
			CheckAlloc(file);
			field.filePath.Attach(file);
		}
		if(!forPrint && oldField.changeBaseline)
		{
			BSTR baseline = SysAllocStringLen(oldField.changeBaseline, SysStringLen(oldField.changeBaseline));
			CheckAlloc(baseline);
			field.changeBaseline.Attach(baseline);
		}
		field.selectionStart = oldField.selectionStart;
		field.selectionEnd = oldField.selectionEnd;
		field.selectionBackward = oldField.selectionBackward;
		field.textTrailing = oldField.textTrailing;
		field.fChecked = oldField.fChecked;
		field.fIndeterminate = oldField.fIndeterminate;
	}

Cleanup:
	return hr;
}

static bool IsFrameTokenSpace (CHAR ch)
{
	return ' ' == ch || '\t' == ch || '\r' == ch || '\n' == ch || '\f' == ch;
}

TritonInlineFrame::TritonInlineFrame () : element(-1), control(NULL), sandboxed(false), allowForms(false)
{
}

HRESULT CTritonTextContent::ReadFrame (const GumboNode* pNode, sysint index, sysint* pIndex)
{
	HRESULT hr = S_OK;
	TritonInlineFrame* pFrame = NULL;
	CheckIfIgnore(m_frames.Length() >= 32, S_FALSE);
	pFrame = __new TritonInlineFrame;
	CheckAlloc(pFrame);
	pFrame->element = index;
	const GumboElement& element = pNode->v.element;
	Check(ReadAttribute(element, "src", &pFrame->src));
	Check(ReadAttribute(element, "srcdoc", &pFrame->srcdoc));
	Check(ReadAttribute(element, "name", &pFrame->name));
	Check(ReadAttribute(element, "width", &pFrame->width));
	Check(ReadAttribute(element, "height", &pFrame->height));
	Check(ReadAttribute(element, "scrolling", &pFrame->scrolling));
	const GumboAttribute* sandbox = gumbo_get_attribute(&element.attributes, "sandbox");
	if(sandbox)
	{
		pFrame->sandboxed = true;
		PCSTR token = sandbox->value;
		while(*token)
		{
			while(*token && IsFrameTokenSpace(*token))
			{
				token++;
			}
			PCSTR end = token;
			while(*end && !IsFrameTokenSpace(*end))
			{
				end++;
			}
			if(end - token == StaticLength("allow-forms") && 0 == StrCmpNIA(token, "allow-forms", end - token))
			{
				pFrame->allowForms = true;
			}
			token = end;
		}
	}
	Check(m_frames.Append(pFrame));
	*pIndex = m_frames.Length() - 1;
	pFrame = NULL;

Cleanup:
	SafeDelete(pFrame);
	return hr;
}

HRESULT CTritonTextContent::ReadStyles (const GumboNode* pNode, sysint iParent)
{
	HRESULT hr = S_OK;
	TritonStyledElement record;
	ZeroMemory(&record, sizeof(record));
	CheckIf(m_buildGuard && !m_buildGuard->Permitted(), E_ABORT);
		record.node = const_cast<GumboNode*>(pNode);
	record.iImage = -1;
	record.iForm = -1;
	record.iField = -1;
	record.iOption = -1;
	record.iFrame = -1;
	record.iSummary = -1;
	if(IsStyledElement(pNode))
	{
		const GumboElement& element = pNode->v.element;
		sysint iElement = m_aElements.Length();
		record.iParent = iParent;
		record.tag = element.tag;
		record.nameSpace = element.tag_namespace;
		record.sourceStart = element.original_tag.length ? element.start_pos.offset : UINT_MAX;
		record.dialogMode = TritonDialogPresentation(pNode, m_dialogView);
		record.disclosureOpen = IsTritonDetails(pNode) && TritonDetailsOpen(pNode, m_disclosureStates);
		Check(ReadAttribute(element, "id", &record.bstrId));
		Check(ReadAttribute(element, "class", &record.bstrClass));
		Check(ReadAttribute(element, "bgcolor", &record.bstrBackground));
		if(GUMBO_NAMESPACE_HTML == element.tag_namespace && GUMBO_TAG_LABEL == element.tag)
		{
			Check(ReadAttribute(element, "for", &record.bstrLabelFor));
		}
		if(GUMBO_NAMESPACE_HTML == element.tag_namespace)
		{
			if(GUMBO_TAG_IFRAME == element.tag)
			{
				Check(ReadFrame(pNode, iElement, &record.iFrame));
			}
			else if(GUMBO_TAG_A == element.tag)
			{
				Check(ReadAttribute(element, "href", &record.bstrHref));
				Check(ReadAttribute(element, "target", &record.bstrTarget));
			}
			else if(GUMBO_TAG_BASE == element.tag && !m_baseTarget)
			{
				Check(ReadAttribute(element, "target", &m_baseTarget));
			}
		}
		if(GUMBO_TAG_UNKNOWN == element.tag)
		{
			GumboStringPiece name = element.original_tag;
			gumbo_tag_from_original_text(&name);
			Check(TritonUtf8ToBstr(name.data, static_cast<UINT>(name.length), &record.bstrTag));
		}
		Check(m_aElements.Append(record));
		record.bstrId = NULL;
		record.bstrTag = NULL;
		record.bstrClass = NULL;
		record.bstrBackground = NULL;
		record.bstrLabelFor = NULL;
		record.bstrHref = NULL;
		record.bstrTarget = NULL;
		if(GUMBO_NAMESPACE_HTML == element.tag_namespace &&
			(GUMBO_TAG_FORM == element.tag || GUMBO_TAG_INPUT == element.tag || GUMBO_TAG_TEXTAREA == element.tag ||
				GUMBO_TAG_SELECT == element.tag || GUMBO_TAG_BUTTON == element.tag))
		{
			if(!m_srForms)
			{
				m_srForms.Attach(__new CTritonForms);
				CheckAlloc(m_srForms);
			}
			if(GUMBO_TAG_FORM == element.tag)
			{
				Check(m_srForms->AddForm(pNode, iElement, &m_aElements[iElement].iForm));
			}
			else
			{
				sysint owner = iParent;
				while(owner >= 0 && m_aElements[owner].iForm < 0)
				{
					owner = m_aElements[owner].iParent;
				}
				Check(m_srForms->AddControl(pNode, iElement, owner >= 0 ? m_aElements[owner].iForm : -1,
					&m_aElements[iElement].iField));
				const sysint field = m_aElements[iElement].iField;
				m_hasWindowlessForms |= field >= 0 && m_srForms->Control(field).IsWindowless();
				m_hasButtonLabels |= field >= 0 && m_srForms->Control(field).fCaptionFromMarkup;
			}
		}
		if(m_srForms && GUMBO_NAMESPACE_HTML == element.tag_namespace && GUMBO_TAG_OPTION == element.tag)
		{
			for(sysint parent = iParent; parent >= 0; parent = m_aElements[parent].iParent)
			{
				sysint iField = m_aElements[parent].iField;
				if(iField >= 0 && TritonFormControl::Select == m_srForms->Control(iField).kind)
				{
					TritonFormControl& select = m_srForms->Control(iField);
					for(sysint i = 0; i < select.choices.Length(); i++)
					{
						TritonFormOption& option = *select.choices[i];
						if(option.pSource == pNode)
						{
							option.pSource = NULL;
							option.element = iElement;
							m_aElements[iElement].iField = iField;
							m_aElements[iElement].iOption = i;
							break;
						}
					}
					break;
				}
			}
		}
		if(GUMBO_NAMESPACE_HTML == element.tag_namespace && GUMBO_TAG_OPTION == element.tag &&
			m_aElements[iElement].iField < 0)
		{
			TritonFormOption* option = __new TritonFormOption;
			CheckAlloc(option);
			hr = m_freeOptions.Append(option);
			if(FAILED(hr))
			{
				__delete option;
				goto Cleanup;
			}
			Check(option->Read(pNode, false));
			option->element = iElement;
			m_aElements[iElement].iOption = m_freeOptions.Length() - 1;
		}
		if(iParent == 0 && (GUMBO_TAG_BODY == element.tag || GUMBO_TAG_FRAMESET == element.tag))
		{
			m_iBody = iElement;
		}
		const GumboNode* summary = TritonSummary(pNode);
		for(UINT i = 0; i < element.children.length; i++)
		{
			const GumboNode* child = static_cast<const GumboNode*>(element.children.data[i]);
			if(child == summary)
			{
				m_aElements[iElement].iSummary = m_aElements.Length();
			}
			Check(ReadStyles(child, iElement));
		}
		m_aElements[iElement].iAfter = m_aElements.Length();
	}

Cleanup:
	SysFreeString(record.bstrId);
	SysFreeString(record.bstrTag);
	SysFreeString(record.bstrClass);
	SysFreeString(record.bstrBackground);
	SysFreeString(record.bstrLabelFor);
	SysFreeString(record.bstrHref);
	SysFreeString(record.bstrTarget);
	return hr;
}

HRESULT CTritonTextContent::CollectFormStates (TritonCssFormStates& states) const
{
	HRESULT hr = S_OK;
	CTritonFormValidation validation(m_srForms);
	for(sysint i = 0; i < m_srForms->ControlCount(); ++i)
	{
		const TritonFormControl& field = m_srForms->Control(i);
		const ULONG_PTR key = reinterpret_cast<ULONG_PTR>(m_aElements[field.element].node);
		TritonControlValidity validity;
		Check(validation.Evaluate(i, validity));
		UINT state = CssFormControl | (field.fDisabled ? CssFormDisabled : 0) | (field.fChecked ? CssFormChecked : 0) |
			(field.fIndeterminate ? CssFormIndeterminate : 0) | (field.IsSimple() ? CssFormSimple : 0) | (field.IsPicker() ? CssFormPicker : 0) |
			(field.IsChoice() ? CssFormChoice : 0) | (TritonFormControl::Radio == field.kind ? CssFormRadio : 0);
		if(field.fRequired && field.SupportsValidation())
		{
			state |= CssFormRequired;
		}
		if(validity.eligible)
		{
			state |= validity.reasons ? CssFormInvalid : CssFormValid;
		}
		if(field.IsText())
		{
			state |= CssFormText;
			state |= !SysStringLen(field.value) && SysStringLen(field.placeholder) ? CssFormPlaceholder : 0;
		}
		if((field.IsText() || TritonFormControl::Date == field.kind) && (field.fReadOnly || field.fDisabled))
		{
			state |= CssFormReadOnly;
		}
		Check(states.Add(key, state));
		if(TritonFormControl::Select == field.kind)
		{
			for(sysint option = 0; option < field.choices.Length(); ++option)
			{
				const TritonFormOption& choice = *field.choices[option];
				if(choice.element >= 0)
				{
					const UINT optionState = CssFormControl | ((field.fDisabled || choice.fDisabled) ? CssFormDisabled : 0) |
						(choice.fSelected ? CssFormChecked : 0);
					Check(states.Add(reinterpret_cast<ULONG_PTR>(m_aElements[choice.element].node), optionState));
				}
			}
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonTextContent::ReadComputedStyles (CTritonCssSheet& sheet, bool omitDialogs)
{
	HRESULT hr = S_OK;
	for(sysint i = 0; i < m_aElements.Length(); ++i)
	{
		CheckIf(m_buildGuard && !m_buildGuard->Permitted(), E_ABORT);
		TritonStyledElement& entry = m_aElements[i];
		const GumboElement& element = entry.node->v.element;
		sysint parent = entry.iParent;
		const bool selectedDialog = m_printSelection && i < m_printSelection->selectedDialogs.Length() &&
			m_printSelection->selectedDialogs[i];
		Check(sheet.Compute(entry.node, parent < 0 ? NULL : &m_aElements[parent].style,
			parent < 0 ? 16.0f : m_aElements[0].style.fontSize, entry.style, CssElementPart, selectedDialog));
		if(omitDialogs && IsTritonDialog(entry.node))
		{
			entry.style.display = CssNone;
		}
		if(CssTableCell == entry.style.display)
		{
			entry.cTableColumns = ReadTableSpan(element, "colspan", 1000, false);
			entry.cTableRows = ReadTableSpan(element, "rowspan", 65534, true);
		}
		else if(CssTableColumn == entry.style.display || CssTableColumnGroup == entry.style.display)
		{
			entry.cTableColumns = ReadTableSpan(element, "span", 1000, false);
		}
	}

Cleanup:
	return hr;
}

PCWSTR CTritonTextContent::GetText () const
{
	return reinterpret_cast<PCWSTR>(m_stmText.GetReadPtr());
}

UINT CTritonTextContent::GetTextLength () const
{
	const UINT units = m_stmText.TDataRemaining<WCHAR>();
	return units && m_aBlocks[m_aBlocks.Length() - 1].logicalBreak ? units - 1 : units;
}

UINT CTritonTextContent::SnapTextOffset (UINT offset, bool fForward) const
{
	return m_graphemes.Snap(offset, fForward);
}

UINT CTritonTextContent::MoveTextOffset (UINT offset, bool fForward) const
{
	return m_graphemes.Move(offset, fForward);
}

TritonDomPosition CTritonTextContent::MapTextPosition (UINT offset, bool fTrailing) const
{
	TritonDomPosition position = {m_iBody, UINT_MAX, 0};
	offset = min(offset, GetTextLength());
	sysint lo = 0;
	sysint hi = m_aOrigins.Length();
	UINT ich = fTrailing && offset ? offset - 1 : offset;
	while(lo < hi)
	{
		sysint i = lo + (hi - lo) / 2;
		const TextOrigin& origin = m_aOrigins[i];
		if(ich < origin.ichText)
		{
			hi = i;
		}
		else if(ich - origin.ichText >= origin.cchText)
		{
			lo = i + 1;
		}
		else
		{
			position = origin.dom;
			position.ichNode += offset - origin.ichText;
			break;
		}
	}
	return position;
}

TritonCssMedia CTritonTextContent::GetMedia () const
{
	return m_media;
}

const TritonSpaceSource* CTritonTextContent::CollapsedSpaceAt (UINT offset, sysint& count) const
{
	sysint first = 0;
	sysint last = m_aCollapsedSpaces.Length();
	while(first < last)
	{
		sysint middle = first + (last - first) / 2;
		const CollapsedSpace& space = m_aCollapsedSpaces[middle];
		if(offset < space.ichText)
		{
			last = middle;
		}
		else if(offset > space.ichText)
		{
			first = middle + 1;
		}
		else
		{
			count = space.count;
			return &m_aSpaceSources[space.first];
		}
	}
	count = 0;
	return NULL;
}

bool CTritonTextContent::SpaceSourceRange (const TritonSpaceSource& source, TritonBoundaryRange& range) const
{
	TextMarkup markup;
	if(UINT_MAX == source.dom.sourceByte || source.dom.iElement < 0 ||
		m_aElements[source.dom.iElement].style.fVisibilityHidden ||
		S_OK != m_aTextMarkup.Find(source.dom.sourceByte, &markup))
	{
		return false;
	}
	sysint index = m_boundaries.Find(markup.node);
	if(index < 0)
	{
		return false;
	}
	const TritonBoundaryNode& node = m_boundaries.Entry(index);
	if(!node.text || source.dom.ichNode > node.textLength || source.length > node.textLength - source.dom.ichNode)
	{
		return false;
	}
	TritonBoundary first = {node.id, source.dom.ichNode, 0, 0};
	range.first = first;
	range.last = first;
	range.last.offset += source.length;
	return true;
}

UINT CTritonTextContent::FindTextPosition (const TritonDomPosition& position, UINT fallback) const
{
	for(sysint i = 0; i < m_aOrigins.Length(); i++)
	{
		const TextOrigin& origin = m_aOrigins[i];
		if((position.iElement < 0 || origin.dom.iElement == position.iElement) && origin.dom.sourceByte == position.sourceByte &&
			origin.dom.ichNode <= position.ichNode && position.ichNode - origin.dom.ichNode <= origin.cchText)
		{
			return origin.ichText + (position.ichNode - origin.dom.ichNode);
		}
	}
	return UINT_MAX == fallback ? UINT_MAX : min(fallback, GetTextLength());
}

const TArray<TritonTextBlock>& CTritonTextContent::GetBlocks () const
{
	return m_aBlocks;
}

const TArray<TritonTextSpan>& CTritonTextContent::GetStyles () const
{
	return m_aStyles;
}

const TArray<TritonFlowItem>& CTritonTextContent::GetFlow () const
{
	return m_aFlow;
}

const TritonComputedStyle& CTritonTextContent::GetFlowStyle (const TritonFlowItem& item) const
{
	return item.index < 0 ? m_aAnonymousStyles[-item.index - 1] : m_aElements[item.index].style;
}

const TritonComputedStyle& CTritonTextContent::GetSpanStyle (const TritonTextSpan& span) const
{
	return span.partStyle < 0 ? m_aElements[span.iElement].style : m_aAnonymousStyles[span.partStyle];
}

CTritonResources* CTritonTextContent::Resources () const
{
	return m_srResources;
}

const TritonResource& CTritonTextContent::Image (sysint index) const
{
	return index < -1 ? *m_aInlineImages[-index - 2] : m_srResources->Get(index);
}

CTritonForms* CTritonTextContent::Forms () const
{
	return m_srForms;
}

sysint CTritonTextContent::FrameCount () const
{
	return m_frames.Length();
}

TritonInlineFrame& CTritonTextContent::Frame (sysint index) const
{
	return *m_frames[index];
}

PCWSTR CTritonTextContent::BaseTarget () const
{
	return m_baseTarget;
}

sysint CTritonTextContent::LinkElement (sysint element) const
{
	for(sysint i = element; i >= 0; i = m_aElements[i].iParent)
	{
		if(m_aElements[i].bstrHref)
		{
			return i;
		}
	}
	return -1;
}

const TritonBackgroundLayer& CTritonTextContent::Background (sysint index) const
{
	return m_aBackgrounds[index];
}

const TArray<TritonGradientStop>& CTritonTextContent::GradientStops () const
{
	return m_aStops;
}

const TritonStyledElement& CTritonTextContent::GetElement (sysint iElement) const
{
	return m_aElements[iElement];
}

sysint CTritonTextContent::FindId (BSTR bstrId) const
{
	UINT cch = SysStringLen(bstrId);
	if(cch)
	{
		for(sysint i = 0; i < m_aElements.Length(); i++)
		{
			BSTR bstrCurrent = m_aElements[i].bstrId;
			if(cch == SysStringLen(bstrCurrent) && 0 == memcmp(bstrId, bstrCurrent, cch * sizeof(WCHAR)))
			{
				return i;
			}
		}
	}
	return -1;
}

sysint CTritonTextContent::FindAnchor (BSTR name) const
{
	sysint target = FindId(name);
	UINT length = SysStringLen(name);
	if(target < 0 && length)
	{
		for(sysint i = 0; i < m_aElements.Length(); ++i)
		{
			const TritonStyledElement& entry = m_aElements[i];
			if(GUMBO_NAMESPACE_HTML == entry.nameSpace && GUMBO_TAG_A == entry.tag && entry.node)
			{
				CStackBSTR value;
				if(SUCCEEDED(ReadAttribute(entry.node->v.element, "name", &value)) && length == value.Length() &&
					0 == memcmp(name, static_cast<BSTR>(value), length * sizeof(WCHAR)))
				{
					target = i;
					break;
				}
			}
		}
	}
	return target;
}

sysint CTritonTextContent::FormLabelControl (sysint element) const
{
	if(!m_srForms)
	{
		return -1;
	}
	for(sysint i = element; i >= 0; i = m_aElements[i].iParent)
	{
		const TritonStyledElement& label = m_aElements[i];
		if(GUMBO_TAG_LABEL == label.tag)
		{
			if(label.bstrLabelFor)
			{
				sysint target = FindId(label.bstrLabelFor);
				if(target >= 0 && m_aElements[target].iOption < 0)
				{
					return m_aElements[target].iField;
				}
			}
			else
			{
				for(sysint child = i + 1; child < label.iAfter; child++)
				{
					sysint field = m_aElements[child].iField;
					if(field >= 0 && TritonFormControl::Hidden != m_srForms->Control(field).kind)
					{
						return field;
					}
				}
			}
			break;
		}
	}
	return -1;
}

sysint CTritonTextContent::FormControlAt (sysint element, sysint* label) const
{
	if(label)
	{
		*label = -1;
	}
	if(m_srForms)
	{
		for(sysint i = element; i >= 0; i = m_aElements[i].iParent)
		{
			const TritonStyledElement& entry = m_aElements[i];
			if(entry.bstrHref || entry.iFrame >= 0 || (entry.iField >= 0 && entry.iOption >= 0))
			{
				break;
			}
			if(entry.iField >= 0)
			{
				return entry.iField;
			}
			if(GUMBO_TAG_LABEL == entry.tag && GUMBO_NAMESPACE_HTML == entry.nameSpace)
			{
				if(label)
				{
					*label = i;
				}
				return FormLabelControl(i);
			}
		}
	}
	return -1;
}

sysint CTritonTextContent::GetBodyIndex () const
{
	return m_iBody;
}

VOID CTritonTextContent::SetElementMarkup (sysint iElement, ULONG start, ULONG innerStart, ULONG innerEnd, ULONG end)
{
	m_aElements[iElement].cbMarkupStart = start;
	m_aElements[iElement].cbInnerStart = innerStart;
	m_aElements[iElement].cbInnerEnd = innerEnd;
	m_aElements[iElement].cbMarkupEnd = end;
}

HRESULT CTritonTextContent::AddTextMarkup (GumboNode* node, ULONG start, ULONG end, bool raw)
{
	TextMarkup entry = {start, end, raw, node};
	return m_aTextMarkup.UpdateOrAdd(node->v.text.start_pos.offset, entry, NULL);
}

VOID CTritonTextContent::SetMarkup (CMemoryStream& stm)
{
	stm.Swap(m_stmMarkup);
}

const CMemoryStream& CTritonTextContent::Markup () const
{
	return m_stmMarkup;
}

HRESULT CTritonTextContent::GetElementMarkup (sysint iElement, BSTR* pbstrMarkup, bool fInner)
{
	HRESULT hr;
	const TritonStyledElement& entry = m_aElements[iElement];
	ULONG start = fInner ? entry.cbInnerStart : entry.cbMarkupStart;
	ULONG end = fInner ? entry.cbInnerEnd : entry.cbMarkupEnd;
	CheckIf(!pbstrMarkup, E_POINTER);
	hr = TritonUtf8ToBstr(reinterpret_cast<PCSTR>(m_stmMarkup.GetReadPtr()) + start, end - start, pbstrMarkup);

Cleanup:
	return hr;
}

static ULONG AdvanceMarkupText (const BYTE* markup, ULONG start, ULONG end, UINT characters, bool raw)
{
	while(start < end && characters)
	{
		BYTE ch = markup[start++];
		characters--;
		if(!raw && '&' == ch)
		{
			while(start < end && ';' != markup[start++])
			{
			}
		}
		else
		{
			if(ch >= 0xf0 && characters)
			{
				characters--;
			}
			while(start < end && (markup[start] & 0xc0) == 0x80)
			{
				start++;
			}
		}
	}
	return start;
}

HRESULT CTritonTextContent::CollectTextMarkup (UINT start, UINT end, TArray<TritonTextMarkupSpan>& spans) const
{
	HRESULT hr = S_OK;
	const BYTE* markup = m_stmMarkup.GetReadPtr();
	for(sysint i = 0; i < m_aOrigins.Length(); i++)
	{
		const TextOrigin& origin = m_aOrigins[i];
		if(origin.ichText >= end)
		{
			break;
		}
		UINT left = max(start, origin.ichText);
		UINT right = min(end, origin.ichText + origin.cchText);
		TextMarkup text;
		if(left >= right || UINT_MAX == origin.dom.sourceByte || S_OK != m_aTextMarkup.Find(origin.dom.sourceByte, &text) || text.raw)
		{
			continue;
		}
		ULONG first = AdvanceMarkupText(markup, text.start, text.end, origin.dom.ichNode + left - origin.ichText, false);
		ULONG last = AdvanceMarkupText(markup, first, text.end, right - left, false);
		if(first < last)
		{
			sysint previous = spans.Length() - 1;
			if(previous >= 0 && spans[previous].source == origin.dom.sourceByte)
			{
				spans[previous].last = max(spans[previous].last, last);
			}
			else
			{
				TritonTextMarkupSpan span = {first, last, origin.dom.iElement, origin.dom.sourceByte};
				Check(spans.Append(span));
			}
		}
	}

Cleanup:
	return hr;
}

ULONG CTritonTextContent::TextMarkupOffset (UINT offset, bool fTrailing, sysint* element) const
{
	TritonDomPosition position = MapTextPosition(offset, fTrailing);
	*element = position.iElement >= 0 ? position.iElement : m_iBody;
	TextMarkup text;
	if(UINT_MAX != position.sourceByte && SUCCEEDED(m_aTextMarkup.Find(position.sourceByte, &text)))
	{
		return AdvanceMarkupText(reinterpret_cast<const BYTE*>(m_stmMarkup.GetReadPtr()), text.start, text.end, position.ichNode, text.raw);
	}
	const TritonStyledElement& entry = m_aElements[*element];
	if(GUMBO_TAG_BR == entry.tag)
	{
		*element = entry.iParent;
		return fTrailing ? entry.cbMarkupEnd : entry.cbMarkupStart;
	}
	if(UINT_MAX == position.sourceByte && offset && (fTrailing || (offset < GetTextLength() && GetText()[offset] == L'\n')))
	{
		return entry.cbInnerEnd;
	}
	return fTrailing && offset ? entry.cbInnerEnd : entry.cbInnerStart;
}

CTritonBoundaryIndex& CTritonTextContent::Boundaries ()
{
	return m_boundaries;
}

const CTritonBoundaryIndex& CTritonTextContent::Boundaries () const
{
	return m_boundaries;
}

TritonBoundary CTritonTextContent::ElementBoundary (sysint element, ELEMENT_ADJACENCY side) const
{
	sysint node = m_boundaries.Find(m_aElements[element].node);
	if(node < 0)
	{
		TritonBoundary empty = {0};
		return empty;
	}
	return m_boundaries.Adjacent(node, side);
}

TritonBoundary CTritonTextContent::BoundaryAtText (UINT offset, bool trailing) const
{
	if(m_iBody < 0 || m_boundaries.Find(m_aElements[m_iBody].node) < 0)
	{
		TritonBoundary empty = {0};
		return empty;
	}
	trailing = trailing || (offset && offset == GetTextLength());
	TritonDomPosition position = MapTextPosition(offset, trailing);
	TextMarkup text;
	if(position.sourceByte != UINT_MAX && S_OK == m_aTextMarkup.Find(position.sourceByte, &text))
	{
		sysint node = m_boundaries.Find(text.node);
		if(node >= 0)
		{
			const TritonBoundaryNode& entry = m_boundaries.Entry(node);
			TritonBoundary boundary = {entry.id, min(position.ichNode, entry.textLength), 0, 0};
			return boundary;
		}
	}
	sysint element;
	ULONG at = TextMarkupOffset(offset, trailing, &element);
	return m_boundaries.AtMarkup(m_stmMarkup.GetReadPtr(), at, trailing);
}

bool CTritonTextContent::MarkupAtBoundary (const TritonBoundary& boundary, ULONG& position) const
{
	return m_boundaries.ToMarkup(m_stmMarkup.GetReadPtr(), boundary, position);
}

UINT CTritonTextContent::TextAtBoundary (const TritonBoundary& boundary) const
{
	const TritonBoundaryNode* left = m_boundaries.Resolve(boundary.left);
	if(left && left->element >= 0)
	{
		const TritonStyledElement& element = m_aElements[left->element];
		if(CssInline == element.style.display && GUMBO_TAG_BR != element.tag && !IsAtomicElement(left->element))
		{
			// The outside edge of an inline wrapper shares the last text stop
			// inside it. Skip generated block separators in this projection.
			sysint begin = m_boundaries.Find(left->dom);
			for(sysint i = left->after; i-- > begin + 1;)
			{
				const TritonBoundaryNode& entry = m_boundaries.Entry(i);
				if(entry.text)
				{
					TritonDomPosition origin = {-1, entry.dom->v.text.start_pos.offset, entry.textLength};
					UINT offset = FindTextPosition(origin, UINT_MAX);
					if(offset != UINT_MAX)
					{
						return offset;
					}
				}
			}
		}
	}
	ULONG position;
	if(!MarkupAtBoundary(boundary, position))
	{
		return 0;
	}
	if(m_modalElement >= 0)
	{
		for(sysint element = BoundaryElement(boundary); element >= 0; element = m_aElements[element].iParent)
		{
			const TritonStyledElement& entry = m_aElements[element];
			if(entry.dialogMode >= TritonDialogFirstModal && entry.rendered)
			{
				const sysint index = m_boundaries.Find(entry.node);
				if(index >= 0)
				{
					const TritonBoundaryNode& owner = m_boundaries.Entry(index);
					return TextOffsetAtMarkup(position, owner.innerStart, owner.innerEnd);
				}
			}
		}
	}
	return TextOffsetAtMarkup(position);
}

sysint CTritonTextContent::BoundaryElement (const TritonBoundary& boundary) const
{
	const TritonBoundaryNode* node = m_boundaries.Resolve(boundary.node);
	while(node)
	{
		if(node->element >= 0)
		{
			return node->element;
		}
		node = node->parent >= 0 ? &m_boundaries.Entry(node->parent) : NULL;
	}
	return m_iBody;
}

bool CTritonTextContent::IsAtomicElement (sysint element) const
{
	const TritonStyledElement& node = m_aElements[element];
	return GUMBO_TAG_HR == node.tag || node.iImage != -1 || node.iFrame >= 0 || (node.iField >= 0 && !ProjectsButtonLabel(element));
}

sysint CTritonTextContent::AtomicNeighbor (const TritonBoundary& boundary, bool trailing, bool& after) const
{
	const TritonBoundaryNode* left = m_boundaries.Resolve(boundary.left);
	const TritonBoundaryNode* right = m_boundaries.Resolve(boundary.right);
	bool leftAtomic = left && left->element >= 0 && IsAtomicElement(left->element);
	bool rightAtomic = right && right->element >= 0 && IsAtomicElement(right->element);
	after = leftAtomic && (trailing || !rightAtomic);
	return after ? left->element : (rightAtomic ? right->element : -1);
}

UINT CTritonTextContent::TextOffsetAtMarkup (ULONG position, ULONG start, ULONG end) const
{
	const BYTE* markup = reinterpret_cast<const BYTE*>(m_stmMarkup.GetReadPtr());
	UINT last = ULONG_MAX == end ? GetTextLength() : 0;
	for(sysint i = 0; i < m_aOrigins.Length(); i++)
	{
		const TextOrigin& origin = m_aOrigins[i];
		if(UINT_MAX == origin.dom.sourceByte)
		{
			// A rendered BR owns a newline and two markup edges. Generated
			// block separators have no corresponding tag to step across.
			if(origin.dom.iElement < 0)
			{
				continue;
			}
			const TritonStyledElement& element = m_aElements[origin.dom.iElement];
			if(GUMBO_TAG_BR != element.tag || element.cbMarkupStart >= element.cbMarkupEnd ||
				element.cbMarkupStart < start || element.cbMarkupEnd > end)
			{
				continue;
			}
			if(position <= element.cbMarkupStart)
			{
				return origin.ichText;
			}
			last = origin.ichText + origin.cchText;
			if(position <= element.cbMarkupEnd)
			{
				return last;
			}
			continue;
		}
		TextMarkup text;
		if(FAILED(m_aTextMarkup.Find(origin.dom.sourceByte, &text)))
		{
			continue;
		}
		if(text.start < start || text.end > end)
		{
			continue;
		}
		last = origin.ichText + origin.cchText;
		if(position > text.end)
		{
			continue;
		}
		ULONG left = AdvanceMarkupText(markup, text.start, text.end, origin.dom.ichNode, text.raw);
		if(position <= left)
		{
			return origin.ichText;
		}
		UINT offset = origin.ichText;
		while(left < position && offset < origin.ichText + origin.cchText)
		{
			UINT units = left < text.end && markup[left] >= 0xf0 ? 2 : 1;
			left = AdvanceMarkupText(markup, left, text.end, units, text.raw);
			offset += units;
		}
		if(left >= position)
		{
			return min(offset, origin.ichText + origin.cchText);
		}
	}
	return last;
}

UINT CTritonTextContent::ProjectOrderedTextBoundary (const TritonBoundary& position, sysint& originIndex) const
{
	// Spell findings arrive in DOM order. Use their text-node offsets with the
	// existing projection, advancing past each origin at most once.
	const TritonBoundaryNode* node = m_boundaries.Resolve(position.node);
	if(node && node->text)
	{
		UINT source = node->dom->v.text.start_pos.offset;
		for(; originIndex < m_aOrigins.Length(); originIndex++)
		{
			const TextOrigin& origin = m_aOrigins[originIndex];
			if(origin.dom.sourceByte == source)
			{
				if(origin.dom.ichNode > position.offset)
				{
					break;
				}
				if(position.offset - origin.dom.ichNode <= origin.cchText)
				{
					return origin.ichText + position.offset - origin.dom.ichNode;
				}
			}
			else if(UINT_MAX != origin.dom.sourceByte)
			{
				TextMarkup projected;
				if(S_OK == m_aTextMarkup.Find(origin.dom.sourceByte, &projected) && projected.start > node->start)
				{
					break;
				}
			}
		}
	}
	return UINT_MAX;
}

VOID CTritonTextContent::TextBounds (sysint element, UINT& first, UINT& last) const
{
	const TritonStyledElement& entry = m_aElements[element];
	first = UINT_MAX;
	last = 0;
	for(sysint i = 0; i < m_aOrigins.Length(); i++)
	{
		const TextOrigin& origin = m_aOrigins[i];
		if(origin.dom.iElement >= element && origin.dom.iElement < entry.iAfter && UINT_MAX != origin.dom.sourceByte)
		{
			first = min(first, origin.ichText);
			last = max(last, origin.ichText + origin.cchText);
		}
	}
	if(UINT_MAX == first)
	{
		first = TextOffsetAtMarkup(entry.cbInnerStart);
		last = first;
	}
}

VOID CTritonTextContent::TextNodeBounds (UINT source, UINT& first, UINT& last) const
{
	first = UINT_MAX;
	last = 0;
	for(sysint i = 0; i < m_aOrigins.Length(); i++)
	{
		const TextOrigin& origin = m_aOrigins[i];
		if(origin.dom.sourceByte == source)
		{
			first = min(first, origin.ichText);
			last = max(last, origin.ichText + origin.cchText);
		}
	}
	if(UINT_MAX == first)
	{
		TextMarkup markup;
		first = S_OK == m_aTextMarkup.Find(source, &markup) ? TextOffsetAtMarkup(markup.start) : GetTextLength();
		last = first;
	}
}

static bool IsHtmlWhitespace (WCHAR wch)
{
	return L' ' == wch || L'\t' == wch || L'\n' == wch || L'\r' == wch || L'\f' == wch;
}

HRESULT CTritonTextContent::AppendUtf8 (PCSTR pcszText, sysint iStyle, UINT decorations, UINT sourceByte)
{
	HRESULT hr = S_OK;
	PWSTR pwzText = NULL;
	INT cchText;
	TritonCssWhitespace eSpace = m_aElements[iStyle].style.whiteSpace;
	if(*pcszText)
	{
		Check(Text::AllocateUnicodeFromCodePage(reinterpret_cast<const BYTE*>(pcszText),
			TStrLenChecked(pcszText), &pwzText, &cchText, CP_UTF8));
		for(INT i = 0; i < cchText;)
		{
			bool fPreserve = CssPre == eSpace || CssPreWrap == eSpace;
			if(!fPreserve && IsHtmlWhitespace(pwzText[i]))
			{
				INT start = i++;
				if(CssPreLine == eSpace && (L'\n' == pwzText[start] || L'\r' == pwzText[start]))
				{
					Check(AppendText(SLP(L"\n"), iStyle, decorations, sourceByte, start));
					ClearPendingSpace();
					m_fAfterInlineBox = false;
					continue;
				}
				while(i < cchText && IsHtmlWhitespace(pwzText[i]) &&
					(CssPreLine != eSpace || (L'\n' != pwzText[i] && L'\r' != pwzText[i])))
				{
					i++;
				}
				TritonSpaceSource source = {{iStyle, sourceByte, static_cast<UINT>(start)}, static_cast<UINT>(i - start)};
				if(m_iPendingSpace < 0)
				{
					m_iPendingSpace = iStyle;
					m_spaceDecorations = decorations;
					m_spaceOrigin = source.dom;
					m_fLiteralSpace = L' ' == pwzText[start];
				}
				if(CssScreen == m_media)
				{
					Check(m_aPendingSpaceSources.Append(source));
				}
			}
			else
			{
				Check(AppendPendingSpace());
				m_fAfterInlineBox = false;
				INT iStart = i++;
				while(i < cchText && (fPreserve || !IsHtmlWhitespace(pwzText[i])))
				{
					i++;
				}
				Check(AppendText(pwzText + iStart, i - iStart, iStyle, decorations, sourceByte, iStart));
			}
		}
	}

Cleanup:
	SafeDeleteArray(pwzText);
	return hr;
}

HRESULT CTritonTextContent::AppendPendingSpace ()
{
	HRESULT hr = S_OK;
	UINT end = m_stmText.TDataRemaining<WCHAR>();
	if(m_iPendingSpace >= 0 && (m_fAfterInlineBox || (end > m_ichLine && GetText()[end - 1] != L'\n')))
	{
		Check(AppendText(SLP(L" "), m_spaceOrigin.iElement, m_spaceDecorations, m_spaceOrigin.sourceByte, m_spaceOrigin.ichNode));
		sysint count = m_aPendingSpaceSources.Length();
		if(count && (!m_fLiteralSpace || count > 1 || m_aPendingSpaceSources[0].length > 1))
		{
			// Leave one-to-one spaces in the ordinary origin map.
			CollapsedSpace space = {end, m_aSpaceSources.Length(), count};
			Check(m_aSpaceSources.Resize(space.first + count));
			CopyMemory(&m_aSpaceSources[space.first], &m_aPendingSpaceSources[0], count * sizeof(TritonSpaceSource));
			Check(m_aCollapsedSpaces.Append(space));
		}
	}

Cleanup:
	ClearPendingSpace();
	return hr;
}

VOID CTritonTextContent::ClearPendingSpace ()
{
	m_iPendingSpace = -1;
	m_aPendingSpaceSources.Clear();
}

HRESULT CTritonTextContent::AppendOrigin (UINT ichText, UINT cchText, sysint iElement, UINT sourceByte, UINT ichNode)
{
	sysint i = m_aOrigins.Length() - 1;
	if(i >= 0)
	{
		TextOrigin& last = m_aOrigins[i];
		if(ichText != m_ichBlock && UINT_MAX != sourceByte && iElement == last.dom.iElement && sourceByte == last.dom.sourceByte &&
			ichNode == last.dom.ichNode + last.cchText)
		{
			last.cchText += cchText;
			return S_OK;
		}
	}
	TextOrigin origin = {ichText, cchText, {iElement, sourceByte, ichNode}};
	return m_aOrigins.Append(origin);
}

HRESULT CTritonTextContent::AppendText (PCWSTR pcwzText, UINT cchText, sysint iStyle, UINT decorations,
	UINT sourceByte, UINT ichNode, sysint partStyle)
{
	HRESULT hr;
	ULONG cbWritten;
	UINT ichText = m_stmText.TDataRemaining<WCHAR>();
	sysint iLast = m_aStyles.Length() - 1;
	Check(m_stmText.TWrite(pcwzText, cchText, &cbWritten));
	Check(AppendOrigin(ichText, cchText, iStyle, sourceByte, ichNode));
	if(iLast >= m_iBlockStyle && m_aStyles[iLast].iElement == iStyle && m_aStyles[iLast].decorations == decorations &&
		m_aStyles[iLast].partStyle == partStyle)
	{
		m_aStyles[iLast].cchText += cchText;
	}
	else
	{
		TritonTextSpan span = {ichText, cchText, iStyle, decorations, partStyle};
		Check(m_aStyles.Append(span));
	}

Cleanup:
	return hr;
}

HRESULT CTritonTextContent::AddFlow (TritonFlowItem::Kind kind, sysint index)
{
	TritonFlowItem item = {kind, index, m_aFlow.Length() + 1};
	return m_aFlow.Append(item);
}

HRESULT CTritonTextContent::AddImageFlow (sysint iBlock, sysint iElement, sysint image)
{
	HRESULT hr;
	TritonStyledElement& entry = m_aElements[iElement];
	bool fInline = CssInline == entry.style.display || CssInlineBlock == entry.style.display;
	entry.iImage = image;
	if(fInline)
	{
		Check(AppendPendingSpace());
	}
	Check(FinishBlock(iBlock));
	m_fAfterInlineBox = fInline;
	hr = AddFlow(TritonFlowItem::Image, iElement);

Cleanup:
	return hr;
}

HRESULT CTritonTextContent::AddInlineSvg (const GumboNode* pNode, sysint iBlock, sysint iElement)
{
	HRESULT hr;
	TritonResource* pImage = NULL;
	TStackRef<CTritonSvg> srSvg;
	hr = CTritonSvg::FromHtml(pNode, &srSvg, m_srResources, m_pBase);
	CheckIf(E_OUTOFMEMORY == hr || E_PENDING == hr || E_ABORT == hr, hr);
	CheckIfIgnore(S_OK != hr, S_FALSE);
	pImage = __new TritonResource;
	CheckAlloc(pImage);
	pImage->srSvg.Set(srSvg);
	pImage->width = srSvg->Width();
	pImage->height = srSvg->Height();
	Check(m_aInlineImages.Append(pImage));
	pImage = NULL;
	hr = AddImageFlow(iBlock, iElement, -1 - m_aInlineImages.Length());

Cleanup:
	SafeDelete(pImage);
	return hr;
}

HRESULT CTritonTextContent::FlushTextRun (sysint iElement)
{
	HRESULT hr = S_OK;
	const UINT end = m_stmText.TDataRemaining<WCHAR>();
	if(end > m_ichBlock)
	{
		TritonTextBlock block = {m_ichBlock, end - m_ichBlock, m_iBlockStyle,
			m_aStyles.Length() - m_iBlockStyle, iElement, m_cBlockMarker, false};
		Check(AddFlow(TritonFlowItem::Text, m_aBlocks.Length()));
		Check(m_aBlocks.Append(block));
		m_ichBlock = end;
		m_iBlockStyle = m_aStyles.Length();
		m_cBlockMarker = 0;
	}

Cleanup:
	return hr;
}

HRESULT CTritonTextContent::FinishBlock (sysint iElement)
{
	HRESULT hr;
	const UINT end = m_stmText.TDataRemaining<WCHAR>();
	ULONG written;
	ClearPendingSpace();
	m_fAfterInlineBox = false;
	Check(FlushTextRun(iElement));
	if(end > m_ichLine)
	{
		Check(m_stmText.TWrite(SLP(L"\n"), &written));
		Check(AppendOrigin(end, 1, iElement, UINT_MAX, 0));
		m_aBlocks[m_aBlocks.Length() - 1].logicalBreak = true;
		m_ichBlock = m_ichLine = end + 1;
	}

Cleanup:
	return hr;
}

HRESULT CTritonTextContent::AppendGenerated (const GumboNode* node, sysint index, UINT side, UINT decorations,
	const CTritonCssSheet& sheet)
{
	HRESULT hr = S_OK;
	CMemoryStream text;
	const TritonComputedStyle& style = m_aElements[index].style;
	if(style.generatedCount[side])
	{
		Check(sheet.AppendGenerated(node, style, side, text));
		if(text.DataRemaining())
		{
			hr = AppendUtf8(text.TGetReadPtr<CHAR>(), index, decorations);
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonTextContent::AppendDisclosureMarker (sysint index, bool open, UINT decorations, CTritonCssSheet& sheet)
{
	HRESULT hr;
	TritonStyledElement& entry = m_aElements[index];
	TritonComputedStyle part;
	CMemoryStream generated;
	BSTR text = NULL;
	const UINT start = m_stmText.TDataRemaining<WCHAR>();
	Check(sheet.Compute(entry.node, &entry.style, m_aElements[0].style.fontSize, part, CssMarkerPart));
	CheckIfIgnore(CssNone == part.display || part.fVisibilityHidden, S_FALSE);
	Check(sheet.ResolveFont(part));
	Check(m_aAnonymousStyles.Append(part));
	if(part.hasGeneratedContent)
	{
		Check(sheet.AppendGenerated(entry.node, part, 0, generated));
		if(generated.DataRemaining())
		{
			Check(TritonUtf8ToBstr(generated.TGetReadPtr<CHAR>(), generated.DataRemaining() - 1, &text));
			Check(AppendText(text, SysStringLen(text), index, decorations, UINT_MAX, 0, m_aAnonymousStyles.Length() - 1));
		}
	}
	else
	{
		WCHAR closed = entry.style.rtl ? 0x25c2 : 0x25b8;
		WCHAR marker[] = {open ? static_cast<WCHAR>(0x25be) : closed, L' '};
		if(CssHorizontal != entry.style.writingMode)
		{
			marker[0] = open ? (CssVerticalRight == entry.style.writingMode ? 0x25c2 : 0x25b8) : (entry.style.rtl ? 0x25b4 : 0x25be);
		}
		Check(AppendText(marker, ARRAYSIZE(marker), index, decorations, UINT_MAX, 0, m_aAnonymousStyles.Length() - 1));
	}
	m_cBlockMarker = m_stmText.TDataRemaining<WCHAR>() - start;

Cleanup:
	SysFreeString(text);
	return hr;
}

HRESULT CTritonTextContent::ReadDisclosure (sysint index, sysint& next, sysint block, UINT decorations,
	INT& marker, CTritonCssSheet& sheet)
{
	HRESULT hr;
	const TritonStyledElement& details = m_aElements[index];
	const GumboVector& children = details.node->v.element.children;
	const GumboNode* summary = NULL;
	TritonComputedStyle part;
	sysint begin = 0, box = 0;
	if(details.iSummary >= 0)
	{
		sysint label = details.iSummary;
		summary = m_aElements[label].node;
		Check(ReadFlow(summary, label, block, index, decorations, marker, sheet));
	}
	else
	{
		WCHAR label[64];
		const UINT length = LoadTritonDetailsLabel(label, ARRAYSIZE(label));
		Check(AppendDisclosureMarker(index, details.disclosureOpen, decorations, sheet));
		Check(AppendText(label, length, index, decorations));
		Check(FinishBlock(block));
	}
	Check(sheet.Compute(details.node, &details.style, m_aElements[0].style.fontSize, part, CssDetailsContentPart));
	if(CssNone == part.display || part.fContentHidden)
	{
		next = details.iAfter;
		hr = S_OK;
		goto Cleanup;
	}
	Check(sheet.ResolveBackgrounds(part));
	Check(sheet.ResolveFont(part));
	Check(m_aAnonymousStyles.Append(part));
	box = -m_aAnonymousStyles.Length();
	Check(FinishBlock(block));
	begin = m_aFlow.Length();
	Check(AddFlow(TritonFlowItem::Begin, box));
	for(UINT i = 0; i < children.length; ++i)
	{
		const GumboNode* child = static_cast<const GumboNode*>(children.data[i]);
		if(child == summary)
		{
			next = m_aElements[next].iAfter;
		}
		else
		{
			Check(ReadFlow(child, next, block, index, decorations, marker, sheet));
		}
	}
	Check(FinishBlock(block));
	Check(AddFlow(TritonFlowItem::End, box));
	m_aFlow[begin].iAfter = m_aFlow.Length();

Cleanup:
	return hr;
}

HRESULT CTritonTextContent::ReadFlow (const GumboNode* pNode, sysint& iNext, sysint iBlock, sysint iStyle, UINT decorations, INT& nMarker,
	CTritonCssSheet& sheet)
{
	HRESULT hr = S_OK;
	sysint scope = -1;
	CheckIf(m_buildGuard && !m_buildGuard->Permitted(), E_ABORT);
	if(GUMBO_NODE_TEXT == pNode->type || GUMBO_NODE_WHITESPACE == pNode->type)
	{
		PCSTR text = pNode->v.text.text;
		if(!m_printSelection || SUCCEEDED(m_printSelection->text.Find(reinterpret_cast<ULONG_PTR>(pNode), &text)))
		{
			hr = AppendUtf8(text, iStyle, decorations, pNode->v.text.start_pos.offset);
		}
	}
	else if(IsStyledElement(pNode))
	{
		const GumboElement& element = pNode->v.element;
		sysint iElement = iNext++;
		TritonStyledElement& entry = m_aElements[iElement];
		TritonComputedStyle& style = entry.style;
		bool fSvg = GUMBO_NAMESPACE_SVG == element.tag_namespace && GUMBO_TAG_SVG == element.tag;
		if((m_printSelection && !m_printSelection->elements[iElement]) ||
			CssNone == style.display || (!fSvg && GUMBO_NAMESPACE_HTML != element.tag_namespace) || GUMBO_NODE_TEMPLATE == pNode->type ||
			GUMBO_TAG_HEAD == element.tag || GUMBO_TAG_STYLE == element.tag || GUMBO_TAG_SCRIPT == element.tag ||
			GUMBO_TAG_TITLE == element.tag || GUMBO_TAG_FRAMESET == element.tag || GUMBO_TAG_FRAME == element.tag ||
			GUMBO_TAG_NOFRAMES == element.tag || (GUMBO_TAG_IFRAME == element.tag && entry.iFrame < 0))
		{
			iNext = entry.iAfter;
			goto Cleanup;
		}
		if(entry.dialogMode >= TritonDialogFirstModal)
		{
			if(iElement != m_readingTopLayer)
			{
				iNext = entry.iAfter;
				Check(m_pendingTopLayer.Append(iElement));
				goto Cleanup;
			}
			if(CssInline == style.display || CssInlineBlock == style.display)
			{
				style.display = CssBlock;
			}
			TritonComputedStyle backdrop;
			Check(sheet.Compute(pNode, NULL, m_aElements[0].style.fontSize, backdrop, CssBackdropPart));
			Check(sheet.ResolveBackgrounds(backdrop));
			Check(m_aAnonymousStyles.Append(backdrop));
			entry.backdropStyle = m_aAnonymousStyles.Length();
			if(m_modalElement < 0 || m_aElements[m_modalElement].dialogMode < entry.dialogMode)
			{
				m_modalElement = iElement;
			}
		}
		decorations |= style.underline ? 1 : 0;
		entry.rendered = true;
		m_hasOpenDialogs |= 0 != entry.dialogMode;
		decorations |= style.strike ? 2 : 0;
		scope = iElement;
		Check(sheet.SetCounters(style, entry.iParent));
		Check(sheet.ResolveBackgrounds(style));
		Check(sheet.ResolveFont(style));
		m_fTableFlow |= IsCssTable(style.display) || IsCssTablePart(style.display);

		if(fSvg)
		{
			iNext = entry.iAfter;
			hr = AddInlineSvg(pNode, iBlock, iElement);
			goto Cleanup;
		}
		// In Design Mode the authored button children use the normal DOM text projection.
		if(entry.iFrame >= 0 || (entry.iField >= 0 && entry.iOption < 0 && !ProjectsButtonLabel(iElement)))
		{
			if(entry.iField >= 0 && m_srForms->Control(entry.iField).IsText() &&
				SysStringLen(m_srForms->Control(entry.iField).placeholder))
			{
				TritonComputedStyle placeholder;
				Check(sheet.Compute(pNode, &style, m_aElements[0].style.fontSize, placeholder, CssPlaceholderPart));
				Check(sheet.ResolveFont(placeholder));
				Check(m_aAnonymousStyles.Append(placeholder));
				entry.placeholderStyle = m_aAnonymousStyles.Length();
			}
			if(CssScreen == m_media && entry.iField >= 0 && m_srForms->Control(entry.iField).IsText())
			{
				TritonComputedStyle selection;
				Check(sheet.Compute(pNode, &style, m_aElements[0].style.fontSize, selection, CssSelectionPart));
				Check(m_aAnonymousStyles.Append(selection));
				entry.selectionStyle = m_aAnonymousStyles.Length();
			}
			if(entry.iField >= 0 && TritonFormControl::File == m_srForms->Control(entry.iField).kind)
			{
				TritonComputedStyle selector;
				Check(sheet.Compute(pNode, &style, m_aElements[0].style.fontSize, selector, CssFileSelectorPart));
				Check(sheet.ResolveFont(selector));
				Check(m_aAnonymousStyles.Append(selector));
				entry.fileSelectorStyle = m_aAnonymousStyles.Length();
			}
			iNext = entry.iAfter;
			if(entry.iFrame >= 0 || TritonFormControl::Hidden != m_srForms->Control(entry.iField).kind)
			{
				bool fInline = CssInline == style.display || CssInlineBlock == style.display;
				if(fInline)
				{
					Check(AppendPendingSpace());
				}
				Check(FinishBlock(iBlock));
				m_fAfterInlineBox = fInline;
				hr = AddFlow(TritonFlowItem::NativeWindow, iElement);
			}
			goto Cleanup;
		}
		if(GUMBO_TAG_BR == element.tag)
		{
			ClearPendingSpace();
			m_fAfterInlineBox = false;
			hr = AppendText(SLP(L"\n"), iElement, decorations);
			goto Cleanup;
		}
		if(GUMBO_TAG_HR == element.tag)
		{
			Check(FinishBlock(iBlock));
			hr = AddFlow(TritonFlowItem::Rule, iElement);
			goto Cleanup;
		}
		if(GUMBO_TAG_IMG == element.tag && m_srResources)
		{
			const GumboAttribute* pSrc = gumbo_get_attribute(&element.attributes, "src");
			if(pSrc)
			{
				sysint image;
				Check(m_srResources->Image(pSrc->value, m_pBase, &image, CssScreen == m_media));
				if(S_OK == hr)
				{
					m_hasImageNotices |= TritonResource::NoFailure != m_srResources->Get(image).imageFailure;
					hr = AddImageFlow(iBlock, iElement, image);
					goto Cleanup;
				}
			}
		}
		bool fBlock = CssInline != style.display;
		bool fInlineBox = CssInlineBlock == style.display || CssInlineTable == style.display ||
			CssInlineFlex == style.display || CssInlineGrid == style.display;
		const bool inlineMargins = !fBlock && CssHorizontal == style.writingMode &&
			CssHorizontal == m_aElements[iBlock].style.writingMode && !IsCssItemContainer(m_aElements[iBlock].style.display);
		sysint iBegin = m_aFlow.Length();
		if(inlineMargins && style.margin[CssLeftSide].value)
		{
			Check(AppendPendingSpace());
			Check(FlushTextRun(iBlock));
			Check(AddFlow(TritonFlowItem::InlineLeftMargin, iElement));
		}
		if(fBlock)
		{
			if(fInlineBox)
			{
				Check(AppendPendingSpace());
			}
			Check(FinishBlock(iBlock));
			iBegin = m_aFlow.Length();
			Check(AddFlow(TritonFlowItem::Begin, iElement));
			iBlock = iElement;
		}
		if(CssListItem == style.display)
		{
			UINT start = m_stmText.TDataRemaining<WCHAR>();
			if(IsTritonSummary(pNode) && pNode == TritonSummary(pNode->parent))
			{
				if(CssDisc == style.listStyle)
				{
					Check(AppendDisclosureMarker(iElement, m_aElements[entry.iParent].disclosureOpen, decorations, sheet));
				}
			}
			else if(CssDecimal == style.listStyle)
			{
				WCHAR wzMarker[32];
				INT cch = wsprintfW(wzMarker, L"%d. ", nMarker++);
				Check(AppendText(wzMarker, cch, iElement, decorations));
			}
			else if(CssDisc == style.listStyle)
			{
				Check(AppendText(SLP(L"\x2022 "), iElement, decorations));
			}
			m_cBlockMarker = m_stmText.TDataRemaining<WCHAR>() - start;
		}
		if(GUMBO_TAG_IMG == element.tag)
		{
			const GumboAttribute* pAlt = gumbo_get_attribute(&element.attributes, "alt");
			if(pAlt)
			{
				Check(AppendUtf8(pAlt->value, iElement, decorations));
			}
		}
		Check(AppendGenerated(pNode, iElement, 0, decorations, sheet));
		INT nNested = 1;
		INT& nLocalMarker = GUMBO_TAG_UL == element.tag || GUMBO_TAG_OL == element.tag ? nNested : nMarker;
		if(IsTritonDetails(pNode))
		{
			Check(ReadDisclosure(iElement, iNext, iBlock, decorations, nLocalMarker, sheet));
		}
		for(UINT i = 0; !IsTritonDetails(pNode) && i < element.children.length; i++)
		{
			const GumboNode* pChild = static_cast<const GumboNode*>(element.children.data[i]);
			bool fElement = IsStyledElement(pChild);
			if(CssTableColumn == style.display || (CssTableColumnGroup == style.display &&
				(!fElement || CssTableColumn != m_aElements[iNext].style.display)))
			{
				if(fElement)
				{
					iNext = m_aElements[iNext].iAfter;
				}
			}
			else
			{
				Check(ReadFlow(pChild, iNext, iBlock, iElement, decorations, nLocalMarker, sheet));
			}
		}
		Check(AppendGenerated(pNode, iElement, 1, decorations, sheet));
		if(inlineMargins && style.margin[CssRightSide].value)
		{
			Check(FlushTextRun(iBlock));
			Check(AddFlow(TritonFlowItem::InlineRightMargin, iElement));
		}
		if(fBlock)
		{
			Check(FinishBlock(iBlock));
			Check(AddFlow(TritonFlowItem::End, iElement));
			m_aFlow[iBegin].iAfter = m_aFlow.Length();
			m_fAfterInlineBox = fInlineBox;
		}
	}

Cleanup:
	if(scope >= 0)
	{
		sheet.LeaveCounters(scope);
	}
	return hr;
}

sysint CTritonTextContent::NormalFlowEnd () const
{
	return m_normalFlow;
}

sysint CTritonTextContent::ActiveModalElement () const
{
	return m_modalElement;
}

bool CTritonTextContent::HasOpenDialogs () const
{
	return m_hasOpenDialogs;
}

VOID CTritonTextContent::SetScrollOffset (sysint element, UINT axis, FLOAT scroll)
{
	m_aElements[element].scrollOffset[axis] = scroll;
}

const TritonComputedStyle& CTritonTextContent::DialogBackdrop (sysint element) const
{
	return m_aAnonymousStyles[m_aElements[element].backdropStyle - 1];
}

const TritonComputedStyle& CTritonTextContent::FormPlaceholderStyle (sysint element) const
{
	const TritonStyledElement& entry = m_aElements[element];
	return entry.placeholderStyle ? m_aAnonymousStyles[entry.placeholderStyle - 1] : entry.style;
}

const TritonComputedStyle& CTritonTextContent::FormSelectionStyle (sysint element) const
{
	const TritonStyledElement& entry = m_aElements[element];
	return entry.selectionStyle ? m_aAnonymousStyles[entry.selectionStyle - 1] : entry.style;
}

const TritonComputedStyle& CTritonTextContent::FileSelectorStyle (sysint element) const
{
	const TritonStyledElement& entry = m_aElements[element];
	return entry.fileSelectorStyle ? m_aAnonymousStyles[entry.fileSelectorStyle - 1] : entry.style;
}

static bool IsProperTableChild (TritonCssDisplay display)
{
	return IsCssTablePart(display) && CssTableCell != display;
}

static TritonCssDisplay FlowDisplay (const CTritonTextContent& content, const TritonFlowItem& item)
{
	return TritonFlowItem::Begin == item.kind ? content.GetFlowStyle(item).display : CssInline;
}

static bool IsWhitespaceBlock (const CTritonTextContent& content, const TritonFlowItem& item)
{
	if(TritonFlowItem::Text == item.kind)
	{
		const TritonTextBlock& block = content.GetBlocks()[item.index];
		PCWSTR text = content.GetText() + block.ichText;
		for(UINT i = 0; i < block.cchText; i++)
		{
			if(!IsHtmlWhitespace(text[i]))
			{
				return false;
			}
		}
		return true;
	}
	return false;
}

static bool IsTableDescendant (TritonCssDisplay parent, TritonCssDisplay child)
{
	if(CssTableRow == parent)
	{
		return CssTableCell == child;
	}
	if(IsCssRowGroup(parent))
	{
		return CssTableRow == child || CssTableCell == child;
	}
	return IsCssTable(parent) && IsCssTablePart(child);
}

HRESULT CTritonTextContent::FixTableFlow ()
{
	HRESULT hr;
	TArray<TritonFlowItem> source;
	TritonComputedStyle root;
	MakeAnonymousStyle(root, m_aElements[0].style, CssBlock);
	source.Swap(m_aFlow);
	const sysint firstLayer = m_normalFlow;
	Check(WriteFlowChildren(source, 0, firstLayer, root));
	m_normalFlow = m_aFlow.Length();
	Check(WriteFlowChildren(source, firstLayer, source.Length(), root));
	if(m_fFilteredTableText)
	{
		Check(CompactTableText());
	}

Cleanup:
	return hr;
}

HRESULT CTritonTextContent::CompactTableText ()
{
	HRESULT hr = S_OK;
	CMemoryStream text;
	TArray<TritonTextBlock> blocks;
	TArray<TextOrigin> origins;
	TArray<CollapsedSpace> spaces;
	sysint iOrigin = 0;
	sysint iSpace = 0;
	for(sysint i = 0; i < m_aFlow.Length(); i++)
	{
		TritonFlowItem& item = m_aFlow[i];
		if(TritonFlowItem::Text != item.kind)
		{
			continue;
		}
		TritonTextBlock block = m_aBlocks[item.index];
		UINT ichOld = block.ichText;
		const UINT length = block.cchText + (block.logicalBreak ? 1 : 0);
		const UINT end = ichOld + length;
		ULONG cbWritten;
		block.ichText = text.TDataRemaining<WCHAR>();
		Check(text.TWrite(GetText() + ichOld, length, &cbWritten));
		for(sysint j = 0; j < block.cStyles; j++)
		{
			TritonTextSpan& span = m_aStyles[block.iFirstStyle + j];
			span.ichText = block.ichText + (span.ichText - ichOld);
		}
		while(iOrigin < m_aOrigins.Length() && m_aOrigins[iOrigin].ichText < end)
		{
			TextOrigin origin = m_aOrigins[iOrigin++];
			if(origin.ichText >= ichOld)
			{
				origin.ichText = block.ichText + (origin.ichText - ichOld);
				Check(origins.Append(origin));
			}
		}
		while(iSpace < m_aCollapsedSpaces.Length() && m_aCollapsedSpaces[iSpace].ichText < end)
		{
			CollapsedSpace space = m_aCollapsedSpaces[iSpace++];
			if(space.ichText >= ichOld)
			{
				space.ichText = block.ichText + (space.ichText - ichOld);
				Check(spaces.Append(space));
			}
		}
		item.index = blocks.Length();
		Check(blocks.Append(block));
	}
	m_stmText.Swap(text);
	m_aBlocks.Swap(blocks);
	m_aOrigins.Swap(origins);
	m_aCollapsedSpaces.Swap(spaces);

Cleanup:
	return hr;
}

HRESULT CTritonTextContent::WriteFlowChildren (const TArray<TritonFlowItem>& source, sysint first, sysint end,
	const TritonComputedStyle& parent)
{
	HRESULT hr;
	TArray<sysint> children;
	TritonCssDisplay previous = CssNone;
	for(sysint i = first; i < end; i = source[i].iAfter)
	{
		const TritonFlowItem& item = source[i];
		TritonCssDisplay display = FlowDisplay(*this, item);
		TritonCssDisplay following = item.iAfter < end ? FlowDisplay(*this, source[item.iAfter]) : CssNone;
		if(TritonFlowItem::Text == item.kind &&
			((IsCssTablePart(previous) && IsCssTablePart(following)) ||
			((IsCssTable(parent.display) || IsCssRowGroup(parent.display) || CssTableRow == parent.display) &&
				(CssNone == previous || IsTableDescendant(parent.display, previous)) &&
				(CssNone == following || IsTableDescendant(parent.display, following)))) &&
			IsWhitespaceBlock(*this, item))
		{
			m_fFilteredTableText = true;
			continue;
		}
		Check(children.Append(i));
		previous = display;
	}
	hr = WriteTableChildren(source, children, 0, children.Length(), parent);

Cleanup:
	return hr;
}

static TritonCssDisplay MissingTableWrapper (TritonCssDisplay parent, TritonCssDisplay child)
{
	if(IsCssTable(parent))
	{
		return IsProperTableChild(child) ? CssNone : CssTableRow;
	}
	if(IsCssRowGroup(parent))
	{
		return CssTableRow == child ? CssNone : CssTableRow;
	}
	if(CssTableRow == parent)
	{
		return CssTableCell == child ? CssNone : CssTableCell;
	}
	if(CssTableColumnGroup == parent)
	{
		return CssNone;
	}
	return IsCssTablePart(child) ? CssTable : CssNone;
}

static sysint InlineTableParent (const CTritonTextContent& content, const TritonFlowItem& item)
{
	if(TritonFlowItem::Begin == item.kind)
	{
		sysint iParent = content.GetElement(item.index).iParent;
		if(iParent >= 0 && CssInline == content.GetElement(iParent).style.display)
		{
			return iParent;
		}
	}
	return -1;
}

HRESULT CTritonTextContent::WriteTableChildren (const TArray<TritonFlowItem>& source, const TArray<sysint>& children,
	sysint first, sysint end, const TritonComputedStyle& parent)
{
	HRESULT hr = S_OK;
	for(sysint i = first; i < end;)
	{
		sysint index = children[i];
		const TritonFlowItem& item = source[index];
		TritonCssDisplay display = FlowDisplay(*this, item);
		TritonCssDisplay wrapper = MissingTableWrapper(parent.display, display);
		if(CssNone != wrapper)
		{
			sysint iInlineParent = CssTable == wrapper ? InlineTableParent(*this, item) : -1;
			sysint next = i + 1;
			while(next < end)
			{
				const TritonFlowItem& sibling = source[children[next]];
				if(wrapper != MissingTableWrapper(parent.display, FlowDisplay(*this, sibling)) ||
					(CssTable == wrapper && iInlineParent != InlineTableParent(*this, sibling)))
				{
					break;
				}
				next++;
			}
			TritonComputedStyle style;
			const TritonComputedStyle* pParent = &parent;
			if(iInlineParent >= 0)
			{
				// Inline ancestors share the text flow with their containing block.
				pParent = &m_aElements[iInlineParent].style;
				wrapper = CssInlineTable;
			}
			MakeAnonymousStyle(style, *pParent, wrapper);
			Check(m_aAnonymousStyles.Append(style));
			sysint anonymous = -m_aAnonymousStyles.Length();
			sysint iBegin = m_aFlow.Length();
			Check(AddFlow(TritonFlowItem::Begin, anonymous));
			Check(WriteTableChildren(source, children, i, next, style));
			Check(AddFlow(TritonFlowItem::End, anonymous));
			m_aFlow[iBegin].iAfter = m_aFlow.Length();
			i = next;
		}
		else
		{
			sysint iBegin = m_aFlow.Length();
			Check(AddFlow(item.kind, item.index));
			if(TritonFlowItem::Begin == item.kind)
			{
				Check(WriteFlowChildren(source, index + 1, item.iAfter - 1, GetFlowStyle(item)));
				Check(AddFlow(TritonFlowItem::End, item.index));
				m_aFlow[iBegin].iAfter = m_aFlow.Length();
			}
			i++;
		}
	}

Cleanup:
	return hr;
}
