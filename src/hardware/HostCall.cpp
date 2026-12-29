#include "HostCall.hpp"
#include "MemoryMapper.hpp"
#include "../runtime/DragonRuntime.hpp"
#include "../runtime/AppPaths.hpp"
#include "../tools/HostCall.hpp"
#include "../tools/BiosFlash.hpp"
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_process.h>
#include <algorithm>
#include <chrono>
#include <cstring>

namespace dragon
{
	namespace hw
	{
		namespace interface
		{
			namespace
			{
				inline u32 get_word(const u8* p)
				{
					return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | (u32)p[3];
				}
			}

			// ---- A session ----

			HostCallSession::~HostCallSession(void)
			{
				stop();
			}

			bool HostCallSession::start(const std::string& program, const std::vector<std::string>& arguments, const std::string& biosFlash, std::string& error)
			{
				std::vector<const char*> args { program.c_str() };
				for (const auto& argument : arguments)
					args.push_back(argument.c_str());
				args.push_back(nullptr);
				const SDL_PropertiesID properties = SDL_CreateProperties();
				SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, args.data());
				SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_APP);
				SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
				SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_APP);
				// dvm's own environment, without the ROM's path (unless this machine allows flashing).
				SDL_Environment* environment = SDL_CreateEnvironment(true);
				if (environment != nullptr)
				{
					SDL_UnsetEnvironmentVariable(environment, bios::EnvironmentVariable);
					if (!biosFlash.empty())
						SDL_SetEnvironmentVariable(environment, bios::EnvironmentVariable, biosFlash.c_str(), true);
					SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, environment);
				}
				m_process = SDL_CreateProcessWithProperties(properties);
				SDL_DestroyProperties(properties);
				if (environment != nullptr)
					SDL_DestroyEnvironment(environment);
				if (m_process == nullptr)
				{
					error = SDL_GetError();
					return false;
				}
				m_thread = std::thread([this](void) { run(); });
				return true;
			}

			void HostCallSession::stop(void)
			{
				m_stop = true;
				if (m_thread.joinable())
					m_thread.join();
				if (m_process != nullptr)
					SDL_DestroyProcess(m_process);
				m_process = nullptr;
			}

			bool HostCallSession::canSend(void)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				return !m_ended && m_toProgramBytes < MaxQueued;
			}

			bool HostCallSession::send(const std::string& message)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				if (m_ended)
					return true;			// (nobody reads it: it's dropped)
				if (m_toProgramBytes >= MaxQueued)
					return false;
				std::string frame;
				hostcall::putWord(frame, (uint32_t)message.size());
				frame += message;
				m_toProgramBytes += frame.size();
				m_toProgram.push_back(std::move(frame));
				return true;
			}

			i32 HostCallSession::nextSize(void)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				if (!m_toGuest.empty())
					return (i32)m_toGuest.front().size();
				return m_ended ? -1 : 0;
			}

			std::string HostCallSession::take(void)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				if (m_toGuest.empty())
					return "";
				std::string message = std::move(m_toGuest.front());
				m_toGuest.pop_front();
				m_toGuestBytes -= message.size();
				return message;
			}

			void HostCallSession::arrived(std::string message)
			{
				m_toGuestBytes += message.size();
				m_toGuest.push_back(std::move(message));
			}

			// The thread: the program's three pipes (none of them waits), until it has ended.
			void HostCallSession::run(void)
			{
				SDL_IOStream* input = SDL_GetProcessInput(m_process);
				SDL_IOStream* output = SDL_GetProcessOutput(m_process);
				SDL_IOStream* errors = (SDL_IOStream*)SDL_GetPointerProperty(SDL_GetProcessProperties(m_process), SDL_PROP_PROCESS_STDERR_POINTER, nullptr);
				std::string frames;				// from stdout, not yet whole
				std::string writing;			// the frame going to stdin
				size_t written = 0;
				bool outputOpen = (output != nullptr), errorsOpen = (errors != nullptr);
				bool broken = false;			// the program said something that isn't a message
				std::vector<char> buffer(64 * 1024);
				int code = 0;

				while (!m_stop)
				{
					bool busy = false;

					// To the program.
					if (writing.empty())
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (!m_toProgram.empty())
						{
							writing = std::move(m_toProgram.front());
							m_toProgram.pop_front();
							m_toProgramBytes -= writing.size();
							written = 0;
						}
					}
					if (!writing.empty() && input != nullptr)
					{
						const size_t n = SDL_WriteIO(input, writing.data() + written, std::min<size_t>(writing.size() - written, 4096));
						if (n > 0)
						{
							written += n;
							busy = true;
							if (written == writing.size())
								writing.clear();
						}
						else if (SDL_GetIOStatus(input) != SDL_IO_STATUS_NOT_READY)
							writing.clear();				// (it doesn't read any more: it's ending)
					}

					// From it (while the guest hasn't too much to read).
					bool room = false;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						room = m_toGuestBytes < MaxQueued;
					}
					if (room && outputOpen)
					{
						const size_t n = SDL_ReadIO(output, buffer.data(), buffer.size());
						if (n > 0)
						{
							busy = true;
							frames.append(buffer.data(), n);
							std::lock_guard<std::mutex> lock(m_mutex);
							while (frames.size() >= 4)
							{
								const uint32_t size = hostcall::getWord(frames, 0);
								if (size == 0 || size > hostcall::MaxMessage || frames[4] == hostcall::Kinds::Exit || frames[4] == hostcall::Kinds::Answer)
								{
									broken = true;
									break;
								}
								if (frames.size() < 4 + (size_t)size)
									break;
								arrived(frames.substr(4, size));
								frames.erase(0, 4 + size);
							}
						}
						else if (SDL_GetIOStatus(output) != SDL_IO_STATUS_NOT_READY)
							outputOpen = false;
					}
					if (room && errorsOpen)
					{
						const size_t n = SDL_ReadIO(errors, buffer.data(), std::min<size_t>(buffer.size(), hostcall::MaxData));
						if (n > 0)
						{
							busy = true;
							std::lock_guard<std::mutex> lock(m_mutex);
							arrived(std::string(1, hostcall::Kinds::Err) + std::string(buffer.data(), n));
						}
						else if (SDL_GetIOStatus(errors) != SDL_IO_STATUS_NOT_READY)
							errorsOpen = false;
					}
					if (broken)
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						arrived(std::string(1, hostcall::Kinds::Err) + "dvm: the host's program said something that isn't a host call message: it was ended\n");
						break;
					}

					// Its end.
					if (!outputOpen && !errorsOpen && SDL_WaitProcess(m_process, false, &code))
					{
						std::string exit(1, hostcall::Kinds::Exit);
						hostcall::putWord(exit, (uint32_t)code);
						std::lock_guard<std::mutex> lock(m_mutex);
						arrived(std::move(exit));
						m_ended = true;
						return;
					}
					if (!busy)
						std::this_thread::sleep_for(std::chrono::milliseconds(1));
				}

				// Stopped (or broken): the program is ended.
				SDL_KillProcess(m_process, true);
				SDL_WaitProcess(m_process, true, &code);
				std::lock_guard<std::mutex> lock(m_mutex);
				if (!m_ended)
				{
					std::string exit(1, hostcall::Kinds::Exit);
					hostcall::putWord(exit, (uint32_t)(code != 0 ? code : -9));
					arrived(std::move(exit));
					m_ended = true;
				}
			}

			// ---- The device ----

			HostCall::HostCall(MemoryMapper& memory) : m_memory(memory)
			{
				m_image.assign(data::MemoryMapAddresses::HostCall_End - data::MemoryMapAddresses::HostCall_Start + 1, 0x00);
			}

			HostCall::~HostCall(void)
			{
				reset();
			}

			void HostCall::setServices(const std::vector<std::string>& services)
			{
				reset();
				m_services = services;
			}

			void HostCall::reset(void)
			{
				for (auto& session : m_sessions)
					session.reset();				// (ends its program)
				m_channel = 0;
				m_address = 0;
				m_size = 0;
				m_command = 0;
				m_result = 0;
			}

			std::string HostCall::programOf(const std::string& service)
			{
				if (!hostcall::isServiceName(service))
					return "";
				std::string path = AppPaths::resource(String(service)).cpp_str();
				#ifdef _WIN32
					path += ".exe";
				#endif
				return path;
			}

			i32 HostCall::run_command(u32 command)
			{
				if (command == tCommands::Open)
					return command_open();
				if (m_channel >= Channels || m_sessions[m_channel] == nullptr)
					return tErrors::BadHandle;
				switch (command)
				{
					case tCommands::Send: return command_send(*m_sessions[m_channel]);
					case tCommands::Receive: return command_receive(*m_sessions[m_channel]);
					case tCommands::Close:
						m_sessions[m_channel].reset();
						return 0;
					default: return tErrors::InvalidArgument;
				}
			}

			i32 HostCall::read_text(const u8* layout, u32 offset, u32 maxSize, std::string& out)
			{
				const u32 address = get_word(layout + offset);
				const u32 size = get_word(layout + offset + 4);
				out.clear();
				if (size == 0)
					return 0;
				if (size > maxSize)
					return tErrors::TooLong;
				const u8* text = ram_span(address, size);
				if (text == nullptr)
					return tErrors::BadAddress;
				out.assign(reinterpret_cast<const char*>(text), size);
				return 0;
			}

			i32 HostCall::command_open(void)
			{
				if (m_services.empty())
					return tErrors::Disabled;
				u32 free = 0;
				while (free < Channels && m_sessions[free] != nullptr)
					free++;
				if (free == Channels)
					return tErrors::TooMany;
				const u8* layout = ram_span(m_address, tOpenLayout::Size);
				if (layout == nullptr)
					return tErrors::BadAddress;
				std::string service, arguments, cwd;
				i32 error = read_text(layout, tOpenLayout::Service, MaxName, service);
				if (error == 0) error = read_text(layout, tOpenLayout::Arguments, MaxArguments, arguments);
				if (error == 0) error = read_text(layout, tOpenLayout::Cwd, MaxCwd, cwd);
				if (error != 0)
					return error;
				if (std::find(m_services.begin(), m_services.end(), service) == m_services.end())
					return tErrors::NoService;
				const std::string program = programOf(service);
				SDL_PathInfo info;
				if (program.empty() || !SDL_GetPathInfo(program.c_str(), &info) || info.type != SDL_PATHTYPE_FILE)
					return tErrors::NoService;
				if (!arguments.empty() && arguments.back() != '\0')
					return tErrors::InvalidArgument;
				std::vector<std::string> args { "--host-call", cwd.empty() ? "/" : cwd };
				for (size_t start = 0; start < arguments.size(); )
				{
					const size_t end = arguments.find('\0', start);
					args.push_back(arguments.substr(start, end - start));
					start = end + 1;
				}
				auto session = std::make_unique<HostCallSession>();
				std::string why;
				if (!session->start(program, args, m_biosFlash, why))
					return tErrors::StartFailed;
				m_sessions[free] = std::move(session);
				return (i32)free;
			}

			// address..+size, if it is all RAM (not a ROM or another device's registers): else nullptr.
			const u8* HostCall::ram_span(u32 address, u32 size)
			{
				if ((address & data::AddressMask) < data::MemoryMapAddresses::Memory_Start)
					return nullptr;
				return m_memory.directSpan(address, size);
			}

			bool HostCall::is_ram(u32 size)
			{
				return ram_span(m_address, size) != nullptr;
			}

			i32 HostCall::command_send(HostCallSession& session)
			{
				if (m_size == 0)
					return tErrors::InvalidArgument;
				if (m_size > hostcall::MaxMessage)
					return tErrors::TooLong;
				if (!is_ram(m_size))
					return tErrors::BadAddress;
				const u8* data = m_memory.directSpan(m_address, m_size);
				return session.send(std::string(reinterpret_cast<const char*>(data), m_size)) ? 0 : tErrors::WouldBlock;
			}

			i32 HostCall::command_receive(HostCallSession& session)
			{
				const i32 size = session.nextSize();
				if (size < 0)
					return 0;
				if (size == 0)
					return tErrors::WouldBlock;
				if ((u32)size > m_size)
					return tErrors::TooLong;
				if (!is_ram((u32)size))
					return tErrors::BadAddress;
				const std::string message = session.take();
				std::memcpy(m_memory.writableSpan(m_address, (u32)size), message.data(), message.size());
				return size;
			}

			u32 HostCall::read_register(u32 reg)
			{
				switch (reg)
				{
					case tRegisters::ID: return IDValue;
					case tRegisters::Status: return m_services.empty() ? 0 : 1;
					case tRegisters::Command: return m_command;
					case tRegisters::Channel: return m_channel;
					case tRegisters::Address: return m_address;
					case tRegisters::Size: return m_size;
					case tRegisters::Result: return (u32)m_result;
					case tRegisters::Ready:
					case tRegisters::Writable:
					{
						u32 bits = 0;
						for (u32 i = 0; i < Channels; i++)
						{
							if (m_sessions[i] == nullptr)
								continue;
							if (reg == tRegisters::Ready ? m_sessions[i]->nextSize() != 0 : m_sessions[i]->canSend())
								bits |= 1u << i;
						}
						return bits;
					}
					case tRegisters::ChannelCount: return Channels;
					case tRegisters::MaxMessage: return hostcall::MaxMessage;
					default: return 0;
				}
			}

			i8 HostCall::read8(u32 addr)
			{
				if (!check_address(addr, 1, "read byte from"))
					return 0;
				return (i8)(read_register(addr & ~3u) >> ((3 - (addr & 3)) * 8));
			}

			i32 HostCall::read32(u32 addr)
			{
				if ((addr & 3) != 0)
					return IMemoryDevice::read32(addr);
				if (!check_address(addr, 4, "read word from"))
					return 0;
				return (i32)read_register(addr);
			}

			i8 HostCall::write8(u32 addr, i8 value)
			{
				// (words only: a byte of a register does nothing)
				check_write(addr, "write byte to");
				return value;
			}

			i32 HostCall::write32(u32 addr, i32 value)
			{
				if (!check_write(addr, "write word to") || !check_address(addr, 4, "write word to"))
					return 0;
				switch (addr)
				{
					case tRegisters::Channel: m_channel = (u32)value; break;
					case tRegisters::Address: m_address = (u32)value; break;
					case tRegisters::Size: m_size = (u32)value; break;
					case tRegisters::Command:
						m_command = (u32)value;
						m_result = run_command(m_command);
					break;
					default: break;		// (the others are read-only)
				}
				return value;
			}

			ostd::ByteStream* HostCall::getByteStream(void)
			{
				for (u32 reg = 0; reg + 4 <= m_image.size(); reg += 4)
					bytes::write32(m_image, reg, (i32)read_register(reg));
				return &m_image;
			}

			bool HostCall::check_address(u32 addr, u32 size, const char* what)
			{
				if (addr + size <= m_image.size())
					return true;
				data::ErrorHandler::pushError(data::ErrorCodes::HostCall_InvalidAddress, String("Attempting to ").add(what).add(" an invalid HostCall address: ").add(String::getHexStr(addr, true, 4)));
				return false;
			}

			bool HostCall::check_write(u32 addr, const char* what)
			{
				if (DragonRuntime::running().isSupervisor())
					return true;
				data::ErrorHandler::pushError(data::ErrorCodes::AccessViolation_SupervisorRequired, String("Attempting to ").add(what).add(" HostCall in user mode. Address: ").add(String::getHexStr(addr, true, 4)));
				return false;
			}
		}
	}
}
