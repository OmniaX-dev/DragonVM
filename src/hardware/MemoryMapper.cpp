#include "MemoryMapper.hpp"
#include <ostd/data/Types.hpp>
#include <cstring>

#include "../tools/GlobalData.hpp"

namespace dragon
{
	namespace hw
	{
		MemoryMapper::MemoryMapper(void)
		{
		}

		i8 MemoryMapper::read8(u32 addr)
		{
			addr &= data::AddressMask;
			data::ErrorHandler::currentAddress = addr;
			if (s_userChecks && !user_allowed(addr, 1, false)) return 0x00;
			auto region = findRegion(addr);
			if (region == nullptr) return 0x00;
			const u32 finalAddr = (region->remap ? addr - region->startAddress : addr);
			DeviceLock lock(region->locked);
			return region->device->read8(finalAddr);
		}

		i16 MemoryMapper::read16(u32 addr)
		{
			addr &= data::AddressMask;
			data::ErrorHandler::currentAddress = addr;
			if (s_userChecks && !user_allowed(addr, 2, false)) return 0x0000;
			auto region = findRegion(addr);
			if (region == nullptr) return 0x0000;
			if (cast<u64>(addr) + 1 > region->endAddress)
				return IMemoryDevice::read16(addr);
			const u32 finalAddr = (region->remap ? addr - region->startAddress : addr);
			DeviceLock lock(region->locked);
			return region->device->read16(finalAddr);
		}

		i16 MemoryMapper::write16(u32 addr, i16 value)
		{
			addr &= data::AddressMask;
			data::ErrorHandler::currentAddress = addr;
			if (s_userChecks && !user_allowed(addr, 2, true)) return 0x0000;
			auto region = findRegion(addr);
			if (region == nullptr) return 0x0000;
			if (cast<u64>(addr) + 1 > region->endAddress)
				return IMemoryDevice::write16(addr, value);
			const u32 finalAddr = (region->remap ? addr - region->startAddress : addr);
			DeviceLock lock(region->locked);
			return region->device->write16(finalAddr, value);
		}

		i32 MemoryMapper::read32(u32 addr)
		{
			addr &= data::AddressMask;
			data::ErrorHandler::currentAddress = addr;
			if (s_userChecks && !user_allowed(addr, 4, false)) return 0x00000000;
			auto region = findRegion(addr);
			if (region == nullptr) return 0x00000000;
			if (cast<u64>(addr) + 3 > region->endAddress)
			{
				// The word crosses into the next region: byte by byte.
				return IMemoryDevice::read32(addr);
			}
			const u32 finalAddr = (region->remap ? addr - region->startAddress : addr);
			DeviceLock lock(region->locked);
			return region->device->read32(finalAddr);
		}

		i8 MemoryMapper::write8(u32 addr, i8 value)
		{
			addr &= data::AddressMask;
			data::ErrorHandler::currentAddress = addr;
			if (s_userChecks && !user_allowed(addr, 1, true)) return 0x00;
			auto region = findRegion(addr);
			if (region == nullptr) return 0x00;
			const u32 finalAddr = (region->remap ? addr - region->startAddress : addr);
			DeviceLock lock(region->locked);
			return region->device->write8(finalAddr, value);
		}

		i32 MemoryMapper::write32(u32 addr, i32 value)
		{
			addr &= data::AddressMask;
			data::ErrorHandler::currentAddress = addr;
			if (s_userChecks && !user_allowed(addr, 4, true)) return 0x00000000;
			auto region = findRegion(addr);
			if (region == nullptr) return 0x00000000;
			if (cast<u64>(addr) + 3 > region->endAddress)
				return IMemoryDevice::write32(addr, value);
			const u32 finalAddr = (region->remap ? addr - region->startAddress : addr);
			DeviceLock lock(region->locked);
			return region->device->write32(finalAddr, value);
		}

		void MemoryMapper::mapDevice(IMemoryDevice& device, u32 startAddr, u32 endAddr, bool remap, String name, bool locked)
		{
			m_regions.push_back({ &device, startAddr, endAddr, remap, name, locked });
			s_lastRegion = nullptr;
		}

		bool MemoryMapper::atomic32(u32 addr, eAtomic op, u32 a, u32 b, u32& old)
		{
			addr &= data::AddressMask;
			data::ErrorHandler::currentAddress = addr;
			auto l_result = [op, a, b](u32 value) -> u32 {
				switch (op)
				{
					case eAtomic::CompareExchange: return (value == a ? b : value);
					case eAtomic::Exchange: return a;
					default: return value + a;
				}
			};
			if (s_userChecks)
			{
				if (!user_allowed(addr, 4, false))
					return false;
				// Not writable: only a cas that fails is allowed (it doesn't write). Nothing else
				// can write the word without the permission either, so the read and the check are one step.
				if (!user_allowed_quiet(addr, 4, true))
				{
					old = cast<u32>(read32(addr));
					if (op == eAtomic::CompareExchange && old != a)
						return true;
					return user_allowed(addr, 4, true);		// (the error)
				}
			}
			tMemoryRegion* region = findRegion(addr);
			if (region == nullptr)
				return false;
			const size_t errors = data::ErrorHandler::count();
			if (cast<u64>(addr) + 3 <= region->endAddress && region->device->atomic32(region->remap ? addr - region->startAddress : addr, op, a, b, old))
				return data::ErrorHandler::count() == errors;
			if (data::ErrorHandler::count() > errors)
				return false;
			// A device: read and written under the device lock (which every other core's access to
			// it takes too). Without parallel cores, one core runs at a time anyway.
			DeviceLock lock;
			old = cast<u32>(read32(addr));
			if (data::ErrorHandler::count() > errors)
				return false;
			const u32 value = l_result(old);
			if (op != eAtomic::CompareExchange || old == a)
				write32(addr, cast<i32>(value));			// (a cas that failed doesn't write)
			return data::ErrorHandler::count() == errors;
		}

		String MemoryMapper::getMemoryRegionName(u32 address)
		{
			tMemoryRegion* region = findRegion(address & data::AddressMask, false);
			if (region == nullptr) return "Invalid";
			return region->name;
		}

		u32 MemoryMapper::getMappedEnd(void) const
		{
			u32 end = 0;
			for (const auto& region : m_regions)
				end = std::max<u32>(end, region.endAddress + 1);
			return end;
		}

		ostd::ByteStream* MemoryMapper::getByteStream(void)
		{
			return nullptr;
		}

		void MemoryMapper::readBusImage(u8* dst, u32 size)
		{
			std::memset(dst, 0, size);
			for (auto& region : m_regions)
			{
				ostd::ByteStream* stream = region.device->getByteStream();
				if (stream == nullptr || region.startAddress >= size)
					continue;
				const u64 first = (region.remap ? 0 : region.startAddress);
				u64 count = cast<u64>(region.endAddress) - region.startAddress + 1;
				count = std::min<u64>(count, cast<u64>(size) - region.startAddress);
				if (first >= stream->size())
					continue;
				const u64 available = std::min<u64>(count, stream->size() - first);
				std::memcpy(dst + region.startAddress, stream->data() + first, available);
			}
		}

		u8 MemoryMapper::peek8(u32 addr)
		{
			addr &= data::AddressMask;
			tMemoryRegion* region = findRegion(addr, false);
			if (region == nullptr)
				return 0;
			ostd::ByteStream* stream = region->device->getByteStream();
			const u32 finalAddr = (region->remap ? addr - region->startAddress : addr);
			if (stream == nullptr || finalAddr >= stream->size())
				return 0;
			return bytes::load8(stream->data() + finalAddr);		// (the CPU reads the interrupt vector with it, on every core)
		}

		u32 MemoryMapper::peek32(u32 addr)
		{
			// Big endian, like the devices.
			return (cast<u32>(peek8(addr)) << 24) | (cast<u32>(peek8(addr + 1)) << 16) | (cast<u32>(peek8(addr + 2)) << 8) | peek8(addr + 3);
		}

		bool MemoryMapper::poke8(u32 addr, u8 value)
		{
			addr &= data::AddressMask;
			tMemoryRegion* region = findRegion(addr, false);
			if (region == nullptr)
				return false;
			ostd::ByteStream* stream = region->device->getByteStream();
			const u32 finalAddr = (region->remap ? addr - region->startAddress : addr);
			if (stream == nullptr || finalAddr >= stream->size())
				return false;
			(*stream)[finalAddr] = cast<i8>(value);
			if (DirtyPageMap* dirty = region->device->getDirtyPages())
				dirty->mark(finalAddr);
			region->device->syncByteStream();
			return true;
		}

		i8* MemoryMapper::span(u32 addr, u32 size, tMemoryRegion*& region, u64& streamAddr)
		{
			addr &= data::AddressMask;
			if (size == 0)
				return nullptr;
			region = findRegion(addr, false);
			if (region == nullptr || cast<u64>(addr) + size - 1 > region->endAddress)
				return nullptr;
			ostd::ByteStream* stream = region->device->getByteStream();
			if (stream == nullptr)
				return nullptr;
			streamAddr = region->device->streamAddress(region->remap ? addr - region->startAddress : addr);
			if (streamAddr + size > stream->size())
				return nullptr;
			return stream->data() + streamAddr;
		}

		const u8* MemoryMapper::directSpan(u32 addr, u32 size)
		{
			tMemoryRegion* region = nullptr;
			u64 streamAddr = 0;
			return reinterpret_cast<const u8*>(span(addr, size, region, streamAddr));
		}

		u8* MemoryMapper::writableSpan(u32 addr, u32 size)
		{
			tMemoryRegion* region = nullptr;
			u64 streamAddr = 0;
			i8* bytes = span(addr, size, region, streamAddr);
			if (bytes != nullptr)
			{
				if (DirtyPageMap* dirty = region->device->getDirtyPages())
					dirty->markRange(streamAddr, size);
			}
			return reinterpret_cast<u8*>(bytes);
		}

		bool MemoryMapper::user_allowed_quiet(u32 addr, u32 size, bool write)
		{
			const u8 need = (write ? PermissionWrite : PermissionRead);
			auto l_allowed = [need](u32 a) -> bool {
				if (s_permissionMap == nullptr)
					return false;
				const u32 page = (a & data::AddressMask) >> PageShift;
				// (the kernel may change the map on another core meanwhile)
				const u8 bits = __atomic_load_n(&s_permissionMap[page >> 2], __ATOMIC_RELAXED);
				return ((bits >> ((page & 3) * 2)) & need) != 0;
			};
			return l_allowed(addr) && (size == 1 || l_allowed(addr + size - 1));
		}

		bool MemoryMapper::user_allowed(u32 addr, u32 size, bool write)
		{
			if (user_allowed_quiet(addr, size, write))
				return true;
			data::ErrorHandler::pushError(data::ErrorCodes::AccessViolation_PageProtection, String("User mode ").add(write ? "write to" : "read from").add(" a protected page (the permission map) at address: ").add(String::getHexStr(addr, true, 4)));
			return false;
		}

		MemoryMapper::tMemoryRegion* MemoryMapper::findRegion(u32 address, bool pushError)
		{
			// Most accesses hit the same region as the previous one (the RAM).
			if (s_lastRegion != nullptr && address >= s_lastRegion->startAddress && address <= s_lastRegion->endAddress)
				return s_lastRegion;
			for (auto& region : m_regions)
			{
				if (address >= region.startAddress && address <= region.endAddress)
				{
					s_lastRegion = &region;
					return &region;
				}
			}
			if (pushError)
				data::ErrorHandler::pushError(data::ErrorCodes::MM_RegionNotFound, String("Memory device not found for address: ").add(String::getHexStr(address, true, 4)));
			return nullptr;
		}
	}
}
