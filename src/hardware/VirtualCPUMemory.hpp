#pragma once

// The CPU's instruction fetches and memory accesses (VirtualCPU.hpp declares them). Most of
// them are in the RAM: those are made here directly, as the memory map and the RAM would make
// them (the same checks, the same offset, the same address for the errors), and only the rest
// go through the memory map. For VirtualCPU.cpp and CPUExtensions.cpp, which include it after
// DragonRuntime.hpp.

#include "VirtualCPU.hpp"
#include "VirtualRAM.hpp"
#include "../runtime/DragonRuntime.hpp"

namespace dragon
{
	namespace hw
	{
		inline bool VirtualCPU::ram_address(u32 addr, u32 n, bool write, u32& out)
		{
			addr &= data::AddressMask;
			const u32 rel = addr - m_memory.ramStart();
			const u32 span = m_memory.ramSpan();
			if (rel >= span || span - rel < n)
				return false;
			// (denied: the memory map pushes the error)
			if (MemoryMapper::userChecks() && !MemoryMapper::userAllowedQuiet(addr, n, write))
				return false;
			// (as VirtualRAM::final_address: the running core's offset)
			const u32 a = rel + DragonRuntime::running().getCurrentOffset();
			if (cast<u64>(a) + n > m_memory.ram()->getSize())
				return false;
			data::ErrorHandler::currentAddress = addr;
			out = a;
			return true;
		}

		inline i8 VirtualCPU::memRead8(u32 addr)
		{
			u32 a = 0;
			if (ram_address(addr, 1, false, a))
				return cast<i8>(bytes::load8(m_memory.ram()->at(a)));
			return m_memory.read8(addr);
		}

		inline i16 VirtualCPU::memRead16(u32 addr)
		{
			u32 a = 0;
			if (ram_address(addr, 2, false, a))
				return cast<i16>(bytes::load16(m_memory.ram()->at(a)));
			return m_memory.read16(addr);
		}

		inline i32 VirtualCPU::memRead32(u32 addr)
		{
			u32 a = 0;
			if (ram_address(addr, 4, false, a))
				return cast<i32>(bytes::load32(m_memory.ram()->at(a)));
			return m_memory.read32(addr);
		}

		inline i8 VirtualCPU::memWrite8(u32 addr, i8 value)
		{
			u32 a = 0;
			if (!ram_address(addr, 1, true, a))
				return m_memory.write8(addr, value);
			VirtualRAM& ram = *m_memory.ram();
			bytes::store8(ram.at(a), cast<u8>(value));
			ram.written(a, 1);
			return value;
		}

		inline i16 VirtualCPU::memWrite16(u32 addr, i16 value)
		{
			u32 a = 0;
			if (!ram_address(addr, 2, true, a))
				return m_memory.write16(addr, value);
			VirtualRAM& ram = *m_memory.ram();
			bytes::store16(ram.at(a), cast<u16>(value));
			ram.written(a, 2);
			return value;
		}

		inline i32 VirtualCPU::memWrite32(u32 addr, i32 value)
		{
			u32 a = 0;
			if (!ram_address(addr, 4, true, a))
				return m_memory.write32(addr, value);
			VirtualRAM& ram = *m_memory.ram();
			bytes::store32(ram.at(a), cast<u32>(value));
			ram.written(a, 4);
			return value;
		}

		inline i8 VirtualCPU::fetch8(void)
		{
			const u32 ip = cast<u32>(m_registers[data::Registers::IP]);
			m_currentAddr = ip;
			const i8 value = memRead8(ip);
			m_registers[data::Registers::IP] = cast<i32>(ip + 1);
			return value;
		}

		inline i16 VirtualCPU::fetch16(void)
		{
			const u32 ip = cast<u32>(m_registers[data::Registers::IP]);
			m_currentAddr = ip;
			const i16 value = memRead16(ip);
			m_registers[data::Registers::IP] = cast<i32>(ip + 2);
			return value;
		}

		inline i32 VirtualCPU::fetch32(void)
		{
			const u32 ip = cast<u32>(m_registers[data::Registers::IP]);
			m_currentAddr = ip;
			const i32 value = memRead32(ip);
			m_registers[data::Registers::IP] = cast<i32>(ip + data::WordSize);
			return value;
		}
	}
}
