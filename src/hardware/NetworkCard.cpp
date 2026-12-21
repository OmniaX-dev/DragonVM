#include "NetworkCard.hpp"
#include "../runtime/DragonRuntime.hpp"
#include <algorithm>
#include <cstring>

namespace dragon
{
	namespace hw
	{
		namespace interface
		{
			void NetworkChannel::respond(u32 status, u32 length, const std::string& type)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				m_info.status = status;
				m_info.length = length;
				m_info.type = type;
				m_info.state = eState::Receiving;
			}

			bool NetworkChannel::push(const u8* data, u32 size)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				if (waiting_bytes() + size > Capacity)
				{
					m_wantsRoom = true;
					return false;
				}
				if (m_first > 0)
				{
					m_data.erase(m_data.begin(), m_data.begin() + m_first);
					m_first = 0;
				}
				m_data.insert(m_data.end(), data, data + size);
				m_info.received += size;
				return true;
			}

			bool NetworkChannel::hasRoom(void)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				if (waiting_bytes() <= Capacity / 2)
					return true;
				m_wantsRoom = true;
				return false;
			}

			void NetworkChannel::finish(i32 error)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				m_info.error = error;
				m_info.state = (error == 0 ? eState::Done : eState::Failed);
			}

			i32 NetworkChannel::read(u8* out, u32 size, bool& outWake)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				outWake = false;
				const u32 count = std::min(size, waiting_bytes());
				if (count == 0)
				{
					if (m_info.state == eState::Done) return 0;
					if (m_info.state == eState::Failed) return m_info.error;
					return tNetErrors::WouldBlock;
				}
				std::memcpy(out, m_data.data() + m_first, count);
				m_first += count;
				if (m_first == m_data.size())
				{
					m_data.clear();
					m_first = 0;
				}
				if (m_wantsRoom && waiting_bytes() <= Capacity / 2)
				{
					m_wantsRoom = false;
					outWake = true;
				}
				return cast<i32>(count);
			}

			NetworkChannel::tInfo NetworkChannel::getInfo(void)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				tInfo info = m_info;
				info.available = waiting_bytes();
				return info;
			}

			bool NetworkChannel::isReady(void)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				return m_info.state != eState::Waiting;
			}



			namespace
			{
				inline u32 get_word(const u8* p)
				{
					return (cast<u32>(p[0]) << 24) | (cast<u32>(p[1]) << 16) | (cast<u32>(p[2]) << 8) | p[3];
				}
				inline void put_word(u8* p, u32 value)
				{
					p[0] = cast<u8>(value >> 24);
					p[1] = cast<u8>(value >> 16);
					p[2] = cast<u8>(value >> 8);
					p[3] = cast<u8>(value);
				}

				// "Name: value" lines. False: one isn't, or it is a header the host decides.
				bool parse_headers(const std::string& text, std::vector<std::string>& out)
				{
					size_t start = 0;
					while (start < text.size())
					{
						size_t end = text.find('\n', start);
						if (end == std::string::npos)
							end = text.size();
						std::string line = text.substr(start, end - start);
						start = end + 1;
						if (!line.empty() && line.back() == '\r')
							line.pop_back();
						if (line.empty())
							continue;
						const size_t colon = line.find(':');
						if (colon == std::string::npos || colon == 0)
							return false;
						for (const char c : line)
						{
							if (cast<u8>(c) < 0x20 && c != '\t')
								return false;
						}
						std::string name = line.substr(0, colon);
						for (char& c : name)
						{
							if (c == ' ' || c == '\t')
								return false;
							c = cast<char>(std::tolower(cast<u8>(c)));
						}
						// (Host could name another site than the one that was allowed; the others are the
						// message's framing.)
						if (name == "host" || name == "content-length" || name == "transfer-encoding" || name == "connection")
							return false;
						out.push_back(line);
					}
					return true;
				}
			}

			NetworkCard::NetworkCard(MemoryMapper& memory) : m_memory(memory)
			{
				m_image.assign(data::MemoryMapAddresses::NetworkCard_End - data::MemoryMapAddresses::NetworkCard_Start + 1, 0x00);
			}

			NetworkCard::~NetworkCard(void)
			{
				unbind();
			}

			void NetworkCard::bind(std::unique_ptr<INetworkBackend> backend)
			{
				reset();
				m_backend = std::move(backend);		// (the old one's threads end here)
			}

			void NetworkCard::reset(void)
			{
				for (auto& channel : m_channels)
				{
					if (channel != nullptr)
						channel->cancel();
					channel.reset();
				}
				if (m_backend != nullptr)
					m_backend->wake();
				m_channel = 0;
				m_address = 0;
				m_size = 0;
				m_command = 0;
				m_result = 0;
			}

			i32 NetworkCard::run_command(u32 command)
			{
				if (command == tCommands::Open)
					return command_open();
				if (m_channel >= Channels || m_channels[m_channel] == nullptr)
					return tNetErrors::BadHandle;
				switch (command)
				{
					case tCommands::Info: return command_info(*m_channels[m_channel]);
					case tCommands::Read: return command_read(*m_channels[m_channel]);
					case tCommands::Close:
						m_channels[m_channel]->cancel();
						m_channels[m_channel].reset();
						m_backend->wake();
						return 0;
					default: return tNetErrors::InvalidArgument;
				}
			}

			i32 NetworkCard::read_text(const u8* request, u32 offset, u32 maxSize, std::string& out)
			{
				const u32 address = get_word(request + offset);
				const u32 size = get_word(request + offset + 4);
				out.clear();
				if (size == 0)
					return 0;
				if (size > maxSize)
					return tNetErrors::TooLong;
				const u8* text = m_memory.directSpan(address, size);
				if (text == nullptr)
					return tNetErrors::BadAddress;
				out.assign(reinterpret_cast<const char*>(text), size);
				return 0;
			}

			i32 NetworkCard::command_open(void)
			{
				if (m_backend == nullptr)
					return tNetErrors::Disabled;
				u32 free = 0;
				while (free < Channels && m_channels[free] != nullptr)
					free++;
				if (free == Channels)
					return tNetErrors::TooMany;
				const u8* layout = m_memory.directSpan(m_address, tRequestLayout::Size);
				if (layout == nullptr)
					return tNetErrors::BadAddress;

				tNetworkRequest request;
				const u32 method = get_word(layout + tRequestLayout::Method);
				if (method > cast<u32>(tNetworkRequest::eMethod::Post))
					return tNetErrors::InvalidArgument;
				request.method = cast<tNetworkRequest::eMethod>(method);
				std::string headers;
				i32 error = read_text(layout, tRequestLayout::Url, MaxUrl, request.url);
				if (error == 0) error = read_text(layout, tRequestLayout::Headers, MaxHeaders, headers);
				if (error == 0) error = read_text(layout, tRequestLayout::Body, MaxBody, request.body);
				if (error != 0)
					return error;
				if (!parse_headers(headers, request.headers))
					return tNetErrors::InvalidArgument;

				auto channel = std::make_shared<NetworkChannel>();
				error = m_backend->start(request, channel);
				if (error != 0)
					return error;
				m_channels[free] = channel;
				return cast<i32>(free);
			}

			// m_address..+size is all RAM (not a ROM or another device's registers).
			bool NetworkCard::is_ram(u32 size)
			{
				return (m_address & data::AddressMask) >= data::MemoryMapAddresses::Memory_Start && m_memory.directSpan(m_address, size) != nullptr;
			}

			i32 NetworkCard::command_info(NetworkChannel& channel)
			{
				if (!is_ram(tInfoLayout::Size))
					return tNetErrors::BadAddress;
				u8* out = m_memory.writableSpan(m_address, tInfoLayout::Size);
				const auto info = channel.getInfo();
				std::memset(out, 0, tInfoLayout::Size);
				put_word(out + tInfoLayout::State, cast<u32>(info.state));
				put_word(out + tInfoLayout::Status, info.status);
				put_word(out + tInfoLayout::Length, info.length);
				put_word(out + tInfoLayout::Available, info.available);
				put_word(out + tInfoLayout::Received, info.received);
				put_word(out + tInfoLayout::Error, cast<u32>(info.error));
				std::memcpy(out + tInfoLayout::Type, info.type.data(), std::min<size_t>(info.type.size(), tInfoLayout::TypeSize - 1));
				return 0;
			}

			i32 NetworkCard::command_read(NetworkChannel& channel)
			{
				if (m_size == 0)
					return 0;
				const u32 size = std::min(m_size, NetworkChannel::Capacity);
				if (!is_ram(size))
					return tNetErrors::BadAddress;
				const u32 available = channel.getInfo().available;
				u8* out = m_memory.writableSpan(m_address, std::max<u32>(1, std::min(size, available)));
				bool wake = false;
				const i32 result = channel.read(out, std::min(size, std::max<u32>(1, available)), wake);
				if (wake)
					m_backend->wake();
				return result;
			}

			u32 NetworkCard::read_register(u32 reg)
			{
				switch (reg)
				{
					case tRegisters::ID: return IDValue;
					case tRegisters::Status: return m_backend != nullptr ? 1 : 0;
					case tRegisters::Command: return m_command;
					case tRegisters::Channel: return m_channel;
					case tRegisters::Address: return m_address;
					case tRegisters::Size: return m_size;
					case tRegisters::Result: return cast<u32>(m_result);
					case tRegisters::Ready:
					{
						u32 ready = 0;
						for (u32 i = 0; i < Channels; i++)
						{
							if (m_channels[i] != nullptr && m_channels[i]->isReady())
								ready |= 1u << i;
						}
						return ready;
					}
					case tRegisters::ChannelCount: return Channels;
					default: return 0;
				}
			}

			i8 NetworkCard::read8(u32 addr)
			{
				if (!check_address(addr, 1, "read byte from"))
					return 0;
				return cast<i8>(read_register(addr & ~3u) >> ((3 - (addr & 3)) * 8));
			}

			i32 NetworkCard::read32(u32 addr)
			{
				if ((addr & 3) != 0)
					return IMemoryDevice::read32(addr);
				if (!check_address(addr, 4, "read word from"))
					return 0;
				return cast<i32>(read_register(addr));
			}

			i8 NetworkCard::write8(u32 addr, i8 value)
			{
				// (words only: a byte of a register does nothing)
				check_write(addr, "write byte to");
				return value;
			}

			i32 NetworkCard::write32(u32 addr, i32 value)
			{
				if (!check_write(addr, "write word to") || !check_address(addr, 4, "write word to"))
					return 0;
				switch (addr)
				{
					case tRegisters::Channel: m_channel = cast<u32>(value); break;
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

			ostd::ByteStream* NetworkCard::getByteStream(void)
			{
				for (u32 reg = 0; reg + 4 <= m_image.size(); reg += 4)
					bytes::write32(m_image, reg, cast<i32>(read_register(reg)));
				return &m_image;
			}

			bool NetworkCard::check_address(u32 addr, u32 size, const char* what)
			{
				if (addr + size <= m_image.size())
					return true;
				data::ErrorHandler::pushError(data::ErrorCodes::Network_InvalidAddress, String("Attempting to ").add(what).add(" an invalid NetworkCard address: ").add(String::getHexStr(addr, true, 4)));
				return false;
			}

			bool NetworkCard::check_write(u32 addr, const char* what)
			{
				if (DragonRuntime::running().isSupervisor())
					return true;
				data::ErrorHandler::pushError(data::ErrorCodes::AccessViolation_SupervisorRequired, String("Attempting to ").add(what).add(" NetworkCard in user mode. Address: ").add(String::getHexStr(addr, true, 4)));
				return false;
			}
		}
	}
}
