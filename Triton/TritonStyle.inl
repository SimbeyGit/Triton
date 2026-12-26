// A retained style follows its element binding across live projections.
// The element has only a weak back pointer. No CSS or layout pointers escape.
class CTritonStyle : public CBaseUnknown, public IHTMLStyle
{
private:
	TStackRef<CTritonHtmlElement> m_element;

	static PCSTR Property (BSTR name, LONG flags)
	{
		static const struct PropertyName
		{
			PCWSTR member;
			PCWSTR css;
			PCSTR key;
		} properties[] =
		{
			{L"color", L"color", "color"},
			{L"backgroundColor", L"background-color", "background-color"},
			{L"width", L"width", "width"},
			{L"height", L"height", "height"},
			{L"display", L"display", "display"},
			{L"visibility", L"visibility", "visibility"}
		};
		for(UINT i = 0; i < SysStringLen(name); ++i)
		{
			if(!name[i])
			{
				return NULL;
			}
		}
		if(name)
		{
			for(UINT i = 0; i < ARRAYSIZE(properties); ++i)
			{
				const PropertyName& p = properties[i];
				if((flags & 1) ? (!lstrcmpW(p.member, name) || !lstrcmpW(p.css, name)) :
					(!lstrcmpiW(p.member, name) || !lstrcmpiW(p.css, name)))
				{
					return p.key;
				}
			}
		}
		return NULL;
	}

	HRESULT Access (TritonInlineOperation op, PCSTR key, BSTR value, BSTR* result)
	{
		HRESULT hr;
		CTritonDomArena* arena = m_element->Arena();
		CStackBSTR changed;
		CStackBSTR attr(SLP(L"style"));
		CheckIf(!key, E_INVALIDARG);
		CheckIf(!arena->owner || arena->owner->thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
		GumboNode* node = m_element->Node();
		const GumboAttribute* style = gumbo_get_attribute(&node->v.element.attributes, "style");
		PCSTR source = style ? style->value : "";
		if(InlineRead == op)
		{
			CheckIf(!result, E_POINTER);
			hr = *key ? TransformInline(op, source, key, NULL, result) :
				TritonUtf8ToBstr(source, TStrLenChecked(source), result);
			goto Cleanup;
		}
		CheckIf(!arena->owner->document, OLE_E_NOCONNECTION);
		CheckIf(!arena->Detached() && !AttachedDocument(arena, node), OLE_E_NOCONNECTION);
		CheckIf(!arena->Detached() && !arena->owner->document->CanWriteNativeDom(), E_ACCESSDENIED);
		CheckIf(arena->Basic(), E_ACCESSDENIED);
		CheckAlloc(attr);
		Check(TransformInline(op, source, key, value, &changed));
		CheckIfIgnore(S_FALSE == hr, S_FALSE);
		hr = WriteDomAttribute(arena, node, attr, changed, 0, NULL, NULL, true);

	Cleanup:
		return hr;
	}

	HRESULT GetProperty (PCSTR key, VARIANT* result)
	{
		HRESULT hr;
		CheckIf(!result, E_POINTER);
		VariantInit(result);
		Check(Access(InlineRead, key, NULL, &result->bstrVal));
		result->vt = VT_BSTR;

	Cleanup:
		return hr;
	}

	HRESULT SetProperty (PCSTR key, VARIANT value)
	{
		HRESULT hr;
		VARIANT text = {0};
		Check(VariantChangeTypeEx(&text, &value, LOCALE_INVARIANT, VARIANT_NOVALUEPROP, VT_BSTR));
		hr = Access(SysStringLen(text.bstrVal) ? InlineWrite : InlineRemove, key, text.bstrVal, NULL);

	Cleanup:
		VariantClear(&text);
		return hr;
	}

public:
	explicit CTritonStyle (CTritonHtmlElement* element) :
		m_element(element)
	{
	}

	~CTritonStyle ()
	{
		m_element->m_inlineStyle = NULL;
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(IHTMLStyle)
		UNK_INTERFACE(IDispatch)
	END_UNK_MAP

	IFACEMETHODIMP GetTypeInfoCount (UINT* count)
	{
		return TritonTypeInfoCount(count);
	}

	IFACEMETHODIMP GetTypeInfo (UINT index, LCID, ITypeInfo** result)
	{
		return TritonTypeInfo(__uuidof(IHTMLStyle), index, result);
	}

	IFACEMETHODIMP GetIDsOfNames (REFIID iid, LPOLESTR* names, UINT count, LCID, DISPID* ids)
	{
		return TritonDispatchNames(__uuidof(IHTMLStyle), iid, names, count, ids);
	}

	IFACEMETHODIMP Invoke (DISPID id, REFIID iid, LCID, WORD flags, DISPPARAMS* args, VARIANT* result,
		EXCEPINFO* exception, UINT* argumentError)
	{
		return TritonDispatchInvoke(static_cast<IHTMLStyle*>(this), id, iid, flags, args, result, exception, argumentError);
	}

	IFACEMETHODIMP get_cssText (BSTR* result)
	{
		return Access(InlineRead, "", NULL, result);
	}

	IFACEMETHODIMP put_cssText (BSTR value)
	{
		return Access(InlineReplace, "", value, NULL);
	}

	IFACEMETHODIMP toString (BSTR* result)
	{
		return get_cssText(result);
	}

	IFACEMETHODIMP setAttribute (BSTR name, VARIANT value, LONG flags)
	{
		return SetProperty(Property(name, flags), value);
	}

	IFACEMETHODIMP getAttribute (BSTR name, LONG flags, VARIANT* value)
	{
		return GetProperty(Property(name, flags), value);
	}

	IFACEMETHODIMP removeAttribute (BSTR name, LONG flags, VARIANT_BOOL* removed)
	{
		HRESULT hr;
		CStackBSTR previous;
		PCSTR key = Property(name, flags);
		CheckIf(!removed, E_POINTER);
		*removed = VARIANT_FALSE;
		Check(Access(InlineRead, key, NULL, &previous));
		if(previous.Length())
		{
			Check(Access(InlineRemove, key, NULL, NULL));
			*removed = VARIANT_TRUE;
		}

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP get_color (VARIANT* result)
	{
		return GetProperty("color", result);
	}

	IFACEMETHODIMP put_color (VARIANT value)
	{
		return SetProperty("color", value);
	}

	IFACEMETHODIMP get_backgroundColor (VARIANT* result)
	{
		return GetProperty("background-color", result);
	}

	IFACEMETHODIMP put_backgroundColor (VARIANT value)
	{
		return SetProperty("background-color", value);
	}

	IFACEMETHODIMP get_width (VARIANT* result)
	{
		return GetProperty("width", result);
	}

	IFACEMETHODIMP put_width (VARIANT value)
	{
		return SetProperty("width", value);
	}

	IFACEMETHODIMP get_height (VARIANT* result)
	{
		return GetProperty("height", result);
	}

	IFACEMETHODIMP put_height (VARIANT value)
	{
		return SetProperty("height", value);
	}

	IFACEMETHODIMP get_display (BSTR* result)
	{
		return Access(InlineRead, "display", NULL, result);
	}

	IFACEMETHODIMP put_display (BSTR value)
	{
		return Access(SysStringLen(value) ? InlineWrite : InlineRemove, "display", value, NULL);
	}

	IFACEMETHODIMP get_visibility (BSTR* result)
	{
		return Access(InlineRead, "visibility", NULL, result);
	}

	IFACEMETHODIMP put_visibility (BSTR value)
	{
		return Access(SysStringLen(value) ? InlineWrite : InlineRemove, "visibility", value, NULL);
	}

#define TRITON_STYLE_UNSUPPORTED(method, type) \
	IFACEMETHOD(method)(type) \
	{ \
		return E_NOTIMPL; \
	}

	TRITON_STYLE_UNSUPPORTED(put_fontFamily, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_fontFamily, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_fontStyle, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_fontStyle, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_fontVariant, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_fontVariant, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_fontWeight, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_fontWeight, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_fontSize, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_fontSize, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_font, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_font, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_background, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_background, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_backgroundImage, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_backgroundImage, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_backgroundRepeat, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_backgroundRepeat, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_backgroundAttachment, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_backgroundAttachment, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_backgroundPosition, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_backgroundPosition, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_backgroundPositionX, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_backgroundPositionX, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_backgroundPositionY, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_backgroundPositionY, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_wordSpacing, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_wordSpacing, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_letterSpacing, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_letterSpacing, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_textDecoration, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_textDecoration, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_textDecorationNone, VARIANT_BOOL)
	TRITON_STYLE_UNSUPPORTED(get_textDecorationNone, VARIANT_BOOL*)
	TRITON_STYLE_UNSUPPORTED(put_textDecorationUnderline, VARIANT_BOOL)
	TRITON_STYLE_UNSUPPORTED(get_textDecorationUnderline, VARIANT_BOOL*)
	TRITON_STYLE_UNSUPPORTED(put_textDecorationOverline, VARIANT_BOOL)
	TRITON_STYLE_UNSUPPORTED(get_textDecorationOverline, VARIANT_BOOL*)
	TRITON_STYLE_UNSUPPORTED(put_textDecorationLineThrough, VARIANT_BOOL)
	TRITON_STYLE_UNSUPPORTED(get_textDecorationLineThrough, VARIANT_BOOL*)
	TRITON_STYLE_UNSUPPORTED(put_textDecorationBlink, VARIANT_BOOL)
	TRITON_STYLE_UNSUPPORTED(get_textDecorationBlink, VARIANT_BOOL*)
	TRITON_STYLE_UNSUPPORTED(put_verticalAlign, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_verticalAlign, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_textTransform, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_textTransform, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_textAlign, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_textAlign, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_textIndent, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_textIndent, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_lineHeight, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_lineHeight, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_marginTop, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_marginTop, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_marginRight, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_marginRight, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_marginBottom, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_marginBottom, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_marginLeft, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_marginLeft, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_margin, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_margin, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_paddingTop, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_paddingTop, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_paddingRight, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_paddingRight, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_paddingBottom, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_paddingBottom, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_paddingLeft, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_paddingLeft, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_padding, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_padding, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_border, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_border, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_borderTop, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_borderTop, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_borderRight, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_borderRight, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_borderBottom, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_borderBottom, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_borderLeft, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_borderLeft, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_borderColor, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_borderColor, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_borderTopColor, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_borderTopColor, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_borderRightColor, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_borderRightColor, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_borderBottomColor, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_borderBottomColor, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_borderLeftColor, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_borderLeftColor, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_borderWidth, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_borderWidth, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_borderTopWidth, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_borderTopWidth, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_borderRightWidth, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_borderRightWidth, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_borderBottomWidth, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_borderBottomWidth, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_borderLeftWidth, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_borderLeftWidth, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_borderStyle, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_borderStyle, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_borderTopStyle, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_borderTopStyle, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_borderRightStyle, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_borderRightStyle, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_borderBottomStyle, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_borderBottomStyle, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_borderLeftStyle, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_borderLeftStyle, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_styleFloat, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_styleFloat, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_clear, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_clear, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_listStyleType, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_listStyleType, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_listStylePosition, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_listStylePosition, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_listStyleImage, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_listStyleImage, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_listStyle, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_listStyle, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_whiteSpace, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_whiteSpace, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_top, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_top, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_left, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_left, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(get_position, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_zIndex, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_zIndex, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_overflow, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_overflow, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_pageBreakBefore, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_pageBreakBefore, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_pageBreakAfter, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_pageBreakAfter, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_pixelTop, long)
	TRITON_STYLE_UNSUPPORTED(get_pixelTop, long*)
	TRITON_STYLE_UNSUPPORTED(put_pixelLeft, long)
	TRITON_STYLE_UNSUPPORTED(get_pixelLeft, long*)
	TRITON_STYLE_UNSUPPORTED(put_pixelWidth, long)
	TRITON_STYLE_UNSUPPORTED(get_pixelWidth, long*)
	TRITON_STYLE_UNSUPPORTED(put_pixelHeight, long)
	TRITON_STYLE_UNSUPPORTED(get_pixelHeight, long*)
	TRITON_STYLE_UNSUPPORTED(put_posTop, float)
	TRITON_STYLE_UNSUPPORTED(get_posTop, float*)
	TRITON_STYLE_UNSUPPORTED(put_posLeft, float)
	TRITON_STYLE_UNSUPPORTED(get_posLeft, float*)
	TRITON_STYLE_UNSUPPORTED(put_posWidth, float)
	TRITON_STYLE_UNSUPPORTED(get_posWidth, float*)
	TRITON_STYLE_UNSUPPORTED(put_posHeight, float)
	TRITON_STYLE_UNSUPPORTED(get_posHeight, float*)
	TRITON_STYLE_UNSUPPORTED(put_cursor, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_cursor, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_clip, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_clip, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_filter, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_filter, BSTR*)
#undef TRITON_STYLE_UNSUPPORTED
};

IFACEMETHODIMP CTritonHtmlElement::get_style (IHTMLStyle** result)
{
	HRESULT hr = S_OK;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(!m_arena->owner || m_arena->owner->thread != GetCurrentThreadId(), RPC_E_WRONG_THREAD);
	CheckIf(m_arena->owner->document && m_arena->owner->document->IsDesignMode(), E_NOTIMPL);
	if(!m_inlineStyle)
	{
		m_inlineStyle = __new CTritonStyle(this);
		CheckAlloc(m_inlineStyle);
		*result = m_inlineStyle;
	}
	else
	{
		SetInterface(*result, m_inlineStyle);
	}

Cleanup:
	return hr;
}
