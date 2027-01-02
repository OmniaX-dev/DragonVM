#include "Rasterizer.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace dragon
{
	namespace hw
	{
		namespace gpu
		{
			namespace
			{
				// A word as the machine stores it (big-endian).
				inline void put32(u8* p, u32 v) { p[0] = static_cast<u8>(v >> 24); p[1] = static_cast<u8>(v >> 16); p[2] = static_cast<u8>(v >> 8); p[3] = static_cast<u8>(v); }
				inline u32 get32(const u8* p) { return (static_cast<u32>(p[0]) << 24) | (static_cast<u32>(p[1]) << 16) | (static_cast<u32>(p[2]) << 8) | static_cast<u32>(p[3]); }

				// floor(n / d) and n / d rounded (half up), d != 0 (128 bits: a line's coordinates are
				// any 32-bit values, their products don't fit in 64 bits).
				using i128 = __int128;
				inline i128 floor_div(i128 n, i128 d)
				{
					if (d < 0) { n = -n; d = -d; }
					return n >= 0 ? n / d : -((-n + d - 1) / d);
				}
				inline i64 round_div(i128 n, i128 d)
				{
					if (d < 0) { n = -n; d = -d; }
					const i128 q = floor_div(2 * n + d, 2 * d);
					return static_cast<i64>(std::clamp<i128>(q, INT64_MIN / 4, INT64_MAX / 4));
				}

				// The pixels of row `row` whose centers are inside the ellipse in the rectangle (x, y,
				// w, h): [x0, x1). False if none.
				bool ellipse_span(i32 x, i32 y, i32 w, i32 h, i32 row, i64& x0, i64& x1)
				{
					if (w <= 0 || h <= 0)
						return false;
					const double rx = w / 2.0, ry = h / 2.0;
					const double cx = x + rx, cy = y + ry;
					const double dy = (row + 0.5 - cy) / ry;
					if (dy <= -1.0 || dy >= 1.0)
						return false;
					const double half = rx * std::sqrt(1.0 - dy * dy);
					x0 = static_cast<i64>(std::ceil(cx - half - 0.5));
					x1 = static_cast<i64>(std::floor(cx + half - 0.5)) + 1;
					return x0 < x1;
				}

				inline i32 clamp_i32(i64 v) { return static_cast<i32>(std::clamp<i64>(v, INT32_MIN, INT32_MAX)); }
			}

			void tContext::setClip(i32 x, i32 y, i32 w, i32 h)
			{
				clip = { 0, 0, target.width, target.height };
				if (w <= 0 || h <= 0)
					return;
				clip.x0 = clamp_i32(std::max<i64>(x, 0));
				clip.y0 = clamp_i32(std::max<i64>(y, 0));
				clip.x1 = clamp_i32(std::min<i64>(static_cast<i64>(x) + w, target.width));
				clip.y1 = clamp_i32(std::min<i64>(static_cast<i64>(y) + h, target.height));
			}

			u32 blendOver(u32 src, u32 dst)
			{
				const u32 sa = src >> 24;
				if (sa == 255)
					return src;
				if (sa == 0)
					return dst;
				const u32 da = dst >> 24;
				if (da == 255)
				{
					// An opaque destination (a screen's, nearly always): the alpha stays 255, and the
					// formula below is exactly this, without its divisions by oa (checked for every
					// sa, sc and dc).
					const u32 ia = 255 - sa;
					return 0xFF000000u
						| (((((src >> 16) & 0xFF) * sa + ((dst >> 16) & 0xFF) * ia + 127) / 255) << 16)
						| (((((src >> 8) & 0xFF) * sa + ((dst >> 8) & 0xFF) * ia + 127) / 255) << 8)
						| ((((src & 0xFF) * sa + (dst & 0xFF) * ia + 127) / 255));
				}
				// out = src * sa + dst * da * (1 - sa), alpha = sa + da * (1 - sa) (in 0..255 * 255)
				const u32 dw = da * (255 - sa);
				const u32 oa = sa * 255 + dw;
				if (oa == 0)
					return 0;
				u32 out = ((oa + 127) / 255) << 24;
				for (u32 shift = 0; shift <= 16; shift += 8)
				{
					const u32 sc = (src >> shift) & 0xFF, dc = (dst >> shift) & 0xFF;
					const u32 c = (sc * sa * 255 + dc * dw + oa / 2) / oa;
					out |= std::min<u32>(c, 255) << shift;
				}
				return out;
			}

			const u32* defaultPalette(void)
			{
				static const std::array<u32, 256> palette = [](void) {
					std::array<u32, 256> p {};
					// The machine's own 16 (the text modes': data::BiosVideoDefaultPalette, libcore's std::video::Colors).
					static const u32 standard[16] = { 0x000000, 0x9D9D9D, 0xFFFFFF, 0xBE2633, 0xE06F8B, 0x493C2B, 0xA46422, 0xEB8931,
													  0xF7E26B, 0x2F502A, 0x44891A, 0xA3CE27, 0x1B2632, 0x005784, 0x31A2F2, 0xB2DCEF };
					for (u32 i = 0; i < 16; i++)
						p[i] = 0xFF000000 | standard[i];
					static const u32 levels[6] = { 0, 95, 135, 175, 215, 255 };
					for (u32 i = 0; i < 216; i++)
						p[16 + i] = 0xFF000000 | (levels[i / 36] << 16) | (levels[(i / 6) % 6] << 8) | levels[i % 6];
					for (u32 i = 0; i < 24; i++)
					{
						const u32 g = 8 + 10 * i;
						p[232 + i] = 0xFF000000 | (g << 16) | (g << 8) | g;
					}
					return p;
				}();
				return palette.data();
			}

			void fillSpan(const tContext& ctx, i32 y, i32 x0, i32 x1, u32 color)
			{
				if (y < ctx.clip.y0 || y >= ctx.clip.y1)
					return;
				x0 = std::max(x0, ctx.clip.x0);
				x1 = std::min(x1, ctx.clip.x1);
				if (x0 >= x1)
					return;
				u8* row = ctx.target.row(y);
				if (ctx.target.format == eFormat::Indexed8)
				{
					std::memset(row + x0, static_cast<int>(color & 0xFF), static_cast<std::size_t>(x1 - x0));
					return;
				}
				u8* p = row + static_cast<std::size_t>(x0) * 4;
				const u32 alpha = color >> 24;
				if (ctx.blend && alpha < 255)
				{
					if (alpha == 0)
						return;
					// One color: its part of blendOver's opaque case once (the same values).
					const u32 ia = 255 - alpha;
					const u32 r = ((color >> 16) & 0xFF) * alpha + 127, g = ((color >> 8) & 0xFF) * alpha + 127, b = (color & 0xFF) * alpha + 127;
					for (i32 x = x0; x < x1; x++, p += 4)
					{
						const u32 d = get32(p);
						if ((d >> 24) != 255)
						{
							put32(p, blendOver(color, d));
							continue;
						}
						put32(p, 0xFF000000u | (((r + ((d >> 16) & 0xFF) * ia) / 255) << 16) | (((g + ((d >> 8) & 0xFF) * ia) / 255) << 8) | ((b + (d & 0xFF) * ia) / 255));
					}
					return;
				}
				u8 bytes[4];
				put32(bytes, color);
				for (i32 x = x0; x < x1; x++, p += 4)
					std::memcpy(p, bytes, 4);
			}

			void plot(const tContext& ctx, i32 x, i32 y, u32 color)
			{
				if (x >= ctx.clip.x0 && x < ctx.clip.x1)
					fillSpan(ctx, y, x, x + 1, color);
			}

			void fillRect(const tContext& ctx, i32 x, i32 y, i32 w, i32 h, u32 color)
			{
				if (w <= 0 || h <= 0)
					return;
				const i32 x0 = clamp_i32(std::max<i64>(x, ctx.clip.x0)), x1 = clamp_i32(std::min<i64>(static_cast<i64>(x) + w, ctx.clip.x1));
				const i32 y0 = clamp_i32(std::max<i64>(y, ctx.clip.y0)), y1 = clamp_i32(std::min<i64>(static_cast<i64>(y) + h, ctx.clip.y1));
				for (i32 row = y0; row < y1; row++)
					fillSpan(ctx, row, x0, x1, color);
			}

			void drawRect(const tContext& ctx, i32 x, i32 y, i32 w, i32 h, u32 color, i32 thickness)
			{
				if (w <= 0 || h <= 0)
					return;
				const i32 t = std::max(thickness, 1);
				if (static_cast<i64>(t) * 2 >= w || static_cast<i64>(t) * 2 >= h)
				{
					fillRect(ctx, x, y, w, h, color);
					return;
				}
				fillRect(ctx, x, y, w, t, color);
				fillRect(ctx, x, clamp_i32(static_cast<i64>(y) + h - t), w, t, color);
				fillRect(ctx, x, clamp_i32(static_cast<i64>(y) + t), t, h - 2 * t, color);
				fillRect(ctx, clamp_i32(static_cast<i64>(x) + w - t), clamp_i32(static_cast<i64>(y) + t), t, h - 2 * t, color);
			}

			void drawLine(const tContext& ctx, i32 x1, i32 y1, i32 x2, i32 y2, u32 color, i32 thickness)
			{
				if (thickness > 1)
				{
					const double ax = x1 + 0.5, ay = y1 + 0.5, bx = x2 + 0.5, by = y2 + 0.5;
					const double len = std::hypot(bx - ax, by - ay);
					if (len == 0.0)
					{
						fillRect(ctx, x1 - thickness / 2, y1 - thickness / 2, thickness, thickness, color);
						return;
					}
					const double nx = -(by - ay) / len * thickness / 2.0, ny = (bx - ax) / len * thickness / 2.0;
					fillTriangleF(ctx, static_cast<float>(ax + nx), static_cast<float>(ay + ny), static_cast<float>(bx + nx), static_cast<float>(by + ny), static_cast<float>(bx - nx), static_cast<float>(by - ny), color);
					fillTriangleF(ctx, static_cast<float>(ax + nx), static_cast<float>(ay + ny), static_cast<float>(bx - nx), static_cast<float>(by - ny), static_cast<float>(ax - nx), static_cast<float>(ay - ny), color);
					return;
				}
				// One pixel a step along the longer axis (only the steps inside the clip: a line of
				// any length costs at most the clip's size), the other coordinate rounded.
				const i64 dx = static_cast<i64>(x2) - x1, dy = static_cast<i64>(y2) - y1;
				if (dx == 0 && dy == 0)
				{
					plot(ctx, x1, y1, color);
					return;
				}
				if ((dx < 0 ? -dx : dx) >= (dy < 0 ? -dy : dy))
				{
					const i64 lo = std::max<i64>(std::min(x1, x2), ctx.clip.x0), hi = std::min<i64>(std::max(x1, x2), static_cast<i64>(ctx.clip.x1) - 1);
					for (i64 x = lo; x <= hi; x++)
						plot(ctx, static_cast<i32>(x), clamp_i32(y1 + round_div(static_cast<i128>(x - x1) * dy, dx)), color);
				}
				else
				{
					const i64 lo = std::max<i64>(std::min(y1, y2), ctx.clip.y0), hi = std::min<i64>(std::max(y1, y2), static_cast<i64>(ctx.clip.y1) - 1);
					for (i64 y = lo; y <= hi; y++)
						plot(ctx, clamp_i32(x1 + round_div(static_cast<i128>(y - y1) * dx, dy)), static_cast<i32>(y), color);
				}
			}

			void fillEllipse(const tContext& ctx, i32 x, i32 y, i32 w, i32 h, u32 color)
			{
				if (w <= 0 || h <= 0)
					return;
				const i32 y0 = clamp_i32(std::max<i64>(y, ctx.clip.y0)), y1 = clamp_i32(std::min<i64>(static_cast<i64>(y) + h, ctx.clip.y1));
				for (i32 row = y0; row < y1; row++)
				{
					i64 x0 = 0, xe = 0;
					if (ellipse_span(x, y, w, h, row, x0, xe))
						fillSpan(ctx, row, clamp_i32(x0), clamp_i32(xe), color);
				}
			}

			void drawEllipse(const tContext& ctx, i32 x, i32 y, i32 w, i32 h, u32 color, i32 thickness)
			{
				if (w <= 0 || h <= 0)
					return;
				const i32 t = std::max(thickness, 1);
				const i64 iw = static_cast<i64>(w) - 2 * static_cast<i64>(t), ih = static_cast<i64>(h) - 2 * static_cast<i64>(t);
				if (iw <= 0 || ih <= 0)
				{
					fillEllipse(ctx, x, y, w, h, color);
					return;
				}
				const i32 y0 = clamp_i32(std::max<i64>(y, ctx.clip.y0)), y1 = clamp_i32(std::min<i64>(static_cast<i64>(y) + h, ctx.clip.y1));
				for (i32 row = y0; row < y1; row++)
				{
					i64 ox0 = 0, ox1 = 0, ix0 = 0, ix1 = 0;
					if (!ellipse_span(x, y, w, h, row, ox0, ox1))
						continue;
					if (ellipse_span(clamp_i32(static_cast<i64>(x) + t), clamp_i32(static_cast<i64>(y) + t), static_cast<i32>(iw), static_cast<i32>(ih), row, ix0, ix1))
					{
						fillSpan(ctx, row, clamp_i32(ox0), clamp_i32(ix0), color);
						fillSpan(ctx, row, clamp_i32(ix1), clamp_i32(ox1), color);
					}
					else
						fillSpan(ctx, row, clamp_i32(ox0), clamp_i32(ox1), color);
				}
			}

			namespace
			{
				// A pixel covered by cover (0..1) of color: the color's alpha times it, blended.
				inline void coverPixel(const tContext& ctx, u8* row, i32 x, u32 color, double cover)
				{
					if (cover <= 0.0 || x < ctx.clip.x0 || x >= ctx.clip.x1)
						return;
					if (ctx.target.format == eFormat::Indexed8)
					{
						if (cover >= 0.5)
							row[x] = static_cast<u8>(color & 0xFF);
						return;
					}
					const u32 a = static_cast<u32>((color >> 24) * std::min(cover, 1.0) + 0.5);
					if (a == 0)
						return;
					u8* p = row + static_cast<std::size_t>(x) * 4;
					put32(p, a == 255 ? color : blendOver((a << 24) | (color & 0xFFFFFF), get32(p)));
				}
				// How much of a pixel whose center is d pixels outside an edge is in (a box filter's, nearly).
				inline double edgeCover(double d) { return std::clamp(0.5 - d, 0.0, 1.0); }
				// A band from the edge (d 0) to thickness inside it.
				inline double bandCover(double d, double thickness) { return std::max(0.0, edgeCover(d) + edgeCover(-d - thickness) - 1.0); }
				// The color with its alpha times cover (a span that is all covered alike).
				inline u32 scaledAlpha(u32 color, double cover)
				{
					return (static_cast<u32>((color >> 24) * std::min(cover, 1.0) + 0.5) << 24) | (color & 0xFFFFFF);
				}
				// A span alike, blended (the Smooth shapes always blend).
				inline void coverSpan(const tContext& ctx, i32 y, i32 x0, i32 x1, u32 color, double cover)
				{
					if (cover <= 0.0)
						return;
					if (ctx.target.format == eFormat::Indexed8)
					{
						if (cover >= 0.5)
							fillSpan(ctx, y, x0, x1, color);
						return;
					}
					tContext blended = ctx;
					blended.blend = true;
					fillSpan(blended, y, x0, x1, scaledAlpha(color, cover));
				}
			}

			void smoothEllipse(const tContext& ctx, i32 x, i32 y, i32 w, i32 h, u32 color, i32 thickness)
			{
				if (w <= 0 || h <= 0)
					return;
				const double rx = w / 2.0, ry = h / 2.0, cx = x + rx, cy = y + ry;
				const double t = thickness > 0 ? thickness : 0.0;
				// (iq's distance to an ellipse, nearly: f / |grad f|, exact enough within a pixel of the edge)
				auto distance = [&](double px, double py) {
					const double k0 = std::hypot(px / rx, py / ry), k1 = std::hypot(px / (rx * rx), py / (ry * ry));
					return k1 == 0.0 ? -std::min(rx, ry) : k0 * (k0 - 1.0) / k1;
				};
				const i32 y0 = clamp_i32(std::max<i64>(y - 1, ctx.clip.y0)), y1 = clamp_i32(std::min<i64>(static_cast<i64>(y) + h + 1, ctx.clip.y1));
				for (i32 row = y0; row < y1; row++)
				{
					i64 ox0 = 0, ox1 = 0;
					if (!ellipse_span(x - 1, y - 1, w + 2, h + 2, row, ox0, ox1))
						continue;
					// (the pixels well inside: all covered, or none of a border's)
					i64 ix0 = 0, ix1 = 0;
					const i32 inset = thickness > 0 ? static_cast<i32>(t) + 2 : 2;
					const bool inner = w > 2 * inset && h > 2 * inset && ellipse_span(x + inset, y + inset, w - 2 * inset, h - 2 * inset, row, ix0, ix1);
					if (!inner)
						ix0 = ix1 = ox1;
					u8* line = ctx.target.row(row);
					const double py = row + 0.5 - cy;
					for (i64 px = std::max<i64>(ox0, ctx.clip.x0); px < std::min<i64>(ox1, ctx.clip.x1); px++)
					{
						if (px >= ix0 && px < ix1)
						{
							if (thickness <= 0)
								coverSpan(ctx, row, static_cast<i32>(ix0), static_cast<i32>(ix1), color, 1.0);
							px = ix1 - 1;
							continue;
						}
						const double d = distance(px + 0.5 - cx, py);
						coverPixel(ctx, line, static_cast<i32>(px), color, thickness > 0 ? bandCover(d, t) : edgeCover(d));
					}
				}
			}

			void smoothLine(const tContext& ctx, i32 x1, i32 y1, i32 x2, i32 y2, u32 color, i32 thickness)
			{
				const double half = std::max(thickness, 1) / 2.0;
				const double ax = x1 + 0.5, ay = y1 + 0.5, bx = x2 + 0.5, by = y2 + 0.5;
				const double dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
				const i64 left = static_cast<i64>(std::floor(std::min(ax, bx) - half - 1)), right = static_cast<i64>(std::ceil(std::max(ax, bx) + half + 1));
				const i64 top = static_cast<i64>(std::floor(std::min(ay, by) - half - 1)), bottom = static_cast<i64>(std::ceil(std::max(ay, by) + half + 1));
				const i32 r0 = clamp_i32(std::max<i64>(top, ctx.clip.y0)), r1 = clamp_i32(std::min<i64>(bottom, ctx.clip.y1));
				const i32 c0 = clamp_i32(std::max<i64>(left, ctx.clip.x0)), c1 = clamp_i32(std::min<i64>(right, ctx.clip.x1));
				for (i32 row = r0; row < r1; row++)
				{
					u8* line = ctx.target.row(row);
					const double py = row + 0.5;
					for (i32 col = c0; col < c1; col++)
					{
						// (the distance to the segment, less half its thickness)
						const double px = col + 0.5;
						const double k = len2 == 0.0 ? 0.0 : std::clamp(((px - ax) * dx + (py - ay) * dy) / len2, 0.0, 1.0);
						coverPixel(ctx, line, col, color, edgeCover(std::hypot(px - ax - k * dx, py - ay - k * dy) - half));
					}
				}
			}

			void smoothRoundRect(const tContext& ctx, i32 x, i32 y, i32 w, i32 h, i32 r, u32 color, i32 thickness, i32 softness, u32 corners)
			{
				if ((corners & 0xF) == 0)
					corners = 0xF;
				if (w <= 0 || h <= 0)
					return;
				const double rr = std::clamp<double>(r, 0.0, std::min(w, h) / 2.0);
				const double soft = softness > 0 ? softness : 0.0;
				const double t = thickness > 0 ? thickness : 0.0;
				const double hw = w / 2.0, hh = h / 2.0, cx = x + hw, cy = y + hh;
				auto cover = [&](double d) {
					double c;
					if (soft > 0.0)
					{
						const double u = std::clamp(0.5 - d / soft, 0.0, 1.0);
						c = u * u * (3.0 - 2.0 * u);			// (smooth, from s/2 outside to s/2 inside)
					}
					else
						c = edgeCover(d);
					return thickness > 0 ? std::max(0.0, c + edgeCover(-d - t) - 1.0) : c;
				};
				// (the distance from the rounded box's edge, below 0 inside: its quarter's corner round or square)
				auto distance = [&](double px, double py) {
					const u32 quarter = py < cy ? (px < cx ? 1u : 2u) : (px < cx ? 8u : 4u);
					const double rq = (corners & quarter) != 0 ? rr : 0.0;
					const double qx = std::abs(px - cx) - (hw - rq), qy = std::abs(py - cy) - (hh - rq);
					return std::hypot(std::max(qx, 0.0), std::max(qy, 0.0)) + std::min(std::max(qx, qy), 0.0) - rq;
				};
				const i64 reach = static_cast<i64>(std::ceil(soft / 2.0)) + 1;
				// The pixels inside by more than the corner, the fade and the border: all covered (filled), or
				// none (a border).
				const i64 deep = static_cast<i64>(std::ceil(std::max({ rr, soft / 2.0, t }))) + 1;
				const i64 ix0 = static_cast<i64>(x) + deep, ix1 = static_cast<i64>(x) + w - deep;
				const i64 iy0 = static_cast<i64>(y) + deep, iy1 = static_cast<i64>(y) + h - deep;
				const i32 r0 = clamp_i32(std::max<i64>(static_cast<i64>(y) - reach, ctx.clip.y0)), r1 = clamp_i32(std::min<i64>(static_cast<i64>(y) + h + reach, ctx.clip.y1));
				const i32 c0 = clamp_i32(std::max<i64>(static_cast<i64>(x) - reach, ctx.clip.x0)), c1 = clamp_i32(std::min<i64>(static_cast<i64>(x) + w + reach, ctx.clip.x1));
				for (i32 row = r0; row < r1; row++)
				{
					u8* line = ctx.target.row(row);
					const double py = row + 0.5;
					const bool middle = row >= iy0 && row < iy1 && ix0 < ix1;
					// Along a straight stretch of the top or the bottom the distance is the row's alone: one span.
					const i64 sx0 = static_cast<i64>(std::ceil(cx - (hw - rr))), sx1 = static_cast<i64>(std::floor(cx + (hw - rr)));
					const bool straight = !middle && sx0 < sx1 && (py < y + rr || py > y + h - rr);
					for (i32 col = c0; col < c1; col++)
					{
						if (middle && col >= ix0 && col < ix1)
						{
							if (thickness <= 0)
								coverSpan(ctx, row, col, clamp_i32(ix1), color, 1.0);
							col = clamp_i32(ix1) - 1;
							continue;
						}
						if (straight && col >= sx0 && col < sx1)
						{
							coverSpan(ctx, row, col, clamp_i32(sx1), color, cover(std::abs(py - cy) - hh));	// (the same whatever the corners)
							col = clamp_i32(sx1) - 1;
							continue;
						}
						coverPixel(ctx, line, col, color, cover(distance(col + 0.5, py)));
					}
				}
			}

			void fillTriangle(const tContext& ctx, i32 x1, i32 y1, i32 x2, i32 y2, i32 x3, i32 y3, u32 color)
			{
				fillTriangleF(ctx, x1 + 0.5f, y1 + 0.5f, x2 + 0.5f, y2 + 0.5f, x3 + 0.5f, y3 + 0.5f, color);
			}

			void fillTriangleF(const tContext& ctx, float x1, float y1, float x2, float y2, float x3, float y3, u32 color)
			{
				const double xs[3] = { x1, x2, x3 }, ys[3] = { y1, y2, y3 };
				triangleSpans(ctx.clip, xs, ys, [&](i32 row, i32 x0, i32 xe) { fillSpan(ctx, row, x0, xe, color); });
			}

			bool blit(const tContext& ctx, const tSurface& source, i32 sx, i32 sy, i32 w, i32 h, i32 dx, i32 dy, u32 mode, u32 key)
			{
				const u8 sf = source.format, df = ctx.target.format;
				if (sf == eFormat::ARGB32 && df == eFormat::Indexed8)
					return false;
				if (mode == eBlit::Alpha && df == eFormat::Indexed8)
					return false;
				// The rectangle: inside the source, then inside the clip (both corners move together).
				i64 x = sx, y = sy, tx = dx, ty = dy, cw = w, ch = h;
				if (x < 0) { tx -= x; cw += x; x = 0; }
				if (y < 0) { ty -= y; ch += y; y = 0; }
				cw = std::min<i64>(cw, source.width - x);
				ch = std::min<i64>(ch, source.height - y);
				if (tx < ctx.clip.x0) { const i64 d = ctx.clip.x0 - tx; x += d; cw -= d; tx = ctx.clip.x0; }
				if (ty < ctx.clip.y0) { const i64 d = ctx.clip.y0 - ty; y += d; ch -= d; ty = ctx.clip.y0; }
				cw = std::min<i64>(cw, ctx.clip.x1 - tx);
				ch = std::min<i64>(ch, ctx.clip.y1 - ty);
				if (cw <= 0 || ch <= 0)
					return true;
				const u32* palette = ctx.palette ? ctx.palette : defaultPalette();
				// From the bottom when the rows would overwrite rows still to be read (the same surface).
				const bool upwards = source.base == ctx.target.base && ty > y;
				for (i64 i = 0; i < ch; i++)
				{
					const i64 r = upwards ? ch - 1 - i : i;
					const u8* src = source.row(static_cast<i32>(y + r)) + static_cast<std::size_t>(x) * bytesPerPixel(sf);
					u8* dst = ctx.target.row(static_cast<i32>(ty + r)) + static_cast<std::size_t>(tx) * bytesPerPixel(df);
					if (sf == df && mode == eBlit::Copy)
					{
						std::memmove(dst, src, static_cast<std::size_t>(cw) * bytesPerPixel(sf));
						continue;
					}
					for (i64 c = 0; c < cw; c++)
					{
						if (sf == eFormat::Indexed8)
						{
							const u8 index = src[c];
							if (mode == eBlit::ColorKey && index == (key & 0xFF))
								continue;
							if (df == eFormat::Indexed8)
								dst[c] = index;
							else if (mode == eBlit::Alpha)
								put32(dst + c * 4, blendOver(palette[index], get32(dst + c * 4)));
							else
								put32(dst + c * 4, palette[index]);
						}
						else
						{
							const u32 pixel = get32(src + c * 4);
							if (mode == eBlit::ColorKey && pixel == key)
								continue;
							put32(dst + c * 4, mode == eBlit::Alpha ? blendOver(pixel, get32(dst + c * 4)) : pixel);
						}
					}
				}
				return true;
			}

			void copyRect(const tContext& ctx, i32 sx, i32 sy, i32 w, i32 h, i32 dx, i32 dy)
			{
				blit(ctx, ctx.target, sx, sy, w, h, dx, dy, eBlit::Copy, 0);
			}

			void drawTextGrid(const tContext& ctx, const tFont& font, i32 x, i32 y, const u8* cells, u32 columns, u32 rows, u32 pitch, u32 firstRow, const u32* palette, bool transparent)
			{
				if (!font.valid() || cells == nullptr || columns == 0 || rows == 0 || ctx.clip.empty())
					return;
				const i64 cw = font.cellWidth, chh = font.cellHeight;
				// Only the cells the clip shows: [r0, r1) x [c0, c1).
				auto first = [](i64 from, i64 at, i64 size) { return from >= at ? (from - at) / size : 0; };
				const i64 r0 = first(ctx.clip.y0, y, chh), c0 = first(ctx.clip.x0, x, cw);
				const i64 r1 = std::min<i64>(rows, ctx.clip.y1 <= y ? 0 : (ctx.clip.y1 - y + chh - 1) / chh);
				const i64 c1 = std::min<i64>(columns, ctx.clip.x1 <= x ? 0 : (ctx.clip.x1 - x + cw - 1) / cw);
				const bool indexed = ctx.target.format == eFormat::Indexed8;
				for (i64 r = r0; r < r1; r++)
				{
					const u8* row = cells + static_cast<std::size_t>((firstRow + r) % rows) * pitch;
					const i64 cy = y + r * chh;
					const i64 py0 = std::max<i64>(cy, ctx.clip.y0), py1 = std::min<i64>(cy + chh, ctx.clip.y1);
					for (i64 c = c0; c < c1; c++)
					{
						const u8* cell = row + c * 4;
						const u32 fg = indexed ? cell[1] : palette[cell[1]], bg = indexed ? cell[2] : palette[cell[2]];
						const i64 left = x + c * cw;
						const i32 gx = (cell[0] % 16) * font.cellWidth, gy = (cell[0] / 16) * font.cellHeight;
						for (i64 py = py0; py < py1; py++)
						{
							const u8* ink = font.sheet.row(gy + static_cast<i32>(py - cy)) + gx;
							// Runs of ink and of background, a span each.
							i32 start = 0;
							while (start < font.cellWidth)
							{
								const bool on = ink[start] != 0;
								i32 end = start + 1;
								while (end < font.cellWidth && (ink[end] != 0) == on)
									end++;
								if (on || !transparent)
									fillSpan(ctx, static_cast<i32>(py), clamp_i32(left + start), clamp_i32(left + end), on ? fg : bg);
								start = end;
							}
						}
					}
				}
			}

			namespace
			{
				// Text's edges are blended with a gamma between the pixels' values (1: as the old fonts) and
				// light (sRGB's, about 2.2): all the way, light text on a dark background looks bold.
				constexpr double TextGamma = 1.45;

				// A channel's 256 values as 16-bit "light" (v ^ TextGamma), and 4096 steps of it (the top
				// 12 bits) back to the nearest channel value.
				struct tLinearTables
				{
					std::array<uint16_t, 256> toLinear {};
					std::array<u8, 4096> fromLinear {};
					tLinearTables(void)
					{
						auto lin = [](double v) { return std::pow(v, TextGamma); };
						auto srgb = [](double v) { return std::pow(v, 1.0 / TextGamma); };
						for (u32 i = 0; i < 256; i++)
							toLinear[i] = static_cast<uint16_t>(std::lround(lin(i / 255.0) * 65535.0));
						for (u32 i = 0; i < 4096; i++)
							fromLinear[i] = static_cast<u8>(std::lround(std::clamp(srgb((i + 0.5) / 4096.0), 0.0, 1.0) * 255.0));
					}
				};
				const tLinearTables& linearTables(void)
				{
					static const tLinearTables tables;
					return tables;
				}

				// color (its alpha a, 1 to 254) over an opaque dst, mixed gamma-corrected (TextGamma).
				inline u32 blendLinear(u32 color, u32 a, u32 dst)
				{
					const tLinearTables& t = linearTables();
					const u32 ia = 255 - a;
					auto mix = [&](u32 shift) {
						const u32 l = (t.toLinear[(color >> shift) & 0xFF] * a + t.toLinear[(dst >> shift) & 0xFF] * ia) / 255;
						return static_cast<u32>(t.fromLinear[l >> 4]) << shift;
					};
					return 0xFF000000u | mix(16) | mix(8) | mix(0);
				}

				// Blending in light makes dark text on a light background thin: the coverage's contrast
				// raised for dark colors (as DirectWrite and Skia do): a' = a (1 + c) / (1 + c a), c =
				// Contrast x (1 - 2 x the color's luminance), none from a luminance of 1/2 up. A table for
				// the last color (a run's, a grid's cells of one color).
				constexpr double Contrast = 0.6;
				struct tCoverageCurve
				{
					u32 rgb { 0xFFFFFFFFu };
					std::array<u8, 256> table {};
					const u8* of(u32 color)
					{
						color &= 0x00FFFFFFu;
						if (color != rgb)
						{
							rgb = color;
							const tLinearTables& t = linearTables();
							const double luminance = (0.2126 * t.toLinear[(color >> 16) & 0xFF] + 0.7152 * t.toLinear[(color >> 8) & 0xFF]
								+ 0.0722 * t.toLinear[color & 0xFF]) / 65535.0;
							const double c = Contrast * std::max(0.0, 1.0 - 2.0 * luminance);
							for (u32 i = 0; i < 256; i++)
							{
								const double a = i / 255.0;
								table[i] = static_cast<u8>(std::lround(a * (1.0 + c) / (1.0 + c * a) * 255.0));
							}
						}
						return table.data();
					}
				};

				// Character c's entry in font's table (its phase), null when it isn't in the font.
				inline const u8* glyphEntry(const tGlyphFont& font, u32 c, u32 phase)
				{
					if (c < font.first || c >= font.first + font.count)
						return nullptr;
					return font.table + (static_cast<std::size_t>(c - font.first) * font.phases + phase) * GlyphEntryBytes;
				}

				// How far b moves from a's place in 1/256 of a pixel (version 2's kerning), 0 without a pair.
				inline i64 glyphKerning(const tGlyphFont& font, u32 a, u32 b)
				{
					if (font.kerning == nullptr || a < font.first || a >= font.first + font.count)
						return 0;
					const u32 index = get32(font.kerning + static_cast<std::size_t>(a - font.first) * 4);
					u32 lo = index >> 8, hi = lo + (index & 0xFF);
					while (lo < hi)
					{
						const u32 mid = (lo + hi) / 2;
						const u32 pair = get32(font.kerning + (static_cast<std::size_t>(font.count) + mid) * 4);
						const u32 next = pair >> 16;
						if (next == b)
							return static_cast<int16_t>(pair & 0xFFFF);
						if (next < b)
							lo = mid + 1;
						else
							hi = mid;
					}
					return 0;
				}
			}

			// One glyph (its entry e) with its pen at x, its baseline at y, within [cx0, cx1) x [cy0, cy1)
			// (inside the target).
			static void drawGlyph(const tContext& ctx, const tGlyphFont& font, const u8* e, i64 pen, i64 y, u32 color, i64 cx0, i64 cy0, i64 cx1, i64 cy1, tCoverageCurve& curve)
			{
				const bool indexed = ctx.target.format == eFormat::Indexed8;
				const bool linear = (font.flags & GlyphFontLinear) != 0;
				const u8* contrast = linear && !indexed ? curve.of(color) : nullptr;
				const u32 alpha = color >> 24, rgb = color & 0x00FFFFFFu;
				const u32 pos = get32(e), size = get32(e + 4), offset = get32(e + 8);
				const u32 gx = pos >> 16, gy = pos & 0xFFFF, gw = size >> 24, gh = (size >> 16) & 0xFF;
				const i64 left = pen + static_cast<int16_t>(offset >> 16), top = y - static_cast<int16_t>(offset & 0xFFFF);
				if (gw == 0 || gh == 0 || gx + gw > font.atlasWidth || gy + gh > font.atlasHeight)
					return;
				const i64 x0 = std::max<i64>(left, cx0), x1 = std::min<i64>(left + gw, cx1);
				const i64 y0 = std::max<i64>(top, cy0), y1 = std::min<i64>(top + gh, cy1);
				for (i64 py = y0; py < y1; py++)
				{
					const u8* cov = font.atlas + static_cast<std::size_t>(gy + (py - top)) * font.atlasWidth + gx + (x0 - left);
					u8* p = ctx.target.row(static_cast<i32>(py)) + static_cast<std::size_t>(x0) * (indexed ? 1 : 4);
					for (i64 px = x0; px < x1; px++, cov++, p += indexed ? 1 : 4)
					{
						const u32 k = *cov;
						if (k == 0)
							continue;
						if (indexed)
						{
							if (k >= 128)
								*p = static_cast<u8>(color);
							continue;
						}
						const u32 a = ((contrast != nullptr ? contrast[k] : k) * alpha + 127) / 255;
						if (a == 255)
							put32(p, color);
						else if (a != 0)
						{
							const u32 d = get32(p);
							put32(p, linear && (d >> 24) == 255 ? blendLinear(color, a, d) : blendOver((a << 24) | rgb, d));
						}
					}
				}
			}

			// The pen in 1/256 of a pixel: from x, each character kerned from the one before, drawn at the
			// pen rounded to the nearest phase (its pixel and the phase's glyph), then its advance added.
			void drawGlyphs(const tContext& ctx, const tGlyphFont& font, i32 x, i32 y, u32 color, const u8* text, u32 count)
			{
				if (text == nullptr || font.table == nullptr || ctx.clip.empty())
					return;
				const i64 phases = font.phases;
				i64 pen = static_cast<i64>(x) * 256;
				u32 previous = 0;
				tCoverageCurve curve;
				for (u32 i = 0; i < count; i++)
				{
					const u32 c = text[i];
					if (i > 0)
						pen += glyphKerning(font, previous, c);
					previous = c;
					auto down = [](i64 n, i64 d) { return n >= 0 ? n / d : -((-n + d - 1) / d); };
					const i64 q = down(pen * phases + 128, 256);
					const i64 pixel = down(q, phases);
					const u8* e = glyphEntry(font, c, static_cast<u32>(q - pixel * phases));
					if (e == nullptr)
						continue;
					drawGlyph(ctx, font, e, pixel, y, color, ctx.clip.x0, ctx.clip.y0, ctx.clip.x1, ctx.clip.y1, curve);
					const u32 size = get32(e + 4);
					pen += static_cast<i64>((size >> 8) & 0xFF) * 256 + (size & 0xFF);
				}
			}

			void drawGlyphGrid(const tContext& ctx, const tGlyphFont& font, i32 x, i32 y, i32 cellWidth, i32 cellHeight, i32 baseline, const u8* cells, u32 columns, u32 rows, u32 pitch, u32 firstRow, const u32* palette, bool transparent)
			{
				if (font.table == nullptr || cells == nullptr || columns == 0 || rows == 0 || cellWidth <= 0 || cellHeight <= 0 || ctx.clip.empty())
					return;
				const i64 cw = cellWidth, chh = cellHeight;
				// Only the cells the clip shows: [r0, r1) x [c0, c1).
				auto first = [](i64 from, i64 at, i64 size) { return from >= at ? (from - at) / size : 0; };
				const i64 r0 = first(ctx.clip.y0, y, chh), c0 = first(ctx.clip.x0, x, cw);
				const i64 r1 = std::min<i64>(rows, ctx.clip.y1 <= y ? 0 : (ctx.clip.y1 - y + chh - 1) / chh);
				const i64 c1 = std::min<i64>(columns, ctx.clip.x1 <= x ? 0 : (ctx.clip.x1 - x + cw - 1) / cw);
				const bool indexed = ctx.target.format == eFormat::Indexed8;
				tCoverageCurve curve;
				for (i64 r = r0; r < r1; r++)
				{
					const u8* row = cells + static_cast<std::size_t>((firstRow + r) % rows) * pitch;
					const i64 cy = y + r * chh;
					const i64 py0 = std::max<i64>(cy, ctx.clip.y0), py1 = std::min<i64>(cy + chh, ctx.clip.y1);
					for (i64 c = c0; c < c1; c++)
					{
						const u8* cell = row + c * 4;
						const u32 fg = indexed ? cell[1] : palette[cell[1]], bg = indexed ? cell[2] : palette[cell[2]];
						const i64 left = x + c * cw;
						const i64 px0 = std::max<i64>(left, ctx.clip.x0), px1 = std::min<i64>(left + cw, ctx.clip.x1);
						if (!transparent)
							for (i64 py = py0; py < py1; py++)
								fillSpan(ctx, static_cast<i32>(py), clamp_i32(px0), clamp_i32(px1), bg);
						// (Below 32 too: code page 437's symbols, in a font that has them: drawGlyph looks.)
						if (cell[0] != 0 && cell[0] != ' ')
							if (const u8* e = glyphEntry(font, cell[0], 0))
								drawGlyph(ctx, font, e, left, cy + baseline, fg, px0, py0, px1, py1, curve);
					}
				}
			}

			void drawText(const tContext& ctx, const tFont& font, i32 x, i32 y, u32 foreground, u32 background, bool transparent, i32 scale, const u8* text, u32 count)
			{
				if (!font.valid() || text == nullptr)
					return;
				const i64 s = std::clamp(scale, 1, 16);
				const i64 cw = font.cellWidth * s, chh = font.cellHeight * s;
				i64 cx = x, cy = y;
				for (u32 i = 0; i < count; i++)
				{
					const u8 c = text[i];
					if (c == '\n')
					{
						cx = x;
						cy += chh;
						continue;
					}
					const i64 left = cx;
					cx += cw;
					if (left >= ctx.clip.x1 || left + cw <= ctx.clip.x0 || cy >= ctx.clip.y1 || cy + chh <= ctx.clip.y0)
						continue;
					const i32 gx = (c % 16) * font.cellWidth, gy = (c / 16) * font.cellHeight;
					for (i32 row = 0; row < font.cellHeight; row++)
					{
						const u8* ink = font.sheet.row(gy + row) + gx;
						for (i64 sr = 0; sr < s; sr++)
						{
							const i64 py = cy + row * s + sr;
							if (py < ctx.clip.y0 || py >= ctx.clip.y1)
								continue;
							// Runs of ink and of background, a span each.
							i32 start = 0;
							while (start < font.cellWidth)
							{
								const bool on = ink[start] != 0;
								i32 end = start + 1;
								while (end < font.cellWidth && (ink[end] != 0) == on)
									end++;
								if (on || !transparent)
									fillSpan(ctx, static_cast<i32>(py), clamp_i32(left + start * s), clamp_i32(left + end * s), on ? foreground : background);
								start = end;
							}
						}
					}
				}
			}
		}
	}
}
