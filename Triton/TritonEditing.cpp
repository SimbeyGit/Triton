#include <windows.h>
#include <oleauto.h>
#include <mshtmcid.h>
#include <mshtmhst.h>
#include <shlwapi.h>
#include "Library\Core\CoreDefs.h"
#include "Library\Core\StringCore.h"
#include "Library\Util\Formatting.h"
#include "Gumbo/gumbo.h"
#include "TritonControl.h"
#include "TritonDocument.h"
#include "TritonEditingResources.h"
#include "TritonTransfer.h"
#include "TritonHtmlDom.h"
#include "../Published/TritonHost.h"

enum
{
	EditBold = 1, EditItalic = 2, EditUnderline = 4, EditStrike = 8,
	EditSub = 16, EditSuper = 32, EditFamily = 64, EditSize = 128,
	EditColor = 256, EditFill = 512, EditClearPending = 1024
};

static const INT c_fontSizes[] = {10, 13, 16, 18, 24, 32, 48};

DWORD MapTritonEditingCommand (const GUID* group, DWORD command)
{
	if(group)
	{
		return command;
	}
	switch(command)
	{
	case OLECMDID_COPY:
		return IDM_COPY;
	case OLECMDID_CUT:
		return IDM_CUT;
	case OLECMDID_PASTE:
		return IDM_PASTE;
	case OLECMDID_UNDO:
		return IDM_UNDO;
	case OLECMDID_REDO:
		return IDM_REDO;
	case OLECMDID_DELETE:
		return IDM_DELETE;
	case OLECMDID_SELECTALL:
		return IDM_SELECTALL;
	}
	return 0;
}

static const struct
{
	PCWSTR name;
	DWORD command;
} c_editingNames[] = {
		{L"Bold", IDM_BOLD}, {L"Italic", IDM_ITALIC}, {L"Underline", IDM_UNDERLINE},
		{L"StrikeThrough", IDM_STRIKETHROUGH}, {L"Subscript", IDM_SUBSCRIPT}, {L"Superscript", IDM_SUPERSCRIPT},
		{L"Copy", IDM_COPY}, {L"Cut", IDM_CUT}, {L"Paste", IDM_PASTE}, {L"Delete", IDM_DELETE},
		{L"Undo", IDM_UNDO}, {L"Redo", IDM_REDO}, {L"SelectAll", IDM_SELECTALL},
		{L"JustifyLeft", IDM_JUSTIFYLEFT}, {L"JustifyRight", IDM_JUSTIFYRIGHT}, {L"JustifyCenter", IDM_JUSTIFYCENTER},
		{L"JustifyFull", IDM_JUSTIFYFULL}, {L"Indent", IDM_INDENT}, {L"Outdent", IDM_OUTDENT},
		{L"InsertOrderedList", IDM_ORDERLIST}, {L"InsertUnorderedList", IDM_UNORDERLIST},
		{L"InsertHorizontalRule", IDM_HORIZONTALLINE}, {L"CreateLink", IDM_HYPERLINK},
		{L"FontName", IDM_FONTNAME}, {L"FontSize", IDM_FONTSIZE}, {L"ForeColor", IDM_FORECOLOR},
		{L"BackColor", IDM_BACKCOLOR}, {L"2D-Position", IDM_2D_POSITION}, {L"SetDirty", IDM_SETDIRTY},
		{L"FormatBlock", IDM_BLOCKFMT}, {L"GetBlockFormats", IDM_GETBLOCKFMTS}, {L"RemoveFormat", IDM_REMOVEFORMAT}
};

DWORD TritonNamedEditingCommand (PCWSTR name)
{
	if(name)
	{
		for(UINT i = 0; i < ARRAYSIZE(c_editingNames); i++)
		{
			if(0 == lstrcmpiW(name, c_editingNames[i].name))
			{
				return c_editingNames[i].command;
			}
		}
	}
	return 0;
}

static PCWSTR EditingCommandName (DWORD command)
{
	if(IDM_SPELL == command)
	{
		return L"Spelling";
	}
	for(UINT i = 0; i < ARRAYSIZE(c_editingNames); i++)
	{
		if(command == c_editingNames[i].command)
		{
			return c_editingNames[i].name;
		}
	}
	return NULL;
}

HRESULT TritonEditingCommandText (BSTR name, BSTR* text)
{
	HRESULT hr = S_OK;
	CheckIf(!text, E_POINTER);
	*text = NULL;
	PCWSTR label = EditingCommandName(TritonNamedEditingCommand(name));
	CheckIf(!label, OLECMDERR_E_NOTSUPPORTED);
	*text = SysAllocString(label);
	CheckAlloc(*text);

Cleanup:
	return hr;
}

HRESULT TritonEditingCommandResult (HRESULT status, VARIANT_BOOL* result)
{
	*result = S_OK == status ? VARIANT_TRUE : VARIANT_FALSE;
	if(OLECMDERR_E_NOTSUPPORTED == status || OLECMDERR_E_DISABLED == status ||
		OLECMDERR_E_CANCELED == status || OLECMDERR_E_NOHELP == status)
	{
		status = S_OK;
	}
	return status;
}

static UINT InlineCommandBit (DWORD command)
{
	switch(command)
	{
	case IDM_BOLD:
		return EditBold;
	case IDM_ITALIC:
		return EditItalic;
	case IDM_UNDERLINE:
		return EditUnderline;
	case IDM_STRIKETHROUGH:
		return EditStrike;
	case IDM_SUBSCRIPT:
		return EditSub;
	case IDM_SUPERSCRIPT:
		return EditSuper;
	case IDM_FONTNAME:
		return EditFamily;
	case IDM_FONTSIZE:
		return EditSize;
	case IDM_FORECOLOR:
		return EditColor;
	case IDM_BACKCOLOR:
		return EditFill;
	}
	return 0;
}

static HRESULT AppendWide (CMemoryStream& stream, PCWSTR text, UINT length)
{
	ULONG written;
	return length ? stream.TWrite(text, length, &written) : S_OK;
}

template <size_t length>
static HRESULT AppendWide (CMemoryStream& stream, const WCHAR (&text)[length])
{
	return AppendWide(stream, text, StaticLength(text));
}

static HRESULT AppendBstr (CMemoryStream& stream, BSTR text)
{
	return AppendWide(stream, text, SysStringLen(text));
}

static HRESULT FinishWide (const CMemoryStream& stream, BSTR* text)
{
	*text = SysAllocStringLen(reinterpret_cast<PCWSTR>(stream.GetReadPtr()), stream.DataRemaining() / sizeof(WCHAR));
	return *text ? S_OK : E_OUTOFMEMORY;
}

static HRESULT AppendHtmlValue (CMemoryStream& stream, PCWSTR text, UINT length)
{
	HRESULT hr = S_OK;
	UINT start = 0;
	for(UINT i = 0; i < length; i++)
	{
		PCWSTR escaped;
		UINT count;
		switch(text[i])
		{
		case L'&':
			escaped = L"&amp;";
			count = StaticLength(L"&amp;");
			break;
		case L'<':
			escaped = L"&lt;";
			count = StaticLength(L"&lt;");
			break;
		case L'>':
			escaped = L"&gt;";
			count = StaticLength(L"&gt;");
			break;
		case L'"':
			escaped = L"&quot;";
			count = StaticLength(L"&quot;");
			break;
		default:
			continue;
		}
		Check(AppendWide(stream, text + start, i - start));
		Check(AppendWide(stream, escaped, count));
		start = i + 1;
	}
	hr = AppendWide(stream, text + start, length - start);

Cleanup:
	return hr;
}

class CTritonEditBuffer
{
public:
	TArray<TritonMarkupEdit> patches;

	~CTritonEditBuffer ()
	{
		for(sysint i = 0; i < patches.Length(); i++)
		{
			SysFreeString(patches[i].markup);
		}
	}

	HRESULT Add (ULONG first, ULONG last, const CMemoryStream& stream, bool keepTag)
	{
		HRESULT hr;
		CStackBSTR text;
		TritonMarkupEdit patch;
		Check(FinishWide(stream, &text));
		patch.first = first;
		patch.last = last;
		patch.markup = text;
		patch.keepTag = keepTag;
		Check(patches.Append(patch));
		text.Detach();

	Cleanup:
		return hr;
	}

	HRESULT ReplaceTag (const TritonStyledElement& element, BSTR tag)
	{
		HRESULT hr;
		CMemoryStream stream;
		Check(AppendBstr(stream, tag));
		hr = Add(element.cbMarkupStart, element.cbInnerStart, stream, true);

	Cleanup:
		return hr;
	}
};

static const TritonTextSpan* StyleSpan (const CTritonTextContent& content, UINT offset, bool trailing)
{
	if(trailing && offset)
	{
		offset--;
	}
	const TArray<TritonTextSpan>& spans = content.GetStyles();
	sysint first = 0;
	sysint last = spans.Length();
	while(first < last)
	{
		sysint middle = first + (last - first) / 2;
		const TritonTextSpan& span = spans[middle];
		if(offset < span.ichText)
		{
			last = middle;
		}
		else if(offset - span.ichText >= span.cchText)
		{
			first = middle + 1;
		}
		else
		{
			return &span;
		}
	}
	return NULL;
}

static LONG HtmlFontSize (FLOAT pixels)
{
	UINT size = 0;
	while(size + 1 < ARRAYSIZE(c_fontSizes) && pixels > (c_fontSizes[size] + c_fontSizes[size + 1]) * 0.5f)
	{
		size++;
	}
	return size + 1;
}

static DWORD ToColorRef (DWORD rgba)
{
	return RGB(rgba >> 24, rgba >> 16, rgba >> 8);
}

static UINT InlineFlags (const TritonComputedStyle& style, UINT decorations)
{
	UINT flags = style.fontWeight >= 600 ? EditBold : 0;
	flags |= style.italic ? EditItalic : 0;
	flags |= (decorations & 1) ? EditUnderline : 0;
	flags |= (decorations & 2) ? EditStrike : 0;
	flags |= style.scriptPosition < 0 ? EditSub : (style.scriptPosition > 0 ? EditSuper : 0);
	return flags;
}

static DWORD BackgroundColor (const CTritonTextContent& content, sysint element)
{
	for(sysint i = element; i >= 0; i = content.GetElement(i).iParent)
	{
		DWORD color = content.GetElement(i).style.background;
		if(color & 0xff)
		{
			return ToColorRef(color);
		}
	}
	return CLR_INVALID;
}

static VOID ReadInlineStyle (const CTritonSelection& selection, TritonTypingStyle& format, UINT* mixed)
{
	const CTritonTextContent& content = *selection.Content();
	UINT start = min(selection.Anchor(), selection.Focus());
	UINT end = max(selection.Anchor(), selection.Focus());
	bool collapsed = start == end;
	const TritonTextSpan* span = StyleSpan(content, start, collapsed && selection.IsTrailing());
	sysint element = span ? span->iElement : selection.EditingElement();
	const TritonComputedStyle& style = content.GetElement(element).style;
	format.position = selection.FocusBoundary();
	format.mask = 0;
	format.values = InlineFlags(style, span ? span->decorations : 0);
	format.size = HtmlFontSize(style.fontSize);
	format.color = ToColorRef(style.color);
	format.fill = BackgroundColor(content, element);
	CopyMemory(format.family, style.fontFamily, sizeof(format.family));
	*mixed = 0;
	if(!collapsed)
	{
		const TArray<TritonTextSpan>& spans = content.GetStyles();
		for(sysint i = span ? span - &spans[0] : 0; i < spans.Length() && spans[i].ichText < end; i++)
		{
			const TritonTextSpan& run = spans[i];
			if(run.ichText + run.cchText <= start)
			{
				continue;
			}
			const TritonComputedStyle& other = content.GetElement(run.iElement).style;
			*mixed |= format.values ^ InlineFlags(other, run.decorations);
			*mixed |= (format.size != HtmlFontSize(other.fontSize)) ? EditSize : 0;
			*mixed |= (format.color != ToColorRef(other.color)) ? EditColor : 0;
			*mixed |= (format.fill != BackgroundColor(content, run.iElement)) ? EditFill : 0;
			*mixed |= lstrcmpiW(format.family, other.fontFamily) ? EditFamily : 0;
		}
	}
}

static HRESULT AppendDecoration (CMemoryStream& css, UINT flags)
{
	if(flags & EditUnderline)
	{
		return (flags & EditStrike) ? AppendWide(css, L"text-decoration:underline line-through!important;") :
			AppendWide(css, L"text-decoration:underline!important;");
	}
	return (flags & EditStrike) ? AppendWide(css, L"text-decoration:line-through!important;") :
		AppendWide(css, L"text-decoration:none!important;");
}

static HRESULT WriteInlineCss (const TritonTypingStyle& format, CMemoryStream& css)
{
	HRESULT hr = S_OK;
	UINT mask = format.mask;
	UINT values = format.values;
	WCHAR text[96];
	INT cchText;
	if(mask & EditBold)
	{
		Check(values & EditBold ? AppendWide(css, L"font-weight:bold!important;") : AppendWide(css, L"font-weight:normal!important;"));
	}
	if(mask & EditItalic)
	{
		Check(values & EditItalic ? AppendWide(css, L"font-style:italic!important;") : AppendWide(css, L"font-style:normal!important;"));
	}
	if(mask & (EditUnderline | EditStrike))
	{
		Check(AppendDecoration(css, values));
	}
	if(mask & (EditSub | EditSuper))
	{
		if(values & EditSub)
		{
			Check(AppendWide(css, L"vertical-align:sub!important;"));
		}
		else if(values & EditSuper)
		{
			Check(AppendWide(css, L"vertical-align:super!important;"));
		}
		else
		{
			Check(AppendWide(css, L"vertical-align:baseline!important;"));
		}
	}
	if(mask & EditFamily)
	{
		Check(AppendWide(css, L"font-family:'"));
		for(PCWSTR ch = format.family; *ch; ch++)
		{
			if(L'\'' == *ch || L'\\' == *ch)
			{
				Check(AppendWide(css, L"\\"));
			}
			Check(AppendWide(css, ch, 1));
		}
		Check(AppendWide(css, L"'!important;"));
	}
	if(mask & EditSize)
	{
		Check(Formatting::TPrintF(text, ARRAYSIZE(text), &cchText, L"font-size:%dpx!important;", c_fontSizes[format.size - 1]));
		Check(AppendWide(css, text, cchText));
	}
	if(mask & EditColor)
	{
		Check(Formatting::TPrintF(text, ARRAYSIZE(text), &cchText, L"color:#%.2x%.2x%.2x!important;",
			GetRValue(format.color), GetGValue(format.color), GetBValue(format.color)));
		Check(AppendWide(css, text, cchText));
	}
	if(mask & EditFill)
	{
		if(CLR_INVALID == format.fill)
		{
			Check(AppendWide(css, L"background-color:transparent!important;"));
		}
		else
		{
			Check(Formatting::TPrintF(text, ARRAYSIZE(text), &cchText, L"background-color:#%.2x%.2x%.2x!important;",
				GetRValue(format.fill), GetGValue(format.fill), GetBValue(format.fill)));
			Check(AppendWide(css, text, cchText));
		}
	}

Cleanup:
	return hr;
}

static HRESULT OpenInlineStyle (const TritonTypingStyle& format, CMemoryStream& markup)
{
	HRESULT hr;
	CMemoryStream css;
	Check(WriteInlineCss(format, css));
	Check(AppendWide(markup, L"<span style=\""));
	Check(AppendHtmlValue(markup, reinterpret_cast<PCWSTR>(css.GetReadPtr()), css.DataRemaining() / sizeof(WCHAR)));
	hr = AppendWide(markup, L"\">");

Cleanup:
	return hr;
}

bool CTritonDocument::TypingStyleActive () const
{
	return m_typing.mask && m_srSelection && !m_srSelection->HasRange() && m_typing.position == m_srSelection->FocusBoundary();
}

bool CTritonDocument::TypingClearPending () const
{
	return TypingStyleActive() && EditClearPending == m_typing.mask;
}

VOID CTritonDocument::UpdateTypingPosition (const TritonBoundary& oldPosition, const TritonBoundary& newPosition)
{
	if(m_typing.position == oldPosition)
	{
		m_typing.position = newPosition;
	}
}

HRESULT CTritonDocument::ApplyTypingStyle (BSTR text, BSTR* markup) const
{
	HRESULT hr;
	CMemoryStream fragment;
	CMemoryStream literal;
	CStackBSTR encoded;
	Check(OpenInlineStyle(m_typing, fragment));
	Check(AppendTritonTextMarkup(literal, text, true));
	Check(TritonUtf8ToBstr(reinterpret_cast<PCSTR>(literal.GetReadPtr()), literal.DataRemaining(), &encoded));
	Check(AppendBstr(fragment, encoded));
	Check(AppendWide(fragment, L"</span>"));
	hr = FinishWide(fragment, markup);

Cleanup:
	return hr;
}

static VOID OverlayInlineStyle (TritonTypingStyle& format, const TritonTypingStyle& pending)
{
	format.mask |= pending.mask;
	format.values = (format.values & ~pending.mask) | (pending.values & pending.mask);
	if(pending.mask & EditFamily)
	{
		CopyMemory(format.family, pending.family, sizeof(format.family));
	}
	if(pending.mask & EditSize)
	{
		format.size = pending.size;
	}
	if(pending.mask & EditColor)
	{
		format.color = pending.color;
	}
	if(pending.mask & EditFill)
	{
		format.fill = pending.fill;
	}
}

static HRESULT UpdateInlineStyle (UINT bit, VARIANT* input, UINT mixed, TritonTypingStyle& format)
{
	HRESULT hr = S_OK;
	UINT length;
	switch(bit)
	{
	case EditFamily:
		CheckIf(!input || VT_BSTR != input->vt, DISP_E_TYPEMISMATCH);
		length = SysStringLen(input->bstrVal);
		CheckIf(!length || length >= ARRAYSIZE(format.family), E_INVALIDARG);
		for(UINT i = 0; i < length; i++)
		{
			CheckIf(input->bstrVal[i] < L' ', E_INVALIDARG);
		}
		CopyMemory(format.family, input->bstrVal, (length + 1) * sizeof(WCHAR));
		break;
	case EditSize:
		CheckIf(!input || (VT_I4 != input->vt && VT_I2 != input->vt), DISP_E_TYPEMISMATCH);
		format.size = VT_I4 == input->vt ? input->lVal : input->iVal;
		CheckIf(format.size < 1 || format.size > ARRAYSIZE(c_fontSizes), E_INVALIDARG);
		break;
	case EditColor:
	case EditFill:
		{
			CheckIf(!input || (VT_I4 != input->vt && VT_UI4 != input->vt), DISP_E_TYPEMISMATCH);
			COLORREF color = input->ulVal;
			// Unsigned opaque white is a toolbar swatch. Signed -1 clears the fill.
			bool clearFill = EditFill == bit && VT_I4 == input->vt && CLR_INVALID == color;
			if(!clearFill && (color & 0xff000000) == 0xff000000)
			{
				color &= 0x00ffffff;
			}
			CheckIf(color > 0xffffff && !clearFill, E_INVALIDARG);
			if(EditColor == bit)
			{
				format.color = color;
			}
			else
			{
				format.fill = color;
			}
		}
		break;
	default:
		CheckIf(input && VT_BOOL != input->vt && VT_EMPTY != input->vt, DISP_E_TYPEMISMATCH);
		if(input && VT_BOOL == input->vt ? input->boolVal != VARIANT_FALSE : (!(format.values & bit) || (mixed & bit)))
		{
			format.values |= bit;
			if(bit & (EditSub | EditSuper))
			{
				format.values &= ~((EditSub | EditSuper) ^ bit);
			}
		}
		else
		{
			format.values &= ~bit;
		}
		break;
	}
	format.mask |= bit & (EditSub | EditSuper) ? EditSub | EditSuper : bit;

Cleanup:
	return hr;
}

static HRESULT InlineValue (UINT bit, const TritonTypingStyle& format, UINT mixed, VARIANT* output)
{
	HRESULT hr = S_OK;
	if(!(mixed & bit))
	{
		switch(bit)
		{
		case EditFamily:
			output->bstrVal = SysAllocString(format.family);
			CheckAlloc(output->bstrVal);
			output->vt = VT_BSTR;
			break;
		case EditSize:
			output->vt = VT_I4;
			output->lVal = format.size;
			break;
		case EditColor:
		case EditFill:
			output->vt = VT_I4;
			output->ulVal = EditColor == bit ? format.color : format.fill;
			break;
		default:
			output->vt = VT_BOOL;
			output->boolVal = (format.values & bit) ? VARIANT_TRUE : VARIANT_FALSE;
			break;
		}
	}

Cleanup:
	return hr;
}

static HRESULT MergeInlineDeclaration (const TritonSerializationPrefix& prefix, const TritonStyledElement& element,
	const CMemoryStream& css, bool omitId, BSTR* tag)
{
	HRESULT hr;
	CStackBSTR attr(SLP(L"style"));
	CStackBSTR authored;
	CStackBSTR value;
	CMemoryStream combined;
	const GumboAttribute* existing = gumbo_get_attribute(&element.node->v.element.attributes, "style");
	CheckAlloc(attr);
	if(existing && *existing->value)
	{
		Check(TritonUtf8ToBstr(existing->value, TStrLenChecked(existing->value), &authored));
		Check(AppendBstr(combined, authored));
		Check(AppendWide(combined, L";"));
	}
	Check(AppendWide(combined, reinterpret_cast<PCWSTR>(css.GetReadPtr()), css.DataRemaining() / sizeof(WCHAR)));
	Check(FinishWide(combined, &value));
	hr = GetTritonEditTag(prefix, element.node, attr, value, omitId, tag);

Cleanup:
	return hr;
}

static HRESULT AppendMarkupBytes (const CTritonTextContent& content, ULONG first, ULONG last, CMemoryStream& stream)
{
	HRESULT hr;
	CStackBSTR text;
	Check(TritonUtf8ToBstr(reinterpret_cast<PCSTR>(content.Markup().GetReadPtr() + first), last - first, &text));
	hr = AppendBstr(stream, text);

Cleanup:
	return hr;
}

static bool OwnsDecoration (const TritonStyledElement& element, UINT bit)
{
	return EditUnderline == bit ? element.style.underline : element.style.strike;
}

static HRESULT RemoveInlineDecoration (const CTritonTextContent& content, const TritonTextMarkupSpan& span,
	UINT bit, CTritonEditBuffer& edits)
{
	HRESULT hr = S_OK;
	TArray<sysint> chain;
	sysint outer = -1;
	CMemoryStream replacement;
	for(sysint i = span.element; i >= 0 && CssInline == content.GetElement(i).style.display; i = content.GetElement(i).iParent)
	{
		Check(chain.Append(i));
		if(OwnsDecoration(content.GetElement(i), bit))
		{
			outer = chain.Length() - 1;
		}
	}
	CheckIfIgnore(outer < 0, S_OK);
	const TritonStyledElement& owner = content.GetElement(chain[outer]);
	// Keep the original element when the entire decorated run is selected.
	if(outer == 0 && span.first == owner.cbInnerStart && span.last == owner.cbInnerEnd)
	{
		CMemoryStream css;
		CStackBSTR tag;
		UINT values = InlineFlags(owner.style, (owner.style.underline ? 1 : 0) | (owner.style.strike ? 2 : 0));
		Check(AppendDecoration(css, values & ~bit));
		Check(MergeInlineDeclaration(content.DomArena()->serialization, owner, css, false, &tag));
		Check(edits.ReplaceTag(owner, tag));
		goto Cleanup;
	}
	// Split the decorated inline ancestors at the boundaries of the selected text.
	for(sysint i = 0; i <= outer; i++)
	{
		const TritonStyledElement& node = content.GetElement(chain[i]);
		Check(AppendMarkupBytes(content, node.cbInnerEnd, node.cbMarkupEnd, replacement));
	}
	for(sysint i = outer; i >= 0; i--)
	{
		const TritonStyledElement& node = content.GetElement(chain[i]);
		CStackBSTR tag;
		if(OwnsDecoration(node, bit))
		{
			CMemoryStream css;
			UINT values = (node.style.underline ? EditUnderline : 0) | (node.style.strike ? EditStrike : 0);
			Check(AppendDecoration(css, values & ~bit));
			Check(MergeInlineDeclaration(content.DomArena()->serialization, node, css, true, &tag));
		}
		else
		{
			Check(GetTritonEditTag(content.DomArena()->serialization, node.node, NULL, NULL, true, &tag));
		}
		Check(AppendBstr(replacement, tag));
	}
	Check(AppendMarkupBytes(content, span.first, span.last, replacement));
	for(sysint i = 0; i <= outer; i++)
	{
		const TritonStyledElement& node = content.GetElement(chain[i]);
		Check(AppendMarkupBytes(content, node.cbInnerEnd, node.cbMarkupEnd, replacement));
	}
	for(sysint i = outer; i >= 0; i--)
	{
		CStackBSTR tag;
		Check(GetTritonEditTag(content.DomArena()->serialization, content.GetElement(chain[i]).node, NULL, NULL, true, &tag));
		Check(AppendBstr(replacement, tag));
	}
	Check(edits.Add(span.first, span.last, replacement, false));

Cleanup:
	return hr;
}

HRESULT CTritonDocument::ExecuteInlineCommand (DWORD command, VARIANT* input, VARIANT* output)
{
	HRESULT hr;
	CTritonEditBuffer edits;
	TArray<TritonTextMarkupSpan> spans;
	TritonBoundaryRange range;
	TritonTypingStyle format;
	UINT mixed;
	UINT bit = InlineCommandBit(command);
	ReadInlineStyle(*m_srSelection, format, &mixed);
	if(TypingStyleActive())
	{
		OverlayInlineStyle(format, m_typing);
	}
	if(!input && output)
	{
		hr = InlineValue(bit, format, mixed, output);
		goto Cleanup;
	}
	Check(UpdateInlineStyle(bit, input, mixed, format));
	m_srSelection->OrderedBoundaries(range.first, range.last);
	Check(CheckEditRange(range));
	if(!m_srSelection->HasRange())
	{
		format.mask &= ~EditClearPending;
		m_typing = format;
		goto Cleanup;
	}
	// The selection's first run can carry decorations that do not apply to
	// its other runs. Emit only the requested formatting on the new spans.
	format.values &= format.mask;
	if(!(bit & (EditUnderline | EditStrike)) || (format.values & bit))
	{
		CMemoryStream marked;
		CStackBSTR wrapper;
		Check(OpenInlineStyle(format, marked));
		Check(AppendWide(marked, L"</span>"));
		Check(FinishWide(marked, &wrapper));
		hr = FormatDomRange(range, wrapper);
		goto Cleanup;
	}
	Check(m_srTextContent->CollectTextMarkup(min(m_srSelection->Anchor(), m_srSelection->Focus()),
		max(m_srSelection->Anchor(), m_srSelection->Focus()), spans));
	for(sysint i = 0; i < spans.Length(); i++)
	{
		const TritonTextMarkupSpan& span = spans[i];
		Check(RemoveInlineDecoration(*m_srTextContent, span, bit, edits));
	}
	hr = ApplyMarkupEdits(edits.patches);

Cleanup:
	return hr;
}

static sysint EditBlock (const CTritonTextContent& content, sysint element)
{
	for(sysint i = element; i >= 0; i = content.GetElement(i).iParent)
	{
		TritonCssDisplay display = content.GetElement(i).style.display;
		if(CssBlock == display || CssListItem == display || CssTableCell == display ||
			CssTableCaption == display || CssInlineBlock == display || CssFlex == display || CssGrid == display)
		{
			return i;
		}
	}
	return content.GetBodyIndex();
}

static sysint AncestorTag (const CTritonTextContent& content, sysint element, UINT tag, UINT alternate)
{
	for(sysint i = element; i >= 0; i = content.GetElement(i).iParent)
	{
		const TritonStyledElement& node = content.GetElement(i);
		if(node.tag == tag || node.tag == alternate)
		{
			return i;
		}
	}
	return -1;
}

static bool IsListCommand (DWORD command)
{
	return IDM_ORDERLIST == command || IDM_UNORDERLIST == command;
}

static TritonCssAlignment CommandAlignment (DWORD command)
{
	switch(command)
	{
	case IDM_JUSTIFYLEFT:
		return CssLeft;
	case IDM_JUSTIFYRIGHT:
		return CssRight;
	case IDM_JUSTIFYCENTER:
		return CssCenter;
	case IDM_JUSTIFYFULL:
		return CssJustify;
	}
	return CssStart;
}

static HRESULT CollectEmptyBlocks (const CTritonTextContent& content, const TritonBoundaryRange& range, TArray<sysint>& blocks)
{
	HRESULT hr = S_OK;
	const CTritonBoundaryIndex& boundaries = content.Boundaries();
	ULONG first;
	ULONG last;
	sysint body = content.GetBodyIndex();
	CheckIfIgnore(!boundaries.Compare(range.first, range.last) ||
		!content.MarkupAtBoundary(range.first, first) || !content.MarkupAtBoundary(range.last, last), S_OK);
	sysint limit = content.GetElement(body).iAfter;
	sysint begin = body + 1;
	sysint end = limit;
	while(begin < end)
	{
		sysint middle = begin + (end - begin) / 2;
		if(content.GetElement(middle).cbMarkupStart < first)
		{
			begin = middle + 1;
		}
		else
		{
			end = middle;
		}
	}
	for(sysint i = begin; i < limit && content.GetElement(i).cbMarkupStart < last; i++)
	{
		const TritonStyledElement& element = content.GetElement(i);
		if(element.cbInnerStart == element.cbInnerEnd && element.cbMarkupEnd > element.cbInnerEnd &&
			!element.style.fVisibilityHidden && EditBlock(content, i) == i &&
			boundaries.Compare(range.first, content.ElementBoundary(i, ELEM_ADJ_BeforeBegin)) <= 0 &&
			boundaries.Compare(content.ElementBoundary(i, ELEM_ADJ_AfterEnd), range.last) <= 0)
		{
			Check(blocks.Append(i));
		}
	}

Cleanup:
	return hr;
}

static HRESULT CollectBlocks (const CTritonSelection& selection, TArray<sysint>& blocks)
{
	HRESULT hr;
	TArray<TritonTextMarkupSpan> spans;
	TArray<sysint> empty;
	TritonBoundaryRange range;
	const CTritonTextContent& content = *selection.Content();
	selection.OrderedBoundaries(range.first, range.last);
	Check(CollectEmptyBlocks(content, range, empty));
	Check(content.CollectTextMarkup(min(selection.Anchor(), selection.Focus()), max(selection.Anchor(), selection.Focus()), spans));
	sysint span = 0;
	sysint blank = 0;
	while(span < spans.Length() || blank < empty.Length())
	{
		sysint text = span < spans.Length() ? EditBlock(content, spans[span].element) : -1;
		sysint block;
		if(blank < empty.Length() && (text < 0 || empty[blank] < text))
		{
			block = empty[blank++];
		}
		else
		{
			block = text;
			span++;
		}
		sysint count = blocks.Length();
		if(!count || block >= content.GetElement(blocks[count - 1]).iAfter)
		{
			Check(blocks.Append(block));
		}
	}
	if(!blocks.Length())
	{
		Check(blocks.Append(EditBlock(content, selection.EditingElement())));
	}

Cleanup:
	return hr;
}

HRESULT CTritonDocument::ExecuteBlockCommand (DWORD command)
{
	HRESULT hr;
	TArray<sysint> blocks;
	CTritonEditBuffer edits;
	TritonBoundaryRange range;
	TritonCssAlignment alignment = CommandAlignment(command);

	if(CssStart != alignment)
	{
		hr = ChangeParagraphFormat(*m_srSelection, GUMBO_TAG_UNKNOWN, NULL, TritonQuoteFormat, alignment);
		goto Cleanup;
	}
	if(IsListCommand(command))
	{
		hr = ChangeParagraphFormat(*m_srSelection, IDM_ORDERLIST == command ? GUMBO_TAG_OL : GUMBO_TAG_UL, NULL);
		goto Cleanup;
	}
	if((IDM_INDENT == command || IDM_OUTDENT == command) && !m_srSelection->HasControls())
	{
		bool indent = IDM_INDENT == command;
		Check(ChangeParagraphFormat(*m_srSelection, indent ? GUMBO_TAG_BLOCKQUOTE : GUMBO_TAG_UNKNOWN, NULL,
			indent ? TritonQuoteIndent : TritonQuoteOutdent));
		if(S_FALSE != hr)
		{
			goto Cleanup;
		}
	}

	m_srSelection->OrderedBoundaries(range.first, range.last);
	Check(CheckEditRange(range));
	Check(CollectBlocks(*m_srSelection, blocks));
	for(sysint i = 0; i < blocks.Length(); i++)
	{
		TritonBoundaryRange block = {
			m_srTextContent->ElementBoundary(blocks[i], ELEM_ADJ_AfterBegin),
			m_srTextContent->ElementBoundary(blocks[i], ELEM_ADJ_BeforeEnd)};
		Check(CheckEditRange(block));
	}
	for(sysint i = 0; i < blocks.Length(); i++)
	{
		const TritonStyledElement& element = m_srTextContent->GetElement(blocks[i]);
		const TritonComputedStyle& style = element.style;
		CMemoryStream css;
		CStackBSTR tag;
		FLOAT resolved = ResolveCssLength(style.margin[style.rtl ? CssRightSide : CssLeftSide], style.fontSize, 0.0f);
		INT margin = static_cast<INT>(min(4096.0f, max(-4096.0f, resolved)));
		margin = IDM_INDENT == command ? min(margin + 40, 4096) : max(0, margin - 40);
		WCHAR rule[64];
		INT cchRule;
		Check(Formatting::TPrintF(rule, ARRAYSIZE(rule), &cchRule, L"margin-%s:%dpx!important;",
			style.rtl ? L"right" : L"left", margin));
		Check(AppendWide(css, rule, cchRule));
		Check(MergeInlineDeclaration(m_srTextContent->DomArena()->serialization, element, css, false, &tag));
		Check(edits.ReplaceTag(element, tag));
	}
	hr = ApplyMarkupEdits(edits.patches);

Cleanup:
	return hr;
}

static INT_PTR CALLBACK HyperlinkDialog (HWND dialog, UINT message, WPARAM wp, LPARAM lp)
{
	switch(message)
	{
	case WM_INITDIALOG:
		SetWindowLongPtrW(dialog, DWLP_USER, lp);
		SendDlgItemMessageW(dialog, IDC_TRITON_LINK_URL, EM_SETLIMITTEXT, 4095, 0);
		return TRUE;
	case WM_COMMAND:
		if(IDCANCEL == LOWORD(wp))
		{
			EndDialog(dialog, IDCANCEL);
			return TRUE;
		}
		if(IDOK == LOWORD(wp))
		{
			PWSTR url = reinterpret_cast<PWSTR>(GetWindowLongPtrW(dialog, DWLP_USER));
			if(GetDlgItemTextW(dialog, IDC_TRITON_LINK_URL, url, 4096))
			{
				EndDialog(dialog, IDOK);
			}
			return TRUE;
		}
	}
	return FALSE;
}

static HRESULT OpenHyperlink (PCWSTR address, UINT length, CMemoryStream& stream)
{
	HRESULT hr;

	Check(AppendWide(stream, L"<a href=\""));
	Check(AppendHtmlValue(stream, address, length));
	hr = AppendWide(stream, L"\">");

Cleanup:
	return hr;
}

HRESULT CTritonDocument::ExecuteHyperlink (DWORD options, VARIANT* input)
{
	HRESULT hr;
	TritonBoundaryRange range;
	TArray<TritonTextMarkupSpan> spans;
	CStackBSTR href(SLP(L"href"));
	CStackBSTR url;
	CStackBSTR link;
	WCHAR prompt[4096];
	CheckAlloc(href);
	if(input && VT_BSTR == input->vt)
	{
		UINT length = SysStringLen(input->bstrVal);
		CheckIf(!length || length >= ARRAYSIZE(prompt), E_INVALIDARG);
		for(UINT i = 0; i < length; i++)
		{
			CheckIf(input->bstrVal[i] < L' ', E_INVALIDARG);
		}
		CopyMemory(prompt, input->bstrVal, (length + 1) * sizeof(WCHAR));
	}
	else
	{
		CheckIf(input && VT_EMPTY != input->vt, DISP_E_TYPEMISMATCH);
		CheckIf(OLECMDEXECOPT_DONTPROMPTUSER == options, E_INVALIDARG);
		ULONG revision = m_nRevision;
		TStackRef<CTritonControl> control(m_pControl);
		HMODULE module;
		CheckIfGetLastError(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
			reinterpret_cast<PCWSTR>(HyperlinkDialog), &module));
		INT_PTR result = DialogBoxParamW(module, MAKEINTRESOURCEW(IDD_TRITON_HYPERLINK), control->PresentationWindow(),
			HyperlinkDialog, reinterpret_cast<LPARAM>(prompt));
		CheckIfGetLastError(-1 == result);
		CheckIf(static_cast<INT_PTR>(IDOK) != result, OLECMDERR_E_CANCELED);
		CheckIf(revision != m_nRevision || m_pControl != control, E_ABORT);
	}
	StrTrimW(prompt, L" ");
	UINT length = TStrLenChecked(prompt);
	CheckIf(!length || TStrMatchLeftIChecked(prompt, SLP(L"javascript:")) ||
		TStrMatchLeftIChecked(prompt, SLP(L"vbscript:")) || TStrMatchLeftIChecked(prompt, SLP(L"data:")), E_INVALIDARG);
	url.Attach(SysAllocStringLen(prompt, length));
	CheckAlloc(url);
	m_srSelection->OrderedBoundaries(range.first, range.last);
	Check(CheckEditRange(range));
	Check(m_srTextContent->CollectTextMarkup(min(m_srSelection->Anchor(), m_srSelection->Focus()),
		max(m_srSelection->Anchor(), m_srSelection->Focus()), spans));
	if(!spans.Length())
	{
		sysint ancestor = AncestorTag(*m_srTextContent, m_srSelection->EditingElement(), GUMBO_TAG_A, GUMBO_TAG_A);
		if(ancestor >= 0)
		{
			TStackRef<IHTMLElement> element;
			VARIANT value = {VT_BSTR};
			value.bstrVal = url;
			Check(CreateTritonElement(m_srTextContent, ancestor, &element));
			hr = element->setAttribute(href, value, 0);
		}
		else
		{
			CMemoryStream markup;
			Check(OpenHyperlink(prompt, length, markup));
			Check(AppendHtmlValue(markup, prompt, length));
			Check(AppendWide(markup, L"</a>"));
			Check(FinishWide(markup, &link));
			hr = ReplaceSelection(link, true);
		}
		goto Cleanup;
	}
	{
		CMemoryStream markup;
		Check(OpenHyperlink(prompt, length, markup));
		Check(AppendWide(markup, L"</a>"));
		Check(FinishWide(markup, &link));
		hr = FormatDomRange(range, link);
	}

Cleanup:
	return hr;
}

bool CTritonSelection::MoveAcrossAtomic (bool forward, bool extend)
{
	if(ControlCount() == 1)
	{
		sysint element = SelectedControl(0);
		if(element >= 0 && m_srContent->IsAtomicElement(element))
		{
			TritonBoundary first = m_srContent->ElementBoundary(element, ELEM_ADJ_BeforeBegin);
			TritonBoundary last = m_srContent->ElementBoundary(element, ELEM_ADJ_AfterEnd);
			TritonBoundary focus = forward ? last : first;
			TritonBoundary anchor = extend ? (forward ? first : last) : focus;
			SetBoundaries(anchor, focus, m_srContent->TextAtBoundary(anchor), m_srContent->TextAtBoundary(focus), forward);
			return true;
		}
	}
	if(HasControls() || (!extend && HasRange()))
	{
		return false;
	}
	const CTritonBoundaryIndex& boundaries = m_srContent->Boundaries();
	const TritonBoundaryNode* neighbor = boundaries.Resolve(forward ? m_focusBoundary.right : m_focusBoundary.left);
	if(neighbor && neighbor->element >= 0 && m_srContent->IsAtomicElement(neighbor->element))
	{
		TritonBoundary target = m_srContent->ElementBoundary(neighbor->element, forward ? ELEM_ADJ_AfterEnd : ELEM_ADJ_BeforeBegin);
		SetCaretBoundary(target, m_srContent->TextAtBoundary(target), forward, extend);
		return true;
	}
	bool after;
	if(AtomicCaret(after) >= 0 && after == forward)
	{
		UINT offset = m_focus;
		if(!forward && offset && L'\n' == m_srContent->GetText()[offset - 1])
		{
			offset--;
		}
		if((forward && offset < m_srContent->GetTextLength()) || (!forward && (offset || m_focus)))
		{
			SetCaret(offset, !forward, extend);
		}
		return true;
	}
	const TArray<TritonFlowItem>& flow = m_srContent->GetFlow();
	sysint step = forward ? 1 : -1;
	for(sysint i = forward ? 0 : flow.Length() - 1; i >= 0 && i < flow.Length(); i += step)
	{
		const TritonFlowItem& item = flow[i];
		if((TritonFlowItem::Rule != item.kind && TritonFlowItem::Image != item.kind && TritonFlowItem::NativeWindow != item.kind) ||
			!m_srContent->IsAtomicElement(item.index))
		{
			continue;
		}
		TritonBoundary side = m_srContent->ElementBoundary(item.index, forward ? ELEM_ADJ_BeforeBegin : ELEM_ADJ_AfterEnd);
		LONG order = boundaries.Compare(m_focusBoundary, side);
		if((forward ? order <= 0 : order >= 0) && m_srContent->TextAtBoundary(side) == m_focus)
		{
			TritonBoundary target = extend ? m_srContent->ElementBoundary(item.index,
				forward ? ELEM_ADJ_AfterEnd : ELEM_ADJ_BeforeBegin) : side;
			SetCaretBoundary(target, m_srContent->TextAtBoundary(target), extend == forward, extend);
			return true;
		}
	}
	return false;
}

HRESULT CTritonDocument::ReplaceSelection (BSTR text, bool html, bool backwards)
{
	HRESULT hr;
	CStackBSTR placeholder;
	TritonBoundaryRange range;
	TritonBoundaryRange inserted;
	TritonBoundary caret;
	if(m_srSelection->HasControls())
	{
		hr = EditSelectedControls(text, html);
		goto Cleanup;
	}
	m_srSelection->OrderedBoundaries(range.first, range.last);
	bool deleting = !SysStringLen(text);
	bool collapsed = !m_srSelection->HasRange();
	if(deleting && collapsed)
	{
		Check(DeleteDomUnit(backwards, range, caret));
		if(S_OK == hr)
		{
			m_srSelection->RestoreBoundaries(caret, caret, false);
			NotifySelectionChanged();
			goto Cleanup;
		}
		CheckIfIgnore(!m_srTextContent->Boundaries().Compare(range.first, range.last), S_FALSE);
	}
	// A collapsed Backspace or Delete can cover the whole paragraph only
	// after DeleteDomUnit has identified the adjacent break or grapheme.
	bool preserveLine = deleting && PrepareEditLine(range, true);
	if(preserveLine)
	{
		placeholder.Attach(SysAllocStringLen(SLP(L"\xa0")));
		CheckAlloc(placeholder);
		text = placeholder;
		html = false;
	}
	UINT start = m_srTextContent->TextAtBoundary(range.first);
	UINT end = m_srTextContent->TextAtBoundary(range.last);
	Check(ReplaceBoundaryRange(range, start, end, text, html, inserted));
	caret = preserveLine ? inserted.first : inserted.last;
	m_srSelection->RestoreBoundaries(caret, caret, !deleting);
	NotifySelectionChanged();

Cleanup:
	return hr;
}

HRESULT CTritonDocument::InsertKeyboardBreak (bool soft)
{
	HRESULT hr = S_FALSE;
	TritonBoundaryRange range;
	TritonBoundary caret;
	EndTypingSequence();
	if(!soft && !m_srSelection->HasControls())
	{
		m_srSelection->OrderedBoundaries(range.first, range.last);
		Check(SplitDomLine(range, m_srSelection->IsTrailing(), caret));
		if(S_OK == hr)
		{
			m_srSelection->RestoreBoundaries(caret, caret, false);
			NotifySelectionChanged();
		}
	}
	if(S_FALSE == hr)
	{
		hr = InsertKeyboardText(SLP(L"\r"));
	}

Cleanup:
	return hr;
}

HRESULT CTritonDocument::InsertKeyboardText (PCWSTR text, UINT length)
{
	HRESULT hr;
	CStackBSTR input;
	CStackBSTR inner;
	CStackBSTR html;
	CMemoryStream space;
	TritonBoundary caret;
	DWORD tick = GetTickCount();
	CheckIf(!text || !length, E_INVALIDARG);
	Check(CheckDomEdit());
	input.Attach(SysAllocStringLen(text, length));
	CheckAlloc(input);
	caret = m_srSelection->FocusBoundary();
	bool preserveSpace = 1 == length && L' ' == text[0];
	bool pending = TypingStyleActive() && !TypingClearPending();
	if(preserveSpace && !TypingClearPending())
	{
		Check(AppendWide(space, L"<span style=\"white-space:pre-wrap\">"));
		if(pending)
		{
			Check(ApplyTypingStyle(input, &inner));
			Check(AppendBstr(space, inner));
		}
		else
		{
			Check(AppendBstr(space, input));
		}
		Check(AppendWide(space, L"</span>"));
		Check(FinishWide(space, &html));
	}
	m_fContinueTyping = text[0] != L'\r' && m_lastKeyboardEdit && m_lastKeyboardEdit == m_editRevision &&
		tick - m_lastKeyboardTick < 750 && !m_srSelection->HasRange() && m_lastKeyboardCaret == caret;
	hr = ReplaceSelection(preserveSpace ? static_cast<BSTR>(html) : static_cast<BSTR>(input), preserveSpace);
	m_fContinueTyping = false;
	if(SUCCEEDED(hr) && text[0] != L'\r')
	{
		if(preserveSpace && pending)
		{
			UpdateTypingPosition(caret, m_srSelection->FocusBoundary());
		}
		m_lastKeyboardEdit = m_editRevision;
		m_lastKeyboardTick = tick;
		m_lastKeyboardCaret = m_srSelection->FocusBoundary();
	}

Cleanup:
	return hr;
}

VOID CTritonDocument::EndTypingSequence ()
{
	m_lastKeyboardEdit = 0;
	m_typing.mask = 0;
}

HRESULT CTritonDocument::CommitTextInput (UINT start, UINT end, BSTR text)
{
	HRESULT hr;
	Check(CheckDomEdit());
	m_lastKeyboardEdit = 0;
	if(m_srSelection->HasControls())
	{
		hr = EditSelectedControls(text, false);
		goto Cleanup;
	}
	TritonBoundaryRange range;
	TritonBoundaryRange result;
	if(start == min(m_srSelection->Anchor(), m_srSelection->Focus()) && end == max(m_srSelection->Anchor(), m_srSelection->Focus()))
	{
		m_srSelection->OrderedBoundaries(range.first, range.last);
	}
	else
	{
		range.first = m_srTextContent->BoundaryAtText(start, false);
		range.last = start == end ? range.first : m_srTextContent->BoundaryAtText(end, true);
	}
	Check(ReplaceBoundaryRange(range, start, end, text, false, result));
	m_srSelection->SetCaretBoundary(result.last, m_srTextContent->TextAtBoundary(result.last), true, false);
	NotifySelectionChanged();

Cleanup:
	return hr;
}

HRESULT CTritonDocument::ResizeControl (IHTMLElement* object, INT width, INT height, UINT edges)
{
	HRESULT hr;
	CStackBSTR attribute(L"style");
	CStackBSTR authored;
	CStackBSTR style;
	CStackBSTR tag;
	CTritonEditBuffer edits;
	CMemoryStream declarations;
	WCHAR value[48];
	INT cchValue;
	Check(CheckDomEdit());
	CheckIf(!m_fPositioning || !edges, OLECMDERR_E_DISABLED);
	sysint index = m_srSelection->ControlIndex(object);
	CheckIf(index < 0 || !m_srSelection->IsSelectedControl(index), OLECMDERR_E_DISABLED);
	const TritonStyledElement& element = m_srTextContent->GetElement(index);
	const GumboAttribute* existing = gumbo_get_attribute(&element.node->v.element.attributes, "style");
	if(existing && *existing->value)
	{
		Check(TritonUtf8ToBstr(existing->value, TStrLenChecked(existing->value), &authored));
		Check(AppendBstr(declarations, authored));
		Check(AppendWide(declarations, L";"));
	}
	if(edges & TritonResizeWidth)
	{
		Check(Formatting::TPrintF(value, ARRAYSIZE(value), &cchValue, L"width:%dpx!important;", min(16384, max(1, width))));
		Check(AppendWide(declarations, value, cchValue));
	}
	if(edges & TritonResizeHeight)
	{
		Check(Formatting::TPrintF(value, ARRAYSIZE(value), &cchValue, L"height:%dpx!important;", min(16384, max(1, height))));
		Check(AppendWide(declarations, value, cchValue));
	}
	CheckAlloc(attribute);
	Check(FinishWide(declarations, &style));
	Check(GetTritonEditTag(m_srTextContent->DomArena()->serialization, element.node, attribute, style, false, &tag));
	Check(edits.ReplaceTag(element, tag));
	EndTypingSequence();
	Check(ApplyMarkupEdits(edits.patches));
	NotifySelectionChanged();

Cleanup:
	return hr;
}

HRESULT CTritonDocument::DeleteSelectedControls ()
{
	return EditSelectedControls(NULL, false);
}

HRESULT CTritonDocument::EditSelectedControls (BSTR text, bool html)
{
	HRESULT hr;
	CTritonEditBuffer edits;
	CMemoryStream empty;
	CMemoryStream insertion;
	Check(CheckDomEdit());
	CheckIf(!m_srSelection->HasControls(), OLECMDERR_E_DISABLED);
	EndTypingSequence();
	if(m_srSelection->ControlCount() == 1)
	{
		sysint element = m_srSelection->SelectedControl(0);
		CheckIf(element < 0, OLE_E_NOCONNECTION);
		TritonBoundaryRange selected = {
			m_srTextContent->ElementBoundary(element, ELEM_ADJ_BeforeBegin),
			m_srTextContent->ElementBoundary(element, ELEM_ADJ_AfterEnd)};
		TritonBoundaryRange inserted;
		Check(ReplaceBoundaryRange(selected, m_srTextContent->TextAtBoundary(selected.first),
			m_srTextContent->TextAtBoundary(selected.last), text, html, inserted));
		m_srSelection->RestoreBoundaries(inserted.last, inserted.last, true);
		NotifySelectionChanged();
		goto Cleanup;
	}
	if(SysStringLen(text))
	{
		if(html)
		{
			Check(AppendBstr(insertion, text));
		}
		else
		{
			CMemoryStream utf8;
			CStackBSTR escaped;
			Check(AppendTritonTextMarkup(utf8, text, true));
			Check(TritonUtf8ToBstr(reinterpret_cast<PCSTR>(utf8.GetReadPtr()), utf8.DataRemaining(), &escaped));
			Check(AppendBstr(insertion, escaped));
		}
	}
	for(sysint i = 0; i < m_srTextContent->ElementCount();)
	{
		const TritonStyledElement& element = m_srTextContent->GetElement(i);
		if(m_srSelection->IsSelectedControl(i))
		{
			TritonBoundaryRange selected = {
				m_srTextContent->ElementBoundary(i, ELEM_ADJ_BeforeBegin),
				m_srTextContent->ElementBoundary(i, ELEM_ADJ_AfterEnd)};
			Check(CheckEditRange(selected));
			Check(edits.Add(element.cbMarkupStart, element.cbMarkupEnd, edits.patches.Length() ? empty : insertion, false));
			i = element.iAfter;
		}
		else
		{
			i++;
		}
	}
	CheckIf(!edits.patches.Length(), OLECMDERR_E_DISABLED);
	Check(ApplyMarkupEdits(edits.patches));
	NotifySelectionChanged();

Cleanup:
	return hr;
}

HRESULT CTritonDocument::GetControlData (IDataObject** result)
{
	HRESULT hr;
	CMemoryStream fragment;
	CStackBSTR markup;
	TStackRef<IWICBitmapSource> image;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(!m_srSelection->HasControls(), OLECMDERR_E_DISABLED);
	for(sysint i = 0; i < m_srTextContent->ElementCount();)
	{
		const TritonStyledElement& element = m_srTextContent->GetElement(i);
		if(!m_srSelection->IsSelectedControl(i))
		{
			i++;
			continue;
		}
		CStackBSTR html;
		if(GUMBO_TAG_IMG == element.tag)
		{
			const GumboAttribute* src = gumbo_get_attribute(&element.node->v.element.attributes, "src");
			CStackBSTR portable;
			if(src)
			{
				ExportTransferImage(src->value, &portable);
			}
			if(portable)
			{
				CStackBSTR name(L"src");
				CheckAlloc(name);
				Check(GetTritonEditTag(m_srTextContent->DomArena()->serialization, element.node, name, portable, false, &html));
			}
		}
		if(!html)
		{
			Check(m_srTextContent->GetElementMarkup(i, &html));
		}
		Check(AppendBstr(fragment, html));
		if(1 == m_srSelection->ControlCount() && -1 != element.iImage)
		{
			image.Set(m_srTextContent->Image(element.iImage).srImage);
		}
		i = element.iAfter;
	}
	Check(FinishWide(fragment, &markup));
	hr = CreateTritonObjectData(markup, image, result);

Cleanup:
	return hr;
}

HRESULT CTritonDocument::LocalizeTransferImage (PCSTR url, BSTR* local)
{
	HRESULT hr = S_FALSE;
	TStackRef<CTritonControl> control(m_pControl);
	CStackBSTR original;
	CMemoryStream png;
	CheckIfIgnore(!control || !url || !TStrMatchLeftIChecked(url, SLP("data:image/png;base64,")), S_FALSE);
	Check(TritonUtf8ToBstr(url, TStrLenChecked(url), &original));
	hr = DecodeTritonTransferImage(original, png);
	CheckIfIgnore(FAILED(hr) && E_OUTOFMEMORY != hr, S_FALSE);
	Check(hr);
	hr = control->StoreTransferImage(png, local, false);

Cleanup:
	return hr;
}

HRESULT CTritonDocument::ExportTransferImage (PCSTR url, BSTR* portable)
{
	HRESULT hr = S_FALSE;
	TStackRef<CTritonControl> control(m_pControl);
	CStackBSTR original;
	CheckIfIgnore(!control || !url || !control->FrameRoot()->m_srImageHandler, S_FALSE);
	Check(TritonUtf8ToBstr(url, TStrLenChecked(url), &original));
	hr = control->ExportTransferImage(original, portable);

Cleanup:
	return hr;
}

HRESULT CTritonDocument::PasteDataObject (IDataObject* object, const TritonBoundary* drop, bool filtered)
{
	HRESULT hr;
	TStackRef<CTritonDocument> self(this);
	TStackRef<CTritonControl> control(m_pControl);
	TStackRef<IDataObject> data;
	TritonTransfer transfer;
	CStackBSTR url;
	CMemoryStream html;
	TritonBoundary first;
	TritonBoundary last;
	TritonBoundary focus;
	ULONG revision = m_nRevision;
	CheckIf(!object, E_POINTER);
	Check(CheckDomEdit());
	m_srSelection->OrderedBoundaries(first, last);
	focus = m_srSelection->FocusBoundary();
	ULONG_PTR generation = control->m_nDocumentLoad;
	if(filtered)
	{
		data.Set(object);
	}
	else
	{
		Check(control->FilterTransferData(object, &data));
	}
	CheckIf(generation != control->m_nDocumentLoad || m_pControl != control, E_ABORT);
	Check(ReadTritonTransfer(data, transfer));
	CheckIfIgnore(S_FALSE == hr, S_FALSE);
	CheckIf(generation != control->m_nDocumentLoad || m_nRevision != revision || m_pControl != control ||
		m_srTextContent->Boundaries().Compare(focus, m_srSelection->FocusBoundary()), E_ABORT);
	const CTritonBoundaryIndex& positions = m_srTextContent->Boundaries();
	TritonBoundary currentFirst;
	TritonBoundary currentLast;
	m_srSelection->OrderedBoundaries(currentFirst, currentLast);
	CheckIf(positions.Compare(first, currentFirst) || positions.Compare(last, currentLast), E_ABORT);
	if(transfer.image.DataRemaining())
	{
		Check(control->StoreTransferImage(transfer.image, &url));
		CheckIf(generation != control->m_nDocumentLoad || m_nRevision != revision || m_pControl != control, E_ABORT);
		Check(AppendWide(html, L"<img src=\""));
		Check(AppendHtmlValue(html, url, url.Length()));
		Check(AppendWide(html, L"\" alt=\"\">"));
		Check(FinishWide(html, &transfer.text));
		transfer.html = true;
	}
	CheckIfIgnore(!transfer.text.Length(), S_FALSE);
	m_lastKeyboardEdit = 0;
	if(drop)
	{
		UINT start = m_srTextContent->TextAtBoundary(*drop);
		TritonBoundaryRange range;
		TritonBoundaryRange result;
		range.first = *drop;
		range.last = range.first;
		Check(ReplaceBoundaryRange(range, start, start, transfer.text, transfer.html, result));
		m_srSelection->SetCaretBoundary(result.last, m_srTextContent->TextAtBoundary(result.last), true, false);
		NotifySelectionChanged();
	}
	else
	{
		hr = ReplaceSelection(transfer.text, transfer.html);
	}

Cleanup:
	return hr;
}

HRESULT CTritonDocument::DeleteBackwards ()
{
	HRESULT hr;
	Check(CheckDomEdit());
	if(m_srSelection->HasControls())
	{
		hr = DeleteSelectedControls();
		goto Cleanup;
	}
	Check(ReplaceSelection(NULL, false, true));
	NotifySelectionChanged();

Cleanup:
	return hr;
}

DWORD CTritonDocument::EditingCommandFlags (DWORD command, const CTritonSelection* scope) const
{
	const CTritonSelection* selection = scope ? scope : static_cast<CTritonSelection*>(m_srSelection);
	bool ready = m_pControl && selection;
	bool edit = ready && m_fDesignMode && !m_fEditing;
	UINT bit = InlineCommandBit(command);
	DWORD enabled = edit ? OLECMDF_ENABLED : 0;
	if(bit)
	{
		if(!ready || bit & (EditFamily | EditSize | EditColor | EditFill))
		{
			return OLECMDF_SUPPORTED | enabled;
		}
		TritonTypingStyle style;
		UINT mixed;
		ReadInlineStyle(*selection, style, &mixed);
		if(TypingStyleActive() && !selection->HasRange() && selection->FocusBoundary() == m_srSelection->FocusBoundary())
		{
			OverlayInlineStyle(style, m_typing);
		}
		DWORD latched = mixed & bit ? OLECMDF_NINCHED : (style.values & bit ? OLECMDF_LATCHED : 0);
		return OLECMDF_SUPPORTED | enabled | latched;
	}
	TritonCssAlignment alignment = CommandAlignment(command);
	bool list = IsListCommand(command);
	if(CssStart != alignment || list)
	{
		INT state = 0;
		if(ready)
		{
			GumboTag tag = list ? (IDM_ORDERLIST == command ? GUMBO_TAG_OL : GUMBO_TAG_UL) : GUMBO_TAG_UNKNOWN;
			if(FAILED(const_cast<CTritonDocument*>(this)->ChangeParagraphFormat(*selection, tag, &state, TritonQuoteFormat, alignment)))
			{
				state = 0;
			}
		}
		DWORD latched = state == 3 ? OLECMDF_NINCHED : (state == 1 ? OLECMDF_LATCHED : 0);
		return OLECMDF_SUPPORTED | enabled | latched;
	}
	switch(command)
	{
	case IDM_SPELL:
		return SpellCommandFlags();
	case IDM_GETBLOCKFMTS:
		return OLECMDF_SUPPORTED | (ready ? OLECMDF_ENABLED : 0);
	case IDM_BLOCKFMT:
	case IDM_REMOVEFORMAT:
		return OLECMDF_SUPPORTED | (edit && !selection->HasControls() ? OLECMDF_ENABLED : 0);
	case IDM_FIND:
	case IDM_REPLACE:
		return FindCommandFlags(command);
	case IDM_SELECTALL:
		return OLECMDF_SUPPORTED | (ready ? OLECMDF_ENABLED : 0);
	case IDM_COPY:
		return OLECMDF_SUPPORTED | (ready && HasSelectionHost() &&
			(selection->HasRange() || selection->HasControls()) ? OLECMDF_ENABLED : 0);
	case IDM_CUT:
		return OLECMDF_SUPPORTED | (edit && HasSelectionHost() &&
			(selection->HasRange() || selection->HasControls()) ? OLECMDF_ENABLED : 0);
	case IDM_PASTE:
		return OLECMDF_SUPPORTED | (edit && HasSelectionHost() && HasTritonClipboardData() ? OLECMDF_ENABLED : 0);
	case IDM_UNDO:
		return OLECMDF_SUPPORTED | (m_undo.Length() ? enabled : 0);
	case IDM_REDO:
		return OLECMDF_SUPPORTED | (m_redo.Length() ? enabled : 0);
	case IDM_DELETE:
		return OLECMDF_SUPPORTED | (edit && (selection->HasRange() || selection->HasControls() ||
			CanDeleteDomUnit(*selection)) ?
			OLECMDF_ENABLED : 0);
	case IDM_INDENT:
	case IDM_OUTDENT:
	case IDM_HYPERLINK:
	case IDM_HORIZONTALLINE:
		return OLECMDF_SUPPORTED | enabled;
	case IDM_2D_POSITION:
		return OLECMDF_SUPPORTED | OLECMDF_ENABLED | (m_fPositioning ? OLECMDF_LATCHED : 0);
	case IDM_SETDIRTY:
		return OLECMDF_SUPPORTED | OLECMDF_ENABLED;
	}
	return 0;
}

static const struct
{
	GumboTag tag;
	PCWSTR label;
	PCWSTR html;
} c_paragraphFormats[] = {
	{GUMBO_TAG_P, L"Normal", L"P"},
	{GUMBO_TAG_H1, L"Heading 1", L"H1"},
	{GUMBO_TAG_H2, L"Heading 2", L"H2"},
	{GUMBO_TAG_H3, L"Heading 3", L"H3"},
	{GUMBO_TAG_H4, L"Heading 4", L"H4"},
	{GUMBO_TAG_H5, L"Heading 5", L"H5"},
	{GUMBO_TAG_H6, L"Heading 6", L"H6"},
	{GUMBO_TAG_PRE, L"Formatted", L"PRE"},
	{GUMBO_TAG_BLOCKQUOTE, L"Block Quote", L"BLOCKQUOTE"}
};

static bool MatchesFormatTag (BSTR value, PCWSTR tag)
{
	UINT length = SysStringLen(value);
	if(length > 2 && L'<' == value[0] && L'>' == value[length - 1])
	{
		return length - 2 == static_cast<UINT>(TStrLenChecked(tag)) && CSTR_EQUAL == CompareStringOrdinal(value + 1, length - 2, tag, length - 2, TRUE);
	}
	return value && !lstrcmpiW(value, tag);
}

static HRESULT ParagraphFormatCatalog (VARIANT* output)
{
	HRESULT hr = S_OK;
	SAFEARRAY* formats = NULL;
	CheckIf(!output, E_POINTER);
	formats = SafeArrayCreateVector(VT_BSTR, 0, ARRAYSIZE(c_paragraphFormats));
	CheckAlloc(formats);
	for(LONG i = 0; i < ARRAYSIZE(c_paragraphFormats); i++)
	{
		CStackBSTR name(c_paragraphFormats[i].label);
		CheckAlloc(name);
		Check(SafeArrayPutElement(formats, &i, static_cast<BSTR>(name)));
	}
	output->vt = VT_ARRAY | VT_BSTR;
	output->parray = formats;
	formats = NULL;

Cleanup:
	if(formats)
	{
		SafeArrayDestroy(formats);
	}
	return hr;
}

HRESULT CTritonDocument::ParagraphFormatValue (const CTritonSelection& selection, VARIANT* output) const
{
	HRESULT hr;
	INT tag;
	// The query branch walks the same canonical boundaries without starting an edit.
	Check(const_cast<CTritonDocument*>(this)->ChangeParagraphFormat(selection, GUMBO_TAG_UNKNOWN, &tag));
	output->vt = VT_BSTR;
	output->bstrVal = NULL;
	for(UINT i = 0; i < ARRAYSIZE(c_paragraphFormats); i++)
	{
		if(c_paragraphFormats[i].tag == tag)
		{
			output->bstrVal = SysAllocString(c_paragraphFormats[i].label);
			CheckAlloc(output->bstrVal);
			break;
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonDocument::ExecuteParagraphFormat (VARIANT* input, VARIANT* output)
{
	HRESULT hr;
	CheckIf(!input || VT_BSTR != input->vt || !input->bstrVal, DISP_E_TYPEMISMATCH);
	for(UINT i = 0; i < ARRAYSIZE(c_paragraphFormats); i++)
	{
		if(!lstrcmpiW(input->bstrVal, c_paragraphFormats[i].label) || MatchesFormatTag(input->bstrVal, c_paragraphFormats[i].html) ||
			(GUMBO_TAG_PRE == c_paragraphFormats[i].tag && !lstrcmpiW(input->bstrVal, L"Preformatted")))
		{
			bool unquote = GUMBO_TAG_P == c_paragraphFormats[i].tag && !lstrcmpiW(input->bstrVal, c_paragraphFormats[i].label);
			Check(ChangeParagraphFormat(*m_srSelection, c_paragraphFormats[i].tag, NULL,
				unquote ? TritonQuoteRemove : TritonQuoteFormat));
			EndTypingSequence();
			if(output)
			{
				Check(ParagraphFormatValue(*m_srSelection, output));
			}
			goto Cleanup;
		}
	}
	hr = E_INVALIDARG;

Cleanup:
	return hr;
}

HRESULT CTritonDocument::ExecuteClearFormatting ()
{
	HRESULT hr;
	TritonBoundaryRange range;
	m_srSelection->OrderedBoundaries(range.first, range.last);
	EndTypingSequence();
	if(m_srSelection->HasRange())
	{
		Check(ClearDomFormatting(range));
	}
	else
	{
		Check(CheckEditRange(range));
		m_typing.position = m_srSelection->FocusBoundary();
		m_typing.mask = EditClearPending;
		m_typing.values = 0;
	}

Cleanup:
	return hr;
}

HRESULT CTritonDocument::ExecuteEditingCommand (DWORD command, DWORD options, VARIANT* input, VARIANT* output)
{
	HRESULT hr;
	if(IDM_SPELL == command)
	{
		return ExecuteSpellCommand(options, input, output);
	}
	if(IDM_FIND == command || IDM_REPLACE == command)
	{
		return ExecuteFindCommand(command, options, input, output);
	}
	TStackRef<CTritonDocument> self(this);
	CStackBSTR text;
	DWORD flags = EditingCommandFlags(command);
	UINT inlineBit = InlineCommandBit(command);
	CheckIf(!(flags & OLECMDF_SUPPORTED), OLECMDERR_E_NOTSUPPORTED);
	CheckIf(OLECMDEXECOPT_SHOWHELP == options, OLECMDERR_E_NOHELP);
	if(inlineBit && !input && output)
	{
		CheckIf(!m_srSelection, OLECMDERR_E_DISABLED);
		hr = ExecuteInlineCommand(command, NULL, output);
		goto Cleanup;
	}
	if(IDM_GETBLOCKFMTS == command)
	{
		CheckIf(!(flags & OLECMDF_ENABLED), OLECMDERR_E_DISABLED);
		CheckIf(input && VT_EMPTY != input->vt, E_INVALIDARG);
		hr = ParagraphFormatCatalog(output);
		goto Cleanup;
	}
	if(IDM_BLOCKFMT == command && !input && output)
	{
		hr = ParagraphFormatValue(*m_srSelection, output);
		goto Cleanup;
	}
	if((IDM_2D_POSITION == command || IDM_SETDIRTY == command) && !input && output)
	{
		output->vt = VT_BOOL;
		output->boolVal = (IDM_SETDIRTY == command ? m_fDirty : m_fPositioning) ? VARIANT_TRUE : VARIANT_FALSE;
		hr = S_OK;
		goto Cleanup;
	}
	CheckIf(!(flags & OLECMDF_ENABLED) && !(IDM_PASTE == command && input && VT_BSTR == input->vt && m_fDesignMode),
		OLECMDERR_E_DISABLED);
	if(inlineBit)
	{
		Check(ExecuteInlineCommand(command, input, output));
		m_lastKeyboardEdit = 0;
	}
	else if(CssStart != CommandAlignment(command) || IsListCommand(command) || IDM_INDENT == command || IDM_OUTDENT == command)
	{
		Check(ExecuteBlockCommand(command));
	}
	else
	{
		switch(command)
		{
		case IDM_BLOCKFMT:
			Check(ExecuteParagraphFormat(input, output));
			break;
		case IDM_REMOVEFORMAT:
			CheckIf(input && VT_EMPTY != input->vt, E_INVALIDARG);
			Check(ExecuteClearFormatting());
			break;
		case IDM_COPY:
			hr = m_srSelection->CopyText();
			goto Cleanup;
		case IDM_SELECTALL:
			{
				TritonBoundaryRange range;
				m_typing.mask = 0;
				if(!ModalSelectionBounds(range))
				{
					GetEditingRootBounds(m_srSelection->FocusBoundary(), range);
				}
				m_srSelection->RestoreBoundaries(range.first, range.last, true);
			}
			break;
		case IDM_CUT:
			{
				ULONG revision = m_nRevision;
				TritonBoundary anchor = m_srSelection->AnchorBoundary();
				TritonBoundary focus = m_srSelection->FocusBoundary();
				bool controls = m_srSelection->HasControls();
				Check(m_srSelection->CopyText());
				CheckIf(revision != m_nRevision || !(anchor == m_srSelection->AnchorBoundary()) ||
					!(focus == m_srSelection->FocusBoundary()), E_ABORT);
				if(controls)
				{
					CheckIf(!m_srSelection->HasControls(), E_ABORT);
					hr = DeleteSelectedControls();
					goto Cleanup;
				}
				Check(ReplaceSelection(NULL, false));
			}
			break;
		case IDM_DELETE:
			if(m_srSelection->HasControls())
			{
				hr = DeleteSelectedControls();
				goto Cleanup;
			}
			Check(ReplaceSelection(NULL, false));
			break;
		case IDM_PASTE:
			{
				if(input && VT_BSTR == input->vt)
				{
					CheckIf(!SysStringLen(input->bstrVal), E_INVALIDARG);
					Check(ReplaceSelection(input->bstrVal, false));
				}
				else
				{
					TStackRef<IDataObject> clipboard;
					CheckIf(input && VT_EMPTY != input->vt, DISP_E_TYPEMISMATCH);
					Check(OleGetClipboard(&clipboard));
					Check(PasteDataObject(clipboard));
					CheckIfIgnore(S_FALSE == hr, OLECMDERR_E_DISABLED);
				}
			}
			break;
		case IDM_UNDO:
		case IDM_REDO:
			Check(ReplayEdit(IDM_REDO == command));
			break;
		case IDM_HORIZONTALLINE:
			{
				text.Attach(SysAllocStringLen(SLP(L"<hr>")));
				CheckAlloc(text);
				Check(ReplaceSelection(text, true));
			}
			break;
		case IDM_HYPERLINK:
			Check(ExecuteHyperlink(options, input));
			break;
		case IDM_SETDIRTY:
		case IDM_2D_POSITION:
			CheckIf(!input || VT_BOOL != input->vt, E_INVALIDARG);
			if(IDM_SETDIRTY == command)
			{
				SetDirty(input->boolVal != VARIANT_FALSE);
			}
			else
			{
				m_fPositioning = input->boolVal != VARIANT_FALSE;
			}
			hr = S_OK;
			goto Cleanup;
		}
	}
	NotifySelectionChanged();
	hr = S_OK;

Cleanup:
	return hr;
}

static DWORD PrintCommand (const GUID* group, DWORD command)
{
	if(!group)
	{
		return OLECMDID_PRINT == command || OLECMDID_PRINTPREVIEW == command || OLECMDID_PAGESETUP == command ? command : 0;
	}
	if(*group == CGID_MSHTML)
	{
		switch(command)
		{
		case IDM_PRINT:
			return OLECMDID_PRINT;
		case IDM_PRINTPREVIEW:
			return OLECMDID_PRINTPREVIEW;
		case IDM_PAGESETUP:
			return OLECMDID_PAGESETUP;
		}
	}
	return 0;
}

HRESULT CTritonDocument::ExecuteDialogAuthoring (DWORD command, VARIANT* input, VARIANT* output)
{
	HRESULT hr;
	TStackRef<CTritonDocument> self(this);
	TStackRef<IHTMLElement> element;
	CStackBSTR authored;
	VARIANT values[3] = {0};
	LONG lower;
	LONG upper;
	sysint index = -1;
	CheckIf(command < TritonDialogInsert || command > TritonDialogExport, OLECMDERR_E_NOTSUPPORTED);
	if(TritonDialogExport == command)
	{
		CheckIf(!output, E_POINTER);
		CheckIf(!m_pControl || !m_srTextContent || !IsDesignMode(), OLECMDERR_E_DISABLED);
		CTritonTextContent& content = *m_srTextContent;
		const sysint body = content.GetBodyIndex();
		const TritonBoundary first = content.ElementBoundary(body, ELEM_ADJ_AfterBegin);
		const TritonBoundary last = content.ElementBoundary(body, ELEM_ADJ_BeforeEnd);
		Check(GetTritonRangeMarkup(content, first, last, &output->bstrVal, true));
		output->vt = VT_BSTR;
		goto Cleanup;
	}
	CheckIf(!IsDesignMode() || !m_srSelection || FAILED(CheckDomEdit()), OLECMDERR_E_DISABLED);
	CheckIf(!input, E_INVALIDARG);
	if(TritonDialogInsert == command)
	{
		CheckIf(VT_BSTR != input->vt || !SysStringLen(input->bstrVal), E_INVALIDARG);
		TritonBoundaryRange range;
		TritonBoundaryRange inserted;
		range.first = range.last = m_srSelection->FocusBoundary();
		const UINT offset = m_srTextContent->TextAtBoundary(range.first);
		m_lastKeyboardEdit = 0;
		Check(ReplaceBoundaryRange(range, offset, offset, input->bstrVal, true, inserted));
		m_srSelection->SetCaretBoundary(inserted.last, m_srTextContent->TextAtBoundary(inserted.last), true, false);
		goto Cleanup;
	}

	CheckIf((VT_ARRAY | VT_VARIANT) != input->vt || !input->parray || 1 != SafeArrayGetDim(input->parray), E_INVALIDARG);
	Check(SafeArrayGetLBound(input->parray, 1, &lower));
	Check(SafeArrayGetUBound(input->parray, 1, &upper));
	CheckIf(lower || upper != (TritonDialogEdit == command ? 2 : 1), E_INVALIDARG);
	for(LONG i = 0; i <= upper; i++)
	{
		Check(SafeArrayGetElement(input->parray, &i, &values[i]));
	}
	CheckIf(VT_DISPATCH != values[0].vt || !values[0].pdispVal || VT_BSTR != values[1].vt ||
		(TritonDialogEdit == command && VT_BSTR != values[2].vt), E_INVALIDARG);
	Check(values[0].pdispVal->QueryInterface(&element));
	Check(GetTritonMarkupElement(m_srTextContent, element, index));
	CheckIf(index < 0 || !IsTritonDialog(m_srTextContent->GetElement(index).node), HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH));
	{
		TritonBoundaryRange range;
		range.first = m_srTextContent->ElementBoundary(index, ELEM_ADJ_BeforeBegin);
		range.last = m_srTextContent->ElementBoundary(index, ELEM_ADJ_AfterEnd);
		Check(CheckEditRange(range));
	}
	// A live disclosure inside the template must never become a draft edit.
	Check(m_srTextContent->GetElementMarkup(index, &authored));
	CheckIf(SysStringLen(authored) != SysStringLen(values[1].bstrVal) ||
		0 != memcmp(static_cast<BSTR>(authored), values[1].bstrVal, SysStringLen(authored) * sizeof(WCHAR)),
		HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH));
	m_lastKeyboardEdit = 0;
	hr = TritonDialogEdit == command ? element->put_innerHTML(values[2].bstrVal) : element->put_outerHTML(NULL);

Cleanup:
	for(UINT i = 0; i < ARRAYSIZE(values); i++)
	{
		VariantClear(&values[i]);
	}
	return hr;
}

IFACEMETHODIMP CTritonDocument::QueryStatus (const GUID* group, ULONG count, OLECMD* commands, OLECMDTEXT* text)
{
	HRESULT hr = S_OK;
	if(text)
	{
		text->cwActual = 0;
		if(text->cwBuf)
		{
			text->rgwz[0] = L'\0';
		}
	}
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(!commands && count, E_POINTER);
	if(group && *group == CGID_TritonDialogAuthoring)
	{
		const bool enabled = IsDesignMode() && m_srSelection && SUCCEEDED(CheckDomEdit());
		for(ULONG i = 0; i < count; i++)
		{
			DWORD command = commands[i].cmdID;
			commands[i].cmdf = command >= TritonDialogInsert && command <= TritonDialogExport ?
				OLECMDF_SUPPORTED | (enabled ? OLECMDF_ENABLED : 0) : 0;
		}
		goto Cleanup;
	}
	CheckIf(group && *group != CGID_MSHTML, OLECMDERR_E_UNKNOWNGROUP);
	const sysint field = m_pControl ? FocusedTextField() : -1;
	for(ULONG i = 0; i < count; i++)
	{
		DWORD print = PrintCommand(group, commands[i].cmdID);
		DWORD command = MapTritonEditingCommand(group, commands[i].cmdID);
		DWORD fieldFlags = field >= 0 ? m_pControl->FormTextCommandFlags(field, command) : 0;
		commands[i].cmdf = print ? OLECMDF_SUPPORTED | (m_srTextContent ? OLECMDF_ENABLED : 0) :
			fieldFlags ? fieldFlags : EditingCommandFlags(command);
	}
	if(text && text->cwBuf && 1 == count && OLECMDTEXTF_NAME == text->cmdtextf)
	{
		PCWSTR label = EditingCommandName(MapTritonEditingCommand(group, commands[0].cmdID));
		if(label)
		{
			ULONG length = min(static_cast<ULONG>(lstrlenW(label)), text->cwBuf - 1);
			CopyMemory(text->rgwz, label, length * sizeof(WCHAR));
			text->rgwz[length] = L'\0';
			text->cwActual = length + 1;
		}
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::Exec (const GUID* group, DWORD command, DWORD options, VARIANT* input, VARIANT* output)
{
	HRESULT hr;
	if(output)
	{
		VariantInit(output);
	}
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(options > OLECMDEXECOPT_SHOWHELP, E_INVALIDARG);
	if(group && *group == CGID_TritonDialogAuthoring)
	{
		hr = OLECMDEXECOPT_SHOWHELP == options ? OLECMDERR_E_NOHELP : ExecuteDialogAuthoring(command, input, output);
		goto Cleanup;
	}
	CheckIf(group && *group != CGID_MSHTML, OLECMDERR_E_UNKNOWNGROUP);
	const sysint field = m_pControl ? FocusedTextField() : -1;
	DWORD print = PrintCommand(group, command);
	DWORD edit = MapTritonEditingCommand(group, command);
	if(field >= 0 && m_pControl->FormTextCommandFlags(field, edit))
	{
		hr = m_pControl->RunFormTextCommand(field, edit);
	}
	else
	{
		hr = print ? ExecutePrintCommand(print, options, input, output) : ExecuteEditingCommand(edit, options, input, output);
	}

Cleanup:
	return hr;
}

HRESULT CTritonDocument::QueryNamedCommand (BSTR name, DWORD flag, VARIANT_BOOL* result)
{
	HRESULT hr;
	OLECMD command = {TritonNamedEditingCommand(name), 0};
	CheckIf(!result, E_POINTER);
	*result = VARIANT_FALSE;
	Check(QueryStatus(&CGID_MSHTML, 1, &command, NULL));
	*result = (command.cmdf & flag) ? VARIANT_TRUE : VARIANT_FALSE;

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::queryCommandSupported (BSTR name, VARIANT_BOOL* result)
{
	return QueryNamedCommand(name, OLECMDF_SUPPORTED, result);
}

IFACEMETHODIMP CTritonDocument::queryCommandEnabled (BSTR name, VARIANT_BOOL* result)
{
	return QueryNamedCommand(name, OLECMDF_ENABLED, result);
}

IFACEMETHODIMP CTritonDocument::queryCommandState (BSTR name, VARIANT_BOOL* result)
{
	return QueryNamedCommand(name, OLECMDF_LATCHED, result);
}

IFACEMETHODIMP CTritonDocument::queryCommandIndeterm (BSTR name, VARIANT_BOOL* result)
{
	return QueryNamedCommand(name, OLECMDF_NINCHED, result);
}

IFACEMETHODIMP CTritonDocument::queryCommandValue (BSTR name, VARIANT* result)
{
	return EditingCommandValue(TritonNamedEditingCommand(name), result);
}

HRESULT CTritonDocument::EditingCommandValue (DWORD command, VARIANT* result, const CTritonSelection* scope)
{
	HRESULT hr;
	CheckIf(!result, E_POINTER);
	VariantInit(result);
	CheckIf(m_dwThread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	if(scope && InlineCommandBit(command))
	{
		TritonTypingStyle format;
		UINT mixed;
		ReadInlineStyle(*scope, format, &mixed);
		if(TypingStyleActive() && !scope->HasRange() && scope->FocusBoundary() == m_srSelection->FocusBoundary())
		{
			OverlayInlineStyle(format, m_typing);
		}
		hr = InlineValue(InlineCommandBit(command), format, mixed, result);
	}
	else if(IDM_BLOCKFMT == command && scope)
	{
		hr = ParagraphFormatValue(*scope, result);
	}
	else if(InlineCommandBit(command) || IDM_2D_POSITION == command || IDM_SETDIRTY == command ||
		IDM_BLOCKFMT == command || IDM_GETBLOCKFMTS == command)
	{
		hr = Exec(&CGID_MSHTML, command, OLECMDEXECOPT_DONTPROMPTUSER, NULL, result);
	}
	else
	{
		hr = command ? S_OK : OLECMDERR_E_NOTSUPPORTED;
	}

Cleanup:
	return hr;
}

IFACEMETHODIMP CTritonDocument::queryCommandText (BSTR name, BSTR* result)
{
	return TritonEditingCommandText(name, result);
}

IFACEMETHODIMP CTritonDocument::execCommandShowHelp (BSTR, VARIANT_BOOL* result)
{
	if(!result)
	{
		return E_POINTER;
	}
	*result = VARIANT_FALSE;
	return S_OK;
}

IFACEMETHODIMP CTritonDocument::execCommand (BSTR name, VARIANT_BOOL prompt, VARIANT argument, VARIANT_BOOL* result)
{
	HRESULT hr;
	CheckIf(!result, E_POINTER);
	*result = VARIANT_FALSE;
	hr = Exec(&CGID_MSHTML, TritonNamedEditingCommand(name), prompt ? OLECMDEXECOPT_PROMPTUSER : OLECMDEXECOPT_DONTPROMPTUSER,
		VT_EMPTY == argument.vt || VT_NULL == argument.vt ? NULL : &argument, NULL);
	hr = TritonEditingCommandResult(hr, result);

Cleanup:
	return hr;
}
