#pragma once

#include <ostd/data/Color.hpp>
#include <ostd/vendor/nlohmann/json_fwd.hpp>
#include <filesystem>
#include <map>
#include <set>
#include <vector>
#include "../tools/GlobalData.hpp"

namespace dragon
{
	// Something wrong in a machine file. An error: the machine can't start with it.
	struct tConfigProblem
	{
		bool error { false };
		String message;
	};

	struct tMachineConfig
	{
		std::map<i32, String> vdisk_paths;
		std::set<i32> vdisk_read_only;		// the disks that can't be written
		String name { "" };			// what its windows are called; empty: the file's name
		std::vector<String> cpu_extensions;	// "extmov", "extalu", "extfpu"
		String cpu_model { "dragon1" };		// "dragon1", or "dragon2": extsys, several cores, the core-local page
		u32 cpu_cores { 1 };				// how many (more than 1: dragon2 only)
		bool cpu_parallel { true };			// dvm runs cores 1, 2... in host threads of their own (DragonRuntime::startParallelCores)
		inline bool isDragon2(void) const { return cpu_model == "dragon2"; }
		i32 clock_rate_sec { 500 };
		i32 debug_clock_rate_sec { 0 };		// the clock in the debugger (ddb); 0: clock_rate_sec
		u32 ram_size_kb { data::DefaultValues::DefaultRAMSizeKB };
		u32 disk_block_size { data::DefaultValues::DefaultDiskBlockSize };	// bytes per cycle
		bool fixed_clock { true };
		// (Paths: as the program can open them. In the file they start from its own folder.)
		String bios_path;				// without one in the file: the BIOS that comes with the program
		bool bios_own { false };		// the file names it (only then can the guest flash it)
		String cmos_path;
		ostd::Color singleColor_background { 0x11, 0x11, 0x11, 0xFF };
		ostd::Color singleColor_foreground { 0x00, 0x99, 0x00, 0xFF };
		u8 text16_palette { 0 };
		u8 screen_redraw_rate_per_second { 10 };
		i32 screen_columns { data::DefaultValues::DefaultScreenColumns };	// in characters
		i32 screen_rows { data::DefaultValues::DefaultScreenRows };
		bool crt_effect { false };
		bool bloom_effect { false };
		u8 cursor_mode { 0 };			// display.cursor: both (0), guest (1), host (2) (data::MachineFlags::tCursorModes)
		bool gpu_enabled { true };		// display.gpu: the pixel mode and its GPU (hw::gpu::GPU::configure)
		i32 gpu_width { 640 };			// the pixel mode's size when the program doesn't set one
		i32 gpu_height { 480 };
		bool gpu_thread { true };		// dvm runs the GPU's commands on a thread of their own
		i32 gpu_shader_threads { 0 };	// the host threads that run its shaders (0: as many as the host's cores, at most 16)
		std::vector<tConfigProblem> problems;		// found while reading the file
		String serial { "" };		// what the serial port is bound to (hw::bindSerialBackend); empty: nothing
		String network { "" };			// what the network card is connected to (hw::bindNetworkBackend); empty: off
		String network_allow { "" };	// what it may reach (hw::NetworkPolicy); separated by commas; empty: every public address
		bool macos_keyboard { false };		// keyboard.mode "macos": the host's Command keys are the guest's Control keys
		bool clipboard_shared { false };	// the guest's clipboard is the host's
		String shared_folder { "" };	// a folder of the host that the guest can use; empty: none
		bool shared_folder_writable { false };
		stdvec<String> host_services;	// the host call device's: programs next to dvm the guest may use (dsc, ...)
		bool host_flash_bios { false };	// its services may stage a new BIOS (src/tools/BiosFlash.hpp)

		// The debugger's clock: cpu.clock.debug_rate when set, cpu.clock.rate otherwise. The
		// debugger runs far slower than the runtime, and its time is machine time (cycles / this
		// rate), so a rate it can reach keeps its milliseconds close to real ones.
		inline i32 debugClockRate(void) const { return debug_clock_rate_sec > 0 ? debug_clock_rate_sec : clock_rate_sec; }

		bool isValid(void) const;		// read, and no errors among the problems

		private:
			bool m_loaded { false };

			friend class MachineConfigLoader;
	};

	class MachineConfigLoader
	{
		public:
			static const tMachineConfig loadConfig(const String& configFilePath);
			// The same from a text; folder: where its paths start.
			static tMachineConfig loadText(const std::string& text, const std::filesystem::path& folder);

		private:
			static void read_machine(const nlohmann::json& document, const std::filesystem::path& folder, tMachineConfig& config);
	};
}
