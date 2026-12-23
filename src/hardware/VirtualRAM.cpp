#include "VirtualRAM.hpp"

#include "../tools/GlobalData.hpp"
#include "../runtime/DragonRuntime.hpp"

#include <atomic>
#include <cstring>

namespace dragon
{
	namespace hw
	{
		VirtualRAM::VirtualRAM(void)
		{
		}

		void VirtualRAM::init(u32 size)
		{
			m_memory.assign(size, 0);
			m_dirty.resize(size);
		}

		u32 VirtualRAM::final_address(u32 addr) const
		{
			return addr + DragonRuntime::running().getCurrentOffset();
		}

		i8 VirtualRAM::read8(u32 addr)
		{
			const u32 a = final_address(addr);
			if (a >= m_memory.size())
			{
				data::ErrorHandler::pushError(data::ErrorCodes::RAM_InvalidAddress, String("Invalid RAM read at address: ").add(String::getHexStr(a, true, 4)));
				return 0x00;
			}
			return cast<i8>(bytes::load8(m_memory.data() + a));
		}

		i16 VirtualRAM::read16(u32 addr)
		{
			const u32 a = final_address(addr);
			if (cast<u64>(a) + 2 > m_memory.size())
			{
				data::ErrorHandler::pushError(data::ErrorCodes::RAM_InvalidAddress, String("Invalid RAM read at address: ").add(String::getHexStr(a, true, 4)));
				return 0x0000;
			}
			return cast<i16>(bytes::load16(m_memory.data() + a));
		}

		i16 VirtualRAM::write16(u32 addr, i16 value)
		{
			const u32 a = final_address(addr);
			if (cast<u64>(a) + 2 > m_memory.size())
			{
				data::ErrorHandler::pushError(data::ErrorCodes::RAM_InvalidAddress, String("Invalid RAM write at address: ").add(String::getHexStr(a, true, 4)));
				return 0x0000;
			}
			bytes::store16(m_memory.data() + a, cast<u16>(value));
			if (m_trackDirty)
				m_dirty.markRange(a, 2);
			return value;
		}

		i32 VirtualRAM::read32(u32 addr)
		{
			const u32 a = final_address(addr);
			if (cast<u64>(a) + 4 > m_memory.size())
			{
				data::ErrorHandler::pushError(data::ErrorCodes::RAM_InvalidAddress, String("Invalid RAM read at address: ").add(String::getHexStr(a, true, 4)));
				return 0x00;
			}
			return cast<i32>(bytes::load32(m_memory.data() + a));
		}

		i8 VirtualRAM::write8(u32 addr, i8 value)
		{
			const u32 a = final_address(addr);
			if (a >= m_memory.size())
			{
				data::ErrorHandler::pushError(data::ErrorCodes::RAM_InvalidAddress, String("Invalid RAM write at address: ").add(String::getHexStr(a, true, 4)));
				return 0x00;
			}
			bytes::store8(m_memory.data() + a, cast<u8>(value));
			if (m_trackDirty)
				m_dirty.mark(a);
			return value;
		}

		i32 VirtualRAM::write32(u32 addr, i32 value)
		{
			const u32 a = final_address(addr);
			if (cast<u64>(a) + 4 > m_memory.size())
			{
				data::ErrorHandler::pushError(data::ErrorCodes::RAM_InvalidAddress, String("Invalid RAM write at address: ").add(String::getHexStr(a, true, 4)));
				return 0x00;
			}
			bytes::store32(m_memory.data() + a, cast<u32>(value));
			if (m_trackDirty)
				m_dirty.markRange(a, 4);
			return value;
		}

		void VirtualRAM::trackDirtyPages(bool on)
		{
			if (on && !m_trackDirty)
				m_dirty.markAll();
			m_trackDirty = on;
		}

		namespace
		{
			// The new value of a word that was `value`.
			u32 atomic_result(eAtomic op, u32 value, u32 a, u32 b)
			{
				switch (op)
				{
					case eAtomic::CompareExchange: return (value == a ? b : value);
					case eAtomic::Exchange: return a;
					default: return value + a;
				}
			}
			// The guest's word at byte `offset` (0..4) of 8 bytes, big endian, and changing it.
			u32 word_in(const u8 (&b)[8], u32 offset) { return (cast<u32>(b[offset]) << 24) | (cast<u32>(b[offset + 1]) << 16) | (cast<u32>(b[offset + 2]) << 8) | b[offset + 3]; }
			void set_word_in(u8 (&b)[8], u32 offset, u32 v) { b[offset] = cast<u8>(v >> 24); b[offset + 1] = cast<u8>(v >> 16); b[offset + 2] = cast<u8>(v >> 8); b[offset + 3] = cast<u8>(v); }
			// The words that are neither aligned nor inside 8 aligned bytes: their atomics take
			// turns (rare: a host has no atomic for them).
			std::atomic_flag g_unalignedLock = ATOMIC_FLAG_INIT;
		}

		bool VirtualRAM::atomic32(u32 addr, eAtomic op, u32 a, u32 b, u32& old)
		{
			const u32 at = final_address(addr);
			if (cast<u64>(at) + 4 > m_memory.size())
			{
				data::ErrorHandler::pushError(data::ErrorCodes::RAM_InvalidAddress, String("Invalid RAM access at address: ").add(String::getHexStr(at, true, 4)));
				return true;
			}
			i8* p = m_memory.data() + at;
			const uintptr_t where = reinterpret_cast<uintptr_t>(p);
			bool written = true;
			if ((where & 3) == 0)
			{
				// One host word (seq_cst: a full barrier, as the dragon2's atomics are).
				u32* word = reinterpret_cast<u32*>(p);
				u32 current = __atomic_load_n(word, __ATOMIC_RELAXED);
				while (true)
				{
					old = bytes::big_endian32(current);
					const u32 next = atomic_result(op, old, a, b);
					if (op == eAtomic::CompareExchange && old != a)
					{
						// (a cas that fails doesn't write: the load is still part of the order)
						__atomic_thread_fence(__ATOMIC_SEQ_CST);
						current = __atomic_load_n(word, __ATOMIC_SEQ_CST);
						old = bytes::big_endian32(current);
						if (old != a)
						{
							written = false;
							break;
						}
						continue;
					}
					if (__atomic_compare_exchange_n(word, &current, bytes::big_endian32(next), false, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED))
						break;
				}
			}
			else if ((where & 7) <= 4)
			{
				// Inside 8 aligned bytes: those, the other 4 bytes unchanged.
				u64* block = reinterpret_cast<u64*>(where & ~cast<uintptr_t>(7));
				const u32 offset = cast<u32>(where & 7);
				u64 current = __atomic_load_n(block, __ATOMIC_RELAXED);
				while (true)
				{
					u8 bytes8[8];
					std::memcpy(bytes8, &current, 8);
					old = word_in(bytes8, offset);
					if (op == eAtomic::CompareExchange && old != a)
					{
						__atomic_thread_fence(__ATOMIC_SEQ_CST);
						current = __atomic_load_n(block, __ATOMIC_SEQ_CST);
						std::memcpy(bytes8, &current, 8);
						old = word_in(bytes8, offset);
						if (old != a)
						{
							written = false;
							break;
						}
						continue;
					}
					set_word_in(bytes8, offset, atomic_result(op, old, a, b));
					u64 next = 0;
					std::memcpy(&next, bytes8, 8);
					if (__atomic_compare_exchange_n(block, &current, next, false, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED))
						break;
				}
			}
			else
			{
				while (g_unalignedLock.test_and_set(std::memory_order_acquire))
					;
				old = bytes::load32(p);
				const u32 next = atomic_result(op, old, a, b);
				written = (op != eAtomic::CompareExchange || old == a);
				if (written)
					bytes::store32(p, next);
				g_unalignedLock.clear(std::memory_order_release);
				__atomic_thread_fence(__ATOMIC_SEQ_CST);
			}
			if (written && m_trackDirty)
				m_dirty.markRange(at, 4);
			return true;
		}

		ostd::ByteStream* VirtualRAM::getByteStream(void)
		{
			return &m_memory;
		}
	}
}
