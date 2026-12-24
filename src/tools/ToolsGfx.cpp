#include "Tools.hpp"
#include "SDLInclude.hpp"
#include "../hardware/gpu/ShaderAsm.hpp"

#include <fstream>
#include <sstream>

// dtools shader-asm, shader-dis and image: the GPU's shaders as text, and pictures for the guest.
namespace dragon
{
	namespace
	{
		bool read_text(const String& path, std::string& out)
		{
			std::ifstream file(path.cpp_str(), std::ios::binary);
			if (!file)
				return false;
			std::ostringstream text;
			text << file.rdbuf();
			out = text.str();
			return true;
		}
		bool write_bytes(const String& path, const std::vector<u8>& bytes)
		{
			std::ofstream file(path.cpp_str(), std::ios::binary);
			if (!file)
				return false;
			file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
			return static_cast<bool>(file);
		}

		// QOI ("the Quite OK Image format", qoiformat.org): lossless, about as small as PNG, and a
		// few operations a pixel to decode (libgfx's gfx::load_image does it on the guest).
		std::vector<u8> qoi_encode(const u8* rgba, u32 width, u32 height)
		{
			std::vector<u8> out;
			auto put32 = [&](u32 v) { for (int s = 24; s >= 0; s -= 8) out.push_back(static_cast<u8>(v >> s)); };
			out.insert(out.end(), { 'q', 'o', 'i', 'f' });
			put32(width);
			put32(height);
			out.push_back(4);		// RGBA
			out.push_back(0);		// sRGB with linear alpha
			struct tPx { u8 r, g, b, a; bool operator==(const tPx& o) const { return r == o.r && g == o.g && b == o.b && a == o.a; } };
			tPx index[64] = {};
			tPx prev { 0, 0, 0, 255 };
			u32 run = 0;
			const u64 count = static_cast<u64>(width) * height;
			for (u64 i = 0; i < count; i++)
			{
				const tPx px { rgba[i * 4], rgba[i * 4 + 1], rgba[i * 4 + 2], rgba[i * 4 + 3] };
				if (px == prev)
				{
					run++;
					if (run == 62 || i == count - 1)
					{
						out.push_back(static_cast<u8>(0xC0 | (run - 1)));
						run = 0;
					}
					continue;
				}
				if (run > 0)
				{
					out.push_back(static_cast<u8>(0xC0 | (run - 1)));
					run = 0;
				}
				const u32 hash = (px.r * 3u + px.g * 5u + px.b * 7u + px.a * 11u) % 64;
				if (index[hash] == px)
					out.push_back(static_cast<u8>(hash));
				else
				{
					index[hash] = px;
					if (px.a == prev.a)
					{
						const i32 dr = static_cast<i8>(px.r - prev.r), dg = static_cast<i8>(px.g - prev.g), db = static_cast<i8>(px.b - prev.b);
						const i32 drg = dr - dg, dbg = db - dg;
						if (dr >= -2 && dr <= 1 && dg >= -2 && dg <= 1 && db >= -2 && db <= 1)
							out.push_back(static_cast<u8>(0x40 | ((dr + 2) << 4) | ((dg + 2) << 2) | (db + 2)));
						else if (dg >= -32 && dg <= 31 && drg >= -8 && drg <= 7 && dbg >= -8 && dbg <= 7)
						{
							out.push_back(static_cast<u8>(0x80 | (dg + 32)));
							out.push_back(static_cast<u8>(((drg + 8) << 4) | (dbg + 8)));
						}
						else
							out.insert(out.end(), { 0xFE, px.r, px.g, px.b });
					}
					else
						out.insert(out.end(), { 0xFF, px.r, px.g, px.b, px.a });
				}
				prev = px;
			}
			out.insert(out.end(), { 0, 0, 0, 0, 0, 0, 0, 1 });
			return out;
		}
	}

	i32 Tools::tool_shader_asm(int argc, char** argv)
	{
		if (argc != 4)
		{
			out.fg(ostd::ConsoleColors::Red).p("  Usage: ./dtools shader-asm <shader.dsa> <shader.dsh>").reset().nl();
			return ErrorInvalidArgs;
		}
		std::string source;
		if (!read_text(argv[2], source))
		{
			out.fg(ostd::ConsoleColors::Red).p("  Can't read ").p(argv[2]).reset().nl();
			return ErrorInvalidArgs;
		}
		const auto r = hw::gpu::shader::assemble(source);
		if (!r.ok)
		{
			out.fg(ostd::ConsoleColors::Red).p("  ").p(argv[2]).p(": ").p(r.error).reset().nl();
			return ErrorInvalidArgs;
		}
		std::vector<u8> bytes;
		for (u32 w : r.words)
			for (int s = 24; s >= 0; s -= 8)
				bytes.push_back(static_cast<u8>(w >> s));
		if (!write_bytes(argv[3], bytes))
		{
			out.fg(ostd::ConsoleColors::Red).p("  Can't write ").p(argv[3]).reset().nl();
			return ErrorInvalidArgs;
		}
		return ErrorNoError;
	}

	i32 Tools::tool_shader_dis(int argc, char** argv)
	{
		if (argc != 3)
		{
			out.fg(ostd::ConsoleColors::Red).p("  Usage: ./dtools shader-dis <shader.dsh>").reset().nl();
			return ErrorInvalidArgs;
		}
		std::string bytes;
		if (!read_text(argv[2], bytes) || bytes.size() % 4 != 0)
		{
			out.fg(ostd::ConsoleColors::Red).p("  Can't read ").p(argv[2]).p(" (or it isn't whole words)").reset().nl();
			return ErrorInvalidArgs;
		}
		std::vector<u32> words(bytes.size() / 4);
		for (size_t i = 0; i < words.size(); i++)
			words[i] = (static_cast<u32>(static_cast<u8>(bytes[i * 4])) << 24) | (static_cast<u32>(static_cast<u8>(bytes[i * 4 + 1])) << 16) | (static_cast<u32>(static_cast<u8>(bytes[i * 4 + 2])) << 8) | static_cast<u8>(bytes[i * 4 + 3]);
		const std::string text = hw::gpu::shader::disassemble(words);
		if (text.empty())
		{
			out.fg(ostd::ConsoleColors::Red).p("  ").p(argv[2]).p(" isn't a shader").reset().nl();
			return ErrorInvalidArgs;
		}
		std::fputs(text.c_str(), stdout);
		return ErrorNoError;
	}

	i32 Tools::tool_image(int argc, char** argv)
	{
		if (argc != 4)
		{
			out.fg(ostd::ConsoleColors::Red).p("  Usage: ./dtools image <picture: png, jpg, bmp, ...> <out.qoi>").reset().nl();
			return ErrorInvalidArgs;
		}
		SDL_Surface* loaded = IMG_Load(argv[2]);
		if (loaded == nullptr)
		{
			out.fg(ostd::ConsoleColors::Red).p("  Can't read ").p(argv[2]).p(": ").p(SDL_GetError()).reset().nl();
			return ErrorInvalidArgs;
		}
		SDL_Surface* rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
		SDL_DestroySurface(loaded);
		if (rgba == nullptr)
		{
			out.fg(ostd::ConsoleColors::Red).p("  Can't convert ").p(argv[2]).p(": ").p(SDL_GetError()).reset().nl();
			return ErrorInvalidArgs;
		}
		const u32 w = static_cast<u32>(rgba->w), h = static_cast<u32>(rgba->h);
		std::vector<u8> pixels(static_cast<size_t>(w) * h * 4);
		for (u32 y = 0; y < h; y++)
			std::memcpy(pixels.data() + static_cast<size_t>(y) * w * 4, static_cast<const u8*>(rgba->pixels) + static_cast<size_t>(y) * rgba->pitch, static_cast<size_t>(w) * 4);
		SDL_DestroySurface(rgba);
		if (!write_bytes(argv[3], qoi_encode(pixels.data(), w, h)))
		{
			out.fg(ostd::ConsoleColors::Red).p("  Can't write ").p(argv[3]).reset().nl();
			return ErrorInvalidArgs;
		}
		return ErrorNoError;
	}
}
