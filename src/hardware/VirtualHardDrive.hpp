#pragma once

#include <fstream>
#include <functional>
#include <ostd/string/String.hpp>

namespace dragon
{
	namespace hw
	{
		class VirtualHardDrive
		{
			// Called for every byte written to any drive, with its old and new value (the
			// debugger journals them, to undo the writes when going back in time).
			public: using WriteListener = std::function<void(VirtualHardDrive& drive, u32 addr, u8 oldValue, u8 newValue)>;
			public:
				inline VirtualHardDrive(void) { m_initialized = false; }
				inline VirtualHardDrive(const String& dataFilePath, bool readOnly = false) { init(dataFilePath, readOnly); }
				// readOnly: as a CD, nothing ever writes to the file (which may be one that can't be written).
				void init(const String& dataFilePath, bool readOnly = false);

				bool read(u32 addr, u32 size, ostd::ByteStream& outData);
				bool write(u32 addr, i8 value);
				void bufferedWrite(i8 value);
				bool writeBuffer(u32 addr);

				// Bulk access (the Disk Manager): readBlock() is a plain read, writeBlock()
				// notifies the write listener for every byte, like write().
				bool readBlock(u32 addr, u32 size, u8* outData);
				bool writeBlock(u32 addr, u32 size, const u8* data);

				void unmount(void);
				// Writes a byte without notifying the write listener.
				bool restoreByte(u32 addr, u8 value);

				inline static void setWriteListener(WriteListener listener) { s_writeListener = std::move(listener); }

				inline bool isInitialized(void) const { return m_initialized; }
				inline bool isReadOnly(void) const { return m_readOnly; }
				inline u64 getSize(void) const { return m_fileSize; };
				inline bool isSame(VirtualHardDrive& vhdd) { return m_diskID == vhdd.m_diskID; }
				// Grows with every write (by the machine, the debugger or restoreByte()):
				// a copy of the content is stale when it changed.
				inline u64 getWriteCount(void) const { return m_writeCount; }

			private:
				std::fstream m_dataFile;
				bool m_initialized { false };
				bool m_readOnly { false };
				u64 m_fileSize { 0 };
				ostd::ByteStream m_writeBuffer;
				u32 m_diskID { 0 };
				u64 m_writeCount { 0 };

				inline static u32 s_nextDiskID = 0;
				inline static WriteListener s_writeListener { nullptr };
		};
	}
}
