static bool GridInteger (PCSTR& p, PCSTR end, UINT& value)
{
	SkipSpace(p, end);
	value = 0;
	while(p < end && IsDigit(*p))
	{
		value = value * 10 + *p++ - '0';
		if(value > 64)
			return false;
	}
	SkipSpace(p, end);
	return value != 0;
}

bool CTritonCssSheet::GridLength (PCSTR p, PCSTR end, TritonCssLength& length)
{
	if(!ReadSize(p, end, length) || length.value < 0.0f)
		return false;
	if(CssNumber == length.unit)
	{
		if(length.value)
			return false;
		length.unit = CssPixels;
	}
	return true;
}

bool CTritonCssSheet::ReadGrid (PCSTR p, PCSTR end, Declaration& declaration)
{
	while(end > p && IsSpace(end[-1]))
		--end;
	if(CssGridColumn == declaration.property)
	{
		UINT start = 0;
		UINT span = 1;
		if(IsWord(p, end, "auto"))
			return true;
		if(IsDigit(*p))
		{
			if(!GridInteger(p, end, start))
				return false;
			if(p == end)
			{
				declaration.value.number = start;
				return true;
			}
			if('/' != *p++)
				return false;
			SkipSpace(p, end);
		}
		if(end - p >= 5 && IsWord(p, p + 4, "span") && IsSpace(p[4]))
		{
			p += 4;
			if(!GridInteger(p, end, span))
				return false;
		}
		else if(start && IsWord(p, end, "-1"))
		{
			span = 64;
			p = end;
		}
		else
		{
			UINT line;
			if(!start || !GridInteger(p, end, line) || line <= start)
				return false;
			span = line - start;
		}
		declaration.value.number = start;
		declaration.value.count = span;
		return p == end;
	}
	if(IsWord(p, end, "none"))
		return true;
	PCSTR source = p;
	TritonGridTrack tracks[64] = {};
	UINT count = 0;
	UINT automatic = 0;
	PCSTR outer = NULL;
	PCSTR resume = NULL;
	UINT repeat = 1;
	UINT first = 0;
	while(p < end)
	{
		if(count == ARRAYSIZE(tracks))
			return false;
		PCSTR stop = FindDelimiter(p, end, " \t\n\r\f");
		PCSTR open = FindDelimiter(p, stop, "(");
		bool function = open < stop && (IsWord(p, open, "repeat") || IsWord(p, open, "minmax"));
		if(function)
		{
			if(stop[-1] != ')')
				return false;
			PCSTR comma = FindDelimiter(open + 1, stop - 1, ",");
			if(comma == stop - 1)
				return false;
			if(IsWord(p, open, "repeat"))
			{
				if(outer)
					return false;
				PCSTR n = open + 1;
				if(IsWord(n, comma, "auto-fit") || IsWord(n, comma, "auto-fill"))
				{
					if(count || stop != end || CssGridRows == declaration.property)
						return false;
					automatic = IsWord(n, comma, "auto-fit") ? 1 : 2;
				}
				else if(!GridInteger(n, comma, repeat) || n != comma)
					return false;
				outer = end;
				resume = stop;
				end = stop - 1;
				p = comma + 1;
				SkipSpace(p, end);
				if(p == end)
					return false;
				first = count;
				continue;
			}
			if(!GridLength(open + 1, comma, tracks[count].minimum))
				return false;
			p = comma + 1;
		}
		PCSTR last = function ? stop - 1 : stop;
		SkipSpace(p, last);
		PCSTR number = p;
		FLOAT weight;
		if(ReadNumber(number, last, weight) && IsWord(number, last, "fr"))
		{
			if(weight <= 0.0f)
				return false;
			tracks[count].fraction = weight;
		}
		else if(!GridLength(p, last, tracks[count].size))
			return false;
		++count;
		p = stop;
		SkipSpace(p, end);
		if(p == end && outer)
		{
			UINT group = count - first;
			if(first + repeat * group > ARRAYSIZE(tracks))
				return false;
			while(--repeat)
			{
				CopyMemory(tracks + count, tracks + first, sizeof(TritonGridTrack) * group);
				count += group;
			}
			repeat = 1;
			end = outer;
			p = resume;
			outer = NULL;
			SkipSpace(p, end);
		}
	}
	if(!count || (automatic && (count != 1 || (CssAuto == tracks[0].minimum.unit && CssAuto == tracks[0].size.unit))))
		return false;
	TritonGridTemplate* spec = static_cast<TritonGridTemplate*>(m_storage.Allocate(sizeof(TritonGridTemplate) +
		(count - 1) * sizeof(TritonGridTrack)));
	if(!spec)
		return false;
	spec->count = count;
	spec->automatic = automatic;
	spec->text = m_storage.Copy(source, end);
	if(!spec->text)
		return false;
	CopyMemory(spec->tracks, tracks, sizeof(TritonGridTrack) * count);
	declaration.value.extra = spec;
	return true;
}
