#pragma once

#include "IMemoryDevice.hpp"
#include "VirtualRAM.hpp"
#include "../tools/GlobalData.hpp"
#include <ostd/string/String.hpp>
#include <vector>
#include <mutex>

namespace dragon
{
	namespace hw
	{
		// The address bus: routes each access to the device mapped at the address. Addresses
		// are masked to the bus width (data::AddressMask).
		class MemoryMapper final : public IMemoryDevice
		{
			public: struct tMemoryRegion
			{
				IMemoryDevice* device { nullptr };
				u32 startAddress { 0x00000000 };
				u32 endAddress { 0x00000000 };
				bool remap { false };
				String name { "" };
				// The device's accesses take the device lock while cores run in threads of their own
				// (see DeviceLock). False for the devices that are safe without it: the RAM, the
				// per-core ones, and those whose registers are atomic.
				bool locked { true };
			};
			// While cores run in threads of their own (DragonRuntime's parallel cores), every
			// device but the RAM and those safe without it is used by one thread at a time: the
			// memory map takes this lock around their accesses, and the main thread around its own
			// work with them (the window's input, the screen, the disk's transfers). Recursive: a
			// device can access the memory map (another device) while it holds it. Without parallel
			// cores it does nothing.
			public: class DeviceLock
			{
				public:
					inline DeviceLock(bool needed = true) : m_locked(needed && s_enabled) { if (m_locked) s_mutex.lock(); }
					inline ~DeviceLock(void) { if (m_locked) s_mutex.unlock(); }
					DeviceLock(const DeviceLock&) = delete;
					DeviceLock& operator=(const DeviceLock&) = delete;
					// On while the parallel cores run (set before they start, cleared after they stopped).
					inline static void enable(bool on) { s_enabled = on; }
					inline static bool enabled(void) { return s_enabled; }

				private:
					bool m_locked { false };
					inline static std::recursive_mutex s_mutex;
					inline static bool s_enabled { false };
			};

			public:
				MemoryMapper(void);
				i8 read8(u32 addr) override;
				i16 read16(u32 addr) override;
				i32 read32(u32 addr) override;
				i8 write8(u32 addr, i8 value) override;
				i16 write16(u32 addr, i16 value) override;
				i32 write32(u32 addr, i32 value) override;

				// locked: see tMemoryRegion::locked.
				void mapDevice(IMemoryDevice& device, u32 startAddr, u32 endAddr, bool remap = false, String name = "", bool locked = true);
				// cas (CompareExchange: the word becomes b if it is a), xchg (it becomes a) and xadd (a
				// is added) on the word at addr, as one step that no other core's access comes in the
				// middle of. old: what the word was. With the same checks as a read and a write (a cas
				// that fails doesn't write: it needs only the read permission). False with an error.
				bool atomic32(u32 addr, eAtomic op, u32 a, u32 b, u32& old) override;

				// The permission map: 2 bits for each 4 KiB page of the address space (65536 pages,
				// 16 KiB), page p in byte p / 4, bits (p % 4) * 2: bit 0 user mode may read (and
				// execute), bit 1 user mode may write. The CPU turns the checks on while it runs a
				// user-mode instruction (so the devices' own accesses aren't checked), with the map's
				// bytes (nullptr: every access is denied). A denied access pushes
				// AccessViolation_PageProtection and doesn't reach the device (reads give 0).
				inline static constexpr u32 PageShift = 12;
				inline static constexpr u32 PageSize = 1u << PageShift;
				inline static constexpr u32 PermissionMapSize = (data::AddressMask + 1) >> PageShift >> 2;
				inline static constexpr u8 PermissionRead = 0x01;
				inline static constexpr u8 PermissionWrite = 0x02;
				// For the calling thread (each core's thread has its own).
				inline void setUserChecks(bool on, const u8* map) { s_userChecks = on; s_permissionMap = map; }
				inline bool areUserChecksOn(void) const { return s_userChecks; }
				// The checks above, for the calling thread, without the error: user mode may access
				// the bytes addr .. addr + size - 1 (the first and the last page; size at most a page).
				inline static bool userAllowedQuiet(u32 addr, u32 size, bool write)
				{
					if (s_permissionMap == nullptr)
						return false;
					const u8 need = (write ? PermissionWrite : PermissionRead);
					auto l_allowed = [need](u32 a) -> bool {
						const u32 page = (a & data::AddressMask) >> PageShift;
						// (the kernel may change the map on another core meanwhile)
						const u8 bits = __atomic_load_n(&s_permissionMap[page >> 2], __ATOMIC_RELAXED);
						return ((bits >> ((page & 3) * 2)) & need) != 0;
					};
					return l_allowed(addr) && (size == 1 || l_allowed(addr + size - 1));
				}
				inline static bool userChecks(void) { return s_userChecks; }
				// Removes every mapping.
				inline void clear(void) { m_regions.clear(); s_lastRegion = nullptr; setRam(nullptr, 0, 0); }

				// The RAM's region (mapped remapped, without the device lock), for the CPU's own
				// accesses, which reach it directly when they're all in it (see VirtualCPU's
				// memory accesses). No other region may overlap it. nullptr: none.
				inline void setRam(VirtualRAM* ram, u32 start, u32 end)
				{
					m_ram = ram;
					m_ramStart = start;
					m_ramSpan = (ram != nullptr ? end - start + 1 : 0);
				}
				inline VirtualRAM* ram(void) const { return m_ram; }
				inline u32 ramStart(void) const { return m_ramStart; }
				inline u32 ramSpan(void) const { return m_ramSpan; }

				String getMemoryRegionName(u32 address);
				inline const std::vector<tMemoryRegion>& getRegions(void) const { return m_regions; }
				// The last mapped address + 1 (the size of the used address space).
				u32 getMappedEnd(void) const;

				// ===== Debugger access =====
				// These read/write the devices' memory directly (their ByteStreams), so they have
				// no side effects: no errors pushed, no supervisor mode checks, no CPU offset. Bytes of
				// devices without memory read as 0.
				// The address space [0, size) as the CPU sees it (dst must hold size bytes).
				void readBusImage(u8* dst, u32 size);
				u8 peek8(u32 addr);
				u32 peek32(u32 addr);
				// Returns false if the address has no backing memory.
				bool poke8(u32 addr, u8 value);
				// The bytes at addr..addr + size - 1, read in place (as read8 would see them), if
				// they are all in one device's ByteStream; nullptr otherwise (several devices, a
				// device without a ByteStream, out of range): read them with read8 then.
				const u8* directSpan(u32 addr, u32 size);
				// Same, to write them in place (the pages are marked as written, as poke8 does).
				u8* writableSpan(u32 addr, u32 size);

				ostd::ByteStream* getByteStream(void) override;

			private:
				// The checks above: false (with the error) when user mode may not access the bytes.
				bool user_allowed(u32 addr, u32 size, bool write);
				// The same, without the error.
				inline bool user_allowed_quiet(u32 addr, u32 size, bool write) { return userAllowedQuiet(addr, size, write); }
				tMemoryRegion* findRegion(u32 address, bool pushError = true);
				// directSpan / writableSpan: the region and where addr is in its device's ByteStream.
				i8* span(u32 addr, u32 size, tMemoryRegion*& region, u64& streamAddr);

			private:
				std::vector<tMemoryRegion> m_regions;
				VirtualRAM* m_ram { nullptr };
				u32 m_ramStart { 0 };
				u32 m_ramSpan { 0 };
				// What an access depends on, for each thread (the cores in threads of their own run
				// instructions at the same time): there is one memory map.
				inline static thread_local bool s_userChecks { false };
				inline static thread_local const u8* s_permissionMap { nullptr };
				inline static thread_local tMemoryRegion* s_lastRegion { nullptr };
		};
	}
}
