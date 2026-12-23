// Queries walk the same links as parentNode, including provisional edits.
// Single-result queries and live collection lengths never materialize peers.
static GumboNode* QueryNext (GumboNode* root, GumboNode* node, bool descend)
{
	const GumboVector* children = ScriptChildren(node);
	if(descend && children && children->length)
	{
		return static_cast<GumboNode*>(children->data[0]);
	}
	while(node != root)
	{
		children = ScriptChildren(node->parent);
		UINT next = node->index_within_parent + 1;
		if(next < children->length)
		{
			return static_cast<GumboNode*>(children->data[next]);
		}
		node = node->parent;
	}
	return NULL;
}

static bool ClassSpace (CHAR c)
{
	return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static bool HasClasses (PCSTR classes, PCSTR query)
{
	bool any = false;
	while(*query)
	{
		if(ClassSpace(*query))
		{
			++query;
			continue;
		}
		PCSTR start = query;
		while(*query && !ClassSpace(*query))
		{
			++query;
		}
		bool found = false;
		PCSTR p = classes;
		while(*p && !found)
		{
			if(ClassSpace(*p))
			{
				++p;
				continue;
			}
			PCSTR token = p;
			while(*p && !ClassSpace(*p))
			{
				++p;
			}
			found = p - token == query - start && !memcmp(token, start, p - token);
		}
		if(!found)
		{
			return false;
		}
		any = true;
	}
	return any;
}

static bool CollectionMatch (GumboNode* node, int mode, PCSTR text)
{
	if(mode == BindNodes)
	{
		return true;
	}
	if(node->type != GUMBO_NODE_ELEMENT && node->type != GUMBO_NODE_TEMPLATE)
	{
		return false;
	}
	const GumboElement& element = node->v.element;
	if(mode == BindChildren)
	{
		return true;
	}
	if(mode == BindTags)
	{
		if(!strcmp(text, "*"))
		{
			return true;
		}
		if(element.tag == GUMBO_TAG_UNKNOWN)
		{
			GumboStringPiece name = element.original_tag;
			gumbo_tag_from_original_text(&name);
			return static_cast<UINT>(TStrLenChecked(text)) == name.length && !_strnicmp(name.data, text, name.length);
		}
		return !lstrcmpiA(gumbo_normalized_tagname(element.tag), text);
	}
	const GumboAttribute* attr = gumbo_get_attribute(&element.attributes, mode == BindLookup ? "id" : "class");
	return attr && *text && (mode == BindLookup ? !strcmp(attr->value, text) : HasClasses(attr->value, text));
}

JsRef CTritonScript::Query (int mode, CTritonDomArena* arena, GumboNode* root, JsRef* args, UINT count)
{
	int index = 0;
	if(BindContains == mode)
	{
		if(count != 4 || !Engine(JsNumberToInt(args[3], &index)))
		{
			return m.undefined;
		}
		Wrapper* other = Slot(index);
		GumboNode* child = !index ? document->GetTextContent()->DomTree()->document :
			other && other->pin ? other->pin->Node() : NULL;
		while(child && child != root)
		{
			child = child->parent;
		}
		return Number(child != NULL);
	}
	PCWSTR source;
	size_t units;
	if(count != 5 || !Engine(JsNumberToInt(args[4], &index)) || !Engine(JsStringToPointer(args[3], &source, &units)))
	{
		return m.undefined;
	}
	CHAR query[4097];
	int length = units && units <= 4096 ? WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, source, units, query, 4096, NULL, NULL) : 0;
	query[length] = 0;
	bool selector = mode >= BindFirst && mode <= BindClosest;
	if((units && !length) || memchr(query, 0, length))
	{
		return selector ? Number(-1) : index < 0 ? Number(0) : m.undefined;
	}
	if(mode == BindNodes)
	{
		const GumboVector* children = ScriptChildren(root);
		UINT size = children ? children->length : 0;
		if(index < 0)
		{
			return Number(size);
		}
		return static_cast<UINT>(index) < size ? WrapNode(arena, static_cast<GumboNode*>(children->data[index])) : m.undefined;
	}
	bool self = mode == BindMatches || mode == BindClosest;
	CTritonTextContent* content = document->GetTextContent();
	TritonCssPointerTargets targets = content->ResolvePointerTargets(document->m_pointerState);
	CTritonCssSheet sheet(false, CssScreen, -1, -1, &targets);
	TritonCssFormStates states;
	if(selector)
	{
		if(!Native(sheet.CompileQuery(query, query + length)))
		{
			return Number(-1);
		}
		if(!arena->Detached() && strchr(query, ':'))
		{
			sheet.SetDisclosureStates(&document->m_disclosureView);
			sheet.SetDialogView(&document->m_dialogView);
			if(content->Forms() && Native(content->CollectFormStates(NULL, states)))
			{
				sheet.SetFormStates(&states);
			}
		}
	}
	GumboNode* scope = root == content->DomTree()->document ? content->DomTree()->root : root;
	GumboNode* node = self ? root : QueryNext(root, root, true);
	UINT budget = 65536;
	UINT found = 0;
	WCHAR keys[ScriptPolicy::Wrappers * 2];
	while(node && Authorized())
	{
		bool match = selector ? sheet.QueryMatches(node, scope, budget) : CollectionMatch(node, mode, query);
		if(!budget)
		{
			return Number(-1);
		}
		if(mode == BindMatches)
		{
			return Number(match);
		}
		if(match)
		{
			if(mode == BindAll)
			{
				// Encode private generation-checked tickets, never native addresses.
				// No JS property writes while native pointers are borrowed.
				int id;
				JsRef key = WrapNode(arena, node);
				if(!Authorized() || found >= limits.wrappers || !Engine(JsNumberToInt(key, &id)))
				{
					return m.undefined;
				}
				keys[2 * found] = LOWORD(id);
				keys[2 * found + 1] = HIWORD(id);
			}
			else if(index >= 0 && found == static_cast<UINT>(index))
			{
				return WrapNode(arena, node);
			}
			++found;
		}
		node = mode == BindClosest ? node->parent : QueryNext(root, node, mode != BindChildren && mode != BindNodes);
	}
	if(mode == BindAll && Authorized())
	{
		JsRef result = m.undefined;
		Engine(JsPointerToString(keys, found * 2, &result));
		return result;
	}
	return index < 0 ? Number(found) : m.undefined;
}

JsRef CTritonScript::Attribute (CTritonDomBinding* pin, JsRef* args, UINT count)
{
	CStackBSTR name;
	CStackBSTR value;
	if(pin && count == 5 && args[3] == m.undefined)
	{
		int index;
		const GumboVector& attributes = pin->Node()->v.element.attributes;
		if(Engine(JsNumberToInt(args[4], &index)) && static_cast<UINT>(index) < attributes.length)
		{
			PCSTR key = static_cast<GumboAttribute*>(attributes.data[index])->name;
			if(Native(TritonUtf8ToBstr(key, TStrLenChecked(key), &name)))
				return String(name);
		}
		return m.undefined;
	}
	if(!pin || count < 4 || !CopyString(args[3], name))
	{
		return m.undefined;
	}
	if(count > 4)
	{
		if(count == 6 && !CopyString(args[5], value))
		{
			return m.undefined;
		}
		TritonNodeGuard guard = {this, PermitNode};
		LONGLONG start = ClockTicks();
		nodeOwner->guard = &guard;
		HRESULT hr = m.batch.Attribute(pin, name, value, false);
		nodeOwner->guard = NULL;
		RecordWork(start);
		return Native(hr) ? Number(1) : m.undefined;
	}
	GumboNode* node = pin->Node();
	CHAR key[4096];
	UINT units = name.Length();
	int length = units && units <= 1023 ? WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name, units, key, ARRAYSIZE(key) - 1, NULL, NULL) : 0;
	if(!length || memchr(key, 0, length))
	{
		return m.undefined;
	}
	key[length] = 0;
	const GumboAttribute* attr = gumbo_get_attribute(&node->v.element.attributes, key);
	PCSTR text = attr ? attr->value : NULL;
	if(!pin->Arena()->Detached() && !strcmp(key, "open"))
	{
		if(IsTritonDialog(node))
		{
			text = document->EffectiveDialogOpen(node);
		}
		else if(IsTritonDetails(node))
		{
			text = document->EffectiveDisclosureOpen(node);
		}
	}
	if(text)
	{
		UINT bytes = TStrLenChecked(text);
		if(bytes > limits.strings * 3)
		{
			Latch(TritonScriptQuota);
		}
		else if(Native(TritonUtf8ToBstr(text, bytes, &value)))
		{
			return String(value);
		}
	}
	return m.undefined;
}
