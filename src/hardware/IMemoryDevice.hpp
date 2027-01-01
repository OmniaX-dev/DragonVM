#pragma once

#include <ostd/data/Object.hpp>
#include <vector>
#include <bit>
#include <fstream>

namespace dragon
{
	namespace hw
	{
		// Pages of a device's memory written since the last clear() (the debugger's history
		// diffs only these, instead of the whole RAM, every cycle).
		class DirtyPageMap
		{
			public:
				inline static constexpr u32 PageShift = 8;	// 256-byte pages
				inline static constexpr u32 PageSize = 1u << PageShift;

			public:
				inline void resize(u64 bytes)
				{
					m_pageCount = cast<u32>((bytes + PageSize - 1) >> PageShift);
					m_bits.assign((m_pageCount + 63) / 64, ~0ull);
					m_any = true;
				}
				inline void mark(u64 address)
				{
					const u64 page = address >> PageShift;
					if (page >= m_pageCount) return;
					m_bits[page >> 6] |= (1ull << (page & 63));
					m_any = true;
				}
				inline void markRange(u64 address, u64 size)
				{
					if (size == 0) return;
					for (u64 page = address >> PageShift; page <= ((address + size - 1) >> PageShift) && page < m_pageCount; page++)
						m_bits[page >> 6] |= (1ull << (page & 63));
					m_any = true;
				}
				inline void markAll(void) { for (auto& word : m_bits) word = ~0ull; m_any = true; }
				inline void clear(void) { if (!m_any) return; for (auto& word : m_bits) word = 0; m_any = false; }
				inline bool any(void) const { return m_any; }
				inline u32 getPageCount(void) const { return m_pageCount; }
				// Calls f(firstByte, byteCount) for every run of dirty pages, in address order.
				template<typename F> inline void forEachRun(F&& f) const
				{
					if (!m_any) return;
					u32 page = 0;
					while (page < m_pageCount)
					{
						const u64 word = m_bits[page >> 6] >> (page & 63);
						if (word == 0) { page = (page | 63) + 1; continue; }
						if ((word & 1) == 0) { page += cast<u32>(__builtin_ctzll(word)); continue; }
						const u32 start = page;
						while (page < m_pageCount && (m_bits[page >> 6] & (1ull << (page & 63))) != 0)
							page++;
						f(cast<u64>(start) << PageShift, cast<u64>(page - start) << PageShift);
					}
				}

			private:
				std::vector<u64> m_bits;
				u32 m_pageCount { 0 };
				bool m_any { true };
		};

		// What an atomic instruction does to a word (cas, xchg, xadd): see MemoryMapper::atomic32.
		enum class eAtomic { CompareExchange = 0, Exchange, Add };

		// A device on the memory bus. Addresses are relative to the device's region if the
		// region is remapped, absolute otherwise. Values are big endian; read16() / read32() and
		// write16() / write32() default to byte accesses.
		class IMemoryDevice : public ostd::Object
		{
			public:
				virtual i8 read8(u32 addr) = 0;
				virtual i8 write8(u32 addr, i8 value) = 0;
				inline virtual i16 read16(u32 addr)
				{
					return cast<i16>((cast<u16>(cast<u8>(read8(addr))) << 8) | cast<u16>(cast<u8>(read8(addr + 1))));
				}
				inline virtual i16 write16(u32 addr, i16 value)
				{
					const u16 v = cast<u16>(value);
					write8(addr, cast<i8>(v >> 8));
					write8(addr + 1, cast<i8>(v));
					return value;
				}
				inline virtual i32 read32(u32 addr)
				{
					return cast<i32>((cast<u32>(cast<u8>(read8(addr))) << 24)
								   | (cast<u32>(cast<u8>(read8(addr + 1))) << 16)
								   | (cast<u32>(cast<u8>(read8(addr + 2))) << 8)
								   |  cast<u32>(cast<u8>(read8(addr + 3))));
				}
				inline virtual i32 write32(u32 addr, i32 value)
				{
					const u32 v = cast<u32>(value);
					write8(addr, cast<i8>(v >> 24));
					write8(addr + 1, cast<i8>(v >> 16));
					write8(addr + 2, cast<i8>(v >> 8));
					write8(addr + 3, cast<i8>(v));
					return value;
				}
				virtual inline ostd::ByteStream* getByteStream(void) = 0;
				// Where the device's address addr is in its ByteStream (devices that translate
				// their addresses, like the RAM with the CPU's offset, override it).
				inline virtual u32 streamAddress(u32 addr) const { return addr; }
				// Called after the ByteStream returned by getByteStream() was modified from the
				// outside (e.g. by the debugger): devices with state derived from it update it.
				inline virtual void syncByteStream(void) {  }
				// Devices with a big memory track the pages written (nullptr: not tracked).
				inline virtual DirtyPageMap* getDirtyPages(void) { return nullptr; }
				// The atomic instructions on the word at addr, for devices that can do them as one
				// step (the RAM): see MemoryMapper::atomic32. False: the device can't (the memory map
				// then reads and writes the word under the device lock).
				inline virtual bool atomic32(u32 addr, eAtomic op, u32 a, u32 b, u32& old) { (void)addr; (void)op; (void)a; (void)b; (void)old; return false; }
		};

		// Helpers for devices backed by a ByteStream (big endian, bounds checked).
		namespace bytes
		{
			inline bool read16(const ostd::ByteStream& data, u64 addr, i16& out)
			{
				if (addr + 2 > data.size()) return false;
				out = cast<i16>((cast<u16>(cast<u8>(data[addr])) << 8) | cast<u16>(cast<u8>(data[addr + 1])));
				return true;
			}
			inline bool write16(ostd::ByteStream& data, u64 addr, i16 value)
			{
				if (addr + 2 > data.size()) return false;
				data[addr] = cast<i8>(cast<u16>(value) >> 8);
				data[addr + 1] = cast<i8>(value);
				return true;
			}
			inline bool read32(const ostd::ByteStream& data, u64 addr, i32& out)
			{
				if (addr + 4 > data.size()) return false;
				out = cast<i32>((cast<u32>(cast<u8>(data[addr])) << 24) | (cast<u32>(cast<u8>(data[addr + 1])) << 16)
							  | (cast<u32>(cast<u8>(data[addr + 2])) << 8) | cast<u32>(cast<u8>(data[addr + 3])));
				return true;
			}
			inline bool write32(ostd::ByteStream& data, u64 addr, i32 value)
			{
				if (addr + 4 > data.size()) return false;
				const u32 v = cast<u32>(value);
				data[addr] = cast<i8>(v >> 24);
				data[addr + 1] = cast<i8>(v >> 16);
				data[addr + 2] = cast<i8>(v >> 8);
				data[addr + 3] = cast<i8>(v);
				return true;
			}

			// The same bytes, read and written while other threads may access them too (the cores
			// that run in threads of their own): each byte, and each aligned 16 / 32-bit word, is
			// one access that is never seen half done. Reads acquire and writes release, so the
			// guest's cores see each other's writes in order (as on a host with strong ordering).
			// An unaligned word is a byte at a time. No bounds checks: the caller's.
			// The whole file, added to out (as ostd::Memory::loadByteStreamFromFile, which reads a
			// byte at a time: a 16 MiB BIOS took 0.1 s): false if it can't be read or out is empty.
			inline bool load_file(const String& path, ostd::ByteStream& out)
			{
				std::ifstream file(path.cpp_str(), std::ios::binary | std::ios::ate);
				if (!file)
					return false;
				const std::streamoff size = file.tellg();
				if (size < 0)
					return false;
				const size_t at = out.size();
				out.resize(at + cast<size_t>(size));
				file.seekg(0);
				file.read(reinterpret_cast<char*>(out.data() + at), size);
				out.resize(at + cast<size_t>(file.gcount()));
				return out.size() > 0;
			}

			inline u32 big_endian32(u32 v) { if constexpr (std::endian::native == std::endian::little) return __builtin_bswap32(v); else return v; }
			inline u16 big_endian16(u16 v) { if constexpr (std::endian::native == std::endian::little) return __builtin_bswap16(v); else return v; }
			inline u8 load8(const i8* p) { return __atomic_load_n(reinterpret_cast<const u8*>(p), __ATOMIC_ACQUIRE); }
			inline void store8(i8* p, u8 v) { __atomic_store_n(reinterpret_cast<u8*>(p), v, __ATOMIC_RELEASE); }
			inline u16 load16(const i8* p)
			{
				if ((reinterpret_cast<uintptr_t>(p) & 1) == 0)
					return big_endian16(__atomic_load_n(reinterpret_cast<const u16*>(p), __ATOMIC_ACQUIRE));
				return cast<u16>((cast<u16>(load8(p)) << 8) | load8(p + 1));
			}
			inline void store16(i8* p, u16 v)
			{
				if ((reinterpret_cast<uintptr_t>(p) & 1) == 0)
					return __atomic_store_n(reinterpret_cast<u16*>(p), big_endian16(v), __ATOMIC_RELEASE);
				store8(p, cast<u8>(v >> 8));
				store8(p + 1, cast<u8>(v));
			}
			inline u32 load32(const i8* p)
			{
				if ((reinterpret_cast<uintptr_t>(p) & 3) == 0)
					return big_endian32(__atomic_load_n(reinterpret_cast<const u32*>(p), __ATOMIC_ACQUIRE));
				return (cast<u32>(load8(p)) << 24) | (cast<u32>(load8(p + 1)) << 16) | (cast<u32>(load8(p + 2)) << 8) | load8(p + 3);
			}
			inline void store32(i8* p, u32 v)
			{
				if ((reinterpret_cast<uintptr_t>(p) & 3) == 0)
					return __atomic_store_n(reinterpret_cast<u32*>(p), big_endian32(v), __ATOMIC_RELEASE);
				store8(p, cast<u8>(v >> 24));
				store8(p + 1, cast<u8>(v >> 16));
				store8(p + 2, cast<u8>(v >> 8));
				store8(p + 3, cast<u8>(v));
			}
			// Bounds checked, as read32 / write32 above.
			inline bool atomic_read32(const ostd::ByteStream& data, u64 addr, i32& out)
			{
				if (addr + 4 > data.size()) return false;
				out = cast<i32>(load32(data.data() + addr));
				return true;
			}
			inline bool atomic_write32(ostd::ByteStream& data, u64 addr, i32 value)
			{
				if (addr + 4 > data.size()) return false;
				store32(data.data() + addr, cast<u32>(value));
				return true;
			}
		}
	}
}
