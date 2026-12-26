// Keep typed MSHTML accessors and both spellings of named properties in
// sync. Named covers CSS properties without a writable IHTMLStyle member.
#define TRITON_STYLE_PROPERTIES(Text, Value, Named) \
	Value(color, "color") \
	Value(backgroundColor, "background-color") \
	Value(width, "width") \
	Value(height, "height") \
	Text(display, "display") \
	Text(visibility, "visibility") \
	Text(fontFamily, "font-family") \
	Text(fontStyle, "font-style") \
	Text(fontWeight, "font-weight") \
	Value(fontSize, "font-size") \
	Text(font, "font") \
	Text(background, "background") \
	Text(backgroundImage, "background-image") \
	Text(backgroundRepeat, "background-repeat") \
	Text(backgroundPosition, "background-position") \
	Text(textDecoration, "text-decoration") \
	Value(verticalAlign, "vertical-align") \
	Text(textAlign, "text-align") \
	Value(lineHeight, "line-height") \
	Value(marginTop, "margin-top") \
	Value(marginRight, "margin-right") \
	Value(marginBottom, "margin-bottom") \
	Value(marginLeft, "margin-left") \
	Text(margin, "margin") \
	Value(paddingTop, "padding-top") \
	Value(paddingRight, "padding-right") \
	Value(paddingBottom, "padding-bottom") \
	Value(paddingLeft, "padding-left") \
	Text(padding, "padding") \
	Text(border, "border") \
	Text(borderTop, "border-top") \
	Text(borderRight, "border-right") \
	Text(borderBottom, "border-bottom") \
	Text(borderLeft, "border-left") \
	Text(borderColor, "border-color") \
	Value(borderTopColor, "border-top-color") \
	Value(borderRightColor, "border-right-color") \
	Value(borderBottomColor, "border-bottom-color") \
	Value(borderLeftColor, "border-left-color") \
	Text(borderWidth, "border-width") \
	Value(borderTopWidth, "border-top-width") \
	Value(borderRightWidth, "border-right-width") \
	Value(borderBottomWidth, "border-bottom-width") \
	Value(borderLeftWidth, "border-left-width") \
	Text(borderStyle, "border-style") \
	Text(borderTopStyle, "border-top-style") \
	Text(borderRightStyle, "border-right-style") \
	Text(borderBottomStyle, "border-bottom-style") \
	Text(borderLeftStyle, "border-left-style") \
	Text(styleFloat, "float") \
	Text(clear, "clear") \
	Text(listStyleType, "list-style-type") \
	Text(whiteSpace, "white-space") \
	Value(top, "top") \
	Value(left, "left") \
	Value(zIndex, "z-index") \
	Text(overflow, "overflow") \
	Text(pageBreakBefore, "page-break-before") \
	Text(pageBreakAfter, "page-break-after") \
	Text(cursor, "cursor") \
	Named(position, "position") \
	Named(right, "right") \
	Named(bottom, "bottom") \
	Named(minWidth, "min-width") \
	Named(minHeight, "min-height") \
	Named(maxWidth, "max-width") \
	Named(maxHeight, "max-height") \
	Named(boxSizing, "box-sizing") \
	Named(overflowX, "overflow-x") \
	Named(overflowY, "overflow-y") \
	Named(direction, "direction") \
	Named(borderRadius, "border-radius") \
	Named(borderSpacing, "border-spacing") \
	Named(borderCollapse, "border-collapse") \
	Named(captionSide, "caption-side") \
	Named(tableLayout, "table-layout") \
	Named(opacity, "opacity") \
	Named(backgroundSize, "background-size") \
	Named(backgroundOrigin, "background-origin") \
	Named(backgroundClip, "background-clip") \
	Named(boxShadow, "box-shadow") \
	Named(transform, "transform") \
	Named(transformOrigin, "transform-origin") \
	Named(outline, "outline") \
	Named(outlineWidth, "outline-width") \
	Named(outlineColor, "outline-color") \
	Named(outlineStyle, "outline-style") \
	Named(pointerEvents, "pointer-events") \
	Named(appearance, "appearance") \
	Named(accentColor, "accent-color") \
	Named(writingMode, "writing-mode") \
	Named(textOrientation, "text-orientation") \
	Named(contentVisibility, "content-visibility") \
	Named(flex, "flex") \
	Named(flexFlow, "flex-flow") \
	Named(flexDirection, "flex-direction") \
	Named(flexWrap, "flex-wrap") \
	Named(justifyContent, "justify-content") \
	Named(alignItems, "align-items") \
	Named(alignSelf, "align-self") \
	Named(alignContent, "align-content") \
	Named(order, "order") \
	Named(flexGrow, "flex-grow") \
	Named(flexShrink, "flex-shrink") \
	Named(flexBasis, "flex-basis") \
	Named(gap, "gap") \
	Named(rowGap, "row-gap") \
	Named(columnGap, "column-gap") \
	Named(gridGap, "grid-gap") \
	Named(gridTemplateColumns, "grid-template-columns") \
	Named(gridTemplateRows, "grid-template-rows") \
	Named(gridColumn, "grid-column")

// A retained style follows its element binding across live projections.
// The element has only a weak back pointer. No CSS or layout pointers escape.
class CTritonStyle : public CBaseUnknown, public IHTMLStyle, public ITritonInlineStyle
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
#define TRITON_STYLE_WIDE(name) L##name
#define TRITON_STYLE_NAME(member, css) {TRITON_STYLE_WIDE(#member), L##css, css},
			TRITON_STYLE_PROPERTIES(TRITON_STYLE_NAME, TRITON_STYLE_NAME, TRITON_STYLE_NAME)
#undef TRITON_STYLE_NAME
#undef TRITON_STYLE_WIDE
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

	HRESULT Access (TritonInlineOperation op, PCSTR key, BSTR value, BSTR* result,
		bool important = false, LONG* position = NULL)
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
		if(op < InlineWrite)
		{
			CheckIf(InlineCount != op && !result, E_POINTER);
			hr = InlineRead == op && !*key ? TritonUtf8ToBstr(source, TStrLenChecked(source), result) :
				TransformInline(op, source, key, NULL, result, false, position);
			goto Cleanup;
		}
		CheckIf(!arena->owner->document, OLE_E_NOCONNECTION);
		CheckIf(!arena->Detached() && !AttachedDocument(arena, node), OLE_E_NOCONNECTION);
		CheckIf(!arena->Detached() && !arena->owner->document->CanWriteNativeDom(), E_ACCESSDENIED);
		CheckIf(arena->Basic(), E_ACCESSDENIED);
		CheckAlloc(attr);
		Check(TransformInline(op, source, key, value, &changed, important));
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
		UNK_INTERFACE(ITritonInlineStyle)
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

	IFACEMETHODIMP get_length (LONG* count)
	{
		HRESULT hr;
		CheckIf(!count, E_POINTER);
		*count = 0;
		Check(m_element->CheckQueryAccess());
		hr = Access(InlineCount, "", NULL, NULL, false, count);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP item (LONG index, BSTR* name)
	{
		HRESULT hr;
		CheckIf(!name, E_POINTER);
		*name = NULL;
		Check(m_element->CheckQueryAccess());
		hr = Access(InlineItem, "", NULL, name, false, &index);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP getPropertyPriority (BSTR name, BSTR* priority)
	{
		HRESULT hr;
		CheckIf(!priority, E_POINTER);
		*priority = NULL;
		Check(m_element->CheckQueryAccess());
		hr = Access(InlinePriority, Property(name, 0), NULL, priority);

	Cleanup:
		return hr;
	}

	IFACEMETHODIMP setProperty (BSTR name, BSTR value, BSTR priority)
	{
		HRESULT hr;
		const bool important = SysStringLen(priority) != 0;
		Check(m_element->CheckQueryAccess());
		CheckIf(!m_element->Arena()->owner->document->CanWriteNativeDom(), E_ACCESSDENIED);
		CheckIf(important && (SysStringLen(priority) != StaticLength(L"important") ||
			TStrCmpIAssert(priority, L"important")), E_INVALIDARG);
		hr = Access(SysStringLen(value) ? InlineWrite : InlineRemove, Property(name, 0), value, NULL, important);

	Cleanup:
		return hr;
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

#define TRITON_STYLE_TEXT(member, css) \
	IFACEMETHODIMP get_##member (BSTR* result) \
	{ \
		return Access(InlineRead, css, NULL, result); \
	} \
	IFACEMETHODIMP put_##member (BSTR value) \
	{ \
		return Access(SysStringLen(value) ? InlineWrite : InlineRemove, css, value, NULL); \
	}

#define TRITON_STYLE_VALUE(member, css) \
	IFACEMETHODIMP get_##member (VARIANT* result) \
	{ \
		return GetProperty(css, result); \
	} \
	IFACEMETHODIMP put_##member (VARIANT value) \
	{ \
		return SetProperty(css, value); \
	}

#define TRITON_STYLE_NAMED(member, css)
	TRITON_STYLE_PROPERTIES(TRITON_STYLE_TEXT, TRITON_STYLE_VALUE, TRITON_STYLE_NAMED)
#undef TRITON_STYLE_NAMED
#undef TRITON_STYLE_VALUE
#undef TRITON_STYLE_TEXT
#undef TRITON_STYLE_PROPERTIES

	IFACEMETHODIMP get_position (BSTR* result)
	{
		return Access(InlineRead, "position", NULL, result);
	}

#define TRITON_STYLE_UNSUPPORTED(method, type) \
	IFACEMETHOD(method)(type) \
	{ \
		return E_NOTIMPL; \
	}

	TRITON_STYLE_UNSUPPORTED(put_fontVariant, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_fontVariant, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_backgroundAttachment, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_backgroundAttachment, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_backgroundPositionX, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_backgroundPositionX, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_backgroundPositionY, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_backgroundPositionY, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_wordSpacing, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_wordSpacing, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_letterSpacing, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_letterSpacing, VARIANT*)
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
	TRITON_STYLE_UNSUPPORTED(put_textTransform, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_textTransform, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_textIndent, VARIANT)
	TRITON_STYLE_UNSUPPORTED(get_textIndent, VARIANT*)
	TRITON_STYLE_UNSUPPORTED(put_listStylePosition, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_listStylePosition, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_listStyleImage, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_listStyleImage, BSTR*)
	TRITON_STYLE_UNSUPPORTED(put_listStyle, BSTR)
	TRITON_STYLE_UNSUPPORTED(get_listStyle, BSTR*)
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
