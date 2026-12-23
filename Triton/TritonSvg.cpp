#include <windows.h>
#include <xmllite.h>
#include <math.h>
#include "Library\Core\CoreDefs.h"
#include "Library\Core\StringCore.h"
#include "Gumbo/gumbo.h"
#include "../tools/DWrite/dwrite.h"
#include "TritonCss.h"
#include "TritonSvg.h"
#include "TritonResources.h"

enum SvgTag
{
	SvgUnknown, SvgRoot, SvgGroup, SvgLink, SvgDefs, SvgSymbol, SvgUse, SvgPath, SvgRect, SvgCircle, SvgEllipse,
	SvgLine, SvgPolyline, SvgPolygon, SvgText, SvgLinearGradient, SvgRadialGradient, SvgStop, SvgStyleElement, SvgClipPath,
	SvgTextSpan, SvgImageElement, SvgMaskElement, SvgFilterElement, SvgFilterOffset, SvgFilterBlur, SvgFilterMerge, SvgFilterMergeNode
};

enum SvgAttribute
{
	SvgNoAttribute, SvgId, SvgWidth, SvgHeight, SvgX, SvgY, SvgViewBox, SvgAspect, SvgTransform, SvgStyle, SvgDisplay,
	SvgVisibility, SvgColor, SvgFill, SvgFillRule, SvgFillOpacity, SvgStroke, SvgStrokeWidth, SvgStrokeOpacity,
	SvgLineCap, SvgLineJoin, SvgMiterLimit, SvgDashArray, SvgDashOffset, SvgOpacity, SvgData, SvgPoints, SvgRX, SvgRY,
	SvgCX, SvgCY, SvgR, SvgX1, SvgY1, SvgX2, SvgY2, SvgFX, SvgFY, SvgHref, SvgGradientUnits, SvgGradientTransform,
	SvgSpreadMethod, SvgOffset, SvgStopColor, SvgStopOpacity, SvgFontFamily, SvgFontSize, SvgFontWeight, SvgTextAnchor,
	SvgClass, SvgClip, SvgClipRule, SvgClipUnits, SvgMask, SvgMaskUnits, SvgMaskContentUnits, SvgMaskType,
	SvgFilter, SvgFilterUnits, SvgPrimitiveUnits, SvgFilterInput, SvgDX, SvgDY, SvgDeviation, SvgFilterResult, SvgDominantBaseline, SvgTextBytes
};

static const PCSTR c_tags[] = {"", "svg", "g", "a", "defs", "symbol", "use", "path", "rect", "circle", "ellipse",
	"line", "polyline", "polygon", "text", "linearGradient", "radialGradient", "stop", "style", "clipPath", "tspan", "image", "mask",
	"filter", "feOffset", "feGaussianBlur", "feMerge", "feMergeNode"};
static const PCSTR c_attributes[] = {"", "id", "width", "height", "x", "y", "viewBox", "preserveAspectRatio", "transform",
	"style", "display", "visibility", "color", "fill", "fill-rule", "fill-opacity", "stroke", "stroke-width", "stroke-opacity",
	"stroke-linecap", "stroke-linejoin", "stroke-miterlimit", "stroke-dasharray", "stroke-dashoffset", "opacity", "d", "points",
	"rx", "ry", "cx", "cy", "r", "x1", "y1", "x2", "y2", "fx", "fy", "href", "gradientUnits", "gradientTransform",
	"spreadMethod", "offset", "stop-color", "stop-opacity", "font-family", "font-size", "font-weight", "text-anchor",
	"class", "clip-path", "clip-rule", "clipPathUnits", "mask", "maskUnits", "maskContentUnits", "mask-type",
	"filter", "filterUnits", "primitiveUnits", "in", "dx", "dy", "stdDeviation", "result", "dominant-baseline"};
static const WCHAR c_svgNamespace[] = L"http://www.w3.org/2000/svg";
static const WCHAR c_xlinkNamespace[] = L"http://www.w3.org/1999/xlink";
static const UINT c_maxDepth = 96;
static const UINT c_maxNodes = 8192;
static const UINT c_maxSegments = 65536;
static const FLOAT c_pi = 3.14159265359f;

struct CTritonSvg::Viewport
{
	FLOAT width;
	FLOAT height;
};

struct CTritonSvg::Presentation
{
	DWORD color;
	PCSTR fill;
	PCSTR stroke;
	PCSTR strokeWidth;
	PCSTR dash;
	PCSTR dashOffset;
	FLOAT fillOpacity;
	FLOAT strokeOpacity;
	FLOAT miter;
	D2D1_FILL_MODE rule;
	D2D1_CAP_STYLE cap;
	D2D1_LINE_JOIN join;
	bool fVisible;
	PCSTR fontFamily;
	FLOAT fontSize;
	UINT fontWeight;
	PCSTR textAnchor;
	bool centralBaseline;
};

static bool SvgSpace (CHAR ch)
{
	return ' ' == ch || '\t' == ch || '\r' == ch || '\n' == ch || '\f' == ch;
}

static VOID SkipWhite (PCSTR& p)
{
	while(SvgSpace(*p))
	{
		p++;
	}
}

static VOID SkipSeparator (PCSTR& p)
{
	SkipWhite(p);
	if(',' == *p)
	{
		p++;
		SkipWhite(p);
	}
}

static bool Digit (CHAR ch)
{
	return ch >= '0' && ch <= '9';
}

static bool SvgNumber (PCSTR& p, FLOAT& number)
{
	PCSTR start = p;
	SkipSeparator(start);
	PCSTR next = start;
	if('-' == *next || '+' == *next)
	{
		next++;
	}
	double value = 0.0;
	bool fDigits = Digit(*next);
	while(Digit(*next))
	{
		UINT digit = *next++ - '0';
		value = min(1.0e100, value * 10.0 + digit);
	}
	if('.' == *next)
	{
		next++;
		double fraction = 0.1;
		fDigits |= Digit(*next);
		while(Digit(*next))
		{
			value += (*next++ - '0') * fraction;
			fraction *= 0.1;
		}
	}
	if(!fDigits)
	{
		return false;
	}
	if(('e' == *next || 'E' == *next) && (Digit(next[1]) || '+' == next[1] || '-' == next[1]))
	{
		next++;
		bool fNegative = '-' == *next;
		if(fNegative || '+' == *next)
		{
			next++;
		}
		if(!Digit(*next))
		{
			return false;
		}
		UINT exponent = 0;
		while(Digit(*next))
		{
			UINT digit = *next++ - '0';
			exponent = min(128u, exponent * 10 + digit);
		}
		value *= pow(10.0, fNegative ? -static_cast<double>(exponent) : exponent);
	}
	if(value > 1.0e7)
	{
		return false;
	}
	number = static_cast<FLOAT>('-' == *start ? -value : value);
	p = next;
	return true;
}

static bool SvgWord (PCSTR p, PCSTR word)
{
	if(!p)
	{
		return false;
	}
	SkipWhite(p);
	while(*word && *p == *word)
	{
		p++;
		word++;
	}
	SkipWhite(p);
	return !*word && !*p;
}

static FLOAT SvgLength (PCSTR p, FLOAT reference, FLOAT fallback = 0.0f)
{
	FLOAT value;
	if(!p || !SvgNumber(p, value))
	{
		return fallback;
	}
	if(SvgWord(p, "%"))
	{
		return reference < 0.0f ? fallback : value * reference * 0.01f;
	}
	if(SvgWord(p, "") || SvgWord(p, "px"))
	{
		return value;
	}
	if(SvgWord(p, "pt"))
	{
		return value * (96.0f / 72.0f);
	}
	if(SvgWord(p, "pc"))
	{
		return value * 16.0f;
	}
	if(SvgWord(p, "in"))
	{
		return value * 96.0f;
	}
	if(SvgWord(p, "cm"))
	{
		return value * (96.0f / 2.54f);
	}
	if(SvgWord(p, "mm"))
	{
		return value * (96.0f / 25.4f);
	}
	return fallback;
}

static FLOAT Opacity (PCSTR p, FLOAT fallback = 1.0f)
{
	return max(0.0f, min(1.0f, SvgLength(p, 1.0f, fallback)));
}

static bool ReadViewBox (PCSTR p, D2D1_RECT_F& box)
{
	FLOAT width;
	FLOAT height;
	if(!p || !SvgNumber(p, box.left) || !SvgNumber(p, box.top) || !SvgNumber(p, width) || !SvgNumber(p, height) ||
		!SvgWord(p, "") || width < 0.0f || height < 0.0f)
	{
		return false;
	}
	box.right = box.left + width;
	box.bottom = box.top + height;
	return true;
}

static D2D1::Matrix3x2F FitViewBox (const D2D1_RECT_F& view, const D2D1_RECT_F& rect, PCSTR aspect)
{
	FLOAT sx = (rect.right - rect.left) / (view.right - view.left);
	FLOAT sy = (rect.bottom - rect.top) / (view.bottom - view.top);
	FLOAT x = rect.left;
	FLOAT y = rect.top;
	if(!SvgWord(aspect, "none"))
	{
		FLOAT ax = 0.5f;
		FLOAT ay = 0.5f;
		bool fSlice = false;
		if(aspect)
		{
			SkipWhite(aspect);
			if(TStrLenChecked(aspect) >= 8)
			{
				ax = 0 == memcmp(aspect, "xMin", 4) ? 0.0f : (0 == memcmp(aspect, "xMax", 4) ? 1.0f : 0.5f);
				ay = 0 == memcmp(aspect + 4, "YMin", 4) ? 0.0f : (0 == memcmp(aspect + 4, "YMax", 4) ? 1.0f : 0.5f);
				fSlice = SvgWord(aspect + 8, "slice");
			}
		}
		sx = sy = fSlice ? max(sx, sy) : min(sx, sy);
		x += ax * (rect.right - rect.left - sx * (view.right - view.left));
		y += ay * (rect.bottom - rect.top - sy * (view.bottom - view.top));
	}
	return D2D1::Matrix3x2F(sx, 0.0f, 0.0f, sy, x - sx * view.left, y - sy * view.top);
}

static D2D1::Matrix3x2F ReadTransform (PCSTR p)
{
	D2D1::Matrix3x2F result = D2D1::Matrix3x2F::Identity();
	if(!p)
	{
		return result;
	}
	SkipWhite(p);
	for(UINT steps = 0; *p && steps < 64; steps++)
	{
		PCSTR name = p;
		while(*p >= 'A' && *p <= 'z')
		{
			p++;
		}
		UINT length = static_cast<UINT>(p - name);
		SkipWhite(p);
		if('(' != *p++)
		{
			break;
		}
		FLOAT values[6];
		UINT count = 0;
		while(count < ARRAYSIZE(values) && SvgNumber(p, values[count]))
		{
			count++;
		}
		SkipWhite(p);
		if(')' != *p++)
		{
			break;
		}
		D2D1::Matrix3x2F step;
		if(6 == length && 0 == memcmp(name, "matrix", 6) && 6 == count)
		{
			step = D2D1::Matrix3x2F(values[0], values[1], values[2], values[3], values[4], values[5]);
		}
		else if(9 == length && 0 == memcmp(name, "translate", 9) && (1 == count || 2 == count))
		{
			step = D2D1::Matrix3x2F::Translation(values[0], 2 == count ? values[1] : 0.0f);
		}
		else if(5 == length && 0 == memcmp(name, "scale", 5) && (1 == count || 2 == count))
		{
			step = D2D1::Matrix3x2F::Scale(values[0], 2 == count ? values[1] : values[0]);
		}
		else if(6 == length && 0 == memcmp(name, "rotate", 6) && (1 == count || 3 == count))
		{
			FLOAT sine = sinf(values[0] * c_pi / 180.0f);
			FLOAT cosine = cosf(values[0] * c_pi / 180.0f);
			FLOAT cx = 3 == count ? values[1] : 0.0f;
			FLOAT cy = 3 == count ? values[2] : 0.0f;
			step = D2D1::Matrix3x2F(cosine, sine, -sine, cosine,
				cx * (1.0f - cosine) + cy * sine, cy * (1.0f - cosine) - cx * sine);
		}
		else if(5 == length && 0 == memcmp(name, "skew", 4) && ('X' == name[4] || 'Y' == name[4]) && 1 == count)
		{
			FLOAT tangent = tanf(values[0] * c_pi / 180.0f);
			step = D2D1::Matrix3x2F(1.0f, 'Y' == name[4] ? tangent : 0.0f, 'X' == name[4] ? tangent : 0.0f,
				1.0f, 0.0f, 0.0f);
		}
		else
		{
			break;
		}
		D2D1::Matrix3x2F combined = step * result;
		const FLOAT coefficients[] = {combined._11, combined._12, combined._21, combined._22, combined._31, combined._32};
		for(UINT i = 0; i < ARRAYSIZE(coefficients); i++)
		{
			if(!(fabsf(coefficients[i]) <= 1.0e8f))
			{
				return result;
			}
		}
		result = combined;
		SkipSeparator(p);
	}
	return result;
}

static UINT NameIndex (PCSTR name, const PCSTR* names, UINT count, bool fHtml)
{
	for(UINT i = 1; i < count; i++)
	{
		if(fHtml ? 0 == lstrcmpiA(name, names[i]) : 0 == strcmp(name, names[i]))
		{
			return i;
		}
	}
	return 0;
}

CTritonSvg::CTritonSvg () : m_width(300), m_height(150), m_fInline(false), m_base(NULL)
{
}

HRESULT CTritonSvg::AddAttribute (UINT name, PCSTR value, UINT length, bool fInline)
{
	HRESULT hr = S_OK;
	ULONG written;
	Attribute attr = {name, m_strings.DataRemaining(), fInline};
	CheckIfIgnore(length > 1024 * 1024 || length + attr.value > 8 * 1024 * 1024, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	if(SvgStyle == name)
	{
		for(PCSTR p = value; *p;)
		{
			SkipWhite(p);
			PCSTR start = p;
			while(*p && ':' != *p && ';' != *p)
			{
				p++;
			}
			if(':' != *p)
			{
				if(*p)
				{
					p++;
				}
				continue;
			}
			PCSTR endName = p++;
			while(endName > start && SvgSpace(endName[-1]))
			{
				endName--;
			}
			SkipWhite(p);
			PCSTR entry = p;
			while(*p && ';' != *p)
			{
				p++;
			}
			PCSTR end = p;
			while(end > entry && SvgSpace(end[-1]))
			{
				end--;
			}
			CHAR key[48];
			if(endName - start < ARRAYSIZE(key))
			{
				CopyMemory(key, start, endName - start);
				key[endName - start] = '\0';
				UINT property = NameIndex(key, c_attributes, ARRAYSIZE(c_attributes), true);
				if((property >= SvgDisplay && property <= SvgOpacity) || (property >= SvgStopColor && property <= SvgTextAnchor) ||
					SvgClip == property || SvgClipRule == property || SvgMask == property || SvgMaskType == property ||
					SvgFilter == property || SvgDominantBaseline == property)
				{
					Check(AddAttribute(property, entry, static_cast<UINT>(end - entry), true));
				}
			}
			if(*p)
			{
				p++;
			}
		}
	}
	else
	{
		Check(m_strings.Write(value, length, &written));
		Check(m_strings.Write("", 1, &written));
		Check(m_attributes.Append(attr));
	}

Cleanup:
	return hr;
}

HRESULT CTritonSvg::AddXmlAttribute (UINT name, PCWSTR value)
{
	HRESULT hr;
	PSTR buffer = NULL;
	INT bytes = WideCharToMultiByte(CP_UTF8, 0, value, -1, NULL, 0, NULL, NULL);
	CheckIfIgnore(bytes <= 0 || bytes > 1024 * 1024, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	buffer = __new CHAR[bytes];
	CheckAlloc(buffer);
	CheckIfGetLastError(!WideCharToMultiByte(CP_UTF8, 0, value, -1, buffer, bytes, NULL, NULL));
	hr = SvgTextBytes == name ? AddText(buffer, bytes - 1) : AddAttribute(name, buffer, bytes - 1);

Cleanup:
	SafeDeleteArray(buffer);
	return hr;
}

HRESULT CTritonSvg::AddText (PCSTR value, UINT length)
{
	HRESULT hr;
	ULONG written;
	CheckIfIgnore(length > 1024 * 1024 - m_text.DataRemaining(), HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
	hr = m_text.Write(value, length, &written);

Cleanup:
	return hr;
}

HRESULT CTritonSvg::ReadHtml (const GumboNode* pNode)
{
	HRESULT hr = S_OK;
	if(GUMBO_NODE_ELEMENT == pNode->type && GUMBO_NAMESPACE_SVG == pNode->v.element.tag_namespace)
	{
		const GumboElement& element = pNode->v.element;
		GumboStringPiece piece = element.original_tag;
		gumbo_tag_from_original_text(&piece);
		CHAR name[48];
		UINT tag = SvgUnknown;
		if(piece.length < ARRAYSIZE(name))
		{
			CopyMemory(name, piece.data, piece.length);
			name[piece.length] = '\0';
			tag = NameIndex(name, c_tags, ARRAYSIZE(c_tags), true);
		}
		CheckIfIgnore(m_nodes.Length() >= c_maxNodes, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
		sysint index = m_nodes.Length();
		Node node = {tag, m_attributes.Length(), 0, 0, m_text.DataRemaining()};
		node.image = -1;
		for(UINT i = 0; i < element.attributes.length; i++)
		{
			const GumboAttribute* pAttr = static_cast<const GumboAttribute*>(element.attributes.data[i]);
			if(GUMBO_ATTR_NAMESPACE_NONE == pAttr->attr_namespace || GUMBO_ATTR_NAMESPACE_XLINK == pAttr->attr_namespace)
			{
				UINT key = NameIndex(pAttr->name, c_attributes, ARRAYSIZE(c_attributes), true);
				if(key && (GUMBO_ATTR_NAMESPACE_NONE == pAttr->attr_namespace || SvgHref == key))
				{
					Check(AddAttribute(key, pAttr->value, TStrLenChecked(pAttr->value)));
				}
			}
		}
		node.endAttribute = m_attributes.Length();
		if(SvgImageElement == node.tag && m_resources)
		{
			PCSTR url = GetAttribute(node, SvgHref);
			if(url)
			{
				Check(m_resources->Image(url, m_base, &node.image));
			}
		}
		Check(m_nodes.Append(node));
		for(UINT i = 0; i < element.children.length; i++)
		{
			const GumboNode* pChild = static_cast<const GumboNode*>(element.children.data[i]);
			if((SvgText == tag || SvgTextSpan == tag || SvgStyleElement == tag) &&
				(GUMBO_NODE_TEXT == pChild->type || GUMBO_NODE_CDATA == pChild->type ||
				GUMBO_NODE_WHITESPACE == pChild->type))
			{
				Check(AddText(pChild->v.text.text, TStrLenChecked(pChild->v.text.text)));
			}
			else
			{
				Check(ReadHtml(pChild));
			}
		}
		m_nodes[index].end = m_nodes.Length();
		m_nodes[index].textEnd = m_text.DataRemaining();
	}

Cleanup:
	return hr;
}

HRESULT CTritonSvg::ReadXml (const BYTE* data, ULONG length)
{
	HRESULT hr;
	TStackRef<IStream> srStream;
	TStackRef<IXmlReader> srReader;
	LARGE_INTEGER zero = {0};
	ULONG written;
	sysint stack[c_maxDepth + 1];
	UINT open = 0;
	XmlNodeType type;
	Check(CreateStreamOnHGlobal(NULL, TRUE, &srStream));
	Check(srStream->Write(data, length, &written));
	Check(srStream->Seek(zero, STREAM_SEEK_SET, NULL));
	Check(CreateXmlReader(__uuidof(IXmlReader), reinterpret_cast<PVOID*>(&srReader), NULL));
	Check(srReader->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit));
	Check(srReader->SetProperty(XmlReaderProperty_MaxElementDepth, c_maxDepth));
	Check(srReader->SetInput(srStream));
	while(S_OK == (hr = srReader->Read(&type)))
	{
		if(XmlNodeType_Element == type)
		{
			PCWSTR ns;
			PCWSTR name;
			CHAR tagName[48];
			Check(srReader->GetNamespaceUri(&ns, NULL));
			Check(srReader->GetLocalName(&name, NULL));
			bool fSvg = 0 == lstrcmpW(ns, c_svgNamespace);
			UINT tag = fSvg && WideCharToMultiByte(CP_UTF8, 0, name, -1, tagName, ARRAYSIZE(tagName), NULL, NULL) ?
				NameIndex(tagName, c_tags, ARRAYSIZE(c_tags), false) : SvgUnknown;
			CheckIfIgnore(!open && (SvgRoot != tag || m_nodes.Length()), S_FALSE);
			CheckIfIgnore(m_nodes.Length() >= c_maxNodes, HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
			CheckIfIgnore(open >= ARRAYSIZE(stack), HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));
			bool fEmpty = FALSE != srReader->IsEmptyElement();
			Node node = {tag, m_attributes.Length(), 0, m_nodes.Length() + 1, m_text.DataRemaining(), m_text.DataRemaining()};
			node.image = -1;
			if(tag)
			{
				for(hr = srReader->MoveToFirstAttribute(); S_OK == hr; hr = srReader->MoveToNextAttribute())
				{
					CHAR attribute[48];
					Check(srReader->GetLocalName(&name, NULL));
					Check(srReader->GetNamespaceUri(&ns, NULL));
					UINT key = WideCharToMultiByte(CP_UTF8, 0, name, -1, attribute, ARRAYSIZE(attribute), NULL, NULL) ?
						NameIndex(attribute, c_attributes, ARRAYSIZE(c_attributes), false) : SvgNoAttribute;
					if(!key || (*ns && (SvgHref != key || 0 != lstrcmpW(ns, c_xlinkNamespace))))
					{
						continue;
					}
					PCWSTR value;
					Check(srReader->GetValue(&value, NULL));
					Check(AddXmlAttribute(key, value));
				}
				Check(hr);
				Check(srReader->MoveToElement());
			}
			node.endAttribute = m_attributes.Length();
			if(!fEmpty)
			{
				stack[open++] = m_nodes.Length();
			}
			Check(m_nodes.Append(node));
		}
		else if(XmlNodeType_EndElement == type)
		{
			CheckIfIgnore(!open, S_FALSE);
			m_nodes[stack[--open]].end = m_nodes.Length();
			m_nodes[stack[open]].textEnd = m_text.DataRemaining();
		}
		else if(open && (SvgText == m_nodes[stack[open - 1]].tag || SvgTextSpan == m_nodes[stack[open - 1]].tag ||
			SvgStyleElement == m_nodes[stack[open - 1]].tag) &&
			(XmlNodeType_Text == type || XmlNodeType_CDATA == type || XmlNodeType_Whitespace == type))
		{
			PCWSTR value;
			Check(srReader->GetValue(&value, NULL));
			Check(AddXmlAttribute(SvgTextBytes, value));
		}
	}
	Check(hr);
	hr = m_nodes.Length() && !open ? S_OK : S_FALSE;

Cleanup:
	return hr;
}

static bool SvgSelectorByte (CHAR ch)
{
	return ('a' <= ch && ch <= 'z') || ('A' <= ch && ch <= 'Z') || ('0' <= ch && ch <= '9') || '-' == ch || '_' == ch;
}

static bool SvgClassContains (PCSTR classes, PCSTR name, UINT length)
{
	if(classes)
	{
		while(*classes)
		{
			SkipWhite(classes);
			PCSTR end = classes;
			while(*end && !SvgSpace(*end))
			{
				end++;
			}
			if(static_cast<UINT>(end - classes) == length && 0 == memcmp(classes, name, length))
			{
				return true;
			}
			classes = end;
		}
	}
	return false;
}

UINT CTritonSvg::MatchSelector (const Node& node, PCSTR selector) const
{
	UINT rank = 1;
	SkipWhite(selector);
	if('*' == *selector)
	{
		selector++;
	}
	else if(SvgSelectorByte(*selector))
	{
		PCSTR start = selector;
		while(SvgSelectorByte(*selector))
		{
			selector++;
		}
		PCSTR tag = c_tags[node.tag];
		if(selector - start != TStrLenChecked(tag) || 0 != memcmp(start, tag, selector - start))
		{
			return 0;
		}
		rank++;
	}
	else if('.' != *selector && '#' != *selector)
	{
		return 0;
	}
	while('.' == *selector || '#' == *selector)
	{
		bool id = '#' == *selector++;
		PCSTR start = selector;
		while(SvgSelectorByte(*selector))
		{
			selector++;
		}
		if(start == selector || !SvgClassContains(GetAttribute(node, id ? SvgId : SvgClass), start,
			static_cast<UINT>(selector - start)))
		{
			return 0;
		}
		rank += id ? 0x10000 : 0x100;
	}
	SkipWhite(selector);
	return *selector ? 0 : rank;
}

HRESULT CTritonSvg::ReadStyleSheet (PCSTR p, PCSTR end)
{
	HRESULT hr = S_OK;
	ULONG written;
	while(p < end && m_rules.Length() < 256)
	{
		while(p < end && SvgSpace(*p))
		{
			p++;
		}
		if(end - p >= 2 && '/' == p[0] && '*' == p[1])
		{
			p += 2;
			while(end - p >= 2 && ('*' != p[0] || '/' != p[1]))
			{
				p++;
			}
			p += min(static_cast<sysint>(2), end - p);
			continue;
		}
		PCSTR selector = p;
		while(p < end && '{' != *p)
		{
			p++;
		}
		if(p == end)
		{
			break;
		}
		PCSTR ruleEnd = p++;
		PCSTR body = p;
		UINT nesting = 1;
		while(p < end && nesting)
		{
			if('{' == *p)
			{
				nesting++;
			}
			else if('}' == *p)
			{
				nesting--;
			}
			p++;
		}
		if(nesting || '@' == *selector || p - body > 4096)
		{
			continue;
		}
		CHAR declarations[4096];
		CopyMemory(declarations, body, p - body - 1);
		declarations[p - body - 1] = '\0';
		Rule rule = {0, m_attributes.Length(), 0};
		Check(AddAttribute(SvgStyle, declarations, static_cast<UINT>(p - body - 1)));
		rule.end = m_attributes.Length();
		while(rule.first < rule.end && selector < ruleEnd && m_rules.Length() < 256)
		{
			PCSTR next = selector;
			while(next < ruleEnd && ',' != *next)
			{
				next++;
			}
			rule.selector = m_strings.DataRemaining();
			Check(m_strings.Write(selector, static_cast<ULONG>(next - selector), &written));
			Check(m_strings.Write("", 1, &written));
			Check(m_rules.Append(rule));
			selector = next < ruleEnd ? next + 1 : ruleEnd;
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonSvg::ReadStyles (const GumboNode* pNode)
{
	HRESULT hr = S_OK;
	if(GUMBO_NODE_DOCUMENT == pNode->type)
	{
		const GumboVector& children = pNode->v.document.children;
		for(UINT i = 0; i < children.length; i++)
		{
			Check(ReadStyles(static_cast<const GumboNode*>(children.data[i])));
		}
	}
	else if(GUMBO_NODE_ELEMENT == pNode->type)
	{
		const GumboElement& element = pNode->v.element;
		bool style = GUMBO_TAG_STYLE == element.tag;
		const GumboAttribute* media = style ? gumbo_get_attribute(&element.attributes, "media") : NULL;
		for(UINT i = 0; i < element.children.length; i++)
		{
			const GumboNode* child = static_cast<const GumboNode*>(element.children.data[i]);
			if(style && (!media || SvgWord(media->value, "screen") || SvgWord(media->value, "all")) &&
				(GUMBO_NODE_TEXT == child->type || GUMBO_NODE_CDATA == child->type || GUMBO_NODE_WHITESPACE == child->type))
			{
				PCSTR css = child->v.text.text;
				Check(ReadStyleSheet(css, css + TStrLenChecked(css)));
			}
			else if(!style && GUMBO_TAG_TEMPLATE != element.tag)
			{
				Check(ReadStyles(child));
			}
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonSvg::ApplyStyles ()
{
	HRESULT hr = S_OK;
	if(m_rules.Length())
	{
		PCSTR strings = reinterpret_cast<PCSTR>(m_strings.GetReadPtr());
		for(sysint i = 0; i < m_nodes.Length(); i++)
		{
			Node& node = m_nodes[i];
			Attribute winners[SvgTextBytes] = {0};
			node.cssFirst = m_styles.Length();
			for(sysint j = 0; j < m_rules.Length(); j++)
			{
				const Rule& rule = m_rules[j];
				UINT rank = MatchSelector(node, strings + rule.selector);
				if(rank)
				{
					rank = (rank << 8) + static_cast<UINT>(j);
					for(sysint k = rule.first; k < rule.end; k++)
					{
						const Attribute& attr = m_attributes[k];
						Attribute& winner = winners[attr.name];
						if(rank >= winner.rank)
						{
							winner = attr;
							winner.rank = rank;
						}
					}
				}
			}
			for(UINT k = 1; k < ARRAYSIZE(winners); k++)
			{
				if(winners[k].rank)
				{
					Check(m_styles.Append(winners[k]));
				}
			}
			node.cssEnd = m_styles.Length();
		}
	}

Cleanup:
	return hr;
}

PCSTR CTritonSvg::GetAttribute (const Node& node, UINT name) const
{
	PCSTR fallback = NULL;
	for(sysint i = node.endAttribute; i-- > node.firstAttribute;)
	{
		const Attribute& attr = m_attributes[i];
		if(attr.name == name)
		{
			PCSTR value = reinterpret_cast<PCSTR>(m_strings.GetReadPtr()) + attr.value;
			if(attr.fInline)
			{
				return value;
			}
			if(!fallback)
			{
				fallback = value;
			}
		}
	}
	for(sysint i = node.cssEnd; i-- > node.cssFirst;)
	{
		const Attribute& attr = m_styles[i];
		if(attr.name == name)
		{
			return reinterpret_cast<PCSTR>(m_strings.GetReadPtr()) + attr.value;
		}
	}
	return fallback;
}

sysint CTritonSvg::FindReference (PCSTR id) const
{
	if(id && '#' == *id && id[1])
	{
		for(sysint i = 0; i < m_nodes.Length(); i++)
		{
			PCSTR candidate = GetAttribute(m_nodes[i], SvgId);
			if(candidate && 0 == strcmp(candidate, id + 1))
			{
				return i;
			}
		}
	}
	return -1;
}

VOID CTritonSvg::SetIntrinsicSize ()
{
	const Node& root = m_nodes[0];
	FLOAT width = SvgLength(GetAttribute(root, SvgWidth), -1.0f, -1.0f);
	FLOAT height = SvgLength(GetAttribute(root, SvgHeight), -1.0f, -1.0f);
	D2D1_RECT_F view;
	if(ReadViewBox(GetAttribute(root, SvgViewBox), view) && view.right > view.left && view.bottom > view.top)
	{
		FLOAT ratio = (view.right - view.left) / (view.bottom - view.top);
		if(width < 0.0f && height < 0.0f)
		{
			width = min(300.0f, 150.0f * ratio);
			height = width / ratio;
		}
		else if(width < 0.0f)
		{
			width = height * ratio;
		}
		else if(height < 0.0f)
		{
			height = width / ratio;
		}
	}
	m_width = width < 0.0f ? 300 : static_cast<UINT>(max(1.0f, min(width + 0.5f, 32768.0f)));
	m_height = height < 0.0f ? 150 : static_cast<UINT>(max(1.0f, min(height + 0.5f, 32768.0f)));
}

HRESULT CTritonSvg::FromHtml (const GumboNode* pNode, CTritonSvg** ppSvg, CTritonResources* resources, PCWSTR base)
{
	HRESULT hr;
	TStackRef<CTritonSvg> srSvg;
	*ppSvg = NULL;
	srSvg.Attach(__new CTritonSvg);
	CheckAlloc(srSvg);
	srSvg->m_resources.Set(resources);
	srSvg->m_base = base;
	Check(srSvg->ReadHtml(pNode));
	srSvg->m_base = NULL;
	CheckIfIgnore(!srSvg->m_nodes.Length() || SvgRoot != srSvg->m_nodes[0].tag, S_FALSE);
	const GumboNode* root = pNode;
	while(root->parent)
	{
		root = root->parent;
	}
	Check(srSvg->ReadStyles(root));
	Check(srSvg->ApplyStyles());
	srSvg->m_fInline = true;
	srSvg->SetIntrinsicSize();
	*ppSvg = srSvg.Detach();

Cleanup:
	return hr;
}

HRESULT CTritonSvg::FromXml (const BYTE* data, ULONG length, CTritonSvg** ppSvg)
{
	HRESULT hr;
	TStackRef<CTritonSvg> srSvg;
	*ppSvg = NULL;
	srSvg.Attach(__new CTritonSvg);
	CheckAlloc(srSvg);
	hr = srSvg->ReadXml(data, length);
	if(S_OK == hr)
	{
		const BYTE* text = srSvg->m_text.GetReadPtr();
		for(sysint i = 0; i < srSvg->m_nodes.Length(); i++)
		{
			const Node& node = srSvg->m_nodes[i];
			if(SvgStyleElement == node.tag && node.textEnd > node.textStart)
			{
				Check(srSvg->ReadStyleSheet(reinterpret_cast<PCSTR>(text + node.textStart), reinterpret_cast<PCSTR>(text + node.textEnd)));
			}
		}
		Check(srSvg->ApplyStyles());
		srSvg->SetIntrinsicSize();
		*ppSvg = srSvg.Detach();
	}
	else if(E_OUTOFMEMORY != hr)
	{
		hr = S_FALSE;
	}

Cleanup:
	return hr;
}

UINT CTritonSvg::Width () const
{
	return m_width;
}

UINT CTritonSvg::Height () const
{
	return m_height;
}

static bool SvgPoint (PCSTR& p, D2D1_POINT_2F& point, bool fRelative, const D2D1_POINT_2F& origin)
{
	if(!SvgNumber(p, point.x) || !SvgNumber(p, point.y))
	{
		return false;
	}
	if(fRelative)
	{
		point.x += origin.x;
		point.y += origin.y;
	}
	return fabsf(point.x) <= 1.0e7f && fabsf(point.y) <= 1.0e7f;
}

static bool SvgFlag (PCSTR& p, bool& flag)
{
	SkipSeparator(p);
	if('0' != *p && '1' != *p)
	{
		return false;
	}
	flag = '1' == *p++;
	return true;
}

static VOID ReadPath (PCSTR p, ID2D1GeometrySink* pSink, UINT& budget)
{
	D2D1_POINT_2F current = D2D1::Point2F();
	D2D1_POINT_2F start = current;
	D2D1_POINT_2F cubic = current;
	D2D1_POINT_2F quadratic = current;
	CHAR command = 0;
	CHAR previous = 0;
	bool fRelative = false;
	bool fOpen = false;
	for(; p && budget; budget--)
	{
		SkipSeparator(p);
		if((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z'))
		{
			fRelative = *p >= 'a';
			command = fRelative ? *p++ - 'a' + 'A' : *p++;
		}
		if(!*p && 'Z' != command)
		{
			break;
		}
		if('M' == command)
		{
			if(!SvgPoint(p, start, fRelative, current))
			{
				break;
			}
			if(fOpen)
			{
				pSink->EndFigure(D2D1_FIGURE_END_OPEN);
			}
			current = start;
			pSink->BeginFigure(start, D2D1_FIGURE_BEGIN_FILLED);
			fOpen = true;
			previous = 'M';
			command = 'L';
			continue;
		}
		if('Z' == command)
		{
			if(fOpen)
			{
				pSink->EndFigure(D2D1_FIGURE_END_CLOSED);
				current = start;
				fOpen = false;
			}
			previous = 'Z';
			command = 0;
			continue;
		}
		if(!fOpen)
		{
			if('Z' != previous)
			{
				break;
			}
			start = current;
			pSink->BeginFigure(start, D2D1_FIGURE_BEGIN_FILLED);
			fOpen = true;
		}
		D2D1_POINT_2F next = current;
		bool fValid = false;
		switch(command)
		{
		case 'L':
			fValid = SvgPoint(p, next, fRelative, current);
			break;
		case 'H':
			fValid = SvgNumber(p, next.x);
			next.x += fRelative ? current.x : 0.0f;
			break;
		case 'V':
			fValid = SvgNumber(p, next.y);
			next.y += fRelative ? current.y : 0.0f;
			break;
		case 'C':
		case 'S':
			{
				D2D1_BEZIER_SEGMENT bezier;
				if('S' == command)
				{
					bezier.point1 = 'C' == previous || 'S' == previous ?
						D2D1::Point2F(current.x * 2.0f - cubic.x, current.y * 2.0f - cubic.y) : current;
				}
				else if(!SvgPoint(p, bezier.point1, fRelative, current))
				{
					break;
				}
				fValid = SvgPoint(p, bezier.point2, fRelative, current) && SvgPoint(p, bezier.point3, fRelative, current);
				if(fValid)
				{
					pSink->AddBezier(bezier);
					cubic = bezier.point2;
					next = bezier.point3;
				}
			}
			break;
		case 'Q':
		case 'T':
			{
				D2D1_QUADRATIC_BEZIER_SEGMENT bezier;
				if('T' == command)
				{
					bezier.point1 = 'Q' == previous || 'T' == previous ?
						D2D1::Point2F(current.x * 2.0f - quadratic.x, current.y * 2.0f - quadratic.y) : current;
				}
				else if(!SvgPoint(p, bezier.point1, fRelative, current))
				{
					break;
				}
				fValid = SvgPoint(p, bezier.point2, fRelative, current);
				if(fValid)
				{
					pSink->AddQuadraticBezier(bezier);
					quadratic = bezier.point1;
					next = bezier.point2;
				}
			}
			break;
		case 'A':
			{
				D2D1_ARC_SEGMENT arc;
				bool large = false;
				bool clockwise = false;
				fValid = SvgNumber(p, arc.size.width) && SvgNumber(p, arc.size.height) && SvgNumber(p, arc.rotationAngle) &&
					SvgFlag(p, large) && SvgFlag(p, clockwise) && SvgPoint(p, arc.point, fRelative, current);
				if(fValid)
				{
					arc.size.width = fabsf(arc.size.width);
					arc.size.height = fabsf(arc.size.height);
					arc.arcSize = large ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL;
					arc.sweepDirection = clockwise ? D2D1_SWEEP_DIRECTION_CLOCKWISE : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE;
					next = arc.point;
					if(0.0f == arc.size.width || 0.0f == arc.size.height)
					{
						pSink->AddLine(next);
					}
					else if(next.x != current.x || next.y != current.y)
					{
						double angle = arc.rotationAngle * c_pi / 180.0;
						double dx = (current.x - next.x) * 0.5;
						double dy = (current.y - next.y) * 0.5;
						double rx = (cos(angle) * dx + sin(angle) * dy) / arc.size.width;
						double ry = (-sin(angle) * dx + cos(angle) * dy) / arc.size.height;
						double scale = sqrt(rx * rx + ry * ry);
						if(scale > 1.0)
						{
							arc.size.width = static_cast<FLOAT>(arc.size.width * scale);
							arc.size.height = static_cast<FLOAT>(arc.size.height * scale);
						}
						pSink->AddArc(arc);
					}
				}
			}
			break;
		}
		if(!fValid || fabsf(next.x) > 1.0e7f || fabsf(next.y) > 1.0e7f)
		{
			break;
		}
		if('L' == command || 'H' == command || 'V' == command)
		{
			pSink->AddLine(next);
		}
		current = next;
		previous = command;
	}
	if(fOpen)
	{
		pSink->EndFigure(D2D1_FIGURE_END_OPEN);
	}
}

static D2D1::Matrix3x2F Matrix (const D2D1_MATRIX_3X2_F& m)
{
	return D2D1::Matrix3x2F(m._11, m._12, m._21, m._22, m._31, m._32);
}

static D2D1_COLOR_F PaintColor (DWORD color, FLOAT opacity)
{
	return D2D1::ColorF(color >> 8, (color & 0xff) * opacity / 255.0f);
}

static bool SvgColorValue (PCSTR value, DWORD current, DWORD& color)
{
	if(!value || SvgWord(value, "currentColor") || SvgWord(value, "currentcolor"))
	{
		color = current;
		return true;
	}
	return ReadTritonCssColor(value, value + TStrLenChecked(value), color);
}

static PCSTR LocalPaintUrl (PCSTR p, CHAR (&id)[256])
{
	SkipWhite(p);
	if(TStrLenChecked(p) < 4 || 0 != memcmp(p, "url(", 4))
	{
		return NULL;
	}
	p += 4;
	SkipWhite(p);
	CHAR quote = '\'' == *p || '"' == *p ? *p++ : '\0';
	if('#' != *p)
	{
		return NULL;
	}
	UINT length = 0;
	while(*p && ')' != *p && *p != quote && !SvgSpace(*p) && length < ARRAYSIZE(id) - 1)
	{
		id[length++] = *p++;
	}
	id[length] = '\0';
	if(quote && *p++ != quote)
	{
		return NULL;
	}
	SkipWhite(p);
	return ')' == *p ? p + 1 : NULL;
}

HRESULT CTritonSvg::PaintBrush (ID2D1RenderTarget* pTarget, PCSTR value, DWORD currentColor, FLOAT opacity,
	const D2D1_RECT_F& bounds, const Viewport& viewport, ID2D1Brush** ppBrush) const
{
	HRESULT hr;
	CHAR id[256];
	PCSTR fallback = value ? LocalPaintUrl(value, id) : NULL;
	sysint reference = fallback ? FindReference(id) : -1;
	*ppBrush = NULL;
	if(reference >= 0 && (SvgLinearGradient == m_nodes[reference].tag || SvgRadialGradient == m_nodes[reference].tag))
	{
		const Node* pChain[16];
		UINT count = 0;
		while(reference >= 0 && count < ARRAYSIZE(pChain))
		{
			const Node& node = m_nodes[reference];
			if(SvgLinearGradient != node.tag && SvgRadialGradient != node.tag)
			{
				break;
			}
			pChain[count++] = &node;
			reference = FindReference(GetAttribute(node, SvgHref));
		}
		const Node& gradient = *pChain[0];
		const UINT properties[] = {SvgGradientUnits, SvgGradientTransform, SvgSpreadMethod, SvgX1, SvgY1, SvgX2, SvgY2,
			SvgCX, SvgCY, SvgR, SvgFX, SvgFY};
		PCSTR values[ARRAYSIZE(properties)] = {NULL};
		TArray<D2D1_GRADIENT_STOP> stops;
		for(UINT i = 0; i < count; i++)
		{
			const Node& node = *pChain[i];
			for(UINT j = 0; j < ARRAYSIZE(properties); j++)
			{
				if(!values[j])
				{
					values[j] = GetAttribute(node, properties[j]);
				}
			}
			if(!stops.Length())
			{
				DWORD baseColor = currentColor;
				SvgColorValue(GetAttribute(node, SvgColor), currentColor, baseColor);
				FLOAT at = 0.0f;
				for(sysint j = &node - &m_nodes[0] + 1; j < node.end && stops.Length() < 1024; j = m_nodes[j].end)
				{
					const Node& stop = m_nodes[j];
					if(SvgStop != stop.tag)
					{
						continue;
					}
					DWORD color = 0x000000ff;
					PCSTR text = GetAttribute(stop, SvgStopColor);
					if(text)
					{
						SvgColorValue(text, baseColor, color);
					}
					at = max(at, Opacity(GetAttribute(stop, SvgOffset), 0.0f));
					D2D1_GRADIENT_STOP entry = {at, PaintColor(color, opacity * Opacity(GetAttribute(stop, SvgStopOpacity)))};
					Check(stops.Append(entry));
				}
			}
		}
		bool fUserSpace = SvgWord(values[0], "userSpaceOnUse");
		FLOAT width = fUserSpace ? viewport.width : 1.0f;
		FLOAT height = fUserSpace ? viewport.height : 1.0f;
		if(stops.Length() && (fUserSpace || (bounds.right > bounds.left && bounds.bottom > bounds.top)))
		{
			D2D1::Matrix3x2F transform = ReadTransform(values[1]);
			if(!fUserSpace)
			{
				transform = transform * D2D1::Matrix3x2F(bounds.right - bounds.left, 0.0f, 0.0f,
					bounds.bottom - bounds.top, bounds.left, bounds.top);
			}
			D2D1_EXTEND_MODE extend = D2D1_EXTEND_MODE_CLAMP;
			if(SvgWord(values[2], "repeat"))
			{
				extend = D2D1_EXTEND_MODE_WRAP;
			}
			else if(SvgWord(values[2], "reflect"))
			{
				extend = D2D1_EXTEND_MODE_MIRROR;
			}
			D2D1_POINT_2F start = D2D1::Point2F(SvgLength(values[3], width), SvgLength(values[4], height));
			D2D1_POINT_2F end = D2D1::Point2F(SvgLength(values[5], width, width), SvgLength(values[6], height));
			FLOAT radius = SvgLength(values[9], sqrtf((width * width + height * height) * 0.5f),
				sqrtf((width * width + height * height) * 0.5f) * 0.5f);
			if(1 == stops.Length() || (SvgLinearGradient == gradient.tag && start.x == end.x && start.y == end.y) ||
				(SvgRadialGradient == gradient.tag && radius <= 0.0f))
			{
				TStackRef<ID2D1SolidColorBrush> srSolid;
				Check(pTarget->CreateSolidColorBrush(stops[stops.Length() - 1].color, &srSolid));
				*ppBrush = srSolid.Detach();
			}
			else
			{
				TStackRef<ID2D1GradientStopCollection> srStops;
				Check(pTarget->CreateGradientStopCollection(&stops[0], static_cast<UINT>(stops.Length()), D2D1_GAMMA_2_2, extend, &srStops));
				D2D1_BRUSH_PROPERTIES brush = D2D1::BrushProperties(1.0f, transform);
				if(SvgLinearGradient == gradient.tag)
				{
					TStackRef<ID2D1LinearGradientBrush> srGradient;
					Check(pTarget->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(start, end), brush, srStops, &srGradient));
					*ppBrush = srGradient.Detach();
				}
				else
				{
					D2D1_POINT_2F center = D2D1::Point2F(SvgLength(values[7], width, width * 0.5f),
						SvgLength(values[8], height, height * 0.5f));
					D2D1_POINT_2F focus = D2D1::Point2F(SvgLength(values[10], width, center.x) - center.x,
						SvgLength(values[11], height, center.y) - center.y);
					FLOAT distance = sqrtf(focus.x * focus.x + focus.y * focus.y);
					if(distance >= radius)
					{
						FLOAT scale = 0.999f * radius / distance;
						focus.x *= scale;
						focus.y *= scale;
					}
					TStackRef<ID2D1RadialGradientBrush> srGradient;
					Check(pTarget->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(center, focus, radius, radius),
						brush, srStops, &srGradient));
					*ppBrush = srGradient.Detach();
				}
			}
			goto Cleanup;
		}
	}
	{
		DWORD color;
		TStackRef<ID2D1SolidColorBrush> srSolid;
		CheckIfIgnore(!SvgColorValue(fallback ? fallback : value, currentColor, color) || !(color & 0xff) || opacity <= 0.0f, S_FALSE);
		Check(pTarget->CreateSolidColorBrush(PaintColor(color, opacity), &srSolid));
		*ppBrush = srSolid.Detach();
	}

Cleanup:
	return hr;
}

HRESULT CTritonSvg::Geometry (ID2D1Factory* pFactory, const Node& node, const Viewport& viewport, D2D1_FILL_MODE rule,
	UINT& budget, ID2D1Geometry** ppGeometry) const
{
	HRESULT hr = S_FALSE;
	*ppGeometry = NULL;
	if(SvgRect == node.tag)
	{
		FLOAT x = SvgLength(GetAttribute(node, SvgX), viewport.width);
		FLOAT y = SvgLength(GetAttribute(node, SvgY), viewport.height);
		FLOAT w = SvgLength(GetAttribute(node, SvgWidth), viewport.width);
		FLOAT h = SvgLength(GetAttribute(node, SvgHeight), viewport.height);
		CheckIfIgnore(w <= 0.0f || h <= 0.0f, S_FALSE);
		D2D1_RECT_F box = D2D1::RectF(x, y, x + w, y + h);
		FLOAT rx = SvgLength(GetAttribute(node, SvgRX), viewport.width, -1.0f);
		FLOAT ry = SvgLength(GetAttribute(node, SvgRY), viewport.height, -1.0f);
		rx = rx < 0.0f ? ry : rx;
		ry = ry < 0.0f ? rx : ry;
		if(rx > 0.0f && ry > 0.0f)
		{
			TStackRef<ID2D1RoundedRectangleGeometry> srGeometry;
			Check(pFactory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(box, min(rx, w * 0.5f), min(ry, h * 0.5f)), &srGeometry));
			*ppGeometry = srGeometry.Detach();
		}
		else
		{
			TStackRef<ID2D1RectangleGeometry> srGeometry;
			Check(pFactory->CreateRectangleGeometry(box, &srGeometry));
			*ppGeometry = srGeometry.Detach();
		}
	}
	else if(SvgCircle == node.tag || SvgEllipse == node.tag)
	{
		TStackRef<ID2D1EllipseGeometry> srGeometry;
		FLOAT rx;
		FLOAT ry;
		if(SvgCircle == node.tag)
		{
			rx = ry = SvgLength(GetAttribute(node, SvgR), sqrtf((viewport.width * viewport.width + viewport.height * viewport.height) * 0.5f));
		}
		else
		{
			rx = SvgLength(GetAttribute(node, SvgRX), viewport.width);
			ry = SvgLength(GetAttribute(node, SvgRY), viewport.height);
		}
		CheckIfIgnore(rx <= 0.0f || ry <= 0.0f, S_FALSE);
		D2D1_POINT_2F center = D2D1::Point2F(SvgLength(GetAttribute(node, SvgCX), viewport.width),
			SvgLength(GetAttribute(node, SvgCY), viewport.height));
		Check(pFactory->CreateEllipseGeometry(D2D1::Ellipse(center, rx, ry), &srGeometry));
		*ppGeometry = srGeometry.Detach();
	}
	else if(SvgPath == node.tag || SvgLine == node.tag || SvgPolyline == node.tag || SvgPolygon == node.tag)
	{
		TStackRef<ID2D1PathGeometry> srPath;
		TStackRef<ID2D1GeometrySink> srSink;
		Check(pFactory->CreatePathGeometry(&srPath));
		Check(srPath->Open(&srSink));
		srSink->SetFillMode(rule);
		if(SvgPath == node.tag)
		{
			ReadPath(GetAttribute(node, SvgData), srSink, budget);
		}
		else if(SvgLine == node.tag)
		{
			srSink->BeginFigure(D2D1::Point2F(SvgLength(GetAttribute(node, SvgX1), viewport.width),
				SvgLength(GetAttribute(node, SvgY1), viewport.height)), D2D1_FIGURE_BEGIN_HOLLOW);
			srSink->AddLine(D2D1::Point2F(SvgLength(GetAttribute(node, SvgX2), viewport.width),
				SvgLength(GetAttribute(node, SvgY2), viewport.height)));
			srSink->EndFigure(D2D1_FIGURE_END_OPEN);
		}
		else
		{
			PCSTR points = GetAttribute(node, SvgPoints);
			D2D1_POINT_2F point;
			if(points && SvgPoint(points, point, false, D2D1::Point2F()))
			{
				srSink->BeginFigure(point, D2D1_FIGURE_BEGIN_FILLED);
				while(budget && SvgPoint(points, point, false, D2D1::Point2F()))
				{
					srSink->AddLine(point);
					budget--;
				}
				srSink->EndFigure(SvgPolygon == node.tag ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
			}
		}
		Check(srSink->Close());
		*ppGeometry = srPath.Detach();
	}

Cleanup:
	return hr;
}

struct SvgTextStyleRange
{
	sysint node;
	UINT start;
	UINT end;
};

struct SvgTextPiece
{
	UINT start;
	PCSTR x;
	PCSTR y;
	PCSTR dx;
	PCSTR dy;
	PCSTR anchor;
	IDWriteTextLayout* layout;
	D2D1_POINT_2F origin;
	D2D1_SIZE_F size;
};

HRESULT CTritonSvg::RenderText (ID2D1RenderTarget* pTarget, IDWriteFactory* pWrite, const Node& node, const Viewport& viewport,
	const Presentation& style) const
{
	HRESULT hr;
	PWSTR text = NULL;
	TStackRef<IDWriteTextFormat> srFormat;
	TStackRef<IDWriteTextLayout> srLayout;
	TStackRef<ID2D1Brush> srBrush;
	WCHAR family[96];
	INT count;
	UINT length = node.textEnd - node.textStart;
	sysint firstChild = &node - &m_nodes[0] + 1;
	TArray<UINT> offsets;
	TArray<SvgTextStyleRange> spans;
	TArray<SvgTextPiece> pieces;
	D2D1_POINT_2F cursor = D2D1::Point2F();
	SvgTextPiece initial = {0, GetAttribute(node, SvgX), GetAttribute(node, SvgY),
		GetAttribute(node, SvgDX), GetAttribute(node, SvgDY), style.textAnchor};
	CheckIfIgnore(!pWrite || !length || !style.fontSize, S_OK);
	{
		PCSTR bytes = reinterpret_cast<PCSTR>(m_text.GetReadPtr()) + node.textStart;
		count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes, length, NULL, 0);
		CheckIfIgnore(count <= 0 || count > 16384, S_OK);
		text = __new WCHAR[count];
		CheckAlloc(text);
		CheckIfIgnore(!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes, length, text, count), S_OK);
		if(firstChild < node.end)
		{
			Check(offsets.Resize(count + 1));
		}
	}
	{
		UINT used = 0;
		bool fSpace = false;
		for(INT i = 0; i < count; i++)
		{
			WCHAR ch = text[i];
			if(offsets.Length())
			{
				offsets[i] = used;
			}
			if((ch < 128 && SvgSpace(static_cast<CHAR>(ch))) || 0x0085 == ch || 0x2028 == ch || 0x2029 == ch)
			{
				fSpace = used != 0;
			}
			else
			{
				if(fSpace)
				{
					text[used++] = L' ';
					fSpace = false;
				}
				text[used++] = ch;
			}
		}
		if(offsets.Length())
		{
			offsets[count] = used;
		}
		count = used;
	}
	CheckIfIgnore(!count, S_OK);
	{
		PCSTR p = style.fontFamily;
		SkipWhite(p);
		CHAR quote = '\'' == *p || '"' == *p ? *p++ : '\0';
		PCSTR end = p;
		while(*end && (quote ? *end != quote : *end != ','))
		{
			end++;
		}
		while(end > p && SvgSpace(end[-1]))
		{
			end--;
		}
		INT cch = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, p, static_cast<INT>(end - p), family, ARRAYSIZE(family) - 1);
		family[cch] = L'\0';
		PCWSTR name = family;
		if(!cch || 0 == lstrcmpiW(family, L"serif"))
		{
			name = L"Times New Roman";
		}
		else if(0 == lstrcmpiW(family, L"sans-serif"))
		{
			name = L"Segoe UI";
		}
		else if(0 == lstrcmpiW(family, L"monospace"))
		{
			name = L"Consolas";
		}
		Check(pWrite->CreateTextFormat(name, NULL, static_cast<DWRITE_FONT_WEIGHT>(style.fontWeight), DWRITE_FONT_STYLE_NORMAL,
			DWRITE_FONT_STRETCH_NORMAL, style.fontSize, L"en-US", &srFormat));
	}
	Check(srFormat->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
	Check(pieces.Append(initial));
	for(sysint i = firstChild; i < node.end && i - firstChild < 256; i++)
	{
		const Node& span = m_nodes[i];
		if(SvgTextSpan != span.tag || span.textStart >= span.textEnd)
		{
			continue;
		}
		PCSTR bytes = reinterpret_cast<PCSTR>(m_text.GetReadPtr()) + node.textStart;
		INT start = span.textStart == node.textStart ? 0 :
			MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes, span.textStart - node.textStart, NULL, 0);
		INT end = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes, span.textEnd - node.textStart, NULL, 0);
		if(start >= end || end >= offsets.Length() || offsets[start] == offsets[end])
		{
			continue;
		}
		SvgTextStyleRange range = {i, offsets[start], offsets[end]};
		Check(spans.Append(range));
		PCSTR x = GetAttribute(span, SvgX);
		PCSTR y = GetAttribute(span, SvgY);
		PCSTR dx = GetAttribute(span, SvgDX);
		PCSTR dy = GetAttribute(span, SvgDY);
		if(x || y || dx || dy)
		{
			if(pieces[pieces.Length() - 1].start != range.start)
			{
				SvgTextPiece piece = {range.start, NULL, NULL, NULL, NULL, NULL};
				Check(pieces.Append(piece));
			}
			SvgTextPiece& piece = pieces[pieces.Length() - 1];
			if(x)
			{
				piece.x = x;
			}
			if(y)
			{
				piece.y = y;
			}
			if(dx)
			{
				piece.dx = dx;
			}
			if(dy)
			{
				piece.dy = dy;
			}
			PCSTR anchor = GetAttribute(span, SvgTextAnchor);
			if(anchor && !SvgWord(anchor, "inherit"))
			{
				piece.anchor = anchor;
			}
		}
	}
	for(sysint i = 0; i < pieces.Length(); i++)
	{
		SvgTextPiece& piece = pieces[i];
		UINT end = i + 1 < pieces.Length() ? pieces[i + 1].start : static_cast<UINT>(count);
		Check(pWrite->CreateTextLayout(text + piece.start, end - piece.start, srFormat, 1.0e7f, 1.0e7f, &srLayout));
		for(sysint j = 0; j < spans.Length(); j++)
		{
			const SvgTextStyleRange& spanRange = spans[j];
			UINT first = max(spanRange.start, piece.start);
			UINT last = min(spanRange.end, end);
			if(first >= last)
			{
				continue;
			}
			const Node& span = m_nodes[spanRange.node];
			DWRITE_TEXT_RANGE range = {first - piece.start, last - first};
			FLOAT size = SvgLength(GetAttribute(span, SvgFontSize), style.fontSize, -1.0f);
			if(size > 0.0f)
			{
				Check(srLayout->SetFontSize(min(size, 4096.0f), range));
			}
			PCSTR weight = GetAttribute(span, SvgFontWeight);
			if(weight && !SvgWord(weight, "inherit"))
			{
				FLOAT value = SvgWord(weight, "bold") ? 700.0f : SvgLength(weight, 100.0f, 400.0f);
				UINT numericWeight = static_cast<UINT>(max(1.0f, min(999.0f, value)));
				Check(srLayout->SetFontWeight(static_cast<DWRITE_FONT_WEIGHT>(numericWeight), range));
			}
			PCSTR fill = GetAttribute(span, SvgFill);
			DWORD color = style.color;
			DWORD foreground = 0;
			SvgColorValue(GetAttribute(span, SvgColor), color, color);
			if(fill && (SvgWord(fill, "none") || SvgColorValue(fill, color, foreground)))
			{
				TStackRef<ID2D1SolidColorBrush> spanBrush;
				FLOAT opacity = Opacity(GetAttribute(span, SvgFillOpacity), style.fillOpacity) * Opacity(GetAttribute(span, SvgOpacity));
				Check(pTarget->CreateSolidColorBrush(D2D1::ColorF(foreground >> 8, (foreground & 0xff) * opacity / 255.0f), &spanBrush));
				Check(srLayout->SetDrawingEffect(spanBrush, range));
			}
		}
		DWRITE_TEXT_METRICS metrics;
		DWRITE_LINE_METRICS line = {0};
		UINT lines = 0;
		Check(srLayout->GetMetrics(&metrics));
		Check(srLayout->GetLineMetrics(&line, 1, &lines));
		cursor.x = SvgLength(piece.x, viewport.width, cursor.x) + SvgLength(piece.dx, viewport.width);
		cursor.y = SvgLength(piece.y, viewport.height, cursor.y) + SvgLength(piece.dy, viewport.height);
		piece.size = D2D1::SizeF(metrics.widthIncludingTrailingWhitespace, metrics.height);
		// Center the typographic line on y for central. The default y is the alphabetic baseline.
		FLOAT baseline = style.centralBaseline ? line.height * 0.5f : line.baseline;
		piece.origin = D2D1::Point2F(cursor.x, cursor.y - baseline);
		piece.layout = srLayout.Detach();
		cursor.x += piece.size.width;
	}
	for(sysint first = 0; first < pieces.Length();)
	{
		sysint end = first + 1;
		while(end < pieces.Length() && !pieces[end].x && !pieces[end].y)
		{
			end++;
		}
		const SvgTextPiece& last = pieces[end - 1];
		FLOAT advance = last.origin.x + last.size.width - pieces[first].origin.x;
		PCSTR anchor = pieces[first].anchor ? pieces[first].anchor : style.textAnchor;
		FLOAT offset = SvgWord(anchor, "middle") ? advance * 0.5f : (SvgWord(anchor, "end") ? advance : 0.0f);
		for(sysint i = first; i < end; i++)
		{
			SvgTextPiece& piece = pieces[i];
			FLOAT x = piece.origin.x - offset;
			FLOAT y = piece.origin.y;
			D2D1_RECT_F bounds = D2D1::RectF(x, y, x + piece.size.width, y + piece.size.height);
			Check(PaintBrush(pTarget, style.fill, style.color, style.fillOpacity, bounds, viewport, &srBrush));
			if(!srBrush && spans.Length())
			{
				TStackRef<ID2D1SolidColorBrush> transparent;
				Check(pTarget->CreateSolidColorBrush(D2D1::ColorF(0, 0.0f), &transparent));
				srBrush.Set(transparent);
			}
			if(srBrush)
			{
				pTarget->DrawTextLayout(D2D1::Point2F(x, y), piece.layout, srBrush);
				srBrush.Release();
			}
		}
		first = end;
	}
	hr = S_OK;

Cleanup:
	for(sysint i = 0; i < pieces.Length(); i++)
	{
		SafeRelease(pieces[i].layout);
	}
	SafeDeleteArray(text);
	return hr;
}

HRESULT CTritonSvg::ClipGeometry (ID2D1Factory* factory, const Node& node, const Viewport& viewport, UINT& budget,
	ID2D1Geometry** clip) const
{
	HRESULT hr = S_OK;
	CHAR id[256];
	TArray<ID2D1Geometry*> parts;
	TStackRef<ID2D1GeometryGroup> group;
	Viewport units = viewport;
	D2D1::Matrix3x2F matrix;
	*clip = NULL;
	PCSTR value = GetAttribute(node, SvgClip);
	CheckIfIgnore(!value || !LocalPaintUrl(value, id), S_OK);
	sysint index = FindReference(id);
	CheckIfIgnore(index < 0 || SvgClipPath != m_nodes[index].tag, S_OK);
	const Node& definition = m_nodes[index];
	bool objectUnits = SvgWord(GetAttribute(definition, SvgClipUnits), "objectBoundingBox");
	matrix = ReadTransform(GetAttribute(definition, SvgTransform));
	if(objectUnits)
	{
		TStackRef<ID2D1Geometry> target;
		D2D1_RECT_F bounds;
		Check(Geometry(factory, node, viewport, D2D1_FILL_MODE_WINDING, budget, &target));
		CheckIfIgnore(!target, S_OK);
		Check(target->GetBounds(NULL, &bounds));
		units.width = 1.0f;
		units.height = 1.0f;
		matrix = matrix * D2D1::Matrix3x2F(bounds.right - bounds.left, 0.0f, 0.0f,
			bounds.bottom - bounds.top, bounds.left, bounds.top);
	}
	for(sysint i = index + 1; i < definition.end && budget; i = m_nodes[i].end)
	{
		D2D1_FILL_MODE rule = SvgWord(GetAttribute(definition, SvgClipRule), "evenodd") ? D2D1_FILL_MODE_ALTERNATE : D2D1_FILL_MODE_WINDING;
		Check(CollectClipShapes(factory, i, units, matrix, rule, 0, budget, parts));
	}
	if(parts.Length())
	{
		Check(factory->CreateGeometryGroup(D2D1_FILL_MODE_WINDING, &parts[0], static_cast<UINT>(parts.Length()), &group));
		*clip = group.Detach();
	}
	else
	{
		TStackRef<ID2D1RectangleGeometry> empty;
		Check(factory->CreateRectangleGeometry(D2D1::RectF(), &empty));
		*clip = empty.Detach();
	}

Cleanup:
	for(sysint i = 0; i < parts.Length(); i++)
	{
		parts[i]->Release();
	}
	return hr;
}

HRESULT CTritonSvg::CollectClipShapes (ID2D1Factory* factory, sysint index, const Viewport& viewport,
	const D2D1::Matrix3x2F& parent, D2D1_FILL_MODE inherited, UINT depth, UINT& budget, TArray<ID2D1Geometry*>& parts) const
{
	HRESULT hr = S_OK;
	const Node& node = m_nodes[index];
	D2D1::Matrix3x2F transform;
	CheckIfIgnore(!budget || depth >= c_maxDepth || SvgWord(GetAttribute(node, SvgDisplay), "none"), S_OK);
	budget--;
	PCSTR clipRule = GetAttribute(node, SvgClipRule);
	D2D1_FILL_MODE rule = SvgWord(clipRule, "evenodd") ? D2D1_FILL_MODE_ALTERNATE :
		(SvgWord(clipRule, "nonzero") ? D2D1_FILL_MODE_WINDING : inherited);
	transform = ReadTransform(GetAttribute(node, SvgTransform)) * parent;
	if(node.tag >= SvgPath && node.tag <= SvgPolygon)
	{
		TStackRef<ID2D1Geometry> geometry;
		TStackRef<ID2D1TransformedGeometry> transformed;
		Check(Geometry(factory, node, viewport, rule, budget, &geometry));
		if(geometry)
		{
			Check(factory->CreateTransformedGeometry(geometry, transform, &transformed));
			Check(parts.Append(transformed));
			transformed.Detach();
		}
	}
	else if(SvgUse == node.tag)
	{
		sysint reference = FindReference(GetAttribute(node, SvgHref));
		if(reference >= 0)
		{
			FLOAT x = SvgLength(GetAttribute(node, SvgX), viewport.width);
			FLOAT y = SvgLength(GetAttribute(node, SvgY), viewport.height);
			transform = D2D1::Matrix3x2F::Translation(x, y) * transform;
			Check(CollectClipShapes(factory, reference, viewport, transform, rule, depth + 1, budget, parts));
		}
	}
	else if(SvgGroup == node.tag || SvgLink == node.tag)
	{
		for(sysint i = index + 1; i < node.end && budget; i = m_nodes[i].end)
		{
			Check(CollectClipShapes(factory, i, viewport, transform, rule, depth + 1, budget, parts));
		}
	}

Cleanup:
	return hr;
}

HRESULT CTritonSvg::MaskBrush (ID2D1RenderTarget* target, ID2D1Factory* factory, IDWriteFactory* write, const Node& node,
	const Viewport& viewport, UINT depth, UINT& budget, D2D1_RECT_F& region, ID2D1BitmapBrush** brush) const
{
	HRESULT hr = S_OK;
	CHAR id[256];
	PCSTR value = GetAttribute(node, SvgMask);
	TStackRef<ID2D1Geometry> geometry;
	TStackRef<IWICImagingFactory> imaging;
	TStackRef<IWICBitmap> pixels;
	TStackRef<ID2D1RenderTarget> raster;
	TStackRef<ID2D1Bitmap> bitmap;
	D2D1_RECT_F bounds = D2D1::RectF(0.0f, 0.0f, viewport.width, viewport.height);
	D2D1_MATRIX_3X2_F transform;
	D2D1::Matrix3x2F mapping;
	Viewport units = viewport;
	D2D1_RENDER_TARGET_PROPERTIES properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE);
	Presentation initial = {0x000000ff, "black", "none", NULL, NULL, NULL, 1.0f, 1.0f, 4.0f,
		D2D1_FILL_MODE_WINDING, D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_MITER_OR_BEVEL, true, "Segoe UI", 16.0f, 400, "start", false};
	D2D1_BITMAP_BRUSH_PROPERTIES sampling = D2D1::BitmapBrushProperties(D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP);
	D2D1_BRUSH_PROPERTIES placement;
	*brush = NULL;
	CheckIfIgnore(!value || !LocalPaintUrl(value, id), S_OK);
	sysint index = FindReference(id);
	CheckIfIgnore(index < 0 || SvgMaskElement != m_nodes[index].tag, S_OK);
	const Node& definition = m_nodes[index];
	Check(Geometry(factory, node, viewport, D2D1_FILL_MODE_WINDING, budget, &geometry));
	if(geometry)
	{
		Check(geometry->GetBounds(NULL, &bounds));
	}
	FLOAT width = bounds.right - bounds.left;
	FLOAT height = bounds.bottom - bounds.top;
	if(width <= 0.0f || height <= 0.0f)
	{
		hr = S_FALSE;
		goto Cleanup;
	}
	bool fUserRegion = SvgWord(GetAttribute(definition, SvgMaskUnits), "userSpaceOnUse");
	FLOAT referenceWidth = fUserRegion ? viewport.width : 1.0f;
	FLOAT referenceHeight = fUserRegion ? viewport.height : 1.0f;
	FLOAT x = SvgLength(GetAttribute(definition, SvgX), referenceWidth, -0.1f * referenceWidth);
	FLOAT y = SvgLength(GetAttribute(definition, SvgY), referenceHeight, -0.1f * referenceHeight);
	FLOAT maskWidth = SvgLength(GetAttribute(definition, SvgWidth), referenceWidth, 1.2f * referenceWidth);
	FLOAT maskHeight = SvgLength(GetAttribute(definition, SvgHeight), referenceHeight, 1.2f * referenceHeight);
	if(!fUserRegion)
	{
		x = bounds.left + x * width;
		y = bounds.top + y * height;
		maskWidth *= width;
		maskHeight *= height;
	}
	CheckIfIgnore(maskWidth <= 0.0f || maskHeight <= 0.0f, S_FALSE);
	region = D2D1::RectF(x, y, x + maskWidth, y + maskHeight);
	target->GetTransform(&transform);
	FLOAT scaleX = sqrtf(transform._11 * transform._11 + transform._12 * transform._12);
	FLOAT scaleY = sqrtf(transform._21 * transform._21 + transform._22 * transform._22);
	UINT rasterWidth = static_cast<UINT>(max(1.0f, min(1024.0f, ceilf(maskWidth * scaleX))));
	UINT rasterHeight = static_cast<UINT>(max(1.0f, min(1024.0f, ceilf(maskHeight * scaleY))));
	FLOAT px = rasterWidth / maskWidth;
	FLOAT py = rasterHeight / maskHeight;
	mapping = D2D1::Matrix3x2F(px, 0.0f, 0.0f, py, -x * px, -y * py);
	if(SvgWord(GetAttribute(definition, SvgMaskContentUnits), "objectBoundingBox"))
	{
		units.width = 1.0f;
		units.height = 1.0f;
		mapping = D2D1::Matrix3x2F(width, 0.0f, 0.0f, height, bounds.left, bounds.top) * mapping;
	}
	Check(CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&imaging)));
	Check(imaging->CreateBitmap(rasterWidth, rasterHeight, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &pixels));
	Check(factory->CreateWicBitmapRenderTarget(pixels, &properties, &raster));
	raster->SetDpi(96.0f, 96.0f);
	raster->SetTransform(mapping);
	raster->BeginDraw();
	raster->Clear(D2D1::ColorF(0, 0.0f));
	{
		HRESULT drawn = RenderNode(raster, factory, write, index, initial, units, depth + 1, budget, true, true);
		HRESULT ended = raster->EndDraw();
		Check(drawn);
		Check(ended);
	}
	raster.Release();
	if(!SvgWord(GetAttribute(definition, SvgMaskType), "alpha"))
	{
		TStackRef<IWICBitmapLock> lock;
		WICRect area = {0, 0, static_cast<INT>(rasterWidth), static_cast<INT>(rasterHeight)};
		UINT stride;
		UINT length;
		BYTE* data;
		Check(pixels->Lock(&area, WICBitmapLockWrite, &lock));
		Check(lock->GetStride(&stride));
		Check(lock->GetDataPointer(&length, &data));
		CheckIf(length < stride * (rasterHeight - 1) + rasterWidth * 4, E_UNEXPECTED);
		for(UINT row = 0; row < rasterHeight; row++)
		{
			BYTE* pixel = data + row * stride;
			for(UINT col = 0; col < rasterWidth; col++, pixel += 4)
			{
				pixel[3] = static_cast<BYTE>((19 * pixel[0] + 183 * pixel[1] + 54 * pixel[2] + 128) >> 8);
				pixel[0] = 0;
				pixel[1] = 0;
				pixel[2] = 0;
			}
		}
	}
	Check(target->CreateBitmapFromWicBitmap(pixels, NULL, &bitmap));
	placement = D2D1::BrushProperties(1.0f,
		D2D1::Matrix3x2F(1.0f / px, 0.0f, 0.0f, 1.0f / py, x, y));
	hr = target->CreateBitmapBrush(bitmap, &sampling, &placement, brush);

Cleanup:
	return hr;
}

bool CTritonSvg::FilterInput (const Node& node, const TArray<FilterResult>& results, FilterBranch& branch) const
{
	PCSTR input = GetAttribute(node, SvgFilterInput);
	if(!input)
	{
		return true;
	}
	if(SvgWord(input, "SourceGraphic"))
	{
		branch.offset = D2D1::Point2F();
		branch.deviations = D2D1::Point2F();
		return true;
	}
	for(sysint i = results.Length(); i-- > 0;)
	{
		if(0 == lstrcmpA(results[i].name, input))
		{
			branch = results[i].branch;
			return true;
		}
	}
	return false;
}

HRESULT CTritonSvg::ReadFilter (ID2D1Factory* factory, const Node& node, const Viewport& viewport, UINT& budget,
	D2D1_RECT_F& region, TArray<FilterBranch>& output) const
{
	HRESULT hr = S_FALSE;
	CHAR id[256];
	TStackRef<ID2D1Geometry> geometry;
	TArray<FilterResult> results;
	FilterBranch branch = {0};
	bool merged = false;
	D2D1_RECT_F bounds = D2D1::RectF(0.0f, 0.0f, viewport.width, viewport.height);
	PCSTR value = GetAttribute(node, SvgFilter);
	CheckIfIgnore(!value || !LocalPaintUrl(value, id), S_FALSE);
	sysint index = FindReference(id);
	CheckIfIgnore(index < 0 || SvgFilterElement != m_nodes[index].tag || m_nodes[index].end <= index + 1, S_FALSE);
	const Node& filter = m_nodes[index];
	CheckIfIgnore(filter.end - index > 65, S_FALSE);
	for(sysint i = index + 1; i < filter.end; i = m_nodes[i].end)
	{
		const Node& operation = m_nodes[i];
		if(SvgFilterMerge == operation.tag)
		{
			// A final merge composites independent source, offset and blur
			// branches. Filtering the composited result requires a raster graph.
			CheckIfIgnore(operation.end != filter.end, S_FALSE);
			merged = true;
			for(sysint j = i + 1; j < operation.end; j = m_nodes[j].end)
			{
				FilterBranch layer = branch;
				const Node& input = m_nodes[j];
				CheckIfIgnore(SvgFilterMergeNode != input.tag || !FilterInput(input, results, layer), S_FALSE);
				Check(output.Append(layer));
			}
			break;
		}
		CheckIfIgnore((SvgFilterOffset != operation.tag && SvgFilterBlur != operation.tag) ||
			!FilterInput(operation, results, branch), S_FALSE);
		if(SvgFilterOffset == operation.tag)
		{
			branch.offset.x += SvgLength(GetAttribute(operation, SvgDX), 1.0f);
			branch.offset.y += SvgLength(GetAttribute(operation, SvgDY), 1.0f);
		}
		else
		{
			PCSTR p = GetAttribute(operation, SvgDeviation);
			FLOAT x = 0.0f;
			FLOAT y;
			if(p)
			{
				CheckIfIgnore(!SvgNumber(p, x) || x < 0.0f, S_FALSE);
			}
			y = x;
			if(p && !SvgWord(p, ""))
			{
				CheckIfIgnore(!SvgNumber(p, y) || y < 0.0f || !SvgWord(p, ""), S_FALSE);
			}
			branch.deviations.x = sqrtf(branch.deviations.x * branch.deviations.x + x * x);
			branch.deviations.y = sqrtf(branch.deviations.y * branch.deviations.y + y * y);
		}
		PCSTR result = GetAttribute(operation, SvgFilterResult);
		if(result && *result)
		{
			FilterResult state = {result, branch};
			Check(results.Append(state));
		}
	}
	if(!merged)
	{
		Check(output.Append(branch));
	}
	Check(Geometry(factory, node, viewport, D2D1_FILL_MODE_WINDING, budget, &geometry));
	if(geometry)
	{
		Check(geometry->GetBounds(NULL, &bounds));
	}
	FLOAT width = bounds.right - bounds.left;
	FLOAT height = bounds.bottom - bounds.top;
	bool fUser = SvgWord(GetAttribute(filter, SvgFilterUnits), "userSpaceOnUse");
	FLOAT xUnit = fUser ? viewport.width : 1.0f;
	FLOAT yUnit = fUser ? viewport.height : 1.0f;
	FLOAT x = SvgLength(GetAttribute(filter, SvgX), xUnit, fUser ? bounds.left - 0.1f * width : -0.1f);
	FLOAT y = SvgLength(GetAttribute(filter, SvgY), yUnit, fUser ? bounds.top - 0.1f * height : -0.1f);
	FLOAT w = SvgLength(GetAttribute(filter, SvgWidth), xUnit, fUser ? 1.2f * width : 1.2f);
	FLOAT h = SvgLength(GetAttribute(filter, SvgHeight), yUnit, fUser ? 1.2f * height : 1.2f);
	if(!fUser)
	{
		x = bounds.left + x * width;
		y = bounds.top + y * height;
		w *= width;
		h *= height;
	}
	if(SvgWord(GetAttribute(filter, SvgPrimitiveUnits), "objectBoundingBox"))
	{
		for(sysint i = 0; i < output.Length(); i++)
		{
			output[i].offset.x *= width;
			output[i].offset.y *= height;
			output[i].deviations.x *= width;
			output[i].deviations.y *= height;
		}
	}
	region = D2D1::RectF(x, y, x + w, y + h);
	hr = S_OK;

Cleanup:
	return hr;
}

static VOID BlurSvgPixels (const BYTE* source, BYTE* destination, UINT width, UINT height, UINT stride, FLOAT deviation, bool fColumn)
{
	INT radius = static_cast<INT>(min(36.0f, ceilf(deviation * 3.0f)));
	FLOAT weights[73];
	FLOAT total = 0.0f;
	for(INT i = -radius; i <= radius; i++)
	{
		FLOAT position = deviation > 0.0f ? i / deviation : 0.0f;
		FLOAT weight = expf(-0.5f * position * position);
		weights[i + radius] = weight;
		total += weight;
	}
	for(INT i = 0; i <= 2 * radius; i++)
	{
		weights[i] /= total;
	}
	INT limit = fColumn ? height : width;
	UINT step = fColumn ? stride : 4;
	for(UINT y = 0; y < height; y++)
	{
		for(UINT x = 0; x < width; x++)
		{
			INT coordinate = fColumn ? y : x;
			const BYTE* from = source + y * stride + x * 4;
			BYTE* to = destination + y * stride + x * 4;
			FLOAT color[4] = {0};
			for(INT i = max(-radius, -coordinate); i <= min(radius, limit - coordinate - 1); i++)
			{
				const BYTE* pixel = from + i * static_cast<INT>(step);
				for(UINT k = 0; k < ARRAYSIZE(color); k++)
				{
					color[k] += weights[i + radius] * pixel[k];
				}
			}
			for(UINT k = 0; k < ARRAYSIZE(color); k++)
			{
				to[k] = static_cast<BYTE>(min(255.0f, color[k] + 0.5f));
			}
		}
	}
}

HRESULT CTritonSvg::DrawBlurred (ID2D1RenderTarget* target, ID2D1Factory* factory, IDWriteFactory* write, sysint index,
	const Presentation& parent, const Viewport& viewport, const D2D1_RECT_F& region, const D2D1_POINT_2F& offset,
	const D2D1_POINT_2F& deviations, UINT depth, UINT& budget, bool fReferenced, bool fMask) const
{
	HRESULT hr;
	TStackRef<IWICImagingFactory> imaging;
	TStackRef<IWICBitmap> pixels;
	TStackRef<ID2D1RenderTarget> surface;
	TStackRef<ID2D1Bitmap> bitmap;
	BYTE* scratch = NULL;
	FLOAT width = region.right - region.left;
	FLOAT height = region.bottom - region.top;
	D2D1_MATRIX_3X2_F world;
	target->GetTransform(&world);
	FLOAT scaleX = sqrtf(world._11 * world._11 + world._12 * world._12);
	FLOAT scaleY = sqrtf(world._21 * world._21 + world._22 * world._22);
	UINT cx = static_cast<UINT>(max(1.0f, min(256.0f, ceilf(width * scaleX))));
	UINT cy = static_cast<UINT>(max(1.0f, min(256.0f, ceilf(height * scaleY))));
	FLOAT sx = cx / width;
	FLOAT sy = cy / height;
	FLOAT dx = min(12.0f, sx * deviations.x);
	FLOAT dy = min(12.0f, sy * deviations.y);
	UINT cost = cx * cy * static_cast<UINT>(2.0f + 6.0f * (dx + dy)) / 256 + 1;
	D2D1_RENDER_TARGET_PROPERTIES properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE);
	CheckIfIgnore(cost >= budget, S_FALSE);
	budget -= cost;
	Check(CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&imaging)));
	Check(imaging->CreateBitmap(cx, cy, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &pixels));
	Check(factory->CreateWicBitmapRenderTarget(pixels, &properties, &surface));
	surface->SetDpi(96.0f, 96.0f);
	surface->SetTransform(D2D1::Matrix3x2F(sx, 0.0f, 0.0f, sy, -region.left * sx, -region.top * sy));
	surface->BeginDraw();
	surface->Clear(D2D1::ColorF(0, 0.0f));
	{
		HRESULT drawn = RenderNode(surface, factory, write, index, parent, viewport, depth + 1, budget, fReferenced, fMask, true);
		HRESULT ended = surface->EndDraw();
		Check(drawn);
		Check(ended);
	}
	surface.Release();
	{
		TStackRef<IWICBitmapLock> lock;
		WICRect area = {0, 0, static_cast<INT>(cx), static_cast<INT>(cy)};
		UINT stride;
		UINT bytes;
		BYTE* data;
		Check(pixels->Lock(&area, WICBitmapLockWrite, &lock));
		Check(lock->GetStride(&stride));
		Check(lock->GetDataPointer(&bytes, &data));
		CheckIf(bytes < stride * (cy - 1) + cx * 4, E_UNEXPECTED);
		scratch = __new BYTE[bytes];
		CheckAlloc(scratch);
		BlurSvgPixels(data, scratch, cx, cy, stride, dx, false);
		BlurSvgPixels(scratch, data, cx, cy, stride, dy, true);
	}
	Check(target->CreateBitmapFromWicBitmap(pixels, NULL, &bitmap));
	target->DrawBitmap(bitmap, D2D1::RectF(region.left + offset.x, region.top + offset.y, region.right + offset.x, region.bottom + offset.y));

Cleanup:
	SafeDeleteArray(scratch);
	return hr;
}

HRESULT CTritonSvg::RenderNode (ID2D1RenderTarget* pTarget, ID2D1Factory* pFactory, IDWriteFactory* pWrite, sysint index,
	const Presentation& parent,
	const Viewport& viewport, UINT depth, UINT& budget, bool fReferenced, bool fMask, bool fFilterSource) const
{
	HRESULT hr = S_OK;
	const Node& node = m_nodes[index];
	TStackRef<ID2D1Layer> srLayer;
	TStackRef<ID2D1Geometry> srClip;
	TStackRef<ID2D1BitmapBrush> srMask;
	D2D1_MATRIX_3X2_F original;
	D2D1_RECT_F maskRegion = D2D1::InfiniteRect();
	bool fTransform = false;
	bool fLayer = false;
	bool fClip = false;
	bool fFilterClip = false;
	Presentation style = parent;
	D2D1::Matrix3x2F transform;
	Viewport child = viewport;
	CheckIfIgnore(!budget || depth > c_maxDepth || SvgUnknown == node.tag || SvgDefs == node.tag ||
		(SvgLinearGradient <= node.tag && node.tag <= SvgClipPath) || (SvgSymbol == node.tag && !fReferenced) ||
		(SvgMaskElement == node.tag && !(fReferenced && fMask)) ||
		(SvgFilterElement <= node.tag && node.tag <= SvgFilterBlur) ||
		SvgWord(GetAttribute(node, SvgDisplay), "none"), S_OK);
	budget--;
	PCSTR visibility = GetAttribute(node, SvgVisibility);
	if(SvgWord(visibility, "visible"))
	{
		style.fVisible = true;
	}
	else if(SvgWord(visibility, "hidden") || SvgWord(visibility, "collapse"))
	{
		style.fVisible = false;
	}
	PCSTR color = GetAttribute(node, SvgColor);
	if(color && (index || !m_fInline))
	{
		SvgColorValue(color, parent.color, style.color);
	}
	PCSTR value = GetAttribute(node, SvgFill);
	if(value && !SvgWord(value, "inherit"))
	{
		style.fill = value;
	}
	value = GetAttribute(node, SvgStroke);
	if(value && !SvgWord(value, "inherit"))
	{
		style.stroke = value;
	}
	value = GetAttribute(node, SvgStrokeWidth);
	if(value && !SvgWord(value, "inherit"))
	{
		style.strokeWidth = value;
	}
	value = GetAttribute(node, SvgDashArray);
	if(value && !SvgWord(value, "inherit"))
	{
		style.dash = value;
	}
	value = GetAttribute(node, SvgDashOffset);
	if(value && !SvgWord(value, "inherit"))
	{
		style.dashOffset = value;
	}
	style.fillOpacity = Opacity(GetAttribute(node, SvgFillOpacity), style.fillOpacity);
	style.strokeOpacity = Opacity(GetAttribute(node, SvgStrokeOpacity), style.strokeOpacity);
	style.miter = max(1.0f, SvgLength(GetAttribute(node, SvgMiterLimit), 1.0f, style.miter));
	value = GetAttribute(node, SvgFillRule);
	if(SvgWord(value, "evenodd") || SvgWord(value, "nonzero"))
	{
		style.rule = SvgWord(value, "evenodd") ? D2D1_FILL_MODE_ALTERNATE : D2D1_FILL_MODE_WINDING;
	}
	value = GetAttribute(node, SvgLineCap);
	if(SvgWord(value, "round") || SvgWord(value, "square") || SvgWord(value, "butt"))
	{
		style.cap = SvgWord(value, "round") ? D2D1_CAP_STYLE_ROUND :
			(SvgWord(value, "square") ? D2D1_CAP_STYLE_SQUARE : D2D1_CAP_STYLE_FLAT);
	}
	value = GetAttribute(node, SvgLineJoin);
	if(SvgWord(value, "round") || SvgWord(value, "bevel") || SvgWord(value, "miter"))
	{
		style.join = SvgWord(value, "round") ? D2D1_LINE_JOIN_ROUND :
			(SvgWord(value, "bevel") ? D2D1_LINE_JOIN_BEVEL : D2D1_LINE_JOIN_MITER_OR_BEVEL);
	}
	value = GetAttribute(node, SvgFontFamily);
	if(value && !SvgWord(value, "inherit"))
	{
		style.fontFamily = value;
	}
	style.fontSize = max(0.0f, min(4096.0f, SvgLength(GetAttribute(node, SvgFontSize), style.fontSize, style.fontSize)));
	value = GetAttribute(node, SvgFontWeight);
	if(SvgWord(value, "bold"))
	{
		style.fontWeight = 700;
	}
	else if(SvgWord(value, "normal"))
	{
		style.fontWeight = 400;
	}
	else
	{
		style.fontWeight = static_cast<UINT>(max(1.0f, min(999.0f, SvgLength(value, 100.0f, static_cast<FLOAT>(style.fontWeight)))));
	}
	value = GetAttribute(node, SvgTextAnchor);
	if(value && !SvgWord(value, "inherit"))
	{
		style.textAnchor = value;
	}
	value = GetAttribute(node, SvgDominantBaseline);
	if(SvgWord(value, "central"))
	{
		style.centralBaseline = true;
	}
	else if(SvgWord(value, "auto") || SvgWord(value, "alphabetic"))
	{
		style.centralBaseline = false;
	}
	FLOAT opacity = fFilterSource || (m_fInline && !index) ? 1.0f : Opacity(GetAttribute(node, SvgOpacity));
	CheckIfIgnore(opacity <= 0.0f, S_OK);
	pTarget->GetTransform(&original);
	fTransform = true;
	transform = fFilterSource ? Matrix(original) : ReadTransform(GetAttribute(node, SvgTransform)) * Matrix(original);
	pTarget->SetTransform(transform);
	if(!fFilterSource && index && (SvgRoot == node.tag || SvgSymbol == node.tag))
	{
		FLOAT x = SvgLength(GetAttribute(node, SvgX), viewport.width);
		FLOAT y = SvgLength(GetAttribute(node, SvgY), viewport.height);
		child.width = SvgLength(GetAttribute(node, SvgWidth), viewport.width, viewport.width);
		child.height = SvgLength(GetAttribute(node, SvgHeight), viewport.height, viewport.height);
		CheckIfIgnore(child.width <= 0.0f || child.height <= 0.0f, S_OK);
		D2D1_RECT_F rect = D2D1::RectF(x, y, x + child.width, y + child.height);
		pTarget->PushAxisAlignedClip(rect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
		fClip = true;
		D2D1_RECT_F view;
		if(ReadViewBox(GetAttribute(node, SvgViewBox), view))
		{
			child.width = view.right - view.left;
			child.height = view.bottom - view.top;
			CheckIfIgnore(child.width <= 0.0f || child.height <= 0.0f, S_OK);
			pTarget->SetTransform(FitViewBox(view, rect, GetAttribute(node, SvgAspect)) * transform);
		}
		else
		{
			pTarget->SetTransform(D2D1::Matrix3x2F::Translation(x, y) * transform);
		}
	}
	if(!fFilterSource)
	{
		Check(ClipGeometry(pFactory, node, child, budget, &srClip));
	}
	if(!fMask && !fFilterSource)
	{
		Check(MaskBrush(pTarget, pFactory, pWrite, node, child, depth, budget, maskRegion, &srMask));
		CheckIfIgnore(S_FALSE == hr, S_OK);
	}
	if(opacity < 1.0f || srClip || srMask)
	{
		Check(pTarget->CreateLayer(&srLayer));
		pTarget->PushLayer(D2D1::LayerParameters(maskRegion, srClip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
			D2D1::IdentityMatrix(), opacity, srMask), srLayer);
		fLayer = true;
	}
	if(!fFilterSource)
	{
		D2D1_RECT_F region;
		TArray<FilterBranch> output;
		Check(ReadFilter(pFactory, node, child, budget, region, output));
		if(S_OK == hr)
		{
			CheckIfIgnore(!output.Length() || region.right <= region.left || region.bottom <= region.top, S_OK);
			D2D1_MATRIX_3X2_F current;
			pTarget->GetTransform(&current);
			pTarget->PushAxisAlignedClip(region, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
			fFilterClip = true;
			bool replay = output.Length() > 1;
			for(sysint i = 0; i < output.Length(); i++)
			{
				const FilterBranch& branch = output[i];
				pTarget->SetTransform(current);
				if(branch.deviations.x > 0.0f || branch.deviations.y > 0.0f)
				{
					Check(DrawBlurred(pTarget, pFactory, pWrite, index, parent, child, region, branch.offset, branch.deviations,
						depth, budget, fReferenced, fMask));
					if(S_OK == hr)
					{
						if(!replay)
						{
							goto Cleanup;
						}
						continue;
					}
				}
				transform = D2D1::Matrix3x2F::Translation(branch.offset.x, branch.offset.y) * Matrix(current);
				pTarget->SetTransform(transform);
				if(replay)
				{
					Check(RenderNode(pTarget, pFactory, pWrite, index, parent, child, depth + 1, budget, fReferenced, fMask, true));
				}
			}
			CheckIfIgnore(replay, S_OK);
		}
	}
	if(SvgUse == node.tag)
	{
		sysint target = FindReference(GetAttribute(node, SvgHref));
		if(target > 0)
		{
			FLOAT x = SvgLength(GetAttribute(node, SvgX), viewport.width);
			FLOAT y = SvgLength(GetAttribute(node, SvgY), viewport.height);
			if(SvgSymbol == m_nodes[target].tag || SvgRoot == m_nodes[target].tag)
			{
				child.width = SvgLength(GetAttribute(node, SvgWidth), viewport.width, viewport.width);
				child.height = SvgLength(GetAttribute(node, SvgHeight), viewport.height, viewport.height);
			}
			pTarget->SetTransform(D2D1::Matrix3x2F::Translation(x, y) * transform);
			Check(RenderNode(pTarget, pFactory, pWrite, target, style, child, depth + 1, budget, true, fMask));
		}
	}
	else if(SvgImageElement == node.tag)
	{
		if(style.fVisible && node.image >= 0 && m_resources)
		{
			const TritonResource& image = m_resources->Get(node.image);
			FLOAT x = SvgLength(GetAttribute(node, SvgX), child.width);
			FLOAT y = SvgLength(GetAttribute(node, SvgY), child.height);
			FLOAT width = SvgLength(GetAttribute(node, SvgWidth), child.width, static_cast<FLOAT>(image.width));
			FLOAT height = SvgLength(GetAttribute(node, SvgHeight), child.height, static_cast<FLOAT>(image.height));
			if(width > 0.0f && height > 0.0f && image.width && image.height)
			{
				D2D1_RECT_F rect = D2D1::RectF(x, y, x + width, y + height);
				D2D1_RECT_F intrinsic = D2D1::RectF(0.0f, 0.0f, static_cast<FLOAT>(image.width), static_cast<FLOAT>(image.height));
				D2D1::Matrix3x2F fit = FitViewBox(intrinsic, rect, GetAttribute(node, SvgAspect));
				D2D1_RECT_F draw = D2D1::RectF(fit._31, fit._32, fit._31 + image.width * fit._11, fit._32 + image.height * fit._22);
				TStackRef<ID2D1Bitmap> bitmap;
				if(image.srImage)
				{
					Check(pTarget->CreateBitmapFromWicBitmap(image.srImage, NULL, &bitmap));
				}
				pTarget->PushAxisAlignedClip(rect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				if(bitmap)
				{
					pTarget->DrawBitmap(bitmap, draw);
				}
				else if(image.srSvg)
				{
					hr = image.srSvg->Draw(pTarget, pWrite, draw, style.color);
				}
				pTarget->PopAxisAlignedClip();
				Check(hr);
			}
		}
	}
	else if(SvgText == node.tag)
	{
		if(style.fVisible)
		{
			Check(RenderText(pTarget, pWrite, node, viewport, style));
		}
	}
	else if(node.tag >= SvgPath && node.tag <= SvgPolygon)
	{
		if(style.fVisible)
		{
			TStackRef<ID2D1Geometry> srGeometry;
			Check(Geometry(pFactory, node, viewport, style.rule, budget, &srGeometry));
			if(srGeometry)
			{
				TStackRef<ID2D1Brush> srFill;
				TStackRef<ID2D1Brush> srStroke;
				D2D1_RECT_F bounds;
				Check(srGeometry->GetBounds(NULL, &bounds));
				Check(PaintBrush(pTarget, style.fill, style.color, style.fillOpacity, bounds, viewport, &srFill));
				if(srFill)
				{
					pTarget->FillGeometry(srGeometry, srFill);
				}
				FLOAT diagonal = sqrtf((viewport.width * viewport.width + viewport.height * viewport.height) * 0.5f);
				FLOAT width = SvgLength(style.strokeWidth, diagonal, 1.0f);
				if(width > 0.0f)
				{
					Check(PaintBrush(pTarget, style.stroke, style.color, style.strokeOpacity, bounds, viewport, &srStroke));
				}
				if(srStroke)
				{
					TStackRef<ID2D1StrokeStyle> srStrokeStyle;
					FLOAT dash[128];
					UINT count = 0;
					FLOAT total = 0.0f;
					PCSTR p = style.dash;
					if(p && !SvgWord(p, "none"))
					{
						while(count < ARRAYSIZE(dash) / 2 && SvgNumber(p, dash[count]) && dash[count] >= 0.0f)
						{
							total += dash[count];
							dash[count++] /= width;
						}
						if(!SvgWord(p, "") || total <= 0.0f)
						{
							count = 0;
						}
					}
					if(count & 1)
					{
						CopyMemory(dash + count, dash, count * sizeof(FLOAT));
						count *= 2;
					}
					D2D1_STROKE_STYLE_PROPERTIES properties = D2D1::StrokeStyleProperties(style.cap, style.cap, style.cap,
						style.join, style.miter, count ? D2D1_DASH_STYLE_CUSTOM : D2D1_DASH_STYLE_SOLID,
						count ? SvgLength(style.dashOffset, diagonal) / width : 0.0f);
					Check(pFactory->CreateStrokeStyle(properties, count ? dash : NULL, count, &srStrokeStyle));
					pTarget->DrawGeometry(srGeometry, srStroke, width, srStrokeStyle);
				}
			}
		}
	}
	else
	{
		for(sysint i = index + 1; i < node.end && budget; i = m_nodes[i].end)
		{
			Check(RenderNode(pTarget, pFactory, pWrite, i, style, child, depth + 1, budget, false, fMask));
		}
	}
	hr = S_OK;

Cleanup:
	if(fFilterClip)
	{
		pTarget->PopAxisAlignedClip();
	}
	if(fLayer)
	{
		pTarget->PopLayer();
	}
	if(fClip)
	{
		pTarget->PopAxisAlignedClip();
	}
	if(fTransform)
	{
		pTarget->SetTransform(original);
	}
	return hr;
}

HRESULT CTritonSvg::Draw (ID2D1RenderTarget* pTarget, IDWriteFactory* pWrite, const D2D1_RECT_F& rect, DWORD color) const
{
	HRESULT hr = S_OK;
	TStackRef<ID2D1Factory> srFactory;
	D2D1_MATRIX_3X2_F original;
	bool fClip = false;
	Viewport viewport = {rect.right - rect.left, rect.bottom - rect.top};
	D2D1::Matrix3x2F transform = D2D1::Matrix3x2F::Translation(rect.left, rect.top);
	Presentation style = {color, "black", "none", NULL, NULL, NULL, 1.0f, 1.0f, 4.0f, D2D1_FILL_MODE_WINDING,
		D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_MITER_OR_BEVEL, true, "serif", 16.0f, 400, "start", false};
	CheckIfIgnore(viewport.width <= 0.0f || viewport.height <= 0.0f, S_OK);
	pTarget->GetFactory(&srFactory);
	pTarget->GetTransform(&original);
	D2D1_RECT_F view;
	if(ReadViewBox(GetAttribute(m_nodes[0], SvgViewBox), view))
	{
		viewport.width = view.right - view.left;
		viewport.height = view.bottom - view.top;
		CheckIfIgnore(viewport.width <= 0.0f || viewport.height <= 0.0f, S_OK);
		transform = FitViewBox(view, rect, GetAttribute(m_nodes[0], SvgAspect));
	}
	pTarget->PushAxisAlignedClip(rect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
	fClip = true;
	pTarget->SetTransform(transform * Matrix(original));
	UINT budget = c_maxSegments;
	hr = RenderNode(pTarget, srFactory, pWrite, 0, style, viewport, 0, budget, false);

Cleanup:
	if(fClip)
	{
		pTarget->SetTransform(original);
		pTarget->PopAxisAlignedClip();
	}
	return hr;
}
