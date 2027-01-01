#pragma once

#include <ostd/data/Types.hpp>
#include <ostd/data/Color.hpp>

namespace dragon
{
	// The machine is 32-bit: registers, words and addresses are 32 bits wide, and the
	// address bus has AddressBits lines (addresses are masked with AddressMask).
	using AddressType = u32;
	using WordType = i32;
	namespace hw { class VirtualCPU; }
	namespace data
	{
		inline static constexpr u32 AddressBits = 28;
		inline static constexpr u32 AddressMask = (1u << AddressBits) - 1;    // 0x0FFFFFFF
		inline static constexpr u32 WordSize = 4;
		typedef u32 VDiskID;

		class ErrorCodes
		{
			public:
				inline static constexpr u64 NoError                             =             0x0000000000000000;
				// A protected device register written in user mode (CMOS, keyboard controller, CPU
				// control, the timer's interrupt interval).
				inline static constexpr u64 AccessViolation_SupervisorRequired  =             0x0000000000000001;
				// A user-mode access the permission map doesn't allow (see hw::MemoryMapper).
				inline static constexpr u64 AccessViolation_PageProtection      =             0x0000000000000002;

				inline static constexpr u64 MM_RegionNotFound                     =             0x1000000000000000;
				inline static constexpr u64 MM_AtomicNotSupported                     =             0x1000000000000001;
				inline static constexpr u64 RAM_InvalidAddress                     =             0x1000000000000002;

				inline static constexpr u64 CPU_UnknownInstruction             =             0x2000000000000000;
				inline static constexpr u64 CPU_UnsupportedExtension             =             0x2000000000000001;
				// StartCore / SendIPI with a core the machine doesn't have.
				inline static constexpr u64 CPU_NoSuchCore                     =             0x2000000000000010;
				inline static constexpr u64 CPU_StackOverflow                     =             0x2000000000000002;
				inline static constexpr u64 CPU_DivisionByZero                     =             0x2000000000000003;
				// hlt, rti, umode, the interrupt flag, int to a fault vector: in user mode.
				inline static constexpr u64 CPU_PrivilegedInstruction             =             0x2000000000000004;

				inline static constexpr u64 BIOS_FailedToLoad                     =             0x3000000000000000;
				inline static constexpr u64 BIOS_InvalidSize                     =             0x3000000000000001;
				inline static constexpr u64 BIOS_WriteAttempt                     =             0x3000000000000002;
				inline static constexpr u64 BIOS_InvalidAddress                 =             0x3000000000000003;

				inline static constexpr u64 HardDrive_UnableToMount            =             0x4000000000000000;
				inline static constexpr u64 HardDrive_Uninitialized            =             0x4000000000000001;
				inline static constexpr u64 HardDrive_ReadOverflow                =             0x4000000000000002;
				inline static constexpr u64 HardDrive_WriteOverflow            =             0x4000000000000003;
				inline static constexpr u64 HardDrive_BuffWriteOverflow        =             0x4000000000000004;
				inline static constexpr u64 HardDrive_EmptyBuffer                =             0x4000000000000005;
				inline static constexpr u64 HardDrive_InvalidConfiguration        =             0x4000000000000006;
				inline static constexpr u64 HardDrive_ReadFailed                =             0x4000000000000007;
				inline static constexpr u64 HardDrive_WriteFailed                =             0x4000000000000008;
				inline static constexpr u64 HardDrive_MemoryOverflow            =             0x4000000000000009;
				inline static constexpr u64 HardDrive_InvalidDiskSelected        =             0x400000000000000A;
				inline static constexpr u64 HardDrive_EndOfDisk                =             0x400000000000000B;
				inline static constexpr u64 HardDrive_ControllerReadFailed        =             0x400000000000000C;
				inline static constexpr u64 HardDrive_ControllerWriteFailed    =             0x400000000000000D;
				inline static constexpr u64 HardDrive_DisconnectInvalid        =             0x400000000000000E;
				inline static constexpr u64 HardDrive_DiskAlreadyConnected        =             0x400000000000000F;

				inline static constexpr u64 CMOS_InvalidAddress                =             0x5000000000000000;
				inline static constexpr u64 CMOS_UnableToMount                    =             0x5000000000000001;
				inline static constexpr u64 CMOS_InvalidSize                    =             0x5000000000000002;
				inline static constexpr u64 CMOS_Uninitialized                    =             0x5000000000000003;

				inline static constexpr u64 BIOSVideo_InvalidAddress             =             0x6000000000000000;

				inline static constexpr u64 IntVector_InvalidAddress             =             0x7000000000000000;

				inline static constexpr u64 Graphics_MemoryReadFailed            =             0x8000000000000000;
				inline static constexpr u64 Graphics_MemoryWriteFailed            =             0x8000000000000001;

				inline static constexpr u64 Timer_InvalidAddress                 =             0x9000000000000000;
				inline static constexpr u64 Timer_WriteAttempt                   =             0x9000000000000001;

				inline static constexpr u64 Random_InvalidAddress                =             0xA000000000000000;
				inline static constexpr u64 Random_WriteAttempt                  =             0xA000000000000001;

				inline static constexpr u64 CPUControl_InvalidAddress            =             0xB000000000000000;

				inline static constexpr u64 Serial_InvalidAddress                =             0xC000000000000000;

				inline static constexpr u64 Network_InvalidAddress               =             0xD000000000000000;

				inline static constexpr u64 Crypto_InvalidAddress                =             0xE000000000000000;

				inline static constexpr u64 Clipboard_InvalidAddress             =             0xF000000000000000;

				inline static constexpr u64 SharedFolder_InvalidAddress          =             0xF100000000000000;

				inline static constexpr u64 HostCall_InvalidAddress              =             0xF200000000000000;

		};

		class ErrorHandler
		{
			public: struct tError
			{
				u64 code;
				String text;
				u32 address;		// the bus address being accessed when it happened (see currentAddress)
			};

			// The errors of one thread: the cores that run in threads of their own (see
			// DragonRuntime's parallel cores) each have one, so that an instruction's errors are its
			// own core's. Every other thread uses the main one.
			public: using tErrorStack = std::vector<tError>;

			public:
				inline static void pushError(u64 code, String text) { s_errors->push_back({ code, text, currentAddress }); }
				inline static void pushError(const tError& error) { s_errors->push_back(error); }
				inline static bool hasError(void) { return s_errors->size() > 0; }
				// For the CPU's faults: the errors an instruction pushed are the ones from count()
				// on (the first is the fault's cause); resize() drops them.
				inline static size_t count(void) { return s_errors->size(); }
				inline static const tError& at(size_t i) { return (*s_errors)[i]; }
				inline static void resize(size_t n) { if (n < s_errors->size()) s_errors->resize(n); }
				// The address the memory map is accessing (set by MemoryMapper on every access), in this thread.
				inline static thread_local u32 currentAddress = 0;
				inline static tError popError(void)
				{
					if (s_errors->size() == 0)
						return { ErrorCodes::NoError, "No Errors." };
					tError err = (*s_errors)[s_errors->size() - 1];
					s_errors->pop_back();
					return err;
				}
				// This thread's errors go to `stack` from now on (nullptr: the main stack again).
				inline static void useStack(tErrorStack* stack) { s_errors = (stack != nullptr ? stack : &s_mainErrors); }

			private:
				inline static tErrorStack s_mainErrors;
				inline static thread_local tErrorStack* s_errors = &s_mainErrors;
		};

		class MemoryMapAddresses
		{
			public:
				inline static constexpr u32 BIOS_Start = 0x00000000;
				inline static constexpr u32 BIOS_End   = 0x00FFFFFF;

				inline static constexpr u32 CMOS_Start = 0x01000000;
				inline static constexpr u32 CMOS_End   = 0x0100007F;

				// 256 entries of 5 bytes: status (1, see InterruptVectorStatus), handler address (4).
				inline static constexpr u32 IntVector_Start = 0x01000080;
				inline static constexpr u32 IntVector_End   = 0x0100057F;
				inline static constexpr u32 IntVector_EntrySize = 5;

				inline static constexpr u32 Keyboard_Start = 0x01000580;
				inline static constexpr u32 Keyboard_End   = 0x0100065F;

				inline static constexpr u32 Mouse_Start = 0x01000660;
				inline static constexpr u32 Mouse_End   = 0x0100067F;

				// Read-only: the time since the machine started, and the cycle count (see hw::VirtualTimer).
				inline static constexpr u32 Timer_Start = 0x01000680;
				inline static constexpr u32 Timer_End   = 0x0100069F;

				// Random numbers from the host (see hw::VirtualRandom): reading Int / Float makes a new one.
				inline static constexpr u32 Random_Start = 0x010006A0;
				inline static constexpr u32 Random_End   = 0x010006AF;

				// The CPU's control registers (see hw::VirtualCPUControl): the kernel stack, the
				// user stack, the last fault. Written in supervisor mode only.
				inline static constexpr u32 CPUControl_Start = 0x010006B0;
				inline static constexpr u32 CPUControl_End   = 0x010006EF;

				inline static constexpr u32 NetworkCard_Start = 0x01000700;
				inline static constexpr u32 NetworkCard_End   = 0x0100073F;

				inline static constexpr u32 CryptoDevice_Start = 0x01000740;
				inline static constexpr u32 CryptoDevice_End   = 0x0100075F;

				inline static constexpr u32 ClipboardDevice_Start = 0x01000760;
				inline static constexpr u32 ClipboardDevice_End   = 0x0100077F;

				inline static constexpr u32 SharedFolder_Start = 0x01000780;
				inline static constexpr u32 SharedFolder_End   = 0x010007BF;

				// The host call device (see hw::interface::HostCall): programs of the host, for the guest.
				inline static constexpr u32 HostCall_Start = 0x010007C0;
				inline static constexpr u32 HostCall_End   = 0x010007FF;

				// 0x010006F0 - 0x010006FF, 0x01000800 - 0x0100087F: unused (the old MBR zone; the
				// BIOS loads the boot loader at Memory_Start).

				inline static constexpr u32 DiskInterface_Start = 0x01000880;
				inline static constexpr u32 DiskInterface_End   = 0x010008FF;

				inline static constexpr u32 VideoCardInterface_Start = 0x01000900;
				inline static constexpr u32 VideoCardInterface_End   = 0x010009FF;

				inline static constexpr u32 SerialInterface_Start = 0x01000A00;
				inline static constexpr u32 SerialInterface_End   = 0x01000A3F;

				// dragon2 only: one page each core sees its own copy of (see hw::CoreLocalPage).
				// Plain memory for anything per core: DragonOS keeps the running process's LibTable
				// pointer there. Not mapped on a dragon1.
				inline static constexpr u32 CoreLocal_Start = 0x01001000;
				inline static constexpr u32 CoreLocal_End   = 0x01001FFF;

				// RAM starts here and ends at Memory_Start + (RAM size) - 1 (the machine config's
				// memory.size_kb), at most at Memory_Max.
				inline static constexpr u32 Memory_Start = 0x01010000;
				inline static constexpr u32 Memory_Max   = AddressMask;
		};

		class IBiosVideoPalette
		{
			public:
				virtual ~IBiosVideoPalette(void) = default;
				virtual ostd::Color getColor(u8 col) = 0;
		};

		class BiosVideoDefaultPalette : public IBiosVideoPalette
		{
			public:
				inline BiosVideoDefaultPalette(void)
				{
					m_colors.push_back({ 0, 0, 0 });                // Black
					m_colors.push_back({ 157, 157, 157 });            // Gray
					m_colors.push_back({ 255, 255, 255 });            // White
					m_colors.push_back({ 190, 38, 51 });            // Red
					m_colors.push_back({ 224, 111, 139 });            // Pink
					m_colors.push_back({ 73, 60, 43 });                // Brown
					m_colors.push_back({ 164, 100, 34 });            // Dark Orange
					m_colors.push_back({ 235, 137, 49 });            // Orange
					m_colors.push_back({ 247, 226, 107 });            // Yellow
					m_colors.push_back({ 47, 80, 42 });                // Dark Green
					m_colors.push_back({ 68, 137, 26 });            // Green
					m_colors.push_back({ 163, 206, 39 });            // Lime
					m_colors.push_back({ 27, 38, 50 });                // Dark Blue
					m_colors.push_back({ 0, 87, 132 });                // Blue
					m_colors.push_back({ 49, 162, 242 });            // Light Blue
					m_colors.push_back({ 178, 220, 239 });            // Sky
					// 16 - 231: a cube, 6 steps of red, green and blue. 232 - 255: grays. (As in the 256
					// color terminals. DScript has the same in libcore's palette.ds.)
					auto level = [](i32 step) { return cast<u8>(step == 0 ? 0 : 55 + step * 40); };
					for (i32 i = 0; i < 216; i++)
						m_colors.push_back({ level(i / 36), level(i / 6 % 6), level(i % 6) });
					for (i32 i = 0; i < 24; i++)
					{
						const u8 gray = cast<u8>(8 + i * 10);
						m_colors.push_back({ gray, gray, gray });
					}
				}

				inline ostd::Color getColor(u8 col) override
				{
					if (col >= m_colors.size()) return { 0, 0, 0 };
					return m_colors[col];
				}

			protected:
				std::vector<ostd::Color> m_colors;
		};

		class CustomText16Palette : public IBiosVideoPalette
		{
			public:
				inline CustomText16Palette(void)
				{
					loadDefaults();
				}

				inline void loadDefaults(void)
				{
					m_colors.clear();
					for (i32 i = 0; i < 256; i++)
						m_colors.push_back(m_defaults.getColor(cast<u8>(i)));
				}

				// Colors first, first + 1, ...: r, g, b each. The others stay as they are.
				inline void setColors(const u8* rgb, u32 first, u32 count)
				{
					for (u32 i = 0; i < count && first + i < m_colors.size(); i++, rgb += 3)
						m_colors[first + i] = ostd::Color(rgb[0], rgb[1], rgb[2]);
				}

				inline ostd::Color getColor(u8 col) override
				{
					if (col >= m_colors.size()) return { 0, 0, 0 };
					return m_colors[col];
				}

			protected:
				std::vector<ostd::Color> m_colors;
				BiosVideoDefaultPalette m_defaults;
		};

		// A register operand is one byte: the register index (bits 0-5) and the view (bits 6-7):
		// the whole register, or its low / high 16 bits (R1L, R1H, ...). Reading a half gives
		// it zero-extended; writing a half changes only that half. Writes are truncated to the
		// view's width (and zero-extended within it: movb R1, x sets R1 to x).
		class Registers
		{
			public:
				inline static constexpr u8 IP = 0x00;
				inline static constexpr u8 SP = 0x01;
				inline static constexpr u8 FP = 0x02;
				inline static constexpr u8 RV = 0x03;
				inline static constexpr u8 PP = 0x04;
				inline static constexpr u8 FL = 0x05;
				inline static constexpr u8 ACC = 0x06;
				inline static constexpr u8 S1 = 0x07;
				inline static constexpr u8 S2 = 0x08;
				inline static constexpr u8 OFFSET = 0x09;
				inline static constexpr u8 R1 = 0x0A;
				inline static constexpr u8 R2 = 0x0B;
				inline static constexpr u8 R3 = 0x0C;
				inline static constexpr u8 R4 = 0x0D;
				inline static constexpr u8 R5 = 0x0E;
				inline static constexpr u8 R6 = 0x0F;
				inline static constexpr u8 R7 = 0x10;
				inline static constexpr u8 R8 = 0x11;
				inline static constexpr u8 R9 = 0x12;
				inline static constexpr u8 R10 = 0x13;
				inline static constexpr u8 R11 = 0x14;
				inline static constexpr u8 R12 = 0x15;
				inline static constexpr u8 R13 = 0x16;
				inline static constexpr u8 R14 = 0x17;
				inline static constexpr u8 R15 = 0x18;
				inline static constexpr u8 R16 = 0x19;
				inline static constexpr u8 R17 = 0x1A;
				inline static constexpr u8 R18 = 0x1B;
				inline static constexpr u8 R19 = 0x1C;
				inline static constexpr u8 R20 = 0x1D;

				inline static constexpr u8 Last = 0x1E;

				inline static constexpr u8 FirstGeneral = R1;
				inline static constexpr u8 GeneralCount = 20;

				inline static constexpr u8 IndexMask = 0x3F;
				inline static constexpr u8 ViewMask = 0xC0;
				inline static constexpr u8 ViewFull = 0x00;
				inline static constexpr u8 ViewLow = 0x40;        // RxL: bits 0-15
				inline static constexpr u8 ViewHigh = 0x80;        // RxH: bits 16-31

				inline static constexpr u8 low(u8 reg) { return cast<u8>((reg & IndexMask) | ViewLow); }
				inline static constexpr u8 high(u8 reg) { return cast<u8>((reg & IndexMask) | ViewHigh); }
				inline static constexpr u8 general(u8 n) { return cast<u8>(FirstGeneral + n - 1); }    // R<n>, n in 1..20
				inline static constexpr bool isValid(u8 reg) { return (reg & IndexMask) < Last && (reg & ViewMask) != ViewMask; }
		};

		// A stack frame (VirtualCPU::pushStackFrame()), in words above FP: the saved stack frame
		// size, FP, IP, ACC, PP, R20..R1, then the arguments count and the arguments.
		class StackFrameLayout
		{
			public:
				inline static constexpr u32 FrameSize = 1;
				inline static constexpr u32 SavedFP = 2;
				inline static constexpr u32 SavedIP = 3;
				inline static constexpr u32 SavedACC = 4;
				inline static constexpr u32 SavedPP = 5;
				inline static constexpr u32 ArgCount = 6 + Registers::GeneralCount;            // 26
				inline static constexpr u32 savedGeneral(u32 n) { return ArgCount - n; }    // R<n>
				inline static constexpr u32 argument(u32 i, u32 count) { return ArgCount + count - i; }    // i-th (0-based) pushed argument
				// The saved words (frame size .. R1), without the arguments count.
				inline static constexpr u32 SavedWords = ArgCount - 1;
		};

		class Flags
		{
			public:
				inline static constexpr u8 InterruptsEnabled = 0;
				inline static constexpr u8 OffsetModeEnabled = 1;
		};

		// An interrupt vector entry's status byte: bits.
		class InterruptVectorStatus
		{
			public:
				inline static constexpr u8 Enabled = 0x01;
				// int in user mode may call it (a system call); otherwise a privileged instruction.
				inline static constexpr u8 UserCallable = 0x02;
				// (0xFF, the old "enabled": both)
		};

		class InterruptCodes
		{
			public:
				// Faults (CPU exceptions): raised by an instruction that fails in user mode, when
				// the vector is enabled (otherwise, and in supervisor mode, the machine stops with
				// the error, as before). The CPU control registers tell the fault's IP and address.
				inline static constexpr u8 Fault_DivisionByZero = 0x00;
				inline static constexpr u8 Fault_InvalidInstruction = 0x01;
				inline static constexpr u8 Fault_PrivilegedInstruction = 0x02;
				inline static constexpr u8 Fault_AccessViolation = 0x03;
				inline static constexpr u8 Fault_StackOverflow = 0x04;
				inline static constexpr u8 Fault_General = 0x05;
				inline static constexpr u8 LastFault = 0x0F;		// 0x00 - 0x0F: reserved for faults

				inline static constexpr u8 DiskInterfaceFFinished = 0x80;
				inline static constexpr u8 KeyPressed = 0xA0;
				inline static constexpr u8 KeyReleased = 0xA1;
				inline static constexpr u8 TextEntered = 0xA2;
				inline static constexpr u8 MouseEvent = 0xA3;

				// Raised at every tick of the screen timer (display.redraw_rate), in every
				// video mode, unless its previous handler is still running (then that tick is skipped).
				inline static constexpr u8 VSync = 0xE0;
				// A GPU Fence command with the Interrupt flag (see hw::gpu::GPU) was done.
				inline static constexpr u8 GPU = 0xE1;
				// Every Timer InterruptInterval milliseconds (0: off), unless its previous handler
				// is still running.
				inline static constexpr u8 Timer = 0xC0;

				inline static String getInterruptName(u8 code)
				{
					switch (code)
					{
						case DiskInterfaceFFinished:     return "Disk_Interface_Finished";
						case KeyPressed:                 return "Key_Pressed";
						case KeyReleased:                 return "Key_Released";
						case TextEntered:                 return "Text_Entered";
						case MouseEvent:                  return "Mouse_Event";
						case VSync:                       return "VSync";
						case GPU:                         return "GPU";
						case Timer:                       return "Timer";
						case Fault_DivisionByZero:        return "Fault_Division_By_Zero";
						case Fault_InvalidInstruction:    return "Fault_Invalid_Instruction";
						case Fault_PrivilegedInstruction: return "Fault_Privileged_Instruction";
						case Fault_AccessViolation:       return "Fault_Access_Violation";
						case Fault_StackOverflow:         return "Fault_Stack_Overflow";
						case Fault_General:               return "Fault_General";
						default:                        return "UNKNOWN";
					}
					return "UNKNOWN";
				}
		};

		class SystemSignals
		{
			public:
				inline static constexpr u8 Reboot                = 0x00;
				inline static constexpr u8 PowerOff              = 0x01;	// the machine stops, and dvm's window closes
		};

		// CMOS MachineFlags: properties of the machine itself, set by the runtime at every start
		// and reset, changed by supervisor code.
		class MachineFlags
		{
			public:
				// ESC (released) closes the VM's window. Set at start and on reset; a kernel clears it
				// when the system should get ESC like any other key (DragonOS: before starting dinit).
				inline static constexpr u8 EscapeQuits           = 0x00;
				// Bits 1-2: whose pointer the user sees in the pixel mode (display.cursor):
				// tCursorModes. Host: the host's only, so a guest doesn't draw one.
				inline static constexpr u8 CursorModeShift       = 0x01;
				inline static constexpr u8 CursorModeMask        = (3 << CursorModeShift);
				struct tCursorModes
				{
					inline static constexpr u8 Both = 0;		// the host's and the guest's
					inline static constexpr u8 Guest = 1;		// the host's hidden over the screen
					inline static constexpr u8 Host = 2;
				};
				inline static constexpr u8 Default               = (1 << EscapeQuits);
				inline static constexpr u8 withCursorMode(u8 mode) { return cast<u8>(Default | ((mode & 3) << CursorModeShift)); }
		};

		// CMOS BiosFlash: what the runtime says at every start and reset (src/tools/BiosFlash.hpp).
		class BiosFlashStates
		{
			public:
				inline static constexpr u8 None                  = 0;
				inline static constexpr u8 Flashed               = 1;		// the BIOS shows its flash screen
				inline static constexpr u8 FlashedNoScreen       = 2;
		};

		class CMOSRegisters
		{
			public:
				inline static constexpr u8 MemoryStart            = 0x00;
				inline static constexpr u8 MemorySize             = 0x04;
				inline static constexpr u8 ClockSpeed             = 0x08;
				inline static constexpr u8 ScreenWidth            = 0x0C;
				inline static constexpr u8 ScreenHeight           = 0x10;
				inline static constexpr u8 StackSize              = 0x14;
				inline static constexpr u8 ScreenRedrawRate       = 0x18;
				inline static constexpr u8 BootDisk               = 0x19;
				inline static constexpr u8 MachineFlags           = 0x1A;
				inline static constexpr u8 StartedFrom            = 0x1B;
				inline static constexpr u8 BootEntry              = 0x1C;
				inline static constexpr u8 BiosFlash              = 0x1D;	// BiosFlashStates
				inline static constexpr u8 SingleColorForeground  = 0x20;	// 0xRRGGBBAA, 0: the machine file's
				inline static constexpr u8 SingleColorBackground  = 0x24;
				inline static constexpr u8 SystemSignals          = 0x72;
				inline static constexpr u8 HeapStart              = 0x74;
				inline static constexpr u8 HeapEnd                = 0x78;

				inline static constexpr u8 DiskList               = 0x7C;

				// For the tools (the debugger's CMOS Manager). liveData: written by the
				// runtime at every start (DragonRuntime::initMachine()), so editing it only
				// lasts until the next start.
				public: struct tRegisterInfo
				{
					u8 address;
					u8 size;
					const char* name;
					bool liveData;
					const char* description;
				};
				inline static constexpr tRegisterInfo List[] = {
					{ MemoryStart,        4, "MemoryStart",        true,    "First address of the RAM" },
					{ MemorySize,        4, "MemorySize",        true,    "Size of the RAM, in bytes" },
					{ ClockSpeed,        4, "ClockSpeed",        true,    "Clock rate (Hz)" },
					{ ScreenWidth,        4, "ScreenWidth",        true,    "Text columns" },
					{ ScreenHeight,        4, "ScreenHeight",        true,    "Text rows" },
					{ StackSize,        4, "StackSize",            true,    "Stack size (bytes)" },
					{ ScreenRedrawRate,    1, "ScreenRedrawRate",    true,    "Screen redraws per second" },
					{ BootDisk,            1, "BootDisk",            false,    "Disk the BIOS boots from (if it has no system: the first other one that has)" },
					{ MachineFlags,        1, "MachineFlags",        true,    "Machine properties (bit 0: ESC closes the VM; bits 1-2: the pointers shown, display.cursor)" },
					{ StartedFrom,        1, "StartedFrom",        true,    "Disk the BIOS really started from, + 1 (0: none yet)" },
					{ BootEntry,        1, "BootEntry",            false,    "Boot loader of /init/boot.cfg the BIOS tries first (from 0)" },
					{ BiosFlash,        1, "BiosFlash",            true,    "1: the BIOS was just flashed (it shows its screen), 2: without the screen, 0: not" },
					{ SingleColorForeground, 4, "SingleColorFg",   false,    "The single color mode's text color, 0xRRGGBBAA (0: the machine file's)" },
					{ SingleColorBackground, 4, "SingleColorBg",   false,    "The single color mode's background, 0xRRGGBBAA (0: the machine file's)" },
					{ SystemSignals,            2, "SystemSignals",            false,    "Bitfield for system-wide signals" },
					{ HeapStart,            4, "HeapStart",            false,    "BIOS Heap start address" },
					{ HeapEnd,            4, "HeapEnd",            false,    "BIOS Heap end address" },
					{ DiskList,            4, "DiskList",            true,    "Connected disks (bit n: disk n)" }
				};
		};

		class DPTStructure
		{
			public: struct tFlags {
				inline static constexpr u8 Boot             = 0;
				inline static constexpr u8 Init             = 1;
			};
			public:

				inline static constexpr u16 DPTID                                = 0x000;
				inline static constexpr u16 DPTVersionMaj                        = 0x002;
				inline static constexpr u16 DPTVersionMin                        = 0x003;
				inline static constexpr u16 PartitionCount                        = 0x004;

				inline static constexpr u16 EntriesStart                        = 0x060;

				inline static constexpr u16 EntryStartAddress                    = 0x000;
				inline static constexpr u16 EntryPartitionSize                    = 0x004;
				inline static constexpr u16 EntryFlags                            = 0x008;
				inline static constexpr u16 EntryUid                            = 0x00A;	// 16 bytes (0.4; before: reserved, 0xFF)
				inline static constexpr u16 EntryPartitionLabel                = 0x024;



				// Disk layout: the DPT block at the start of the disk (4096 bytes: a
				// 96-byte header, 40 entries of 100 bytes), then the partitions.
				inline static constexpr u32 DiskAddress                        = 0x000000;
				inline static constexpr u16 DPT_ID_CODE                        = 0xF1CA;
				inline static constexpr u16 HeaderSizeBytes                    = 96;
				inline static constexpr u16 HeaderReservedSizeBytes            = HeaderSizeBytes - PartitionCount - 1;    // 91
				inline static constexpr u16 EntrySizeBytes                        = 100;
				inline static constexpr u16 EntryLabelSizeBytes                = 64;
				inline static constexpr u16 EntryUidSizeBytes                    = 16;
				inline static constexpr u16 EntryReservedSizeBytes                = 10;	// after the uid
				inline static constexpr u8 MaxPartCount                        = 40;
				inline static constexpr u16 DPTBlockSizeBytes                    = HeaderSizeBytes + EntrySizeBytes * MaxPartCount;    // 4096
				inline static constexpr u8 CurrentDPTVersionMaj                 = 0x00;
				inline static constexpr u8 CurrentDPTVersionMin                 = 0x04;
				inline static constexpr u32 DiskStartAddr                         = DiskAddress + DPTBlockSizeBytes;



				inline static constexpr u16 BootPart_IDAddr                    = 0x0000;
				inline static constexpr u16 BootPart_CodeStart                    = 0x0020;
				inline static constexpr u16 BootPart_ID_CODE                    = 0xF1C4;
				inline static constexpr u32 BootPart_CodeSizeBytes                = 1048576;
				inline static constexpr u8 BootPart_HeaderSizeBytes            = 32;
				// The init partition (flags Boot and Init): a DFS partition, with InitListPath, the boot
				// loaders the BIOS can start (each a DRX in a partition, named by its uid), or (before)
				// the boot loader itself in InitImagePath.
				inline static constexpr const char* InitListPath             = "/init/boot.cfg";
				inline static constexpr const char* InitImagePath            = "/init/boot.img";
		};

		class CPUExtension
		{
			public:
				inline virtual ~CPUExtension(void) {  }
				inline CPUExtension(u8 code, String name) : m_code(code), m_name(name) {  }
				virtual String getOpCodeString(u8 opCode) = 0;
				virtual u8 getInstructionSIze(u8 opCode) = 0;
				virtual bool execute(hw::VirtualCPU& vcpu) = 0;

			public:
				u8 m_code { 0x00 };
				String m_name { "" };
		};

		class OpCodes
		{
			public:
				inline static constexpr u8 NoOp = 0x00;
				inline static constexpr u8 DEBUG_Break = 0x01;
				// umode: in supervisor mode, switches to user mode (operand 0; other values: no
				// change); in user mode a privileged instruction.
				inline static constexpr u8 ModeImm = 0x02;
				inline static constexpr u8 DEBUG_StartProfile = 0x03;
				inline static constexpr u8 DEBUG_StopProfile = 0x04;
				inline static constexpr u8 DEBUG_DumpRAM = 0x05;
				// debug_print: prints the zero-terminated string at an address to the host's
				// terminal (stdout). Always assembled and run, debug mode or not.
				inline static constexpr u8 DEBUG_PrintImm = 0x06;
				inline static constexpr u8 DEBUG_PrintReg = 0x07;
				// debug_drx_load reg: a DRX program was loaded; reg points to { base, image size,
				// id high, id low } (u32s). debug_drx_unload reg: the program at base (reg) is gone.
				// For the debugger (source-level debugging of relocated programs): always
				// assembled and run, a no-op without a debugger.
				inline static constexpr u8 DEBUG_DrxLoad = 0x08;
				inline static constexpr u8 DEBUG_DrxUnload = 0x09;

				inline static constexpr u8 MovImmReg = 0x10;
				inline static constexpr u8 MovRegReg = 0x11;
				inline static constexpr u8 MovRegMem = 0x12;
				inline static constexpr u8 MovMemReg = 0x13;
				inline static constexpr u8 MovImmMem = 0x14;
				inline static constexpr u8 MovDerefRegReg = 0x15;
				// inline static constexpr u8 MovImmRegOffReg = 0x16;
				inline static constexpr u8 MovDerefRegMem = 0x17;
				inline static constexpr u8 MovRegDerefReg = 0x18;
				inline static constexpr u8 MovMemDerefReg = 0x19;
				inline static constexpr u8 MovImmDerefReg = 0x1A;
				inline static constexpr u8 MovDerefRegDerefReg = 0x1B;

				inline static constexpr u8 MovByteImmMem = 0x20;
				inline static constexpr u8 MovByteDerefRegMem = 0x21;
				inline static constexpr u8 MovByteImmDerefReg = 0x22;
				inline static constexpr u8 MovByteRegDerefReg = 0x23;
				inline static constexpr u8 MovByteMemDerefReg = 0x24;
				inline static constexpr u8 MovByteDerefRegDerefReg = 0x25;
				inline static constexpr u8 MovByteMemReg = 0x26;
				inline static constexpr u8 MovByteImmReg = 0x27;
				inline static constexpr u8 MovByteDerefRegReg = 0x28;
				inline static constexpr u8 MovByteRegMem = 0x29;

				// 16-bit moves (movw), like the byte moves.
				inline static constexpr u8 MovWordImmMem = 0x80;
				inline static constexpr u8 MovWordDerefRegMem = 0x81;
				inline static constexpr u8 MovWordImmDerefReg = 0x82;
				inline static constexpr u8 MovWordRegDerefReg = 0x83;
				inline static constexpr u8 MovWordMemDerefReg = 0x84;
				inline static constexpr u8 MovWordDerefRegDerefReg = 0x85;
				inline static constexpr u8 MovWordMemReg = 0x86;
				inline static constexpr u8 MovWordImmReg = 0x87;
				inline static constexpr u8 MovWordDerefRegReg = 0x88;
				inline static constexpr u8 MovWordRegMem = 0x89;

				inline static constexpr u8 AddRegReg = 0x30;
				inline static constexpr u8 AddImmReg = 0x31;
				inline static constexpr u8 SubRegReg = 0x32;
				inline static constexpr u8 SubImmReg = 0x33;
				inline static constexpr u8 MulRegReg = 0x34;
				inline static constexpr u8 MulImmReg = 0x35;
				inline static constexpr u8 DivRegReg = 0x36;
				inline static constexpr u8 DivImmReg = 0x37;

				inline static constexpr u8 IncReg = 0x40;
				inline static constexpr u8 DecReg = 0x41;

				inline static constexpr u8 PushImm = 0x50;
				inline static constexpr u8 PushReg = 0x51;
				inline static constexpr u8 PopReg = 0x52;
				inline static constexpr u8 CallImm = 0x53;
				inline static constexpr u8 CallReg = 0x54;
				inline static constexpr u8 Ret = 0x55;
				inline static constexpr u8 ArgReg = 0x56;

				inline static constexpr u8 LShiftRegImm = 0x60;
				inline static constexpr u8 LShiftRegReg = 0x61;
				inline static constexpr u8 RShiftRegImm = 0x62;
				inline static constexpr u8 RShiftRegReg = 0x63;
				inline static constexpr u8 AndRegImm = 0x64;
				inline static constexpr u8 AndRegReg = 0x65;
				inline static constexpr u8 OrRegImm = 0x66;
				inline static constexpr u8 OrRegReg = 0x67;
				inline static constexpr u8 XorRegImm = 0x68;
				inline static constexpr u8 XorRegReg = 0x69;
				inline static constexpr u8 NotReg = 0x6A;
				inline static constexpr u8 NegReg = 0x6B;
				inline static constexpr u8 NegByteReg = 0x6C;

				inline static constexpr u8 JmpNotEqImm = 0x70;
				inline static constexpr u8 JmpNotEqReg = 0x71;
				inline static constexpr u8 JmpEqImm = 0x72;
				inline static constexpr u8 JmpEqReg = 0x73;
				inline static constexpr u8 JmpGrImm = 0x74;
				inline static constexpr u8 JmpGrReg = 0x75;
				inline static constexpr u8 JmpLessImm = 0x76;
				inline static constexpr u8 JmpLessReg = 0x77;
				inline static constexpr u8 JmpGeImm = 0x78;
				inline static constexpr u8 JmpGeReg = 0x79;
				inline static constexpr u8 JmpLeImm = 0x7A;
				inline static constexpr u8 JmpLeReg = 0x7B;
				inline static constexpr u8 Jmp = 0x7C;
				// Unsigned conditional jumps (the operand compared with ACC, as u32s).
				inline static constexpr u8 JmpGrUImm = 0x90;
				inline static constexpr u8 JmpGrUReg = 0x91;
				inline static constexpr u8 JmpLessUImm = 0x92;
				inline static constexpr u8 JmpLessUReg = 0x93;
				inline static constexpr u8 JmpGeUImm = 0x94;
				inline static constexpr u8 JmpGeUReg = 0x95;
				inline static constexpr u8 JmpLeUImm = 0x96;
				inline static constexpr u8 JmpLeUReg = 0x97;

				inline static constexpr u8 Ext01 = 0xE0;
				inline static constexpr u8 Ext02 = 0xE1;
				inline static constexpr u8 Ext03 = 0xE2;
				inline static constexpr u8 Ext04 = 0xE3;
				inline static constexpr u8 Ext05 = 0xE4;
				inline static constexpr u8 Ext06 = 0xE5;
				inline static constexpr u8 Ext07 = 0xE6;
				inline static constexpr u8 Ext08 = 0xE7;
				inline static constexpr u8 Ext09 = 0xE8;
				inline static constexpr u8 Ext10 = 0xE9;
				inline static constexpr u8 Ext11 = 0xEA;
				inline static constexpr u8 Ext12 = 0xEB;
				inline static constexpr u8 Ext13 = 0xEC;
				inline static constexpr u8 Ext14 = 0xED;
				inline static constexpr u8 Ext15 = 0xEE;
				inline static constexpr u8 Ext16 = 0xEF;

				inline static constexpr u8 ZeroFlag = 0xF0;
				inline static constexpr u8 SetFlag = 0xF1;
				inline static constexpr u8 ToggleFlag = 0xF2;
				inline static constexpr u8 RetInt = 0xFC;
				inline static constexpr u8 IntImm = 0xFD;
				inline static constexpr u8 IntReg = 0xFE;
				inline static constexpr u8 Halt = 0xFF;

				// For the instruction being executed: if it's an extension instruction, these
				// describe it (whatever opCode is).
				static String getOpCodeString(u8 opCode);
				static u8 getInstructionSIze(u8 opCode);
				// Just the base instruction set (extension opcodes are "ExtNN", size 1).
				static String getBaseOpCodeString(u8 opCode);
				static u8 getBaseInstructionSize(u8 opCode);
		};

		class DefaultValues
		{
			public:
				// RAM size (machine config: memory.size_kb), in KiB. At least the boot loader's
				// 4 MiB (the BIOS loads it at the RAM start) and a 64 KiB stack (at the end of the RAM).
				inline static constexpr u32 DefaultRAMSizeKB = 65536;
				inline static constexpr u32 BootLoaderSizeKB = 4096;
				inline static constexpr u32 MinRAMSizeKB = BootLoaderSizeKB + 16384;
				inline static constexpr u32 MaxRAMSizeKB = (MemoryMapAddresses::Memory_Max - MemoryMapAddresses::Memory_Start + 1) / 1024;
				inline static constexpr u32 DefaultStackSize = 0x200000;
				// Cores (machine config: cpu.cores; more than 1: cpu.model dragon2).
				inline static constexpr u32 MaxCores = 16;
				// Bytes the disk interface copies per cycle (machine config: disk_interface.block_size).
				inline static constexpr u32 DefaultDiskBlockSize = 1024;
				inline static constexpr u32 MinDiskBlockSize = 1;
				inline static constexpr u32 MaxDiskBlockSize = 1024 * 1024;
				// The screen, in characters (machine config: display.columns, display.rows). The BIOS's and
				// the boot loader's screens need the smallest one, coordinates have to fit in a byte.
				inline static constexpr i32 DefaultScreenColumns = 90;
				inline static constexpr i32 MinScreenColumns = 80;
				inline static constexpr i32 MaxScreenColumns = 240;
				inline static constexpr i32 DefaultScreenRows = 21;
				inline static constexpr i32 MinScreenRows = 20;
				inline static constexpr i32 MaxScreenRows = 100;
		};
	}
}
