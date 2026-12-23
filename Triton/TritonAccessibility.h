#pragma once

#include <oleacc.h>
#include <UIAutomationCore.h>
#include "Library\Core\Map.h"
#include "TritonRendering.h"

class CTritonControl;
class CTritonDocument;
class CTritonAccessibleElement;
class CTritonSelection;

enum TritonAccessibilityEvent
{
	TritonAccessibleReload = 1,
	TritonAccessibleText = 2,
	TritonAccessibleSelection = 4,
	TritonAccessibleFocus = 8,
	TritonAccessibleDisclosure = 16,
	TritonAccessibleFormState = 32,
	TritonAccessibleFormValue = 64
};

// The providers can outlive the HWND. This object is detached before the window is destroyed.
class CTritonAccessibility : public CBaseUnknown
{
	friend class CTritonAccessibleElement;

	CTritonControl* m_control;
	TStackRef<CTritonAccessibleElement> m_root;
	TMap<ULONG, CTritonAccessibleElement*> m_children;
	DWORD m_thread;
	ULONG m_generation;
	bool m_disconnecting;
	const ULONG m_scope;
	CTritonAccessibility& operator= (const CTritonAccessibility&);

	CTritonControl* FrameView (const CTritonTextContent& content, sysint index) const;
	CTritonControl* ExposedView (CTritonControl* view) const;
	HRESULT ProjectTextBoxes (TArray<TritonAccessibleTextBox>& boxes);

	VOID DisconnectProviders (bool includeRoot);

public:
	explicit CTritonAccessibility (CTritonControl* control);
	~CTritonAccessibility ();

	virtual HRESULT VirtualQueryInterface (REFIID, PVOID* result);
	HWND Window () const;
	bool IsHost () const;
	HRESULT HostRoot (CTritonAccessibleElement** result);
	HRESULT RelatedElement (sysint index, NavigateDirection direction, CTritonAccessibleElement** result);
	HRESULT FocusedElement (CTritonAccessibleElement** result);
	bool ContainsElement (sysint index, const CTritonAccessibleElement& element) const;
	CTritonDocument* Document () const;
	HRESULT Validate (CTritonTextContent* content) const;
	VOID Detach ();
	VOID ResetDocument ();
	LRESULT GetObject (WPARAM wParam, LPARAM lParam);
	VOID RaiseEvents (UINT events);
	VOID RaiseDisclosureState (sysint label, bool before, bool after);
	HRESULT Element (sysint index, CTritonAccessibleElement** result);
	HRESULT Provider (sysint index, IRawElementProviderSimple** result);
	HRESULT TextRange (UINT first, UINT last, ITextRangeProvider** result);
	HRESULT ResolveProvider (IRawElementProviderSimple* provider, sysint& index);
	bool Exposed (const CTritonTextContent& content, sysint index) const;
	sysint Parent (const CTritonTextContent& content, sysint index) const;
	sysint Nearest (const CTritonTextContent& content, sysint index) const;
	sysint Navigate (const CTritonTextContent& content, sysint index, NavigateDirection direction) const;
	sysint Focused () const;
	HRESULT Name (sysint index, BSTR* result);
	HRESULT Bounds (sysint index, RECT& rect, bool& visible);
	HRESULT ScreenHit (POINT point, CTritonAccessibleElement** result);
	HRESULT TextPoint (POINT point, UINT& offset);
	HRESULT TextBoxes (UINT first, UINT last, TArray<TritonAccessibleTextBox>& boxes);
	HRESULT Lines (TArray<TritonLineBreak>& lines);
	HRESULT FormTextPoint (sysint index, POINT point, UINT& offset);
	HRESULT FormTextBoxes (sysint index, UINT first, UINT last, TArray<TritonAccessibleTextBox>& boxes);
	HRESULT FormLines (sysint index, TArray<TritonLineBreak>& lines);
	HRESULT SelectFormText (sysint index, UINT first, UINT last);
	HRESULT RevealFormText (sysint index, UINT offset);
	HRESULT Focus (sysint index);
	HRESULT Activate (sysint index);
	bool PickerState (const CTritonTextContent* content, sysint index, bool& open) const;
	HRESULT SelectOption (sysint index, bool selected, bool add);
	bool OptionBounds (const CTritonTextContent& content, sysint index, RECT& rect);
	PCWSTR PickerValue (const TritonFormControl& field, UINT& length) const;
	bool ActivateFocusedLink ();
	VOID ClearLinkFocus ();
};

HRESULT CreateTritonAccessibleRange (CTritonAccessibility* access, CTritonSelection* selection, UINT first, UINT last,
	ITextRangeProvider** result, ULONG formIdentity = 0);
HRESULT TritonAccessibleArray (const TArray<IUnknown*>& entries, SAFEARRAY** result);
