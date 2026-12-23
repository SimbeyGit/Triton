#pragma once

#include "TritonScriptOperations.h"
#include "TritonScriptResources.h"

// The same walk sizes and fills the one charged BSTR. The compiled bootstrap
// used LF and no indentation. Only leading layout tabs and the CR of CRLF
// are omitted. Interior whitespace and UTF-8 sequences stay intact.
static bool ReadTritonBootstrap (HMODULE module, PWSTR buffer, UINT capacity, UINT& units)
{
	static const WORD parts[] =
	{
		IDR_JS_FACTORY, IDR_JS_PRIMITIVES, IDR_JS_NODE, IDR_JS_QUERY,
		IDR_JS_STYLE, IDR_JS_DATA, IDR_JS_HTML, IDR_JS_EVENTS
	};
	static const WCHAR operations[] =
		L"var op={" TRITON_SCRIPT_OPERATIONS(TRITON_SCRIPT_KEY) L"};\n";
	const UINT prelude = ARRAYSIZE(operations) - 1;
	DWORD remaining = 64 * 1024;
	units = 0;
	if(!module || capacity < prelude)
	{
		return false;
	}
	for(UINT i = 0; i < ARRAYSIZE(parts); ++i)
	{
		HRSRC resource = FindResourceW(module, MAKEINTRESOURCEW(parts[i]), RT_RCDATA);
		DWORD size = resource ? SizeofResource(module, resource) : 0;
		if(!size || size > remaining)
		{
			return false;
		}
		remaining -= size;
		HGLOBAL handle = LoadResource(module, resource);
		PCSTR next = handle ? static_cast<PCSTR>(LockResource(handle)) : NULL;
		if(!next || memchr(next, 0, size))
		{
			return false;
		}
		PCSTR end = next + size;
		bool content = false;
		while(next < end)
		{
			while(next < end && *next == '\t')
			{
				++next;
			}
			PCSTR lf = static_cast<PCSTR>(memchr(next, '\n', end - next));
			PCSTR last = lf ? lf : end;
			if(lf && last > next && last[-1] == '\r')
			{
				--last;
			}
			if(last > next)
			{
				if(units == capacity || memchr(next, '\r', last - next))
				{
					return false;
				}
				int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, next, static_cast<int>(last - next),
					buffer ? buffer + units : NULL, buffer ? static_cast<int>(capacity - units) : 0);
				if(count <= 0 || static_cast<UINT>(count) > capacity - units)
				{
					return false;
				}
				units += count;
				content = true;
			}
			if(units == capacity)
			{
				return false;
			}
			if(buffer)
			{
				buffer[units] = L'\n';
			}
			++units;
			next = lf ? lf + 1 : end;
		}
		if(!content)
		{
			return false;
		}
		if(parts[i] == IDR_JS_FACTORY)
		{
			if(prelude > capacity - units)
			{
				return false;
			}
			if(buffer)
			{
				CopyMemory(buffer + units, operations, prelude * sizeof(WCHAR));
			}
			units += prelude;
		}
	}
	return true;
}

#undef TRITON_SCRIPT_KEY
#undef TRITON_SCRIPT_WIDE
#undef TRITON_SCRIPT_OPERATIONS
