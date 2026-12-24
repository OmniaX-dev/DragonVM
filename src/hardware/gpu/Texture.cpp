#include "Rasterizer.hpp"
#include <algorithm>
#include <cmath>

// Textures: sampling, scaled copies, triangles with interpolated colors and texture coordinates,
// and the depth surface. As the rest of the rasterizer: everything clipped to the context, so bands
// of rows draw the same pixels as the whole.
namespace dragon
{
	namespace hw
	{
		namespace gpu
		{
			namespace
			{
				inline void put32(u8* p, u32 v) { p[0] = static_cast<u8>(v >> 24); p[1] = static_cast<u8>(v >> 16); p[2] = static_cast<u8>(v >> 8); p[3] = static_cast<u8>(v); }
				inline u32 get32(const u8* p) { return (static_cast<u32>(p[0]) << 24) | (static_cast<u32>(p[1]) << 16) | (static_cast<u32>(p[2]) << 8) | static_cast<u32>(p[3]); }
				inline u32 get16(const u8* p) { return (static_cast<u32>(p[0]) << 8) | static_cast<u32>(p[1]); }
				inline void put16(u8* p, u32 v) { p[0] = static_cast<u8>(v >> 8); p[1] = static_cast<u8>(v); }

				// A coordinate of a texel, wrapped into [0, size).
				inline i32 wrap(i64 c, i32 size, u8 mode)
				{
					if (size <= 0)
						return 0;
					if (mode == eSampler::Repeat)
					{
						const i64 m = c % size;
						return static_cast<i32>(m < 0 ? m + size : m);
					}
					if (mode == eSampler::Mirror)
					{
						const i64 period = static_cast<i64>(size) * 2;
						i64 m = c % period;
						if (m < 0)
							m += period;
						return static_cast<i32>(m < size ? m : period - 1 - m);
					}
					return static_cast<i32>(std::clamp<i64>(c, 0, size - 1));
				}
				inline i64 floor_i64(double v) { return static_cast<i64>(std::floor(std::clamp(v, -1e15, 1e15))); }
				inline u32 channel(double v) { return static_cast<u32>(std::clamp(v, 0.0, 255.0) + 0.5) & 0xFF; }
				inline u32 pack(double a, double r, double g, double b) { return (channel(a) << 24) | (channel(r) << 16) | (channel(g) << 8) | channel(b); }
			}

			tSampler tSampler::from(u32 bits)
			{
				tSampler s;
				s.bilinear = (bits & eSampler::Bilinear) != 0;
				s.wrapU = static_cast<u8>((bits >> eSampler::WrapUShift) & 3);
				s.wrapV = static_cast<u8>((bits >> eSampler::WrapVShift) & 3);
				if (s.wrapU > eSampler::Mirror) s.wrapU = eSampler::Clamp;
				if (s.wrapV > eSampler::Mirror) s.wrapV = eSampler::Clamp;
				return s;
			}

			u32 texel(const tSurface& tex, const u32* palette, i32 x, i32 y, const tSampler& sampler)
			{
				const i32 tx = wrap(x, tex.width, sampler.wrapU), ty = wrap(y, tex.height, sampler.wrapV);
				const u8* row = tex.row(ty);
				if (tex.format == eFormat::ARGB32)
					return get32(row + static_cast<std::size_t>(tx) * 4);
				return (palette ? palette : defaultPalette())[row[tx]];
			}

			u32 sample(const tSurface& tex, const u32* palette, double u, double v, const tSampler& sampler)
			{
				if (!sampler.bilinear)
					return texel(tex, palette, static_cast<i32>(std::clamp<i64>(floor_i64(u), INT32_MIN, INT32_MAX)), static_cast<i32>(std::clamp<i64>(floor_i64(v), INT32_MIN, INT32_MAX)), sampler);
				const double fu = u - 0.5, fv = v - 0.5;
				const i64 x0 = floor_i64(fu), y0 = floor_i64(fv);
				const double ax = fu - static_cast<double>(x0), ay = fv - static_cast<double>(y0);
				double a = 0, r = 0, g = 0, b = 0;
				for (int k = 0; k < 4; k++)
				{
					const i64 x = x0 + (k & 1), y = y0 + (k >> 1);
					const double w = ((k & 1) ? ax : 1 - ax) * ((k >> 1) ? ay : 1 - ay);
					if (w <= 0)
						continue;
					const u32 t = texel(tex, palette, static_cast<i32>(std::clamp<i64>(x, INT32_MIN, INT32_MAX)), static_cast<i32>(std::clamp<i64>(y, INT32_MIN, INT32_MAX)), sampler);
					const double ta = static_cast<double>(t >> 24) * w;
					a += ta;
					r += ta * ((t >> 16) & 0xFF);
					g += ta * ((t >> 8) & 0xFF);
					b += ta * (t & 0xFF);
				}
				if (a <= 0)
					return 0;
				return pack(a, r / a, g / a, b / a);
			}

			u32 modulate(u32 a, u32 b)
			{
				u32 out = 0;
				for (int shift = 0; shift < 32; shift += 8)
				{
					const u32 x = (a >> shift) & 0xFF, y = (b >> shift) & 0xFF;
					out |= ((x * y + 127) / 255) << shift;
				}
				return out;
			}

			bool stretchBlit(const tContext& ctx, const tSurface& source, i32 sx, i32 sy, i32 sw, i32 sh, i32 dx, i32 dy, i32 dw, i32 dh, u32 mode, u32 key, const tSampler& sampler)
			{
				const u8 sf = source.format, df = ctx.target.format;
				if (df == eFormat::Indexed8 && (sf != eFormat::Indexed8 || mode == eBlit::Alpha || sampler.bilinear))
					return false;
				if (dw <= 0 || dh <= 0 || sw == 0 || sh == 0)
					return true;
				const i64 x0 = std::max<i64>(dx, ctx.clip.x0), x1 = std::min<i64>(static_cast<i64>(dx) + dw, ctx.clip.x1);
				const i64 y0 = std::max<i64>(dy, ctx.clip.y0), y1 = std::min<i64>(static_cast<i64>(dy) + dh, ctx.clip.y1);
				if (x0 >= x1 || y0 >= y1)
					return true;
				const double kx = static_cast<double>(sw) / dw, ky = static_cast<double>(sh) / dh;
				const u32* palette = ctx.palette ? ctx.palette : defaultPalette();
				// A negative size goes backwards from sx (a flip: sx is then the rectangle's far edge).
				const double ox = static_cast<double>(sx);
				for (i64 y = y0; y < y1; y++)
				{
					const double v = static_cast<double>(sy) + (static_cast<double>(y - dy) + 0.5) * ky;
					u8* dst = ctx.target.row(static_cast<i32>(y));
					for (i64 x = x0; x < x1; x++)
					{
						const double u = ox + (static_cast<double>(x - dx) + 0.5) * kx;
						if (df == eFormat::Indexed8)
						{
							const i32 tx = wrap(floor_i64(u), source.width, sampler.wrapU), ty = wrap(floor_i64(v), source.height, sampler.wrapV);
							const u8 index = source.row(ty)[tx];
							if (mode == eBlit::ColorKey && index == (key & 0xFF))
								continue;
							dst[x] = index;
							continue;
						}
						u32 pixel = 0;
						if (mode == eBlit::ColorKey)
						{
							// (the key is the source's own value: its index, or its word)
							const i32 tx = wrap(floor_i64(u), source.width, sampler.wrapU), ty = wrap(floor_i64(v), source.height, sampler.wrapV);
							const u8* row = source.row(ty);
							const u32 raw = sf == eFormat::ARGB32 ? get32(row + static_cast<std::size_t>(tx) * 4) : row[tx];
							if (raw == (sf == eFormat::ARGB32 ? key : (key & 0xFF)))
								continue;
							pixel = sf == eFormat::ARGB32 ? raw : palette[raw];
						}
						else
							pixel = sample(source, palette, u, v, sampler);
						u8* p = dst + static_cast<std::size_t>(x) * 4;
						put32(p, mode == eBlit::Alpha ? blendOver(pixel, get32(p)) : pixel);
					}
				}
				return true;
			}

			bool drawTriangle(const tContext& ctx, const tVertex v[3], const tSurface* texture, const tSampler& sampler)
			{
				const bool indexed = ctx.target.format == eFormat::Indexed8;
				if (indexed && (texture != nullptr || v[1].color != v[0].color || v[2].color != v[0].color))
					return false;
				const double xs[3] = { v[0].x, v[1].x, v[2].x }, ys[3] = { v[0].y, v[1].y, v[2].y };
				const double det = (xs[1] - xs[0]) * (ys[2] - ys[0]) - (xs[2] - xs[0]) * (ys[1] - ys[0]);
				if (det == 0 || !std::isfinite(det))
					return true;
				// Each value as a plane: value(x, y) = at0 + ddx (x - x0) + ddy (y - y0).
				struct tPlane { double at0, ddx, ddy; double at(double x, double y) const { return at0 + ddx * x + ddy * y; } };
				auto plane = [&](double a0, double a1, double a2) {
					const double ddx = ((a1 - a0) * (ys[2] - ys[0]) - (a2 - a0) * (ys[1] - ys[0])) / det;
					const double ddy = ((a2 - a0) * (xs[1] - xs[0]) - (a1 - a0) * (xs[2] - xs[0])) / det;
					return tPlane { a0 - ddx * xs[0] - ddy * ys[0], ddx, ddy };
				};
				auto ch = [&](int shift) { return plane((v[0].color >> shift) & 0xFF, (v[1].color >> shift) & 0xFF, (v[2].color >> shift) & 0xFF); };
				const bool flat = v[1].color == v[0].color && v[2].color == v[0].color;
				const tPlane pa = ch(24), pr = ch(16), pg = ch(8), pb = ch(0);
				const tPlane pu = plane(v[0].u, v[1].u, v[2].u), pv = plane(v[0].v, v[1].v, v[2].v);
				const tPlane pz = plane(v[0].z, v[1].z, v[2].z);
				const bool useDepth = (ctx.depthTest || ctx.depthWrite) && ctx.depth.validDepth();
				const u32* palette = ctx.palette ? ctx.palette : defaultPalette();
				triangleSpans(ctx.clip, xs, ys, [&](i32 row, i32 x0, i32 xe) {
					const double py = row + 0.5;
					u8* dst = ctx.target.row(row);
					u8* depthRow = (useDepth && row < ctx.depth.height) ? ctx.depth.row(row) : nullptr;
					for (i32 x = x0; x < xe; x++)
					{
						const double px = x + 0.5;
						if (useDepth)
						{
							if (depthRow == nullptr || x >= ctx.depth.width)
								continue;
							const u32 z = static_cast<u32>(std::clamp(pz.at(px, py) + 0.5, 0.0, 65535.0));
							u8* d = depthRow + static_cast<std::size_t>(x) * 2;
							if (ctx.depthTest && z > get16(d))
								continue;
							if (ctx.depthWrite)
								put16(d, z);
						}
						if (indexed)
						{
							dst[x] = static_cast<u8>(v[0].color);
							continue;
						}
						u32 color = flat ? v[0].color : pack(pa.at(px, py), pr.at(px, py), pg.at(px, py), pb.at(px, py));
						if (texture != nullptr)
							color = modulate(sample(*texture, palette, pu.at(px, py), pv.at(px, py), sampler), color);
						u8* p = dst + static_cast<std::size_t>(x) * 4;
						put32(p, ctx.blend ? blendOver(color, get32(p)) : color);
					}
				});
				return true;
			}

			void clearDepth(const tContext& ctx, u32 value)
			{
				if (!ctx.depth.validDepth())
					return;
				const i32 x1 = std::min(ctx.clip.x1, ctx.depth.width), y1 = std::min(ctx.clip.y1, ctx.depth.height);
				const u32 z = std::min<u32>(value, 0xFFFF);
				for (i32 y = ctx.clip.y0; y < y1; y++)
				{
					u8* row = ctx.depth.row(y);
					for (i32 x = ctx.clip.x0; x < x1; x++)
						put16(row + static_cast<std::size_t>(x) * 2, z);
				}
			}
		}
	}
}
