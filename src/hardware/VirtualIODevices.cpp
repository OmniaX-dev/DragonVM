#include "VirtualIODevices.hpp"

#include "VirtualHardDrive.hpp"
#include "MemoryMapper.hpp"
#include "VirtualCPU.hpp"

#include "../runtime/DragonRuntime.hpp"
#include <ostd/io/Memory.hpp>
#include <cstring>

namespace dragon
{
	namespace hw
	{
		// Byte / word access to a plain ByteStream, pushing `errorCode` when out of bounds.
		// A device's registers in a ByteStream. Atomic bytes and words (bytes::load8...): the devices
		// that the cores use without the device lock (the CPU control, the core-local page, the timer)
		// are safe from several threads with them.
		static i8 stream_read8(ostd::ByteStream& data, u32 addr, u64 errorCode, const char* device)
		{
			if (addr >= data.size())
			{
				data::ErrorHandler::pushError(errorCode, String("Invalid Byte ").add(device).add(" location at address: ").add(String::getHexStr(addr, true, 4)));
				return 0;
			}
			return cast<i8>(bytes::load8(data.data() + addr));
		}

		static i32 stream_read32(ostd::ByteStream& data, u32 addr, u64 errorCode, const char* device)
		{
			i32 value = 0;
			if (!bytes::atomic_read32(data, addr, value))
				data::ErrorHandler::pushError(errorCode, String("Invalid Word ").add(device).add(" location at address: ").add(String::getHexStr(addr, true, 4)));
			return value;
		}

		static i8 stream_write8(ostd::ByteStream& data, u32 addr, i8 value, u64 errorCode, const char* device)
		{
			if (addr >= data.size())
			{
				data::ErrorHandler::pushError(errorCode, String("Invalid Byte ").add(device).add(" location at address: ").add(String::getHexStr(addr, true, 4)));
				return 0;
			}
			bytes::store8(data.data() + addr, cast<u8>(value));
			return value;
		}

		static i32 stream_write32(ostd::ByteStream& data, u32 addr, i32 value, u64 errorCode, const char* device)
		{
			if (!bytes::atomic_write32(data, addr, value))
			{
				data::ErrorHandler::pushError(errorCode, String("Invalid Word ").add(device).add(" location at address: ").add(String::getHexStr(addr, true, 4)));
				return 0;
			}
			return value;
		}




		void VirtualBIOS::init(const String& biosFilePath)
		{
			m_bios.clear();					// (loaded again after a flash: load_file adds to what is there)
			bool loaded = bytes::load_file(biosFilePath, m_bios);
			if (!loaded)
				data::ErrorHandler::pushError(data::ErrorCodes::BIOS_FailedToLoad, "Failed to load BIOS data.");
			const u32 biosSize = data::MemoryMapAddresses::BIOS_End - data::MemoryMapAddresses::BIOS_Start + 1;
			if (m_bios.size() != biosSize)
				data::ErrorHandler::pushError(data::ErrorCodes::BIOS_InvalidSize, String("Invalid BIOS size: ").add(String::getHexStr(m_bios.size(), true, 4)).add(" (must be ").add(biosSize).add(" bytes)"));
			m_initialized = true;
		}

		i8 VirtualBIOS::read8(u32 addr)
		{
			return stream_read8(m_bios, addr, data::ErrorCodes::BIOS_InvalidAddress, "BIOS");
		}

		i32 VirtualBIOS::read32(u32 addr)
		{
			return stream_read32(m_bios, addr, data::ErrorCodes::BIOS_InvalidAddress, "BIOS");
		}

		i8 VirtualBIOS::write8(u32 addr, i8 value)
		{
			data::ErrorHandler::pushError(data::ErrorCodes::BIOS_WriteAttempt, String("Attempting to write to BIOS memory map: ").add(String::getHexStr(addr, true, 4)));
			return 0x00;
		}

		i32 VirtualBIOS::write32(u32 addr, i32 value)
		{
			data::ErrorHandler::pushError(data::ErrorCodes::BIOS_WriteAttempt, String("Attempting to write to BIOS memory map: ").add(String::getHexStr(addr, true, 4)));
			return 0x00000000;
		}

		ostd::ByteStream* VirtualBIOS::getByteStream(void)
		{
			return &m_bios;
		}





		InterruptVector::InterruptVector(void)
		{
			const u32 dataSize = data::MemoryMapAddresses::IntVector_End - data::MemoryMapAddresses::IntVector_Start + 1;
			m_data.assign(dataSize, 0x00);
		}

		i8 InterruptVector::read8(u32 addr)
		{
			return stream_read8(m_data, addr, data::ErrorCodes::IntVector_InvalidAddress, "IntVector");
		}

		i32 InterruptVector::read32(u32 addr)
		{
			return stream_read32(m_data, addr, data::ErrorCodes::IntVector_InvalidAddress, "IntVector");
		}

		i8 InterruptVector::write8(u32 addr, i8 value)
		{
			return stream_write8(m_data, addr, value, data::ErrorCodes::IntVector_InvalidAddress, "IntVector");
		}

		i32 InterruptVector::write32(u32 addr, i32 value)
		{
			return stream_write32(m_data, addr, value, data::ErrorCodes::IntVector_InvalidAddress, "IntVector");
		}

		ostd::ByteStream* InterruptVector::getByteStream(void)
		{
			return &m_data;
		}





		void VirtualKeyboard::init(void)
		{
			const u32 dataSize = data::MemoryMapAddresses::Keyboard_End - data::MemoryMapAddresses::Keyboard_Start + 1;
			m_data.assign(dataSize, 0x00);
			enableSignals();
			validate();
			connectSignal(ostd::BuiltinSignals::KeyPressed);
			connectSignal(ostd::BuiltinSignals::KeyReleased);
			connectSignal(ostd::BuiltinSignals::TextEntered);
		}

		void VirtualKeyboard::resetState(void)
		{
			std::fill(m_data.begin(), m_data.end(), 0x00);
			m_modifiersBitFiels.value = 0;
			m_inputEnabled = true;
		}

		void VirtualTimer::init(void)
		{
			m_data.assign(data::MemoryMapAddresses::Timer_End - data::MemoryMapAddresses::Timer_Start + 1, 0x00);
			reset();
		}

		void VirtualTimer::reset(void)
		{
			std::fill(m_data.begin(), m_data.end(), 0x00);
			m_wallStart = std::chrono::steady_clock::now();
			m_recheck.store(true, std::memory_order_relaxed);
			if (m_fixedUnixTime)
				m_unixStart = m_fixedUnixStart;
			else
				m_unixStart = cast<u32>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
			bytes::atomic_write32(m_data, tRegisters::UnixTime, cast<i32>(m_unixStart));
		}

		void VirtualTimer::setUnixTime(u32 seconds)
		{
			m_fixedUnixTime = true;
			m_fixedUnixStart = seconds;
			m_unixStart = seconds - getMilliseconds() / 1000;
			bytes::atomic_write32(m_data, tRegisters::UnixTime, cast<i32>(seconds));
		}

		u32 VirtualTimer::getUnixTime(void) const
		{
			i32 t = 0;
			bytes::atomic_read32(m_data, tRegisters::UnixTime, t);
			return cast<u32>(t);
		}

		void VirtualTimer::setTimeSource(eTimeSource source, u32 clockRate)
		{
			m_source = source;
			m_clockRate = std::max<u64>(1, clockRate);
			m_recheck.store(true, std::memory_order_relaxed);
			m_wallStart = std::chrono::steady_clock::now() - std::chrono::milliseconds(getMilliseconds());
		}

		u64 VirtualTimer::getCycles(void) const
		{
			i32 high = 0, low = 0;
			bytes::atomic_read32(m_data, tRegisters::CyclesHigh, high);
			bytes::atomic_read32(m_data, tRegisters::CyclesLow, low);
			return (cast<u64>(cast<u32>(high)) << 32) | cast<u32>(low);
		}

		u32 VirtualTimer::getMilliseconds(void) const
		{
			i32 ms = 0;
			bytes::atomic_read32(m_data, tRegisters::Milliseconds, ms);
			return cast<u32>(ms);
		}

		void VirtualTimer::cycleStep(void)
		{
			const u64 cycles = getCycles() + 1;
			bytes::atomic_write32(m_data, tRegisters::CyclesHigh, cast<i32>(cast<u32>(cycles >> 32)));
			bytes::atomic_write32(m_data, tRegisters::CyclesLow, cast<i32>(cast<u32>(cycles)));
			const bool counted = (cycles == m_lastCycles + 1);
			m_lastCycles = cycles;
			if (counted && !m_recheck.load(std::memory_order_relaxed))
			{
				if (m_source == eTimeSource::MachineTime ? cycles < m_nextMsCycle : (cycles & 0xFF) != 0)
					return;
			}
			updateTime();
		}

		void VirtualTimer::updateTime(void)
		{
			m_recheck.store(false, std::memory_order_relaxed);
			const u64 cycles = getCycles();
			u64 ms = 0;
			if (m_source == eTimeSource::MachineTime)
			{
				ms = cycles * 1000 / m_clockRate;
				m_nextMsCycle = ((ms + 1) * m_clockRate + 999) / 1000;		// (the first cycle of the next one)
			}
			else
				ms = cast<u64>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - m_wallStart).count());
			const u32 now = cast<u32>(ms);
			bytes::atomic_write32(m_data, tRegisters::Milliseconds, cast<i32>(now));
			bytes::atomic_write32(m_data, tRegisters::UnixTime, cast<i32>(m_unixStart + cast<u32>(ms / 1000)));
			i32 interval = 0;
			bytes::atomic_read32(m_data, tRegisters::InterruptInterval, interval);
			if (interval != 0)
			{
				i32 next = 0;
				bytes::atomic_read32(m_data, tRegisters::NextInterrupt, next);
				if (cast<i32>(now - cast<u32>(next)) >= 0)		// (right across the wrap)
				{
					// Skipped while its previous handler is still running (as the VSync).
					DragonRuntime::raiseInterruptEverywhere(data::InterruptCodes::Timer, true);		// (each core has its tick)
					bytes::atomic_write32(m_data, tRegisters::NextInterrupt, cast<i32>(now + cast<u32>(interval)));
				}
			}
		}

		i8 VirtualTimer::read8(u32 addr)
		{
			return stream_read8(m_data, addr, data::ErrorCodes::Timer_InvalidAddress, "Timer");
		}

		i32 VirtualTimer::read32(u32 addr)
		{
			return stream_read32(m_data, addr, data::ErrorCodes::Timer_InvalidAddress, "Timer");
		}

		i8 VirtualTimer::write8(u32 addr, i8 value)
		{
			data::ErrorHandler::pushError(data::ErrorCodes::Timer_WriteAttempt, String("Attempting to write byte to the Timer (read-only). Address: ").add(String::getHexStr(addr, true, 4)));
			return 0;
		}

		i32 VirtualTimer::write32(u32 addr, i32 value)
		{
			if (addr == tRegisters::InterruptInterval)
			{
				if (!DragonRuntime::running().isSupervisor())
				{
					data::ErrorHandler::pushError(data::ErrorCodes::AccessViolation_SupervisorRequired, String("Attempting to write the Timer's interrupt interval in user mode. Address: ").add(String::getHexStr(addr, true, 4)));
					return 0;
				}
				bytes::atomic_write32(m_data, tRegisters::InterruptInterval, value);
				bytes::atomic_write32(m_data, tRegisters::NextInterrupt, cast<i32>(getMilliseconds() + cast<u32>(value)));
				m_recheck.store(true, std::memory_order_relaxed);
				return value;
			}
			data::ErrorHandler::pushError(data::ErrorCodes::Timer_WriteAttempt, String("Attempting to write word to the Timer (read-only). Address: ").add(String::getHexStr(addr, true, 4)));
			return 0;
		}

		ostd::ByteStream* VirtualTimer::getByteStream(void)
		{
			return &m_data;
		}



		void VirtualCPUControl::init(u32 cores, bool multicore)
		{
			m_cores = std::max<u32>(1, cores);
			m_multicore = multicore;
			m_data.assign(tRegisters::BankSize * m_cores, 0x00);
			reset();
		}

		void VirtualCPUControl::reset(void)
		{
			std::fill(m_data.begin(), m_data.end(), 0x00);
			update_registers();
		}

		u32 VirtualCPUControl::bank(void) const
		{
			const u32 core = DragonRuntime::running().getCoreIndex();
			return (core < m_cores ? core : 0) * tRegisters::BankSize;
		}

		u32 VirtualCPUControl::streamAddress(u32 addr) const
		{
			return addr + bank();
		}

		u32 VirtualCPUControl::get(u32 reg, u32 core) const
		{
			i32 value = 0;
			bytes::atomic_read32(m_data, reg + (core < m_cores ? core : 0) * tRegisters::BankSize, value);
			return cast<u32>(value);
		}

		void VirtualCPUControl::set(u32 reg, u32 value, u32 core)
		{
			bytes::atomic_write32(m_data, reg + (core < m_cores ? core : 0) * tRegisters::BankSize, cast<i32>(value));
		}

		void VirtualCPUControl::update_registers(void)
		{
			const auto& cpu = DragonRuntime::running();
			const u32 at = bank();
			bytes::atomic_write32(m_data, at + tRegisters::Mode, cpu.isSupervisor() ? 1 : 0);
			if (!m_multicore)
				return;
			bytes::atomic_write32(m_data, at + tRegisters::CoreID, cast<i32>(cpu.getCoreIndex()));
			bytes::atomic_write32(m_data, at + tRegisters::CoreCount, cast<i32>(m_cores));
		}

		bool VirtualCPUControl::check_write(u32 addr, const char* what)
		{
			if (!DragonRuntime::running().isSupervisor())
			{
				data::ErrorHandler::pushError(data::ErrorCodes::AccessViolation_SupervisorRequired, String("Attempting to write ").add(what).add(" to the CPU control registers in user mode. Address: ").add(String::getHexStr(addr, true, 4)));
				return false;
			}
			return true;
		}

		void VirtualCPUControl::act(u32 reg, u32 value)
		{
			if (!m_multicore)
				return;
			const u32 from = DragonRuntime::running().getCoreIndex();
			if (reg == tRegisters::StartCore)
			{
				if (value >= m_cores || value == 0 || value == from)
				{
					data::ErrorHandler::pushError(data::ErrorCodes::CPU_NoSuchCore, value >= m_cores
						? String("StartCore: the machine has no core ").add(value).add(" (it has ").add(m_cores).add(").")
						: String("StartCore: core ").add(value).add(value == 0 ? " is the boot core (only cores 1 and on can be started)." : " can't start itself."));
					return;
				}
				// (its own thread starts it, if the cores run in threads of their own)
				DragonRuntime::startCore(value, get(tRegisters::StartIP, from), get(tRegisters::StartSP, from), get(tRegisters::StartStackSize, from));
			}
			else if (reg == tRegisters::SendIPI)
			{
				const u32 core = (value >> 8) & 0xFF;
				const u8 vector = cast<u8>(value & 0xFF);
				if (core != 0xFF && core >= m_cores)
				{
					data::ErrorHandler::pushError(data::ErrorCodes::CPU_NoSuchCore, String("SendIPI: the machine has no core ").add(core).add(" (it has ").add(m_cores).add(")."));
					return;
				}
				for (u32 c = 0; c < m_cores; c++)
				{
					if ((core == 0xFF ? c != from : c == core) && !DragonRuntime::core(c).isParked())
						DragonRuntime::core(c).postInterrupt(vector);
				}
			}
		}

		i8 VirtualCPUControl::read8(u32 addr)
		{
			update_registers();
			return stream_read8(m_data, addr + bank(), data::ErrorCodes::CPUControl_InvalidAddress, "CPUControl");
		}

		i32 VirtualCPUControl::read32(u32 addr)
		{
			update_registers();
			return stream_read32(m_data, addr + bank(), data::ErrorCodes::CPUControl_InvalidAddress, "CPUControl");
		}

		i8 VirtualCPUControl::write8(u32 addr, i8 value)
		{
			if (!check_write(addr, "a byte"))
				return 0;
			if ((addr >= tRegisters::Mode && addr < tRegisters::Mode + 4) || (m_multicore && addr >= tRegisters::CoreID && addr < tRegisters::CoreCount + 4))
				return value;		// (read-only: ignored)
			return stream_write8(m_data, addr + bank(), value, data::ErrorCodes::CPUControl_InvalidAddress, "CPUControl");
		}

		i32 VirtualCPUControl::write32(u32 addr, i32 value)
		{
			if (!check_write(addr, "a word"))
				return 0;
			if (addr == tRegisters::Mode || (m_multicore && (addr == tRegisters::CoreID || addr == tRegisters::CoreCount)))
				return value;		// (read-only: ignored)
			const i32 result = stream_write32(m_data, addr + bank(), value, data::ErrorCodes::CPUControl_InvalidAddress, "CPUControl");
			act(addr, cast<u32>(value));
			return result;
		}

		ostd::ByteStream* VirtualCPUControl::getByteStream(void)
		{
			return &m_data;
		}



		void CoreLocalPage::init(u32 cores)
		{
			m_cores = std::max<u32>(1, cores);
			m_data.assign(PageSize * m_cores, 0x00);
		}

		u32 CoreLocalPage::bank(void) const
		{
			const u32 core = DragonRuntime::running().getCoreIndex();
			return (core < m_cores ? core : 0) * PageSize;
		}

		u32 CoreLocalPage::streamAddress(u32 addr) const
		{
			return addr + bank();
		}

		i8 CoreLocalPage::read8(u32 addr)
		{
			return stream_read8(m_data, addr + bank(), data::ErrorCodes::RAM_InvalidAddress, "CoreLocal");
		}

		i8 CoreLocalPage::write8(u32 addr, i8 value)
		{
			return stream_write8(m_data, addr + bank(), value, data::ErrorCodes::RAM_InvalidAddress, "CoreLocal");
		}



		void VirtualRandom::init(void)
		{
			m_data.assign(data::MemoryMapAddresses::Random_End - data::MemoryMapAddresses::Random_Start + 1, 0x00);
			autoSeed();
		}

		void VirtualRandom::seed(u32 seed)
		{
			m_rng.seed(cast<i64>(seed));
			bytes::write32(m_data, tRegisters::Seed, cast<i32>(seed));
		}

		void VirtualRandom::autoSeed(void)
		{
			const u64 now = cast<u64>(std::chrono::steady_clock::now().time_since_epoch().count());
			seed(cast<u32>(now ^ (now >> 32)));
		}

		i32 VirtualRandom::nextInt(void)
		{
			const i32 value = m_rng.geti32(0, INT_MAX);
			bytes::write32(m_data, tRegisters::Int, value);
			return value;
		}

		f32 VirtualRandom::nextFloat(void)
		{
			f32 value = m_rng.getf32(0.0f, 1.0f);
			if (value >= 1.0f)		// (uniform_real_distribution can round up to the end)
				value = std::nextafter(1.0f, 0.0f);
			i32 bits = 0;
			std::memcpy(&bits, &value, sizeof(bits));
			bytes::write32(m_data, tRegisters::Float, bits);
			return value;
		}

		u32 VirtualRandom::nextEntropy(void)
		{
			// The host's entropy, mixed with the clock and a counter (splitmix64): random even where
			// std::random_device is not (some toolchains make it deterministic).
			u64 z = cast<u64>(std::chrono::high_resolution_clock::now().time_since_epoch().count()) + (++m_entropyCounter * 0x9E3779B97F4A7C15ull);
			z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
			z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
			z ^= z >> 31;
			const u32 value = cast<u32>(m_entropy()) ^ cast<u32>(z ^ (z >> 32));
			bytes::write32(m_data, tRegisters::Entropy, cast<i32>(value));
			return value;
		}

		i8 VirtualRandom::read8(u32 addr)
		{
			return stream_read8(m_data, addr, data::ErrorCodes::Random_InvalidAddress, "Random");
		}

		i32 VirtualRandom::read32(u32 addr)
		{
			if (addr == tRegisters::Int)
				nextInt();
			else if (addr == tRegisters::Float)
				nextFloat();
			else if (addr == tRegisters::Entropy)
				nextEntropy();
			return stream_read32(m_data, addr, data::ErrorCodes::Random_InvalidAddress, "Random");
		}

		i8 VirtualRandom::write8(u32 addr, i8 value)
		{
			data::ErrorHandler::pushError(data::ErrorCodes::Random_WriteAttempt, String("Attempting to write byte to the Random device (only a word to Seed). Address: ").add(String::getHexStr(addr, true, 4)));
			return 0;
		}

		i32 VirtualRandom::write32(u32 addr, i32 value)
		{
			if (addr != tRegisters::Seed)
			{
				data::ErrorHandler::pushError(data::ErrorCodes::Random_WriteAttempt, String("Attempting to write to the Random device (only Seed is writable). Address: ").add(String::getHexStr(addr, true, 4)));
				return 0;
			}
			seed(cast<u32>(value));
			return value;
		}

		ostd::ByteStream* VirtualRandom::getByteStream(void)
		{
			return &m_data;
		}

		i8 VirtualKeyboard::read8(u32 addr)
		{
			return stream_read8(m_data, addr, data::ErrorCodes::IntVector_InvalidAddress, "KeyboardController");
		}

		i32 VirtualKeyboard::read32(u32 addr)
		{
			if (addr == tRegisters::BufferPop)
				return cast<i32>(__pop_event());		// (a word read only: the debugger's byte views don't take events)
			return stream_read32(m_data, addr, data::ErrorCodes::IntVector_InvalidAddress, "KeyboardController");
		}

		u32 VirtualKeyboard::__reg(u32 addr) const
		{
			i32 value = 0;
			bytes::read32(m_data, addr, value);
			return cast<u32>(value);
		}

		void VirtualKeyboard::__push_event(u32 kind, u16 code, u16 modifiers)
		{
			const u32 count = __reg(tRegisters::BufferCount);
			if (count >= BufferCapacity)
			{
				__write32(tRegisters::BufferDropped, cast<i32>(__reg(tRegisters::BufferDropped) + 1));
				return;
			}
			const u32 slot = (__reg(tRegisters::BufferHead) + count) % BufferCapacity;
			const u32 event = ((kind & 3) << 27) | (cast<u32>(modifiers & 0x07FF) << 16) | code;
			__write32(tRegisters::BufferRing + slot * 4, cast<i32>(event));
			__write32(tRegisters::BufferCount, cast<i32>(count + 1));
		}

		u32 VirtualKeyboard::__pop_event(void)
		{
			const u32 count = __reg(tRegisters::BufferCount);
			if (count == 0)
				return 0;
			const u32 head = __reg(tRegisters::BufferHead) % BufferCapacity;
			const u32 event = __reg(tRegisters::BufferRing + head * 4);
			__write32(tRegisters::BufferHead, cast<i32>((head + 1) % BufferCapacity));
			__write32(tRegisters::BufferCount, cast<i32>(count - 1));
			__write32(tRegisters::BufferPop, cast<i32>(event));		// (what the last pop gave: for the debugger's views)
			return event;
		}

		i8 VirtualKeyboard::write8(u32 addr, i8 value)
		{
			if (!DragonRuntime::running().isSupervisor())
			{
				data::ErrorHandler::pushError(data::ErrorCodes::AccessViolation_SupervisorRequired, String("Attempting to write byte to KeyboardController in user mode. Address: ").add(String::getHexStr(addr, true, 4)));
				return 0;
			}
			return stream_write8(m_data, addr, value, data::ErrorCodes::IntVector_InvalidAddress, "KeyboardController");
		}

		i32 VirtualKeyboard::write32(u32 addr, i32 value)
		{
			if (!DragonRuntime::running().isSupervisor())
			{
				data::ErrorHandler::pushError(data::ErrorCodes::AccessViolation_SupervisorRequired, String("Attempting to write word to KeyboardController in user mode. Address: ").add(String::getHexStr(addr, true, 4)));
				return 0;
			}
			if (addr == tRegisters::BufferControl)
			{
				if ((value & 1) != 0)
				{
					__write32(tRegisters::BufferCount, 0);
					__write32(tRegisters::BufferHead, 0);
					__write32(tRegisters::BufferDropped, 0);
				}
				return value;
			}
			return stream_write32(m_data, addr, value, data::ErrorCodes::IntVector_InvalidAddress, "KeyboardController");
		}

		ostd::ByteStream* VirtualKeyboard::getByteStream(void)
		{
			return &m_data;
		}

		void VirtualKeyboard::handleSignal(ostd::Signal& signal)
		{
			if (!m_inputEnabled)
				return;
			if (signal.ID == ostd::BuiltinSignals::KeyPressed || signal.ID == ostd::BuiltinSignals::KeyReleased)
			{
				if (!signal.userData)
					return;
				ogfx::KeyEventData& ked = (ogfx::KeyEventData&)*signal.userData;
				if (__is_macos_shortcut(ked.keyCode) || isFullscreenShortcut(ked.keyCode))
					return;
				m_modifiersBitFiels = __construct_modifiers_bitfield();
				const u16 code = cast<u16>(__sdl_key_code_convert(ked.keyCode));
				__write32(tRegisters::Modifiers, cast<i32>(cast<u16>(m_modifiersBitFiels.value)));
				__write32(tRegisters::KeyCode, cast<i32>(code));
				if (ked.eventType == ogfx::KeyEventData::eKeyEvent::Pressed)
				{
					__push_event(tEventKinds::Pressed, code, cast<u16>(m_modifiersBitFiels.value));
					DragonRuntime::raiseInterrupt(data::InterruptCodes::KeyPressed);
				}
				else if (ked.eventType == ogfx::KeyEventData::eKeyEvent::Released)
				{
					__push_event(tEventKinds::Released, code, cast<u16>(m_modifiersBitFiels.value));
					DragonRuntime::raiseInterrupt(data::InterruptCodes::KeyReleased);
				}
			}
			else if (signal.ID == ostd::BuiltinSignals::TextEntered)
			{
				if (!signal.userData)
					return;
				if (m_macOSMode && (SDL_GetModState() & SDL_KMOD_GUI) != 0)
					return;		// (a shortcut, as with Control: it types nothing)
				ogfx::KeyEventData& ked = (ogfx::KeyEventData&)*signal.userData;
				m_modifiersBitFiels = __construct_modifiers_bitfield();
				__write32(tRegisters::Modifiers, cast<i32>(cast<u16>(m_modifiersBitFiels.value)));
				__write32(tRegisters::KeyCode, cast<i32>(cast<u8>(ked.text[0])));
				__push_event(tEventKinds::Text, cast<u8>(ked.text[0]), cast<u16>(m_modifiersBitFiels.value));
				DragonRuntime::raiseInterrupt(data::InterruptCodes::TextEntered);
			}
		}

		ostd::BitField_16 VirtualKeyboard::__construct_modifiers_bitfield(void) const
		{
			ostd::BitField_16 bitfield;
			bitfield.value = 0;
			auto mod_state = SDL_GetModState();
			if (m_macOSMode)
			{
				if (mod_state & SDL_KMOD_LGUI)
					mod_state |= SDL_KMOD_LCTRL;
				if (mod_state & SDL_KMOD_RGUI)
					mod_state |= SDL_KMOD_RCTRL;
				mod_state &= ~SDL_KMOD_GUI;
			}
			ostd::Bits::val(bitfield, tModifierBits::LeftShift, (mod_state & SDL_KMOD_LSHIFT));
			ostd::Bits::val(bitfield, tModifierBits::LeftControl, (mod_state & SDL_KMOD_LCTRL));
			ostd::Bits::val(bitfield, tModifierBits::LeftAlt, (mod_state & SDL_KMOD_LALT));
			ostd::Bits::val(bitfield, tModifierBits::LeftSuper, (mod_state & SDL_KMOD_LGUI));
			ostd::Bits::val(bitfield, tModifierBits::RightShift, (mod_state & SDL_KMOD_RSHIFT));
			ostd::Bits::val(bitfield, tModifierBits::RightControl, (mod_state & SDL_KMOD_RCTRL));
			ostd::Bits::val(bitfield, tModifierBits::RightAlt, (mod_state & SDL_KMOD_RALT));
			ostd::Bits::val(bitfield, tModifierBits::RightSuper, (mod_state & SDL_KMOD_RGUI));
			ostd::Bits::val(bitfield, tModifierBits::CapsLock, (mod_state & SDL_KMOD_CAPS));
			ostd::Bits::val(bitfield, tModifierBits::NumLock, (mod_state & SDL_KMOD_NUM));
			ostd::Bits::val(bitfield, tModifierBits::ScrolLLock, (mod_state & SDL_KMOD_SCROLL));
			return bitfield;
		}

		bool VirtualKeyboard::isFullscreenShortcut(i32 keyCode) const
		{
			if (keyCode != SDLK_F11)
				return false;
			const SDL_Keymod mods = SDL_GetModState();
			const bool control = (mods & SDL_KMOD_CTRL) != 0 || (m_macOSMode && (mods & SDL_KMOD_GUI) != 0);
			return control && (mods & SDL_KMOD_SHIFT) != 0 && (mods & SDL_KMOD_ALT) == 0;
		}

		bool VirtualKeyboard::__is_macos_shortcut(i32 keyCode) const
		{
			if (!m_macOSMode || (SDL_GetModState() & SDL_KMOD_GUI) == 0)
				return false;
			// The application menu's: quit, close, hide, minimize.
			return keyCode == SDLK_Q || keyCode == SDLK_W || keyCode == SDLK_H || keyCode == SDLK_M;
		}

		i8 VirtualKeyboard::__write8(u32 addr, i8 value)
		{
			return stream_write8(m_data, addr, value, data::ErrorCodes::IntVector_InvalidAddress, "KeyboardController");
		}

		i32 VirtualKeyboard::__write32(u32 addr, i32 value)
		{
			return stream_write32(m_data, addr, value, data::ErrorCodes::IntVector_InvalidAddress, "KeyboardController");
		}

		i16 VirtualKeyboard::__sdl_key_code_convert(i32 keyCode)
		{
			switch (keyCode)
			{
				case SDLK_LCTRL: return (i16)eKeys::LeftCTRL;
				case SDLK_LSHIFT: return (i16)eKeys::LeftShift;
				case SDLK_LALT: return (i16)eKeys::LeftALT;
				case SDLK_LGUI: return (i16)(m_macOSMode ? eKeys::LeftCTRL : eKeys::LeftSuper);
				case SDLK_RCTRL: return (i16)eKeys::RightCTRL;
				case SDLK_RSHIFT: return (i16)eKeys::RightShift;
				case SDLK_RGUI: return (i16)(m_macOSMode ? eKeys::RightCTRL : eKeys::RightSuper);
				case SDLK_RALT: return (i16)eKeys::RightALT;
				case SDLK_KP_DIVIDE: return (i16)eKeys::KeyPadDivide;
				case SDLK_KP_MULTIPLY: return (i16)eKeys::KeyPadMultiply;
				case SDLK_KP_MINUS: return (i16)eKeys::KeyPadMinus;
				case SDLK_KP_PLUS: return (i16)eKeys::KeyPadPlus;
				case SDLK_KP_ENTER: return (i16)eKeys::KeyPadEnter;
				case SDLK_KP_1: return (i16)eKeys::KeyPad1;
				case SDLK_KP_2: return (i16)eKeys::KeyPad2;
				case SDLK_KP_3: return (i16)eKeys::KeyPad3;
				case SDLK_KP_4: return (i16)eKeys::KeyPad4;
				case SDLK_KP_5: return (i16)eKeys::KeyPad5;
				case SDLK_KP_6: return (i16)eKeys::KeyPad6;
				case SDLK_KP_7: return (i16)eKeys::KeyPad7;
				case SDLK_KP_8: return (i16)eKeys::KeyPad8;
				case SDLK_KP_9: return (i16)eKeys::KeyPad9;
				case SDLK_KP_0: return (i16)eKeys::KeyPad0;
				case SDLK_KP_PERIOD: return (i16)eKeys::KeyPadPeriod;
				case SDLK_PRINTSCREEN: return (i16)eKeys::PrintScreen;
				case SDLK_INSERT: return (i16)eKeys::Insert;
				case SDLK_HOME: return (i16)eKeys::Home;
				case SDLK_PAGEUP: return (i16)eKeys::PageUp;
				case SDLK_END: return (i16)eKeys::End;
				case SDLK_PAGEDOWN: return (i16)eKeys::PageDown;
				case SDLK_RIGHT: return (i16)eKeys::RightArrow;
				case SDLK_LEFT: return (i16)eKeys::LeftArrow;
				case SDLK_DOWN: return (i16)eKeys::DownArrow;
				case SDLK_UP: return (i16)eKeys::UpArrow;
				case SDLK_CAPSLOCK: return (i16)eKeys::CapsLock;
				case SDLK_NUMLOCKCLEAR: return (i16)eKeys::NumLock;
				case SDLK_SCROLLLOCK: return (i16)eKeys::ScrollLock;
				case SDLK_F1: return (i16)eKeys::F1;
				case SDLK_F2: return (i16)eKeys::F2;
				case SDLK_F3: return (i16)eKeys::F3;
				case SDLK_F4: return (i16)eKeys::F4;
				case SDLK_F5: return (i16)eKeys::F5;
				case SDLK_F6: return (i16)eKeys::F6;
				case SDLK_F7: return (i16)eKeys::F7;
				case SDLK_F8: return (i16)eKeys::F8;
				case SDLK_F9: return (i16)eKeys::F9;
				case SDLK_F10: return (i16)eKeys::F10;
				case SDLK_F11: return (i16)eKeys::F11;
				case SDLK_F12: return (i16)eKeys::F12;
				case SDLK_DELETE: return (i16)eKeys::Delete;
				case SDLK_RETURN: return (i16)eKeys::Return;
				case SDLK_ESCAPE: return (i16)eKeys::Escape;
				case SDLK_BACKSPACE: return (i16)eKeys::Backspace;
				case SDLK_TAB: return (i16)eKeys::Tab;
				case SDLK_SPACE: return (i16)eKeys::Spacebar;
				case SDLK_EXCLAIM: return (i16)eKeys::ExclamationMark;
				case SDLK_DBLAPOSTROPHE: return (i16)eKeys::DoubleQuote;
				case SDLK_HASH: return (i16)eKeys::Hash;
				case SDLK_PERCENT: return (i16)eKeys::Percent;
				case SDLK_DOLLAR: return (i16)eKeys::DollarSign;
				case SDLK_AMPERSAND: return (i16)eKeys::Ampersand;
				case SDLK_APOSTROPHE: return (i16)eKeys::SingleQuote;
				case SDLK_LEFTPAREN: return (i16)eKeys::LeftParenthesis;
				case SDLK_RIGHTPAREN: return (i16)eKeys::RightParenthesis;
				case SDLK_ASTERISK: return (i16)eKeys::Asterisk;
				case SDLK_PLUS: return (i16)eKeys::Plus;
				case SDLK_COMMA: return (i16)eKeys::Comma;
				case SDLK_MINUS: return (i16)eKeys::Minus;
				case SDLK_PERIOD: return (i16)eKeys::Period;
				case SDLK_SLASH: return (i16)eKeys::ForwardSlash;
				case SDLK_0: return (i16)eKeys::Num0;
				case SDLK_1: return (i16)eKeys::Num1;
				case SDLK_2: return (i16)eKeys::Num2;
				case SDLK_3: return (i16)eKeys::Num3;
				case SDLK_4: return (i16)eKeys::Num4;
				case SDLK_5: return (i16)eKeys::Num5;
				case SDLK_6: return (i16)eKeys::Num6;
				case SDLK_7: return (i16)eKeys::Num7;
				case SDLK_8: return (i16)eKeys::Num8;
				case SDLK_9: return (i16)eKeys::Num9;
				case SDLK_COLON: return (i16)eKeys::Colon;
				case SDLK_SEMICOLON: return (i16)eKeys::Semicolon;
				case SDLK_LESS: return (i16)eKeys::LessThan;
				case SDLK_EQUALS: return (i16)eKeys::Equals;
				case SDLK_GREATER: return (i16)eKeys::GreaterThan;
				case SDLK_QUESTION: return (i16)eKeys::QuestionMark;
				case SDLK_AT: return (i16)eKeys::AtSign;
				case SDLK_LEFTBRACKET: return (i16)eKeys::LeftBracket;
				case SDLK_BACKSLASH: return (i16)eKeys::BackSlash;
				case SDLK_RIGHTBRACKET: return (i16)eKeys::RightBracket;
				case SDLK_CARET: return (i16)eKeys::Caret;
				case SDLK_UNDERSCORE: return (i16)eKeys::Underscore;
				case SDLK_GRAVE: return (i16)eKeys::BackQuote;
				case SDLK_A: return (i16)eKeys::LowerCase_a;
				case SDLK_B: return (i16)eKeys::LowerCase_b;
				case SDLK_C: return (i16)eKeys::LowerCase_c;
				case SDLK_D: return (i16)eKeys::LowerCase_d;
				case SDLK_E: return (i16)eKeys::LowerCase_e;
				case SDLK_F: return (i16)eKeys::LowerCase_f;
				case SDLK_G: return (i16)eKeys::LowerCase_g;
				case SDLK_H: return (i16)eKeys::LowerCase_h;
				case SDLK_I: return (i16)eKeys::LowerCase_i;
				case SDLK_J: return (i16)eKeys::LowerCase_j;
				case SDLK_K: return (i16)eKeys::LowerCase_k;
				case SDLK_L: return (i16)eKeys::LowerCase_l;
				case SDLK_M: return (i16)eKeys::LowerCase_m;
				case SDLK_N: return (i16)eKeys::LowerCase_n;
				case SDLK_O: return (i16)eKeys::LowerCase_o;
				case SDLK_P: return (i16)eKeys::LowerCase_p;
				case SDLK_Q: return (i16)eKeys::LowerCase_q;
				case SDLK_R: return (i16)eKeys::LowerCase_r;
				case SDLK_S: return (i16)eKeys::LowerCase_s;
				case SDLK_T: return (i16)eKeys::LowerCase_t;
				case SDLK_U: return (i16)eKeys::LowerCase_u;
				case SDLK_V: return (i16)eKeys::LowerCase_v;
				case SDLK_W: return (i16)eKeys::LowerCase_w;
				case SDLK_X: return (i16)eKeys::LowerCase_x;
				case SDLK_Y: return (i16)eKeys::LowerCase_y;
				case SDLK_Z: return (i16)eKeys::LowerCase_z;
				default: return (i16)eKeys::UpperCase_A;
			}
			return (i16)eKeys::UpperCase_A;
		}






		VirtualMouse::VirtualMouse(void)
		{
			m_image.assign(data::MemoryMapAddresses::Mouse_End - data::MemoryMapAddresses::Mouse_Start + 1, 0x00);
		}

		void VirtualMouse::reset(void)
		{
			m_events.clear();
			m_position = 0;
			m_buttons = 0;
			m_eventPosition = 0;
			m_lastEvent = 0;
			m_dropped = 0;
			m_wheel = 0;
		}

		void VirtualMouse::push(u32 kind, u16 code, u16 modifiers)
		{
			const tEvent event { (kind << 27) | (cast<u32>(modifiers & 0x07FF) << 16) | code, m_position };
			if (kind == tEventKinds::Moved && !m_events.empty() && m_events.back().event == event.event)
				m_events.back() = event;
			else if (m_events.size() >= BufferCapacity)
				m_dropped++;
			else
				m_events.push_back(event);
			DragonRuntime::raiseInterrupt(data::InterruptCodes::MouseEvent);
		}

		void VirtualMouse::move(u32 column, u32 row, u16 modifiers)
		{
			const u32 position = (column << 16) | (row & 0xFFFF);
			if (!m_inputEnabled || position == m_position)
				return;
			m_position = position;
			push(tEventKinds::Moved, cast<u16>(m_buttons), modifiers);
		}

		void VirtualMouse::button(u32 button, bool down, u16 modifiers)
		{
			const u32 bit = 1u << (button - 1);
			if (!m_inputEnabled || button < tButtons::Left || button > tButtons::Middle || ((m_buttons & bit) != 0) == down)
				return;
			m_buttons ^= bit;
			push(down ? tEventKinds::Pressed : tEventKinds::Released, cast<u16>(button), modifiers);
		}

		void VirtualMouse::wheel(f32 steps, u16 modifiers)
		{
			if (!m_inputEnabled)
				return;
			m_wheel += steps;
			const i32 whole = cast<i32>(m_wheel);
			if (whole == 0)
				return;
			m_wheel -= cast<f32>(whole);
			push(tEventKinds::Wheel, cast<u16>(cast<i16>(std::clamp(whole, -100, 100))), modifiers);
		}

		void VirtualMouse::enableInput(bool enable)
		{
			for (u32 b = tButtons::Left; !enable && b <= tButtons::Middle; b++)
				button(b, false);
			m_inputEnabled = enable;
		}

		u32 VirtualMouse::read_register(u32 reg)
		{
			switch (reg)
			{
				case tRegisters::ID: return IDValue;
				case tRegisters::Position: return m_position;
				case tRegisters::Buttons: return m_buttons;
				case tRegisters::EventCount: return cast<u32>(m_events.size());
				case tRegisters::EventPop: return m_lastEvent;
				case tRegisters::EventPosition: return m_eventPosition;
				case tRegisters::EventsDropped: return m_dropped;
				default: return 0;
			}
		}

		i8 VirtualMouse::read8(u32 addr)
		{
			return cast<i8>(read_register(addr & ~3u) >> ((3 - (addr & 3)) * 8));		// (big endian; takes no event)
		}

		i32 VirtualMouse::read32(u32 addr)
		{
			if (addr == tRegisters::EventPop)
			{
				if (m_events.empty())
					return 0;
				m_lastEvent = m_events.front().event;
				m_eventPosition = m_events.front().position;
				m_events.pop_front();
			}
			return cast<i32>(read_register(addr));
		}

		i8 VirtualMouse::write8(u32 addr, i8 value)
		{
			return value;		// (words only)
		}

		i32 VirtualMouse::write32(u32 addr, i32 value)
		{
			if (!DragonRuntime::running().isSupervisor())
			{
				data::ErrorHandler::pushError(data::ErrorCodes::AccessViolation_SupervisorRequired, String("Attempting to write word to the mouse in user mode. Address: ").add(String::getHexStr(addr, true, 4)));
				return 0;
			}
			if (addr == tRegisters::Control && (value & 1) != 0)
			{
				m_events.clear();
				m_dropped = 0;
			}
			return value;
		}

		ostd::ByteStream* VirtualMouse::getByteStream(void)
		{
			for (u32 reg = 0; reg < m_image.size(); reg += 4)
				bytes::write32(m_image, reg, cast<i32>(read_register(reg)));
			return &m_image;
		}









		namespace interface
		{
			Disk::Disk(MemoryMapper& memory, VirtualCPU& cpu) : m_memory(memory), m_cpu(cpu)
			{
				m_data.w_Byte(tRegisters::Signal, tSignalValues::Ignore);
			}

			void Disk::reset(void)
			{
				ostd::ByteStream& data = m_data.getData();
				std::fill(data.begin(), data.end(), 0x00);
				m_data.w_Byte(tRegisters::Signal, tSignalValues::Ignore);
				m_busy = false;
				m_block.clear();
				writeBlockSize();
				update_selected();
			}

			void Disk::update_selected(void)
			{
				u8 id = 0;
				m_data.r_Byte(tRegisters::DiskSelector, (i8&)id);
				const auto disk = m_connectedDisks.find(cast<data::VDiskID>(id));
				const bool present = (disk != m_connectedDisks.end() && disk->second->isInitialized());
				const u32 info = (present ? tDiskInfo::Present | (disk->second->isReadOnly() ? tDiskInfo::ReadOnly : 0) : 0);
				m_data.w_DWord(tRegisters::SelectedInfo, cast<i32>(info));
				m_data.w_DWord(tRegisters::SelectedSize, cast<i32>(present ? cast<u32>(std::min<u64>(disk->second->getSize(), 0xFFFFFFFF)) : 0));
			}

			i8 Disk::read8(u32 addr)
			{
				i8 value = 0;
				if (!m_data.r_Byte(addr, value))
				{
					data::ErrorHandler::pushError(data::ErrorCodes::HardDrive_ControllerReadFailed, "Failed to read byte from HardDrive Controller");
					return 0;
				}
				return value;
			}

			i32 Disk::read32(u32 addr)
			{
				i32 value = 0;
				if (!m_data.r_DWord(addr, value))
				{
					data::ErrorHandler::pushError(data::ErrorCodes::HardDrive_ControllerReadFailed, "Failed to read word from HardDrive Controller");
					return 0;
				}
				return value;
			}

			i8 Disk::write8(u32 addr, i8 value)
			{
				m_attention.store(true, std::memory_order_release);
				if (addr >= tRegisters::FirstReadOnly)
				{
					data::ErrorHandler::pushError(data::ErrorCodes::HardDrive_ControllerWriteFailed, "Attempt to write byte to ReadOnly part of HardDrive Controller");
					return 0;
				}
				if (!m_data.w_Byte(addr, value))
				{
					data::ErrorHandler::pushError(data::ErrorCodes::HardDrive_ControllerWriteFailed, "Failed to write byte to HardDrive Controller");
					return 0;
				}
				if (addr == tRegisters::DiskSelector)
					update_selected();
				if (m_stepOnSignal && addr == tRegisters::Signal)
					cycleStep();
				return value;
			}

			i32 Disk::write32(u32 addr, i32 value)
			{
				m_attention.store(true, std::memory_order_release);
				if (addr + 3 >= tRegisters::FirstReadOnly)
				{
					data::ErrorHandler::pushError(data::ErrorCodes::HardDrive_ControllerWriteFailed, "Attempt to write word to ReadOnly part of HardDrive Controller");
					return 0;
				}
				if (!m_data.w_DWord(addr, value))
				{
					data::ErrorHandler::pushError(data::ErrorCodes::HardDrive_ControllerWriteFailed, "Failed to write word to HardDrive Controller");
					return 0;
				}
				if (addr <= tRegisters::DiskSelector)
					update_selected();
				if (m_stepOnSignal && addr <= tRegisters::Signal && tRegisters::Signal < addr + 4)
					cycleStep();
				return value;
			}

			ostd::ByteStream* Disk::getByteStream(void)
			{
				return &m_data.getData();
			}

			void Disk::cycleStep(void)
			{
				u8 signal = tSignalValues::Ignore;
				m_data.r_Byte(tRegisters::Signal, (i8&)signal);
				if (m_busy)
				{
					if (signal == tSignalValues::Cancel)
					{
						m_data.w_Byte(tRegisters::Status, tStatusValues::Free);
						m_data.w_Byte(tRegisters::Signal, tSignalValues::Ignore);
						m_busy = false;
						return;
					}
					if (signal != tSignalValues::Ignore)
					{
						data::ErrorHandler::pushError(data::ErrorCodes::HardDrive_InvalidConfiguration, "Invalid HardDrive configuration: <signal> register must be set to <ignore> while busy.");
						m_busy = false;
						return;
					}
					u8 status = 0;
					m_data.r_Byte(tRegisters::Status, (i8&)status);
					if (status == tStatusValues::Free)
					{
						data::ErrorHandler::pushError(data::ErrorCodes::HardDrive_InvalidConfiguration, "Invalid HardDrive configuration: <status> register set to <free> while busy.");
						m_busy = false;
						return;
					}
					u8 currentDisk = 0;
					u32 diskAddress = 0, restDataSize = 0, memoryAddress = 0;
					m_data.r_Byte(tRegisters::CurrentDisk, (i8&)currentDisk);
					m_data.r_DWord(tRegisters::CurrentDiskAddress, (i32&)diskAddress);
					m_data.r_DWord(tRegisters::RestDataSize, (i32&)restDataSize);
					m_data.r_DWord(tRegisters::CurrentMemoryAddress, (i32&)memoryAddress);
					if (m_connectedDisks.count((data::VDiskID)currentDisk) == 0)
					{
						data::ErrorHandler::pushError(data::ErrorCodes::HardDrive_InvalidDiskSelected, "Invalid HardDrive configuration: selected Disk not found.");
						m_busy = false;
						return;
					}
					auto& disk = *m_connectedDisks[currentDisk];
					if (diskAddress >= disk.getSize())
					{
						data::ErrorHandler::pushError(data::ErrorCodes::HardDrive_EndOfDisk, "HardDrive Error: Reached end of selected Disk.");
						m_busy = false;
						return;
					}
					if (memoryAddress > data::AddressMask)
					{
						data::ErrorHandler::pushError(data::ErrorCodes::HardDrive_MemoryOverflow, "HardDrive Error: Reached end of Memory.");
						m_busy = false;
						return;
					}
					// One block per cycle: at most m_blockSize bytes, and never past the end of the
					// disk or of the memory (the next cycle then stops with the error, as it would
					// one byte at a time).
					u32 count = std::min(m_blockSize, restDataSize);
					count = cast<u32>(std::min<u64>(count, disk.getSize() - diskAddress));
					count = cast<u32>(std::min<u64>(count, cast<u64>(data::AddressMask) - memoryAddress + 1));
					m_block.resize(count);
					if (status == tStatusValues::Reading)
					{
						if (!disk.readBlock(diskAddress, count, m_block.data()))
						{
							data::ErrorHandler::pushError(data::ErrorCodes::HardDrive_ReadFailed, "HardDrive Error: Failed to read data.");
							m_busy = false;
							return;
						}
						for (u32 i = 0; i < count; i++)
							m_memory.write8(memoryAddress + i, cast<i8>(m_block[i]));
					}
					else if (status == tStatusValues::Writing)
					{
						for (u32 i = 0; i < count; i++)
							m_block[i] = cast<u8>(m_memory.read8(memoryAddress + i));
						if (!disk.writeBlock(diskAddress, count, m_block.data()))
						{
							data::ErrorHandler::pushError(data::ErrorCodes::HardDrive_WriteFailed, "HardDrive Error: Failed to write data.");
							m_busy = false;
							return;
						}
					}
					memoryAddress += count;
					diskAddress += count;
					restDataSize -= count;
					m_data.w_DWord(tRegisters::CurrentDiskAddress, cast<i32>(diskAddress));
					m_data.w_DWord(tRegisters::RestDataSize, cast<i32>(restDataSize));
					m_data.w_DWord(tRegisters::CurrentMemoryAddress, cast<i32>(memoryAddress));
					if (restDataSize == 0)
					{
						m_data.w_Byte(tRegisters::Status, tStatusValues::Free);
						m_data.w_Byte(tRegisters::Signal, tSignalValues::Ignore);
						m_busy = false;
						DragonRuntime::raiseInterrupt(data::InterruptCodes::DiskInterfaceFFinished);
					}
					return;
				}
				if (signal != tSignalValues::Start) return;
				u8 mode = 0, disk = 0;
				u32 diskAddress = 0, size = 0, memoryAddress = 0;
				m_data.r_Byte(tRegisters::ModeSelector, (i8&)mode);
				m_data.r_Byte(tRegisters::DiskSelector, (i8&)disk);
				m_data.r_DWord(tRegisters::DiskAddress, (i32&)diskAddress);
				m_data.r_DWord(tRegisters::DataSize, (i32&)size);
				m_data.r_DWord(tRegisters::MemoryAddress, (i32&)memoryAddress);
				m_data.w_Byte(tRegisters::Signal, tSignalValues::Ignore);
				if (mode == tModeValues::Read)
					m_data.w_Byte(tRegisters::Status, tStatusValues::Reading);
				else if (mode == tModeValues::Write)
					m_data.w_Byte(tRegisters::Status, tStatusValues::Writing);
				else
				{
					data::ErrorHandler::pushError(data::ErrorCodes::HardDrive_InvalidConfiguration, "Invalid HardDrive configuration: <mode> must be set to <read> or <write> befor starting operations.");
					m_busy = false;
					return;
				}
				m_data.w_Byte(tRegisters::CurrentDisk, disk);
				m_data.w_DWord(tRegisters::CurrentDiskAddress, cast<i32>(diskAddress));
				m_data.w_DWord(tRegisters::RestDataSize, cast<i32>(size));
				m_data.w_DWord(tRegisters::CurrentMemoryAddress, cast<i32>(memoryAddress));
				// A read-only disk says so, and nothing is written. (Any other mistake stops the machine.)
				const auto selected = m_connectedDisks.find(cast<data::VDiskID>(disk));
				const bool refused = (mode == tModeValues::Write && selected != m_connectedDisks.end() && selected->second->isReadOnly());
				m_data.w_Byte(tRegisters::Error, refused ? tErrorValues::ReadOnly : tErrorValues::None);
				if (size == 0 || refused)
				{
					// Nothing to copy: done right away.
					m_data.w_Byte(tRegisters::Status, tStatusValues::Free);
					DragonRuntime::raiseInterrupt(data::InterruptCodes::DiskInterfaceFFinished);
					return;
				}
				m_busy = true;
			}

			bool Disk::connectDisk(VirtualHardDrive& hdd, data::VDiskID disk_id)
			{
				for (auto& disk : m_connectedDisks)
				{
					if (disk.second->isSame(hdd))
					{
						data::ErrorHandler::pushError(data::ErrorCodes::HardDrive_DiskAlreadyConnected, "Attempt to connect already connected Disk to Controller");
						return false;
					}
				}
				m_connectedDisks[disk_id] = &hdd;
				update_selected();
				return true;
			}

			bool Disk::disconnectDisk(data::VDiskID diskID)
			{
				if (m_connectedDisks.count(diskID) == 0)
				{
					data::ErrorHandler::pushError(data::ErrorCodes::HardDrive_DisconnectInvalid, "Attempt to disconnect invalid Disk from Controller");
					return false;
				}
				m_connectedDisks.erase(diskID);
				update_selected();
				return true;
			}

			void Disk::writeBlockSize(void)
			{
				m_data.w_DWord(tRegisters::BlockSize, m_blockSize);
			}





			Graphics::Graphics(void)
			{
				m_vramStart = data::MemoryMapAddresses::VideoCardInterface_End - data::MemoryMapAddresses::VideoCardInterface_Start + 1;
				setScreenSize(data::DefaultValues::DefaultScreenColumns, data::DefaultValues::DefaultScreenRows);
			}

			void Graphics::setScreenSize(i32 columns, i32 rows)
			{
				m_columns = columns;
				m_rows = rows;
				m_16Color_frameSize = cast<u32>(columns * rows) * m_16Color_cellSize;
				m_videoMemory.init(std::max<u32>(0x10000, m_vramStart + m_16Color_frameSize * 2));
				reset();
			}

			void Graphics::reset(void)
			{
				ostd::ByteStream& data = m_videoMemory.getData();
				std::fill(data.begin(), data.end(), 0x00);
				m_16Color_currentFrameAddr = m_vramStart;
				m_16Color_secondFrameAddr = m_vramStart + m_16Color_frameSize;
				m_16Color_doubleBufferingEnabled = false;
				m_gpu.reset();
			}

			i8 Graphics::read8(u32 addr)
			{
				if (gpu::GPU::owns(addr))
					return cast<i8>(m_gpu.readRegister8(addr));
				i8 outVal = 0;
				if (!m_videoMemory.r_Byte(addr, outVal))
				{
					data::ErrorHandler::pushError(data::ErrorCodes::Graphics_MemoryReadFailed, "Failed to read byte from Graphics Memory");
					return 0;
				}
				return outVal;
			}

			i32 Graphics::read32(u32 addr)
			{
				if (gpu::GPU::owns(addr) || gpu::GPU::owns(addr + 3))
				{
					if ((addr & 3) == 0)
						return cast<i32>(m_gpu.readRegister(addr));
					// (Across two registers: a byte at a time, big-endian.)
					return cast<i32>((cast<u32>(cast<u8>(read8(addr))) << 24) | (cast<u32>(cast<u8>(read8(addr + 1))) << 16) | (cast<u32>(cast<u8>(read8(addr + 2))) << 8) | cast<u32>(cast<u8>(read8(addr + 3))));
				}
				i32 outVal = 0;
				if (!m_videoMemory.r_DWord(addr, outVal))
				{
					data::ErrorHandler::pushError(data::ErrorCodes::Graphics_MemoryReadFailed, "Failed to read word from Graphics Memory");
					return 0;
				}
				return outVal;
			}

			i8 Graphics::write8(u32 addr, i8 value)
			{
				if (gpu::GPU::owns(addr))
				{
					m_gpu.writeRegister8(addr, cast<u8>(value));
					return value;
				}
				if (!m_videoMemory.w_Byte(addr, value))
				{
					data::ErrorHandler::pushError(data::ErrorCodes::Graphics_MemoryWriteFailed, "Failed to write byte to Graphics Memory");
					return 0;
				}
				signal_written(addr, 1);
				return value;
			}

			i32 Graphics::write32(u32 addr, i32 value)
			{
				if (gpu::GPU::owns(addr) || gpu::GPU::owns(addr + 3))
				{
					if ((addr & 3) == 0)
						m_gpu.writeRegister(addr, cast<u32>(value));
					else
						for (u32 i = 0; i < 4; i++)
							write8(addr + i, cast<i8>(cast<u32>(value) >> (24 - 8 * i)));
					return value;
				}
				if (!m_videoMemory.w_DWord(addr, value))
				{
					data::ErrorHandler::pushError(data::ErrorCodes::Graphics_MemoryWriteFailed, "Failed to write word to Graphics Memory");
					return 0;
				}
				signal_written(addr, 4);
				return value;
			}

			void Graphics::signal_written(u32 addr, u32 size)
			{
				const u32 signal = VirtualDisplay::tRegisters::Signal;
				if (addr > signal || addr + size <= signal)
					return;
				i8 value = 0;
				m_videoMemory.r_Byte(signal, value);
				if (cast<u8>(value) == VirtualDisplay::tSignalValues::Continue)
					return;
				if (m_signalHandler)
					m_signalHandler();
				else
					m_signalPending.store(true, std::memory_order_release);
			}

			bool Graphics::readFlag(u8 flg)
			{
				if (flg >= 32) return false;
				i32 outValue = 0;
				if (!m_videoMemory.r_DWord(VirtualDisplay::tRegisters::Flags, outValue))
					return false; //TODO: Error
				m_tempFlags.value = cast<u32>(outValue);
				return ostd::Bits::get(m_tempFlags, flg);
			}

			void Graphics::setFlag(u8 flg, bool val)
			{
				if (flg >= 32) return;
				i32 outValue = 0;
				if (!m_videoMemory.r_DWord(VirtualDisplay::tRegisters::Flags, outValue))
					return; //TODO: Error
				m_tempFlags.value = cast<u32>(outValue);
				ostd::Bits::val(m_tempFlags, flg, val);
				if (!m_videoMemory.w_DWord(VirtualDisplay::tRegisters::Flags, cast<i32>(m_tempFlags.value)))
					return; //TODO: Error
			}

			ostd::ByteStream* Graphics::getByteStream(void)
			{
				return &m_videoMemory.getData();
			}

			bool Graphics::readVRAM_16Colors(u8 x, u8 y, Graphics::tText16_Cell& outTextCell)
			{
				u32 cellOffset = static_cast<u32>(CONVERT_2D_1D(x, y, m_columns)) * 4;
				cellOffset += m_16Color_currentFrameAddr;
				i8 outVal = 0;
				if (!m_videoMemory.r_Byte(cellOffset + tText16_CellStructure::character, outVal))
					return false; //TODO: Error
				outTextCell.character = outVal;
				if (!m_videoMemory.r_Byte(cellOffset + tText16_CellStructure::foreground, outVal))
					return false; //TODO: Error
				outTextCell.foregroundColor = outVal;
				if (!m_videoMemory.r_Byte(cellOffset + tText16_CellStructure::background, outVal))
					return false; //TODO: Error
				outTextCell.backgroundColor = outVal;
				return true;
			}

			bool Graphics::writeVRAM_16Colors(u8 x, u8 y, u8 character, u8 background, u8 foreground)
			{
				u32 cellOffset = static_cast<u32>(CONVERT_2D_1D(x, y, m_columns)) * 4;
				if (!readFlag(tFlags::DoubleBufferingEnabled))
					cellOffset += m_16Color_currentFrameAddr;
				else
					cellOffset += m_16Color_secondFrameAddr;
				if (!m_videoMemory.w_Byte(cellOffset + tText16_CellStructure::character, character))
					return false; //TODO: Error
				if (!m_videoMemory.w_Byte(cellOffset + tText16_CellStructure::foreground, foreground))
					return false; //TODO: Error
				if (!m_videoMemory.w_Byte(cellOffset + tText16_CellStructure::background, background))
					return false; //TODO: Error
				return true;
			}

			u8* Graphics::vram_span(u32 addr, u32 size)
			{
				ostd::ByteStream& data = m_videoMemory.getData();
				if (cast<u64>(addr) + size > data.size())
					return nullptr;
				return reinterpret_cast<u8*>(data.data() + addr);
			}

			bool Graphics::writeVRAMFrame_16Colors(u32 newFrameAddr, u32 size, u32 yOffset)
			{
				auto& mem = DragonRuntime::memMap;
				if (size > m_16Color_frameSize)
					return false;

				u32 frame_addr = m_16Color_currentFrameAddr;
				if (readFlag(tFlags::DoubleBufferingEnabled))
					frame_addr = m_16Color_secondFrameAddr;

				// The frame in RAM has the same cells as the video memory (char, fg, bg, reserved),
				// so whole rows are copied as they are.
				const u32 cellSize    = 4;
				if (m_16Color_cellSize != cellSize)
					return false; //TODO: Error
				const u32 cols        = mem.read32(data::MemoryMapAddresses::CMOS_Start + data::CMOSRegisters::ScreenWidth);
				if (cols == 0)
					return false; //TODO: Error
				const u32 cellCount   = size / cellSize;
				const u32 rowCount    = cellCount / cols;
				if (rowCount == 0 || cellCount % cols != 0)
					return false; //TODO: Error (size isn't a whole number of rows)

				const u32 rowBytes    = cols * cellSize;
				const u32 frameBytes  = rowCount * rowBytes;
				yOffset %= rowCount;
				u8* dst = vram_span(frame_addr, frameBytes);
				if (dst == nullptr)
					return false; //TODO: Error

				// The ring buffer from row yOffset to its end, then its start: two copies.
				const u32 topBytes = (rowCount - yOffset) * rowBytes;
				if (const u8* src = mem.directSpan(newFrameAddr, frameBytes))
				{
					std::memcpy(dst, src + cast<size_t>(yOffset) * rowBytes, topBytes);
					std::memcpy(dst + topBytes, src, frameBytes - topBytes);
					return true;
				}
				// Not all in one memory device: byte by byte.
				const u32 start = newFrameAddr + yOffset * rowBytes;
				for (u32 i = 0; i < topBytes; i++)
					dst[i] = cast<u8>(mem.read8(start + i));
				for (u32 i = 0; i < frameBytes - topBytes; i++)
					dst[topBytes + i] = cast<u8>(mem.read8(newFrameAddr + i));
				return true;
			}

			// Fills bytes (a whole number of 4-byte cells) with the cell: one cell, then copies of
			// what is already filled (doubling each time).
			static void fill_cells(u8* dst, u32 bytes, const u8 (&cell)[4])
			{
				if (bytes < 4)
					return;
				std::memcpy(dst, cell, 4);
				u32 filled = 4;
				while (filled < bytes)
				{
					const u32 n = std::min(filled, bytes - filled);
					std::memcpy(dst + filled, dst, n);
					filled += n;
				}
			}

			bool Graphics::clearVRAM_16Colors(u8 character, u8 background, u8 foreground, u32 softwareBufferAddr)
			{
				// Cells: character, foreground, background, reserved (the video memory's and the
				// programs' frame buffers alike).
				u8 cell[4] = { 0, 0, 0, 0 };
				cell[tText16_CellStructure::character] = character;
				cell[tText16_CellStructure::foreground] = foreground;
				cell[tText16_CellStructure::background] = background;

				// The program's own frame buffer in RAM (its size: the screen's, from the CMOS),
				// cleared too when it gives one.
				if (softwareBufferAddr != 0)
				{
					auto& mem = DragonRuntime::memMap;
					const u32 cols = mem.read32(data::MemoryMapAddresses::CMOS_Start + data::CMOSRegisters::ScreenWidth);
					const u32 rows = mem.read32(data::MemoryMapAddresses::CMOS_Start + data::CMOSRegisters::ScreenHeight);
					const u64 bytes = cast<u64>(cols) * rows * 4;
					if (bytes > 0 && bytes <= m_16Color_frameSize)
					{
						if (u8* buffer = mem.writableSpan(softwareBufferAddr, cast<u32>(bytes)))
							fill_cells(buffer, cast<u32>(bytes), cell);
						else
						{
							// Not all in one memory device: byte by byte.
							for (u32 i = 0; i < cast<u32>(bytes); i++)
								mem.write8(softwareBufferAddr + i, cast<i8>(cell[i % 4]));
						}
					}
				}

				u32 frame_addr = m_16Color_currentFrameAddr;
				if (readFlag(tFlags::DoubleBufferingEnabled))
					frame_addr = m_16Color_secondFrameAddr;
				u8* dst = vram_span(frame_addr, m_16Color_frameSize);
				if (dst == nullptr)
					return false; //TODO: Error
				fill_cells(dst, m_16Color_frameSize, cell);
				return true;
			}

			void Graphics::swapBuffers_16Colors(void)
			{
				if (!readFlag(tFlags::DoubleBufferingEnabled))
					return;
				// The frame drawn goes to both buffers (the next frame starts from it), then
				// they trade places.
				u8* current = vram_span(m_16Color_currentFrameAddr, m_16Color_frameSize);
				const u8* second = vram_span(m_16Color_secondFrameAddr, m_16Color_frameSize);
				if (current == nullptr || second == nullptr)
					return; //TODO: Error
				std::memcpy(current, second, m_16Color_frameSize);
				u32 tmp = m_16Color_currentFrameAddr;
				m_16Color_currentFrameAddr = m_16Color_secondFrameAddr;
				m_16Color_secondFrameAddr = tmp;
			}

			void Graphics::scroll_16Colors(void)
			{
				i32 line_len = (m_columns * 4);
				for (i32 i = m_16Color_currentFrameAddr + line_len; i < m_16Color_currentFrameAddr + m_16Color_frameSize; i += 4)
				{
					i32 k = i;
					i8 outByte = 0;
					m_videoMemory.r_Byte(k, outByte);
					m_videoMemory.w_Byte(k - line_len, outByte);
					k++;
					m_videoMemory.r_Byte(k, outByte);
					m_videoMemory.w_Byte(k - line_len, outByte);
					k++;
					m_videoMemory.r_Byte(k, outByte);
					m_videoMemory.w_Byte(k - line_len, outByte);
				}
				for (i32 i = m_16Color_currentFrameAddr + m_16Color_frameSize - line_len; i < m_16Color_currentFrameAddr + m_16Color_frameSize; i += 4)
				{
					m_videoMemory.w_Byte(i, 0x20);
				}
			}





			void CMOS::init(const String& cmosFilePath)
			{
				m_size = data::MemoryMapAddresses::CMOS_End - data::MemoryMapAddresses::CMOS_Start + 1;
				m_dataFile.open(cmosFilePath.cpp_str(), std::ios::out | std::ios::in | std::ios::binary);
				if(!m_dataFile)
				{
					data::ErrorHandler::pushError(data::ErrorCodes::CMOS_UnableToMount, "Unable to mount virtual CMOS chip.");
					return;
				}
				m_fileSize = m_dataFile.tellg();
				m_dataFile.seekg( 0, std::ios::end );
				m_fileSize = (i64)m_dataFile.tellg() - m_fileSize;
				m_dataFile.seekg( 0, std::ios::beg );
				if (m_fileSize != m_size)
				{
					data::ErrorHandler::pushError(data::ErrorCodes::CMOS_InvalidSize, String("Invalid virtual CMOS chhip size: ").add(m_fileSize));
					return;
				}
				// The chip is kept in memory too (written through to the file): reads don't touch
				// the file, and the debugger can see (and restore) its content.
				m_data.assign(m_size, 0);
				m_dataFile.read((char*)m_data.data(), m_size);
				m_dataFile.clear();
				m_initialized = true;
				m_signalsMaybeSet.store(true, std::memory_order_release);
			}

			u16 CMOS::takeSignals(void)
			{
				// (cleared first: a write after this, from another core, sets it again)
				if (!m_signalsMaybeSet.exchange(false, std::memory_order_acq_rel) || !m_initialized)
					return 0;
				const u16 value = cast<u16>((cast<u16>(bytes::load8(m_data.data() + data::CMOSRegisters::SystemSignals)) << 8) | bytes::load8(m_data.data() + data::CMOSRegisters::SystemSignals + 1));
				if (value != 0)
					m_signalsMaybeSet.store(true, std::memory_order_release);
				return value;
			}

			i8 CMOS::read8(u32 addr)
			{
				if (!m_initialized)
				{
					data::ErrorHandler::pushError(data::ErrorCodes::CMOS_Uninitialized, "Attempt to read uninitialized CMOS chip.");
					return 0;
				}
				if (addr >= m_size)
				{
					data::ErrorHandler::pushError(data::ErrorCodes::CMOS_InvalidAddress, String("Invalid Byte CMOS location at address: ").add(String::getHexStr(addr, true, 4)));
					return 0;
				}
				// (every core reads it before each instruction, without the device lock)
				return cast<i8>(bytes::load8(m_data.data() + addr));
			}

			i32 CMOS::read32(u32 addr)
			{
				if (!m_initialized)
				{
					data::ErrorHandler::pushError(data::ErrorCodes::CMOS_Uninitialized, "Attempt to read uninitialized CMOS chip.");
					return 0;
				}
				i32 value = 0;
				if (!bytes::atomic_read32(m_data, addr, value))
				{
					data::ErrorHandler::pushError(data::ErrorCodes::CMOS_InvalidAddress, String("Invalid Word CMOS location at address: ").add(String::getHexStr(addr, true, 4)));
					return 0;
				}
				return value;
			}

			i8 CMOS::write8(u32 addr, i8 value)
			{
				if (!m_initialized)
				{
					data::ErrorHandler::pushError(data::ErrorCodes::CMOS_Uninitialized, "Attempt to read uninitialized CMOS chip.");
					return 0;
				}
				if (addr >= m_size)
				{
					data::ErrorHandler::pushError(data::ErrorCodes::CMOS_InvalidAddress, String("Invalid Byte CMOS location at address: ").add(String::getHexStr(addr, true, 4)));
					return 0;
				}
				if (!DragonRuntime::running().isSupervisor())
				{
					data::ErrorHandler::pushError(data::ErrorCodes::AccessViolation_SupervisorRequired, String("Attempting to write byte to CMOS in user mode. Address: ").add(String::getHexStr(addr, true, 4)));
					return 0;
				}
				bytes::store8(m_data.data() + addr, cast<u8>(value));
				signals_written(addr, 1);
				m_dataFile.seekp(addr);
				m_dataFile.write((char*)(&value), sizeof(value));
				m_dataFile.flush();
				return value;
			}

			void CMOS::syncByteStream(void)
			{
				m_signalsMaybeSet.store(true, std::memory_order_release);		// (the debugger changed its bytes)
				if (!m_initialized)
					return;
				m_dataFile.seekp(0);
				m_dataFile.write((char*)m_data.data(), m_data.size());
				m_dataFile.flush();
			}

			i32 CMOS::write32(u32 addr, i32 value)
			{
				if (!m_initialized)
				{
					data::ErrorHandler::pushError(data::ErrorCodes::CMOS_Uninitialized, "Attempt to read uninitialized CMOS chip.");
					return 0;
				}
				if (addr + 4 > m_size)
				{
					data::ErrorHandler::pushError(data::ErrorCodes::CMOS_InvalidAddress, String("Invalid Word CMOS location at address: ").add(String::getHexStr(addr, true, 4)));
					return 0;
				}
				if (!DragonRuntime::running().isSupervisor())
				{
					data::ErrorHandler::pushError(data::ErrorCodes::AccessViolation_SupervisorRequired, String("Attempting to write word to CMOS in user mode. Address: ").add(String::getHexStr(addr, true, 4)));
					return 0;
				}
				const u32 v = cast<u32>(value);
				write8(addr, cast<i8>(v >> 24));
				write8(addr + 1, cast<i8>(v >> 16));
				write8(addr + 2, cast<i8>(v >> 8));
				write8(addr + 3, cast<i8>(v));
				return value;
			}

			ostd::ByteStream* CMOS::getByteStream(void)
			{
				m_signalsMaybeSet.store(true, std::memory_order_release);		// (its bytes may change through it)
				return &m_data;
			}
		}
	}
}
