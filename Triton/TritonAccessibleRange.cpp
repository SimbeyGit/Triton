#include <windows.h>
#include <oleauto.h>
#include <UIAutomationCore.h>
#include <UIAutomationCoreApi.h>
#include "Library\Core\CoreDefs.h"
#include "Gumbo/gumbo.h"
#include "TritonDocument.h"
#include "TritonAccessibility.h"
#include "TritonUiaIds.h"

class __declspec(uuid("5C3D6954-6847-4275-8580-C335EE838C2E")) CTritonAccessibleRange :
	public CBaseUnknown, public ITextRangeProvider
{
	TStackRef<CTritonAccessibility> m_access;
	TStackRef<CTritonSelection> m_selection;
	TStackRef<IHTMLTxtRange> m_range;
	const ULONG m_formIdentity;
	ULONG m_formRevision;
	UINT m_first;
	UINT m_last;
	CTritonGraphemeMap m_formGraphemes;
	mutable sysint m_formElement;

	CTritonAccessibleRange& operator= (const CTritonAccessibleRange&);
	const TritonFormControl* Form (sysint* element = NULL) const;
	UINT Length () const;
	HRESULT Read (UINT& first, UINT& last);
	HRESULT ReadOther (ITextRangeProvider* range, UINT& first, UINT& last);
	HRESULT Write (UINT first, UINT last);
	HRESULT Movement (TextUnit unit, TArray<TritonLineBreak>& lines);
	UINT Boundary (TextUnit unit, const TArray<TritonLineBreak>& lines, UINT offset, bool forward) const;
	UINT UnitStart (TextUnit unit, const TArray<TritonLineBreak>& lines, UINT offset) const;
	int Step (TextUnit unit, const TArray<TritonLineBreak>& lines, int count, UINT limit, UINT& offset) const;

public:
	CTritonAccessibleRange (CTritonAccessibility* access, CTritonSelection* selection, ULONG formIdentity) :
		m_access(access), m_selection(selection), m_formIdentity(formIdentity), m_formRevision(0), m_first(0), m_last(0), m_formElement(-1)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITextRangeProvider)
		UNK_INTERFACE(CTritonAccessibleRange)
		*ppvObj = NULL;
	END_UNK_MAP

	HRESULT Initialize (UINT first, UINT last)
	{
		HRESULT hr;
		CTritonTextContent* content = m_selection->Content();
		if(m_formIdentity)
		{
			Check(m_access->Validate(content));
			const TritonFormControl* field = Form();
			CheckIf(!field, UIA_E_ELEMENTNOTAVAILABLE);
			m_formRevision = field->textRevision;
			Check(m_formGraphemes.Build(field->value, SysStringLen(field->value)));
			Check(Write(first, last));
		}
		else
		{
			first = content->SnapTextOffset(first, false);
			last = content->SnapTextOffset(last, true);
			hr = m_selection->CreateTextRange(first, last, &m_range);
		}

	Cleanup:
		return hr;
	}

	IFACEMETHOD(Clone)(ITextRangeProvider** result);
	IFACEMETHOD(Compare)(ITextRangeProvider* range, BOOL* result);
	IFACEMETHOD(CompareEndpoints)(TextPatternRangeEndpoint endpoint, ITextRangeProvider* range, TextPatternRangeEndpoint other, int* result);
	IFACEMETHOD(ExpandToEnclosingUnit)(TextUnit unit);
	IFACEMETHOD(FindAttribute)(TEXTATTRIBUTEID id, VARIANT value, BOOL backward, ITextRangeProvider** result);
	IFACEMETHOD(FindText)(BSTR text, BOOL backward, BOOL ignoreCase, ITextRangeProvider** result);
	IFACEMETHOD(GetAttributeValue)(TEXTATTRIBUTEID id, VARIANT* result);
	IFACEMETHOD(GetBoundingRectangles)(SAFEARRAY** result);
	IFACEMETHOD(GetEnclosingElement)(IRawElementProviderSimple** result);
	IFACEMETHOD(GetText)(int maximum, BSTR* result);
	IFACEMETHOD(Move)(TextUnit unit, int count, int* result);
	IFACEMETHOD(MoveEndpointByUnit)(TextPatternRangeEndpoint endpoint, TextUnit unit, int count, int* result);
	IFACEMETHOD(MoveEndpointByRange)(TextPatternRangeEndpoint endpoint, ITextRangeProvider* range, TextPatternRangeEndpoint other);
	IFACEMETHOD(Select)();
	IFACEMETHOD(AddToSelection)();
	IFACEMETHOD(RemoveFromSelection)();
	IFACEMETHOD(ScrollIntoView)(BOOL top);
	IFACEMETHOD(GetChildren)(SAFEARRAY** result);
};

HRESULT CreateTritonAccessibleRange (CTritonAccessibility* access, CTritonSelection* selection, UINT first, UINT last,
	ITextRangeProvider** result, ULONG formIdentity)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonAccessibleRange> range;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	range.Attach(__new CTritonAccessibleRange(access, selection, formIdentity));
	CheckAlloc(range);
	Check(range->Initialize(first, last));
	*result = range.Detach();

Cleanup:
	return hr;
}

const TritonFormControl* CTritonAccessibleRange::Form (sysint* element) const
{
	CTritonDocument* document = m_access->Document();
	if(m_formIdentity && document && document->GetTextContent() == m_selection->Content())
	{
		const CTritonTextContent& content = *m_selection->Content();
		if(m_formElement < 0 || m_formElement >= content.ElementCount() || content.GetElement(m_formElement).editId != m_formIdentity)
		{
			m_formElement = document->FindDomIdentity(m_formIdentity);
		}
		const sysint index = m_formElement;
		if(index >= 0 && m_access->Exposed(content, index))
		{
			const sysint control = content.GetElement(index).iField;
			if(control >= 0)
			{
				const TritonFormControl& field = content.Forms()->Control(control);
				if(field.IsText() && TritonFormControl::Password != field.kind)
				{
					if(element)
					{
						*element = index;
					}
					return &field;
				}
			}
		}
	}
	return NULL;
}

UINT CTritonAccessibleRange::Length () const
{
	const TritonFormControl* field = Form();
	return field ? SysStringLen(field->value) : m_selection->Content()->GetTextLength();
}

HRESULT CTritonAccessibleRange::Read (UINT& first, UINT& last)
{
	HRESULT hr;
	Check(m_access->Validate(m_selection->Content()));
	if(m_formIdentity)
	{
		const TritonFormControl* field = Form();
		CheckIf(!field || field->textRevision != m_formRevision, UIA_E_ELEMENTNOTAVAILABLE);
		first = m_first;
		last = m_last;
	}
	else
	{
		hr = m_selection->AccessTextRange(m_range, first, last, false);
	}

Cleanup:
	return hr;
}

HRESULT CTritonAccessibleRange::ReadOther (ITextRangeProvider* range, UINT& first, UINT& last)
{
	HRESULT hr;
	TStackRef<CTritonAccessibleRange> other;
	CheckIf(!range, E_INVALIDARG);
	CheckIf(FAILED(range->QueryInterface(&other)), E_INVALIDARG);
	CheckIf(static_cast<CTritonSelection*>(m_selection) != other->m_selection, E_INVALIDARG);
	CheckIf(m_formIdentity != other->m_formIdentity, E_INVALIDARG);
	hr = other->Read(first, last);

Cleanup:
	return hr;
}

HRESULT CTritonAccessibleRange::Write (UINT first, UINT last)
{
	if(m_formIdentity)
	{
		m_first = m_formGraphemes.Snap(first, false);
		m_last = first == last ? m_first : m_formGraphemes.Snap(last, true);
		return S_OK;
	}
	return m_selection->AccessTextRange(m_range, first, last, true);
}

HRESULT CTritonAccessibleRange::Movement (TextUnit unit, TArray<TritonLineBreak>& lines)
{
	HRESULT hr = S_OK;
	CheckIf(unit < TextUnit_Character || unit > TextUnit_Document, E_INVALIDARG);
	Check(m_access->Validate(m_selection->Content()));
	if(TextUnit_Line == unit || (TextUnit_Paragraph == unit && m_formIdentity))
	{
		if(m_formIdentity)
		{
			sysint element;
			CheckIf(!Form(&element), UIA_E_ELEMENTNOTAVAILABLE);
			hr = m_access->FormLines(element, lines);
		}
		else
		{
			hr = m_access->Lines(lines);
		}
	}

Cleanup:
	return hr;
}

UINT CTritonAccessibleRange::Boundary (TextUnit unit, const TArray<TritonLineBreak>& lines, UINT offset, bool forward) const
{
	const CTritonTextContent& content = *m_selection->Content();
	const TritonFormControl* form = Form();
	UINT length = form ? SysStringLen(form->value) : content.GetTextLength();
	UINT boundary = forward ? length : 0;
	switch(unit)
	{
	case TextUnit_Character:
		boundary = form ? m_formGraphemes.Move(offset, forward) : content.MoveTextOffset(offset, forward);
		break;
	case TextUnit_Format:
	case TextUnit_Word:
		boundary = form ? m_formGraphemes.MoveWord(form->value, offset, forward) : MoveTritonWord(content, offset, forward);
		break;
	case TextUnit_Line:
	case TextUnit_Paragraph:
		if(TextUnit_Paragraph == unit && !form)
		{
			const TArray<TritonTextBlock>& blocks = content.GetBlocks();
			for(sysint i = 0; i < blocks.Length(); i++)
			{
				UINT paragraph = blocks[i].ichText;
				if(forward ? (paragraph > offset && paragraph < boundary) : (paragraph < offset && paragraph > boundary))
				{
					boundary = paragraph;
				}
			}
			break;
		}
		for(sysint i = 0; i < lines.Length(); i++)
		{
			UINT line = lines[i].offset;
			if((TextUnit_Line == unit || lines[i].fParagraphEnd) &&
				(forward ? (line > offset && line < boundary) : (line < offset && line > boundary)))
			{
				boundary = line;
			}
		}
		break;
	}
	return boundary;
}

UINT CTritonAccessibleRange::UnitStart (TextUnit unit, const TArray<TritonLineBreak>& lines, UINT offset) const
{
	if(!offset || TextUnit_Character == unit)
	{
		return offset;
	}
	UINT previous = Boundary(unit, lines, offset, false);
	return Boundary(unit, lines, previous, true) == offset ? offset : previous;
}

int CTritonAccessibleRange::Step (TextUnit unit, const TArray<TritonLineBreak>& lines, int count, UINT limit, UINT& offset) const
{
	int moved = 0;
	bool forward = count > 0;
	while(moved != count)
	{
		UINT next = Boundary(unit, lines, offset, forward);
		if((forward && (next <= offset || next > limit)) || (!forward && next >= offset))
		{
			break;
		}
		offset = next;
		moved += forward ? 1 : -1;
	}
	return moved;
}

IFACEMETHODIMP CTritonAccessibleRange::Clone (ITextRangeProvider** result)
{
	HRESULT hr;
	UINT first;
	UINT last;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(Read(first, last));
	hr = CreateTritonAccessibleRange(m_access, m_selection, first, last, result, m_formIdentity);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleRange::Compare (ITextRangeProvider* range, BOOL* result)
{
	HRESULT hr;
	UINT first;
	UINT last;
	UINT otherFirst;
	UINT otherLast;
	CheckIf(!result, E_POINTER);
	*result = FALSE;
	Check(Read(first, last));
	Check(ReadOther(range, otherFirst, otherLast));
	*result = first == otherFirst && last == otherLast;

Cleanup:
	return hr;
}

static bool ValidEndpoint (TextPatternRangeEndpoint endpoint)
{
	return TextPatternRangeEndpoint_Start == endpoint || TextPatternRangeEndpoint_End == endpoint;
}

IFACEMETHODIMP CTritonAccessibleRange::CompareEndpoints (TextPatternRangeEndpoint endpoint, ITextRangeProvider* range,
	TextPatternRangeEndpoint other, int* result)
{
	HRESULT hr;
	UINT first;
	UINT last;
	UINT otherFirst;
	UINT otherLast;
	CheckIf(!result, E_POINTER);
	*result = 0;
	CheckIf(!ValidEndpoint(endpoint) || !ValidEndpoint(other), E_INVALIDARG);
	Check(Read(first, last));
	Check(ReadOther(range, otherFirst, otherLast));
	UINT left = TextPatternRangeEndpoint_Start == endpoint ? first : last;
	UINT right = TextPatternRangeEndpoint_Start == other ? otherFirst : otherLast;
	*result = left < right ? -1 : (left > right ? 1 : 0);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleRange::ExpandToEnclosingUnit (TextUnit unit)
{
	HRESULT hr;
	TArray<TritonLineBreak> lines;
	UINT first;
	UINT last;
	Check(Movement(unit, lines));
	Check(Read(first, last));
	UINT length = Length();
	UINT start = first == length ? Boundary(unit, lines, first, false) : UnitStart(unit, lines, first);
	hr = Write(start, Boundary(unit, lines, start, true));

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleRange::FindAttribute (TEXTATTRIBUTEID id, VARIANT value, BOOL, ITextRangeProvider** result)
{
	HRESULT hr;
	VARIANT actual = {0};
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(GetAttributeValue(id, &actual));
	if(VT_BOOL == actual.vt && VT_BOOL == value.vt && actual.boolVal == value.boolVal)
	{
		hr = Clone(result);
	}

Cleanup:
	VariantClear(&actual);
	return hr;
}

IFACEMETHODIMP CTritonAccessibleRange::FindText (BSTR text, BOOL backward, BOOL ignoreCase, ITextRangeProvider** result)
{
	HRESULT hr;
	TStackRef<IHTMLTxtRange> match;
	VARIANT_BOOL found;
	UINT first;
	UINT last;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(!SysStringLen(text), E_INVALIDARG);
	Check(Read(first, last));
	if(const TritonFormControl* field = Form())
	{
		const UINT length = SysStringLen(text);
		CheckIfIgnore(length > last - first, S_OK);
		PCWSTR value = field->value;
		for(UINT i = 0; i <= last - first - length; i++)
		{
			UINT start = backward ? last - length - i : first + i;
			UINT end = start + length;
			if(start == m_formGraphemes.Snap(start, false) && end == m_formGraphemes.Snap(end, true) &&
				CSTR_EQUAL == CompareStringOrdinal(value + start, length, text, length, ignoreCase))
			{
				hr = CreateTritonAccessibleRange(m_access, m_selection, start, end, result, m_formIdentity);
				break;
			}
		}
		goto Cleanup;
	}
	Check(m_range->duplicate(&match));
	Check(match->findText(text, 0, FINDTEXT_RAW | (backward ? FINDTEXT_BACKWARDS : 0) | (ignoreCase ? 0 : FINDTEXT_MATCHCASE), &found));
	if(found)
	{
		Check(m_selection->AccessTextRange(match, first, last, false));
		hr = CreateTritonAccessibleRange(m_access, m_selection, first, last, result);
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleRange::GetAttributeValue (TEXTATTRIBUTEID id, VARIANT* result)
{
	HRESULT hr;
	UINT first, last;
	CheckIf(!result, E_POINTER);
	VariantInit(result);
	Check(Read(first, last));
	if(UIA_IsReadOnlyAttributeId == id || UIA_IsHiddenAttributeId == id)
	{
		result->vt = VT_BOOL;
		const TritonFormControl* form = Form();
		bool readonly = form ? form->fReadOnly || form->fDisabled : !m_access->Document()->IsDesignMode();
		result->boolVal = UIA_IsReadOnlyAttributeId == id && readonly ? VARIANT_TRUE : VARIANT_FALSE;
	}
	else
	{
		Check(UiaGetReservedNotSupportedValue(&result->punkVal));
		result->vt = VT_UNKNOWN;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleRange::GetBoundingRectangles (SAFEARRAY** result)
{
	HRESULT hr;
	SAFEARRAY* values = NULL;
	TArray<TritonAccessibleTextBox> boxes;
	UINT first;
	UINT last;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(Read(first, last));
	sysint element;
	if(Form(&element))
	{
		Check(m_access->FormTextBoxes(element, first, last, boxes));
	}
	else
	{
		Check(m_access->TextBoxes(first, last, boxes));
	}
	values = SafeArrayCreateVector(VT_R8, 0, static_cast<ULONG>(boxes.Length() * 4));
	CheckAlloc(values);
	for(sysint i = 0; i < boxes.Length(); i++)
	{
		const D2D1_RECT_F& box = boxes[i].rect;
		double sides[] = {box.left, box.top, box.right - box.left, box.bottom - box.top};
		for(LONG side = 0; side < ARRAYSIZE(sides); side++)
		{
			LONG index = static_cast<LONG>(i * ARRAYSIZE(sides)) + side;
			Check(SafeArrayPutElement(values, &index, &sides[side]));
		}
	}
	*result = values;
	values = NULL;

Cleanup:
	if(values)
	{
		SafeArrayDestroy(values);
	}
	return hr;
}

IFACEMETHODIMP CTritonAccessibleRange::GetEnclosingElement (IRawElementProviderSimple** result)
{
	HRESULT hr;
	UINT first;
	UINT last;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(Read(first, last));
	sysint element;
	if(Form(&element))
	{
		hr = m_access->Provider(element, result);
		goto Cleanup;
	}
	const CTritonTextContent& content = *m_selection->Content();
	sysint left = m_access->Nearest(content, content.MapTextPosition(first, false).iElement);
	sysint right = m_access->Nearest(content, content.MapTextPosition(last, first != last).iElement);
	while(left >= 0 && (right < left || right >= content.GetElement(left).iAfter))
	{
		left = m_access->Parent(content, left);
	}
	hr = m_access->Provider(left, result);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleRange::GetText (int maximum, BSTR* result)
{
	HRESULT hr;
	UINT first;
	UINT last;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(maximum < -1, E_INVALIDARG);
	Check(Read(first, last));
	const CTritonTextContent& content = *m_selection->Content();
	const TritonFormControl* form = Form();
	if(maximum >= 0 && static_cast<UINT>(maximum) < last - first)
	{
		last = form ? m_formGraphemes.Snap(first + maximum, false) : content.SnapTextOffset(first + maximum, false);
	}
	PCWSTR text = form ? static_cast<BSTR>(form->value) : content.GetText();
	*result = SysAllocStringLen(text ? text + first : NULL, last - first);
	CheckAlloc(*result);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleRange::Move (TextUnit unit, int count, int* result)
{
	HRESULT hr;
	TArray<TritonLineBreak> lines;
	UINT first;
	UINT last;
	CheckIf(!result, E_POINTER);
	*result = 0;
	Check(Movement(unit, lines));
	Check(Read(first, last));
	CheckIfIgnore(!count, S_OK);
	UINT length = Length();
	UINT limit = length;
	bool range = first != last;
	if(range)
	{
		first = UnitStart(unit, lines, first);
		limit = Boundary(unit, lines, length, false);
	}
	int moved = Step(unit, lines, count, limit, first);
	if(moved)
	{
		Check(Write(first, range ? Boundary(unit, lines, first, true) : first));
		*result = moved;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleRange::MoveEndpointByUnit (TextPatternRangeEndpoint endpoint, TextUnit unit, int count, int* result)
{
	HRESULT hr;
	TArray<TritonLineBreak> lines;
	UINT first;
	UINT last;
	CheckIf(!result, E_POINTER);
	*result = 0;
	CheckIf(!ValidEndpoint(endpoint), E_INVALIDARG);
	Check(Movement(unit, lines));
	Check(Read(first, last));
	UINT offset = TextPatternRangeEndpoint_Start == endpoint ? first : last;
	int moved = Step(unit, lines, count, Length(), offset);
	if(moved)
	{
		if(TextPatternRangeEndpoint_Start == endpoint)
		{
			Check(Write(offset, max(offset, last)));
		}
		else
		{
			Check(Write(min(offset, first), offset));
		}
		*result = moved;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleRange::MoveEndpointByRange (TextPatternRangeEndpoint endpoint, ITextRangeProvider* range,
	TextPatternRangeEndpoint other)
{
	HRESULT hr;
	UINT first;
	UINT last;
	UINT otherFirst;
	UINT otherLast;
	CheckIf(!ValidEndpoint(endpoint) || !ValidEndpoint(other), E_INVALIDARG);
	Check(Read(first, last));
	Check(ReadOther(range, otherFirst, otherLast));
	UINT target = TextPatternRangeEndpoint_Start == other ? otherFirst : otherLast;
	hr = TextPatternRangeEndpoint_Start == endpoint ? Write(target, max(target, last)) : Write(min(first, target), target);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleRange::Select ()
{
	HRESULT hr;
	UINT first, last;
	sysint element;
	Check(Read(first, last));
	hr = Form(&element) ? m_access->SelectFormText(element, first, last) : m_range->select();

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleRange::AddToSelection ()
{
	return UIA_E_INVALIDOPERATION;
}

IFACEMETHODIMP CTritonAccessibleRange::RemoveFromSelection ()
{
	return UIA_E_INVALIDOPERATION;
}

IFACEMETHODIMP CTritonAccessibleRange::ScrollIntoView (BOOL top)
{
	HRESULT hr;
	UINT first, last;
	sysint element;
	Check(Read(first, last));
	hr = Form(&element) ? m_access->RevealFormText(element, top ? first : last) : m_range->scrollIntoView(top ? VARIANT_TRUE : VARIANT_FALSE);

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonAccessibleRange::GetChildren (SAFEARRAY** result)
{
	HRESULT hr;
	TArray<IUnknown*> children;
	UINT first;
	UINT last;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	Check(Read(first, last));
	const CTritonTextContent& content = *m_selection->Content();
	if(!m_formIdentity && first != last)
	{
		for(sysint i = content.GetBodyIndex() + 1; i < content.ElementCount(); i++)
		{
			const TritonStyledElement& element = content.GetElement(i);
			if((GUMBO_TAG_A == element.tag || GUMBO_TAG_IMG == element.tag || GUMBO_TAG_SVG == element.tag ||
				GUMBO_TAG_TABLE == element.tag) && m_access->Exposed(content, i))
			{
				UINT start;
				UINT end;
				content.TextBounds(i, start, end);
				if(first <= start && start < last && end <= last)
				{
					TStackRef<IRawElementProviderSimple> child;
					Check(m_access->Provider(i, &child));
					Check(children.Append(static_cast<IRawElementProviderSimple*>(child)));
					child.Detach();
					i = element.iAfter - 1;
				}
			}
		}
	}
	hr = TritonAccessibleArray(children, result);

Cleanup:
	for(sysint i = 0; i < children.Length(); i++)
	{
		children[i]->Release();
	}
	return hr;
}
