#include "ClipboardDevice.hpp"
#include "../runtime/DragonRuntime.hpp"
#include "../tools/SDLInclude.hpp"
#include <algorithm>
#include <cstring>

namespace dragon
{
	namespace hw
	{
		namespace interface
		{
			// The characters 128 to 255 of the machine's font (code page 437), in Unicode.
			static constexpr u16 CP437[128] = {
				0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x00E0, 0x00E5, 0x00E7, 0x00EA, 0x00EB, 0x00E8, 0x00EF, 0x00EE, 0x00EC, 0x00C4, 0x00C5,
				0x00C9, 0x00E6, 0x00C6, 0x00F4, 0x00F6, 0x00F2, 0x00FB, 0x00F9, 0x00FF, 0x00D6, 0x00DC, 0x00A2, 0x00A3, 0x00A5, 0x20A7, 0x0192,
				0x00E1, 0x00ED, 0x00F3, 0x00FA, 0x00F1, 0x00D1, 0x00AA, 0x00BA, 0x00BF, 0x2310, 0x00AC, 0x00BD, 0x00BC, 0x00A1, 0x00AB, 0x00BB,
				0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C, 0x255B, 0x2510,
				0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F, 0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x2567,
				0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256B, 0x256A, 0x2518, 0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580,
				0x03B1, 0x00DF, 0x0393, 0x03C0, 0x03A3, 0x03C3, 0x00B5, 0x03C4, 0x03A6, 0x0398, 0x03A9, 0x03B4, 0x221E, 0x03C6, 0x03B5, 0x2229,
				0x2261, 0x00B1, 0x2265, 0x2264, 0x2320, 0x2321, 0x00F7, 0x2248, 0x00B0, 0x2219, 0x00B7, 0x221A, 0x207F, 0x00B2, 0x25A0, 0x00A0
			};

			// The length of the UTF-8 character at i (0: there is no valid one).
			static size_t utf8_length(const std::string& text, size_t i)
			{
				const u8 c = cast<u8>(text[i]);
				const size_t length = (c < 0x80 ? 1 : (c >= 0xC2 && c < 0xE0) ? 2 : (c >= 0xE0 && c < 0xF0) ? 3 : (c >= 0xF0 && c < 0xF5) ? 4 : 0);
				if (length == 0 || i + length > text.size())
					return 0;
				for (size_t k = 1; k < length; k++)
				{
					if ((cast<u8>(text[i + k]) & 0xC0) != 0x80)
						return 0;
				}
				const u8 next = (length > 1 ? cast<u8>(text[i + 1]) : 0);
				// (too long a form, a surrogate, past the last character)
				if ((c == 0xE0 && next < 0xA0) || (c == 0xED && next >= 0xA0) || (c == 0xF0 && next < 0x90) || (c == 0xF4 && next >= 0x90))
					return 0;
				return length;
			}

			ClipboardDevice::ClipboardDevice(MemoryMapper& memory) : m_memory(memory)
			{
				m_image.assign(data::MemoryMapAddresses::ClipboardDevice_End - data::MemoryMapAddresses::ClipboardDevice_Start + 1, 0x00);
			}

			void ClipboardDevice::reset(void)
			{
				m_text.clear();
				m_hostRefused = false;
				m_command = 0;
				m_address = 0;
				m_size = 0;
				m_offset = 0;
				m_result = 0;
			}

			// A text that isn't all UTF-8 is one of the machine's own characters, a byte each.
			std::string ClipboardDevice::toHost(const std::string& text)
			{
				bool valid = true;
				for (size_t i = 0; i < text.size() && valid;)
				{
					const size_t length = utf8_length(text, i);
					valid = (length != 0);
					i += length;
				}
				std::string out;
				out.reserve(text.size());
				for (const char ch : text)
				{
					const u8 c = cast<u8>(ch);
					if (c == 0)
						continue;		// (it would end the text)
					if (valid || c < 0x80)
					{
						out += ch;
						continue;
					}
					const u32 code = CP437[c - 0x80];
					if (code < 0x800)
						out += cast<char>(0xC0 | (code >> 6));
					else
					{
						out += cast<char>(0xE0 | (code >> 12));
						out += cast<char>(0x80 | ((code >> 6) & 0x3F));
					}
					out += cast<char>(0x80 | (code & 0x3F));
				}
				return out;
			}

			std::string ClipboardDevice::toGuest(const std::string& text)
			{
				std::string out;
				out.reserve(text.size());
				for (size_t i = 0; i < text.size(); i++)
				{
					if (text[i] == '\r')
					{
						if (i + 1 == text.size() || text[i + 1] != '\n')
							out += '\n';
					}
					else if (text[i] != 0)
						out += text[i];
				}
				return out;
			}

			i32 ClipboardDevice::run_command(u32 command)
			{
				switch (command)
				{
					case tCommands::Copy: return command_copy();
					case tCommands::Fetch: return command_fetch();
					case tCommands::Paste: return command_paste();
					default: return tErrors::InvalidArgument;
				}
			}

			i32 ClipboardDevice::command_copy(void)
			{
				if (m_size > MaxSize)
					return tErrors::TooLong;
				const u8* bytes = (m_size == 0 ? nullptr : m_memory.directSpan(m_address, m_size));
				if (m_size > 0 && bytes == nullptr)
					return tErrors::BadAddress;
				m_text.assign(m_size > 0 ? reinterpret_cast<const char*>(bytes) : "", m_size);
				if (m_shared)
					m_hostRefused = (SDL_SetClipboardText(toHost(m_text).c_str()) != 0);
				return cast<i32>(m_size);
			}

			i32 ClipboardDevice::command_fetch(void)
			{
				if (m_shared && !m_hostRefused)
				{
					char* text = SDL_GetClipboardText();		// ("": no text there, or an error)
					std::string hostText = toGuest(text != nullptr ? text : "");
					SDL_free(text);
					if (hostText.size() > MaxSize)
						return tErrors::TooLong;
					// What the guest itself copied comes back as it was, not through UTF-8.
					if (hostText != toGuest(toHost(m_text)))
						m_text = std::move(hostText);
				}
				return cast<i32>(m_text.size());
			}

			i32 ClipboardDevice::command_paste(void)
			{
				if (m_offset >= m_text.size() || m_size == 0)
					return 0;
				const u32 size = std::min(m_size, cast<u32>(m_text.size()) - m_offset);
				// RAM only (not a ROM or another device's registers).
				if ((m_address & data::AddressMask) < data::MemoryMapAddresses::Memory_Start || m_memory.directSpan(m_address, size) == nullptr)
					return tErrors::BadAddress;
				std::memcpy(m_memory.writableSpan(m_address, size), m_text.data() + m_offset, size);
				return cast<i32>(size);
			}

			u32 ClipboardDevice::read_register(u32 reg)
			{
				switch (reg)
				{
					case tRegisters::ID: return IDValue;
					case tRegisters::Status: return m_shared ? tStatus::Shared : 0;
					case tRegisters::Command: return m_command;
					case tRegisters::Address: return m_address;
					case tRegisters::Size: return m_size;
					case tRegisters::Offset: return m_offset;
					case tRegisters::Result: return cast<u32>(m_result);
					default: return 0;
				}
			}

			i8 ClipboardDevice::read8(u32 addr)
			{
				if (!check_address(addr, 1, "read byte from"))
					return 0;
				return cast<i8>(read_register(addr & ~3u) >> ((3 - (addr & 3)) * 8));
			}

			i32 ClipboardDevice::read32(u32 addr)
			{
				if ((addr & 3) != 0)
					return IMemoryDevice::read32(addr);
				if (!check_address(addr, 4, "read word from"))
					return 0;
				return cast<i32>(read_register(addr));
			}

			i8 ClipboardDevice::write8(u32 addr, i8 value)
			{
				// (words only: a byte of a register does nothing)
				check_write(addr, "write byte to");
				return value;
			}

			i32 ClipboardDevice::write32(u32 addr, i32 value)
			{
				if (!check_write(addr, "write word to") || !check_address(addr, 4, "write word to"))
					return 0;
				switch (addr)
				{
					case tRegisters::Offset: m_offset = cast<u32>(value); break;
					case tRegisters::Address: m_address = cast<u32>(value); break;
					case tRegisters::Size: m_size = cast<u32>(value); break;
					case tRegisters::Command:
						m_command = cast<u32>(value);
						m_result = run_command(m_command);
					break;
					default: break;		// (the others are read-only)
				}
				return value;
			}

			ostd::ByteStream* ClipboardDevice::getByteStream(void)
			{
				for (u32 reg = 0; reg + 4 <= m_image.size(); reg += 4)
					bytes::write32(m_image, reg, cast<i32>(read_register(reg)));
				return &m_image;
			}

			bool ClipboardDevice::check_address(u32 addr, u32 size, const char* what)
			{
				if (addr + size <= m_image.size())
					return true;
				data::ErrorHandler::pushError(data::ErrorCodes::Clipboard_InvalidAddress, String("Attempting to ").add(what).add(" an invalid ClipboardDevice address: ").add(String::getHexStr(addr, true, 4)));
				return false;
			}

			bool ClipboardDevice::check_write(u32 addr, const char* what)
			{
				if (DragonRuntime::cpu.isSupervisor())
					return true;
				data::ErrorHandler::pushError(data::ErrorCodes::AccessViolation_SupervisorRequired, String("Attempting to ").add(what).add(" ClipboardDevice in user mode. Address: ").add(String::getHexStr(addr, true, 4)));
				return false;
			}
		}
	}
}
