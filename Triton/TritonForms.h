#pragma once

#include "Library\Core\BaseUnknown.h"
#include "Library\Core\Array.h"
#include "Library\Core\Pointers.h"
#include "Library\Core\Map.h"
#include "Library\Core\MemoryStream.h"
#include "Library\Util\StackBSTR.h"
#include "TritonDomEvents.h"

struct GumboInternalNode;
class CTritonTextContent;
class CTritonForms;
struct ITritonFormDataSnapshot;

class CTritonFormData
{
	friend class CTritonForms;
	friend class CTritonFormDataSnapshot;

	struct Entry
	{
		BSTR name;
		BSTR value;
		BSTR file;
		DWORD kind;
	};

	TArray<Entry> m_entries;
	ULONG m_units;
	TStackRef<ITritonFormDataSnapshot> m_snapshot;

	CTritonFormData (const CTritonFormData&);
	CTritonFormData& operator= (const CTritonFormData&);
	HRESULT Append (DWORD kind, PCWSTR name, UINT nameLength, PCWSTR value, UINT valueLength,
		PCWSTR file = NULL, UINT fileLength = 0);

public:
	CTritonFormData ();
	~CTritonFormData ();
	HRESULT AppendText (PCWSTR name, PCWSTR value);
	HRESULT CopySnapshot (ITritonFormDataSnapshot** snapshot);
	sysint Count () const;
	BSTR Name (sysint index) const;
	BSTR Value (sysint index) const;
	bool IsFile (sysint index) const;
};

class ITritonFormSite
{
public:
	virtual HRESULT NavigateForm (BSTR bstrAction, PCWSTR target, CMemoryStream* pPost, PCWSTR type) = 0;
	virtual HRESULT CompleteDialogForm (CTritonForms& model, sysint element, BSTR result, TritonEventOrigin origin) = 0;
	virtual HRESULT GetFormUrls (BSTR* pbstrDocument, BSTR* pbstrBase) = 0;
	virtual HRESULT DispatchFormEvent (CTritonForms& model, sysint element, CTritonDomEvent& event, sysint submitter = -1) = 0;
	virtual HRESULT ActivateFormSubmitter (CTritonForms& model, sysint element, TritonEventOrigin origin) = 0;
	virtual VOID FormControlChanged (sysint field) = 0;
	virtual VOID FormSelectionChanged (sysint field) = 0;
	virtual VOID FocusFormControl (sysint field) = 0;
};

// Parsing populates the base string. Only a successful property write
// overrides the parsed value, including an explicit empty string.
class TritonFormString : public CStackBSTR
{
	bool m_overridden;

public:
	TritonFormString ();
	HRESULT SetOverride (BSTR value);
	HRESULT CopyOverride (const TritonFormString& source);
	SIZE_T OverrideBytes () const;
};

struct TritonFormOptions
{
	TritonFormString action;
	TritonFormString method;
	TritonFormString enctype;
	TritonFormString target;
	bool fNoValidate;

	TritonFormOptions ();
};

const LONG TritonMaxOptions = 4096;
const LONG TritonMaxSelectRows = 100;
const LONG TritonMaxFieldLength = 32767;

struct TritonFormOption
{
	const GumboInternalNode* pSource;
	sysint element;
	TritonFormString value;
	CStackBSTR label;
	CStackBSTR group;
	bool grouped;
	bool fDisabled;
	bool fDefaultSelected;
	bool fDefaultSelectedOverride;
	bool fSelected;

	HRESULT Read (const GumboInternalNode* node, bool disabled);
	HRESULT Text (const GumboInternalNode* node, BSTR* text) const;
	SIZE_T Payload () const;
};

struct TritonForm
{
	sysint element;
	TritonFormString name;
	TritonFormOptions options;
	bool resetting;
	bool submitting;
};

LONG TritonTextLimit (const GumboInternalNode* node, bool maximum);
SHORT TritonTabIndex (const GumboInternalNode* node, SHORT fallback);

struct TritonFormControl
{
	enum Kind { Text, Password, TextArea, Hidden, Checkbox, Radio, Select, Submit, Reset, Button, File, Date };
	Kind kind;
	sysint element;
	sysint form;
	INT tabIndex;
	UINT columns;
	UINT rows;
	UINT maxLength;
	UINT minLength;
	bool fDisabled;
	bool fReadOnly;
	// Keep native property overrides separate from markup and inherited state.
	bool fFieldsetDisabled;
	bool fDisabledOverride;
	bool fOwnDisabled;
	bool fReadOnlyOverride;
	bool fRequired;
	bool fMultiple;
	bool fDefaultCheckedOverride;
	bool fDefaultChecked;
	bool fChecked;
	bool fIndeterminate;
	bool fCaptionFromMarkup;
	bool fHasValue;
	bool fValidating; // Reentry guard for a control without a form.
	TritonFormString name;
	CStackBSTR type;
	CStackBSTR formId;
	TritonFormString defaultValue;
	CStackBSTR value;
	CStackBSTR changeBaseline;
	CStackBSTR caption;
	CStackBSTR placeholder;
	CStackBSTR filePath;
	CStackBSTR customError;
	CStackBSTR minimum;
	CStackBSTR maximum;
	CStackBSTR step;
	TritonFormOptions overrides;
	TArray<TritonFormOption*> choices;
	TArray<sysint> choiceRows; // A negative entry is the heading for option -entry - 1.
	sysint choiceFirstRow;
	sysint choiceCursor;
	sysint choiceAnchor;
	DWORD selectionStart;
	DWORD selectionEnd;
	ULONG textRevision;
	bool selectionBackward;
	bool textTrailing;
	FLOAT textScrollX;
	FLOAT textScrollY;
	FLOAT textColumn;

	TritonFormControl (sysint iElement, sysint iForm);
	~TritonFormControl ();
	VOID SetDisabled (bool disabled);
	VOID ClearChangeBaseline ();
	bool IsText () const;
	bool IsSimple () const;
	bool IsWindowless () const;
	bool IsPicker () const;
	bool IsListBox () const;
	bool IsNumber () const;
	sysint SelectedOption () const;
	VOID ReconcileChoices (const TritonFormControl& previous, sysint retained);
	sysint RowForOption (sysint option) const;
	sysint FirstChoiceRow (sysint visible) const;
	bool ValidRangeConstraint (BSTR candidate, bool isStep) const;
	bool ValidDate (BSTR value) const;
	DWORD DateFailures (BSTR candidate) const;
	DWORD TextFailures () const;
	bool SupportsValidation () const;
	bool IsChoice () const;
	bool CanFocus () const;
	bool IsRadioPeer (const TritonFormControl& other) const;
	BSTR ButtonCaption () const;
	PCWSTR FileDisplayName (UINT& length) const;
};

bool ReadTritonFormDate (BSTR value, SYSTEMTIME& date);

struct TritonControlValidity
{
	bool eligible;
	DWORD reasons;
};

// One pass over a stable form model. Borrow group names only until the
// pass ends, before dispatching any invalid or focus callbacks.
class CTritonFormValidation
{
	struct RadioGroup
	{
		sysint form;
		PCWSTR name;

		bool operator< (const RadioGroup& other) const
		{
			return form == other.form ? lstrcmpW(name, other.name) < 0 : form < other.form;
		}

		bool operator> (const RadioGroup& other) const
		{
			return other < *this;
		}
	};

	const CTritonForms* m_forms;
	TMap<RadioGroup, bool> m_checked;
	bool m_indexed;

	HRESULT IndexCheckedRadios ();

public:
	explicit CTritonFormValidation (const CTritonForms* forms);
	HRESULT Evaluate (sysint index, TritonControlValidity& result);
};

class CTritonForms : public CBaseUnknown
{
	struct TextUndo
	{
		sysint field;
		BSTR value;
		DWORD start;
		DWORD end;
		bool backwards;
		bool trailing;
		bool redo;
	};
	TArray<TritonForm*> m_forms;
	TArray<TritonFormControl*> m_fields;
	TArray<TextUndo> m_textUndo;
	UINT m_undoUnits;
	ITritonFormSite* m_pSite;

	sysint FindTextUndo (sysint field, bool redo) const;
	VOID DiscardTextUndo (sysint field, bool redoOnly);
	VOID RemoveTextUndo (sysint index);
	VOID BoundTextUndo ();
	HRESULT Validate (sysint form, TritonEventOrigin origin, bool interactive, sysint field = -1);
	bool ValidSubmitter (sysint form, sysint submitter) const;
	HRESULT CollectData (sysint form, sysint submitter, CTritonFormData& data, bool redact) const;
public:
	enum TextEditMode
	{
		InteractiveText,
		NativeReplacement
	};

	static HRESULT Encode (const CTritonFormData& data, bool fPost, PCWSTR enctype, CMemoryStream& body, CStackBSTR& type);

	CTritonForms ();
	~CTritonForms ();
	virtual HRESULT VirtualQueryInterface (REFIID, PVOID* ppvObject)
	{
		*ppvObject = NULL;
		return E_NOINTERFACE;
	}

	HRESULT AddForm (const GumboInternalNode* pNode, sysint element, sysint* pForm);
	HRESULT AddControl (const GumboInternalNode* pNode, sysint element, sysint form, sysint* pField);
	VOID ResolveOwners (const CTritonTextContent& content);
	VOID SetSite (ITritonFormSite* pSite);
	sysint ControlCount () const;
	sysint FormCount () const;
	const TritonForm& Form (sysint index) const;
	HRESULT CopyFormOverrides (sysint index, const TritonForm& source);
	TritonFormControl& Control (sysint index) const;
	HRESULT SetValue (sysint field, BSTR value);
	HRESULT FormatNumberStep (sysint field, bool up, BSTR* value) const;
	HRESULT SetSelection (sysint field, DWORD start, DWORD end, bool backwards = false, bool trailing = false);
	HRESULT ReplaceText (sysint field, DWORD start, DWORD end, PCWSTR text, UINT length, TextEditMode mode = InteractiveText);
	bool CanUndoText (sysint field, bool redo) const;
	HRESULT UndoText (sysint field, bool redo);
	HRESULT SetFile (sysint field, PCWSTR path);
	HRESULT SetSelectedIndex (sysint field, LONG option);
	HRESULT SetOptionSelected (sysint field, sysint option, bool selected);
	bool ChooseOptions (sysint field, sysint option, bool range, bool toggle, bool all);
	VOID SetChecked (sysint field, bool fChecked);
	VOID Changed (sysint field);
	HRESULT Reset (sysint form, TritonEventOrigin origin = TritonEventNative);
	HRESULT GetFormDataSnapshot (sysint form, sysint submitter, ITritonFormDataSnapshot** snapshot) const;
	HRESULT CheckValidity (sysint form, sysint field, bool interactive, VARIANT_BOOL* valid);
	HRESULT Submit (sysint form, sysint submitter, bool request, TritonEventOrigin origin = TritonEventNative);
	HRESULT ImplicitSubmit (sysint field);
	VOID Focus (sysint field);
};
