#include "Tools.hpp"
#include "SDLInclude.hpp"
#include <SDL3_ttf/SDL_ttf.h>

#include <algorithm>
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
// The characters are Latin-1 (32 to 255), as the guest's text is.
namespace dragon
{
	namespace
	{
		constexpr u32 FontMagic = 0x44464E54;
		constexpr u32 HeaderBytes = 48;
		constexpr u32 EntryBytes = 12;
		constexpr u32 First = 32, Count = 224;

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
			i32 advance { 0 };
			i32 x { 0 }, y { 0 };			// in the atlas
		};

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
	}

	i32 Tools::tool_font(int argc, char** argv)
	{
		// font <font file> <pixel size> <out.dft> [--face <n>]
		std::vector<std::string> plain;
		i64 face = 0;
		for (int i = 2; i < argc; i++)
		{
			const std::string a = argv[i];
			if (a == "--face" && i + 1 < argc)
				face = std::atoi(argv[++i]);
			else
				plain.push_back(a);
		}
		if (plain.size() != 3)
		{
			std::cerr << "Usage: dtools font <font file> <pixel size> <out.dft> [--face <n>]\n";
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
		const i32 ascent = TTF_GetFontAscent(font), descent = -TTF_GetFontDescent(font), line = TTF_GetFontLineSkip(font);
		std::vector<Glyph> glyphs(Count);
		for (u32 i = 0; i < Count; i++)
			if (!render(font, First + i, ascent, glyphs[i]))
			{
				std::cerr << "dtools: font: character " << (First + i) << ": " << SDL_GetError() << "\n";
				TTF_CloseFont(font);
				TTF_Quit();
				return ErrorInvalidArgs;
			}
		TTF_CloseFont(font);
		TTF_Quit();

		// The atlas: the glyphs in rows (the tallest first), 256 wide, a pixel apart.
		std::vector<u32> order(Count);
		for (u32 i = 0; i < Count; i++)
			order[i] = i;
		std::stable_sort(order.begin(), order.end(), [&](u32 a, u32 b) { return glyphs[a].h > glyphs[b].h; });
		const i32 width = 256;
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
		const i32 height = std::max(1, y + row);
		const u32 tableOffset = HeaderBytes, atlasOffset = HeaderBytes + Count * EntryBytes;
		std::vector<u8> out(atlasOffset + static_cast<std::size_t>(width) * height, 0);
		const u32 header[12] = { FontMagic, 1, static_cast<u32>(size), static_cast<u32>(line), static_cast<u32>(ascent), First, Count,
			static_cast<u32>(width), static_cast<u32>(height), tableOffset, atlasOffset, static_cast<u32>(descent) };
		for (u32 i = 0; i < 12; i++)
			put32(out, i * 4, header[i]);
		for (u32 i = 0; i < Count; i++)
		{
			const Glyph& g = glyphs[i];
			const std::size_t e = tableOffset + i * EntryBytes;
			put32(out, e, (static_cast<u32>(g.x) << 16) | static_cast<u32>(g.y));
			put32(out, e + 4, (static_cast<u32>(std::min(g.w, 255)) << 24) | (static_cast<u32>(std::min(g.h, 255)) << 16) | (static_cast<u32>(std::clamp(g.advance, 0, 255)) << 8));
			put32(out, e + 8, (static_cast<u32>(static_cast<u16>(g.left)) << 16) | static_cast<u16>(g.top));
			for (i32 r = 0; r < g.h; r++)
				std::memcpy(&out[atlasOffset + static_cast<std::size_t>(g.y + r) * width + g.x], &g.coverage[static_cast<std::size_t>(r) * g.w], static_cast<std::size_t>(g.w));
		}
		while (out.size() % 4 != 0)
			out.push_back(0);
		std::ofstream file(plain[2], std::ios::binary);
		file.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
		if (!file)
		{
			std::cerr << "dtools: font: can't write " << plain[2] << "\n";
			return ErrorInvalidArgs;
		}
		std::cout << plain[2] << ": " << size << " px, line " << line << ", ascent " << ascent << ", atlas " << width << " x " << height << ", " << out.size() << " bytes\n";
		return ErrorNoError;
	}
}
