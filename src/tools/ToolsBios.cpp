#include "Tools.hpp"
#include "BiosFlash.hpp"
#include "Files.hpp"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>

// dtools bios-flash: stages a BIOS for a machine's ROM (src/tools/BiosFlash.hpp), which the machine
// flashes when it starts again. On the host the ROM is --rom; for a guest program (a host call, DragonOS's
// /bin/flash) it's the one dvm names in bios::EnvironmentVariable, if the machine file allows it, and the
// other files (the image, --backup) are the guest's.

namespace dragon
{
	namespace
	{
		bool s_quiet = false;			// --quiet: only the exit code says it
		void say(const std::string& text)
		{
			if (s_quiet)
				return;
			if (Tools::binaryOut != nullptr)
				Tools::binaryOut(text);
			else
				std::fputs(text.c_str(), stdout);
		}
		i32 fail(const std::string& what)
		{
			if (!s_quiet)
				std::cerr << "dtools: bios-flash: " << what << "\n";
			return Tools::ErrorInvalidArgs;
		}
	}

	i32 Tools::tool_bios_flash(int argc, char** argv)
	{
		const bool guest = binaryOut != nullptr;
		std::string image, rom, backup, action;
		bool screen = true;
		for (int i = 2; i < argc; i++)
		{
			const std::string a = argv[i];
			if (a == "--no-screen")
				screen = false;
			else if (a == "--quiet")
				s_quiet = true;
			else if (a == "--status" || a == "--cancel")
				action = a;
			else if ((a == "--rom" || a == "--backup") && i + 1 < argc)
				(a == "--rom" ? rom : backup) = argv[++i];
			else if (!a.empty() && a[0] != '-' && image.empty())
				image = a;
			else
				return fail("Usage: dtools bios-flash <image> [--no-screen] [--backup <file>] [--rom <machine's bios file>], or --status, --cancel");
		}
		if (guest)
		{
			// (Never a path from the guest: only the machine's own ROM, as dvm says.)
			if (!rom.empty())
				return fail("--rom isn't for a guest program: it's always this machine's BIOS");
			const char* named = std::getenv(bios::EnvironmentVariable);
			if (named == nullptr || *named == 0)
				return fail("this machine doesn't let its guest flash the BIOS (its machine file needs \"bios\" of its own, and \"host_call\": { \"flash_bios\": true })");
			rom = named;
		}
		else if (rom.empty())
			return fail("which machine's? --rom <its bios file> (\"bios\" in its machine file)");

		if (action == "--status")
		{
			// (0: one is staged, 1: none; ErrorInvalidArgs: the machine can't be flashed)
			bool withScreen = true;
			if (!bios::isStaged(rom, &withScreen))
			{
				say("No BIOS is waiting to be flashed.\n");
				return 1;
			}
			say(std::string("A BIOS is ready to flash: when the machine starts again") + (withScreen ? ".\n" : " (without the screen).\n"));
			return ErrorNoError;
		}
		if (action == "--cancel")
		{
			say(bios::cancel(rom) ? "The BIOS that was waiting won't be flashed.\n" : "No BIOS was waiting to be flashed.\n");
			return ErrorNoError;
		}
		if (image.empty())
			return fail("which image? dtools bios-flash <image>");

		std::vector<uint8_t> bytes;
		if (!files::read(image, bytes))
			return fail(image + ": can't be read");
		const std::string why = bios::check(bytes);
		if (!why.empty())
			return fail(image + ": " + why);
		if (!backup.empty())
		{
			// The ROM as it is now, without its padding (as the BIOS package has it).
			std::ifstream file(rom, std::ios::binary);
			std::vector<uint8_t> current((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
			if (!file.good() && !file.eof())
				return fail(rom + ": can't be read");
			current.resize(bios::usedSize(current));
			if (!files::write(backup, current))
				return fail(backup + ": can't be written");
		}
		std::string error;
		if (!bios::stage(rom, bytes, screen, error))
			return fail(error);
		say("The BIOS is ready to flash: it's flashed when the machine starts again (reboot).\n");
		return ErrorNoError;
	}
}
