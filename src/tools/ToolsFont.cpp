#include "Tools.hpp"
#include "SDLInclude.hpp"
#include <SDL3_ttf/SDL_ttf.h>
#if DTOOLS_FREETYPE
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#include <hb.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

// dtools font: a TrueType / OpenType font at one pixel size, as the GPU's GlyphRun draws it (a font
// block: other/info/dragon.html#vm-gpu). The file is the block itself, so a guest program loads it and
// gives the GPU its address (libgfx's gfx::Font).
//   The block, big-endian words: magic "DFNT", version 1, the pixel size, the line height, the ascent,
//   the first character, how many, the atlas's width and height, the table's offset, the atlas's
//   offset, the descent. Then the table: 3 words a character (x << 16 | y in the atlas; w << 24 |
//   h << 16 | advance << 8; left << 16 | top, signed 16 bits: from the pen, and above the baseline),
//   then the atlas: a byte of coverage a pixel, its rows one after the other.
// Version 2 (made when dtools has FreeType and HarfBuzz): 4 more header words: the phases (1 to 4:
//   each glyph drawn that many times, moved right by a phase's part of a pixel, so that text can be
//   placed at fractions of pixels), the kerning's offset (0: none), its pairs, the flags (bit 0
//   Linear: the GPU blends the edges gamma-corrected). The table has count x phases entries (a
//   character's phases one after the other), the low byte of an entry's second word the advance's
//   fraction (1/256 of a pixel). The kerning: a word for each character (its pairs' first << 8 | how
//   many), then the pairs, a word each (the next character << 16 | the distance in 1/256 of a pixel,
//   signed 16 bits), each character's sorted by the next one.
// The characters are Latin-1 (32 to 255), or with --cp437 DragonOS's screen's (code page 437: a
// console's cells, std::ascii): 1 to 31 and 127 to 255 are then its characters (the symbols below 32:
// the faces, the suits, the triangles and arrows dcurses draws, 7 a big dot as the machine's screen
// has it), and its box drawing, blocks and shades are drawn to fill a cell (the advance x the line
// height, the ascent above the baseline), so that they join from a cell to the next, as a terminal's
// grid draws them (GlyphGrid). --fallback <font>: a character the font doesn't have, from that one
// (at the same size, a cell wide with --cp437).
namespace dragon
{
	namespace
	{
		constexpr u32 FontMagic = 0x44464E54;
		constexpr u32 HeaderBytes = 48, HeaderBytes2 = 64;
		constexpr u32 FlagLinear = 1;
		constexpr u32 EntryBytes = 12;
		constexpr u32 LatinFirst = 32, LatinCount = 224;
		constexpr u32 Cp437First = 1, Cp437Count = 255;

		void put32(std::vector<u8>& out, std::size_t at, u32 v)
		{
			out[at] = static_cast<u8>(v >> 24); out[at + 1] = static_cast<u8>(v >> 16);
			out[at + 2] = static_cast<u8>(v >> 8); out[at + 3] = static_cast<u8>(v);
		}

		struct Glyph
		{
			std::vector<u8> coverage;		// w x h
			i32 w { 0 }, h { 0 };
			i32 left { 0 }, top { 0 };
			i32 advance { 0 };				// whole pixels
			i32 fraction { 0 };				// and 1/256 (version 2)
			i32 x { 0 }, y { 0 };			// in the atlas
		};

		// Code page 437's characters 0 to 31 (Unicode): 7 as the screen's font draws it, a big dot (U+25CF),
		// not the small bullet (U+2022); 16 and 17 the triangles that go with 30 and 31's (U+25B6, U+25C0),
		// not the pointers (U+25BA, U+25C4: not the same size in every font).
		constexpr u32 Cp437Low[32] = {
			0x0000, 0x263A, 0x263B, 0x2665, 0x2666, 0x2663, 0x2660, 0x25CF, 0x25D8, 0x25CB, 0x25D9, 0x2642, 0x2640, 0x266A, 0x266B, 0x263C,
			0x25B6, 0x25C0, 0x2195, 0x203C, 0x00B6, 0x00A7, 0x25AC, 0x21A8, 0x2191, 0x2193, 0x2192, 0x2190, 0x221F, 0x2194, 0x25B2, 0x25BC };

		// Code page 437's characters 128 to 255 (Unicode).
		constexpr u32 Cp437[128] = {
			0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x00E0, 0x00E5, 0x00E7, 0x00EA, 0x00EB, 0x00E8, 0x00EF, 0x00EE, 0x00EC, 0x00C4, 0x00C5,
			0x00C9, 0x00E6, 0x00C6, 0x00F4, 0x00F6, 0x00F2, 0x00FB, 0x00F9, 0x00FF, 0x00D6, 0x00DC, 0x00A2, 0x00A3, 0x00A5, 0x20A7, 0x0192,
			0x00E1, 0x00ED, 0x00F3, 0x00FA, 0x00F1, 0x00D1, 0x00AA, 0x00BA, 0x00BF, 0x2310, 0x00AC, 0x00BD, 0x00BC, 0x00A1, 0x00AB, 0x00BB,
			0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C, 0x255B, 0x2510,
			0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F, 0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x2567,
			0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256B, 0x256A, 0x2518, 0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580,
			0x03B1, 0x00DF, 0x0393, 0x03C0, 0x03A3, 0x03C3, 0x00B5, 0x03C4, 0x03A6, 0x0398, 0x03A9, 0x03B4, 0x221E, 0x03C6, 0x03B5, 0x2229,
			0x2261, 0x00B1, 0x2265, 0x2264, 0x2320, 0x2321, 0x00F7, 0x2248, 0x00B0, 0x2219, 0x00B7, 0x221A, 0x207F, 0x00B2, 0x25A0, 0x00A0 };

		// A box drawing character's arms (up, down, left, right: 0 none, 1 single, 2 double), those of
		// code page 437 (U+2500 to U+256C). False: not one of them.
		bool arms(u32 u, int& up, int& down, int& left, int& right)
		{
			struct Box { u32 u; int up, down, left, right; };
			static const Box boxes[] = {
				{ 0x2500, 0, 0, 1, 1 }, { 0x2502, 1, 1, 0, 0 }, { 0x250C, 0, 1, 0, 1 }, { 0x2510, 0, 1, 1, 0 }, { 0x2514, 1, 0, 0, 1 },
				{ 0x2518, 1, 0, 1, 0 }, { 0x251C, 1, 1, 0, 1 }, { 0x2524, 1, 1, 1, 0 }, { 0x252C, 0, 1, 1, 1 }, { 0x2534, 1, 0, 1, 1 },
				{ 0x253C, 1, 1, 1, 1 }, { 0x2550, 0, 0, 2, 2 }, { 0x2551, 2, 2, 0, 0 }, { 0x2552, 0, 1, 0, 2 }, { 0x2553, 0, 2, 0, 1 },
				{ 0x2554, 0, 2, 0, 2 }, { 0x2555, 0, 1, 2, 0 }, { 0x2556, 0, 2, 1, 0 }, { 0x2557, 0, 2, 2, 0 }, { 0x2558, 1, 0, 0, 2 },
				{ 0x2559, 2, 0, 0, 1 }, { 0x255A, 2, 0, 0, 2 }, { 0x255B, 1, 0, 2, 0 }, { 0x255C, 2, 0, 1, 0 }, { 0x255D, 2, 0, 2, 0 },
				{ 0x255E, 1, 1, 0, 2 }, { 0x255F, 2, 2, 0, 1 }, { 0x2560, 2, 2, 0, 2 }, { 0x2561, 1, 1, 2, 0 }, { 0x2562, 2, 2, 1, 0 },
				{ 0x2563, 2, 2, 2, 0 }, { 0x2564, 0, 1, 2, 2 }, { 0x2565, 0, 2, 1, 1 }, { 0x2566, 0, 2, 2, 2 }, { 0x2567, 1, 0, 2, 2 },
				{ 0x2568, 2, 0, 1, 1 }, { 0x2569, 2, 0, 2, 2 }, { 0x256A, 1, 1, 2, 2 }, { 0x256B, 2, 2, 1, 1 }, { 0x256C, 2, 2, 2, 2 } };
			for (const Box& b : boxes)
				if (b.u == u)
				{
					up = b.up; down = b.down; left = b.left; right = b.right;
					return true;
				}
			return false;
		}

		// The box drawing characters, blocks and shades of code page 437 drawn to fill the cell (w x h,
		// its top at the ascent line). False: u isn't one of them.
		bool drawCell(u32 u, i32 w, i32 h, i32 size, i32 ascent, Glyph& g)
		{
			g.coverage.assign(static_cast<std::size_t>(w) * h, 0);
			auto fill = [&](i32 x0, i32 y0, i32 x1, i32 y1, u8 v) {	// [x0, x1) x [y0, y1)
				for (i32 y = std::max(0, y0); y < std::min(h, y1); y++)
					for (i32 x = std::max(0, x0); x < std::min(w, x1); x++)
						g.coverage[static_cast<std::size_t>(y) * w + x] = v;
			};
			int up = 0, down = 0, left = 0, right = 0;
			if (u == 0x2591 || u == 0x2592 || u == 0x2593)				// shades: a quarter, half, three quarters
				fill(0, 0, w, h, u == 0x2591 ? 64 : u == 0x2592 ? 128 : 192);
			else if (u == 0x2588)
				fill(0, 0, w, h, 255);
			else if (u == 0x2584)
				fill(0, h / 2, w, h, 255);
			else if (u == 0x2580)
				fill(0, 0, w, h / 2, 255);
			else if (u == 0x258C)
				fill(0, 0, w / 2, h, 255);
			else if (u == 0x2590)
				fill(w / 2, 0, w, h, 255);
			else if (arms(u, up, down, left, right))
			{
				const i32 t = std::max(1, (size + 6) / 14);				// a line's thickness
				const i32 d = t;										// a double line's two from the middle
				const i32 cx = (w - t) / 2, cy = (h - t) / 2;			// the single lines' first pixel
				// A single line: through the middle, or from it to the edge. Where a double line crosses
				// its way, it stops at that one's near line.
				const bool vdouble = up == 2 || down == 2, hdouble = left == 2 || right == 2;
				if (left == 1 || right == 1)
					fill(left == 1 ? 0 : (vdouble ? cx + d : cx), cy, right == 1 ? w : (vdouble ? cx - d + t : cx + t), cy + t, 255);
				if (up == 1 || down == 1)
					fill(cx, up == 1 ? 0 : (hdouble ? cy + d : cy), cx + t, down == 1 ? h : (hdouble ? cy - d + t : cy + t), 255);
				// A double arm: two lines d from the middle. Each ends at the middle by the arm across it
				// on its side: past it (none, so that the corner closes), at the single line, or short of
				// the other double's line (its inner corner).
				auto end = [&](int across) { return across == 0 ? d : across == 1 ? 0 : -d; };
				for (int k = -1; k <= 1; k += 2)
				{
					const i32 y = cy + k * d, x = cx + k * d;
					if (left == 2)
						fill(0, y, cx + t + end(k < 0 ? up : down), y + t, 255);
					if (right == 2)
						fill(cx - end(k < 0 ? up : down), y, w, y + t, 255);
					if (up == 2)
						fill(x, 0, x + t, cy + t + end(k < 0 ? left : right), 255);
					if (down == 2)
						fill(x, cy - end(k < 0 ? left : right), x + t, h, 255);
				}
			}
			else
				return false;
			g.w = w;
			g.h = h;
			g.left = 0;
			g.top = ascent;
			return true;
		}

		// One character: its coverage cropped to its ink, where that is from the pen and the baseline.
		bool render(TTF_Font* font, u32 c, i32 ascent, Glyph& g)
		{
			int minx = 0, maxx = 0, miny = 0, maxy = 0, advance = 0;
			if (!TTF_GetGlyphMetrics(font, c, &minx, &maxx, &miny, &maxy, &advance))
				return false;
			g.advance = advance;
			if (c == ' ' || c == 0xA0)
				return true;
			SDL_Color white { 255, 255, 255, 255 };
			SDL_Surface* s = TTF_RenderGlyph_Blended(font, c, white);
			if (s == nullptr)
				return true;						// (nothing to draw: a control character, a missing one)
			SDL_Surface* rgba = SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGBA32);
			SDL_DestroySurface(s);
			if (rgba == nullptr)
				return false;
			// The surface: the glyph as a one-character text, its top at the ascent line, x 0 at the pen
			// (less a negative left bearing).
			i32 x0 = rgba->w, y0 = rgba->h, x1 = -1, y1 = -1;
			const u8* px = static_cast<const u8*>(rgba->pixels);
			for (i32 y = 0; y < rgba->h; y++)
				for (i32 x = 0; x < rgba->w; x++)
					if (px[y * rgba->pitch + x * 4 + 3] != 0)
					{
						x0 = std::min(x0, x); x1 = std::max(x1, x);
						y0 = std::min(y0, y); y1 = std::max(y1, y);
					}
			if (x1 >= 0)
			{
				g.w = x1 - x0 + 1;
				g.h = y1 - y0 + 1;
				g.left = x0 + std::min(minx, 0);
				g.top = ascent - y0;
				g.coverage.resize(static_cast<std::size_t>(g.w) * g.h);
				for (i32 y = 0; y < g.h; y++)
					for (i32 x = 0; x < g.w; x++)
						g.coverage[static_cast<std::size_t>(y) * g.w + x] = px[(y0 + y) * rgba->pitch + (x0 + x) * 4 + 3];
			}
			SDL_DestroySurface(rgba);
			return true;
		}
	#if DTOOLS_FREETYPE
		// A face through FreeType (its glyphs, hinted as SDL_ttf's light hinting: only up and down, so
		// that they can be moved right by fractions of a pixel) and HarfBuzz (its advances and kerning,
		// in 1/256 of a pixel).
		struct tFace
		{
			FT_Face ft { nullptr };
			hb_blob_t* blob { nullptr };
			hb_face_t* hface { nullptr };
			hb_font_t* hb { nullptr };
			hb_buffer_t* buffer { nullptr };

			bool open(FT_Library lib, const std::string& path, i64 face, f32 size)
			{
				if (FT_New_Face(lib, path.c_str(), static_cast<FT_Long>(face), &ft) != 0)
				{
					ft = nullptr;
					return false;
				}
				if (FT_Set_Char_Size(ft, 0, static_cast<FT_F26Dot6>(std::lround(size * 64)), 72, 72) != 0)
					return false;
				blob = hb_blob_create_from_file_or_fail(path.c_str());
				if (blob == nullptr)
					return false;
				hface = hb_face_create(blob, static_cast<unsigned>(face));
				hb = hb_font_create(hface);
				const int scale = static_cast<int>(std::lround(size * 256));
				hb_font_set_scale(hb, scale, scale);
				buffer = hb_buffer_create();
				return true;
			}
			void close(void)
			{
				if (buffer != nullptr) hb_buffer_destroy(buffer);
				if (hb != nullptr) hb_font_destroy(hb);
				if (hface != nullptr) hb_face_destroy(hface);
				if (blob != nullptr) hb_blob_destroy(blob);
				if (ft != nullptr) FT_Done_Face(ft);
				buffer = nullptr; hb = nullptr; hface = nullptr; blob = nullptr; ft = nullptr;
			}
			bool has(u32 c) const { return FT_Get_Char_Index(ft, c) != 0; }
			// How far the pen moves for c, in 1/256 of a pixel (0: not in the face).
			i32 advance256(u32 c) const
			{
				hb_codepoint_t g = 0;
				if (!hb_font_get_nominal_glyph(hb, c, &g))
					return 0;
				return static_cast<i32>(hb_font_get_glyph_h_advance(hb, g));
			}
			// How much closer (negative) or farther b comes after a, in 1/256 of a pixel: the pair shaped
			// alone (no ligatures, no contextual alternates), its first advance less a's own.
			i32 kern256(u32 a, u32 b) const
			{
				hb_codepoint_t ga = 0, gb = 0;
				if (!hb_font_get_nominal_glyph(hb, a, &ga) || !hb_font_get_nominal_glyph(hb, b, &gb))
					return 0;
				static const hb_feature_t features[] = {
					{ HB_TAG('l', 'i', 'g', 'a'), 0, 0, ~0u }, { HB_TAG('c', 'l', 'i', 'g'), 0, 0, ~0u },
					{ HB_TAG('c', 'a', 'l', 't'), 0, 0, ~0u }, { HB_TAG('d', 'l', 'i', 'g'), 0, 0, ~0u } };
				const hb_codepoint_t text[2] = { a, b };
				hb_buffer_reset(buffer);
				hb_buffer_add_codepoints(buffer, text, 2, 0, 2);
				hb_buffer_set_direction(buffer, HB_DIRECTION_LTR);
				hb_buffer_set_script(buffer, HB_SCRIPT_LATIN);
				hb_buffer_set_language(buffer, hb_language_from_string("en", -1));
				hb_shape(hb, buffer, features, 4);
				unsigned count = 0;
				const hb_glyph_info_t* info = hb_buffer_get_glyph_infos(buffer, &count);
				const hb_glyph_position_t* pos = hb_buffer_get_glyph_positions(buffer, &count);
				if (count != 2 || info[0].codepoint != ga || info[1].codepoint != gb)
					return 0;
				return static_cast<i32>(pos[0].x_advance) - static_cast<i32>(hb_font_get_glyph_h_advance(hb, ga));
			}
			// c's coverage, moved right by shift64 / 64 of a pixel, cropped to its ink.
			bool render(u32 c, i32 shift64, Glyph& g) const
			{
				if (FT_Load_Char(ft, c, FT_LOAD_TARGET_LIGHT | FT_LOAD_NO_BITMAP) != 0)
					return false;
				FT_GlyphSlot slot = ft->glyph;
				if (slot->format == FT_GLYPH_FORMAT_OUTLINE && shift64 != 0)
					FT_Outline_Translate(&slot->outline, shift64, 0);
				if (FT_Render_Glyph(slot, FT_RENDER_MODE_LIGHT) != 0)
					return false;
				const FT_Bitmap& b = slot->bitmap;
				if (b.pixel_mode != FT_PIXEL_MODE_GRAY)
					return true;
				i32 x0 = static_cast<i32>(b.width), y0 = static_cast<i32>(b.rows), x1 = -1, y1 = -1;
				for (i32 y = 0; y < static_cast<i32>(b.rows); y++)
					for (i32 x = 0; x < static_cast<i32>(b.width); x++)
						if (b.buffer[y * b.pitch + x] != 0)
						{
							x0 = std::min(x0, x); x1 = std::max(x1, x);
							y0 = std::min(y0, y); y1 = std::max(y1, y);
						}
				if (x1 < 0)
					return true;
				g.w = x1 - x0 + 1;
				g.h = y1 - y0 + 1;
				g.left = slot->bitmap_left + x0;
				g.top = slot->bitmap_top - y0;
				g.coverage.resize(static_cast<std::size_t>(g.w) * g.h);
				for (i32 y = 0; y < g.h; y++)
					for (i32 x = 0; x < g.w; x++)
						g.coverage[static_cast<std::size_t>(y) * g.w + x] = b.buffer[(y0 + y) * b.pitch + x0 + x];
				return true;
			}
		};
#endif
	}

	i32 Tools::tool_font(int argc, char** argv)
	{
		// font <font file> <pixel size> <out.dft> [--face <n>] [--cp437] [--fallback <font file>] [--phases <n>]
		std::vector<std::string> plain;
		i64 face = 0;
		bool cp437 = false;
		i32 phases = 4;
		std::string fallbackPath;
		for (int i = 2; i < argc; i++)
		{
			const std::string a = argv[i];
			if (a == "--face" && i + 1 < argc)
				face = std::atoi(argv[++i]);
			else if (a == "--cp437")
				cp437 = true;
			else if (a == "--fallback" && i + 1 < argc)
				fallbackPath = argv[++i];
			else if (a == "--phases" && i + 1 < argc)
				phases = std::atoi(argv[++i]);
			else
				plain.push_back(a);
		}
		if (plain.size() != 3 || phases < 1 || phases > 4)
		{
			std::cerr << "Usage: dtools font <font file> <pixel size> <out.dft> [--face <n>] [--cp437] [--fallback <font file>] [--phases <1 to 4>]\n";
			return ErrorInvalidArgs;
		}
		const f32 size = static_cast<f32>(std::atof(plain[1].c_str()));
		if (size < 4 || size > 128)
		{
			std::cerr << "dtools: font: the size is from 4 to 128 pixels\n";
			return ErrorInvalidArgs;
		}
		if (!TTF_Init())
		{
			std::cerr << "dtools: font: " << SDL_GetError() << "\n";
			return ErrorInvalidArgs;
		}
		// SDL_ttf: the line's metrics (and the glyphs, without FreeType and HarfBuzz: version 1).
		SDL_PropertiesID props = SDL_CreateProperties();
		SDL_SetStringProperty(props, TTF_PROP_FONT_CREATE_FILENAME_STRING, plain[0].c_str());
		SDL_SetFloatProperty(props, TTF_PROP_FONT_CREATE_SIZE_FLOAT, size);
		SDL_SetNumberProperty(props, TTF_PROP_FONT_CREATE_FACE_NUMBER, face);
		TTF_Font* font = TTF_OpenFontWithProperties(props);
		SDL_DestroyProperties(props);
		if (font == nullptr)
		{
			std::cerr << "dtools: font: " << plain[0] << ": " << SDL_GetError() << "\n";
			TTF_Quit();
			return ErrorInvalidArgs;
		}
		TTF_SetFontHinting(font, TTF_HINTING_LIGHT);
		TTF_Font* fallback = nullptr;
		if (!fallbackPath.empty())
		{
			fallback = TTF_OpenFont(fallbackPath.c_str(), size);
			if (fallback == nullptr)
			{
				std::cerr << "dtools: font: " << fallbackPath << ": " << SDL_GetError() << "\n";
				TTF_CloseFont(font);
				TTF_Quit();
				return ErrorInvalidArgs;
			}
			TTF_SetFontHinting(fallback, TTF_HINTING_LIGHT);
		}
		const u32 First = cp437 ? Cp437First : LatinFirst, Count = cp437 ? Cp437Count : LatinCount;
		const i32 ascent = TTF_GetFontAscent(font), descent = -TTF_GetFontDescent(font), line = TTF_GetFontLineSkip(font);
		int cellWidth = 0;
		TTF_GetGlyphMetrics(font, 'M', nullptr, nullptr, nullptr, nullptr, &cellWidth);
		// A terminal's grid places its characters in whole cells: no phases, no kerning.
		if (cp437)
			phases = 1;
		auto unicode = [&](u32 i) {
			u32 c = First + i;
			if (cp437 && c < 32)
				c = Cp437Low[c];
			else if (cp437 && c >= 127)
				c = c == 127 ? 0x2302 : Cp437[c - 128];
			return c;
		};
		auto quit = [&](const std::string& error) {
			if (!error.empty())
				std::cerr << "dtools: font: " << error << "\n";
			if (fallback != nullptr)
				TTF_CloseFont(fallback);
			TTF_CloseFont(font);
			TTF_Quit();
			return error.empty() ? ErrorNoError : ErrorInvalidArgs;
		};

#if DTOOLS_FREETYPE
		const u32 version = 2;
		FT_Library lib = nullptr;
		tFace main, second;
		if (FT_Init_FreeType(&lib) != 0)
			return quit("FreeType didn't start");
		auto done = [&](const std::string& error) {
			main.close();
			second.close();
			FT_Done_FreeType(lib);
			return quit(error);
		};
		if (!main.open(lib, plain[0], face, size))
			return done(plain[0] + ": FreeType or HarfBuzz can't read it");
		if (fallback != nullptr && !second.open(lib, fallbackPath, 0, size))
			return done(fallbackPath + ": FreeType or HarfBuzz can't read it");
		std::vector<Glyph> glyphs(static_cast<std::size_t>(Count) * phases);
		std::vector<bool> fromMain(Count, false);
		for (u32 i = 0; i < Count; i++)
		{
			const u32 c = unicode(i);
			Glyph* g = &glyphs[static_cast<std::size_t>(i) * phases];
			if (cp437 && drawCell(c, cellWidth, line, static_cast<i32>(size), ascent, g[0]))
			{
				g[0].advance = cellWidth;
				continue;
			}
			const bool useFallback = fallback != nullptr && !main.has(c) && second.has(c);
			const tFace& f = useFallback ? second : main;
			fromMain[i] = !useFallback && main.has(c);
			const i32 advance = f.advance256(c);
			for (i32 k = 0; k < phases; k++)
			{
				if (c != ' ' && c != 0xA0 && !f.render(c, k * 64 / phases, g[k]))
					return done("character " + std::to_string(First + i) + ": FreeType can't draw it");
				if (cp437)
				{
					// A cell wide (in its middle when from the fallback).
					if (useFallback)
						g[k].left += (cellWidth - (advance + 128) / 256) / 2;
					g[k].advance = cellWidth;
				}
				else
				{
					g[k].advance = advance >> 8;
					g[k].fraction = advance & 0xFF;
				}
			}
		}
		// The kerning: the pairs of the face's own characters that aren't 0.
		std::vector<u32> kernIndex, kernPairs;
		if (!cp437)
		{
			kernIndex.assign(Count, 0);
			for (u32 a = 0; a < Count; a++)
			{
				const std::size_t start = kernPairs.size();
				if (fromMain[a])
					for (u32 b = 0; b < Count; b++)
					{
						if (!fromMain[b])
							continue;
						const i32 k = std::clamp(main.kern256(unicode(a), unicode(b)), -32768, 32767);
						if (k != 0)
							kernPairs.push_back(((First + b) << 16) | static_cast<u16>(static_cast<int16_t>(k)));
					}
				kernIndex[a] = (static_cast<u32>(start) << 8) | static_cast<u32>(kernPairs.size() - start);
			}
			if (kernPairs.empty())
				kernIndex.clear();
		}
		main.close();
		second.close();
		FT_Done_FreeType(lib);
#else
		const u32 version = 1;
		phases = 1;
		std::vector<Glyph> glyphs(Count);
		std::vector<u32> kernIndex, kernPairs;
		for (u32 i = 0; i < Count; i++)
		{
			const u32 c = unicode(i);
			if (cp437 && drawCell(c, cellWidth, line, static_cast<i32>(size), ascent, glyphs[i]))
			{
				glyphs[i].advance = cellWidth;
				continue;
			}
			if (fallback != nullptr && !TTF_FontHasGlyph(font, c) && TTF_FontHasGlyph(fallback, c))
			{
				// (Its own ascent: where its surface's top is. The glyph's top is from the baseline.)
				if (!render(fallback, c, TTF_GetFontAscent(fallback), glyphs[i]))
					return quit("character " + std::to_string(First + i) + ": " + SDL_GetError());
				if (cp437)
				{
					// A cell wide, in its middle.
					glyphs[i].left += (cellWidth - glyphs[i].advance) / 2;
					glyphs[i].advance = cellWidth;
				}
				continue;
			}
			if (!render(font, c, ascent, glyphs[i]))
				return quit("character " + std::to_string(First + i) + ": " + SDL_GetError());
		}
#endif
		quit("");

		// The atlas: the glyphs in rows (the tallest first), 256 wide (wider when that would be taller
		// than 4096), a pixel apart.
		const u32 entries = static_cast<u32>(glyphs.size());
		std::vector<u32> order(entries);
		for (u32 i = 0; i < entries; i++)
			order[i] = i;
		std::stable_sort(order.begin(), order.end(), [&](u32 a, u32 b) { return glyphs[a].h > glyphs[b].h; });
		i32 width = 256, height = 1;
		for (; width <= 4096; width *= 2)
		{
			i32 x = 0, y = 0, row = 0;
			for (u32 i : order)
			{
				Glyph& g = glyphs[i];
				if (g.w == 0)
					continue;
				if (x + g.w > width)
				{
					x = 0;
					y += row + 1;
					row = 0;
				}
				g.x = x;
				g.y = y;
				x += g.w + 1;
				row = std::max(row, g.h);
			}
			height = std::max(1, y + row);
			if (height <= 4096)
				break;
		}
		if (width > 4096)
		{
			std::cerr << "dtools: font: too large for an atlas of 4096 x 4096\n";
			return ErrorInvalidArgs;
		}
		const u32 headerBytes = version == 2 ? HeaderBytes2 : HeaderBytes;
		const u32 tableOffset = headerBytes, kernOffset = kernPairs.empty() ? 0 : tableOffset + entries * EntryBytes;
		const u32 atlasOffset = tableOffset + entries * EntryBytes + static_cast<u32>((kernIndex.size() + kernPairs.size()) * 4);
		std::vector<u8> out(atlasOffset + static_cast<std::size_t>(width) * height, 0);
		const u32 header[16] = { FontMagic, version, static_cast<u32>(size), static_cast<u32>(line), static_cast<u32>(ascent), First, Count,
			static_cast<u32>(width), static_cast<u32>(height), tableOffset, atlasOffset, static_cast<u32>(descent),
			static_cast<u32>(phases), kernOffset, static_cast<u32>(kernPairs.size()), FlagLinear };
		for (u32 i = 0; i < headerBytes / 4; i++)
			put32(out, i * 4, header[i]);
		for (u32 i = 0; i < entries; i++)
		{
			const Glyph& g = glyphs[i];
			const std::size_t e = tableOffset + i * EntryBytes;
			put32(out, e, (static_cast<u32>(g.x) << 16) | static_cast<u32>(g.y));
			put32(out, e + 4, (static_cast<u32>(std::min(g.w, 255)) << 24) | (static_cast<u32>(std::min(g.h, 255)) << 16) | (static_cast<u32>(std::clamp(g.advance, 0, 255)) << 8) | static_cast<u32>(g.fraction & 0xFF));
			put32(out, e + 8, (static_cast<u32>(static_cast<u16>(g.left)) << 16) | static_cast<u16>(g.top));
			for (i32 r = 0; r < g.h; r++)
				std::memcpy(&out[atlasOffset + static_cast<std::size_t>(g.y + r) * width + g.x], &g.coverage[static_cast<std::size_t>(r) * g.w], static_cast<std::size_t>(g.w));
		}
		for (std::size_t i = 0; i < kernIndex.size(); i++)
			put32(out, kernOffset + i * 4, kernIndex[i]);
		for (std::size_t i = 0; i < kernPairs.size(); i++)
			put32(out, kernOffset + (kernIndex.size() + i) * 4, kernPairs[i]);
		while (out.size() % 4 != 0)
			out.push_back(0);
		std::ofstream file(plain[2], std::ios::binary);
		file.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
		if (!file)
		{
			std::cerr << "dtools: font: can't write " << plain[2] << "\n";
			return ErrorInvalidArgs;
		}
		std::cout << plain[2] << ": " << size << " px, line " << line << ", ascent " << ascent << ", atlas " << width << " x " << height
			<< ", " << phases << (phases == 1 ? " phase" : " phases") << ", " << kernPairs.size() << " kerning pairs, " << out.size() << " bytes\n";
		return ErrorNoError;
	}
}
