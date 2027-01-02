#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstddef>

namespace dragon
{
	namespace hw
	{
		namespace gpu
		{
			using u8 = std::uint8_t;
			using u32 = std::uint32_t;
			using i32 = std::int32_t;
			using u64 = std::uint64_t;
			using i64 = std::int64_t;

			// ============================================================================
			// The video card's drawing, on surfaces in the machine's memory (no ostd, no ogfx:
			// gpu_test uses it on a buffer of its own).
			//
			// A surface: width x height pixels, a row every pitch bytes from base, in one of
			// the formats: Indexed8 (a byte, a palette index) or ARGB32 (a word, 0xAARRGGBB, as
			// the machine stores words: big-endian, so the bytes are A, R, G, B). Colors are given
			// in the target's format (Indexed8: the low byte).
			//
			// Everything is clipped to the context's clip rectangle (half-open, inside the
			// target): a command split into bands of rows, one context each, draws the same
			// pixels as the whole command (what several threads would do with it).
			//
			// Pixel coverage: a pixel is drawn when its center is inside the shape (coordinates
			// are pixel corners for rectangles and ellipses, pixel centers for points, lines and
			// triangles). Triangles follow the top-left rule: two triangles that share an edge
			// draw each of its pixels once.
			// ============================================================================
			namespace eFormat
			{
				inline constexpr u8 Indexed8 = 0;
				inline constexpr u8 ARGB32 = 1;
				inline constexpr u8 Depth16 = 2;		// a depth surface's: 2 bytes a pixel (big-endian), 0 near, 0xFFFF far
			}
			inline constexpr u32 bytesPerPixel(u8 format) { return format == eFormat::ARGB32 ? 4 : (format == eFormat::Depth16 ? 2 : 1); }

			struct tSurface
			{
				u8* base { nullptr };
				i32 width { 0 };
				i32 height { 0 };
				u32 pitch { 0 };
				u8 format { eFormat::Indexed8 };

				inline bool valid(void) const { return base != nullptr && width > 0 && height > 0 && (format == eFormat::Indexed8 || format == eFormat::ARGB32) && pitch >= rowBytes(); }
				inline bool validDepth(void) const { return base != nullptr && width > 0 && height > 0 && format == eFormat::Depth16 && pitch >= rowBytes(); }
				inline u32 rowBytes(void) const { return static_cast<u32>(width) * bytesPerPixel(format); }
				// The bytes from base that the surface covers.
				inline u64 byteSize(void) const { return height <= 0 ? 0 : static_cast<u64>(pitch) * static_cast<u64>(height - 1) + rowBytes(); }
				inline u8* row(i32 y) const { return base + static_cast<std::size_t>(pitch) * static_cast<std::size_t>(y); }
			};

			struct tClip
			{
				i32 x0 { 0 }, y0 { 0 }, x1 { 0 }, y1 { 0 };		// [x0, x1) x [y0, y1)
				inline bool empty(void) const { return x0 >= x1 || y0 >= y1; }
			};

			// A font: 256 glyphs in a 16 x 16 grid of cellWidth x cellHeight cells, on an Indexed8
			// surface (character c in column c % 16, row c / 16); a non-zero byte is ink.
			struct tFont
			{
				tSurface sheet;
				i32 cellWidth { 0 };
				i32 cellHeight { 0 };
				inline bool valid(void) const { return sheet.valid() && sheet.format == eFormat::Indexed8 && cellWidth > 0 && cellHeight > 0 && sheet.width >= cellWidth * 16 && sheet.height >= cellHeight * 16; }
			};

			// A font of smooth glyphs (GlyphRun): each glyph a box of its atlas (one byte of coverage a
			// pixel, 0 to 255), where it goes from the pen (left, top above the baseline) and how far the pen
			// moves. Its table: an entry of 3 words a glyph, from character first on (GlyphEntryBytes).
			// Version 2: each glyph drawn phases times (moved right by a phase's part of a pixel; a character's
			// entries one after the other), the advances' fractions, the kerning, the flags.
			struct tGlyphFont
			{
				const u8* table { nullptr };
				const u8* atlas { nullptr };
				u32 first { 0 };
				u32 count { 0 };
				u32 atlasWidth { 0 };
				u32 atlasHeight { 0 };
				u32 phases { 1 };
				u32 pairs { 0 };
				u32 flags { 0 };
				const u8* kerning { nullptr };					// count words (first pair << 8 | pairs), then the pairs
			};
			inline constexpr u32 GlyphFontMagic = 0x44464E54;		// "DFNT"
			inline constexpr u32 GlyphFontHeaderBytes = 48;		// version 1
			inline constexpr u32 GlyphFontHeaderBytes2 = 64;		// version 2: phases, kerning offset, pairs, flags
			inline constexpr u32 GlyphFontLinear = 1;				// flags: the edges blended gamma-corrected (Rasterizer.cpp: TextGamma, Contrast)
			inline constexpr u32 MaxGlyphPhases = 4;
			inline constexpr u32 GlyphEntryBytes = 12;			// x << 16 | y; w << 24 | h << 16 | advance << 8 | its fraction (1/256, version 2); left << 16 | top (signed 16 bits each)
			inline constexpr u32 MaxGlyphAtlasSide = 4096;

			namespace eBlit
			{
				inline constexpr u32 Copy = 0;			// every pixel
				inline constexpr u32 ColorKey = 1;		// not the source pixels equal to the key (in the source's format)
				inline constexpr u32 Alpha = 2;			// ARGB32 onto ARGB32: blended by the source's alpha
			}

			struct tContext
			{
				tSurface target;
				tClip clip;					// inside the target
				bool blend { false };		// ARGB32 targets: colors with alpha < 255 blended over the pixels
				const u32* palette { nullptr };	// 256 0xAARRGGBB: Indexed8 sources onto ARGB32 targets
				// Triangles: the depth surface (base nullptr: none), pixel for pixel with the target (pixels
				// past its size aren't drawn while it's used). A pixel passes when its z <= the depth there.
				tSurface depth;
				bool depthTest { false };
				bool depthWrite { false };

				// The clip rectangle within the target (an empty clip: all of it).
				void setClip(i32 x, i32 y, i32 w, i32 h);
			};

			// 0xAARRGGBB a over b (straight alpha).
			u32 blendOver(u32 src, u32 dst);
			// The default palette (all opaque): the text modes' 16 colors, then the 256-color terminals' cube and grays.
			const u32* defaultPalette(void);

			// The pixels [x0, x1) of row y, clipped.
			void fillSpan(const tContext& ctx, i32 y, i32 x0, i32 x1, u32 color);
			// count characters of text from x, its baseline at y, in color: each pixel of a glyph the color
			// with its alpha times the coverage, blended (ARGB32), or the color's index where the coverage is
			// at least half (Indexed8). '\n' starts a new line (the font's line height is the caller's: not here).
			void drawGlyphs(const tContext& ctx, const tGlyphFont& font, i32 x, i32 y, u32 color, const u8* text, u32 count);
			void plot(const tContext& ctx, i32 x, i32 y, u32 color);
			void fillRect(const tContext& ctx, i32 x, i32 y, i32 w, i32 h, u32 color);
			// The border grows inwards.
			void drawRect(const tContext& ctx, i32 x, i32 y, i32 w, i32 h, u32 color, i32 thickness);
			// From the center of pixel (x1, y1) to the center of (x2, y2), both drawn. Thicker than 1: a
			// band thickness wide, centered on the line.
			void drawLine(const tContext& ctx, i32 x1, i32 y1, i32 x2, i32 y2, u32 color, i32 thickness);
			void fillEllipse(const tContext& ctx, i32 x, i32 y, i32 w, i32 h, u32 color);
			void drawEllipse(const tContext& ctx, i32 x, i32 y, i32 w, i32 h, u32 color, i32 thickness);
			// Smooth shapes (GPU version 8: the Smooth flag, RoundRect): each pixel's coverage from how far
			// its center is from the shape's edge, the color's alpha times it, always blended (ARGB32; on
			// Indexed8 the color's index where it is at least half).
			// The ellipse in the rectangle, filled (thickness 0) or its border thickness pixels inside it.
			void smoothEllipse(const tContext& ctx, i32 x, i32 y, i32 w, i32 h, u32 color, i32 thickness);
			// From the center of pixel (x1, y1) to the center of (x2, y2): a band thickness wide, round at
			// its ends.
			void smoothLine(const tContext& ctx, i32 x1, i32 y1, i32 x2, i32 y2, u32 color, i32 thickness);
			// A rectangle with corners of radius r (at most half its width and height), filled (thickness 0)
			// or its border thickness pixels inside it; softness > 0: its edge fades over that many pixels,
			// half inside, half outside (a shadow), else over one. corners: which are round (bits: 1 top left,
			// 2 top right, 4 bottom right, 8 bottom left; 0: all), the others square.
			void smoothRoundRect(const tContext& ctx, i32 x, i32 y, i32 w, i32 h, i32 r, u32 color, i32 thickness, i32 softness, u32 corners = 0);
			// The corners at the centers of the pixels.
			void fillTriangle(const tContext& ctx, i32 x1, i32 y1, i32 x2, i32 y2, i32 x3, i32 y3, u32 color);
			// Corners anywhere (in pixels: the pixel (x, y) has its center at x + 0.5, y + 0.5).
			void fillTriangleF(const tContext& ctx, float x1, float y1, float x2, float y2, float x3, float y3, u32 color);
			// The w x h pixels at (sx, sy) of source to (dx, dy) of the target. False: the formats
			// can't be mixed that way (ARGB32 onto Indexed8; Alpha onto Indexed8).
			bool blit(const tContext& ctx, const tSurface& source, i32 sx, i32 sy, i32 w, i32 h, i32 dx, i32 dy, u32 mode, u32 key);
			// Within the target, also overlapping (a scroll): the source is read before it's written.
			// The pixels outside the target aren't copied; the clip limits where they go.
			void copyRect(const tContext& ctx, i32 sx, i32 sy, i32 w, i32 h, i32 dx, i32 dy);
			// Text: count characters, each a cell of the font, scale times its size. '\n' starts a new
			// line at x. Without a background (transparent), only the ink is drawn.
			void drawText(const tContext& ctx, const tFont& font, i32 x, i32 y, u32 foreground, u32 background, bool transparent, i32 scale, const u8* text, u32 count);
			// TextGrid: columns x rows cells of 4 bytes (the character, the foreground and the background
			// as palette numbers, 0), a cell of the font each, from x, y. The picture's row r is the cells'
			// row (firstRow + r) % rows, pitch bytes apart (a text frame's ring). palette: 256 colors
			// (ARGB32 targets; on Indexed8 the numbers are the colors). transparent: only the ink.
			void drawTextGrid(const tContext& ctx, const tFont& font, i32 x, i32 y, const u8* cells, u32 columns, u32 rows, u32 pitch, u32 firstRow, const u32* palette, bool transparent);
			// A TextGrid's cells in a smooth font (GlyphGrid): each cell cellWidth x cellHeight, its
			// background (unless transparent), then its character's glyph in its foreground (blended by
			// the coverage, within the cell), the baseline baseline pixels below the cell's top.
			void drawGlyphGrid(const tContext& ctx, const tGlyphFont& font, i32 x, i32 y, i32 cellWidth, i32 cellHeight, i32 baseline, const u8* cells, u32 columns, u32 rows, u32 pitch, u32 firstRow, const u32* palette, bool transparent);

			// ---- Textures (Texture.cpp) ----
			// How a surface is read between and past its texels: bit 0 bilinear (else nearest), bits 1-2
			// the wrap of u, bits 3-4 of v (0 clamp to the edge, 1 repeat, 2 mirror).
			namespace eSampler
			{
				inline constexpr u32 Bilinear = 0x01;
				inline constexpr u32 Clamp = 0, Repeat = 1, Mirror = 2;
				inline constexpr u32 WrapUShift = 1, WrapVShift = 3;
				inline constexpr u32 Mask = 0x1F;
			}
			struct tSampler
			{
				bool bilinear { false };
				u8 wrapU { eSampler::Clamp };
				u8 wrapV { eSampler::Clamp };
				static tSampler from(u32 bits);
			};
			// Texel (x, y) of a surface (wrapped), as 0xAARRGGBB (Indexed8: through the palette).
			u32 texel(const tSurface& tex, const u32* palette, i32 x, i32 y, const tSampler& sampler);
			// At (u, v), in texels: texel i has its center at i + 0.5. Bilinear: the 4 nearest, weighted by
			// their alpha too (no dark edges round transparent texels).
			u32 sample(const tSurface& tex, const u32* palette, double u, double v, const tSampler& sampler);
			// (a x b) per channel, 0 to 255 each.
			u32 modulate(u32 a, u32 b);

			// The source's rectangle (sx, sy, sw, sh: a negative size goes backwards from sx, a flip; past the source: wrapped) to
			// the target's (dx, dy, dw, dh), scaled. Modes as blit (ColorKey: on the nearest texel).
			// Indexed8 onto Indexed8: nearest only, Copy or ColorKey. False: formats that can't be mixed so.
			bool stretchBlit(const tContext& ctx, const tSurface& source, i32 sx, i32 sy, i32 sw, i32 sh, i32 dx, i32 dy, i32 dw, i32 dh, u32 mode, u32 key, const tSampler& sampler);

			// A triangle's corner: in pixels (center of pixel (x, y): x + 0.5, y + 0.5), z for the depth
			// test (0 to 65535), u, v in texels, a color 0xAARRGGBB. The values between the corners are
			// interpolated (linearly: no perspective).
			struct tVertex
			{
				double x { 0 }, y { 0 }, z { 0 }, u { 0 }, v { 0 };
				u32 color { 0xFFFFFFFF };
			};
			// The pixels whose centers are inside, by the top-left rule (as fillTriangleF). texture: each pixel
			// the texel times the color (nullptr: the color). ARGB32 targets (Indexed8: only flat, untextured:
			// the first corner's color). False: an Indexed8 target with a texture or different colors.
			bool drawTriangle(const tContext& ctx, const tVertex v[3], const tSurface* texture, const tSampler& sampler);
			// The depth surface's pixels in the clip, to value.
			void clearDepth(const tContext& ctx, u32 value);

			// The rows of a triangle (corners anywhere, as fillTriangleF): fn(row, x0, x1) for each row's
			// pixels [x0, x1) whose centers are inside, clipped.
			template <typename F>
			void triangleSpans(const tClip& clip, const double xs[3], const double ys[3], F&& fn)
			{
				for (int i = 0; i < 3; i++)
					if (!std::isfinite(xs[i]) || !std::isfinite(ys[i]))
						return;
				const double ymin = std::min({ ys[0], ys[1], ys[2] }), ymax = std::max({ ys[0], ys[1], ys[2] });
				// The rows whose centers are in [ymin, ymax) (top included, bottom not).
				const i64 r0 = std::max<i64>(static_cast<i64>(std::ceil(std::max(ymin, -1e12) - 0.5)), clip.y0);
				const i64 r1 = std::min<i64>(static_cast<i64>(std::ceil(std::min(ymax, 1e12) - 0.5)), clip.y1);
				for (i64 row = r0; row < r1; row++)
				{
					const double py = static_cast<double>(row) + 0.5;
					double xl = 0, xr = 0;
					int crossings = 0;
					for (int e = 0; e < 3; e++)
					{
						const int a = e, b = (e + 1) % 3;
						const double ya = ys[a], yb = ys[b];
						if (ya == yb)
							continue;
						const double lo = std::min(ya, yb), hi = std::max(ya, yb);
						if (py < lo || py >= hi)
							continue;
						const double x = xs[a] + (py - ya) * (xs[b] - xs[a]) / (yb - ya);
						if (crossings == 0)
							xl = xr = x;
						else
						{
							xl = std::min(xl, x);
							xr = std::max(xr, x);
						}
						crossings++;
					}
					if (crossings < 2)
						continue;
					// Pixel centers in [xl, xr): the left edge included, the right one not.
					const i64 x0 = std::max<i64>(static_cast<i64>(std::ceil(std::max(xl, -1e12) - 0.5)), clip.x0);
					const i64 xe = std::min<i64>(static_cast<i64>(std::ceil(std::min(xr, 1e12) - 0.5)), clip.x1);
					if (x0 < xe)
						fn(static_cast<i32>(row), static_cast<i32>(x0), static_cast<i32>(xe));
				}
			}
		}
	}
}
