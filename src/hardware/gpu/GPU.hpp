#pragma once

#include "Rasterizer.hpp"
#include "Shader.hpp"
#include "Workers.hpp"
#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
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
			// Version 2: contexts and lists. SetContext (only from the ring) gives the commands after
			// it a permission map (the CPU's format: 2 bits a page), so the GPU checks every access to
			// memory itself (a target must be writable, the rest readable), and a status word that
			// gets the first error of the lists. Call runs a command list from RAM (from the ring, and
			// from lists: MaxCallDepth deep); a list can't have Fence, Flip or SetContext. So a kernel
			// can hand a process's own list to the GPU without copying or reading it. SetSurfaces is a
			// table of surfaces (SetTarget / SetSource with flag Table, BlitList take indexes), and
			// FillRectList / BlitList draw many rectangles or copies from one command.
			//
			// Where commands run: at once, by the thread that writes RingHead (the CPU's core,
			// so a run is the same every time: ddb, drun, and dvm with display.gpu.thread off), or by
			// the GPU's own thread (startThread(): dvm), while the cores go on.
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
				inline static constexpr u32 Id = 0xD0;				// R: IdValue ("GPU0"); 0: the machine has no GPU
				inline static constexpr u32 Version = 0xD4;			// R: the command set's version (VersionValue)
				inline static constexpr u32 MaxSize = 0xD8;			// R: MaxWidth << 16 | MaxHeight
				inline static constexpr u32 PreferredSize = 0xDC;	// R: width << 16 | height: the machine's (display.gpu), what 0 in PixelWidth / PixelHeight means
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
				inline static constexpr u32 Privileged = 8;		// Fence, Flip or SetContext in a list: skipped
				inline static constexpr u32 NoAccess = 9;		// memory the context's map doesn't allow, or not in RAM: the command does nothing
				inline static constexpr u32 CallTooDeep = 10;	// a Call more than MaxCallDepth deep: skipped
				inline static constexpr u32 BadIndex = 11;		// past the surface table: nothing is drawn on or from it
				inline static constexpr u32 BadShader = 12;		// not a shader (or not its kind), or none bound: the command does nothing
				inline static constexpr u32 BadBuffer = 13;		// a buffer past the table, or not all in RAM (or not allowed)
				inline static constexpr u32 ShaderBudget = 14;	// a wave ran more than shader::Budget instructions: stopped there
				inline static constexpr u32 TooLarge = 15;		// a Dispatch or a draw of too many lanes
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
				inline static constexpr u8 SetContext = 0x07;		// map, status addr, the frame: addr, width, height, pitch, format (only from the ring)
				inline static constexpr u8 Call = 0x08;				// addr, words: a command list in RAM
				inline static constexpr u8 SetSurfaces = 0x09;		// addr, count: the surface table, 8 words an entry
				inline static constexpr u8 SetDepth = 0x0A;			// addr, width, height, pitch, format (Depth16; addr 0: none), or flag Table
				inline static constexpr u8 SetShader = 0x0B;		// addr, words: a shader binary (its kind's: compute, vertex, fragment); addr 0: none of them
				inline static constexpr u8 SetConstants = 0x0C;		// addr, words: the constants (Ldc), read when a Dispatch or a draw runs
				inline static constexpr u8 SetBuffers = 0x0D;		// addr, count: the buffer table (Ld, St), 4 words an entry: addr, bytes, flags (1: writable), 0
				inline static constexpr u8 Clear = 0x10;			// color (all of the clip)
				inline static constexpr u8 FillRect = 0x11;			// x, y, w, h, color
				inline static constexpr u8 Rect = 0x12;				// x, y, w, h, color, thickness
				inline static constexpr u8 Line = 0x13;				// x1, y1, x2, y2, color, thickness
				inline static constexpr u8 FillEllipse = 0x14;		// x, y, w, h, color
				inline static constexpr u8 Ellipse = 0x15;			// x, y, w, h, color, thickness
				inline static constexpr u8 FillTriangle = 0x16;		// x1, y1, x2, y2, x3, y3, color
				inline static constexpr u8 Pixels = 0x17;			// color, then a word a pixel: x << 16 | y (16 bits each, signed)
				inline static constexpr u8 FillRectList = 0x18;		// addr, count: entries of 5 words (x, y, w, h, color)
				inline static constexpr u8 Triangle = 0x19;			// mode, then 3 corners of 6 words: x, y (16.16 pixels), z (0..65535), u, v (16.16 texels), color
				inline static constexpr u8 ClearDepth = 0x1A;		// value: the depth surface in the clip
				inline static constexpr u8 RoundRect = 0x1C;		// x, y, w, h, radius, color, thickness (0: filled), softness (0: a pixel), corners (0: all): smooth, blended (version 8)
				inline static constexpr u8 TriangleList = 0x1B;		// addr, count, mode: entries of 18 words (3 corners as Triangle's)
				inline static constexpr u8 Blit = 0x20;				// sx, sy, w, h, dx, dy, mode (eBlit), key
				inline static constexpr u8 CopyRect = 0x21;			// sx, sy, w, h, dx, dy (within the target)
				inline static constexpr u8 BlitList = 0x22;			// addr, count: entries of 8 words (source index | mode << 16, sx, sy, w, h, dx, dy, key)
				inline static constexpr u8 StretchBlit = 0x23;		// sx, sy, sw, sh, dx, dy, dw, dh, mode | sampler << 8, key
				inline static constexpr u8 Dispatch = 0x40;			// groups x, y, z: the compute shader
				inline static constexpr u8 DrawTriangles = 0x41;	// vertices, instances, index buffer (NoIndex: none), its byte offset: the vertex and fragment shaders
				inline static constexpr u8 Text = 0x30;				// x, y, foreground, background, scale, count, then the characters (4 a word)
				inline static constexpr u8 GlyphRun = 0x32;			// font block addr, x, y (the baseline), color, count, then the characters (4 a word)
				inline static constexpr u8 TextGrid = 0x31;			// cells addr, columns, rows, pitch (0: columns * 4), x, y, palette addr (0: the screen's), first row
				inline static constexpr u8 GlyphGrid = 0x33;		// font block addr, cells addr, columns, rows, pitch (0: columns * 4), x, y, palette addr (0: the screen's), first row, cell width, cell height
			};
			struct tFlags
			{
				inline static constexpr u32 Blend = 0x01;			// drawing on ARGB32: alpha < 255 blended
				inline static constexpr u32 Interrupt = 0x01;		// Fence
				inline static constexpr u32 NoBackground = 0x02;	// Text: only the ink
				inline static constexpr u32 Table = 0x04;			// SetTarget, SetSource, SetDepth: word 1 is an index into the surface table
				inline static constexpr u32 DepthTest = 0x10;		// Triangle, TriangleList: a pixel only if its z <= the depth surface's
				inline static constexpr u32 DepthWrite = 0x20;		// ... and its z written there
				inline static constexpr u32 Smooth = 0x40;			// Line, FillEllipse, Ellipse: smooth edges, blended (version 8)
			};
			// Triangle's mode word: bits 0-4 the sampler (Rasterizer's eSampler), bit 8 textured (the
			// source, times the corners' colors; else the colors alone).
			struct tTriangleMode
			{
				inline static constexpr u32 Textured = 0x100;
			};
			// The pixel mode's screen sizes: up to 1920 x 1080, so 4:3 (1024 x 768) and 16:9 (1280 x 720,
			// 1366 x 768, 1600 x 900, 1920 x 1080) and anything between.
			inline constexpr u32 MinWidth = 16, MinHeight = 16, MaxWidth = 1920, MaxHeight = 1080;
			inline constexpr u32 IdValue = 0x47505530;			// "GPU0"
			inline constexpr u32 VersionValue = 8;			// 4: TextGrid. 5: GlyphRun. 6: GlyphGrid. 7: version 2 fonts (phases, kerning, linear blending). 8: smooth shapes (Smooth, RoundRect)
			inline constexpr u32 MaxCallDepth = 4;				// Calls in lists in lists ...
			inline constexpr u32 NoSource = 0xFFFF;				// BlitList: the current source (SetSource), not the table's
			inline constexpr u32 PermissionMapBytes = 16384;	// the CPU's: 65536 pages of 4 KiB, 2 bits each
			inline constexpr u32 NoIndex = 0xFFFFFFFF;			// DrawTriangles: no index buffer
			inline constexpr u64 MaxDispatchLanes = 1ull << 26;
			inline constexpr u32 MaxDrawVertices = 1u << 22;	// vertices x instances
			inline constexpr u32 MaxBuffers = 256;

			// What the machine file says (display.gpu).
			struct tConfig
			{
				bool enabled { true };			// false: no pixel mode, the registers read 0
				u32 width { 640 };				// the screen's size when PixelWidth / PixelHeight are 0
				u32 height { 480 };
				u32 shaderThreads { 0 };		// the host threads that run shaders: 0 as many as it has cores (16 at most), 1 one
			};

			class GPU
			{
				public:
					// Bytes of the machine's RAM to read and write in place, or nullptr (not all in RAM).
					using MemoryFn = std::function<u8*(u32 addr, u32 size)>;
					using InterruptFn = std::function<void(void)>;
					// A surface as the commands give it (address 0: the screen).
					struct tSurfaceDesc
					{
						u32 addr { 0 }, width { 0 }, height { 0 }, pitch { 0 }, format { 0 };
						inline bool operator==(const tSurfaceDesc& o) const { return addr == o.addr && width == o.width && height == o.height && pitch == o.pitch && format == o.format; }
					};
					// What SetContext sets: the permission map (0: no checks), where the first error of a
					// list goes (0: nowhere), and the frame that surface address 0 is (address 0: the screen's).
					struct tContextDesc { u32 map { 0 }, status { 0 }; tSurfaceDesc frame; };
					// The GPU's state beside the machine's memory (for the debugger).
					struct tState
					{
						u32 registers[tRegisters::Count];
						tSurfaceDesc target, source;
						i32 clip[4];
						u32 font[3];
						tContextDesc context;
						u32 table[2];		// the surface table: addr, count
						tSurfaceDesc depth;
						u32 shaders[3][2];	// compute, vertex, fragment: addr, words (decoded again from memory)
						u32 constants[2];
						u32 buffers[2];
					};

				public:
					GPU(void);
					~GPU(void);
					inline void setMemory(MemoryFn memory) { m_memory = std::move(memory); }
					inline void setInterrupt(InterruptFn interrupt) { m_interrupt = std::move(interrupt); }
					// Before the machine starts (sizes clamped to MinWidth .. MaxWidth, ...).
					void configure(const tConfig& config);
					inline bool enabled(void) const { return m_config.enabled; }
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
					// The ring's command at offset (copied to m_command), then run.
					void execute(u32 offset);
					// The command in m_command (words long), from the ring (depth 0) or a list.
					void run(u32 words, u32 depth);
					void call(u32 addr, u32 words, u32 depth);
					// The error in the registers (the ring's command: m_errorRing), and in the context's
					// status word if it has none yet ((code << 24) | m_errorList).
					void fail(u32 code);
					// Memory the context allows (write: the target), in RAM: its bytes, or nullptr
					// (m_denied: the map said no).
					u8* access(u32 addr, u32 size, bool write);
					bool allowed(u32 addr, u32 size, bool write) const;
					// A surface's bytes (address 0: the context's frame, or the screen). False: not one
					// (m_denied: the map said no).
					bool resolve(const tSurfaceDesc& desc, tSurface& out, bool write, bool depth = false);
					// As resolve, kept while the context and the description stay the same.
					struct tCached { tSurfaceDesc desc; tSurface surface; bool valid { false }; };
					bool resolveCached(const tSurfaceDesc& desc, tSurface& out, bool write, tCached& cache, bool depth = false);
					// The depth surface into ctx for a test and/or a write (false, with the error: none, or bad).
					bool depthContext(tContext& ctx, bool test, bool write);
					// The source (and the palette into ctx for Indexed8 onto ARGB32). False, with the error.
					bool source(tContext& ctx, tSurface& out);
					// count triangles of 72 bytes (3 corners as Triangle's), mode as Triangle's word 1.
					void triangles(tContext& ctx, const u8* corners, u32 count, u32 mode, u32 flags);
					// Entry index of the surface table (false, with the error: not there).
					bool tableEntry(u32 index, tSurfaceDesc& out);
					// The target, the clip and the palette for a drawing command. False (with the error) if
					// the target isn't valid.
					bool context(tContext& ctx, bool blend);
					// The font Text and TextGrid draw with (SetFont's, or the built-in one). False, with the error.
					bool currentFont(tFont& out);
					// A GlyphRun / GlyphGrid font block at addr, checked (false: failed, the error set); its line height and ascent.
					bool glyphFont(u32 addr, tGlyphFont& font, u32* line, u32* ascent);
					// draw(ctx) for a command whose pixels don't depend on each other's (fills, blends, copies
					// between surfaces that don't overlap), covering x, y, w x h: when that's large (in the
					// clip), in bands of rows on the workers, each with its clip. The same pixels either way.
					void bands(const tContext& ctx, i64 x, i64 y, i64 w, i64 h, const std::function<void(const tContext&)>& draw);
					void forget(void);		// the cached surfaces

					// ---- Shaders (GPUShaders.cpp) ----
					void setShader(u32 addr, u32 words);
					// The bindings a program uses (constants, its buffers, its surfaces). False, with the error.
					bool bind(const shader::tProgram& program, shader::tBindings& out, std::vector<u32>& constants);
					void dispatch(u32 gx, u32 gy, u32 gz);
					void drawTriangles(tContext& ctx, u32 vertices, u32 instances, u32 indexSlot, u32 indexOffset);
					void resetShaders(void);

				private:
					std::atomic<u32> m_registers[tRegisters::Count];
					MemoryFn m_memory { nullptr };
					tConfig m_config;
					InterruptFn m_interrupt { nullptr };

					// The drawing state: only the thread that runs the commands uses it (m_work held).
					tSurfaceDesc m_target, m_source;
					i32 m_clip[4] { 0, 0, 0, 0 };		// w or h 0: none
					u32 m_font[3] { 0, 0, 0 };			// addr, cell width, cell height
					tContextDesc m_ctx;
					const u8* m_mapBytes { nullptr };	// m_ctx.map's bytes (nullptr with a map: everything denied)
					u32 m_table[2] { 0, 0 };			// addr, count
					tSurfaceDesc m_depth;					// (addr 0: none)
					tCached m_targetCache, m_sourceCache, m_depthCache;
					bool m_denied { false };
					u32 m_errorRing { 0 };				// the ring's command being run: its offset
					u32 m_errorList { 0 };				// in the list it called: the command's word offset
					std::vector<u8> m_builtinFont;
					i32 m_builtinCellWidth { 0 };
					i32 m_builtinCellHeight { 0 };
					std::vector<u8> m_command;		// the command being run, its bytes as in the ring
					u32 m_paletteCache[256];

					// Shaders: the bound ones (compute, vertex, fragment), decoded, and the cache of decoded binaries.
					struct tShaderSlot { u32 addr { 0 }, words { 0 }; std::shared_ptr<const shader::tProgram> program; };
					tShaderSlot m_shaders[3];
					std::map<std::pair<u32, u64>, std::shared_ptr<const shader::tProgram>> m_shaderCache;	// (addr, hash of the words)
					u32 m_constants[2] { 0, 0 };		// addr, words
					u32 m_buffers[2] { 0, 0 };			// addr, count
					tWorkers m_workers;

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
