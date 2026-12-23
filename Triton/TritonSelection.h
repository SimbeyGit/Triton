#pragma once

#include <mshtml.h>
#include "TritonTextContent.h"

class CTritonTextRange;
bool FindTritonLiteral (const CTritonTextContent& content, PCWSTR text, UINT length, UINT first, UINT last, DWORD flags, UINT& match);

const DWORD TritonTextSearchFlags = static_cast<DWORD>(FINDTEXT_BACKWARDS | FINDTEXT_WHOLEWORD | FINDTEXT_MATCHCASE |
	FINDTEXT_RAW | FINDTEXT_MATCHDIAC | FINDTEXT_MATCHKASHIDA | FINDTEXT_MATCHALEFHAMZA);

HRESULT GetTritonRangeText (const CTritonTextContent& content, UINT start, UINT end, BSTR* text);
UINT MoveTritonWord (const CTritonTextContent& content, UINT offset, bool forward);

class CTritonSelection : public CBaseUnknown, public IHTMLSelectionObject
{
private:
	friend class CTritonTextRange;
	struct Bookmark
	{
		TritonBoundary first;
		TritonBoundary last;
	};
	TStackRef<CTritonTextContent> m_srContent;
	CTritonTextRange* m_ranges;
	HWND m_hwnd;
	TritonBoundary m_anchorBoundary;
	TritonBoundary m_focusBoundary;
	UINT m_anchor;
	UINT m_focus;
	bool m_fTrailing;
	FLOAT m_caretColumn;
	TArray<Bookmark> m_bookmarks;
	TArray<IHTMLElement*> m_controls;
	WCHAR m_bookmarkPrefix[39];

	HRESULT SaveBookmark (const TritonBoundary& first, const TritonBoundary& last, BSTR* token);
	VOID SetBoundaries (const TritonBoundary& anchor, const TritonBoundary& focus, UINT first, UINT last,
		bool trailing, bool keepControls = false);
	const Bookmark* FindBookmark (BSTR token) const;
	VOID ClearControls ();
	VOID PruneControls ();

public:
	CTritonSelection (CTritonTextContent* pContent);
	virtual ~CTritonSelection ();

	IMP_BASE_UNKNOWN

	BEGIN_UNK_MAP
		UNK_INTERFACE(IHTMLSelectionObject)
		UNK_INTERFACE_PATH(IDispatch, IHTMLSelectionObject)
		*ppvObj = NULL;
	END_UNK_MAP

	VOID SetWindow (HWND hwnd);
	VOID SetRange (UINT anchor, UINT focus, bool fTrailing, bool keepControls = false);
	VOID Relocate (const CTritonBoundaryRelocation& relocation);
	VOID RefreshProjection ();
	VOID SetCaret (UINT offset, bool fTrailing, bool fExtend);
	VOID SetCaretBoundary (const TritonBoundary& boundary, UINT offset, bool trailing, bool extend);
	VOID MoveCaret (bool fForward, bool fExtend);
	bool SelectWord (UINT offset, bool trailing);
	bool HasRange () const;
	UINT Anchor () const;
	UINT Focus () const;
	bool IsTrailing () const;
	const TritonBoundary& FocusBoundary () const;
	const TritonBoundary& AnchorBoundary () const;
	VOID RestoreBoundaries (const TritonBoundary& anchor, const TritonBoundary& focus, bool trailing);
	VOID OrderedBoundaries (TritonBoundary& first, TritonBoundary& last) const;
	sysint AtomicCaret (bool& after) const;
	bool ContainsPoint (const TritonBoundary& point, bool trailing) const;
	FLOAT GetCaretColumn () const;
	VOID SetCaretColumn (FLOAT column);
	sysint EditingElement () const;
	bool MoveAcrossAtomic (bool forward, bool extend);
	CTritonTextContent* Content () const;
	HRESULT CopyText ();
	HRESULT GetSelectionData (IDataObject** data);
	bool HasControls () const;
	sysint ControlCount () const;
	sysint SelectedControl (sysint index) const;
	sysint ControlIndex (IHTMLElement* element) const;
	bool IsSelectedControl (sysint element) const;
	HRESULT SetControls (const TArray<IHTMLElement*>& controls);
	VOID RestoreControls (const TArray<ULONG>& identities);
	HRESULT CreateControlRange (IDispatch** result, bool selected = false);
	HRESULT CreateTextRange (UINT start, UINT end, IHTMLTxtRange** result);
	HRESULT AccessTextRange (IHTMLTxtRange* range, UINT& start, UINT& end, bool write);
	HRESULT AccessBoundaries (IHTMLTxtRange* range, TritonBoundary& first, TritonBoundary& last, bool write);
#ifdef _DEBUG
	VOID ValidateEditPositions () const;
#endif

	IFACEMETHOD(createRange)(IDispatch** ppRange);
	IFACEMETHOD(empty)();
	IFACEMETHOD(clear)();
	IFACEMETHOD(get_type)(BSTR* pbstrType);
	IFACEMETHOD(GetTypeInfoCount)(UINT* pcTypeInfo);
	IFACEMETHOD(GetTypeInfo)(UINT iTypeInfo, LCID lcid, ITypeInfo** ppTypeInfo);
	IFACEMETHOD(GetIDsOfNames)(REFIID riid, LPOLESTR* ppNames, UINT cNames, LCID lcid, DISPID* pDispIDs);
	IFACEMETHOD(Invoke)(DISPID dispid, REFIID riid, LCID lcid, WORD flags, DISPPARAMS* pParams,
		VARIANT* pResult, EXCEPINFO* pException, UINT* piArgError);
};
