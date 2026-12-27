#include <windows.h>
#include "TritonGrapheme.h"
#include <float.h>
#include <limits.h>
#include <math.h>
#include <shlwapi.h>
#include <strsafe.h>
#include "Library\Core\CoreDefs.h"
#include "Library\Core\StringCore.h"
#include "../Published/TritonAPI.h"
#include "TritonForms.h"
#include "TritonTextContent.h"
#include "TritonUrlLoad.h"
#include "Gumbo/gumbo.h"

static const ULONG c_maxFormBytes = 8 * 1024 * 1024;

static HRESULT ReadUtf8 (PCSTR value, CStackBSTR& text)
{
	HRESULT hr;
	if(value)
	{
		INT count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value, -1, NULL, 0);
		CheckIfGetLastError(!count);
		text.Attach(SysAllocStringLen(NULL, count - 1));
		CheckAlloc(text);
		CheckIfGetLastError(!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value, -1, text, count));
	}
	hr = S_OK;

Cleanup:
	return hr;
}

static PCSTR AttributeText (const GumboNode* pNode, PCSTR name)
{
	const GumboAttribute* pAttribute = gumbo_get_attribute(&pNode->v.element.attributes, name);
	return pAttribute ? pAttribute->value : NULL;
}

static HRESULT ReadAttribute (const GumboNode* pNode, PCSTR name, CStackBSTR& result)
{
	return ReadUtf8(AttributeText(pNode, name), result);
}

static bool IsElement (const GumboNode* pNode, GumboTag tag)
{
	return pNode && GUMBO_NODE_ELEMENT == pNode->type && GUMBO_NAMESPACE_HTML == pNode->v.element.tag_namespace &&
		tag == pNode->v.element.tag;
}

static bool DisabledByFieldset (const GumboNode* pNode)
{
	const GumboNode* child = pNode;
	for(const GumboNode* parent = pNode->parent; parent; child = parent, parent = parent->parent)
	{
		if(IsElement(parent, GUMBO_TAG_FIELDSET) && AttributeText(parent, "disabled"))
		{
			const GumboVector& siblings = parent->v.element.children;
			const GumboNode* legend = NULL;
			for(UINT i = 0; i < siblings.length; i++)
			{
				const GumboNode* node = static_cast<const GumboNode*>(siblings.data[i]);
				if(IsElement(node, GUMBO_TAG_LEGEND))
				{
					legend = node;
					break;
				}
			}
			if(child != legend)
			{
				return true;
			}
		}
	}
	return false;
}

static HRESULT CollectText (const GumboNode* pNode, CMemoryStream& bytes)
{
	HRESULT hr = S_OK;
	if(GUMBO_NODE_TEXT == pNode->type || GUMBO_NODE_WHITESPACE == pNode->type || GUMBO_NODE_CDATA == pNode->type)
	{
		ULONG written;
		PCSTR text = pNode->v.text.text;
		hr = bytes.Write(text, TStrLenChecked(text), &written);
	}
	else if(GUMBO_NODE_ELEMENT == pNode->type && !IsElement(pNode, GUMBO_TAG_SCRIPT) && !IsElement(pNode, GUMBO_TAG_STYLE))
	{
		for(UINT i = 0; i < pNode->v.element.children.length; i++)
		{
			Check(CollectText(static_cast<const GumboNode*>(pNode->v.element.children.data[i]), bytes));
		}
	}

Cleanup:
	return hr;
}

static HRESULT ReadContent (const GumboNode* pNode, CStackBSTR& value, bool fCollapse)
{
	HRESULT hr;
	CMemoryStream bytes;
	ULONG written;
	Check(CollectText(pNode, bytes));
	Check(bytes.Write("", 1, &written));
	if(fCollapse)
	{
		PSTR text = const_cast<PSTR>(bytes.TGetReadPtr<CHAR>());
		UINT next = 0;
		bool fSpace = false;
		for(UINT i = 0; text[i]; i++)
		{
			CHAR ch = text[i];
			if(' ' == ch || '\t' == ch || '\r' == ch || '\n' == ch || '\f' == ch)
			{
				fSpace = 0 != next;
			}
			else
			{
				if(fSpace)
				{
					text[next++] = ' ';
				}
				text[next++] = ch;
				fSpace = false;
			}
		}
		text[next] = '\0';
	}
	hr = ReadUtf8(bytes.TGetReadPtr<CHAR>(), value);

Cleanup:
	return hr;
}

static INT IntegerAttribute (const GumboNode* pNode, PCSTR name, INT fallback, INT minimum, INT maximum)
{
	PCSTR text = AttributeText(pNode, name);
	if(!text)
	{
		return fallback;
	}
	while(' ' == *text || '\t' == *text || '\r' == *text || '\n' == *text || '\f' == *text)
	{
		text++;
	}
	bool fNegative = '-' == *text;
	if(fNegative || '+' == *text)
	{
		text++;
	}
	if(*text < '0' || *text > '9')
	{
		return fallback;
	}
	INT value = 0;
	const INT limit = fNegative ? -SHRT_MIN : SHRT_MAX;
	while(*text >= '0' && *text <= '9')
	{
		INT digit = *text++ - '0';
		value = min(limit, 10 * value + digit);
	}
	INT number = fNegative ? -value : value;
	return number < minimum ? fallback : min(number, maximum);
}

LONG TritonTextLimit (const GumboNode* node, bool maximum)
{
	return IntegerAttribute(node, maximum ? "maxlength" : "minlength", -1, 0, TritonMaxFieldLength);
}

SHORT TritonTabIndex (const GumboNode* node, SHORT fallback)
{
	return static_cast<SHORT>(IntegerAttribute(node, "tabindex", fallback, SHRT_MIN, SHRT_MAX));
}

static HRESULT ReadOptions (const GumboNode* pNode, TritonFormOptions& options, bool fOverride)
{
	HRESULT hr;
	Check(ReadAttribute(pNode, fOverride ? "formaction" : "action", options.action));
	Check(ReadAttribute(pNode, fOverride ? "formmethod" : "method", options.method));
	Check(ReadAttribute(pNode, fOverride ? "formenctype" : "enctype", options.enctype));
	Check(ReadAttribute(pNode, fOverride ? "formtarget" : "target", options.target));
	options.fNoValidate = NULL != AttributeText(pNode, fOverride ? "formnovalidate" : "novalidate");

Cleanup:
	return hr;
}

TritonFormString::TritonFormString () : m_overridden(false)
{
}

HRESULT TritonFormString::SetOverride (BSTR value)
{
	HRESULT hr = S_OK;
	BSTR copy = SysAllocStringLen(value, SysStringLen(value));
	CheckAlloc(copy);
	Attach(copy);
	m_overridden = true;

Cleanup:
	return hr;
}

HRESULT TritonFormString::CopyOverride (const TritonFormString& source)
{
	return source.m_overridden ? SetOverride(source) : S_OK;
}

SIZE_T TritonFormString::OverrideBytes () const
{
	return m_overridden ? SysStringByteLen(*this) : 0;
}

TritonFormOptions::TritonFormOptions () : fNoValidate(false)
{
}

TritonFormControl::TritonFormControl (sysint iElement, sysint iForm) : kind(Text), element(iElement), form(iForm), tabIndex(0),
	columns(20), rows(1), maxLength(TritonMaxFieldLength), minLength(0), fDisabled(false), fReadOnly(false),
	fFieldsetDisabled(false), fDisabledOverride(false), fOwnDisabled(false), fReadOnlyOverride(false), fRequired(false), fMultiple(false),
	fDefaultCheckedOverride(false), fDefaultChecked(false), fChecked(false), fIndeterminate(false), fCaptionFromMarkup(false),
	fHasValue(false), fValidating(false), choiceFirstRow(0), choiceCursor(-1), choiceAnchor(-1),
	selectionStart(0), selectionEnd(0),
	textRevision(0), selectionBackward(false), textTrailing(false), textScrollX(0.0f), textScrollY(0.0f), textColumn(-1.0f)
{
}

TritonFormControl::~TritonFormControl ()
{
	ClearChangeBaseline();
	for(sysint i = 0; i < choices.Length(); i++)
	{
		__delete choices[i];
	}
}

VOID TritonFormControl::SetDisabled (bool disabled)
{
	fDisabledOverride = true;
	fOwnDisabled = disabled;
	fDisabled = fFieldsetDisabled || disabled;
}

VOID TritonFormControl::ClearChangeBaseline ()
{
	if(Password == kind && changeBaseline)
	{
		SecureZeroMemory(static_cast<BSTR>(changeBaseline), changeBaseline.Length() * sizeof(WCHAR));
	}
	changeBaseline.Clear();
}

bool TritonFormControl::IsText () const
{
	return Text == kind || Password == kind || TextArea == kind;
}

bool TritonFormControl::IsChoice () const
{
	return Checkbox == kind || Radio == kind;
}

bool TritonFormControl::IsSimple () const
{
	return IsChoice() || Button == kind || Reset == kind || Submit == kind;
}

bool TritonFormControl::IsWindowless () const
{
	return Hidden != kind;
}

bool TritonFormControl::IsPicker () const
{
	return Select == kind || Date == kind || File == kind;
}

bool TritonFormControl::IsListBox () const
{
	return Select == kind && (fMultiple || rows > 1);
}

bool TritonFormControl::IsNumber () const
{
	return Text == kind && 0 == lstrcmpW(type, L"number");
}

sysint TritonFormControl::SelectedOption () const
{
	for(sysint i = 0; i < choices.Length(); i++)
	{
		if(choices[i]->fSelected)
		{
			return i;
		}
	}
	return -1;
}

// Called after all surviving and incoming options have transferred their
// state. An explicitly selected incoming option wins in a single-select.
VOID TritonFormControl::ReconcileChoices (const TritonFormControl& previous, sysint retained)
{
	sysint first = -1;
	sysint chosen = -1;
	for(sysint i = 0; i < choices.Length(); ++i)
	{
		TritonFormOption& option = *choices[i];
		if(first < 0 && !option.fDisabled)
		{
			first = i;
		}
		if(option.fSelected && (chosen < 0 || option.element != retained))
		{
			chosen = i;
		}
		option.fSelected = false;
	}
	if(chosen < 0 && rows == 1)
	{
		// Fall back after losing a selection or gaining the first enabled
		// option. Preserve an explicitly cleared selection.
		sysint enabled = 0;
		while(enabled < previous.choices.Length() && previous.choices[enabled]->fDisabled)
		{
			++enabled;
		}
		if(previous.fMultiple || previous.SelectedOption() >= 0 || enabled == previous.choices.Length())
		{
			chosen = first;
		}
	}
	if(chosen >= 0)
	{
		choices[chosen]->fSelected = true;
	}
}

sysint TritonFormControl::RowForOption (sysint option) const
{
	for(sysint i = 0; i < choiceRows.Length(); i++)
	{
		if(choiceRows[i] == option)
		{
			return i;
		}
	}
	return -1;
}

sysint TritonFormControl::FirstChoiceRow (sysint visible) const
{
	return min(choiceFirstRow, max(0, choiceRows.Length() - visible));
}

BSTR TritonFormControl::ButtonCaption () const
{
	return fCaptionFromMarkup || (!defaultValue && !SysStringLen(value)) ? static_cast<BSTR>(caption) : static_cast<BSTR>(value);
}

PCWSTR TritonFormControl::FileDisplayName (UINT& length) const
{
	const UINT prefix = StaticLength(L"C:\\fakepath\\");
	length = SysStringLen(value);
	if(filePath && length > prefix)
	{
		length -= prefix;
		return static_cast<BSTR>(value) + prefix;
	}
	length = 0;
	return NULL;
}

bool TritonFormControl::CanFocus () const
{
	return Hidden != kind && !fDisabled;
}

bool TritonFormControl::IsRadioPeer (const TritonFormControl& other) const
{
	return Radio == kind && Radio == other.kind && form == other.form && SysStringLen(name) &&
		0 == lstrcmpW(name, other.name);
}

CTritonForms::CTritonForms () : m_undoUnits(0), m_pSite(NULL)
{
}

CTritonForms::~CTritonForms ()
{
	while(m_textUndo.Length())
	{
		RemoveTextUndo(m_textUndo.Length() - 1);
	}
	for(sysint i = 0; i < m_fields.Length(); i++)
	{
		__delete m_fields[i];
	}
	for(sysint i = 0; i < m_forms.Length(); i++)
	{
		__delete m_forms[i];
	}
}

HRESULT CTritonForms::AddForm (const GumboNode* pNode, sysint element, sysint* pForm)
{
	HRESULT hr;
	TritonForm* pNew = __new TritonForm;
	CheckAlloc(pNew);
	pNew->element = element;
	pNew->resetting = false;
	pNew->submitting = false;
	Check(ReadAttribute(pNode, "name", pNew->name));
	Check(ReadOptions(pNode, pNew->options, false));
	Check(m_forms.Append(pNew));
	*pForm = m_forms.Length() - 1;
	pNew = NULL;

Cleanup:
	SafeDelete(pNew);
	return hr;
}

HRESULT TritonFormOption::Read (const GumboNode* node, bool disabled)
{
	HRESULT hr;
	pSource = node;
	element = -1;
	grouped = false;
	fDisabled = disabled || NULL != AttributeText(node, "disabled");
	fDefaultSelected = NULL != AttributeText(node, "selected");
	fDefaultSelectedOverride = false;
	fSelected = fDefaultSelected;
	Check(ReadContent(node, label, true));
	Check(ReadAttribute(node, "value", value));
	if(!value)
	{
		value.Attach(SysAllocStringLen(label, label.Length()));
		CheckAlloc(value);
	}
	Check(ReadAttribute(node, "label", label));

Cleanup:
	return hr;
}

HRESULT TritonFormOption::Text (const GumboNode* node, BSTR* text) const
{
	HRESULT hr;
	CStackBSTR content;
	CheckIf(!text, E_POINTER);
	*text = NULL;
	// An explicit label may differ from the text in the DOM.
	Check(ReadContent(node, content, true));
	*text = content.Detach();

Cleanup:
	return hr;
}

SIZE_T TritonFormOption::Payload () const
{
	return sizeof(*this) + SysStringByteLen(value) + SysStringByteLen(label) + SysStringByteLen(group);
}

static HRESULT ReadChoices (const GumboNode* pNode, TritonFormControl& field, bool fDisabled, bool grouped = false)
{
	HRESULT hr = S_OK;
	TritonFormOption* pChoice = NULL;
	bool heading = grouped;
	const GumboVector& children = pNode->v.element.children;
	for(UINT i = 0; i < children.length; i++)
	{
		const GumboNode* node = static_cast<const GumboNode*>(children.data[i]);
		if(IsElement(node, GUMBO_TAG_OPTION))
		{
			CheckIf(field.choices.Length() >= TritonMaxOptions, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
			pChoice = __new TritonFormOption;
			CheckAlloc(pChoice);
			Check(pChoice->Read(node, fDisabled));
			pChoice->grouped = grouped;
			const sysint index = field.choices.Length();
			if(heading)
			{
				Check(ReadAttribute(pNode, "label", pChoice->group));
				Check(field.choiceRows.Append(-index - 1));
				heading = false;
			}
			Check(field.choiceRows.Append(index));
			Check(field.choices.Append(pChoice));
			pChoice = NULL;
		}
		else if(IsElement(node, GUMBO_TAG_OPTGROUP))
		{
			Check(ReadChoices(node, field, fDisabled || NULL != AttributeText(node, "disabled"), true));
		}
	}

Cleanup:
	SafeDelete(pChoice);
	return hr;
}

static VOID ResetChoices (TritonFormControl& field)
{
	field.choiceFirstRow = 0;
	field.choiceCursor = -1;
	field.choiceAnchor = -1;
	sysint first = -1;
	sysint selected = -1;
	for(sysint i = 0; i < field.choices.Length(); i++)
	{
		TritonFormOption& option = *field.choices[i];
		option.fSelected = option.fDefaultSelected;
		if(option.fSelected)
		{
			if(!field.fMultiple && selected >= 0)
			{
				field.choices[selected]->fSelected = false;
			}
			selected = i;
		}
		if(first < 0 && !option.fDisabled)
		{
			first = i;
		}
	}
	if(!field.fMultiple && field.rows == 1 && selected < 0 && first >= 0)
	{
		field.choices[first]->fSelected = true;
	}
}

HRESULT CTritonForms::AddControl (const GumboNode* pNode, sysint element, sysint form, sysint* pField)
{
	HRESULT hr;
	TritonFormControl* pNew = NULL;
	CStackBSTR type;
	CheckIf(m_fields.Length() >= 4096, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	pNew = __new TritonFormControl(element, form);
	CheckAlloc(pNew);
	Check(ReadAttribute(pNode, "type", type));
	Check(ReadAttribute(pNode, "name", pNew->name));
	Check(ReadAttribute(pNode, "form", pNew->formId));
	Check(ReadAttribute(pNode, "placeholder", pNew->placeholder));
	pNew->tabIndex = TritonTabIndex(pNode, 0);
	const LONG maximum = TritonTextLimit(pNode, true);
	const LONG minimum = TritonTextLimit(pNode, false);
	pNew->maxLength = maximum < 0 ? TritonMaxFieldLength : maximum;
	pNew->minLength = minimum < 0 ? 0 : minimum;
	pNew->fFieldsetDisabled = DisabledByFieldset(pNode);
	pNew->fOwnDisabled = NULL != AttributeText(pNode, "disabled");
	pNew->fDisabled = pNew->fFieldsetDisabled || pNew->fOwnDisabled;
	pNew->fReadOnly = NULL != AttributeText(pNode, "readonly");
	pNew->fRequired = NULL != AttributeText(pNode, "required");
	pNew->fDefaultChecked = pNew->fChecked = NULL != AttributeText(pNode, "checked");
	pNew->fMultiple = NULL != AttributeText(pNode, "multiple");
	PCWSTR name = L"text";
	if(IsElement(pNode, GUMBO_TAG_TEXTAREA))
	{
		pNew->kind = TritonFormControl::TextArea;
		pNew->rows = IntegerAttribute(pNode, "rows", 2, 1, 100);
		pNew->columns = IntegerAttribute(pNode, "cols", 20, 1, 300);
		name = L"textarea";
		Check(ReadContent(pNode, pNew->defaultValue, false));
	}
	else if(IsElement(pNode, GUMBO_TAG_SELECT))
	{
		pNew->kind = TritonFormControl::Select;
		pNew->rows = IntegerAttribute(pNode, "size", pNew->fMultiple ? 4 : 1, 1, TritonMaxSelectRows);
		name = pNew->fMultiple ? L"select-multiple" : L"select-one";
		Check(ReadChoices(pNode, *pNew, false));
		ResetChoices(*pNew);
	}
	else
	{
		bool fButton = IsElement(pNode, GUMBO_TAG_BUTTON);
		Check(ReadAttribute(pNode, "value", pNew->defaultValue));
		pNew->fHasValue = NULL != static_cast<BSTR>(pNew->defaultValue);
		const bool explicitSubmit = type && 0 == lstrcmpiW(type, L"submit");
		const bool autoButton = fButton && !explicitSubmit &&
			(AttributeText(pNode, "command") || AttributeText(pNode, "commandfor") || IsElement(pNode->parent, GUMBO_TAG_SELECT));
		if(type && 0 == lstrcmpiW(type, L"reset"))
		{
			pNew->kind = TritonFormControl::Reset;
			name = L"reset";
		}
		else if(autoButton || (type && 0 == lstrcmpiW(type, L"button")))
		{
			pNew->kind = TritonFormControl::Button;
			name = L"button";
		}
		else if(fButton || explicitSubmit)
		{
			pNew->kind = TritonFormControl::Submit;
			name = L"submit";
			Check(ReadOptions(pNode, pNew->overrides, true));
		}
		else if(type)
		{
			static const struct { PCWSTR name; TritonFormControl::Kind kind; } kinds[] =
			{
				{L"hidden", TritonFormControl::Hidden}, {L"password", TritonFormControl::Password},
				{L"checkbox", TritonFormControl::Checkbox}, {L"radio", TritonFormControl::Radio}, {L"file", TritonFormControl::File},
				{L"search", TritonFormControl::Text}, {L"email", TritonFormControl::Text}, {L"url", TritonFormControl::Text},
				{L"tel", TritonFormControl::Text}, {L"number", TritonFormControl::Text}, {L"date", TritonFormControl::Date}
			};
			for(UINT i = 0; i < ARRAYSIZE(kinds); i++)
			{
				if(0 == lstrcmpiW(type, kinds[i].name))
				{
					pNew->kind = kinds[i].kind;
					name = kinds[i].name;
					break;
				}
			}
		}
		pNew->columns = IntegerAttribute(pNode, "size", 20, 1, 300);
		if(!pNew->defaultValue && (TritonFormControl::Checkbox == pNew->kind || TritonFormControl::Radio == pNew->kind))
		{
			pNew->defaultValue.Attach(SysAllocString(L"on"));
			CheckAlloc(pNew->defaultValue);
		}
		if(TritonFormControl::File == pNew->kind)
		{
			// A path in the markup is never treated as a user's file selection.
			pNew->defaultValue.Clear();
		}
		if(fButton)
		{
			pNew->fCaptionFromMarkup = true;
			Check(ReadContent(pNode, pNew->caption, true));
		}
		else if(TritonFormControl::Submit == pNew->kind || TritonFormControl::Reset == pNew->kind || TritonFormControl::Button == pNew->kind)
		{
			PCWSTR label = pNew->defaultValue ? static_cast<BSTR>(pNew->defaultValue) :
				(TritonFormControl::Submit == pNew->kind ? L"Submit" : (TritonFormControl::Reset == pNew->kind ? L"Reset" : L""));
			pNew->caption.Attach(SysAllocString(label));
			CheckAlloc(pNew->caption);
			if(!pNew->defaultValue && TritonFormControl::Submit == pNew->kind)
			{
				pNew->defaultValue.Attach(SysAllocString(label));
				CheckAlloc(pNew->defaultValue);
			}
		}
	}
	pNew->type.Attach(SysAllocString(name));
	CheckAlloc(pNew->type);
	if(TritonFormControl::Date == pNew->kind || 0 == lstrcmpW(name, L"number"))
	{
		Check(ReadAttribute(pNode, "min", pNew->minimum));
		Check(ReadAttribute(pNode, "max", pNew->maximum));
		Check(ReadAttribute(pNode, "step", pNew->step));
	}
	if(TritonFormControl::Date == pNew->kind)
	{
		SYSTEMTIME date;
		if(!ReadTritonFormDate(pNew->defaultValue, date))
		{
			pNew->defaultValue.Clear();
		}
	}
	pNew->value.Attach(SysAllocStringLen(pNew->defaultValue, pNew->defaultValue.Length()));
	CheckAlloc(pNew->value);
	Check(m_fields.Append(pNew));
	*pField = m_fields.Length() - 1;
	pNew = NULL;

Cleanup:
	SafeDelete(pNew);
	return hr;
}

VOID CTritonForms::ResolveOwners (const CTritonTextContent& content)
{
	for(sysint i = 0; i < m_fields.Length(); i++)
	{
		TritonFormControl& field = *m_fields[i];
		if(field.formId)
		{
			sysint element = field.formId.Length() ? content.FindId(field.formId) : -1;
			field.form = element >= 0 ? content.GetElement(element).iForm : -1;
		}
		if(TritonFormControl::Radio == field.kind && field.fChecked && field.name.Length())
		{
			for(sysint j = 0; j < i; j++)
			{
				TritonFormControl& earlier = *m_fields[j];
				if(TritonFormControl::Radio == earlier.kind && earlier.form == field.form && earlier.name &&
					0 == lstrcmpW(field.name, earlier.name))
				{
					earlier.fChecked = false;
				}
			}
		}
	}
}

VOID CTritonForms::SetSite (ITritonFormSite* pSite)
{
	m_pSite = pSite;
}

sysint CTritonForms::ControlCount () const
{
	return m_fields.Length();
}

sysint CTritonForms::FormCount () const
{
	return m_forms.Length();
}

const TritonForm& CTritonForms::Form (sysint index) const
{
	return *m_forms[index];
}

HRESULT CTritonForms::CopyFormOverrides (sysint index, const TritonForm& source)
{
	HRESULT hr;
	TritonForm& form = *m_forms[index];
	Check(form.name.CopyOverride(source.name));
	Check(form.options.action.CopyOverride(source.options.action));
	Check(form.options.method.CopyOverride(source.options.method));
	Check(form.options.enctype.CopyOverride(source.options.enctype));
	Check(form.options.target.CopyOverride(source.options.target));

Cleanup:
	return hr;
}

TritonFormControl& CTritonForms::Control (sysint index) const
{
	return *m_fields[index];
}

HRESULT CTritonForms::SetValue (sysint field, BSTR value)
{
	HRESULT hr;
	TritonFormControl& control = *m_fields[field];
	if(TritonFormControl::Select == control.kind)
	{
		LONG selected = -1;
		for(sysint i = 0; i < control.choices.Length(); i++)
		{
			if(0 == lstrcmpW(control.choices[i]->value, value))
			{
				selected = static_cast<LONG>(i);
				break;
			}
		}
		hr = SetSelectedIndex(field, selected);
	}
	else
	{
		if(TritonFormControl::Date == control.kind)
		{
			SYSTEMTIME date;
			if(!ReadTritonFormDate(value, date))
			{
				value = NULL;
			}
		}
		UINT length = SysStringLen(value);
		CheckIf(length > TritonMaxFieldLength, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		CheckIf(TritonFormControl::File == control.kind && length, E_ACCESSDENIED);
		BSTR copy = SysAllocStringLen(value, length);
		CheckAlloc(copy);
		if(control.IsText())
		{
			UINT written = 0;
			for(UINT i = 0; i < length; i++)
			{
				WCHAR ch = copy[i];
				if(L'\r' == ch || L'\n' == ch)
				{
					if(TritonFormControl::TextArea == control.kind)
					{
						if(L'\r' == ch && i + 1 < length && L'\n' == copy[i + 1])
						{
							i++;
						}
						copy[written++] = L'\n';
					}
				}
				else
				{
					copy[written++] = ch ? ch : L'\xfffd';
				}
			}
			if(written != length)
			{
				BSTR normalized = SysAllocStringLen(copy, written);
				SysFreeString(copy);
				copy = normalized;
				CheckAlloc(copy);
				length = written;
			}
		}
		control.value.Attach(copy);
		if(control.IsText())
		{
			DiscardTextUndo(field, false);
			control.ClearChangeBaseline();
			control.textRevision++;
			control.textColumn = -1.0f;
		}
		if(TritonFormControl::File == control.kind)
		{
			control.filePath.Clear();
		}
		control.selectionStart = min(control.selectionStart, length);
		control.selectionEnd = min(control.selectionEnd, length);
		if(m_pSite)
		{
			m_pSite->FormControlChanged(field);
		}
		hr = S_OK;
	}

Cleanup:
	return hr;
}

HRESULT CTritonForms::SetSelection (sysint field, DWORD start, DWORD end, bool backwards, bool trailing)
{
	HRESULT hr = S_OK;
	TritonFormControl& control = *m_fields[field];
	CheckIf(!control.IsText(), E_INVALIDARG);
	control.selectionEnd = min(end, control.value.Length());
	control.selectionStart = min(start, control.selectionEnd);
	control.selectionBackward = backwards && control.selectionStart != control.selectionEnd;
	control.textTrailing = trailing;
	if(m_pSite)
	{
		m_pSite->FormSelectionChanged(field);
	}

Cleanup:
	return hr;
}

VOID CTritonForms::RemoveTextUndo (sysint index)
{
	TextUndo entry;
	m_textUndo.Remove(index, &entry);
	const UINT units = SysStringLen(entry.value);
	m_undoUnits -= units;
	if(TritonFormControl::Password == Control(entry.field).kind && units)
	{
		SecureZeroMemory(entry.value, units * sizeof(WCHAR));
	}
	SysFreeString(entry.value);
}

VOID CTritonForms::DiscardTextUndo (sysint field, bool redoOnly)
{
	for(sysint i = m_textUndo.Length(); i > 0; i--)
	{
		const TextUndo& entry = m_textUndo[i - 1];
		if(entry.field == field && (!redoOnly || entry.redo))
		{
			RemoveTextUndo(i - 1);
		}
	}
}

VOID CTritonForms::BoundTextUndo ()
{
	while(m_textUndo.Length() > 128 || m_undoUnits > 512 * 1024)
	{
		RemoveTextUndo(0);
	}
}

sysint CTritonForms::FindTextUndo (sysint field, bool redo) const
{
	for(sysint i = 0, count = m_textUndo.Length(); i < count; i++)
	{
		sysint index = redo ? i : count - i - 1;
		if(m_textUndo[index].field == field && m_textUndo[index].redo == redo)
		{
			return index;
		}
	}
	return -1;
}

bool CTritonForms::CanUndoText (sysint field, bool redo) const
{
	const TritonFormControl& control = Control(field);
	return !control.fDisabled && !control.fReadOnly && FindTextUndo(field, redo) >= 0;
}

HRESULT CTritonForms::UndoText (sysint field, bool redo)
{
	HRESULT hr;
	TritonFormControl& control = Control(field);
	sysint i = FindTextUndo(field, redo);
	CheckIfIgnore(i < 0 || control.fDisabled || control.fReadOnly, S_FALSE);
	{
		TextUndo& entry = m_textUndo[i];
		const UINT units = SysStringLen(entry.value);
		BSTR saved = entry.value;
		entry.value = control.value.Detach();
		m_undoUnits = m_undoUnits - units + SysStringLen(entry.value);
		control.value.Attach(saved);
		SwapData(control.selectionStart, entry.start);
		SwapData(control.selectionEnd, entry.end);
		SwapData(control.selectionBackward, entry.backwards);
		SwapData(control.textTrailing, entry.trailing);
		entry.redo = !redo;
	}
	BoundTextUndo();
	control.textRevision++;
	control.textColumn = -1.0f;
	Changed(field);
	hr = S_OK;

Cleanup:
	return hr;
}

HRESULT CTritonForms::ReplaceText (sysint field, DWORD start, DWORD end, PCWSTR text, UINT length, TextEditMode mode)
{
	HRESULT hr;
	TritonFormControl& control = Control(field);
	const UINT oldLength = control.value.Length();
	CTritonGraphemeMap graphemes;
	CStackBSTR insert;
	CStackBSTR result;
	UINT used = 0;
	const bool multiline = TritonFormControl::TextArea == control.kind;
	CheckIf(!control.IsText() || start > end || end > oldLength || (length && !text), E_INVALIDARG);
	CheckIfIgnore(control.fDisabled || control.fReadOnly, NativeReplacement == mode ? E_ACCESSDENIED : S_FALSE);
	CheckIf(length > TRITON_MAX_INPUT_BYTES / sizeof(WCHAR), HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	if(NativeReplacement == mode)
	{
		CheckIfIgnore(TritonFormControl::Password == control.kind, E_ACCESSDENIED);
		CheckIfIgnore(length && !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, length, NULL, 0, NULL, NULL), E_INVALIDARG);
		// Selection setters expose UTF-16 offsets. Never widen a requested
		// replacement to consume text outside the host's selection.
		Check(graphemes.Build(control.value, oldLength));
		CheckIfIgnore(start != graphemes.Snap(start, false) || end != graphemes.Snap(end, true), E_INVALIDARG);
	}
	insert.Attach(SysAllocStringLen(NULL, length));
	CheckAlloc(insert);
	for(UINT i = 0; i < length; i++)
	{
		WCHAR ch = text[i];
		if(L'\r' == ch || L'\n' == ch)
		{
			if(multiline)
			{
				if(L'\r' == ch && i + 1 < length && L'\n' == text[i + 1])
				{
					i++;
				}
				insert[used++] = L'\n';
			}
		}
		else
		{
			insert[used++] = ch ? ch : L'\xfffd';
		}
	}
	{
		const UINT retained = oldLength - (end - start);
		const UINT available = control.maxLength > retained ? control.maxLength - retained : 0;
		if(NativeReplacement == mode)
		{
			// Host edits are all or nothing. Even an identical replacement
			// collapses a nonempty selection.
			CheckIfIgnore(!used && start == end, S_FALSE);
			CheckIfIgnore(retained > control.maxLength || used > available, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		}
		else
		{
			if(used > available)
			{
				Check(graphemes.Build(insert, used));
				used = graphemes.Snap(available, false);
			}
			CheckIfIgnore((!used && (start == end || length)) || (used == end - start &&
				0 == memcmp(static_cast<BSTR>(control.value) + start, static_cast<BSTR>(insert), used * sizeof(WCHAR))), S_FALSE);
		}
		result.Attach(SysAllocStringLen(NULL, retained + used));
		CheckAlloc(result);
		BSTR value = result;
		BSTR before = control.value;
		CopyMemory(value, before, start * sizeof(WCHAR));
		CopyMemory(value + start, static_cast<BSTR>(insert), used * sizeof(WCHAR));
		CopyMemory(value + start + used, before + end, (oldLength - end) * sizeof(WCHAR));
		if(NativeReplacement == mode)
		{
			// As with SetValue, retire field history and any pending user
			// change only after all validation and allocations succeeded.
			DiscardTextUndo(field, false);
			control.ClearChangeBaseline();
		}
		else
		{
			TextUndo entry = {field, before, control.selectionStart, control.selectionEnd,
				control.selectionBackward, control.textTrailing, false};
			Check(m_textUndo.Append(entry));
			control.value.Detach();
			m_undoUnits += oldLength;
			DiscardTextUndo(field, true);
			BoundTextUndo();
		}
		control.value.Attach(result.Detach());
		control.selectionStart = control.selectionEnd = start + used;
		control.selectionBackward = false;
		control.textTrailing = false;
		control.textColumn = -1.0f;
		control.textRevision++;
	}
	Changed(field);
	hr = S_OK;

Cleanup:
	return hr;
}

static PCWSTR FileName (PCWSTR path)
{
	PCWSTR slash = TStrRChr(path, L'\\');
	return slash ? slash + 1 : path;
}

HRESULT CTritonForms::SetFile (sysint field, PCWSTR path)
{
	HRESULT hr;
	TritonFormControl& control = *m_fields[field];
	CStackBSTR file;
	CStackBSTR value;
	CheckIf(TritonFormControl::File != control.kind || !path || !*path, E_INVALIDARG);
	file.Attach(SysAllocString(path));
	CheckAlloc(file);
	value.Attach(SysAllocString(L"C:\\fakepath\\"));
	CheckAlloc(value);
	Check(value.Append(FileName(path)));
	control.filePath.Attach(file.Detach());
	control.value.Attach(value.Detach());
	if(m_pSite)
	{
		m_pSite->FormControlChanged(field);
	}

Cleanup:
	return hr;
}

HRESULT CTritonForms::SetSelectedIndex (sysint field, LONG option)
{
	TritonFormControl& control = *m_fields[field];
	if(TritonFormControl::Select != control.kind)
	{
		return E_INVALIDARG;
	}
	for(sysint i = 0; i < control.choices.Length(); i++)
	{
		control.choices[i]->fSelected = i == option;
	}
	if(m_pSite)
	{
		m_pSite->FormControlChanged(field);
	}
	return S_OK;
}

HRESULT CTritonForms::SetOptionSelected (sysint field, sysint option, bool selected)
{
	HRESULT hr = S_OK;
	TritonFormControl& control = *m_fields[field];
	CheckIf(option < 0 || option >= control.choices.Length(), E_INVALIDARG);
	if(selected && !control.fMultiple)
	{
		hr = SetSelectedIndex(field, static_cast<LONG>(option));
	}
	else if(control.choices[option]->fSelected != selected)
	{
		control.choices[option]->fSelected = selected;
		Changed(field);
	}

Cleanup:
	return hr;
}

bool CTritonForms::ChooseOptions (sysint field, sysint option, bool range, bool toggle, bool all)
{
	TritonFormControl& control = *m_fields[field];
	const sysint anchor = control.choiceAnchor >= 0 ? control.choiceAnchor : option;
	bool changed = false;
	for(sysint i = 0; i < control.choices.Length(); i++)
	{
		TritonFormOption& choice = *control.choices[i];
		bool selected = i == option;
		if(control.fMultiple)
		{
			if(choice.fDisabled)
			{
				continue;
			}
			if(all)
			{
				selected = true;
			}
			else if(range)
			{
				selected = (i >= min(anchor, option) && i <= max(anchor, option)) || (toggle && choice.fSelected);
			}
			else if(toggle)
			{
				selected = choice.fSelected != (i == option);
			}
		}
		changed |= choice.fSelected != selected;
		choice.fSelected = selected;
	}
	if(!all)
	{
		if(!range || control.choiceAnchor < 0)
		{
			control.choiceAnchor = option;
		}
		control.choiceCursor = option;
	}
	if(changed)
	{
		Changed(field);
	}
	return changed;
}

VOID CTritonForms::SetChecked (sysint field, bool fChecked)
{
	TritonFormControl& control = *m_fields[field];
	control.fChecked = fChecked;
	if(fChecked && TritonFormControl::Radio == control.kind && control.name.Length())
	{
		for(sysint i = 0; i < m_fields.Length(); i++)
		{
			TritonFormControl& other = *m_fields[i];
			if(i != field && other.fChecked && TritonFormControl::Radio == other.kind && other.form == control.form &&
				other.name && 0 == lstrcmpW(other.name, control.name))
			{
				other.fChecked = false;
				if(m_pSite)
				{
					m_pSite->FormControlChanged(i);
				}
			}
		}
	}
	if(m_pSite)
	{
		m_pSite->FormControlChanged(field);
	}
}

HRESULT CTritonForms::Reset (sysint form, TritonEventOrigin origin)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonForms> self(this);
	TritonForm* active = NULL;
	CheckIf(form < 0 || form >= m_forms.Length(), E_INVALIDARG);
	CheckIfIgnore(m_forms[form]->resetting, S_FALSE);
	active = m_forms[form];
	active->resetting = true;
	if(m_pSite)
	{
		CTritonDomEvent reset(L"reset", origin, true, true);
		Check(m_pSite->DispatchFormEvent(*this, active->element, reset));
		CheckIfIgnore(reset.DefaultPrevented(), S_FALSE);
	}
	for(sysint i = 0; i < m_fields.Length(); i++)
	{
		TritonFormControl& field = *m_fields[i];
		if(field.form != form)
		{
			continue;
		}
		if(TritonFormControl::Select == field.kind)
		{
			ResetChoices(field);
			if(m_pSite)
			{
				m_pSite->FormControlChanged(i);
			}
		}
		else if(TritonFormControl::Radio == field.kind || TritonFormControl::Checkbox == field.kind)
		{
			SetChecked(i, field.fDefaultChecked);
		}
		else
		{
			Check(SetValue(i, field.defaultValue));
		}
	}
	// Keep host errors intact if the reset was canceled or a value failed.
	for(sysint i = 0; i < m_fields.Length(); ++i)
	{
		TritonFormControl& field = *m_fields[i];
		if(field.form == form && field.customError)
		{
			field.customError.Clear();
			Changed(i);
		}
	}

Cleanup:
	if(active)
	{
		active->resetting = false;
	}
	return hr;
}

VOID CTritonForms::Focus (sysint field)
{
	if(m_pSite && m_fields[field]->CanFocus())
	{
		m_pSite->FocusFormControl(field);
	}
}

VOID CTritonForms::Changed (sysint field)
{
	if(m_pSite)
	{
		m_pSite->FormControlChanged(field);
	}
}

static HRESULT WriteFormBytes (CMemoryStream& body, const VOID* pcvBytes, ULONG count)
{
	HRESULT hr;
	ULONG written;

	CheckIf(count > c_maxFormBytes - body.DataRemaining(), HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	hr = body.Write(pcvBytes, count, &written);

Cleanup:
	return hr;
}

// Normalization is done before UTF-8 conversion so all three encodings use the same line breaks.
static HRESULT FormUtf8 (PCWSTR value, UINT length, CMemoryStream& bytes)
{
	HRESULT hr = S_OK;
	PWSTR normalized = NULL;
	PSTR encoded = NULL;
	if(length)
	{
		CheckIf(length > c_maxFormBytes / 4, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		normalized = __new WCHAR[2 * length];
		CheckAlloc(normalized);
		UINT count = 0;
		for(UINT i = 0; i < length; i++)
		{
			WCHAR ch = value[i];
			if(L'\n' == ch || L'\r' == ch)
			{
				if(L'\r' == ch && i + 1 < length && L'\n' == value[i + 1])
				{
					i++;
				}
				normalized[count++] = L'\r';
				normalized[count++] = L'\n';
			}
			else
			{
				normalized[count++] = ch;
			}
		}
		INT lengthUtf8 = WideCharToMultiByte(CP_UTF8, 0, normalized, count, NULL, 0, NULL, NULL);
		CheckIfGetLastError(!lengthUtf8);
		encoded = __new CHAR[lengthUtf8];
		CheckAlloc(encoded);
		CheckIfGetLastError(!WideCharToMultiByte(CP_UTF8, 0, normalized, count, encoded, lengthUtf8, NULL, NULL));
		hr = WriteFormBytes(bytes, encoded, lengthUtf8);
	}

Cleanup:
	SafeDeleteArray(encoded);
	SafeDeleteArray(normalized);
	return hr;
}

enum TritonFormEncoding { FormUrlEncoded, FormMultipart, FormText };

static HRESULT WriteFormString (CMemoryStream& body, PCWSTR value, UINT length, TritonFormEncoding encoding, bool fQuoted = false)
{
	HRESULT hr;
	CMemoryStream utf8;
	Check(FormUtf8(value, length, utf8));
	PCSTR bytes = utf8.TGetReadPtr<CHAR>();
	if(FormUrlEncoded == encoding || fQuoted)
	{
		static const CHAR hex[] = "0123456789ABCDEF";
		UINT start = 0;
		UINT count = utf8.DataRemaining();
		for(UINT i = 0; i < count; i++)
		{
			BYTE ch = static_cast<BYTE>(bytes[i]);
			bool fEscape = fQuoted ? ('"' == ch || '\r' == ch || '\n' == ch) :
				!(('a' <= ch && ch <= 'z') || ('A' <= ch && ch <= 'Z') || ('0' <= ch && ch <= '9') ||
					'*' == ch || '-' == ch || '_' == ch || '.' == ch);
			if(fEscape)
			{
				CHAR escaped[] = {'%', hex[ch >> 4], hex[ch & 15]};
				if(i > start)
				{
					Check(WriteFormBytes(body, bytes + start, i - start));
				}
				if(!fQuoted && ' ' == ch)
				{
					Check(WriteFormBytes(body, SLP("+")));
				}
				else
				{
					Check(WriteFormBytes(body, escaped, ARRAYSIZE(escaped)));
				}
				start = i + 1;
			}
		}
		if(count > start)
		{
			Check(WriteFormBytes(body, bytes + start, count - start));
		}
	}
	else if(utf8.DataRemaining())
	{
		Check(WriteFormBytes(body, bytes, utf8.DataRemaining()));
	}

Cleanup:
	return hr;
}

static HRESULT WriteFileBody (CMemoryStream& body, PCWSTR path)
{
	HRESULT hr;
	HANDLE hFile = INVALID_HANDLE_VALUE;
	LARGE_INTEGER size;

	CheckIfIgnore(!path || !*path, S_OK);

	hFile = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
	CheckIfGetLastError(INVALID_HANDLE_VALUE == hFile);

	CheckIf(GetFileType(hFile) != FILE_TYPE_DISK, E_INVALIDARG);
	CheckIfGetLastError(!GetFileSizeEx(hFile, &size));
	CheckIf(size.QuadPart < 0 || size.QuadPart > c_maxFormBytes - body.DataRemaining(), HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));

	for(ULONG remaining = size.LowPart; remaining;)
	{
		BYTE buffer[8192];
		DWORD read;
		CheckIfGetLastError(!ReadFile(hFile, buffer, min(remaining, sizeof(buffer)), &read, NULL));
		CheckIf(!read, STG_E_READFAULT);
		Check(WriteFormBytes(body, buffer, read));
		remaining -= read;
	}

	hr = S_OK;

Cleanup:
	SafeCloseFileHandle(hFile);
	return hr;
}

static HRESULT WriteEntry (CMemoryStream& body, TritonFormEncoding encoding, PCSTR boundary, PCWSTR name, PCWSTR value, PCWSTR file)
{
	HRESULT hr;
	PCWSTR text = file ? FileName(file) : value;
	UINT textLength = text ? TStrLenChecked(text) : 0;
	if(FormMultipart == encoding)
	{
		Check(WriteFormBytes(body, SLP("--")));
		Check(WriteFormBytes(body, boundary, TStrLenChecked(boundary)));
		Check(WriteFormBytes(body, SLP("\r\nContent-Disposition: form-data; name=\"")));
		Check(WriteFormString(body, name, TStrLenChecked(name), encoding, true));
		Check(WriteFormBytes(body, SLP("\"")));
		if(file)
		{
			Check(WriteFormBytes(body, SLP("; filename=\"")));
			Check(WriteFormString(body, text, textLength, encoding, true));
			Check(WriteFormBytes(body, SLP("\"\r\nContent-Type: application/octet-stream")));
		}
		Check(WriteFormBytes(body, SLP("\r\n\r\n")));
	}
	else
	{
		if(FormUrlEncoded == encoding && body.DataRemaining())
		{
			Check(WriteFormBytes(body, SLP("&")));
		}
		Check(WriteFormString(body, name, TStrLenChecked(name), encoding));
		Check(WriteFormBytes(body, SLP("=")));
	}
	if(file && FormMultipart == encoding)
	{
		Check(WriteFileBody(body, file));
	}
	else
	{
		Check(WriteFormString(body, text, textLength, encoding));
	}
	if(FormUrlEncoded != encoding)
	{
		Check(WriteFormBytes(body, SLP("\r\n")));
	}

Cleanup:
	return hr;
}

CTritonFormData::CTritonFormData () : m_units(0)
{
}

CTritonFormData::~CTritonFormData ()
{
	for(sysint i = 0; i < m_entries.Length(); ++i)
	{
		SysFreeString(m_entries[i].name);
		SysFreeString(m_entries[i].value);
		SysFreeString(m_entries[i].file);
	}
}

HRESULT CTritonFormData::Append (DWORD kind, PCWSTR name, UINT nameLength, PCWSTR value, UINT valueLength,
	PCWSTR file, UINT fileLength)
{
	HRESULT hr;
	CStackBSTR storedName, storedValue, storedFile;
	const UINT remaining = c_maxFormBytes / sizeof(WCHAR) - m_units;
	CheckIf(m_entries.Length() >= 65536 || nameLength > remaining || valueLength > remaining - nameLength ||
		fileLength > remaining - nameLength - valueLength, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	storedName.Attach(SysAllocStringLen(name, nameLength));
	storedValue.Attach(SysAllocStringLen(value, valueLength));
	CheckAlloc(storedName);
	CheckAlloc(storedValue);
	if(file)
	{
		storedFile.Attach(SysAllocStringLen(file, fileLength));
		CheckAlloc(storedFile);
	}
	{
		const Entry entry = {storedName, storedValue, storedFile, kind};
		Check(m_entries.Append(entry));
	}
	m_units += nameLength + valueLength + fileLength;
	storedName.Detach();
	storedValue.Detach();
	storedFile.Detach();

Cleanup:
	return hr;
}

HRESULT CTritonFormData::AppendText (PCWSTR name, PCWSTR value)
{
	HRESULT hr;
	size_t nameLength = 0;
	size_t valueLength = 0;
	const size_t limit = c_maxFormBytes / sizeof(WCHAR) - m_units + 1;
	CheckIf(!name || !value, E_INVALIDARG);
	CheckIf(FAILED(StringCchLengthW(name, limit, &nameLength)) ||
		FAILED(StringCchLengthW(value, limit - nameLength, &valueLength)), HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	hr = Append(TritonFormDataText, name, static_cast<UINT>(nameLength), value, static_cast<UINT>(valueLength));

Cleanup:
	return hr;
}

sysint CTritonFormData::Count () const
{
	return m_entries.Length();
}

BSTR CTritonFormData::Name (sysint index) const
{
	return m_entries[index].name;
}

BSTR CTritonFormData::Value (sysint index) const
{
	return m_entries[index].value;
}

bool CTritonFormData::IsFile (sysint index) const
{
	return m_entries[index].file != NULL;
}

// This object owns only copied entries. It retains no document, element
// or form model and never needs to contact the presentation after capture.
class CTritonFormDataSnapshot : public CBaseUnknown, public ITritonFormDataSnapshot
{
	friend class CTritonFormData;
	friend class CTritonForms;

	CTritonFormData m_data;
	DWORD m_thread;

public:
	CTritonFormDataSnapshot () : m_thread(GetCurrentThreadId())
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonFormDataSnapshot)
		*ppvObj = NULL;
	END_UNK_MAP

	IFACEMETHODIMP get_length (LONG* length)
	{
		HRESULT hr = S_OK;
		CheckIf(!length, E_POINTER);
		*length = 0;
		CheckIf(m_thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
		*length = static_cast<LONG>(m_data.Count());

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP GetEntry (LONG index, BSTR* name, BSTR* value, DWORD* kind)
	{
		HRESULT hr = S_OK;
		CStackBSTR key;
		CStackBSTR text;
		if(name)
		{
			*name = NULL;
		}
		if(value)
		{
			*value = NULL;
		}
		if(kind)
		{
			*kind = 0;
		}
		CheckIf(!name || !value || !kind, E_POINTER);
		CheckIf(name == value, E_INVALIDARG);
		CheckIf(m_thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
		CheckIf(index < 0 || index >= m_data.Count(), DISP_E_BADINDEX);
		const CTritonFormData::Entry& entry = m_data.m_entries[index];
		key.Attach(SysAllocStringLen(entry.name, SysStringLen(entry.name)));
		CheckAlloc(key);
		if(TritonFormDataText == entry.kind)
		{
			text.Attach(SysAllocStringLen(entry.value, SysStringLen(entry.value)));
			CheckAlloc(text);
		}
		*name = key.Detach();
		*value = text.Detach();
		*kind = entry.kind;

	Cleanup:
		return hr;
	}
};

// Each submission owns its collected data. Copy it only on demand and
// publish the immutable copy only after every entry has succeeded.
HRESULT CTritonFormData::CopySnapshot (ITritonFormDataSnapshot** snapshot)
{
	HRESULT hr;
	if(!m_snapshot)
	{
		TStackRef<CTritonFormDataSnapshot> result;
		result.Attach(__new CTritonFormDataSnapshot);
		CheckAlloc(result);
		for(sysint i = 0; i < m_entries.Length(); ++i)
		{
			const Entry& entry = m_entries[i];
			// Never copy passwords or file paths into the public snapshot.
			BSTR text = TritonFormDataText == entry.kind ? entry.value : NULL;
			Check(result->m_data.Append(entry.kind, entry.name, SysStringLen(entry.name), text, SysStringLen(text)));
		}
		m_snapshot.Attach(result.Detach());
	}
	hr = m_snapshot.CopyTo(snapshot);

Cleanup:
	return hr;
}

HRESULT CTritonForms::GetFormDataSnapshot (sysint form, sysint submitter, ITritonFormDataSnapshot** snapshot) const
{
	HRESULT hr;
	TStackRef<CTritonFormDataSnapshot> result;
	CheckIf(!snapshot, E_POINTER);
	*snapshot = NULL;
	CheckIf(!m_pSite, OLE_E_NOCONNECTION);
	CheckIf(!ValidSubmitter(form, submitter), E_INVALIDARG);
	result.Attach(__new CTritonFormDataSnapshot);
	CheckAlloc(result);
	Check(CollectData(form, submitter, result->m_data, true));
	*snapshot = result.Detach();

Cleanup:
	return hr;
}

bool CTritonForms::ValidSubmitter (sysint form, sysint submitter) const
{
	return form >= 0 && form < m_forms.Length() && (submitter == -1 ||
		(submitter >= 0 && submitter < m_fields.Length() && m_fields[submitter]->form == form &&
		TritonFormControl::Submit == m_fields[submitter]->kind));
}

HRESULT CTritonForms::CollectData (sysint form, sysint submitter, CTritonFormData& data, bool redact) const
{
	HRESULT hr;
	// QVM uses the standard spelling to select the code page for subsequent multipart entries.
	Check(data.Append(TritonFormDataText, SLP(L"_charset_"), SLP(L"UTF-8")));
	for(sysint i = 0; i < m_fields.Length(); i++)
	{
		const TritonFormControl& field = *m_fields[i];
		if(field.form != form || field.fDisabled || !field.name || !*static_cast<BSTR>(field.name))
		{
			continue;
		}
		switch(field.kind)
		{
		case TritonFormControl::Hidden:
			if(0 == lstrcmpiW(field.name, L"_charset_"))
			{
				continue;
			}
			break;
		case TritonFormControl::Submit:
			if(i != submitter)
			{
				continue;
			}
			break;
		case TritonFormControl::Reset:
		case TritonFormControl::Button:
			continue;
		case TritonFormControl::Checkbox:
		case TritonFormControl::Radio:
			if(!field.fChecked)
			{
				continue;
			}
			break;
		case TritonFormControl::Select:
			for(sysint j = 0; j < field.choices.Length(); j++)
			{
				const TritonFormOption& option = *field.choices[j];
				if(option.fSelected && !option.fDisabled)
				{
					Check(data.Append(TritonFormDataText, field.name, SysStringLen(field.name),
						option.value, SysStringLen(option.value)));
				}
			}
			continue;
		case TritonFormControl::File:
			// Never copy a local path into a snapshot, even temporarily.
			if(redact)
			{
				Check(data.Append(TritonFormDataFile, field.name, SysStringLen(field.name), NULL, 0));
			}
			else
			{
				Check(data.Append(TritonFormDataFile, field.name, SysStringLen(field.name), NULL, 0,
					field.filePath ? static_cast<BSTR>(field.filePath) : L"", SysStringLen(field.filePath)));
			}
			continue;
		case TritonFormControl::Password:
			// Keep the kind even for the encoder. A formdata listener can
			// request a redacted copy after the controls have changed.
			Check(data.Append(TritonFormDataPassword, field.name, SysStringLen(field.name),
				redact ? NULL : static_cast<BSTR>(field.value), redact ? 0 : SysStringLen(field.value)));
			continue;
		}
		Check(data.Append(TritonFormDataText, field.name, SysStringLen(field.name), field.value, SysStringLen(field.value)));
	}

Cleanup:
	return hr;
}

HRESULT CTritonForms::Encode (const CTritonFormData& data, bool fPost, PCWSTR enctype, CMemoryStream& body, CStackBSTR& type)
{
	HRESULT hr = S_OK;
	TritonFormEncoding encoding = FormUrlEncoded;
	CHAR boundary[64] = {0};
	if(fPost && enctype && 0 == lstrcmpiW(enctype, L"multipart/form-data"))
	{
		encoding = FormMultipart;
		GUID id;
		WCHAR guid[40];
		Check(CoCreateGuid(&id));
		CheckIf(!StringFromGUID2(id, guid, ARRAYSIZE(guid)), E_UNEXPECTED);
		guid[37] = L'\0';
		CheckIfGetLastError(!WideCharToMultiByte(CP_UTF8, 0, guid + 1, -1, boundary, ARRAYSIZE(boundary), NULL, NULL));
		type.Attach(SysAllocString(L"multipart/form-data; boundary="));
		CheckAlloc(type);
		Check(type.Append(guid + 1));
	}
	else if(fPost && enctype && 0 == lstrcmpiW(enctype, L"text/plain"))
	{
		encoding = FormText;
		type.Attach(SysAllocString(L"text/plain"));
		CheckAlloc(type);
	}
	else
	{
		type.Attach(SysAllocString(L"application/x-www-form-urlencoded"));
		CheckAlloc(type);
	}

	for(sysint i = 0; i < data.m_entries.Length(); ++i)
	{
		const CTritonFormData::Entry& entry = data.m_entries[i];
		Check(WriteEntry(body, encoding, boundary, entry.name, entry.value, entry.file));
	}
	if(FormMultipart == encoding)
	{
		Check(WriteFormBytes(body, SLP("--")));
		Check(WriteFormBytes(body, boundary, TStrLenChecked(boundary)));
		Check(WriteFormBytes(body, SLP("--\r\n")));
	}

Cleanup:
	return hr;
}

static bool FormAsciiLetterOrDigit (WCHAR ch)
{
	return (L'a' <= ch && ch <= L'z') || (L'A' <= ch && ch <= L'Z') || (L'0' <= ch && ch <= L'9');
}

static bool FormEmailAddress (PCWSTR start, PCWSTR end)
{
	while(start < end && (L' ' == *start || L'\t' == *start))
	{
		start++;
	}
	while(end > start && (L' ' == end[-1] || L'\t' == end[-1]))
	{
		end--;
	}
	PCWSTR at = start;
	while(at < end && L'@' != *at)
	{
		if(!FormAsciiLetterOrDigit(*at) && !TStrChr(L".!#$%&'*+/=?^_`{|}~-", *at))
		{
			return false;
		}
		at++;
	}
	if(at == start || at == end || at + 1 == end)
	{
		return false;
	}
	for(PCWSTR label = at + 1; label < end;)
	{
		PCWSTR next = label;
		while(next < end && (FormAsciiLetterOrDigit(*next) || L'-' == *next))
		{
			next++;
		}
		if(next == label || next - label > 63 || L'-' == *label || L'-' == next[-1])
		{
			return false;
		}
		if(next == end)
		{
			return true;
		}
		if(L'.' != *next)
		{
			return false;
		}
		label = next + 1;
	}
	return false;
}

static PCWSTR NumberDigits (PCWSTR text)
{
	while(L'0' <= *text && *text <= L'9')
	{
		text++;
	}
	return text;
}

static bool ReadFormNumber (BSTR value, DOUBLE& number)
{
	if(!value || !*value)
	{
		return false;
	}
	PCWSTR digits = L'-' == *value ? value + 1 : value;
	PCWSTR end = NumberDigits(digits);
	bool valid = end != digits;
	if(L'.' == *end)
	{
		PCWSTR fraction = ++end;
		end = NumberDigits(end);
		valid = end != fraction;
	}
	if(valid && (L'e' == *end || L'E' == *end))
	{
		end++;
		if(L'+' == *end || L'-' == *end)
		{
			end++;
		}
		digits = end;
		end = NumberDigits(end);
		valid = end != digits;
	}
	return valid && end == value + SysStringLen(value) &&
		SUCCEEDED(VarR8FromStr(value, LOCALE_INVARIANT, LOCALE_NOUSEROVERRIDE, &number));
}

bool TritonFormControl::ValidRangeConstraint (BSTR candidate, bool isStep) const
{
	if(isStep && SysStringLen(candidate) == StaticLength(L"any") && !TStrCmpIAssert(candidate, L"any"))
	{
		return true;
	}
	if(!isStep && Date == kind)
	{
		SYSTEMTIME date;
		return ReadTritonFormDate(candidate, date);
	}
	DOUBLE number;
	return ReadFormNumber(candidate, number) && _finite(number) && (!isStep || number > 0.0);
}

struct FormNumberLimits
{
	DOUBLE minimum;
	DOUBLE maximum;
	DOUBLE base;
	DOUBLE step;
};

static FormNumberLimits ReadNumberLimits (const TritonFormControl& field)
{
	FormNumberLimits limits = {-DBL_MAX, DBL_MAX, 0.0, 1.0};
	DOUBLE value;
	if(ReadFormNumber(field.minimum, value))
	{
		limits.minimum = value;
		limits.base = value;
	}
	else if(ReadFormNumber(field.defaultValue, value))
	{
		limits.base = value;
	}
	if(ReadFormNumber(field.maximum, value))
	{
		limits.maximum = value;
	}
	if(0 == lstrcmpiW(field.step, L"any"))
	{
		limits.step = 0.0;
	}
	else if(ReadFormNumber(field.step, value) && value > 0.0)
	{
		limits.step = value;
	}
	return limits;
}

HRESULT CTritonForms::FormatNumberStep (sysint field, bool up, BSTR* result) const
{
	HRESULT hr = S_FALSE;
	const TritonFormControl& control = *m_fields[field];
	const FormNumberLimits limits = ReadNumberLimits(control);
	CStackBSTR formatted;
	DOUBLE current = 0.0;
	DOUBLE value;
	DOUBLE next;
	DOUBLE steps;
	DOUBLE nearest;
	bool valid;
	CheckIfIgnore(0 != lstrcmpW(control.type, L"number") || control.fDisabled || control.fReadOnly || !limits.step ||
		limits.minimum > limits.maximum, S_FALSE);
	valid = ReadFormNumber(control.value, current);
	steps = (current - limits.base) / limits.step;
	nearest = floor(steps + 0.5);
	if(fabs(steps - nearest) < 1e-8)
	{
		next = nearest + (up ? 1.0 : -1.0);
	}
	else
	{
		next = up ? ceil(steps) : floor(steps);
	}
	value = limits.base + next * limits.step;
	if(value < limits.minimum)
	{
		value = limits.minimum;
	}
	else if(value > limits.maximum)
	{
		next = floor((limits.maximum - limits.base) / limits.step + 1e-8);
		value = limits.base + next * limits.step;
	}
	CheckIfIgnore(!_finite(value) || value < limits.minimum || value > limits.maximum + fabs(value) * 1e-15 ||
		(valid && (up ? value <= current : value >= current)), S_FALSE);
	value = min(value, limits.maximum);
	Check(VarBstrFromR8(value, LOCALE_INVARIANT, LOCALE_NOUSEROVERRIDE, &formatted));
	*result = formatted.Detach();

Cleanup:
	return hr;
}

bool ReadTritonFormDate (BSTR value, SYSTEMTIME& date)
{
	const UINT first[] = {0, 5, 8};
	const UINT count[] = {4, 2, 2};
	WORD parts[3] = {0};
	if(10 != SysStringLen(value) || L'-' != value[4] || L'-' != value[7])
	{
		return false;
	}
	for(UINT i = 0; i < ARRAYSIZE(parts); i++)
	{
		for(UINT j = first[i]; j < first[i] + count[i]; j++)
		{
			if(value[j] < L'0' || value[j] > L'9')
			{
				return false;
			}
			parts[i] = static_cast<WORD>(parts[i] * 10 + value[j] - L'0');
		}
	}
	ZeroMemory(&date, sizeof(date));
	date.wYear = parts[0];
	date.wMonth = parts[1];
	date.wDay = parts[2];
	FILETIME time;
	return FALSE != SystemTimeToFileTime(&date, &time);
}

static bool FormDateDays (BSTR value, DOUBLE& days)
{
	SYSTEMTIME date;
	FILETIME time;
	if(!ReadTritonFormDate(value, date) || !SystemTimeToFileTime(&date, &time))
	{
		return false;
	}
	ULARGE_INTEGER ticks;
	ticks.LowPart = time.dwLowDateTime;
	ticks.HighPart = time.dwHighDateTime;
	days = static_cast<DOUBLE>(ticks.QuadPart / 864000000000ULL);
	return true;
}

static DWORD RangeFailures (DOUBLE value, const FormNumberLimits& limits)
{
	DWORD reasons = 0;
	if(value < limits.minimum)
	{
		reasons |= TritonValidityRangeUnderflow;
	}
	if(value > limits.maximum)
	{
		reasons |= TritonValidityRangeOverflow;
	}
	if(limits.step)
	{
		const DOUBLE steps = (value - limits.base) / limits.step;
		if(!(fabs(steps - floor(steps + 0.5)) < 1e-8))
		{
			reasons |= TritonValidityStepMismatch;
		}
	}
	return reasons;
}

bool TritonFormControl::ValidDate (BSTR candidate) const
{
	return !DateFailures(candidate);
}

DWORD TritonFormControl::DateFailures (BSTR candidate) const
{
	if(!SysStringLen(candidate))
	{
		return fRequired ? TritonValidityValueMissing : 0;
	}
	DOUBLE days;
	if(!FormDateDays(candidate, days))
	{
		return TritonValidityBadInput;
	}
	// Step defaults to whole days from 1970-01-01 in FILETIME units of days.
	FormNumberLimits limits = {-DBL_MAX, DBL_MAX, 134774.0, 1.0};
	if(FormDateDays(minimum, limits.minimum))
	{
		limits.base = limits.minimum;
	}
	else
	{
		FormDateDays(defaultValue, limits.base);
	}
	FormDateDays(maximum, limits.maximum);
	DOUBLE daysPerStep;
	if(0 == lstrcmpiW(step, L"any"))
	{
		limits.step = 0.0;
	}
	else if(ReadFormNumber(step, daysPerStep) && daysPerStep > 0.0)
	{
		limits.step = daysPerStep;
	}
	return RangeFailures(days, limits);
}

DWORD TritonFormControl::TextFailures () const
{
	BSTR text = value;
	const UINT length = SysStringLen(text);
	if(!length)
	{
		return fRequired ? TritonValidityValueMissing : 0;
	}
	DWORD reasons = 0;
	if(length < minLength)
	{
		reasons |= TritonValidityTooShort;
	}
	if(length > maxLength)
	{
		reasons |= TritonValidityTooLong;
	}
	if(0 == lstrcmpW(type, L"email"))
	{
		PCWSTR limit = text + length;
		PCWSTR part = text;
		while(part < limit)
		{
			PCWSTR end = fMultiple ? TStrChr(part, L',') : NULL;
			if(!FormEmailAddress(part, end ? end : limit))
			{
				return reasons | TritonValidityTypeMismatch;
			}
			if(!end)
			{
				return reasons;
			}
			part = end + 1;
		}
		return reasons | TritonValidityTypeMismatch;
	}
	if(0 == lstrcmpW(type, L"url") && !UrlIsW(text, URLIS_URL))
	{
		reasons |= TritonValidityTypeMismatch;
	}
	if(IsNumber())
	{
		DOUBLE number;
		reasons |= ReadFormNumber(text, number) ? RangeFailures(number, ReadNumberLimits(*this)) : TritonValidityBadInput;
	}
	return reasons;
}

bool TritonFormControl::SupportsValidation () const
{
	return IsText() || Date == kind || Checkbox == kind || Radio == kind || Select == kind || File == kind;
}

CTritonFormValidation::CTritonFormValidation (const CTritonForms* forms) : m_forms(forms), m_indexed(false)
{
}

HRESULT CTritonFormValidation::IndexCheckedRadios ()
{
	HRESULT hr = S_OK;
	for(sysint i = 0; i < m_forms->ControlCount(); ++i)
	{
		const TritonFormControl& field = m_forms->Control(i);
		if(TritonFormControl::Radio == field.kind && field.fChecked && field.name)
		{
			const RadioGroup group = {field.form, field.name};
			Check(m_checked.UpdateOrAdd(group, true, NULL));
		}
	}
	m_indexed = true;

Cleanup:
	return hr;
}

HRESULT CTritonFormValidation::Evaluate (sysint index, TritonControlValidity& result)
{
	HRESULT hr = S_OK;
	const TritonFormControl& field = m_forms->Control(index);
	result.eligible = field.SupportsValidation() && !field.fDisabled && !field.fReadOnly;
	result.reasons = 0;
	CheckIfIgnore(!result.eligible, S_OK);
	if(field.IsText())
	{
		result.reasons = field.TextFailures();
	}
	else if(TritonFormControl::Date == field.kind)
	{
		result.reasons = field.DateFailures(field.value);
	}
	else if(field.fRequired)
	{
		bool present = false;
		switch(field.kind)
		{
		case TritonFormControl::Checkbox:
			present = field.fChecked;
			break;
		case TritonFormControl::Radio:
			present = field.fChecked;
			if(!present && field.name)
			{
				const RadioGroup group = {field.form, field.name};
				if(!m_indexed)
				{
					Check(IndexCheckedRadios());
				}
				present = m_checked.HasItem(group) != FALSE;
			}
			break;
		case TritonFormControl::Select:
			for(sysint i = 0; i < field.choices.Length(); ++i)
			{
				const TritonFormOption& option = *field.choices[i];
				// The first empty option in a single-row dropdown is a placeholder.
				if(option.fSelected && !option.fDisabled && (SysStringLen(option.value) || field.fMultiple || field.rows > 1 || i > 0))
				{
					present = true;
					break;
				}
			}
			break;
		case TritonFormControl::File:
			present = NULL != static_cast<BSTR>(field.filePath);
			break;
		}
		if(!present)
		{
			result.reasons = TritonValidityValueMissing;
		}
	}
	if(field.customError)
	{
		result.reasons |= TritonValidityCustomError;
	}

Cleanup:
	return hr;
}

HRESULT CTritonForms::CheckValidity (sysint form, sysint field, bool interactive, VARIANT_BOOL* valid)
{
	HRESULT hr;
	TStackRef<CTritonForms> self(this);
	bool* guard = NULL;
	CheckIf(!m_pSite, OLE_E_NOCONNECTION);
	// A control uses its owner's submission guard through invalid and focus
	// callbacks. Without an owner, only that control is busy.
	if(field >= 0)
	{
		CheckIf(field >= m_fields.Length(), E_INVALIDARG);
		form = m_fields[field]->form;
	}
	CheckIf((form < 0 && field < 0) || form >= m_forms.Length(), E_INVALIDARG);
	{
		bool& busy = form >= 0 ? m_forms[form]->submitting : m_fields[field]->fValidating;
		CheckIfIgnore(busy, HRESULT_FROM_WIN32(ERROR_BUSY));
		guard = &busy;
		busy = true;
	}
	Check(Validate(form, TritonEventSynthetic, interactive, field));
	*valid = S_OK == hr ? VARIANT_TRUE : VARIANT_FALSE;
	hr = S_OK;

Cleanup:
	if(guard)
	{
		*guard = false;
	}
	return hr;
}

HRESULT CTritonForms::Validate (sysint form, TritonEventOrigin origin, bool interactive, sysint field)
{
	HRESULT hr = S_OK;
	const sysint first = field >= 0 ? field : 0;
	const sysint end = field >= 0 ? field + 1 : m_fields.Length();
	TArray<sysint> invalid;
	sysint report = -1;
	{
		CTritonFormValidation validation(this);
		for(sysint i = first; i < end; i++)
		{
			if(m_fields[i]->form != form)
			{
				continue;
			}
			TritonControlValidity result;
			Check(validation.Evaluate(i, result));
			if(result.reasons)
			{
				Check(invalid.Append(i));
			}
		}
	}

	for(sysint i = 0; i < invalid.Length(); ++i)
	{
		CTritonDomEvent event(L"invalid", origin, false, true);
		CheckIf(!m_pSite, E_ABORT);
		Check(m_pSite->DispatchFormEvent(*this, m_fields[invalid[i]]->element, event));
		if(!event.DefaultPrevented() && report < 0)
		{
			report = invalid[i];
		}
	}
	if(interactive && report >= 0)
	{
		// DispatchFormEvent rejects a changed load, generation or model.
		// A handler can still disable or correct the field in place. Use
		// fresh radio group state without changing the original result.
		if(field >= 0)
		{
			CTritonFormValidation validation(this);
			TritonControlValidity current;
			Check(validation.Evaluate(field, current));
			if(!current.reasons)
			{
				report = -1;
			}
		}
		if(report >= 0)
		{
			Focus(report);
		}
	}
	hr = invalid.Length() ? S_FALSE : S_OK;

Cleanup:
	return hr;
}

HRESULT CTritonForms::Submit (sysint form, sysint submitter, bool request, TritonEventOrigin origin)
{
	HRESULT hr;
	TStackRef<CTritonForms> self(this);
	TritonForm* active = NULL;
	CTritonFormData data;
	CStackBSTR url;
	CStackBSTR base;
	CStackBSTR action;
	CStackBSTR type;
	TStackRef<CMemoryStream> srBody;
	WCHAR combined[4096];
	DWORD length = ARRAYSIZE(combined);
	CheckIf(!m_pSite, OLE_E_NOCONNECTION);
	CheckIf(form < 0 || form >= m_forms.Length(), E_INVALIDARG);
	CheckIfIgnore(m_forms[form]->submitting, S_FALSE);
	CheckIf(!ValidSubmitter(form, submitter), E_INVALIDARG);
	active = m_forms[form];
	active->submitting = true;
	const TritonFormOptions& defaults = active->options;
	const TritonFormOptions& overrides = submitter >= 0 ? m_fields[submitter]->overrides : defaults;
	if(request)
	{
		if(!defaults.fNoValidate && !overrides.fNoValidate)
		{
			Check(Validate(form, origin, true));
			CheckIfIgnore(S_FALSE == hr, S_FALSE);
		}
		CTritonDomEvent submit(L"submit", origin, true, true);
		Check(m_pSite->DispatchFormEvent(*this, active->element, submit, submitter >= 0 ? m_fields[submitter]->element : -1));
		CheckIfIgnore(submit.DefaultPrevented(), S_FALSE);
	}
	Check(CollectData(form, submitter, data, false));
	{
		CTritonDomEvent formData(L"formdata", origin, true, false);
		formData.formData = &data;
		Check(m_pSite->DispatchFormEvent(*this, active->element, formData));
	}
	PCWSTR method = overrides.method ? overrides.method : defaults.method;
	if(method && 0 == lstrcmpiW(method, L"dialog"))
	{
		BSTR result = NULL;
		if(submitter >= 0 && m_fields[submitter]->fHasValue)
		{
			result = m_fields[submitter]->value;
		}
		hr = m_pSite->CompleteDialogForm(*this, active->element, result, origin);
		goto Cleanup;
	}
	PCWSTR enctype = overrides.enctype ? overrides.enctype : defaults.enctype;
	PCWSTR target = overrides.target ? overrides.target : defaults.target;
	PCWSTR destination = overrides.action ? overrides.action : defaults.action;
	bool fPost = method && 0 == lstrcmpiW(method, L"post");
	Check(m_pSite->GetFormUrls(&url, &base));
	if(!destination || !*destination)
	{
		destination = url;
	}
	Check(UrlCombineW(base, destination, combined, &length, URL_DONT_ESCAPE_EXTRA_INFO));
	CheckIf(!IsTritonHttpUrl(combined), INET_E_UNKNOWN_PROTOCOL);
	srBody.Attach(__new CMemoryStream);
	CheckAlloc(srBody);
	Check(Encode(data, fPost, enctype, *srBody, type));
	if(fPost)
	{
		action.Attach(SysAllocStringLen(combined, length));
		CheckAlloc(action);
	}
	else
	{
		PCWSTR fragment = TStrChr(combined, L'#');
		if(!fragment)
		{
			fragment = combined + length;
		}
		PCWSTR end = TStrChr(combined, L'?');
		if(!end || end > fragment)
		{
			end = fragment;
		}
		UINT prefix = static_cast<UINT>(end - combined);
		UINT suffix = static_cast<UINT>(combined + length - fragment);
		UINT bytes = srBody->DataRemaining();
		CheckIf(bytes >= ARRAYSIZE(combined) || prefix + 1 + bytes + suffix >= ARRAYSIZE(combined),
			HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER));
		action.Attach(SysAllocStringLen(NULL, prefix + 1 + bytes + suffix));
		CheckAlloc(action);
		BSTR result = action;
		CopyMemory(result, combined, prefix * sizeof(WCHAR));
		result[prefix++] = L'?';
		const BYTE* data = srBody->TGetReadPtr<BYTE>();
		for(UINT i = 0; i < bytes; i++)
		{
			result[prefix + i] = data[i];
		}
		CopyMemory(result + prefix + bytes, fragment, suffix * sizeof(WCHAR));
	}
	hr = m_pSite->NavigateForm(action, target, fPost ? static_cast<CMemoryStream*>(srBody) : NULL, type);

Cleanup:
	if(active)
	{
		active->submitting = false;
	}
	return hr;
}

HRESULT CTritonForms::ImplicitSubmit (sysint field)
{
	HRESULT hr = S_FALSE;
	sysint form = m_fields[field]->form;
	if(form >= 0)
	{
		UINT inputs = 0;
		for(sysint i = 0; i < m_fields.Length(); i++)
		{
			const TritonFormControl& other = *m_fields[i];
			if(other.form == form)
			{
				if(TritonFormControl::Submit == other.kind)
				{
					CheckIfIgnore(other.fDisabled, S_FALSE);
					CheckIf(!m_pSite, OLE_E_NOCONNECTION);
					hr = m_pSite->ActivateFormSubmitter(*this, other.element, TritonEventKeyboard);
					goto Cleanup;
				}
				if(other.IsText() && TritonFormControl::TextArea != other.kind)
				{
					inputs++;
				}
			}
		}
		if(inputs <= 1)
		{
			hr = Submit(form, -1, true, TritonEventKeyboard);
		}
	}

Cleanup:
	return hr;
}
