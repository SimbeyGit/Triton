// Private, per-projection storage. No allocation is shared across documents.
CTritonCssStorage::CTritonCssStorage () :
	m_head(NULL), m_size(0), status(S_OK)
{
}

CTritonCssStorage::~CTritonCssStorage ()
{
	while(m_head)
	{
		BYTE* bytes = reinterpret_cast<BYTE*>(m_head);
		m_head = m_head->next;
		__delete_array bytes;
	}
}

UINT CTritonCssStorage::Size () const
{
	return m_size;
}

PVOID CTritonCssStorage::Allocate (UINT bytes)
{
	const UINT limit = 4 * 1024 * 1024;
	if(FAILED(status) || bytes > 65536)
	{
		status = HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
		return NULL;
	}
	bytes = (bytes + 7) & ~7U;
	if(!m_head || bytes > m_head->capacity - m_head->used)
	{
		UINT capacity = max(bytes, 4096U);
		if(m_size + capacity + sizeof(Block) > limit)
		{
			status = HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
			return NULL;
		}
		BYTE* memory = __new BYTE[sizeof(Block) + capacity];
		if(!memory)
		{
			status = E_OUTOFMEMORY;
			return NULL;
		}
		Block* block = reinterpret_cast<Block*>(memory);
		block->next = m_head;
		block->used = 0;
		block->capacity = capacity;
		m_head = block;
		m_size += sizeof(Block) + capacity;
	}
	BYTE* result = reinterpret_cast<BYTE*>(m_head + 1) + m_head->used;
	m_head->used += bytes;
	return result;
}

PCSTR CTritonCssStorage::Copy (PCSTR start, PCSTR end)
{
	PSTR result = static_cast<PSTR>(Allocate(static_cast<UINT>(end - start) + 1));
	if(result)
	{
		CopyMemory(result, start, end - start);
		result[end - start] = 0;
	}
	return result;
}

void CTritonCssStorage::Swap (CTritonCssStorage& other)
{
	SwapData(m_head, other.m_head);
	SwapData(m_size, other.m_size);
	SwapData(status, other.status);
}

void CTritonCssSheet::TakeStorage (CTritonCssStorage& storage)
{
	m_storage.Swap(storage);
}

struct CssMathToken
{
	FLOAT value;
	TritonCssUnit unit;
	CHAR operation;
};

struct TritonCssMath
{
	const CssMathToken* tokens;
	UINT count;
	bool percent;
	bool nonnegative;
	FLOAT font;
	FLOAT root;
};

// Postfix programs are checked once, then evaluated at the actual containing
// block size. Numbers may scale a dimension but cannot be added to one.
static bool EvaluateMath (const TritonCssMath& program, FLOAT basis, FLOAT& result)
{
	FLOAT stack[64];
	UINT n = 0;
	for(UINT i = 0; i < program.count; ++i)
	{
		const CssMathToken& token = program.tokens[i];
		if(!token.operation)
		{
			FLOAT value = token.value;
			if(CssPercent == token.unit)
				value *= basis * 0.01f;
			else if(CssEm == token.unit)
				value *= program.font;
			else if(CssRem == token.unit)
				value *= program.root;
			stack[n++] = value;
		}
		else
		{
			if(n < 2)
				return false;
			FLOAT b = stack[--n];
			FLOAT& a = stack[n - 1];
			switch(token.operation)
			{
			case '+':
				a += b;
				break;
			case '-':
				a -= b;
				break;
			case '*':
				a *= b;
				break;
			case '/':
				if(!b)
					return false;
				a /= b;
				break;
			case '<':
				a = min(a, b);
				break;
			case '>':
				a = max(a, b);
				break;
			}
		}
		if(!(stack[n - 1] >= -1.0e8f && stack[n - 1] <= 1.0e8f))
			return false;
	}
	if(n != 1)
		return false;
	result = program.nonnegative ? max(0.0f, stack[0]) : stack[0];
	return true;
}

static bool IsMathLetter (CHAR ch)
{
	return 'a' <= (ch | 32) && (ch | 32) <= 'z';
}

struct CssMathParser
{
	PCSTR p;
	PCSTR end;
	FLOAT width;
	FLOAT height;
	bool viewport;
	CssMathToken tokens[64];
	TritonCssMath program;

	bool Emit (CHAR op)
	{
		if(program.count == ARRAYSIZE(tokens))
			return false;
		tokens[program.count++].operation = op;
		return true;
	}

	bool Atom (UINT depth, bool& number)
	{
		SkipSpace(p, end);
		if(depth > 12 || p == end || program.count == ARRAYSIZE(tokens))
			return false;
		PCSTR first = p;
		if('(' == *p || IsMathLetter(*p))
		{
			while(p < end && IsMathLetter(*p))
				++p;
			if(p == end || '(' != *p)
				return false;
			bool group = first == p || IsWord(first, p, "calc");
			bool clamp = IsWord(first, p, "clamp");
			bool minimum = IsWord(first, p, "min");
			if(!group && !clamp && !minimum && !IsWord(first, p, "max"))
				return false;
			++p;
			if(!Sum(depth + 1, number))
				return false;
			UINT args = 1;
			while(!group && p < end && ',' == *p)
			{
				++p;
				bool other;
				if(!Sum(depth + 1, other) || number != other)
					return false;
				++args;
				if(!clamp && !Emit(minimum ? '<' : '>'))
					return false;
			}
			if(clamp && (args != 3 || !Emit('<') || !Emit('>')))
				return false;
			if(p == end || ')' != *p)
				return false;
			++p;
			return true;
		}
		FLOAT unused;
		if(!ReadNumber(p, end, unused))
			return false;
		if(p < end && '%' == *p)
			++p;
		else
		{
			while(p < end && IsMathLetter(*p))
				++p;
		}
		TritonCssLength length = {};
		if(!ReadLengthToken(first, p, length, &viewport, width, height))
			return false;
		number = CssNumber == length.unit;
		program.percent |= CssPercent == length.unit;
		CssMathToken& token = tokens[program.count++];
		token.value = length.value;
		token.unit = length.unit;
		token.operation = 0;
		return true;
	}

	bool Product (UINT depth, bool& number)
	{
		if(!Atom(depth, number))
			return false;
		SkipSpace(p, end);
		while(p < end && ('*' == *p || '/' == *p))
		{
			CHAR op = *p++;
			bool other;
			if(!Atom(depth, other) || (!other && (!number || '/' == op)) || !Emit(op))
				return false;
			number = number && other;
			SkipSpace(p, end);
		}
		return true;
	}

	bool Sum (UINT depth, bool& number)
	{
		if(!Product(depth, number))
			return false;
		while(p < end && ('+' == *p || '-' == *p))
		{
			if(!IsSpace(p[-1]) || p + 1 == end || !IsSpace(p[1]))
				return false;
			CHAR op = *p++;
			bool other;
			if(!Product(depth, other) || number != other || !Emit(op))
				return false;
		}
		return true;
	}
};

bool CTritonCssSheet::ReadSize (PCSTR p, PCSTR end, TritonCssLength& length)
{
	SkipSpace(p, end);
	if(p == end || !IsMathLetter(*p) || IsWord(p, end, "auto"))
		return ReadLength(p, end, length);
	CssMathParser parser = {p, end, m_viewWidth, m_viewHeight};
	bool number;
	if(!parser.Atom(0, number))
		return false;
	SkipSpace(parser.p, end);
	if(parser.p != end)
		return false;
	TritonCssMath& program = parser.program;
	program.tokens = parser.tokens;
	program.font = 16.0f;
	program.root = 16.0f;
	FLOAT sample;
	if(!EvaluateMath(program, 100.0f, sample))
		return false;
	m_fViewportQueries |= parser.viewport;
	if(number)
	{
		length.unit = CssNumber;
		length.value = sample;
		return true;
	}
	TritonCssMath* stored = static_cast<TritonCssMath*>(m_storage.Allocate(sizeof(TritonCssMath) + sizeof(CssMathToken) * program.count));
	if(!stored)
		return false;
	*stored = program;
	CopyMemory(stored + 1, parser.tokens, sizeof(CssMathToken) * program.count);
	stored->tokens = reinterpret_cast<const CssMathToken*>(stored + 1);
	length.unit = CssMath;
	length.value = 0.0f;
	length.expression = stored;
	return true;
}
