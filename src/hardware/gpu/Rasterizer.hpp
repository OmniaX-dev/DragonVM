#pragma once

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
			}
			inline constexpr u32 bytesPerPixel(u8 format) { return format == eFormat::ARGB32 ? 4 : 1; }

			struct tSurface
			{
				u8* base { nullptr };
				i32 width { 0 };
				i32 height { 0 };
				u32 pitch { 0 };
				u8 format { eFormat::Indexed8 };

				inline bool valid(void) const { return base != nullptr && width > 0 && height > 0 && (format == eFormat::Indexed8 || format == eFormat::ARGB32) && pitch >= rowBytes(); }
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

				// The clip rectangle within the target (an empty clip: all of it).
				void setClip(i32 x, i32 y, i32 w, i32 h);
			};

			// 0xAARRGGBB a over b (straight alpha).
			u32 blendOver(u32 src, u32 dst);
			// The default palette (all opaque): the text modes' 16 colors, then the 256-color terminals' cube and grays.
			const u32* defaultPalette(void);

			// The pixels [x0, x1) of row y, clipped.
			void fillSpan(const tContext& ctx, i32 y, i32 x0, i32 x1, u32 color);
			void plot(const tContext& ctx, i32 x, i32 y, u32 color);
			void fillRect(const tContext& ctx, i32 x, i32 y, i32 w, i32 h, u32 color);
			// The border grows inwards.
			void drawRect(const tContext& ctx, i32 x, i32 y, i32 w, i32 h, u32 color, i32 thickness);
			// From the center of pixel (x1, y1) to the center of (x2, y2), both drawn. Thicker than 1: a
			// band thickness wide, centered on the line.
			void drawLine(const tContext& ctx, i32 x1, i32 y1, i32 x2, i32 y2, u32 color, i32 thickness);
			void fillEllipse(const tContext& ctx, i32 x, i32 y, i32 w, i32 h, u32 color);
			void drawEllipse(const tContext& ctx, i32 x, i32 y, i32 w, i32 h, u32 color, i32 thickness);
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
		}
	}
}
