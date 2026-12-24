#include "Tools.hpp"
#include "SDLInclude.hpp"
#include "../hardware/gpu/ShaderAsm.hpp"

#include "Files.hpp"
#include <cctype>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>

// dtools shader-asm, shader-dis, image and image-info: the GPU's shaders as text, and pictures for the
// guest (also libimg's host calls).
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

	namespace
	{
		// ---- dtools image, image-info (and libimg's host calls: tools_main.cpp) ----
		// The pictures are read and written through files:: (the host's files, or with --host-call the
		// guest's), decoded and encoded in memory. A DIMG file is the guest's own pixels: "DIMG", the
		// width and the height (big endian words), then a word 0xAARRGGBB a pixel, big endian, row by row:
		// a gfx::Surface's memory as it is (libimg reads it straight into one).
		inline constexpr u32 DimgHeader = 12;

		std::string extension_of(const std::string& path)
		{
			const size_t dot = path.find_last_of('.');
			const size_t slash = path.find_last_of("/\\");
			if (dot == std::string::npos || (slash != std::string::npos && dot < slash))
				return "";
			std::string ext = path.substr(dot + 1);
			for (char& c : ext)
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			return ext;
		}
		u32 get_be32(const u8* p) { return (static_cast<u32>(p[0]) << 24) | (static_cast<u32>(p[1]) << 16) | (static_cast<u32>(p[2]) << 8) | p[3]; }
		void put_be32(std::string& out, u32 v) { for (int s = 24; s >= 0; s -= 8) out.push_back(static_cast<char>(v >> s)); }

		// The picture at path as an RGBA32 surface (nullptr: error says why).
		SDL_Surface* load_picture(const std::string& path, std::string& error)
		{
			std::string bytes;
			if (!files::read(path, bytes))
			{
				error = "can't read " + path;
				return nullptr;
			}
			const u8* data = reinterpret_cast<const u8*>(bytes.data());
			if (bytes.size() >= DimgHeader && std::memcmp(data, "DIMG", 4) == 0)
			{
				const u32 w = get_be32(data + 4), h = get_be32(data + 8);
				if (w == 0 || h == 0 || w > 16384 || h > 16384 || bytes.size() < DimgHeader + static_cast<u64>(w) * h * 4)
				{
					error = path + ": a DIMG file of the wrong size";
					return nullptr;
				}
				SDL_Surface* surface = SDL_CreateSurface(static_cast<int>(w), static_cast<int>(h), SDL_PIXELFORMAT_RGBA32);
				if (surface == nullptr)
				{
					error = SDL_GetError();
					return nullptr;
				}
				for (u32 y = 0; y < h; y++)
				{
					u8* row = static_cast<u8*>(surface->pixels) + static_cast<size_t>(y) * surface->pitch;
					for (u32 x = 0; x < w; x++)
					{
						const u8* px = data + DimgHeader + (static_cast<size_t>(y) * w + x) * 4;		// A R G B
						row[x * 4] = px[1];
						row[x * 4 + 1] = px[2];
						row[x * 4 + 2] = px[3];
						row[x * 4 + 3] = px[0];
					}
				}
				return surface;
			}
			SDL_IOStream* io = SDL_IOFromConstMem(bytes.data(), bytes.size());
			SDL_Surface* loaded = io != nullptr ? IMG_Load_IO(io, true) : nullptr;
			if (loaded == nullptr)
			{
				error = path + ": " + SDL_GetError();
				return nullptr;
			}
			SDL_Surface* rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
			SDL_DestroySurface(loaded);
			if (rgba == nullptr)
				error = path + ": " + SDL_GetError();
			return rgba;
		}

		// The surface's pixels, tightly packed RGBA.
		std::vector<u8> rgba_of(SDL_Surface* surface)
		{
			const u32 w = static_cast<u32>(surface->w), h = static_cast<u32>(surface->h);
			std::vector<u8> pixels(static_cast<size_t>(w) * h * 4);
			for (u32 y = 0; y < h; y++)
				std::memcpy(pixels.data() + static_cast<size_t>(y) * w * 4, static_cast<const u8*>(surface->pixels) + static_cast<size_t>(y) * surface->pitch, static_cast<size_t>(w) * 4);
			return pixels;
		}

		// The surface in the format that ext says (qoi, png, jpg / jpeg, bmp, dimg). false: error.
		bool encode_picture(SDL_Surface* surface, const std::string& ext, int quality, std::string& out, std::string& error)
		{
			const u32 w = static_cast<u32>(surface->w), h = static_cast<u32>(surface->h);
			out.clear();
			if (ext == "qoi")
			{
				const auto bytes = qoi_encode(rgba_of(surface).data(), w, h);
				out.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
				return true;
			}
			if (ext == "dimg")
			{
				const auto rgba = rgba_of(surface);
				out.reserve(DimgHeader + rgba.size());
				out.append("DIMG");
				put_be32(out, w);
				put_be32(out, h);
				for (size_t i = 0; i < rgba.size(); i += 4)
				{
					out.push_back(static_cast<char>(rgba[i + 3]));
					out.push_back(static_cast<char>(rgba[i]));
					out.push_back(static_cast<char>(rgba[i + 1]));
					out.push_back(static_cast<char>(rgba[i + 2]));
				}
				return true;
			}
			if (ext != "png" && ext != "jpg" && ext != "jpeg" && ext != "bmp")
			{
				error = "can't write ." + ext + " files (qoi, png, jpg, bmp or dimg)";
				return false;
			}
			SDL_IOStream* io = SDL_IOFromDynamicMem();
			if (io == nullptr)
			{
				error = SDL_GetError();
				return false;
			}
			bool ok = false;
			if (ext == "png")
				ok = IMG_SavePNG_IO(surface, io, false);
			else if (ext == "bmp")
				ok = SDL_SaveBMP_IO(surface, io, false);
			else
				ok = IMG_SaveJPG_IO(surface, io, false, quality);
			if (ok)
			{
				const Sint64 size = SDL_GetIOSize(io);
				const char* data = static_cast<const char*>(SDL_GetPointerProperty(SDL_GetIOProperties(io), SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, nullptr));
				if (size > 0 && data != nullptr)
					out.assign(data, static_cast<size_t>(size));
				else
					ok = false;
			}
			if (!ok)
				error = SDL_GetError();
			SDL_CloseIO(io);
			return ok;
		}

		// An error of image or image-info: on the console, or (a host call) to the guest's stderr.
		i32 image_fail(ostd::ConsoleOutputHandler& out, const std::string& what)
		{
			if (Tools::binaryOut != nullptr)
				std::cerr << "dtools: " << what << "\n";
			else
				out.fg(ostd::ConsoleColors::Red).p("  ").p(what).reset().nl();
			return Tools::ErrorInvalidArgs;
		}
		// What image writes: the file, or with "-" its stdout (a host call: the guest's).
		bool write_picture(const std::string& path, const std::string& bytes)
		{
			if (path == "-")
			{
				if (Tools::binaryOut != nullptr)
					Tools::binaryOut(bytes);
				else
					std::fwrite(bytes.data(), 1, bytes.size(), stdout);
				return true;
			}
			return files::write(path, bytes);
		}
	}

	i32 Tools::tool_image(int argc, char** argv)
	{
		std::vector<std::string> paths;
		int width = 0, height = 0, quality = 90;
		bool bad = false;
		for (int i = 2; i < argc; i++)
		{
			const std::string arg = argv[i];
			if (arg == "--size" && i + 1 < argc)
				bad |= std::sscanf(argv[++i], "%dx%d", &width, &height) != 2 || width < 1 || height < 1 || width > 16384 || height > 16384;
			else if (arg == "--quality" && i + 1 < argc)
				bad |= std::sscanf(argv[++i], "%d", &quality) != 1 || quality < 1 || quality > 100;
			else
				paths.push_back(arg);
		}
		if (bad || paths.size() != 2)
			return image_fail(out, "Usage: ./dtools image <picture> <out: .qoi .png .jpg .bmp .dimg, or - > [--size WxH] [--quality 1-100]");
		std::string error;
		SDL_Surface* picture = load_picture(paths[0], error);
		if (picture == nullptr)
			return image_fail(out, error);
		if (width > 0 && (width != picture->w || height != picture->h))
		{
			SDL_Surface* scaled = SDL_ScaleSurface(picture, width, height, SDL_SCALEMODE_LINEAR);
			SDL_DestroySurface(picture);
			if (scaled == nullptr)
				return image_fail(out, std::string("can't scale it: ") + SDL_GetError());
			picture = scaled;
		}
		std::string bytes;
		const bool encoded = encode_picture(picture, paths[1] == "-" ? "dimg" : extension_of(paths[1]), quality, bytes, error);
		SDL_DestroySurface(picture);
		if (!encoded)
			return image_fail(out, error);
		if (!write_picture(paths[1], bytes))
			return image_fail(out, "can't write " + paths[1]);
		return ErrorNoError;
	}

	i32 Tools::tool_image_info(int argc, char** argv)
	{
		if (argc != 3)
			return image_fail(out, "Usage: ./dtools image-info <picture>");
		std::string error;
		SDL_Surface* picture = load_picture(argv[2], error);
		if (picture == nullptr)
			return image_fail(out, error);
		const std::string text = std::to_string(picture->w) + " " + std::to_string(picture->h) + "\n";
		SDL_DestroySurface(picture);
		if (binaryOut != nullptr)
			binaryOut(text);
		else
			std::fputs(text.c_str(), stdout);
		return ErrorNoError;
	}
}
