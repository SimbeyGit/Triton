// Use the native declaration parser for both individual and whole-list edits.
// No script-visible object ever owns a pointer into a projection.
static HRESULT StyleInput (BSTR value, CMemoryStream& buffer)
{
	HRESULT hr;
	UINT units = SysStringLen(value);
	CheckIf(units > 32768, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	int bytes = units ? WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, units, NULL, 0, NULL, NULL) : 0;
	CheckIf((!bytes && units) || bytes > 32768, E_INVALIDARG);
	PBYTE target;
	Check(buffer.WriteAdvance(&target, bytes + 1));
	if(bytes)
	{
		CheckIf(bytes != WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, units, reinterpret_cast<PSTR>(target),
			bytes, NULL, NULL) || memchr(target, 0, bytes), E_INVALIDARG);
	}
	target[bytes] = 0;

Cleanup:
	return hr;
}

// The values correspond to the private geometry table in the bootstrap.
enum ScriptGeometry
{
	RectBox, OffsetWidth, OffsetHeight, OffsetLeft, OffsetTop, ClientWidth, ClientHeight,
	ClientLeft, ClientTop, ScrollWidth, ScrollHeight, ScrollLeft, ScrollTop, OffsetParent, ClientRects, ScrollIntoView
};

JsRef CTritonScript::Style (CTritonDomBinding* pin, JsRef* args, UINT count)
{
	int op;
	int flag;
	CStackBSTR name;
	CStackBSTR input;
	CStackBSTR result;
	if(count != 7 || !Engine(JsNumberToInt(args[3], &op)) || !CopyString(args[4], name) ||
		!CopyString(args[5], input) || !Engine(JsNumberToInt(args[6], &flag)) || !Authorized())
	{
		return m.undefined;
	}
	if(op == 8 || op == 9)
	{
		PCWSTR key;
		UINT entries = TritonComputedProperties(flag, &key);
		if(op == 8)
		{
			return Number(entries);
		}
		JsRef item = m.undefined;
		Engine(JsPointerToString(key, TStrLenChecked(key), &item));
		return item;
	}
	if(op == 7)
	{
		if(!pin->Arena()->Detached() && FlushLive())
		{
			TStackRef<CTritonTextContent> content(document->GetTextContent());
			sysint index = content->FindDomElement(pin->Node());
			if(index < 0)
				return m.undefined;
			const TritonComputedStyle& computed = content->GetElement(index).style;
			if(name.Length() > 2 && L'-' == name[0] && L'-' == name[1])
			{
				CMemoryStream property;
				if(!Native(StyleInput(name, property)))
					return m.undefined;
				for(const TritonCssVariable* item = computed.variables; item; item = item->previous)
				{
					if(!strcmp(item->name, reinterpret_cast<PCSTR>(property.GetReadPtr())))
					{
						if(item->text && Native(TritonUtf8ToBstr(item->text, TStrLenChecked(item->text), &result)))
							return String(result);
						break;
					}
				}
				return m.undefined;
			}
			if(!lstrcmpW(name, L"grid-template-columns") || !lstrcmpW(name, L"grid-template-rows"))
			{
				const TritonGridTemplate* grid = computed.grid[name[14] == L'c' ? 0 : 1];
				PCSTR text = grid ? grid->text : "none";
				if(Native(TritonUtf8ToBstr(text, grid ? TStrLenChecked(text) : StaticLength("none"), &result)))
					return String(result);
				return m.undefined;
			}
			bool width = !lstrcmpW(name, L"width");
			TritonCssUnit unit = width ? computed.width.unit : computed.height.unit;
			if((width || !lstrcmpW(name, L"height")) && (CssMath == unit || unit >= CssMinContentSize))
			{
				LONG pixels = 0;
				RECT box = {};
				GumboNode* parent = NULL;
				FLOAT extra = 0.0f;
				if(!computed.borderBox)
				{
					for(UINT side = width ? CssRightSide : CssTop; side < 4; side += 2)
						extra += CssUsedBorderWidth(computed, side) + ResolveCssLength(computed.padding[side], 0.0f, 0.0f);
				}
				if(!Native(Measure(index, width ? OffsetWidth : OffsetHeight, false, pixels, box, &parent)))
					return m.undefined;
				pixels -= static_cast<LONG>(extra + 0.5f);
				WCHAR buffer[32];
				UINT length = wsprintfW(buffer, L"%ldpx", max(0L, pixels));
				JsRef value = m.undefined;
				Engine(JsPointerToString(buffer, length, &value));
				return value;
			}
			if(Native(ReadTritonComputedStyle(computed, name, &result)))
			{
				return String(result);
			}
		}
		return m.undefined;
	}
	if(op < InlineRead || op > InlineRemove || name.Length() >= 64)
	{
		return m.undefined;
	}
	CMemoryStream property;
	CMemoryStream data;
	CMemoryStream output;
	const GumboAttribute* attribute = gumbo_get_attribute(&pin->Node()->v.element.attributes, "style");
	PCSTR source = attribute ? attribute->value : "";
	UINT index = flag;
	if(!Native(StyleInput(name, property)) || !Native(StyleInput(input, data)))
	{
		return m.undefined;
	}
	LONGLONG start = ClockTicks();
	CTritonCssSheet sheet(false, CssScreen);
	HRESULT hr = sheet.Inline(static_cast<TritonInlineOperation>(op), source, reinterpret_cast<PCSTR>(property.GetReadPtr()),
		reinterpret_cast<PCSTR>(data.GetReadPtr()), flag != 0, index, output);
	if(!Native(hr))
	{
		return m.undefined;
	}
	if(op == InlineCount)
	{
		return Number(index);
	}
	if(S_FALSE == hr)
	{
		return Number(1);
	}
	if(output.DataRemaining() > limits.strings)
	{
		Latch(TritonScriptQuota);
		return m.undefined;
	}
	if(!Native(TritonUtf8ToBstr(output.DataRemaining() ? reinterpret_cast<PCSTR>(output.GetReadPtr()) : "",
		output.DataRemaining(), &result)))
	{
		return m.undefined;
	}
	if(op < InlineWrite)
	{
		return String(result);
	}
	CStackBSTR style(L"style");
	TritonNodeGuard guard = {this, PermitNode};
	nodeOwner->guard = &guard;
	hr = style ? m.batch.Attribute(pin, style, result, true) : E_OUTOFMEMORY;
	nodeOwner->guard = NULL;
	RecordWork(start);
	return Native(hr) ? Number(1) : m.undefined;
}

HRESULT CTritonScript::Measure (sysint index, int op, bool write, LONG& value, RECT& box, GumboNode** parent)
{
	HRESULT hr = S_OK;
	TStackRef<CTritonControl> control(document->m_pControl);
	TStackRef<CTritonTextContent> content(document->GetTextContent());
	TStackRef<IHTMLElement> element;
	TStackRef<IHTMLElement2> geometry;
	TStackRef<IHTMLRect> rect;
	CheckIf(!control || !control->PresentationWindow() || control->m_srDocument != document ||
		!Authorized(), E_ABORT);
	Check(control->PrepareDocumentLayout(content));
	CheckIf(!Authorized() || document->m_pControl != control || document->GetTextContent() != content, E_ABORT);
	const TritonStyledElement& entry = content->GetElement(index);
	bool root = entry.node == content->DomTree()->root;
	bool viewport = root || (document->m_fQuirksMode && index == content->GetBodyIndex());
	if(viewport && (op == ClientWidth || op == ClientHeight))
	{
		FLOAT width;
		FLOAT height;
		control->ReadDocumentViewport(width, height);
		value = static_cast<LONG>(op == ClientWidth ? width : height);
		goto Cleanup;
	}
	if((op >= ScrollWidth && op <= ScrollTop) || op == ScrollIntoView)
	{
		TritonScrollOperation operation = op == ScrollWidth ? TritonScrollWidth : op == ScrollHeight ? TritonScrollHeight :
			op == ScrollLeft ? TritonScrollLeft : op == ScrollTop ? TritonScrollTop : TritonScrollIntoView;
		hr = document->ElementScroll(index, operation, value, write && Authorized());
		goto Cleanup;
	}
	Check(CreateTritonElement(content, index, &element));
	Check(element.QueryInterface(&geometry));
	if(op == ClientLeft || op == ClientTop || op == OffsetParent)
	{
		TArray<RECT> boxes;
		Check(document->GetElementRects(index, true, boxes));
		CheckIfIgnore(!boxes.Length(), S_OK);
	}
	switch(op)
	{
	case OffsetWidth:
		Check(element->get_offsetWidth(&value));
		break;
	case OffsetHeight:
		Check(element->get_offsetHeight(&value));
		break;
	case OffsetLeft:
		Check(element->get_offsetLeft(&value));
		break;
	case OffsetTop:
		Check(element->get_offsetTop(&value));
		break;
	case ClientWidth:
		Check(geometry->get_clientWidth(&value));
		break;
	case ClientHeight:
		Check(geometry->get_clientHeight(&value));
		break;
	case ClientLeft:
		Check(geometry->get_clientLeft(&value));
		break;
	case ClientTop:
		Check(geometry->get_clientTop(&value));
		break;
	case OffsetParent:
		{
			TStackRef<IHTMLElement> offset;
			TStackRef<ITritonDomBinding> binding;
			Check(element->get_offsetParent(&offset));
			if(offset)
			{
				Check(offset.QueryInterface(&binding));
				*parent = binding->GetBinding()->Node();
			}
		}
		break;
	case RectBox:
		Check(geometry->getBoundingClientRect(&rect));
		Check(rect->get_left(&box.left));
		Check(rect->get_top(&box.top));
		Check(rect->get_right(&box.right));
		Check(rect->get_bottom(&box.bottom));
		break;

	}

Cleanup:
	return hr;
}

JsRef CTritonScript::Geometry (CTritonDomBinding* pin, JsRef* args, UINT count)
{
	int op;
	int input = 0;
	RECT box = {0};
	TArray<RECT> rects;
	GumboNode* parent = NULL;
	if(count < 4 || !Engine(JsNumberToInt(args[3], &op)) ||
		(count == 5 && !Engine(JsNumberToInt(args[4], &input))))
	{
		return m.undefined;
	}
	LONG value = 0;
	if(!pin->Arena()->Detached())
	{
		if(!FlushLive())
		{
			return m.undefined;
		}
		sysint index = document->GetTextContent()->FindDomElement(pin->Node());
		if(index < 0)
		{
			return m.undefined;
		}
		value = input;
		TritonNodeGuard guard = {this, PermitNode};
		nodeOwner->guard = &guard;
		HRESULT hr = op == ClientRects ? document->GetElementRects(index, false, rects) :
			Measure(index, op, count == 5, value, box, &parent);
		nodeOwner->guard = NULL;
		++nodeOwner->metrics.geometryReads;
		if(!Native(hr))
		{
			return m.undefined;
		}
	}
	if(op == ClientRects)
	{
		if(static_cast<UINT>(rects.Length()) > limits.strings / 8)
		{
			Latch(TritonScriptQuota);
			return m.undefined;
		}
		JsRef packed = m.undefined;
		Engine(JsPointerToString(rects.Length() ? reinterpret_cast<PCWSTR>(&rects[0]) : L"", rects.Length() * 8, &packed));
		return packed;
	}
	if(op == OffsetParent)
	{
		return parent ? WrapNode(pin->Arena(), parent) : m.undefined;
	}
	if(op == RectBox)
	{
		// Return a single immutable sample, including signed coordinates.
		WCHAR packed[12];
		const LONG values[] = {box.left, box.top, box.right, box.bottom, box.right - box.left, box.bottom - box.top};
		CopyMemory(packed, values, sizeof(values));
		JsRef result = m.undefined;
		Engine(JsPointerToString(packed, ARRAYSIZE(packed), &result));
		return result;
	}
	return Number(value);
}
