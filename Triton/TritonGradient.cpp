#include <windows.h>
#include <math.h>
#include "Library\Core\CoreDefs.h"
#include "TritonGradient.h"

struct ResolvedStop
{
	FLOAT at;
	D2D1_COLOR_F color;
	bool fSpecified;
};

static FLOAT GradientLength (const TritonCssLength& length, FLOAT reference, FLOAT fontSize, FLOAT fallback)
{
	if(CssEm == length.unit || CssRem == length.unit)
	{
		return length.value * (CssEm == length.unit ? fontSize : 16.0f);
	}
	return ResolveCssLength(length, reference, fallback);
}

static D2D1_COLOR_F StopColor (DWORD color)
{
	return D2D1::ColorF(color >> 8, (color & 0xff) / 255.0f);
}

static D2D1_COLOR_F BetweenColors (const D2D1_COLOR_F& left, const D2D1_COLOR_F& right, FLOAT mix)
{
	FLOAT a = left.a * (1.0f - mix);
	FLOAT b = right.a * mix;
	FLOAT total = a + b;
	if(total > 0.0f)
	{
		return D2D1::ColorF((left.r * a + right.r * b) / total, (left.g * a + right.g * b) / total,
			(left.b * a + right.b * b) / total, total);
	}
	return D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f);
}

static D2D1_COLOR_F ColorAt (const TArray<ResolvedStop>& resolved, FLOAT at)
{
	if(at < resolved[0].at)
	{
		return resolved[0].color;
	}
	for(sysint i = 1; i < resolved.Length(); i++)
	{
		const ResolvedStop& next = resolved[i];
		if(at < next.at)
		{
			const ResolvedStop& previous = resolved[i - 1];
			return BetweenColors(previous.color, next.color, (at - previous.at) / (next.at - previous.at));
		}
	}
	return resolved[resolved.Length() - 1].color;
}

static D2D1_COLOR_F AverageColor (const TArray<ResolvedStop>& stops)
{
	double period = static_cast<double>(stops[stops.Length() - 1].at) - stops[0].at;
	double totalAlpha = 0.0;
	double red = 0.0;
	double green = 0.0;
	double blue = 0.0;
	for(sysint i = 1; i < stops.Length(); i++)
	{
		const ResolvedStop& first = stops[i - 1];
		const ResolvedStop& last = stops[i];
		double width = period > 0.0 ? (static_cast<double>(last.at) - first.at) / period : 1.0 / (stops.Length() - 1);
		double a = 0.5 * width * first.color.a;
		double b = 0.5 * width * last.color.a;
		totalAlpha += a + b;
		red += a * first.color.r + b * last.color.r;
		green += a * first.color.g + b * last.color.g;
		blue += a * first.color.b + b * last.color.b;
	}
	if(totalAlpha > 0.0)
	{
		return D2D1::ColorF(static_cast<FLOAT>(red / totalAlpha), static_cast<FLOAT>(green / totalAlpha),
			static_cast<FLOAT>(blue / totalAlpha), static_cast<FLOAT>(totalAlpha));
	}
	return D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f);
}

static HRESULT ResolveStops (const TritonBackgroundLayer& layer, const TArray<TritonGradientStop>& authored, DWORD currentColor,
	FLOAT length, FLOAT fontSize, TArray<ResolvedStop>& resolved)
{
	HRESULT hr;
	Check(resolved.Resize(layer.stopCount));
	sysint last = resolved.Length() - 1;
	for(sysint i = 0; i <= last; i++)
	{
		const TritonGradientStop& stop = authored[layer.stopStart + i];
		ResolvedStop& cooked = resolved[i];
		cooked.fSpecified = CssAuto != stop.position.unit || i == 0 || i == last;
		cooked.at = GradientLength(stop.position, length, fontSize, i == last ? length : 0.0f);
		cooked.color = StopColor(stop.fCurrentColor ? currentColor : stop.color);
	}
	for(sysint i = 0; i < last;)
	{
		sysint next = i + 1;
		while(!resolved[next].fSpecified)
		{
			next++;
		}
		resolved[next].at = max(resolved[i].at, resolved[next].at);
		FLOAT stride = (resolved[next].at - resolved[i].at) / (next - i);
		for(sysint j = i + 1; j < next; j++)
		{
			resolved[j].at = resolved[i].at + (j - i) * stride;
		}
		i = next;
	}

Cleanup:
	return hr;
}

static FLOAT RadialCoverage (FLOAT x, FLOAT y, FLOAT width, FLOAT height, FLOAT radiusX, FLOAT radiusY)
{
	FLOAT dx = max(fabsf(x), fabsf(width - x)) / max(0.001f, radiusX);
	FLOAT dy = max(fabsf(y), fabsf(height - y)) / max(0.001f, radiusY);
	return sqrtf(dx * dx + dy * dy);
}

static VOID RadialGeometry (const D2D1_RECT_F& rect, const TritonBackgroundLayer& layer, FLOAT fontSize,
	TritonGradientGeometry& geometry)
{
	FLOAT width = rect.right - rect.left;
	FLOAT height = rect.bottom - rect.top;
	FLOAT x = GradientLength(layer.center[0], width, fontSize, width * 0.5f);
	FLOAT y = GradientLength(layer.center[1], height, fontSize, height * 0.5f);
	geometry.start = D2D1::Point2F(rect.left + x, rect.top + y);
	bool fNear = CssClosestCorner == layer.extent || CssClosestSide == layer.extent;
	FLOAT dx = fNear ? min(fabsf(x), fabsf(width - x)) : max(fabsf(x), fabsf(width - x));
	FLOAT dy = fNear ? min(fabsf(y), fabsf(height - y)) : max(fabsf(y), fabsf(height - y));
	bool fCorner = CssClosestCorner == layer.extent || CssFarthestCorner == layer.extent;
	if(CssExplicitRadius == layer.extent)
	{
		geometry.radiusX = GradientLength(layer.radius[0], width, fontSize, 0.0f);
		geometry.radiusY = layer.fCircle ? geometry.radiusX : GradientLength(layer.radius[1], height, fontSize, 0.0f);
	}
	else if(layer.fCircle)
	{
		FLOAT radius = fCorner ? sqrtf(dx * dx + dy * dy) : (fNear ? min(dx, dy) : max(dx, dy));
		geometry.radiusX = radius;
		geometry.radiusY = radius;
	}
	else
	{
		FLOAT scale = fCorner ? 1.41421356f : 1.0f;
		geometry.radiusX = dx * scale;
		geometry.radiusY = dy * scale;
	}
}

static HRESULT AppendStop (TArray<D2D1_GRADIENT_STOP>& stops, FLOAT position, const D2D1_COLOR_F& color)
{
	HRESULT hr;
	if(stops.Length())
	{
		D2D1_GRADIENT_STOP previous = stops[stops.Length() - 1];
		if(previous.position < position && previous.color.a != color.a)
		{
			// Legacy Direct2D interpolates straight RGB. Sample the premultiplied CSS ramp.
			for(UINT i = 1; i < 8; i++)
			{
				FLOAT fraction = i / 8.0f;
				D2D1_GRADIENT_STOP sample = {previous.position + (position - previous.position) * fraction,
					BetweenColors(previous.color, color, fraction)};
				Check(stops.Append(sample));
			}
		}
	}
	{
		D2D1_GRADIENT_STOP stop = {position, color};
		hr = stops.Append(stop);
	}

Cleanup:
	return hr;
}

HRESULT ResolveTritonGradient (const D2D1_RECT_F& rect, const TritonBackgroundLayer& layer,
	const TArray<TritonGradientStop>& authored, DWORD currentColor, FLOAT fontSize, TritonGradientGeometry& geometry,
	TArray<D2D1_GRADIENT_STOP>& stops)
{
	HRESULT hr;
	TArray<ResolvedStop> resolved;
	FLOAT width = rect.right - rect.left;
	FLOAT height = rect.bottom - rect.top;
	bool fRadial = TritonRadialGradient == layer.kind;
	FLOAT dx = 0.0f;
	FLOAT dy = 0.0f;
	FLOAT length;
	ZeroMemory(&geometry, sizeof(geometry));
	stops.Clear();
	if(fRadial)
	{
		RadialGeometry(rect, layer, fontSize, geometry);
		length = geometry.radiusX;
	}
	else
	{
		if(layer.directionX && layer.directionY)
		{
			dx = layer.directionX * height;
			dy = layer.directionY * width;
			FLOAT norm = max(0.001f, sqrtf(dx * dx + dy * dy));
			dx /= norm;
			dy /= norm;
		}
		else if(layer.directionX || layer.directionY)
		{
			dx = static_cast<FLOAT>(layer.directionX);
			dy = static_cast<FLOAT>(layer.directionY);
		}
		else
		{
			FLOAT radians = layer.angle * 0.01745329252f;
			dx = sinf(radians);
			dy = -cosf(radians);
		}
		length = fabsf(dx) * width + fabsf(dy) * height;
	}
	Check(ResolveStops(layer, authored, currentColor, length, fontSize, resolved));
	FLOAT first = resolved[0].at;
	FLOAT last = resolved[resolved.Length() - 1].at;
	FLOAT period = last - first;
	if(layer.fRepeat && (period <= 0.001f || (fRadial && geometry.radiusY <= 0.001f)))
	{
		Check(AppendStop(stops, 0.0f, AverageColor(resolved)));
		goto Cleanup;
	}
	if(length <= 0.001f || (fRadial && geometry.radiusY <= 0.001f))
	{
		Check(AppendStop(stops, 0.0f, resolved[resolved.Length() - 1].color));
		goto Cleanup;
	}
	if(!fRadial)
	{
		FLOAT x = 0.5f * (rect.left + rect.right);
		FLOAT y = 0.5f * (rect.top + rect.bottom);
		FLOAT start = first;
		FLOAT span = period;
		if(period <= 0.001f)
		{
			start = min(0.0f, first);
			span = max(length, last) - start;
		}
		geometry.start = D2D1::Point2F(x + (start - length * 0.5f) * dx, y + (start - length * 0.5f) * dy);
		geometry.end = D2D1::Point2F(geometry.start.x + span * dx, geometry.start.y + span * dy);
		geometry.fWrap = layer.fRepeat;
		for(sysint i = 0; i < resolved.Length(); i++)
		{
			Check(AppendStop(stops, (resolved[i].at - start) / span, resolved[i].color));
		}
	}
	else
	{
		FLOAT coverage = length * RadialCoverage(geometry.start.x - rect.left, geometry.start.y - rect.top,
			width, height, geometry.radiusX, geometry.radiusY);
		FLOAT extent = max(0.001f, layer.fRepeat ? coverage : max(length, last));
		FLOAT scale = extent / length;
		geometry.radiusX *= scale;
		geometry.radiusY *= scale;
		if(layer.fRepeat)
		{
			double cycle = static_cast<double>(last) - first;
			double phase = fmod(static_cast<double>(first), cycle);
			if(phase > 0.0)
			{
				phase -= cycle;
			}
			if((coverage / period + 2.0f) * resolved.Length() > 768.0f)
			{
				Check(AppendStop(stops, 0.0f, AverageColor(resolved)));
				goto Cleanup;
			}
			// When a cycle begins exactly at the center, its authored first stop supplies the color.
			if(phase < 0.0)
			{
				Check(AppendStop(stops, 0.0f, ColorAt(resolved, first - static_cast<FLOAT>(phase))));
			}
			for(double band = phase; band <= extent; band += cycle)
			{
				for(sysint i = 0; i < resolved.Length(); i++)
				{
					double at = band + (static_cast<double>(resolved[i].at) - first);
					if(at >= 0.0f && at <= extent)
					{
						FLOAT fraction = static_cast<FLOAT>(at / extent);
						Check(AppendStop(stops, fraction, resolved[i].color));
					}
				}
			}
			double relative = fmod(static_cast<double>(extent) - first, cycle);
			Check(AppendStop(stops, 1.0f, ColorAt(resolved, first + static_cast<FLOAT>(relative < 0.0 ? relative + cycle : relative))));
		}
		else
		{
			Check(AppendStop(stops, 0.0f, ColorAt(resolved, 0.0f)));
			for(sysint i = 0; i < resolved.Length(); i++)
			{
				if(resolved[i].at > 0.0f)
				{
					Check(AppendStop(stops, resolved[i].at / extent, resolved[i].color));
				}
			}
			Check(AppendStop(stops, 1.0f, resolved[resolved.Length() - 1].color));
		}
	}

Cleanup:
	return hr;
}

static D2D1_SIZE_F BackgroundTile (const TritonCssLength* size, TritonBackgroundFit fit, const D2D1_RECT_F& box, const TritonResource* pImage)
{
	FLOAT width = box.right - box.left;
	FLOAT height = box.bottom - box.top;
	FLOAT nativeWidth = pImage ? static_cast<FLOAT>(pImage->width) : width;
	FLOAT nativeHeight = pImage ? static_cast<FLOAT>(pImage->height) : height;
	if(CssBackgroundAuto != fit)
	{
		FLOAT x = width / nativeWidth;
		FLOAT y = height / nativeHeight;
		FLOAT scale = CssBackgroundCover == fit ? max(x, y) : min(x, y);
		return D2D1::SizeF(nativeWidth * scale, nativeHeight * scale);
	}
	FLOAT w = ResolveCssLength(size[0], width, -1.0f);
	FLOAT h = ResolveCssLength(size[1], height, -1.0f);
	if(w < 0.0f)
	{
		w = pImage && h >= 0.0f ? h * nativeWidth / nativeHeight : nativeWidth;
	}
	if(h < 0.0f)
	{
		h = pImage ? w * nativeHeight / nativeWidth : nativeHeight;
	}
	return D2D1::SizeF(w, h);
}

static D2D1_RECT_F InsetBackgroundBox (const D2D1_RECT_F& rect, TritonBackgroundBox box, const FLOAT* padding, const FLOAT* content)
{
	if(CssBackgroundBorderBox == box)
	{
		return rect;
	}
	const FLOAT* inset = CssBackgroundContentBox == box ? content : padding;
	return D2D1::RectF(rect.left + inset[CssLeftSide], rect.top + inset[CssTop],
		rect.right - inset[CssRightSide], rect.bottom - inset[CssBottom]);
}

VOID CTritonDisplayList::ReplayBackground (ITritonRenderSink& sink, const PaintItem& item, FLOAT viewTop, FLOAT viewBottom,
	FLOAT viewRight) const
{
	const BackgroundPaint& paint = m_aBackgroundStyles[item.index];
	const TritonComputedStyle& style = *paint.pStyle;
	const D2D1_RECT_F& rect = item.rect;
	FLOAT width = rect.right - rect.left;
	FLOAT height = rect.bottom - rect.top;
	if(width <= 0.0f || height <= 0.0f)
	{
		return;
	}
	FLOAT radius = min(0.5f * min(width, height), ResolveCssLength(style.borderRadius, min(width, height), 0.0f));
	if(style.fShadow && (style.shadowColor & 0xff))
	{
		FLOAT x = ResolveCssLength(style.shadow[0], 0.0f, 0.0f);
		FLOAT y = ResolveCssLength(style.shadow[1], 0.0f, 0.0f);
		FLOAT blur = ResolveCssLength(style.shadow[2], 0.0f, 0.0f);
		FLOAT spread = ResolveCssLength(style.shadow[3], 0.0f, 0.0f);
		DWORD alpha = style.shadowColor & 0xff;
		UINT rings = blur > 0.0f ? 8 : 1;
		for(UINT ring = rings; ring > 0; ring--)
		{
			FLOAT expansion = spread + (ring - 1) * blur / rings;
			D2D1_RECT_F shadow = D2D1::RectF(rect.left + x - expansion, rect.top + y - expansion,
				rect.right + x + expansion, rect.bottom + y + expansion);
			if(shadow.left < shadow.right && shadow.top < shadow.bottom)
			{
				FLOAT r = max(0.0f, radius + expansion);
				if(r > 0.0f)
				{
					sink.PushRoundedClip(shadow, r);
				}
				sink.FillBox(shadow, (style.shadowColor & 0xffffff00) | ((alpha + rings - 1) / rings));
				if(r > 0.0f)
				{
					sink.PopRoundedClip();
				}
			}
		}
	}
	if(radius > 0.0f)
	{
		sink.PushRoundedClip(rect, radius);
	}
	else if(style.backgroundCount)
	{
		sink.PushClip(rect);
	}
	if(item.color & 0xff)
	{
		D2D1_RECT_F color = InsetBackgroundBox(rect, style.backgroundColorClip, paint.paddingBox, paint.contentBox);
		if(color.right > color.left && color.bottom > color.top)
		{
			sink.FillBox(color, item.color);
		}
	}
	for(sysint i = style.backgroundCount; i-- > 0;)
	{
		const TritonBackgroundLayer& layer = m_srContent->Background(style.backgroundFirst + i);
		const TritonResource* pImage = NULL;
		if(TritonBackgroundImage == layer.kind)
		{
			if(layer.image < 0 || !m_srContent->Resources())
			{
				continue;
			}
			pImage = &m_srContent->Resources()->Get(layer.image);
		}
		else if(TritonNoBackground == layer.kind)
		{
			continue;
		}
		const TritonCssLength* position = layer.fLayerValues ? layer.position : style.backgroundPosition;
		TritonBackgroundRepeat repeat = layer.fLayerValues ? layer.repeat : style.backgroundRepeat;
		D2D1_RECT_F origin = InsetBackgroundBox(rect, layer.fLayerValues ? layer.origin : CssBackgroundPaddingBox,
			paint.paddingBox, paint.contentBox);
		D2D1_RECT_F clip = InsetBackgroundBox(rect, layer.clip, paint.paddingBox, paint.contentBox);
		if(origin.left >= origin.right || origin.top >= origin.bottom || clip.left >= clip.right || clip.top >= clip.bottom)
		{
			continue;
		}
		D2D1_SIZE_F size = BackgroundTile(layer.fLayerValues ? layer.size : style.backgroundSize,
			layer.fLayerValues ? layer.fit : style.backgroundFit, origin, pImage);
		if(size.width < 0.01f || size.height < 0.01f)
		{
			continue;
		}
		FLOAT left = origin.left + ResolveCssLength(position[0], origin.right - origin.left - size.width, 0.0f);
		FLOAT top = origin.top + ResolveCssLength(position[1], origin.bottom - origin.top - size.height, 0.0f);
		bool fRepeatX = CssRepeatBoth == repeat || CssRepeatX == repeat;
		bool fRepeatY = CssRepeatBoth == repeat || CssRepeatY == repeat;
		if(fRepeatX)
		{
			left += floorf((max(0.0f, clip.left) - left) / size.width) * size.width;
		}
		if(fRepeatY)
		{
			top += floorf((max(viewTop, clip.top) - top) / size.height) * size.height;
		}
		TArray<D2D1_GRADIENT_STOP> stops;
		TritonGradientGeometry geometry = {0};
		if(!pImage && FAILED(ResolveTritonGradient(D2D1::RectF(0.0f, 0.0f, size.width, size.height), layer,
			m_srContent->GradientStops(), style.color, style.fontSize, geometry, stops)))
		{
			continue;
		}
		if(CssBackgroundBorderBox != layer.clip)
		{
			sink.PushClip(clip);
		}
		FLOAT endY = fRepeatY ? min(clip.bottom, viewBottom) : top + size.height;
		FLOAT endX = fRepeatX ? min(clip.right, viewRight) : left + size.width;
		UINT painted = 0;
		for(FLOAT y = top; y < endY && painted < 16384;)
		{
			for(FLOAT x = left; x < endX && painted < 16384;)
			{
				D2D1_RECT_F tile = D2D1::RectF(x, y, x + size.width, y + size.height);
				if(pImage)
				{
				ReplayImage(sink, tile, *pImage, 0x000000ff);
				}
				else if(stops.Length())
				{
					TritonGradientGeometry placed = geometry;
					placed.start.x += x;
					placed.start.y += y;
					placed.end.x += x;
					placed.end.y += y;
					sink.FillGradient(tile, placed, &stops[0], stops.Length(), TritonRadialGradient == layer.kind);
				}
				painted++;
				if(x + size.width <= x)
				{
					break;
				}
				x += size.width;
			}
			if(y + size.height <= y)
			{
				break;
			}
			y += size.height;
		}
		if(CssBackgroundBorderBox != layer.clip)
		{
			sink.PopClip();
		}
	}
	if(radius > 0.0f)
	{
		sink.PopRoundedClip();
	}
	else if(style.backgroundCount)
	{
		sink.PopClip();
	}
}
