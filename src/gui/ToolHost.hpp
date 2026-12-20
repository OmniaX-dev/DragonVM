#pragma once

#include <ostd/string/String.hpp>
#include <ostd/data/Types.hpp>
#include <span>

namespace dragon
{
	namespace hw { class VirtualHardDrive; }

	// What the disk and CMOS tools (DiskManagerWindow, CMOSManagerWindow, ...) need from the program
	// they're in. The debugger has a machine: its drives and its CMOS chip can be edited live. The
	// client only has files, so it keeps what is here.
	class ToolHost
	{
		public: struct tDrive
		{
			i32 id { -1 };
			hw::VirtualHardDrive* drive { nullptr };
			String path { "" };
		};

		public:
			inline virtual ~ToolHost(void) = default;

			// The machine's drives, by id.
			inline virtual stdvec<tDrive> getDrives(void) { return {}; }
			// After a tool wrote to a drive or to the chip: one edit in the history.
			inline virtual void commitEdit(void) {  }

			// Why a file can't be written now ("the machine is running"), or "".
			inline virtual String whyLocked(const String& path) { return ""; }

			// The CMOS file the CMOS tool starts with ("": none).
			inline virtual String getCMOSPath(void) { return ""; }
			inline virtual bool hasLiveCMOS(void) const { return false; }
			inline virtual void readLiveCMOS(std::span<u8> out) {  }
			inline virtual bool writeLiveCMOS(u32 offset, std::span<const u8> bytes, String& outError) { return false; }

			// An error a tool shows in its own status line too.
			inline virtual void reportError(const String& tool, const String& text) {  }
			// A longer result (what a file system check found).
			inline virtual void reportResult(const String& title, const stdvec<String>& lines) {  }
	};
}
