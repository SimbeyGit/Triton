// Both stylesheet and script callers consume the same declaration grammar.
// Keep source spans so a property edit can leave unrelated declarations alone.
struct InlineDeclaration
{
	CHAR name[64];
	PCSTR value;
	PCSTR end;
	bool important;
};

static bool NextDeclaration (PCSTR& p, PCSTR end, InlineDeclaration& item)
{
	SkipSpace(p, end);
	PCSTR start = p;
	PCSTR next = FindDelimiter(p, end, ";");
	PCSTR colon = FindDelimiter(p, next, ":");
	p = next < end ? next + 1 : end;
	if(colon == next || !ReadName(start, colon, item.name, ARRAYSIZE(item.name)))
	{
		return false;
	}
	SkipSpace(start, colon);
	if(start != colon)
	{
		return false;
	}
	item.value = colon + 1;
	item.end = FindDelimiter(item.value, next, "!");
	item.important = item.end != next;
	return !item.important || IsWord(item.end + 1, next, "important");
}

// A change in a winning inline pixel length cannot change the cascade if
// the selector inputs, priority, other declarations and inheritance agree.
bool CTritonCssSheet::LocalSize (PCSTR before, PCSTR after, UINT length, BYTE dependencies,
	const TritonComputedStyle& style, bool& width, TritonCssLength& size)
{
	if(dependencies & TritonStyleAttribute)
		return false;
	PCSTR p = before;
	PCSTR q = after;
	UINT seen = 0;
	bool changed = false;
	while(p < before + length)
	{
		PCSTR start = p;
		PCSTR next = q;
		InlineDeclaration a;
		InlineDeclaration b;
		if(!NextDeclaration(p, before + length, a) || !NextDeclaration(q, after + length, b) ||
			p - start != q - next || strcmp(a.name, b.name) || a.important != b.important)
			return false;
		UINT axis = Same(a.name, "width") ? TritonParentWidth : Same(a.name, "height") ? TritonParentHeight : 0;
		if(seen & axis)
			return false;
		seen |= axis;
		if(!memcmp(start, next, p - start))
			continue;
		if(changed || !axis || !(style.inlineSizes & axis) || (dependencies & axis))
			return false;
		width = TritonParentWidth == axis;
		const TritonCssLength& current = width ? style.width : style.height;
		TritonCssLength previous = {};
		if(CssPixels != current.unit || !ReadLengthToken(a.value, a.end, previous) ||
			CssPixels != previous.unit || previous.value != current.value ||
			!ReadLengthToken(b.value, b.end, size) || CssPixels != size.unit || size.value < 0.0f)
			return false;
		changed = true;
	}
	return changed;
}

HRESULT CTritonCssSheet::ParseDeclarations (PCSTR p, PCSTR end, TArray<Declaration>& declarations)
{
	HRESULT hr = S_OK;
	while(p < end)
	{
		InlineDeclaration item;
		if(NextDeclaration(p, end, item))
		{
			Check(ParseItem(item.name, item.value, item.end, item.important, declarations));
			CheckIf(declarations.Length() > 16384, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		}
	}

Cleanup:
	return hr;
}

// Never pass a caller-supplied resource function, escape, comment or new
// rule into the cascade. Accept only the explicitly supported local functions.
static bool LocalStyleText (PCSTR p)
{
	for(PCSTR ch = p; *ch; ++ch)
	{
		if(*ch == '\\' || *ch == '@' || *ch == '{' || *ch == '}' || (*ch == '/' && ch[1] == '*'))
		{
			return false;
		}
		if(*ch == '(')
		{
			PCSTR name = ch;
			while(name > p && IsSpace(name[-1]))
			{
				--name;
			}
			PCSTR end = name;
			while(name > p && IsNameByte(name[-1]))
			{
				--name;
			}
			if(!IsWord(name, end, "var") && !IsWord(name, end, "calc") && !IsWord(name, end, "min") &&
				!IsWord(name, end, "max") && !IsWord(name, end, "clamp") &&
				!IsWord(name, end, "repeat") && !IsWord(name, end, "minmax") &&
				!IsWord(name, end, "rgb") && !IsWord(name, end, "rgba") &&
				!IsWord(name, end, "translate") && !IsWord(name, end, "translateX") &&
				!IsWord(name, end, "translateY") && !IsWord(name, end, "scale") && !IsWord(name, end, "rotate"))
			{
				return false;
			}
		}
	}
	return true;
}

static HRESULT WriteInline (CMemoryStream& output, PCSTR name, PCSTR value, PCSTR end, bool important)
{
	HRESULT hr;
	ULONG written;
	if(output.DataRemaining())
	{
		Check(output.Write(SLP(" "), &written));
	}
	Check(output.Write(name, TStrLenChecked(name), &written));
	Check(output.Write(SLP(": "), &written));
	Check(output.Write(value, end - value, &written));
	if(important)
	{
		Check(output.Write(SLP(" !important"), &written));
	}
	Check(output.Write(SLP(";"), &written));

Cleanup:
	return hr;
}

HRESULT CTritonCssSheet::Inline (TritonInlineOperation op, PCSTR source, PCSTR property, PCSTR input,
	bool important, UINT& index, CMemoryStream& output)
{
	HRESULT hr = S_OK;
	TArray<Declaration> parsed;
	bool rewrite = op >= InlineWrite;
	PCSTR p = op == InlineReplace ? input : source;
	PCSTR end = p + TStrLenChecked(p);
	PCSTR result = NULL;
	PCSTR last = NULL;
	bool priority = false;
	ULONG written;
	UINT count = 0;
	CheckIf(end - p > 32768, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	CheckIf(rewrite && !LocalStyleText(input), E_ACCESSDENIED);
	if(op == InlineWrite || op == InlineRemove)
	{
		CheckIf(!*property, E_INVALIDARG);
		for(PCSTR ch = property; *ch; ++ch)
		{
			CheckIf(!IsNameByte(*ch), E_ACCESSDENIED);
		}
	}
	while(p < end)
	{
		PCSTR first = p;
		InlineDeclaration item;
		if(!NextDeclaration(p, end, item))
		{
			continue;
		}
		CheckIf(++count > 256, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		SkipSpace(item.value, item.end);
		while(item.end > item.value && IsSpace(item.end[-1]))
		{
			--item.end;
		}
		if(op == InlineReplace)
		{
			parsed.Clear();
			Check(ParseItem(item.name, item.value, item.end, item.important, parsed));
			if(parsed.Length())
			{
				Check(WriteInline(output, item.name, item.value, item.end, item.important));
			}
		}
		else if(op == InlineItem && index == count - 1)
		{
			Check(output.Write(item.name, TStrLenChecked(item.name), &written));
			break;
		}
		else if(!strncmp(item.name, "--", 2) ? !strcmp(item.name, property) : Same(item.name, property))
		{
			if(!priority || item.important)
			{
				result = item.value;
				last = item.end;
				priority = item.important;
			}
		}
		else if(rewrite)
		{
			// Preserve original spelling, including quoted values and escapes.
			Check(output.Write(first, p - first, &written));
			if(p[-1] != ';')
			{
				Check(output.Write(SLP(";"), &written));
			}
		}
	}
	if(op == InlineWrite)
	{
		PCSTR stop = input + TStrLenChecked(input);
		CheckIf(FindDelimiter(input, stop, ";!") != stop, E_ACCESSDENIED);
		Check(ParseItem(property, input, stop, important, parsed));
		CheckIfIgnore(!parsed.Length(), S_FALSE);
		CheckIf(!result && count == 256, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		Check(WriteInline(output, property, input, stop, important));
	}
	else if(op == InlineCount)
	{
		index = count;
	}
	else if(op == InlinePriority && priority)
	{
		Check(output.Write(SLP("important"), &written));
	}
	else if(op == InlineRead && result && last > result)
	{
		Check(output.Write(result, last - result, &written));
	}
	hr = S_OK;

Cleanup:
	return hr;
}
