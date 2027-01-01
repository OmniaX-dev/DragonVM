#pragma once

#include <ostd/data/Types.hpp>
#include <ostd/data/Bitfields.hpp>
#include <ostd/utils/Time.hpp>
#include <functional>
#include <atomic>
#include "IMemoryDevice.hpp"
#include "MemoryMapper.hpp"

#include  "../tools/GlobalData.hpp"

namespace dragon
{
	class DragonRuntime;
	namespace hw
	{
		class VirtualCPU
		{
			public: enum class eDebugProfilerTimeUnits { Millis = 0, Secs = 1, Micros = 2, Nanos = 3 };
			// Everything execute() depends on (and changes), as plain bytes: the debugger's
			// history diffs and restores it. saveState() zeroes the padding, so equal states
			// are equal byte for byte.
			public: struct tState
			{
				i32 registers[data::Registers::Last];
				u32 stackFrameSize;
				u32 currentAddr;
				u32 currentOffset;
				i32 interruptHandlerCount;
				i32 subroutineCounter;
				u16 interruptInService[256];
				u8 currentInst;
				u8 currentExtInst;
				i8 currentExtension;    // index in the extension table, -1 = none
				bool halt;
				bool supervisor;
				bool isDebugBreakPoint;
				bool ramDumped;
				bool isOffsetAddressingEnabled;
				bool debugProfilerStarted;
				bool parked;
				bool waiting;
				u8 pending[32];			// interrupts for this core, not taken yet (a bit per vector)
			};
			// Called whenever an interrupt handler is entered (hardware = raised by a device,
			// otherwise by the int instruction).
			public: using InterruptListener = std::function<void(u8 intValue, bool hardware, u32 handlerAddress)>;
			public:
				VirtualCPU(MemoryMapper& memory);
				// Sets SP and FP to the top of the stack (the last word of the RAM).
				void setStackTop(u32 stackTop);
				// Power-on state: every register and flag 0, IP 0, SP / FP at the stack top,
				// supervisor mode, not halted, no interrupt / subroutine pending, no offset addressing. The
				// extensions, the debug mode and the handlers stay.
				void reset(void);
				inline u32 getStackTop(void) const { return m_stackTop; }
				// `reg` is a register operand (index + view, see data::Registers): a half (RxL /
				// RxH) reads zero-extended; writes are truncated to the view's width and change
				// only the view (the whole register for a full view: smaller values are zero-extended).
				inline i32 readRegister(u8 reg) const
				{
					if (!data::Registers::isValid(reg)) return 0x00000000; //TODO: Error
					const u32 value = cast<u32>(m_registers[reg & data::Registers::IndexMask]);
					switch (reg & data::Registers::ViewMask)
					{
						case data::Registers::ViewLow: return cast<i32>(value & 0xFFFF);
						case data::Registers::ViewHigh: return cast<i32>(value >> 16);
						default: return cast<i32>(value);
					}
				}
				inline i32 writeRegister32(u8 reg, i32 value)
				{
					// (a whole register but FL, whose interrupt flag user mode can't change: at once)
					if (reg < data::Registers::Last && reg != data::Registers::FL)
						m_registers[reg] = value;
					else
						write_register(reg, cast<u32>(value));
					return value;
				}
				i16 writeRegister16(u8 reg, i16 value);
				i8 writeRegister8(u8 reg, i8 value);

				// The next bytes at IP (IP moves past them). These and the memory accesses below are
				// defined in VirtualCPUMemory.hpp (VirtualCPU.cpp and CPUExtensions.cpp use them).
				inline i8 fetch8(void);
				inline i16 fetch16(void);
				inline i32 fetch32(void);
				// The CPU's accesses to the bus, as the memory map makes them (the offset, the user
				// checks, the errors), but straight to the RAM when they're all in it.
				inline i8 memRead8(u32 addr);
				inline i16 memRead16(u32 addr);
				inline i32 memRead32(u32 addr);
				inline i8 memWrite8(u32 addr, i8 value);
				inline i16 memWrite16(u32 addr, i16 value);
				inline i32 memWrite32(u32 addr, i32 value);

				// debug_print: the zero-terminated string at addr, to the host's stdout.
				void debugPrint(u32 addr);
				inline static constexpr u32 DebugPrintMaxLength = 4096;

				void pushToStack(i32 value);
				i32 popFromStack(void);

				void pushStackFrame(void);
				void popStackFrame(void);

				inline bool readFlag(u8 flg) const { return flg < 32 && ((cast<u32>(m_registers[data::Registers::FL]) >> flg) & 1) != 0; }
				void setFlag(u8 flg, bool val = true);

				// An interrupt: raised by a device (hardware) or by int. Ignored while interrupts
				// are disabled, except int in user mode (a system call). See trap().
				bool handleInterrupt(u8 intValue, bool hardware);
				// Enters the handler of vector (it must be enabled), in supervisor mode. From user
				// mode it first switches to the kernel stack (CPU control KernelStackTop, unless 0).
				// On the (new) stack, under the handler's stack frame: the previous SP, the previous
				// mode (1 supervisor), then with saveContext (hardware interrupts and faults, which
				// come between any two instructions) RV, S1, S2, OFFSET, FL, then the marker
				// (HardwareInterruptMarker with saveContext, otherwise 0) and an argument count of 0.
				// rti undoes it all (the mode and SP last).
				void trap(u8 vector, bool saveContext);
				// Pushed under an interrupt's stack frame: hardware (the saved registers follow) or 0.
				inline static constexpr u32 HardwareInterruptMarker = 0x48574952;

				bool loadExtension(void);

				// ---- Several cores (the dragon2 CPU) ----
				// The core's number: 0 starts at power-on, the others are parked until started.
				inline void setCoreIndex(u8 index) { m_core = index; }
				inline u8 getCoreIndex(void) const { return m_core; }
				// A parked core runs nothing (the others, after a reset). start(): from ip, in
				// supervisor mode, with interrupts disabled, SP and FP at sp.
				inline bool isParked(void) const { return m_parked.load(std::memory_order_acquire); }
				// Changes whenever a core is parked or started (the runtime's list of the cores to run).
				inline static u32 parkGeneration(void) { return s_parkGeneration.load(std::memory_order_acquire); }
				void start(u32 ip, u32 sp);
				// wfi: no instruction until an interrupt is taken.
				inline void waitForInterrupt(void) { m_waiting = true; }
				inline bool isWaiting(void) const { return m_waiting; }
				// Runs nothing now: parked, halted, or waiting.
				inline bool isIdle(void) const { return m_parked || m_halt || m_waiting; }
				// A hardware interrupt for this core while another one runs: taken before this
				// one's next instruction (as if it had come between two instructions). Safe from any
				// thread (the parallel cores: then the wake hook wakes the core's thread, which takes
				// it). onlyIfIdle: dropped if, when it's taken, a handler of it still runs (the
				// timer's rule, for a core in another thread).
				void postInterrupt(u8 code, bool onlyIfIdle = false);
				inline bool isInterruptPending(u8 code) const { return (m_pending[code >> 3].load(std::memory_order_acquire) & (1 << (code & 7))) != 0; }
				// Something was posted that isn't taken yet.
				inline bool hasPendingInterrupt(void) const { return m_hasPending.load(std::memory_order_acquire); }
				// While the cores run in threads of their own: called by postInterrupt (from any
				// thread), to wake the core's thread. nullptr: one thread runs all the cores.
				using WakeHook = void (*)(VirtualCPU& core);
				inline static void setWakeHook(WakeHook hook) { s_wakeHook = hook; }

				// Runs one instruction. In user mode, an error it causes becomes a fault when the
				// fault's vector is enabled (the error is then dropped and the handler runs).
				bool execute(void);

				inline bool isHalted(void) const { return m_halt; }
				inline u8 getCurrentInstruction(void) const { return m_currentInst; }
				inline bool isInDebugBreakPoint(void) const { return m_isDebugBreakPoint; }
				inline bool isRamDumped(void) const { return m_ramDumped; }
				// Supervisor mode (the BIOS, the boot loader, a kernel) or user mode (programs: no
				// privileged instructions, no writes to protected device registers).
				inline bool isSupervisor(void) const { return m_supervisor; }
				// Also for the debugger's writes to protected devices (the CMOS chip).
				inline void setSupervisor(bool supervisor) { set_mode(supervisor); }
				inline bool isInSubRoutine(void) const { return m_subroutineCounter > 0; }
				inline i32 getSubRoutineCounter(void) const { return m_subroutineCounter; }
				inline data::CPUExtension* getCurrentCPUExtension(void) const { return m_currentExtension; }
				inline u8 getCurrentCPUExtensionInstruction(void) const { return m_currentExtInst; }
				inline bool isOffsetAddressingModeEnabled(void) const { return m_isOffsetAddressingEnabled; }
				inline u32 getCurrentOffset(void) const { return m_currentOffset; }
				inline u32 getStackFrameSize(void) const { return m_stackFrameSize; }
				inline i32 getInterruptHandlerCount(void) const { return m_interruptHandlerCount; }
				// True while a handler of the interrupt is running (entered and not yet returned
				// with rti, also when interrupted by other handlers). Devices check it so they don't
				// raise an interrupt again while its handler is still busy (see the display's VSync).
				inline bool isInterruptInService(u8 code) const { return m_interruptInService[code] != 0; }
				inline bool isDebugModeEnabled(void) const { return m_debugModeEnabled; }
				// The extension with the given opcode (Ext01..Ext16), or nullptr.
				data::CPUExtension* getExtension(u8 opCode) const;

				void saveState(tState& outState) const;
				void loadState(const tState& state);
				inline void setInterruptListener(InterruptListener listener) { m_interruptListener = std::move(listener); }
				// Where debug_print's text goes (nullptr: stdout), e.g. the debugger's console.
				using DebugPrintHandler = std::function<void(const std::string& text)>;
				inline void setDebugPrintHandler(DebugPrintHandler handler) { m_debugPrintHandler = std::move(handler); }
				// debug_drx_load / debug_drx_unload (and loaders outside the machine: notifyDrx):
				// a DRX program loaded at base (image size, id: the DRX header's), or unloaded
				// (loaded false: base only). For the debugger; nullptr: ignored.
				using DrxListener = std::function<void(bool loaded, u32 base, u32 size, u64 id)>;
				inline void setDrxListener(DrxListener listener) { m_drxListener = std::move(listener); }
				inline void notifyDrx(bool loaded, u32 base, u32 size, u64 id) { if (m_drxListener) m_drxListener(loaded, base, size, id); }

				// false (and halts, with an error) if divisor is 0.
				bool check_divisor(i32 divisor);

			private:
				void write_register(u8 reg, u32 value);
				inline void set_parked(bool parked) { m_parked.store(parked, std::memory_order_release); s_parkGeneration.fetch_add(1, std::memory_order_acq_rel); }
				// The RAM's address of the n bytes at the bus address addr, when they're all in the
				// RAM and (with the user checks on) user mode may access them.
				inline bool ram_address(u32 addr, u32 n, bool write, u32& out);
				// The extensions by their opcode (Ext01.. Ext16), after m_extensions changed.
				void index_extensions(void);
				bool execute_instruction(void);
				// False (with a CPU_PrivilegedInstruction error) in user mode.
				bool privileged(const char* what);
				// The error an instruction caused in user mode (errors from firstError on) as a
				// fault, if its vector is enabled: false otherwise (the errors stay).
				bool raise_fault(u32 instructionAddress, size_t firstError);
				// The interrupts posted for this core (postInterrupt), in the order of their vectors.
				void take_pending(void);
				// SP is in a stack the CPU knows (the machine's, the kernel's, the user's).
				bool stack_allowed(u32 sp);
				// Every address from low to high (low <= high) in one of them.
				bool stack_allowed(u32 low, u32 high);
				// Changes the mode, and the memory map's user-mode checks with it.
				void set_mode(bool supervisor);
				// The memory map's checks: on while a user-mode instruction runs and CPU control
				// PermissionMap isn't 0.
				void update_user_checks(void);

			private:
				i32 m_registers[data::Registers::Last];
				u32 m_stackTop { 0 };
				MemoryMapper& m_memory;
				u32 m_stackFrameSize { 0 };
				bool m_halt { false };
				u8 m_currentInst { 0x00 };
				u32 m_currentAddr { 0x0000 };
				bool m_supervisor { true };
				bool m_userInstruction { false };	// a user-mode instruction is running
				u32 m_permissionMapAddress { 0 };	// the map's bytes, for this address (cached)
				const u8* m_permissionMap { nullptr };
				i32 m_interruptHandlerCount { 0 };
				// For each interrupt in service, the handler depth (m_interruptHandlerCount) of its
				// outermost running handler; 0 = not in service. rti clears the entries deeper than
				// the depth it returns to.
				u16 m_interruptInService[256] { };
				bool m_isDebugBreakPoint { false };
				bool m_ramDumped { false };
				bool m_debugModeEnabled { false };
				DebugPrintHandler m_debugPrintHandler { nullptr };
				DrxListener m_drxListener { nullptr };
				i32 m_subroutineCounter { 0 };
				bool m_debugProfilerStarted { false };

				bool m_isOffsetAddressingEnabled { false };
				u32 m_currentOffset { 0x0000 };

				u8 m_core { 0 };
				std::atomic<bool> m_parked { false };	// (other cores' threads look: SendIPI)
				std::atomic<bool> m_waiting { false };		// (other threads look: raiseOnWaitingCore)
				// An instruction turned interrupts on (sflg, ...): the next one runs before any is
				// taken, as after x86's sti. So "sflg InterruptsEnabled; rti" (a kernel back to user
				// mode) takes a pending interrupt after the rti, in user mode, not between the two.
				bool m_interruptShadow { false };
				// Posted interrupts, a bit for each vector (other threads post them), and those that
				// are dropped if a handler of theirs still runs when they're taken.
				std::atomic<u8> m_pending[32] { };
				std::atomic<u8> m_pendingIfIdle[32] { };
				std::atomic<bool> m_hasPending { false };
				inline static WakeHook s_wakeHook { nullptr };
				inline static std::atomic<u32> s_parkGeneration { 0 };

				data::CPUExtension* m_extensions[16];
				data::CPUExtension* m_extensionByCode[16] { };
				data::CPUExtension* m_currentExtension { nullptr };
				u8 m_currentExtInst { 0x00 };

				ostd::Counter m_profilerTimer;
				InterruptListener m_interruptListener { nullptr };

			friend class dragon::DragonRuntime;
		};
	}
}
