#include <windows.h>
#include <shlwapi.h>
#include <math.h>
#include "Library\Core\CoreDefs.h"
#include "Library\Core\StringCore.h"
#include "Gumbo/gumbo.h"
#include "TritonCss.h"
#include "TritonResources.h"
#include "TritonInput.h"

static const ULONGLONG InlineRank = 0x4000000000000000ULL;

static bool IsSpace (CHAR ch)
{
	return ' ' == ch || '\t' == ch || '\r' == ch || '\n' == ch || '\f' == ch;
}

static bool IsDigit (CHAR ch)
{
	return '0' <= ch && ch <= '9';
}

static INT HexDigit (CHAR ch)
{
	if(IsDigit(ch))
	{
		return ch - '0';
	}
	ch |= 0x20;
	return 'a' <= ch && ch <= 'f' ? ch - 'a' + 10 : -1;
}

static bool IsNameByte (CHAR ch)
{
	return IsDigit(ch) || '_' == ch || '-' == ch || ('a' <= (ch | 0x20) && (ch | 0x20) <= 'z') ||
		static_cast<BYTE>(ch) >= 0x80;
}

static bool SkipComment (PCSTR& p, PCSTR end)
{
	if(end - p < 2 || '/' != p[0] || '*' != p[1])
	{
		return false;
	}
	p += 2;
	while(end - p >= 2)
	{
		if('*' == p[0] && '/' == p[1])
		{
			p += 2;
			return true;
		}
		p++;
	}
	p = end;
	return true;
}

static bool SkipSpace (PCSTR& p, PCSTR end)
{
	bool fSpace = false;
	while(p < end)
	{
		if(IsSpace(*p))
		{
			p++;
			fSpace = true;
		}
		else if(!SkipComment(p, end))
		{
			break;
		}
	}
	return fSpace;
}

static PCSTR CssEscape (PCSTR p, PCSTR end, DWORD& scalar)
{
	scalar = 0;
	PCSTR start = p;
	while(p < end && p - start < 6)
	{
		INT n = HexDigit(*p);
		if(n < 0)
		{
			break;
		}
		scalar = scalar * 16 + n;
		p++;
	}
	if(p == start)
	{
		scalar = p < end ? static_cast<BYTE>(*p++) : 0xfffd;
	}
	else if(p < end && IsSpace(*p))
	{
		if('\r' == *p++ && p < end && '\n' == *p)
		{
			p++;
		}
	}
	if(!scalar || scalar > 0x10ffff || (scalar >= 0xd800 && scalar <= 0xdfff))
	{
		scalar = 0xfffd;
	}
	return p;
}

static bool ReadName (PCSTR& p, PCSTR end, PSTR psz, UINT cch)
{
	CHAR chQuote = p < end && ('"' == *p || '\'' == *p) ? *p++ : 0;
	UINT n = 0;
	while(p < end && (chQuote ? *p != chQuote : IsNameByte(*p) || '\\' == *p))
	{
		if('\\' == *p)
		{
			DWORD scalar;
			WCHAR wz[2];
			INT c = 1;
			p++;
			if(p < end && static_cast<BYTE>(*p) >= 0x80)
			{
				do
				{
					if(n >= cch - 1)
					{
						return false;
					}
					psz[n++] = *p++;
				} while(p < end && (static_cast<BYTE>(*p) & 0xc0) == 0x80);
				continue;
			}
			if(p < end && ('\n' == *p || '\r' == *p || '\f' == *p))
			{
				if(!chQuote)
				{
					return false;
				}
				if('\r' == *p++ && p < end && '\n' == *p)
				{
					p++;
				}
				continue;
			}
			p = CssEscape(p, end, scalar);
			if(scalar < 0x10000)
			{
				wz[0] = static_cast<WCHAR>(scalar);
			}
			else
			{
				scalar -= 0x10000;
				wz[0] = static_cast<WCHAR>(0xd800 + (scalar >> 10));
				wz[1] = static_cast<WCHAR>(0xdc00 + (scalar & 1023));
				c++;
			}
			INT cb = WideCharToMultiByte(CP_UTF8, 0, wz, c, psz + n, cch - 1 - n, NULL, NULL);
			if(!cb)
			{
				return false;
			}
			n += cb;
		}
		else
		{
			if(n >= cch - 1 || (chQuote && ('\n' == *p || '\r' == *p || '\f' == *p)))
			{
				return false;
			}
			psz[n++] = *p++;
		}
	}
	if(chQuote)
	{
		if(p == end || *p++ != chQuote)
		{
			return false;
		}
	}
	psz[n] = '\0';
	return n > 0 || chQuote;
}

static bool ReadCssUrl (PCSTR& p, PCSTR end, PSTR url, UINT capacity, bool fAllowString)
{
	SkipSpace(p, end);
	if(fAllowString && p < end && ('"' == *p || '\'' == *p))
	{
		return ReadName(p, end, url, capacity);
	}
	if(end - p < 4 || CSTR_EQUAL != CompareStringA(LOCALE_INVARIANT, NORM_IGNORECASE, p, 4, SLP("url(")))
	{
		return false;
	}
	p += 4;
	SkipSpace(p, end);
	if(p < end && ('"' == *p || '\'' == *p))
	{
		if(!ReadName(p, end, url, capacity))
		{
			return false;
		}
	}
	else
	{
		UINT n = 0;
		while(p < end && ')' != *p && !IsSpace(*p))
		{
			if(n >= capacity - 1 || '(' == *p || '"' == *p || '\'' == *p)
			{
				return false;
			}
			if('\\' == *p)
			{
				DWORD scalar;
				p = CssEscape(p + 1, end, scalar);
				WCHAR units[2];
				INT count = 1;
				if(scalar <= 0xffff)
				{
					units[0] = static_cast<WCHAR>(scalar);
				}
				else
				{
					scalar -= 0x10000;
					units[0] = static_cast<WCHAR>(0xd800 + (scalar >> 10));
					units[1] = static_cast<WCHAR>(0xdc00 + (scalar & 0x3ff));
					count = 2;
				}
				INT bytes = WideCharToMultiByte(CP_UTF8, 0, units, count, url + n, capacity - 1 - n, NULL, NULL);
				if(!bytes)
				{
					return false;
				}
				n += bytes;
			}
			else
			{
				url[n++] = *p++;
			}
		}
		url[n] = '\0';
	}
	SkipSpace(p, end);
	if(p == end || ')' != *p)
	{
		return false;
	}
	p++;
	return *url != '\0';
}

bool FindTritonCssResourceUrl (PCSTR& cursor, PCSTR end, PCSTR& start, PSTR url, UINT capacity,
	PCSTR prefix, UINT length)
{
	CHAR quote = 0;
	bool name = false;
	while(cursor < end)
	{
		CHAR ch = *cursor;
		if('\\' == ch)
		{
			DWORD scalar;
			cursor = CssEscape(cursor + 1, end, scalar);
			name = !quote;
		}
		else if(quote)
		{
			if(ch == quote || '\n' == ch || '\r' == ch || '\f' == ch)
			{
				quote = 0;
			}
			cursor++;
		}
		else if(SkipComment(cursor, end))
		{
			name = false;
		}
		else
		{
			PCSTR token = cursor;
			if(!name && ('u' == ch || 'U' == ch) && ReadCssUrl(cursor, end, url, capacity, false))
			{
				if(TStrMatchLeftIChecked(url, prefix, length))
				{
					PCSTR path = url + length;
					PCSTR safe = path;
					while(*safe > ' ' && *safe != '\\' && *safe != '"' && *safe != '\'' && *safe != '&' && *safe != '<' && *safe != '>')
					{
						safe++;
					}
					if(safe > path && !*safe)
					{
						start = token;
						return true;
					}
				}
				name = false;
			}
			else
			{
				name = IsNameByte(ch);
				if('"' == ch || '\'' == ch)
				{
					quote = ch;
				}
				cursor = token + 1;
			}
		}
	}
	return false;
}

static PCSTR FindDelimiter (PCSTR p, PCSTR end, PCSTR pcszDelimiters)
{
	UINT cParen = 0;
	UINT cBracket = 0;
	CHAR chQuote = 0;
	while(p < end)
	{
		if('\\' == *p)
		{
			DWORD scalar;
			p = CssEscape(p + 1, end, scalar);
			continue;
		}
		if(chQuote)
		{
			if(chQuote == *p || '\n' == *p || '\r' == *p || '\f' == *p)
			{
				chQuote = 0;
			}
		}
		else if(!SkipComment(p, end))
		{
			if(!cParen && !cBracket && TStrChr(pcszDelimiters, *p))
			{
				break;
			}
			switch(*p)
			{
			case '"':
			case '\'':
				chQuote = *p;
				break;
			case '(':
				cParen++;
				break;
			case ')':
				if(cParen)
				{
					cParen--;
				}
				break;
			case '[':
				cBracket++;
				break;
			case ']':
				if(cBracket)
				{
					cBracket--;
				}
				break;
			}
		}
		else
		{
			continue;
		}
		p++;
	}
	return p;
}

static PCSTR EndOfBlock (PCSTR p, PCSTR end)
{
	UINT nDepth = 1;
	while((p = FindDelimiter(p, end, "{}")) < end)
	{
		if('{' == *p)
		{
			nDepth++;
		}
		else if(0 == --nDepth)
		{
			break;
		}
		p++;
	}
	return p;
}

static bool Same (PCSTR a, PCSTR b)
{
	for(; *a && *b; a++, b++)
	{
		CHAR x = *a;
		CHAR y = *b;
		if('A' <= x && x <= 'Z')
		{
			x += 'a' - 'A';
		}
		if('A' <= y && y <= 'Z')
		{
			y += 'a' - 'A';
		}
		if(x != y)
		{
			return false;
		}
	}
	return *a == *b;
}

static bool IsWord (PCSTR p, PCSTR end, PCSTR word)
{
	CHAR szName[40];
	SkipSpace(p, end);
	if(p == end || '"' == *p || '\'' == *p || !ReadName(p, end, szName, ARRAYSIZE(szName)) || !Same(szName, word))
	{
		return false;
	}
	SkipSpace(p, end);
	return p == end;
}

bool CTritonCssSheet::ReadMediaLength (PCSTR p, PCSTR end, FLOAT& pixels)
{
	TritonCssLength length;
	if(!ReadLength(p, end, length) || length.value < 0.0f)
	{
		return false;
	}
	if(CssEm == length.unit || CssRem == length.unit)
	{
		pixels = length.value * 16.0f;
		return true;
	}
	pixels = length.value;
	return CssPixels == length.unit || (CssNumber == length.unit && 0.0f == pixels);
}

static bool CompareMediaLength (FLOAT left, PCSTR op, PCSTR end, FLOAT right)
{
	if(left < 0.0f || right < 0.0f)
	{
		return false;
	}
	if('=' == *op)
	{
		return left == right;
	}
	if(end - op == 2 && left == right)
	{
		return true;
	}
	return '<' == *op ? left < right : left > right;
}

bool CTritonCssSheet::ReadMediaRange (PCSTR p, PCSTR end, FLOAT width, FLOAT height, bool& matches)
{
	PCSTR firstOp = FindDelimiter(p, end, "<>=");
	if(firstOp == end)
	{
		return false;
	}
	PCSTR middle = firstOp + 1;
	if(middle < end && '=' != *firstOp && '=' == *middle)
	{
		middle++;
	}
	PCSTR secondOp = FindDelimiter(middle, end, "<>=");
	FLOAT left;
	FLOAT right;
	if(secondOp == end && (IsWord(p, firstOp, "width") || IsWord(p, firstOp, "height")))
	{
		if(!ReadMediaLength(middle, end, right))
		{
			return false;
		}
		left = IsWord(p, firstOp, "width") ? width : height;
		matches = CompareMediaLength(left, firstOp, middle, right);
		return true;
	}
	bool widthFeature = IsWord(middle, secondOp, "width");
	if(!(widthFeature || IsWord(middle, secondOp, "height")) || !ReadMediaLength(p, firstOp, left))
	{
		return false;
	}
	FLOAT actual = widthFeature ? width : height;
	matches = CompareMediaLength(left, firstOp, middle, actual);
	if(secondOp < end)
	{
		PCSTR tail = secondOp + 1;
		if(tail < end && '=' == *tail)
		{
			tail++;
		}
		if('=' == *firstOp || *firstOp != *secondOp || !ReadMediaLength(tail, end, right))
		{
			return false;
		}
		matches = matches && CompareMediaLength(actual, secondOp, tail, right);
	}
	return true;
}

bool CTritonCssSheet::MatchesMedia (PCSTR p, PCSTR end)
{
	SkipSpace(p, end);
	if(p == end)
	{
		return true;
	}
	while(p < end)
	{
		PCSTR next = FindDelimiter(p, end, ",");
		PCSTR cursor = p;
		SkipSpace(cursor, next);
		bool result = true;
		bool valid = cursor < next;
		bool negate = false;
		bool conjunction = false;
		if(valid && '(' != *cursor)
		{
			CHAR type[24];
			valid = ReadName(cursor, next, type, ARRAYSIZE(type));
			if(valid && (Same(type, "only") || Same(type, "not")))
			{
				negate = Same(type, "not");
				SkipSpace(cursor, next);
				valid = cursor < next;
				if(valid && '(' != *cursor)
				{
					valid = ReadName(cursor, next, type, ARRAYSIZE(type));
				}
			}
			if(valid && (cursor == next || '(' != *cursor || !negate))
			{
				result = Same(type, "all") || Same(type, CssPrint == m_media ? "print" : "screen");
				conjunction = true;
			}
		}
		SkipSpace(cursor, next);
		while(valid && cursor < next)
		{
			if(conjunction)
			{
				CHAR join[8];
				valid = ReadName(cursor, next, join, ARRAYSIZE(join)) && Same(join, "and");
				SkipSpace(cursor, next);
			}
			if(!valid || cursor == next || '(' != *cursor++)
			{
				valid = false;
				break;
			}
			PCSTR close = cursor;
			while(close < next && ')' != *close)
			{
				close++;
			}
			if(close == next)
			{
				valid = false;
				break;
			}
			PCSTR colon = FindDelimiter(cursor, close, ":");
			bool orientation = IsWord(cursor, colon, "orientation");
			bool width = IsWord(cursor, colon, "width");
			bool height = IsWord(cursor, colon, "height");
			bool minWidth = IsWord(cursor, colon, "min-width");
			bool maxWidth = IsWord(cursor, colon, "max-width");
			bool minHeight = IsWord(cursor, colon, "min-height");
			bool maxHeight = IsWord(cursor, colon, "max-height");
			if(orientation && colon < close)
			{
				m_fViewportQueries = true;
				bool landscape = m_viewWidth > m_viewHeight;
				result = result && m_viewWidth >= 0.0f && m_viewHeight >= 0.0f &&
					IsWord(colon + 1, close, landscape ? "landscape" : "portrait");
			}
			else if(width || height || minWidth || maxWidth || minHeight || maxHeight)
			{
				m_fViewportQueries = true;
				FLOAT actual = width || minWidth || maxWidth ? m_viewWidth : m_viewHeight;
				FLOAT pixels;
				if(colon == close)
				{
					result = result && (width || height) && actual > 0.0f;
				}
				else if(ReadMediaLength(colon + 1, close, pixels))
				{
					result = result && actual >= 0.0f && (minWidth || minHeight ? actual >= pixels :
						(maxWidth || maxHeight ? actual <= pixels : actual == pixels));
				}
				else
				{
					valid = false;
				}
			}
			else
			{
				bool matches;
				if(colon == close && ReadMediaRange(cursor, close, m_viewWidth, m_viewHeight, matches))
				{
					m_fViewportQueries = true;
					result = result && matches;
				}
				else
				{
					result = false;
				}
			}
			cursor = close + 1;
			SkipSpace(cursor, next);
			conjunction = true;
		}
		if(valid && result != negate)
		{
			return true;
		}
		p = next < end ? next + 1 : end;
	}
	return false;
}

static bool IsCssSpaceRuleEnd (PCSTR p, PCSTR end)
{
	SkipSpace(p, end);
	return p == end;
}

CTritonCssSheet::CTritonCssSheet (bool fQuirks, TritonCssMedia media, FLOAT viewWidth, FLOAT viewHeight,
	const TritonCssPointerTargets* pointerTargets) :
	m_fQuirks(fQuirks),
	m_media(media),
	m_viewWidth(viewWidth),
	m_viewHeight(viewHeight),
	m_fViewportQueries(false),
	m_fPointerRules(false),
	m_dependencies(0),
	m_pointerTargets(),
	m_disclosureStates(NULL), m_dialogs(NULL),
	m_formStates(NULL),
	m_cRuleChecks(0),
	m_pResources(NULL),
	m_base(NULL),
	m_importantPage(0)
{
	if(CssScreen == media && pointerTargets)
	{
		m_pointerTargets = *pointerTargets;
	}
	ZeroMemory(&m_page, sizeof(m_page));
	for(UINT side = 0; side < ARRAYSIZE(m_page.margin); side++)
	{
		m_page.margin[side] = -1.0f;
	}
}

const TritonCssPage& CTritonCssSheet::Page () const
{
	return m_page;
}

bool CTritonCssSheet::HasViewportQueries () const
{
	return m_fViewportQueries;
}

bool CTritonCssSheet::HasPointerRules () const
{
	return m_fPointerRules;
}

HRESULT CTritonCssSheet::SaveString (PCSTR pcsz, ULONG* pOffset)
{
	ULONG cbWritten;
	*pOffset = m_strings.DataRemaining();
	return m_strings.Write(pcsz, TStrLenChecked(pcsz) + 1, &cbWritten);
}

PCSTR CTritonCssSheet::StringAt (ULONG offset) const
{
	return reinterpret_cast<PCSTR>(m_strings.GetReadPtr()) + offset;
}

HRESULT CTritonCssSheet::Read (const GumboNode* pRoot, CTritonResources* pResources, PCWSTR base)
{
	m_pResources = pResources;
	m_base = base;
	return ReadStyleElements(pRoot);
}

HRESULT CTritonCssSheet::ReadExternal (PCSTR url)
{
	HRESULT hr;
	sysint index;
	CStackBSTR source;
	PSTR utf8 = NULL;
	INT size;
	PCWSTR previous = m_base;
	sysint depth = m_imports.Length();
	if(!m_pResources || depth >= 12)
	{
		hr = S_OK;
		goto Cleanup;
	}
	Check(m_pResources->Fetch(url, m_base, &index));
	if(S_FALSE == hr)
	{
		hr = S_OK;
		goto Cleanup;
	}
	for(sysint i = 0; i < depth; i++)
	{
		if(index == m_imports[i])
		{
			goto Cleanup;
		}
	}
	Check(m_imports.Append(index));
	const TritonResource& item = m_pResources->Get(index);
	CheckIfIgnore(item.body.DataRemaining() > 4 * 1024 * 1024, S_OK);
	m_base = item.finalUrl ? static_cast<BSTR>(item.finalUrl) : static_cast<BSTR>(item.url);
	Check(DecodeTritonText(reinterpret_cast<const BYTE*>(item.body.GetReadPtr()), item.body.DataRemaining(), item.type, &source));
	if(source.Length())
	{
		size = WideCharToMultiByte(CP_UTF8, 0, source, source.Length(), NULL, 0, NULL, NULL);
		CheckIfGetLastError(!size);
		utf8 = __new CHAR[size];
		CheckAlloc(utf8);
		CheckIfGetLastError(!WideCharToMultiByte(CP_UTF8, 0, source, source.Length(), utf8, size, NULL, NULL));
		PCSTR p = utf8;
		hr = ParseRules(p, p + size, 0);
	}

Cleanup:
	m_imports.Truncate(depth);
	m_base = previous;
	SafeDeleteArray(utf8);
	return hr;
}

HRESULT CTritonCssSheet::ReadStyleElements (const GumboNode* pNode)
{
	HRESULT hr = S_OK;
	if(GUMBO_NODE_ELEMENT == pNode->type && GUMBO_NAMESPACE_HTML == pNode->v.element.tag_namespace)
	{
		const GumboElement& element = pNode->v.element;
		if(GUMBO_TAG_STYLE == element.tag)
		{
			const GumboAttribute* pMedia = gumbo_get_attribute(&element.attributes, "media");
			const GumboAttribute* pType = gumbo_get_attribute(&element.attributes, "type");
			if((!pType || !*pType->value || Same(pType->value, "text/css")) &&
				(!pMedia || MatchesMedia(pMedia->value, pMedia->value + TStrLenChecked(pMedia->value))))
			{
				for(UINT i = 0; i < element.children.length; i++)
				{
					const GumboNode* pChild = static_cast<const GumboNode*>(element.children.data[i]);
					if(GUMBO_NODE_TEXT == pChild->type || GUMBO_NODE_WHITESPACE == pChild->type)
					{
						PCSTR p = pChild->v.text.text;
						Check(ParseRules(p, p + TStrLenChecked(p), 0));
					}
				}
			}
		}
		else if(GUMBO_TAG_LINK == element.tag)
		{
			const GumboAttribute* pRel = gumbo_get_attribute(&element.attributes, "rel");
			const GumboAttribute* pHref = gumbo_get_attribute(&element.attributes, "href");
			const GumboAttribute* pMedia = gumbo_get_attribute(&element.attributes, "media");
			if(pRel && Same(pRel->value, "stylesheet") && pHref &&
				(!pMedia || MatchesMedia(pMedia->value, pMedia->value + TStrLenChecked(pMedia->value))))
			{
				Check(ReadExternal(pHref->value));
			}
		}
		else
		{
			for(UINT i = 0; i < element.children.length; i++)
			{
				Check(ReadStyleElements(static_cast<const GumboNode*>(element.children.data[i])));
			}
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonCssSheet::ParseRules (PCSTR& p, PCSTR end, UINT nDepth)
{
	HRESULT hr = S_OK;
	while(p < end)
	{
		SkipSpace(p, end);
		if(!nDepth && end - p >= 4 && 0 == memcmp(p, "<!--", 4))
		{
			p += 4;
			continue;
		}
		if(!nDepth && end - p >= 3 && 0 == memcmp(p, "-->", 3))
		{
			p += 3;
			continue;
		}
		PCSTR start = p;
		p = FindDelimiter(p, end, "{;}");
		if(p == end)
		{
			break;
		}
		if('{' != *p)
		{
			if(!nDepth && ';' == *p && '@' == *start)
			{
				CHAR name[24];
				CHAR url[4096];
				PCSTR import = start + 1;
				if(ReadName(import, p, name, ARRAYSIZE(name)) && Same(name, "import") &&
					ReadCssUrl(import, p, url, ARRAYSIZE(url), true) && MatchesMedia(import, p))
				{
					Check(ReadExternal(url));
				}
			}
			p++;
			continue;
		}
		PCSTR prelude = p;
		PCSTR body = ++p;
		PCSTR blockEnd = EndOfBlock(body, end);
		p = blockEnd == end ? end : blockEnd + 1;
		if('@' == *start)
		{
			CHAR szAtRule[32];
			start++;
			if(nDepth < 16 && ReadName(start, prelude, szAtRule, ARRAYSIZE(szAtRule)))
			{
				if(Same(szAtRule, "media") && MatchesMedia(start, prelude))
				{
					Check(ParseRules(body, blockEnd, nDepth + 1));
				}
				else if(Same(szAtRule, "font-face") && IsCssSpaceRuleEnd(start, prelude))
				{
					Check(ParseFontFace(body, blockEnd));
				}
				else if(CssPrint == m_media && Same(szAtRule, "page") && IsCssSpaceRuleEnd(start, prelude))
				{
					Check(ParsePage(body, blockEnd));
				}
			}
			continue;
		}
		sysint firstRule = m_rules.Length();
		sysint firstTerm = m_terms.Length();
		PCSTR selector = start;
		for(;;)
		{
			Rule rule = {0};
			PCSTR next = FindDelimiter(selector, prelude, ",");
			hr = ParseSelector(selector, next, rule);
			Check(hr);
			if(S_FALSE == hr)
			{
				m_rules.Truncate(firstRule);
				m_terms.Truncate(firstTerm);
				break;
			}
			CheckIf(m_rules.Length() >= 4096, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
			Check(m_rules.Append(rule));
			if(next == prelude)
			{
				break;
			}
			selector = next + 1;
		}
		if(firstRule < m_rules.Length())
		{
			sysint firstDeclaration = m_declarations.Length();
			Check(ParseDeclarations(body, blockEnd, m_declarations));
			for(sysint i = firstRule; i < m_rules.Length(); i++)
			{
				m_rules[i].firstDeclaration = firstDeclaration;
				m_rules[i].lastDeclaration = m_declarations.Length();
				if(firstDeclaration != m_rules[i].lastDeclaration && m_rules[i].usesPointer)
				{
					m_fPointerRules = true;
				}
			}
		}
		CheckIf(m_rules.Length() > 4096 || m_declarations.Length() > 16384, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	}
	hr = S_OK;

Cleanup:
	return hr;
}

HRESULT CTritonCssSheet::CompileQuery (PCSTR text, PCSTR end)
{
	HRESULT hr;
	for(;;)
	{
		Rule rule = {0};
		PCSTR next = FindDelimiter(text, end, ",");
		CheckIf(m_rules.Length() >= 32 || m_terms.Length() >= 256, E_INVALIDARG);
		Check(ParseSelector(text, next, rule, true));
		CheckIf(S_OK != hr || rule.lastTerm <= rule.firstTerm, E_INVALIDARG);
		Check(m_rules.Append(rule));
		if(next == end)
		{
			break;
		}
		text = next + 1;
	}

Cleanup:
	return hr;
}

bool CTritonCssSheet::QueryMatches (const GumboNode* node, const GumboNode* scope, UINT& budget) const
{
	for(sysint i = 0; i < m_rules.Length() && budget; ++i)
	{
		const Rule& rule = m_rules[i];
		if(!rule.pseudo && MatchRule(rule.lastTerm - 1, rule, node, budget, scope))
		{
			return true;
		}
	}
	return false;
}

static bool ReadNth (PCSTR& p, PCSTR end, ULONG& multiple, ULONG& constant)
{
	PCSTR close = FindDelimiter(p, end, ")");
	if(close == end)
		return false;
	SkipSpace(p, close);
	if(IsWord(p, close, "odd") || IsWord(p, close, "even"))
	{
		multiple = 2;
		constant = IsWord(p, close, "odd") ? 1 : 0;
	}
	else
	{
		for(UINT part = 0; part < 2; ++part)
		{
			bool sign = p < close && ('+' == *p || '-' == *p);
			int direction = sign && '-' == *p ? -1 : 1;
			if(sign)
				++p;
			if(part)
			{
				if(!sign)
					return false;
				SkipSpace(p, close);
			}
			PCSTR start = p;
			int value = 0;
			while(p < close && IsDigit(*p))
			{
				if(value > 1000000)
					return false;
				value = value * 10 + *p++ - '0';
			}
			if(!part && p < close && ('n' == *p || 'N' == *p))
			{
				multiple = direction * (p == start ? 1 : value);
				++p;
				SkipSpace(p, close);
				if(p != close)
					continue;
			}
			else
			{
				if(p == start)
					return false;
				constant = direction * value;
				SkipSpace(p, close);
				if(p != close)
					return false;
			}
			break;
		}
	}
	p = close + 1;
	return true;
}

void CTritonCssSheet::ObserveAttribute (PCSTR name)
{
	if(Same(name, "style"))
		m_dependencies |= TritonStyleAttribute;
	else if(!StrCmpNIA(name, SLP("data-")))
		m_dependencies |= TritonDataAttribute;
}

HRESULT CTritonCssSheet::ParseSelector (PCSTR p, PCSTR end, Rule& rule, bool query)
{
	HRESULT hr = S_FALSE;
	Relation relation = CssSameElement;
	DWORD specificity = 0;
	rule.firstTerm = m_terms.Length();
	SkipSpace(p, end);
	while(p < end)
	{
		bool fFirst = true;
		do
		{
			Term term = {CssUniversal, fFirst ? relation : CssSameElement, 0, 0};
			CHAR name[256];
			CHAR value[256];
			CHAR ch = *p;
			if('*' == ch && fFirst)
			{
				p++;
			}
			else if('#' == ch || '.' == ch)
			{
				p++;
				CheckIfIgnore(query && p < end && *p >= '0' && *p <= '9', S_FALSE);
				CheckIfIgnore(p == end || '"' == *p || '\'' == *p || !ReadName(p, end, name, ARRAYSIZE(name)), S_FALSE);
				term.kind = '#' == ch ? CssId : CssClass;
				specificity += '#' == ch ? 0x10000 : 0x100;
				Check(SaveString(name, &term.name));
			}
			else if('[' == ch)
			{
				p++;
				SkipSpace(p, end);
				CheckIfIgnore(p == end || '"' == *p || '\'' == *p || !ReadName(p, end, name, ARRAYSIZE(name)), S_FALSE);
				Check(SaveString(name, &term.name));
				ObserveAttribute(name);
				SkipSpace(p, end);
				term.kind = CssAttribute;
				if(query && end - p > 1 && p[1] == '=' && TStrChr("^$*~|", *p))
				{
					term.kind = *p == '^' ? CssAttributePrefix : *p == '$' ? CssAttributeSuffix :
						*p == '*' ? CssAttributePart : *p == '~' ? CssAttributeWord : CssAttributeDash;
					++p;
				}
				if(p < end && '=' == *p)
				{
					p++;
					SkipSpace(p, end);
					CheckIfIgnore(!ReadName(p, end, value, ARRAYSIZE(value)), S_FALSE);
					Check(SaveString(value, &term.value));
					SkipSpace(p, end);
					if(term.kind == CssAttribute)
					{
						term.kind = CssAttributeEquals;
					}
				}
				CheckIfIgnore(p == end || ']' != *p++, S_FALSE);
				specificity += 0x100;
			}
			else if(':' == ch)
			{
				p++;
				bool doubleColon = p < end && ':' == *p;
				if(doubleColon)
				{
					p++;
				}
				CheckIfIgnore(!ReadName(p, end, name, ARRAYSIZE(name)), S_FALSE);
				if(Same(name, "before") || Same(name, "after") ||
					(doubleColon && (Same(name, "marker") || Same(name, "details-content") || Same(name, "placeholder") ||
					Same(name, "selection") || Same(name, "file-selector-button") || Same(name, "backdrop"))))
				{
					CheckIfIgnore(!IsCssSpaceRuleEnd(p, end), S_FALSE);
					rule.pseudo = Same(name, "before") ? CssBeforePart : Same(name, "after") ? CssAfterPart :
						Same(name, "marker") ? CssMarkerPart : Same(name, "placeholder") ? CssPlaceholderPart :
						Same(name, "selection") ? CssSelectionPart : Same(name, "file-selector-button") ? CssFileSelectorPart :
						Same(name, "backdrop") ? CssBackdropPart : CssDetailsContentPart;
					rule.specificity = specificity + 1;
					if(fFirst)
					{
						Check(m_terms.Append(term));
					}
					rule.lastTerm = m_terms.Length();
					goto Cleanup;
				}
				CheckIfIgnore(doubleColon, S_FALSE);
				if(query && Same(name, "scope"))
				{
					term.kind = CssScope;
				}
				else if(Same(name, "empty"))
				{
					term.kind = CssEmpty;
				}
				else if(Same(name, "only-child"))
				{
					term.kind = CssOnlyChild;
				}
				else if(Same(name, "first-of-type") || Same(name, "last-of-type") || Same(name, "only-of-type"))
				{
					term.kind = Same(name, "first-of-type") ? CssNthType : Same(name, "last-of-type") ? CssNthLastType : CssOnlyType;
					term.value = 1;
				}
				else if((Same(name, "nth-child") || Same(name, "nth-last-child") ||
					Same(name, "nth-of-type") || Same(name, "nth-last-of-type")) && p < end && *p == '(')
				{
					++p;
					term.kind = Same(name, "nth-child") ? CssNthChild : Same(name, "nth-last-child") ? CssNthLastChild :
						Same(name, "nth-of-type") ? CssNthType : CssNthLastType;
					CheckIfIgnore(!ReadNth(p, end, term.name, term.value), S_FALSE);
				}
				else if(query && Same(name, "not") && p < end && *p == '(')
				{
					++p;
					PCSTR close = FindDelimiter(p, end, ")");
					CheckIfIgnore(close == end, S_FALSE);
					Rule inner = {0};
					Check(ParseSelector(p, close, inner));
					CheckIfIgnore(hr != S_OK || inner.pseudo || inner.lastTerm != inner.firstTerm + 1, S_FALSE);
					term.kind = CssNot;
					term.name = inner.firstTerm;
					p = close + 1;
				}
				else if(Same(name, "root"))
				{
					term.kind = CssRoot;
				}
				else if(Same(name, "first-child"))
				{
					term.kind = CssFirstChild;
				}
				else if(Same(name, "last-child"))
				{
					term.kind = CssLastChild;
				}
				else if(Same(name, "link") || Same(name, "any-link"))
				{
					term.kind = CssLink;
				}
				else if(Same(name, "visited"))
				{
					term.kind = CssVisited;
				}
				else if(Same(name, "modal"))
				{
					term.kind = CssModal;
				}
				else if(Same(name, "open"))
				{
					term.kind = CssOpen;
				}
				else if(Same(name, "checked") || Same(name, "disabled") || Same(name, "enabled") || Same(name, "indeterminate"))
				{
					term.kind = Same(name, "checked") ? CssChecked : Same(name, "disabled") ? CssDisabled :
						Same(name, "enabled") ? CssEnabled : CssIndeterminate;
					rule.usesPointer = true;
				}
				else if(Same(name, "focus") || Same(name, "focus-visible") || Same(name, "focus-within"))
				{
					term.kind = Same(name, "focus-within") ? CssFocusWithin : Same(name, "focus-visible") ? CssFocusVisible : CssFocus;
					rule.usesPointer = true;
				}
				else if(Same(name, "read-only") || Same(name, "placeholder-shown"))
				{
					term.kind = Same(name, "read-only") ? CssReadOnly : CssPlaceholderShown;
					rule.usesPointer = true;
				}
				else if(Same(name, "required") || Same(name, "valid") || Same(name, "invalid"))
				{
					term.kind = Same(name, "required") ? CssRequired : Same(name, "valid") ? CssValid : CssInvalid;
					rule.usesPointer = true;
				}
				else if(Same(name, "hover") || Same(name, "active"))
				{
					term.kind = Same(name, "hover") ? CssHover : CssActive;
					rule.usesPointer = true;
				}
				else
				{
					hr = S_FALSE;
					goto Cleanup;
				}
				specificity += 0x100;
			}
			else
			{
				CheckIfIgnore(query && ch >= '0' && ch <= '9', S_FALSE);
				CheckIfIgnore(!fFirst || '"' == ch || '\'' == ch || !ReadName(p, end, name, ARRAYSIZE(name)), S_FALSE);
				term.kind = CssTag;
				specificity++;
				Check(SaveString(name, &term.name));
			}
			Check(m_terms.Append(term));
			CheckIfIgnore(m_terms.Length() - rule.firstTerm > 64, S_FALSE);
			fFirst = false;
			while(SkipComment(p, end))
			{
			}
		} while(p < end && ('.' == *p || '#' == *p || '[' == *p || ':' == *p));

		bool fSpace = SkipSpace(p, end);
		if(p == end)
		{
			break;
		}
		relation = CssDescendant;
		if('>' == *p || '+' == *p || '~' == *p)
		{
			relation = '>' == *p ? CssChild : ('+' == *p ? CssAdjacent : CssSibling);
			p++;
			SkipSpace(p, end);
			CheckIfIgnore(p == end, S_FALSE);
		}
		else
		{
			CheckIfIgnore(!fSpace, S_FALSE);
		}
	}
	rule.lastTerm = m_terms.Length();
	rule.specificity = specificity;
	hr = rule.lastTerm > rule.firstTerm ? S_OK : S_FALSE;

Cleanup:
	return hr;
}

static bool ReadNumber (PCSTR& p, PCSTR end, FLOAT& value)
{
	bool fNegative = false;
	if(p < end && ('-' == *p || '+' == *p))
	{
		fNegative = '-' == *p++;
	}
	bool fDigit = false;
	FLOAT result = 0.0f;
	while(p < end && IsDigit(*p))
	{
		CHAR ch = *p++;
		result = min(1.0e7f, result * 10.0f + ch - '0');
		fDigit = true;
	}
	if(end - p >= 2 && '.' == *p && IsDigit(p[1]))
	{
		p++;
		FLOAT scale = 0.1f;
		while(p < end && IsDigit(*p))
		{
			result += scale * (*p++ - '0');
			scale *= 0.1f;
		}
		fDigit = true;
	}
	value = fNegative ? -result : result;
	return fDigit;
}

static bool ReadLengthToken (PCSTR p, PCSTR end, TritonCssLength& length,
	bool* viewport = NULL, FLOAT width = 0.0f, FLOAT height = 0.0f)
{
	SkipSpace(p, end);
	if(IsWord(p, end, "auto"))
	{
		length.value = 0.0f;
		length.unit = CssAuto;
		return true;
	}
	if(!ReadNumber(p, end, length.value))
	{
		return false;
	}
	length.unit = CssNumber;
	if(p < end && '%' == *p)
	{
		p++;
		length.unit = CssPercent;
	}
	else if(p < end && (IsNameByte(*p) || '\\' == *p))
	{
		CHAR szUnit[12];
		if(!ReadName(p, end, szUnit, ARRAYSIZE(szUnit)))
		{
			return false;
		}
		if(Same(szUnit, "em"))
		{
			length.unit = CssEm;
		}
		else if(Same(szUnit, "ex"))
		{
			// Use the CSS fallback for x-height when font metrics are unavailable.
			length.unit = CssEm;
			length.value *= 0.5f;
		}
		else if(Same(szUnit, "rem"))
		{
			length.unit = CssRem;
		}
		else if(viewport && TStrChr("vVsSlLdD", szUnit[0]))
		{
			// A desktop viewport has no retracting browser chrome. Small, large and
			// dynamic variants all use the same CSS pixel dimensions as media queries.
			PCSTR unit = szUnit;
			if('v' != *unit && 'V' != *unit)
			{
				++unit;
			}
			FLOAT reference;
			if(Same(unit, "vw"))
			{
				reference = width;
			}
			else if(Same(unit, "vh"))
			{
				reference = height;
			}
			else if(Same(unit, "vmin"))
			{
				reference = min(width, height);
			}
			else if(Same(unit, "vmax"))
			{
				reference = max(width, height);
			}
			else
			{
				return false;
			}
			*viewport = true;
			length.unit = CssPixels;
			length.value = length.value * max(0.0f, reference) / 100.0f;
		}
		else
		{
			static const struct
			{
				PCSTR name;
				FLOAT pixels;
			} units[] = {{"px", 1.0f}, {"pt", 4.0f / 3.0f}, {"pc", 16.0f}, {"in", 96.0f},
				{"cm", 96.0f / 2.54f}, {"mm", 96.0f / 25.4f}};
			for(UINT i = 0; i < ARRAYSIZE(units); i++)
			{
				if(Same(szUnit, units[i].name))
				{
					length.unit = CssPixels;
					length.value *= units[i].pixels;
					break;
				}
			}
			if(CssNumber == length.unit)
			{
				return false;
			}
		}
	}
	SkipSpace(p, end);
	return p == end;
}

bool CTritonCssSheet::ReadLength (PCSTR p, PCSTR end, TritonCssLength& length)
{
	return ReadLengthToken(p, end, length, &m_fViewportQueries, m_viewWidth, m_viewHeight);
}

#include "TritonCssMath.inl"

static DWORD Rgba (UINT r, UINT g, UINT b, UINT a)
{
	return (r << 24) | (g << 16) | (b << 8) | a;
}

bool ReadTritonCssColor (PCSTR p, PCSTR end, DWORD& color)
{
	SkipSpace(p, end);
	if(p < end && '#' == *p)
	{
		CHAR szHex[12];
		p++;
		if(!ReadName(p, end, szHex, ARRAYSIZE(szHex)))
		{
			return false;
		}
		SkipSpace(p, end);
		UINT cch = TStrLenChecked(szHex);
		if(p != end || (3 != cch && 4 != cch && 6 != cch && 8 != cch))
		{
			return false;
		}
		color = 0;
		for(UINT i = 0; i < cch; i++)
		{
			INT n = HexDigit(szHex[i]);
			if(n < 0)
			{
				return false;
			}
			color = cch < 5 ? (color << 8) | (n * 17) : (color << 4) | n;
		}
		if(3 == cch || 6 == cch)
		{
			color = (color << 8) | 0xff;
		}
		return true;
	}

	CHAR szName[40];
	if(!ReadName(p, end, szName, ARRAYSIZE(szName)))
	{
		return false;
	}
	if(p < end && '(' == *p && (Same(szName, "rgb") || Same(szName, "rgba")))
	{
		UINT cChannels = Same(szName, "rgba") ? 4 : 3;
		UINT channels[4] = {0, 0, 0, 255};
		for(UINT i = 0; i < cChannels; i++)
		{
			p++;
			SkipSpace(p, end);
			FLOAT r;
			if(!ReadNumber(p, end, r))
			{
				return false;
			}
			if(p < end && '%' == *p)
			{
				r *= 255.0f / 100.0f;
				p++;
			}
			else if(3 == i)
			{
				r *= 255.0f;
			}
			channels[i] = static_cast<UINT>(min(255.0f, max(0.0f, r)) + 0.5f);
			SkipSpace(p, end);
			if(p == end || (i + 1 == cChannels ? ')' : ',') != *p)
			{
				return false;
			}
		}
		p++;
		SkipSpace(p, end);
		color = Rgba(channels[0], channels[1], channels[2], channels[3]);
		return p == end;
	}
	SkipSpace(p, end);
	if(p == end)
	{
		static const struct
		{
			PCSTR name;
			DWORD color;
		} palette[] =
		{
			{"transparent", 0}, {"black", 0x000000ff}, {"white", 0xffffffff}, {"red", 0xff0000ff},
			{"green", 0x008000ff}, {"blue", 0x0000ffff}, {"yellow", 0xffff00ff}, {"gray", 0x808080ff},
			{"grey", 0x808080ff}, {"silver", 0xc0c0c0ff}, {"maroon", 0x800000ff}, {"purple", 0x800080ff},
			{"fuchsia", 0xff00ffff}, {"lime", 0x00ff00ff}, {"olive", 0x808000ff}, {"navy", 0x000080ff},
			{"teal", 0x008080ff}, {"aqua", 0x00ffffff}, {"cyan", 0x00ffffff}, {"magenta", 0xff00ffff},
			{"orange", 0xffa500ff}, {"rebeccapurple", 0x663399ff}
		};
		for(UINT i = 0; i < ARRAYSIZE(palette); i++)
		{
			if(Same(szName, palette[i].name))
			{
				color = palette[i].color;
				return true;
			}
		}
	}
	return false;
}

static bool ReadKeyword (PCSTR p, PCSTR end, const PCSTR* pNames, UINT count, DWORD& n)
{
	for(UINT i = 0; i < count; i++)
	{
		if(IsWord(p, end, pNames[i]))
		{
			n = i;
			return true;
		}
	}
	return false;
}

static bool ReadFamily (PCSTR p, PCSTR end, PSTR pszFamily, UINT cchMax)
{
	PCSTR e = FindDelimiter(p, end, ",");
	SkipSpace(p, e);
	bool fQuoted = p < e && ('"' == *p || '\'' == *p);
	if(!ReadName(p, e, pszFamily, cchMax) || !*pszFamily)
	{
		return false;
	}
	while(SkipSpace(p, e) && p < e && !fQuoted)
	{
		UINT cch = TStrLenChecked(pszFamily);
		if(cch + 2 >= cchMax)
		{
			return false;
		}
		pszFamily[cch++] = ' ';
		if(!ReadName(p, e, pszFamily + cch, cchMax - cch))
		{
			return false;
		}
	}
	return p == e;
}

#include "TritonInlineStyle.inl"
#include "TritonCssVariables.inl"
#include "TritonGridStyle.inl"

HRESULT CTritonCssSheet::ParsePage (PCSTR p, PCSTR end)
{
	HRESULT hr;
	TArray<Declaration> declarations;
	Check(ParseDeclarations(p, end, declarations));
	for(sysint i = 0; i < declarations.Length(); i++)
	{
		const Declaration& item = declarations[i];
		if(item.property >= CssMarginTop && item.property <= CssMarginLeft)
		{
			UINT side = item.property - CssMarginTop;
			UINT flag = 1U << side;
			const TritonCssLength& length = item.value.length;
			if((item.important || !(m_importantPage & flag)) && CssValue == item.value.kind &&
				length.value >= 0.0f && (CssPixels == length.unit || (CssNumber == length.unit && !length.value)))
			{
				m_page.margin[side] = length.value;
				m_importantPage |= item.important ? flag : 0;
			}
		}
		else if(item.property >= CssPageWidth && item.property <= CssPageOrientation &&
			(item.important || !(m_importantPage & 16)))
		{
			if(CssPageWidth == item.property)
			{
				m_page.width = item.value.length.value;
			}
			else if(CssPageHeight == item.property)
			{
				m_page.height = item.value.length.value;
			}
			else
			{
				m_page.orientation = static_cast<INT>(item.value.number);
				m_importantPage |= item.important ? 16 : 0;
			}
		}
	}

Cleanup:
	return hr;
}

static bool ReadPageSize (PCSTR p, PCSTR end, FLOAT& width, FLOAT& height, DWORD& orientation)
{
	width = height = 0.0f;
	orientation = 0;
	if(IsWord(p, end, "auto"))
	{
		return true;
	}
	PCSTR next = FindDelimiter(p, end, " \t\r\n\f");
	TritonCssLength first;
	if(ReadLengthToken(p, next, first) && CssPixels == first.unit && first.value > 0.0f)
	{
		width = height = first.value;
		if(next != end && !IsCssSpaceRuleEnd(next, end))
		{
			TritonCssLength second;
			if(!ReadLengthToken(next, end, second) || CssPixels != second.unit || second.value <= 0.0f)
			{
				return false;
			}
			height = second.value;
		}
		return true;
	}
	for(UINT i = 0; i < 2 && p < end; i++)
	{
		next = FindDelimiter(p, end, " \t\r\n\f");
		if(!orientation && (IsWord(p, next, "portrait") || IsWord(p, next, "landscape")))
		{
			orientation = IsWord(p, next, "landscape") ? 2 : 1;
		}
		else if(!width && IsWord(p, next, "a4"))
		{
			width = 210.0f * 96.0f / 25.4f;
			height = 297.0f * 96.0f / 25.4f;
		}
		else if(!width && (IsWord(p, next, "letter") || IsWord(p, next, "legal")))
		{
			width = 816.0f;
			height = IsWord(p, next, "letter") ? 1056.0f : 1344.0f;
		}
		else
		{
			return false;
		}
		p = next;
		SkipSpace(p, end);
	}
	return p == end;
}

HRESULT CTritonCssSheet::ParseFont (PCSTR p, PCSTR end, const Declaration& declaration, TArray<Declaration>& declarations)
{
	HRESULT hr = S_OK;
	const TritonCssProperty properties[] = {CssFontStyleProperty, CssFontWeightProperty, CssFontSizeProperty,
		CssLineHeightProperty, CssFontFamilyProperty};
	Declaration parts[ARRAYSIZE(properties)];
	for(UINT i = 0; i < ARRAYSIZE(parts); i++)
	{
		parts[i] = declaration;
		parts[i].property = properties[i];
		if(CssValue == declaration.value.kind)
		{
			parts[i].value.kind = CssInitial;
		}
	}
	if(CssValue == declaration.value.kind)
	{
		bool fSize = false;
		TArray<Declaration> aTokens;
		while(p < end)
		{
			PCSTR e = FindDelimiter(p, end, "/ \t\r\n\f");
			TritonCssLength length;
			bool fUnitless = ReadLength(p, e, length) && CssNumber == length.unit && 0.0f != length.value;
			if(!fUnitless)
			{
				Check(ParseValue("font-size", p, e, declaration.important, aTokens));
				if(S_OK == hr && CssValue == aTokens[0].value.kind)
				{
					parts[2] = aTokens[0];
					fSize = true;
					p = e;
					break;
				}
			}
			aTokens.Clear();
			if(CssInitial == parts[0].value.kind)
			{
				Check(ParseValue("font-style", p, e, declaration.important, aTokens));
			}
			if(aTokens.Length() && CssValue == aTokens[0].value.kind)
			{
				parts[0] = aTokens[0];
			}
			else
			{
				aTokens.Clear();
				CheckIfIgnore(CssInitial != parts[1].value.kind, S_FALSE);
				Check(ParseValue("font-weight", p, e, declaration.important, aTokens));
				CheckIfIgnore(!aTokens.Length() || CssValue != aTokens[0].value.kind, S_FALSE);
				parts[1] = aTokens[0];
			}
			aTokens.Clear();
			p = e;
			SkipSpace(p, end);
		}
		CheckIfIgnore(!fSize, S_FALSE);
		SkipSpace(p, end);
		if(p < end && '/' == *p)
		{
			p++;
			SkipSpace(p, end);
			PCSTR e = FindDelimiter(p, end, " \t\r\n\f");
			aTokens.Clear();
			Check(ParseValue("line-height", p, e, declaration.important, aTokens));
			CheckIfIgnore(!aTokens.Length() || CssValue != aTokens[0].value.kind, S_FALSE);
			parts[3] = aTokens[0];
			p = e;
		}
		aTokens.Clear();
		Check(ParseValue("font-family", p, end, declaration.important, aTokens));
		CheckIfIgnore(!aTokens.Length() || CssValue != aTokens[0].value.kind, S_FALSE);
		parts[4] = aTokens[0];
	}
	for(UINT i = 0; i < ARRAYSIZE(parts); i++)
	{
		Check(declarations.Append(parts[i]));
	}

Cleanup:
	return hr;
}

bool CTritonCssSheet::ReadPaintLength (PCSTR p, PCSTR end, TritonCssLength& length)
{
	if(!ReadLength(p, end, length))
	{
		return false;
	}
	if(CssNumber == length.unit)
	{
		if(length.value != 0.0f)
		{
			return false;
		}
		length.unit = CssPixels;
	}
	return true;
}

HRESULT CTritonCssSheet::SaveBase (ULONG* pOffset)
{
	*pOffset = ULONG_MAX;
	CHAR utf8[4096];
	if(m_base && WideCharToMultiByte(CP_UTF8, 0, m_base, -1, utf8, ARRAYSIZE(utf8), NULL, NULL))
	{
		return SaveString(utf8, pOffset);
	}
	return S_OK;
}

static bool ReadsNativeFontFormat (PCSTR p, PCSTR end)
{
	SkipSpace(p, end);
	if(p == end)
	{
		return true;
	}
	if(end - p < 8 || CSTR_EQUAL != CompareStringA(LOCALE_INVARIANT, NORM_IGNORECASE, p, 7, SLP("format(")))
	{
		return false;
	}
	p += 7;
	CHAR format[24];
	SkipSpace(p, end);
	if(!ReadName(p, end, format, ARRAYSIZE(format)))
	{
		return false;
	}
	SkipSpace(p, end);
	return p < end && ')' == *p++ && IsCssSpaceRuleEnd(p, end) &&
		(Same(format, "truetype") || Same(format, "opentype") || Same(format, "woff"));
}

HRESULT CTritonCssSheet::ParseFontFace (PCSTR p, PCSTR end)
{
	HRESULT hr = S_OK;
	TritonFontFace face = {0};
	CHAR url[4096] = {0};
	face.weight = 400;
	if(!m_pResources || m_fonts.Length() >= 64)
	{
		return S_OK;
	}
	while(p < end)
	{
		SkipSpace(p, end);
		PCSTR next = FindDelimiter(p, end, ";");
		PCSTR colon = FindDelimiter(p, next, ":");
		CHAR name[48];
		PCSTR key = p;
		if(colon < next && ReadName(key, colon, name, ARRAYSIZE(name)) && IsCssSpaceRuleEnd(key, colon))
		{
			PCSTR value = colon + 1;
			SkipSpace(value, next);
			if(Same(name, "font-family"))
			{
				CHAR family[128];
				if(ReadFamily(value, next, family, ARRAYSIZE(family)))
				{
					MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, family, -1, face.family, ARRAYSIZE(face.family));
				}
			}
			else if(Same(name, "src"))
			{
				for(PCSTR token = value; token < next && !*url;)
				{
					PCSTR stop = FindDelimiter(token, next, ",");
					if(!ReadCssUrl(token, stop, url, ARRAYSIZE(url), false) || !ReadsNativeFontFormat(token, stop))
					{
						url[0] = '\0';
					}
					token = stop < next ? stop + 1 : next;
				}
			}
			else if(Same(name, "font-style"))
			{
				face.fItalic = IsWord(value, next, "italic") || IsWord(value, next, "oblique");
			}
			else if(Same(name, "font-weight"))
			{
				TritonCssLength weight;
				if(IsWord(value, next, "bold"))
				{
					face.weight = 700;
				}
				else if(ReadLength(value, next, weight) && CssNumber == weight.unit && weight.value >= 1 && weight.value <= 999)
				{
					face.weight = static_cast<UINT>(weight.value);
				}
			}
		}
		p = next < end ? next + 1 : end;
	}
	if(*face.family && *url)
	{
		Check(SaveString(url, &face.url));
		Check(SaveBase(&face.base));
		Check(m_fonts.Append(face));
	}

Cleanup:
	return hr;
}

HRESULT CTritonCssSheet::ResolveFont (TritonComputedStyle& style)
{
	HRESULT hr = S_OK;
	INT distance = INT_MAX;
	sysint best = -1;
	for(sysint i = 0; i < m_fonts.Length(); i++)
	{
		const TritonFontFace& face = m_fonts[i];
		if(0 == lstrcmpiW(face.family, style.fontFamily))
		{
			INT d = abs(static_cast<INT>(face.weight) - static_cast<INT>(style.fontWeight)) + (face.fItalic != style.italic ? 1000 : 0);
			if(d <= distance)
			{
				distance = d;
				best = i;
			}
		}
	}
	if(m_pResources && best >= 0)
	{
		const TritonFontFace& face = m_fonts[best];
		WCHAR base[4096];
		PCWSTR resolved = m_base;
		if(ULONG_MAX != face.base &&
			MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, StringAt(face.base), -1, base, ARRAYSIZE(base)))
		{
			resolved = base;
		}
		sysint resource;
		Check(m_pResources->Fetch(StringAt(face.url), resolved, &resource));
		if(S_OK == hr)
		{
			style.fontResource = resource;
		}
	}
	hr = S_OK;

Cleanup:
	return hr;
}

bool CTritonCssSheet::ReadPaintPosition (PCSTR p, PCSTR end, UINT axis, TritonCssLength& length)
{
	const PCSTR start = axis ? "top" : "left";
	const PCSTR finish = axis ? "bottom" : "right";
	length.unit = CssPercent;
	if(IsWord(p, end, "center"))
	{
		length.value = 50.0f;
	}
	else if(IsWord(p, end, start))
	{
		length.value = 0.0f;
	}
	else if(IsWord(p, end, finish))
	{
		length.value = 100.0f;
	}
	else
	{
		return ReadPaintLength(p, end, length) && CssAuto != length.unit;
	}
	return true;
}

bool CTritonCssSheet::ReadPaintPair (PCSTR p, PCSTR end, TritonCssLength (&pair)[2], bool fPosition)
{
	SkipSpace(p, end);
	PCSTR split = FindDelimiter(p, end, " \t\r\n\f");
	PCSTR second = split;
	SkipSpace(second, end);
	if(fPosition)
	{
		TritonCssLength center = {50.0f, CssPercent};
		pair[0] = center;
		pair[1] = center;
		if(ReadPaintPosition(p, split, 0, pair[0]) &&
			(second == end || ReadPaintPosition(second, end, 1, pair[1])))
		{
			return true;
		}
		pair[0] = center;
		return ReadPaintPosition(p, split, 1, pair[1]) &&
			(second == end || ReadPaintPosition(second, end, 0, pair[0]));
	}
	pair[1].unit = CssAuto;
	return ReadPaintLength(p, split, pair[0]) && pair[0].value >= 0.0f &&
		(second == end || (ReadPaintLength(second, end, pair[1]) && pair[1].value >= 0.0f));
}

static bool ReadAngle (PCSTR p, PCSTR end, FLOAT& angle)
{
	if(!ReadNumber(p, end, angle))
	{
		return false;
	}
	if(IsWord(p, end, "turn"))
	{
		angle *= 360.0f;
	}
	else if(IsWord(p, end, "rad"))
	{
		angle *= 57.2957795f;
	}
	else if(IsWord(p, end, "grad"))
	{
		angle *= 0.9f;
	}
	else if(!IsWord(p, end, "deg"))
	{
		return false;
	}
	return true;
}

bool CTritonCssSheet::ReadGradientDirection (PCSTR p, PCSTR end, TritonBackgroundLayer& layer)
{
	layer.angle = 180.0f;
	if(TritonLinearGradient == layer.kind)
	{
		if(ReadAngle(p, end, layer.angle))
		{
			return true;
		}
		CHAR token[20];
		if(!ReadName(p, end, token, ARRAYSIZE(token)) || !Same(token, "to"))
		{
			return false;
		}
		while(SkipSpace(p, end) && p < end)
		{
			if(!ReadName(p, end, token, ARRAYSIZE(token)))
			{
				return false;
			}
			if(!layer.directionX && (Same(token, "left") || Same(token, "right")))
			{
				layer.directionX = Same(token, "left") ? -1 : 1;
			}
			else if(!layer.directionY && (Same(token, "top") || Same(token, "bottom")))
			{
				layer.directionY = Same(token, "top") ? -1 : 1;
			}
			else
			{
				return false;
			}
		}
		return p == end && (layer.directionX || layer.directionY);
	}
	UINT radii = 0;
	bool fRecognized = false;
	while(p < end)
	{
		PCSTR tokenEnd = FindDelimiter(p, end, " \t\r\n\f");
		if(IsWord(p, tokenEnd, "at"))
		{
			return ReadPaintPair(tokenEnd, end, layer.center, true);
		}
		if(IsWord(p, tokenEnd, "circle") || IsWord(p, tokenEnd, "ellipse"))
		{
			layer.fCircle = IsWord(p, tokenEnd, "circle");
		}
		else
		{
			static const PCSTR extents[] = {"farthest-corner", "closest-corner", "farthest-side", "closest-side"};
			DWORD extent;
			if(ReadKeyword(p, tokenEnd, extents, ARRAYSIZE(extents), extent))
			{
				layer.extent = static_cast<TritonRadialExtent>(extent);
			}
			else if(radii < 2 && ReadPaintLength(p, tokenEnd, layer.radius[radii]) &&
				layer.radius[radii].value >= 0.0f && CssAuto != layer.radius[radii].unit)
			{
				radii++;
				layer.extent = CssExplicitRadius;
				layer.fCircle = 1 == radii;
			}
			else
			{
				return false;
			}
		}
		fRecognized = true;
		p = tokenEnd;
		SkipSpace(p, end);
	}
	return fRecognized;
}

HRESULT CTritonCssSheet::ParseGradient (PCSTR p, PCSTR end, TritonBackgroundLayer& layer)
{
	HRESULT hr = S_OK;
	sysint start = m_stops.Length();
	bool fHeader = true;
	layer.angle = 180.0f;
	layer.center[0].unit = CssPercent;
	layer.center[0].value = 50.0f;
	layer.center[1] = layer.center[0];
	while(p < end)
	{
		SkipSpace(p, end);
		PCSTR next = FindDelimiter(p, end, ",");
		PCSTR colorEnd = FindDelimiter(p, next, " \t\r\n\f");
		TritonGradientStop stop = {{0.0f, CssAuto}, 0, IsWord(p, colorEnd, "currentcolor")};
		if(stop.fCurrentColor || ReadTritonCssColor(p, colorEnd, stop.color))
		{
			PCSTR position = colorEnd;
			SkipSpace(position, next);
			if(position < next)
			{
				PCSTR second = FindDelimiter(position, next, " \t\r\n\f");
				CheckIfIgnore(!ReadPaintLength(position, second, stop.position) || CssAuto == stop.position.unit, S_FALSE);
				Check(m_stops.Append(stop));
				SkipSpace(second, next);
				if(second != next)
				{
					CheckIfIgnore(!ReadPaintLength(second, next, stop.position) || CssAuto == stop.position.unit, S_FALSE);
					Check(m_stops.Append(stop));
				}
			}
			else
			{
				Check(m_stops.Append(stop));
			}
		}
		else
		{
			CheckIfIgnore(!fHeader || !ReadGradientDirection(p, next, layer), S_FALSE);
		}
		fHeader = false;
		p = next < end ? next + 1 : end;
		CheckIfIgnore(m_stops.Length() - start > 64, S_FALSE);
	}
	layer.stopStart = start;
	layer.stopCount = m_stops.Length() - start;
	CheckIfIgnore(layer.stopCount < 2, S_FALSE);

Cleanup:
	if(S_OK != hr)
	{
		m_stops.Truncate(start);
	}
	return hr;
}

HRESULT CTritonCssSheet::ParseBackgrounds (PCSTR p, PCSTR end, bool fShorthand, Declaration declaration, TArray<Declaration>& declarations)
{
	HRESULT hr = S_OK;
	sysint first = m_backgrounds.Length();
	sysint firstStop = m_stops.Length();
	Declaration base = declaration;
	base.property = CssBackgroundProperty;
	declaration.property = CssBackgroundImageProperty;
	if(CssValue == declaration.value.kind && !IsWord(p, end, "none"))
	{
		while(p < end)
		{
			SkipSpace(p, end);
			PCSTR next = FindDelimiter(p, end, ",");
			PCSTR token = p;
			CHAR url[4096];
			TritonBackgroundLayer layer = {TritonNoBackground};
			layer.image = -1;
			CHAR name[48];
			if(ReadCssUrl(token, next, url, ARRAYSIZE(url), false))
			{
				SkipSpace(token, next);
				CheckIfIgnore(token != next, S_FALSE);
				layer.kind = TritonBackgroundImage;
				Check(SaveString(url, &layer.urlOffset));
				Check(SaveBase(&layer.baseOffset));
			}
			else if(fShorthand && next == end && (ReadTritonCssColor(p, next, base.value.number) || IsWord(p, next, "currentcolor")))
			{
				if(IsWord(p, next, "currentcolor"))
				{
					base.value.kind = CssCurrentColor;
				}
				break;
			}
			else if(IsWord(p, next, "none"))
			{
				layer.kind = TritonNoBackground;
			}
			else
			{
				token = p;
				CheckIfIgnore(!ReadName(token, next, name, ARRAYSIZE(name)) || token == next || '(' != *token, S_FALSE);
				layer.fRepeat = Same(name, "repeating-linear-gradient") || Same(name, "repeating-radial-gradient");
				if(Same(name, "linear-gradient") || Same(name, "repeating-linear-gradient"))
				{
					layer.kind = TritonLinearGradient;
				}
				else if(Same(name, "radial-gradient") || Same(name, "repeating-radial-gradient"))
				{
					layer.kind = TritonRadialGradient;
				}
				CheckIfIgnore(TritonNoBackground == layer.kind, S_FALSE);
				PCSTR close = FindDelimiter(++token, next, ")");
				CheckIfIgnore(close == next, S_FALSE);
				Check(ParseGradient(token, close, layer));
				CheckIfIgnore(S_FALSE == hr, S_FALSE);
				token = close + 1;
				SkipSpace(token, next);
				CheckIfIgnore(token != next, S_FALSE);
			}
			Check(m_backgrounds.Append(layer));
			CheckIfIgnore(m_backgrounds.Length() - first > 16, S_FALSE);
			p = next < end ? next + 1 : end;
		}
	}
	declaration.value.number = first;
	declaration.value.count = m_backgrounds.Length() - first;
	Check(declarations.Append(declaration));
	if(fShorthand)
	{
		Check(declarations.Append(base));
		Declaration reset = {CssBackgroundPositionList, declaration.important, {declaration.value.kind}};
		for(UINT i = CssBackgroundPositionList; i <= CssBackgroundClipList; i++)
		{
			reset.property = static_cast<TritonCssProperty>(i);
			Check(declarations.Append(reset));
		}
	}

Cleanup:
	if(S_OK != hr)
	{
		m_backgrounds.Truncate(first);
		m_stops.Truncate(firstStop);
	}
	return hr;
}

HRESULT CTritonCssSheet::ParseBackgroundList (PCSTR p, PCSTR end, Declaration declaration, TArray<Declaration>& declarations)
{
	HRESULT hr;
	sysint start = m_layerValues.Length();
	if(CssValue == declaration.value.kind)
	{
		while(p < end)
		{
			PCSTR next = FindDelimiter(p, end, ",");
			TritonLayerValue value = {0};
			switch(declaration.property)
			{
			case CssBackgroundPositionList:
				CheckIfIgnore(!ReadPaintPair(p, next, value.lengths, true), S_FALSE);
				break;
			case CssBackgroundSizeList:
				if(IsWord(p, next, "cover") || IsWord(p, next, "contain"))
				{
					value.option = IsWord(p, next, "cover") ? CssBackgroundCover : CssBackgroundContain;
				}
				else
				{
					CheckIfIgnore(!ReadPaintPair(p, next, value.lengths, false), S_FALSE);
				}
				break;
			case CssBackgroundRepeatList:
				{
					const PCSTR keywords[] = {"repeat", "no-repeat", "repeat-x", "repeat-y"};
					if(!ReadKeyword(p, next, keywords, ARRAYSIZE(keywords), value.option))
					{
						PCSTR split = FindDelimiter(p, next, " \t\r\n\f");
						DWORD x;
						DWORD y;
						CheckIfIgnore(split == next || !ReadKeyword(p, split, keywords, 2, x) ||
							!ReadKeyword(split, next, keywords, 2, y), S_FALSE);
						value.option = x == y ? x : (x ? CssRepeatY : CssRepeatX);
					}
				}
				break;
			case CssBackgroundOriginList:
			case CssBackgroundClipList:
				{
					const PCSTR keywords[] = {"border-box", "padding-box", "content-box"};
					CheckIfIgnore(!ReadKeyword(p, next, keywords, ARRAYSIZE(keywords), value.option), S_FALSE);
				}
				break;
			}
			Check(m_layerValues.Append(value));
			CheckIfIgnore(m_layerValues.Length() - start > 16, S_FALSE);
			p = next == end ? end : next + 1;
			CheckIfIgnore(next < end && p == end, S_FALSE);
			SkipSpace(p, end);
		}
		CheckIfIgnore(m_layerValues.Length() == start, S_FALSE);
	}
	declaration.value.number = static_cast<UINT>(start);
	declaration.value.count = static_cast<UINT>(m_layerValues.Length() - start);
	hr = declarations.Append(declaration);

Cleanup:
	if(S_OK != hr)
	{
		m_layerValues.Truncate(start);
	}
	return hr;
}

HRESULT CTritonCssSheet::ResolveBackgrounds (const TritonComputedStyle& style)
{
	HRESULT hr = S_OK;
	if(m_pResources)
	{
		for(sysint i = style.backgroundFirst; i < style.backgroundFirst + style.backgroundCount; i++)
		{
			TritonBackgroundLayer& layer = m_backgrounds[i];
			if(TritonBackgroundImage == layer.kind && !layer.fResolved)
			{
				WCHAR base[4096];
				PCWSTR resolved = m_base;
				if(ULONG_MAX != layer.baseOffset &&
					MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, StringAt(layer.baseOffset), -1, base, ARRAYSIZE(base)))
				{
					resolved = base;
				}
				Check(m_pResources->Image(StringAt(layer.urlOffset), resolved, &layer.image));
				layer.fResolved = true;
			}
		}
	}
	hr = S_OK;

Cleanup:
	return hr;
}

VOID CTritonCssSheet::TakeBackgrounds (TArray<TritonBackgroundLayer>& backgrounds, TArray<TritonGradientStop>& stops)
{
	backgrounds.Swap(m_backgrounds);
	stops.Swap(m_stops);
}

bool CTritonCssSheet::ReadFlexValue (TritonCssProperty property, PCSTR p, PCSTR end, TritonCssLength& length, DWORD& number, bool fLegacy)
{
	static const PCSTR directions[] = {"row", "row-reverse", "column", "column-reverse"};
	static const PCSTR wrapping[] = {"nowrap", "wrap", "wrap-reverse"};
	static const PCSTR alignment[] = {"auto", "flex-start", "flex-end", "center", "stretch", "baseline", "space-between",
		"space-around", "space-evenly", "start", "end", "left", "right", "self-start", "self-end"};
	static const PCSTR sizes[] = {"content", "min-content", "max-content", "fit-content"};
	switch(property)
	{
	case CssFlexDirectionProperty:
		return ReadKeyword(p, end, directions, ARRAYSIZE(directions), number);
	case CssFlexWrapProperty:
		return ReadKeyword(p, end, wrapping, ARRAYSIZE(wrapping), number);
	case CssFlexGrowProperty:
	case CssFlexShrinkProperty:
		return ReadLength(p, end, length) && CssNumber == length.unit && length.value >= 0.0f;
	case CssOrderProperty:
		{
			SkipSpace(p, end);
			PCSTR first = p;
			if(p < end && ('+' == *p || '-' == *p))
			{
				p++;
			}
			PCSTR digits = p;
			while(p < end && IsDigit(*p))
			{
				p++;
			}
			return p != digits && IsCssSpaceRuleEnd(p, end) && ReadLength(first, end, length);
		}
	case CssFlexBasisProperty:
	case CssRowGap:
	case CssColumnGap:
		if(CssFlexBasisProperty == property && ReadKeyword(p, end, sizes, ARRAYSIZE(sizes), number))
		{
			length.unit = static_cast<TritonCssUnit>(CssContentSize + number);
			return true;
		}
		if(CssFlexBasisProperty != property && IsWord(p, end, "normal"))
		{
			length.unit = CssAuto;
			return true;
		}
		if(!ReadSize(p, end, length) || length.value < 0.0f || (CssAuto == length.unit && CssFlexBasisProperty != property))
		{
			return false;
		}
		if(CssNumber == length.unit)
		{
			length.unit = CssPixels;
			return 0.0f == length.value;
		}
		return true;
	default:
		if(IsWord(p, end, "normal"))
		{
			number = CssJustifyContentProperty == property ? FlexStart : FlexStretch;
			return true;
		}
		PCSTR first = FindDelimiter(p, end, " \t\r\n\f");
		if(IsWord(p, first, "first") && IsWord(first, end, "baseline"))
		{
			number = FlexBaseline;
			return CssAlignItemsProperty == property || CssAlignSelfProperty == property;
		}
		if(IsWord(p, first, "last") && IsWord(first, end, "baseline"))
		{
			number = FlexLastBaseline;
			return CssAlignItemsProperty == property || CssAlignSelfProperty == property;
		}
		if(fLegacy && IsWord(p, end, "justify"))
		{
			number = FlexSpaceBetween;
			return CssJustifyContentProperty == property || CssAlignContentProperty == property;
		}
		if(fLegacy && IsWord(p, end, "distribute"))
		{
			number = FlexSpaceAround;
			return CssJustifyContentProperty == property || CssAlignContentProperty == property;
		}
		if(!ReadKeyword(p, end, alignment, ARRAYSIZE(alignment), number))
		{
			return false;
		}
		if(fLegacy && (FlexLogicalStart == number || FlexLogicalEnd == number))
		{
			number = FlexLogicalStart == number ? FlexStart : FlexEnd;
		}
		if(CssAlignItemsProperty == property || CssAlignSelfProperty == property)
		{
			return (FlexAuto != number || CssAlignSelfProperty == property) &&
				!(number >= FlexSpaceBetween && number <= FlexSpaceEvenly) && FlexLeft != number && FlexRight != number;
		}
		return FlexAuto != number && FlexBaseline != number && FlexSelfStart != number && FlexSelfEnd != number &&
			(CssJustifyContentProperty == property || (FlexLeft != number && FlexRight != number));
	}
}

HRESULT CTritonCssSheet::ParseFlex (PCSTR name, PCSTR p, PCSTR end, const Declaration& declaration, TArray<Declaration>& declarations)
{
	static const PCSTR names[] = {"flex-direction", "flex-wrap", "justify-content", "align-items", "align-self", "align-content",
		"order", "flex-grow", "flex-shrink", "flex-basis", "row-gap", "column-gap"};
	static const PCSTR aliases[] = {"-ms-flex-direction", "-ms-flex-wrap", "-ms-flex-pack", "-ms-flex-align", "-ms-flex-item-align",
		"-ms-flex-line-pack", "-ms-flex-order", "-ms-flex-positive", "-ms-flex-negative", "-ms-flex-preferred-size", "grid-row-gap", "grid-column-gap"};
	HRESULT hr = S_OK;
	Declaration parts[3] = {declaration, declaration, declaration};
	UINT count = 1;
	bool fLonghand = false;
	bool fLegacy = false;
	C_ASSERT(ARRAYSIZE(names) == CssCursorProperty - CssFlexDirectionProperty);
	C_ASSERT(ARRAYSIZE(aliases) == ARRAYSIZE(names));
	for(UINT i = 0; i < ARRAYSIZE(names); i++)
	{
		fLegacy = Same(name, aliases[i]);
		if(fLegacy || Same(name, names[i]))
		{
			parts[0].property = static_cast<TritonCssProperty>(CssFlexDirectionProperty + i);
			fLonghand = true;
			break;
		}
	}
	if(fLonghand)
	{
		CheckIfIgnore(CssValue == declaration.value.kind && !ReadFlexValue(parts[0].property, p, end,
			parts[0].value.length, parts[0].value.number, fLegacy), S_FALSE);
	}
	else if(Same(name, "flex") || Same(name, "-ms-flex"))
	{
		count = 3;
		parts[0].property = CssFlexGrowProperty;
		parts[1].property = CssFlexShrinkProperty;
		parts[2].property = CssFlexBasisProperty;
		if(CssValue == declaration.value.kind)
		{
			bool fNone = IsWord(p, end, "none");
			parts[0].value.length.value = fNone ? 0.0f : 1.0f;
			parts[1].value.length.value = fNone ? 0.0f : 1.0f;
			if(!fNone && !IsWord(p, end, "auto"))
			{
				// Match the browser shorthand default of 0% when a basis is omitted.
				parts[2].value.length.unit = CssPercent;
				UINT factors = 0;
				bool fBasis = false;
				while(p < end)
				{
					PCSTR next = FindDelimiter(p, end, " \t\r\n\f");
					TritonCssLength length;
					DWORD number;
					if(factors < 2 && ReadFlexValue(CssFlexGrowProperty, p, next, length, number, false))
					{
						CheckIfIgnore(fBasis && factors, S_FALSE);
						parts[factors++].value.length = length;
					}
					else
					{
						CheckIfIgnore(fBasis || !ReadFlexValue(CssFlexBasisProperty, p, next, length, number, false), S_FALSE);
						parts[2].value.length = length;
						fBasis = true;
					}
					p = next;
					SkipSpace(p, end);
				}
			}
		}
	}
	else if(Same(name, "flex-flow") || Same(name, "-ms-flex-flow") || Same(name, "gap") || Same(name, "grid-gap"))
	{
		count = 2;
		bool fFlow = Same(name, "flex-flow") || Same(name, "-ms-flex-flow");
		parts[0].property = fFlow ? CssFlexDirectionProperty : CssRowGap;
		parts[1].property = fFlow ? CssFlexWrapProperty : CssColumnGap;
		if(CssValue == declaration.value.kind)
		{
			bool seen[2] = {false, false};
			for(UINT n = 0; p < end; n++)
			{
				PCSTR next = FindDelimiter(p, end, " \t\r\n\f");
				UINT i = 0;
				for(; i < 2; i++)
				{
					if(!seen[i] && (fFlow || i == n) && ReadFlexValue(parts[i].property, p, next,
						parts[i].value.length, parts[i].value.number, false))
					{
						seen[i] = true;
						break;
					}
				}
				CheckIfIgnore(i == 2, S_FALSE);
				p = next;
				SkipSpace(p, end);
			}
			if(!fFlow && !seen[1])
			{
				parts[1].value = parts[0].value;
			}
		}
	}
	else
	{
		hr = S_FALSE;
		goto Cleanup;
	}
	for(UINT i = 0; i < count; i++)
	{
		Check(declarations.Append(parts[i]));
	}

Cleanup:
	return hr;
}

HRESULT CTritonCssSheet::ParseGenerated (PCSTR p, PCSTR end, Value& value)
{
	HRESULT hr = S_OK;
	sysint first = m_generated.Length();
	if(IsWord(p, end, "none") || IsWord(p, end, "normal"))
	{
		goto Cleanup;
	}
	while(p < end)
	{
		GeneratedPart part = {GeneratedPart::Text, 0};
		CHAR text[512];
		bool quoted = '\'' == *p || '"' == *p;
		CheckIfIgnore(!ReadName(p, end, text, ARRAYSIZE(text)), S_FALSE);
		if(!quoted)
		{
			CheckIfIgnore(p == end || '(' != *p++, S_FALSE);
			if(Same(text, "counter"))
			{
				part.kind = GeneratedPart::Counter;
			}
			else if(Same(text, "attr"))
			{
				part.kind = GeneratedPart::Attribute;
			}
			else
			{
				CheckIfIgnore(true, S_FALSE);
			}
			SkipSpace(p, end);
			CheckIfIgnore(!ReadName(p, end, text, ARRAYSIZE(text)), S_FALSE);
			if(GeneratedPart::Attribute == part.kind)
				ObserveAttribute(text);
			SkipSpace(p, end);
			CheckIfIgnore(p == end || ')' != *p++, S_FALSE);
		}
		Check(SaveString(text, &part.data));
		Check(m_generated.Append(part));
		CheckIfIgnore(m_generated.Length() - first > 32, S_FALSE);
		SkipSpace(p, end);
	}
	value.number = static_cast<UINT>(first);
	value.count = static_cast<UINT>(m_generated.Length() - first);

Cleanup:
	if(S_OK != hr)
	{
		m_generated.Truncate(first);
	}
	return hr;
}

HRESULT CTritonCssSheet::ParseValue (PCSTR pcszName, PCSTR p, PCSTR end, bool fImportant, TArray<Declaration>& declarations)
{
	HRESULT hr = S_OK;
	static const PCSTR names[] = {"display", "color", "background-color", "font-size", "font-family",
		"font-weight", "font-style", "text-decoration", "white-space", "text-align", "line-height", "direction",
		"width", "height", "box-sizing", "overflow-x", "overflow-y", "list-style-type",
		"margin-top", "margin-right", "margin-bottom", "margin-left",
		"padding-top", "padding-right", "padding-bottom", "padding-left",
		"border-top-width", "border-right-width", "border-bottom-width", "border-left-width",
		"border-top-color", "border-right-color", "border-bottom-color", "border-left-color",
		"border-top-style", "border-right-style", "border-bottom-style", "border-left-style",
		"table-layout", "vertical-align", "caption-side", "border-collapse", "min-width", "max-width", "min-height", "max-height",
		"float", "clear", "position", "top", "right", "bottom", "left", "z-index",
		"background-image", "background-repeat", "border-radius", "opacity",
		NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL};
	static const PCSTR displays[] = {"inline", "block", "none", "list-item", "table", "inline-table", "table-row-group",
		"table-header-group", "table-footer-group", "table-row", "table-cell", "table-column-group", "table-column", "table-caption",
		"inline-block", "flex", "inline-flex", "grid", "inline-grid"};
	static const PCSTR tableLayouts[] = {"auto", "fixed"};
	static const PCSTR verticalAlignments[] = {"baseline", "top", "middle", "bottom", "sub", "super"};
	static const PCSTR captionSides[] = {"top", "bottom"};
	static const PCSTR spaces[] = {"normal", "nowrap", "pre", "pre-wrap", "pre-line"};
	static const PCSTR alignments[] = {"start", "left", "right", "center", "justify"};
	static const PCSTR lists[] = {"disc", "decimal", "none"};
	static const PCSTR overflow[] = {"visible", "hidden", "auto", "scroll"};
	static const PCSTR sizing[] = {"content-box", "border-box"};
	static const PCSTR direction[] = {"ltr", "rtl"};
	static const PCSTR fontStyle[] = {"normal", "italic", "oblique"};
	static const PCSTR borders[] = {"none", "inset", "groove", "outset", "ridge", "dotted", "dashed", "solid", "double", "hidden"};
	static const PCSTR borderModels[] = {"separate", "collapse"};
	static const PCSTR sidesToClear[] = {"none", "left", "right", "both"};
	static const PCSTR positions[] = {"static", "relative", "absolute", "fixed"};
	static const PCSTR cursors[] = {"auto", "default", "pointer", "text", "crosshair", "move", "wait", "progress", "help", "not-allowed"};
	static const PCSTR backgroundRepeat[] = {"repeat", "no-repeat", "repeat-x", "repeat-y"};
	C_ASSERT(ARRAYSIZE(names) == CssFlexDirectionProperty);

	Declaration declaration = {CssDisplayProperty, fImportant, {CssValue}};
	SkipSpace(p, end);
	CheckIfIgnore(p == end, S_FALSE);
	if(IsWord(p, end, "inherit"))
	{
		declaration.value.kind = CssInherit;
	}
	else if(IsWord(p, end, "initial"))
	{
		declaration.value.kind = CssInitial;
	}
	else if(IsWord(p, end, "unset"))
	{
		declaration.value.kind = CssUnset;
	}
	if(Same(pcszName, "grid-template-columns") || Same(pcszName, "grid-template-rows") || Same(pcszName, "grid-column"))
	{
		declaration.property = Same(pcszName, "grid-column") ? CssGridColumn :
			(Same(pcszName, "grid-template-rows") ? CssGridRows : CssGridColumns);
		CheckIfIgnore(CssValue == declaration.value.kind && !ReadGrid(p, end, declaration), S_FALSE);
		Check(declarations.Append(declaration));
		goto Cleanup;
	}
	if(Same(pcszName, "overflow"))
	{
		// Expand before cascading so longhands compete independently, including !important.
		Declaration vertical = declaration;
		if(CssValue == declaration.value.kind)
		{
			PCSTR split = FindDelimiter(p, end, " \t\r\n\f");
			CheckIfIgnore(!ReadKeyword(p, split, overflow, ARRAYSIZE(overflow), declaration.value.number), S_FALSE);
			SkipSpace(split, end);
			vertical.value.number = declaration.value.number;
			if(split < end)
			{
				CheckIfIgnore(!ReadKeyword(split, end, overflow, ARRAYSIZE(overflow), vertical.value.number), S_FALSE);
			}
		}
		declaration.property = CssOverflowProperty;
		vertical.property = CssOverflowYProperty;
		Check(declarations.Append(declaration));
		Check(declarations.Append(vertical));
		goto Cleanup;
	}
	if(Same(pcszName, "size") && CssPrint == m_media)
	{
		FLOAT width;
		FLOAT height;
		DWORD orientation;
		CheckIfIgnore(!ReadPageSize(p, end, width, height, orientation), S_FALSE);
		declaration.property = CssPageWidth;
		declaration.value.length.value = width;
		Check(declarations.Append(declaration));
		declaration.property = CssPageHeight;
		declaration.value.length.value = height;
		Check(declarations.Append(declaration));
		declaration.property = CssPageOrientation;
		declaration.value.number = orientation;
		Check(declarations.Append(declaration));
		goto Cleanup;
	}
	if(Same(pcszName, "break-before") || Same(pcszName, "page-break-before"))
	{
		declaration.property = CssBreakBefore;
	}
	else if(Same(pcszName, "break-after") || Same(pcszName, "page-break-after"))
	{
		declaration.property = CssBreakAfter;
	}
	else if(Same(pcszName, "break-inside") || Same(pcszName, "page-break-inside"))
	{
		declaration.property = CssBreakInside;
	}
	if(declaration.property >= CssBreakBefore && declaration.property <= CssBreakInside)
	{
		static const PCSTR breaks[] = {"auto", "avoid", "page", "left", "right", "always", "avoid-page"};
		if(CssValue == declaration.value.kind)
		{
			CheckIfIgnore(!ReadKeyword(p, end, breaks, ARRAYSIZE(breaks), declaration.value.number), S_FALSE);
			if(5 == declaration.value.number)
			{
				declaration.value.number = PageBreakPage;
			}
			else if(6 == declaration.value.number)
			{
				declaration.value.number = PageBreakAvoid;
			}
			CheckIfIgnore(CssBreakInside == declaration.property && declaration.value.number > PageBreakAvoid, S_FALSE);
		}
		Check(declarations.Append(declaration));
		goto Cleanup;
	}
	if(Same(pcszName, "widows") || Same(pcszName, "orphans"))
	{
		declaration.property = Same(pcszName, "widows") ? CssWidows : CssOrphans;
		if(CssValue == declaration.value.kind)
		{
			CheckIfIgnore(!ReadLength(p, end, declaration.value.length) || CssNumber != declaration.value.length.unit ||
				declaration.value.length.value < 1.0f || declaration.value.length.value > 65535.0f, S_FALSE);
			declaration.value.number = static_cast<DWORD>(declaration.value.length.value);
			CheckIfIgnore(declaration.value.number != declaration.value.length.value, S_FALSE);
		}
		Check(declarations.Append(declaration));
		goto Cleanup;
	}
	Check(ParseFlex(pcszName, p, end, declaration, declarations));
	if(S_OK == hr)
	{
		goto Cleanup;
	}
	if(Same(pcszName, "font"))
	{
		hr = ParseFont(p, end, declaration, declarations);
		goto Cleanup;
	}
	if(Same(pcszName, "background") || Same(pcszName, "background-image"))
	{
		hr = ParseBackgrounds(p, end, Same(pcszName, "background"), declaration, declarations);
		goto Cleanup;
	}
	if(Same(pcszName, "box-shadow"))
	{
		TritonCssLength offsets[4] = {{0.0f, CssAuto}, {0.0f, CssPixels}, {0.0f, CssPixels}, {0.0f, CssPixels}};
		DWORD color = 0;
		bool fColor = false;
		bool fShadow = CssValue == declaration.value.kind && !IsWord(p, end, "none");
		if(fShadow)
		{
			UINT count = 0;
			while(p < end)
			{
				PCSTR next = FindDelimiter(p, end, " \t\r\n\f");
				if(count < 4 && ReadPaintLength(p, next, offsets[count]) && CssAuto != offsets[count].unit &&
					CssPercent != offsets[count].unit)
				{
					count++;
				}
				else
				{
					CheckIfIgnore(fColor || !ReadTritonCssColor(p, next, color), S_FALSE);
					fColor = true;
				}
				p = next;
				SkipSpace(p, end);
			}
			CheckIfIgnore(count < 2 || offsets[2].value < 0.0f, S_FALSE);
		}
		for(UINT i = 0; i < 4; i++)
		{
			declaration.property = static_cast<TritonCssProperty>(CssShadowX + i);
			declaration.value.length = offsets[i];
			Check(declarations.Append(declaration));
		}
		declaration.property = CssShadowColor;
		declaration.value.number = color;
		declaration.value.count = fShadow && !fColor;
		Check(declarations.Append(declaration));
		goto Cleanup;
	}
	if(Same(pcszName, "background-position") || Same(pcszName, "background-size") || Same(pcszName, "background-repeat") ||
		Same(pcszName, "background-origin") || Same(pcszName, "background-clip"))
	{
		declaration.property = Same(pcszName, "background-position") ? CssBackgroundPositionList :
			(Same(pcszName, "background-size") ? CssBackgroundSizeList :
				(Same(pcszName, "background-repeat") ? CssBackgroundRepeatList :
					(Same(pcszName, "background-origin") ? CssBackgroundOriginList : CssBackgroundClipList)));
		return ParseBackgroundList(p, end, declaration, declarations);
	}
	if(Same(pcszName, "transform-origin"))
	{
		TritonCssLength pair[2] = {{0.0f, CssAuto}, {0.0f, CssAuto}};
		CheckIfIgnore(CssValue == declaration.value.kind && !ReadPaintPair(p, end, pair, true), S_FALSE);
		for(UINT axis = 0; axis < 2; axis++)
		{
			declaration.property = static_cast<TritonCssProperty>(CssTransformOriginX + axis);
			declaration.value.length = pair[axis];
			Check(declarations.Append(declaration));
		}
		goto Cleanup;
	}
	if(Same(pcszName, "transform"))
	{
		TritonCssAffine affine = {{1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f}, false};
		if(CssValue == declaration.value.kind && !IsWord(p, end, "none"))
		{
			UINT terms = 0;
			do
			{
				TritonCssLength pair[2] = {{0.0f, CssPixels}, {0.0f, CssPixels}};
				TritonCssAffine next = {{1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f}, true};
				CHAR name[32];
				CheckIfIgnore(++terms > 32 || !ReadName(p, end, name, ARRAYSIZE(name)) || p == end || '(' != *p, S_FALSE);
				PCSTR part = ++p;
				PCSTR close = FindDelimiter(part, end, ")");
				CheckIfIgnore(close == end, S_FALSE);
				SkipSpace(part, close);
				if(Same(name, "translate"))
				{
					PCSTR comma = FindDelimiter(part, close, ",");
					if(comma == close)
					{
						PCSTR split = FindDelimiter(part, close, " \t\r\n\f");
						PCSTR second = split;
						SkipSpace(second, close);
						CheckIfIgnore(!ReadPaintLength(part, split, pair[0]) ||
							(second != close && !ReadPaintLength(second, close, pair[1])), S_FALSE);
					}
					else
					{
						CheckIfIgnore(!ReadPaintLength(part, comma, pair[0]) ||
							!ReadPaintLength(comma + 1, close, pair[1]), S_FALSE);
					}
				}
				else if(Same(name, "translatex") || Same(name, "translatey"))
				{
					CheckIfIgnore(!ReadPaintLength(part, close, pair[Same(name, "translatey") ? 1 : 0]), S_FALSE);
				}
				else if(Same(name, "rotate") || Same(name, "skewx") || Same(name, "skewy"))
				{
					FLOAT angle;
					if(!ReadAngle(part, close, angle))
					{
						CheckIfIgnore(!ReadNumber(part, close, angle) || angle || !IsCssSpaceRuleEnd(part, close), S_FALSE);
					}
					angle *= 0.0174532925199433f;
					if(Same(name, "rotate"))
					{
						next.m[0] = cosf(angle);
						next.m[3] = next.m[0];
						next.m[1] = sinf(angle);
						next.m[2] = -next.m[1];
					}
					else
					{
						next.m[Same(name, "skewx") ? 2 : 1] = tanf(angle);
					}
				}
				else if(Same(name, "scale") || Same(name, "scalex") || Same(name, "scaley") || Same(name, "matrix"))
				{
					bool matrix = Same(name, "matrix");
					FLOAT values[6];
					UINT count = 0;
					for(;;)
					{
						SkipSpace(part, close);
						CheckIfIgnore(count == ARRAYSIZE(values) || !ReadNumber(part, close, values[count]), S_FALSE);
						count++;
						SkipSpace(part, close);
						if(part == close)
						{
							break;
						}
						CheckIfIgnore(',' != *part++, S_FALSE);
					}
					if(matrix)
					{
						CheckIfIgnore(count != 6, S_FALSE);
						CopyMemory(next.m, values, sizeof(values));
					}
					else if(Same(name, "scale"))
					{
						CheckIfIgnore(count > 2, S_FALSE);
						next.m[0] = values[0];
						next.m[3] = count == 2 ? values[1] : values[0];
					}
					else
					{
						CheckIfIgnore(count != 1, S_FALSE);
						next.m[Same(name, "scalex") ? 0 : 3] = values[0];
					}
				}
				else
				{
					hr = S_FALSE;
					goto Cleanup;
				}
				for(UINT axis = 0; axis < 2; axis++)
				{
					switch(pair[axis].unit)
					{
					case CssPixels:
						next.m[4 + axis] += pair[axis].value;
						break;
					case CssEm:
						next.relative[TritonCssAffine::Em][axis] = pair[axis].value;
						break;
					case CssRem:
						next.relative[TritonCssAffine::Rem][axis] = pair[axis].value;
						break;
					case CssPercent:
						next.relative[axis][axis] = pair[axis].value * 0.01f;
						break;
					default:
						hr = S_FALSE;
						goto Cleanup;
					}
				}
				TritonCssAffine combined = affine;
				const FLOAT* m = affine.m;
				const FLOAT* n = next.m;
				for(UINT axis = 0; axis < 2; axis++)
				{
					combined.m[axis] = n[0] * m[axis] + n[1] * m[2 + axis];
					combined.m[2 + axis] = n[2] * m[axis] + n[3] * m[2 + axis];
					combined.m[4 + axis] += n[4] * m[axis] + n[5] * m[2 + axis];
					CheckIfIgnore(!(fabsf(combined.m[axis]) <= 1.0e9f && fabsf(combined.m[2 + axis]) <= 1.0e9f &&
						fabsf(combined.m[4 + axis]) <= 1.0e9f), S_FALSE);
					for(UINT i = 0; i < TritonCssAffine::ReferenceCount; i++)
					{
						combined.relative[i][axis] += next.relative[i][0] * m[axis] + next.relative[i][1] * m[2 + axis];
						CheckIfIgnore(!(fabsf(combined.relative[i][axis]) <= 1.0e9f), S_FALSE);
					}
				}
				combined.active = true;
				affine = combined;
				p = close + 1;
				SkipSpace(p, end);
			} while(p < end);
		}
		declaration.property = CssAffineProperty;
		if(affine.active)
		{
			Check(m_transforms.Append(affine));
			declaration.value.number = static_cast<UINT>(m_transforms.Length());
		}
		Check(declarations.Append(declaration));
		goto Cleanup;
	}
	if(Same(pcszName, "border-spacing"))
	{
		Declaration vertical = declaration;
		declaration.property = CssSpacingX;
		vertical.property = CssSpacingY;
		if(CssValue == declaration.value.kind)
		{
			PCSTR next = FindDelimiter(p, end, " \t\r\n\f");
			CheckIfIgnore(!ReadLength(p, next, declaration.value.length), S_FALSE);
			p = next;
			SkipSpace(p, end);
			vertical.value.length = declaration.value.length;
			if(p != end)
			{
				CheckIfIgnore(!ReadLength(p, end, vertical.value.length), S_FALSE);
			}
			const TritonCssLength lengths[] = {declaration.value.length, vertical.value.length};
			for(UINT i = 0; i < ARRAYSIZE(lengths); i++)
			{
				const TritonCssLength& length = lengths[i];
				CheckIfIgnore(length.value < 0.0f || CssPercent == length.unit || CssAuto == length.unit ||
					(CssNumber == length.unit && length.value != 0.0f), S_FALSE);
			}
		}
		Check(declarations.Append(declaration));
		Check(declarations.Append(vertical));
		goto Cleanup;
	}

	// Expand shorthands before assigning ranks so a later longhand can win on one side.
	TritonCssProperty first = CssPropertyCount;
	if(Same(pcszName, "margin"))
	{
		first = CssMarginTop;
	}
	else if(Same(pcszName, "padding"))
	{
		first = CssPaddingTop;
	}
	else if(Same(pcszName, "border-width"))
	{
		first = CssBorderTopWidth;
	}
	else if(Same(pcszName, "border-color"))
	{
		first = CssBorderTopColor;
	}
	else if(Same(pcszName, "border-style"))
	{
		first = CssBorderTopStyle;
	}
	if(CssPropertyCount != first)
	{
		TArray<Declaration> aValues;
		if(CssValue != declaration.value.kind)
		{
			Check(aValues.Append(declaration));
		}
		else
		{
			while(p < end && aValues.Length() < 4)
			{
				PCSTR e = FindDelimiter(p, end, " \t\r\n\f");
				Check(ParseValue(names[first], p, e, fImportant, aValues));
				CheckIfIgnore(S_FALSE == hr, S_FALSE);
				p = e;
				SkipSpace(p, end);
			}
		}
		CheckIfIgnore(!aValues.Length() || (CssValue == declaration.value.kind && p != end), S_FALSE);
		for(UINT side = 0; side < 4; side++)
		{
			sysint n = static_cast<sysint>(side) < aValues.Length() ? side : (1 == aValues.Length() ? 0 : side % 2);
			declaration.value = aValues[n].value;
			declaration.property = static_cast<TritonCssProperty>(first + side);
			Check(declarations.Append(declaration));
		}
		goto Cleanup;
	}
	static const PCSTR sides[] = {"border-top", "border-right", "border-bottom", "border-left"};
	DWORD onlySide;
	bool fSide = ReadKeyword(pcszName, pcszName + TStrLenChecked(pcszName), sides, ARRAYSIZE(sides), onlySide);
	bool fOutline = Same(pcszName, "outline");
	if(fSide || fOutline || Same(pcszName, "border"))
	{
		Declaration parts[3] = {declaration, declaration, declaration};
		const TritonCssProperty properties[] = {CssBorderTopWidth, CssBorderTopStyle, CssBorderTopColor};
		parts[0].value.length.value = 3.0f;
		parts[0].value.length.unit = CssPixels;
		if(CssValue == declaration.value.kind)
		{
			DWORD seen = 0;
			parts[2].value.kind = CssCurrentColor;
			while(p < end)
			{
				PCSTR e = FindDelimiter(p, end, " \t\r\n\f");
				UINT i;
				for(i = 0; i < ARRAYSIZE(properties); i++)
				{
					TArray<Declaration> aValue;
					Check(ParseValue(names[properties[i]], p, e, fImportant, aValue));
					if(S_OK == hr && CssInherit != aValue[0].value.kind && CssInitial != aValue[0].value.kind &&
						CssUnset != aValue[0].value.kind)
					{
						CheckIfIgnore(seen & (1 << i), S_FALSE);
						seen |= 1 << i;
						parts[i].value = aValue[0].value;
						break;
					}
				}
				CheckIfIgnore(i == ARRAYSIZE(properties), S_FALSE);
				p = e;
				SkipSpace(p, end);
			}
		}
		for(UINT i = 0; i < ARRAYSIZE(properties); i++)
		{
			for(UINT side = fSide ? onlySide : 0; side < (fSide ? onlySide + 1 : fOutline ? 1 : 4); side++)
			{
				parts[i].property = static_cast<TritonCssProperty>(fOutline ? CssOutlineWidth + i : properties[i] + side);
				Check(declarations.Append(parts[i]));
			}
		}
		goto Cleanup;
	}
	UINT index;
	const PCSTR extra[] = {"cursor", "content", "counter-reset", "counter-increment", "visibility", "writing-mode", "text-orientation",
		"content-visibility", "appearance", "accent-color", "outline-width", "outline-style", "outline-color", "pointer-events"};
	for(index = 0; index < ARRAYSIZE(extra) && !Same(pcszName, extra[index]); index++)
	{
	}
	if(index < ARRAYSIZE(extra))
	{
		index += CssCursorProperty;
	}
	else
	{
		for(index = 0; index < CssSpacingX && !Same(pcszName, names[index]); index++)
		{
		}
		CheckIfIgnore(index == CssSpacingX, S_FALSE);
	}
	declaration.property = static_cast<TritonCssProperty>(index);
	if(CssValue == declaration.value.kind)
	{
		Value& value = declaration.value;
		bool fValid = false;
		switch(declaration.property)
		{
		case CssDisplayProperty:
			fValid = ReadKeyword(p, end, displays, ARRAYSIZE(displays), value.number);
			if(IsWord(p, end, "-ms-flexbox") || IsWord(p, end, "-ms-inline-flexbox"))
			{
				fValid = true;
				value.number = IsWord(p, end, "-ms-flexbox") ? CssFlex : CssInlineFlex;
			}
			break;
		case CssTableLayoutProperty:
			fValid = ReadKeyword(p, end, tableLayouts, ARRAYSIZE(tableLayouts), value.number);
			break;
		case CssVerticalAlignProperty:
			fValid = ReadKeyword(p, end, verticalAlignments, ARRAYSIZE(verticalAlignments), value.number);
			break;
		case CssCaptionSideProperty:
			fValid = ReadKeyword(p, end, captionSides, ARRAYSIZE(captionSides), value.number);
			break;
		case CssBorderCollapseProperty:
			fValid = ReadKeyword(p, end, borderModels, ARRAYSIZE(borderModels), value.number);
			break;
		case CssFloatProperty:
			fValid = ReadKeyword(p, end, sidesToClear, 3, value.number);
			break;
		case CssClearProperty:
			fValid = ReadKeyword(p, end, sidesToClear, ARRAYSIZE(sidesToClear), value.number);
			break;
		case CssPositionProperty:
			fValid = ReadKeyword(p, end, positions, ARRAYSIZE(positions), value.number);
			break;
		case CssCursorProperty:
			fValid = ReadKeyword(p, end, cursors, ARRAYSIZE(cursors), value.number);
			break;
		case CssPointerEventsProperty:
			value.number = IsWord(p, end, "none");
			fValid = value.number || IsWord(p, end, "auto");
			break;
		case CssWritingModeProperty:
			{
				const PCSTR modes[] = {"horizontal-tb", "vertical-rl", "vertical-lr"};
				fValid = ReadKeyword(p, end, modes, ARRAYSIZE(modes), value.number);
			}
			break;
		case CssTextOrientationProperty:
			value.number = IsWord(p, end, "upright");
			fValid = value.number || IsWord(p, end, "mixed");
			break;
		case CssVisibilityProperty:
			value.number = IsWord(p, end, "collapse") ? 1 : (IsWord(p, end, "hidden") ? 2 : 0);
			fValid = value.number || IsWord(p, end, "visible");
			break;
		case CssContentVisibilityProperty:
			value.number = IsWord(p, end, "hidden");
			fValid = value.number || IsWord(p, end, "visible") || IsWord(p, end, "auto");
			break;
		case CssAppearanceProperty:
			value.number = IsWord(p, end, "none");
			fValid = value.number || IsWord(p, end, "auto");
			break;
		case CssOutlineWidth:
			Check(ParseValue("border-top-width", p, end, fImportant, declarations));
			if(S_OK == hr)
			{
				declarations[declarations.Length() - 1].property = CssOutlineWidth;
			}
			goto Cleanup;
		case CssContentProperty:
			Check(ParseGenerated(p, end, value));
			fValid = S_OK == hr;
			break;
		case CssCounterResetProperty:
		case CssCounterIncrementProperty:
			if(IsWord(p, end, "none"))
			{
				fValid = true;
			}
			else
			{
				CHAR name[256];
				CheckIfIgnore(!ReadName(p, end, name, ARRAYSIZE(name)), S_FALSE);
				SkipSpace(p, end);
				value.length.value = CssCounterResetProperty == index ? 0.0f : 1.0f;
				if(p < end)
				{
					CheckIfIgnore(!ReadNumber(p, end, value.length.value), S_FALSE);
					SkipSpace(p, end);
				}
				CheckIfIgnore(p < end || value.length.value != static_cast<INT>(value.length.value), S_FALSE);
				Check(SaveString(name, &value.number));
				value.number++;
				fValid = true;
			}
			break;
		case CssBackgroundRepeatProperty:
			fValid = ReadKeyword(p, end, backgroundRepeat, ARRAYSIZE(backgroundRepeat), value.number);
			break;
		case CssOpacityProperty:
			fValid = ReadNumber(p, end, value.length.value);
			if(fValid && p < end && '%' == *p)
			{
				value.length.value *= 0.01f;
				p++;
			}
			SkipSpace(p, end);
			fValid = fValid && p == end;
			break;
		case CssZIndexProperty:
			if(IsWord(p, end, "auto"))
			{
				fValid = true;
			}
			else if(ReadLength(p, end, value.length) && CssNumber == value.length.unit)
			{
				INT n = static_cast<INT>(value.length.value);
				fValid = static_cast<FLOAT>(n) == value.length.value;
				value.number = static_cast<DWORD>(n);
				value.count = 1;
			}
			break;
		case CssWhiteSpaceProperty:
			fValid = ReadKeyword(p, end, spaces, ARRAYSIZE(spaces), value.number);
			break;
		case CssAlignmentProperty:
			fValid = ReadKeyword(p, end, alignments, ARRAYSIZE(alignments), value.number);
			break;
		case CssListProperty:
			fValid = ReadKeyword(p, end, lists, ARRAYSIZE(lists), value.number);
			break;
		case CssOverflowProperty:
		case CssOverflowYProperty:
			fValid = ReadKeyword(p, end, overflow, ARRAYSIZE(overflow), value.number);
			break;
		case CssBoxSizingProperty:
			fValid = ReadKeyword(p, end, sizing, ARRAYSIZE(sizing), value.number);
			break;
		case CssDirectionProperty:
			fValid = ReadKeyword(p, end, direction, ARRAYSIZE(direction), value.number);
			break;
		case CssFontStyleProperty:
			fValid = ReadKeyword(p, end, fontStyle, ARRAYSIZE(fontStyle), value.number);
			break;
		case CssBorderTopStyle:
		case CssBorderRightStyle:
		case CssBorderBottomStyle:
		case CssBorderLeftStyle:
		case CssOutlineStyle:
			fValid = ReadKeyword(p, end, borders, ARRAYSIZE(borders), value.number);
			break;
		case CssColorProperty:
		case CssBackgroundProperty:
		case CssBorderTopColor:
		case CssBorderRightColor:
		case CssBorderBottomColor:
		case CssBorderLeftColor:
		case CssOutlineColor:
		case CssAccentProperty:
			if(IsWord(p, end, "currentcolor"))
			{
				value.kind = CssCurrentColor;
				fValid = true;
			}
			else if(CssAccentProperty == index && IsWord(p, end, "auto"))
			{
				value.kind = CssInitial;
				fValid = true;
			}
			else
			{
				fValid = ReadTritonCssColor(p, end, value.number);
			}
			break;
		case CssFontFamilyProperty:
			{
				CHAR szFamily[128];
				if(ReadFamily(p, end, szFamily, ARRAYSIZE(szFamily)))
				{
					INT cch = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, szFamily, -1, NULL, 0);
					fValid = cch > 0 && cch <= 48;
				}
				if(fValid)
				{
					Check(SaveString(szFamily, &value.number));
				}
			}
			break;
		case CssFontWeightProperty:
			{
				static const PCSTR weights[] = {"normal", "bold", "bolder", "lighter"};
				static const DWORD values[] = {400, 700, 1000, 1001};
				DWORD n;
				if(ReadKeyword(p, end, weights, ARRAYSIZE(weights), n))
				{
					value.number = values[n];
					fValid = true;
				}
				else if(ReadLength(p, end, value.length) && CssNumber == value.length.unit &&
					value.length.value >= 1.0f && value.length.value <= 999.0f)
				{
					value.number = static_cast<DWORD>(value.length.value);
					fValid = true;
				}
			}
			break;
		case CssDecorationProperty:
			fValid = IsWord(p, end, "none");
			while(!fValid && p < end && value.number < 3)
			{
				CHAR szWord[40];
				if(!ReadName(p, end, szWord, ARRAYSIZE(szWord)))
				{
					break;
				}
				DWORD flag = Same(szWord, "underline") ? 1 : (Same(szWord, "line-through") ? 2 : 0);
				if(!flag || (value.number & flag))
				{
					break;
				}
				value.number |= flag;
				SkipSpace(p, end);
				fValid = p == end;
			}
			break;
		default:
			fValid = ReadSize(p, end, value.length);
			if(CssWidthProperty == index && !fValid)
			{
				static const PCSTR intrinsic[] = {"min-content", "max-content", "fit-content"};
				if(ReadKeyword(p, end, intrinsic, ARRAYSIZE(intrinsic), value.number))
				{
					value.length.unit = static_cast<TritonCssUnit>(CssMinContentSize + value.number);
					fValid = true;
				}
			}
			if((CssMaxWidthProperty == index || CssMaxHeightProperty == index) && IsWord(p, end, "none"))
			{
				value.length.unit = CssAuto;
				fValid = true;
			}
			if(CssFontSizeProperty == index && !fValid)
			{
				static const PCSTR sizes[] = {"xx-small", "x-small", "small", "medium", "large", "x-large", "xx-large", "smaller", "larger"};
				static const FLOAT pixels[] = {9.0f, 10.0f, 13.0f, 16.0f, 18.0f, 24.0f, 32.0f, 0.8f, 1.2f};
				DWORD n;
				if(ReadKeyword(p, end, sizes, ARRAYSIZE(sizes), n))
				{
					value.length.value = pixels[n];
					value.length.unit = n < 7 ? CssPixels : CssEm;
					fValid = true;
				}
			}
			if(index >= CssBorderTopWidth && index <= CssBorderLeftWidth && !fValid)
			{
				static const PCSTR widths[] = {"thin", "medium", "thick"};
				static const FLOAT pixels[] = {1.0f, 3.0f, 5.0f};
				DWORD n;
				if(ReadKeyword(p, end, widths, ARRAYSIZE(widths), n))
				{
					value.length.value = pixels[n];
					value.length.unit = CssPixels;
					fValid = true;
				}
			}
			if(CssLineHeightProperty == index && IsWord(p, end, "normal"))
			{
				value.length.value = 0.0f;
				value.length.unit = CssAuto;
				fValid = true;
			}
			else if(fValid)
			{
				bool fOffset = (index >= CssMarginTop && index <= CssMarginLeft) || (index >= CssInsetTop && index <= CssInsetLeft);
				bool fAuto = fOffset || index == CssWidthProperty || index == CssHeightProperty ||
					index == CssMinWidthProperty || index == CssMinHeightProperty ||
					((index == CssMaxWidthProperty || index == CssMaxHeightProperty) && IsWord(p, end, "none"));
				if((CssAuto == value.length.unit && !fAuto) ||
					(value.length.value < 0.0f && !fOffset) ||
					(CssPercent == value.length.unit && index >= CssBorderTopWidth && index <= CssBorderLeftWidth))
				{
					fValid = false;
				}
				if(CssNumber == value.length.unit && CssLineHeightProperty != index)
				{
					fValid = fValid && (m_fQuirks || 0.0f == value.length.value);
					value.length.unit = CssPixels;
				}
			}
			break;
		}
		CheckIfIgnore(!fValid, S_FALSE);
	}
	hr = declarations.Append(declaration);

Cleanup:
	return hr;
}

static bool IsElement (const GumboNode* pNode)
{
	return pNode && (GUMBO_NODE_ELEMENT == pNode->type || GUMBO_NODE_TEMPLATE == pNode->type);
}

static const GumboNode* AdjacentElement (const GumboNode* pNode, INT step)
{
	if(pNode->parent && (IsElement(pNode->parent) || GUMBO_NODE_DOCUMENT == pNode->parent->type))
	{
		const GumboVector& children = IsElement(pNode->parent) ? pNode->parent->v.element.children : pNode->parent->v.document.children;
		for(INT i = static_cast<INT>(pNode->index_within_parent) + step; i >= 0 && i < static_cast<INT>(children.length); i += step)
		{
			const GumboNode* pChild = static_cast<const GumboNode*>(children.data[i]);
			if(IsElement(pChild))
			{
				return pChild;
			}
		}
	}
	return NULL;
}

static bool SameElementType (const GumboElement& a, const GumboElement& b)
{
	if(a.tag != b.tag || a.tag_namespace != b.tag_namespace)
		return false;
	if(GUMBO_TAG_UNKNOWN != a.tag)
		return true;
	GumboStringPiece first = a.original_tag;
	GumboStringPiece second = b.original_tag;
	gumbo_tag_from_original_text(&first);
	gumbo_tag_from_original_text(&second);
	return first.length == second.length && CSTR_EQUAL == CompareStringA(LOCALE_INVARIANT, NORM_IGNORECASE,
		first.data, first.length, second.data, second.length);
}

bool CTritonCssSheet::MatchTerm (const Term& term, const GumboNode* pNode, const GumboNode* scope, UINT& budget) const
{
	const GumboElement& element = pNode->v.element;
	const GumboAttribute* pAttribute;
	switch(term.kind)
	{
	case CssUniversal:
		return true;
	case CssScope:
		return pNode == scope;
	case CssEmpty:
		for(UINT i = 0; i < element.children.length; ++i)
		{
			const GumboNode* child = static_cast<GumboNode*>(element.children.data[i]);
			if(IsElement(child) || (child->type != GUMBO_NODE_COMMENT && child->v.text.text[0]))
			{
				return false;
			}
		}
		return true;
	case CssOnlyChild:
		return !AdjacentElement(pNode, -1) && !AdjacentElement(pNode, 1);
	case CssNthChild:
	case CssNthLastChild:
	case CssNthType:
	case CssNthLastType:
	case CssOnlyType:
		{
			INT position = 1;
			INT step = CssNthLastChild == term.kind || CssNthLastType == term.kind ? 1 : -1;
			bool typed = CssNthType == term.kind || CssNthLastType == term.kind || CssOnlyType == term.kind;
			for(UINT pass = 0; pass < (CssOnlyType == term.kind ? 2U : 1U); ++pass)
			{
				for(const GumboNode* peer = AdjacentElement(pNode, step); peer; peer = AdjacentElement(peer, step))
				{
					if(!budget || !--budget)
						return false;
					if(!typed || SameElementType(element, peer->v.element))
					{
						if(!term.name && position >= static_cast<INT>(term.value))
							return false;
						++position;
					}
				}
				step = -step;
			}
			INT delta = position - static_cast<INT>(term.value);
			INT factor = static_cast<INT>(term.name);
			return factor ? !(delta % factor) && delta / factor >= 0 : !delta;
		}
	case CssNot:
		return !MatchTerm(m_terms[term.name], pNode, scope, budget);
	case CssRoot:
		return !IsElement(pNode->parent);
	case CssFirstChild:
		return NULL == AdjacentElement(pNode, -1);
	case CssLastChild:
		return NULL == AdjacentElement(pNode, 1);
	case CssTag:
		if(GUMBO_TAG_UNKNOWN == element.tag)
		{
			GumboStringPiece name = element.original_tag;
			gumbo_tag_from_original_text(&name);
			PCSTR expected = StringAt(term.name);
			if(TStrLenChecked(expected) == static_cast<INT>(name.length) && name.length < 256)
			{
				CHAR actual[256];
				CopyMemory(actual, name.data, name.length);
				actual[name.length] = 0;
				return Same(actual, expected);
			}
			return false;
		}
		return Same(gumbo_normalized_tagname(element.tag), StringAt(term.name));
	case CssId:
		pAttribute = gumbo_get_attribute(&element.attributes, "id");
		return pAttribute && (m_fQuirks ? Same(pAttribute->value, StringAt(term.name)) : 0 == strcmp(pAttribute->value, StringAt(term.name)));
	case CssClass:
		pAttribute = gumbo_get_attribute(&element.attributes, "class");
		if(pAttribute)
		{
			PCSTR p = pAttribute->value;
			PCSTR name = StringAt(term.name);
			INT cch = TStrLenChecked(name);
			while(*p)
			{
				PCSTR start = p;
				while(*p && !IsSpace(*p))
				{
					p++;
				}
				if(p - start == cch && (m_fQuirks ? 0 == _strnicmp(start, name, cch) : 0 == memcmp(start, name, cch)))
				{
					return true;
				}
				while(IsSpace(*p))
				{
					p++;
				}
			}
		}
		return false;
	case CssAttributePrefix:
	case CssAttributeSuffix:
	case CssAttributePart:
	case CssAttributeWord:
	case CssAttributeDash:
		{
			pAttribute = gumbo_get_attribute(&element.attributes, StringAt(term.name));
			PCSTR value = StringAt(term.value);
			if(!pAttribute || !*value)
			{
				return false;
			}
			PCSTR actual = pAttribute->value;
			UINT length = TStrLenChecked(value);
			if(CssAttributeSuffix == term.kind)
			{
				UINT total = TStrLenChecked(actual);
				return total >= length && !memcmp(actual + total - length, value, length);
			}
			if(CssAttributePart == term.kind)
			{
				return NULL != strstr(actual, value);
			}
			if(CssAttributeWord == term.kind)
			{
				while(*actual)
				{
					if(!strncmp(actual, value, length) && (!actual[length] || IsSpace(actual[length])))
					{
						return true;
					}
					while(*actual && !IsSpace(*actual))
					{
						++actual;
					}
					while(IsSpace(*actual))
					{
						++actual;
					}
				}
				return false;
			}
			return !strncmp(actual, value, length) && (term.kind == CssAttributePrefix || !actual[length] || actual[length] == '-');
		}
	case CssAttribute:
	case CssAttributeEquals:
		pAttribute = gumbo_get_attribute(&element.attributes, StringAt(term.name));
		if(IsTritonDialog(pNode) && Same(StringAt(term.name), "open"))
		{
			PCSTR effective = TritonDialogOpenAttribute(pNode, m_dialogs);
			return effective && (CssAttribute == term.kind || 0 == strcmp(effective, StringAt(term.value)));
		}
		if(IsTritonDetails(pNode) && Same(StringAt(term.name), "open"))
		{
			return TritonDetailsOpen(pNode, m_disclosureStates) && (CssAttribute == term.kind ||
				0 == strcmp(pAttribute ? pAttribute->value : "", StringAt(term.value)));
		}
		return pAttribute && (CssAttribute == term.kind || 0 == strcmp(pAttribute->value, StringAt(term.value)));
	case CssOpen:
		return (IsTritonDetails(pNode) && TritonDetailsOpen(pNode, m_disclosureStates)) || TritonDialogPresentation(pNode, m_dialogs) != 0;
	case CssModal:
		return TritonDialogPresentation(pNode, m_dialogs) >= TritonDialogFirstModal;
	case CssChecked:
		return 0 != (FormState(pNode) & CssFormChecked);
	case CssDisabled:
		return 0 != (FormState(pNode) & CssFormDisabled);
	case CssEnabled:
		return CssFormControl == (FormState(pNode) & (CssFormControl | CssFormDisabled));
	case CssIndeterminate:
		return 0 != (FormState(pNode) & CssFormIndeterminate);
	case CssReadOnly:
		return 0 != (FormState(pNode) & CssFormReadOnly);
	case CssPlaceholderShown:
		return 0 != (FormState(pNode) & CssFormPlaceholder);
	case CssRequired:
		return 0 != (FormState(pNode) & CssFormRequired);
	case CssValid:
		return 0 != (FormState(pNode) & CssFormValid);
	case CssInvalid:
		return 0 != (FormState(pNode) & CssFormInvalid);
	case CssFocus:
		return pNode == m_pointerTargets.focused;
	case CssFocusVisible:
		return m_pointerTargets.focusVisible && pNode == m_pointerTargets.focused;
	case CssLink:
		return GUMBO_NAMESPACE_HTML == element.tag_namespace && GUMBO_TAG_A == element.tag &&
			NULL != gumbo_get_attribute(&element.attributes, "href");
	case CssVisited:
		// Parse the selector without exposing navigation history to the document.
		return false;
	case CssHover:
	case CssActive:
	case CssFocusWithin:
		for(const GumboNode* target = CssHover == term.kind ? m_pointerTargets.hovered :
			CssActive == term.kind ? m_pointerTargets.active : m_pointerTargets.focused;
			target; target = target->parent)
		{
			if(target == pNode)
			{
				return true;
			}
		}
		return false;
	}
	return false;
}

bool CTritonCssSheet::MatchRule (sysint iTerm, const Rule& rule, const GumboNode* pNode, UINT& cBudget, const GumboNode* scope) const
{
	if(!cBudget || !IsElement(pNode))
	{
		return false;
	}
	cBudget--;
	for(; iTerm >= rule.firstTerm; iTerm--)
	{
		const Term& term = m_terms[iTerm];
		if(!MatchTerm(term, pNode, scope, cBudget))
		{
			return false;
		}
		if(term.kind == CssNot)
		{
			--iTerm;
		}
		if(iTerm == rule.firstTerm)
		{
			return true;
		}
		switch(term.relation)
		{
		case CssSameElement:
			break;
		case CssChild:
			return MatchRule(iTerm - 1, rule, pNode->parent, cBudget, scope);
		case CssAdjacent:
			return MatchRule(iTerm - 1, rule, AdjacentElement(pNode, -1), cBudget, scope);
		case CssDescendant:
			for(const GumboNode* p = pNode->parent; cBudget && IsElement(p); p = p->parent)
			{
				if(MatchRule(iTerm - 1, rule, p, cBudget, scope))
				{
					return true;
				}
			}
			return false;
		case CssSibling:
			for(const GumboNode* p = AdjacentElement(pNode, -1); cBudget && p; p = AdjacentElement(p, -1))
			{
				if(MatchRule(iTerm - 1, rule, p, cBudget, scope))
				{
					return true;
				}
			}
			return false;
		}
	}
	return false;
}

static TritonCssLength Pixels (FLOAT r)
{
	TritonCssLength length = {r, CssPixels};
	return length;
}

FLOAT ResolveCssLength (const TritonCssLength& length, FLOAT rReference, FLOAT rAuto)
{
	switch(length.unit)
	{
	case CssPixels:
		return length.value;
	case CssPercent:
		return length.value * 0.01f * rReference;
	case CssNumber:
		return length.value * rReference;
	case CssMath:
		{
			FLOAT result;
			if((rReference < 0.0f && length.expression->percent) || !EvaluateMath(*length.expression, rReference, result))
				return rAuto;
			return result;
		}
	}
	return rAuto;
}

static TritonCssLength ComputeLength (TritonCssLength length, FLOAT rFont, FLOAT rRootFont)
{
	if(CssEm == length.unit)
	{
		return Pixels(length.value * rFont);
	}
	if(CssRem == length.unit)
	{
		return Pixels(length.value * rRootFont);
	}
	return length;
}

static VOID DefaultStyle (TritonComputedStyle& style)
{
	ZeroMemory(&style, sizeof(style));
	style.color = 0x000000ff;
	style.fontWeight = 400;
	style.fontSize = 16.0f;
	style.fontResource = -1;
	style.opacity = 1.0f;
	style.accentColor = 0x1768caff;
	style.outlineColor = style.color;
	style.outlineWidth = 3.0f;
	style.widows = style.orphans = 2;
	style.flexShrink = 1.0f;
	style.justifyContent = FlexStart;
	style.alignItems = FlexStretch;
	style.alignContent = FlexStretch;
	CopyMemory(style.fontFamily, L"Segoe UI", sizeof(L"Segoe UI"));
	for(UINT side = 0; side < 4; side++)
	{
		style.margin[side] = Pixels(0.0f);
		style.padding[side] = Pixels(0.0f);
		style.borderWidth[side] = 3.0f;
		style.borderColor[side] = style.color;
	}
}

static VOID InheritStyle (TritonComputedStyle& style, const TritonComputedStyle& parent)
{
	style.color = parent.color;
	style.fontSize = parent.fontSize;
	style.fontWeight = parent.fontWeight;
	style.italic = parent.italic;
	style.scriptPosition = parent.scriptPosition;
	style.whiteSpace = parent.whiteSpace;
	style.widows = parent.widows;
	style.orphans = parent.orphans;
	style.textAlign = parent.textAlign;
	style.lineHeight = parent.lineHeight;
	style.rtl = parent.rtl;
	style.writingMode = parent.writingMode;
	style.fUpright = parent.fUpright;
	style.fVisibilityHidden = parent.fVisibilityHidden;
	style.fPointerEventsNone = parent.fPointerEventsNone;
	style.cursor = parent.cursor;
	style.accentColor = parent.accentColor;
	style.listStyle = parent.listStyle;
	style.borderSpacing[0] = parent.borderSpacing[0];
	style.borderSpacing[1] = parent.borderSpacing[1];
	style.bottomCaption = parent.bottomCaption;
	style.collapseBorders = parent.collapseBorders;
	CopyMemory(style.fontFamily, parent.fontFamily, sizeof(style.fontFamily));
}

FLOAT CssUsedBorderWidth (const TritonComputedStyle& style, UINT side)
{
	TritonCssBorder border = style.borderStyle[side];
	return CssBorderNone != border && CssBorderHidden != border ? style.borderWidth[side] : 0.0f;
}

FLOAT ConstrainCssSize (FLOAT size, const TritonCssLength& minimum, const TritonCssLength& maximum, FLOAT reference, FLOAT boxSize)
{
	FLOAT lower = reference < 0.0f && CssPercent == minimum.unit ? 0.0f : ResolveCssLength(minimum, reference, 0.0f);
	if(CssAuto != maximum.unit && (reference >= 0.0f || CssPercent != maximum.unit))
	{
		size = min(size, ResolveCssLength(maximum, reference, size) - boxSize);
	}
	return max(size, max(0.0f, lower - boxSize));
}

VOID MakeAnonymousStyle (TritonComputedStyle& style, const TritonComputedStyle& parent, TritonCssDisplay display)
{
	DefaultStyle(style);
	InheritStyle(style, parent);
	style.display = display;
}

static VOID ApplyHtmlDefaults (const GumboElement& element, const TritonComputedStyle& parent, TritonComputedStyle& style)
{
	switch(element.tag)
	{
	case GUMBO_TAG_HTML:
	case GUMBO_TAG_DIV:
	case GUMBO_TAG_SECTION:
	case GUMBO_TAG_ARTICLE:
	case GUMBO_TAG_ASIDE:
	case GUMBO_TAG_NAV:
	case GUMBO_TAG_HEADER:
	case GUMBO_TAG_FOOTER:
	case GUMBO_TAG_MAIN:
	case GUMBO_TAG_FORM:
	case GUMBO_TAG_DT:
	case GUMBO_TAG_DD:
		style.display = CssBlock;
		break;
	case GUMBO_TAG_TABLE:
		style.display = CssTable;
		style.borderBox = true;
		style.borderSpacing[0] = 2.0f;
		style.borderSpacing[1] = 2.0f;
		break;
	case GUMBO_TAG_THEAD:
	case GUMBO_TAG_TBODY:
	case GUMBO_TAG_TFOOT:
		style.display = GUMBO_TAG_THEAD == element.tag ? CssTableHeaderGroup :
			(GUMBO_TAG_TFOOT == element.tag ? CssTableFooterGroup : CssTableRowGroup);
		style.verticalAlign = CssMiddleAlign;
		break;
	case GUMBO_TAG_TR:
		style.display = CssTableRow;
		style.verticalAlign = parent.verticalAlign;
		break;
	case GUMBO_TAG_TH:
		style.fontWeight = 700;
		style.textAlign = CssCenter;
		// Fall through to the cell defaults.
	case GUMBO_TAG_TD:
		style.display = CssTableCell;
		style.verticalAlign = parent.verticalAlign;
		style.padding[CssTop] = Pixels(1.0f);
		style.padding[CssRightSide] = Pixels(1.0f);
		style.padding[CssBottom] = Pixels(1.0f);
		style.padding[CssLeftSide] = Pixels(1.0f);
		break;
	case GUMBO_TAG_COLGROUP:
		style.display = CssTableColumnGroup;
		break;
	case GUMBO_TAG_COL:
		style.display = CssTableColumn;
		break;
	case GUMBO_TAG_CAPTION:
		style.display = CssTableCaption;
		style.textAlign = CssCenter;
		break;
	case GUMBO_TAG_BODY:
		style.display = CssBlock;
		for(UINT side = 0; side < 4; side++)
		{
			style.margin[side] = Pixels(8.0f);
		}
		break;
	case GUMBO_TAG_HEAD:
	case GUMBO_TAG_STYLE:
	case GUMBO_TAG_SCRIPT:
	case GUMBO_TAG_FRAME:
	case GUMBO_TAG_FRAMESET:
	case GUMBO_TAG_NOFRAMES:
	case GUMBO_TAG_TITLE:
	case GUMBO_TAG_TEMPLATE:
		style.display = CssNone;
		break;
	case GUMBO_TAG_IFRAME:
		style.display = CssInlineBlock;
		for(UINT side = 0; side < 4; side++)
		{
			style.borderStyle[side] = CssBorderInset;
			style.borderWidth[side] = 2.0f;
		}
		break;
	case GUMBO_TAG_B:
	case GUMBO_TAG_STRONG:
		style.fontWeight = 700;
		break;
	case GUMBO_TAG_I:
	case GUMBO_TAG_EM:
		style.italic = true;
		break;
	case GUMBO_TAG_SUB:
		style.scriptPosition = -1;
		break;
	case GUMBO_TAG_SUP:
		style.scriptPosition = 1;
		break;
	case GUMBO_TAG_A:
		if(GUMBO_NAMESPACE_HTML == element.tag_namespace && gumbo_get_attribute(&element.attributes, "href"))
		{
			style.color = 0x0000eeff;
			style.underline = true;
		}
		break;
	case GUMBO_TAG_U:
		style.underline = true;
		break;
	case GUMBO_TAG_S:
	case GUMBO_TAG_STRIKE:
		style.strike = true;
		break;
	case GUMBO_TAG_H1:
	case GUMBO_TAG_H2:
	case GUMBO_TAG_H3:
	case GUMBO_TAG_H4:
	case GUMBO_TAG_H5:
	case GUMBO_TAG_H6:
		{
			static const FLOAT sizes[] = {2.0f, 1.5f, 1.25f, 1.125f, 1.0f, 0.875f};
			style.display = CssBlock;
			style.fontSize *= sizes[element.tag - GUMBO_TAG_H1];
			style.fontWeight = 700;
			style.margin[CssBottom] = Pixels(8.0f);
		}
		break;
	case GUMBO_TAG_PRE:
		style.whiteSpace = CssPre;
		style.display = CssBlock;
		style.margin[CssBottom] = Pixels(8.0f);
		// Fall through to the monospace defaults.
	case GUMBO_TAG_CODE:
	case GUMBO_TAG_KBD:
	case GUMBO_TAG_TT:
		CopyMemory(style.fontFamily, L"Consolas", sizeof(L"Consolas"));
		break;
	case GUMBO_TAG_P:
		style.display = CssBlock;
		break;
	case GUMBO_TAG_BLOCKQUOTE:
	case GUMBO_TAG_DL:
		style.display = CssBlock;
		style.margin[CssBottom] = Pixels(8.0f);
		break;
	case GUMBO_TAG_UL:
	case GUMBO_TAG_OL:
		style.display = CssBlock;
		style.listStyle = GUMBO_TAG_OL == element.tag ? CssDecimal : CssDisc;
		break;
	case GUMBO_TAG_LI:
		style.display = CssListItem;
		break;
	}
	if(gumbo_get_attribute(&element.attributes, "hidden"))
	{
		style.display = CssNone;
	}
}

static bool ReadHtmlDimension (const GumboElement& element, PCSTR name, TritonCssLength& length, bool fPercent)
{
	const GumboAttribute* pAttr = gumbo_get_attribute(&element.attributes, name);
	if(!pAttr || !ReadLengthToken(pAttr->value, pAttr->value + TStrLenChecked(pAttr->value), length) || length.value < 0.0f)
	{
		return false;
	}
	if(CssNumber == length.unit)
	{
		length.unit = CssPixels;
	}
	return CssPixels == length.unit || (fPercent && CssPercent == length.unit);
}

static VOID ApplyTableHints (const GumboNode* pNode, TritonComputedStyle& style)
{
	const GumboElement& element = pNode->v.element;
	TritonCssLength length;
	if(ReadHtmlDimension(element, "width", length, true))
	{
		style.width = length;
	}
	if(ReadHtmlDimension(element, "height", length, true))
	{
		style.height = length;
	}
	const GumboAttribute* pAlign = gumbo_get_attribute(&element.attributes, "valign");
	DWORD alignment;
	static const PCSTR alignments[] = {"baseline", "top", "middle", "bottom"};
	if(pAlign && ReadKeyword(pAlign->value, pAlign->value + TStrLenChecked(pAlign->value), alignments, ARRAYSIZE(alignments), alignment))
	{
		style.verticalAlign = static_cast<TritonCssVerticalAlign>(alignment);
	}
	if(CssTable == style.display)
	{
		if(ReadHtmlDimension(element, "cellspacing", length, false))
		{
			style.borderSpacing[0] = length.value;
			style.borderSpacing[1] = length.value;
		}
		const GumboAttribute* pTableAlign = gumbo_get_attribute(&element.attributes, "align");
		// A cell's legacy centering hint positions a nested table as a unit.
		// It must not center all the text in that table's own cells.
		if(CssCenter == style.textAlign && pNode->parent && GUMBO_NODE_ELEMENT == pNode->parent->type)
		{
			const GumboElement& container = pNode->parent->v.element;
			if(GUMBO_TAG_TD == container.tag || GUMBO_TAG_TH == container.tag)
			{
				const GumboAttribute* pCellAlign = gumbo_get_attribute(&container.attributes, "align");
				if(pCellAlign && Same(pCellAlign->value, "center"))
				{
					style.textAlign = CssStart;
					if(!pTableAlign)
					{
						pTableAlign = pCellAlign;
					}
				}
			}
		}
		if(pTableAlign && Same(pTableAlign->value, "center"))
		{
			style.margin[CssLeftSide].unit = CssAuto;
			style.margin[CssRightSide].unit = CssAuto;
		}
	}
	else if(CssTableCell == style.display)
	{
		if(gumbo_get_attribute(&element.attributes, "nowrap"))
		{
			style.whiteSpace = CssNowrap;
		}
		for(pNode = pNode->parent; pNode && GUMBO_NODE_ELEMENT == pNode->type; pNode = pNode->parent)
		{
			if(GUMBO_TAG_TABLE == pNode->v.element.tag)
			{
				if(ReadHtmlDimension(pNode->v.element, "cellpadding", length, false))
				{
					for(UINT i = 0; i < 4; i++)
					{
						style.padding[i] = length;
					}
				}
				break;
			}
		}
	}
	if(pNode && GUMBO_NODE_ELEMENT == pNode->type && GUMBO_TAG_TABLE == pNode->v.element.tag)
	{
		const GumboElement& table = pNode->v.element;
		const GumboAttribute* pBorder = gumbo_get_attribute(&table.attributes, "border");
		FLOAT width = pBorder && !*pBorder->value ? 1.0f : 0.0f;
		if(ReadHtmlDimension(table, "border", length, false))
		{
			width = length.value;
		}
		if(width > 0.0f)
		{
			for(UINT i = 0; i < 4; i++)
			{
				style.borderStyle[i] = CssBorderSolid;
				style.borderWidth[i] = CssTableCell == style.display ? 1.0f : width;
			}
		}
	}
}

static VOID ApplyPresentationHints (const GumboNode* pNode, TritonComputedStyle& style)
{
	const GumboElement& element = pNode->v.element;
	if(IsCssTable(style.display) || IsCssTablePart(style.display))
	{
		ApplyTableHints(pNode, style);
	}
	if(GUMBO_TAG_IMG == element.tag || GUMBO_TAG_IFRAME == element.tag)
	{
		TritonCssLength length;
		if(ReadHtmlDimension(element, "width", length, true))
		{
			style.width = length;
		}
		if(ReadHtmlDimension(element, "height", length, true))
		{
			style.height = length;
		}
	}
	if(GUMBO_TAG_IFRAME == element.tag)
	{
		const GumboAttribute* border = gumbo_get_attribute(&element.attributes, "frameborder");
		if(border)
		{
			PCSTR value = border->value;
			while(IsSpace(*value))
			{
				value++;
			}
			if('-' == *value || '+' == *value)
			{
				value++;
			}
			while('0' == *value)
			{
				value++;
			}
			if(*value < '1' || *value > '9')
			{
				for(UINT side = 0; side < 4; side++)
				{
					style.borderWidth[side] = 0.0f;
				}
			}
		}
	}
	if(GUMBO_TAG_SVG == element.tag && GUMBO_NAMESPACE_SVG == element.tag_namespace)
	{
		const PCSTR names[] = {"width", "height"};
		TritonCssLength* ppLengths[] = {&style.width, &style.height};
		for(UINT i = 0; i < ARRAYSIZE(names); i++)
		{
			const GumboAttribute* pDimension = gumbo_get_attribute(&element.attributes, names[i]);
			TritonCssLength length;
			if(pDimension && ReadLengthToken(pDimension->value, pDimension->value + TStrLenChecked(pDimension->value), length) &&
				length.value >= 0.0f)
			{
				if(CssNumber == length.unit)
				{
					length.unit = CssPixels;
				}
				*ppLengths[i] = length;
			}
		}
		const GumboAttribute* pColor = gumbo_get_attribute(&element.attributes, "color");
		if(pColor)
		{
			ReadTritonCssColor(pColor->value, pColor->value + TStrLenChecked(pColor->value), style.color);
		}
		const GumboAttribute* pOpacity = gumbo_get_attribute(&element.attributes, "opacity");
		TritonCssLength opacity;
		if(pOpacity && ReadLengthToken(pOpacity->value, pOpacity->value + TStrLenChecked(pOpacity->value), opacity) &&
			(CssNumber == opacity.unit || CssPercent == opacity.unit))
		{
			FLOAT value = ResolveCssLength(opacity, 1.0f, 1.0f);
			style.opacity = max(0.0f, min(1.0f, value));
		}
	}
	const GumboAttribute* pAttr = gumbo_get_attribute(&element.attributes, "bgcolor");
	if(pAttr)
	{
		PCSTR p = pAttr->value;
		DWORD color;
		if(ReadTritonCssColor(p, p + TStrLenChecked(p), color))
		{
			style.background = color;
		}
	}
	pAttr = gumbo_get_attribute(&element.attributes, "align");
	if(pAttr && CssTable != style.display)
	{
		if(Same(pAttr->value, "center"))
		{
			style.textAlign = CssCenter;
		}
		else if(Same(pAttr->value, "left"))
		{
			style.textAlign = CssLeft;
		}
		else if(Same(pAttr->value, "right"))
		{
			style.textAlign = CssRight;
		}
		else if(Same(pAttr->value, "justify"))
		{
			style.textAlign = CssJustify;
		}
	}
	pAttr = gumbo_get_attribute(&element.attributes, "dir");
	if(pAttr && (Same(pAttr->value, "rtl") || Same(pAttr->value, "ltr")))
	{
		style.rtl = Same(pAttr->value, "rtl");
	}
}

static bool IsInherited (TritonCssProperty property)
{
	return CssColorProperty == property || CssAccentProperty == property || (property >= CssFontSizeProperty && property <= CssDirectionProperty &&
		CssDecorationProperty != property) || CssListProperty == property || CssCaptionSideProperty == property ||
		CssSpacingX == property || CssSpacingY == property || CssBorderCollapseProperty == property || CssCursorProperty == property ||
		CssWidows == property || CssOrphans == property || CssPointerEventsProperty == property;
}

HRESULT CTritonCssSheet::ApplyDeclarations (Winner* pWinners, const TArray<Declaration>& declarations, sysint iFirst, sysint iLast,
	ULONGLONG rank, TArray<Pending>& pending)
{
	HRESULT hr = S_OK;
	for(sysint i = iFirst; i < iLast; i++)
	{
		const Declaration& declaration = declarations[i];
		ULONGLONG total = (rank + i - iFirst) | (declaration.important ? 0x8000000000000000ULL : 0);
		if(CssPropertyCount == declaration.property)
		{
			Pending entry = {static_cast<const TritonCssVariable*>(declaration.value.extra), total};
			CheckIf(pending.Length() >= 1024, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
			Check(pending.Append(entry));
			continue;
		}
		Winner& winner = pWinners[declaration.property];
		if(total >= winner.rank)
		{
			winner.rank = total;
			winner.value = declaration.value;
		}
	}

Cleanup:
	return hr;
}

TritonCssLength CTritonCssSheet::BindSize (TritonCssLength length, FLOAT font, FLOAT root, bool nonnegative, bool resolvePercent)
{
	if(CssMath == length.unit)
	{
		TritonCssMath program = *length.expression;
		program.font = font;
		program.root = root;
		program.nonnegative = nonnegative;
		if(!program.percent || resolvePercent)
		{
			FLOAT result;
			length = Pixels(EvaluateMath(program, font, result) ? result : 0.0f);
		}
		else
		{
			TritonCssMath* stored = static_cast<TritonCssMath*>(m_storage.Allocate(sizeof(program)));
			if(stored)
			{
				*stored = program;
				length.expression = stored;
			}
		}
	}
	else
		length = ComputeLength(length, font, root);
	return length;
}

VOID CTritonCssSheet::ApplyValue (TritonComputedStyle& style, TritonCssProperty property, const Winner& winner,
	const TritonComputedStyle& initial, const TritonComputedStyle& parent, FLOAT rRootFont)
{
	const Value& v = winner.value;
	const TritonComputedStyle* pReset = NULL;
	if(CssInherit == v.kind || (CssUnset == v.kind && IsInherited(property)))
	{
		pReset = &parent;
	}
	else if(CssInitial == v.kind || CssUnset == v.kind)
	{
		pReset = &initial;
	}
	FLOAT rFont = CssFontSizeProperty == property ? parent.fontSize : style.fontSize;
	bool offset = (property >= CssMarginTop && property <= CssMarginLeft) ||
		(property >= CssInsetTop && property <= CssInsetLeft);
	TritonCssLength length = BindSize(v.length, rFont, rRootFont, !offset,
		CssFontSizeProperty == property || CssLineHeightProperty == property);
	switch(property)
	{
	case CssBreakBefore:
		style.breakBefore = pReset ? pReset->breakBefore : static_cast<TritonPageBreak>(v.number);
		break;
	case CssBreakAfter:
		style.breakAfter = pReset ? pReset->breakAfter : static_cast<TritonPageBreak>(v.number);
		break;
	case CssBreakInside:
		style.breakInside = pReset ? pReset->breakInside : static_cast<TritonPageBreak>(v.number);
		break;
	case CssWidows:
		style.widows = pReset ? pReset->widows : v.number;
		break;
	case CssOrphans:
		style.orphans = pReset ? pReset->orphans : v.number;
		break;
	case CssDisplayProperty:
		style.display = pReset ? pReset->display : static_cast<TritonCssDisplay>(v.number);
		break;
	case CssGridColumns:
	case CssGridRows:
		{
			UINT axis = property - CssGridColumns;
			const TritonGridTemplate* spec = static_cast<const TritonGridTemplate*>(v.extra);
			if(!pReset && spec)
			{
				for(UINT i = 0; i < spec->count; ++i)
				{
					const TritonGridTrack& track = spec->tracks[i];
					if(CssEm <= track.size.unit || CssEm <= track.minimum.unit)
					{
						UINT bytes = sizeof(*spec) + (spec->count - 1) * sizeof(TritonGridTrack);
						TritonGridTemplate* copy = static_cast<TritonGridTemplate*>(m_storage.Allocate(bytes));
						if(!copy)
							return;
						CopyMemory(copy, spec, bytes);
						for(UINT j = i; j < copy->count; ++j)
						{
							copy->tracks[j].size = BindSize(copy->tracks[j].size, rFont, rRootFont, true, false);
							copy->tracks[j].minimum = BindSize(copy->tracks[j].minimum, rFont, rRootFont, true, false);
						}
						spec = copy;
						break;
					}
				}
			}
			style.grid[axis] = pReset ? pReset->grid[axis] : spec;
		}
		break;
	case CssGridColumn:
		style.gridColumn = pReset ? pReset->gridColumn : v.number;
		style.gridSpan = pReset ? pReset->gridSpan : v.count;
		break;
	case CssCursorProperty:
		style.cursor = pReset ? pReset->cursor : static_cast<TritonCssCursor>(v.number);
		break;
	case CssPointerEventsProperty:
		style.fPointerEventsNone = pReset ? pReset->fPointerEventsNone : 0 != v.number;
		break;
	case CssWritingModeProperty:
		style.writingMode = pReset ? pReset->writingMode : static_cast<TritonWritingMode>(v.number);
		break;
	case CssTextOrientationProperty:
		style.fUpright = pReset ? pReset->fUpright : 0 != v.number;
		break;
	case CssVisibilityProperty:
		style.fFlexCollapse = pReset ? pReset->fFlexCollapse : 1 == v.number;
		style.fVisibilityHidden = CssUnset == v.kind ? parent.fVisibilityHidden : (pReset ? pReset->fVisibilityHidden : 0 != v.number);
		break;
	case CssContentVisibilityProperty:
		style.fContentHidden = pReset ? pReset->fContentHidden : 0 != v.number;
		break;
	case CssAppearanceProperty:
		style.appearanceNone = pReset ? pReset->appearanceNone : 0 != v.number;
		break;
	case CssAccentProperty:
		style.accentColor = pReset ? pReset->accentColor : CssCurrentColor == v.kind ? style.color : v.number;
		break;
	case CssOutlineWidth:
		style.outlineWidth = pReset ? pReset->outlineWidth : max(0.0f, ResolveCssLength(length, 0.0f, 3.0f));
		break;
	case CssOutlineStyle:
		style.outlineStyle = pReset ? pReset->outlineStyle : static_cast<TritonCssBorder>(v.number);
		break;
	case CssOutlineColor:
		style.outlineColor = pReset ? pReset->outlineColor : CssCurrentColor == v.kind ? style.color : v.number;
		break;
	case CssCounterResetProperty:
		style.resetCounter = pReset ? pReset->resetCounter : v.number;
		style.resetValue = pReset ? pReset->resetValue : static_cast<INT>(v.length.value);
		break;
	case CssCounterIncrementProperty:
		style.incrementCounter = pReset ? pReset->incrementCounter : v.number;
		style.incrementValue = pReset ? pReset->incrementValue : static_cast<INT>(v.length.value);
		break;
	case CssBackgroundPositionList:
	case CssBackgroundSizeList:
	case CssBackgroundRepeatList:
	case CssBackgroundOriginList:
	case CssBackgroundClipList:
		{
			UINT list = property - CssBackgroundPositionList;
			style.backgroundListStart[list] = pReset ? pReset->backgroundListStart[list] : v.number;
			style.backgroundListLength[list] = pReset ? pReset->backgroundListLength[list] : v.count;
		}
		break;
	case CssFlexDirectionProperty:
		style.flexDirection = pReset ? pReset->flexDirection : static_cast<TritonFlexDirection>(v.number);
		break;
	case CssFlexWrapProperty:
		style.flexWrap = pReset ? pReset->flexWrap : static_cast<TritonFlexWrap>(v.number);
		break;
	case CssJustifyContentProperty:
		style.justifyContent = pReset ? pReset->justifyContent : static_cast<TritonFlexAlign>(v.number);
		break;
	case CssAlignItemsProperty:
		style.alignItems = pReset ? pReset->alignItems : static_cast<TritonFlexAlign>(v.number);
		break;
	case CssAlignSelfProperty:
		style.alignSelf = pReset ? pReset->alignSelf : static_cast<TritonFlexAlign>(v.number);
		break;
	case CssAlignContentProperty:
		style.alignContent = pReset ? pReset->alignContent : static_cast<TritonFlexAlign>(v.number);
		break;
	case CssOrderProperty:
		style.order = pReset ? pReset->order : static_cast<INT>(v.length.value);
		break;
	case CssFlexGrowProperty:
		style.flexGrow = pReset ? pReset->flexGrow : v.length.value;
		break;
	case CssFlexShrinkProperty:
		style.flexShrink = pReset ? pReset->flexShrink : v.length.value;
		break;
	case CssFlexBasisProperty:
		style.flexBasis = pReset ? pReset->flexBasis : length;
		break;
	case CssRowGap:
	case CssColumnGap:
		{
			UINT axis = property - CssRowGap;
			style.gap[axis] = pReset ? pReset->gap[axis] : length;
		}
		break;
	case CssColorProperty:
		style.color = pReset ? pReset->color : (CssCurrentColor == v.kind ? parent.color : v.number);
		break;
	case CssBackgroundProperty:
		style.background = pReset ? pReset->background : (CssCurrentColor == v.kind ? style.color : v.number);
		break;
	case CssFontSizeProperty:
		style.fontSize = pReset ? pReset->fontSize : min(8192.0f, ResolveCssLength(length, rFont, rFont));
		break;
	case CssFontFamilyProperty:
		if(pReset)
		{
			CopyMemory(style.fontFamily, pReset->fontFamily, sizeof(style.fontFamily));
		}
		else
		{
			PCSTR family = StringAt(v.number);
			if(Same(family, "monospace"))
			{
				family = "Consolas";
			}
			else if(Same(family, "serif"))
			{
				family = "Times New Roman";
			}
			else if(Same(family, "sans-serif") || Same(family, "system-ui"))
			{
				family = "Segoe UI";
			}
			MultiByteToWideChar(CP_UTF8, 0, family, -1, style.fontFamily, ARRAYSIZE(style.fontFamily));
		}
		break;
	case CssFontWeightProperty:
		style.fontWeight = pReset ? pReset->fontWeight : v.number;
		if(1000 == style.fontWeight)
		{
			style.fontWeight = parent.fontWeight < 350 ? 400 : (parent.fontWeight < 550 ? 700 : 900);
		}
		else if(1001 == style.fontWeight)
		{
			style.fontWeight = parent.fontWeight < 550 ? 100 : (parent.fontWeight < 750 ? 400 : 700);
		}
		break;
	case CssFontStyleProperty:
		style.italic = pReset ? pReset->italic : 0 != v.number;
		break;
	case CssDecorationProperty:
		style.underline = pReset ? pReset->underline : 0 != (1 & v.number);
		style.strike = pReset ? pReset->strike : 0 != (2 & v.number);
		break;
	case CssWhiteSpaceProperty:
		style.whiteSpace = pReset ? pReset->whiteSpace : static_cast<TritonCssWhitespace>(v.number);
		break;
	case CssAlignmentProperty:
		style.textAlign = pReset ? pReset->textAlign : static_cast<TritonCssAlignment>(v.number);
		break;
	case CssLineHeightProperty:
		style.lineHeight = pReset ? pReset->lineHeight :
			(CssPercent == length.unit ? Pixels(ResolveCssLength(length, style.fontSize, 0.0f)) : length);
		break;
	case CssDirectionProperty:
		style.rtl = pReset ? pReset->rtl : 0 != v.number;
		break;
	case CssWidthProperty:
		style.width = pReset ? pReset->width : length;
		if(pReset == &parent)
			m_dependencies |= TritonParentWidth;
		else if(!pReset && (winner.rank & InlineRank))
			style.inlineSizes |= TritonParentWidth;
		break;
	case CssHeightProperty:
		style.height = pReset ? pReset->height : length;
		if(pReset == &parent)
			m_dependencies |= TritonParentHeight;
		else if(!pReset && (winner.rank & InlineRank))
			style.inlineSizes |= TritonParentHeight;
		break;
	case CssBoxSizingProperty:
		style.borderBox = pReset ? pReset->borderBox : 0 != v.number;
		break;
	case CssOverflowProperty:
		style.overflowX = pReset ? pReset->overflowX : static_cast<TritonCssOverflow>(v.number);
		break;
	case CssOverflowYProperty:
		style.overflowY = pReset ? pReset->overflowY : static_cast<TritonCssOverflow>(v.number);
		break;
	case CssListProperty:
		style.listStyle = pReset ? pReset->listStyle : static_cast<TritonCssList>(v.number);
		break;
	case CssTableLayoutProperty:
		style.fixedTable = pReset ? pReset->fixedTable : 0 != v.number;
		break;
	case CssVerticalAlignProperty:
		style.verticalAlign = pReset ? pReset->verticalAlign : static_cast<TritonCssVerticalAlign>(v.number);
		style.scriptPosition = CssSubAlign == style.verticalAlign ? -1 : (CssSuperAlign == style.verticalAlign ? 1 : 0);
		break;
	case CssCaptionSideProperty:
		style.bottomCaption = pReset ? pReset->bottomCaption : 0 != v.number;
		break;
	case CssBorderCollapseProperty:
		style.collapseBorders = pReset ? pReset->collapseBorders : 0 != v.number;
		break;
	case CssMinWidthProperty:
		style.minWidth = pReset ? pReset->minWidth : length;
		break;
	case CssMaxWidthProperty:
		style.maxWidth = pReset ? pReset->maxWidth : length;
		break;
	case CssMinHeightProperty:
		style.minHeight = pReset ? pReset->minHeight : length;
		break;
	case CssMaxHeightProperty:
		style.maxHeight = pReset ? pReset->maxHeight : length;
		break;
	case CssFloatProperty:
		style.floatSide = pReset ? pReset->floatSide : static_cast<TritonCssFloat>(v.number);
		break;
	case CssClearProperty:
		style.clearSides = pReset ? pReset->clearSides : static_cast<TritonCssFloat>(v.number);
		break;
	case CssPositionProperty:
		style.position = pReset ? pReset->position : static_cast<TritonCssPosition>(v.number);
		break;
	case CssInsetTop:
	case CssInsetRight:
	case CssInsetBottom:
	case CssInsetLeft:
		style.inset[property - CssInsetTop] = pReset ? pReset->inset[property - CssInsetTop] : length;
		break;
	case CssZIndexProperty:
		style.zIndex = pReset ? pReset->zIndex : static_cast<INT>(v.number);
		style.fExplicitZIndex = pReset ? pReset->fExplicitZIndex : 0 != v.count;
		break;
	case CssBackgroundImageProperty:
		style.backgroundFirst = pReset ? pReset->backgroundFirst : v.number;
		style.backgroundCount = pReset ? pReset->backgroundCount : v.count;
		break;
	case CssBackgroundRepeatProperty:
		style.backgroundRepeat = pReset ? pReset->backgroundRepeat : static_cast<TritonBackgroundRepeat>(v.number);
		break;
	case CssBackgroundFitProperty:
		style.backgroundFit = pReset ? pReset->backgroundFit : static_cast<TritonBackgroundFit>(v.number);
		break;
	case CssBackgroundPositionX:
	case CssBackgroundPositionY:
		{
			UINT axis = property - CssBackgroundPositionX;
			style.backgroundPosition[axis] = pReset ? pReset->backgroundPosition[axis] : length;
		}
		break;
	case CssBackgroundSizeX:
	case CssBackgroundSizeY:
		{
			UINT axis = property - CssBackgroundSizeX;
			style.backgroundSize[axis] = pReset ? pReset->backgroundSize[axis] : length;
		}
		break;
	case CssTransformOriginX:
	case CssTransformOriginY:
		{
			UINT axis = property - CssTransformOriginX;
			style.transformOrigin[axis] = pReset ? pReset->transformOrigin[axis] : length;
		}
		break;
	case CssAffineProperty:
		style.affine = pReset ? pReset->affine : (v.number ? m_transforms[v.number - 1] : initial.affine);
		if(!pReset && v.number)
		{
			for(UINT axis = 0; axis < 2; axis++)
			{
				style.affine.m[4 + axis] += style.affine.relative[TritonCssAffine::Em][axis] * style.fontSize +
					style.affine.relative[TritonCssAffine::Rem][axis] * rRootFont;
			}
		}
		break;
	case CssBorderRadiusProperty:
		style.borderRadius = pReset ? pReset->borderRadius : length;
		break;
	case CssOpacityProperty:
		style.opacity = pReset ? pReset->opacity : max(0.0f, min(1.0f, v.length.value));
		break;
	case CssShadowX:
	case CssShadowY:
	case CssShadowBlur:
	case CssShadowSpread:
		{
			UINT offset = property - CssShadowX;
			style.shadow[offset] = pReset ? pReset->shadow[offset] : length;
			style.fShadow = CssAuto != style.shadow[0].unit;
		}
		break;
	case CssShadowColor:
		style.shadowColor = pReset ? pReset->shadowColor : (v.count ? style.color : v.number);
		break;
	case CssSpacingX:
	case CssSpacingY:
		{
			UINT axis = property - CssSpacingX;
			style.borderSpacing[axis] = pReset ? pReset->borderSpacing[axis] : ResolveCssLength(length, 0.0f, 0.0f);
		}
		break;
	default:
		if(property <= CssMarginLeft)
		{
			UINT side = property - CssMarginTop;
			style.margin[side] = pReset ? pReset->margin[side] : length;
		}
		else if(property <= CssPaddingLeft)
		{
			UINT side = property - CssPaddingTop;
			style.padding[side] = pReset ? pReset->padding[side] : length;
		}
		else if(property <= CssBorderLeftWidth)
		{
			UINT side = property - CssBorderTopWidth;
			style.borderWidth[side] = pReset ? pReset->borderWidth[side] : ResolveCssLength(length, 0.0f, 0.0f);
		}
		else if(property <= CssBorderLeftColor)
		{
			UINT side = property - CssBorderTopColor;
			style.borderColor[side] = pReset ? (pReset == &initial ? style.color : pReset->borderColor[side]) :
				(CssCurrentColor == v.kind ? style.color : v.number);
		}
		else
		{
			UINT side = property - CssBorderTopStyle;
			style.borderStyle[side] = pReset ? pReset->borderStyle[side] : static_cast<TritonCssBorder>(v.number);
		}
		break;
	}
}

static bool IsLeadingBodyParagraph (const GumboNode* node)
{
	const GumboNode* parent = node->parent;
	if(!parent || GUMBO_NODE_ELEMENT != parent->type || GUMBO_NAMESPACE_HTML != parent->v.element.tag_namespace ||
		GUMBO_TAG_BODY != parent->v.element.tag)
	{
		return false;
	}
	const GumboVector& siblings = parent->v.element.children;
	for(size_t i = node->index_within_parent; i > 0; i--)
	{
		const GumboNode* sibling = static_cast<const GumboNode*>(siblings.data[i - 1]);
		if(GUMBO_NODE_WHITESPACE != sibling->type && GUMBO_NODE_COMMENT != sibling->type)
		{
			return false;
		}
	}
	return true;
}

static bool IsNestedList (const GumboNode* node)
{
	for(const GumboNode* parent = node->parent; IsElement(parent); parent = parent->parent)
	{
		const GumboElement& entry = parent->v.element;
		if(GUMBO_NAMESPACE_HTML == entry.tag_namespace &&
			(GUMBO_TAG_UL == entry.tag || GUMBO_TAG_OL == entry.tag || GUMBO_TAG_MENU == entry.tag ||
				GUMBO_TAG_DIR == entry.tag || GUMBO_TAG_DL == entry.tag))
		{
			return true;
		}
	}
	return false;
}

VOID CTritonCssSheet::SetDialogView (const TritonDialogView* dialogs)
{
	m_dialogs = dialogs;
}

VOID CTritonCssSheet::SetDisclosureStates (const TritonDisclosureStates* states)
{
	m_disclosureStates = states;
}

VOID CTritonCssSheet::SetFormStates (const TritonCssFormStates* states)
{
	m_formStates = states;
}

UINT CTritonCssSheet::FormState (const GumboNode* node) const
{
	UINT state = 0;
	if(m_formStates)
	{
		m_formStates->Find(reinterpret_cast<ULONG_PTR>(node), &state);
	}
	return state;
}

HRESULT CTritonCssSheet::Compute (const GumboNode* pNode, const TritonComputedStyle* pParent, FLOAT rRootFont,
	TritonComputedStyle& style, TritonCssPart part, bool selectedDialog)
{
	HRESULT hr = S_OK;
	Winner winners[CssPropertyCount] = {0};
	Winner generated[2] = {0};
	TArray<Pending> pending;
	TritonComputedStyle initial;
	const GumboElement& element = pNode->v.element;
	UINT formState = CssElementPart == part ? FormState(pNode) : 0;
	DefaultStyle(initial);
	style = initial;
	const TritonComputedStyle& parent = pParent ? *pParent : initial;
	InheritStyle(style, parent);
	style.variables = parent.variables;
	if(CssElementPart == part)
	{
		ApplyHtmlDefaults(element, parent, style);
		ApplyPresentationHints(pNode, style);
		if(IsTritonDialog(pNode))
		{
			const UINT dialog = TritonDialogPresentation(pNode, m_dialogs);
			style.display = (dialog || selectedDialog) && !gumbo_get_attribute(&element.attributes, "hidden") ? CssBlock : CssNone;
			style.position = CssScreen != m_media ? CssStatic : dialog >= TritonDialogFirstModal ? CssFixed : CssAbsolute;
			style.background = 0xffffffff;
			style.color = 0x000000ff;
			style.width.unit = CssFitContentSize;
			style.overflowX = style.overflowY = CssScreen == m_media ? CssAutoOverflow : CssVisibleOverflow;
			if(dialog >= TritonDialogFirstModal)
			{
				style.maxHeight.unit = CssPercent;
				style.maxHeight.value = 96.0f;
			}
			for(UINT side = 0; side < 4; side++)
			{
				style.margin[side].unit = CssAuto;
				style.padding[side] = Pixels(style.fontSize);
				style.borderWidth[side] = 3.0f;
				style.borderStyle[side] = CssBorderSolid;
			}
			if(dialog < TritonDialogFirstModal)
			{
				style.inset[CssLeftSide] = Pixels(0.0f);
				style.inset[CssRightSide] = Pixels(0.0f);
			}
		}
		else if(IsTritonDetails(pNode) && !gumbo_get_attribute(&element.attributes, "hidden"))
		{
			style.display = CssBlock;
		}
		else if(IsTritonSummary(pNode) && pNode == TritonSummary(pNode->parent))
		{
			if(!gumbo_get_attribute(&element.attributes, "hidden"))
			{
				style.display = CssListItem;
			}
			style.listStyle = CssDisc;
			style.cursor = CssCursorPointer;
			style.underline = m_pointerTargets.focused == pNode;
		}
		else if(IsTritonSummary(pNode) && !gumbo_get_attribute(&element.attributes, "hidden"))
		{
			style.display = CssBlock;
		}
	}
	else if(CssBackdropPart == part)
	{
		style = initial;
		style.display = CssBlock;
		style.position = CssFixed;
		style.background = 0x0000001a;
	}
	else if(CssDetailsContentPart == part)
	{
		style.display = CssBlock;
		style.fContentHidden = !TritonDetailsOpen(pNode, m_disclosureStates);
	}
	else if(CssPlaceholderPart == part)
	{
		style.color = 0x686868ff;
	}
	else if(CssSelectionPart == part)
	{
		style.background = 0x559aff80;
	}
	else if(CssFileSelectorPart == part)
	{
		style.background = 0xf4f5f7ff;
		style.borderRadius = Pixels(2.0f);
		for(UINT side = 0; side < 4; ++side)
		{
			style.borderWidth[side] = 1.0f;
			style.borderStyle[side] = CssBorderSolid;
			style.padding[side] = Pixels(side == CssTop || side == CssBottom ? 1.0f : 5.0f);
		}
	}
	for(sysint i = 0; i < m_rules.Length(); i++)
	{
		const Rule& rule = m_rules[i];
		if(rule.firstDeclaration != rule.lastDeclaration &&
			(rule.pseudo == static_cast<UINT>(part) || (CssElementPart == part && rule.pseudo <= CssAfterPart)))
		{
			UINT cBudget = 4096;
			bool fMatches = MatchRule(rule.lastTerm - 1, rule, pNode, cBudget);
			m_cRuleChecks += 1 + 4096 - cBudget;
			CheckIf(m_cRuleChecks > 8000000 || !cBudget, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
			if(fMatches)
			{
				// Leave the low 16 bits for source order within a rule.
				ULONGLONG rank = (static_cast<ULONGLONG>(rule.specificity) << 32) |
					(static_cast<ULONGLONG>(i + 1) << 16);
				if(rule.pseudo == static_cast<UINT>(part))
				{
					Check(ApplyDeclarations(winners, m_declarations, rule.firstDeclaration, rule.lastDeclaration, rank, pending));
				}
				else
				{
					Winner& winner = generated[rule.pseudo - 1];
					for(sysint j = rule.firstDeclaration; j < rule.lastDeclaration; j++)
					{
						const Declaration& declaration = m_declarations[j];
						ULONGLONG total = rank | (declaration.important ? 0x8000000000000000ULL : 0);
						if(CssContentProperty == declaration.property && total >= winner.rank)
						{
							winner.rank = total;
							winner.value = declaration.value;
						}
					}
				}
			}
		}
	}
	for(UINT side = 0; side < ARRAYSIZE(generated); side++)
	{
		style.generatedFirst[side] = generated[side].value.number;
		style.generatedCount[side] = generated[side].value.count;
	}
	const GumboAttribute* pInline = CssElementPart == part ? gumbo_get_attribute(&element.attributes, "style") : NULL;
	if(pInline)
	{
		TArray<Declaration> aValues;
		Check(ParseDeclarations(pInline->value, pInline->value + TStrLenChecked(pInline->value), aValues));
		Check(ApplyDeclarations(winners, aValues, 0, aValues.Length(), InlineRank, pending));
	}
	if(pending.Length())
	{
		Check(ResolveVariables(style, pending, winners));
	}
	if(CssMarkerPart == part && winners[CssContentProperty].rank)
	{
		style.hasGeneratedContent = true;
		style.generatedFirst[0] = winners[CssContentProperty].value.number;
		style.generatedCount[0] = winners[CssContentProperty].value.count;
	}
	if(winners[CssFontSizeProperty].rank)
	{
		ApplyValue(style, CssFontSizeProperty, winners[CssFontSizeProperty], initial, parent, rRootFont);
	}
	if(winners[CssDirectionProperty].rank)
	{
		ApplyValue(style, CssDirectionProperty, winners[CssDirectionProperty], initial, parent, rRootFont);
	}
	if(formState & (CssFormSimple | CssFormText | CssFormPicker))
	{
		if(formState & CssFormText)
		{
			style.cursor = CssCursorText;
		}
		if(winners[CssAppearanceProperty].rank)
		{
			ApplyValue(style, CssAppearanceProperty, winners[CssAppearanceProperty], initial, parent, rRootFont);
		}
		if(CssNone != style.display)
		{
			style.display = CssInlineBlock;
		}
		if(!style.appearanceNone)
		{
			bool disabled = 0 != (formState & CssFormDisabled);
			bool choice = 0 != (formState & CssFormChoice);
			bool edit = 0 != (formState & (CssFormText | CssFormPicker));
			style.background = disabled ? 0xefefefff : choice || edit ? 0xffffffff :
				pNode == m_pointerTargets.active ? 0xd1dff0ff : pNode == m_pointerTargets.hovered ? 0xe2eaf5ff : 0xf4f5f7ff;
			style.borderRadius = Pixels(choice || edit ? 2.0f : 4.0f);
			if(formState & CssFormRadio)
			{
				style.borderRadius.value = 50.0f;
				style.borderRadius.unit = CssPercent;
			}
			if(!edit)
			{
				style.textAlign = CssCenter;
			}
			if(disabled)
			{
				style.color = 0x747474ff;
			}
			for(UINT side = 0; side < 4; ++side)
			{
				style.borderWidth[side] = 1.0f;
				style.borderStyle[side] = CssBorderSolid;
				if(!choice)
				{
					style.padding[side] = Pixels(side == CssTop || side == CssBottom ? 3.0f : edit ? 5.0f : 10.0f);
				}
			}
		}
		if(pNode == m_pointerTargets.focused && m_pointerTargets.focusVisible)
		{
			style.outlineStyle = CssBorderSolid;
			style.outlineWidth = 2.0f;
			style.outlineColor = style.accentColor;
		}
	}
	if(GUMBO_NAMESPACE_HTML == element.tag_namespace && GUMBO_TAG_P == element.tag)
	{
		// Quirks mode suppresses the default leading margin at the start of the body.
		style.margin[CssTop] = Pixels(m_fQuirks && IsLeadingBodyParagraph(pNode) ? 0.0f : style.fontSize);
		style.margin[CssBottom] = Pixels(style.fontSize);
	}
	else if(GUMBO_NAMESPACE_HTML == element.tag_namespace && (GUMBO_TAG_UL == element.tag || GUMBO_TAG_OL == element.tag))
	{
		style.padding[style.rtl ? CssRightSide : CssLeftSide] = Pixels(40.0f);
		if(!IsNestedList(pNode))
		{
			style.margin[CssTop] = Pixels(style.fontSize);
			style.margin[CssBottom] = Pixels(style.fontSize);
		}
	}
	for(UINT i = 0; i < CssPropertyCount; i++)
	{
		if(i != CssFontSizeProperty && i != CssDirectionProperty && winners[i].rank)
		{
			ApplyValue(style, static_cast<TritonCssProperty>(i), winners[i], initial, parent, rRootFont);
		}
	}
	if(CssVisibleOverflow != style.overflowX && CssVisibleOverflow == style.overflowY)
	{
		style.overflowY = CssAutoOverflow;
	}
	else if(CssVisibleOverflow != style.overflowY && CssVisibleOverflow == style.overflowX)
	{
		style.overflowX = CssAutoOverflow;
	}
	for(UINT side = 0; side < 4; side++)
	{
		if(!winners[CssBorderTopColor + side].rank)
		{
			style.borderColor[side] = (formState & (CssFormSimple | CssFormText | CssFormPicker)) && !style.appearanceNone ? 0x747b85ff : style.color;
		}
	}
	UINT clipList = CssBackgroundClipList - CssBackgroundPositionList;
	UINT clipCount = style.backgroundListLength[clipList];
	if(clipCount)
	{
		UINT last = style.backgroundCount ? static_cast<UINT>(style.backgroundCount - 1) % clipCount : 0;
		style.backgroundColorClip = static_cast<TritonBackgroundBox>(m_layerValues[style.backgroundListStart[clipList] + last].option);
	}
	if(style.backgroundCount && (style.backgroundListLength[0] || style.backgroundListLength[1] || style.backgroundListLength[2] ||
		style.backgroundListLength[3] || clipCount))
	{
		sysint first = m_backgrounds.Length();
		for(sysint i = 0; i < style.backgroundCount; i++)
		{
			TritonBackgroundLayer layer = m_backgrounds[style.backgroundFirst + i];
			layer.fLayerValues = true;
			layer.repeat = style.backgroundRepeat;
			layer.fit = style.backgroundFit;
			layer.origin = CssBackgroundPaddingBox;
			CopyMemory(layer.position, style.backgroundPosition, sizeof(layer.position));
			CopyMemory(layer.size, style.backgroundSize, sizeof(layer.size));
			for(UINT list = 0; list < ARRAYSIZE(style.backgroundListLength); list++)
			{
				UINT length = style.backgroundListLength[list];
				if(length)
				{
					const TritonLayerValue& value = m_layerValues[style.backgroundListStart[list] + i % length];
					switch(CssBackgroundPositionList + list)
					{
					case CssBackgroundClipList:
						layer.clip = static_cast<TritonBackgroundBox>(value.option);
						break;
					case CssBackgroundOriginList:
						layer.origin = static_cast<TritonBackgroundBox>(value.option);
						break;
					case CssBackgroundRepeatList:
						layer.repeat = static_cast<TritonBackgroundRepeat>(value.option);
						break;
					case CssBackgroundSizeList:
						layer.fit = static_cast<TritonBackgroundFit>(value.option);
						layer.size[0] = ComputeLength(value.lengths[0], style.fontSize, rRootFont);
						layer.size[1] = ComputeLength(value.lengths[1], style.fontSize, rRootFont);
						break;
					case CssBackgroundPositionList:
						layer.position[0] = ComputeLength(value.lengths[0], style.fontSize, rRootFont);
						layer.position[1] = ComputeLength(value.lengths[1], style.fontSize, rRootFont);
						break;
					}
				}
			}
			Check(m_backgrounds.Append(layer));
		}
		style.backgroundFirst = first;
	}
	if(GUMBO_TAG_SVG == element.tag && GUMBO_NAMESPACE_SVG == element.tag_namespace)
	{
		style.width = ComputeLength(style.width, style.fontSize, rRootFont);
		style.height = ComputeLength(style.height, style.fontSize, rRootFont);
	}
	if(CssAbsolute == style.position || CssFixed == style.position)
	{
		style.floatSide = CssFloatNone;
	}
	if(CssFloatNone != style.floatSide || CssAbsolute == style.position || CssFixed == style.position || IsCssItemContainer(parent.display))
	{
		if(CssInline == style.display || CssInlineBlock == style.display)
		{
			style.display = CssBlock;
		}
		else if(CssInlineTable == style.display)
		{
			style.display = CssTable;
		}
		else if(CssInlineFlex == style.display)
		{
			style.display = CssFlex;
		}
		else if(CssInlineGrid == style.display)
		{
			style.display = CssGrid;
		}
		else if(IsCssItemContainer(parent.display) && IsCssTablePart(style.display))
		{
			style.display = CssBlock;
		}
	}
	Check(m_storage.status);

Cleanup:
	return hr;
}

HRESULT CTritonCssSheet::SetCounters (const TritonComputedStyle& style, sysint scope)
{
	HRESULT hr = S_OK;
	const ULONG names[] = {style.resetCounter, style.incrementCounter};
	for(UINT action = 0; action < ARRAYSIZE(names); action++)
	{
		if(!names[action])
		{
			continue;
		}
		PCSTR name = StringAt(names[action] - 1);
		sysint index = m_counters.Length();
		while(index > 0)
		{
			const CounterValue& value = m_counters[index - 1];
			if((action || value.scope == scope) && 0 == lstrcmpA(name, StringAt(value.name)))
			{
				break;
			}
			index--;
		}
		if(!index)
		{
			CounterValue value = {names[action] - 1, scope, 0};
			Check(m_counters.Append(value));
			index = m_counters.Length();
		}
		INT& actual = m_counters[index - 1].value;
		LONGLONG value = action ? static_cast<LONGLONG>(actual) + style.incrementValue : style.resetValue;
		actual = static_cast<INT>(min(static_cast<LONGLONG>(INT_MAX), max(static_cast<LONGLONG>(INT_MIN), value)));
	}

Cleanup:
	return hr;
}

VOID CTritonCssSheet::LeaveCounters (sysint scope)
{
	for(sysint i = m_counters.Length(); i-- > 0;)
	{
		if(scope == m_counters[i].scope)
		{
			m_counters.Remove(i, NULL);
		}
	}
}

HRESULT CTritonCssSheet::AppendGenerated (const GumboNode* pNode, const TritonComputedStyle& style, UINT side, CMemoryStream& text) const
{
	HRESULT hr = S_OK;
	ULONG written;
	for(UINT i = 0; i < style.generatedCount[side]; i++)
	{
		const GeneratedPart& part = m_generated[style.generatedFirst[side] + i];
		PCSTR value = StringAt(part.data);
		CHAR number[32];
		if(GeneratedPart::Attribute == part.kind)
		{
			const GumboAttribute* attr = gumbo_get_attribute(&pNode->v.element.attributes, value);
			value = attr ? attr->value : "";
		}
		else if(GeneratedPart::Counter == part.kind)
		{
			INT count = 0;
			for(sysint j = m_counters.Length(); j-- > 0;)
			{
				if(0 == lstrcmpA(value, StringAt(m_counters[j].name)))
				{
					count = m_counters[j].value;
					break;
				}
			}
			wsprintfA(number, "%d", count);
			value = number;
		}
		Check(text.Write(value, TStrLenChecked(value), &written));
	}
	if(text.DataRemaining())
	{
		Check(text.Write("", 1, &written));
	}

Cleanup:
	return hr;
}
