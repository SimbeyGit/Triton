#pragma once

#include <float.h>

#include "../tools/D2D/d2d1.h"
#include "../tools/DWrite/dwrite_2.h"
#include "TritonTextContent.h"
#include "TritonFonts.h"

struct TritonTableGrid;
struct TritonGradientGeometry;
struct TritonPrintUnit;
struct TritonTextPaintRange;

struct TritonLayoutContext
{
	FLOAT rWidth;  // Layout dimensions are CSS pixels (96 per inch).
	FLOAT rHeight; // A negative height indicates unbounded flow.
	FLOAT rPadding;
	TritonCssMedia media;
	FLOAT rViewportHeight;
};

struct TritonPickerView
{
	ULONG identity;
	sysint field;
	D2D1_RECT_F rect;
	FLOAT rowHeight;
	sysint first;
	sysint visible;
	sysint hot;
	sysint pressed;
	sysint cursor;
	SYSTEMTIME date;
};

FLOAT TritonChoiceRowHeight (const TritonComputedStyle& style);
sysint TritonVisibleChoiceRows (FLOAT height, FLOAT rowHeight);
D2D1_RECT_F TritonCalendarCell (const D2D1_RECT_F& rect, sysint cell);
bool TritonCalendarDate (const SYSTEMTIME& month, sysint cell, SYSTEMTIME& date);
bool MoveTritonDate (SYSTEMTIME& date, INT months, INT days);
bool TritonDateValue (const SYSTEMTIME& date, CStackBSTR& value);

struct TritonSelectionGeometry
{
	UINT anchor;
	UINT focus;
	bool trailing;
	bool caret;
	PCWSTR composition;
	UINT compositionLength;
	UINT compositionStart;
	UINT compositionCursor;
	const RECT* objectOutlines;
	UINT objectCount;
	bool resizeHandles;
	sysint atomicCaret; // One-based element index, zero for a text caret.
	bool afterAtomic;
	ULONG markupFirst;
	ULONG markupLast;
	const TArray<TritonTextPaintRange>* spelling;
	sysint formField; // One-based field index, zero for the document text target.
	bool formCaret;
	BSTR formComposition;
	UINT formCompositionStart;
	UINT formCompositionEnd;
	UINT formCompositionCaret;
	IDWriteTextLayout* formCompositionLayout;
	const TArray<TritonTextPaintRange>* formSpelling;
	const TritonPickerView* picker;
};

struct TritonSelectionBox
{
	sysint iFragment;
	D2D1_RECT_F rect;
};

struct TritonLineBreak
{
	UINT offset;
	bool fParagraphEnd;
};

struct TritonAccessibleTextBox
{
	UINT first;
	UINT last;
	D2D1_RECT_F rect;
};

struct TritonTextColor
{
	DWRITE_TEXT_RANGE range;
	DWORD color;
	FLOAT baselineShift;
};

struct TritonTextPaintRange
{
	UINT first;
	UINT last;
};

struct TritonFormBox
{
	sysint field;
	D2D1_RECT_F rect;
	D2D1_RECT_F clip;
	bool fFixed;
};

struct TritonFormTextBox
{
	IDWriteTextLayout* layout;
	D2D1_RECT_F rect;
	D2D1_MATRIX_3X2_F affine;
	bool transformed;
	bool fixed;
};

class CTritonGraphics
{
private:
	HMODULE m_hD2D;
	HMODULE m_hDWrite;
	TStackRef<ID2D1Factory> m_srD2D;
	TStackRef<IDWriteFactory2> m_srDWrite;
	TStackRef<IDWriteFontFallback> m_srFallback;

	CTritonGraphics (const CTritonGraphics&);
	CTritonGraphics& operator= (const CTritonGraphics&);

public:
	CTritonGraphics ();
	~CTritonGraphics ();
	HRESULT Initialize (bool multithreaded = false);
	ID2D1Factory* D2D () const;
	IDWriteFactory2* DWrite () const;
	IDWriteFontFallback* FontFallback () const;
};

class ITritonRenderSink
{
public:
	virtual VOID DrawTextFragment (FLOAT x, FLOAT y, IDWriteTextLayout* pLayout, DWORD color,
		const TritonTextColor* pOverrides, sysint cOverrides) = 0;
	virtual VOID DrawTextFragmentInBand (FLOAT x, FLOAT y, IDWriteTextLayout* layout, DWORD color,
		const TritonTextColor* overrides, sysint count, FLOAT, FLOAT)
	{
		DrawTextFragment(x, y, layout, color, overrides, count);
	}
	virtual VOID DrawTextRuns (FLOAT x, FLOAT y, IDWriteTextLayout* layout, DWORD color,
		const TritonTextColor* overrides, sysint count, const TritonTextPaintRange&)
	{
		DrawTextFragment(x, y, layout, color, overrides, count);
	}
	virtual VOID FillBox (const D2D1_RECT_F& rect, DWORD color) = 0;
	virtual VOID StrokeRoundedBox (const D2D1_RECT_F&, FLOAT, FLOAT, DWORD)
	{
	}
	virtual VOID DrawSpellingMark (const D2D1_RECT_F&, TritonWritingMode)
	{
	}
	virtual VOID DrawImage (const D2D1_RECT_F&, IWICBitmapSource*)
	{
	}
	virtual VOID DrawSvg (const D2D1_RECT_F&, const CTritonSvg&, DWORD)
	{
	}
	virtual bool DrawInlineFrame (sysint, const D2D1_RECT_F&)
	{
		return false;
	}
	virtual VOID FillGradient (const D2D1_RECT_F&, const TritonGradientGeometry&, const D2D1_GRADIENT_STOP*, UINT, bool)
	{
	}
	virtual VOID PushOpacity (FLOAT)
	{
	}
	virtual VOID PopOpacity ()
	{
	}
	virtual VOID PushRoundedClip (const D2D1_RECT_F& rect, FLOAT)
	{
		PushClip(rect);
	}
	virtual VOID PopRoundedClip ()
	{
		PopClip();
	}
	virtual VOID FillDot (const D2D1_RECT_F& rect, DWORD color)
	{
		FillBox(rect, color);
	}
	virtual VOID PushClip (const D2D1_RECT_F& rect) = 0;
	virtual VOID PopClip () = 0;
	virtual VOID SetFixed (bool)
	{
	}
	virtual VOID SetAffine (const D2D1_MATRIX_3X2_F*)
	{
	}
};

enum TritonReplayLayer
{
	TritonReplayAll, TritonReplayFlow, TritonReplayFixed
};

struct TritonScrollBox
{
	sysint element;
	FLOAT length[2];
	FLOAT limit[2];
	FLOAT offset[2];
	bool bar[2];
	sysint clip;
};

// Installed only on the control's screen display. Never call out to a
// host here, as layout and paint may still be in progress.
class ITritonViewObserver
{
public:
	virtual VOID LayoutChanged (CTritonTextContent* content) = 0;
	virtual VOID ScrollChanged (CTritonTextContent* content, sysint element, POINT before, bool pixelChanged, TritonEventOrigin origin) = 0;
};

class CTritonDisplayList
{
private:
	struct TextFragment
	{
		IDWriteTextLayout* pLayout;
		UINT ichText;
		UINT cchText;
		FLOAT x;
		FLOAT y;
		FLOAT rWidth;
		FLOAT rHeight;
		DWORD color;
		sysint iFirstColor;
		sysint cColors;
		D2D1_RECT_F clip;
		bool fFixed;
		bool fAffine;
		D2D1_MATRIX_3X2_F affine;
		sysint iElement;
		UINT blockStart;
		UINT trimmedBreak; // The break stays in the text, but its synthetic trailing row is hidden.
		bool fContinuesBlock;

		UINT VisibleLineCount (UINT count) const
		{
			return trimmedBreak && count > 1 ? count - 1 : count;
		}

		UINT CaretEnd () const
		{
			return ichText + cchText - trimmedBreak;
		}
	};
	struct PaintItem
	{
		enum Kind
		{
			Text, Fill, Border, RoundedBorder, BeginClip, EndClip, Image, FormControl, InlineFrame, Background, BeginOpacity, EndOpacity,
			FragmentBand, ScrollTrack, ScrollThumb
		};
		Kind kind;
		D2D1_RECT_F rect;
		DWORD color;
		sysint index;
		bool fFixed;
		FLOAT opacity;
		sysint hitElement;
		bool fAffine;
		D2D1_MATRIX_3X2_F affine;
		sysint controlText;
		bool fRoundBorder;
		FLOAT strokeWidth;
		FLOAT cornerRadius;
		sysint pickerRows;
		sysint pickerFirstRow;
		FLOAT fileButtonWidth;
	};
	TArray<TritonScrollBox> m_scrollBoxes;
	ITritonViewObserver* m_viewObserver;
	VOID CommitScroll (const TritonScrollBox& box, TritonEventOrigin origin);
	HRESULT ArrangeScrollBox (const CTritonTextContent& content, sysint element, sysint clip, sysint firstText,
		const D2D1_RECT_F& client, FLOAT bottom);
	const PaintItem* ScrollClip (sysint element) const;
	sysint ScrollParent (sysint element) const;

	struct ControlText
	{
		IDWriteTextLayout* layout;
		sysint firstColor;
		UINT colors;
	};
	struct FloatBox
	{
		D2D1_RECT_F rect;
		TritonCssFloat side;
	};
	struct BackgroundPaint
	{
		const TritonComputedStyle* pStyle;
		FLOAT paddingBox[4];
		FLOAT contentBox[4];
	};
	struct PositionedBox
	{
		sysint flow;
		FLOAT staticY;
		FLOAT staticX;
	};
	struct PositionedLayer
	{
		sysint first;
		sysint end;
		sysint flow;
		INT zIndex;
	};
	struct Positioning
	{
		D2D1_RECT_F rect;
		sysint firstPaint;
		Positioning* parent;
		bool containsFixed;
		TArray<PositionedBox> boxes;
		TArray<PositionedLayer> layers;

		Positioning () : parent(NULL), containsFixed(false)
		{
		}
	};
	struct Column
	{
		FLOAT x;
		FLOAT width;
		FLOAT height;
		FLOAT outerLimit;
		TArray<FloatBox>* pFloats;
		Positioning* pPositioning;
		const FLOAT* pOuterHeight;
		const D2D1_SIZE_F* pFlexSize;
		bool fContentHeight;
		bool fIndefiniteFlexHeight;
	};
	struct IntrinsicWidth
	{
		FLOAT minimum;
		FLOAT preferred;
		bool measured;
		FLOAT contentMinimum;
		FLOAT contentPreferred;
	};
	struct FlexMeasurement
	{
		D2D1_SIZE_F size;
		FLOAT width;
		FLOAT height;
		FLOAT measuredHeight;
		FLOAT baseline;
		FLOAT lastBaseline;
		bool fContentHeight;
		bool fValid;
	};
	struct FlexMeasurements
	{
		FlexMeasurement recent[2];
	};
	struct FlexItem;
	struct FlexLine;
	struct FlexAxes;
	struct InlineFragment
	{
		sysint firstPaint;
		sysint lastPaint;
		sysint firstText;
		sysint lastText;
		FLOAT height;
		FLOAT baseline;
		FLOAT strutBaseline;
		TritonCssVerticalAlign alignment;
	};

	TArray<TextFragment> m_aText;
	TArray<ControlText> m_aControlText;
	TArray<TritonTextColor> m_aColors;
	TArray<PaintItem> m_aPaint;
	TArray<IntrinsicWidth> m_aIntrinsic;
	TArray<BackgroundPaint> m_aBackgroundStyles;
	TArray<TritonLoadedFont> m_aFonts;
	TStackRef<CTritonTextContent> m_srContent;
	FLOAT m_rHeight;
	DWORD m_background;
	Positioning* m_pFixed;
	TArray<FlexMeasurements>* m_pFlexMeasurements;
	TArray<sysint> m_aTextOrder;
	D2D1_RECT_F m_emptyCaret;

	CTritonDisplayList (const CTritonDisplayList&);
	CTritonDisplayList& operator= (const CTritonDisplayList&);
	HRESULT Arrange (const CTritonTextContent* pContent, const CTritonGraphics& graphics, const TritonLayoutContext& context);
	HRESULT ArrangeBackdrop (const TritonComputedStyle& style, const D2D1_RECT_F& viewport);
	HRESULT ArrangeTopLayer (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* format,
		const D2D1_RECT_F& viewport);
	HRESULT ArrangeFlow (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* pFormat,
		const Column& column, const TritonComputedStyle& parent, sysint& index, FLOAT& y, sysint limit = -1);
	HRESULT ArrangeBox (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* pFormat,
		const Column& column, sysint& index, FLOAT& y);
	HRESULT PrepareControlText (const CTritonTextContent& content, const CTritonGraphics& graphics,
		const TritonFormControl& field, const TritonComputedStyle& style, FLOAT width, FLOAT height, sysint& index);
	HRESULT PrepareFormText (const CTritonTextContent& content, const CTritonGraphics& graphics,
		const TritonFormControl& field, const TritonComputedStyle& style, FLOAT width, FLOAT height, sysint& index);
	HRESULT CreateFormTextLayout (const CTritonTextContent& content, const CTritonGraphics& graphics,
		const TritonFormControl& field, const TritonComputedStyle& style, FLOAT width, FLOAT height, BSTR overrideText, IDWriteTextLayout** result);
	VOID ReplayFormText (ITritonRenderSink& sink, const PaintItem& item, const TritonFormControl& field,
		const TritonSelectionGeometry* selection) const;
	HRESULT PrepareImageNotice (const CTritonTextContent& content, IDWriteFactory* write, PaintItem& item);
	VOID ReplayImageNotice (ITritonRenderSink& sink, const PaintItem& item) const;
	HRESULT PrepareFileLabels (const CTritonTextContent& content, const CTritonGraphics& graphics,
		const TritonFormControl& field, PaintItem& item);
	VOID ReplayFilePicker (ITritonRenderSink& sink, const PaintItem& item, const TritonFormControl& field) const;
	HRESULT PreparePickerLabels (const CTritonTextContent& content, const CTritonGraphics& graphics,
		const TritonFormControl& field, PaintItem& item);
	VOID ReplayPickerControl (ITritonRenderSink& sink, const PaintItem& item, const TritonFormControl& field,
		bool interactive) const;
	VOID ReplaySimpleForm (ITritonRenderSink& sink, const PaintItem& item, const TritonFormControl& field) const;
	HRESULT ArrangeFlowBox (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* pFormat,
		const Column& column, sysint& index, FLOAT& y);
	HRESULT ArrangeInlineFlow (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* pFormat,
		const Column& column, const TritonComputedStyle& parent, sysint& index, sysint end, FLOAT& y);
	HRESULT ArrangeVerticalFlow (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* pFormat,
		const Column& column, const TritonComputedStyle& style, sysint& index, FLOAT& y);
	VOID FinishInlineLine (TArray<InlineFragment>& fragments, FLOAT& y, FLOAT parentSize, FLOAT dx);
	HRESULT MeasureInlineStrut (const CTritonTextContent& content, const CTritonGraphics& graphics,
		IDWriteTextFormat* pFormat, const TritonComputedStyle& style, DWRITE_LINE_METRICS& line);
	static bool IsInlineItem (const CTritonTextContent& content, const TritonFlowItem& item);
	HRESULT ArrangeFlex (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* pFormat,
		const Column& column, const TritonComputedStyle& style, sysint& index, FLOAT& y, FLOAT minHeight, FLOAT maxHeight);
	HRESULT ArrangeGrid (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* format,
		const Column& column, const TritonComputedStyle& style, sysint& index, FLOAT& y);
	HRESULT MeasureFlexItem (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* pFormat,
		const Column& column, sysint index, const D2D1_SIZE_F& size, bool fContentHeight, FlexMeasurement& measurement);
	HRESULT SizeFlexItem (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* pFormat,
		const Column& column, const FlexAxes& axes, FlexItem& item);
	static VOID ResolveFlexLine (TArray<FlexItem>& items, const FlexLine& line, FLOAT available);
	static bool FlexOrder (const FlexItem& a, const FlexItem& b, bool*);
	HRESULT MeasureTextWidth (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* pFormat,
		const TritonTextBlock& block, IntrinsicWidth& width, FLOAT* pInlineAdvance = NULL);
	static HRESULT GetBaseline (IDWriteTextLayout* pLayout, FLOAT* pBaseline, bool fLast = false);
	static D2D1_SIZE_F ReplacedSize (const CTritonTextContent& content, const TritonStyledElement& element, const Column& column);
	HRESULT MeasureBoxWidth (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* pFormat,
		const Column& column, sysint index, FLOAT available, FLOAT* pWidth);
	static Column FloatColumn (const Column& column, FLOAT y, FLOAT height, FLOAT* pNext);
	HRESULT ArrangeFloat (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* pFormat,
		const Column& column, sysint& index, FLOAT y);
	HRESULT ArrangePositioned (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* pFormat,
		Positioning& scope, bool fFixed, bool fOrder = true);
	Positioning* PositioningFor (const Column& column, TritonCssPosition position) const;
	HRESULT RecordPositionedLayer (Positioning& scope, const PositionedLayer& layer, sysint firstChild);
	HRESULT ClipPositionedLayers (Positioning& scope, sysint firstLayer, const PaintItem& clip);
	HRESULT OrderPositioned (Positioning& scope);
	static bool PaintOrder (const PositionedLayer& a, const PositionedLayer& b, bool* pPositionOrder);
	static VOID RelativeOffset (const TritonComputedStyle& style, const Column& column, FLOAT* pX, FLOAT* pY);
	HRESULT ArrangeTable (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* pFormat,
		const Column& column, sysint& index, FLOAT& y);
	HRESULT MeasureFlowWidth (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* pFormat,
		sysint iBegin, IntrinsicWidth& width, const FLOAT* pCollapsedBorder = NULL);
	HRESULT MeasureTableTracks (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* pFormat,
		const TritonComputedStyle& style, TritonTableGrid& grid, FLOAT trackSpace, bool fFixed);
	HRESULT CreateTextLayout (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* pFormat,
		const TritonTextBlock& block, FLOAT width, IDWriteTextLayout** ppLayout, bool fLinePiece = false, FLOAT verticalHeight = 0.0f);
	static HRESULT ReadInlineLine (IDWriteTextLayout* pLayout, bool fLast, DWRITE_LINE_METRICS& line);
	static bool ShouldTrimTrailingBreak (const CTritonTextContent& content, const TritonTextBlock& block, sysint next);
	HRESULT AppendTextPaint (const CTritonTextContent& content, const TritonTextBlock& block, const Column& column,
		IDWriteTextLayout* pLayout, FLOAT& y, UINT blockStart = UINT_MAX, const DWRITE_LINE_METRICS* pContinuedLine = NULL,
		bool fTrimSpacer = false);
	HRESULT UseFont (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextLayout* pLayout,
		sysint resource, const DWRITE_TEXT_RANGE& range);
	HRESULT ArrangeText (const CTritonTextContent& content, const CTritonGraphics& graphics, IDWriteTextFormat* pFormat,
		const TritonTextBlock& block, const Column& column, FLOAT& y, bool fTrimSpacer = false);
	HRESULT PaintInlineBackground (IDWriteTextLayout* pLayout, const DWRITE_TEXT_RANGE& range, FLOAT x, FLOAT y, DWORD color);
	HRESULT BeginBoxPaint (const TritonComputedStyle& style, DWORD background, bool fClip, bool fDrawBorder = true,
		sysint element = -1, bool fRoundBorder = false);
	VOID SetBoxPaint (sysint iPaint, sysint iFirstText, sysint iLastText, const D2D1_RECT_F& rect,
		const FLOAT* border, bool fClip, FLOAT containingWidth);
	HRESULT EndClip ();
	bool AtomicPaint (const PaintItem& item) const;
	VOID ReplayBackground (ITritonRenderSink& sink, const PaintItem& item, FLOAT viewTop, FLOAT viewBottom, FLOAT viewRight) const;
	VOID ReplaySpelling (ITritonRenderSink& sink, const TextFragment& text,
		const TArray<TritonTextPaintRange>& spelling) const;
	static VOID ReplayImage (ITritonRenderSink& sink, const D2D1_RECT_F& rect, const TritonResource& image, DWORD color);
	HRESULT RecordFragmentBand (sysint element, const D2D1_RECT_F& rect);
	VOID ShiftPaint (sysint iFirstPaint, sysint iLastPaint, sysint iFirstText, sysint iLastText, FLOAT dy);
	VOID OffsetPaint (sysint iFirstPaint, sysint iLastPaint, sysint iFirstText, sysint iLastText, FLOAT dx, FLOAT dy);

public:
	CTritonDisplayList ();
	~CTritonDisplayList ();
	HRESULT Build (CTritonTextContent* pContent, const CTritonGraphics& graphics, const TritonLayoutContext& context);
	VOID Replay (ITritonRenderSink& sink, FLOAT rTop, FLOAT rBottom,
		const TArray<TritonSelectionBox>* pSelection = NULL, FLOAT rRight = FLT_MAX, ULONG selectionFirst = 0, ULONG selectionLast = 0,
		TritonReplayLayer layer = TritonReplayAll, sysint scope = -1, const TArray<TritonTextPaintRange>* spelling = NULL,
		const TritonSelectionGeometry* textTarget = NULL) const;
	HRESULT HitTest (FLOAT x, FLOAT y, UINT* pichText, BOOL* pfTrailing) const;
	HRESULT HitTestCaret (FLOAT x, FLOAT y, UINT* pichText, BOOL* pfTrailing, FLOAT scroll = 0.0f, bool fExact = false,
		FLOAT scrollX = 0.0f) const;
	sysint ElementAtPoint (FLOAT x, FLOAT y, FLOAT scrollX, FLOAT scrollY, bool* text) const;
	HRESULT GetSelectionBoxes (UINT start, UINT end, FLOAT top, FLOAT bottom, TArray<TritonSelectionBox>& boxes) const;
	HRESULT GetAccessibleTextBoxes (UINT first, UINT last, const D2D1_RECT_F& viewport, FLOAT scrollX, FLOAT scrollY,
		TArray<TritonAccessibleTextBox>& boxes) const;
	HRESULT GetCaretBox (UINT offset, bool fTrailing, D2D1_RECT_F* pRect, bool* pfFixed = NULL,
		sysint rule = -1, bool afterAtomic = false, bool clipped = true) const;
	sysint CaretFragment (UINT offset, bool trailing) const;
	bool GetObjectBox (sysint element, D2D1_RECT_F& rect, bool& fixed) const;
	sysint AtomicAtPoint (FLOAT x, FLOAT y, FLOAT scrollX, FLOAT scrollY, bool& after) const;
	HRESULT GetElementRects (sysint element, FLOAT scrollX, FLOAT scrollY, bool layout, TArray<RECT>& rects,
		const D2D1_RECT_F* clip = NULL) const;
	HRESULT NavigateCaret (UINT key, FLOAT scrollX, FLOAT scrollY, FLOAT pageHeight, UINT& offset, bool& trailing,
		FLOAT& column, sysint* atomic = NULL, bool* after = NULL) const;
	HRESULT GetLineBreaks (TArray<TritonLineBreak>& breaks) const;
	HRESULT GetPrintUnits (TArray<TritonPrintUnit>& units) const;
	sysint PaintCount () const
	{
		return m_aPaint.Length();
	}
	const CTritonTextContent* Content () const;
	FLOAT GetHeight () const;
	D2D1_SIZE_F GetScrollExtent () const;
	HRESULT ReadElementOverflow (sysint index, const RECT& client, LONG& width, LONG& height) const;
	const TritonScrollBox* ScrollBox (sysint element) const;
	VOID SetViewObserver (ITritonViewObserver* observer);
	VOID NotifyLayout ();
	VOID NotifyScroll (sysint element, FLOAT oldX, FLOAT oldY, FLOAT x, FLOAT y, TritonEventOrigin origin);
	bool ScrollElement (sysint element, FLOAT x, FLOAT y, TritonEventOrigin origin = TritonEventSynthetic);
	bool RevealAncestors (sysint element, D2D1_RECT_F& target, INT align);
	VOID ClipToAncestors (sysint element, D2D1_RECT_F& target, FLOAT scrollX, FLOAT scrollY) const;
	bool ScrollDrag (sysint element, FLOAT x, FLOAT y, FLOAT scrollX, FLOAT scrollY);
	bool ScrollbarPoint (sysint element, UINT axis, FLOAT x, FLOAT y, FLOAT scrollX, FLOAT scrollY,
		bool captured, FLOAT& position, FLOAT& start, FLOAT& size, FLOAT& travel) const;
	HRESULT GetWindowBoxes (TArray<TritonFormBox>& boxes, bool fFrames = false) const;
	bool GetFormTextBox (sysint field, TritonFormTextBox& box, bool text = true) const;
	VOID ReplayPickerView (ITritonRenderSink& sink, IDWriteFactory* write, const TritonPickerView& view) const;
	HRESULT PrepareFormComposition (const CTritonGraphics& graphics, const TritonSelectionGeometry& geometry, IDWriteTextLayout** result);
	DWORD GetBackground () const;
	bool HasText () const;
	VOID Clear ();
};

// The same display list can be replayed to a window target or an offscreen target.
HRESULT DrawTritonDisplayList (ID2D1RenderTarget* pTarget, ID2D1SolidColorBrush* pTextBrush,
	const CTritonDisplayList& display, FLOAT rScroll, bool fColorFonts = true,
	const TritonSelectionGeometry* pSelection = NULL, IDWriteFactory* pWrite = NULL, FLOAT scrollX = 0.0f);

class CTritonTargetBitmaps
{
	struct Entry
	{
		IWICBitmapSource* source;
		ID2D1Bitmap* bitmap;
	};
	TArray<Entry> m_entries;
	ULONG m_bytes;

public:
	CTritonTargetBitmaps ();
	~CTritonTargetBitmaps ();
	ID2D1Bitmap* Find (IWICBitmapSource* source) const;
	bool Remember (IWICBitmapSource* source, ID2D1Bitmap* bitmap);
	VOID Clear ();
};

// Frame presentation geometry uses CSS pixels. The root HWND owns the DPI boundary.
struct TritonViewportClip
{
	D2D1_POINT_2F points[4];
};

struct TritonFrameViewport
{
	FLOAT width;
	FLOAT height;
	D2D1_MATRIX_3X2_F toRoot;
	D2D1_MATRIX_3X2_F fromRoot;
	D2D1_RECT_F rootClip;
};

struct TritonViewportScrollbar
{
	D2D1_RECT_F track;
	D2D1_RECT_F thumb;
	FLOAT limit;
};

struct TritonViewportPaint
{
	TritonSelectionGeometry selection;
	TritonPickerView picker;
	CStackBSTR composition;
	TArray<RECT> outlines;
	TStackRef<IUnknown> spelling;
	TStackRef<IDWriteTextLayout> formComposition;
	TritonViewportScrollbar scrollbars[2];

	TritonViewportPaint ()
	{
		ZeroMemory(&selection, sizeof(selection));
		ZeroMemory(scrollbars, sizeof(scrollbars));
	}
};

VOID TransformTritonViewportClip (const D2D1_RECT_F& rect, const D2D1_MATRIX_3X2_F& matrix, TritonViewportClip& clip);

class ITritonFramePresenter
{
public:
	virtual VOID BeginFrameReplay () = 0;
	virtual HRESULT PrepareFrame (const CTritonTextContent& owner, sysint element, const TritonFrameViewport& viewport,
		const TArray<TritonViewportClip>& clips, const CTritonDisplayList** display, FLOAT& scrollX, FLOAT& scrollY, TritonViewportPaint& paint) = 0;
};

class CTritonWindowRenderer
{
private:
	CTritonGraphics m_graphics;
	CTritonDisplayList m_display;
	TStackRef<ID2D1HwndRenderTarget> m_srTarget;
	TStackRef<ID2D1SolidColorBrush> m_srTextBrush;
	CTritonTargetBitmaps m_bitmaps;
	FLOAT m_rWidth;
	FLOAT m_rViewHeight;
	FLOAT m_scrollWidth;
	FLOAT m_scrollHeight;
	FLOAT m_scrollX;
	FLOAT m_rScroll;
	UINT m_dpi;
	UINT m_dpiOverride;
	HMODULE m_hShcore;
	UINT (WINAPI* m_pfnGetDpiForWindow)(HWND);
	HRESULT (WINAPI* m_pfnGetDpiForMonitor)(HMONITOR, INT, UINT*, UINT*);
	bool m_fDpiApisResolved;
	bool m_fSoftware;
	bool m_fRendered;
	UINT m_recoveryPaints;
	bool m_fRetryPending;

	HRESULT PrepareTarget (HWND hwnd, const D2D1_SIZE_U& size);
	HRESULT Draw (HWND hwnd, const D2D1_SIZE_U& size, const TritonSelectionGeometry* pSelection,
		ITritonFramePresenter* presenter);
	UINT GetWindowDpi (HWND hwnd);
	VOID DiscardTarget ();
	VOID SetScrollPosition (FLOAT x, FLOAT y, TritonEventOrigin origin);

protected:
	virtual HRESULT DrawFrame (ID2D1RenderTarget* pTarget, ID2D1SolidColorBrush* pBrush,
		const CTritonDisplayList& display, FLOAT rScroll, const TritonSelectionGeometry* pSelection);

public:
	enum { RetryTimer = 5 };

	CTritonWindowRenderer ();
	virtual ~CTritonWindowRenderer ();
	HRESULT Initialize ();
	VOID ResetWindow ();
	VOID DocumentChanged (HWND hwnd);
	VOID InvalidateLayout ();
	VOID ReadViewport (HWND hwnd, FLOAT& width, FLOAT& height);
	VOID DpiChanged (HWND hwnd, UINT dpi);
	VOID DisplayChanged (HWND hwnd);
	VOID RetryPaint (HWND hwnd);
	HRESULT PrepareContent (HWND hwnd, CTritonTextContent* pContent);
	HRESULT PrepareViewport (CTritonTextContent* content, FLOAT width, FLOAT height, const CTritonGraphics& graphics);
	const CTritonGraphics& Graphics () const;
	CTritonDisplayList& Display ();
	VOID Paint (HWND hwnd, CTritonTextContent* pContent, const TritonSelectionGeometry* pSelection = NULL,
		ITritonFramePresenter* presenter = NULL);
	HRESULT HitTestCaret (CTritonTextContent* pContent, INT x, INT y, UINT* pOffset, BOOL* pfTrailing, bool fExact = false) const;
	sysint ElementAtPoint (CTritonTextContent* content, INT x, INT y, bool* text) const;
	sysint ElementAtCssPoint (CTritonTextContent* content, LONG x, LONG y) const;
	HRESULT GetClippedClientRects (CTritonTextContent* content, sysint element, TArray<RECT>& rects) const;
	HRESULT GetElementRects (CTritonTextContent* content, sysint element, bool layout, TArray<RECT>& rects) const;
	HRESULT GetAccessibleTextBoxes (HWND hwnd, CTritonTextContent* content, UINT first, UINT last, TArray<TritonAccessibleTextBox>& boxes);
	HRESULT GetAccessibleLines (HWND hwnd, CTritonTextContent* content, TArray<TritonLineBreak>& lines);
	HRESULT GetAccessibleTextPoint (HWND hwnd, CTritonTextContent* content, POINT point, UINT& offset);
	UINT LayoutDpi (HWND hwnd);
	bool CaretPoint (CTritonTextContent* content, UINT offset, bool trailing, POINT& point) const;
	bool CaretClientRect (CTritonTextContent* content, UINT offset, bool trailing, RECT& rect,
		sysint rule = -1, bool afterAtomic = false) const;
	HRESULT NavigateCaret (UINT key, UINT& offset, bool& trailing, FLOAT& column, sysint& atomic, bool& after) const;
	HRESULT RevealCaret (HWND hwnd, UINT offset, bool trailing, INT align, sysint rule = -1, bool afterAtomic = false);
	sysint AtomicAtPoint (CTritonTextContent* content, INT x, INT y, bool& after) const;
	bool ObjectClientRect (sysint element, RECT& rect) const;
	bool ObjectCssSize (sysint element, INT& width, INT& height) const;
	HRESULT RevealObject (HWND hwnd, sysint element, bool top);
	VOID RevealFragment (HWND hwnd, CTritonTextContent* content, sysint element, INT align = -1);
	INT ClientPixelsToCss (LONG pixels) const;
	FLOAT CssToClientPixels (FLOAT length) const;
	bool HitFormBox (sysint field, LPARAM at, D2D1_POINT_2F& relative, D2D1_RECT_F& box) const;
	FLOAT FormBoxHeight (sysint field) const;
	bool ChoiceRowRect (sysint field, sysint row, FLOAT height, D2D1_RECT_F& rect) const;
	bool ScrollWheel (HWND hwnd, SHORT nDelta, bool horizontal = false);
	VOID ScrollTo (HWND hwnd, FLOAT x, FLOAT y, TritonEventOrigin origin = TritonEventSynthetic);
	bool ScrollSelection (HWND hwnd, POINT point);
	bool ScrollFormSelection (TritonFormControl& field, sysint index, POINT point) const;
	VOID ReadScroll (FLOAT& x, FLOAT& y) const;
	VOID ReadScrollSize (LONG& width, LONG& height) const;
	VOID UpdateScrollBars (HWND hwnd);
	VOID ReadViewportScrollbars (TritonViewportScrollbar (&bars)[2]) const;
	VOID ScrollBar (HWND hwnd, bool horizontal, UINT command, TritonEventOrigin origin = TritonEventPointer);
	HRESULT GetEmbeddedWindows (HWND hwnd, TArray<TritonFormBox>& boxes);
	VOID RevealFormControl (HWND hwnd, sysint field);
	HRESULT HitFormText (const TritonFormControl& field, sysint index, POINT at, UINT& offset, bool& trailing, bool nearest) const;
	bool FormTextRect (const TritonFormControl& field, sysint index, UINT offset, bool trailing, RECT& rect) const;
	HRESULT MoveFormText (const TritonFormControl& field, sysint index, UINT key, UINT& offset, bool& trailing, FLOAT& column) const;
	VOID RevealFormText (TritonFormControl& field, sysint index, bool caret, UINT offset = UINT_MAX) const;
	bool ScrollFormText (TritonFormControl& field, sysint index, SHORT delta) const;
	HRESULT ReadFormTextLines (sysint index, UINT length, TArray<TritonLineBreak>& lines) const;
	HRESULT FormTextBoxes (HWND hwnd, const TritonFormControl& field, sysint index, UINT first, UINT last,
		TArray<TritonAccessibleTextBox>& boxes) const;
	UINT FormFontHeight () const;
};

enum TritonResizeEdge
{
	TritonResizeWidth = 1, TritonResizeHeight = 2
};

UINT TritonResizeHandle (const RECT& bounds, UINT index, RECT& handle);
