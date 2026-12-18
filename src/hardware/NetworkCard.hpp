#pragma once

#include "IMemoryDevice.hpp"
#include "../tools/GlobalData.hpp"
#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace dragon
{
	namespace hw
	{
		class MemoryMapper;

		namespace interface
		{
			// The card's errors: libcore's codes (std::NetErrors, std::SystemErrors: errors.ds), so
			// the kernel passes them on as they are.
			struct tNetErrors
			{
				inline static constexpr i32 InvalidArgument = -66;
				inline static constexpr i32 BadAddress = -67;
				inline static constexpr i32 BadHandle = -68;
				inline static constexpr i32 TooMany = -69;
				inline static constexpr i32 TooLong = -70;
				inline static constexpr i32 WouldBlock = -71;

				inline static constexpr i32 Disabled = -161;
				inline static constexpr i32 BadUrl = -162;
				inline static constexpr i32 Blocked = -163;
				inline static constexpr i32 HostNotFound = -164;
				inline static constexpr i32 ConnectFailed = -165;
				inline static constexpr i32 TlsFailed = -166;
				inline static constexpr i32 Timeout = -167;
				inline static constexpr i32 ConnectionLost = -168;
				inline static constexpr i32 TooManyRedirects = -169;
				inline static constexpr i32 BadResponse = -170;
			};

			// What the guest asks for (a copy, on the host's side).
			struct tNetworkRequest
			{
				enum class eMethod : u32 { Get = 0, Head = 1, Post = 2 };
				eMethod method { eMethod::Get };
				std::string url;
				std::vector<std::string> headers;		// "Name: value"
				std::string body;						// Post
			};

			// One request's answer, between a backend (which fills it, from any thread) and the card
			// (which empties it, on the machine's thread).
			class NetworkChannel
			{
				public:
					enum class eState : u32 { Waiting = 1, Receiving = 2, Done = 3, Failed = 4 };
					struct tInfo
					{
						eState state { eState::Waiting };
						u32 status { 0 };					// HTTP's (0: no response yet)
						u32 length { UnknownLength };		// the body's, if the server said
						u32 available { 0 };				// bytes waiting to be read
						u32 received { 0 };					// the body's bytes so far
						i32 error { 0 };					// Failed: why
						std::string type;					// Content-Type
					};
					inline static constexpr u32 UnknownLength = 0xFFFFFFFF;
					inline static constexpr u32 Capacity = 256 * 1024;

				public:
					// ---- The backend's side ----
					// The guest doesn't want it any more: drop the request.
					inline bool isCancelled(void) const { return m_cancelled; }
					// The response's head arrived.
					void respond(u32 status, u32 length, const std::string& type);
					// A piece of the body: all of it or nothing. False: no room, the backend's wake()
					// is called when there is (see hasRoom()).
					bool push(const u8* data, u32 size);
					// Half of the buffer is free. False: wake() will be called when it is.
					bool hasRoom(void);
					// The end: error 0, or why it failed (what arrived before can still be read).
					void finish(i32 error = 0);

					// ---- The card's side ----
					// Bytes read; 0 at the end; WouldBlock; or the error. outWake: the backend waits for room.
					i32 read(u8* out, u32 size, bool& outWake);
					tInfo getInfo(void);
					// There is something to see: bytes, a response, the end, an error.
					bool isReady(void);
					inline void cancel(void) { m_cancelled = true; }

				private:
					inline u32 waiting_bytes(void) const { return cast<u32>(m_data.size() - m_first); }

				private:
					std::mutex m_mutex;			// guards everything but m_cancelled
					std::atomic<bool> m_cancelled { false };
					tInfo m_info;				// (available isn't kept here)
					std::vector<u8> m_data;		// the bytes from m_first on are waiting
					size_t m_first { 0 };
					bool m_wantsRoom { false };
			};

			// Who does the requests (NetworkBackends.hpp).
			class INetworkBackend
			{
				public:
					virtual ~INetworkBackend(void) = default;
					// Starts a request: 0 (channel gets the answer, also its errors, later or during
					// the call), or an error when it isn't even started. Never waits for the network.
					virtual i32 start(const tNetworkRequest& request, std::shared_ptr<NetworkChannel> channel) = 0;
					// A channel that had no room has some, or was cancelled.
					virtual void wake(void) = 0;
			};

			// The network card: the host does the requests (DNS, TLS, HTTP: an INetworkBackend), the
			// guest gets the answers' bytes. Up to 8 requests at once, each on a channel. Registers:
			// big endian words, writable in supervisor mode only; see other/info/dragon.html#vm-network.
			//
			// Every command is done when the write to Command returns, with its result in Result:
			// nothing writes into the guest's memory later.
			class NetworkCard : public IMemoryDevice
			{
				public: struct tRegisters
				{
					inline static constexpr u32 ID = 0x00;			// read-only: IDValue
					inline static constexpr u32 Status = 0x04;		// read-only: bit 0: the network is on
					inline static constexpr u32 Command = 0x08;		// writing it runs a tCommands
					inline static constexpr u32 Channel = 0x0C;		// the command's parameters ...
					inline static constexpr u32 Address = 0x10;
					inline static constexpr u32 Size = 0x14;
					inline static constexpr u32 Result = 0x18;		// read-only: ... and result (< 0: tNetErrors)
					inline static constexpr u32 Ready = 0x1C;		// read-only: bit n: channel n has something to see
					inline static constexpr u32 ChannelCount = 0x20;	// read-only: 8
				};
				public: struct tCommands
				{
					inline static constexpr u32 Open = 1;		// Address: a request (tRequestLayout) -> the channel
					inline static constexpr u32 Info = 2;		// Channel, Address: where tInfoLayout goes -> 0
					inline static constexpr u32 Read = 3;		// Channel, Address, Size -> bytes, 0 at the end, WouldBlock, an error
					inline static constexpr u32 Close = 4;		// Channel -> 0 (an unfinished request is dropped)
				};
				// The structs in the guest's memory (libcore's std::net::Request and Info): words.
				public: struct tRequestLayout
				{
					inline static constexpr u32 Method = 0x00;		// tNetworkRequest::eMethod
					inline static constexpr u32 Url = 0x04;			// an address, and the size at +4; the same for the other two
					inline static constexpr u32 Headers = 0x0C;		// "Name: value\n" lines
					inline static constexpr u32 Body = 0x14;
					inline static constexpr u32 Size = 0x1C;
				};
				public: struct tInfoLayout
				{
					inline static constexpr u32 State = 0x00;
					inline static constexpr u32 Status = 0x04;
					inline static constexpr u32 Length = 0x08;
					inline static constexpr u32 Available = 0x0C;
					inline static constexpr u32 Received = 0x10;
					inline static constexpr u32 Error = 0x14;
					inline static constexpr u32 Type = 0x18;		// TypeSize bytes, 0 terminated
					inline static constexpr u32 TypeSize = 64;
					inline static constexpr u32 Size = Type + TypeSize;
				};

				public:
					inline static constexpr u32 IDValue = 0x4E455430;		// "NET0"
					inline static constexpr u32 Channels = 8;
					inline static constexpr u32 MaxUrl = 2048;
					inline static constexpr u32 MaxHeaders = 8192;
					inline static constexpr u32 MaxBody = 1024 * 1024;

				public:
					NetworkCard(MemoryMapper& memory);
					~NetworkCard(void);

					// nullptr: the network is off. Drops every request.
					void bind(std::unique_ptr<INetworkBackend> backend);
					inline void unbind(void) { bind(nullptr); }
					inline bool isBound(void) const { return m_backend != nullptr; }
					// Power-on state: every request dropped.
					void reset(void);

					i8 read8(u32 addr) override;
					i32 read32(u32 addr) override;
					i8 write8(u32 addr, i8 value) override;
					i32 write32(u32 addr, i32 value) override;
					// A copy of the registers as they are now, for the debugger's views.
					ostd::ByteStream* getByteStream(void) override;

				private:
					u32 read_register(u32 reg);
					bool check_address(u32 addr, u32 size, const char* what);
					bool check_write(u32 addr, const char* what);
					i32 run_command(u32 command);
					bool is_ram(u32 size);
					i32 command_open(void);
					i32 command_info(NetworkChannel& channel);
					i32 command_read(NetworkChannel& channel);
					i32 read_text(const u8* request, u32 offset, u32 maxSize, std::string& out);

				private:
					MemoryMapper& m_memory;
					std::unique_ptr<INetworkBackend> m_backend;
					std::array<std::shared_ptr<NetworkChannel>, Channels> m_channels;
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
