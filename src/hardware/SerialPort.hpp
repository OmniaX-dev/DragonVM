#pragma once

#include "IMemoryDevice.hpp"
#include "../tools/GlobalData.hpp"
#include <deque>
#include <memory>
#include <mutex>

namespace dragon
{
	namespace hw
	{
		namespace interface
		{
			class SerialPort;

			// What is plugged into the serial port: the other end of the line (the machine
			// config's "serial"). It gives the port its bytes with SerialPort::receive(), from any
			// thread, and takes the ones the machine sends.
			class ISerialBackend
			{
				public:
					// The Backend register's values.
					enum class eType : u32 { None = 0, MidiIn = 1 };

				public:
					virtual ~ISerialBackend(void) = default;
					virtual eType getType(void) const = 0;
					// The Name register (cut to 31 bytes).
					virtual String getName(void) const = 0;
					// A byte the machine sent (on the machine's thread). Ignored by default.
					inline virtual void transmit(u8 byte) {  }
			};

			// The serial port: a byte stream from and to whatever is bound to it (a backend), with a
			// receive FIFO. Registers: big endian words, see tRegisters (and other/info/dragon.html#vm-serial).
			// Writable in supervisor mode only.
			class SerialPort : public IMemoryDevice
			{
				public: struct tRegisters
				{
					inline static constexpr u32 ID = 0x00;			// read-only: IDValue
					inline static constexpr u32 Status = 0x04;		// read-only: tStatus
					inline static constexpr u32 Control = 0x08;		// tControl
					// Reading it (the word, or its last byte) takes the oldest byte out of the
					// FIFO: bits 0-7 the byte, or only bit 31 set (RxEmpty) when there was none.
					inline static constexpr u32 RxData = 0x0C;
					inline static constexpr u32 RxCount = 0x10;		// read-only: the bytes waiting
					inline static constexpr u32 TxData = 0x14;		// writing it sends a byte (bits 0-7)
					inline static constexpr u32 Backend = 0x18;		// read-only: ISerialBackend::eType
					// 0x1C: reserved.
					inline static constexpr u32 Name = 0x20;		// read-only: 32 bytes, 0 padded: what is bound
					inline static constexpr u32 NameSize = 32;
				};
				public: struct tStatus
				{
					inline static constexpr u32 RxAvailable = 1 << 0;
					inline static constexpr u32 TxReady = 1 << 1;
					inline static constexpr u32 RxOverflow = 1 << 2;	// bytes were lost (until Control's ClearOverflow)
					inline static constexpr u32 Bound = 1 << 3;			// a backend is attached
				};
				public: struct tControl
				{
					inline static constexpr u32 Enable = 1 << 0;		// off (at power-on): what arrives is thrown away
					inline static constexpr u32 RxInterrupt = 1 << 1;	// reserved for a receive interrupt (kept, no effect yet)
					inline static constexpr u32 FlushRx = 1 << 2;		// empties the FIFO (reads back as 0)
					inline static constexpr u32 ClearOverflow = 1 << 3;	// (reads back as 0)
				};

				public:
					inline static constexpr u32 IDValue = 0x53455230;		// "SER0"
					inline static constexpr u32 RxEmpty = 0x80000000;
					inline static constexpr u32 FifoCapacity = 4096;

				public:
					SerialPort(void);
					~SerialPort(void);

					// Plugs a backend in (unplugging the one before; nullptr: nothing).
					void bind(std::unique_ptr<ISerialBackend> backend);
					inline void unbind(void) { bind(nullptr); }
					inline bool isBound(void) const { return m_backend != nullptr; }
					// Power-on state: disabled, the FIFO empty. The backend stays plugged in.
					void reset(void);

					// Bytes from the backend (any thread). All of them or none: when they don't fit,
					// they are dropped together (RxOverflow), so a message is never cut in half.
					bool receive(const u8* data, u32 size);

					i8 read8(u32 addr) override;
					i32 read32(u32 addr) override;
					i8 write8(u32 addr, i8 value) override;
					i32 write32(u32 addr, i32 value) override;

					// A copy of the registers as they are now, for the debugger's views: reading it
					// takes nothing from the FIFO (RxData: the next byte), writing it changes nothing.
					ostd::ByteStream* getByteStream(void) override;

				private:
					u32 read_register(u32 reg, bool pop);
					bool check_address(u32 addr, u32 size, const char* what);
					bool check_write(u32 addr, const char* what);

				private:
					std::unique_ptr<ISerialBackend> m_backend;
					String m_name;					// the backend's
					std::mutex m_mutex;				// guards what receive() touches: m_rx, m_control, m_overflow
					std::deque<u8> m_rx;
					u32 m_control { 0 };
					bool m_overflow { false };
					ostd::ByteStream m_image;		// getByteStream()
			};
		}
	}
}
