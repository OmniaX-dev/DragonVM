#pragma once

#include "IMemoryDevice.hpp"
#include "../tools/GlobalData.hpp"
#include <array>
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct SDL_Process;

namespace dragon
{
	namespace hw
	{
		class MemoryMapper;

		namespace interface
		{
			// One host call: a program of the host (a service) that dvm started for the guest, and the
			// messages that go between them (src/tools/HostCall.hpp). A thread of its own passes them to
			// and from the program's stdin and stdout, so the machine never waits for it.
			class HostCallSession
			{
				public:
					inline static constexpr size_t MaxQueued = 512 * 1024;		// bytes, each way

				public:
					HostCallSession(void) = default;
					HostCallSession(const HostCallSession&) = delete;
					HostCallSession& operator=(const HostCallSession&) = delete;
					~HostCallSession(void);

					// program: its path; arguments: after it; biosFlash: the ROM it may stage a BIOS for ("":
					// none), in its environment. false: it didn't start (error says why).
					bool start(const std::string& program, const std::vector<std::string>& arguments, const std::string& biosFlash, std::string& error);
					// The program is ended (if it still runs), and nothing more comes.
					void stop(void);

					// ---- The machine's side ----
					// A message for the program. false: there is no room now (later there will be).
					bool send(const std::string& message);
					bool canSend(void);
					// The next message's size: 0 if there is none yet, -1 at the end (Exit was taken).
					i32 nextSize(void);
					// The next message (nextSize() > 0).
					std::string take(void);

				private:
					void run(void);
					void arrived(std::string message);		// (with m_mutex)

				private:
					SDL_Process* m_process { nullptr };
					std::thread m_thread;
					std::atomic<bool> m_stop { false };
					std::mutex m_mutex;						// guards the queues and m_ended
					std::deque<std::string> m_toGuest;		// whole messages
					size_t m_toGuestBytes { 0 };
					std::deque<std::string> m_toProgram;	// frames (the size first)
					size_t m_toProgramBytes { 0 };
					bool m_ended { false };					// Exit is in m_toGuest (or was taken)
			};

			// The host call device: a program of the guest has a program of the host do some work for
			// it (dsc: DragonOS's /bin/dsc is the host's dsc). The machine file lists the services
			// ("host_call": { "services": ["dsc"] }), each a program next to dvm. Up to 4 at once, each
			// on a channel. Registers: big endian words, writable in supervisor mode only; see
			// other/info/dragon.html#vm-hostcall.
			//
			// Every command is done when the write to Command returns: nothing writes into the guest's
			// memory later.
			class HostCall : public IMemoryDevice
			{
				public: struct tRegisters
				{
					inline static constexpr u32 ID = 0x00;			// read-only: IDValue
					inline static constexpr u32 Status = 0x04;		// read-only: bit 0: the machine file has services
					inline static constexpr u32 Command = 0x08;		// writing it runs a tCommands
					inline static constexpr u32 Channel = 0x0C;		// the command's parameters ...
					inline static constexpr u32 Address = 0x10;
					inline static constexpr u32 Size = 0x14;
					inline static constexpr u32 Result = 0x18;		// read-only: ... and result (< 0: tErrors)
					inline static constexpr u32 Ready = 0x1C;		// read-only: bit n: channel n has a message (or its end)
					inline static constexpr u32 Writable = 0x20;	// read-only: bit n: channel n takes a message
					inline static constexpr u32 ChannelCount = 0x24;	// read-only: Channels
					inline static constexpr u32 MaxMessage = 0x28;	// read-only: hostcall::MaxMessage
				};
				public: struct tCommands
				{
					inline static constexpr u32 Open = 1;		// Address: a tOpenLayout -> the channel
					inline static constexpr u32 Send = 2;		// Channel, Address, Size: a message -> 0, WouldBlock
					inline static constexpr u32 Receive = 3;	// Channel, Address, Size -> the message's size, 0 at the end, WouldBlock, TooLong (Size is too small: nothing is taken)
					inline static constexpr u32 Close = 4;		// Channel -> 0 (a program that still runs is ended)
				};
				// Open's struct in the guest's memory (libcore's std::host::Request): words.
				public: struct tOpenLayout
				{
					inline static constexpr u32 Service = 0x00;		// an address, and the size at +4; the same for the other two
					inline static constexpr u32 Arguments = 0x08;	// each ends with a 0
					inline static constexpr u32 Cwd = 0x10;
					inline static constexpr u32 Size = 0x18;
				};
				// libcore's codes (errors.ds).
				public: struct tErrors
				{
					inline static constexpr i32 InvalidArgument = -66;
					inline static constexpr i32 BadAddress = -67;
					inline static constexpr i32 BadHandle = -68;
					inline static constexpr i32 TooMany = -69;
					inline static constexpr i32 TooLong = -70;
					inline static constexpr i32 WouldBlock = -71;

					inline static constexpr i32 Disabled = -225;		// no services in the machine file
					inline static constexpr i32 NoService = -226;		// not one of them, or its program isn't there
					inline static constexpr i32 StartFailed = -227;		// its program couldn't be started
				};

				public:
					inline static constexpr u32 IDValue = 0x48434C30;		// "HCL0"
					inline static constexpr u32 Channels = 4;
					inline static constexpr u32 MaxName = 32;
					inline static constexpr u32 MaxArguments = 16384;
					inline static constexpr u32 MaxCwd = 256;

				public:
					HostCall(MemoryMapper& memory);
					~HostCall(void);

					// The services the guest may use (empty: none, the device is off). Ends every call.
					void setServices(const std::vector<std::string>& services);
					inline const std::vector<std::string>& getServices(void) const { return m_services; }
					// The machine's ROM, if its services may stage a new BIOS for it (host_call.flash_bios):
					// they get its path in bios::EnvironmentVariable. "": they may not.
					inline void setBiosFlash(const std::string& rom) { m_biosFlash = rom; }
					// Power-on state: every call ended. The services stay.
					void reset(void);

					i8 read8(u32 addr) override;
					i32 read32(u32 addr) override;
					i8 write8(u32 addr, i8 value) override;
					i32 write32(u32 addr, i32 value) override;
					// A copy of the registers as they are now, for the debugger's views.
					ostd::ByteStream* getByteStream(void) override;

					// A service's program: next to dvm ("" if the name can't be one).
					static std::string programOf(const std::string& service);

				private:
					u32 read_register(u32 reg);
					bool check_address(u32 addr, u32 size, const char* what);
					bool check_write(u32 addr, const char* what);
					i32 run_command(u32 command);
					i32 command_open(void);
					i32 command_send(HostCallSession& session);
					i32 command_receive(HostCallSession& session);
					i32 read_text(const u8* layout, u32 offset, u32 maxSize, std::string& out);
					const u8* ram_span(u32 address, u32 size);
					bool is_ram(u32 size);			// m_address..+size

				private:
					MemoryMapper& m_memory;
					std::vector<std::string> m_services;
					std::string m_biosFlash;
					std::array<std::unique_ptr<HostCallSession>, Channels> m_sessions;
					u32 m_channel { 0 };
					u32 m_address { 0 };
					u32 m_size { 0 };
					u32 m_command { 0 };
					i32 m_result { 0 };
					ostd::ByteStream m_image;
			};
		}
	}
}
