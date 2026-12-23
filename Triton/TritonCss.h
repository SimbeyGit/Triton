#pragma once

#include "Library\Core\Array.h"
#include "Library\Core\MemoryStream.h"
#include "TritonDisclosure.h"

bool FindTritonCssResourceUrl (PCSTR& cursor, PCSTR end, PCSTR& start, PSTR url, UINT capacity,
	PCSTR prefix, UINT length);

struct GumboInternalNode;
class CTritonResources;

struct TritonCssPointerTargets
{
	const GumboInternalNode* hovered;
	const GumboInternalNode* active;
	const GumboInternalNode* focused;
	bool focusVisible;
};

enum TritonCssPart
{
	CssElementPart, CssBeforePart, CssAfterPart, CssMarkerPart, CssDetailsContentPart, CssPlaceholderPart, CssSelectionPart, CssFileSelectorPart, CssBackdropPart
};

enum TritonCssMedia
{
	CssScreen, CssPrint
};

enum TritonCssFormState
{
	CssFormControl = 1, CssFormDisabled = 2, CssFormChecked = 4, CssFormIndeterminate = 8,
	CssFormSimple = 16, CssFormChoice = 32, CssFormRadio = 64, CssFormText = 128, CssFormReadOnly = 256, CssFormPlaceholder = 512,
	CssFormRequired = 1024, CssFormValid = 2048, CssFormInvalid = 4096, CssFormPicker = 8192
};

typedef TMap<ULONG_PTR, UINT> TritonCssFormStates;

enum TritonCssUnit
{
	CssAuto, CssPixels, CssPercent, CssNumber, CssEm, CssRem, CssMath, CssContentSize, CssMinContentSize, CssMaxContentSize, CssFitContentSize
};

enum TritonCssDisplay
{
	CssInline, CssBlock, CssNone, CssListItem, CssTable, CssInlineTable, CssTableRowGroup, CssTableHeaderGroup,
	CssTableFooterGroup, CssTableRow, CssTableCell, CssTableColumnGroup, CssTableColumn, CssTableCaption, CssInlineBlock,
	CssFlex, CssInlineFlex, CssGrid, CssInlineGrid
};

enum TritonFlexDirection
{
	FlexRow, FlexRowReverse, FlexColumn, FlexColumnReverse
};

enum TritonFlexWrap
{
	FlexNowrap, FlexWrap, FlexWrapReverse
};

enum TritonFlexAlign
{
	FlexAuto, FlexStart, FlexEnd, FlexCenter, FlexStretch, FlexBaseline, FlexSpaceBetween, FlexSpaceAround, FlexSpaceEvenly,
	FlexLogicalStart, FlexLogicalEnd, FlexLeft, FlexRight, FlexSelfStart, FlexSelfEnd, FlexLastBaseline
};

enum TritonCssBorder
{
	// Increasing precedence at equal width in the collapsed-border model.
	CssBorderNone, CssBorderInset, CssBorderGroove, CssBorderOutset, CssBorderRidge, CssBorderDotted, CssBorderDashed,
	CssBorderSolid, CssBorderDouble, CssBorderHidden
};

enum TritonCssVerticalAlign
{
	CssBaseline, CssTopAlign, CssMiddleAlign, CssBottomAlign, CssSubAlign, CssSuperAlign
};

enum TritonCssWhitespace
{
	CssNormalSpace, CssNowrap, CssPre, CssPreWrap, CssPreLine
};

enum TritonCssAlignment
{
	CssStart, CssLeft, CssRight, CssCenter, CssJustify
};

enum TritonCssList
{
	CssDisc, CssDecimal, CssNoMarker
};

enum TritonCssOverflow
{
	CssVisibleOverflow, CssHiddenOverflow, CssAutoOverflow, CssScrollOverflow
};

enum TritonCssFloat
{
	CssFloatNone, CssFloatLeft, CssFloatRight, CssFloatBoth
};

enum TritonCssPosition
{
	CssStatic, CssRelative, CssAbsolute, CssFixed
};

enum TritonCssCursor
{
	CssCursorAuto, CssCursorDefault, CssCursorPointer, CssCursorText, CssCursorCrosshair, CssCursorMove,
	CssCursorWait, CssCursorProgress, CssCursorHelp, CssCursorNotAllowed
};

enum TritonWritingMode
{
	CssHorizontal, CssVerticalRight, CssVerticalLeft
};

enum TritonCssSide
{
	CssTop, CssRightSide, CssBottom, CssLeftSide
};

// Addresses remain stable while the sheet builds a projection. Ownership
// moves to the content together with the display data at publication.
class CTritonCssStorage
{
	struct Block
	{
		Block* next;
		UINT used;
		UINT capacity;
	};
	Block* m_head;
	UINT m_size;
	CTritonCssStorage (const CTritonCssStorage&);
	CTritonCssStorage& operator= (const CTritonCssStorage&);

public:
	HRESULT status;
	CTritonCssStorage ();
	~CTritonCssStorage ();
	PVOID Allocate (UINT bytes);
	PCSTR Copy (PCSTR start, PCSTR end);
	void Swap (CTritonCssStorage& other);
	UINT Size () const;
};

struct TritonCssVariable
{
	PCSTR name;
	PCSTR text;
	const TritonCssVariable* previous;
};

struct TritonCssMath;
struct TritonCssLength
{
	FLOAT value;
	TritonCssUnit unit;
	const TritonCssMath* expression;
};

struct TritonGridTrack
{
	TritonCssLength minimum;
	TritonCssLength size;
	FLOAT fraction;
};

struct TritonGridTemplate
{
	UINT count;
	UINT automatic;
	PCSTR text;
	TritonGridTrack tracks[1];
};

struct TritonCssAffine
{
	enum Reference { Width, Height, Em, Rem, ReferenceCount };
	FLOAT m[6];
	bool active;
	FLOAT relative[ReferenceCount][2];
};

enum TritonBackgroundKind
{
	TritonNoBackground, TritonBackgroundImage, TritonLinearGradient, TritonRadialGradient
};

enum TritonBackgroundRepeat
{
	CssRepeatBoth, CssRepeatNone, CssRepeatX, CssRepeatY
};

enum TritonBackgroundFit
{
	CssBackgroundAuto, CssBackgroundCover, CssBackgroundContain
};

enum TritonBackgroundBox
{
	CssBackgroundBorderBox, CssBackgroundPaddingBox, CssBackgroundContentBox
};

enum TritonRadialExtent
{
	CssFarthestCorner, CssClosestCorner, CssFarthestSide, CssClosestSide, CssExplicitRadius
};

struct TritonGradientStop
{
	TritonCssLength position;
	DWORD color;
	bool fCurrentColor;
};

struct TritonLayerValue
{
	TritonCssLength lengths[2];
	DWORD option;
};

struct TritonBackgroundLayer
{
	TritonBackgroundKind kind;
	bool fRepeat;
	bool fCircle;
	TritonRadialExtent extent;
	FLOAT angle;
	INT directionX;
	INT directionY;
	TritonCssLength center[2];
	TritonCssLength radius[2];
	sysint stopStart;
	sysint stopCount;
	ULONG urlOffset;
	ULONG baseOffset;
	sysint image;
	bool fResolved;
	bool fLayerValues;
	TritonCssLength position[2];
	TritonCssLength size[2];
	TritonBackgroundRepeat repeat;
	TritonBackgroundFit fit;
	TritonBackgroundBox origin;
	TritonBackgroundBox clip;
};

struct TritonFontFace
{
	WCHAR family[48];
	ULONG url;
	ULONG base;
	UINT weight;
	bool fItalic;
};

enum TritonPageBreak
{
	PageBreakAuto, PageBreakAvoid, PageBreakPage, PageBreakLeft, PageBreakRight
};

struct TritonCssPage
{
	FLOAT width;
	FLOAT height;
	FLOAT margin[4]; // Negative means no author override.
	INT orientation; // Zero keeps the queue orientation.
};

struct TritonComputedStyle
{
	TritonCssDisplay display;
	TritonPageBreak breakBefore;
	TritonPageBreak breakAfter;
	TritonPageBreak breakInside;
	UINT widows;
	UINT orphans;
	TritonCssWhitespace whiteSpace;
	TritonCssAlignment textAlign;
	TritonCssList listStyle;
	TritonCssOverflow overflowX;
	TritonCssOverflow overflowY;
	UINT fontWeight;
	FLOAT fontSize;
	WCHAR fontFamily[48];
	bool italic;
	bool underline;
	bool strike;
	bool rtl;
	bool borderBox;
	BYTE inlineSizes;
	TritonCssLength lineHeight;
	TritonCssLength width;
	TritonCssLength height;
	TritonCssLength margin[4];
	TritonCssLength padding[4];
	FLOAT borderWidth[4];
	DWORD borderColor[4];
	TritonCssBorder borderStyle[4];
	DWORD color;
	DWORD background;
	FLOAT borderSpacing[2];
	TritonCssVerticalAlign verticalAlign;
	INT scriptPosition;
	bool fixedTable;
	bool bottomCaption;
	bool collapseBorders;
	TritonCssLength minWidth;
	TritonCssLength maxWidth;
	TritonCssLength minHeight;
	TritonCssLength maxHeight;
	TritonCssFloat floatSide;
	TritonCssFloat clearSides;
	TritonCssPosition position;
	TritonCssCursor cursor;
	TritonWritingMode writingMode;
	bool fUpright;
	TritonCssLength inset[4];
	INT zIndex;
	bool fExplicitZIndex;
	sysint backgroundFirst;
	sysint backgroundCount;
	TritonBackgroundRepeat backgroundRepeat;
	TritonBackgroundFit backgroundFit;
	TritonCssLength backgroundPosition[2];
	TritonCssLength backgroundSize[2];
	UINT backgroundListStart[5];
	UINT backgroundListLength[5];
	TritonBackgroundBox backgroundColorClip;
	TritonCssAffine affine;
	TritonCssLength transformOrigin[2];
	TritonCssLength borderRadius;
	FLOAT opacity;
	sysint fontResource;
	TritonCssLength shadow[4];
	DWORD shadowColor;
	bool fShadow;
	TritonFlexDirection flexDirection;
	TritonFlexWrap flexWrap;
	TritonFlexAlign justifyContent;
	TritonFlexAlign alignItems;
	TritonFlexAlign alignSelf;
	TritonFlexAlign alignContent;
	bool fFlexCollapse;
	bool fVisibilityHidden;
	bool fPointerEventsNone;
	bool fContentHidden;
	bool hasGeneratedContent;
	bool appearanceNone;
	DWORD accentColor;
	TritonCssBorder outlineStyle;
	FLOAT outlineWidth;
	DWORD outlineColor;
	INT order;
	FLOAT flexGrow;
	FLOAT flexShrink;
	TritonCssLength flexBasis;
	TritonCssLength gap[2]; // row, column
	UINT generatedFirst[2];
	UINT generatedCount[2];
	ULONG resetCounter;
	ULONG incrementCounter;
	INT resetValue;
	INT incrementValue;
	const TritonCssVariable* variables;
	const TritonGridTemplate* grid[2];
	UINT gridColumn;
	UINT gridSpan;
};

// Dependencies which prevent an otherwise local attribute publication.
enum TritonStyleDependency
{
	TritonStyleAttribute = 1, TritonDataAttribute = 2, TritonParentWidth = 4, TritonParentHeight = 8
};

FLOAT ResolveCssLength (const TritonCssLength& length, FLOAT rReference, FLOAT rAuto);
bool ReadTritonCssColor (PCSTR p, PCSTR end, DWORD& color);
FLOAT CssUsedBorderWidth (const TritonComputedStyle& style, UINT side);
FLOAT ConstrainCssSize (FLOAT size, const TritonCssLength& minimum, const TritonCssLength& maximum,
	FLOAT reference, FLOAT boxSize);
VOID MakeAnonymousStyle (TritonComputedStyle& style, const TritonComputedStyle& parent, TritonCssDisplay display);

inline bool IsCssFlex (TritonCssDisplay display)
{
	return CssFlex == display || CssInlineFlex == display;
}

inline bool IsCssGrid (TritonCssDisplay display)
{
	return CssGrid == display || CssInlineGrid == display;
}

inline bool IsCssItemContainer (TritonCssDisplay display)
{
	return IsCssFlex(display) || IsCssGrid(display);
}

inline bool IsCssTable (TritonCssDisplay display)
{
	return CssTable == display || CssInlineTable == display;
}

inline bool IsCssRowGroup (TritonCssDisplay display)
{
	return display >= CssTableRowGroup && display <= CssTableFooterGroup;
}

inline bool IsCssTablePart (TritonCssDisplay display)
{
	return display >= CssTableRowGroup && display <= CssTableCaption;
}

enum TritonCssProperty
{
	CssDisplayProperty, CssColorProperty, CssBackgroundProperty, CssFontSizeProperty, CssFontFamilyProperty,
	CssFontWeightProperty, CssFontStyleProperty, CssDecorationProperty, CssWhiteSpaceProperty, CssAlignmentProperty,
	CssLineHeightProperty, CssDirectionProperty, CssWidthProperty, CssHeightProperty, CssBoxSizingProperty,
	CssOverflowProperty, CssOverflowYProperty, CssListProperty,
	CssMarginTop, CssMarginRight, CssMarginBottom, CssMarginLeft,
	CssPaddingTop, CssPaddingRight, CssPaddingBottom, CssPaddingLeft,
	CssBorderTopWidth, CssBorderRightWidth, CssBorderBottomWidth, CssBorderLeftWidth,
	CssBorderTopColor, CssBorderRightColor, CssBorderBottomColor, CssBorderLeftColor,
	CssBorderTopStyle, CssBorderRightStyle, CssBorderBottomStyle, CssBorderLeftStyle,
	CssTableLayoutProperty, CssVerticalAlignProperty, CssCaptionSideProperty, CssBorderCollapseProperty,
	CssMinWidthProperty, CssMaxWidthProperty, CssMinHeightProperty, CssMaxHeightProperty,
	CssFloatProperty, CssClearProperty, CssPositionProperty, CssInsetTop, CssInsetRight, CssInsetBottom, CssInsetLeft,
	CssZIndexProperty, CssBackgroundImageProperty, CssBackgroundRepeatProperty, CssBorderRadiusProperty, CssOpacityProperty,
	CssSpacingX, CssSpacingY, CssBackgroundPositionX, CssBackgroundPositionY, CssBackgroundSizeX, CssBackgroundSizeY,
	CssBackgroundFitProperty, CssShadowX, CssShadowY, CssShadowBlur, CssShadowSpread, CssShadowColor,
	CssFlexDirectionProperty, CssFlexWrapProperty, CssJustifyContentProperty, CssAlignItemsProperty, CssAlignSelfProperty,
	CssAlignContentProperty, CssOrderProperty, CssFlexGrowProperty, CssFlexShrinkProperty, CssFlexBasisProperty, CssRowGap, CssColumnGap,
	CssCursorProperty, CssContentProperty, CssCounterResetProperty, CssCounterIncrementProperty, CssVisibilityProperty,
	CssWritingModeProperty, CssTextOrientationProperty, CssContentVisibilityProperty,
	CssAppearanceProperty, CssAccentProperty, CssOutlineWidth, CssOutlineStyle, CssOutlineColor, CssPointerEventsProperty,
	CssBackgroundPositionList, CssBackgroundSizeList, CssBackgroundRepeatList, CssBackgroundOriginList, CssBackgroundClipList,
	CssAffineProperty, CssTransformOriginX, CssTransformOriginY,
	CssBreakBefore, CssBreakAfter, CssBreakInside, CssWidows, CssOrphans,
	CssPageWidth, CssPageHeight, CssPageOrientation,
	CssGridColumns, CssGridRows, CssGridColumn,
	CssPropertyCount
};

enum TritonInlineOperation
{
	InlineRead, InlinePriority, InlineCount, InlineItem, InlineWrite, InlineReplace, InlineRemove
};

class CTritonCssSheet
{
private:
	enum ValueKind
	{
		CssValue, CssInherit, CssInitial, CssUnset, CssCurrentColor
	};

	enum SelectorKind
	{
		CssUniversal, CssTag, CssClass, CssId, CssAttribute, CssAttributeEquals, CssRoot,
		CssFirstChild, CssLastChild, CssLink, CssVisited, CssHover, CssActive, CssOpen, CssModal, CssFocus, CssFocusWithin,
		CssChecked, CssDisabled, CssEnabled, CssIndeterminate, CssFocusVisible, CssReadOnly, CssPlaceholderShown,
		CssRequired, CssValid, CssInvalid, CssScope, CssEmpty, CssOnlyChild, CssNthChild,
		CssNthLastChild, CssNthType, CssNthLastType, CssOnlyType,
		CssAttributePrefix, CssAttributeSuffix, CssAttributePart, CssAttributeWord, CssAttributeDash, CssNot
	};

	enum Relation
	{
		CssSameElement, CssDescendant, CssChild, CssAdjacent, CssSibling
	};

	struct Value
	{
		ValueKind kind;
		TritonCssLength length;
		DWORD number;
		UINT count;
		const void* extra;
	};
	struct Declaration
	{
		TritonCssProperty property;
		bool important;
		Value value;
	};
	struct Term
	{
		SelectorKind kind;
		Relation relation;
		ULONG name;
		ULONG value;
	};
	struct Rule
	{
		sysint firstTerm;
		sysint lastTerm;
		sysint firstDeclaration;
		sysint lastDeclaration;
		DWORD specificity;
		UINT pseudo;
		bool usesPointer;
	};
	struct GeneratedPart
	{
		enum Kind { Text, Attribute, Counter };
		Kind kind;
		ULONG data;
	};
	struct CounterValue
	{
		ULONG name;
		sysint scope;
		INT value;
	};
	struct Winner
	{
		ULONGLONG rank;
		Value value;
	};
	struct Pending
	{
		const TritonCssVariable* item;
		ULONGLONG rank;
	};
	CTritonCssStorage m_storage;

	CMemoryStream m_strings;
	TArray<Term> m_terms;
	TArray<Rule> m_rules;
	TArray<Declaration> m_declarations;
	bool m_fQuirks;
	TritonCssMedia m_media;
	FLOAT m_viewWidth;
	FLOAT m_viewHeight;
	bool m_fViewportQueries;
	bool m_fPointerRules;
	BYTE m_dependencies;
	void ObserveAttribute (PCSTR name);
	TritonCssPointerTargets m_pointerTargets;
	const TritonDisclosureStates* m_disclosureStates;
	const TritonDialogView* m_dialogs;
	const TritonCssFormStates* m_formStates;
	UINT m_cRuleChecks;
	CTritonResources* m_pResources;
	PCWSTR m_base;
	TArray<sysint> m_imports;
	TArray<TritonBackgroundLayer> m_backgrounds;
	TArray<TritonGradientStop> m_stops;
	TArray<TritonFontFace> m_fonts;
	TArray<TritonLayerValue> m_layerValues;
	TArray<TritonCssAffine> m_transforms;
	TArray<GeneratedPart> m_generated;
	TArray<CounterValue> m_counters;
	TritonCssPage m_page;
	UINT m_importantPage;

	HRESULT ReadStyleElements (const GumboInternalNode* pNode);
	bool ReadLength (PCSTR p, PCSTR end, TritonCssLength& length);
	bool ReadSize (PCSTR p, PCSTR end, TritonCssLength& length);
	TritonCssLength BindSize (TritonCssLength length, FLOAT font, FLOAT root, bool nonnegative, bool resolvePercent);
	bool GridLength (PCSTR p, PCSTR end, TritonCssLength& length);
	bool ReadGrid (PCSTR p, PCSTR end, Declaration& declaration);
	HRESULT ParseItem (PCSTR name, PCSTR p, PCSTR end, bool important, TArray<Declaration>& declarations);
	HRESULT ResolveVariables (TritonComputedStyle& style, TArray<Pending>& pending, Winner* winners);
	bool ReadMediaLength (PCSTR p, PCSTR end, FLOAT& pixels);
	bool ReadMediaRange (PCSTR p, PCSTR end, FLOAT width, FLOAT height, bool& matches);
	bool ReadPaintLength (PCSTR p, PCSTR end, TritonCssLength& length);
	bool ReadPaintPosition (PCSTR p, PCSTR end, UINT axis, TritonCssLength& length);
	bool ReadPaintPair (PCSTR p, PCSTR end, TritonCssLength (&pair)[2], bool fPosition);
	bool ReadGradientDirection (PCSTR p, PCSTR end, TritonBackgroundLayer& layer);
	bool ReadFlexValue (TritonCssProperty property, PCSTR p, PCSTR end, TritonCssLength& length, DWORD& number, bool fLegacy);
	bool MatchesMedia (PCSTR p, PCSTR end);
	HRESULT ReadExternal (PCSTR url);
	HRESULT ParseRules (PCSTR& pcsz, PCSTR pcszEnd, UINT nDepth);
	HRESULT ParseSelector (PCSTR pcsz, PCSTR pcszEnd, Rule& rule, bool query = false);
	HRESULT ParseDeclarations (PCSTR pcsz, PCSTR pcszEnd, TArray<Declaration>& declarations);
	HRESULT ParsePage (PCSTR first, PCSTR end);
	HRESULT ParseValue (PCSTR pcszName, PCSTR pcsz, PCSTR pcszEnd, bool fImportant, TArray<Declaration>& declarations);
	HRESULT ParseFlex (PCSTR name, PCSTR p, PCSTR end, const Declaration& declaration, TArray<Declaration>& declarations);
	HRESULT ParseFont (PCSTR p, PCSTR end, const Declaration& declaration, TArray<Declaration>& declarations);
	HRESULT ParseBackgrounds (PCSTR p, PCSTR end, bool fShorthand, Declaration declaration, TArray<Declaration>& declarations);
	HRESULT ParseBackgroundList (PCSTR p, PCSTR end, Declaration declaration, TArray<Declaration>& declarations);
	HRESULT ParseGradient (PCSTR p, PCSTR end, TritonBackgroundLayer& layer);
	HRESULT ParseFontFace (PCSTR p, PCSTR end);
	HRESULT ParseGenerated (PCSTR p, PCSTR end, Value& value);
	HRESULT SaveBase (ULONG* pOffset);
	HRESULT SaveString (PCSTR pcsz, ULONG* pOffset);
	PCSTR StringAt (ULONG offset) const;
	bool MatchRule (sysint iTerm, const Rule& rule, const GumboInternalNode* pNode, UINT& cBudget,
		const GumboInternalNode* scope = NULL) const;
	bool MatchTerm (const Term& term, const GumboInternalNode* pNode, const GumboInternalNode* scope, UINT& budget) const;
	VOID ApplyValue (TritonComputedStyle& style, TritonCssProperty property, const Winner& winner,
		const TritonComputedStyle& initial, const TritonComputedStyle& parent, FLOAT rRootFont);
	static HRESULT ApplyDeclarations (Winner* pWinners, const TArray<Declaration>& declarations, sysint iFirst, sysint iLast,
		ULONGLONG rank, TArray<Pending>& pending);

public:
	CTritonCssSheet (bool fQuirks, TritonCssMedia media, FLOAT viewWidth = -1.0f, FLOAT viewHeight = -1.0f,
		const TritonCssPointerTargets* pointerTargets = NULL);
	bool HasViewportQueries () const;
	bool HasPointerRules () const;
	BYTE Dependencies () const
	{
		return m_dependencies;
	}
	static bool LocalSize (PCSTR before, PCSTR after, UINT length, BYTE dependencies, const TritonComputedStyle& style,
		bool& width, TritonCssLength& size);
	void TakeStorage (CTritonCssStorage& storage);
	HRESULT CompileQuery (PCSTR text, PCSTR end);
	HRESULT Inline (TritonInlineOperation op, PCSTR source, PCSTR property, PCSTR input,
		bool important, UINT& index, CMemoryStream& output);
	bool QueryMatches (const GumboInternalNode* node, const GumboInternalNode* scope, UINT& budget) const;
	const TritonCssPage& Page () const;
	HRESULT Read (const GumboInternalNode* pRoot, CTritonResources* pResources = NULL, PCWSTR base = NULL);
	HRESULT Compute (const GumboInternalNode* pNode, const TritonComputedStyle* pParent, FLOAT rRootFont,
		TritonComputedStyle& style, TritonCssPart part = CssElementPart, bool selectedDialog = false);
	VOID SetDisclosureStates (const TritonDisclosureStates* states);
	VOID SetDialogView (const TritonDialogView* dialogs);
	VOID SetFormStates (const TritonCssFormStates* states);
	UINT FormState (const GumboInternalNode* node) const;
	HRESULT ResolveBackgrounds (const TritonComputedStyle& style);
	HRESULT ResolveFont (TritonComputedStyle& style);
	VOID TakeBackgrounds (TArray<TritonBackgroundLayer>& backgrounds, TArray<TritonGradientStop>& stops);
	HRESULT SetCounters (const TritonComputedStyle& style, sysint scope);
	VOID LeaveCounters (sysint scope);
	HRESULT AppendGenerated (const GumboInternalNode* pNode, const TritonComputedStyle& style, UINT side, CMemoryStream& text) const;
};
