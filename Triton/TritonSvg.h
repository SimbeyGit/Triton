#pragma once

#include "Library\Core\BaseUnknown.h"
#include "Library\Core\Array.h"
#include "Library\Core\MemoryStream.h"
#include "../tools/D2D/d2d1.h"

struct GumboInternalNode;
struct IDWriteFactory;
class CTritonResources;

// Device-independent SVG source and presentation data for an HTML replaced element.
class CTritonSvg : public CBaseUnknown
{
	struct Node
	{
		UINT tag;
		sysint firstAttribute;
		sysint endAttribute;
		sysint end;
		ULONG textStart;
		ULONG textEnd;
		sysint cssFirst;
		sysint cssEnd;
		sysint image;
	};
	struct Attribute
	{
		UINT name;
		ULONG value;
		bool fInline;
		UINT rank;
	};
	struct Rule
	{
		ULONG selector;
		sysint first;
		sysint end;
	};
	struct Presentation;
	struct Viewport;
	struct FilterBranch
	{
		D2D1_POINT_2F offset;
		D2D1_POINT_2F deviations;
	};
	struct FilterResult
	{
		PCSTR name;
		FilterBranch branch;
	};
	TArray<Node> m_nodes;
	TArray<Attribute> m_attributes;
	TArray<Attribute> m_styles;
	TArray<Rule> m_rules;
	CMemoryStream m_strings;
	CMemoryStream m_text;
	UINT m_width;
	UINT m_height;
	bool m_fInline;
	TStackRef<CTritonResources> m_resources;
	PCWSTR m_base;

	CTritonSvg ();
	HRESULT AddAttribute (UINT name, PCSTR value, UINT length, bool fInline = false);
	HRESULT AddXmlAttribute (UINT name, PCWSTR value);
	HRESULT AddText (PCSTR value, UINT length);
	HRESULT ReadHtml (const GumboInternalNode* pNode);
	HRESULT ReadXml (const BYTE* data, ULONG length);
	HRESULT ReadStyles (const GumboInternalNode* pNode);
	HRESULT ReadStyleSheet (PCSTR start, PCSTR end);
	HRESULT ApplyStyles ();
	UINT MatchSelector (const Node& node, PCSTR selector) const;
	HRESULT ClipGeometry (ID2D1Factory* factory, const Node& node, const Viewport& viewport, UINT& budget,
		ID2D1Geometry** clip) const;
	HRESULT CollectClipShapes (ID2D1Factory* factory, sysint index, const Viewport& viewport,
		const D2D1::Matrix3x2F& parent, D2D1_FILL_MODE inherited, UINT depth, UINT& budget, TArray<ID2D1Geometry*>& parts) const;
	HRESULT MaskBrush (ID2D1RenderTarget* target, ID2D1Factory* factory, IDWriteFactory* write, const Node& node,
		const Viewport& viewport, UINT depth, UINT& budget, D2D1_RECT_F& region, ID2D1BitmapBrush** brush) const;
	HRESULT ReadFilter (ID2D1Factory* factory, const Node& node, const Viewport& viewport, UINT& budget,
		D2D1_RECT_F& region, TArray<FilterBranch>& output) const;
	bool FilterInput (const Node& node, const TArray<FilterResult>& results, FilterBranch& branch) const;
	HRESULT DrawBlurred (ID2D1RenderTarget* target, ID2D1Factory* factory, IDWriteFactory* write, sysint index,
		const Presentation& parent, const Viewport& viewport, const D2D1_RECT_F& region, const D2D1_POINT_2F& offset,
		const D2D1_POINT_2F& deviations, UINT depth, UINT& budget, bool fReferenced, bool fMask) const;
	VOID SetIntrinsicSize ();
	PCSTR GetAttribute (const Node& node, UINT name) const;
	sysint FindReference (PCSTR id) const;
	HRESULT RenderNode (ID2D1RenderTarget* pTarget, ID2D1Factory* pFactory, IDWriteFactory* pWrite, sysint index, const Presentation& parent,
		const Viewport& viewport, UINT depth, UINT& budget, bool fReferenced, bool fMask = false, bool fFilterSource = false) const;
	HRESULT RenderText (ID2D1RenderTarget* pTarget, IDWriteFactory* pWrite, const Node& node, const Viewport& viewport,
		const Presentation& style) const;
	HRESULT PaintBrush (ID2D1RenderTarget* pTarget, PCSTR value, DWORD currentColor, FLOAT opacity,
		const D2D1_RECT_F& bounds, const Viewport& viewport, ID2D1Brush** ppBrush) const;
	HRESULT Geometry (ID2D1Factory* pFactory, const Node& node, const Viewport& viewport, D2D1_FILL_MODE rule,
		UINT& budget, ID2D1Geometry** ppGeometry) const;

public:
	virtual HRESULT VirtualQueryInterface (REFIID, PVOID* ppvObject)
	{
		*ppvObject = NULL;
		return E_NOINTERFACE;
	}
	static HRESULT FromHtml (const GumboInternalNode* pNode, CTritonSvg** ppSvg, CTritonResources* resources = NULL,
		PCWSTR base = NULL);
	static HRESULT FromXml (const BYTE* data, ULONG length, CTritonSvg** ppSvg);
	UINT Width () const;
	UINT Height () const;
	HRESULT Draw (ID2D1RenderTarget* pTarget, IDWriteFactory* pWrite, const D2D1_RECT_F& rect, DWORD color) const;
};
