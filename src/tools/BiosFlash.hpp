#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Flashing the machine's BIOS (the ROM: the machine file's "bios", a 16 MiB file of the host), in two
// steps. dtools bios-flash stages an image: it checks it, pads it to 16 MiB with 0xFF, and writes it
// next to the ROM as <rom>.new, with the flag <rom>.flash. The next time the machine starts or is
// reset, the runtime applies it (apply()): the ROM becomes <rom>.old, the image takes its place, the
// flag and the image are gone, and the CMOS register BiosFlash tells the BIOS (data::BiosFlashStates).
// A guest program stages one through a host call to dtools, if the machine file allows it
// (host_call.flash_bios): then dvm gives its services the ROM's path in EnvironmentVariable.
namespace dragon
{
	namespace bios
	{
		inline constexpr size_t RomSize = 16 * 1024 * 1024;
		inline constexpr uint8_t Padding = 0xFF;			// what dsc --fixed 16777216,0xFF pads with
		inline constexpr const char* EnvironmentVariable = "DRAGON_BIOS_FLASH";
		inline constexpr const char* NoScreen = "no-screen";	// the flag's text: without the BIOS's screen

		inline std::string stagedPath(const std::string& rom) { return rom + ".new"; }
		inline std::string flagPath(const std::string& rom) { return rom + ".flash"; }
		inline std::string oldPath(const std::string& rom) { return rom + ".old"; }

		// Whether image could be a BIOS: "" if so, else why not. A raw binary for address 0 (dsc --rom):
		// at most 16 MiB, its first instruction a jmp into itself; not a DRX, a library, a package...
		std::string check(const std::vector<uint8_t>& image);
		// The size without the padding at the end (the image as the BIOS package has it).
		size_t usedSize(const std::vector<uint8_t>& image);

		// Stages image for rom (padded here). false: error says why.
		bool stage(const std::string& rom, std::vector<uint8_t> image, bool screen, std::string& error);
		// Whether one is staged (and whether with the screen).
		bool isStaged(const std::string& rom, bool* screen = nullptr);
		// Takes a staged one away. false: there was none.
		bool cancel(const std::string& rom);

		enum class eApplied { Nothing, Flashed, FlashedNoScreen, Failed };
		// At the machine's start and reset, before the ROM is read: the staged image, if there is one.
		// Failed: error says why (the flag is gone then too: a flash is tried once).
		eApplied apply(const std::string& rom, std::string& error);
	}
}
