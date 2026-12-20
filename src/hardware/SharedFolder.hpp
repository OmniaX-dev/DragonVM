#pragma once

#include "IMemoryDevice.hpp"
#include "../tools/GlobalData.hpp"
#include <filesystem>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace dragon
{
	namespace hw
	{
		class MemoryMapper;

		namespace interface
		{
			// A folder of the host (the machine file's shared_folder), for the guest to use as a file
			// system: the commands are a kernel's file system calls (open, read, list, ...), and the
			// host's own files answer them. Nothing is copied ahead or kept. Registers: big endian
			// words, writable in supervisor mode only; see other/info/dragon.html#vm-shared.
			//
			// The guest only reaches what is in the folder: paths have no ".." (the kernel takes them
			// out), and a link that leads out of it isn't followed. Nor is any link to a directory: the guest
			// doesn't know links, and its "rm -r" would empty the real one, its "cp -r" could go in circles.
			//
			// Every command is done when the write to Command returns.
			class SharedFolder : public IMemoryDevice
			{
				public: struct tRegisters
				{
					inline static constexpr u32 ID = 0x00;			// read-only: IDValue
					inline static constexpr u32 Status = 0x04;		// read-only: tStatus
					inline static constexpr u32 Command = 0x08;		// writing it runs a tCommands
					inline static constexpr u32 Path = 0x0C;		// the command's parameters (Path, Path2: addresses of
					inline static constexpr u32 Path2 = 0x10;		// 0 terminated texts, "/" is the folder) ...
					inline static constexpr u32 Handle = 0x14;
					inline static constexpr u32 Address = 0x18;
					inline static constexpr u32 Size = 0x1C;
					inline static constexpr u32 Offset = 0x20;
					inline static constexpr u32 Flags = 0x24;
					inline static constexpr u32 Result = 0x28;		// read-only: ... and result (< 0: tErrors)
				};
				public: struct tStatus
				{
					inline static constexpr u32 Connected = 1 << 0;	// there is a folder
					inline static constexpr u32 ReadOnly = 1 << 1;
				};
				public: struct tCommands
				{
					inline static constexpr u32 Stat = 1;			// Path, Address: a std::fs::FileInfo -> 0
					inline static constexpr u32 Open = 2;			// Path, Flags: std::fs::OpenMode -> a handle
					inline static constexpr u32 OpenDir = 3;		// Path -> a handle (the names as they are now)
					inline static constexpr u32 Close = 4;			// Handle -> 0
					inline static constexpr u32 Read = 5;			// Handle, Address, Size, Offset -> the bytes read (0: the end)
					inline static constexpr u32 Write = 6;			// Handle, Address, Size, Offset -> the bytes written
					inline static constexpr u32 Truncate = 7;		// Handle, Size -> 0
					inline static constexpr u32 StatHandle = 8;		// Handle, Address: a std::fs::FileInfo -> 0
					inline static constexpr u32 ReadDir = 9;		// Handle, Offset: which one, Address: a std::fs::DirEntry -> 1, or 0 past the last
					inline static constexpr u32 MakeDir = 10;		// Path, Flags: permissions -> 0
					inline static constexpr u32 Remove = 11;		// Path (a file, or an empty directory) -> 0
					inline static constexpr u32 Rename = 12;		// Path, Path2, Flags: std::fs::RenameFlags -> 0
					inline static constexpr u32 Link = 13;			// Path, Path2: the new name -> 0
					inline static constexpr u32 SetAttributes = 14;	// Path, Flags: std::fs::Attributes, Size: permissions, Offset: Unix time -> 0
					inline static constexpr u32 StatFs = 15;		// Address: a std::fs::FsInfo -> 0
				};
				// libcore's codes (errors.ds).
				public: struct tErrors
				{
					inline static constexpr i32 NotFound = -1;
					inline static constexpr i32 Exists = -2;
					inline static constexpr i32 NoSpace = -3;
					inline static constexpr i32 NotDir = -4;
					inline static constexpr i32 IsDir = -5;
					inline static constexpr i32 NotEmpty = -6;
					inline static constexpr i32 Invalid = -7;
					inline static constexpr i32 IOError = -8;
					inline static constexpr i32 TooBig = -10;
					inline static constexpr i32 NameTooLong = -11;
					inline static constexpr i32 ReadOnly = -12;
					inline static constexpr i32 TooManyLinks = -14;
					inline static constexpr i32 PathTooLong = -39;
					inline static constexpr i32 BadMode = -40;
					inline static constexpr i32 Busy = -41;
					inline static constexpr i32 NotSupported = -42;
					inline static constexpr i32 NotConnected = -43;
					inline static constexpr i32 CrossDevice = -45;
					inline static constexpr i32 InvalidArgument = -66;
					inline static constexpr i32 BadAddress = -67;
					inline static constexpr i32 BadHandle = -68;
					inline static constexpr i32 TooMany = -69;
					inline static constexpr i32 NotPermitted = -99;
				};
				// (std::fs::FileTypes)
				public: enum class eType : u8 { None = 0, File = 1, Directory = 2, Device = 3 };

				public:
					inline static constexpr u32 IDValue = 0x53484630;		// "SHF0"
					inline static constexpr u32 MaxName = 56;
					inline static constexpr u32 MaxPath = 256;				// with its 0
					inline static constexpr u32 MaxHandles = 256;
					inline static constexpr u32 MaxFileSize = 0x7FFFFFFF;	// (a size is an i32 in DragonOS's calls)

				public:
					SharedFolder(MemoryMapper& memory);
					~SharedFolder(void) override;

					// The folder from now on. false: it isn't there (or isn't a folder), and nothing is shared.
					bool share(const std::string& folder, bool writable);
					void unshare(void);
					// Power-on state: everything closed. The folder stays.
					void reset(void);
					inline bool isConnected(void) const { return !m_root.empty(); }
					inline bool isWritable(void) const { return m_writable; }
					inline const std::filesystem::path& getFolder(void) const { return m_root; }

					i8 read8(u32 addr) override;
					i32 read32(u32 addr) override;
					i8 write8(u32 addr, i8 value) override;
					i32 write32(u32 addr, i32 value) override;
					// A copy of the registers as they are now, for the debugger's views.
					ostd::ByteStream* getByteStream(void) override;

				private:
					struct tInfo
					{
						eType type { eType::None };
						u32 inode { 0 };
						u64 size { 0 };
						u32 links { 0 };
						u32 permissions { 0 };
						u32 created { 0 };
						u32 modified { 0 };
						u32 changed { 0 };
					};
					struct tEntry
					{
						std::string name;
						tInfo info;
					};
					struct tHandle
					{
						int file { -1 };				// -1: a directory
						std::vector<tEntry> entries;
						tInfo info;						// (a directory's, when it was opened)
					};

				private:
					u32 read_register(u32 reg);
					bool check_address(u32 addr, u32 size, const char* what);
					bool check_write(u32 addr, const char* what);
					i32 run_command(u32 command);
					i32 command_stat(void);
					i32 command_open(void);
					i32 command_open_dir(void);
					i32 command_close(void);
					i32 command_read(void);
					i32 command_write(void);
					i32 command_truncate(void);
					i32 command_stat_handle(void);
					i32 command_read_dir(void);
					i32 command_make_dir(void);
					i32 command_remove(void);
					i32 command_rename(void);
					i32 command_link(void);
					i32 command_set_attributes(void);
					i32 command_stat_fs(void);

					// The text at address, as the guest's path: 0, or an error.
					i32 read_path(u32 address, std::string& out);
					// Where path is on the host: 0, or an error (also when it's out of the folder). Only its
					// directory has to exist. follow: a link is what it leads to, not itself.
					i32 locate(const std::string& path, bool follow, std::filesystem::path& out);
					i32 locate(u32 address, bool follow, std::filesystem::path& out);
					// path: what it leads to, if it's a link (NotPermitted: one that isn't followed).
					i32 follow_link(std::filesystem::path& path) const;
					bool is_inside(const std::filesystem::path& path) const;
					i32 get_info(const std::filesystem::path& path, tInfo& out);
					i32 get_info(int file, tInfo& out);
					u32 inode_number(const std::string& identity);
					i32 store_info(const tInfo& info);
					i32 store(const std::vector<u8>& bytes);
					tHandle* handle(void);
					i32 add_handle(tHandle&& handle);

				private:
					MemoryMapper& m_memory;
					std::filesystem::path m_root;		// (without links in it; empty: none)
					bool m_writable { false };
					std::map<u32, tHandle> m_handles;
					u32 m_nextHandle { 1 };
					std::unordered_map<std::string, u32> m_inodes;		// the host's files, numbered as they are seen
					u32 m_command { 0 };
					u32 m_path { 0 };
					u32 m_path2 { 0 };
					u32 m_handle { 0 };
					u32 m_address { 0 };
					u32 m_size { 0 };
					u32 m_offset { 0 };
					u32 m_flags { 0 };
					i32 m_result { 0 };
					ostd::ByteStream m_image;
			};
		}
	}
}
