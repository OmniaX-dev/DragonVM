#pragma once

#include "IMemoryDevice.hpp"
#include "../tools/GlobalData.hpp"
#include <string>

namespace dragon
{
	namespace hw
	{
		class MemoryMapper;

		namespace interface
		{
			// The clipboard: a text that any program can leave, and any other take. Registers: big
			// endian words, writable in supervisor mode only; see other/info/dragon.html#vm-clipboard.
			//
			// The text is the machine's own, or the host's (setShared: the machine file's
			// clipboard.shared). Every command is done when the write to Command returns.
			class ClipboardDevice : public IMemoryDevice
			{
				public: struct tRegisters
				{
					inline static constexpr u32 ID = 0x00;			// read-only: IDValue
					inline static constexpr u32 Status = 0x04;		// read-only: tStatus
					inline static constexpr u32 Command = 0x08;		// writing it runs a tCommands
					inline static constexpr u32 Address = 0x0C;		// the command's parameters ...
					inline static constexpr u32 Size = 0x10;
					inline static constexpr u32 Offset = 0x14;
					inline static constexpr u32 Result = 0x18;		// read-only: ... and result (< 0: tErrors)
				};
				public: struct tStatus
				{
					inline static constexpr u32 Shared = 1 << 0;	// it's the host's clipboard
				};
				public: struct tCommands
				{
					inline static constexpr u32 Copy = 1;			// Address, Size: the new text -> its size
					inline static constexpr u32 Fetch = 2;			// takes the host's text, if shared -> the text's size
					inline static constexpr u32 Paste = 3;			// Address, Size, Offset -> the bytes of the text (from the last Fetch or Copy)
				};
				// libcore's codes (errors.ds).
				public: struct tErrors
				{
					inline static constexpr i32 InvalidArgument = -66;
					inline static constexpr i32 BadAddress = -67;
					inline static constexpr i32 TooLong = -70;
				};

				public:
					inline static constexpr u32 IDValue = 0x434C5030;		// "CLP0"
					inline static constexpr u32 MaxSize = 1024 * 1024;

				public:
					ClipboardDevice(MemoryMapper& memory);

					// Power-on state: the machine's own text is empty (the host's stays).
					void reset(void);
					// The host's clipboard from now on (SDL's: only used from the window's thread,
					// which is the one the machine runs in).
					inline void setShared(bool shared) { m_shared = shared; }
					inline bool isShared(void) const { return m_shared; }

					i8 read8(u32 addr) override;
					i32 read32(u32 addr) override;
					i8 write8(u32 addr, i8 value) override;
					i32 write32(u32 addr, i32 value) override;
					// A copy of the registers as they are now, for the debugger's views.
					ostd::ByteStream* getByteStream(void) override;

					// The text as the host wants it (valid UTF-8) and as the guest does ('\n' at the
					// end of the lines, no 0 in it).
					static std::string toHost(const std::string& text);
					static std::string toGuest(const std::string& text);

				private:
					u32 read_register(u32 reg);
					bool check_address(u32 addr, u32 size, const char* what);
					bool check_write(u32 addr, const char* what);
					i32 run_command(u32 command);
					i32 command_copy(void);
					i32 command_fetch(void);
					i32 command_paste(void);

				private:
					MemoryMapper& m_memory;
					std::string m_text;
					bool m_shared { false };
					bool m_hostRefused { false };		// the host didn't take the last Copy: m_text has it
					u32 m_command { 0 };
					u32 m_address { 0 };
					u32 m_size { 0 };
					u32 m_offset { 0 };
					i32 m_result { 0 };
					ostd::ByteStream m_image;
			};
		}
	}
}
