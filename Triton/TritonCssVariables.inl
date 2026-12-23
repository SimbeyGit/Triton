static PCSTR NextVariable (PCSTR p, PCSTR end)
{
	PCSTR first = p;
	while(p < end)
	{
		if('"' == *p || '\'' == *p)
		{
			CHAR quote = *p++;
			while(p < end && quote != *p)
			{
				if('\\' == *p && p + 1 < end)
					++p;
				++p;
			}
			if(p != end)
				++p;
		}
		else if(!SkipComment(p, end))
		{
			if(end - p >= 4 && '(' == p[3] && (p == first || !IsNameByte(p[-1])) &&
				'v' == (*p | 32) && 'a' == (p[1] | 32) && 'r' == (p[2] | 32))
				return p;
			++p;
		}
	}
	return end;
}

HRESULT CTritonCssSheet::ParseItem (PCSTR name, PCSTR p, PCSTR end, bool important, TArray<Declaration>& declarations)
{
	HRESULT hr;
	bool custom = '-' == name[0] && '-' == name[1];
	if(custom || NextVariable(p, end) < end)
	{
		Declaration declaration = {CssPropertyCount, important};
		CheckIfIgnore(custom && !name[2], S_FALSE);
		SkipSpace(p, end);
		while(p < end && IsSpace(end[-1]))
			--end;
		CheckIfIgnore(end - p > 32768, S_FALSE);
		TritonCssVariable* entry = static_cast<TritonCssVariable*>(m_storage.Allocate(sizeof(TritonCssVariable)));
		Check(m_storage.status);
		entry->name = m_storage.Copy(name, name + TStrLenChecked(name));
		entry->text = m_storage.Copy(p, end);
		entry->previous = NULL;
		Check(m_storage.status);
		declaration.value.extra = entry;
		Check(declarations.Append(declaration));
	}
	else
	{
		Check(ParseValue(name, p, end, important, declarations));
	}

Cleanup:
	return hr;
}

struct CssBinding
{
	const TritonCssVariable* declaration;
	ULONGLONG rank;
	PCSTR computed;
	UINT visiting;
	bool done;
	bool cyclic;
};

struct CssExpansion
{
	CTritonCssStorage& storage;
	const TritonCssVariable* inherited;
	TArray<CssBinding>& locals;
	UINT& work;

	CssExpansion (CTritonCssStorage& store, const TritonCssVariable* parent, TArray<CssBinding>& bindings, UINT& budget) :
		storage(store), inherited(parent), locals(bindings), work(budget)
	{
	}

private:
	CssExpansion& operator= (const CssExpansion&);

public:

	PCSTR Parent (PCSTR key)
	{
		for(const TritonCssVariable* v = inherited; v; v = v->previous)
		{
			if(++work > 8000000)
				return NULL;
			if(!strcmp(key, v->name))
				return v->text;
		}
		return NULL;
	}

	PCSTR Compute (CssBinding& binding, UINT depth)
	{
		if(binding.visiting)
		{
			for(sysint i = 0; i < locals.Length(); ++i)
			{
				if(locals[i].visiting >= binding.visiting)
					locals[i].cyclic = true;
			}
			return NULL;
		}
		if(!binding.done)
		{
			binding.visiting = depth + 1;
			PCSTR raw = binding.declaration->text;
			if(Same(raw, "inherit") || Same(raw, "unset"))
				binding.computed = Parent(binding.declaration->name);
			else if(!Same(raw, "initial"))
				binding.computed = Expand(raw, raw + TStrLenChecked(raw), depth);
			binding.done = true;
			binding.visiting = 0;
			if(binding.cyclic)
				binding.computed = NULL;
		}
		return binding.computed;
	}

	PCSTR Lookup (PCSTR key, UINT depth)
	{
		for(sysint i = 0; i < locals.Length(); ++i)
		{
			if(++work > 8000000)
				return NULL;
			if(!strcmp(locals[i].declaration->name, key))
				return Compute(locals[i], depth);
		}
		return Parent(key);
	}

	bool Write (CMemoryStream& output, PCSTR p, UINT size)
	{
		ULONG written;
		if(size + output.DataRemaining() > 32768)
			return false;
		if(size)
			storage.status = output.Write(p, size, &written);
		return SUCCEEDED(storage.status);
	}

	PCSTR Expand (PCSTR p, PCSTR end, UINT depth)
	{
		if(depth > 24 || FAILED(storage.status) || (work += static_cast<UINT>(end - p)) > 8000000)
			return NULL;
		PCSTR start = NextVariable(p, end);
		if(start == end)
			return !*end ? p : storage.Copy(p, end);
		CMemoryStream output;
		while(start < end)
		{
			PCSTR key = start + 4;
			PCSTR close = FindDelimiter(key, end, ")");
			PCSTR comma = FindDelimiter(key, close, ",");
			CHAR name[64];
			SkipSpace(key, comma);
			if(close == end || comma - key < 3 || key[0] != '-' || key[1] != '-' ||
				!ReadName(key, comma, name, ARRAYSIZE(name)))
				return NULL;
			SkipSpace(key, comma);
			if(key != comma || !Write(output, p, static_cast<UINT>(start - p)))
				return NULL;
			PCSTR value = Lookup(name, depth + 1);
			if(comma < close)
			{
				PCSTR fallback = comma + 1;
				SkipSpace(fallback, close);
				// An unused fallback can still form a dependency cycle.
				PCSTR alternate = Expand(fallback, close, depth + 1);
				if(!value)
					value = alternate;
			}
			if(!value || FAILED(storage.status) || !Write(output, value, TStrLenChecked(value)))
				return NULL;
			p = close + 1;
			// Substitution does not fuse tokens such as var(--number)px.
			if(p < end && IsNameByte(*p) && !Write(output, SLP(" ")))
				return NULL;
			start = NextVariable(p, end);
		}
		if(!Write(output, p, static_cast<UINT>(end - p)))
			return NULL;
		if(!output.DataRemaining())
			return "";
		PCSTR result = output.TGetReadPtr<CHAR>();
		return storage.Copy(result, result + output.DataRemaining());
	}
};

HRESULT CTritonCssSheet::ResolveVariables (TritonComputedStyle& style, TArray<Pending>& pending, Winner* winners)
{
	HRESULT hr = S_OK;
	TArray<CssBinding> variables;
	CssExpansion expansion(m_storage, style.variables, variables, m_cRuleChecks);
	for(sysint i = 0; i < pending.Length(); ++i)
	{
		const Pending& entry = pending[i];
		if(strncmp(entry.item->name, "--", 2))
			continue;
		sysint j = 0;
		while(j < variables.Length() && strcmp(variables[j].declaration->name, entry.item->name))
			++j;
		m_cRuleChecks += static_cast<UINT>(j);
		CheckIf(m_cRuleChecks > 8000000, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		CssBinding binding = {entry.item, entry.rank};
		if(j == variables.Length())
		{
			CheckIf(j >= 256, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
			Check(variables.Append(binding));
		}
		else if(entry.rank >= variables[j].rank)
			variables[j] = binding;
	}
	for(sysint i = 0; i < variables.Length(); ++i)
	{
		TritonCssVariable* node = static_cast<TritonCssVariable*>(m_storage.Allocate(sizeof(TritonCssVariable)));
		Check(m_storage.status);
		node->name = variables[i].declaration->name;
		node->text = expansion.Compute(variables[i], 0);
		node->previous = style.variables;
		style.variables = node;
		Check(m_storage.status);
	}
	for(sysint i = 0; i < pending.Length(); ++i)
	{
		const Pending& entry = pending[i];
		if(!strncmp(entry.item->name, "--", 2))
			continue;
		PCSTR raw = entry.item->text;
		PCSTR text = expansion.Expand(raw, raw + TStrLenChecked(raw), 0);
		TArray<Declaration> resolved;
		Check(m_storage.status);
		CheckIf(m_cRuleChecks > 8000000, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		// Substitution can never synthesize an executable or resource value.
		if(text && LocalStyleText(text))
		{
			Check(ParseValue(entry.item->name, text, text + TStrLenChecked(text), false, resolved));
		}
		if(!resolved.Length())
		{
			static const CHAR unset[] = "unset";
			Check(ParseValue(entry.item->name, unset, unset + StaticLength(unset), false, resolved));
		}
		for(sysint j = 0; j < resolved.Length(); ++j)
		{
			Winner& winner = winners[resolved[j].property];
			if(entry.rank >= winner.rank)
			{
				winner.rank = entry.rank;
				winner.value = resolved[j].value;
			}
		}
	}
	CheckIf(m_cRuleChecks > 8000000, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	hr = S_OK;

Cleanup:
	return hr;
}
