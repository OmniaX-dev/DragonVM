#pragma once

#include "Rasterizer.hpp"
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace dragon
{
	namespace hw
	{
		namespace gpu
		{
			// ============================================================================
			// The video card's GPU: the pixel mode's registers and the command ring.
			//
			// The guest puts commands in a ring of memory (RingAddr, RingSize bytes), after
			// RingTail, and writes where they end to RingHead (the doorbell). The GPU runs them
			// in order, moving RingTail; a Fence command writes its value to Fence (and raises
			// the GPU interrupt when asked), so the guest knows what is done.
			//
			// A command is words (big-endian, as the machine's): a header, then its arguments.
			// Header: bits 0-7 the command, 8-15 flags, 16-31 the command's length in words, the
			// header included (so a command a GPU doesn't know can be skipped, and commands can
			// get more arguments later). A command may wrap around the end of the ring.
			//
			// The commands draw on surfaces in RAM (tSurface): the target (SetTarget; address 0:
			// the screen's frame, as the registers describe it), with the source of blits
			// (SetSource) and a font (SetFont; address 0: the screen's own font).
			//
			// Where commands run: at once, by the thread that writes RingHead (the CPU's core,
			// so a run is the same every time: ddb, drun, and dvm with one core or cpu.parallel
			// off), or by the GPU's own thread (startThread(): dvm when the cores run at the same
			// time), while the cores go on.
			//
			// Made for more later: the drawing is clipped to rectangles (a command can be split
			// into bands of rows for several threads), and surfaces carry their format (a depth
			// buffer is just another surface).
			// ============================================================================
			struct tRegisters
			{
				// Offsets in the video card's registers (VGA), each a word.
				inline static constexpr u32 First = 0x90;
				inline static constexpr u32 PixelWidth = 0x90;		// the pixel mode's screen
				inline static constexpr u32 PixelHeight = 0x94;
				inline static constexpr u32 PixelFormat = 0x98;		// eFormat
				inline static constexpr u32 FrameAddr = 0x9C;		// the frame shown (in RAM)
				inline static constexpr u32 FramePitch = 0xA0;		// bytes from a row to the next (0: width * bytes per pixel)
				inline static constexpr u32 NextFrameAddr = 0xA4;	// becomes FrameAddr at the next frame shown (then 0): a flip
				inline static constexpr u32 PaletteAddr = 0xA8;		// 256 words 0xAARRGGBB (Indexed8); 0: the default palette
				inline static constexpr u32 FrameCount = 0xAC;		// R: the screen timer's ticks (with a flip, if one waited)
				inline static constexpr u32 RingAddr = 0xB0;
				inline static constexpr u32 RingSize = 0xB4;		// bytes, a multiple of 4 (writing it empties the ring: head = tail = 0)
				inline static constexpr u32 RingHead = 0xB8;		// W: where the commands end (the doorbell)
				inline static constexpr u32 RingTail = 0xBC;		// R: where the next command starts
				inline static constexpr u32 Fence = 0xC0;			// R: the last Fence command's value
				inline static constexpr u32 Status = 0xC4;			// R: tStatus; writing it clears Error
				inline static constexpr u32 ErrorCode = 0xC8;		// R: tErrors, of the last error
				inline static constexpr u32 ErrorOffset = 0xCC;		// R: where in the ring its command was
				inline static constexpr u32 End = 0x100;
				inline static constexpr u32 Count = (End - First) / 4;
			};
			struct tStatus
			{
				inline static constexpr u32 Busy = 0x01;		// running commands
				inline static constexpr u32 Error = 0x02;		// a command failed (see ErrorCode)
			};
			struct tErrors
			{
				inline static constexpr u32 None = 0;
				inline static constexpr u32 UnknownCommand = 1;	// skipped
				inline static constexpr u32 BadRing = 2;		// RingAddr / RingSize / RingHead: nothing run
				inline static constexpr u32 Truncated = 3;		// a length of 0, or past RingHead: the rest dropped
				inline static constexpr u32 BadSurface = 4;		// a surface not in RAM, or of a bad size or format
				inline static constexpr u32 TooShort = 5;		// fewer arguments than the command needs
				inline static constexpr u32 Unsupported = 6;	// formats that can't be mixed so (a blit ARGB32 onto Indexed8)
				inline static constexpr u32 BadFont = 7;
			};
			struct tCommands
			{
				inline static constexpr u8 Nop = 0x00;				// any length
				inline static constexpr u8 Fence = 0x01;			// value. Flag 0x01: the GPU interrupt
				inline static constexpr u8 SetTarget = 0x02;		// addr, width, height, pitch, format (addr 0: the screen). The clip: all of it
				inline static constexpr u8 SetClip = 0x03;			// x, y, w, h (w or h 0: none)
				inline static constexpr u8 SetSource = 0x04;		// addr, width, height, pitch, format (addr 0: the screen)
				inline static constexpr u8 SetFont = 0x05;			// addr, cell width, cell height (addr 0: the screen's font)
				inline static constexpr u8 Flip = 0x06;				// addr: NextFrameAddr
				inline static constexpr u8 Clear = 0x10;			// color (all of the clip)
				inline static constexpr u8 FillRect = 0x11;			// x, y, w, h, color
				inline static constexpr u8 Rect = 0x12;				// x, y, w, h, color, thickness
				inline static constexpr u8 Line = 0x13;				// x1, y1, x2, y2, color, thickness
				inline static constexpr u8 FillEllipse = 0x14;		// x, y, w, h, color
				inline static constexpr u8 Ellipse = 0x15;			// x, y, w, h, color, thickness
				inline static constexpr u8 FillTriangle = 0x16;		// x1, y1, x2, y2, x3, y3, color
				inline static constexpr u8 Pixels = 0x17;			// color, then a word a pixel: x << 16 | y (16 bits each, signed)
				inline static constexpr u8 Blit = 0x20;				// sx, sy, w, h, dx, dy, mode (eBlit), key
				inline static constexpr u8 CopyRect = 0x21;			// sx, sy, w, h, dx, dy (within the target)
				inline static constexpr u8 Text = 0x30;				// x, y, foreground, background, scale, count, then the characters (4 a word)
			};
			struct tFlags
			{
				inline static constexpr u32 Blend = 0x01;			// drawing on ARGB32: alpha < 255 blended
				inline static constexpr u32 Interrupt = 0x01;		// Fence
				inline static constexpr u32 NoBackground = 0x02;	// Text: only the ink
			};
			// The pixel mode's screen sizes.
			inline constexpr u32 MinWidth = 16, MinHeight = 16, MaxWidth = 1024, MaxHeight = 768;

			class GPU
			{
				public:
					// Bytes of the machine's RAM to read and write in place, or nullptr (not all in RAM).
					using MemoryFn = std::function<u8*(u32 addr, u32 size)>;
					using InterruptFn = std::function<void(void)>;
					// A surface as the commands give it (address 0: the screen).
					struct tSurfaceDesc { u32 addr { 0 }, width { 0 }, height { 0 }, pitch { 0 }, format { 0 }; };
					// The GPU's state beside the machine's memory (for the debugger).
					struct tState
					{
						u32 registers[tRegisters::Count];
						tSurfaceDesc target, source;
						i32 clip[4];
						u32 font[3];
					};

				public:
					GPU(void);
					~GPU(void);
					inline void setMemory(MemoryFn memory) { m_memory = std::move(memory); }
					inline void setInterrupt(InterruptFn interrupt) { m_interrupt = std::move(interrupt); }
					// The screen's font (SetFont address 0): 16 x 16 cells, an Indexed8 sheet, a non-zero byte ink.
					void setBuiltinFont(std::vector<u8> sheet, i32 cellWidth, i32 cellHeight);

					// The registers (offsets First .. End - 1, as in the video card). Words big-endian, as
					// the machine's memory: the byte at offset is the word's highest.
					inline static bool owns(u32 offset) { return offset >= tRegisters::First && offset < tRegisters::End; }
					u32 readRegister(u32 offset) const;
					void writeRegister(u32 offset, u32 value);
					u8 readRegister8(u32 offset) const;
					void writeRegister8(u32 offset, u8 value);

					// The screen timer's tick (as the VSync interrupt): a pending flip (NextFrameAddr) becomes
					// FrameAddr, and FrameCount counts it.
					void vsync(void);
					// The screen as the registers say (width, height, format, pitch), false if they're not
					// a pixel mode (clamped sizes: MinWidth .. MaxWidth, ...).
					bool screen(tSurfaceDesc& out) const;
					// The palette (256 colors 0xAARRGGBB) from PaletteAddr, or the default one.
					void palette(u32* out) const;

					// Commands on the GPU's own thread from now on (dvm with the cores at the same time).
					void startThread(void);
					void stopThread(void);
					inline bool threaded(void) const { return m_thread.joinable(); }
					// Power-on: registers cleared, nothing to run, the drawing state back (waits for the
					// command in progress).
					void reset(void);

					void saveState(tState& out);
					void loadState(const tState& state);

				private:
					inline u32 reg(u32 offset) const { return m_registers[(offset - tRegisters::First) / 4].load(std::memory_order_acquire); }
					inline void set(u32 offset, u32 value) { m_registers[(offset - tRegisters::First) / 4].store(value, std::memory_order_release); }
					void kick(void);
					void thread_main(void);
					// The commands from RingTail to RingHead.
					void process(void);
					void execute(u32 offset);
					void fail(u32 code, u32 offset);
					bool resolve(const tSurfaceDesc& desc, tSurface& out) const;
					// The target, the clip and the palette for a drawing command. False (with the error) if
					// the target isn't valid.
					bool context(tContext& ctx, bool blend, u32 offset);

				private:
					std::atomic<u32> m_registers[tRegisters::Count];
					MemoryFn m_memory { nullptr };
					InterruptFn m_interrupt { nullptr };

					// The drawing state: only the thread that runs the commands uses it (m_work held).
					tSurfaceDesc m_target, m_source;
					i32 m_clip[4] { 0, 0, 0, 0 };		// w or h 0: none
					u32 m_font[3] { 0, 0, 0 };			// addr, cell width, cell height
					std::vector<u8> m_builtinFont;
					i32 m_builtinCellWidth { 0 };
					i32 m_builtinCellHeight { 0 };
					std::vector<u8> m_command;		// the command being run, its bytes as in the ring
					u32 m_paletteCache[256];

					std::mutex m_work;				// held while commands run (reset waits for them)
					std::thread m_thread;
					std::mutex m_wakeLock;
					std::condition_variable m_wake;
					bool m_kicked { false };
					bool m_stop { false };
			};
		}
	}
}
