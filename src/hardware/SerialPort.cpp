#include "SerialPort.hpp"
#include "../runtime/DragonRuntime.hpp"

namespace dragon
{
	namespace hw
	{
		namespace interface
		{
			SerialPort::SerialPort(void)
			{
				m_image.assign(data::MemoryMapAddresses::SerialInterface_End - data::MemoryMapAddresses::SerialInterface_Start + 1, 0x00);
			}

			SerialPort::~SerialPort(void)
			{
				// (before the members it uses: a backend may have a thread calling receive())
				m_backend.reset();
			}

			void SerialPort::bind(std::unique_ptr<ISerialBackend> backend)
			{
				// Not under the lock: destroying a backend waits for its thread, which may be in receive().
				m_backend = std::move(backend);
				m_name = (m_backend != nullptr ? m_backend->getName() : String(""));
				std::lock_guard<std::mutex> lock(m_mutex);
				m_rx.clear();
				m_overflow = false;
			}

			void SerialPort::reset(void)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				m_rx.clear();
				m_control = 0;
				m_overflow = false;
			}

			bool SerialPort::receive(const u8* data, u32 size)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				if ((m_control & tControl::Enable) == 0)
					return false;
				if (m_rx.size() + size > FifoCapacity)
				{
					m_overflow = true;
					return false;
				}
				m_rx.insert(m_rx.end(), data, data + size);
				return true;
			}

			u32 SerialPort::read_register(u32 reg, bool pop)
			{
				if (reg >= tRegisters::Name)
				{
					u32 value = 0;
					for (u32 i = 0; i < 4; i++)
					{
						const u32 index = reg - tRegisters::Name + i;
						const u8 c = (index < tRegisters::NameSize - 1 && index < m_name.len()) ? cast<u8>(m_name[index]) : 0;
						value = (value << 8) | c;
					}
					return value;
				}
				std::lock_guard<std::mutex> lock(m_mutex);
				switch (reg)
				{
					case tRegisters::ID: return IDValue;
					case tRegisters::Status:
						return (m_rx.empty() ? 0 : tStatus::RxAvailable) | tStatus::TxReady
							| (m_overflow ? tStatus::RxOverflow : 0) | (m_backend != nullptr ? tStatus::Bound : 0);
					case tRegisters::Control: return m_control;
					case tRegisters::RxData:
					{
						if (m_rx.empty())
							return RxEmpty;
						const u8 byte = m_rx.front();
						if (pop)
							m_rx.pop_front();
						return byte;
					}
					case tRegisters::RxCount: return cast<u32>(m_rx.size());
					case tRegisters::Backend: return cast<u32>(m_backend != nullptr ? m_backend->getType() : ISerialBackend::eType::None);
					default: return 0;
				}
			}

			i8 SerialPort::read8(u32 addr)
			{
				if (!check_address(addr, 1, "read byte from"))
					return 0;
				const u32 reg = addr & ~3u;
				const u32 value = read_register(reg, addr == tRegisters::RxData + 3);
				return cast<i8>(value >> ((3 - (addr & 3)) * 8));
			}

			i32 SerialPort::read32(u32 addr)
			{
				if ((addr & 3) != 0)
					return IMemoryDevice::read32(addr);		// (across two registers: byte by byte)
				if (!check_address(addr, 4, "read word from"))
					return 0;
				return cast<i32>(read_register(addr, true));
			}

			i8 SerialPort::write8(u32 addr, i8 value)
			{
				// The registers' bits are all in their last byte: the others do nothing.
				if (!check_write(addr, "write byte to") || !check_address(addr, 1, "write byte to"))
					return 0;
				if ((addr & 3) == 3)
					write32(addr & ~3u, cast<i32>(cast<u8>(value)));
				return value;
			}

			i32 SerialPort::write32(u32 addr, i32 value)
			{
				if (!check_write(addr, "write word to") || !check_address(addr, 4, "write word to"))
					return 0;
				if (addr == tRegisters::TxData)
				{
					if (m_backend != nullptr)
						m_backend->transmit(cast<u8>(value));
				}
				else if (addr == tRegisters::Control)
				{
					const u32 control = cast<u32>(value);
					std::lock_guard<std::mutex> lock(m_mutex);
					m_control = control & (tControl::Enable | tControl::RxInterrupt);
					if ((control & tControl::FlushRx) != 0)
						m_rx.clear();
					if ((control & tControl::ClearOverflow) != 0)
						m_overflow = false;
				}
				return value;		// (the others are read-only)
			}

			ostd::ByteStream* SerialPort::getByteStream(void)
			{
				for (u32 reg = 0; reg + 4 <= m_image.size(); reg += 4)
					bytes::write32(m_image, reg, cast<i32>(read_register(reg, false)));
				return &m_image;
			}

			bool SerialPort::check_address(u32 addr, u32 size, const char* what)
			{
				if (addr + size <= m_image.size())
					return true;
				data::ErrorHandler::pushError(data::ErrorCodes::Serial_InvalidAddress, String("Attempting to ").add(what).add(" an invalid SerialInterface address: ").add(String::getHexStr(addr, true, 4)));
				return false;
			}

			bool SerialPort::check_write(u32 addr, const char* what)
			{
				if (DragonRuntime::running().isSupervisor())
					return true;
				data::ErrorHandler::pushError(data::ErrorCodes::AccessViolation_SupervisorRequired, String("Attempting to ").add(what).add(" SerialInterface in user mode. Address: ").add(String::getHexStr(addr, true, 4)));
				return false;
			}
		}
	}
}
