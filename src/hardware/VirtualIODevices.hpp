#pragma once

#include <deque>
#include "IMemoryDevice.hpp"
#include "../tools/GlobalData.hpp"
#include "../tools/LegacyOstdSerial.hpp"
#include "gpu/GPU.hpp"
#include <fstream>
#include <chrono>
#include <ostd/math/Random.hpp>
#include <unordered_map>
#include <random>
#include <functional>
#include <atomic>

namespace dragon
{
	namespace hw
	{
		class VirtualHardDrive;
		class MemoryMapper;
		class VirtualCPU;
		class VirtualRAM;

		class VirtualBIOS : public IMemoryDevice
		{
			public:
				inline VirtualBIOS(void) { m_initialized = 0; }
				inline VirtualBIOS(const String& biosFilePath) { init(biosFilePath); }
				void init(const String& biosFilePath);
				i8 read8(u32 addr) override;
				i32 read32(u32 addr) override;
				i8 write8(u32 addr, i8 value) override;
				i32 write32(u32 addr, i32 value) override;

				ostd::ByteStream* getByteStream(void) override;

			private:
				ostd::ByteStream m_bios;
				bool m_initialized { false };
		};
		class InterruptVector : public IMemoryDevice
		{
			public:
				InterruptVector(void);
				// Power-on state (no handlers).
				inline void reset(void) { std::fill(m_data.begin(), m_data.end(), 0x00); }
				i8 read8(u32 addr) override;
				i32 read32(u32 addr) override;
				i8 write8(u32 addr, i8 value) override;
				i32 write32(u32 addr, i32 value) override;

				ostd::ByteStream* getByteStream(void) override;

			private:
				ostd::ByteStream m_data;
		};
		class VirtualKeyboard : public IMemoryDevice
		{
			public: enum class eKeys
			{
				Delete                                = (i16)'\x7F',
				Return                                = (i16)'\r',
				Escape                                = (i16)'\x1B',
				Backspace                            = (i16)'\b',
				Tab                                    = (i16)'\t',
				Spacebar                            = (i16)' ',
				ExclamationMark                        = (i16)'!',
				DoubleQuote                            = (i16)'"',
				Hash                                = (i16)'#',
				Percent                                = (i16)'%',
				DollarSign                            = (i16)'$',
				Ampersand                            = (i16)'&',
				SingleQuote                            = (i16)'\'',
				LeftParenthesis                        = (i16)'(',
				RightParenthesis                    = (i16)')',
				Asterisk                            = (i16)'*',
				Plus                                = (i16)'+',
				Comma                                = (i16)',',
				Minus                                = (i16)'-',
				Period                                = (i16)'.',
				ForwardSlash                        = (i16)'/',
				Num0                                = (i16)'0',
				Num1                                = (i16)'1',
				Num2                                = (i16)'2',
				Num3                                = (i16)'3',
				Num4                                = (i16)'4',
				Num5                                = (i16)'5',
				Num6                                = (i16)'6',
				Num7                                = (i16)'7',
				Num8                                = (i16)'8',
				Num9                                = (i16)'9',
				Colon                                = (i16)':',
				Semicolon                            = (i16)';',
				LessThan                            = (i16)'<',
				Equals                                = (i16)'=',
				GreaterThan                            = (i16)'>',
				QuestionMark                        = (i16)'?',
				AtSign                                = (i16)'@',

				UpperCase_A                            = (i16)'A',
				UpperCase_B                            = (i16)'B',
				UpperCase_C                            = (i16)'C',
				UpperCase_D                            = (i16)'D',
				UpperCase_E                            = (i16)'E',
				UpperCase_F                            = (i16)'F',
				UpperCase_G                            = (i16)'G',
				UpperCase_H                            = (i16)'H',
				UpperCase_I                            = (i16)'I',
				UpperCase_J                            = (i16)'J',
				UpperCase_K                            = (i16)'K',
				UpperCase_L                            = (i16)'L',
				UpperCase_M                            = (i16)'M',
				UpperCase_N                            = (i16)'N',
				UpperCase_O                            = (i16)'O',
				UpperCase_P                            = (i16)'P',
				UpperCase_Q                            = (i16)'Q',
				UpperCase_R                            = (i16)'R',
				UpperCase_S                            = (i16)'S',
				UpperCase_T                            = (i16)'T',
				UpperCase_U                            = (i16)'U',
				UpperCase_V                            = (i16)'V',
				UpperCase_W                            = (i16)'W',
				UpperCase_X                            = (i16)'X',
				UpperCase_Y                            = (i16)'Y',
				UpperCase_Z                            = (i16)'Z',

				LeftBracket                            = (i16)'[',
				BackSlash                            = (i16)'\\',
				RightBracket                        = (i16)']',
				Caret                                = (i16)'^',
				Underscore                            = (i16)'_',
				BackQuote                            = (i16)'`',
				LowerCase_a                            = (i16)'a',
				LowerCase_b                            = (i16)'b',
				LowerCase_c                            = (i16)'c',
				LowerCase_d                            = (i16)'d',
				LowerCase_e                            = (i16)'e',
				LowerCase_f                            = (i16)'f',
				LowerCase_g                            = (i16)'g',
				LowerCase_h                            = (i16)'h',
				LowerCase_i                            = (i16)'i',
				LowerCase_j                            = (i16)'j',
				LowerCase_k                            = (i16)'k',
				LowerCase_l                            = (i16)'l',
				LowerCase_m                            = (i16)'m',
				LowerCase_n                            = (i16)'n',
				LowerCase_o                            = (i16)'o',
				LowerCase_p                            = (i16)'p',
				LowerCase_q                            = (i16)'q',
				LowerCase_r                            = (i16)'r',
				LowerCase_s                            = (i16)'s',
				LowerCase_t                            = (i16)'t',
				LowerCase_u                            = (i16)'u',
				LowerCase_v                            = (i16)'v',
				LowerCase_w                            = (i16)'w',
				LowerCase_x                            = (i16)'x',
				LowerCase_y                            = (i16)'y',
				LowerCase_z                            = (i16)'z',

				LeftCTRL                             = (i16)0x0100,
				RightCTRL                             = (i16)0x0101,
				LeftALT                             = (i16)0x0102,
				RightALT                             = (i16)0x0103,
				LeftShift                             = (i16)0x0104,
				RightShift                             = (i16)0x0105,

				KeyPadDivide                        = (i16)0x0106,
				KeyPadMultiply                        = (i16)0x0107,
				KeyPadMinus                            = (i16)0x0108,
				KeyPadPlus                            = (i16)0x0109,
				KeyPadEnter                            = (i16)0x010A,
				KeyPad1                                = (i16)0x010B,
				KeyPad2                                = (i16)0x010C,
				KeyPad3                                = (i16)0x010D,
				KeyPad4                                = (i16)0x010E,
				KeyPad5                                = (i16)0x010F,
				KeyPad6                                = (i16)0x0110,
				KeyPad7                                = (i16)0x0111,
				KeyPad8                                = (i16)0x0112,
				KeyPad9                                = (i16)0x0113,
				KeyPad0                                = (i16)0x0114,
				KeyPadPeriod                        = (i16)0x0115,

				PrintScreen                            = (i16)0x0116,
				Insert                                = (i16)0x0117,
				Home                                = (i16)0x0118,
				PageUp                                = (i16)0x0119,
				End                                    = (i16)0x011A,
				PageDown                            = (i16)0x011B,
				RightArrow                            = (i16)0x011C,
				LeftArrow                            = (i16)0x011D,
				DownArrow                            = (i16)0x011E,
				UpArrow                                = (i16)0x011F,
				CapsLock                            = (i16)0x0120,
				NumLock                                = (i16)0x0121,
				ScrollLock                            = (i16)0x0122,

				F1                                    = (i16)0x0123,
				F2                                    = (i16)0x0124,
				F3                                    = (i16)0x0125,
				F4                                    = (i16)0x0126,
				F5                                    = (i16)0x0127,
				F6                                    = (i16)0x0128,
				F7                                    = (i16)0x0129,
				F8                                    = (i16)0x012A,
				F9                                    = (i16)0x012B,
				F10                                    = (i16)0x012C,
				F11                                    = (i16)0x012D,
				F12                                    = (i16)0x012E,

				LeftSuper                             = (i16)0x012F,
				RightSuper                             = (i16)0x0130,
			};
			public: struct tModifierBits
			{
				inline static constexpr u8 LeftShift = 0;
				inline static constexpr u8 LeftControl = 1;
				inline static constexpr u8 LeftAlt = 2;
				inline static constexpr u8 LeftSuper = 3;
				inline static constexpr u8 RightShift = 4;
				inline static constexpr u8 RightControl = 5;
				inline static constexpr u8 RightAlt = 6;
				inline static constexpr u8 RightSuper = 7;
				inline static constexpr u8 CapsLock = 8;
				inline static constexpr u8 NumLock = 9;
				inline static constexpr u8 ScrolLLock = 10;
			};
			// The last event (Modifiers, KeyCode: what the interrupts read), and a buffer of the
			// events (a ring in the device's memory, so the debugger's history restores it too):
			// every key press, release and text character is kept until it is read, also while
			// interrupts are disabled, for code that polls instead.
			//   0x08 BufferCount: events waiting (read-only)
			//   0x0C BufferPop: reading a word removes the oldest event and gives it (0: none);
			//        bits 0-15 the key code (a text event: the character), 16-26 the modifiers
			//        (tModifierBits), 27-28 the kind (tEventKinds: never 0); positive as an i32
			//   0x10 BufferDropped: events lost because the buffer was full (read-only)
			//   0x14 BufferControl: write 1 (supervisor): the buffer emptied, BufferDropped 0
			//   0x18 BufferHead: where the oldest event is in the ring (read-only)
			//   0x20 the ring: BufferCapacity words
			public: struct tRegisters
			{
				inline static constexpr u32 Modifiers = 0x00;    // 4 bytes
				inline static constexpr u32 KeyCode = 0x04;        // 4 bytes
				inline static constexpr u32 BufferCount = 0x08;
				inline static constexpr u32 BufferPop = 0x0C;
				inline static constexpr u32 BufferDropped = 0x10;
				inline static constexpr u32 BufferControl = 0x14;
				inline static constexpr u32 BufferHead = 0x18;
				inline static constexpr u32 BufferRing = 0x20;
			};
			public: struct tEventKinds
			{
				inline static constexpr u32 Pressed = 1;
				inline static constexpr u32 Released = 2;
				inline static constexpr u32 Text = 3;
			};
			inline static constexpr u32 BufferCapacity = 48;	// (the ring fills the device's memory: 0x20..0xDF)

			public:
				inline VirtualKeyboard(void) {  }
				void init(void);
				// Power-on state of the registers (no key, no modifier); the host's signals stay connected.
				void resetState(void);
				i8 read8(u32 addr) override;
				i32 read32(u32 addr) override;
				i8 write8(u32 addr, i8 value) override;
				i32 write32(u32 addr, i32 value) override;

				ostd::ByteStream* getByteStream(void) override;

				void handleSignal(ostd::Signal& signal) override;
				// The modifier keys held now (tModifierBits).
				inline u16 currentModifiers(void) const { return cast<u16>(__construct_modifiers_bitfield().value); }
				// The machine config's keyboard.mode "macos": the Command keys are the Control keys for
				// the guest (which never sees Super), so its Ctrl+C, Ctrl+V... are also Cmd+C, Cmd+V.
				// Control still works. Command with one of macOS's own shortcuts isn't sent.
				inline void setMacOSMode(bool enable) { m_macOSMode = enable; }
				inline bool isMacOSMode(void) const { return m_macOSMode; }
				// When disabled, key events are ignored (e.g. while typing in a debugger's text field).
				inline void enableInput(bool enable = true) { m_inputEnabled = enable; }
				inline bool isInputEnabled(void) const { return m_inputEnabled; }
				// An event into the buffer, as if typed (no interrupt; drun --keys).
				inline void pushEvent(u32 kind, u16 code, u16 modifiers) { __push_event(kind, code, modifiers); }
				// The host's own shortcut, never the guest's: Ctrl+Shift+F11 (in macOS mode Command for
				// Control too), the window fullscreen or back (RuntimeWindow). The guest doesn't get its F11.
				bool isFullscreenShortcut(i32 keyCode) const;

			private:
				ostd::BitField_16 __construct_modifiers_bitfield(void) const;
				// macOS mode: Command is held, and macOS does something with the key itself.
				bool __is_macos_shortcut(i32 keyCode) const;
				i8 __write8(u32 addr, i8 value);
				i32 __write32(u32 addr, i32 value);
				i16 __sdl_key_code_convert(i32 keyCode);
				// An event into the buffer (dropped, and counted, when it is full).
				void __push_event(u32 kind, u16 code, u16 modifiers);
				u32 __pop_event(void);
				u32 __reg(u32 addr) const;

			private:
				ostd::ByteStream m_data;
				ostd::BitField_16 m_modifiersBitFiels;
				bool m_inputEnabled { true };
				bool m_macOSMode { false };
		};
		// The machine's clock: how long it has been running, and how many cycles it has executed,
		// since it started (or was reset). Read-only for the CPU (writes are errors, also in BIOS
		// mode). The owner calls cycleStep() once per CPU cycle.
		//   0x00 Milliseconds (4 bytes): wraps after about 49.7 days; compute intervals as
		//        now - start (unsigned), which stays right across the wrap.
		//   0x04 Cycles (8 bytes, big-endian: high word at 0x04, low word at 0x08).
		// The milliseconds come from the time source: WallClock (the host's real time; right at
		// any clock speed, also uncapped: the runtime) or MachineTime (cycles / clock rate:
		// reproducible, the debugger and drun). With MachineTime, the whole state is the device's
		// memory, so the debugger's history restores it.
		class VirtualTimer : public IMemoryDevice
		{
			public: struct tRegisters
			{
				inline static constexpr u32 Milliseconds = 0x00;	// 4 bytes
				inline static constexpr u32 CyclesHigh = 0x04;		// 4 bytes
				inline static constexpr u32 CyclesLow = 0x08;		// 4 bytes
				inline static constexpr u32 UnixTime = 0x0C;		// 4 bytes: seconds since 1970-01-01 00:00 UTC
				// The Timer interrupt every this many milliseconds (0: off). Writable in supervisor
				// mode only (the only writable register).
				inline static constexpr u32 InterruptInterval = 0x10;	// 4 bytes
				inline static constexpr u32 NextInterrupt = 0x14;	// 4 bytes: the time of the next one (ms)
			};
			public: enum class eTimeSource { WallClock = 0, MachineTime };

			public:
				void init(void);
				// Back to 0 (milliseconds and cycles).
				void reset(void);
				// clockRate: cycles per second (MachineTime). Restarts the wall clock.
				void setTimeSource(eTimeSource source, u32 clockRate);
				inline eTimeSource getTimeSource(void) const { return m_source; }
				// One more cycle. The milliseconds, the Unix time and the interrupt follow at each
				// millisecond's first cycle (MachineTime), or every 256 cycles (WallClock: the host's
				// clock is read then); the cycles at every cycle.
				void cycleStep(void);
				// The milliseconds, the Unix time and the interrupt now (WallClock: the host's clock
				// is read): the runtime's loop calls it after each batch of cycles, and while the
				// cores wait.
				void updateTime(void);
				u64 getCycles(void) const;
				u32 getMilliseconds(void) const;
				// The Unix time at the machine's start (and resets) from now on, instead of the host's
				// clock (UnixTime then runs on from it with the machine's time): reproducible runs.
				void setUnixTime(u32 seconds);
				u32 getUnixTime(void) const;

				i8 read8(u32 addr) override;
				i32 read32(u32 addr) override;
				i8 write8(u32 addr, i8 value) override;
				i32 write32(u32 addr, i32 value) override;
				ostd::ByteStream* getByteStream(void) override;

			private:
				ostd::ByteStream m_data;
				eTimeSource m_source { eTimeSource::WallClock };
				u64 m_clockRate { 1 };
				std::chrono::steady_clock::time_point m_wallStart { std::chrono::steady_clock::now() };
				// cycleStep: the cycles it last counted, and (MachineTime) the first cycle of the next
				// millisecond; another count (a reset, the debugger's history) or a write to the
				// interval (m_recheck: from any core) looks at the time again at once.
				u64 m_lastCycles { 0 };
				u64 m_nextMsCycle { 0 };
				std::atomic<bool> m_recheck { true };
				u32 m_unixStart { 0 };			// UnixTime at the start / reset
				bool m_fixedUnixTime { false };
				u32 m_fixedUnixStart { 0 };
		};

		// Random numbers from the host's generator. Reading Int (a word) gives a new number in
		// 0..INT_MAX, reading Float a new f32 in [0, 1) (its bits); a byte read gives a byte of the
		// last one. Writing a word to Seed seeds the generator: the numbers that follow are then
		// always the same. Seeded from the host clock at start. Reading Entropy gives 32 new bits
		// from the host's entropy source (std::random_device, mixed with the host clock): never
		// affected by Seed, for seeding generators.
		class VirtualRandom : public IMemoryDevice
		{
			public: struct tRegisters
			{
				inline static constexpr u32 Int = 0x00;		// 4 bytes
				inline static constexpr u32 Float = 0x04;	// 4 bytes
				inline static constexpr u32 Seed = 0x08;	// 4 bytes
				inline static constexpr u32 Entropy = 0x0C;	// 4 bytes
			};

			public:
				void init(void);
				void seed(u32 seed);
				// From the host clock.
				void autoSeed(void);
				i32 nextInt(void);
				f32 nextFloat(void);
				u32 nextEntropy(void);

				i8 read8(u32 addr) override;
				i32 read32(u32 addr) override;
				i8 write8(u32 addr, i8 value) override;
				i32 write32(u32 addr, i32 value) override;
				ostd::ByteStream* getByteStream(void) override;

			private:
				ostd::ByteStream m_data;
				ostd::RandomGenerator m_rng { false };
				std::random_device m_entropy;
				u64 m_entropyCounter { 0 };
		};

		// The CPU's control registers (big endian words). Readable by everyone, writable in
		// supervisor mode only (Mode never: it shows the CPU's mode). See VirtualCPU for how the
		// CPU uses them.
		class VirtualCPUControl : public IMemoryDevice
		{
			public: struct tRegisters
			{
				// Traps from user mode (interrupts, int, faults) switch to this stack (0: they stay
				// on the user's stack). The stack check also allows it (KernelStackSize bytes).
				inline static constexpr u32 KernelStackTop = 0x00;
				inline static constexpr u32 KernelStackSize = 0x04;
				// Another stack the stack check allows (0: none): a user program's.
				inline static constexpr u32 UserStackTop = 0x08;
				inline static constexpr u32 UserStackSize = 0x0C;
				// The last fault: its vector, the address of the instruction, and the address it
				// accessed (memory faults; the instruction's otherwise).
				inline static constexpr u32 FaultVector = 0x10;
				inline static constexpr u32 FaultIP = 0x14;
				inline static constexpr u32 FaultAddress = 0x18;
				// Read-only: 1 supervisor mode, 0 user mode.
				inline static constexpr u32 Mode = 0x1C;
				// The permission map's address (0: user mode may access everything): see
				// MemoryMapper::setUserChecks. 16 KiB, all in the RAM.
				inline static constexpr u32 PermissionMap = 0x20;
				// dragon2 only (reserved on a dragon1: 0, and writes do nothing). Read-only: the
				// number of the core that reads, and how many the machine has.
				inline static constexpr u32 CoreID = 0x24;
				inline static constexpr u32 CoreCount = 0x28;
				// What StartCore gives the core it starts: IP, SP (and FP), and the size of that
				// stack (its KernelStackTop and KernelStackSize become them, for the stack check).
				inline static constexpr u32 StartIP = 0x2C;
				inline static constexpr u32 StartSP = 0x30;
				inline static constexpr u32 StartStackSize = 0x34;
				// Write a core's number: a parked core starts (one that runs is started again).
				inline static constexpr u32 StartCore = 0x38;
				// Write (core << 8) | vector: that interrupt on that core, before its next
				// instruction (core 0xFF: every other core that runs).
				inline static constexpr u32 SendIPI = 0x3C;
				inline static constexpr u32 BankSize = 0x40;
			};

			public:
				// A bank of registers for each core: the core that reads or writes sees its own.
				void init(u32 cores, bool multicore);
				void reset(void);
				u32 get(u32 reg, u32 core = 0) const;
				// Without the supervisor check (the CPU's own writes: the fault registers).
				void set(u32 reg, u32 value, u32 core = 0);

				i8 read8(u32 addr) override;
				i32 read32(u32 addr) override;
				i8 write8(u32 addr, i8 value) override;
				i32 write32(u32 addr, i32 value) override;
				ostd::ByteStream* getByteStream(void) override;
				// The running core's bank (the debugger's memory view).
				u32 streamAddress(u32 addr) const override;

			private:
				u32 bank(void) const;
				void update_registers(void);
				bool check_write(u32 addr, const char* what);
				// The registers that do something when written (dragon2).
				void act(u32 reg, u32 value);

			private:
				ostd::ByteStream m_data;
				u32 m_cores { 1 };
				bool m_multicore { false };
		};

		// dragon2 only: a page of plain memory each core has its own copy of (at CoreLocal_Start).
		class CoreLocalPage : public IMemoryDevice
		{
			public:
				inline static constexpr u32 PageSize = 4096;
				void init(u32 cores);
				inline void reset(void) { std::fill(m_data.begin(), m_data.end(), 0x00); }
				i8 read8(u32 addr) override;
				i8 write8(u32 addr, i8 value) override;
				inline ostd::ByteStream* getByteStream(void) override { return &m_data; }
				u32 streamAddress(u32 addr) const override;

			private:
				u32 bank(void) const;

			private:
				ostd::ByteStream m_data;
				u32 m_cores { 1 };
		};

		// The mouse, in characters of the text screen: where the pointer is, which buttons are down,
		// and a buffer of what happened (big endian words; Control is writable in supervisor mode).
		// Moves are only noted when the pointer gets to another character, and several of them
		// without anything in between are one event: the buffer never fills up with them.
		class VirtualMouse : public IMemoryDevice
		{
			public: struct tRegisters
			{
				inline static constexpr u32 ID = 0x00;				// read-only: IDValue
				inline static constexpr u32 Position = 0x04;		// read-only: (column << 16) | row
				inline static constexpr u32 Buttons = 0x08;			// read-only: the ones down (bit: tButtons - 1)
				inline static constexpr u32 EventCount = 0x0C;		// read-only: events waiting
				inline static constexpr u32 EventPop = 0x10;		// a word read: the oldest event, removed (0: none)
				inline static constexpr u32 EventPosition = 0x14;	// read-only: where the last one taken out was
				inline static constexpr u32 EventsDropped = 0x18;	// read-only: lost, the buffer was full
				inline static constexpr u32 Control = 0x1C;			// write 1: the buffer emptied, EventsDropped 0
			};
			// An event: bits 0-15 the code, 16-26 the keyboard's modifiers, 27-29 the kind.
			public: struct tEventKinds
			{
				inline static constexpr u32 Pressed = 1;			// the code: the button (tButtons)
				inline static constexpr u32 Released = 2;
				inline static constexpr u32 Moved = 3;				// the code: the buttons down
				inline static constexpr u32 Wheel = 4;				// the code: steps, signed (> 0: up)
			};
			public: struct tButtons
			{
				inline static constexpr u32 Left = 1;
				inline static constexpr u32 Right = 2;
				inline static constexpr u32 Middle = 3;
			};

			public:
				inline static constexpr u32 IDValue = 0x4D4F5530;		// "MOU0"
				inline static constexpr u32 BufferCapacity = 64;

			public:
				VirtualMouse(void);
				void reset(void);

				// What the user does: the display (or drun) calls these.
				void move(u32 column, u32 row, u16 modifiers = 0);
				void button(u32 button, bool down, u16 modifiers = 0);
				void wheel(f32 steps, u16 modifiers = 0);
				// Off: nothing gets here, and the buttons that were down aren't any more.
				void enableInput(bool enable = true);

				i8 read8(u32 addr) override;
				i32 read32(u32 addr) override;
				i8 write8(u32 addr, i8 value) override;
				i32 write32(u32 addr, i32 value) override;
				ostd::ByteStream* getByteStream(void) override;

			private:
				struct tEvent { u32 event; u32 position; };
				u32 read_register(u32 reg);
				void push(u32 kind, u16 code, u16 modifiers);

			private:
				std::deque<tEvent> m_events;
				u32 m_position { 0 };
				u32 m_buttons { 0 };
				u32 m_eventPosition { 0 };
				u32 m_lastEvent { 0 };
				u32 m_dropped { 0 };
				f32 m_wheel { 0 };				// (a touchpad's parts of a step)
				bool m_inputEnabled { true };
				ostd::ByteStream m_image;
		};

		namespace interface
		{
			class Disk : public IMemoryDevice
			{
				// The controller's registers. An operation copies DataSize bytes between the
				// disk (from DiskAddress) and the memory (from MemoryAddress), one block (at most
				// getBlockSize() bytes, machine config: disk_interface.block_size) per cycle.
				public: struct tRegisters
				{
					inline static constexpr u32 Signal = 0x00;                // 1 byte
					inline static constexpr u32 ModeSelector = 0x01;        // 1 byte
					inline static constexpr u32 DiskSelector = 0x02;        // 1 byte
					inline static constexpr u32 DiskAddress = 0x04;            // 4 bytes
					inline static constexpr u32 DataSize = 0x08;            // 4 bytes
					inline static constexpr u32 MemoryAddress = 0x0C;        // 4 bytes

					inline static constexpr u32 FirstReadOnly = 0x10;

					inline static constexpr u32 Status = 0x10;                // 1 byte
					inline static constexpr u32 CurrentDisk = 0x11;            // 1 byte
					inline static constexpr u32 Error = 0x12;                // 1 byte: how the last operation ended (tErrorValues)
					inline static constexpr u32 CurrentDiskAddress = 0x14;    // 4 bytes
					inline static constexpr u32 RestDataSize = 0x18;        // 4 bytes
					inline static constexpr u32 CurrentMemoryAddress = 0x1C;    // 4 bytes
					// About the disk in DiskSelector, as soon as it's written:
					inline static constexpr u32 SelectedInfo = 0x20;        // 4 bytes: tDiskInfo
					inline static constexpr u32 SelectedSize = 0x24;        // 4 bytes: its bytes

					inline static constexpr u32 BlockSize = 0x50;    // 4 bytes
				};

				public: struct tSignalValues
				{
					inline static constexpr u8 Start = 0x00;
					inline static constexpr u8 Cancel = 0x01;

					inline static constexpr u8 Ignore = 0xFF;
				};

				public: struct tModeValues
				{
					inline static constexpr u8 Read = 0x00;
					inline static constexpr u8 Write = 0x01;
				};

				public: struct tErrorValues
				{
					inline static constexpr u8 None = 0x00;
					inline static constexpr u8 ReadOnly = 0x01;        // nothing was written
				};

				public: struct tDiskInfo
				{
					inline static constexpr u32 Present = 1 << 0;
					inline static constexpr u32 ReadOnly = 1 << 1;
				};

				public: struct tStatusValues
				{
					inline static constexpr u8 Free = 0x00;
					inline static constexpr u8 Writing = 0x01;
					inline static constexpr u8 Reading = 0x02;
				};

				public:
					Disk(MemoryMapper& memory, VirtualCPU& cpu);
					i8 read8(u32 addr) override;
					i32 read32(u32 addr) override;
					i8 write8(u32 addr, i8 value) override;
					i32 write32(u32 addr, i32 value) override;

					ostd::ByteStream* getByteStream(void) override;

					void cycleStep(void);
					bool connectDisk(VirtualHardDrive& hdd, data::VDiskID disk_id);
					bool disconnectDisk(data::VDiskID diskID);

					inline bool isBusy(void) const { return m_busy.load(std::memory_order_acquire); }
					// A register was written since the last call (from any thread): a transfer may
					// have to start. With cores in threads of their own, the main thread steps the
					// disk only when it's busy or this says so (under the device lock).
					inline bool takeAttention(void) { return m_attention.load(std::memory_order_relaxed) && m_attention.exchange(false, std::memory_order_acq_rel); }
					// A write of the Signal register steps the controller at once (by the thread that
					// wrote it, under the device lock), so a Start is taken before the core's next
					// instruction, as one thread does it (the BIOS waits for Status right after it):
					// with cores in threads of their own.
					inline void setStepOnSignal(bool on) { m_stepOnSignal = on; }
					// The controller's state beside its registers (for the debugger).
					inline void setBusy(bool busy) { m_busy = busy; }
					inline u32 getBlockSize(void) const { return m_blockSize; }
					inline void setBlockSize(u32 size) { m_blockSize = std::max<u32>(size, 1); }
					void writeBlockSize(void);
					// Power-on state: idle, registers cleared (the block size written again); the
					// disks stay connected.
					void reset(void);

				private:
					ostd::serial::SerialIO m_data { data::MemoryMapAddresses::DiskInterface_End - data::MemoryMapAddresses::DiskInterface_Start + 1 };
					std::atomic<bool> m_busy { false };	// (the main thread looks without the device lock)
					std::atomic<bool> m_attention { false };
					bool m_stepOnSignal { false };
					std::unordered_map<data::VDiskID, VirtualHardDrive*> m_connectedDisks;
					MemoryMapper& m_memory;
					VirtualCPU& m_cpu;
					u32 m_blockSize { data::DefaultValues::DefaultDiskBlockSize };
					stdvec<u8> m_block;    // the block being copied

					// SelectedInfo, SelectedSize: of the disk in DiskSelector now.
					void update_selected(void);

					// inline static data::VDiskID s_nextDiskID = 0;

			};
			class Graphics : public IMemoryDevice
			{
				public: struct tText16_Cell
				{
					u8 backgroundColor;
					u8 foregroundColor;
					u8 character;
				};
				public: struct tText16_CellStructure
				{
					inline static constexpr u8 character    =            0x00;
					inline static constexpr u8 foreground    =            0x01;
					inline static constexpr u8 background    =            0x02;
					inline static constexpr u8 reserved    =            0x03;
				};
				public: struct tFlags
				{
					inline static constexpr u8 DoubleBufferingEnabled     =        0;
					inline static constexpr u8 ScreenRedrawDisabled     =        1;
				};
				// The card's state beside its memory (for the debugger).
				public: struct tState
				{
					u32 currentFrameAddr;
					u32 secondFrameAddr;
					gpu::GPU::tState gpu;
				};
				public:
					Graphics(void);
					i8 read8(u32 addr) override;
					i32 read32(u32 addr) override;
					i8 write8(u32 addr, i8 value) override;
					i32 write32(u32 addr, i32 value) override;

					bool readFlag(u8 flg);
					void setFlag(u8 flg, bool val = true);

					ostd::ByteStream* getByteStream(void) override;

					inline u32 getVRAMStart(void) { return m_vramStart; }
					// The size of the text screen, in characters: the video memory gets room for two
					// frames of it. Before the machine starts (and before anything keeps a pointer to
					// the video memory).
					void setScreenSize(i32 columns, i32 rows);
					inline i32 getColumns(void) const { return m_columns; }
					inline i32 getRows(void) const { return m_rows; }
					// Power-on state: registers and video memory cleared, the frame buffers back in place.
					void reset(void);
					bool readVRAM_16Colors(u8 x, u8 y, tText16_Cell& outTextCell);
					bool writeVRAM_16Colors(u8 x, u8 y, u8 character = 0, u8 background = 0xFF, u8 foreground = 0xFF);
					bool writeVRAMFrame_16Colors(u32 newFrameAddr, u32 size, u32 yOffset);
					bool clearVRAM_16Colors(u8 character = 0, u8 background = 0x00, u8 foreground = 0xFF, u32 softwareBufferAddr = 0);
					void swapBuffers_16Colors(void);
					void scroll_16Colors(void);

					inline void saveState(tState& outState) { outState.currentFrameAddr = m_16Color_currentFrameAddr; outState.secondFrameAddr = m_16Color_secondFrameAddr; m_gpu.saveState(outState.gpu); }
					inline void loadState(const tState& state) { m_16Color_currentFrameAddr = state.currentFrameAddr; m_16Color_secondFrameAddr = state.secondFrameAddr; m_gpu.loadState(state.gpu); }
					// The pixel mode and the GPU: registers First .. End - 1 (see gpu::GPU).
					inline gpu::GPU& gpu(void) { return m_gpu; }
					// Called when a write puts a signal (not Continue) in the Signal register, by the
					// thread that wrote it (under the device lock): the cores that run in threads of
					// their own have their signals done before their next instruction, as the main
					// thread does between two cycles otherwise. nullptr: nothing (the main thread looks).
					inline void setSignalHandler(std::function<void(void)> handler) { m_signalHandler = std::move(handler); }
					// Without a handler: a signal was written since the last call (the main thread does
					// it after the instruction that wrote it, instead of looking at the register).
					inline bool takeSignal(void) { return m_signalPending.load(std::memory_order_relaxed) && m_signalPending.exchange(false, std::memory_order_acq_rel); }

				private:
					// A write at addr..addr + size - 1: calls the signal handler, if it wrote the Signal register.
					void signal_written(u32 addr, u32 size);
					// The video memory at addr..addr + size - 1 (nullptr if out of range).
					u8* vram_span(u32 addr, u32 size);

					ostd::serial::SerialIO m_videoMemory;
					std::function<void(void)> m_signalHandler { nullptr };
					std::atomic<bool> m_signalPending { false };
					gpu::GPU m_gpu;

					u32 m_vramStart { 0 };
					i32 m_columns { 0 };
					i32 m_rows { 0 };
					u8 m_16Color_cellSize { 4 };
					u32 m_16Color_frameSize { 0 };
					u32 m_16Color_secondFrameAddr { 0 };
					u32 m_16Color_currentFrameAddr { 0 };
					bool m_16Color_doubleBufferingEnabled { false };

					ostd::BitField_32 m_tempFlags;
			};
			class CMOS : public IMemoryDevice
			{
				public:
					inline CMOS(void) { m_initialized = false; }
					inline CMOS(const String& cmosFilePath) { init(cmosFilePath); }
					void init(const String& cmosFilePath);
					i8 read8(u32 addr) override;
					i32 read32(u32 addr) override;
					i8 write8(u32 addr, i8 value) override;
					i32 write32(u32 addr, i32 value) override;

					ostd::ByteStream* getByteStream(void) override;
					// Writes the whole chip back to its file.
					void syncByteStream(void) override;
					// The system signals (data::CMOSRegisters::SystemSignals) may be set: they were
					// written (or the chip was loaded, or its bytes handed out) since takeSignals()
					// last found them 0. The cores look at them before every instruction, only then.
					inline bool signalsMaybeSet(void) const { return m_signalsMaybeSet.load(std::memory_order_relaxed); }
					// Their value (and still "maybe set" while it isn't 0).
					u16 takeSignals(void);

				private:
					inline void signals_written(u32 addr, u32 size) { if (addr <= data::CMOSRegisters::SystemSignals + 1 && data::CMOSRegisters::SystemSignals < addr + size) m_signalsMaybeSet.store(true, std::memory_order_release); }

				private:
					ostd::ByteStream m_data;
					std::atomic<bool> m_signalsMaybeSet { true };
					u32 m_size { 0 };
					std::fstream m_dataFile;
					bool m_initialized { false };
					u64 m_fileSize { 0 };
			};
		}
	}
}
