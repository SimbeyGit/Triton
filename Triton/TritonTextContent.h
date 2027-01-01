#pragma once

#include "Library\Core\BaseUnknown.h"
#include "Library\Core\Map.h"
#include "TritonCss.h"
#include "TritonGrapheme.h"
#include "TritonResources.h"
#include "TritonForms.h"
#include "TritonBoundaries.h"
#include <exdisp.h>

class CTritonControl;
class CTritonDocument;

HRESULT TritonUtf8ToBstr (PCSTR utf8, UINT count, BSTR* text);
struct IHTMLElement;
struct GumboInternalOutput;
struct GumboInternalNode;
class CTritonDomArena;

HRESULT TritonStoredAttributeName (const GumboInternalNode* node, UINT index, BSTR* name, UINT maxBytes = MAXDWORD);

enum { TritonMaxInlineDepth = 8, TritonMaxInlineFrames = 128 };

// A live edit restores surviving and moved controls on the staged tree
// before selectors run. A restyle of an unchanged tree can use live directly.
class ITritonProjectionStage
{
public:
	virtual HRESULT Prepare (const CTritonTextContent* previous, CTritonTextContent* staged) = 0;
};

struct TritonPrintSelection
{
	TArray<BYTE> elements;
	TArray<BYTE> selectedDialogs;
	TMap<ULONG_PTR, PCSTR> text;
};

struct TritonInlineFrame
{
	CStackBSTR src;
	CStackBSTR srcdoc;
	CStackBSTR name;
	CStackBSTR width;
	CStackBSTR height;
	CStackBSTR scrolling;
	CStackBSTR base;
	sysint element;
	TStackRef<IWebBrowser2> browser;
	CTritonControl* control;
	bool sandboxed;
	bool allowForms;

	TritonInlineFrame ();
};

struct TritonStyledElement
{
	TritonComputedStyle style;
	UINT dialogMode;
	FLOAT scrollOffset[2];
	sysint backdropStyle;
	sysint iParent;
	sysint iAfter;
	UINT tag;
	UINT cTableColumns;
	UINT cTableRows;
	sysint iImage;
	sysint iForm;
	sysint iField;
	sysint iOption;
	sysint iFrame;
	BSTR bstrId;
	BSTR bstrTag;
	BSTR bstrClass;
	BSTR bstrBackground;
	BSTR bstrLabelFor;
	BSTR bstrHref;
	BSTR bstrTarget;
	ULONG cbMarkupStart;
	ULONG cbInnerStart;
	ULONG cbInnerEnd;
	ULONG cbMarkupEnd;
	UINT sourceStart;
	UINT nameSpace;
	IHTMLElement* object;
	GumboInternalNode* node;
	ULONG editId;
	sysint iSummary;
	sysint placeholderStyle;
	sysint selectionStyle;
	sysint fileSelectorStyle;
	bool disclosureOpen;
	bool rendered;
};

struct TritonTextMarkupSpan
{
	ULONG first;
	ULONG last;
	sysint element;
	UINT source;
};

struct TritonTextBlock
{
	UINT ichText;
	UINT cchText;
	sysint iFirstStyle;
	sysint cStyles;
	sysint iElement;
	UINT markerLength;
	bool logicalBreak;
};

struct TritonTextSpan
{
	UINT ichText;
	UINT cchText;
	sysint iElement;
	UINT decorations;
	sysint partStyle;
};

struct TritonDomPosition
{
	sysint iElement;
	UINT sourceByte; // UTF-8 input position of the text node, or UINT_MAX for generated text
	UINT ichNode; // UTF-16 offset in the decoded node
};

// Authored UTF-16 units contributing to one projected space.
struct TritonSpaceSource
{
	TritonDomPosition dom;
	UINT length;
};

struct TritonFlowItem
{
	enum Kind
	{
		Begin, End, Text, Rule, Image, NativeWindow, InlineLeftMargin, InlineRightMargin
	};

	Kind kind;
	// Begin/End items for anonymous layout boxes use negative style indices.
	sysint index;
	sysint iAfter;

	bool IsInlineMargin () const
	{
		return InlineLeftMargin == kind || InlineRightMargin == kind;
	}

	UINT MarginSide () const
	{
		return InlineLeftMargin == kind ? CssLeftSide : CssRightSide;
	}
};

// Retains styled elements and logical flow separately from target-dependent layout.
struct TritonPointerState
{
	ULONG hovered;
	ULONG active;
	ULONG focused;
	ULONG formRevision;
	bool focusVisible;

	bool operator== (const TritonPointerState& other) const
	{
		return hovered == other.hovered && active == other.active && focused == other.focused &&
			formRevision == other.formRevision && focusVisible == other.focusVisible;
	}
};

class CTritonTextContent : public CBaseUnknown
{
	friend class CTritonDomMoves;
	friend class CTritonScript;
	friend class CTritonDocument;
private:
	struct TextOrigin
	{
		UINT ichText;
		UINT cchText;
		TritonDomPosition dom;
	};
	struct CollapsedSpace
	{
		UINT ichText;
		sysint first;
		sysint count;
	};
	struct TextMarkup
	{
		ULONG start;
		ULONG end;
		bool raw;
		GumboInternalNode* node;
	};

	CMemoryStream m_stmText;
	CMemoryStream m_stmMarkup;
	TArray<TritonStyledElement> m_aElements;
	TArray<TritonTextBlock> m_aBlocks;
	TArray<TritonTextSpan> m_aStyles;
	TArray<TritonFlowItem> m_aFlow;
	TArray<sysint> m_pendingTopLayer;
	sysint m_normalFlow;
	sysint m_modalElement;
	bool m_hasOpenDialogs;
	sysint m_readingTopLayer;
	TArray<TritonComputedStyle> m_aAnonymousStyles;
	TArray<TritonBackgroundLayer> m_aBackgrounds;
	CTritonCssStorage m_cssStorage;
	TArray<TritonGradientStop> m_aStops;
	TStackRef<CTritonResources> m_srResources;
	TStackRef<CTritonForms> m_srForms;
	// Options created on their own or retained across removal have no select.
	TArray<TritonFormOption*> m_freeOptions;
	TArray<TritonInlineFrame*> m_frames;
	CStackBSTR m_baseTarget;
	TArray<TritonResource*> m_aInlineImages;
	PCWSTR m_pBase;
	TArray<TextOrigin> m_aOrigins;
	TArray<CollapsedSpace> m_aCollapsedSpaces;
	TArray<TritonSpaceSource> m_aSpaceSources;
	TArray<TritonSpaceSource> m_aPendingSpaceSources;
	TMap<UINT, TextMarkup> m_aTextMarkup;
	CTritonBoundaryIndex m_boundaries;
	CTritonDocument* m_pDocument;
	TStackRef<IUnknown> m_srDomArena;
	GumboInternalOutput* m_pDomTree;
	CTritonGraphemeMap m_graphemes;
	TritonCssMedia m_media;
	const TritonPrintSelection* m_printSelection;
	const TritonDisclosureStates* m_disclosureStates;
	CTritonDomArena* m_buildGuard;
	const TritonDialogView* m_dialogView;
	bool m_fViewportQueries;
	bool m_fPointerRules;
	BYTE m_dependencies;
	bool m_hasDisclosures;
	bool m_hasImageNotices;
	bool m_hasWindowlessForms;
	bool m_hasButtonLabels;
	bool m_designMode;
	TritonPointerState m_pointerState;
	UINT m_ichBlock;
	UINT m_ichLine;
	sysint m_iBlockStyle;
	UINT m_cBlockMarker;
	sysint m_iPendingSpace;
	UINT m_spaceDecorations;
	TritonDomPosition m_spaceOrigin;
	bool m_fLiteralSpace;
	sysint m_iBody;
	bool m_fTableFlow;
	bool m_fFilteredTableText;
	bool m_fAfterInlineBox;

	CTritonTextContent (TritonCssMedia media);
	HRESULT ReadStyles (const GumboInternalNode* pNode, sysint iParent);
	HRESULT CollectFormStates (TritonCssFormStates& states) const;
	HRESULT ReadComputedStyles (CTritonCssSheet& sheet, bool omitDialogs);
	HRESULT ReadFrame (const GumboInternalNode* pNode, sysint element, sysint* pIndex);
	HRESULT ReadFlow (const GumboInternalNode* pNode, sysint& iNext, sysint iBlock, sysint iStyle, UINT decorations, INT& nMarker,
		CTritonCssSheet& sheet);
	HRESULT AppendUtf8 (PCSTR pcszText, sysint iStyle, UINT decorations, UINT sourceByte = UINT_MAX);
	HRESULT AppendPendingSpace ();
	VOID ClearPendingSpace ();
	HRESULT AppendGenerated (const GumboInternalNode* node, sysint index, UINT side, UINT decorations, const CTritonCssSheet& sheet);
	HRESULT AppendText (PCWSTR pcwzText, UINT cchText, sysint iStyle, UINT decorations, UINT sourceByte = UINT_MAX,
		UINT ichNode = 0, sysint partStyle = -1);
	HRESULT ReadDisclosure (sysint element, sysint& next, sysint block, UINT decorations, INT& marker, CTritonCssSheet& sheet);
	HRESULT AppendDisclosureMarker (sysint index, bool open, UINT decorations, CTritonCssSheet& sheet);
	HRESULT AppendOrigin (UINT ichText, UINT cchText, sysint iElement, UINT sourceByte, UINT ichNode);
	HRESULT FlushTextRun (sysint iElement);
	HRESULT FinishBlock (sysint iElement);
	HRESULT AddFlow (TritonFlowItem::Kind kind, sysint index);
	HRESULT AddImageFlow (sysint iBlock, sysint iElement, sysint image);
	HRESULT AddInlineSvg (const GumboInternalNode* pNode, sysint iBlock, sysint iElement);
	HRESULT FixTableFlow ();
	HRESULT CompactTableText ();
	HRESULT WriteFlowChildren (const TArray<TritonFlowItem>& source, sysint first, sysint end,
		const TritonComputedStyle& parent);
	HRESULT WriteTableChildren (const TArray<TritonFlowItem>& source, const TArray<sysint>& children,
		sysint first, sysint end, const TritonComputedStyle& parent);
	VOID SwapPresentation (CTritonTextContent& next);

public:
	virtual ~CTritonTextContent ();

	virtual HRESULT VirtualQueryInterface (REFIID, PVOID* ppvObject)
	{
		*ppvObject = NULL;
		return E_NOINTERFACE;
	}

	static HRESULT Create (const GumboInternalNode* pRoot, CTritonTextContent** ppContent, bool fQuirks = false,
		TritonCssMedia media = CssScreen, CTritonResources* pResources = NULL, PCWSTR base = NULL,
		FLOAT viewWidth = -1.0f, FLOAT viewHeight = -1.0f, const TritonPrintSelection* selection = NULL,
		const TritonCssPointerTargets* pointerTargets = NULL, const TritonDisclosureStates* disclosure = NULL,
		const CTritonTextContent* live = NULL, const TritonDialogView* dialogs = NULL, bool designMode = false,
		CTritonDomArena* guard = NULL, bool omitDialogs = false, ITritonProjectionStage* projection = NULL);
	bool HasViewportQueries () const;
	SIZE_T ProjectionPayload () const;
	bool HasPointerRules () const;
	bool HasDisclosures () const;
	bool AllowsImageRetry () const
	{
		return CssScreen == m_media && !m_designMode;
	}
	bool HasImageNotices () const
	{
		return m_hasImageNotices;
	}
	bool HasWindowlessForms () const;
	bool NeedsButtonLabelProjection (bool designMode) const;
	bool ProjectsButtonLabel (sysint element) const;
	const TritonPointerState& PointerState () const;
	VOID SetPointerState (const TritonPointerState& state);
	TritonCssPointerTargets ResolvePointerTargets (const TritonPointerState& state) const;
	VOID ReplacePresentation (CTritonTextContent& next);
	VOID SetDocument (CTritonDocument* document);
	CTritonDocument* Document () const;
	VOID SetDomTree (CTritonDomArena* arena, GumboInternalOutput* tree);
	CTritonDomArena* DomArena () const;
	GumboInternalOutput* DomTree () const;
	sysint FindDomElement (const GumboInternalNode* node) const;
	sysint ElementCount () const;
	VOID SetElementObject (sysint index, IHTMLElement* object);
	VOID SetEditId (sysint index, ULONG id);
	VOID CommitEdit (CTritonTextContent& next, const TArray<sysint>& mapping);
	HRESULT CopyLiveFormState (CTritonTextContent& next, const TArray<sysint>& mapping, bool forPrint = false) const;
	enum FormStateCopy { CopyValues, PreserveIdentity, PrintValues };
	HRESULT CopyLiveControl (CTritonTextContent& next, sysint i, sysint index, FormStateCopy mode = CopyValues) const;
	PCWSTR GetText () const;
	UINT GetTextLength () const;
	UINT SnapTextOffset (UINT offset, bool fForward) const;
	UINT MoveTextOffset (UINT offset, bool fForward) const;
	TritonDomPosition MapTextPosition (UINT offset, bool fTrailing) const;
	const TritonSpaceSource* CollapsedSpaceAt (UINT offset, sysint& count) const;
	bool SpaceSourceRange (const TritonSpaceSource& source, TritonBoundaryRange& range) const;
	UINT FindTextPosition (const TritonDomPosition& position, UINT fallback) const;
	TritonCssMedia GetMedia () const;
	const TArray<TritonTextBlock>& GetBlocks () const;
	const TArray<TritonTextSpan>& GetStyles () const;
	const TArray<TritonFlowItem>& GetFlow () const;
	sysint NormalFlowEnd () const;
	sysint ActiveModalElement () const;
	bool HasOpenDialogs () const;
	VOID SetScrollOffset (sysint element, UINT axis, FLOAT scroll);
	const TritonComputedStyle& DialogBackdrop (sysint element) const;
	const TritonComputedStyle& GetFlowStyle (const TritonFlowItem& item) const;
	const TritonComputedStyle& GetSpanStyle (const TritonTextSpan& span) const;
	CTritonResources* Resources () const;
	const TritonResource& Image (sysint index) const;
	CTritonForms* Forms () const;
	TritonFormOption& Option (sysint element) const;
	sysint FrameCount () const;
	TritonInlineFrame& Frame (sysint index) const;
	PCWSTR BaseTarget () const;
	sysint LinkElement (sysint element) const;
	const TritonBackgroundLayer& Background (sysint index) const;
	const TArray<TritonGradientStop>& GradientStops () const;
	const TritonStyledElement& GetElement (sysint iElement) const;
	const TritonComputedStyle& FormPlaceholderStyle (sysint element) const;
	const TritonComputedStyle& FormSelectionStyle (sysint element) const;
	const TritonComputedStyle& FileSelectorStyle (sysint element) const;
	sysint FindId (BSTR bstrId) const;
	sysint FindAnchor (BSTR name) const;
	sysint FormLabelControl (sysint element) const;
	sysint FormControlAt (sysint element, sysint* label = NULL) const;
	sysint GetBodyIndex () const;
	VOID SetElementMarkup (sysint iElement, ULONG start, ULONG innerStart, ULONG innerEnd, ULONG end);
	HRESULT AddTextMarkup (GumboInternalNode* node, ULONG start, ULONG end, bool raw);
	VOID SetMarkup (CMemoryStream& stm);
	const CMemoryStream& Markup () const;
	HRESULT GetElementMarkup (sysint iElement, BSTR* pbstrMarkup, bool fInner = false);
	VOID TextBounds (sysint element, UINT& first, UINT& last) const;
	VOID TextNodeBounds (UINT source, UINT& first, UINT& last) const;
	ULONG TextMarkupOffset (UINT offset, bool fTrailing, sysint* element) const;
	UINT TextOffsetAtMarkup (ULONG position, ULONG start = 0, ULONG end = ULONG_MAX) const;
	UINT ProjectOrderedTextBoundary (const TritonBoundary& position, sysint& originIndex) const;
	CTritonBoundaryIndex& Boundaries ();
	const CTritonBoundaryIndex& Boundaries () const;
	TritonBoundary BoundaryAtText (UINT offset, bool trailing) const;
	TritonBoundary ElementBoundary (sysint element, ELEMENT_ADJACENCY side) const;
	UINT TextAtBoundary (const TritonBoundary& boundary) const;
	sysint BoundaryElement (const TritonBoundary& boundary) const;
	bool MarkupAtBoundary (const TritonBoundary& boundary, ULONG& position) const;
	bool IsAtomicElement (sysint element) const;
	sysint AtomicNeighbor (const TritonBoundary& boundary, bool trailing, bool& after) const;
	HRESULT CollectTextMarkup (UINT start, UINT end, TArray<TritonTextMarkupSpan>& spans) const;
};
