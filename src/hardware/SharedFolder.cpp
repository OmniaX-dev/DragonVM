#ifdef _WIN32
	#define _FILE_OFFSET_BITS 64		// (off_t, struct stat: files over 2 GiB too)
#endif
#include "SharedFolder.hpp"
#include "../runtime/DragonRuntime.hpp"
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <system_error>
#include <unistd.h>
#include <utime.h>

#ifndef O_BINARY		// (Windows only)
	#define O_BINARY 0
#endif
#ifndef O_CLOEXEC
	#define O_CLOEXEC 0
#endif
#ifndef O_NONBLOCK
	#define O_NONBLOCK 0
#endif
#ifndef O_NOFOLLOW
	#define O_NOFOLLOW 0
#endif

namespace dragon
{
	namespace hw
	{
		namespace interface
		{
			namespace fs = std::filesystem;

			// std::fs::OpenMode, std::fs::RenameFlags, std::fs::Attributes (libcore's system.ds).
			namespace OpenMode
			{
				static constexpr u32 Read = 0x01, Write = 0x02, Create = 0x04, Truncate = 0x08, Append = 0x10, Exclusive = 0x20;
			}
			static constexpr u32 RenameReplace = 0x01;
			static constexpr u32 AttributePermissions = 0x01, AttributeModified = 0x02;

			static i32 error_from(const std::error_code& error)
			{
				using E = SharedFolder::tErrors;
				const struct { std::errc host; i32 guest; } table[] = {
					{ std::errc::no_such_file_or_directory, E::NotFound }, { std::errc::file_exists, E::Exists },
					{ std::errc::no_space_on_device, E::NoSpace }, { std::errc::not_a_directory, E::NotDir },
					{ std::errc::is_a_directory, E::IsDir }, { std::errc::directory_not_empty, E::NotEmpty },
					{ std::errc::invalid_argument, E::Invalid }, { std::errc::file_too_large, E::TooBig },
					{ std::errc::filename_too_long, E::NameTooLong }, { std::errc::read_only_file_system, E::ReadOnly },
					{ std::errc::too_many_links, E::TooManyLinks }, { std::errc::permission_denied, E::NotPermitted },
					{ std::errc::operation_not_permitted, E::NotPermitted }, { std::errc::cross_device_link, E::CrossDevice },
					{ std::errc::too_many_files_open, E::TooMany }, { std::errc::too_many_files_open_in_system, E::TooMany },
					{ std::errc::device_or_resource_busy, E::Busy }, { std::errc::too_many_symbolic_link_levels, E::NotFound }
				};
				for (const auto& entry : table)
				{
					if (error == entry.host)
						return entry.guest;
				}
				return E::IOError;
			}
			static i32 error_from_errno(void) { return error_from(std::error_code(errno, std::generic_category())); }

			static void put16(std::vector<u8>& out, u32 value) { out.push_back(cast<u8>(value >> 8)); out.push_back(cast<u8>(value)); }
			static void put32(std::vector<u8>& out, u32 value) { put16(out, value >> 16); put16(out, value & 0xFFFF); }
			static u32 clamp32(u64 value) { return cast<u32>(std::min<u64>(value, 0xFFFFFFFF)); }
			static u32 seconds(i64 time) { return time < 0 ? 0 : clamp32(cast<u64>(time)); }

			SharedFolder::SharedFolder(MemoryMapper& memory) : m_memory(memory)
			{
				m_image.assign(data::MemoryMapAddresses::SharedFolder_End - data::MemoryMapAddresses::SharedFolder_Start + 1, 0x00);
			}

			SharedFolder::~SharedFolder(void) { reset(); }

			bool SharedFolder::share(const std::string& folder, bool writable)
			{
				unshare();
				std::error_code error;
				const fs::path root = fs::canonical(folder, error);
				if (error || !fs::is_directory(root, error))
					return false;
				m_root = root;
				m_writable = writable;
				return true;
			}

			void SharedFolder::unshare(void)
			{
				reset();
				m_root.clear();
				m_inodes.clear();
				m_writable = false;
			}

			void SharedFolder::reset(void)
			{
				for (auto& [number, open] : m_handles)
				{
					if (open.file >= 0)
						::close(open.file);
				}
				m_handles.clear();
				m_nextHandle = 1;
				m_command = m_path = m_path2 = m_handle = m_address = m_size = m_offset = m_flags = 0;
				m_result = 0;
			}

			// ---- Paths ----

			i32 SharedFolder::read_path(u32 address, std::string& out)
			{
				out.clear();
				while (true)
				{
					const u8* c = m_memory.directSpan(address + cast<u32>(out.size()), 1);
					if (c == nullptr)
						return tErrors::BadAddress;
					if (*c == 0)
						return 0;
					if (out.size() + 1 >= MaxPath)
						return tErrors::PathTooLong;
					out += cast<char>(*c);
				}
			}

			bool SharedFolder::is_inside(const fs::path& path) const
			{
				return std::mismatch(m_root.begin(), m_root.end(), path.begin(), path.end()).first == m_root.end();
			}

			i32 SharedFolder::locate(const std::string& path, bool follow, fs::path& out)
			{
				std::vector<std::string> names;
				for (size_t i = 0; i < path.size();)
				{
					const size_t end = std::min(path.find('/', i), path.size());
					const std::string name = path.substr(i, end - i);
					i = end + 1;
					if (name.empty())
						continue;
					if (name == "." || name == "..")
						return tErrors::Invalid;
					if (name.size() > MaxName)
						return tErrors::NameTooLong;
					#ifdef _WIN32
						if (name.find_first_of("\\:*?\"<>|") != std::string::npos)
							return tErrors::Invalid;
					#endif
					names.push_back(name);
				}
				out = m_root;
				if (names.empty())
					return 0;
				std::error_code error;
				for (size_t i = 0; i + 1 < names.size(); i++)
				{
					out /= names[i];
					if (fs::is_symlink(fs::symlink_status(out, error)))
						return tErrors::NotPermitted;
				}
				out = fs::canonical(out, error);
				if (error)
					return error_from(error);
				if (!is_inside(out))
					return tErrors::NotPermitted;
				if (!fs::is_directory(out, error))
					return tErrors::NotDir;
				out /= names.back();
				return follow ? follow_link(out) : 0;
			}

			i32 SharedFolder::follow_link(fs::path& path) const
			{
				std::error_code error;
				if (!fs::is_symlink(fs::symlink_status(path, error)))
					return 0;
				path = fs::canonical(path, error);
				if (error)
					return error_from(error);
				return !is_inside(path) || fs::is_directory(path, error) ? tErrors::NotPermitted : 0;
			}

			i32 SharedFolder::locate(u32 address, bool follow, fs::path& out)
			{
				std::string path;
				const i32 result = read_path(address, path);
				return result < 0 ? result : locate(path, follow, out);
			}

			// ---- What is known of a file ----

			// The guest's inode numbers have 32 bits, the host's may need more. Two names of one file
			// have the same number, as long as the machine runs.
			u32 SharedFolder::inode_number(const std::string& identity)
			{
				return m_inodes.try_emplace(identity, cast<u32>(m_inodes.size()) + 1).first->second;
			}

			template<typename S> static void fill_info(const S& s, SharedFolder::eType& type, u64& size, u32& links, u32& permissions, u32& created, u32& modified, u32& changed)
			{
				using T = SharedFolder::eType;
				type = (S_ISREG(s.st_mode) ? T::File : S_ISDIR(s.st_mode) ? T::Directory : T::Device);
				size = (type == T::File ? cast<u64>(s.st_size) : 0);
				links = cast<u32>(s.st_nlink);
				permissions = cast<u32>(s.st_mode) & 0777;
				modified = seconds(s.st_mtime);
				changed = seconds(s.st_ctime);
				created = std::min(modified, changed);
			}

			i32 SharedFolder::get_info(const fs::path& path, tInfo& out)
			{
				struct stat s;
				if (::stat(path.string().c_str(), &s) != 0)
					return error_from_errno();
				fill_info(s, out.type, out.size, out.links, out.permissions, out.created, out.modified, out.changed);
				#ifdef _WIN32
					out.inode = inode_number(path.string());
				#else
					out.inode = inode_number(std::to_string(s.st_dev) + ":" + std::to_string(s.st_ino));
				#endif
				return 0;
			}

			i32 SharedFolder::get_info(int file, tInfo& out)
			{
				struct stat s;
				if (::fstat(file, &s) != 0)
					return error_from_errno();
				const u32 inode = out.inode;
				fill_info(s, out.type, out.size, out.links, out.permissions, out.created, out.modified, out.changed);
				out.inode = inode;		// (the one it was opened with)
				return 0;
			}

			// bytes into the guest's memory, at Address (RAM only).
			i32 SharedFolder::store(const std::vector<u8>& bytes)
			{
				if (bytes.empty())
					return 0;
				const u32 size = cast<u32>(bytes.size());
				if ((m_address & data::AddressMask) < data::MemoryMapAddresses::Memory_Start || m_memory.directSpan(m_address, size) == nullptr)
					return tErrors::BadAddress;
				std::memcpy(m_memory.writableSpan(m_address, size), bytes.data(), size);
				return 0;
			}

			i32 SharedFolder::store_info(const tInfo& info)
			{
				std::vector<u8> out;
				put32(out, info.inode);
				out.push_back(cast<u8>(info.type));
				out.insert(out.end(), 3, 0);
				put32(out, cast<u32>(std::min<u64>(info.size, MaxFileSize)));
				put16(out, std::min<u32>(info.links, 0xFFFF));
				put16(out, info.permissions);
				put32(out, 0);							// uid, gid
				put32(out, info.created);
				put32(out, info.modified);
				put32(out, info.changed);
				return store(out);
			}

			// ---- Commands ----

			SharedFolder::tHandle* SharedFolder::handle(void)
			{
				const auto it = m_handles.find(m_handle);
				return it == m_handles.end() ? nullptr : &it->second;
			}

			i32 SharedFolder::add_handle(tHandle&& handle)
			{
				const u32 number = m_nextHandle++;
				if (m_nextHandle > MaxFileSize)
					m_nextHandle = 1;
				m_handles[number] = std::move(handle);
				return cast<i32>(number);
			}

			i32 SharedFolder::run_command(u32 command)
			{
				if (!isConnected())
					return tErrors::NotConnected;
				switch (command)
				{
					case tCommands::Stat: return command_stat();
					case tCommands::Open: return command_open();
					case tCommands::OpenDir: return command_open_dir();
					case tCommands::Close: return command_close();
					case tCommands::Read: return command_read();
					case tCommands::Write: return command_write();
					case tCommands::Truncate: return command_truncate();
					case tCommands::StatHandle: return command_stat_handle();
					case tCommands::ReadDir: return command_read_dir();
					case tCommands::StatFs: return command_stat_fs();
					default: break;
				}
				if (command < tCommands::MakeDir || command > tCommands::SetAttributes)
					return tErrors::InvalidArgument;
				if (!m_writable)
					return tErrors::ReadOnly;
				switch (command)
				{
					case tCommands::MakeDir: return command_make_dir();
					case tCommands::Remove: return command_remove();
					case tCommands::Rename: return command_rename();
					case tCommands::Link: return command_link();
					default: return command_set_attributes();
				}
			}

			i32 SharedFolder::command_stat(void)
			{
				fs::path path;
				tInfo info;
				i32 result = locate(m_path, true, path);
				if (result >= 0)
					result = get_info(path, info);
				return result < 0 ? result : store_info(info);
			}

			i32 SharedFolder::command_open(void)
			{
				using namespace OpenMode;
				if ((m_flags & (Read | Write)) == 0 || ((m_flags & (Create | Truncate | Append)) != 0 && (m_flags & Write) == 0))
					return tErrors::BadMode;
				if ((m_flags & Write) != 0 && !m_writable)
					return tErrors::ReadOnly;
				if (m_handles.size() >= MaxHandles)
					return tErrors::TooMany;
				fs::path path;
				i32 result = locate(m_path, true, path);
				if (result < 0)
					return result;
				tHandle open;
				result = get_info(path, open.info);
				if (result >= 0)
				{
					if ((m_flags & Create) != 0 && (m_flags & Exclusive) != 0)
						return tErrors::Exists;
					if (open.info.type == eType::Directory)
						return tErrors::IsDir;
					if (open.info.type != eType::File)
						return tErrors::NotSupported;		// (a pipe, a device: opening one could wait forever)
					if (open.info.size > MaxFileSize && (m_flags & Truncate) == 0)
						return tErrors::TooBig;
				}
				else if (result != tErrors::NotFound || (m_flags & Create) == 0)
					return result;
				int flags = O_BINARY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW | ((m_flags & Write) == 0 ? O_RDONLY : (m_flags & Read) == 0 ? O_WRONLY : O_RDWR);
				flags |= ((m_flags & Create) != 0 ? O_CREAT : 0) | ((m_flags & Truncate) != 0 ? O_TRUNC : 0);
				open.file = ::open(path.string().c_str(), flags, 0666);		// (the host's umask decides)
				if (open.file < 0)
					return error_from_errno();
				if (result < 0)
					result = get_info(path, open.info);
				if (result < 0)
				{
					::close(open.file);
					return result;
				}
				return add_handle(std::move(open));
			}

			// Left out: the names the guest can't have (longer than MaxName), and the links that locate doesn't
			// follow.
			i32 SharedFolder::command_open_dir(void)
			{
				if (m_handles.size() >= MaxHandles)
					return tErrors::TooMany;
				fs::path path;
				tHandle open;
				i32 result = locate(m_path, true, path);
				if (result >= 0)
					result = get_info(path, open.info);
				if (result < 0)
					return result;
				if (open.info.type != eType::Directory)
					return tErrors::NotDir;
				std::error_code error;
				fs::directory_iterator it(path, error);
				for (; !error && it != fs::directory_iterator(); it.increment(error))
				{
					tEntry entry;
					entry.name = it->path().filename().string();
					if (entry.name.empty() || entry.name.size() > MaxName)
						continue;
					fs::path target = it->path();
					if (follow_link(target) < 0)
						continue;
					if (get_info(it->path(), entry.info) >= 0)
						open.entries.push_back(std::move(entry));
				}
				if (error)
					return error_from(error);
				std::sort(open.entries.begin(), open.entries.end(), [](const tEntry& a, const tEntry& b) { return a.name < b.name; });
				return add_handle(std::move(open));
			}

			i32 SharedFolder::command_close(void)
			{
				tHandle* open = handle();
				if (open == nullptr)
					return tErrors::BadHandle;
				const bool failed = (open->file >= 0 && ::close(open->file) != 0);
				m_handles.erase(m_handle);
				return failed ? error_from_errno() : 0;
			}

			i32 SharedFolder::command_read(void)
			{
				tHandle* open = handle();
				if (open == nullptr)
					return tErrors::BadHandle;
				if (open->file < 0)
					return tErrors::IsDir;
				// (no more than there is: the guest may ask for a whole big buffer)
				const i32 result = get_info(open->file, open->info);
				if (result < 0)
					return result;
				if (m_offset >= open->info.size || m_size == 0)
					return 0;
				const u32 wanted = cast<u32>(std::min<u64>(m_size, open->info.size - m_offset));
				if (m_memory.directSpan(m_address, wanted) == nullptr)
					return tErrors::BadAddress;
				std::vector<u8> bytes(wanted);
				if (::lseek(open->file, cast<off_t>(m_offset), SEEK_SET) < 0)
					return error_from_errno();
				size_t done = 0;
				while (done < bytes.size())
				{
					const auto count = ::read(open->file, bytes.data() + done, bytes.size() - done);
					if (count < 0 && errno == EINTR)
						continue;
					if (count < 0)
						return error_from_errno();
					if (count == 0)
						break;
					done += cast<size_t>(count);
				}
				bytes.resize(done);
				const i32 stored = store(bytes);
				return stored < 0 ? stored : cast<i32>(done);
			}

			i32 SharedFolder::command_write(void)
			{
				tHandle* open = handle();
				if (open == nullptr)
					return tErrors::BadHandle;
				if (open->file < 0)
					return tErrors::IsDir;
				if (m_size == 0)
					return 0;
				if (cast<u64>(m_offset) + m_size > MaxFileSize)
					return tErrors::TooBig;
				const u8* bytes = m_memory.directSpan(m_address, m_size);
				if (bytes == nullptr)
					return tErrors::BadAddress;
				if (::lseek(open->file, cast<off_t>(m_offset), SEEK_SET) < 0)
					return error_from_errno();
				size_t done = 0;
				while (done < m_size)
				{
					const auto count = ::write(open->file, bytes + done, m_size - done);
					if (count < 0 && errno == EINTR)
						continue;
					if (count <= 0)
						return done > 0 ? cast<i32>(done) : count == 0 ? tErrors::NoSpace : error_from_errno();
					done += cast<size_t>(count);
				}
				return cast<i32>(done);
			}

			i32 SharedFolder::command_truncate(void)
			{
				tHandle* open = handle();
				if (open == nullptr)
					return tErrors::BadHandle;
				if (open->file < 0)
					return tErrors::IsDir;
				if (m_size > MaxFileSize)
					return tErrors::TooBig;
				return ::ftruncate(open->file, cast<off_t>(m_size)) != 0 ? error_from_errno() : 0;
			}

			i32 SharedFolder::command_stat_handle(void)
			{
				tHandle* open = handle();
				if (open == nullptr)
					return tErrors::BadHandle;
				const i32 result = (open->file < 0 ? 0 : get_info(open->file, open->info));
				return result < 0 ? result : store_info(open->info);
			}

			i32 SharedFolder::command_read_dir(void)
			{
				tHandle* open = handle();
				if (open == nullptr)
					return tErrors::BadHandle;
				if (open->file >= 0)
					return tErrors::NotDir;
				if (m_offset >= open->entries.size())
					return 0;
				const tEntry& entry = open->entries[m_offset];
				std::vector<u8> out(entry.name.begin(), entry.name.end());
				out.resize(MaxName + 1, 0);
				out.push_back(cast<u8>(entry.info.type));		// (the guest's structs are packed)
				put32(out, entry.info.inode);
				put32(out, cast<u32>(std::min<u64>(entry.info.size, MaxFileSize)));
				const i32 result = store(out);
				return result < 0 ? result : 1;
			}

			i32 SharedFolder::command_make_dir(void)
			{
				fs::path path;
				const i32 result = locate(m_path, false, path);
				if (result < 0)
					return result;
				std::error_code error;
				if (fs::exists(fs::symlink_status(path, error)))
					return tErrors::Exists;
				if (!fs::create_directory(path, error) || error)
					return error ? error_from(error) : tErrors::Exists;
				if ((m_flags & 0777) != 0755)
					fs::permissions(path, cast<fs::perms>(m_flags & 0777), error);
				return 0;
			}

			i32 SharedFolder::command_remove(void)
			{
				fs::path path;
				const i32 result = locate(m_path, false, path);		// (of a link: the link, not what it leads to)
				if (result < 0)
					return result;
				if (path == m_root)
					return tErrors::Busy;
				std::error_code error;
				if (!fs::remove(path, error))
					return error ? error_from(error) : tErrors::NotFound;
				return 0;
			}

			i32 SharedFolder::command_rename(void)
			{
				fs::path from, to;
				i32 result = locate(m_path, false, from);
				if (result >= 0)
					result = locate(m_path2, false, to);
				if (result < 0)
					return result;
				if (from == m_root || to == m_root)
					return tErrors::Busy;
				std::error_code error;
				const fs::file_status source = fs::symlink_status(from, error), target = fs::symlink_status(to, error);
				if (!fs::exists(source))
					return tErrors::NotFound;
				if (fs::exists(target))
				{
					if ((m_flags & RenameReplace) == 0)
						return tErrors::Exists;
					if (fs::is_directory(target))
						return tErrors::IsDir;
					if (fs::is_directory(source))
						return tErrors::NotDir;
				}
				fs::rename(from, to, error);
				return error ? error_from(error) : 0;
			}

			i32 SharedFolder::command_link(void)
			{
				fs::path existing, path;
				i32 result = locate(m_path, true, existing);
				if (result >= 0)
					result = locate(m_path2, false, path);
				if (result < 0)
					return result;
				std::error_code error;
				if (fs::is_directory(existing, error))
					return tErrors::IsDir;
				fs::create_hard_link(existing, path, error);
				return error ? error_from(error) : 0;
			}

			i32 SharedFolder::command_set_attributes(void)
			{
				if ((m_flags & ~(AttributePermissions | AttributeModified)) != 0)
					return tErrors::InvalidArgument;
				fs::path path;
				tInfo info;
				i32 result = locate(m_path, true, path);
				if (result >= 0)
					result = get_info(path, info);
				if (result < 0)
					return result;
				if ((m_flags & AttributePermissions) != 0)
				{
					std::error_code error;
					fs::permissions(path, cast<fs::perms>(m_size & 0777), error);		// (never set-user-id and the like)
					if (error)
						return error_from(error);
				}
				if ((m_flags & AttributeModified) != 0)
				{
					struct utimbuf times;
					times.actime = times.modtime = cast<time_t>(m_offset);
					if (::utime(path.string().c_str(), &times) != 0)
						return error_from_errno();
				}
				return 0;
			}

			i32 SharedFolder::command_stat_fs(void)
			{
				std::error_code error;
				const fs::space_info space = fs::space(m_root, error);
				if (error)
					return error_from(error);
				const std::string name = m_root.filename().string();
				std::vector<u8> out(name.begin(), name.begin() + cast<std::ptrdiff_t>(std::min<size_t>(name.size(), 16)));
				out.resize(17, 0);
				out.push_back(m_writable ? 0 : 1);
				out.resize(20, 0);
				put32(out, 4096);
				put32(out, clamp32(space.capacity));		// (4 GiB is the most it can say)
				put32(out, clamp32(space.available));
				put32(out, 0xFFFFFFFF);						// how many more files fit: not known
				return store(out);
			}

			// ---- Registers ----

			u32 SharedFolder::read_register(u32 reg)
			{
				switch (reg)
				{
					case tRegisters::ID: return IDValue;
					case tRegisters::Status: return isConnected() ? tStatus::Connected | (m_writable ? 0 : tStatus::ReadOnly) : 0;
					case tRegisters::Command: return m_command;
					case tRegisters::Path: return m_path;
					case tRegisters::Path2: return m_path2;
					case tRegisters::Handle: return m_handle;
					case tRegisters::Address: return m_address;
					case tRegisters::Size: return m_size;
					case tRegisters::Offset: return m_offset;
					case tRegisters::Flags: return m_flags;
					case tRegisters::Result: return cast<u32>(m_result);
					default: return 0;
				}
			}

			i8 SharedFolder::read8(u32 addr)
			{
				if (!check_address(addr, 1, "read byte from"))
					return 0;
				return cast<i8>(read_register(addr & ~3u) >> ((3 - (addr & 3)) * 8));
			}

			i32 SharedFolder::read32(u32 addr)
			{
				if ((addr & 3) != 0)
					return IMemoryDevice::read32(addr);
				if (!check_address(addr, 4, "read word from"))
					return 0;
				return cast<i32>(read_register(addr));
			}

			i8 SharedFolder::write8(u32 addr, i8 value)
			{
				// (words only: a byte of a register does nothing)
				check_write(addr, "write byte to");
				return value;
			}

			i32 SharedFolder::write32(u32 addr, i32 value)
			{
				if (!check_write(addr, "write word to") || !check_address(addr, 4, "write word to"))
					return 0;
				switch (addr)
				{
					case tRegisters::Path: m_path = cast<u32>(value); break;
					case tRegisters::Path2: m_path2 = cast<u32>(value); break;
					case tRegisters::Handle: m_handle = cast<u32>(value); break;
					case tRegisters::Address: m_address = cast<u32>(value); break;
					case tRegisters::Size: m_size = cast<u32>(value); break;
					case tRegisters::Offset: m_offset = cast<u32>(value); break;
					case tRegisters::Flags: m_flags = cast<u32>(value); break;
					case tRegisters::Command:
						m_command = cast<u32>(value);
						m_result = run_command(m_command);
					break;
					default: break;		// (the others are read-only)
				}
				return value;
			}

			ostd::ByteStream* SharedFolder::getByteStream(void)
			{
				for (u32 reg = 0; reg + 4 <= m_image.size(); reg += 4)
					bytes::write32(m_image, reg, cast<i32>(read_register(reg)));
				return &m_image;
			}

			bool SharedFolder::check_address(u32 addr, u32 size, const char* what)
			{
				if (addr + size <= m_image.size())
					return true;
				data::ErrorHandler::pushError(data::ErrorCodes::SharedFolder_InvalidAddress, String("Attempting to ").add(what).add(" an invalid SharedFolder address: ").add(String::getHexStr(addr, true, 4)));
				return false;
			}

			bool SharedFolder::check_write(u32 addr, const char* what)
			{
				if (DragonRuntime::running().isSupervisor())
					return true;
				data::ErrorHandler::pushError(data::ErrorCodes::AccessViolation_SupervisorRequired, String("Attempting to ").add(what).add(" SharedFolder in user mode. Address: ").add(String::getHexStr(addr, true, 4)));
				return false;
			}
		}
	}
}
