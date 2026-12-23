#include <windows.h>
#include <math.h>
#include "TritonPagination.h"
#include "TritonPrintDisplay.h"

class CTritonPrintRecorder : public ITritonRenderSink
{
	typedef CTritonPrintDisplay::Command Command;

	CTritonPrintDisplay& m_display;
	const CTritonPrintView* m_view;
	D2D1_MATRIX_3X2_F m_base;
	D2D1_MATRIX_3X2_F m_current;
	FLOAT m_scrollX;
	FLOAT m_scrollY;
	bool m_fixed;
	HRESULT m_hr;
	ULONG m_work;
	TArray<DWRITE_LINE_METRICS> m_lines;
	TMap<ULONG_PTR, BYTE> m_styledText;

	CTritonPrintRecorder& operator= (const CTritonPrintRecorder&);

	VOID Append (const Command& command)
	{
		if(SUCCEEDED(m_hr))
		{
			if(m_display.m_commands.Length() >= 524288)
			{
				m_hr = HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA);
			}
			else
			{
				m_hr = m_display.m_commands.Append(command);
			}
		}
	}

	VOID Transform (const D2D1_MATRIX_3X2_F& value)
	{
		if(0 != memcmp(&m_current, &value, sizeof(value)))
		{
			Command command = {Command::Transform};
			command.data.transform = value;
			Append(command);
			m_current = value;
		}
	}

	VOID Text (FLOAT x, FLOAT y, IDWriteTextLayout* layout, DWORD color, const TritonTextColor* overrides,
		sysint count, const TritonTextPaintRange& range)
	{
		if(SUCCEEDED(m_hr) && count)
		{
			ULONG_PTR key = reinterpret_cast<ULONG_PTR>(layout);
			BYTE prepared;
			if(FAILED(m_styledText.Find(key, &prepared)))
			{
				m_hr = PrepareTritonTextEffects(layout, overrides, count);
				if(SUCCEEDED(m_hr))
				{
					m_hr = m_styledText.Add(key, 1);
				}
			}
		}
		Command command = {Command::Text, {x, y}, color};
		command.data.text.layout = layout;
		command.data.text.overrides = overrides;
		command.data.text.count = count;
		command.data.text.range = range;
		Append(command);
	}

	VOID Record (const CTritonPrintView& view, const D2D1_RECT_F& source, const D2D1_RECT_F& destination,
		const D2D1_MATRIX_3X2_F& parent, TritonReplayLayer layer, bool embedded, sysint scope)
	{
		if(FAILED(m_hr))
		{
			return;
		}
		ULONG cost = static_cast<ULONG>(view.Display().PaintCount());
		if(cost > 33554432UL - m_work)
		{
			m_hr = HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA);
			return;
		}
		m_work += cost;
		const CTritonPrintView* previous = m_view;
		D2D1_MATRIX_3X2_F previousBase = m_base;
		D2D1_MATRIX_3X2_F previousTransform = m_current;
		FLOAT previousX = m_scrollX;
		FLOAT previousY = m_scrollY;
		bool previousFixed = m_fixed;

		m_view = &view;
		m_fixed = false;
		m_scrollX = embedded ? source.left : 0.0f;
		m_scrollY = embedded ? source.top : 0.0f;
		m_base = D2D1::Matrix3x2F::Translation(destination.left - (embedded ? 0.0f : source.left),
			destination.top - (embedded ? 0.0f : source.top)) * *D2D1::Matrix3x2F::ReinterpretBaseType(&parent);
		Transform(parent);
		PushClip(destination);
		if(TritonReplayFixed != layer)
		{
			FillBox(destination, view.Display().GetBackground());
		}
		view.Display().Replay(*this, source.top, source.bottom, NULL, source.right, 0, 0, layer, scope);
		PopClip();

		m_view = previous;
		m_base = previousBase;
		m_scrollX = previousX;
		m_scrollY = previousY;
		m_fixed = previousFixed;
		Transform(previousTransform);
	}

public:
	explicit CTritonPrintRecorder (CTritonPrintDisplay& display) :
		m_display(display),
		m_view(NULL),
		m_base(D2D1::IdentityMatrix()),
		m_current(D2D1::IdentityMatrix()),
		m_scrollX(0.0f),
		m_scrollY(0.0f),
		m_fixed(false),
		m_hr(S_OK),
		m_work(0)
	{
	}

	HRESULT Page (const CTritonPaginatedDocument& document, const TArray<TritonPrintRegion>& regions)
	{
		const TritonPrintSheet& sheet = document.Geometry().sheet;
		FillBox(D2D1::RectF(0.0f, 0.0f, sheet.width, sheet.height), 0xffffffff);
		for(sysint i = 0; i < regions.Length() && SUCCEEDED(m_hr); i++)
		{
			const TritonPrintRegion& region = regions[i];
			if(region.destination.left < region.destination.right && region.destination.top < region.destination.bottom)
			{
				Record(document.View(), region.source, region.destination, D2D1::IdentityMatrix(),
					TritonPrintRegion::Fixed == region.kind ? TritonReplayFixed : TritonReplayFlow, false, region.element);
			}
		}
		return m_hr;
	}

	HRESULT Decoration (const CTritonPaginatedDocument& document, UINT band, UINT page)
	{
		HRESULT hr = S_OK;
		CStackBSTR slots[3];
		TStackRef<IDWriteTextFormat> format;
		IDWriteFactory2* write = document.PrintWrite();
		CheckIfIgnore(!document.Decorations().HasBand(band), S_OK);
		Check(document.Decorations().Expand(band, page, static_cast<UINT>(document.Pages().Length()), slots));
		Check(write->CreateTextFormat(L"Segoe UI", NULL, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
			DWRITE_FONT_STRETCH_NORMAL, 11.0f, L"", &format));
		Check(format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
		Check(format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER));
		D2D1_RECT_F rect = document.DecorationBand(band);
		FLOAT width = rect.right - rect.left;
		// Give an isolated field the full width. Divide occupied slots into
		// disjoint bands so literal text, even with a long URL, cannot overlap.
		const DWRITE_TEXT_ALIGNMENT align[] = {DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_TRAILING};
		for(UINT i = 0; i < ARRAYSIZE(slots); i++)
		{
			if(!slots[i])
			{
				continue;
			}
			FLOAT begin = 0.0f, end = width;
			if(1 == i)
			{
				FLOAT limit = (slots[0] || slots[2]) ? width / 3.0f : 0.0f;
				begin = limit;
				end -= limit;
			}
			else if(!i)
			{
				end = slots[1] ? width / 3.0f : (slots[2] ? width / 2.0f : width);
			}
			else
			{
				begin = slots[1] ? 2.0f * width / 3.0f : (slots[0] ? width / 2.0f : 0.0f);
			}
			TStackRef<IDWriteTextLayout> layout;
			D2D1_RECT_F clip = D2D1::RectF(rect.left + begin, rect.top, rect.left + end, rect.bottom);
			Check(format->SetTextAlignment(align[i]));
			Check(write->CreateTextLayout(slots[i], SysStringLen(slots[i]), format, end - begin, rect.bottom - rect.top, &layout));
			Check(m_display.m_labels.Append(layout));
			PushClip(clip);
			DrawTextFragment(clip.left, clip.top, layout, 0x000000ff, NULL, 0);
			PopClip();
			layout.Detach();
			Check(m_hr);
		}

	Cleanup:
		return hr;
	}

	virtual VOID SetFixed (bool fixed)
	{
		m_fixed = fixed;
	}

	virtual VOID SetAffine (const D2D1_MATRIX_3X2_F* affine)
	{
		D2D1::Matrix3x2F placement = D2D1::Matrix3x2F::Translation(m_fixed ? 0.0f : -m_scrollX, m_fixed ? 0.0f : -m_scrollY) *
			*D2D1::Matrix3x2F::ReinterpretBaseType(&m_base);
		Transform(affine ? *D2D1::Matrix3x2F::ReinterpretBaseType(affine) * placement : placement);
	}

	virtual VOID DrawTextFragment (FLOAT x, FLOAT y, IDWriteTextLayout* layout, DWORD color,
		const TritonTextColor* overrides, sysint count)
	{
		const TritonTextPaintRange all = {0, UINT_MAX};
		Text(x, y, layout, color, overrides, count, all);
	}

	virtual VOID DrawTextFragmentInBand (FLOAT x, FLOAT y, IDWriteTextLayout* layout, DWORD color,
		const TritonTextColor* overrides, sysint count, FLOAT top, FLOAT bottom)
	{
		HRESULT hr;
		UINT lines = 0;
		TritonTextPaintRange range = {UINT_MAX, 0};
		FLOAT position = y;
		UINT offset = 0;
		CheckIfIgnore(FAILED(m_hr), m_hr);
		hr = layout->GetLineMetrics(NULL, 0, &lines);
		if(HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) != hr)
		{
			Check(hr);
		}
		CheckIf(lines > TritonPrintMaxUnits, HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
		if(lines)
		{
			Check(m_lines.Resize(lines));
			Check(layout->GetLineMetrics(&m_lines[0], lines, &lines));
		}
		for(UINT i = 0; i < lines; i++)
		{
			const DWRITE_LINE_METRICS& line = m_lines[i];
			if(position < bottom && position + line.height > top)
			{
				range.first = min(range.first, offset);
				range.last = offset + line.length;
			}
			offset += line.length;
			position += line.height;
		}
		if(range.first < range.last)
		{
			Text(x, y, layout, color, overrides, count, range);
		}
		hr = S_OK;

	Cleanup:
		if(FAILED(hr))
		{
			m_hr = hr;
		}
	}

	virtual VOID FillBox (const D2D1_RECT_F& rect, DWORD color)
	{
		if(color & 0xff)
		{
			Command command = {Command::Box, rect, color};
			Append(command);
		}
	}

	virtual VOID FillDot (const D2D1_RECT_F& rect, DWORD color)
	{
		Command command = {Command::Dot, rect, color};
		Append(command);
	}

	virtual VOID DrawImage (const D2D1_RECT_F& rect, IWICBitmapSource* image)
	{
		Command command = {Command::Image, rect};
		command.data.image = image;
		Append(command);
	}

	virtual VOID StrokeRoundedBox (const D2D1_RECT_F& rect, FLOAT radius, FLOAT width, DWORD color)
	{
		Command command = {Command::RoundedBorder, rect, color, radius};
		command.data.strokeWidth = width;
		Append(command);
	}

	virtual VOID DrawSvg (const D2D1_RECT_F& rect, const CTritonSvg& svg, DWORD color)
	{
		Command command = {Command::Svg, rect, color};
		command.data.svg = &svg;
		Append(command);
	}


	virtual bool DrawInlineFrame (sysint element, const D2D1_RECT_F& rect)
	{
		const TArray<TritonPrintedFrame>& frames = m_view->Frames();
		for(sysint i = 0; i < frames.Length(); i++)
		{
			const TritonPrintedFrame& frame = frames[i];
			if(frame.element == element)
			{
				FillBox(rect, 0xffffffff);
				D2D1_RECT_F source = {frame.scrollX, frame.scrollY, frame.scrollX + rect.right - rect.left,
					frame.scrollY + rect.bottom - rect.top};
				D2D1_MATRIX_3X2_F parent = m_current;
				Record(*frame.view, source, rect, parent, TritonReplayAll, true, -1);
				return true;
			}
		}
		return false;
	}

	virtual VOID FillGradient (const D2D1_RECT_F& rect, const TritonGradientGeometry& geometry,
		const D2D1_GRADIENT_STOP* stops, UINT count, bool radial)
	{
		if(SUCCEEDED(m_hr))
		{
			Command command = {Command::Gradient, rect};
			command.data.gradient.geometry = geometry;
			command.data.gradient.first = m_display.m_stops.Length();
			command.data.gradient.count = count;
			command.data.gradient.radial = radial;
			if(count > static_cast<UINT>(524288 - m_display.m_stops.Length()))
			{
				m_hr = HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA);
			}
			for(UINT i = 0; i < count && SUCCEEDED(m_hr); i++)
			{
				m_hr = m_display.m_stops.Append(stops[i]);
			}
			Append(command);
		}
	}

	virtual VOID PushClip (const D2D1_RECT_F& rect)
	{
		Command command = {Command::Clip, rect};
		Append(command);
	}

	virtual VOID PopClip ()
	{
		Command command = {Command::EndClip};
		Append(command);
	}

	virtual VOID PushRoundedClip (const D2D1_RECT_F& rect, FLOAT radius)
	{
		Command command = {Command::RoundedClip, rect, 0, radius};
		Append(command);
	}

	virtual VOID PopRoundedClip ()
	{
		Command command = {Command::EndRoundedClip};
		Append(command);
	}

	virtual VOID PushOpacity (FLOAT opacity)
	{
		Command command = {Command::Opacity, {0}, 0, opacity};
		Append(command);
	}

	virtual VOID PopOpacity ()
	{
		Command command = {Command::EndOpacity};
		Append(command);
	}
};

CTritonPrintDisplay::~CTritonPrintDisplay ()
{
	for(sysint i = 0; i < m_labels.Length(); i++)
	{
		m_labels[i]->Release();
	}
}

HRESULT CTritonPrintDisplay::Build (const CTritonPaginatedDocument& document)
{
	HRESULT hr;
	TArray<TritonPrintRegion> regions;
	CTritonPrintRecorder recorder(*this);
	for(sysint i = 0; i < document.Pages().Length(); i++)
	{
		Check(m_pages.Append(m_commands.Length()));
		Check(document.GetPageRegions(i + 1, regions));
		Check(recorder.Page(document, regions));
		Check(recorder.Decoration(document, 0, static_cast<UINT>(i + 1)));
		Check(recorder.Decoration(document, 1, static_cast<UINT>(i + 1)));
	}
	hr = m_pages.Append(m_commands.Length());

Cleanup:
	return hr;
}

HRESULT CTritonPrintDisplay::Replay (UINT page, ITritonRenderSink& sink) const
{
	HRESULT hr = S_OK;
	CheckIf(!page || page >= static_cast<UINT>(m_pages.Length()), E_INVALIDARG);
	for(sysint i = m_pages[page - 1]; i < m_pages[page]; i++)
	{
		const Command& command = m_commands[i];
		switch(command.kind)
		{
		case Command::Transform:
			sink.SetAffine(&command.data.transform);
			break;
		case Command::Text:
			sink.DrawTextRuns(command.rect.left, command.rect.top, command.data.text.layout, command.color,
				command.data.text.overrides, command.data.text.count, command.data.text.range);
			break;
		case Command::Box:
			sink.FillBox(command.rect, command.color);
			break;
		case Command::RoundedBorder:
			sink.StrokeRoundedBox(command.rect, command.value, command.data.strokeWidth, command.color);
			break;
		case Command::Dot:
			sink.FillDot(command.rect, command.color);
			break;
		case Command::Image:
			sink.DrawImage(command.rect, command.data.image);
			break;
		case Command::Svg:
			sink.DrawSvg(command.rect, *command.data.svg, command.color);
			break;
		case Command::Gradient:
			sink.FillGradient(command.rect, command.data.gradient.geometry, &m_stops[command.data.gradient.first],
				command.data.gradient.count, command.data.gradient.radial);
			break;
		case Command::Clip:
			sink.PushClip(command.rect);
			break;
		case Command::EndClip:
			sink.PopClip();
			break;
		case Command::RoundedClip:
			sink.PushRoundedClip(command.rect, command.value);
			break;
		case Command::EndRoundedClip:
			sink.PopRoundedClip();
			break;
		case Command::Opacity:
			sink.PushOpacity(command.value);
			break;
		case Command::EndOpacity:
			sink.PopOpacity();
			break;
		}
	}
	sink.SetAffine(NULL);

Cleanup:
	return hr;
}

HRESULT CTritonPaginatedDocument::RasterizePage (UINT page, UINT dpi, IWICBitmapSource** result) const
{
	HRESULT hr;
	TStackRef<IWICImagingFactory> wic;
	TStackRef<IWICBitmap> bitmap;
	TStackRef<ID2D1RenderTarget> target;
	D2D1_RENDER_TARGET_PROPERTIES properties;
	CheckIf(!result, E_POINTER);
	*result = NULL;
	CheckIf(dpi < 24 || dpi > 600 || !page || page > static_cast<UINT>(m_pages.Length()), E_INVALIDARG);
	FLOAT scale = dpi / 96.0f;
	UINT width = static_cast<UINT>(ceil(m_geometry.sheet.width * scale));
	UINT height = static_cast<UINT>(ceil(m_geometry.sheet.height * scale));
	CheckIf(!width || !height || width > 16384 || height > 16384 || width * height > 32 * 1024 * 1024,
		HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_QUOTA));
	Check(CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)));
	Check(wic->CreateBitmap(width, height, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap));
	properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
		D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), static_cast<FLOAT>(dpi), static_cast<FLOAT>(dpi));
	Check(m_graphics.D2D()->CreateWicBitmapRenderTarget(bitmap, properties, &target));
	target->BeginDraw();
	hr = DrawTritonPrintPage(*this, page, target);
	HRESULT end = target->EndDraw();
	Check(hr);
	Check(end);
	*result = bitmap.Detach();

Cleanup:
	return hr;
}
