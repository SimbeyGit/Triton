#include <windows.h>
#include <oleauto.h>
#include <mshtmdid.h>
#include "Library\Core\CoreDefs.h"
#include "TritonHtmlDom.h"
#include "TritonCss.h"
#include "TritonAutomation.h"

#ifndef DISPID_A_BOXSIZING
#define DISPID_A_BOXSIZING (DISPID_A_FIRST + 226)
#endif

static const struct
{
	PCWSTR name;
	PCWSTR cssName;
	DISPID dispid;
	TritonCssProperty property;
} c_properties[] =
{
	{L"display", L"display", DISPID_IHTMLCURRENTSTYLE_DISPLAY, CssDisplayProperty},
	{L"color", L"color", DISPID_IHTMLCURRENTSTYLE_COLOR, CssColorProperty},
	{L"backgroundColor", L"background-color", DISPID_IHTMLCURRENTSTYLE_BACKGROUNDCOLOR, CssBackgroundProperty},
	{L"fontSize", L"font-size", DISPID_IHTMLCURRENTSTYLE_FONTSIZE, CssFontSizeProperty},
	{L"fontFamily", L"font-family", DISPID_IHTMLCURRENTSTYLE_FONTFAMILY, CssFontFamilyProperty},
	{L"fontWeight", L"font-weight", DISPID_IHTMLCURRENTSTYLE_FONTWEIGHT, CssFontWeightProperty},
	{L"fontStyle", L"font-style", DISPID_IHTMLCURRENTSTYLE_FONTSTYLE, CssFontStyleProperty},
	{L"textDecoration", L"text-decoration", DISPID_IHTMLCURRENTSTYLE_TEXTDECORATION, CssDecorationProperty},
	{L"whiteSpace", L"white-space", DISPID_A_WHITESPACE, CssWhiteSpaceProperty},
	{L"textAlign", L"text-align", DISPID_IHTMLCURRENTSTYLE_TEXTALIGN, CssAlignmentProperty},
	{L"lineHeight", L"line-height", DISPID_IHTMLCURRENTSTYLE_LINEHEIGHT, CssLineHeightProperty},
	{L"direction", L"direction", DISPID_IHTMLCURRENTSTYLE_DIRECTION, CssDirectionProperty},
	{L"cursor", L"cursor", DISPID_IHTMLCURRENTSTYLE_CURSOR, CssCursorProperty},
	{L"width", L"width", DISPID_IHTMLCURRENTSTYLE_WIDTH, CssWidthProperty},
	{L"height", L"height", DISPID_IHTMLCURRENTSTYLE_HEIGHT, CssHeightProperty},
	{L"boxSizing", L"box-sizing", DISPID_A_BOXSIZING, CssBoxSizingProperty},
	{L"overflow", L"overflow", DISPID_IHTMLCURRENTSTYLE_OVERFLOW, CssOverflowProperty},
	{L"listStyleType", L"list-style-type", DISPID_IHTMLCURRENTSTYLE_LISTSTYLETYPE, CssListProperty},
	{L"marginTop", L"margin-top", DISPID_IHTMLCURRENTSTYLE_MARGINTOP, CssMarginTop},
	{L"paddingTop", L"padding-top", DISPID_IHTMLCURRENTSTYLE_PADDINGTOP, CssPaddingTop},
	{L"borderTopWidth", L"border-top-width", DISPID_IHTMLCURRENTSTYLE_BORDERTOPWIDTH, CssBorderTopWidth},
	{L"borderTopColor", L"border-top-color", DISPID_IHTMLCURRENTSTYLE_BORDERTOPCOLOR, CssBorderTopColor},
	{L"borderTopStyle", L"border-top-style", DISPID_IHTMLCURRENTSTYLE_BORDERTOPSTYLE, CssBorderTopStyle},
	{L"marginRight", L"margin-right", DISPID_IHTMLCURRENTSTYLE_MARGINRIGHT, CssMarginRight},
	{L"paddingRight", L"padding-right", DISPID_IHTMLCURRENTSTYLE_PADDINGRIGHT, CssPaddingRight},
	{L"borderRightWidth", L"border-right-width", DISPID_IHTMLCURRENTSTYLE_BORDERRIGHTWIDTH, CssBorderRightWidth},
	{L"borderRightColor", L"border-right-color", DISPID_IHTMLCURRENTSTYLE_BORDERRIGHTCOLOR, CssBorderRightColor},
	{L"borderRightStyle", L"border-right-style", DISPID_IHTMLCURRENTSTYLE_BORDERRIGHTSTYLE, CssBorderRightStyle},
	{L"marginBottom", L"margin-bottom", DISPID_IHTMLCURRENTSTYLE_MARGINBOTTOM, CssMarginBottom},
	{L"paddingBottom", L"padding-bottom", DISPID_IHTMLCURRENTSTYLE_PADDINGBOTTOM, CssPaddingBottom},
	{L"borderBottomWidth", L"border-bottom-width", DISPID_IHTMLCURRENTSTYLE_BORDERBOTTOMWIDTH, CssBorderBottomWidth},
	{L"borderBottomColor", L"border-bottom-color", DISPID_IHTMLCURRENTSTYLE_BORDERBOTTOMCOLOR, CssBorderBottomColor},
	{L"borderBottomStyle", L"border-bottom-style", DISPID_IHTMLCURRENTSTYLE_BORDERBOTTOMSTYLE, CssBorderBottomStyle},
	{L"marginLeft", L"margin-left", DISPID_IHTMLCURRENTSTYLE_MARGINLEFT, CssMarginLeft},
	{L"paddingLeft", L"padding-left", DISPID_IHTMLCURRENTSTYLE_PADDINGLEFT, CssPaddingLeft},
	{L"borderLeftWidth", L"border-left-width", DISPID_IHTMLCURRENTSTYLE_BORDERLEFTWIDTH, CssBorderLeftWidth},
	{L"borderLeftColor", L"border-left-color", DISPID_IHTMLCURRENTSTYLE_BORDERLEFTCOLOR, CssBorderLeftColor},
	{L"borderLeftStyle", L"border-left-style", DISPID_IHTMLCURRENTSTYLE_BORDERLEFTSTYLE, CssBorderLeftStyle},
	{L"borderCollapse", L"border-collapse", DISPID_IHTMLCURRENTSTYLE_BORDERCOLLAPSE, CssBorderCollapseProperty}
};

static PCWSTR OverflowName (TritonCssOverflow mode)
{
	static const PCWSTR names[] = {L"visible", L"hidden", L"auto", L"scroll"};
	return names[mode];
}

static INT FindStyleName (PCWSTR name)
{
	for(UINT i = 0; i < ARRAYSIZE(c_properties); i++)
	{
		if(0 == lstrcmpiW(name, c_properties[i].name) || 0 == lstrcmpiW(name, c_properties[i].cssName))
		{
			return i;
		}
	}
	return -1;
}

static PCWSTR FormatLength (WCHAR (&wz)[64], TritonCssLength value, PCWSTR pcwzDefault)
{
	if(CssAuto == value.unit || CssMath == value.unit)
	{
		return pcwzDefault;
	}
	if(value.unit >= CssMinContentSize)
	{
		static const PCWSTR intrinsic[] = {L"min-content", L"max-content", L"fit-content"};
		return intrinsic[value.unit - CssMinContentSize];
	}
	PCWSTR suffix = CssPixels == value.unit ? L"px" : (CssPercent == value.unit ? L"%" : L"");
	double absolute = min(999999999.0, value.value < 0.0f ? -static_cast<double>(value.value) : value.value);
	ULONG whole = static_cast<ULONG>(absolute);
	ULONG fraction = static_cast<ULONG>((absolute - whole) * 1000.0 + 0.5);
	if(fraction >= 1000)
	{
		whole++;
		fraction = 0;
	}
	PWSTR p = wz + wsprintfW(wz, L"%ls%lu", value.value < 0.0f ? L"-" : L"", whole);
	if(fraction)
	{
		p += wsprintfW(p, L".%03lu", fraction);
		while(L'0' == p[-1])
		{
			p--;
		}
	}
	lstrcpyW(p, suffix);
	return wz;
}

static PCWSTR FormatColor (WCHAR (&wz)[64], DWORD color)
{
	UINT alpha = color & 0xff;
	if(!alpha)
	{
		return L"transparent";
	}
	if(255 == alpha)
	{
		wsprintfW(wz, L"#%06lx", color >> 8);
	}
	else
	{
		wsprintfW(wz, L"#%08lx", color);
	}
	return wz;
}

class CTritonCurrentStyle : public CBaseUnknown, public CTritonCurrentStyleBase
{
private:
	const TritonComputedStyle m_style;
	CTritonCurrentStyle& operator= (const CTritonCurrentStyle&);

	HRESULT ReadString (TritonCssProperty property, BSTR* pbstr)
	{
		return FormatProperty(m_style, property, pbstr);
	}

public:
	static HRESULT FormatProperty (const TritonComputedStyle& style, TritonCssProperty property, BSTR* pbstr)
	{
		HRESULT hr = S_OK;
		static const PCWSTR displays[] = {L"inline", L"block", L"none", L"list-item", L"table", L"inline-table", L"table-row-group",
			L"table-header-group", L"table-footer-group", L"table-row", L"table-cell", L"table-column-group",
			L"table-column", L"table-caption", L"inline-block", L"flex", L"inline-flex", L"grid", L"inline-grid"};
		static const PCWSTR borders[] = {L"none", L"inset", L"groove", L"outset", L"ridge", L"dotted", L"dashed",
			L"solid", L"double", L"hidden"};
		static const PCWSTR spaces[] = {L"normal", L"nowrap", L"pre", L"pre-wrap", L"pre-line"};
		static const PCWSTR alignments[] = {L"start", L"left", L"right", L"center", L"justify"};
		static const PCWSTR lists[] = {L"disc", L"decimal", L"none"};
		static const PCWSTR cursors[] = {L"auto", L"default", L"pointer", L"text", L"crosshair", L"move",
			L"wait", L"progress", L"help", L"not-allowed"};
		WCHAR wz[64];
		PCWSTR text = wz;
		CheckIf(!pbstr, E_POINTER);
		switch(property)
		{
		case CssDisplayProperty:
			text = displays[style.display];
			break;
		case CssBorderCollapseProperty:
			text = style.collapseBorders ? L"collapse" : L"separate";
			break;
		case CssColorProperty:
			text = FormatColor(wz, style.color);
			break;
		case CssBackgroundProperty:
			text = FormatColor(wz, style.background);
			break;
		case CssFontSizeProperty:
			{
				TritonCssLength length = {style.fontSize, CssPixels};
				text = FormatLength(wz, length, L"medium");
			}
			break;
		case CssFontFamilyProperty:
			text = style.fontFamily;
			break;
		case CssFontWeightProperty:
			wsprintfW(wz, L"%u", style.fontWeight);
			break;
		case CssFontStyleProperty:
			text = style.italic ? L"italic" : L"normal";
			break;
		case CssDecorationProperty:
			text = style.underline ? (style.strike ? L"underline line-through" : L"underline") :
				(style.strike ? L"line-through" : L"none");
			break;
		case CssWhiteSpaceProperty:
			text = spaces[style.whiteSpace];
			break;
		case CssAlignmentProperty:
			text = alignments[style.textAlign];
			break;
		case CssLineHeightProperty:
			text = FormatLength(wz, style.lineHeight, L"normal");
			break;
		case CssDirectionProperty:
			text = style.rtl ? L"rtl" : L"ltr";
			break;
		case CssCursorProperty:
			text = cursors[style.cursor];
			break;
		case CssWidthProperty:
			text = FormatLength(wz, style.width, L"auto");
			break;
		case CssHeightProperty:
			text = FormatLength(wz, style.height, L"auto");
			break;
		case CssBoxSizingProperty:
			text = style.borderBox ? L"border-box" : L"content-box";
			break;
		case CssOverflowProperty:
			if(style.overflowX == style.overflowY)
			{
				text = OverflowName(style.overflowX);
			}
			else
			{
				wsprintfW(wz, L"%ls %ls", OverflowName(style.overflowX), OverflowName(style.overflowY));
			}
			break;
		case CssListProperty:
			text = lists[style.listStyle];
			break;
		default:
			if(property <= CssMarginLeft)
			{
				text = FormatLength(wz, style.margin[property - CssMarginTop], L"auto");
			}
			else if(property <= CssPaddingLeft)
			{
				text = FormatLength(wz, style.padding[property - CssPaddingTop], L"0px");
			}
			else if(property <= CssBorderLeftWidth)
			{
				UINT side = property - CssBorderTopWidth;
				TritonCssLength length = {CssUsedBorderWidth(style, side), CssPixels};
				text = FormatLength(wz, length, L"0px");
			}
			else if(property <= CssBorderLeftColor)
			{
				text = FormatColor(wz, style.borderColor[property - CssBorderTopColor]);
			}
			else
			{
				text = borders[style.borderStyle[property - CssBorderTopStyle]];
			}
			break;
		}
		*pbstr = SysAllocString(text);
		CheckAlloc(*pbstr);

	Cleanup:
		return hr;
	}

private:
	HRESULT ReadValue (TritonCssProperty property, VARIANT* pValue)
	{
		HRESULT hr;
		CheckIf(!pValue, E_POINTER);
		VariantInit(pValue);
		Check(ReadString(property, &pValue->bstrVal));
		pValue->vt = VT_BSTR;

	Cleanup:
		return hr;
	}

public:
	CTritonCurrentStyle (const TritonComputedStyle& style) : m_style(style)
	{
	}

	IMP_BASE_UNKNOWN

	BEGIN_UNK_MAP
		UNK_INTERFACE_PATH(IDispatch, CTritonCurrentStyleBase)
		UNK_INTERFACE_PATH(IHTMLCurrentStyle, CTritonCurrentStyleBase)
		*ppvObj = NULL;
	END_UNK_MAP

#define STYLE_GETTER(name, type, read, property) \
	IFACEMETHODIMP get_##name (type* pValue) \
	{ \
		return read(property, pValue); \
	}

	STYLE_GETTER(display, BSTR, ReadString, CssDisplayProperty)
	STYLE_GETTER(borderCollapse, BSTR, ReadString, CssBorderCollapseProperty)
	STYLE_GETTER(color, VARIANT, ReadValue, CssColorProperty)
	STYLE_GETTER(backgroundColor, VARIANT, ReadValue, CssBackgroundProperty)
	STYLE_GETTER(fontSize, VARIANT, ReadValue, CssFontSizeProperty)
	STYLE_GETTER(fontFamily, BSTR, ReadString, CssFontFamilyProperty)
	STYLE_GETTER(fontWeight, VARIANT, ReadValue, CssFontWeightProperty)
	STYLE_GETTER(fontStyle, BSTR, ReadString, CssFontStyleProperty)
	STYLE_GETTER(textDecoration, BSTR, ReadString, CssDecorationProperty)
	STYLE_GETTER(textAlign, BSTR, ReadString, CssAlignmentProperty)
	STYLE_GETTER(lineHeight, VARIANT, ReadValue, CssLineHeightProperty)
	STYLE_GETTER(direction, BSTR, ReadString, CssDirectionProperty)
	STYLE_GETTER(cursor, BSTR, ReadString, CssCursorProperty)
	STYLE_GETTER(width, VARIANT, ReadValue, CssWidthProperty)
	STYLE_GETTER(height, VARIANT, ReadValue, CssHeightProperty)
	STYLE_GETTER(overflow, BSTR, ReadString, CssOverflowProperty)
	STYLE_GETTER(listStyleType, BSTR, ReadString, CssListProperty)
	STYLE_GETTER(marginTop, VARIANT, ReadValue, CssMarginTop)
	STYLE_GETTER(paddingTop, VARIANT, ReadValue, CssPaddingTop)
	STYLE_GETTER(borderTopWidth, VARIANT, ReadValue, CssBorderTopWidth)
	STYLE_GETTER(borderTopColor, VARIANT, ReadValue, CssBorderTopColor)
	STYLE_GETTER(borderTopStyle, BSTR, ReadString, CssBorderTopStyle)
	STYLE_GETTER(marginRight, VARIANT, ReadValue, CssMarginRight)
	STYLE_GETTER(paddingRight, VARIANT, ReadValue, CssPaddingRight)
	STYLE_GETTER(borderRightWidth, VARIANT, ReadValue, CssBorderRightWidth)
	STYLE_GETTER(borderRightColor, VARIANT, ReadValue, CssBorderRightColor)
	STYLE_GETTER(borderRightStyle, BSTR, ReadString, CssBorderRightStyle)
	STYLE_GETTER(marginBottom, VARIANT, ReadValue, CssMarginBottom)
	STYLE_GETTER(paddingBottom, VARIANT, ReadValue, CssPaddingBottom)
	STYLE_GETTER(borderBottomWidth, VARIANT, ReadValue, CssBorderBottomWidth)
	STYLE_GETTER(borderBottomColor, VARIANT, ReadValue, CssBorderBottomColor)
	STYLE_GETTER(borderBottomStyle, BSTR, ReadString, CssBorderBottomStyle)
	STYLE_GETTER(marginLeft, VARIANT, ReadValue, CssMarginLeft)
	STYLE_GETTER(paddingLeft, VARIANT, ReadValue, CssPaddingLeft)
	STYLE_GETTER(borderLeftWidth, VARIANT, ReadValue, CssBorderLeftWidth)
	STYLE_GETTER(borderLeftColor, VARIANT, ReadValue, CssBorderLeftColor)
	STYLE_GETTER(borderLeftStyle, BSTR, ReadString, CssBorderLeftStyle)

#undef STYLE_GETTER

	IFACEMETHODIMP getAttribute (BSTR name, LONG, VARIANT* pValue)
	{
		HRESULT hr;
		CheckIf(!name || !pValue, E_POINTER);
		VariantInit(pValue);
		INT i = FindStyleName(name);
		hr = i < 0 ? S_OK : ReadValue(c_properties[i].property, pValue);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP GetTypeInfoCount (UINT* pCount)
	{
		return TritonTypeInfoCount(pCount);
	}

	IFACEMETHODIMP GetTypeInfo (UINT index, LCID, ITypeInfo** ppInfo)
	{
		return TritonTypeInfo(__uuidof(IHTMLCurrentStyle), index, ppInfo);
	}

	IFACEMETHODIMP GetIDsOfNames (REFIID iid, LPOLESTR* pNames, UINT count, LCID, DISPID* pIds)
	{
		HRESULT hr;
		CheckIf(IID_NULL != iid, DISP_E_UNKNOWNINTERFACE);
		CheckIf(!pNames || !pIds, E_POINTER);
		if(1 != count)
		{
			hr = TritonDispatchNames(__uuidof(IHTMLCurrentStyle), iid, pNames, count, pIds);
			goto Cleanup;
		}
		*pIds = DISPID_UNKNOWN;
		INT i = FindStyleName(pNames[0]);
		if(i >= 0)
		{
			*pIds = c_properties[i].dispid;
			hr = S_OK;
		}
		else
		{
			hr = TritonDispatchNames(__uuidof(IHTMLCurrentStyle), iid, pNames, count, pIds);
		}

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP Invoke (DISPID id, REFIID iid, LCID, WORD flags, DISPPARAMS* pArgs, VARIANT* pResult,
		EXCEPINFO* exception, UINT* argumentError)
	{
		HRESULT hr = DISP_E_MEMBERNOTFOUND;
		CheckIf(IID_NULL != iid, DISP_E_UNKNOWNINTERFACE);
		if(DISPID_IHTMLCURRENTSTYLE_GETATTRIBUTE == id)
		{
			hr = TritonDispatchInvoke(static_cast<IHTMLCurrentStyle*>(this), id, iid, flags, pArgs, pResult, exception, argumentError);
			goto Cleanup;
		}
		CheckIf(!pArgs || !pResult, E_POINTER);
		VariantInit(pResult);
		CheckIf(!(DISPATCH_PROPERTYGET & flags), DISP_E_MEMBERNOTFOUND);
		CheckIf(pArgs->cArgs, DISP_E_BADPARAMCOUNT);
		for(UINT i = 0; i < ARRAYSIZE(c_properties); i++)
		{
			if(c_properties[i].dispid == id)
			{
				hr = ReadValue(c_properties[i].property, pResult);
				break;
			}
		}

	Cleanup:
		return hr;
	}
};

UINT TritonComputedProperties (int index, PCWSTR* name)
{
	static const PCWSTR extra[] = {L"position", L"top", L"right", L"bottom", L"left", L"z-index",
		L"visibility", L"opacity", L"min-width", L"max-width", L"min-height", L"max-height", L"border-radius", L"pointer-events",
		L"overflow-x", L"overflow-y", L"row-gap", L"column-gap", L"order", L"flex-grow", L"flex-shrink", L"flex-basis",
		L"grid-template-columns", L"grid-template-rows"};
	const UINT count = ARRAYSIZE(c_properties) + ARRAYSIZE(extra);
	*name = L"";
	if(index >= 0 && static_cast<UINT>(index) < count)
	{
		*name = static_cast<UINT>(index) < ARRAYSIZE(c_properties) ? c_properties[index].cssName :
			extra[index - ARRAYSIZE(c_properties)];
	}
	return count;
}

HRESULT ReadTritonComputedStyle (const TritonComputedStyle& style, PCWSTR name, BSTR* text)
{
	HRESULT hr = S_OK;
	static const PCWSTR positions[] = {L"static", L"relative", L"absolute", L"fixed"};
	static const PCWSTR edges[] = {L"top", L"right", L"bottom", L"left"};
	WCHAR buffer[64];
	PCWSTR value = NULL;
	int index = FindStyleName(name);
	if(index >= 0)
	{
		TritonCssProperty property = c_properties[index].property;
		if(property == CssColorProperty || property == CssBackgroundProperty ||
			(property >= CssBorderTopColor && property <= CssBorderLeftColor))
		{
			DWORD color = property == CssColorProperty ? style.color : property == CssBackgroundProperty ?
				style.background : style.borderColor[property - CssBorderTopColor];
			UINT alpha = color & 255;
			if(alpha == 255)
			{
				wsprintfW(buffer, L"rgb(%u, %u, %u)", color >> 24, (color >> 16) & 255, (color >> 8) & 255);
			}
			else
			{
				WCHAR fraction[64];
				TritonCssLength opacity = {alpha / 255.0f, CssNumber};
				wsprintfW(buffer, L"rgba(%u, %u, %u, %ls)", color >> 24, (color >> 16) & 255, (color >> 8) & 255,
					FormatLength(fraction, opacity, L"0"));
			}
			value = buffer;
		}
		else
		{
			hr = CTritonCurrentStyle::FormatProperty(style, property, text);
			goto Cleanup;
		}
	}
	else if(!lstrcmpW(name, L"row-gap") || !lstrcmpW(name, L"column-gap"))
		value = FormatLength(buffer, style.gap[name[0] == L'r' ? 0 : 1], L"normal");
	else if(!lstrcmpW(name, L"order"))
	{
		wsprintfW(buffer, L"%d", style.order);
		value = buffer;
	}
	else if(!lstrcmpW(name, L"flex-grow") || !lstrcmpW(name, L"flex-shrink"))
	{
		TritonCssLength number = {name[5] == L'g' ? style.flexGrow : style.flexShrink, CssNumber};
		value = FormatLength(buffer, number, L"0");
	}
	else if(!lstrcmpW(name, L"flex-basis"))
		value = FormatLength(buffer, style.flexBasis, L"auto");
	else if(!lstrcmpW(name, L"position"))
	{
		value = positions[style.position];
	}
	else if(!lstrcmpW(name, L"visibility"))
	{
		value = style.fVisibilityHidden ? L"hidden" : L"visible";
	}
	else if(!lstrcmpW(name, L"overflow-x") || !lstrcmpW(name, L"overflow-y"))
	{
		value = OverflowName(name[9] == L'x' ? style.overflowX : style.overflowY);
	}
	else if(!lstrcmpW(name, L"pointer-events"))
	{
		value = style.fPointerEventsNone ? L"none" : L"auto";
	}
	else if(!lstrcmpW(name, L"opacity"))
	{
		TritonCssLength opacity = {style.opacity, CssNumber};
		value = FormatLength(buffer, opacity, L"1");
	}
	else if(!lstrcmpW(name, L"z-index"))
	{
		wsprintfW(buffer, L"%d", style.zIndex);
		value = style.fExplicitZIndex ? buffer : L"auto";
	}
	else
	{
		const PCWSTR names[] = {L"min-width", L"max-width", L"min-height", L"max-height", L"border-radius"};
		const TritonCssLength* sizes[] = {&style.minWidth, &style.maxWidth, &style.minHeight, &style.maxHeight, &style.borderRadius};
		for(UINT i = 0; i < ARRAYSIZE(names); ++i)
		{
			if(!lstrcmpW(name, names[i]))
			{
				value = FormatLength(buffer, *sizes[i], i % 2 ? L"none" : L"0px");
			}
		}
		for(UINT i = 0; i < ARRAYSIZE(edges); ++i)
		{
			if(!lstrcmpW(name, edges[i]))
			{
				value = FormatLength(buffer, style.inset[i], L"auto");
			}
		}
	}
	*text = SysAllocString(value ? value : L"");
	CheckAlloc(*text);

Cleanup:
	return hr;
}

HRESULT CreateTritonCurrentStyle (const TritonComputedStyle& style, IHTMLCurrentStyle** ppStyle)
{
	if(!ppStyle)
	{
		return E_POINTER;
	}
	*ppStyle = __new CTritonCurrentStyle(style);
	return *ppStyle ? S_OK : E_OUTOFMEMORY;
}
