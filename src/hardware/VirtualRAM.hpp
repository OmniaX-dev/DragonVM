#pragma once

#include "IMemoryDevice.hpp"

namespace dragon
{
	namespace hw
	{
		// The RAM. It is mapped remapped (address 0 is its first byte); the CPU's offset
		// register is added to every access, when offset addressing is enabled. Every access is
		// safe while other cores access it from threads of their own (bytes::load32...), and cas,
		// xchg and xadd are one step for all of them (atomic32).
		class VirtualRAM : public IMemoryDevice
		{
			public:
				VirtualRAM(void);
				// Allocates (and zeroes) `size` bytes.
				void init(u32 size);
				i8 read8(u32 addr) override;
				i16 read16(u32 addr) override;
				i32 read32(u32 addr) override;
				i8 write8(u32 addr, i8 value) override;
				i16 write16(u32 addr, i16 value) override;
				i32 write32(u32 addr, i32 value) override;

				inline u32 getSize(void) const { return cast<u32>(m_memory.size()); }
				// For the CPU's direct accesses (VirtualCPUMemory.hpp): the byte at a RAM address (with
				// the offset: see final_address), and a write's pages marked.
				inline i8* at(u32 a) { return m_memory.data() + a; }
				inline void written(u32 a, u32 n) { if (m_trackDirty) m_dirty.markRange(a, n); }
				ostd::ByteStream* getByteStream(void) override;
				inline u32 streamAddress(u32 addr) const override { return final_address(addr); }
				inline void syncByteStream(void) override { m_dirty.markAll(); }
				inline DirtyPageMap* getDirtyPages(void) override { return &m_dirty; }
				bool atomic32(u32 addr, eAtomic op, u32 a, u32 b, u32& old) override;
				// Whether writes mark their pages (the debugger's history needs it). Off while cores
				// run in threads of their own (marking isn't safe from several threads, and nobody
				// looks); on again, every page counts as written.
				void trackDirtyPages(bool on);

			private:
				u32 final_address(u32 addr) const;

			private:
				ostd::ByteStream m_memory;
				DirtyPageMap m_dirty;
				bool m_trackDirty { true };
		};
	}
}
