#include "BiosFlash.hpp"
#include <filesystem>
#include <fstream>
#include <system_error>

namespace dragon
{
	namespace bios
	{
		namespace
		{
			constexpr uint8_t Jmp = 0x7C;				// data::OpCodes::Jmp: a raw binary starts with a jmp to main

			uint32_t word_at(const std::vector<uint8_t>& data, size_t at)
			{
				return (uint32_t(data[at]) << 24) | (uint32_t(data[at + 1]) << 16) | (uint32_t(data[at + 2]) << 8) | uint32_t(data[at + 3]);
			}
			bool read_file(const std::string& path, std::vector<uint8_t>& out)
			{
				std::ifstream file(path, std::ios::binary);
				if (!file)
					return false;
				out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
				return !file.bad();
			}
			bool write_file(const std::string& path, const std::vector<uint8_t>& data)
			{
				std::ofstream file(path, std::ios::binary | std::ios::trunc);
				file.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
				return bool(file.flush());
			}
			bool exists(const std::string& path)
			{
				std::error_code ec;
				return std::filesystem::exists(path, ec);
			}
			void remove(const std::string& path)
			{
				std::error_code ec;
				std::filesystem::remove(path, ec);
			}
		}

		size_t usedSize(const std::vector<uint8_t>& image)
		{
			size_t size = image.size();
			while (size > 0 && image[size - 1] == Padding)
				size--;
			return size;
		}

		std::string check(const std::vector<uint8_t>& image)
		{
			if (image.empty())
				return "it's empty";
			if (image.size() > RomSize)
				return "it's bigger than the ROM (16 MiB)";
			if (image.size() >= 4)
			{
				switch (word_at(image, 0))
				{
					case 0x44525831: case 0x44525832: return "it's a program (a DRX), not a BIOS";
					case 0x44524C31: return "it's a shared library (a DRL), not a BIOS";
					case 0x444C4231: return "it's a library (a .dlib), not a BIOS";
					case 0x41524331: return "it's a package (a .arc), not a BIOS";
					case 0x44494D47: return "it's a picture (DIMG), not a BIOS";
					default: break;
				}
			}
			const size_t used = usedSize(image);
			if (used < 5 || image[0] != Jmp)
				return "it doesn't start as a BIOS does: with a jmp (dsc --rom)";
			const uint32_t target = word_at(image, 1);
			if (target < 5 || target >= used)
				return "its first jmp goes outside of it: it isn't made for address 0 (dsc --rom)";
			return "";
		}

		bool stage(const std::string& rom, std::vector<uint8_t> image, bool screen, std::string& error)
		{
			error = check(image);
			if (!error.empty())
				return false;
			if (!exists(rom))
			{
				error = rom + ": the machine's BIOS isn't there";
				return false;
			}
			image.resize(RomSize, Padding);
			const std::string staged = stagedPath(rom), flag = flagPath(rom);
			remove(flag);								// (a half-written image is never flashed)
			if (!write_file(staged, image))
			{
				remove(staged);
				error = staged + ": can't be written";
				return false;
			}
			std::ofstream file(flag, std::ios::trunc);
			file << (screen ? "" : NoScreen);
			if (!file.flush())
			{
				remove(staged);
				remove(flag);
				error = flag + ": can't be written";
				return false;
			}
			return true;
		}

		bool isStaged(const std::string& rom, bool* screen)
		{
			if (!exists(flagPath(rom)) || !exists(stagedPath(rom)))
				return false;
			if (screen != nullptr)
			{
				std::ifstream file(flagPath(rom));
				std::string text;
				std::getline(file, text);
				*screen = text != NoScreen;
			}
			return true;
		}

		bool cancel(const std::string& rom)
		{
			const bool staged = isStaged(rom);
			remove(flagPath(rom));
			remove(stagedPath(rom));
			return staged;
		}

		eApplied apply(const std::string& rom, std::string& error)
		{
			const std::string staged = stagedPath(rom), flag = flagPath(rom);
			if (!exists(flag))
				return eApplied::Nothing;
			bool screen = true;
			const bool there = isStaged(rom, &screen);
			remove(flag);								// (once, whatever happens)
			std::vector<uint8_t> image;
			if (!there || !read_file(staged, image))
			{
				error = staged + ": there's no image to flash";
				return eApplied::Failed;
			}
			error = image.size() != RomSize ? std::string("it isn't 16 MiB") : check(image);
			if (!error.empty())
			{
				remove(staged);
				error = staged + ": " + error;
				return eApplied::Failed;
			}
			std::error_code ec;
			std::filesystem::copy_file(rom, oldPath(rom), std::filesystem::copy_options::overwrite_existing, ec);
			if (ec)
			{
				error = oldPath(rom) + ": " + ec.message() + " (the BIOS stays as it was)";
				remove(staged);
				return eApplied::Failed;
			}
			std::filesystem::rename(staged, rom, ec);
			if (ec && !write_file(rom, image))			// (another file system: copied)
			{
				error = rom + ": " + ec.message();
				remove(staged);
				return eApplied::Failed;
			}
			remove(staged);
			return screen ? eApplied::Flashed : eApplied::FlashedNoScreen;
		}
	}
}
