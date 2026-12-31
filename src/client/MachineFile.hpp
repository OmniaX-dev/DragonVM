#pragma once

#include <ostd/string/String.hpp>
#include <ostd/data/Color.hpp>
#include "../runtime/ConfigLoader.hpp"

namespace dragon
{
	// Everything a machine file can say, with the values a setting has when it isn't written. Paths are
	// as in the file: relative ones start from its folder.
	struct tMachineSettings
	{
		struct tDisk
		{
			String file { "" };
			bool readOnly { false };
			inline bool operator==(const tDisk&) const = default;
		};

		String name { "" };
		String bios { "" };				// empty: the one that comes with DragonVM
		String cmos { "" };
		bool extmov { false };
		bool extalu { false };
		bool extfpu { false };
		String cpuModel { "dragon1" };	// "dragon1", "dragon2"
		i64 cores { 1 };				// (more than 1: dragon2)
		bool parallel { true };			// the cores in threads of their own (dvm)
		i64 clockRate { 500 };
		i64 debugClockRate { 0 };		// 0: the same
		bool fixedClock { true };
		i64 memoryKB { data::DefaultValues::DefaultRAMSizeKB };
		stdvec<tDisk> disks;
		i64 diskBlockSize { data::DefaultValues::DefaultDiskBlockSize };
		i64 columns { data::DefaultValues::DefaultScreenColumns };		// of the screen, in characters
		i64 rows { data::DefaultValues::DefaultScreenRows };
		i64 redrawRate { 10 };
		i64 palette { 0 };
		ostd::Color foreground { 0x00, 0x99, 0x00, 0xFF };
		ostd::Color background { 0x11, 0x11, 0x11, 0xFF };
		bool crt { false };
		bool bloom { false };
		bool gpuEnabled { true };		// display.gpu: the pixel mode
		i64 gpuWidth { 640 };			// its size when a program doesn't set one
		i64 gpuHeight { 480 };
		String cursor { "both" };		// display.cursor: "both", "guest" (the host's hidden over the screen), "host"
		bool gpuThread { true };		// its commands on a thread of their own (dvm)
		i64 gpuShaderThreads { 0 };		// the host threads for its shaders (0: as many as the host's cores)
		String serial { "none" };		// "none", "midi"
		String serialDevice { "" };
		String network { "off" };		// "off", "on", "folder"
		String networkFolder { "" };
		stdvec<String> networkAllow;	// empty: every public address
		String keyboard { "standard" };	// "standard", "macos" (Command is Control)
		bool clipboardShared { false };
		String sharedFolder { "" };		// empty: none
		bool sharedFolderWritable { false };
		stdvec<String> hostServices;	// host_call.services: programs next to dvm the machine may use (dsc)
		bool hostFlashBios { false };	// host_call.flash_bios: they may stage a new BIOS (needs bios)
	};

	// A machine file (.dvm) that is edited: reads the settings, writes them back. What the settings don't
	// cover (names this version doesn't know) stays as it is, and a setting that isn't in the file isn't
	// added while it has its default value. Comments are lost: the first save keeps the original next
	// to it (<file>.bak).
	class MachineFile
	{
		public:
			// A new one, not on the disk yet.
			static MachineFile create(const String& path);
			bool load(const String& path, String& outError);
			// Checks it as dvm does before anything is written: with an error nothing changes.
			bool save(String& outError);
			// What is wrong with the settings as they are now.
			stdvec<tConfigProblem> check(void) const;

			tMachineSettings settings;

			inline const String& getPath(void) const { return m_path; }
			String getFolder(void) const;
			// A path of the file, as the system can open it.
			String resolve(const String& path) const;
			// A path to put in the file: relative when it's in the machine's folder, so that this can be moved.
			String toStored(const String& path) const;
			bool hasComments(void) const;

		private:
			std::string build(void) const;

		private:
			String m_path { "" };
			std::string m_text { "{}" };
	};
}
