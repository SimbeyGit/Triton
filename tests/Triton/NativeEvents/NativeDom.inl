static void VerifyTextNode (View& view)
{
	Element line(view.dom, L"line");
	Element css(view.dom, L"css");
	TStackRef<IHTMLDOMNode> parent;
	TStackRef<IHTMLDOMNode> first;
	TStackRef<IHTMLDOMNode> middle;
	TStackRef<IHTMLDOMNode> again;
	TStackRef<IHTMLDOMNode> last;
	TStackRef<IHTMLDOMTextNode> text;
	CStackBSTR literal(L"<b>&\x03a9");
	CStackBSTR read;
	VARIANT empty = {0};
	REQUIRE(S_OK == line.html.QueryInterface(&parent));
	REQUIRE(S_OK == parent->get_firstChild(&first) && first);
	REQUIRE(S_OK == first->get_nextSibling(&middle) && middle);
	REQUIRE(S_OK == middle.QueryInterface(&text));
	REQUIRE(S_OK == text->put_data(literal));
	REQUIRE(S_OK == line.html->get_innerHTML(&read) && wcsstr(read, L"&lt;b") && wcsstr(read, L"&amp;"));
	read.Clear();
	REQUIRE(S_OK == text->get_data(&read) && !lstrcmpW(literal, read));
	REQUIRE(S_OK == middle->put_nodeValue(empty));
	REQUIRE(S_OK == first->get_nextSibling(&again) && again == static_cast<IHTMLDOMNode*>(middle));
	REQUIRE(S_OK == again->get_nextSibling(&last) && last);
	read.Clear();
	REQUIRE(S_OK == text->get_data(&read) && !SysStringLen(read));
	REQUIRE(S_OK == text->put_data(literal));
	parent.Release();
	first.Release();
	REQUIRE(S_OK == css.html.QueryInterface(&parent));
	REQUIRE(S_OK == parent->get_firstChild(&first) && first);
	VARIANT value = {VT_BSTR};
	value.bstrVal = literal;
	REQUIRE(E_ACCESSDENIED == first->put_nodeValue(value));
	wprintf(L"PASS DOM connected text, literal escaping, preserved siblings and protected raw text\n");
}

static void VerifyAttributes (View& view)
{
	Element line(view.dom, L"line");
	Element form(view.dom, L"form");
	CStackBSTR wide(L"wide");
	CStackBSTR renamed(L"renamed");
	CStackBSTR read;
	TStackRef<IHTMLElement> found;
	LONG width;
	VARIANT value = {VT_BSTR};
	VARIANT received = {0};
	VARIANT_BOOL removed;
	value.bstrVal = wide;
	REQUIRE(S_OK == line.html->put_className(wide));
	REQUIRE(S_OK == line.html->get_offsetWidth(&width) && width == 123);
	REQUIRE(S_OK == line.html->get_className(&read) && !lstrcmpW(read, wide));
	REQUIRE(S_OK == line.html->setAttribute(CStackBSTR(L"className"), value, 0));
	REQUIRE(S_OK == line.html->removeAttribute(CStackBSTR(L"class"), 0, &removed) && removed);
	REQUIRE(S_OK == line.html->removeAttribute(CStackBSTR(L"class"), 0, &removed) && !removed);
	REQUIRE(S_OK == line.html->put_id(renamed));
	REQUIRE(SUCCEEDED(view.dom->getElementById(CStackBSTR(L"line"), &found)) && !found);
	REQUIRE(S_OK == view.dom->getElementById(renamed, &found) && found == static_cast<IHTMLElement*>(line.html));
	REQUIRE(S_OK == line.html->put_id(CStackBSTR(L"line")));
	REQUIRE(S_OK == line.html->setAttribute(CStackBSTR(L"DATA-a"), value, 0));
	REQUIRE(S_OK == line.html->getAttribute(CStackBSTR(L"data-a"), 0, &received));
	REQUIRE(VT_BSTR == received.vt && !lstrcmpW(received.bstrVal, wide));
	VariantClear(&received);
	REQUIRE(E_ACCESSDENIED == form.html->put_id(renamed));
	REQUIRE(E_ACCESSDENIED == line.html->setAttribute(CStackBSTR(L"onClick"), value, 0));
	REQUIRE(E_ACCESSDENIED == line.html->setAttribute(CStackBSTR(L"SRC"), value, 1));
	REQUIRE(E_ACCESSDENIED == line.html->setAttribute(CStackBSTR(L"open"), value, 0));
	view.CheckValue(L"initial");
	wprintf(L"PASS DOM class layout, ID identity, attribute reflection and policy\n");
}

static void CaptureAttributes (CSink* sink, const TritonElementEvent* info)
{
	TStackRef<ITritonAttributeSource> source;
	REQUIRE(S_OK == info->currentTarget->QueryInterface(&source));
	REQUIRE(S_OK == source->GetAttributeNames(static_cast<ITritonAttributeNameSnapshot**>(sink->context)));
}

static void VerifyAttributeNames (View& view, bool mixed)
{
	Element row(view.dom, L"metadata");
	TStackRef<CSink> sink;
	TStackRef<ITritonAttributeSource> source;
	TStackRef<ITritonAttributeNameSnapshot> saved;
	TStackRef<ITritonAttributeNameSnapshot> current;
	CStackBSTR order(L"");
	LONG count;
	sink.Attach(__new CSink);
	sink->during = CaptureAttributes;
	sink->context = &saved;
	row.Add(TritonEventClick, sink, TritonCapture | TritonIncludeSynthetic);
	REQUIRE(S_OK == row.html->click() && 1 == sink->count && saved);
	row.Remove(TritonEventClick, sink, TritonCapture);
	REQUIRE(S_OK == saved->get_length(&count) && count == 4);
	for(LONG i = 0; i < count; ++i)
	{
		CStackBSTR name;
		REQUIRE(S_OK == saved->item(i, &name));
		if(i)
		{
			REQUIRE(S_OK == order.Append(SLP(L",")));
		}
		REQUIRE(S_OK == order.AppendBSTR(name));
	}
	REQUIRE(!lstrcmpW(order, L"id,data-flag,aria-label,data-@"));
	REQUIRE(S_OK == row.html.QueryInterface(&source));
	REQUIRE(S_OK == source->GetAttributeNames(&current));
	REQUIRE(S_OK == current->get_length(&count) && count == (mixed ? 5 : 4));
	if(mixed)
	{
		CStackBSTR appended;
		view.CheckValue(order);
		REQUIRE(S_OK == current->item(4, &appended) && !lstrcmpW(appended, L"data-after"));
		REQUIRE(S_OK == view.text->put_value(CStackBSTR(L"initial")));
	}
	else
	{
		view.CheckValue(L"initial");
		view.CheckDenied(1);
	}
	wprintf(L"PASS attribute names native capture, script authorization and stored order\n");
}

static void ReplaceClass (CSink* sink, const TritonElementEvent*)
{
	ITritonClassList2* list = static_cast<ITritonClassList2*>(sink->context);
	VARIANT_BOOL replaced;
	REQUIRE(S_OK == list->Replace(CStackBSTR(L"old"), CStackBSTR(L"next"), &replaced) && replaced);
}

static void VerifyClassList (View& view, bool mixed)
{
	Element row(view.dom, L"tokens");
	TStackRef<ITritonClassList2> list;
	TStackRef<CSink> sink;
	CStackBSTR name;
	CStackBSTR token;
	LONG count;
	REQUIRE(S_OK == row.html.QueryInterface(&list));
	sink.Attach(__new CSink);
	sink->during = ReplaceClass;
	sink->context = static_cast<ITritonClassList2*>(list);
	row.Add(TritonEventClick, sink, TritonCapture | TritonIncludeSynthetic);
	REQUIRE(S_OK == row.html->click() && 1 == sink->count);
	row.Remove(TritonEventClick, sink, TritonCapture);
	REQUIRE(S_OK == list->get_length(&count) && 4 == count);
	REQUIRE(S_OK == list->item(1, &token) && !lstrcmpW(token, mixed ? L"done" : L"next"));
	REQUIRE(S_OK == row.html->get_className(&name) && !lstrcmpW(name, mixed ? L"a done b c" : L"a next b c"));
	if(mixed)
	{
		view.CheckValue(L"ordered");
		REQUIRE(S_OK == view.text->put_value(CStackBSTR(L"initial")));
	}
	else
	{
		view.CheckValue(L"initial");
		view.CheckDenied(1);
	}
	wprintf(L"PASS class list native capture, token order and script authorization\n");
}

static void ChangeClassesDuringClick (CSink* sink, const TritonElementEvent*)
{
	ITritonClassList3* list = static_cast<ITritonClassList3*>(sink->context);
	CStackBSTR ready(L"ready");
	CStackBSTR confirmed(L"confirmed");
	CStackBSTR draft(L"draft");
	CStackBSTR row(L"row");
	BSTR add[] = {ready, confirmed};
	BSTR remove[] = {draft, confirmed};
	if(1 == sink->count)
	{
		REQUIRE(S_OK == list->RemoveMany(ARRAYSIZE(remove), remove));
		REQUIRE(S_OK == list->AddMany(ARRAYSIZE(add), add));
	}
	else
	{
		BSTR blocked[] = {draft, row};
		REQUIRE(E_ACCESSDENIED == list->AddMany(ARRAYSIZE(blocked), blocked));
		REQUIRE(E_ACCESSDENIED == list->RemoveMany(ARRAYSIZE(add), add));
	}
}

static void VerifyClassBatches (View& view, bool mixed)
{
	Element line(view.dom, L"line");
	Element host(view.dom, L"markup");
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDocument2> fragment;
	TStackRef<IHTMLDOMNode> root;
	TStackRef<IHTMLDOMNode> parent;
	TStackRef<IHTMLDOMNode> node;
	TStackRef<IHTMLDOMNode> result;
	TStackRef<IHTMLElement> item;
	TStackRef<ITritonClassList3> list;
	TStackRef<CSink> sink;
	CStackBSTR row(L"row");
	CStackBSTR pending(L"pending");
	CStackBSTR draft(L"draft");
	CStackBSTR flag(L"flag");
	CStackBSTR name;
	BSTR initial[] = {row, pending};
	BSTR staged[] = {draft, flag};
	BSTR remove[] = {pending, flag};
	VARIANT missing = {0};
	REQUIRE(S_OK == view.dom.QueryInterface(&document));
	REQUIRE(S_OK == document->createElement(CStackBSTR(L"div"), &item));
	REQUIRE(S_OK == item.QueryInterface(&list));
	REQUIRE(S_OK == list->RemoveMany(ARRAYSIZE(initial), initial));
	REQUIRE(S_OK == item->getAttribute(CStackBSTR(L"class"), 0, &missing) && VT_NULL == missing.vt);
	REQUIRE(S_OK == item->put_id(CStackBSTR(L"batchRow")));
	REQUIRE(S_OK == list->AddMany(ARRAYSIZE(initial), initial));
	REQUIRE(S_OK == item.QueryInterface(&node));
	REQUIRE(S_OK == view.dom->createDocumentFragment(&fragment));
	REQUIRE(S_OK == fragment.QueryInterface(&root));
	REQUIRE(S_OK == root->appendChild(node, &result));
	result.Release();
	REQUIRE(S_OK == list->AddMany(ARRAYSIZE(staged), staged));
	REQUIRE(S_OK == list->RemoveMany(ARRAYSIZE(remove), remove));
	REQUIRE(S_OK == host.html.QueryInterface(&parent));
	REQUIRE(S_OK == parent->appendChild(root, &result));
	result.Release();
	REQUIRE(S_OK == item->get_className(&name) && !lstrcmpW(name, L"row draft"));
	name.Clear();
	sink.Attach(__new CSink);
	sink->during = ChangeClassesDuringClick;
	sink->context = static_cast<ITritonClassList3*>(list);
	line.Add(TritonEventClick, sink, TritonIncludeSynthetic);
	REQUIRE(S_OK == line.html->click() && 1 == sink->count);
	REQUIRE(S_OK == item->get_className(&name) && !lstrcmpW(name, L"row ready confirmed"));
	if(mixed)
	{
		Command(view, L"batch");
		REQUIRE(2 == sink->count);
		view.CheckValue(L"batched");
		REQUIRE(S_OK == view.text->put_value(CStackBSTR(L"initial")));
		name.Clear();
		REQUIRE(S_OK == list->item(2, &name) && !lstrcmpW(name, L"seen"));
	}
	else
	{
		view.CheckDenied(1);
	}
	line.Remove(TritonEventClick, sink);
	REQUIRE(S_OK == parent->removeChild(node, &result));
	wprintf(L"PASS class batch detached and staged edits, retained list, native callback and script boundaries\n");
}

static void VerifyStyle (View& view)
{
	Element line(view.dom, L"line");
	TStackRef<IHTMLStyle> style;
	TStackRef<IHTMLStyle> retained;
	CStackBSTR css(L"color: red !important; width: 101px");
	CStackBSTR blocked(L"background: url(https://example.invalid/blocked)");
	CStackBSTR width(L"126px");
	CStackBSTR read;
	VARIANT value = {VT_BSTR};
	VARIANT result = {0};
	VARIANT_BOOL removed;
	LONG pixels;
	REQUIRE(S_OK == line.html->get_style(&style) && style);
	REQUIRE(S_OK == style->put_cssText(css));
	REQUIRE(S_OK == line.html->get_offsetWidth(&pixels) && pixels == 101);
	REQUIRE(S_OK == line.html->get_style(&retained) && retained == static_cast<IHTMLStyle*>(style));
	value.bstrVal = width;
	REQUIRE(S_OK == style->put_width(value));
	REQUIRE(S_OK == line.html->get_offsetWidth(&pixels) && pixels == 126);
	REQUIRE(S_OK == style->get_width(&result) && result.vt == VT_BSTR && !lstrcmpW(result.bstrVal, width));
	VariantClear(&result);
	REQUIRE(S_OK == style->put_display(CStackBSTR(L"block")));
	REQUIRE(E_ACCESSDENIED == style->put_cssText(blocked));
	value.bstrVal = blocked;
	REQUIRE(E_ACCESSDENIED == line.html->setAttribute(CStackBSTR(L"style"), value, 0));
	REQUIRE(S_OK == retained->get_cssText(&read) && wcsstr(read, L"!important") && wcsstr(read, L"126px"));
	REQUIRE(S_OK == style->removeAttribute(CStackBSTR(L"width"), 0, &removed) && removed);
	REQUIRE(S_OK == style->removeAttribute(CStackBSTR(L"width"), 0, &removed) && !removed);
	WCHAR member[] = L"cssText";
	LPOLESTR names[] = {member};
	DISPID id;
	DISPPARAMS empty = {0};
	REQUIRE(S_OK == style->GetIDsOfNames(IID_NULL, names, 1, LOCALE_USER_DEFAULT, &id));
	REQUIRE(S_OK == style->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYGET, &empty, &result, NULL, NULL));
	REQUIRE(result.vt == VT_BSTR && wcsstr(result.bstrVal, L"!important") && !wcsstr(result.bstrVal, L"width"));
	VariantClear(&result);
	REQUIRE(S_OK == style->put_cssText(NULL));
	read.Clear();
	REQUIRE(S_OK == retained->get_cssText(&read) && !read.Length());
	wprintf(L"PASS DOM retained IHTMLStyle, Automation, inline CSS policy and layout\n");
}

static void VerifyStructure (View& view, bool mixed)
{
	Element destination(view.dom, L"other");
	Element line(view.dom, L"line");
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLDOMNode> parent;
	TStackRef<IHTMLDOMNode> child;
	TStackRef<IHTMLDOMNode> result;
	TStackRef<IHTMLDOMNode> old;
	TStackRef<IHTMLDOMNode> current;
	TStackRef<IHTMLElement> created;
	TStackRef<IHTMLStyle> style;
	TStackRef<IHTMLDOMNode> label;
	TStackRef<IHTMLDOMNode> input;
	Element form(view.dom, L"form");
	TStackRef<IHTMLDOMNode> fields;
	REQUIRE(S_OK == view.dom.QueryInterface(&document));
	REQUIRE(S_OK == destination.html.QueryInterface(&parent));
	REQUIRE(S_OK == line.html.QueryInterface(&child));
	REQUIRE(S_OK == line.html->get_style(&style));
	REQUIRE(S_OK == parent->appendChild(child, &result) && result == static_cast<IHTMLDOMNode*>(child));
	result.Release();
	REQUIRE(E_INVALIDARG == child->appendChild(parent, &result) && !result);
	REQUIRE(S_OK == child->get_parentNode(&current) && current == static_cast<IHTMLDOMNode*>(parent));
	REQUIRE(S_OK == document->createElement(CStackBSTR(L"span"), &created));
	REQUIRE(S_OK == created.QueryInterface(&old));
	REQUIRE(S_OK == view.dom->createTextNode(CStackBSTR(L"new"), &label));
	REQUIRE(S_OK == old->appendChild(label, &result));
	result.Release();
	VARIANT before = {VT_DISPATCH};
	before.pdispVal = child;
	REQUIRE(S_OK == parent->insertBefore(old, before, &result) && result == static_cast<IHTMLDOMNode*>(old));
	result.Release();
	REQUIRE(S_OK == parent->replaceChild(child, old, &result) && result == static_cast<IHTMLDOMNode*>(old));
	result.Release();
	REQUIRE(S_OK == parent->removeChild(child, &result) && result == static_cast<IHTMLDOMNode*>(child));
	result.Release();
	current.Release();
	REQUIRE(S_OK == child->get_parentNode(&current) && !current);
	REQUIRE(S_OK == parent->appendChild(child, &result));
	result.Release();
	REQUIRE(S_OK == style->put_visibility(CStackBSTR(L"visible")));
	Element found(view.dom, L"line");
	REQUIRE(found.html == static_cast<IHTMLElement*>(line.html));
	if(mixed)
	{
		Command(view, L"verify");
		view.CheckValue(L"same");
	}
	REQUIRE(S_OK == form.html.QueryInterface(&fields));
	REQUIRE(S_OK == view.text.QueryInterface(&input));
	REQUIRE(S_OK == view.text->put_value(CStackBSTR(L"held")));
	REQUIRE(S_OK == fields->removeChild(input, &result));
	result.Release();
	REQUIRE(S_OK == fields->appendChild(input, &result));
	view.CheckValue(L"held");
	wprintf(L"PASS DOM moves, cycle rejection, replace, removal, surviving identity, retained form value\n");
}

static void VerifyFragmentQueries (View& view, bool mixed)
{
	Element line(view.dom, L"line");
	TStackRef<IHTMLDocument2> fragment;
	TStackRef<IHTMLDocument3> ids;
	TStackRef<IDocumentSelector> query;
	TStackRef<IHTMLDOMNode> nodes;
	TStackRef<IHTMLDOMNode> original;
	TStackRef<IHTMLDOMNode> copy;
	TStackRef<IHTMLDOMNode> result;
	TStackRef<IHTMLElement> staged;
	TStackRef<IHTMLElement> found;
	TStackRef<IHTMLDOMChildrenCollection> all;
	LONG count;
	REQUIRE(S_OK == view.dom->createDocumentFragment(&fragment));
	REQUIRE(S_OK == fragment.QueryInterface(&ids));
	REQUIRE(S_OK == fragment.QueryInterface(&query));
	REQUIRE(S_OK == fragment.QueryInterface(&nodes));
	REQUIRE(S_OK == line.html.QueryInterface(&original));
	REQUIRE(S_OK == original->cloneNode(VARIANT_TRUE, &copy));
	REQUIRE(S_OK == copy.QueryInterface(&staged));
	REQUIRE(S_OK == nodes->appendChild(copy, &result));
	REQUIRE(S_OK == ids->getElementById(CStackBSTR(L"line"), &found) && found == static_cast<IHTMLElement*>(staged));
	found.Release();
	REQUIRE(S_OK == query->querySelector(CStackBSTR(L":scope, :scope > div, #text"), &found) && !found);
	REQUIRE(S_OK == query->querySelectorAll(CStackBSTR(L"#line, div > b, i"), &all));
	REQUIRE(S_OK == all->get_length(&count) && 3 == count);
	if(mixed)
	{
		Command(view, L"fragment");
		view.CheckValue(L"scoped");
		REQUIRE(S_OK == view.text->put_value(CStackBSTR(L"initial")));
	}
	else
	{
		view.CheckValue(L"initial");
		view.CheckDenied(1);
	}
	wprintf(L"PASS fragment query clone scope, script denial and authorized JS agreement\n");
}

static void EditFragmentDuringClick (CSink* sink, const TritonElementEvent*)
{
	IHTMLElement* label = static_cast<IHTMLElement*>(sink->context);
	CStackBSTR value(1 == sink->count ? L"native" : L"script");
	HRESULT expected = 1 == sink->count ? S_OK : E_ACCESSDENIED;
	REQUIRE(expected == label->put_title(value));
	REQUIRE(expected == label->put_innerText(value));
	REQUIRE(expected == label->put_innerHTML(value));
	TStackRef<IHTMLStyle> style;
	TStackRef<ITritonInlineStyle> declarations;
	REQUIRE(S_OK == label->get_style(&style));
	REQUIRE(S_OK == style.QueryInterface(&declarations));
	REQUIRE(expected == style->put_cssText(CStackBSTR(L"height:10px")));
	REQUIRE(expected == declarations->setProperty(CStackBSTR(L"width"),
		CStackBSTR(1 == sink->count ? L"81px" : L"52px"), CStackBSTR(L"important")));
	TStackRef<IHTMLDOMNode> node;
	TStackRef<IHTMLDOMNode> sibling;
	TStackRef<IHTMLElement> replace;
	REQUIRE(expected == label->insertAdjacentText(CStackBSTR(L"beforebegin"), CStackBSTR(L"<literal>")));
	REQUIRE(expected == label->insertAdjacentHTML(CStackBSTR(L"afterend"), CStackBSTR(L"<i>old</i>")));
	REQUIRE(S_OK == label->QueryInterface(&node));
	REQUIRE(S_OK == node->get_nextSibling(&sibling) && sibling);
	REQUIRE(S_OK == sibling.QueryInterface(&replace));
	REQUIRE(expected == replace->put_outerHTML(CStackBSTR(L"<b id='added'>new</b>")));
}

static void VerifyFragmentEdits (View& view, bool mixed)
{
	Element line(view.dom, L"line");
	TStackRef<IHTMLDocument2> fragment;
	TStackRef<IDocumentSelector> query;
	TStackRef<IHTMLDOMNode> root;
	TStackRef<IHTMLDOMNode> original;
	TStackRef<IHTMLDOMNode> clone;
	TStackRef<IHTMLDOMNode> result;
	TStackRef<IHTMLElement> found;
	TStackRef<IHTMLElement> nested;
	CStackBSTR text;
	REQUIRE(S_OK == view.dom->createDocumentFragment(&fragment));
	REQUIRE(S_OK == fragment.QueryInterface(&query));
	REQUIRE(S_OK == fragment.QueryInterface(&root));
	REQUIRE(S_OK == line.html.QueryInterface(&original));
	REQUIRE(S_OK == original->cloneNode(VARIANT_TRUE, &clone));
	REQUIRE(S_OK == root->appendChild(clone, &result));
	REQUIRE(S_OK == query->querySelector(CStackBSTR(L"#line > b"), &nested) && nested);
	REQUIRE(S_OK == nested->put_id(CStackBSTR(L"caption")));
	REQUIRE(S_OK == nested->put_className(CStackBSTR(L"ready")));
	REQUIRE(S_OK == nested->put_innerHTML(CStackBSTR(L"<span>old</span>")));
	REQUIRE(S_OK == query->querySelector(CStackBSTR(L"#caption.ready > span"), &found) && found);
	REQUIRE(S_OK == found->put_innerText(CStackBSTR(L"staged")));
	REQUIRE(S_OK == found->get_innerText(&text) && !lstrcmpW(text, L"staged"));
	found.Release();
	REQUIRE(S_OK == view.dom->getElementById(CStackBSTR(L"caption"), &found) && !found);
	TStackRef<CSink> sink;
	sink.Attach(__new CSink);
	sink->during = EditFragmentDuringClick;
	sink->context = static_cast<IHTMLElement*>(nested);
	line.Add(TritonEventClick, sink, TritonIncludeSynthetic);
	REQUIRE(S_OK == line.html->click() && 1 == sink->count);
	if(mixed)
	{
		Command(view, L"editFragment");
		REQUIRE(2 == sink->count);
		view.CheckValue(text);
		REQUIRE(S_OK == view.text->put_value(CStackBSTR(L"initial")));
	}
	else
	{
		view.CheckValue(L"initial");
		view.CheckDenied(1);
	}
	line.Remove(TritonEventClick, sink);
	text.Clear();
	REQUIRE(S_OK == nested->get_innerText(&text) && !lstrcmpW(text, L"native"));
	TStackRef<IHTMLStyle> style;
	CStackBSTR css;
	REQUIRE(S_OK == nested->get_style(&style));
	REQUIRE(S_OK == style->get_cssText(&css) && wcsstr(css, L"width: 81px !important"));
	REQUIRE(S_OK == query->querySelector(CStackBSTR(L"#line > #added"), &found) && found);
	text.Clear();
	REQUIRE(S_OK == found->get_innerText(&text) && !lstrcmpW(text, L"new"));
	wprintf(L"PASS fragment placement native callback and script reentry protection\n");
	wprintf(L"PASS fragment style native event, script reentry protection and authorized JS agreement\n");
	wprintf(L"PASS fragment edit cloned descendants, callbacks, script reentry and authorized JS agreement\n");
}

static void VerifyFragment (View& view)
{
	TStackRef<IHTMLDocument2> fragment;
	TStackRef<IHTMLDOMNode> nodes;
	TStackRef<IUnknown> identity;
	TStackRef<IUnknown> other;
	TStackRef<IHTMLDOMNode> first;
	TStackRef<IHTMLDOMNode> second;
	TStackRef<IHTMLDOMNode> result;
	TStackRef<IHTMLDOMNode> parent;
	TStackRef<IHTMLDOMNode> blocked;
	TStackRef<IHTMLElement> unsafe;
	Element line(view.dom, L"line");
	LONG type;
	VARIANT_BOOL has;
	REQUIRE(S_OK == line.html.QueryInterface(&parent));
	REQUIRE(S_OK == view.dom->createDocumentFragment(&fragment));
	REQUIRE(S_OK == fragment.QueryInterface(&nodes));
	REQUIRE(S_OK == nodes->get_nodeType(&type) && type == 11);
	REQUIRE(S_OK == fragment.QueryInterface(&identity));
	REQUIRE(S_OK == nodes.QueryInterface(&other) && other == static_cast<IUnknown*>(identity));
	REQUIRE(S_OK == view.dom->createTextNode(CStackBSTR(L"one"), &first));
	REQUIRE(S_OK == view.dom->createTextNode(CStackBSTR(L"two"), &second));
	REQUIRE(S_OK == nodes->appendChild(first, &result));
	result.Release();
	REQUIRE(S_OK == nodes->appendChild(second, &result));
	result.Release();
	REQUIRE(S_OK == fragment->createElement(CStackBSTR(L"span"), &unsafe));
	VARIANT code = {VT_BSTR};
	CStackBSTR text(L"blocked()");
	code.bstrVal = text;
	REQUIRE(S_OK == unsafe->setAttribute(CStackBSTR(L"onclick"), code, 0));
	REQUIRE(S_OK == unsafe.QueryInterface(&blocked));
	REQUIRE(S_OK == nodes->appendChild(blocked, &result));
	result.Release();
	REQUIRE(E_ACCESSDENIED == parent->appendChild(nodes, &result) && !result);
	REQUIRE(S_OK == first->get_parentNode(&result) && result == static_cast<IHTMLDOMNode*>(nodes));
	result.Release();
	REQUIRE(S_OK == nodes->removeChild(blocked, &result));
	result.Release();
	REQUIRE(S_OK == parent->appendChild(nodes, &result) && result == static_cast<IHTMLDOMNode*>(nodes));
	result.Release();
	REQUIRE(S_OK == nodes->hasChildNodes(&has) && !has);
	REQUIRE(S_OK == first->get_nextSibling(&result) && result == static_cast<IHTMLDOMNode*>(second));
	result.Release();
	REQUIRE(S_OK == parent->appendChild(nodes, &result));
	result.Release();
	REQUIRE(S_OK == nodes->appendChild(first, &result));
	result.Release();
	REQUIRE(S_OK == parent->appendChild(nodes, &result));
	wprintf(L"PASS DOM reusable fragment, common identity, atomic mixed rejection and ordered splice\n");
}

static void VerifyMarkup (View& view)
{
	Element host(view.dom, L"markup");
	Element table(view.dom, L"rows");
	CStackBSTR read;
	CStackBSTR after;
	REQUIRE(S_OK == table.html->put_innerHTML(CStackBSTR(L"<tr><td>cell</td></tr>")));
	REQUIRE(S_OK == table.html->get_innerHTML(&read) && wcsstr(read, L"<td>cell</td>"));
	REQUIRE(S_OK == host.html->put_innerHTML(CStackBSTR(L"<span id='slot'>C</span>")));
	Element slot(view.dom, L"slot");
	REQUIRE(S_OK == slot.html->insertAdjacentHTML(CStackBSTR(L"beforebegin"), CStackBSTR(L"A")));
	REQUIRE(S_OK == slot.html->insertAdjacentHTML(CStackBSTR(L"afterbegin"), CStackBSTR(L"B")));
	REQUIRE(S_OK == slot.html->insertAdjacentHTML(CStackBSTR(L"beforeend"), CStackBSTR(L"D")));
	REQUIRE(S_OK == slot.html->insertAdjacentHTML(CStackBSTR(L"afterend"), CStackBSTR(L"E")));
	read.Clear();
	REQUIRE(S_OK == host.html->get_innerText(&read) && !lstrcmpW(read, L"ABCDE"));
	read.Clear();
	REQUIRE(S_OK == host.html->get_innerHTML(&read));
	static const PCWSTR invalid[] =
	{
		L"<b>half</b><script>bad()</script>", L"<img src='blocked.png'>", L"<iframe></iframe>",
		L"<b onclick='bad()'>bad</b>", L"<input type=password>", L"<div style='background:url(bad)'></div>"
	};
	for(UINT i = 0; i < ARRAYSIZE(invalid); ++i)
	{
		REQUIRE(E_ACCESSDENIED == slot.html->put_outerHTML(CStackBSTR(invalid[i])));
		REQUIRE(E_ACCESSDENIED == host.html->put_innerHTML(CStackBSTR(invalid[i])));
	}
	REQUIRE(S_OK == host.html->get_innerHTML(&after) && !lstrcmpW(read, after));
	REQUIRE(E_INVALIDARG == slot.html->insertAdjacentHTML(CStackBSTR(L"replace"), NULL));
	REQUIRE(S_OK == slot.html->put_outerHTML(CStackBSTR(L"<b id='slot'>X</b><i>Y</i>")));
	Element replacement(view.dom, L"slot");
	REQUIRE(replacement.html != static_cast<IHTMLElement*>(slot.html));
	read.Clear();
	REQUIRE(S_OK == slot.html->get_innerText(&read) && !lstrcmpW(read, L"BCD"));
	read.Clear();
	REQUIRE(S_OK == host.html->get_innerText(&read) && !lstrcmpW(read, L"AXYE"));
	REQUIRE(S_OK == host.html->put_innerHTML(NULL));
	read.Clear();
	REQUIRE(S_OK == host.html->get_innerHTML(&read) && !read.Length());
	wprintf(L"PASS DOM table context, inner, outer, adjacent HTML and atomic inert policy\n");
}

// No script block and no permission request. Both event adapters use the
// same DOM dispatcher. Only the native adapter exists in this process.
static void ProgrammaticDialog (IClassFactory* factory)
{
	View view(factory);
	view.Load(SLP(FORM "<dialog id='prompt'><button type='button'>OK</button></dialog>"));
	Element prompt(view.dom, L"prompt");
	Element button(view.dom, L"reset");
	TStackRef<ITritonHtmlDialogElement> dialog;
	TStackRef<IUnknown> first;
	TStackRef<IUnknown> second;
	TStackRef<CSink> before;
	TStackRef<CSink> filtered;
	TStackRef<CSink> cancel;
	TStackRef<CSink> toggle;
	TStackRef<CSink> closed;
	TStackRef<CSink> entered;
	TStackRef<CSink> restored;
	VARIANT_BOOL state;
	CStackBSTR read;
	CStackBSTR original(L"original");
	CStackBSTR chosen(L"chosen");
	CStackBSTR empty(L"");
	REQUIRE(E_NOINTERFACE == button.html.QueryInterface(&dialog) && !dialog);
	REQUIRE(S_OK == prompt.html->QueryInterface(IID_ITritonHtmlDialogElement, reinterpret_cast<void**>(&dialog)));
	REQUIRE(S_OK == prompt.html.QueryInterface(&first));
	REQUIRE(S_OK == dialog.QueryInterface(&second) && first == static_cast<IUnknown*>(second));
	before.Attach(__new CSink(TritonPreventDefault));
	filtered.Attach(__new CSink);
	cancel.Attach(__new CSink(TritonPreventDefault));
	toggle.Attach(__new CSink);
	closed.Attach(__new CSink);
	entered.Attach(__new CSink);
	restored.Attach(__new CSink);
	prompt.Add(TritonEventFocusIn, entered, TritonIncludeSynthetic);
	button.Add(TritonEventFocus, restored, TritonIncludeSynthetic);
	prompt.Add(TritonEventBeforeToggle, filtered);
	prompt.Add(TritonEventBeforeToggle, before, TritonIncludeSynthetic);
	prompt.Add(TritonEventCancel, cancel, TritonIncludeSynthetic);
	prompt.Add(TritonEventToggle, toggle);
	prompt.Add(TritonEventClose, closed);
	REQUIRE(S_OK == dialog->put_returnValue(original));
	REQUIRE(S_FALSE == dialog->ShowModal());
	REQUIRE(before->count == 1 && !filtered->count && before->origin == TritonOriginSynthetic);
	REQUIRE((before->state & TritonCancelable) && !(before->state & TritonTrusted));
	REQUIRE(S_OK == dialog->get_open(&state) && !state);
	before->actions = 0;
	button.Focus();
	UINT priorFocus = restored->count;
	REQUIRE(S_OK == dialog->ShowModal());
	REQUIRE(entered->count);
	REQUIRE(S_OK == dialog->get_open(&state) && state);
	REQUIRE(S_OK == dialog->get_modal(&state) && state);
	REQUIRE(S_FALSE == dialog->ShowModal() && E_UNEXPECTED == dialog->Show());
	REQUIRE(!toggle->count);
	Pump();
	REQUIRE(toggle->count == 1 && toggle->origin == TritonOriginNative);
	REQUIRE(S_FALSE == dialog->RequestClose(chosen));
	REQUIRE(cancel->count == 1 && cancel->origin == TritonOriginSynthetic && !closed->count);
	REQUIRE(S_OK == dialog->get_returnValue(&read) && !lstrcmpW(read, original));
	REQUIRE(S_OK == dialog->Close(NULL));
	REQUIRE(!closed->count && cancel->count == 1);
	REQUIRE(restored->count == priorFocus + 1);
	Pump();
	REQUIRE(closed->count == 1 && closed->origin == TritonOriginNative && !filtered->count);
	read.Clear();
	REQUIRE(S_OK == dialog->get_returnValue(&read) && !lstrcmpW(read, original));
	REQUIRE(S_OK == dialog->Show());
	REQUIRE(S_OK == dialog->get_modal(&state) && !state);
	cancel->actions = 0;
	REQUIRE(S_OK == dialog->RequestClose(chosen));
	read.Clear();
	REQUIRE(S_OK == dialog->get_returnValue(&read) && !lstrcmpW(read, chosen));
	Pump();
	REQUIRE(closed->count == 2);
	UINT calls = before->count;
	REQUIRE(S_OK == dialog->put_open(VARIANT_TRUE));
	REQUIRE(S_OK == dialog->put_open(VARIANT_FALSE));
	Pump();
	REQUIRE(before->count == calls && closed->count == 2);
	REQUIRE(S_OK == dialog->Show());
	REQUIRE(empty && S_OK == dialog->Close(empty));
	read.Clear();
	REQUIRE(S_OK == dialog->get_returnValue(&read) && !read.Length());
	Pump();
	view.CheckDenied(0);
	Change change = {&view, &button, filtered, closed};
	before->context = &change;
	before->during = Reload;
	REQUIRE(E_ABORT == dialog->ShowModal());
	REQUIRE(FAILED(dialog->Show()));
	view.CheckDenied(0);
	wprintf(L"PASS DOM dialog without script, modal focus restoration, modeless, synthetic opt-in, cancellation, queued events, results, reload\n");
}

static void SnapshotDuringSubmit (CSink* sink, const TritonElementEvent* info)
{
	TStackRef<ITritonFormDataSource> source;
	TStackRef<ITritonFormDataSnapshot> snapshot;
	CStackBSTR name;
	CStackBSTR value;
	DWORD kind;
	LONG count;
	REQUIRE(S_OK == info->target->QueryInterface(IID_PPV_ARGS(&source)));
	REQUIRE(S_OK == source->GetFormDataSnapshot(info->submitter, &snapshot));
	REQUIRE(S_OK == snapshot->get_length(&count) && 2 == count);
	REQUIRE(S_OK == snapshot->GetEntry(1, &name, &value, &kind));
	REQUIRE(TritonFormDataText == kind && !lstrcmpW(name, L"message"));
	REQUIRE(!lstrcmpW(value, static_cast<PCWSTR>(sink->context)));
}

static void VerifySnapshotCallback (View& view, bool mixed)
{
	Element form(view.dom, L"form");
	Element submit(view.dom, L"submit");
	TStackRef<ITritonHtmlFormElement> commands;
	TStackRef<CSink> sink;
	WCHAR native[] = L"native";
	WCHAR script[] = L"script";
	REQUIRE(S_OK == form.html.QueryInterface(&commands));
	REQUIRE(S_OK == view.text->put_name(CStackBSTR(L"message")));
	REQUIRE(S_OK == view.text->put_value(CStackBSTR(L"native")));
	if(mixed)
	{
		Command(view, L"snapshot");
		view.CheckValue(L"script");
	}
	sink.Attach(__new CSink(TritonPreventDefault));
	sink->submitter = submit.html;
	sink->during = SnapshotDuringSubmit;
	sink->context = mixed ? script : native;
	form.Add(TritonEventSubmit, sink, TritonIncludeSynthetic);
	REQUIRE(S_FALSE == commands->RequestSubmit(submit.html) && 1 == sink->count);
	form.Remove(TritonEventSubmit, sink);
	view.CheckValue(mixed ? script : native);
	wprintf(L"PASS snapshot in cancelable native submit callback and script interface isolation\n");
}

static void SetNativeError (CSink* sink, const TritonElementEvent*)
{
	ITritonCustomValidity* field = static_cast<ITritonCustomValidity*>(sink->context);
	if(1 == sink->count)
	{
		REQUIRE(S_OK == field->SetCustomValidity(CStackBSTR(L"Private host error")));
	}
	else
	{
		REQUIRE(E_ACCESSDENIED == field->SetCustomValidity(NULL));
	}
}

static void CheckFieldFocus (IHTMLDocument2* document, Element& expected)
{
	TStackRef<IHTMLElement> active;
	REQUIRE(S_OK == document->get_activeElement(&active));
	REQUIRE(active == static_cast<IHTMLElement*>(expected.html));
}

struct FieldGuard
{
	ITritonControlValidity2* field;
	ITritonHtmlFormElement* form;
};

static void ReenterField (CSink* sink, const TritonElementEvent*)
{
	FieldGuard* guard = static_cast<FieldGuard*>(sink->context);
	VARIANT_BOOL valid = VARIANT_TRUE;
	REQUIRE(HRESULT_FROM_WIN32(ERROR_BUSY) == guard->field->ReportControlValidity(&valid) && !valid);
	if(guard->form)
	{
		REQUIRE(HRESULT_FROM_WIN32(ERROR_BUSY) == guard->form->CheckValidity(&valid) && !valid);
		REQUIRE(S_FALSE == guard->form->RequestSubmit(NULL));
	}
}

static void CheckFromClick (CSink* sink, const TritonElementEvent*)
{
	ITritonControlValidity2* field = static_cast<ITritonControlValidity2*>(sink->context);
	VARIANT_BOOL valid = VARIANT_TRUE;
	if(1 == sink->count)
	{
		REQUIRE(S_OK == field->CheckControlValidity(&valid) && !valid);
	}
	else
	{
		// This click was raised by the authorized script's invalid listener.
		REQUIRE(E_ACCESSDENIED == field->CheckControlValidity(&valid) && !valid);
		valid = VARIANT_TRUE;
		REQUIRE(E_ACCESSDENIED == field->ReportControlValidity(&valid) && !valid);
	}
}

static void ChangeInvalidField (CSink* sink, const TritonElementEvent* info)
{
	TStackRef<IHTMLInputElement> input;
	REQUIRE(S_OK == info->target->QueryInterface(IID_IHTMLInputElement, reinterpret_cast<void**>(&input)));
	if(1 == sink->count)
	{
		REQUIRE(S_OK == input->put_disabled(VARIANT_TRUE));
	}
	else if(2 == sink->count)
	{
		REQUIRE(S_OK == input->put_value(CStackBSTR(L"fixed")));
	}
	else
	{
		TStackRef<IHTMLDOMNode> node;
		TStackRef<IHTMLDOMNode> removed;
		REQUIRE(S_OK == input.QueryInterface(&node));
		REQUIRE(S_OK == node->removeNode(VARIANT_TRUE, &removed));
	}
}

static void VerifyFieldCommands (View& view, bool mixed)
{
	static const char page[] = FORM
		"<form id='steps'><input id='first' required><input id='next' required></form>"
		"<input id='solo' required><button type='button' id='check'>Check</button>"
		"<dialog id='modal'><button type='button' id='inside'>OK</button></dialog>"
		"<script>var first=document.getElementById('first');"
		"first.addEventListener('invalid',function(e){"
		"if(typeof first.CheckControlValidity==='undefined'&&typeof first.ReportControlValidity==='undefined'"
		"&&!e.bubbles&&e.cancelable&&!e.isTrusted){document.getElementById('other').click();}"
		"e.preventDefault();});</script>";
	view.Load(SLP(page), mixed);
	Element start(view.dom, L"text");
	Element form(view.dom, L"steps");
	Element first(view.dom, L"first");
	Element next(view.dom, L"next");
	Element solo(view.dom, L"solo");
	Element button(view.dom, L"check");
	Element relay(view.dom, L"other");
	TStackRef<IHTMLDocument2> document;
	TStackRef<ITritonControlValidity2> field;
	TStackRef<ITritonControlValidity2> sibling;
	TStackRef<ITritonControlValidity2> standalone;
	TStackRef<ITritonHtmlFormElement> owner;
	TStackRef<CSink> target;
	TStackRef<CSink> other;
	TStackRef<CSink> outside;
	TStackRef<CSink> capture;
	TStackRef<CSink> unexpected;
	TStackRef<CSink> click;
	VARIANT_BOOL valid;
	REQUIRE(S_OK == view.dom.QueryInterface(&document));
	REQUIRE(S_OK == first.html.QueryInterface(&field));
	REQUIRE(S_OK == next.html.QueryInterface(&sibling));
	REQUIRE(S_OK == solo.html.QueryInterface(&standalone));
	REQUIRE(S_OK == form.html.QueryInterface(&owner));
	target.Attach(__new CSink);
	other.Attach(__new CSink);
	outside.Attach(__new CSink);
	capture.Attach(__new CSink);
	unexpected.Attach(__new CSink);
	click.Attach(__new CSink);
	first.Add(TritonEventInvalid, target, TritonIncludeSynthetic);
	next.Add(TritonEventInvalid, other, TritonIncludeSynthetic);
	solo.Add(TritonEventInvalid, outside, TritonIncludeSynthetic);
	form.Add(TritonEventInvalid, capture, TritonCapture | TritonIncludeSynthetic);
	form.Add(TritonEventInvalid, unexpected, TritonIncludeSynthetic);
	first.Add(TritonEventInvalid, unexpected);
	form.Add(TritonEventSubmit, unexpected, TritonIncludeSynthetic);
	form.Add(TritonEventFormData, unexpected, TritonIncludeSynthetic);
	click->context = static_cast<ITritonControlValidity2*>(field);
	click->during = CheckFromClick;
	button.Add(TritonEventClick, click, TritonIncludeSynthetic);
	relay.Add(TritonEventClick, click, TritonIncludeSynthetic);
	start.Focus();
	REQUIRE(S_OK == button.html->click());
	REQUIRE(1 == target->count && !other->count && !outside->count && !unexpected->count);
	REQUIRE(1 == capture->count && TritonPhaseCapture == capture->phase && capture->order < target->order);
	REQUIRE(TritonPhaseTarget == target->phase && TritonOriginSynthetic == target->origin);
	REQUIRE(TritonCancelable == (target->state & (TritonCancelable | TritonBubbles | TritonTrusted)));
	CheckFieldFocus(document, start);
	target->actions = mixed ? 0 : TritonPreventDefault;
	REQUIRE(S_OK == field->ReportControlValidity(&valid) && !valid);
	CheckFieldFocus(document, start);
	REQUIRE(2 == target->count && !other->count && !outside->count && !unexpected->count);
	REQUIRE(click->count == (mixed ? 3u : 1u));
	button.Remove(TritonEventClick, click);
	relay.Remove(TritonEventClick, click);
	wprintf(L"PASS field commands single target, capture, cancellation, native callback and script boundary\n");
	if(!mixed)
	{
		view.CheckDenied(1);
		FieldGuard owned = {sibling, owner};
		FieldGuard unowned = {standalone, NULL};
		target->actions = 0;
		target->context = &owned;
		target->during = ReenterField;
		first.Add(TritonEventFocus, target, TritonIncludeSynthetic);
		REQUIRE(S_OK == field->ReportControlValidity(&valid) && !valid);
		CheckFieldFocus(document, first);
		REQUIRE(4 == target->count && TritonEventFocus == target->kind && !other->count);
		first.Remove(TritonEventFocus, target);
		start.Focus();
		target->actions = TritonPreventDefault;
		REQUIRE(S_OK == owner->ReportValidity(&valid) && !valid);
		CheckFieldFocus(document, next);
		REQUIRE(5 == target->count && 1 == other->count && !outside->count && !unexpected->count);
		target->during = NULL;
		outside->context = &unowned;
		outside->during = ReenterField;
		REQUIRE(S_OK == standalone->ReportControlValidity(&valid) && !valid);
		CheckFieldFocus(document, solo);
		REQUIRE(1 == outside->count && 5 == target->count && 1 == other->count);
		Element modal(view.dom, L"modal");
		Element inside(view.dom, L"inside");
		TStackRef<ITritonHtmlDialogElement> dialog;
		REQUIRE(S_OK == modal.html.QueryInterface(&dialog));
		REQUIRE(S_OK == dialog->ShowModal());
		inside.Focus();
		REQUIRE(S_OK == standalone->ReportControlValidity(&valid) && !valid);
		CheckFieldFocus(document, inside);
		REQUIRE(S_OK == dialog->Close(NULL));
		wprintf(L"PASS field commands modal focus, owner and unowned recursion guards, form fallback and no submission\n");

		start.Focus();
		TStackRef<IHTMLInputElement> input;
		TStackRef<ITritonCustomValidity> custom;
		REQUIRE(S_OK == solo.html.QueryInterface(&input));
		REQUIRE(S_OK == solo.html.QueryInterface(&custom));
		outside->count = 0;
		outside->during = ChangeInvalidField;
		REQUIRE(S_OK == standalone->ReportControlValidity(&valid) && !valid);
		REQUIRE(S_OK == standalone->CheckControlValidity(&valid) && valid);
		CheckFieldFocus(document, start);
		REQUIRE(S_OK == input->put_disabled(VARIANT_FALSE));
		REQUIRE(S_OK == standalone->ReportControlValidity(&valid) && !valid);
		REQUIRE(S_OK == standalone->CheckControlValidity(&valid) && valid);
		CheckFieldFocus(document, start);
		REQUIRE(S_OK == custom->SetCustomValidity(CStackBSTR(L"Unavailable")));
		REQUIRE(E_ABORT == standalone->ReportControlValidity(&valid) && !valid);
		REQUIRE(3 == outside->count && FAILED(standalone->CheckControlValidity(&valid)) && !valid);
		CheckFieldFocus(document, start);

		Element reset(view.dom, L"reset");
		Change change = {&view, &reset, NULL, other};
		target->actions = 0;
		target->context = &change;
		target->during = Reload;
		valid = VARIANT_TRUE;
		REQUIRE(E_ABORT == field->ReportControlValidity(&valid) && !valid);
		REQUIRE(FAILED(field->CheckControlValidity(&valid)) && !valid);
		view.CheckValue(L"replacement");
		wprintf(L"PASS field commands callback disable, correction, custom error, removal and reload\n");
	}
}

static void VerifyCustomValidity (View& view, bool mixed)
{
	Element line(view.dom, L"line");
	TStackRef<ITritonCustomValidity> field;
	TStackRef<CSink> sink;
	CStackBSTR message;
	REQUIRE(S_OK == view.text.QueryInterface(&field));
	sink.Attach(__new CSink);
	sink->during = SetNativeError;
	sink->context = static_cast<ITritonCustomValidity*>(field);
	line.Add(TritonEventClick, sink, TritonIncludeSynthetic);
	REQUIRE(S_OK == line.html->click() && 1 == sink->count);
	if(mixed)
	{
		Command(view, L"custom");
		REQUIRE(2 == sink->count);
		view.CheckValue(L"invalid");
	}
	REQUIRE(S_OK == field->GetCustomValidity(&message) && !lstrcmpW(message, L"Private host error"));
	REQUIRE(S_OK == field->SetCustomValidity(NULL));
	line.Remove(TritonEventClick, sink);
	wprintf(L"PASS custom validity native callback, selector state, private message and script boundary\n");
}

static void VerifyGroupAccessibility (View& view)
{
	view.Load(SLP("<!doctype html><select id='list' size='3'><option>A</option><option>B</option>"
		"<option>C</option><option>D</option><optgroup id='group' label='Warm'><option id='red'>Red</option></optgroup></select>"
		"<select><option id='blue' selected>Blue</option></select><input id='text'>"));
	Element group(view.dom, L"group");
	Element red(view.dom, L"red");
	Element blue(view.dom, L"blue");
	TStackRef<IHTMLOptionElement3> caption;
	TStackRef<IHTMLOptionElement3> dropdown;
	REQUIRE(S_OK == red.html.QueryInterface(&caption));
	REQUIRE(S_OK == blue.html.QueryInterface(&dropdown));
	CStackBSTR disabled(L"disabled");
	VARIANT value = {VT_BSTR};
	VARIANT option = {VT_I4};
	VARIANT child = {VT_I4};
	VARIANT_BOOL removed;
	child.lVal = 1;
	option.lVal = 5;
	Element list(view.dom, L"list");
	view.Key(list, VK_END);
	HWND window = view.Control();
	for(UINT pass = 0; pass < 3; ++pass)
	{
		if(1 == pass)
		{
			REQUIRE(S_OK == caption->put_label(CStackBSTR(L"Scarlet")));
			REQUIRE(S_OK == dropdown->put_label(CStackBSTR(L"Azure")));
			REQUIRE(S_OK == group.html->setAttribute(disabled, value, 0));
		}
		else if(2 == pass)
		{
			CStackBSTR label(L"label");
			REQUIRE(S_OK == group.html->removeAttribute(disabled, 0, &removed) && removed);
			REQUIRE(S_OK == red.html->removeAttribute(label, 0, &removed) && removed);
			REQUIRE(S_OK == blue.html->removeAttribute(label, 0, &removed) && removed);
		}
		SendMessageW(window, WM_PAINT, 0, 0);
		TStackRef<IAccessible> root;
		TStackRef<IDispatch> first;
		TStackRef<IAccessible> select;
		CStackBSTR name;
		VARIANT state = {0};
		REQUIRE(S_OK == AccessibleObjectFromWindow(window, static_cast<DWORD>(OBJID_CLIENT), IID_IAccessible,
			reinterpret_cast<void**>(&root)));
		REQUIRE(S_OK == root->get_accChild(child, &first) && first);
		REQUIRE(S_OK == first.QueryInterface(&select));
		REQUIRE(S_OK == select->get_accName(option, &name) && !lstrcmpW(name, 1 == pass ? L"Scarlet" : L"Red"));
		VARIANT picker = {VT_I4};
		picker.lVal = 2;
		name.Clear();
		REQUIRE(S_OK == root->get_accValue(picker, &name) && !lstrcmpW(name, 1 == pass ? L"Azure" : L"Blue"));
		REQUIRE(S_OK == select->get_accState(option, &state) && VT_I4 == state.vt);
		REQUIRE((state.lVal & STATE_SYSTEM_SELECTED) && !!(state.lVal & STATE_SYSTEM_UNAVAILABLE) == (1 == pass));
		VariantClear(&state);
		LONG x;
		LONG y;
		LONG width;
		LONG height;
		REQUIRE(S_OK == select->accLocation(&x, &y, &width, &height, option));
		REQUIRE(width > 0 && height > 0);
	}
	view.Key(list, VK_HOME);
	view.Key(list, VK_END);
	TStackRef<IHTMLSelectElement> choices;
	LONG selected;
	REQUIRE(S_OK == list.html.QueryInterface(&choices));
	REQUIRE(S_OK == choices->get_selectedIndex(&selected) && 4 == selected);
	wprintf(L"PASS option label accessible list and dropdown captions, restored text, scrolling and keyboard\n");
	wprintf(L"PASS group attributes scrolled option stays visible, selected and accessible with inherited disabling\n");
}

struct GroupCallback
{
	IHTMLSelectElement* select;
	IHTMLElement* group;
	IHTMLDOMNode* parent;
	IHTMLDOMNode* node;
	IHTMLOptionElement3* option;
};

static void EditGroupDuringClick (CSink* sink, const TritonElementEvent*)
{
	GroupCallback& edit = *static_cast<GroupCallback*>(sink->context);
	VARIANT empty = {0};
	CStackBSTR label(L"label");
	CStackBSTR disabled(L"disabled");
	CStackBSTR heading(1 == sink->count ? L"Native" : L"Script");
	VARIANT value = {VT_BSTR};
	value.bstrVal = heading;
	if(1 == sink->count)
	{
		REQUIRE(S_OK == edit.select->add(edit.group, empty));
		REQUIRE(S_OK == edit.option->put_label(CStackBSTR(L"Member")));
		REQUIRE(S_OK == edit.group->setAttribute(label, value, 0));
		value.bstrVal = NULL;
		REQUIRE(S_OK == edit.group->setAttribute(disabled, value, 0));
	}
	else
	{
		TStackRef<IHTMLDOMNode> result;
		VARIANT_BOOL removed = VARIANT_TRUE;
		TStackRef<IHTMLElement> member;
		REQUIRE(S_OK == edit.option->QueryInterface(&member));
		REQUIRE(E_ACCESSDENIED == edit.option->put_label(heading));
		REQUIRE(E_ACCESSDENIED == member->setAttribute(label, value, 0));
		REQUIRE(E_ACCESSDENIED == member->removeAttribute(label, 0, &removed) && !removed);
		REQUIRE(E_ACCESSDENIED == edit.group->setAttribute(label, value, 0));
		REQUIRE(E_ACCESSDENIED == edit.group->removeAttribute(disabled, 0, &removed) && !removed);
		REQUIRE(E_ACCESSDENIED == edit.select->add(edit.group, empty));
		REQUIRE(FAILED(edit.parent->removeChild(edit.node, &result)) && !result);
	}
}

static void VerifyOptionGroups (View& view, bool mixed)
{
	Element line(view.dom, L"line");
	Element list(view.dom, L"sizes");
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLSelectElement> select;
	TStackRef<IHTMLElement> group;
	TStackRef<IHTMLDOMNode> parent;
	TStackRef<IHTMLDOMNode> node;
	TStackRef<IHTMLDOMNode> result;
	TStackRef<CSink> sink;
	LONG length;
	REQUIRE(S_OK == view.dom.QueryInterface(&document));
	REQUIRE(S_OK == document->createElement(CStackBSTR(L"optgroup"), &group));
	REQUIRE(S_OK == group->put_innerHTML(CStackBSTR(L"<option>B</option>")));
	REQUIRE(S_OK == group.QueryInterface(&node));
	REQUIRE(S_OK == list.html.QueryInterface(&select));
	REQUIRE(S_OK == list.html.QueryInterface(&parent));
	TStackRef<IHTMLDOMNode> member;
	TStackRef<IHTMLOptionElement3> option;
	REQUIRE(S_OK == node->get_firstChild(&member) && member);
	REQUIRE(S_OK == member.QueryInterface(&option));
	GroupCallback edit = {select, group, parent, node, option};
	sink.Attach(__new CSink);
	sink->during = EditGroupDuringClick;
	sink->context = &edit;
	line.Add(TritonEventClick, sink, TritonIncludeSynthetic);
	REQUIRE(S_OK == line.html->click() && 1 == sink->count);
	if(mixed)
	{
		Command(view, L"groups");
		REQUIRE(2 == sink->count);
		view.CheckValue(L"grouped");
		REQUIRE(S_OK == view.text->put_value(CStackBSTR(L"initial")));
	}
	else
	{
		view.CheckDenied(1);
	}
	line.Remove(TritonEventClick, sink);
	VARIANT attr = {0};
	CStackBSTR caption;
	REQUIRE(S_OK == option->get_label(&caption) && !lstrcmpW(caption, L"Member"));
	wprintf(L"PASS option label native callback, script reads and blocked script reentry\n");
	REQUIRE(S_OK == group->getAttribute(CStackBSTR(L"label"), 0, &attr));
	REQUIRE(VT_BSTR == attr.vt && !lstrcmpW(attr.bstrVal, L"Native"));
	VariantClear(&attr);
	REQUIRE(S_OK == group->getAttribute(CStackBSTR(L"disabled"), 0, &attr) && VT_BSTR == attr.vt);
	VariantClear(&attr);
	wprintf(L"PASS group attributes native callback and script permission boundaries\n");
	REQUIRE(S_OK == select->get_length(&length) && 2 == length);
	REQUIRE(S_OK == parent->removeChild(node, &result) && result == static_cast<IHTMLDOMNode*>(node));
	REQUIRE(S_OK == select->get_length(&length) && 1 == length);
	wprintf(L"PASS option group native callback, script reentry and live DOM agreement\n");
}

static void SetSelectSize (CSink* sink, const TritonElementEvent*)
{
	IHTMLSelectElement* select = static_cast<IHTMLSelectElement*>(sink->context);
	HRESULT hr = select->put_size(1 == sink->count ? 3 : 5);
	REQUIRE((1 == sink->count ? S_OK : E_ACCESSDENIED) == hr);
}

static void VerifyNativeMotion (View& view, bool mixed)
{
	Element row(view.dom, L"motion");
	TStackRef<IHTMLElement2> geometry;
	TStackRef<IHTMLRect> rect;
	TStackRef<CSink> sink;
	POINT at;
	REQUIRE(S_OK == row.html.QueryInterface(&geometry));
	REQUIRE(S_OK == geometry->getBoundingClientRect(&rect));
	REQUIRE(S_OK == rect->get_left(&at.x) && S_OK == rect->get_top(&at.y));
	sink.Attach(__new CSink);
	sink->target = row.html;
	row.Add(TritonEventPointerEnter, sink);
	row.Add(TritonEventPointerMove, sink);
	row.Add(TritonEventPointerLeave, sink);
	HWND control = view.Control();
	SendMessageW(control, WM_MOUSEMOVE, 0, MAKELPARAM(at.x + 4, at.y + 4));
	REQUIRE(2 == sink->count && TritonEventPointerMove == sink->kind);
	REQUIRE(TritonOriginPointer == sink->origin && !(sink->state & TritonCancelable));
	SendMessageW(control, WM_MOUSELEAVE, 0, 0);
	REQUIRE(3 == sink->count && TritonEventPointerLeave == sink->kind);
	row.Remove(TritonEventPointerEnter, sink);
	row.Remove(TritonEventPointerMove, sink);
	row.Remove(TritonEventPointerLeave, sink);
	if(mixed)
	{
		view.CheckValue(L"moved");
		REQUIRE(S_OK == view.text->put_value(CStackBSTR(L"initial")));
	}
	else
	{
		view.CheckValue(L"initial");
		view.CheckDenied(1);
	}
	wprintf(L"PASS pointer motion original sink and script authorization\n");

	TStackRef<CSink> open;
	open.Attach(__new CSink);
	open->target = row.html;
	open->current = row.html;
	row.Add(TritonEventDoubleClick, open);
	LPARAM point = MAKELPARAM(at.x + 4, at.y + 4);
	SendMessageW(control, WM_LBUTTONDOWN, MK_LBUTTON, point);
	SendMessageW(control, WM_LBUTTONUP, 0, point);
	SendMessageW(control, WM_LBUTTONDBLCLK, MK_LBUTTON, point);
	REQUIRE(!open->count);
	SendMessageW(control, WM_LBUTTONUP, 0, point);
	REQUIRE(1 == open->count && TritonEventDoubleClick == open->kind && TritonPhaseTarget == open->phase);
	REQUIRE(TritonOriginPointer == open->origin && (open->state & TritonTrusted));
	REQUIRE((open->state & TritonBubbles) && (open->state & TritonCancelable));
	REQUIRE(!!(open->state & TritonDefaultPrevented) == mixed);
	row.Remove(TritonEventDoubleClick, open);
	if(mixed)
	{
		view.CheckValue(L"opened");
		REQUIRE(S_OK == view.text->put_value(CStackBSTR(L"initial")));
	}
	else
	{
		view.CheckValue(L"initial");
		view.CheckDenied(1);
	}
	wprintf(L"PASS double click original sink, trusted target and authorized script cancellation\n");
}

class CPageInteropSink : public CBaseUnknown, public ITritonDocumentEventSink
{
public:
	UINT calls;
	bool canceled;
	bool cancelKey;

	CPageInteropSink () : calls(0), canceled(false), cancelKey(false)
	{
	}

	IMP_BASE_UNKNOWN

	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonDocumentEventSink)
	END_UNK_MAP

	IFACEMETHODIMP OnDocumentEvent (const TritonDocumentEvent* info, const TritonElementEventDetails* data, DWORD* actions)
	{
		if(TritonEventKeyDown == info->kind)
		{
			CStackBSTR tag;
			REQUIRE(S_OK == info->target->get_tagName(&tag) && !lstrcmpiW(tag, L"BODY"));
			REQUIRE(TritonOriginKeyboard == info->origin && (data->available & TritonHasKey) && VK_F8 == data->virtualKey);
			if(!calls && cancelKey)
			{
				*actions = TritonPreventDefault;
			}
		}
		else
		{
			REQUIRE(TritonEventClick == info->kind && TritonOriginSynthetic == info->origin);
		}
		canceled = (info->state & TritonDefaultPrevented) != 0;
		if(!calls)
		{
			REQUIRE(TritonScopeDocument == info->scope && TritonPhaseCapture == info->phase && !canceled);
		}
		else
		{
			REQUIRE(TritonScopeWindow == info->scope && TritonPhaseBubble == info->phase);
		}
		++calls;
		return S_OK;
	}
};

static void VerifyPageKeys (View& view, bool mixed)
{
	TStackRef<ITritonDocumentEvents> events;
	TStackRef<CPageInteropSink> sink;
	sink.Attach(__new CPageInteropSink);
	REQUIRE(S_OK == view.dom.QueryInterface(&events));
	HWND window = view.Control();
	// Activate through the ordinary input path on empty page space.
	SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(620, 360));
	SendMessageW(window, WM_LBUTTONUP, 0, MAKELPARAM(620, 360));
	REQUIRE(window == GetFocus());
	REQUIRE(S_OK == events->AddEventListener(TritonScopeDocument, TritonEventKeyDown, sink, TritonCapture));
	REQUIRE(S_OK == events->AddEventListener(TritonScopeWindow, TritonEventKeyDown, sink, 0));
	SendMessageW(window, WM_KEYDOWN, VK_F8, 0x00420001);
	SendMessageW(window, WM_KEYUP, VK_F8, 0xc0420001);
	REQUIRE(2 == sink->calls && mixed == sink->canceled);
	view.CheckValue(mixed ? L"script" : L"initial");
	sink->calls = 0;
	sink->cancelKey = true;
	SendMessageW(window, WM_KEYDOWN, VK_F8, 0x00420001);
	SendMessageW(window, WM_KEYUP, VK_F8, 0xc0420001);
	REQUIRE(2 == sink->calls && sink->canceled);
	view.CheckValue(mixed ? L"native" : L"initial");
	REQUIRE(S_OK == events->RemoveEventListener(TritonScopeDocument, TritonEventKeyDown, sink, TritonCapture));
	REQUIRE(S_OK == events->RemoveEventListener(TritonScopeWindow, TritonEventKeyDown, sink, 0));
	if(mixed)
	{
		REQUIRE(S_OK == view.text->put_value(CStackBSTR(L"initial")));
	}
	else
	{
		view.CheckDenied(1);
	}
	wprintf(L"PASS page keys document capture, window bubble and script authorization with shared cancellation\n");
}

static void VerifyPageInterop (View& view, bool mixed)
{
	Element row(view.dom, L"motion");
	TStackRef<ITritonDocumentEvents> events;
	TStackRef<CPageInteropSink> sink;
	sink.Attach(__new CPageInteropSink);
	REQUIRE(S_OK == view.dom.QueryInterface(&events));
	REQUIRE(S_OK == events->AddEventListener(TritonScopeDocument, TritonEventClick, sink, TritonCapture | TritonIncludeSynthetic));
	REQUIRE(S_OK == events->AddEventListener(TritonScopeWindow, TritonEventClick, sink, TritonIncludeSynthetic));
	REQUIRE((mixed ? S_FALSE : S_OK) == row.html->click());
	REQUIRE(2 == sink->calls && mixed == sink->canceled);
	REQUIRE(S_OK == events->RemoveEventListener(TritonScopeDocument, TritonEventClick, sink, TritonCapture));
	REQUIRE(S_OK == events->RemoveEventListener(TritonScopeWindow, TritonEventClick, sink, 0));
	view.CheckValue(mixed ? L"seen" : L"initial");
	if(mixed)
	{
		REQUIRE(S_OK == view.text->put_value(CStackBSTR(L"initial")));
	}
	else
	{
		view.CheckDenied(1);
	}
	wprintf(L"PASS document events native capture and window bubble share authorized script cancellation\n");
}

static void VerifySelectSize (View& view, bool mixed)
{
	Element line(view.dom, L"line");
	Element list(view.dom, L"sizes");
	TStackRef<IHTMLSelectElement> select;
	TStackRef<CSink> sink;
	LONG rows;
	REQUIRE(S_OK == list.html.QueryInterface(&select));
	sink.Attach(__new CSink);
	sink->during = SetSelectSize;
	sink->context = static_cast<IHTMLSelectElement*>(select);
	line.Add(TritonEventClick, sink, TritonIncludeSynthetic);
	REQUIRE(S_OK == line.html->click() && 1 == sink->count);
	REQUIRE(S_OK == select->get_size(&rows) && 3 == rows);
	if(mixed)
	{
		Command(view, L"sizes");
		REQUIRE(2 == sink->count);
		view.CheckValue(L"3");
		REQUIRE(S_OK == select->get_size(&rows) && 3 == rows);
	}
	line.Remove(TritonEventClick, sink);
	wprintf(L"PASS select size native callback, reflected attribute and script write isolation\n");
}

static void SetLiveLimit (CSink* sink, const TritonElementEvent*)
{
	ITritonControlConstraints* rules = static_cast<ITritonControlConstraints*>(sink->context);
	HRESULT hr = rules->put_maxLength(20);
	REQUIRE((1 == sink->count ? S_OK : E_ACCESSDENIED) == hr);
}

static void VerifyNativeBoundaries (IClassFactory* factory)
{
	View owner(factory);
	View foreign(factory);
	owner.Load(SLP(FORM "<div id='output'>authored</div><select id='sizes'><option id='choice'>A</option></select>"));
	foreign.Load(SLP(FORM));
	Element output(owner.dom, L"output");
	Element foreignField(foreign.dom, L"text");
	VARIANT_BOOL hit;
	TStackRef<IHTMLElement2> focus;
	REQUIRE(S_OK == output.html->contains(foreignField.html, &hit) && !hit);
	REQUIRE(S_OK == output.html.QueryInterface(&focus));
	REQUIRE(S_OK == focus->put_tabIndex(4));
	TStackRef<IHTMLDOMNode> parent;
	TStackRef<IHTMLDOMNode> child;
	TStackRef<IHTMLDOMNode> outsider;
	TStackRef<IHTMLDOMNode> result;
	TStackRef<IHTMLDOMTextNode> text;
	TStackRef<IHTMLStyle> style;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<IHTMLDocument2> edit;
	CStackBSTR original;
	CStackBSTR after;
	CStackBSTR value(L"changed");
	REQUIRE(S_OK == owner.dom.QueryInterface(&persist));
	REQUIRE(S_OK == owner.dom.QueryInterface(&edit));
	REQUIRE(S_OK == owner.Source(&original));
	REQUIRE(S_OK == output.html.QueryInterface(&parent));
	REQUIRE(S_OK == output.html->get_style(&style));
	TStackRef<ITritonClassList> classes;
	TStackRef<ITritonInlineStyle> declarations;
	TStackRef<ITritonClassList2> list;
	REQUIRE(S_OK == output.html.QueryInterface(&classes));
	REQUIRE(S_OK == classes.QueryInterface(&list));
	TStackRef<ITritonClassList3> batch;
	BSTR tokens[] = {value};
	REQUIRE(S_OK == list.QueryInterface(&batch));
	TStackRef<ITritonAttributeSource> attributes;
	TStackRef<ITritonAttributeNameSnapshot> savedNames;
	TStackRef<ITritonAttributeNameSnapshot> blockedNames;
	REQUIRE(S_OK == output.html.QueryInterface(&attributes));
	REQUIRE(S_OK == attributes->GetAttributeNames(&savedNames));
	REQUIRE(S_OK == style.QueryInterface(&declarations));
	REQUIRE(S_OK == foreign.dom->createTextNode(value, &outsider));
	REQUIRE(E_INVALIDARG == parent->appendChild(outsider, &result) && !result);
	REQUIRE(S_OK == parent->get_firstChild(&child) && child);
	REQUIRE(S_OK == child.QueryInterface(&text));

	// The text fits before escaping. Serialized live markup exceeds 8 MiB.
	const UINT count = 2 * 1024 * 1024;
	CStackBSTR large;
	large.Attach(SysAllocStringLen(NULL, count));
	REQUIRE(large);
	for(UINT i = 0; i < count; ++i)
	{
		static_cast<BSTR>(large)[i] = L'<';
	}
	REQUIRE(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) == text->put_data(large));
	REQUIRE(S_OK == text->get_data(&after) && !lstrcmpW(after, L"authored"));
	after.Clear();
	REQUIRE(S_OK == text->put_data(value));
	REQUIRE(S_OK == owner.Source(&after) && !lstrcmpW(original, after));
	REQUIRE(S_FALSE == persist->IsDirty());
	TStackRef<ITritonControlConstraints> rules;
	REQUIRE(S_OK == owner.text.QueryInterface(&rules));
	REQUIRE(S_OK == rules->put_required(VARIANT_TRUE));
	Element form(owner.dom, L"form");
	Element foreignSubmit(foreign.dom, L"submit");
	TStackRef<ITritonFormDataSource> source;
	TStackRef<ITritonFormDataSnapshot> retained;
	TStackRef<ITritonFormDataSnapshot> rejected;
	REQUIRE(S_OK == form.html.QueryInterface(&source));
	REQUIRE(E_INVALIDARG == source->GetFormDataSnapshot(foreignSubmit.html, &rejected) && !rejected);
	REQUIRE(S_OK == source->GetFormDataSnapshot(NULL, &retained));
	TStackRef<ITritonCustomValidity> custom;
	CStackBSTR message;
	TStackRef<ITritonControlValidity2> fieldCommands;
	VARIANT_BOOL fieldValid = VARIANT_TRUE;
	REQUIRE(S_OK == owner.text.QueryInterface(&fieldCommands));
	REQUIRE(S_OK == owner.text.QueryInterface(&custom));
	REQUIRE(S_OK == custom->SetCustomValidity(value));
	Element sizes(owner.dom, L"sizes");
	TStackRef<IHTMLSelectElement> select;
	LONG rows;
	REQUIRE(S_OK == sizes.html.QueryInterface(&select));
	REQUIRE(S_OK == select->put_size(3));
	TStackRef<IHTMLDocument2> fragment;
	TStackRef<IHTMLDocument3> fragmentIds;
	TStackRef<IDocumentSelector> fragmentQuery;
	TStackRef<IHTMLElement> match;
	TStackRef<IHTMLDOMChildrenCollection> matches;
	REQUIRE(S_OK == owner.dom->createDocumentFragment(&fragment));
	REQUIRE(S_OK == fragment.QueryInterface(&fragmentIds));
	REQUIRE(S_OK == fragment.QueryInterface(&fragmentQuery));
	REQUIRE(S_OK == fragmentQuery->querySelector(CStackBSTR(L"*"), &match) && !match);
	TStackRef<IHTMLElement> staged;
	TStackRef<IHTMLDOMNode> rootNode;
	TStackRef<IHTMLDOMNode> stagedNode;
	TStackRef<IHTMLDOMNode> stagedText;
	REQUIRE(S_OK == fragment->createElement(CStackBSTR(L"div"), &staged));
	REQUIRE(S_OK == staged.QueryInterface(&stagedNode));
	REQUIRE(S_OK == fragment.QueryInterface(&rootNode));
	REQUIRE(S_OK == rootNode->appendChild(stagedNode, &result));
	result.Release();
	REQUIRE(E_INVALIDARG == stagedNode->appendChild(outsider, &result) && !result);
	REQUIRE(S_OK == staged->put_title(value));
	REQUIRE(S_OK == staged->put_innerText(value));
	TStackRef<IHTMLStyle> stagedStyle;
	TStackRef<ITritonInlineStyle> stagedDeclarations;
	REQUIRE(S_OK == staged->get_style(&stagedStyle));
	REQUIRE(S_OK == stagedStyle.QueryInterface(&stagedDeclarations));
	REQUIRE(S_OK == stagedStyle->put_cssText(CStackBSTR(L"height:11px")));
	REQUIRE(S_OK == stagedNode->get_firstChild(&stagedText) && stagedText);
	TStackRef<IHTMLDocument2> foreignDoc;
	TStackRef<IHTMLElement> group;
	TStackRef<IHTMLDOMNode> listNode;
	TStackRef<IHTMLDOMNode> groupNode;
	VARIANT append = {0};
	REQUIRE(S_OK == foreign.dom.QueryInterface(&foreignDoc));
	REQUIRE(S_OK == foreignDoc->createElement(CStackBSTR(L"optgroup"), &group));
	REQUIRE(E_INVALIDARG == select->add(group, append));
	group.Release();
	REQUIRE(S_OK == edit->createElement(CStackBSTR(L"optgroup"), &group));
	REQUIRE(S_OK == select->add(group, append));
	REQUIRE(S_OK == sizes.html.QueryInterface(&listNode));
	REQUIRE(S_OK == group.QueryInterface(&groupNode));
	Element choice(owner.dom, L"choice");
	TStackRef<IHTMLOptionElement3> caption;
	CStackBSTR stale;
	REQUIRE(S_OK == choice.html.QueryInterface(&caption));
	REQUIRE(S_OK == caption->put_label(value));
	REQUIRE(S_OK == edit->put_designMode(CStackBSTR(L"On")));
	REQUIRE(FAILED(caption->get_label(&stale)) && !stale);
	REQUIRE(FAILED(caption->put_label(value)));
	REQUIRE(FAILED(group->setAttribute(CStackBSTR(L"label"), append, 0)));
	REQUIRE(FAILED(group->removeAttribute(CStackBSTR(L"disabled"), 0, &hit)));
	REQUIRE(FAILED(select->add(group, append)));
	REQUIRE(FAILED(listNode->removeChild(groupNode, &result)) && !result);
	REQUIRE(FAILED(staged->put_title(value)));
	REQUIRE(FAILED(staged->put_innerText(value)));
	REQUIRE(FAILED(stagedStyle->put_cssText(NULL)));
	REQUIRE(FAILED(stagedDeclarations->setProperty(CStackBSTR(L"height"), NULL, NULL)));
	REQUIRE(FAILED(staged->put_innerHTML(value)));
	REQUIRE(FAILED(staged->insertAdjacentText(CStackBSTR(L"beforebegin"), value)));
	REQUIRE(FAILED(staged->insertAdjacentHTML(CStackBSTR(L"afterbegin"), value)));
	REQUIRE(FAILED(staged->put_outerHTML(value)));
	REQUIRE(FAILED(stagedNode->removeChild(stagedText, &result)) && !result);
	REQUIRE(FAILED(fragmentQuery->querySelector(CStackBSTR(L"*"), &match)) && !match);
	REQUIRE(FAILED(fragmentQuery->querySelectorAll(CStackBSTR(L"*"), &matches)) && !matches);
	REQUIRE(FAILED(fragmentIds->getElementById(CStackBSTR(L"output"), &match)) && !match);
	REQUIRE(FAILED(select->get_size(&rows)) && !rows);
	REQUIRE(FAILED(select->put_size(5)));
	select.Release();
	Element designSelect(owner.dom, L"sizes");
	REQUIRE(S_OK == designSelect.html.QueryInterface(&select));
	REQUIRE(FAILED(select->add(group, append)));
	REQUIRE(FAILED(select->get_size(&rows)) && !rows);
	REQUIRE(FAILED(select->put_size(5)));
	REQUIRE(FAILED(custom->GetCustomValidity(&message)) && !message);
	REQUIRE(FAILED(custom->SetCustomValidity(NULL)));
	REQUIRE(FAILED(fieldCommands->ReportControlValidity(&fieldValid)) && !fieldValid);
	fieldCommands.Release();
	custom.Release();
	REQUIRE(FAILED(source->GetFormDataSnapshot(NULL, &rejected)) && !rejected);
	source.Release();
	Element designForm(owner.dom, L"form");
	REQUIRE(S_OK == designForm.html.QueryInterface(&source));
	REQUIRE(FAILED(source->GetFormDataSnapshot(NULL, &rejected)) && !rejected);
	LONG entries;
	REQUIRE(S_OK == retained->get_length(&entries) && entries == 1);
	REQUIRE(FAILED(rules->put_required(VARIANT_FALSE)));
	rules.Release();
	Element designField(owner.dom, L"text");
	REQUIRE(S_OK == designField.html.QueryInterface(&fieldCommands));
	fieldValid = VARIANT_TRUE;
	REQUIRE(FAILED(fieldCommands->CheckControlValidity(&fieldValid)) && !fieldValid);
	REQUIRE(S_OK == designField.html.QueryInterface(&custom));
	REQUIRE(FAILED(custom->GetCustomValidity(&message)) && !message);
	REQUIRE(FAILED(custom->SetCustomValidity(value)));
	REQUIRE(S_OK == designField.html.QueryInterface(&rules));
	REQUIRE(FAILED(rules->put_minLength(2)));
	REQUIRE(FAILED(style->put_display(CStackBSTR(L"none"))));
	REQUIRE(FAILED(classes->Add(value)));
	REQUIRE(FAILED(batch->AddMany(ARRAYSIZE(tokens), tokens)));
	REQUIRE(FAILED(batch->RemoveMany(0, NULL)));
	VARIANT_BOOL replaced = VARIANT_TRUE;
	REQUIRE(FAILED(list->get_length(&entries)) && !entries);
	REQUIRE(FAILED(list->item(0, &message)) && !message);
	REQUIRE(FAILED(list->Replace(value, value, &replaced)) && !replaced);
	REQUIRE(FAILED(declarations->setProperty(CStackBSTR(L"display"), CStackBSTR(L"none"), NULL)));
	REQUIRE(FAILED(text->put_data(NULL)));
	Element restored(owner.dom, L"output");
	REQUIRE(FAILED(attributes->GetAttributeNames(&blockedNames)) && !blockedNames);
	attributes.Release();
	REQUIRE(S_OK == restored.html.QueryInterface(&attributes));
	REQUIRE(FAILED(attributes->GetAttributeNames(&blockedNames)) && !blockedNames);
	CStackBSTR tabName;
	REQUIRE(S_OK == savedNames->get_length(&entries) && 2 == entries);
	REQUIRE(S_OK == savedNames->item(1, &tabName) && !lstrcmpW(tabName, L"tabindex"));
	REQUIRE(FAILED(output.html->click()) && FAILED(restored.html->click()));
	REQUIRE(FAILED(focus->put_tabIndex(5)));
	focus.Release();
	REQUIRE(S_OK == restored.html.QueryInterface(&focus));
	REQUIRE(FAILED(focus->put_tabIndex(5)));
	VARIANT tab = {0};
	REQUIRE(S_OK == restored.html->getAttribute(CStackBSTR(L"tabindex"), 0, &tab) && VT_NULL == tab.vt);
	VariantClear(&tab);
	after.Clear();
	REQUIRE(S_OK == restored.html->get_innerText(&after) && !lstrcmpW(after, L"authored"));
	batch.Release();
	REQUIRE(S_OK == restored.html.QueryInterface(&batch));
	REQUIRE(FAILED(batch->AddMany(ARRAYSIZE(tokens), tokens)));
	REQUIRE(FAILED(batch->RemoveMany(ARRAYSIZE(tokens), tokens)));
	REQUIRE(S_OK == restored.html->put_className(value));
	REQUIRE(S_OK == persist->IsDirty());
	VARIANT_BOOL done;
	REQUIRE(S_OK == edit->execCommand(CStackBSTR(L"Undo"), VARIANT_FALSE, VARIANT(), &done) && done);
	after.Clear();
	Element undone(owner.dom, L"output");
	REQUIRE(S_OK == undone.html->get_className(&after) && !after.Length());
	owner.CheckDenied(0);
	foreign.CheckDenied(0);
	wprintf(L"PASS DOM foreign owner, projection rollback, stale references, authored restoration and Design Undo\n");
}

class CViewCapture : public CBaseUnknown, public ITritonDocumentEventSink
{
public:
	UINT count;
	DWORD scope;
	DWORD kind;

	explicit CViewCapture (DWORD eventKind = TritonEventScroll) : count(0), scope(0), kind(eventKind)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonDocumentEventSink)
	END_UNK_MAP

	IFACEMETHODIMP OnDocumentEvent (const TritonDocumentEvent* info, const TritonElementEventDetails* details, DWORD*)
	{
		REQUIRE(kind == info->kind && TritonPhaseCapture == info->phase);
		REQUIRE(info->target && info->currentTarget && !details->available);
		REQUIRE(!(info->state & (TritonCancelable | TritonBubbles | TritonDefaultPrevented)));
		REQUIRE(info->scope == static_cast<DWORD>(count % 2 ? TritonScopeDocument : TritonScopeWindow));
		scope = info->scope;
		++count;
		return S_OK;
	}
};

static void ScrollAgain (CSink* sink, const TritonElementEvent* info)
{
	TStackRef<IHTMLElement2> target;
	LONG y;
	REQUIRE(S_OK == info->target->QueryInterface(IID_IHTMLElement2, reinterpret_cast<void**>(&target)));
	REQUIRE(S_OK == target->get_scrollTop(&y));
	if(1 == sink->count)
	{
		REQUIRE(50 == y);
		REQUIRE(S_OK == target->put_scrollTop(75));
		Pump();
		REQUIRE(1 == sink->count);
	}
	else
	{
		REQUIRE(2 == sink->count && 75 == y);
	}
}

static void RestorePane (CSink* sink, const TritonElementEvent*)
{
	REQUIRE(S_OK == static_cast<IHTMLElement2*>(sink->context)->put_scrollLeft(0));
}

static void VerifyScrollNotifications (View& view, bool mixed)
{
	static const char page[] = "<!doctype html><html id='root'><style>body{margin:0}"
		"#pane{width:180px;height:100px;overflow:scroll}#pane.flat{overflow:visible}"
		".big{width:2400px;height:2400px}</style>"
		"<div id='wrap'><div id='pane'><div id='inside' class='big'>Inside</div></div></div>"
		"<div id='extent' class='big'>Outside</div><input id='text' value='initial'>"
		"<script>var pane=document.getElementById('pane'),hits=0;"
		"function note(){document.getElementById('text').value=String(++hits);}"
		"pane.addEventListener('scroll',note);document.addEventListener('scroll',note);"
		"window.addEventListener('scroll',note);"
		"function tritonCommand(x){if(x==='move'){pane.scrollTop=12;return;}"
		"pane.dispatchEvent(new Event('scroll'));document.dispatchEvent(new Event('scroll'));"
		"window.dispatchEvent(new Event('scroll'));}</script></html>";
	view.Load(SLP(page), mixed);
	Element root(view.dom, L"root");
	Element pane(view.dom, L"pane");
	Element wrap(view.dom, L"wrap");
	Element inside(view.dom, L"inside");
	Element extent(view.dom, L"extent");
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLWindow2> window;
	TStackRef<IHTMLElement2> viewport;
	TStackRef<IHTMLElement2> box;
	TStackRef<ITritonDocumentEvents> events;
	TStackRef<CViewCapture> pageSink;
	TStackRef<CSink> outer;
	TStackRef<CSink> inner;
	TStackRef<CSink> capture;
	TStackRef<CSink> bubble;
	TStackRef<CSink> input;
	TStackRef<CSink> once;
	TStackRef<CSink> again;
	TStackRef<ITritonAuthoredMarkup> source;
	TStackRef<IPersistStreamInit> persist;
	CStackBSTR before;
	CStackBSTR original;
	CStackBSTR after;
	CStackBSTR saved;
	VARIANT_BOOL enabled;
	LONG x;
	LONG y;
	const DWORD flags = TritonCapture | TritonIncludeSynthetic;
	HWND hwnd = view.Control();
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	REQUIRE(S_OK == view.dom.QueryInterface(&document));
	REQUIRE(S_OK == view.dom.QueryInterface(&source));
	REQUIRE(S_OK == view.dom.QueryInterface(&persist));
	REQUIRE(S_OK == source->CopyAuthoredMarkup(&before, &original));
	REQUIRE(S_OK == document->get_parentWindow(&window));
	REQUIRE(S_OK == root.html.QueryInterface(&viewport));
	REQUIRE(S_OK == pane.html.QueryInterface(&box));
	REQUIRE(S_OK == view.dom.QueryInterface(&events));
	pageSink.Attach(__new CViewCapture);
	outer.Attach(__new CSink);
	inner.Attach(__new CSink);
	capture.Attach(__new CSink(TritonPreventDefault));
	bubble.Attach(__new CSink);
	input.Attach(__new CSink);
	once.Attach(__new CSink);
	outer->target = root.html;
	inner->target = pane.html;
	capture->target = pane.html;
	REQUIRE(S_OK == events->AddEventListener(TritonScopeWindow, TritonEventScroll, pageSink, flags));
	REQUIRE(S_OK == events->AddEventListener(TritonScopeDocument, TritonEventScroll, pageSink, flags));
	root.Add(TritonEventScroll, outer, TritonIncludeSynthetic);
	pane.Add(TritonEventScroll, inner, TritonIncludeSynthetic);
	pane.Add(TritonEventScroll, input);
	pane.Add(TritonEventScroll, once, TritonOnce | TritonIncludeSynthetic);
	wrap.Add(TritonEventScroll, capture, flags);
	wrap.Add(TritonEventScroll, bubble, TritonIncludeSynthetic);
	if(mixed)
	{
		Command(view, L"dispatch");
		Pump();
		view.CheckValue(L"3");
		REQUIRE(!pageSink->count && !inner->count && !once->count);
		Command(view, L"move");
		REQUIRE(!inner->count);
		Pump();
		REQUIRE(1 == inner->count && 1 == once->count && !input->count);
		REQUIRE(TritonOriginSynthetic == inner->origin && !(inner->state & TritonTrusted));
		REQUIRE(S_OK == box->get_scrollTop(&y) && 12 == y);
		REQUIRE(S_OK == window->scrollBy(8, 16));
		Pump();
		REQUIRE(1 == outer->count && 4 == pageSink->count);
		view.CheckValue(L"3");
		wprintf(L"PASS scroll events separate script dispatch, actual movement and native-only delivery\n");
		return;
	}
	view.CheckDenied(1);
	REQUIRE(S_OK == window->scrollTo(3, 7));
	REQUIRE(S_OK == window->scrollBy(5, 9));
	REQUIRE(S_OK == box->put_scrollTop(24));
	REQUIRE(S_OK == box->put_scrollLeft(13));
	REQUIRE(!outer->count && !inner->count && !capture->count && !pageSink->count);
	Pump();
	REQUIRE(1 == outer->count && 1 == inner->count && 1 == once->count && !input->count);
	REQUIRE(4 == pageSink->count && TritonScopeDocument == pageSink->scope);
	REQUIRE(1 == capture->count && !bubble->count && capture->order < inner->order);
	REQUIRE(TritonPhaseCapture == capture->phase && TritonPhaseTarget == inner->phase);
	REQUIRE(TritonOriginSynthetic == inner->origin && !inner->state && !outer->state);
	REQUIRE(S_OK == viewport->get_scrollLeft(&x) && 8 == x);
	REQUIRE(S_OK == viewport->get_scrollTop(&y) && 16 == y);
	REQUIRE(S_OK == box->get_scrollTop(&y) && 24 == y);
	REQUIRE(S_OK == box->get_scrollLeft(&x) && 13 == x);
	REQUIRE(S_OK == window->scrollBy(0, 0));
	REQUIRE(S_OK == box->put_scrollTop(24));
	REQUIRE(S_OK == box->put_scrollLeft(19));
	REQUIRE(S_OK == box->put_scrollLeft(13));
	Pump();
	REQUIRE(4 == pageSink->count && 1 == inner->count && 1 == outer->count);
	wprintf(L"PASS scroll events root and overflow targets, capture, synthetic opt-in, coalescing and no-ops\n");

	REQUIRE(S_OK == window->scrollTo(0, 0));
	REQUIRE(S_OK == box->put_scrollTop(0));
	Pump();
	POINT overPane = {20, 20};
	POINT overPage = {320, 160};
	REQUIRE(ClientToScreen(hwnd, &overPane) && ClientToScreen(hwnd, &overPage));
	UINT lines = 3;
	SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
	if(lines)
	{
		SendMessageW(hwnd, WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA), MAKELPARAM(overPane.x, overPane.y));
		Pump();
		REQUIRE(1 == input->count && 3 == inner->count && 2 == outer->count);
		REQUIRE(TritonOriginPointer == input->origin && TritonTrusted == input->state);
		SendMessageW(hwnd, WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA), MAKELPARAM(overPage.x, overPage.y));
		Pump();
		REQUIRE(3 == outer->count && 3 == inner->count && TritonOriginPointer == outer->origin);
		REQUIRE(S_OK == window->scrollTo(0, 0));
		Pump();
		REQUIRE(S_OK == box->put_scrollTop(1));
		SendMessageW(hwnd, WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA), MAKELPARAM(overPane.x, overPane.y));
		Pump();
		REQUIRE(4 == inner->count && 1 == input->count && TritonOriginSynthetic == inner->origin);
	}
	REQUIRE(1 == once->count && !bubble->count);
	REQUIRE(S_FALSE == pane.events->RemoveEventListener(TritonEventScroll, once, 0));
	wprintf(L"PASS scroll events independent wheel routing, mixed origins and once removal\n");

	again.Attach(__new CSink);
	again->during = ScrollAgain;
	pane.Add(TritonEventScroll, again, TritonIncludeSynthetic);
	REQUIRE(S_OK == box->put_scrollTop(50));
	Pump();
	REQUIRE(2 == again->count);
	pane.Remove(TritonEventScroll, again);
	REQUIRE(S_OK == box->put_scrollTop(LONG_MAX));
	REQUIRE(S_OK == window->scrollTo(LONG_MAX, LONG_MAX));
	Pump();
	UINT count = pageSink->count;
	REQUIRE(S_OK == window->scrollBy(LONG_MAX, LONG_MAX));
	REQUIRE(S_OK == box->put_scrollTop(LONG_MAX));
	Pump();
	REQUIRE(count == pageSink->count);
	REQUIRE(S_OK == inside.html->put_className(CStackBSTR(L"small")));
	REQUIRE(S_OK == extent.html->put_className(CStackBSTR(L"small")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	REQUIRE(count == pageSink->count);
	Pump();
	REQUIRE(count + 4 == pageSink->count);
	REQUIRE(S_OK == viewport->get_scrollTop(&y) && !y);
	REQUIRE(S_OK == box->get_scrollTop(&y) && !y);
	wprintf(L"PASS scroll events deferred listener writes, clamping and live layout shrink\n");

	REQUIRE(S_OK == inside.html->put_className(CStackBSTR(L"big")));
	REQUIRE(S_OK == box->put_scrollLeft(30));
	Pump();
	REQUIRE(count + 6 == pageSink->count);
	REQUIRE(S_OK == box->get_scrollLeft(&x) && 30 == x);
	REQUIRE(S_OK == box->put_scrollLeft(0));
	Pump();
	// The first target's listener undoes the second target's pending move.
	REQUIRE(S_OK == extent.html->put_className(CStackBSTR(L"big")));
	outer->context = static_cast<IHTMLElement2*>(box);
	outer->during = RestorePane;
	count = pageSink->count;
	REQUIRE(S_OK == window->scrollBy(9, 0));
	REQUIRE(S_OK == box->put_scrollLeft(25));
	Pump();
	outer->during = NULL;
	REQUIRE(S_OK == viewport->get_scrollLeft(&x) && 9 == x);
	REQUIRE(S_OK == box->get_scrollLeft(&x) && !x);
	REQUIRE(count + 2 == pageSink->count);

	count = pageSink->count;
	REQUIRE(S_OK == box->put_scrollTop(10));
	REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"flat")));
	REQUIRE(S_OK == box->get_scrollTop(&y) && !y);
	Pump();
	REQUIRE(count == pageSink->count);
	wprintf(L"PASS scroll events horizontal moves, cross-target restoration and loss of overflow before delivery\n");

	REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"")));
	REQUIRE(S_OK == box->put_scrollTop(20));
	REQUIRE(S_OK == box->get_scrollTop(&y) && 20 == y);
	count = pageSink->count;
	REQUIRE(S_OK == wrap.html->put_innerHTML(CStackBSTR(L"<div id='pane'>New</div>")));
	Pump();
	REQUIRE(count == pageSink->count);
	REQUIRE(S_OK == source->CopyAuthoredMarkup(&after, &saved));
	REQUIRE(!lstrcmpW(before, after) && !lstrcmpW(original, saved));
	REQUIRE(S_FALSE == persist->IsDirty());
	REQUIRE(S_OK == document->queryCommandEnabled(CStackBSTR(L"Undo"), &enabled) && !enabled);
	REQUIRE(S_OK == document->queryCommandEnabled(CStackBSTR(L"Redo"), &enabled) && !enabled);
	view.CheckDenied(1);
	wprintf(L"PASS scroll events discard replaced targets, scripting denied, clean authored source and history\n");

	REQUIRE(S_OK == window->scrollTo(0, 25));
	REQUIRE(S_OK == viewport->get_scrollTop(&y) && 25 == y);
	view.Close();
	Pump();
	REQUIRE(count == pageSink->count);
	wprintf(L"PASS scroll events discard pending notifications on control teardown\n");
}

class CDetailsSink : public CBaseUnknown, public ITritonElementEventSink2
{
public:
	UINT count;
	BOOL before;
	BOOL after;

	CDetailsSink () : count(0), before(FALSE), after(FALSE)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonElementEventSink)
		UNK_INTERFACE(ITritonElementEventSink2)
	END_UNK_MAP

	IFACEMETHODIMP OnElementEvent (const TritonElementEvent*, DWORD*)
	{
		return E_UNEXPECTED;
	}

	IFACEMETHODIMP OnElementEvent2 (const TritonElementEvent* info, const TritonElementEventDetails* details, DWORD*)
	{
		REQUIRE(TritonEventToggle == info->kind && TritonPhaseTarget == info->phase);
		REQUIRE(TritonOriginNative == info->origin && !(info->state & (TritonCancelable | TritonBubbles)));
		REQUIRE(info->target == info->currentTarget && (details->available & TritonHasToggle));
		before = details->oldOpen;
		after = details->newOpen;
		++count;
		return S_OK;
	}
};

static void CheckDetailsOpen (ITritonHtmlDetailsElement* details, bool expected)
{
	TStackRef<IHTMLElement> element;
	VARIANT_BOOL open;
	VARIANT attribute = {0};
	REQUIRE(S_OK == details->get_open(&open) && open == (expected ? VARIANT_TRUE : VARIANT_FALSE));
	REQUIRE(S_OK == details->QueryInterface(&element));
	REQUIRE(S_OK == element->getAttribute(CStackBSTR(L"open"), 0, &attribute));
	REQUIRE(attribute.vt == (expected ? VT_BSTR : VT_NULL));
	VariantClear(&attribute);
}

static void CheckDetailsAccessibility (HWND window, bool expanded)
{
	TStackRef<IAccessible> root;
	TStackRef<IDispatch> child;
	TStackRef<IAccessible> group;
	VARIANT first = {VT_I4};
	VARIANT state = {0};
	first.lVal = 1;
	SendMessageW(window, WM_PAINT, 0, 0);
	REQUIRE(S_OK == AccessibleObjectFromWindow(window, static_cast<DWORD>(OBJID_CLIENT), IID_IAccessible,
		reinterpret_cast<void**>(&root)));
	// The first details group exposes the summary as its first child.
	REQUIRE(S_OK == root->get_accChild(first, &child) && child);
	REQUIRE(S_OK == child.QueryInterface(&group));
	REQUIRE(S_OK == group->get_accState(first, &state) && VT_I4 == state.vt);
	REQUIRE((state.lVal & (STATE_SYSTEM_EXPANDED | STATE_SYSTEM_COLLAPSED)) ==
		(expanded ? STATE_SYSTEM_EXPANDED : STATE_SYSTEM_COLLAPSED));
	VariantClear(&state);
}

static void OpenDetails (CSink* sink, const TritonElementEvent*)
{
	ITritonHtmlDetailsElement* item = static_cast<ITritonHtmlDetailsElement*>(sink->context);
	REQUIRE(S_OK == item->put_open(VARIANT_TRUE));
}

static void DenyDetailsReentry (CSink* sink, const TritonElementEvent*)
{
	ITritonHtmlDetailsElement* item = static_cast<ITritonHtmlDetailsElement*>(sink->context);
	REQUIRE(E_ACCESSDENIED == item->put_open(VARIANT_FALSE));
}

static void VerifyDetailsState (View& view, bool mixed)
{
	static const char page[] = "<!doctype html><details id='a' name='pair' open><summary id='heading'>First</summary>"
		"<button id='inside' type='button'>Focus</button><div style='height:60px'>A</div></details>"
		"<details id='b' name='pair' open><summary id='label'>Second</summary>B</details>"
		"<details id='plain'>No summary</details><div id='command'>Restore</div><input id='text'>"
		"<dialog id='modal'><details id='peer' name='pair'>Blocked</details>"
		"<details id='local'>Local</details></dialog>"
		"<script>function tritonCommand(x){var b=document.getElementById('b');"
		"if(x==='open')b.open=true;if(x==='close')b.open=false;"
		"if(x==='click')document.getElementById('command').click();"
		"document.getElementById('text').value=b.open?'open':'closed';}</script>";
	view.Load(SLP(page), mixed);
	Element a(view.dom, L"a");
	Element b(view.dom, L"b");
	Element heading(view.dom, L"heading");
	Element label(view.dom, L"label");
	Element command(view.dom, L"command");
	TStackRef<ITritonHtmlDetailsElement> first;
	TStackRef<ITritonHtmlDetailsElement> second;
	TStackRef<CDetailsSink> left;
	TStackRef<CDetailsSink> right;
	TStackRef<CSink> cancel;
	TStackRef<CSink> callback;
	REQUIRE(S_OK == a.html.QueryInterface(&first));
	REQUIRE(S_OK == b.html.QueryInterface(&second));
	left.Attach(__new CDetailsSink);
	right.Attach(__new CDetailsSink);
	cancel.Attach(__new CSink(TritonPreventDefault));
	callback.Attach(__new CSink);
	callback->context = static_cast<ITritonHtmlDetailsElement*>(second);
	callback->during = mixed ? DenyDetailsReentry : OpenDetails;
	command.Add(TritonEventClick, callback, TritonIncludeSynthetic);
	label.Add(TritonEventClick, cancel, TritonIncludeSynthetic);
	a.Add(TritonEventToggle, left);
	b.Add(TritonEventToggle, right);
	// Both have authored open attributes. Only the first is effectively open.
	CheckDetailsOpen(first, true);
	CheckDetailsOpen(second, false);
	if(mixed)
	{
		REQUIRE(S_OK == second->put_open(VARIANT_TRUE));
		Pump();
		Command(view, L"click");
		view.CheckValue(L"open");
		REQUIRE(1 == callback->count && 1 == left->count && 1 == right->count);
		Command(view, L"close");
		Pump();
		CheckDetailsOpen(second, false);
		Command(view, L"open");
		Command(view, L"open");
		Pump();
		CheckDetailsOpen(second, true);
		REQUIRE(3 == right->count && !cancel->count);
		TritonScriptStatus status;
		REQUIRE(S_OK == view.session->ReadScriptStatus(&status) && 1 == status.scripts && !status.exceptions);
		wprintf(L"PASS details state shared with authorized JS, repeated setters and denied native reentry\n");
		return;
	}

	TStackRef<IHTMLDocument2> document;
	TStackRef<ITritonAuthoredMarkup> source;
	TStackRef<IPersistStreamInit> persist;
	CStackBSTR before;
	CStackBSTR original;
	CStackBSTR after;
	CStackBSTR saved;
	VARIANT_BOOL enabled;
	LONG expanded;
	LONG collapsed;
	REQUIRE(S_OK == view.dom.QueryInterface(&document));
	REQUIRE(S_OK == view.dom.QueryInterface(&source));
	REQUIRE(S_OK == view.dom.QueryInterface(&persist));
	REQUIRE(S_OK == source->CopyAuthoredMarkup(&before, &original));
	view.CheckDenied(1);
	CheckDetailsAccessibility(view.Control(), true);
	REQUIRE(S_OK == a.html->get_offsetHeight(&expanded));
	Element inside(view.dom, L"inside");
	inside.Focus();
	CheckFieldFocus(document, inside);
	REQUIRE(S_OK == second->put_open(VARIANT_TRUE));
	REQUIRE(S_FALSE == second->put_open(VARIANT_TRUE));
	REQUIRE(S_FALSE == first->put_open(VARIANT_FALSE));
	CheckDetailsOpen(first, false);
	CheckDetailsOpen(second, true);
	CheckFieldFocus(document, heading);
	REQUIRE(!left->count && !right->count && !cancel->count);
	REQUIRE(S_OK == a.html->get_offsetHeight(&collapsed) && expanded > collapsed);
	CheckDetailsAccessibility(view.Control(), false);
	Pump();
	REQUIRE(1 == left->count && left->before && !left->after);
	REQUIRE(1 == right->count && !right->before && right->after);
	wprintf(L"PASS details state effective group exclusion, layout, summary focus, accessibility and queued toggles\n");

	REQUIRE(S_OK == second->put_open(VARIANT_FALSE));
	Pump();
	REQUIRE(S_FALSE == label.html->click() && 1 == cancel->count);
	CheckDetailsOpen(second, false);
	REQUIRE(S_OK == command.html->click() && 1 == callback->count);
	CheckDetailsOpen(second, true);
	REQUIRE(1 == cancel->count && 2 == right->count);
	REQUIRE(S_OK == second->put_open(VARIANT_FALSE));
	REQUIRE(S_OK == second->put_open(VARIANT_TRUE));
	Pump();
	REQUIRE(3 == right->count && !right->before && right->after);
	REQUIRE(S_FALSE == second->put_open(VARIANT_TRUE));
	Pump();
	REQUIRE(3 == right->count && 1 == left->count);
	label.Remove(TritonEventClick, cancel);
	REQUIRE(S_OK == label.html->click());
	Pump();
	CheckDetailsOpen(second, false);
	REQUIRE(4 == right->count && right->before && !right->after);
	wprintf(L"PASS details state native callback bypasses summary click, coalescing, no-op and ordinary activation\n");

	Element plain(view.dom, L"plain");
	Element modal(view.dom, L"modal");
	Element peer(view.dom, L"peer");
	Element local(view.dom, L"local");
	TStackRef<ITritonHtmlDetailsElement> simple;
	TStackRef<ITritonHtmlDetailsElement> blocked;
	TStackRef<ITritonHtmlDetailsElement> allowed;
	TStackRef<ITritonHtmlDialogElement> dialog;
	TStackRef<CDetailsSink> behind;
	REQUIRE(S_OK == plain.html.QueryInterface(&simple));
	REQUIRE(S_OK == modal.html.QueryInterface(&dialog));
	REQUIRE(S_OK == peer.html.QueryInterface(&blocked));
	REQUIRE(S_OK == local.html.QueryInterface(&allowed));
	behind.Attach(__new CDetailsSink);
	peer.Add(TritonEventToggle, behind);
	REQUIRE(S_OK == simple->put_open(VARIANT_TRUE));
	CheckDetailsOpen(simple, true);
	REQUIRE(S_OK == simple->put_open(VARIANT_FALSE));
	CheckDetailsOpen(simple, false);
	REQUIRE(S_OK == second->put_open(VARIANT_TRUE));
	Pump();
	REQUIRE(S_OK == dialog->ShowModal());
	REQUIRE(E_ACCESSDENIED == second->put_open(VARIANT_FALSE));
	REQUIRE(E_ACCESSDENIED == blocked->put_open(VARIANT_TRUE));
	CheckDetailsOpen(second, true);
	CheckDetailsOpen(blocked, false);
	REQUIRE(S_OK == allowed->put_open(VARIANT_TRUE));
	CheckDetailsOpen(allowed, true);
	Pump();
	REQUIRE(!behind->count && 5 == right->count);
	REQUIRE(S_OK == dialog->Close(NULL));
	REQUIRE(S_OK == second->put_open(VARIANT_FALSE));
	REQUIRE(S_OK == dialog->ShowModal());
	REQUIRE(S_OK == blocked->put_open(VARIANT_TRUE));
	Pump();
	CheckDetailsOpen(blocked, true);
	REQUIRE(1 == behind->count && 6 == right->count);
	REQUIRE(S_OK == dialog->Close(NULL));
	wprintf(L"PASS details state generated label, modal target and atomic rejection of an out-of-scope group change\n");

	VARIANT value = {VT_BSTR};
	VARIANT_BOOL removed;
	CStackBSTR name(L"open");
	REQUIRE(E_ACCESSDENIED == b.html->setAttribute(name, value, 0));
	REQUIRE(E_ACCESSDENIED == a.html->removeAttribute(name, 0, &removed));
	REQUIRE(S_OK == source->CopyAuthoredMarkup(&after, &saved));
	REQUIRE(!lstrcmpW(before, after) && !lstrcmpW(original, saved));
	REQUIRE(S_FALSE == persist->IsDirty());
	REQUIRE(S_OK == document->queryCommandEnabled(CStackBSTR(L"Undo"), &enabled) && !enabled);
	REQUIRE(S_OK == document->queryCommandEnabled(CStackBSTR(L"Redo"), &enabled) && !enabled);
	view.CheckDenied(1);
	wprintf(L"PASS details state restricted attribute writes, unchanged authored source, clean history and scripting denied\n");
}

static void ReadPanelSize (CSink* sink, const TritonElementEvent* info)
{
	TStackRef<IHTMLElement2> box;
	SIZE& size = *static_cast<SIZE*>(sink->context);
	REQUIRE(TritonEventResize == info->kind && TritonPhaseTarget == info->phase);
	REQUIRE(TritonOriginSynthetic == info->origin && !info->state);
	REQUIRE(S_OK == info->target->QueryInterface(IID_IHTMLElement2, reinterpret_cast<void**>(&box)));
	REQUIRE(S_OK == box->get_clientWidth(&size.cx));
	REQUIRE(S_OK == box->get_clientHeight(&size.cy));
}

static void ResizeAgain (CSink* sink, const TritonElementEvent* info)
{
	UINT count = sink->count;
	LONG width;
	TStackRef<IHTMLElement2> box;
	REQUIRE(S_OK == info->target->QueryInterface(IID_IHTMLElement2, reinterpret_cast<void**>(&box)));
	REQUIRE(S_OK == box->get_clientWidth(&width));
	REQUIRE(188 == width || 308 == width);
	REQUIRE(S_OK == info->target->put_className(CStackBSTR(188 == width ? L"wide" : L"")));
	REQUIRE(S_OK == box->get_clientWidth(&width));
	Pump();
	REQUIRE(count == sink->count);
}

static void VerifyResizeNotifications (View& view, bool mixed)
{
	static const char page[] = "<!doctype html><style>body{margin:0}#wrap{width:410px;height:180px}"
		"#box{width:180px;padding:4px;border:2px solid teal}#box.wide{width:300px}#box.hidden{display:none}"
		"#marker{width:60px;height:12px}summary{height:24px}#lines{width:90px;line-height:20px}</style>"
		"<div id='wrap'><div id='box'><details id='fold'><summary id='title'>More</summary>"
		"<div style='height:60px'>Options</div></details></div><div id='marker'></div></div>"
		"<div id='replace'><div id='lines'>Short</div></div><input id='text' value='initial'>"
		"<div style='height:1800px'></div><script>var box=document.getElementById('box'),n=0;"
		"box.addEventListener('resize',function(){document.getElementById('text').value=String(++n);});"
		"function tritonCommand(x){if(x==='dispatch'){box.dispatchEvent(new Event('resize'));}"
		"else{box.className='wide';}}</script>";
	view.Load(SLP(page), mixed);
	Element panel(view.dom, L"box");
	Element wrap(view.dom, L"wrap");
	Element fold(view.dom, L"fold");
	Element title(view.dom, L"title");
	Element marker(view.dom, L"marker");
	Element lines(view.dom, L"lines");
	Element replace(view.dom, L"replace");
	TStackRef<IHTMLElement2> geometry;
	TStackRef<ITritonHtmlDetailsElement> details;
	TStackRef<ITritonDocumentEvents> events;
	TStackRef<CViewCapture> pageSink;
	TStackRef<CSink> target;
	TStackRef<CSink> once;
	TStackRef<CSink> filtered;
	TStackRef<CSink> capture;
	TStackRef<CSink> bubble;
	TStackRef<CSink> moved;
	TStackRef<CSink> cancel;
	const DWORD opt = TritonIncludeSynthetic;
	const DWORD flags = opt | TritonCapture;
	HWND hwnd = view.Control();
	LONG width;
	SIZE size = {0};
	REQUIRE(S_OK == view.dom.QueryInterface(&events));
	REQUIRE(S_OK == panel.html.QueryInterface(&geometry));
	REQUIRE(S_OK == fold.html.QueryInterface(&details));
	pageSink.Attach(__new CViewCapture(TritonEventResize));
	target.Attach(__new CSink);
	once.Attach(__new CSink);
	filtered.Attach(__new CSink);
	capture.Attach(__new CSink(TritonPreventDefault));
	bubble.Attach(__new CSink);
	moved.Attach(__new CSink);
	cancel.Attach(__new CSink(TritonPreventDefault));
	target->target = panel.html;
	target->context = &size;
	target->during = ReadPanelSize;
	capture->target = panel.html;
	REQUIRE(S_OK == events->AddEventListener(TritonScopeWindow, TritonEventResize, pageSink, flags));
	REQUIRE(S_OK == events->AddEventListener(TritonScopeDocument, TritonEventResize, pageSink, flags));
	panel.Add(TritonEventResize, filtered, TritonOnce);
	if(!mixed)
	{
		REQUIRE(S_OK == panel.html->put_className(CStackBSTR(L"wide")));
		REQUIRE(S_OK == geometry->get_clientWidth(&width) && 308 == width);
		Pump();
		REQUIRE(!filtered->count && !pageSink->count);
		REQUIRE(S_OK == panel.html->put_className(CStackBSTR(L"")));
	}
	panel.Add(TritonEventResize, target, opt);
	panel.Add(TritonEventResize, once, opt | TritonOnce);
	REQUIRE(S_FALSE == panel.events->AddEventListener(TritonEventResize, target, opt));
	wrap.Add(TritonEventResize, capture, flags);
	wrap.Add(TritonEventResize, bubble, opt);
	marker.Add(TritonEventResize, moved, opt);
	title.Add(TritonEventClick, cancel, opt);
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(!target->count && !pageSink->count);
	if(mixed)
	{
		Command(view, L"dispatch");
		Pump();
		view.CheckValue(L"1");
		REQUIRE(!target->count && !once->count && !pageSink->count);
		Command(view, L"layout");
		REQUIRE(!target->count);
		REQUIRE(S_OK == geometry->get_clientWidth(&width) && 308 == width);
		Pump();
		REQUIRE(1 == target->count && 1 == once->count && 2 == pageSink->count);
		REQUIRE(308 == size.cx && !filtered->count && !bubble->count);
		view.CheckValue(L"1");
		wprintf(L"PASS resize events isolate script dispatch from opted-in synthetic layout changes\n");
		return;
	}

	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLWindow2> window;
	TStackRef<ITritonAuthoredMarkup> source;
	TStackRef<IPersistStreamInit> persist;
	CStackBSTR before;
	CStackBSTR original;
	CStackBSTR after;
	CStackBSTR saved;
	VARIANT_BOOL enabled;
	REQUIRE(S_OK == view.dom.QueryInterface(&document));
	REQUIRE(S_OK == document->get_parentWindow(&window));
	REQUIRE(S_OK == view.dom.QueryInterface(&source));
	REQUIRE(S_OK == view.dom.QueryInterface(&persist));
	REQUIRE(S_OK == source->CopyAuthoredMarkup(&before, &original));
	REQUIRE(S_OK == details->put_open(VARIANT_TRUE));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	REQUIRE(!target->count);
	Pump();
	REQUIRE(1 == target->count && 188 == size.cx && 92 == size.cy);
	REQUIRE(1 == once->count && 1 == capture->count && capture->order < target->order);
	REQUIRE(TritonPhaseCapture == capture->phase && 2 == pageSink->count);
	REQUIRE(S_FALSE == panel.events->RemoveEventListener(TritonEventResize, once, 0));
	REQUIRE(S_FALSE == details->put_open(VARIANT_TRUE));
	Pump();
	REQUIRE(1 == target->count);
	REQUIRE(S_OK == panel.html->put_className(CStackBSTR(L"wide")));
	REQUIRE(S_OK == geometry->get_clientWidth(&width) && 308 == width);
	Pump();
	REQUIRE(2 == target->count && 308 == size.cx && 92 == size.cy);
	REQUIRE(S_OK == details->put_open(VARIANT_FALSE));
	REQUIRE(S_OK == geometry->get_clientHeight(&width) && 32 == width);
	REQUIRE(S_OK == details->put_open(VARIANT_TRUE));
	Pump();
	REQUIRE(2 == target->count);
	REQUIRE(S_OK == details->put_open(VARIANT_FALSE));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(3 == target->count && 308 == size.cx && 32 == size.cy);
	REQUIRE(S_FALSE == title.html->click() && 1 == cancel->count);
	REQUIRE(S_OK == window->scrollTo(0, 35));
	Pump();
	REQUIRE(3 == target->count && 3 == capture->count && 6 == pageSink->count);
	REQUIRE(!moved->count && !bubble->count && !filtered->count && 1 == once->count);
	panel.Remove(TritonEventResize, filtered);
	wprintf(L"PASS resize events panel client dimensions, capture, once, coalescing, position and scroll exclusion\n");

	TStackRef<CSink> wrapped;
	TStackRef<IHTMLElement2> textBox;
	SIZE textSize = {0};
	wrapped.Attach(__new CSink);
	wrapped->context = &textSize;
	wrapped->during = ReadPanelSize;
	REQUIRE(S_OK == lines.html.QueryInterface(&textBox));
	lines.Add(TritonEventResize, wrapped, opt);
	REQUIRE(S_OK == lines.html->insertAdjacentHTML(CStackBSTR(L"beforebegin"), CStackBSTR(L"<span></span>")));
	REQUIRE(S_OK == lines.html->put_innerText(CStackBSTR(L"one two three four five six seven eight nine ten")));
	REQUIRE(S_OK == panel.html->put_className(CStackBSTR(L"hidden")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(1 == wrapped->count && 90 == textSize.cx && textSize.cy > 20);
	REQUIRE(4 == target->count && !size.cx && !size.cy && 10 == pageSink->count);
	REQUIRE(S_OK == panel.html->put_className(CStackBSTR(L"")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(5 == target->count && 188 == size.cx && 32 == size.cy);
	REQUIRE(S_OK == lines.html->put_innerText(CStackBSTR(L"Short")));
	REQUIRE(S_OK == textBox->get_clientHeight(&width) && width < textSize.cy);
	REQUIRE(S_OK == replace.html->put_innerHTML(CStackBSTR(L"<div id='lines'>New</div>")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(1 == wrapped->count && 12 == pageSink->count);
	wprintf(L"PASS resize events two targets, text wrapping, display none and replacement with the same ID\n");

	panel.Remove(TritonEventResize, target);
	REQUIRE(S_OK == panel.html->put_className(CStackBSTR(L"wide")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(5 == target->count && 12 == pageSink->count);
	// Many direct listeners share one size comparison and one event path.
	TStackRef<CSink> listeners[64];
	for(UINT i = 0; i < ARRAYSIZE(listeners); ++i)
	{
		listeners[i].Attach(__new CSink);
		panel.Add(TritonEventResize, listeners[i], opt | TritonOnce);
	}
	REQUIRE(S_OK == panel.html->put_className(CStackBSTR(L"")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(14 == pageSink->count);
	for(UINT i = 0; i < ARRAYSIZE(listeners); ++i)
	{
		REQUIRE(1 == listeners[i]->count);
	}
	REQUIRE(S_OK == panel.html->put_className(CStackBSTR(L"wide")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(14 == pageSink->count);
	wprintf(L"PASS resize events 64 once listeners share one observation and retire after delivery\n");

	TStackRef<CSink> again;
	again.Attach(__new CSink);
	again->during = ResizeAgain;
	panel.Add(TritonEventResize, again, opt);
	REQUIRE(S_OK == panel.html->put_className(CStackBSTR(L"")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(8 == again->count);
	again->during = NULL;
	REQUIRE(S_OK == panel.html->put_className(CStackBSTR(L"wide")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(9 == again->count);
	wprintf(L"PASS resize events removal, nested pumping, bounded feedback and independent change recovery\n");

	REQUIRE(S_OK == source->CopyAuthoredMarkup(&after, &saved));
	REQUIRE(!lstrcmpW(before, after) && !lstrcmpW(original, saved));
	REQUIRE(S_FALSE == persist->IsDirty());
	REQUIRE(S_OK == document->queryCommandEnabled(CStackBSTR(L"Undo"), &enabled) && !enabled);
	REQUIRE(S_OK == document->queryCommandEnabled(CStackBSTR(L"Redo"), &enabled) && !enabled);
	view.CheckDenied(1);
	REQUIRE(S_OK == panel.html->put_className(CStackBSTR(L"")));
	REQUIRE(S_OK == geometry->get_clientWidth(&width) && 188 == width);
	view.Close();
	Pump();
	REQUIRE(9 == again->count);
	wprintf(L"PASS resize events clean source and history, scripting denied and pending work discarded at teardown\n");
}

static void CheckNoSubmission (ITritonFormDataSource2* form)
{
	TStackRef<ITritonFormDataSnapshot> empty;
	REQUIRE(S_FALSE == form->GetSubmittingFormDataSnapshot(&empty) && !empty);
}

static void ReadInvalidMessage (CSink* sink, const TritonElementEvent* info)
{
	TStackRef<ITritonControlValidity3> field;
	CStackBSTR message;
	REQUIRE(S_OK == info->target->QueryInterface(IID_PPV_ARGS(&field)));
	REQUIRE(S_OK == field->GetValidationMessage(&message));
	REQUIRE(!lstrcmpW(message, L"Check the code"));
	CheckNoSubmission(static_cast<ITritonFormDataSource2*>(sink->context));
}

static void CheckSubmittedValue (ITritonFormDataSnapshot* data, PCWSTR expected)
{
	CStackBSTR name;
	CStackBSTR value;
	DWORD kind;
	REQUIRE(S_OK == data->GetEntry(1, &name, &value, &kind));
	REQUIRE(TritonFormDataText == kind && !lstrcmpW(name, L"item") && !lstrcmpW(value, expected));
}

class CFormDataPage : public CBaseUnknown, public ITritonDocumentEventSink
{
public:
	IHTMLElement* outer;
	ITritonFormDataSource2* source;
	ITritonFormDataSource2* other;
	ITritonHtmlFormElement* nested;
	TStackRef<ITritonFormDataSnapshot> retained;
	UINT calls;
	bool dispatchedByScript;

	CFormDataPage (IHTMLElement* form, ITritonFormDataSource2* first, ITritonFormDataSource2* second) :
		outer(form), source(first), other(second), nested(NULL), calls(0), dispatchedByScript(false)
	{
	}

	IMP_BASE_UNKNOWN
	BEGIN_UNK_MAP
		UNK_INTERFACE(ITritonDocumentEventSink)
	END_UNK_MAP

	IFACEMETHODIMP OnDocumentEvent (const TritonDocumentEvent* info, const TritonElementEventDetails*, DWORD*)
	{
		TStackRef<ITritonFormDataSource2> form;
		TStackRef<ITritonFormDataSnapshot> snapshot;
		REQUIRE(TritonEventFormData == info->kind && TritonPhaseCapture == info->phase);
		REQUIRE(S_OK == info->target->QueryInterface(IID_PPV_ARGS(&form)));
		++calls;
		if(dispatchedByScript)
		{
			CheckNoSubmission(form);
		}
		else if(outer == info->target)
		{
			CheckNoSubmission(other);
			REQUIRE(S_OK == form->GetSubmittingFormDataSnapshot(&retained) && retained);
			CheckSubmittedValue(retained, L"outside");
			if(nested)
			{
				REQUIRE(S_OK == nested->RequestSubmit(NULL));
				REQUIRE(2 == calls);
				CheckNoSubmission(other);
				REQUIRE(S_OK == source->GetSubmittingFormDataSnapshot(&snapshot));
				REQUIRE(snapshot == static_cast<ITritonFormDataSnapshot*>(retained));
			}
		}
		else
		{
			CheckNoSubmission(source);
			REQUIRE(S_OK == other->GetSubmittingFormDataSnapshot(&snapshot) && snapshot);
			CheckSubmittedValue(snapshot, L"inside");
		}
		return S_OK;
	}
};

static void VerifyFormFeedback (View& view, bool mixed)
{
	static const char markup[] = "<!doctype html><input id='text' value='initial'>"
		"<dialog id='one'><form method='dialog' id='outer'><input id='code' name='item' value='outside'>"
		"<button type='submit' id='save' value='saved'>Save</button></form></dialog>"
		"<dialog id='two'><form method='dialog' id='inner'><input name='item' value='inside'></form></dialog>"
		"<script>var f=document.getElementById('outer'),c=document.getElementById('code'),n=0;"
		"f.addEventListener('formdata',function(e){if(typeof e.formData==='undefined')++n;});"
		"function tritonCommand(x){if(x==='fake')f.dispatchEvent(new Event('formdata'));"
		"if(typeof f.GetSubmittingFormDataSnapshot==='undefined'&&typeof c.GetValidationMessage==='undefined'"
		"&&typeof c.validationMessage==='undefined')document.getElementById('text').value=String(n);}</script>";
	view.Load(SLP(markup), mixed);
	Element outer(view.dom, L"outer");
	Element inner(view.dom, L"inner");
	Element one(view.dom, L"one");
	Element two(view.dom, L"two");
	Element code(view.dom, L"code");
	Element save(view.dom, L"save");
	TStackRef<ITritonDocumentEvents> pageEvents;
	TStackRef<ITritonFormDataSource2> source;
	TStackRef<ITritonFormDataSource2> other;
	TStackRef<ITritonHtmlFormElement> submit;
	TStackRef<ITritonHtmlFormElement> nested;
	TStackRef<ITritonHtmlDialogElement> dialog;
	TStackRef<ITritonHtmlDialogElement> second;
	TStackRef<ITritonCustomValidity> custom;
	TStackRef<CFormDataPage> page;
	TStackRef<CSink> invalid;
	TStackRef<CSink> cancel;
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	CStackBSTR before;
	CStackBSTR original;
	CStackBSTR after;
	CStackBSTR saved;
	CStackBSTR result;
	VARIANT_BOOL open;
	REQUIRE(S_OK == outer.html.QueryInterface(&source));
	REQUIRE(S_OK == inner.html.QueryInterface(&other));
	REQUIRE(S_OK == outer.html.QueryInterface(&submit));
	REQUIRE(S_OK == inner.html.QueryInterface(&nested));
	REQUIRE(S_OK == one.html.QueryInterface(&dialog));
	REQUIRE(S_OK == two.html.QueryInterface(&second));
	REQUIRE(S_OK == code.html.QueryInterface(&custom));
	REQUIRE(S_OK == view.dom.QueryInterface(&authored));
	REQUIRE(S_OK == view.dom.QueryInterface(&persist));
	REQUIRE(S_OK == authored->CopyAuthoredMarkup(&before, &original));
	REQUIRE(S_OK == view.dom.QueryInterface(&pageEvents));
	page.Attach(__new CFormDataPage(outer.html, source, other));
	REQUIRE(S_OK == pageEvents->AddEventListener(TritonScopeDocument, TritonEventFormData, page, TritonCapture | TritonIncludeSynthetic));
	REQUIRE(S_OK == dialog->Show());
	if(mixed)
	{
		page->dispatchedByScript = true;
		Command(view, L"fake");
		view.CheckValue(L"1");
		REQUIRE(1 == page->calls && !page->retained);
		page->dispatchedByScript = false;
		REQUIRE(S_OK == submit->RequestSubmit(save.html) && 2 == page->calls && page->retained);
		Command(view, L"read");
		view.CheckValue(L"2");
		CheckNoSubmission(source);
		wprintf(L"PASS form feedback script-created formdata has no submission, native getters stay private\n");
	}
	else
	{
		invalid.Attach(__new CSink(TritonPreventDefault));
		invalid->during = ReadInvalidMessage;
		invalid->context = static_cast<ITritonFormDataSource2*>(source);
		code.Add(TritonEventInvalid, invalid, TritonIncludeSynthetic);
		REQUIRE(S_OK == custom->SetCustomValidity(CStackBSTR(L"Check the code")));
		REQUIRE(S_FALSE == submit->RequestSubmit(save.html));
		REQUIRE(1 == invalid->count && !page->calls);
		REQUIRE(S_OK == custom->SetCustomValidity(NULL));
		cancel.Attach(__new CSink(TritonPreventDefault));
		cancel->submitter = save.html;
		outer.Add(TritonEventSubmit, cancel, TritonIncludeSynthetic);
		REQUIRE(S_FALSE == submit->RequestSubmit(save.html) && 1 == cancel->count && !page->calls);
		outer.Remove(TritonEventSubmit, cancel);
		CheckNoSubmission(source);
		wprintf(L"PASS form feedback read during invalid, validation failure and canceled submit leave no entries\n");

		REQUIRE(S_OK == second->Show());
		page->nested = nested;
		REQUIRE(S_OK == submit->RequestSubmit(save.html) && 2 == page->calls);
		REQUIRE(S_OK == second->get_open(&open) && !open);
		REQUIRE(S_OK == dialog->get_open(&open) && !open);
		REQUIRE(S_OK == dialog->get_returnValue(&result) && !lstrcmpW(result, L"saved"));
		CheckNoSubmission(source);
		CheckNoSubmission(other);
		view.CheckDenied(1);
		wprintf(L"PASS form feedback page capture, nested form isolation, outer restoration and dialog completion\n");
	}
	REQUIRE(S_OK == pageEvents->RemoveEventListener(TritonScopeDocument, TritonEventFormData, page, TritonCapture));
	REQUIRE(S_OK == authored->CopyAuthoredMarkup(&after, &saved));
	REQUIRE(!lstrcmpW(before, after) && !lstrcmpW(original, saved));
	REQUIRE(S_FALSE == persist->IsDirty());
	view.Close();
	CheckSubmittedValue(page->retained, L"outside");
	wprintf(L"PASS form feedback clean source and retained submitted entries after teardown\n");
}

static void ReadAnchorBounds (CSink* sink, const TritonElementEvent* info)
{
	RECT& bounds = *static_cast<RECT*>(sink->context);
	TStackRef<IHTMLElement2> element;
	TStackRef<IHTMLRect> rect;
	REQUIRE(TritonEventBoundsChange == info->kind && TritonPhaseTarget == info->phase);
	REQUIRE(TritonOriginSynthetic == info->origin && !info->state);
	REQUIRE(S_OK == info->target->QueryInterface(IID_IHTMLElement2, reinterpret_cast<void**>(&element)));
	REQUIRE(S_OK == element->getBoundingClientRect(&rect) && rect);
	REQUIRE(S_OK == rect->get_left(&bounds.left));
	REQUIRE(S_OK == rect->get_top(&bounds.top));
	REQUIRE(S_OK == rect->get_right(&bounds.right));
	REQUIRE(S_OK == rect->get_bottom(&bounds.bottom));
}

static void VerifyBoundsEdges (View& view)
{
	static const char page[] = "<!doctype html><style>body{margin:0}#pane{width:200px;height:120px;overflow:scroll}"
		"#marker{width:60px;height:12px}#zero{position:absolute;left:0;top:0;width:10px;height:10px;"
		"transform:scale(0);transform-origin:0 0}#zero.hidden{display:none}</style>"
		"<div id='pane'><div id='marker'></div><div style='height:108.5px'></div></div>"
		"<div id='zero'></div><input id='text'>";
	view.Load(SLP(page));
	Element pane(view.dom, L"pane");
	Element marker(view.dom, L"marker");
	Element zero(view.dom, L"zero");
	TStackRef<IHTMLElement2> scroller;
	TStackRef<IHTMLElement2> flat;
	TStackRef<CSink> move;
	TStackRef<CSink> scroll;
	TStackRef<CSink> visible;
	RECT bounds = {0};
	LONG offset;
	move.Attach(__new CSink);
	scroll.Attach(__new CSink);
	visible.Attach(__new CSink);
	REQUIRE(S_OK == pane.html.QueryInterface(&scroller));
	REQUIRE(S_OK == zero.html.QueryInterface(&flat));
	move->context = &bounds;
	move->during = ReadAnchorBounds;
	marker.Add(TritonEventBoundsChange, move, TritonIncludeSynthetic);
	pane.Add(TritonEventScroll, scroll, TritonIncludeSynthetic);

	// The pane clamps to half a pixel. Only the rounded top edge changes.
	REQUIRE(S_OK == scroller->put_scrollTop(1));
	Pump();
	REQUIRE(S_OK == scroller->get_scrollTop(&offset) && !offset);
	REQUIRE(1 == move->count && -1 == bounds.top && 12 == bounds.bottom && !scroll->count);
	REQUIRE(S_OK == scroller->put_scrollTop(0));
	Pump();
	REQUIRE(2 == move->count && !bounds.top && !scroll->count);
	wprintf(L"PASS bounds change fractional scrolling without an integer scroll event\n");

	// Both the transformed box and an absent box have four zero edges.
	zero.Add(TritonEventBoundsChange, visible, TritonIncludeSynthetic);
	for(UINT i = 0; i < 3; ++i)
	{
		if(i)
		{
			REQUIRE(S_OK == zero.html->put_className(CStackBSTR(1 == i ? L"hidden" : L"")));
		}
		TStackRef<IHTMLRectCollection> rects;
		LONG count;
		REQUIRE(S_OK == flat->getClientRects(&rects));
		REQUIRE(S_OK == rects->get_length(&count) && count == (1 == i ? 0 : 1));
		Pump();
		REQUIRE(i == visible->count);
	}
	view.CheckDenied(0);
	wprintf(L"PASS bounds change distinguishes a zero rectangle from no rendered box\n");
}

static void MoveAnchorAgain (CSink* sink, const TritonElementEvent*)
{
	const UINT count = sink->count;
	IHTMLElement2* pane = static_cast<IHTMLElement2*>(sink->context);
	REQUIRE(S_OK == pane->put_scrollTop(count % 2 ? 20 : 10));
	Pump();
	REQUIRE(count == sink->count);
}

static void VerifyBoundsNotifications (View& view, bool mixed)
{
	static const char page[] = "<!doctype html><style>body{margin:0}#pane{width:200px;height:120px;overflow:scroll}"
		"#spacer{height:20px}#spacer.tall{height:60px}#anchor{width:60px;height:12px}"
		"#anchor.shift{transform:translate(9px,6px)}#anchor.wide{width:80px}#anchor.hidden{display:none}"
		"#pin{position:fixed;left:220px;top:30px;width:40px;height:10px}</style>"
		"<div id='pane'><div id='spacer'></div><div id='anchor'></div><div style='height:500px'></div></div>"
		"<div id='pin'></div><input id='text' value='initial'><div style='height:1800px'></div>"
		"<script>var a=document.getElementById('anchor'),n=0;"
		"a.addEventListener('boundschange',function(){document.getElementById('text').value=String(++n);});"
		"function tritonCommand(x){if(x==='dispatch'){a.dispatchEvent(new Event('boundschange'));}"
		"else{a.className='shift';}}</script>";
	view.Load(SLP(page), mixed);
	Element pane(view.dom, L"pane");
	Element spacer(view.dom, L"spacer");
	Element anchor(view.dom, L"anchor");
	Element pin(view.dom, L"pin");
	const DWORD kind = TritonEventBoundsChange;
	const DWORD opt = TritonIncludeSynthetic;
	const DWORD capture = opt | TritonCapture;
	HWND hwnd = view.Control();
	TStackRef<ITritonDocumentEvents> events;
	TStackRef<CViewCapture> pageSink;
	TStackRef<CSink> target;
	TStackRef<CSink> once;
	TStackRef<CSink> filtered;
	TStackRef<CSink> parent;
	TStackRef<CSink> bubble;
	TStackRef<CSink> resize;
	TStackRef<IHTMLElement2> scroller;
	TStackRef<IHTMLElement2> box;
	RECT bounds = {0};
	LONG width;
	REQUIRE(34 == kind);
	REQUIRE(S_OK == pane.html.QueryInterface(&scroller));
	REQUIRE(S_OK == anchor.html.QueryInterface(&box));
	REQUIRE(S_OK == view.dom.QueryInterface(&events));
	pageSink.Attach(__new CViewCapture(kind));
	target.Attach(__new CSink);
	once.Attach(__new CSink);
	filtered.Attach(__new CSink);
	parent.Attach(__new CSink(TritonPreventDefault));
	bubble.Attach(__new CSink);
	resize.Attach(__new CSink);
	target->target = anchor.html;
	target->context = &bounds;
	target->during = ReadAnchorBounds;
	REQUIRE(S_OK == events->AddEventListener(TritonScopeWindow, kind, pageSink, capture));
	REQUIRE(S_OK == events->AddEventListener(TritonScopeDocument, kind, pageSink, capture));
	anchor.Add(kind, filtered, TritonOnce);
	if(!mixed)
	{
		REQUIRE(S_OK == spacer.html->put_className(CStackBSTR(L"tall")));
		SendMessageW(hwnd, WM_PAINT, 0, 0);
		Pump();
		REQUIRE(!filtered->count && !pageSink->count);
		REQUIRE(S_OK == spacer.html->put_className(CStackBSTR(L"")));
	}
	anchor.Add(kind, target, opt);
	anchor.Add(kind, once, opt | TritonOnce);
	REQUIRE(S_FALSE == anchor.events->AddEventListener(kind, target, opt));
	pane.Add(kind, parent, capture);
	pane.Add(kind, bubble, opt);
	anchor.Add(TritonEventResize, resize, opt);
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(!target->count && !pageSink->count);
	if(mixed)
	{
		Command(view, L"dispatch");
		Pump();
		view.CheckValue(L"1");
		REQUIRE(!once->count && !target->count && !pageSink->count);
		Command(view, L"move");
		SendMessageW(hwnd, WM_PAINT, 0, 0);
		Pump();
		REQUIRE(1 == target->count && 1 == once->count && 2 == pageSink->count);
		REQUIRE(9 == bounds.left && 26 == bounds.top && !resize->count);
		view.CheckValue(L"1");
		wprintf(L"PASS bounds change isolated from script dispatch, script layout triggers native observation\n");
		return;
	}

	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLWindow2> window;
	TStackRef<ITritonAuthoredMarkup> source;
	TStackRef<IPersistStreamInit> persist;
	CStackBSTR before;
	CStackBSTR original;
	CStackBSTR after;
	CStackBSTR saved;
	VARIANT_BOOL enabled;
	REQUIRE(S_OK == view.dom.QueryInterface(&document));
	REQUIRE(S_OK == document->get_parentWindow(&window));
	REQUIRE(S_OK == view.dom.QueryInterface(&source));
	REQUIRE(S_OK == view.dom.QueryInterface(&persist));
	REQUIRE(S_OK == source->CopyAuthoredMarkup(&before, &original));
	REQUIRE(S_OK == spacer.html->put_className(CStackBSTR(L"tall")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	REQUIRE(!target->count);
	Pump();
	REQUIRE(1 == target->count && 1 == once->count && 1 == parent->count && 2 == pageSink->count);
	REQUIRE(parent->order < target->order && TritonPhaseCapture == parent->phase);
	REQUIRE(!bubble->count && !filtered->count && !resize->count);
	REQUIRE(!bounds.left && 60 == bounds.top && 60 == bounds.right && 72 == bounds.bottom);
	REQUIRE(S_FALSE == anchor.events->RemoveEventListener(kind, once, 0));
	REQUIRE(S_OK == anchor.html->put_className(CStackBSTR(L"shift")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(2 == target->count && 1 == once->count && 4 == pageSink->count && !resize->count);
	REQUIRE(9 == bounds.left && 66 == bounds.top && 69 == bounds.right && 78 == bounds.bottom);
	wprintf(L"PASS bounds change sibling reflow, transforms, page and ancestor capture, once and synthetic opt-in\n");

	REQUIRE(S_OK == anchor.html->put_className(CStackBSTR(L"")));
	REQUIRE(S_OK == box->get_clientWidth(&width) && 60 == width);
	REQUIRE(S_OK == anchor.html->put_className(CStackBSTR(L"shift")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(2 == target->count);
	REQUIRE(S_OK == anchor.html->put_className(CStackBSTR(L"wide")));
	REQUIRE(S_OK == box->get_clientWidth(&width) && 80 == width);
	REQUIRE(S_OK == spacer.html->put_className(CStackBSTR(L"")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(3 == target->count && 1 == resize->count && 6 == pageSink->count);
	REQUIRE(!bounds.left && 20 == bounds.top && 80 == bounds.right && 32 == bounds.bottom);
	REQUIRE(S_OK == anchor.html->put_className(CStackBSTR(L"hidden")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(4 == target->count && 2 == resize->count && IsRectEmpty(&bounds));
	REQUIRE(S_OK == anchor.html->put_className(CStackBSTR(L"")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(5 == target->count && 3 == resize->count && 20 == bounds.top && 60 == bounds.right);
	wprintf(L"PASS bounds change net-zero suppression, coalesced size and position, box loss and restoration\n");

	// No resize or scroll listener is needed to track an anchor through scrolling.
	pane.Remove(kind, parent, TritonCapture);
	pane.Remove(kind, bubble);
	anchor.Remove(TritonEventResize, resize);
	TStackRef<CSink> fixed;
	TStackRef<CSink> scroll;
	fixed.Attach(__new CSink);
	scroll.Attach(__new CSink);
	pin.Add(kind, fixed, opt);
	REQUIRE(S_OK == scroller->put_scrollTop(5));
	REQUIRE(S_OK == scroller->put_scrollTop(15));
	REQUIRE(5 == target->count);
	Pump();
	REQUIRE(6 == target->count && 5 == bounds.top && 17 == bounds.bottom);
	REQUIRE(S_OK == window->scrollTo(0, 25));
	Pump();
	REQUIRE(7 == target->count && -20 == bounds.top && !fixed->count);
	REQUIRE(S_OK == scroller->put_scrollTop(0));
	REQUIRE(S_OK == window->scrollTo(0, 40));
	Pump();
	REQUIRE(7 == target->count && 14 == pageSink->count && !fixed->count);
	pane.Add(TritonEventScroll, scroll, opt);
	REQUIRE(S_OK == window->scrollTo(0, 0));
	REQUIRE(S_OK == scroller->put_scrollTop(10));
	Pump();
	REQUIRE(8 == target->count && 10 == bounds.top && 1 == scroll->count && !fixed->count);
	pane.Remove(TritonEventScroll, scroll);
	wprintf(L"PASS bounds change pane and viewport scroll, fixed anchor, canceling offsets and scroll coexistence\n");

	anchor.Remove(kind, target);
	REQUIRE(S_OK == scroller->put_scrollTop(0));
	Pump();
	REQUIRE(8 == target->count && 16 == pageSink->count && !filtered->count);
	TStackRef<CSink> again;
	again.Attach(__new CSink);
	again->context = static_cast<IHTMLElement2*>(scroller);
	again->during = MoveAnchorAgain;
	anchor.Add(kind, again, opt);
	REQUIRE(S_OK == scroller->put_scrollTop(10));
	Pump();
	REQUIRE(8 == again->count);
	again->during = NULL;
	REQUIRE(S_OK == scroller->put_scrollTop(0));
	Pump();
	REQUIRE(9 == again->count);
	wprintf(L"PASS bounds change removal, nested pumping, eight scroll feedback rounds and recovery\n");

	REQUIRE(S_OK == anchor.html->insertAdjacentHTML(CStackBSTR(L"beforebegin"), CStackBSTR(L"<div style='height:8px'></div>")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(10 == again->count);
	REQUIRE(S_OK == scroller->put_scrollTop(10));
	REQUIRE(S_OK == pane.html->put_innerHTML(CStackBSTR(L"<div id='anchor' class='wide'></div>")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(10 == again->count && S_FALSE == anchor.events->RemoveEventListener(kind, again, 0));
	Element replacement(view.dom, L"anchor");
	TStackRef<CSink> fresh;
	fresh.Attach(__new CSink);
	replacement.Add(kind, fresh, opt);
	REQUIRE(S_OK == replacement.html->put_className(CStackBSTR(L"shift")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(1 == fresh->count && 10 == again->count);
	wprintf(L"PASS bounds change follows a surviving node and retires a replaced node with the same ID\n");

	REQUIRE(S_OK == source->CopyAuthoredMarkup(&after, &saved));
	REQUIRE(!lstrcmpW(before, after) && !lstrcmpW(original, saved));
	REQUIRE(S_FALSE == persist->IsDirty());
	REQUIRE(S_OK == document->queryCommandEnabled(CStackBSTR(L"Undo"), &enabled) && !enabled);
	REQUIRE(S_OK == document->queryCommandEnabled(CStackBSTR(L"Redo"), &enabled) && !enabled);
	view.CheckDenied(1);
	REQUIRE(S_OK == window->scrollTo(0, 15));
	view.Close();
	Pump();
	REQUIRE(1 == fresh->count);
	wprintf(L"PASS bounds change clean authored source, dirty state and history, scripting denied and teardown\n");
}

static void RevealRow (CSink* sink, const TritonElementEvent*)
{
	ITritonElementView* row = static_cast<ITritonElementView*>(sink->context);
	REQUIRE(S_OK == row->ScrollIntoViewNearest());
}

static void DenyRevealReentry (CSink* sink, const TritonElementEvent*)
{
	ITritonElementView* row = static_cast<ITritonElementView*>(sink->context);
	REQUIRE(E_ACCESSDENIED == row->ScrollIntoViewNearest());
}

static void VerifyNearestScroll (View& view, bool mixed)
{
	static const char page[] = "<!doctype html><style>body{margin:0}#pane{width:200px;height:120px;overflow:scroll}"
		"#row{width:60px;height:12px}#row.lower{transform:translateY(54px)}</style>"
		"<div id='peer' style='width:60px;height:16px;transform:translateX(4px)'></div>"
		"<div id='pane'><div style='height:60px;opacity:0.8'></div><div id='row'></div><div style='height:500px'></div></div>"
		"<input id='text'><div id='command'>Reveal</div>"
		"<script>function tritonCommand(x){var row=document.getElementById('row');"
		"if(x==='nearest')row.scrollIntoView({block:'nearest'});"
		"if(x==='click')document.getElementById('command').click();"
		"if(typeof row.ScrollIntoViewNearest==='undefined')"
		"document.getElementById('text').value=String(document.getElementById('pane').scrollTop);}</script>";
	view.Load(SLP(page), mixed);
	const LONG paneTop = 16;
	Element peer(view.dom, L"peer");
	Element pane(view.dom, L"pane");
	Element row(view.dom, L"row");
	Element text(view.dom, L"text");
	Element command(view.dom, L"command");
	TStackRef<IHTMLElement2> scroller;
	TStackRef<ITritonElementView> target;
	TStackRef<CSink> callback;
	LONG offset;
	REQUIRE(S_OK == pane.html.QueryInterface(&scroller));
	REQUIRE(S_OK == row.html.QueryInterface(&target));
	callback.Attach(__new CSink);
	callback->context = static_cast<ITritonElementView*>(target);
	callback->during = mixed ? DenyRevealReentry : RevealRow;
	command.Add(TritonEventClick, callback, TritonIncludeSynthetic);
	REQUIRE(S_OK == scroller->put_scrollTop(15));
	Pump();
	if(mixed)
	{
		Command(view, L"nearest");
		view.CheckValue(L"15");
		REQUIRE(S_OK == scroller->put_scrollTop(66));
		Command(view, L"click");
		REQUIRE(1 == callback->count);
		view.CheckValue(L"66");
		Command(view, L"nearest");
		view.CheckValue(L"60");
		REQUIRE(S_OK == scroller->put_scrollTop(66));
		REQUIRE(S_OK == target->ScrollIntoViewNearest());
		REQUIRE(S_OK == scroller->get_scrollTop(&offset) && 60 == offset);
		wprintf(L"PASS nearest scroll authorized JS agreement, typed method private, reentry denied and idle runtime allowed\n");
		return;
	}

	TStackRef<IHTMLDocument2> document;
	TStackRef<ITritonAuthoredMarkup> source;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<CSink> scroll;
	TStackRef<CSink> moved;
	CStackBSTR before;
	CStackBSTR original;
	CStackBSTR after;
	CStackBSTR saved;
	VARIANT_BOOL enabled;
	RECT bounds = {0};
	REQUIRE(S_OK == view.dom.QueryInterface(&document));
	REQUIRE(S_OK == view.dom.QueryInterface(&source));
	REQUIRE(S_OK == view.dom.QueryInterface(&persist));
	REQUIRE(S_OK == source->CopyAuthoredMarkup(&before, &original));
	text.Focus();
	scroll.Attach(__new CSink);
	moved.Attach(__new CSink);
	moved->context = &bounds;
	moved->during = ReadAnchorBounds;
	pane.Add(TritonEventScroll, scroll, TritonIncludeSynthetic);
	row.Add(TritonEventBoundsChange, moved, TritonIncludeSynthetic);
	REQUIRE(S_OK == target->ScrollIntoViewNearest());
	Pump();
	REQUIRE(S_OK == scroller->get_scrollTop(&offset) && 15 == offset);
	REQUIRE(!scroll->count && !moved->count);
	REQUIRE(S_OK == scroller->put_scrollTop(66));
	Pump();
	REQUIRE(1 == scroll->count && 1 == moved->count && paneTop - 6 == bounds.top);
	REQUIRE(S_OK == target->ScrollIntoViewNearest());
	REQUIRE(S_OK == scroller->get_scrollTop(&offset) && 60 == offset);
	REQUIRE(1 == scroll->count && 1 == moved->count);
	Pump();
	REQUIRE(2 == scroll->count && 2 == moved->count && paneTop == bounds.top && paneTop + 12 == bounds.bottom);
	REQUIRE(TritonOriginSynthetic == scroll->origin);
	CheckFieldFocus(document, text);
	wprintf(L"PASS nearest scroll visible row stays put, six clipped pixels, deferred scroll and bounds, focus preserved\n");

	// The legacy method converts numeric zero to false. It still requests
	// bottom alignment, even when no movement would be needed for nearest.
	VARIANT align;
	VariantInit(&align);
	REQUIRE(S_OK == scroller->put_scrollTop(15));
	align.vt = VT_I4;
	align.lVal = 0;
	REQUIRE(S_OK == row.html->scrollIntoView(align));
	REQUIRE(S_OK == scroller->get_scrollTop(&offset) && !offset);
	align.vt = VT_BOOL;
	align.boolVal = VARIANT_TRUE;
	REQUIRE(S_OK == row.html->scrollIntoView(align));
	REQUIRE(S_OK == scroller->get_scrollTop(&offset) && 60 == offset);
	align.boolVal = VARIANT_FALSE;
	REQUIRE(S_OK == row.html->scrollIntoView(align));
	REQUIRE(S_OK == scroller->get_scrollTop(&offset) && !offset);
	align.vt = VT_EMPTY;
	REQUIRE(S_OK == row.html->scrollIntoView(align));
	REQUIRE(S_OK == scroller->get_scrollTop(&offset) && 60 == offset);
	Pump();
	REQUIRE(2 == scroll->count && 2 == moved->count);
	wprintf(L"PASS nearest scroll legacy zero, Boolean and omitted argument semantics unchanged\n");

	REQUIRE(S_OK == scroller->put_scrollTop(0));
	REQUIRE(S_OK == row.html->put_className(CStackBSTR(L"lower")));
	SendMessageW(view.Control(), WM_PAINT, 0, 0);
	Pump();
	REQUIRE(3 == moved->count && paneTop + 114 == bounds.top && paneTop + 126 == bounds.bottom);
	REQUIRE(S_OK == command.html->click());
	REQUIRE(1 == callback->count);
	REQUIRE(S_OK == scroller->get_scrollTop(&offset) && 6 == offset);
	Pump();
	REQUIRE(4 == moved->count && paneTop + 108 == bounds.top && paneTop + 120 == bounds.bottom);
	REQUIRE(S_OK == target->ScrollIntoViewNearest());
	Pump();
	REQUIRE(4 == moved->count && 4 == scroll->count);
	// Hoisting the row must not clip an earlier layer in the same scope.
	TStackRef<IHTMLElement> hit;
	REQUIRE(S_OK == document->elementFromPoint(24, 6, &hit));
	REQUIRE(hit == static_cast<IHTMLElement*>(peer.html));
	wprintf(L"PASS nearest scroll transformed layer follows pane, earlier sibling still hit, repeat stays silent\n");
	REQUIRE(S_OK == source->CopyAuthoredMarkup(&after, &saved));
	REQUIRE(!lstrcmpW(before, after) && !lstrcmpW(original, saved));
	REQUIRE(S_FALSE == persist->IsDirty());
	REQUIRE(S_OK == document->queryCommandEnabled(CStackBSTR(L"Undo"), &enabled) && !enabled);
	REQUIRE(S_OK == document->queryCommandEnabled(CStackBSTR(L"Redo"), &enabled) && !enabled);
	view.CheckDenied(1);
	wprintf(L"PASS nearest scroll native callback, transformed bottom edge, clean source and history, no script engine\n");

	REQUIRE(S_OK == pane.html->put_innerHTML(CStackBSTR(L"<div id='row'></div>")));
	REQUIRE(FAILED(target->ScrollIntoViewNearest()));
	Element replacement(view.dom, L"row");
	TStackRef<ITritonElementView> fresh;
	REQUIRE(S_OK == replacement.html.QueryInterface(&fresh));
	REQUIRE(S_OK == fresh->ScrollIntoViewNearest());
	view.Close();
	REQUIRE(FAILED(fresh->ScrollIntoViewNearest()));
	wprintf(L"PASS nearest scroll replaced element, explicit rebind and teardown\n");
}

static void ExpectClip (ITritonElementView2* target, LONG left, LONG top, LONG right, LONG bottom)
{
	TStackRef<IHTMLRect> rect;
	LONG edge;
	REQUIRE(S_OK == target->GetClippedClientRect(&rect) && rect);
	REQUIRE(S_OK == rect->get_left(&edge) && left == edge);
	REQUIRE(S_OK == rect->get_top(&edge) && top == edge);
	REQUIRE(S_OK == rect->get_right(&edge) && right == edge);
	REQUIRE(S_OK == rect->get_bottom(&edge) && bottom == edge);
}

static void ExpectEmptyClip (ITritonElementView2* target)
{
	IHTMLRect* rect = reinterpret_cast<IHTMLRect*>(1);
	REQUIRE(S_FALSE == target->GetClippedClientRect(&rect) && !rect);
	TStackRef<ITritonElementView3> view;
	TStackRef<IHTMLRectCollection> boxes;
	LONG count;
	REQUIRE(S_OK == target->QueryInterface(IID_ITritonElementView3, reinterpret_cast<void**>(&view)));
	REQUIRE(S_OK == view->GetClippedClientRects(&boxes) && boxes);
	REQUIRE(S_OK == boxes->get_length(&count) && !count);
}

static void VerifyClippedFragments (View& view)
{
	static const char page[] = "<!doctype html><style>body{margin:0}"
		"#tiny{width:20.5px;height:10.5px;overflow:hidden}"
		"#shift{width:30px;height:12px;transform:translateY(10.5px)}"
		"#shift.sliver{transform:translateY(10.25px)}"
		"#shift.flat{transform:scale(0);transform-origin:3.5px 4.5px}"
		"#shift.gone{display:none}"
		"#pane{width:20px;height:8px;overflow:scroll}"
		"#lines{width:230px;font:16px/32px Arial}</style>"
		"<div id='tiny'><div id='shift'></div></div>"
		"<div id='pane'><div id='lines'><span id='words'>MMMMMMMMMMMM<br>i</span></div></div>"
		"<input id='text'>";
	view.Load(SLP(page));
	Element shift(view.dom, L"shift");
	Element pane(view.dom, L"pane");
	Element words(view.dom, L"words");
	TStackRef<ITritonElementView2> target;
	REQUIRE(S_OK == shift.html.QueryInterface(&target));
	ExpectEmptyClip(target);
	REQUIRE(S_OK == shift.html->put_className(CStackBSTR(L"sliver")));
	ExpectClip(target, 0, 10, 21, 11);
	REQUIRE(S_OK == shift.html->put_className(CStackBSTR(L"flat")));
	ExpectEmptyClip(target);
	REQUIRE(S_OK == shift.html->put_className(CStackBSTR(L"gone")));
	ExpectEmptyClip(target);
	wprintf(L"PASS clipped rect fractional edge contact, transformed sliver, zero area and absent box\n");

	// Only the first line extends past x=80. After scrolling down, the
	// bounding rectangle overlaps the pane but neither line intersects it.
	TStackRef<IHTMLElement2> scroller;
	TStackRef<IHTMLElement2> element;
	TStackRef<IHTMLRect> bounds;
	TStackRef<IHTMLRect> portion;
	TStackRef<IHTMLRectCollection> fragments;
	TStackRef<ITritonElementView2> lines;
	LONG value;
	REQUIRE(S_OK == pane.html.QueryInterface(&scroller));
	REQUIRE(S_OK == words.html.QueryInterface(&element));
	REQUIRE(S_OK == words.html.QueryInterface(&lines));
	REQUIRE(S_OK == element->getClientRects(&fragments));
	REQUIRE(S_OK == fragments->get_length(&value) && value >= 2);
	REQUIRE(S_OK == scroller->put_scrollLeft(80));
	REQUIRE(S_OK == lines->GetClippedClientRect(&portion) && portion);
	REQUIRE(S_OK == scroller->put_scrollTop(40));
	REQUIRE(S_OK == element->getBoundingClientRect(&bounds));
	REQUIRE(S_OK == bounds->get_top(&value) && value < 10);
	REQUIRE(S_OK == bounds->get_bottom(&value) && value > 19);
	REQUIRE(S_OK == bounds->get_left(&value) && value < 0);
	REQUIRE(S_OK == bounds->get_right(&value) && value > 20);
	ExpectEmptyClip(lines);
	wprintf(L"PASS clip fragments empty collection for zero area, absent boxes and gap-only intersection\n");
	REQUIRE(S_OK == scroller->get_scrollLeft(&value) && 80 == value);
	REQUIRE(S_OK == scroller->get_scrollTop(&value) && 40 == value);
	view.CheckDenied(0);
	wprintf(L"PASS clipped rect multiline gap excluded before union, pane offsets unchanged\n");
}

static void VerifyClippedAnchor (View& view, bool mixed)
{
	static const char page[] = "<!doctype html><style>body{margin:0}"
		"#pane{width:200px;height:120px;overflow:scroll}"
		"#pane.part{height:66px;overflow:hidden}#pane.cut{height:55px;overflow:hidden}"
		"#pane.open{height:55px;overflow:visible}#row{width:80px;height:12px}</style>"
		"<div id='pane'><div style='height:60px'></div><div id='row'></div></div>"
		"<input id='text'><script>function tritonCommand(x){var r=document.getElementById('row');"
		"document.getElementById('pane').className='part';"
		"if(typeof r.GetClippedClientRect==='undefined')"
		"document.getElementById('text').value=String(r.getBoundingClientRect().bottom);}</script>";
	view.Load(SLP(page), mixed);
	Element pane(view.dom, L"pane");
	Element row(view.dom, L"row");
	Element text(view.dom, L"text");
	TStackRef<ITritonElementView2> target;
	REQUIRE(S_OK == row.html.QueryInterface(&target));
	if(mixed)
	{
		Command(view, L"clip");
		view.CheckValue(L"72");
		ExpectClip(target, 0, 60, 80, 66);
		wprintf(L"PASS clipped rect typed method private, script bounds unchanged, native read after script edit\n");
		return;
	}

	TStackRef<IHTMLDocument2> document;
	TStackRef<ITritonAuthoredMarkup> source;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<IHTMLElement2> element;
	TStackRef<IHTMLElement2> scroller;
	TStackRef<IHTMLRect> saved;
	TStackRef<CSink> moved;
	TStackRef<CSink> scroll;
	CStackBSTR root;
	CStackBSTR original;
	CStackBSTR after;
	CStackBSTR markup;
	VARIANT_BOOL enabled;
	LONG value;
	REQUIRE(S_OK == view.dom.QueryInterface(&document));
	REQUIRE(S_OK == view.dom.QueryInterface(&source));
	REQUIRE(S_OK == view.dom.QueryInterface(&persist));
	REQUIRE(S_OK == row.html.QueryInterface(&element));
	REQUIRE(S_OK == pane.html.QueryInterface(&scroller));
	REQUIRE(S_OK == source->CopyAuthoredMarkup(&root, &original));
	text.Focus();
	moved.Attach(__new CSink);
	scroll.Attach(__new CSink);
	row.Add(TritonEventBoundsChange, moved, TritonIncludeSynthetic);
	pane.Add(TritonEventScroll, scroll, TritonIncludeSynthetic);
	REQUIRE(S_OK == target->GetClippedClientRect(&saved) && saved);
	ExpectClip(target, 0, 60, 80, 72);
	REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"part")));
	ExpectClip(target, 0, 60, 80, 66);
	REQUIRE(S_OK == saved->get_bottom(&value) && 72 == value);
	REQUIRE(S_OK == saved->put_bottom(1));
	ExpectClip(target, 0, 60, 80, 66);
	REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"cut")));
	ExpectEmptyClip(target);
	Pump();
	REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"open")));
	ExpectClip(target, 0, 60, 80, 72);
	Pump();
	REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"cut")));
	ExpectEmptyClip(target);
	TStackRef<IHTMLRect> raw;
	REQUIRE(S_OK == element->getBoundingClientRect(&raw) && raw);
	REQUIRE(S_OK == raw->get_top(&value) && 60 == value);
	REQUIRE(S_OK == raw->get_bottom(&value) && 72 == value);
	Pump();
	REQUIRE(!moved->count && !scroll->count);
	REQUIRE(S_OK == scroller->get_scrollTop(&value) && !value);
	wprintf(L"PASS clipped rect full, partial, empty, overflow visible and hidden, independent snapshot and silent reads\n");

	CheckFieldFocus(document, text);
	REQUIRE(S_OK == source->CopyAuthoredMarkup(&after, &markup));
	REQUIRE(!lstrcmpW(root, after) && !lstrcmpW(original, markup));
	REQUIRE(S_FALSE == persist->IsDirty());
	REQUIRE(S_OK == document->queryCommandEnabled(CStackBSTR(L"Undo"), &enabled) && !enabled);
	REQUIRE(S_OK == document->queryCommandEnabled(CStackBSTR(L"Redo"), &enabled) && !enabled);
	view.CheckDenied(1);
	wprintf(L"PASS clipped rect focus, authored markup, dirty state and history preserved without scripting\n");

	REQUIRE(S_OK == pane.html->put_innerHTML(CStackBSTR(L"<div id='row'></div>")));
	IHTMLRect* failed = reinterpret_cast<IHTMLRect*>(1);
	REQUIRE(FAILED(target->GetClippedClientRect(&failed)) && !failed);
	Element replacement(view.dom, L"row");
	TStackRef<ITritonElementView2> fresh;
	REQUIRE(S_OK == replacement.html.QueryInterface(&fresh));
	ExpectClip(fresh, 0, 0, 80, 12);
	view.Close();
	failed = reinterpret_cast<IHTMLRect*>(1);
	REQUIRE(FAILED(fresh->GetClippedClientRect(&failed)) && !failed);
	wprintf(L"PASS clipped rect replacement, explicit rebinding and teardown\n");
}

static void ReadClippedBounds (CSink* sink, const TritonElementEvent* info)
{
	RECT& bounds = *static_cast<RECT*>(sink->context);
	TStackRef<ITritonElementView2> view;
	TStackRef<IHTMLRect> rect;
	REQUIRE(TritonEventClippedBoundsChange == info->kind || TritonEventClippedFragmentsChange == info->kind);
	REQUIRE(TritonPhaseTarget == info->phase);
	REQUIRE(TritonOriginSynthetic == info->origin && !info->state);
	REQUIRE(S_OK == info->target->QueryInterface(IID_ITritonElementView2, reinterpret_cast<void**>(&view)));
	HRESULT hr = view->GetClippedClientRect(&rect);
	if(S_FALSE == hr)
	{
		REQUIRE(!rect);
		SetRectEmpty(&bounds);
	}
	else
	{
		REQUIRE(S_OK == hr && rect);
		REQUIRE(S_OK == rect->get_left(&bounds.left));
		REQUIRE(S_OK == rect->get_top(&bounds.top));
		REQUIRE(S_OK == rect->get_right(&bounds.right));
		REQUIRE(S_OK == rect->get_bottom(&bounds.bottom));
		REQUIRE(!IsRectEmpty(&bounds));
	}
}

static void VerifyClipEvents (View& view, bool mixed)
{
	static const char page[] = "<!doctype html><style>body{margin:0}#outer{height:140px}"
		"#pane{width:200px;height:120px;overflow:scroll}"
		"#pane.part{height:66px;overflow:hidden}#pane.cut{height:55px;overflow:hidden}"
		"#pane.open{height:55px;overflow:visible}#row{width:80px;height:12px}"
		"#row.shift{transform:translateY(4px)}#row.wide{width:90px}</style>"
		"<div id='outer'><div id='pane'><div style='height:60px'></div><div id='row'></div></div></div>"
		"<input id='text'><script>var row=document.getElementById('row'),n=0;"
		"row.addEventListener('clippedboundschange',function(){document.getElementById('text').value=String(++n);});"
		"function tritonCommand(x){if(x==='dispatch'){row.dispatchEvent(new Event('clippedboundschange'));}"
		"else{document.getElementById('pane').className='part';}}</script>";
	view.Load(SLP(page), mixed);
	Element outer(view.dom, L"outer");
	Element pane(view.dom, L"pane");
	Element row(view.dom, L"row");
	Element text(view.dom, L"text");
	HWND hwnd = view.Control();
	const DWORD kind = TritonEventClippedBoundsChange;
	const DWORD opt = TritonIncludeSynthetic;
	const DWORD capture = opt | TritonCapture;
	RECT bounds = {0};
	TStackRef<ITritonDocumentEvents> events;
	TStackRef<CViewCapture> pageSink;
	TStackRef<CSink> target;
	TStackRef<CSink> once;
	TStackRef<CSink> filtered;
	TStackRef<CSink> parent;
	TStackRef<CSink> bubble;
	TStackRef<CSink> raw;
	TStackRef<CSink> resize;
	REQUIRE(35 == kind);
	REQUIRE(S_OK == view.dom.QueryInterface(&events));
	pageSink.Attach(__new CViewCapture(kind));
	target.Attach(__new CSink);
	once.Attach(__new CSink);
	filtered.Attach(__new CSink);
	parent.Attach(__new CSink(TritonPreventDefault));
	bubble.Attach(__new CSink);
	raw.Attach(__new CSink);
	resize.Attach(__new CSink);
	target->target = row.html;
	target->context = &bounds;
	target->during = ReadClippedBounds;
	REQUIRE(S_OK == events->AddEventListener(TritonScopeWindow, kind, pageSink, capture));
	REQUIRE(S_OK == events->AddEventListener(TritonScopeDocument, kind, pageSink, capture));
	row.Add(kind, filtered, TritonOnce);
	if(!mixed)
	{
		REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"part")));
		SendMessageW(hwnd, WM_PAINT, 0, 0);
		Pump();
		REQUIRE(!filtered->count && !pageSink->count);
		REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"")));
	}
	row.Add(kind, target, opt);
	row.Add(kind, once, opt | TritonOnce);
	REQUIRE(S_FALSE == row.events->AddEventListener(kind, target, opt));
	outer.Add(kind, parent, capture);
	outer.Add(kind, bubble, opt);
	row.Add(TritonEventBoundsChange, raw, opt);
	row.Add(TritonEventResize, resize, opt);
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(!target->count && !pageSink->count && !once->count);
	if(mixed)
	{
		Command(view, L"dispatch");
		Pump();
		view.CheckValue(L"1");
		REQUIRE(!once->count && !target->count && !pageSink->count);
		Command(view, L"clip");
		SendMessageW(hwnd, WM_PAINT, 0, 0);
		Pump();
		REQUIRE(1 == target->count && 1 == once->count && 2 == pageSink->count);
		REQUIRE(66 == bounds.bottom && !raw->count && !resize->count);
		view.CheckValue(L"1");
		wprintf(L"PASS clip event script dispatch isolated both ways, real script clipping triggers native observation\n");
		return;
	}

	TStackRef<IHTMLDocument2> document;
	TStackRef<ITritonAuthoredMarkup> source;
	TStackRef<IPersistStreamInit> persist;
	CStackBSTR root;
	CStackBSTR original;
	CStackBSTR after;
	CStackBSTR markup;
	VARIANT_BOOL enabled;
	REQUIRE(S_OK == view.dom.QueryInterface(&document));
	REQUIRE(S_OK == view.dom.QueryInterface(&source));
	REQUIRE(S_OK == view.dom.QueryInterface(&persist));
	REQUIRE(S_OK == source->CopyAuthoredMarkup(&root, &original));
	text.Focus();
	REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"part")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	REQUIRE(!target->count && !pageSink->count);
	Pump();
	REQUIRE(1 == target->count && 1 == once->count && 1 == parent->count && 2 == pageSink->count);
	REQUIRE(parent->order < target->order && TritonPhaseCapture == parent->phase);
	REQUIRE(!bubble->count && !filtered->count);
	REQUIRE(!bounds.left && 60 == bounds.top && 80 == bounds.right && 66 == bounds.bottom);
	REQUIRE(S_FALSE == row.events->RemoveEventListener(kind, once, 0));
	wprintf(L"PASS clip event silent baseline, direct opt-in, deferred delivery, capture, duplicate and once\n");

	REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"cut")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(2 == target->count && IsRectEmpty(&bounds));
	REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"open")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(3 == target->count && 60 == bounds.top && 72 == bounds.bottom);
	REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"cut")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(4 == target->count && IsRectEmpty(&bounds) && !raw->count && !resize->count);
	REQUIRE(S_OK == row.html->put_className(CStackBSTR(L"shift")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(4 == target->count && 1 == raw->count && !resize->count);
	REQUIRE(4 == parent->count && 8 == pageSink->count && !bubble->count && 1 == once->count);
	wprintf(L"PASS clip event full to partial to empty, overflow toggles, hidden movement affects only ordinary bounds\n");

	REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"open")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"cut")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(4 == target->count && 8 == pageSink->count);
	REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"part")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	REQUIRE(S_OK == row.html->put_className(CStackBSTR(L"wide")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(5 == target->count && 2 == raw->count && 1 == resize->count);
	REQUIRE(90 == bounds.right && 60 == bounds.top && 66 == bounds.bottom && !filtered->count);
	wprintf(L"PASS clip event net-zero suppression, coalescing and independent resize and bounds baselines\n");

	REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"open")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	row.Remove(kind, target);
	Pump();
	REQUIRE(5 == target->count && 10 == pageSink->count);
	row.Add(kind, target, opt);
	Pump();
	REQUIRE(5 == target->count);
	CheckFieldFocus(document, text);
	REQUIRE(S_OK == source->CopyAuthoredMarkup(&after, &markup));
	REQUIRE(!lstrcmpW(root, after) && !lstrcmpW(original, markup));
	REQUIRE(S_FALSE == persist->IsDirty());
	REQUIRE(S_OK == document->queryCommandEnabled(CStackBSTR(L"Undo"), &enabled) && !enabled);
	REQUIRE(S_OK == document->queryCommandEnabled(CStackBSTR(L"Redo"), &enabled) && !enabled);
	view.CheckDenied(1);
	REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"cut")));
	SendMessageW(hwnd, WM_PAINT, 0, 0);
	view.Close();
	Pump();
	REQUIRE(5 == target->count && 10 == pageSink->count);
	wprintf(L"PASS clip event pending removal, silent rebind, clean source and history, denied script and teardown\n");
}

static void VerifyClipScrolling (View& view, DWORD kind)
{
	static const char page[] = "<!doctype html><style>body{margin:0}"
		"#outer{width:80px;height:70px;overflow:scroll}#pane{width:200px;height:120px;overflow:scroll}"
		"#row{width:80px;height:20px;margin-left:20px}</style>"
		"<div id='outer'><div id='pane'><div style='height:20px'></div><div id='row'></div>"
		"<div style='height:80.5px'></div></div></div><input id='text'><div style='height:1800px'></div>";
	view.Load(SLP(page));
	Element outer(view.dom, L"outer");
	Element pane(view.dom, L"pane");
	Element row(view.dom, L"row");
	TStackRef<IHTMLElement2> inner;
	TStackRef<IHTMLElement2> scroller;
	TStackRef<IHTMLDocument2> document;
	TStackRef<IHTMLWindow2> window;
	TStackRef<CSink> target;
	RECT bounds = {0};
	LONG offset;
	PCWSTR label = TritonEventClippedFragmentsChange == kind ? L"fragment event" : L"clip event";
	const DWORD opt = TritonIncludeSynthetic;
	REQUIRE(S_OK == pane.html.QueryInterface(&inner));
	REQUIRE(S_OK == outer.html.QueryInterface(&scroller));
	REQUIRE(S_OK == view.dom.QueryInterface(&document));
	REQUIRE(S_OK == document->get_parentWindow(&window));
	target.Attach(__new CSink);
	target->during = ReadClippedBounds;
	target->context = &bounds;
	row.Add(kind, target, opt);
	// Only a clipped listener is registered. The inner pane clamps at 0.5.
	REQUIRE(S_OK == inner->put_scrollTop(1));
	REQUIRE(S_OK == inner->get_scrollTop(&offset) && !offset);
	REQUIRE(!target->count);
	Pump();
	REQUIRE(1 == target->count && 19 == bounds.top && 40 == bounds.bottom && 80 == bounds.right);
	REQUIRE(S_OK == inner->put_scrollTop(0));
	REQUIRE(S_OK == scroller->put_scrollLeft(10));
	REQUIRE(S_OK == scroller->put_scrollTop(10));
	Pump();
	REQUIRE(2 == target->count && 10 == bounds.left && 10 == bounds.top && 80 == bounds.right);
	REQUIRE(S_OK == window->scrollTo(0, 10));
	REQUIRE(S_OK == scroller->put_scrollTop(0));
	Pump();
	REQUIRE(2 == target->count);
	REQUIRE(S_OK == window->scrollTo(0, 30));
	Pump();
	REQUIRE(3 == target->count && !bounds.top && 10 == bounds.bottom);
	REQUIRE(S_OK == window->scrollTo(0, 0));
	Pump();
	REQUIRE(4 == target->count && 20 == bounds.top);
	wprintf(L"PASS %s alone tracks fractional, nested and viewport scroll and suppresses opposing offsets\n", label);

	row.Remove(kind, target);
	TStackRef<CSink> again;
	again.Attach(__new CSink);
	again->context = static_cast<IHTMLElement2*>(scroller);
	again->during = MoveAnchorAgain;
	row.Add(kind, again, opt);
	REQUIRE(S_OK == scroller->put_scrollTop(10));
	Pump();
	REQUIRE(8 == again->count);
	again->during = NULL;
	REQUIRE(S_OK == scroller->put_scrollTop(0));
	Pump();
	REQUIRE(9 == again->count && 4 == target->count);
	wprintf(L"PASS %s nested pumping, eight feedback rounds and recovery\n", label);

	REQUIRE(S_OK == row.html->insertAdjacentHTML(CStackBSTR(L"beforebegin"), CStackBSTR(L"<div style='height:5px'></div>")));
	SendMessageW(view.Control(), WM_PAINT, 0, 0);
	Pump();
	REQUIRE(10 == again->count);
	REQUIRE(S_OK == scroller->put_scrollTop(10));
	REQUIRE(S_OK == pane.html->put_innerHTML(CStackBSTR(L"<div id='row'></div>")));
	SendMessageW(view.Control(), WM_PAINT, 0, 0);
	Pump();
	REQUIRE(10 == again->count && S_FALSE == row.events->RemoveEventListener(kind, again, 0));
	Element fresh(view.dom, L"row");
	fresh.Add(kind, target, opt);
	REQUIRE(S_OK == scroller->put_scrollTop(0));
	Pump();
	REQUIRE(5 == target->count && 10 == again->count);
	view.CheckDenied(0);
	wprintf(L"PASS %s follows surviving identity, retires a replaced target and requires explicit registration\n", label);
}

static void CheckFragmentRect (VARIANT& item, LONG left, LONG top, LONG right, LONG bottom)
{
	TStackRef<IHTMLRect> rect;
	LONG value;
	REQUIRE(VT_DISPATCH == item.vt && item.pdispVal);
	REQUIRE(S_OK == item.pdispVal->QueryInterface(IID_IHTMLRect, reinterpret_cast<void**>(&rect)));
	VariantClear(&item);
	REQUIRE(S_OK == rect->get_left(&value) && left == value);
	REQUIRE(S_OK == rect->get_top(&value) && top == value);
	REQUIRE(S_OK == rect->get_right(&value) && right == value);
	REQUIRE(S_OK == rect->get_bottom(&value) && bottom == value);
	// Mutating a returned rectangle must leave subsequent reads intact.
	REQUIRE(S_OK == rect->put_right(999));
}

static void ExpectFragment (IHTMLRectCollection* collection, LONG at, LONG left, LONG top, LONG right, LONG bottom)
{
	VARIANT index = {0};
	VARIANT item = {0};
	index.vt = VT_I4;
	index.lVal = at;
	REQUIRE(S_OK == collection->item(&index, &item));
	CheckFragmentRect(item, left, top, right, bottom);
}

static void ReadClipFragments (CSink*, const TritonElementEvent* info)
{
	TStackRef<ITritonElementView3> target;
	TStackRef<IHTMLRectCollection> boxes;
	LONG count;
	REQUIRE(TritonEventClippedBoundsChange == info->kind && TritonPhaseTarget == info->phase);
	REQUIRE(S_OK == info->target->QueryInterface(IID_ITritonElementView3, reinterpret_cast<void**>(&target)));
	REQUIRE(S_OK == target->GetClippedClientRects(&boxes) && boxes);
	REQUIRE(S_OK == boxes->get_length(&count) && 2 == count);
	ExpectFragment(boxes, 0, 0, 0, 90, 32);
	ExpectFragment(boxes, 1, 0, 32, 4, 55);
	ExpectClip(target, 0, 0, 90, 55);
}

static void CheckFragmentEnumeration (IHTMLRectCollection* boxes)
{
	TStackRef<IUnknown> unknown;
	TStackRef<IEnumVARIANT> enumerator;
	VARIANT index = {0};
	VARIANT item = {0};
	ULONG fetched;
	index.vt = VT_I4;
	index.lVal = -1;
	REQUIRE(DISP_E_BADINDEX == boxes->item(&index, &item) && VT_EMPTY == item.vt);
	index.lVal = 2;
	REQUIRE(DISP_E_BADINDEX == boxes->item(&index, &item) && VT_EMPTY == item.vt);
	REQUIRE(S_OK == boxes->get__newEnum(&unknown));
	REQUIRE(S_OK == unknown.QueryInterface(&enumerator));
	REQUIRE(S_OK == enumerator->Next(1, &item, &fetched) && 1 == fetched);
	CheckFragmentRect(item, 0, 0, 90, 32);
	REQUIRE(S_OK == enumerator->Next(1, &item, &fetched) && 1 == fetched);
	CheckFragmentRect(item, 0, 32, 4, 55);
	REQUIRE(S_FALSE == enumerator->Next(1, &item, &fetched) && !fetched);
	REQUIRE(S_OK == enumerator->Reset());
	REQUIRE(S_OK == enumerator->Skip(1));
	REQUIRE(S_OK == enumerator->Next(1, &item, NULL));
	CheckFragmentRect(item, 0, 32, 4, 55);
}

static void VerifyClipFragmentList (View& view, bool mixed)
{
	static const char page[] = "<!doctype html><style>body{margin:0}"
		"#pane{width:90px;height:32.5px;overflow:hidden}#pane.tall{height:55px}"
		"#lines{width:230px;font:16px/32px Arial;transform:translateY(0.5px)}"
		"#lines.shift{transform:translateY(0.25px)}#lines.plain{transform:none}</style>"
		"<div id='pane'><div id='lines'><span id='words'>MMMMMMMMMMMM<br><span id='second'>i</span></span></div></div>"
		"<input id='text'><script>function tritonCommand(x){var w=document.getElementById('words');"
		"if(typeof w.GetClippedClientRects==='undefined')"
		"document.getElementById('text').value=String(w.getClientRects().length);}</script>";
	view.Load(SLP(page), mixed);
	Element pane(view.dom, L"pane");
	Element lines(view.dom, L"lines");
	Element words(view.dom, L"words");
	Element second(view.dom, L"second");
	TStackRef<ITritonElementView3> target;
	TStackRef<IHTMLElement2> element;
	TStackRef<IHTMLRectCollection> first;
	LONG count;
	REQUIRE(S_OK == words.html.QueryInterface(&target));
	REQUIRE(S_OK == words.html.QueryInterface(&element));
	REQUIRE(S_OK == target->GetClippedClientRects(&first) && first);
	REQUIRE(S_OK == first->get_length(&count) && 1 == count);
	ExpectFragment(first, 0, 0, 0, 90, 33);
	if(mixed)
	{
		Command(view, L"read");
		view.CheckValue(L"2");
		wprintf(L"PASS clip fragments typed COM only, authorized script still reads two unclipped lines\n");
		return;
	}

	TStackRef<CSink> sink;
	sink.Attach(__new CSink);
	sink->during = ReadClipFragments;
	words.Add(TritonEventClippedBoundsChange, sink, TritonIncludeSynthetic);
	// Public rounded fragments and clipped union agree in both states.
	// The second line first touches the edge, then enters by 0.25 px.
	for(UINT step = 0; step < 2; ++step)
	{
		TStackRef<IHTMLRectCollection> raw;
		TStackRef<IHTMLRectCollection> clipped;
		if(step)
		{
			REQUIRE(S_OK == lines.html->put_className(CStackBSTR(L"shift")));
		}
		REQUIRE(S_OK == element->getClientRects(&raw) && raw);
		REQUIRE(S_OK == raw->get_length(&count) && 2 == count);
		ExpectFragment(raw, 0, 0, 0, 160, 33);
		ExpectFragment(raw, 1, 0, 32, 4, 65);
		ExpectClip(target, 0, 0, 90, 33);
		REQUIRE(S_OK == target->GetClippedClientRects(&clipped) && clipped);
		REQUIRE(S_OK == clipped->get_length(&count) && count == (step ? 2 : 1));
		ExpectFragment(clipped, 0, 0, 0, 90, 33);
		if(step)
		{
			ExpectFragment(clipped, 1, 0, 32, 4, 33);
		}
		Pump();
		REQUIRE(!sink->count);
	}
	wprintf(L"PASS clip fragments fractional edge excludes touching line and retains positive sliver with identical union\n");

	REQUIRE(S_OK == lines.html->put_className(CStackBSTR(L"plain")));
	REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"tall")));
	SendMessageW(view.Control(), WM_PAINT, 0, 0);
	Pump();
	REQUIRE(1 == sink->count);
	TStackRef<IHTMLRectCollection> saved;
	REQUIRE(S_OK == target->GetClippedClientRects(&saved) && saved);
	REQUIRE(S_OK == saved->get_length(&count) && 2 == count);
	CheckFragmentEnumeration(saved);
	wprintf(L"PASS clip fragments callback read, union, ordered indexing, bad indices, enumeration and independent rectangles\n");

	REQUIRE(S_OK == second.html->put_innerText(CStackBSTR(L"MMMM")));
	TStackRef<IHTMLRectCollection> edited;
	REQUIRE(S_OK == target->GetClippedClientRects(&edited) && edited);
	REQUIRE(S_OK == edited->get_length(&count) && 2 == count);
	ExpectFragment(edited, 1, 0, 32, 54, 55);
	ExpectFragment(saved, 1, 0, 32, 4, 55);
	ExpectClip(target, 0, 0, 90, 55);
	Pump();
	REQUIRE(1 == sink->count);
	view.CheckDenied(1);
	wprintf(L"PASS clip fragments live text edit with stable clipped bounds, silent reads and no script engine\n");

	REQUIRE(S_OK == pane.html->put_innerHTML(CStackBSTR(L"<div id='words' style='height:8px'></div>")));
	IHTMLRectCollection* failed = reinterpret_cast<IHTMLRectCollection*>(1);
	REQUIRE(FAILED(target->GetClippedClientRects(&failed)) && !failed);
	Element replacement(view.dom, L"words");
	TStackRef<ITritonElementView3> fresh;
	REQUIRE(S_OK == replacement.html.QueryInterface(&fresh));
	edited.Release();
	REQUIRE(S_OK == fresh->GetClippedClientRects(&edited) && edited);
	ExpectFragment(edited, 0, 0, 0, 90, 8);
	view.Close();
	failed = reinterpret_cast<IHTMLRectCollection*>(1);
	REQUIRE(FAILED(fresh->GetClippedClientRects(&failed)) && !failed);
	REQUIRE(S_OK == first->get_length(&count) && 1 == count);
	ExpectFragment(first, 0, 0, 0, 90, 33);
	CheckFragmentEnumeration(saved);
	wprintf(L"PASS clip fragments stale target, replacement and retained snapshots after teardown\n");
}

static void VerifyFragmentQuota (View& view)
{
	// Each of 64 nested spans covers the same 1,024 short lines.
	// Scale the text into the viewport so no line is clipped away.
#define TRITON_REPEAT8(x) x x x x x x x x
	static const char page[] = "<!doctype html><style>body{margin:0}"
		"#block{font:16px/16px Arial;transform-origin:0 0;transform:scaleY(0.01)}"
		"#extra,#grow{width:10px;height:10px}#grow{position:fixed;top:0;left:0}#grow.off{display:none}#grow.again{background:green}</style>"
		"<input id='text'><div id='extra'></div><div id='grow' class='off'></div>"
		"<div id='block'>" TRITON_REPEAT8(TRITON_REPEAT8("<span>"))
		"<span id='leaf'>" TRITON_REPEAT8(TRITON_REPEAT8(TRITON_REPEAT8("i<br>i<br>")))
		"</span>" TRITON_REPEAT8(TRITON_REPEAT8("</span>")) "</div>";
#undef TRITON_REPEAT8
	view.Load(SLP(page));
	Element leaf(view.dom, L"leaf");
	Element grow(view.dom, L"grow");
	Element extra(view.dom, L"extra");
	const DWORD kind = TritonEventClippedFragmentsChange;
	const DWORD opt = TritonIncludeSynthetic;
	TStackRef<CSink> sink;
	TStackRef<CSink> other;
	TStackRef<CSink> pending;
	TStackRef<ITritonElementView3> target;
	TStackRef<IHTMLRectCollection> boxes;
	TStackRef<IHTMLElement> current(leaf.html);
	LONG count;
	sink.Attach(__new CSink);
	other.Attach(__new CSink);
	pending.Attach(__new CSink);
	REQUIRE(S_OK == current.QueryInterface(&target));
	REQUIRE(S_OK == target->GetClippedClientRects(&boxes));
	REQUIRE(S_OK == boxes->get_length(&count) && 1024 == count);
	for(UINT i = 0; i < 64; ++i)
	{
		TStackRef<ITritonElementEvents> events;
		TStackRef<IHTMLElement> parent;
		REQUIRE(S_OK == current.QueryInterface(&events));
		REQUIRE(S_OK == events->AddEventListener(kind, sink, opt));
		REQUIRE(S_OK == current->get_parentElement(&parent) && parent);
		current.Set(parent);
	}
	leaf.Add(kind, other, opt);
	grow.Add(kind, pending, opt);
	const HRESULT quota = HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA);
	REQUIRE(quota == extra.events->AddEventListener(kind, sink, opt));
	REQUIRE(S_FALSE == extra.events->RemoveEventListener(kind, sink, 0));
	REQUIRE(S_OK == grow.html->put_className(CStackBSTR(L"on")));
	SendMessageW(view.Control(), WM_PAINT, 0, 0);
	Pump();
	REQUIRE(!pending->count);
	leaf.Remove(kind, sink);
	REQUIRE(quota == extra.events->AddEventListener(kind, sink, opt));
	leaf.Remove(kind, other);
	extra.Add(kind, sink, opt);
	// Remeasure identical geometry after freeing space. The last valid list was empty.
	REQUIRE(S_OK == grow.html->put_className(CStackBSTR(L"again")));
	SendMessageW(view.Control(), WM_PAINT, 0, 0);
	Pump();
	REQUIRE(1 == pending->count);
	REQUIRE(!sink->count);
	view.CheckDenied(0);
	wprintf(L"PASS fragment event shared baseline quota, failed registration rollback, last removal and measurement recovery\n");
}

static void ReadObservedFragments (CSink* sink, const TritonElementEvent* info)
{
	TStackRef<ITritonElementView3> view;
	TStackRef<IHTMLRectCollection> boxes;
	LONG count;
	REQUIRE(TritonEventClippedFragmentsChange == info->kind && TritonPhaseTarget == info->phase);
	REQUIRE(TritonOriginSynthetic == info->origin && !info->state);
	REQUIRE(S_OK == info->target->QueryInterface(IID_ITritonElementView3, reinterpret_cast<void**>(&view)));
	REQUIRE(S_OK == view->GetClippedClientRects(&boxes) && boxes);
	REQUIRE(S_OK == boxes->get_length(&count));
	if(4 == sink->count)
	{
		REQUIRE(!count);
	}
	else
	{
		const bool sliver = 1 == sink->count;
		REQUIRE(2 == count);
		ExpectFragment(boxes, 0, 0, 0, 90, sliver ? 33 : 32);
		ExpectFragment(boxes, 1, 0, 32, sink->count <= 2 ? 4 : 54, sliver ? 33 : 55);
	}
	if(5 == sink->count)
	{
		// Retire the current watch while the bounds event is still due.
		static_cast<Element*>(sink->context)->Remove(info->kind, sink);
	}
}

static void RestoreFragmentPane (CSink* sink, const TritonElementEvent*)
{
	if(1 == sink->count)
	{
		Element* pane = static_cast<Element*>(sink->context);
		REQUIRE(S_OK == pane->html->put_className(CStackBSTR(L"tall")));
		Pump();
		REQUIRE(1 == sink->count);
	}
}

static void VerifyFragmentEvents (View& view, bool mixed)
{
	static const char page[] = "<!doctype html><style>body{margin:0}#outer{height:100px}"
		"#pane{width:90px;height:32.5px;overflow:hidden}#pane.tall{height:55px}#pane.shut{height:0}"
		"#lines{width:166px;font:16px/32px Arial;transform:translateY(0.5px)}"
		"#lines.shift{transform:translateY(0.25px)}#lines.near{transform:translateY(0.375px)}"
		"#lines.plain{transform:none}</style>"
		"<div id='outer'><div id='pane'><div id='lines'><span id='words'>MMMMMMMMMMMM i</span></div></div></div>"
		"<input id='text'><script>var w=document.getElementById('words'),n=0;"
		"w.addEventListener('clippedfragmentschange',function(){document.getElementById('text').value=String(++n);});"
		"function tritonCommand(x){if(x==='dispatch'){w.dispatchEvent(new Event('clippedfragmentschange'));}"
		"else{document.getElementById('lines').className='shift';}}</script>";
	view.Load(SLP(page), mixed);
	Element outer(view.dom, L"outer");
	Element pane(view.dom, L"pane");
	Element lines(view.dom, L"lines");
	Element words(view.dom, L"words");
	HWND child = view.Control();
	const DWORD kind = TritonEventClippedFragmentsChange;
	const DWORD opt = TritonIncludeSynthetic;
	const DWORD capture = opt | TritonCapture;
	TStackRef<ITritonDocumentEvents> events;
	TStackRef<CViewCapture> pageSink;
	TStackRef<CSink> target;
	TStackRef<CSink> once;
	TStackRef<CSink> filtered;
	TStackRef<CSink> parent;
	TStackRef<CSink> bubble;
	TStackRef<CSink> bounds;
	REQUIRE(36 == kind);
	REQUIRE(S_OK == view.dom.QueryInterface(&events));
	pageSink.Attach(__new CViewCapture(kind));
	target.Attach(__new CSink);
	once.Attach(__new CSink);
	filtered.Attach(__new CSink);
	parent.Attach(__new CSink(TritonPreventDefault));
	bubble.Attach(__new CSink);
	bounds.Attach(__new CSink);
	target->during = ReadObservedFragments;
	target->context = &words;
	target->target = words.html;
	REQUIRE(S_OK == events->AddEventListener(TritonScopeWindow, kind, pageSink, capture));
	REQUIRE(S_OK == events->AddEventListener(TritonScopeDocument, kind, pageSink, capture));
	words.Add(kind, filtered, TritonOnce);
	if(!mixed)
	{
		REQUIRE(S_OK == lines.html->put_className(CStackBSTR(L"shift")));
		SendMessageW(child, WM_PAINT, 0, 0);
		Pump();
		REQUIRE(!pageSink->count && !filtered->count);
		REQUIRE(S_OK == lines.html->put_className(CStackBSTR(L"")));
	}

	words.Add(kind, target, opt);
	words.Add(kind, once, opt | TritonOnce);
	REQUIRE(S_FALSE == words.events->AddEventListener(kind, target, opt));
	outer.Add(kind, parent, capture);
	outer.Add(kind, bubble, opt);
	words.Add(TritonEventClippedBoundsChange, bounds, opt);
	SendMessageW(child, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(!target->count && !bounds->count && !pageSink->count);
	if(mixed)
	{
		Command(view, L"dispatch");
		Pump();
		view.CheckValue(L"1");
		REQUIRE(!once->count && !target->count && !pageSink->count);
		Command(view, L"shift");
		SendMessageW(child, WM_PAINT, 0, 0);
		Pump();
		REQUIRE(1 == target->count && 1 == once->count && 2 == pageSink->count && !bounds->count);
		view.CheckValue(L"1");
		wprintf(L"PASS fragment event native and script dispatch isolated, real script layout change observed\n");
		return;
	}

	// One naturally wrapped text run, with no child element to observe.
	REQUIRE(S_OK == lines.html->put_className(CStackBSTR(L"shift")));
	SendMessageW(child, WM_PAINT, 0, 0);
	REQUIRE(!target->count);
	Pump();
	REQUIRE(1 == target->count && !bounds->count && 1 == once->count);
	REQUIRE(1 == parent->count && TritonPhaseCapture == parent->phase && parent->order < target->order);
	REQUIRE(2 == pageSink->count && !filtered->count && !bubble->count);
	wprintf(L"PASS fragment event opt-in, duplicate, capture, once, edge contact to positive sliver with fixed union\n");

	// A different positive overlap rounds to exactly the same two rectangles.
	REQUIRE(S_OK == lines.html->put_className(CStackBSTR(L"near")));
	SendMessageW(child, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(1 == target->count && !bounds->count);
	REQUIRE(S_OK == lines.html->put_className(CStackBSTR(L"plain")));
	REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"tall")));
	SendMessageW(child, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(2 == target->count && 1 == bounds->count);
	REQUIRE(S_OK == words.html->put_innerText(CStackBSTR(L"MMMMMMMMMMMM MMMM")));
	SendMessageW(child, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(3 == target->count && 1 == bounds->count);
	REQUIRE(S_OK == words.html->put_innerText(CStackBSTR(L"MMMMMMMMMMMM i")));
	SendMessageW(child, WM_PAINT, 0, 0);
	REQUIRE(S_OK == words.html->put_innerText(CStackBSTR(L"MMMMMMMMMMMM MMMM")));
	SendMessageW(child, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(3 == target->count && 1 == bounds->count);
	wprintf(L"PASS fragment event interior width change, ordered reads, equal rounded lists and net-zero suppression\n");

	REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"shut")));
	SendMessageW(child, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(4 == target->count && 2 == bounds->count);
	REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"tall")));
	SendMessageW(child, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(5 == target->count && 3 == bounds->count);
	REQUIRE(5 == parent->count && 10 == pageSink->count && 1 == once->count);
	REQUIRE(!bubble->count && !filtered->count);
	REQUIRE(S_FALSE == words.events->RemoveEventListener(kind, target, 0));
	wprintf(L"PASS fragment event empty and restore, self-removal leaves the pending union callback intact\n");

	// Bounds now runs first. Its callback restores the pane before a
	// fragment event can run. The old empty measurement must be discarded.
	TStackRef<CSink> restore;
	restore.Attach(__new CSink);
	restore->context = &pane;
	restore->during = RestoreFragmentPane;
	words.Add(TritonEventClippedBoundsChange, restore, opt);
	words.Add(kind, target, opt);
	REQUIRE(S_OK == pane.html->put_className(CStackBSTR(L"shut")));
	SendMessageW(child, WM_PAINT, 0, 0);
	Pump();
	REQUIRE(2 == restore->count && 5 == bounds->count);
	REQUIRE(5 == target->count && 10 == pageSink->count);
	view.CheckDenied(1);
	wprintf(L"PASS fragment event rechecks layout after a bounds callback, no stale delivery or script engine\n");
}

static void CheckReplacementRange (ITritonTextControl* field, LONG first, LONG last, PCWSTR direction = L"forward")
{
	LONG offset;
	CStackBSTR actual;
	REQUIRE(S_OK == field->get_selectionStart(&offset) && first == offset);
	REQUIRE(S_OK == field->get_selectionEnd(&offset) && last == offset);
	REQUIRE(S_OK == field->get_selectionDirection(&actual) && !lstrcmpW(actual, direction));
}

static void CheckReplacementLimits (View& view, ITritonTextControl2* field)
{
	const HRESULT tooLong = HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
	CStackBSTR backward(L"backward");
	CStackBSTR invalid(L"\xd800");
	CStackBSTR odd;
	odd.Attach(SysAllocStringByteLen("x", 1));
	REQUIRE(odd);
	REQUIRE(S_OK == field->setSelectionRange(1, 4, backward));
	REQUIRE(tooLong == field->ReplaceSelection(CStackBSTR(L"wxyz")));
	REQUIRE(E_INVALIDARG == field->ReplaceSelection(invalid));
	REQUIRE(E_INVALIDARG == field->ReplaceSelection(odd));
	view.CheckValue(L"abcdef");
	CheckReplacementRange(field, 1, 4, backward);
	REQUIRE(S_OK == field->ReplaceSelection(CStackBSTR(SLP(L"a\0b"))));
	view.CheckValue(L"aa\xfffd" L"bef");
	CheckReplacementRange(field, 4, 4);

	// The existing selection API permits positions inside UTF-16 clusters.
	static const WCHAR clusters[] = L"A\xd83d\xde00" L"e\x0301Z";
	REQUIRE(S_OK == view.text->put_value(CStackBSTR(clusters)));
	REQUIRE(S_OK == field->setSelectionRange(2, 3, backward));
	REQUIRE(E_INVALIDARG == field->ReplaceSelection(NULL));
	CheckReplacementRange(field, 2, 3, backward);
	REQUIRE(S_OK == field->setSelectionRange(3, 4, NULL));
	REQUIRE(E_INVALIDARG == field->ReplaceSelection(NULL));
	CheckReplacementRange(field, 3, 4);
	view.CheckValue(clusters);
	REQUIRE(S_OK == field->setSelectionRange(1, 5, NULL));
	REQUIRE(S_OK == field->ReplaceSelection(CStackBSTR(L"\xd83d\xde03")));
	view.CheckValue(L"A\xd83d\xde03Z");
	CheckReplacementRange(field, 3, 3);
	wprintf(L"PASS replace selection maxlength, malformed BSTR, embedded NUL, surrogate and combining boundaries\n");

	CStackBSTR limit;
	limit.Attach(SysAllocStringLen(NULL, 32767));
	REQUIRE(limit);
	for(UINT i = 0; i < limit.Length(); ++i)
	{
		limit[i] = L'x';
	}
	REQUIRE(S_OK == view.text->put_maxLength(-1));
	REQUIRE(S_OK == field->setSelectionRange(0, 4, NULL));
	REQUIRE(S_OK == field->ReplaceSelection(limit));
	REQUIRE(tooLong == field->ReplaceSelection(CStackBSTR(L"y")));
	view.CheckValue(limit);
	CheckReplacementRange(field, 32767, 32767);
	REQUIRE(S_OK == field->setSelectionRange(0, 32767, NULL));
	REQUIRE(S_OK == field->ReplaceSelection(NULL));
	view.CheckValue(L"");
	CheckReplacementRange(field, 0, 0);
	wprintf(L"PASS replace selection field ceiling, atomic overflow rejection and complete deletion\n");
}

static void ReplaceFromClick (CSink* sink, const TritonElementEvent*)
{
	ITritonTextControl2* field = static_cast<ITritonTextControl2*>(sink->context);
	sink->result = field->ReplaceSelection(CStackBSTR(L"!"));
}

static void VerifyReplaceSelection (View& view, bool mixed)
{
	static const char page[] = "<!doctype html><form id='form'>"
		"<input id='text' maxlength='6' value='abcdef'><textarea id='area' maxlength='6'>abcdef</textarea>"
		"<input id='read' readonly value='abc'><input id='off' disabled value='abc'>"
		"<fieldset disabled><input id='inherited' value='abc'></fieldset>"
		"<button id='button' type='button'>Insert</button></form>"
		"<script>function tritonCommand(x){var t=document.getElementById('text');"
		"if(typeof t.ReplaceSelection==='undefined'&&typeof t.replaceSelection==='undefined')"
		"document.getElementById('button').click();}</script>";
	view.Load(SLP(page), mixed);
	Element text(view.dom, L"text");
	Element area(view.dom, L"area");
	Element button(view.dom, L"button");
	Element form(view.dom, L"form");
	TStackRef<ITritonTextControl2> input;
	TStackRef<ITritonTextControl2> multi;
	TStackRef<IHTMLTextAreaElement> notes;
	TStackRef<IHTMLFormElement> reset;
	TStackRef<IHTMLDocument2> document;
	TStackRef<ITritonAuthoredMarkup> source;
	TStackRef<IPersistStreamInit> persist;
	TStackRef<CSink> callback;
	TStackRef<CSink> edits;
	CStackBSTR before;
	CStackBSTR original;
	CStackBSTR after;
	CStackBSTR markup;
	CStackBSTR value;
	CStackBSTR backward(L"backward");
	CStackBSTR lines(L"X\r\nY");
	VARIANT_BOOL enabled;
	REQUIRE(S_OK == view.dom.QueryInterface(&document));
	REQUIRE(S_OK == view.dom.QueryInterface(&source));
	REQUIRE(S_OK == view.dom.QueryInterface(&persist));
	REQUIRE(S_OK == source->CopyAuthoredMarkup(&before, &original));
	REQUIRE(S_OK == text.html.QueryInterface(&input));
	REQUIRE(S_OK == area.html.QueryInterface(&multi));
	REQUIRE(S_OK == area.html.QueryInterface(&notes));
	REQUIRE(S_OK == form.html.QueryInterface(&reset));
	callback.Attach(__new CSink);
	callback->context = static_cast<ITritonTextControl2*>(input);
	callback->during = ReplaceFromClick;
	button.Add(TritonEventClick, callback, TritonIncludeSynthetic);
	edits.Attach(__new CSink);
	form.Add(TritonEventInput, edits, TritonCapture | TritonIncludeSynthetic);
	form.Add(TritonEventChange, edits, TritonCapture | TritonIncludeSynthetic);
	button.Focus();
	REQUIRE(S_OK == input->setSelectionRange(1, 4, backward));
	if(mixed)
	{
		Command(view, L"click");
		REQUIRE(1 == callback->count && E_ACCESSDENIED == callback->result);
		view.CheckValue(L"abcdef");
		CheckReplacementRange(input, 1, 4, backward);
		REQUIRE(S_OK == input->ReplaceSelection(lines));
		view.CheckValue(L"aXYef");
		CheckReplacementRange(input, 3, 3);
		REQUIRE(!edits->count);
		wprintf(L"PASS replace selection typed method private, script reentry denied and idle runtime allowed\n");
		return;
	}

	REQUIRE(S_OK == multi->setSelectionRange(1, 4, backward));
	REQUIRE(S_OK == input->ReplaceSelection(lines));
	REQUIRE(S_OK == multi->ReplaceSelection(lines));
	view.CheckValue(L"aXYef");
	CheckReplacementRange(input, 3, 3);
	REQUIRE(S_OK == notes->get_value(&value) && !lstrcmpW(value, L"aX\nYef"));
	CheckReplacementRange(multi, 4, 4);
	REQUIRE(S_OK == button.html->click());
	REQUIRE(1 == callback->count && S_OK == callback->result);
	view.CheckValue(L"aXY!ef");
	CheckReplacementRange(input, 4, 4);
	REQUIRE(S_FALSE == input->ReplaceSelection(NULL));
	REQUIRE(S_OK == input->setSelectionRange(1, 4, NULL));
	REQUIRE(S_OK == input->ReplaceSelection(CStackBSTR(L"XY!")));
	CheckReplacementRange(input, 4, 4);
	REQUIRE(S_OK == input->setSelectionRange(3, 4, backward));
	REQUIRE(S_OK == input->ReplaceSelection(CStackBSTR(L"")));
	view.CheckValue(L"aXYef");
	CheckReplacementRange(input, 3, 3);
	wprintf(L"PASS replace selection backward CRLF carets 3 and 4, callback insertion, identical text and deletion\n");

	REQUIRE(S_OK == text.html->put_title(CStackBSTR(L"Updated")));
	CheckFieldFocus(document, button);
	view.CheckValue(L"aXYef");
	CheckReplacementRange(input, 3, 3);
	CheckReplacementRange(multi, 4, 4);
	REQUIRE(S_OK == reset->reset());
	view.CheckValue(L"abcdef");
	value.Clear();
	REQUIRE(S_OK == notes->get_value(&value) && !lstrcmpW(value, L"abcdef"));
	CheckReplacementLimits(view, input);
	static const PCWSTR blocked[] = {L"read", L"off", L"inherited"};
	for(UINT i = 0; i < ARRAYSIZE(blocked); ++i)
	{
		Element item(view.dom, blocked[i]);
		TStackRef<ITritonTextControl2> field;
		TStackRef<IHTMLInputElement> control;
		value.Clear();
		REQUIRE(S_OK == item.html.QueryInterface(&field));
		REQUIRE(S_OK == item.html.QueryInterface(&control));
		REQUIRE(S_OK == field->setSelectionRange(0, 2, backward));
		REQUIRE(E_ACCESSDENIED == field->ReplaceSelection(NULL));
		REQUIRE(S_OK == control->get_value(&value) && !lstrcmpW(value, L"abc"));
		CheckReplacementRange(field, 0, 2, backward);
	}
	REQUIRE(!edits->count);
	wprintf(L"PASS replace selection retained ranges, focus, Reset defaults, read-only and disabled fields\n");

	text.Focus();
	SendMessageW(view.Control(), WM_CHAR, L'x', 1);
	view.CheckValue(L"x");
	REQUIRE(1 == edits->count && TritonEventInput == edits->kind);
	REQUIRE(S_OK == document->queryCommandEnabled(CStackBSTR(L"Undo"), &enabled) && enabled);
	REQUIRE(E_INVALIDARG == input->ReplaceSelection(CStackBSTR(L"\xdc00")));
	REQUIRE(S_OK == document->queryCommandEnabled(CStackBSTR(L"Undo"), &enabled) && enabled);
	REQUIRE(S_OK == input->ReplaceSelection(CStackBSTR(L"y")));
	view.CheckValue(L"xy");
	CheckFieldFocus(document, text);
	REQUIRE(S_OK == document->queryCommandEnabled(CStackBSTR(L"Undo"), &enabled) && !enabled);
	button.Focus();
	Pump();
	REQUIRE(1 == edits->count);
	REQUIRE(S_OK == source->CopyAuthoredMarkup(&after, &markup));
	REQUIRE(!lstrcmpW(before, after) && !lstrcmpW(original, markup));
	REQUIRE(S_FALSE == persist->IsDirty());
	REQUIRE(S_OK == document->queryCommandEnabled(CStackBSTR(L"Undo"), &enabled) && !enabled);
	REQUIRE(S_OK == document->queryCommandEnabled(CStackBSTR(L"Redo"), &enabled) && !enabled);
	view.CheckDenied(1);
	wprintf(L"PASS replace selection silent native edit, field undo policy, clean markup and history, scripting denied\n");
}

static void ReadCompletedField (CSink*, const TritonElementEvent* info)
{
	TStackRef<ITritonTextControl> field;
	TStackRef<IHTMLInputElement> input;
	TStackRef<IHTMLTextAreaElement> area;
	CStackBSTR value;
	REQUIRE(TritonEventTextSelectionChange == info->kind && TritonPhaseTarget == info->phase);
	REQUIRE(TritonOriginSynthetic == info->origin && !info->state && info->target == info->currentTarget);
	REQUIRE(S_OK == info->target->QueryInterface(IID_ITritonTextControl, reinterpret_cast<void**>(&field)));
	if(S_OK == field.QueryInterface(&input))
	{
		REQUIRE(S_OK == input->get_value(&value) && !lstrcmpW(value, L"aXYef"));
		CheckReplacementRange(field, 3, 3);
	}
	else
	{
		REQUIRE(S_OK == field.QueryInterface(&area));
		REQUIRE(S_OK == area->get_value(&value) && !lstrcmpW(value, L"aX\nYef"));
		CheckReplacementRange(field, 4, 4);
	}
}

static void ChangeSelectionAgain (CSink* sink, const TritonElementEvent* info)
{
	TStackRef<ITritonTextControl> field;
	const UINT count = sink->count;
	REQUIRE(count <= 8);
	REQUIRE(S_OK == info->target->QueryInterface(IID_ITritonTextControl, reinterpret_cast<void**>(&field)));
	const LONG offset = count % 2 ? 0 : 1;
	REQUIRE(S_OK == field->setSelectionRange(offset, offset, NULL));
	Pump();
	REQUIRE(count == sink->count);
}

static void VerifyFieldSelectionEvents (View& view, bool mixed)
{
	static const char page[] = "<!doctype html><form id='form'><input id='text' value='abcdef' maxlength='6'>"
		"<div id='slot'><textarea id='area'>abcdef</textarea></div><input id='read' readonly value='abc'>"
		"<input id='secret' type='password' value='abc'><button id='other' type='button'>Focus</button></form>"
		"<script>var area=document.getElementById('area'),count=0;"
		"area.addEventListener('textselectionchange',function(){document.getElementById('text').value=String(++count);});"
		"function tritonCommand(x){if(x==='dispatch')area.dispatchEvent(new Event('textselectionchange'));"
		"else area.setSelectionRange(1,4,'backward');}</script>";
	view.Load(SLP(page), mixed);
	Element text(view.dom, L"text");
	Element area(view.dom, L"area");
	Element form(view.dom, L"form");
	Element other(view.dom, L"other");
	const DWORD kind = TritonEventTextSelectionChange;
	const DWORD opt = TritonIncludeSynthetic;
	const DWORD capture = opt | TritonCapture;
	TStackRef<ITritonDocumentEvents> events;
	TStackRef<ITritonTextControl2> input;
	TStackRef<ITritonTextControl2> multi;
	TStackRef<IHTMLFormElement> reset;
	TStackRef<IHTMLDocument2> document;
	TStackRef<CViewCapture> pageSink;
	TStackRef<CSink> target;
	TStackRef<CSink> once;
	TStackRef<CSink> filtered;
	TStackRef<CSink> parent;
	TStackRef<CSink> bubble;
	TStackRef<CSink> single;
	CStackBSTR backward(L"backward");
	CStackBSTR forward(L"forward");
	CStackBSTR lines(L"X\r\nY");
	REQUIRE(37 == kind);
	REQUIRE(S_OK == view.dom.QueryInterface(&events));
	REQUIRE(S_OK == view.dom.QueryInterface(&document));
	REQUIRE(S_OK == text.html.QueryInterface(&input));
	REQUIRE(S_OK == area.html.QueryInterface(&multi));
	REQUIRE(S_OK == form.html.QueryInterface(&reset));
	pageSink.Attach(__new CViewCapture(kind));
	target.Attach(__new CSink);
	target->target = area.html;
	once.Attach(__new CSink);
	filtered.Attach(__new CSink);
	parent.Attach(__new CSink(TritonPreventDefault));
	bubble.Attach(__new CSink);
	single.Attach(__new CSink);
	REQUIRE(S_OK == events->AddEventListener(TritonScopeWindow, kind, pageSink, capture));
	REQUIRE(S_OK == events->AddEventListener(TritonScopeDocument, kind, pageSink, capture));
	form.Add(kind, parent, capture);
	form.Add(kind, bubble, opt);
	area.Add(kind, filtered, TritonOnce);
	other.Focus();
	REQUIRE(S_OK == multi->setSelectionRange(2, 2, NULL));
	Pump();
	REQUIRE(!filtered->count && !parent->count && !pageSink->count);
	area.Add(kind, target, opt);
	area.Add(kind, once, opt | TritonOnce);
	REQUIRE(S_FALSE == area.events->AddEventListener(kind, target, opt));
	Pump();
	REQUIRE(!target->count && !once->count && !pageSink->count);
	if(mixed)
	{
		Command(view, L"dispatch");
		Pump();
		view.CheckValue(L"1");
		REQUIRE(!target->count && !once->count && !pageSink->count);
		Command(view, L"range");
		REQUIRE(!target->count);
		Pump();
		CheckReplacementRange(multi, 1, 4, backward);
		REQUIRE(1 == target->count && 1 == once->count && 2 == pageSink->count);
		view.CheckValue(L"1");
		wprintf(L"PASS field selection event synthetic script dispatch isolated, real script range observed by native host\n");
		return;
	}

	REQUIRE(S_OK == multi->setSelectionRange(1, 4, backward));
	REQUIRE(!target->count);
	Pump();
	REQUIRE(1 == target->count && 1 == once->count && 2 == pageSink->count);
	REQUIRE(TritonPhaseCapture == parent->phase && parent->order < target->order);
	REQUIRE(TritonPhaseTarget == target->phase && !target->state && TritonOriginSynthetic == target->origin);
	REQUIRE(S_OK == multi->put_selectionDirection(forward));
	Pump();
	REQUIRE(2 == target->count && 1 == once->count && 2 == parent->count && 4 == pageSink->count);
	REQUIRE(!bubble->count && !filtered->count);
	CheckFieldFocus(document, other);
	wprintf(L"PASS field selection event silent baseline, opt-in, capture, duplicate, once and unfocused direction change\n");

	area.Focus();
	other.Focus();
	REQUIRE(S_OK == multi->setSelectionRange(1, 4, forward));
	REQUIRE(S_OK == multi->setSelectionRange(0, 0, NULL));
	REQUIRE(S_OK == multi->setSelectionRange(1, 4, forward));
	Pump();
	REQUIRE(2 == target->count);
	text.Add(kind, single, opt);
	REQUIRE(S_OK == input->setSelectionRange(1, 4, backward));
	Pump();
	REQUIRE(1 == single->count);
	REQUIRE(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE) == input->ReplaceSelection(CStackBSTR(L"wxyz")));
	Pump();
	REQUIRE(1 == single->count);
	single->during = ReadCompletedField;
	target->during = ReadCompletedField;
	REQUIRE(S_OK == input->ReplaceSelection(lines));
	REQUIRE(S_OK == multi->ReplaceSelection(lines));
	REQUIRE(1 == single->count && 2 == target->count);
	Pump();
	REQUIRE(2 == single->count && 3 == target->count);
	REQUIRE(S_OK == input->setSelectionRange(1, 3, backward));
	REQUIRE(S_OK == input->ReplaceSelection(lines));
	Pump();
	REQUIRE(2 == single->count);
	single->during = NULL;
	REQUIRE(S_OK == input->setSelectionRange(1, 3, backward));
	Pump();
	single->during = ReadCompletedField;
	REQUIRE(S_OK == input->ReplaceSelection(lines));
	Pump();
	REQUIRE(4 == single->count);
	single->during = NULL;
	target->during = NULL;
	wprintf(L"PASS field selection event final value and caret for both controls, identical replacement, rejection and reversal\n");

	REQUIRE(S_OK == view.text->put_value(CStackBSTR(L"ab")));
	Pump();
	CheckReplacementRange(input, 2, 2);
	REQUIRE(5 == single->count);
	REQUIRE(S_OK == view.text->put_value(CStackBSTR(L"cd")));
	Pump();
	REQUIRE(5 == single->count);
	REQUIRE(S_OK == view.text->put_defaultValue(CStackBSTR(L"x")));
	REQUIRE(S_OK == reset->reset());
	Pump();
	CheckReplacementRange(input, 1, 1);
	REQUIRE(6 == single->count && 3 == target->count);
	CheckFieldFocus(document, other);
	wprintf(L"PASS field selection event clamping on value writes and Reset, value-only changes and focus alone stay silent\n");

	Element secret(view.dom, L"secret");
	Element read(view.dom, L"read");
	TStackRef<ITritonTextControl> password;
	TStackRef<ITritonTextControl> readonlyField;
	TStackRef<CSink> sensitive;
	TStackRef<CSink> allowed;
	sensitive.Attach(__new CSink);
	allowed.Attach(__new CSink);
	REQUIRE(S_OK == secret.html.QueryInterface(&password));
	REQUIRE(S_OK == read.html.QueryInterface(&readonlyField));
	secret.Add(kind, sensitive, opt);
	read.Add(kind, allowed, opt);
	UINT captured = parent->count;
	REQUIRE(S_OK == password->setSelectionRange(1, 2, NULL));
	REQUIRE(S_OK == readonlyField->setSelectionRange(0, 2, backward));
	Pump();
	REQUIRE(!sensitive->count && 1 == allowed->count && captured + 1 == parent->count);
	REQUIRE(!filtered->count && !bubble->count);
	wprintf(L"PASS field selection event read-only text observed, password changes invisible to direct and capture listeners\n");

	REQUIRE(S_OK == multi->setSelectionRange(2, 2, NULL));
	REQUIRE(S_OK == text.html->insertAdjacentHTML(CStackBSTR(L"beforeBegin"), CStackBSTR(L"<input id='added'>")));
	Pump();
	REQUIRE(4 == target->count);
	REQUIRE(S_OK == multi->setSelectionRange(3, 3, NULL));
	area.Remove(kind, target);
	area.Add(kind, target, opt);
	Pump();
	REQUIRE(4 == target->count);
	Element slot(view.dom, L"slot");
	REQUIRE(S_OK == multi->setSelectionRange(1, 1, NULL));
	REQUIRE(S_OK == slot.html->put_innerHTML(CStackBSTR(L"<textarea id='area'>replacement</textarea>")));
	Pump();
	REQUIRE(4 == target->count && 1 == once->count);
	wprintf(L"PASS field selection event survives live index changes, removal resets baseline, same-ID replacement drops pending work\n");

	// Feedback from one field must not starve the next changed field.
	REQUIRE(S_OK == readonlyField->setSelectionRange(1, 1, NULL));
	single->during = ChangeSelectionAgain;
	single->count = 0;
	REQUIRE(S_OK == input->setSelectionRange(0, 1, NULL));
	Pump();
	REQUIRE(8 == single->count && 2 == allowed->count);
	CheckReplacementRange(input, 1, 1);
	single->during = NULL;
	REQUIRE(S_OK == input->setSelectionRange(0, 0, NULL));
	Pump();
	REQUIRE(9 == single->count);
	view.CheckDenied(1);
	REQUIRE(S_OK == input->setSelectionRange(0, 1, NULL));
	view.Close();
	Pump();
	REQUIRE(9 == single->count);
	wprintf(L"PASS field selection event bounded feedback, nested pumps, recovery and teardown with scripting denied\n");
}

static void NativeDom (IClassFactory* factory, bool mixed)
{
	{
		View selection(factory);
		VerifyFieldSelectionEvents(selection, mixed);
	}
	{
		View replace(factory);
		VerifyReplaceSelection(replace, mixed);
	}
	if(!mixed)
	{
		View quota(factory);
		VerifyFragmentQuota(quota);
	}
	{
		View watched(factory);
		VerifyFragmentEvents(watched, mixed);
	}
	{
		View list(factory);
		VerifyClipFragmentList(list, mixed);
	}
	{
		View clipEvents(factory);
		VerifyClipEvents(clipEvents, mixed);
	}
	if(!mixed)
	{
		View clipScroll(factory);
		VerifyClipScrolling(clipScroll, TritonEventClippedBoundsChange);
	}
	if(!mixed)
	{
		View fragmentScroll(factory);
		VerifyClipScrolling(fragmentScroll, TritonEventClippedFragmentsChange);
	}
	{
		View clipped(factory);
		VerifyClippedAnchor(clipped, mixed);
	}
	if(!mixed)
	{
		View fragments(factory);
		VerifyClippedFragments(fragments);
	}
	{
		View nearest(factory);
		VerifyNearestScroll(nearest, mixed);
	}
	if(!mixed)
	{
		View edges(factory);
		VerifyBoundsEdges(edges);
	}
	{
		View bounds(factory);
		VerifyBoundsNotifications(bounds, mixed);
	}
	{
		View feedback(factory);
		VerifyFormFeedback(feedback, mixed);
	}
	{
		View resize(factory);
		VerifyResizeNotifications(resize, mixed);
	}
	{
		View details(factory);
		VerifyDetailsState(details, mixed);
	}
	{
		View scroll(factory);
		VerifyScrollNotifications(scroll, mixed);
	}
	{
		View commands(factory);
		VerifyFieldCommands(commands, mixed);
	}
	static const char markup[] = FORM
		"<div id='metadata' DATA-flag='' aria-label='row' data-@></div>"
		"<div id='tokens' class='a old b next c'></div><div id='peer' class='a next b old c'></div>"
		"<div id='motion' style='width:80px;height:24px;background:teal'></div>"
		"<div id='markup'></div><table><tbody id='rows'></tbody></table>"
		"<style id='css'>.wide{width:123px}</style><div id='line'><b>A</b>old<i>B</i></div>"
		"<select id='sizes'><option>A</option></select>"
		"<dialog id='shared'></dialog><script>var line=document.getElementById('line');"
		"document.getElementById('motion').addEventListener('pointermove',function(e){"
		"document.getElementById('text').value=e.isTrusted?'moved':'unexpected';});"
		"document.getElementById('motion').addEventListener('dblclick',function(e){"
		"document.getElementById('text').value=e.isTrusted?'opened':'unexpected';e.preventDefault();});"
		"var pageKeys=0;document.addEventListener('keydown',function(e){"
		"if(e.target===document.body&&e.isTrusted&&pageKeys++<2){"
		"document.getElementById('text').value=e.defaultPrevented?'native':'script';e.preventDefault();}});"
		"document.addEventListener('click',function(e){if(!e.isTrusted&&e.target===document.getElementById('motion')){"
		"document.getElementById('text').value='seen';e.preventDefault();}});"
		"var metadata=document.getElementById('metadata');"
		"metadata.addEventListener('click',function(){"
		"document.getElementById('text').value=metadata.getAttributeNames().join(',');"
		"metadata.setAttribute('data-after','1');});"
		"var tokens=document.getElementById('tokens'),peer=document.getElementById('peer');"
		"tokens.addEventListener('click',function(){var c=tokens.classList;"
		"peer.classList.replace('old','next');"
		"document.getElementById('text').value=c.length===4&&c.item(1)==='next'&&"
		"tokens.className===peer.className&&peer.className==='a next b c'?'ordered':'wrong';"
		"c.replace('next','done');});"
		"function tritonCommand(x){"
		"if(x==='batch'){var item=document.getElementById('batchRow');line.click();"
		"document.getElementById('text').value=item.className==='row ready confirmed'?'batched':'wrong';"
		"item.classList.remove('ready','confirmed');item.classList.add('done','seen');return;}"
		"if(x==='groups'){var group=document.querySelector('#sizes > optgroup');"
		"var member=document.querySelector('#sizes > optgroup > option');"
		"try{member.setAttribute('label','Script');}catch(err){}"
		"try{member.removeAttribute('label');}catch(err){}"
		"try{group.setAttribute('label','Script');}catch(err){}"
		"try{group.removeAttribute('disabled');}catch(err){}"
		"document.getElementById('text').value=member.getAttribute('label')==='Member'&&"
		"group.getAttribute('label')==='Native'&&"
		"group.hasAttribute('disabled')&&document.querySelectorAll('#sizes > optgroup > option').length===1?"
		"'grouped':'wrong';"
		"line.click();return;}"
		"if(x==='editFragment'){var staging=document.createDocumentFragment();"
		"staging.appendChild(line.cloneNode(true));var label=staging.querySelector('#line > b');"
		"label.id='caption';label.className='ready';label.innerHTML='<span>old</span>';"
		"var child=staging.querySelector('#caption.ready > span');child.textContent='staged';"
		"child.style.setProperty('width','81px','important');"
		"document.getElementById('text').value=child.style.getPropertyValue('width')==='81px'&&"
		"child.style.getPropertyPriority('width')==='important'?child.textContent:'wrong';"
		"line.click();return;}"
		"if(x==='fragment'){var f=document.createDocumentFragment(),copy=line.cloneNode(true);"
		"f.appendChild(copy);document.getElementById('text').value=f.getElementById('line')===copy&&"
		"!f.querySelector(':scope, :scope > div, #text')&&f.querySelectorAll('#line, div > b, i').length===3"
		"?'scoped':'unexpected';return;}"
		"if(x==='sizes'){var list=document.getElementById('sizes');"
		"try{list.setAttribute('size','9');}catch(err){}"
		"document.getElementById('text').value=list.getAttribute('size');line.click();return;}"
		"if(x==='custom'){var field=document.getElementById('text');"
		"field.value=field.matches(':invalid')&&typeof field.GetCustomValidity==='undefined'&&"
		"typeof field.SetCustomValidity==='undefined'&&typeof field.setCustomValidity==='undefined'&&"
		"typeof field.validationMessage==='undefined'?'invalid':'unexpected';line.click();return;}"
		"if(x==='snapshot'){var f=document.getElementById('form');"
		"document.getElementById('text').value=typeof f.GetFormDataSnapshot==='undefined'&&"
		"typeof f.getFormDataSnapshot==='undefined'?'script':'unexpected';return;}"
		"if(x==='rules'){var t=document.getElementById('text');"
		"try{t.setAttribute('maxlength','4');}catch(err){}"
		"t.value=t.hasAttribute('required')?t.getAttribute('maxlength'):'missing';line.click();return;}"
		"if(x==='listen'){line.addEventListener('click',function(e){document.getElementById('text').value="
		"e.isTrusted?'trusted':'synthetic';e.preventDefault();});return;}"
		"if(x==='style'){document.getElementById('text').value="
		"line.classList.contains('host')?line.style.getPropertyPriority('width'):'missing';"
		"line.classList.toggle('host',false);line.classList.add('script');"
		"line.style.setProperty('width','55px','');return;}"
		"if(x==='result'){var dialog=document.getElementById('shared');"
		"document.getElementById('text').value=dialog.returnValue;dialog.returnValue='script';return;}"
		"document.getElementById('text').value="
		"line===document.getElementById('line')?'same':'different';}</script>";
	View view(factory);
	view.Load(SLP(markup), mixed);
	if(!mixed)
	{
		view.CheckDenied(1);
	}
	TStackRef<ITritonAuthoredMarkup> authored;
	TStackRef<IPersistStreamInit> persist;
	CStackBSTR root;
	CStackBSTR source;
	CStackBSTR after;
	CStackBSTR saved;
	REQUIRE(S_OK == view.dom.QueryInterface(&authored));
	REQUIRE(S_OK == view.dom.QueryInterface(&persist));
	REQUIRE(S_OK == authored->CopyAuthoredMarkup(&root, &source));
	VerifyFragmentQueries(view, mixed);
	VerifyFragmentEdits(view, mixed);
	VerifyOptionGroups(view, mixed);
	VerifyAttributeNames(view, mixed);
	VerifyClassList(view, mixed);
	VerifyClassBatches(view, mixed);
	VerifyPageKeys(view, mixed);
	VerifyNativeMotion(view, mixed);
	VerifyPageInterop(view, mixed);
	VerifyTextNode(view);
	VerifyAttributes(view);
	VerifyStyle(view);
	VerifyStructure(view, mixed);
	VerifyFragment(view);
	VerifyMarkup(view);
	VerifySnapshotCallback(view, mixed);
	VerifyCustomValidity(view, mixed);
	VerifySelectSize(view, mixed);
	TStackRef<ITritonControlConstraints> constraints;
	REQUIRE(S_OK == view.text.QueryInterface(&constraints));
	{
		Element line(view.dom, L"line");
		TStackRef<CSink> sink;
		LONG length;
		sink.Attach(__new CSink);
		sink->during = SetLiveLimit;
		sink->context = static_cast<ITritonControlConstraints*>(constraints);
		line.Add(TritonEventClick, sink, TritonIncludeSynthetic);
		REQUIRE(S_OK == line.html->click() && 1 == sink->count);
		REQUIRE(S_OK == view.text->get_maxLength(&length) && 20 == length);
		REQUIRE(S_OK == constraints->put_required(VARIANT_TRUE));
		if(mixed)
		{
			Command(view, L"rules");
			view.CheckValue(L"20");
			REQUIRE(2 == sink->count);
			REQUIRE(S_OK == constraints->get_maxLength(&length) && 20 == length);
		}
		line.Remove(TritonEventClick, sink);
		wprintf(L"PASS live constraint edits from native callbacks and script authorization boundaries\n");
	}
	{
		Element node(view.dom, L"line");
		TStackRef<CSink> click;
		click.Attach(__new CSink);
		// VerifyStructure detached and reinserted the node. Bind on the current tree.
		if(mixed)
		{
			Command(view, L"listen");
		}
		node.Add(TritonEventClick, click, TritonIncludeSynthetic);
		REQUIRE((mixed ? S_FALSE : S_OK) == node.html->click());
		REQUIRE(1 == click->count && TritonOriginSynthetic == click->origin && !(click->state & TritonTrusted));
		if(mixed)
		{
			view.CheckValue(L"synthetic");
		}
		node.Remove(TritonEventClick, click);
		wprintf(L"PASS ordinary native click respects script admission and shared cancellation\n");
	}
	if(mixed)
	{
		Element shared(view.dom, L"shared");
		Element line(view.dom, L"line");
		TStackRef<ITritonHtmlDialogElement> dialog;
		CStackBSTR result;
		TStackRef<ITritonClassList> classes;
		TStackRef<IHTMLStyle> style;
		TStackRef<ITritonInlineStyle> declarations;
		CStackBSTR priority;
		CStackBSTR width(L"width");
		VARIANT_BOOL present;
		LONG pixels;
		REQUIRE(S_OK == line.html.QueryInterface(&classes));
		REQUIRE(S_OK == line.html->get_style(&style));
		REQUIRE(S_OK == style.QueryInterface(&declarations));
		REQUIRE(S_OK == classes->Add(CStackBSTR(L"host")));
		REQUIRE(S_OK == declarations->setProperty(width, CStackBSTR(L"66px"), CStackBSTR(L"important")));
		Command(view, L"style");
		view.CheckValue(L"important");
		REQUIRE(S_OK == classes->Contains(CStackBSTR(L"host"), &present) && !present);
		REQUIRE(S_OK == classes->Contains(CStackBSTR(L"script"), &present) && present);
		REQUIRE(S_OK == declarations->getPropertyPriority(width, &priority) && priority && !priority.Length());
		REQUIRE(S_OK == line.html->get_offsetWidth(&pixels) && 55 == pixels);
		wprintf(L"PASS DOM shared class tokens and inline priority across native and script edits\n");
		REQUIRE(S_OK == shared.html.QueryInterface(&dialog));
		REQUIRE(S_OK == dialog->put_returnValue(CStackBSTR(L"host")));
		Command(view, L"result");
		view.CheckValue(L"host");
		REQUIRE(S_OK == dialog->get_returnValue(&result) && !lstrcmpW(result, L"script"));
		REQUIRE(S_OK == view.session->RevokeScript());
		Element sizes(view.dom, L"sizes");
		TStackRef<IHTMLSelectElement> select;
		REQUIRE(S_OK == sizes.html.QueryInterface(&select));
		REQUIRE(S_OK == select->put_size(0));
		TStackRef<ITritonCustomValidity> custom;
		REQUIRE(S_OK == view.text.QueryInterface(&custom));
		REQUIRE(S_OK == custom->SetCustomValidity(CStackBSTR(L"After revocation")));
		REQUIRE(S_OK == custom->SetCustomValidity(NULL));
		Element form(view.dom, L"form");
		TStackRef<ITritonFormDataSource> data;
		TStackRef<ITritonFormDataSnapshot> entries;
		REQUIRE(S_OK == form.html.QueryInterface(&data));
		REQUIRE(S_OK == data->GetFormDataSnapshot(NULL, &entries));
		REQUIRE(S_OK == constraints->put_maxLength(-1));
		REQUIRE(S_OK == line.html->click());
		view.CheckValue(L"host");
		REQUIRE(S_OK == dialog->ShowModal());
		REQUIRE(S_OK == dialog->Close(NULL));
		REQUIRE(S_OK == line.html->put_className(CStackBSTR(L"wide")));
		REQUIRE(S_OK == line.html->put_innerHTML(CStackBSTR(L"<b>still live</b>")));
		wprintf(L"PASS DOM shared script and native dialog result, presentation and edits after script retirement\n");
	}
	REQUIRE(S_OK == authored->CopyAuthoredMarkup(&after, &saved));
	REQUIRE(!lstrcmpW(root, after) && !lstrcmpW(source, saved));
	REQUIRE(S_FALSE == persist->IsDirty());
	if(!mixed)
	{
		view.CheckDenied(1);
		VerifyNativeBoundaries(factory);
		VerifyGroupAccessibility(view);
	}
	wprintf(L"PASS DOM authored root, source and clean state\n");
}
