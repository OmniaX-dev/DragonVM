// drun: runs a machine without a window (tests, scripts).
//
//   drun <machine.dvm> [program] [options]
//
// Without a program the machine boots normally. With a program (a DRX, relocated to its load
// address, or a raw binary loaded at --at), the program is called with its arguments (push argc;
// push argv; push 2; call entry: argv[0] is the program's path, then the arguments after --, the
// strings and the argv array below the trampoline) from a small trampoline that halts when it
// returns; with --boot the BIOS runs first (until it jumps
// to the boot code it loaded at the RAM start), so its interrupts (int 0x20 / 0x30) work. Text printed in the single color text
// mode goes to stdout. The 16 colors text mode goes to the video memory (as with the window); --screen prints it at the end.

#include "DragonRuntime.hpp"
#include "../hardware/Text16Console.hpp"
#include "../tools/DRX.hpp"
#include "../tools/DynamicLinking.hpp"
#include "AppPaths.hpp"
#include <ogfx/render/PixelFont.hpp>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <iostream>
#include <string>
#include <vector>

using namespace dragon;

static bool readFile(const std::string& path, std::vector<uint8_t>& out)
{
	std::ifstream file(path, std::ios::binary);
	if (!file)
		return false;
	out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
	return true;
}

// The single color text mode of the video card, as text on stdout.
static std::string s_textBuffer;
static bool s_echo { true };		// off while the BIOS boots (only the program's output is shown)
static void processVideoSignal(void)
{
	auto& mem = DragonRuntime::memMap;
	const u32 vga = data::MemoryMapAddresses::VideoCardInterface_Start;
	const u8 signal = cast<u8>(mem.peek8(vga + hw::VirtualDisplay::tRegisters::Signal));
	if (signal == hw::VirtualDisplay::tSignalValues::Continue)
		return;
	const u8 mode = mem.peek8(vga + hw::VirtualDisplay::tRegisters::VideoMode);
	if (mode == hw::VirtualDisplay::tVideoModeValues::TextSingleColor && s_echo)
	{
		const char c = cast<char>(mem.peek8(vga + hw::VirtualDisplay::tRegisters::TextSingleCharacter));
		switch (signal)
		{
			case hw::VirtualDisplay::tSignalValues::TextSingleColor_DirectPrintChar: std::cout << c; break;
			case hw::VirtualDisplay::tSignalValues::TextSingleColor_StoreChar:
				if (c == '\n')
				{
					std::cout << s_textBuffer << "\n";
					s_textBuffer.clear();
				}
				else
					s_textBuffer += c;
			break;
			case hw::VirtualDisplay::tSignalValues::TextSingleColor_DirectPrintBuffAndFlush: std::cout << s_textBuffer; s_textBuffer.clear(); break;
			case hw::VirtualDisplay::tSignalValues::TextSingleColor_DirectPrintBuffNoFlush: std::cout << s_textBuffer; break;
			case hw::VirtualDisplay::tSignalValues::TextSingleColor_FlushBuffer: s_textBuffer.clear(); break;
			case hw::VirtualDisplay::tSignalValues::TextSingleColor_DirectPrintString:
			{
				u32 addr = mem.peek32(vga + hw::VirtualDisplay::tRegisters::TextSingleString);
				for (u8 ch = mem.peek8(addr); ch != 0; ch = mem.peek8(++addr))
					std::cout << (char)ch;
			}
			break;
			default: break;
		}
		std::cout.flush();
	}
	else if (mode == hw::VirtualDisplay::tVideoModeValues::Text16Colors)
	{
		// As VirtualDisplay does it (without drawing).
		using R = hw::VirtualDisplay::tRegisters;
		using S = hw::VirtualDisplay::tSignalValues;
		auto& graphics = DragonRuntime::vGraphicsInterface;
		switch (signal)
		{
			case S::Text16Color_WriteMemory:
				graphics.writeVRAM_16Colors((u8)mem.read32(vga + R::MemControllerX), (u8)mem.read32(vga + R::MemControllerY),
					mem.read8(vga + R::MemControllerChar), mem.read8(vga + R::MemControllerBGCol), mem.read8(vga + R::MemControllerFGCol));
			break;
			case S::Text16Color_PrintString:
			{
				u32 text = cast<u32>(mem.read32(vga + R::Text16String));
				const u32 cell = cast<u32>(mem.read32(vga + R::Text16StringCell));	// character, foreground, background, x, y
				u8 x = mem.read8(cell + 3);
				for (u8 c = mem.read8(text); c != 0; c = mem.read8(++text))
					graphics.writeVRAM_16Colors(x++, mem.read8(cell + 4), c, mem.read8(cell + 2), mem.read8(cell + 1));
			}
			break;
			case S::Text16Color_CopyFrame:
				graphics.writeVRAMFrame_16Colors(cast<u32>(mem.read32(vga + R::Text16FrameAddr)), cast<u32>(mem.read32(vga + R::Text16FrameSize)),
					cast<u32>(mem.read32(vga + R::Text16FrameYOffset)));
			break;
			case S::ClearSCreen:
				graphics.clearVRAM_16Colors(mem.read8(vga + R::MemControllerChar), mem.read8(vga + R::MemControllerBGCol), mem.read8(vga + R::MemControllerFGCol),
					cast<u32>(mem.read32(vga + R::Text16ClearSoftwareBufferAddr)));
			break;
			case S::Text16Color_ConsolePrintString:
				hw::text16console::print(mem, cast<u32>(mem.read32(vga + R::Text16ConsoleAddr)), cast<u32>(mem.read32(vga + R::Text16String)));
			break;
			case S::Text16Color_CopyFrameAndSwap:
				graphics.writeVRAMFrame_16Colors(cast<u32>(mem.read32(vga + R::Text16FrameAddr)), cast<u32>(mem.read32(vga + R::Text16FrameSize)),
					cast<u32>(mem.read32(vga + R::Text16FrameYOffset)));
				graphics.swapBuffers_16Colors();
			break;
			case S::Text16Color_SwapBuffers: graphics.swapBuffers_16Colors(); break;
			case S::Text16Color_SetCustomPalette: break;		// (no screen: colors don't matter)
			case S::Text16Color_SelectPalette: break;
			case S::Text16Color_SetPaletteColors: break;
			case S::Text16Color_Scroll: graphics.scroll_16Colors(); break;
			default: break;
		}
	}
	DragonRuntime::vGraphicsInterface.write8(hw::VirtualDisplay::tRegisters::Signal, hw::VirtualDisplay::tSignalValues::Continue);
}

// --screen: the 16 colors text mode's screen (what the window shows), as text: the rows without
// their trailing spaces, without the empty rows at the end.
static void printScreen(void)
{
	std::vector<std::string> rows;
	for (i32 y = 0; y < DragonRuntime::vGraphicsInterface.getRows(); y++)
	{
		std::string row;
		for (i32 x = 0; x < DragonRuntime::vGraphicsInterface.getColumns(); x++)
		{
			hw::interface::Graphics::tText16_Cell cell;
			const bool ok = DragonRuntime::vGraphicsInterface.readVRAM_16Colors(cast<u8>(x), cast<u8>(y), cell);
			const u8 c = ok ? cast<u8>(cell.character) : 0;
			row += (c >= 0x20 && c < 0x7F) ? (char)c : ' ';
		}
		row.erase(row.find_last_not_of(' ') + 1);
		rows.push_back(row);
	}
	while (!rows.empty() && rows.back().empty())
		rows.pop_back();
	for (const auto& r : rows)
		std::cout << r << "\n";
}

// Cycles between two VSync interrupts (as the debugger counts them: the config's
// cpu.clock.rate / display.redraw_rate); 0 = never.
static u64 s_vsyncCycles = 0;
static u64 s_nextVsync = 0;		// (cycles % s_vsyncCycles == 0, counted on)

// --keys / --keys-at: typed into the keyboard's buffer (each character a press, its text and a
// release; no interrupts) when the machine reaches s_keysAt cycles (0: before it starts).
static std::string s_keys;
static u64 s_keysAt = 0;
static bool s_keysPending = false;
static void typeKeys(void)
{
	for (char c : s_keys)
	{
		const u16 code = cast<u8>(c);
		DragonRuntime::vKeyboard.pushEvent(hw::VirtualKeyboard::tEventKinds::Pressed, code, 0);
		DragonRuntime::vKeyboard.pushEvent(hw::VirtualKeyboard::tEventKinds::Text, code, 0);
		DragonRuntime::vKeyboard.pushEvent(hw::VirtualKeyboard::tEventKinds::Released, code, 0);
	}
	s_keysPending = false;
}

// --mouse: what the mouse did before the program starts: "m<column>,<row>" (moved there),
// "d<button>", "u<button>" (down, up), "w<steps>" (the wheel), separated by semicolons.
static void useMouse(const std::string& events)
{
	std::istringstream in(events);
	for (std::string e; std::getline(in, e, ';');)
	{
		if (e.empty())
			continue;
		const size_t comma = e.find(',');
		const i32 first = std::atoi(e.c_str() + 1);
		if (e[0] == 'm' && comma != std::string::npos)
			DragonRuntime::vMouse.move(cast<u32>(first), cast<u32>(std::atoi(e.c_str() + comma + 1)));
		else if (e[0] == 'd' || e[0] == 'u')
			DragonRuntime::vMouse.button(cast<u32>(first), e[0] == 'd');
		else if (e[0] == 'w')
			DragonRuntime::vMouse.wheel(cast<f32>(first));
	}
}

static bool step(u64& cycles)
{
	if (!DragonRuntime::cycle() && DragonRuntime::isPoweredOff())
		return false;				// (the PowerOff system signal: the machine is off)
	// (The disk, when it has a transfer or was written; the video card, when a signal was written.)
	auto& disk = DragonRuntime::vDiskInterface;
	if (disk.isBusy() || disk.takeAttention())
		disk.cycleStep();
	DragonRuntime::vTimer.cycleStep();
	if (DragonRuntime::vGraphicsInterface.takeSignal())
		processVideoSignal();
	cycles++;
	if (s_keysPending && cycles >= s_keysAt)
		typeKeys();
	// As VirtualDisplay raises it: skipped while the previous VSync handler is still running.
	if (s_vsyncCycles != 0 && cycles == s_nextVsync)
	{
		s_nextVsync += s_vsyncCycles;
		// (The pixel mode's flip too, as the screen does.)
		if (DragonRuntime::memMap.peek8(data::MemoryMapAddresses::VideoCardInterface_Start + hw::VirtualDisplay::tRegisters::VideoMode) == hw::VirtualDisplay::tVideoModeValues::Pixels)
			DragonRuntime::vGraphicsInterface.gpu().vsync();
		DragonRuntime::raiseInterrupt(data::InterruptCodes::VSync, true);
	}
	if (data::ErrorHandler::hasError())
	{
		DragonRuntime::processErrors();
		return false;
	}
	return true;
}

static void usage(void)
{
	std::cout << "Usage: drun <machine.dvm> [program.drx | program.bin --at <address>] [options] [-- arguments]\n"
				 "  --at <address>         Load address (DRX: default 0x01020000; raw binaries: required)\n"
				 "  -L <dir>               Where the shared libraries (<name>.drl) of a DRX2 (dsc --dynamic) are; they\n"
				 "                         are loaded after the program and linked (see other/info/dragon.html#os-dynlink)\n"
				 "  --link-log             Prints what the linker does (each library's slot and addresses), to stderr\n"
				 "  --file <address>:<path>  Puts a file in memory before the program runs: its size (a word, big\n"
				 "                         endian) at address, its bytes after it (e.g. for a test that reads a file)\n"
				 "  --boot                 Runs the BIOS first (its interrupts then work)\n"
				 "  --max-cycles <n>       Stops after n cycles (default 50000000)\n"
				 "  --dump <address>[:n]   Prints n bytes (default 4) of memory at the end\n"
				 "  --net <folder>         The network card on: http(s)://<host>/<file> is <folder>/<host>/<file>\n"
				 "                         (default: off; a run never uses the real network)\n"
				 "  --cpu <model>[:<cores>]  Instead of the machine file's cpu.model and cpu.cores (e.g. dragon2:4)\n"
				 "  --share <folder>       The shared folder (default: none, whatever the machine file says)\n"
				 "  --share-read-only <folder>\n"
				 "  --quiet                Only the program's output\n"
				 "  --screen               Prints the 16 colors text mode's screen at the end (as text)\n"
				 "  --drx-events           Prints the DRX programs loaded / unloaded (debug_drx_load / unload: what\n"
				 "                         the debugger gets), to stderr\n"
				 "  --vsync <cycles>       Cycles between VSync interrupts (default: cpu.clock.rate /\n"
				 "                         display.redraw_rate from the .dvm; 0 = none)\n"
				 "  --user                 Runs the program in user mode (default: supervisor mode, like the BIOS,\n"
				 "                         a boot loader or a kernel: privileged instructions work); a hlt in\n"
				 "                         user mode (privileged) then ends the run, as a halt\n"
				 "  --keys <text>          Typed before the program starts, into the keyboard's buffer (each\n"
				 "                         character: a press, its text, a release; no interrupts)\n"
				 "  --keys-at <cycles>     Type --keys when the machine reaches this many cycles instead\n"
				 "  --mouse <events>       What the mouse did before the program starts: m<column>,<row> moved,\n"
				 "                         d<button> and u<button> down and up, w<steps> the wheel (\"m3,4;d1;u1\")\n"
				 "  --unix-time <seconds>  The Unix time at the start (the Timer's UnixTime; default: the host's\n"
				 "                         clock), then running on with the machine's time\n"
				 "  -- <arguments>         The program's arguments (main(argc, argv); argv[0] is its path)\n"
				 "Exit code: 0 if the machine halted without errors, 1 on errors, 2 when out of cycles.\n";
}

int main(int argc, char** argv)
{
	if (argc < 2 || std::string(argv[1]) == "--help")
	{
		usage();
		return argc < 2 ? 2 : 0;
	}
	std::string config = argv[1], mouseEvents, programPath, netFolder, sharedFolder, cpuModel;
	bool sharedWritable = false;
	i64 at = -1;
	bool boot = false, quiet = false, screen = false, drxEvents = false, userMode = false, linkLog = false;
	std::vector<std::string> libraryDirs;
	std::vector<std::pair<u32, std::string>> files;
	u64 maxCycles = 50000000;
	i64 vsyncCycles = -1;
	i64 unixTime = -1;
	std::vector<std::pair<u32, u32>> dumps;
	std::vector<std::string> programArgs;
	for (int i = 2; i < argc; i++)
	{
		std::string a = argv[i];
		if (a == "--")
		{
			for (i++; i < argc; i++)
				programArgs.push_back(argv[i]);
			break;
		}
		auto l_value = [&](void) -> std::string { if (i + 1 >= argc) { usage(); std::exit(2); } return argv[++i]; };
		if (a == "--at") at = (i64)std::strtoull(l_value().c_str(), nullptr, 0);
		else if (a == "--boot") boot = true;
		else if (a == "-L") libraryDirs.push_back(l_value());
		else if (a == "--link-log") linkLog = true;
		else if (a == "--file")
		{
			const std::string f = l_value();
			const size_t colon = f.find(':');
			if (colon == std::string::npos) { usage(); return 2; }
			files.push_back({ (u32)std::strtoul(f.substr(0, colon).c_str(), nullptr, 0), f.substr(colon + 1) });
		}
		else if (a == "--net") netFolder = l_value();
		else if (a == "--cpu") cpuModel = l_value();
		else if (a == "--share" || a == "--share-read-only")
		{
			sharedFolder = l_value();
			sharedWritable = (a == "--share");
		}
		else if (a == "--quiet") quiet = true;
		else if (a == "--screen") screen = true;
		else if (a == "--drx-events") drxEvents = true;
		else if (a == "--user") userMode = true;
		else if (a == "--unix-time") unixTime = (i64)std::strtoull(l_value().c_str(), nullptr, 0);
		else if (a == "--keys") { s_keys = l_value(); s_keysPending = true; }
		else if (a == "--mouse") mouseEvents = l_value();
		else if (a == "--keys-at") s_keysAt = std::strtoull(l_value().c_str(), nullptr, 0);
		else if (a == "--vsync") vsyncCycles = (i64)std::strtoull(l_value().c_str(), nullptr, 0);
		else if (a == "--max-cycles") maxCycles = std::strtoull(l_value().c_str(), nullptr, 0);
		else if (a == "--dump")
		{
			std::string d = l_value();
			size_t colon = d.find(':');
			u32 addr = (u32)std::strtoul(d.substr(0, colon).c_str(), nullptr, 0);
			u32 n = (colon == std::string::npos) ? 4 : (u32)std::strtoul(d.substr(colon + 1).c_str(), nullptr, 0);
			dumps.push_back({ addr, n });
		}
		else if (programPath.empty() && a[0] != '-') programPath = a;
		else { usage(); return 2; }
	}

	// The machine's loading messages would mix with the program's output.
	std::ostringstream discard;
	std::streambuf* coutBuffer = std::cout.rdbuf(discard.rdbuf());
	DragonRuntime::tRuntimeInitInfo info;
	info.configFilePath = config;
	info.bindSerial = false;	// (runs don't depend on the host's devices, nor on the network)
	info.shareClipboard = false;
	info.shareFolder = false;
	info.lockFiles = false;		// (tests run many at once)
	info.sharedFolder = sharedFolder;
	info.sharedFolderWritable = sharedWritable;
	info.network = (netFolder.empty() ? String("off") : String("folder:").add(netFolder));
	info.cpu = cpuModel;
	const i32 init = DragonRuntime::initMachine(info);
	std::cout.rdbuf(coutBuffer);
	if (init != DragonRuntime::RETURN_VAL_EXIT_SUCCESS)
	{
		std::cerr << "drun: cannot start the machine (" << config << ")\n";
		return 1;
	}
	{
		// The GPU's built-in font: the screen's, as in dvm.
		ogfx::PixelFont font;
		if (font.loadFromFile(AppPaths::resource("font.bmp"), 16, 16, 0))
			hw::VirtualDisplay::giveFontToGPU(font);
	}
	for (const auto& problem : DragonRuntime::machine_config.problems)		// (only warnings, here)
		std::cerr << "drun: " << config << ": " << problem.message << "\n";
	if (data::ErrorHandler::hasError())
	{
		DragonRuntime::processErrors();
		return 1;
	}
	auto& cpu = DragonRuntime::cpu;
	auto& mem = DragonRuntime::memMap;
	if (drxEvents)
	{
		cpu.setDrxListener([](bool loaded, u32 base, u32 size, u64 id) {
			if (loaded)
				std::fprintf(stderr, "[drun] DRX loaded at 0x%08X, %u bytes, id %s\n", base, size, drx::idString(id).c_str());
			else
				std::fprintf(stderr, "[drun] DRX unloaded at 0x%08X\n", base);
		});
	}
	u64 cycles = 0;
	{
		const auto& config = DragonRuntime::machine_config;
		// Machine time (cycles / clock rate): runs don't depend on the host's speed.
		DragonRuntime::vTimer.setTimeSource(hw::VirtualTimer::eTimeSource::MachineTime, config.clock_rate_sec);
		if (unixTime >= 0)
			DragonRuntime::vTimer.setUnixTime(cast<u32>(unixTime));
		useMouse(mouseEvents);
		if (s_keysPending && s_keysAt == 0)
			typeKeys();		// (before the program starts)
		s_vsyncCycles = (vsyncCycles >= 0 ? (u64)vsyncCycles
			: std::max<u64>(1, cast<u64>(config.clock_rate_sec) / std::max<u64>(1, config.screen_redraw_rate_per_second)));
		s_nextVsync = s_vsyncCycles;
	}

	if (!programPath.empty())
	{
		if (boot)
		{
			s_echo = false;
			while (cast<u32>(cpu.readRegister(data::Registers::IP)) != data::MemoryMapAddresses::Memory_Start && cycles < maxCycles && !cpu.isHalted())
			{
				if (!step(cycles))
					return 1;
			}
			// The BIOS has to reach the RAM start (where it jumps to the boot code): if it stopped
			// before (an error, e.g. no boot partition), the program can't run.
			if (cast<u32>(cpu.readRegister(data::Registers::IP)) != data::MemoryMapAddresses::Memory_Start)
			{
				std::cerr << "drun: the BIOS " << (cpu.isHalted() ? "halted" : "ran out of cycles") << " before jumping to the boot code (after " << cycles << " cycles)\n";
				return (cpu.isHalted() ? 1 : 2);
			}
		}
		for (const auto& f : files)
		{
			std::vector<uint8_t> bytes;
			if (!readFile(f.second, bytes))
			{
				std::cerr << "drun: cannot read " << f.second << "\n";
				return 1;
			}
			std::vector<uint8_t> sized(4);
			drx::writeU32(sized.data(), (u32)bytes.size());
			sized.insert(sized.end(), bytes.begin(), bytes.end());
			for (size_t i = 0; i < sized.size(); i++)
			{
				if (!mem.poke8(f.first + (u32)i, sized[i]))
				{
					std::cerr << "drun: " << f.second << " doesn't fit in memory at " << String::getHexStr(f.first, true, 4) << "\n";
					return 1;
				}
			}
		}
		std::vector<uint8_t> file;
		if (!readFile(programPath, file))
		{
			std::cerr << "drun: cannot read " << programPath << "\n";
			return 1;
		}
		std::vector<uint8_t> image;
		u32 entry = 0;
		if (dyn::isProgram(file))
		{
			// A DRX2: the program at its base, its shared libraries after it (dyn::Linker).
			dyn::Program program;
			std::string message;
			if (!dyn::read(file, program, message))
			{
				std::cerr << "drun: " << programPath << ": " << message << "\n";
				return 1;
			}
			const u32 base = (at < 0 ? 0x01020000u : (u32)at);
			dyn::Linker linker;
			linker.directories = libraryDirs;
			linker.write = [&](u32 address, const std::vector<uint8_t>& bytes) {
				for (size_t i = 0; i < bytes.size(); i++)
				{
					if (!mem.poke8(address + (u32)i, bytes[i]))
						return false;
				}
				return true;
			};
			linker.notify = [&](u32 libBase, u32 size, u64 id) {
				if (drxEvents)
					std::fprintf(stderr, "[drun] DRL loaded at 0x%08X, %u bytes, id %s\n", libBase, size, drx::idString(id).c_str());
			};
			if (linkLog)
				linker.log = [](const std::string& s) { std::fprintf(stderr, "[drun] link: %s\n", s.c_str()); };
			if (!linker.link(program, base, base + (u32)program.image.size(), image, message))
			{
				std::cerr << "drun: " << programPath << ": " << message << "\n";
				return 1;
			}
			if (linkLog)
				std::fprintf(stderr, "[drun] link: program at 0x%08X, LibTable word at 0x%08X, %zu libraries, end 0x%08X\n", base,
					linker.libTableWord(), linker.libraries().size(), linker.end());
			entry = base + program.entry;
			at = base;
		}
		else if (drx::isDRX(file))
		{
			drx::Program program;
			std::string message;
			if (!drx::read(file, program, message))
			{
				std::cerr << "drun: " << programPath << ": " << message << "\n";
				return 1;
			}
			const u32 base = (at < 0 ? 0x01020000u : (u32)at);
			image = drx::relocate(program, base);
			entry = base + program.entry;
			at = base;
		}
		else
		{
			if (at < 0)
			{
				std::cerr << "drun: raw binaries need --at <address>\n";
				return 1;
			}
			image = file;
			entry = (u32)at;
		}
		for (size_t i = 0; i < image.size(); i++)
		{
			if (!mem.poke8((u32)at + (u32)i, image[i]))
			{
				std::cerr << "drun: the program doesn't fit in memory at " << String::getHexStr((u32)at + (u32)i, true, 4) << "\n";
				return 1;
			}
		}
		// The trampoline, below the stack: push argc; push argv; push 2; call entry; hlt. Below it,
		// the arguments: the argv array (argc pointers, then null), then the strings.
		const u32 stackSize = cast<u32>(DragonRuntime::vCMOS.read32(data::CMOSRegisters::StackSize));
		const u32 tramp = (cpu.getStackTop() - stackSize - 0x100) & ~0xFu;
		programArgs.insert(programArgs.begin(), programPath);
		u32 argsSize = (u32)(programArgs.size() + 1) * 4;
		for (const auto& a : programArgs)
			argsSize += (u32)a.size() + 1;
		const u32 argvAddr = (tramp - argsSize - 0x10) & ~0xFu;
		u32 str = argvAddr + (u32)(programArgs.size() + 1) * 4;
		auto l_poke32 = [&](u32 addr, u32 value) {
			for (u32 b = 0; b < 4; b++)
				mem.poke8(addr + b, (u8)(value >> (24 - 8 * b)));
		};
		for (size_t i = 0; i < programArgs.size(); i++)
		{
			l_poke32(argvAddr + (u32)i * 4, str);
			for (char c : programArgs[i])
				mem.poke8(str++, (u8)c);
			mem.poke8(str++, 0);
		}
		l_poke32(argvAddr + (u32)programArgs.size() * 4, 0);
		const u32 argCount = (u32)programArgs.size();
		const u8 code[] = { data::OpCodes::PushImm, (u8)(argCount >> 24), (u8)(argCount >> 16), (u8)(argCount >> 8), (u8)argCount,
							data::OpCodes::PushImm, (u8)(argvAddr >> 24), (u8)(argvAddr >> 16), (u8)(argvAddr >> 8), (u8)argvAddr,
							data::OpCodes::PushImm, 0, 0, 0, 2,
							data::OpCodes::CallImm, (u8)(entry >> 24), (u8)(entry >> 16), (u8)(entry >> 8), (u8)entry, data::OpCodes::Halt };
		for (size_t i = 0; i < sizeof(code); i++)
			mem.poke8(tramp + (u32)i, code[i]);
		cpu.writeRegister32(data::Registers::IP, cast<i32>(tramp));
		if (userMode)
		{
			cpu.setSupervisor(false);
		}
		s_echo = true;
		s_textBuffer.clear();
	}

	bool exited = false;
	while (!cpu.isHalted() && cycles < maxCycles)
	{
		// --user: hlt is privileged in user mode; the program's (or the trampoline's) ends the run.
		if (userMode && !cpu.isSupervisor() && mem.peek8(cast<u32>(cpu.readRegister(data::Registers::IP))) == data::OpCodes::Halt)
		{
			exited = true;
			break;
		}
		if (!step(cycles))
		{
			if (DragonRuntime::isPoweredOff())
				break;				// (switched off: a finished run)
			return 1;
		}
	}
	const bool finished = cpu.isHalted() || exited || DragonRuntime::isPoweredOff();
	std::cout.flush();
	if (!s_textBuffer.empty())
		std::cout << s_textBuffer;
	if (screen)
		printScreen();
	const i32 rv = cpu.readRegister(data::Registers::RV);
	if (!quiet)
	{
		std::fprintf(stderr, "\n[drun] %s after %llu cycles, RV = 0x%08X (%d)\n", finished ? "halted" : "out of cycles", (unsigned long long)cycles, (u32)rv, rv);
		for (const auto& d : dumps)
		{
			std::fprintf(stderr, "[drun] %08X:", d.first);
			for (u32 i = 0; i < d.second; i++)
				std::fprintf(stderr, " %02X", mem.peek8(d.first + i));
			std::fprintf(stderr, "\n");
		}
	}
	else
	{
		for (const auto& d : dumps)
		{
			std::printf("%08X:", d.first);
			for (u32 i = 0; i < d.second; i++)
				std::printf(" %02X", mem.peek8(d.first + i));
			std::printf("\n");
		}
	}
	return finished ? 0 : 2;
}
