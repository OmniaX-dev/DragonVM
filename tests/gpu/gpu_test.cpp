// gpu_test — tests for the video card's GPU (src/hardware/gpu): the drawing, and the command ring,
// on memory of its own. Run: ./bin/gpu_test   (exit code 0: all passed)

#include "../../src/hardware/gpu/GPU.hpp"
#include "../../src/hardware/gpu/ShaderAsm.hpp"

#include <bit>
#include <cmath>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

using namespace dragon::hw::gpu;

static int g_failures = 0;
static int g_checks = 0;
static const char* g_test = "";

#define CHECK(cond) do { g_checks++; if (!(cond)) { g_failures++; std::printf("  FAILED %s:%d [%s]: %s\n", __FILE__, __LINE__, g_test, #cond); } } while (0)
#define CHECK_EQ(a, b) do { g_checks++; long long va_ = (long long)(a), vb_ = (long long)(b); if (va_ != vb_) { g_failures++; std::printf("  FAILED %s:%d [%s]: %s == %s (%lld != %lld)\n", __FILE__, __LINE__, g_test, #a, #b, va_, vb_); } } while (0)

// ---- Surfaces of their own ----
struct Image
{
	std::vector<u8> bytes;
	tSurface surface;
	Image(i32 w, i32 h, u8 format, u32 pad = 0)
	{
		const u32 pitch = static_cast<u32>(w) * bytesPerPixel(format) + pad;
		bytes.assign(static_cast<size_t>(pitch) * h, 0);
		surface = { bytes.data(), w, h, pitch, format };
	}
	tContext context(void) const
	{
		tContext ctx;
		ctx.target = surface;
		ctx.setClip(0, 0, 0, 0);
		return ctx;
	}
	u32 at(i32 x, i32 y) const
	{
		const u8* p = surface.row(y) + static_cast<size_t>(x) * bytesPerPixel(surface.format);
		if (surface.format == eFormat::Indexed8)
			return p[0];
		return (static_cast<u32>(p[0]) << 24) | (static_cast<u32>(p[1]) << 16) | (static_cast<u32>(p[2]) << 8) | p[3];
	}
	int count(u32 value) const
	{
		int n = 0;
		for (i32 y = 0; y < surface.height; y++)
			for (i32 x = 0; x < surface.width; x++)
				n += (at(x, y) == value);
		return n;
	}
};

static void test_rects(void)
{
	g_test = "rects";
	Image img(20, 10, eFormat::Indexed8, 3);		// (rows with padding after them)
	tContext ctx = img.context();
	fillRect(ctx, 2, 3, 4, 5, 7);
	CHECK_EQ(img.count(7), 20);
	CHECK_EQ(img.at(2, 3), 7);
	CHECK_EQ(img.at(5, 7), 7);
	CHECK_EQ(img.at(6, 7), 0);
	CHECK_EQ(img.at(5, 8), 0);
	// Clipped by the target, then by a clip rectangle; nothing outside it, the padding untouched.
	fillRect(ctx, -100, -100, 1000, 1000, 1);
	CHECK_EQ(img.count(1), 200);
	for (i32 y = 0; y < 10; y++)
		for (u32 i = 20; i < img.surface.pitch; i++)
			CHECK_EQ(img.surface.row(y)[i], 0);
	ctx.setClip(5, 2, 3, 4);
	fillRect(ctx, 0, 0, 20, 10, 2);
	CHECK_EQ(img.count(2), 12);
	CHECK_EQ(img.at(5, 2), 2);
	CHECK_EQ(img.at(8, 2), 1);
	// Huge values: no overflow, no hang.
	ctx.setClip(0, 0, 0, 0);
	fillRect(ctx, 2147483000, 2147483000, 2147483647, 2147483647, 3);
	fillRect(ctx, -2147483647, 0, 2147483647, 1, 3);
	CHECK_EQ(img.count(3), 0);
	// A border, thickness 2, inside the rectangle.
	Image b(10, 10, eFormat::Indexed8);
	tContext bc = b.context();
	drawRect(bc, 1, 1, 8, 8, 9, 2);
	CHECK_EQ(b.count(9), 64 - 16);
	CHECK_EQ(b.at(1, 1), 9);
	CHECK_EQ(b.at(4, 4), 0);
	CHECK_EQ(b.at(2, 4), 9);
	CHECK_EQ(b.at(3, 4), 0);
	// ARGB32: the bytes A, R, G, B (big-endian, as the machine stores words).
	Image c(4, 2, eFormat::ARGB32);
	tContext cc = c.context();
	fillRect(cc, 1, 0, 2, 1, 0xFF336699);
	CHECK_EQ(c.bytes[4], 0xFF);
	CHECK_EQ(c.bytes[5], 0x33);
	CHECK_EQ(c.bytes[6], 0x66);
	CHECK_EQ(c.bytes[7], 0x99);
	CHECK_EQ(c.count(0xFF336699), 2);
}

static void test_blend(void)
{
	g_test = "blend";
	CHECK_EQ(blendOver(0xFFFF0000, 0xFF0000FF), 0xFFFF0000);
	CHECK_EQ(blendOver(0x00FF0000, 0xFF0000FF), 0xFF0000FF);
	const u32 half = blendOver(0x80FF0000, 0xFF0000FF);
	CHECK_EQ(half >> 24, 0xFF);
	CHECK(((half >> 16) & 0xFF) >= 0x7F && ((half >> 16) & 0xFF) <= 0x81);
	CHECK(((half) & 0xFF) >= 0x7E && ((half) & 0xFF) <= 0x80);
	// Onto a transparent pixel: the source as it is.
	CHECK_EQ(blendOver(0x80FF0000, 0x00000000), 0x80FF0000);
	Image img(4, 1, eFormat::ARGB32);
	tContext ctx = img.context();
	fillRect(ctx, 0, 0, 4, 1, 0xFF0000FF);
	ctx.blend = true;
	fillRect(ctx, 0, 0, 2, 1, 0x80FF0000);
	CHECK(img.at(0, 0) != 0xFF0000FF && img.at(0, 0) != 0x80FF0000);
	CHECK_EQ(img.at(2, 0), 0xFF0000FF);
	ctx.blend = false;
	fillRect(ctx, 0, 0, 1, 1, 0x80FF0000);
	CHECK_EQ(img.at(0, 0), 0x80FF0000);
}

// Each pixel of a rectangle split into two triangles is drawn once (the top-left rule), and a
// triangle drawn in bands of rows (as threads would) is the same as drawn whole.
static void test_triangles(void)
{
	g_test = "triangles";
	for (int shape = 0; shape < 3; shape++)
	{
		Image a(40, 30, eFormat::Indexed8), b(40, 30, eFormat::Indexed8);
		tContext ca = a.context(), cb = b.context();
		const float x0 = 3.3f + shape, y0 = 2.7f, x1 = 35.1f - shape, y1 = 26.4f + shape * 0.5f;
		fillTriangleF(ca, x0, y0, x1, y0, x1, y1, 1);
		fillTriangleF(cb, x0, y0, x1, y1, x0, y1, 1);
		int both = 0, either = 0;
		for (i32 y = 0; y < 30; y++)
			for (i32 x = 0; x < 40; x++)
			{
				both += (a.at(x, y) && b.at(x, y));
				either += (a.at(x, y) || b.at(x, y));
			}
		CHECK_EQ(both, 0);
		// The rectangle's pixels whose centers are inside it.
		int inside = 0;
		for (i32 y = 0; y < 30; y++)
			for (i32 x = 0; x < 40; x++)
				inside += (x + 0.5f >= x0 && x + 0.5f < x1 && y + 0.5f >= y0 && y + 0.5f < y1);
		CHECK_EQ(either, inside);
	}
	// A fan of triangles around a point: each pixel once.
	{
		Image sum(64, 64, eFormat::Indexed8);
		const float cx = 31.7f, cy = 30.2f;
		const float pts[][2] = { { 2, 3 }, { 60, 1.5f }, { 62.5f, 40 }, { 33, 63 }, { 1, 50 } };
		int overlaps = 0;
		for (int i = 0; i < 5; i++)
		{
			Image t(64, 64, eFormat::Indexed8);
			tContext ct = t.context();
			fillTriangleF(ct, cx, cy, pts[i][0], pts[i][1], pts[(i + 1) % 5][0], pts[(i + 1) % 5][1], 1);
			for (size_t k = 0; k < t.bytes.size(); k++)
			{
				overlaps += (t.bytes[k] && sum.bytes[k]);
				sum.bytes[k] |= t.bytes[k];
			}
		}
		CHECK_EQ(overlaps, 0);
	}
	// Bands.
	{
		Image whole(50, 50, eFormat::ARGB32), banded(50, 50, eFormat::ARGB32);
		tContext cw = whole.context();
		fillTriangleF(cw, 4.2f, 1.1f, 47.9f, 20.5f, 13.3f, 48.8f, 0xFF112233);
		for (i32 band = 0; band < 50; band += 7)
		{
			tContext cb = banded.context();
			cb.setClip(0, band, 50, 7);
			fillTriangleF(cb, 4.2f, 1.1f, 47.9f, 20.5f, 13.3f, 48.8f, 0xFF112233);
		}
		CHECK(whole.bytes == banded.bytes);
		CHECK(whole.count(0xFF112233) > 400);
	}
	// Degenerate and far away ones: nothing, no hang.
	Image d(10, 10, eFormat::Indexed8);
	tContext cd = d.context();
	fillTriangle(cd, 1, 1, 5, 5, 9, 9, 1);
	fillTriangle(cd, 1, 1, 1, 1, 1, 1, 1);
	fillTriangle(cd, -2000000000, -2000000000, 2000000000, -2000000000, 0, 2000000000, 2);
	CHECK_EQ(d.count(1), 0);
	CHECK_EQ(d.count(2), 100);
}

static void test_lines_and_ellipses(void)
{
	g_test = "lines";
	Image img(20, 20, eFormat::Indexed8);
	tContext ctx = img.context();
	drawLine(ctx, 2, 3, 15, 9, 1, 1);
	CHECK_EQ(img.at(2, 3), 1);
	CHECK_EQ(img.at(15, 9), 1);
	CHECK_EQ(img.count(1), 14);		// a pixel a column
	drawLine(ctx, 4, 0, 4, 19, 2, 1);
	CHECK_EQ(img.count(2), 20);
	drawLine(ctx, 7, 7, 7, 7, 3, 1);
	CHECK_EQ(img.count(3), 1);
	// Very long lines cost only the clip's size.
	const auto start = std::chrono::steady_clock::now();
	drawLine(ctx, -2147483647, -2147483000, 2147483647, 2147483000, 4, 1);
	drawLine(ctx, 0, -2147483647, 1, 2147483647, 4, 1);
	CHECK(std::chrono::steady_clock::now() - start < std::chrono::milliseconds(200));
	CHECK(img.count(4) > 0);
	// Thick: a band, centered.
	Image t(30, 30, eFormat::Indexed8);
	tContext tc = t.context();
	drawLine(tc, 5, 15, 25, 15, 1, 5);
	CHECK_EQ(t.at(15, 13), 1);
	CHECK_EQ(t.at(15, 17), 1);
	CHECK_EQ(t.at(15, 12), 0);
	CHECK_EQ(t.at(15, 18), 0);

	g_test = "ellipses";
	Image e(40, 40, eFormat::Indexed8);
	tContext ec = e.context();
	fillEllipse(ec, 5, 5, 30, 30, 1);
	const int filled = e.count(1);
	CHECK(filled > 680 && filled < 730);		// pi * 15^2 = 707
	// Symmetric.
	for (i32 y = 0; y < 40; y++)
		for (i32 x = 0; x < 40; x++)
			CHECK_EQ(e.at(x, y), e.at(39 - x, y));
	for (i32 y = 0; y < 40; y++)
		for (i32 x = 0; x < 40; x++)
			CHECK_EQ(e.at(x, y), e.at(x, 39 - y));
	// The ring is inside the fill, and has nothing in the middle.
	Image r(40, 40, eFormat::Indexed8);
	tContext rc = r.context();
	drawEllipse(rc, 5, 5, 30, 30, 1, 3);
	int outside = 0;
	for (size_t k = 0; k < r.bytes.size(); k++)
		outside += (r.bytes[k] && !e.bytes[k]);
	CHECK_EQ(outside, 0);
	CHECK_EQ(r.at(20, 20), 0);
	CHECK_EQ(r.at(20, 5), 1);
	CHECK(r.count(1) < filled / 2);
}

static void test_blits(void)
{
	g_test = "blits";
	Image src(4, 4, eFormat::Indexed8);
	for (u32 i = 0; i < 16; i++)
		src.bytes[i] = static_cast<u8>(i);
	Image dst(10, 10, eFormat::Indexed8);
	tContext ctx = dst.context();
	CHECK(blit(ctx, src.surface, 0, 0, 4, 4, 3, 3, eBlit::Copy, 0));
	CHECK_EQ(dst.at(3, 3), 0);
	CHECK_EQ(dst.at(6, 6), 15);
	CHECK_EQ(dst.at(4, 3), 1);
	// Color key: 5 isn't copied.
	Image k(10, 10, eFormat::Indexed8);
	tContext kc = k.context();
	fillRect(kc, 0, 0, 10, 10, 99);
	CHECK(blit(kc, src.surface, 0, 0, 4, 4, 0, 0, eBlit::ColorKey, 5));
	CHECK_EQ(k.at(1, 1), 99);
	CHECK_EQ(k.at(2, 1), 6);
	// Clipped at the source and at the target.
	Image c(4, 4, eFormat::Indexed8);
	tContext cc = c.context();
	CHECK(blit(cc, src.surface, -2, -2, 8, 8, 1, 1, eBlit::Copy, 0));
	CHECK_EQ(c.at(3, 3), src.at(0, 0));
	CHECK_EQ(c.at(2, 2), 0);
	// Indexed8 onto ARGB32: through the palette.
	Image a(4, 4, eFormat::ARGB32);
	tContext ac = a.context();
	CHECK(blit(ac, src.surface, 0, 0, 4, 4, 0, 0, eBlit::Copy, 0));
	CHECK_EQ(a.at(1, 0), defaultPalette()[1]);
	CHECK_EQ(a.at(3, 3), defaultPalette()[15]);
	// ARGB32 onto Indexed8: no.
	CHECK(!blit(ctx, a.surface, 0, 0, 4, 4, 0, 0, eBlit::Copy, 0));
	// A scroll within the surface, both ways (the source read before it's written).
	Image s(8, 8, eFormat::Indexed8);
	for (i32 y = 0; y < 8; y++)
		for (i32 x = 0; x < 8; x++)
			s.bytes[y * 8 + x] = static_cast<u8>(y * 8 + x);
	tContext sc = s.context();
	copyRect(sc, 0, 1, 8, 7, 0, 0);
	for (i32 y = 0; y < 7; y++)
		CHECK_EQ(s.at(3, y), (y + 1) * 8 + 3);
	copyRect(sc, 0, 0, 8, 7, 0, 1);
	for (i32 y = 1; y < 8; y++)
		CHECK_EQ(s.at(3, y), y * 8 + 3);
	copyRect(sc, 1, 0, 7, 8, 0, 0);
	CHECK_EQ(s.at(0, 4), 4 * 8 + 1);
}

// A font of its own: 3 x 4 cells, 'A' a full block, 'B' a vertical bar.
static std::vector<u8> make_font(void)
{
	std::vector<u8> sheet(48 * 64, 0);
	auto cell = [&](u8 c, i32 x, i32 y) -> u8& { return sheet[static_cast<size_t>((c / 16) * 4 + y) * 48 + (c % 16) * 3 + x]; };
	for (i32 y = 0; y < 4; y++)
		for (i32 x = 0; x < 3; x++)
			cell('A', x, y) = 1;
	for (i32 y = 0; y < 4; y++)
		cell('B', 1, y) = 1;
	return sheet;
}

static void test_text(void)
{
	g_test = "text";
	std::vector<u8> sheet = make_font();
	tFont font { { sheet.data(), 48, 64, 48, eFormat::Indexed8 }, 3, 4 };
	CHECK(font.valid());
	Image img(20, 12, eFormat::Indexed8);
	tContext ctx = img.context();
	const u8 text[] = { 'A', 'B', '\n', 'B' };
	drawText(ctx, font, 1, 1, 5, 6, false, 1, text, 4);
	CHECK_EQ(img.count(5), 12 + 4 + 4);
	CHECK_EQ(img.count(6), 8 + 8);
	CHECK_EQ(img.at(1, 1), 5);
	CHECK_EQ(img.at(4, 1), 6);
	CHECK_EQ(img.at(5, 1), 5);
	CHECK_EQ(img.at(2, 5), 5);
	Image t(20, 12, eFormat::Indexed8);
	tContext tc = t.context();
	drawText(tc, font, 0, 0, 5, 6, true, 2, text, 2);
	CHECK_EQ(t.count(5), 48 + 16);
	CHECK_EQ(t.count(6), 0);
}

// ---- The GPU with its ring, on 4 MiB of "RAM" at 0x01010000 ----
struct Machine
{
	static constexpr u32 Base = 0x01010000;
	std::vector<u8> ram = std::vector<u8>(4u << 20, 0);
	GPU gpu;
	int interrupts = 0;
	u32 ring = Base + 0x1000, size = 256, head = 0;
	Machine(void)
	{
		gpu.setMemory([this](u32 addr, u32 n) -> u8* {
			if (addr < Base || n == 0 || static_cast<u64>(addr) - Base + n > ram.size())
				return nullptr;
			return ram.data() + (addr - Base);
		});
		gpu.setInterrupt([this](void) { interrupts++; });
		gpu.setBuiltinFont(make_font(), 3, 4);
		gpu.writeRegister(tRegisters::RingAddr, ring);
		gpu.writeRegister(tRegisters::RingSize, size);
	}
	void put32(u32 addr, u32 v) { u8* p = &ram[addr - Base]; p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
	u32 get32(u32 addr) const { const u8* p = &ram[addr - Base]; return (u32(p[0]) << 24) | (u32(p[1]) << 16) | (u32(p[2]) << 8) | p[3]; }
	// A command: its words after the header, which gets the length.
	void command(u8 op, std::vector<u32> args, u32 flags = 0, bool ring_doorbell = true)
	{
		const u32 words = static_cast<u32>(args.size()) + 1;
		// Room in the ring: the GPU's tail not overtaken (a byte short of full, so that a full
		// ring isn't an empty one). Behind on the GPU's thread: the doorbell, and wait.
		auto room = [&](void) { return (gpu.readRegister(tRegisters::RingTail) + size - head - 4) % size; };
		if (room() < words * 4)
		{
			doorbell();
			for (int i = 0; i < 2000 && room() < words * 4; i++)
				std::this_thread::sleep_for(std::chrono::microseconds(200));
		}
		put32(ring + head, (words << 16) | (flags << 8) | op);
		head = (head + 4) % size;
		for (u32 a : args)
		{
			put32(ring + head, a);
			head = (head + 4) % size;
		}
		if (ring_doorbell)
			doorbell();
	}
	void doorbell(void) { gpu.writeRegister(tRegisters::RingHead, head); }
	bool wait_idle(void)
	{
		for (int i = 0; i < 2000; i++)
		{
			if (gpu.readRegister(tRegisters::RingTail) == head && (gpu.readRegister(tRegisters::Status) & tStatus::Busy) == 0)
				return true;
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		return false;
	}
	u8 pixel8(u32 frame, u32 pitch, i32 x, i32 y) const { return ram[frame - Base + y * pitch + x]; }
};

static void draw_scene(Machine& m, u32 frame)
{
	// The screen: 64 x 48 ARGB32 at frame.
	m.gpu.writeRegister(tRegisters::PixelWidth, 64);
	m.gpu.writeRegister(tRegisters::PixelHeight, 48);
	m.gpu.writeRegister(tRegisters::PixelFormat, eFormat::ARGB32);
	m.gpu.writeRegister(tRegisters::FrameAddr, frame);
	m.command(tCommands::SetTarget, { 0, 0, 0, 0, 0 });
	m.command(tCommands::Clear, { 0xFF000000 });
	m.command(tCommands::FillRect, { 4, 4, 20, 10, 0xFFFF0000 });
	m.command(tCommands::FillEllipse, { 30, 5, 20, 20, 0xFF00FF00 });
	m.command(tCommands::FillTriangle, { 2, 40, 30, 20, 50, 46, 0x800000FF }, tFlags::Blend);
	m.command(tCommands::Line, { 0, 0, 63, 47, 0xFFFFFFFF, 1 });
	m.command(tCommands::Text, { 40, 30, 0xFFFFFF00, 0xFF202020, 1, 3, ('A' << 24) | ('B' << 16) | ('A' << 8) }, 0);
	m.command(tCommands::Fence, { 42 }, tFlags::Interrupt);
}

static void test_ring(void)
{
	g_test = "ring";
	Machine m;
	const u32 frame = Machine::Base + 0x10000;
	draw_scene(m, frame);
	CHECK(m.head > 128);
	draw_scene(m, frame);		// (past the ring's end, 256 bytes: the commands wrap)
	CHECK_EQ(m.gpu.readRegister(tRegisters::Fence), 42);
	CHECK_EQ(m.interrupts, 2);
	CHECK_EQ(m.gpu.readRegister(tRegisters::RingTail), m.head);
	CHECK_EQ(m.gpu.readRegister(tRegisters::Status), 0);
	CHECK_EQ(m.get32(frame + (5 * 64 + 5) * 4), 0xFFFF0000);
	CHECK_EQ(m.get32(frame + (0 * 64 + 0) * 4), 0xFFFFFFFF);
	CHECK_EQ(m.get32(frame + (15 * 64 + 40) * 4), 0xFF00FF00);
	CHECK_EQ(m.get32(frame + (30 * 64 + 40) * 4), 0xFFFFFF00);		// 'A': ink
	CHECK_EQ(m.get32(frame + (30 * 64 + 43) * 4), 0xFF202020);		// 'B': its background
	CHECK(m.head < 128);

	// The GPU's own thread draws the same.
	Machine t;
	t.gpu.startThread();
	draw_scene(t, frame);
	CHECK(t.wait_idle());
	draw_scene(t, frame);
	CHECK(t.wait_idle());
	CHECK_EQ(t.gpu.readRegister(tRegisters::Fence), 42);
	CHECK_EQ(t.interrupts, 2);
	CHECK(std::memcmp(&m.ram[frame - Machine::Base], &t.ram[frame - Machine::Base], 64 * 48 * 4) == 0);
	// Many at once while it runs.
	for (int i = 0; i < 200; i++)
		t.command(tCommands::Fence, { static_cast<u32>(i) }, 0, i % 7 == 0);
	t.doorbell();
	CHECK(t.wait_idle());
	CHECK_EQ(t.gpu.readRegister(tRegisters::Fence), 199);
	t.gpu.stopThread();
	CHECK(!t.gpu.threaded());

	g_test = "ring errors";
	Machine e;
	e.command(0x7F, { 1, 2, 3 });
	CHECK((e.gpu.readRegister(tRegisters::Status) & tStatus::Error) != 0);
	CHECK_EQ(e.gpu.readRegister(tRegisters::ErrorCode), tErrors::UnknownCommand);
	CHECK_EQ(e.gpu.readRegister(tRegisters::ErrorOffset), 0);
	e.command(tCommands::Fence, { 5 });		// (skipped by its length: the next one runs)
	CHECK_EQ(e.gpu.readRegister(tRegisters::Fence), 5);
	e.gpu.writeRegister(tRegisters::Status, 0);
	CHECK_EQ(e.gpu.readRegister(tRegisters::Status), 0);
	e.command(tCommands::FillRect, { 1, 2 });
	CHECK_EQ(e.gpu.readRegister(tRegisters::ErrorCode), tErrors::TooShort);
	// No target in RAM: a bad surface.
	e.command(tCommands::SetTarget, { 0x100, 10, 10, 10, 0 });
	e.command(tCommands::Clear, { 1 });
	CHECK_EQ(e.gpu.readRegister(tRegisters::ErrorCode), tErrors::BadSurface);
	// Pitch 0: a whole row (as FramePitch 0); a pitch below it: a bad surface.
	e.gpu.writeRegister(tRegisters::Status, 0);
	e.command(tCommands::SetTarget, { Machine::Base + 0x30000, 8, 4, 0, 1 });
	e.command(tCommands::FillRect, { 0, 3, 8, 1, 0xFF00FF00 });
	CHECK_EQ(e.gpu.readRegister(tRegisters::Status) & tStatus::Error, 0);
	CHECK_EQ(e.get32(Machine::Base + 0x30000 + 3 * 32 + 7 * 4), 0xFF00FF00);
	CHECK_EQ(e.get32(Machine::Base + 0x30000 + 3 * 32 - 4), 0);
	e.command(tCommands::SetTarget, { Machine::Base + 0x30000, 8, 4, 31, 1 });
	e.command(tCommands::Clear, { 1 });
	CHECK_EQ(e.gpu.readRegister(tRegisters::ErrorCode), tErrors::BadSurface);
	// A length past RingHead: the rest dropped.
	const u32 at = e.head;
	e.put32(e.ring + e.head, (9u << 16) | tCommands::Fence);
	e.head = (e.head + 8) % e.size;
	e.doorbell();
	CHECK_EQ(e.gpu.readRegister(tRegisters::ErrorCode), tErrors::Truncated);
	CHECK_EQ(e.gpu.readRegister(tRegisters::ErrorOffset), at);
	CHECK_EQ(e.gpu.readRegister(tRegisters::RingTail), e.head);
	// A ring not in RAM.
	e.gpu.writeRegister(tRegisters::RingAddr, 0x10);
	CHECK_EQ(e.gpu.readRegister(tRegisters::RingHead), 0);
	e.gpu.writeRegister(tRegisters::RingHead, 8);
	CHECK_EQ(e.gpu.readRegister(tRegisters::ErrorCode), tErrors::BadRing);
	CHECK_EQ(e.gpu.readRegister(tRegisters::RingTail), 8);
	// Read-only registers stay.
	e.gpu.writeRegister(tRegisters::Fence, 77);
	e.gpu.writeRegister(tRegisters::RingTail, 4);
	CHECK_EQ(e.gpu.readRegister(tRegisters::Fence), 5);
	CHECK_EQ(e.gpu.readRegister(tRegisters::RingTail), 8);

	g_test = "flip";
	Machine f;
	f.gpu.writeRegister(tRegisters::FrameAddr, 0x01020000);
	f.command(tCommands::Flip, { 0x01030000 });
	CHECK_EQ(f.gpu.readRegister(tRegisters::NextFrameAddr), 0x01030000);
	CHECK_EQ(f.gpu.readRegister(tRegisters::FrameAddr), 0x01020000);
	f.gpu.vsync();
	CHECK_EQ(f.gpu.readRegister(tRegisters::FrameAddr), 0x01030000);
	CHECK_EQ(f.gpu.readRegister(tRegisters::NextFrameAddr), 0);
	CHECK_EQ(f.gpu.readRegister(tRegisters::FrameCount), 1);
	f.gpu.vsync();
	CHECK_EQ(f.gpu.readRegister(tRegisters::FrameAddr), 0x01030000);
	CHECK_EQ(f.gpu.readRegister(tRegisters::FrameCount), 2);
	// The screen's defaults, and clamped sizes.
	GPU::tSurfaceDesc d;
	f.gpu.screen(d);
	CHECK_EQ(d.width, 640);
	CHECK_EQ(d.height, 480);
	CHECK_EQ(d.pitch, 640);
	f.gpu.writeRegister(tRegisters::PixelWidth, 5000);
	f.gpu.writeRegister(tRegisters::PixelHeight, 3);
	f.gpu.writeRegister(tRegisters::PixelFormat, eFormat::ARGB32);
	f.gpu.screen(d);
	CHECK_EQ(d.width, MaxWidth);
	CHECK_EQ(d.height, MinHeight);
	CHECK_EQ(d.pitch, MaxWidth * 4);
	// 16:9 sizes, a width that isn't a multiple of 8 among them.
	f.gpu.writeRegister(tRegisters::PixelWidth, 1366);
	f.gpu.writeRegister(tRegisters::PixelHeight, 768);
	f.gpu.screen(d);
	CHECK_EQ(d.width, 1366);
	CHECK_EQ(d.height, 768);
	CHECK_EQ(d.pitch, 1366 * 4);
	f.gpu.writeRegister(tRegisters::PixelWidth, 1920);
	f.gpu.writeRegister(tRegisters::PixelHeight, 1080);
	f.gpu.screen(d);
	CHECK_EQ(d.width, 1920);
	CHECK_EQ(d.height, 1080);
	// Bytes of the registers: big-endian within the word.
	f.gpu.writeRegister8(tRegisters::PaletteAddr + 3, 0x44);
	f.gpu.writeRegister8(tRegisters::PaletteAddr, 0x01);
	CHECK_EQ(f.gpu.readRegister(tRegisters::PaletteAddr), 0x01000044);
	CHECK_EQ(f.gpu.readRegister8(tRegisters::FrameAddr + 1), 0x03);
	// The palette: from RAM (256 words), or the default one.
	u32 pal[256];
	f.gpu.writeRegister(tRegisters::PaletteAddr, 0);
	f.gpu.palette(pal);
	CHECK(std::memcmp(pal, defaultPalette(), sizeof(pal)) == 0);
	f.put32(Machine::Base + 0x2000 + 4 * 7, 0x00ABCDEF);
	f.gpu.writeRegister(tRegisters::PaletteAddr, Machine::Base + 0x2000);
	f.gpu.palette(pal);
	CHECK_EQ(pal[7], 0x00ABCDEF);
	CHECK_EQ(pal[8], 0);
	// A reset: all back.
	f.gpu.reset();
	CHECK_EQ(f.gpu.readRegister(tRegisters::FrameAddr), 0);
	CHECK_EQ(f.gpu.readRegister(tRegisters::RingSize), 0);

	g_test = "state";
	Machine s;
	s.command(tCommands::SetTarget, { Machine::Base + 0x20000, 32, 32, 32, 0 });
	s.command(tCommands::SetClip, { 1, 2, 3, 4 });
	GPU::tState st;
	s.gpu.saveState(st);
	s.command(tCommands::SetClip, { 0, 0, 0, 0 });
	// Back to the state on a machine with the memory as it was then (the ring's place included):
	// the clip is the saved one.
	Machine r;
	r.ram = s.ram;
	r.gpu.loadState(st);
	r.head = st.registers[(tRegisters::RingHead - tRegisters::First) / 4];
	r.command(tCommands::Clear, { 9 });
	int nines = 0;
	for (u32 i = 0; i < 32 * 32; i++)
		nines += (r.ram[0x20000 + i] == 9);
	CHECK_EQ(nines, 12);
}

// ---- Version 2: contexts (the map's checks, the status word), lists, the surface table ----
struct Context
{
	static constexpr u32 Map = Machine::Base + 0x300000;		// the permission map (16 KiB)
	static constexpr u32 Status = Machine::Base + 0x2F0000;	// the kernel's: not in the map
	static constexpr u32 Frame = Machine::Base + 0x100000;		// 64 x 48 ARGB32: read and write
	static constexpr u32 Other = Machine::Base + 0x110000;		// 16 x 16 ARGB32: read and write
	static constexpr u32 ReadOnly = Machine::Base + 0x120000;	// 16 x 16 ARGB32: read only
	static constexpr u32 Lists = Machine::Base + 0x200000;		// read only: lists, tables, entries
	Machine& m;
	explicit Context(Machine& machine) : m(machine)
	{
		permit(Frame, 64 * 48 * 4, 3);
		permit(Other, 16 * 16 * 4, 3);
		permit(ReadOnly, 16 * 16 * 4, 1);
		permit(Lists, 0x10000, 1);
	}
	void permit(u32 addr, u32 size, u8 bits)
	{
		for (u32 page = addr >> 12; page <= (addr + size - 1) >> 12; page++)
		{
			u8& b = m.ram[Map - Machine::Base + (page >> 2)];
			b = static_cast<u8>((b & ~(3u << ((page & 3) * 2))) | (bits << ((page & 3) * 2)));
		}
	}
	void set(u32 map = Map) { m.command(tCommands::SetContext, { map, Status, Frame, 64, 48, 0, eFormat::ARGB32 }); }
	// A list at addr: its commands, words as the ring has them. Its length in words.
	u32 list(u32 addr, std::vector<std::vector<u32>> commands)
	{
		u32 at = addr;
		for (auto& c : commands)
		{
			m.put32(at, (static_cast<u32>(c.size()) << 16) | c[0]);		// c[0]: op | flags << 8
			at += 4;
			for (size_t i = 1; i < c.size(); i++, at += 4)
				m.put32(at, c[i]);
		}
		return (at - addr) / 4;
	}
	u32 pixel(u32 surface, u32 pitch, u32 x, u32 y) const { return m.get32(surface + y * pitch + x * 4); }
	int count(u32 surface, u32 w, u32 h, u32 value) const
	{
		int n = 0;
		for (u32 y = 0; y < h; y++)
			for (u32 x = 0; x < w; x++)
				n += (pixel(surface, w * 4, x, y) == value);
		return n;
	}
	u32 status(void) const { return m.get32(Status); }
	void clear_status(void) { m.put32(Status, 0); m.gpu.writeRegister(tRegisters::Status, 0); }
};

static void test_contexts(void)
{
	g_test = "contexts";
	Machine m;
	m.size = 1024;
	m.gpu.writeRegister(tRegisters::RingSize, m.size);
	Context c(m);
	CHECK_EQ(m.gpu.readRegister(tRegisters::Version), VersionValue);

	// A list on the context's frame (target address 0), called from the ring.
	c.set();
	u32 n = c.list(Context::Lists, { { tCommands::Clear, 0xFF0000FF }, { tCommands::FillRect, 0, 0, 4, 2, 0xFFFF0000 } });
	m.command(tCommands::Call, { Context::Lists, n });
	CHECK_EQ(c.count(Context::Frame, 64, 48, 0xFFFF0000), 8);
	CHECK_EQ(c.count(Context::Frame, 64, 48, 0xFF0000FF), 64 * 48 - 8);
	CHECK_EQ(c.status(), 0);
	CHECK_EQ(m.gpu.readRegister(tRegisters::Status) & tStatus::Error, 0);

	// A read-only target, one outside the map: NoAccess, nothing drawn; the status word has the
	// first error and the offset in the list.
	n = c.list(Context::Lists, { { tCommands::SetTarget, Context::ReadOnly, 16, 16, 0, 1 }, { tCommands::Clear, 0xFF00FF00 },
								  { tCommands::SetTarget, Machine::Base + 0x130000, 16, 16, 0, 1 }, { tCommands::Clear, 0xFF00FF00 } });
	m.command(tCommands::Call, { Context::Lists, n });
	CHECK_EQ(c.count(Context::ReadOnly, 16, 16, 0xFF00FF00), 0);
	CHECK_EQ(m.get32(Machine::Base + 0x130000), 0);
	CHECK_EQ(c.status(), (tErrors::NoAccess << 24) | 6);		// the first Clear: word 6
	CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::NoAccess);
	c.clear_status();
	// ... but it may be a source.
	n = c.list(Context::Lists, { { tCommands::SetTarget, Context::Other, 16, 16, 0, 1 }, { tCommands::SetSource, Context::ReadOnly, 16, 16, 0, 1 },
								  { tCommands::Blit, 0, 0, 16, 16, 0, 0, 0, 0 } });
	m.put32(Context::ReadOnly + 4 * 17, 0xFFABCDEF);
	m.command(tCommands::Call, { Context::Lists, n });
	CHECK_EQ(c.pixel(Context::Other, 64, 1, 1), 0xFFABCDEF);
	CHECK_EQ(c.status(), 0);

	// The ring's own commands in a list: refused, the rest runs. (The state stays from one list to
	// the next within a context: a new context starts with the frame as the target again.)
	c.set();
	const u32 fence = m.gpu.readRegister(tRegisters::Fence);
	n = c.list(Context::Lists, { { tCommands::Fence, 77 }, { tCommands::Flip, Context::Other }, { tCommands::SetContext, 0, 0, 0, 0, 0, 0, 0 },
								  { tCommands::Clear, 0xFF123456 } });
	m.command(tCommands::Call, { Context::Lists, n });
	CHECK_EQ(m.gpu.readRegister(tRegisters::Fence), fence);
	CHECK_EQ(m.gpu.readRegister(tRegisters::NextFrameAddr), 0);
	CHECK_EQ(c.status(), (tErrors::Privileged << 24) | 0);
	CHECK_EQ(c.count(Context::Frame, 64, 48, 0xFF123456), 64 * 48);	// (the context's map still holds)
	c.clear_status();

	// Lists calling lists, at most MaxCallDepth deep; a list calling itself stops there.
	const u32 inner = Context::Lists + 0x1000, self = Context::Lists + 0x2000;
	const u32 ni = c.list(inner, { { tCommands::FillRect, 10, 10, 2, 2, 0xFF00FF00 } });
	n = c.list(Context::Lists, { { tCommands::Call, inner, ni }, { tCommands::FillRect, 20, 20, 1, 1, 0xFF00FF00 } });
	m.command(tCommands::Call, { Context::Lists, n });
	CHECK_EQ(c.count(Context::Frame, 64, 48, 0xFF00FF00), 5);
	CHECK_EQ(c.status(), 0);
	const u32 ns = c.list(self, { { tCommands::Pixels, 0xFFFFFFFF, 0 }, { tCommands::Call, self, 6 } });
	CHECK_EQ(ns, 6);
	m.command(tCommands::Call, { self, ns });
	CHECK_EQ(c.status(), (tErrors::CallTooDeep << 24) | 3);
	CHECK_EQ(c.pixel(Context::Frame, 256, 0, 0), 0xFFFFFFFF);
	c.clear_status();
	// A list whose last command goes past its end; a list the map doesn't allow.
	n = c.list(Context::Lists, { { tCommands::FillRect, 30, 30, 1, 1, 0xFFFFFF00 }, { tCommands::Clear, 0xFF000000 } });
	m.command(tCommands::Call, { Context::Lists, n - 1 });
	CHECK_EQ(c.status(), (tErrors::Truncated << 24) | 6);
	CHECK_EQ(c.pixel(Context::Frame, 256, 30, 30), 0xFFFFFF00);
	c.clear_status();
	m.command(tCommands::Call, { Context::Frame, 4 });			// (writable is readable: fine; this is pixels, not commands)
	c.clear_status();
	m.command(tCommands::Call, { Machine::Base + 0x130000, 2 });
	CHECK_EQ(c.status(), (tErrors::NoAccess << 24) | 0);
	c.clear_status();
	// No frame in the context: address 0 isn't the screen.
	m.gpu.writeRegister(tRegisters::PixelWidth, 16);
	m.gpu.writeRegister(tRegisters::PixelHeight, 16);
	m.gpu.writeRegister(tRegisters::PixelFormat, eFormat::ARGB32);
	m.gpu.writeRegister(tRegisters::FrameAddr, Context::Other);
	m.command(tCommands::SetContext, { Context::Map, Context::Status, 0, 0, 0, 0, 0 });
	n = c.list(Context::Lists, { { tCommands::Clear, 0xFF0000AA } });
	m.command(tCommands::Call, { Context::Lists, n });
	CHECK_EQ(c.count(Context::Other, 16, 16, 0xFF0000AA), 0);
	CHECK_EQ(c.status(), (tErrors::BadSurface << 24) | 0);
	c.clear_status();

	// The surface table: targets and sources by index; a bad index draws nothing.
	c.set();
	const u32 table = Context::Lists + 0x3000;
	auto entry = [&](u32 i, u32 addr, u32 w, u32 h) {
		m.put32(table + i * 32, addr); m.put32(table + i * 32 + 4, w); m.put32(table + i * 32 + 8, h);
		m.put32(table + i * 32 + 12, 0); m.put32(table + i * 32 + 16, eFormat::ARGB32);
	};
	entry(0, Context::Other, 16, 16);
	entry(1, Context::ReadOnly, 16, 16);
	for (u32 i = 0; i < 16 * 16; i++)
		m.put32(Context::ReadOnly + i * 4, (i % 2) ? 0xFF00FF00 : 0xFFFF00FF);		// magenta and green
	n = c.list(Context::Lists, { { tCommands::SetSurfaces, table, 2 },
								  { tCommands::SetTarget | (tFlags::Table << 8), 0 }, { tCommands::Clear, 0xFF000000 },
								  { tCommands::SetSource | (tFlags::Table << 8), 1 }, { tCommands::Blit, 0, 0, 16, 16, 0, 0, eBlit::ColorKey, 0xFFFF00FF } });
	m.command(tCommands::Call, { Context::Lists, n });
	CHECK_EQ(c.count(Context::Other, 16, 16, 0xFF00FF00), 128);
	CHECK_EQ(c.count(Context::Other, 16, 16, 0xFF000000), 128);
	CHECK_EQ(c.status(), 0);
	const int white = c.count(Context::Frame, 64, 48, 0xFFFFFFFF);
	n = c.list(Context::Lists, { { tCommands::SetSurfaces, table, 2 }, { tCommands::SetTarget | (tFlags::Table << 8), 2 }, { tCommands::Clear, 0xFFFFFFFF } });
	m.command(tCommands::Call, { Context::Lists, n });
	CHECK_EQ(c.status(), (tErrors::BadIndex << 24) | 3);
	CHECK_EQ(c.count(Context::Other, 16, 16, 0xFFFFFFFF), 0);
	CHECK_EQ(c.count(Context::Frame, 64, 48, 0xFFFFFFFF), white);
	CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::BadSurface);		// (then the Clear)
	c.clear_status();

	// FillRectList and BlitList.
	c.set();
	const u32 rects = Context::Lists + 0x4000, blits = Context::Lists + 0x5000;
	const u32 r[] = { 0, 0, 2, 2, 0xFFFF0000,  10, 0, 3, 1, 0xFF00FF00,  60, 40, 10, 10, 0x80FFFFFF };
	for (u32 i = 0; i < 15; i++)
		m.put32(rects + i * 4, r[i]);
	const u32 b[] = { 1 | (eBlit::ColorKey << 16), 0, 0, 4, 4, 0, 10, 0xFFFF00FF,
					  NoSource | (eBlit::Copy << 16), 0, 0, 2, 1, 30, 10, 0,
					  7, 0, 0, 4, 4, 0, 20, 0 };		// (index 7: not in the table)
	for (u32 i = 0; i < 24; i++)
		m.put32(blits + i * 4, b[i]);
	n = c.list(Context::Lists, { { tCommands::Clear, 0xFF000000 }, { tCommands::FillRectList | (tFlags::Blend << 8), rects, 3 },
								  { tCommands::SetSurfaces, table, 2 }, { tCommands::SetSource, Context::ReadOnly, 16, 16, 0, 1 },
								  { tCommands::BlitList, blits, 3 } });
	m.command(tCommands::Call, { Context::Lists, n });
	CHECK_EQ(c.count(Context::Frame, 64, 48, 0xFFFF0000), 4);
	CHECK_EQ(c.count(Context::Frame, 64, 48, 0xFF00FF00) >= 3, true);
	CHECK_EQ(c.pixel(Context::Frame, 256, 63, 47), 0xFF808080);		// (blended: half white on black)
	CHECK_EQ(c.pixel(Context::Frame, 256, 1, 10), 0xFF00FF00);			// colour-keyed: the green ones
	CHECK_EQ(c.pixel(Context::Frame, 256, 0, 10), 0xFF000000);
	CHECK_EQ(c.pixel(Context::Frame, 256, 30, 10), 0xFFFF00FF);		// the current source, copied
	CHECK_EQ(c.pixel(Context::Frame, 256, 31, 10), 0xFF00FF00);
	CHECK_EQ(c.pixel(Context::Frame, 256, 1, 20), 0xFF000000);			// (the bad index: skipped)
	CHECK_EQ(c.status(), (tErrors::BadIndex << 24) | 14);
	c.clear_status();
	m.command(tCommands::FillRectList, { Machine::Base + 0x130000, 2 });		// (entries not allowed)
	CHECK_EQ(c.status(), (tErrors::NoAccess << 24) | 0);
	c.clear_status();

	// The debugger's state has the context and the table.
	GPU::tState st;
	m.gpu.saveState(st);
	CHECK_EQ(st.context.map, Context::Map);
	CHECK_EQ(st.context.frame.addr, Context::Frame);
	CHECK_EQ(st.table[0], table);
	m.command(tCommands::SetContext, { 0, 0, 0, 0, 0, 0, 0 });
	m.gpu.loadState(st);
	m.head = m.gpu.readRegister(tRegisters::RingHead);		// (the ring as it was, too)
	m.command(tCommands::FillRect, { 5, 5, 1, 1, 0xFF0000FF });
	CHECK_EQ(c.pixel(Context::Frame, 256, 5, 5), 0xFF0000FF);			// (on the context's frame again)

	// The same pixels from the GPU's thread.
	Machine t;
	t.size = 1024;
	t.gpu.writeRegister(tRegisters::RingSize, t.size);
	Context tc(t);
	t.ram = m.ram;		// (the lists, tables and map as they are)
	std::fill(t.ram.begin() + (Context::Frame - Machine::Base), t.ram.begin() + (Context::Frame - Machine::Base) + 64 * 48 * 4, 0);
	std::fill(m.ram.begin() + (Context::Frame - Machine::Base), m.ram.begin() + (Context::Frame - Machine::Base) + 64 * 48 * 4, 0);
	t.gpu.startThread();
	tc.set();
	m.command(tCommands::SetContext, { Context::Map, Context::Status, Context::Frame, 64, 48, 0, eFormat::ARGB32 });
	for (int i = 0; i < 20; i++)
	{
		t.command(tCommands::Call, { Context::Lists, n }, 0, false);
		m.command(tCommands::Call, { Context::Lists, n });
	}
	t.doorbell();
	CHECK(t.wait_idle());
	t.gpu.stopThread();
	CHECK(std::memcmp(&m.ram[Context::Frame - Machine::Base], &t.ram[Context::Frame - Machine::Base], 64 * 48 * 4) == 0);
}

// ---- Textures, scaled copies, interpolated triangles, depth (version 3) ----
static void put_argb(Image& img, i32 x, i32 y, u32 v)
{
	u8* p = img.surface.row(y) + static_cast<size_t>(x) * 4;
	p[0] = static_cast<u8>(v >> 24); p[1] = static_cast<u8>(v >> 16); p[2] = static_cast<u8>(v >> 8); p[3] = static_cast<u8>(v);
}

static void test_textures(void)
{
	g_test = "textures";
	// A 2 x 2 texture: red, green / blue, white.
	Image tex(2, 2, eFormat::ARGB32);
	put_argb(tex, 0, 0, 0xFFFF0000); put_argb(tex, 1, 0, 0xFF00FF00);
	put_argb(tex, 0, 1, 0xFF0000FF); put_argb(tex, 1, 1, 0xFFFFFFFF);
	tSampler nearest, bilinear = tSampler::from(eSampler::Bilinear);
	tSampler repeat = tSampler::from((eSampler::Repeat << eSampler::WrapUShift) | (eSampler::Repeat << eSampler::WrapVShift));
	tSampler mirror = tSampler::from((eSampler::Mirror << eSampler::WrapUShift) | (eSampler::Mirror << eSampler::WrapVShift));
	CHECK_EQ(sample(tex.surface, nullptr, 0.5, 0.5, nearest), 0xFFFF0000);
	CHECK_EQ(sample(tex.surface, nullptr, 1.9, 1.1, nearest), 0xFFFFFFFF);
	CHECK_EQ(sample(tex.surface, nullptr, -5, 0.5, nearest), 0xFFFF0000);		// clamped
	CHECK_EQ(sample(tex.surface, nullptr, 2.5, 0.5, repeat), 0xFFFF0000);		// texel 2 is texel 0
	CHECK_EQ(sample(tex.surface, nullptr, 2.5, 0.5, mirror), 0xFF00FF00);		// texel 2 is texel 1
	CHECK_EQ(sample(tex.surface, nullptr, 3.5, 0.5, mirror), 0xFFFF0000);
	CHECK_EQ(sample(tex.surface, nullptr, 1.0, 0.5, bilinear), 0xFF808000);		// half red, half green
	CHECK_EQ(sample(tex.surface, nullptr, 0.5, 0.5, bilinear), 0xFFFF0000);		// on a center: that texel
	CHECK_EQ(sample(tex.surface, nullptr, 1.0, 1.0, bilinear), 0xFF808080);		// the 4 mixed (127.5 each)
	// A transparent texel next to an opaque one: no dark edge, only less alpha.
	Image soft(2, 1, eFormat::ARGB32);
	put_argb(soft, 0, 0, 0xFFFF0000); put_argb(soft, 1, 0, 0x00000000);
	CHECK_EQ(sample(soft.surface, nullptr, 1.0, 0.5, bilinear), 0x80FF0000);
	CHECK_EQ(modulate(0xFF808080, 0x80FF0000), 0x80800000);

	// StretchBlit: 2 x 2 to 4 x 4 (nearest: blocks), flipped, tiled, filtered, onto Indexed8.
	Image dst(8, 8, eFormat::ARGB32);
	tContext ctx = dst.context();
	CHECK(stretchBlit(ctx, tex.surface, 0, 0, 2, 2, 0, 0, 4, 4, eBlit::Copy, 0, nearest));
	CHECK_EQ(dst.at(0, 0), 0xFFFF0000); CHECK_EQ(dst.at(1, 1), 0xFFFF0000); CHECK_EQ(dst.at(2, 0), 0xFF00FF00);
	CHECK_EQ(dst.at(3, 3), 0xFFFFFFFF); CHECK_EQ(dst.at(0, 3), 0xFF0000FF); CHECK_EQ(dst.at(4, 0), 0);
	CHECK(stretchBlit(ctx, tex.surface, 2, 0, -2, 2, 4, 0, 2, 2, eBlit::Copy, 0, nearest));		// mirrored left-right
	CHECK_EQ(dst.at(4, 0), 0xFF00FF00); CHECK_EQ(dst.at(5, 0), 0xFFFF0000);
	CHECK(stretchBlit(ctx, tex.surface, 0, 0, 8, 2, 0, 4, 8, 2, eBlit::Copy, 0, repeat));		// tiled 4 times
	for (i32 x = 0; x < 8; x++)
		CHECK_EQ(dst.at(x, 4), x % 2 == 0 ? 0xFFFF0000 : 0xFF00FF00);
	CHECK(stretchBlit(ctx, tex.surface, 0, 0, 2, 1, 0, 7, 8, 1, eBlit::Copy, 0, bilinear));
	CHECK_EQ(dst.at(0, 7), 0xFFFF0000);
	CHECK_EQ(dst.at(7, 7), 0xFF00FF00);
	CHECK((dst.at(3, 7) >> 16 & 0xFF) > 0x80 && (dst.at(4, 7) >> 8 & 0xFF) > 0x80);
	CHECK(stretchBlit(ctx, tex.surface, 0, 0, 2, 2, 6, 6, 4, 4, eBlit::ColorKey, 0xFFFF0000, nearest));	// keyed, clipped
	CHECK_EQ(dst.at(6, 6), 0);					// (texel 0, 0: red, the key)
	Image idx(4, 4, eFormat::Indexed8);
	tContext ictx = idx.context();
	CHECK(!stretchBlit(ictx, tex.surface, 0, 0, 2, 2, 0, 0, 4, 4, eBlit::Copy, 0, nearest));		// ARGB32 onto Indexed8
	Image itex(2, 1, eFormat::Indexed8);
	itex.surface.row(0)[0] = 5; itex.surface.row(0)[1] = 9;
	CHECK(stretchBlit(ictx, itex.surface, 0, 0, 2, 1, 0, 0, 4, 4, eBlit::ColorKey, 9, nearest));
	CHECK_EQ(idx.count(5), 8); CHECK_EQ(idx.count(0), 8);
	CHECK(!stretchBlit(ictx, itex.surface, 0, 0, 2, 1, 0, 0, 4, 4, eBlit::Copy, 0, bilinear));

	// Triangles: a flat one covers the same pixels as fillTriangleF; colors in between; a texture.
	Image a(32, 32, eFormat::ARGB32), b(32, 32, eFormat::ARGB32);
	tVertex v[3];
	v[0] = { 1.2, 2.7, 0, 0, 0, 0xFF102030 }; v[1] = { 29.5, 5.1, 0, 0, 0, 0xFF102030 }; v[2] = { 9.3, 30.8, 0, 0, 0, 0xFF102030 };
	tContext actx = a.context(), bctx = b.context();
	CHECK(drawTriangle(actx, v, nullptr, nearest));
	fillTriangleF(bctx, 1.2f, 2.7f, 29.5f, 5.1f, 9.3f, 30.8f, 0xFF102030);
	CHECK(a.bytes == b.bytes);
	CHECK(a.count(0xFF102030) > 300);
	v[0].color = 0xFFFF0000; v[1].color = 0xFF00FF00; v[2].color = 0xFF0000FF;
	v[0].x = 0; v[0].y = 0; v[1].x = 32; v[1].y = 0; v[2].x = 0; v[2].y = 32;
	CHECK(drawTriangle(actx, v, nullptr, nearest));
	CHECK((a.at(0, 0) >> 16 & 0xFF) > 0xF0);		// near red's corner
	CHECK((a.at(30, 0) >> 8 & 0xFF) > 0xE0);
	CHECK((a.at(0, 30) & 0xFF) > 0xE0);
	CHECK_EQ(a.at(31, 31), 0);					// (outside both)
	// Two textured triangles over 8 x 8, u, v the pixel's: the same pixels as a 4x stretch of the texture.
	Image t1(8, 8, eFormat::ARGB32), t2(8, 8, eFormat::ARGB32);
	tContext c1 = t1.context(), c2 = t2.context();
	tVertex q[4] = { { 0, 0, 0, 0, 0, 0xFFFFFFFF }, { 8, 0, 0, 2, 0, 0xFFFFFFFF }, { 8, 8, 0, 2, 2, 0xFFFFFFFF }, { 0, 8, 0, 0, 2, 0xFFFFFFFF } };
	const tVertex first[3] = { q[0], q[1], q[2] }, second[3] = { q[0], q[2], q[3] };
	CHECK(drawTriangle(c1, first, &tex.surface, nearest));
	CHECK(drawTriangle(c1, second, &tex.surface, nearest));
	CHECK(stretchBlit(c2, tex.surface, 0, 0, 2, 2, 0, 0, 8, 8, eBlit::Copy, 0, nearest));
	CHECK(t1.bytes == t2.bytes);
	CHECK(!drawTriangle(ictx, first, &tex.surface, nearest));		// Indexed8 targets: flat only
	// The same pixels from bands of rows (what threads would do).
	Image band(32, 32, eFormat::ARGB32);
	tContext bc = band.context();
	for (i32 y = 0; y < 32; y += 5)
	{
		bc.setClip(0, y, 32, 5);
		CHECK(drawTriangle(bc, v, &tex.surface, bilinear));
	}
	Image whole(32, 32, eFormat::ARGB32);
	tContext wc = whole.context();
	CHECK(drawTriangle(wc, v, &tex.surface, bilinear));
	CHECK(band.bytes == whole.bytes);

	// Depth: a far triangle doesn't draw over a near one; clearDepth; no depth surface: no test.
	Image color(16, 16, eFormat::ARGB32), depth(16, 16, eFormat::Depth16);
	tContext dc = color.context();
	dc.depth = depth.surface;
	dc.depthTest = dc.depthWrite = true;
	clearDepth(dc, 0xFFFF);
	CHECK_EQ(depth.surface.row(15)[30], 0xFF);
	tVertex near[3] = { { 0, 0, 100, 0, 0, 0xFFFF0000 }, { 16, 0, 100, 0, 0, 0xFFFF0000 }, { 0, 16, 100, 0, 0, 0xFFFF0000 } };
	tVertex far[3] = { { 0, 0, 200, 0, 0, 0xFF00FF00 }, { 16, 0, 200, 0, 0, 0xFF00FF00 }, { 0, 16, 200, 0, 0, 0xFF00FF00 } };
	Image ref(16, 16, eFormat::ARGB32);
	tContext rc = ref.context();
	fillTriangleF(rc, 0, 0, 16, 0, 0, 16, 1);
	const int covered = ref.count(1);
	CHECK(covered > 100);
	CHECK(drawTriangle(dc, near, nullptr, nearest));
	CHECK(drawTriangle(dc, far, nullptr, nearest));
	CHECK_EQ(color.count(0xFF00FF00), 0);
	CHECK_EQ(color.count(0xFFFF0000), covered);
	for (auto& c : far) c.z = 100;		// equal: drawn (z <= depth)
	CHECK(drawTriangle(dc, far, nullptr, nearest));
	CHECK_EQ(color.count(0xFF00FF00), covered);
	dc.depthTest = false;
	for (auto& c : near) c.z = 60000;
	CHECK(drawTriangle(dc, near, nullptr, nearest));
	CHECK_EQ(color.count(0xFFFF0000), covered);
	CHECK_EQ((static_cast<u32>(depth.surface.row(0)[0]) << 8) | depth.surface.row(0)[1], 60000);
}

static void test_textures_ring(void)
{
	g_test = "textures (commands)";
	Machine m;
	m.size = 1024;
	m.gpu.writeRegister(tRegisters::RingSize, m.size);
	const u32 target = Machine::Base + 0x100000, texture = Machine::Base + 0x110000, depth = Machine::Base + 0x120000, list = Machine::Base + 0x130000;
	m.put32(texture, 0xFFFF0000); m.put32(texture + 4, 0xFF00FF00); m.put32(texture + 8, 0xFF0000FF); m.put32(texture + 12, 0xFFFFFFFF);
	m.command(tCommands::SetTarget, { target, 16, 16, 0, eFormat::ARGB32 });
	m.command(tCommands::SetSource, { texture, 2, 2, 0, eFormat::ARGB32 });
	m.command(tCommands::StretchBlit, { 0, 0, 2, 2, 0, 0, 16, 16, eBlit::Copy, 0 });
	CHECK_EQ(m.get32(target), 0xFFFF0000);
	CHECK_EQ(m.get32(target + 15 * 64 + 15 * 4), 0xFFFFFFFF);
	CHECK_EQ(m.gpu.readRegister(tRegisters::Status) & tStatus::Error, 0);
	// A triangle without a depth surface but asking for the test: BadSurface. Then with one.
	auto corner = [](i32 x, i32 y, u32 z, i32 u, i32 v, u32 color) { return std::vector<u32> { static_cast<u32>(x << 16), static_cast<u32>(y << 16), z, static_cast<u32>(u << 16), static_cast<u32>(v << 16), color }; };
	auto triangle = [&](u32 mode, std::vector<u32> a, std::vector<u32> b, std::vector<u32> c) {
		std::vector<u32> args { mode };
		args.insert(args.end(), a.begin(), a.end()); args.insert(args.end(), b.begin(), b.end()); args.insert(args.end(), c.begin(), c.end());
		return args;
	};
	m.command(tCommands::Triangle, triangle(0, corner(0, 0, 10, 0, 0, 0xFF123456), corner(16, 0, 10, 0, 0, 0xFF123456), corner(0, 16, 10, 0, 0, 0xFF123456)), tFlags::DepthTest);
	CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::BadSurface);
	m.gpu.writeRegister(tRegisters::Status, 0);
	m.command(tCommands::SetDepth, { depth, 16, 16, 0, eFormat::Depth16 });
	m.command(tCommands::ClearDepth, { 0xFFFF });
	m.command(tCommands::Triangle, triangle(0, corner(0, 0, 10, 0, 0, 0xFF123456), corner(16, 0, 10, 0, 0, 0xFF123456), corner(0, 16, 10, 0, 0, 0xFF123456)), tFlags::DepthTest | tFlags::DepthWrite);
	CHECK_EQ(m.gpu.readRegister(tRegisters::Status) & tStatus::Error, 0);
	CHECK_EQ(m.get32(target), 0xFF123456);
	CHECK_EQ(m.get32(target + 15 * 64 + 15 * 4), 0xFFFFFFFF);
	// Behind it: not drawn. A textured one in front, from a list.
	const std::vector<u32> t = triangle(tTriangleMode::Textured, corner(0, 0, 5, 0, 0, 0xFFFFFFFF), corner(16, 0, 5, 2, 0, 0xFFFFFFFF), corner(0, 16, 5, 0, 2, 0xFFFFFFFF));
	m.command(tCommands::Triangle, triangle(0, corner(0, 0, 20, 0, 0, 0xFF000000), corner(16, 0, 20, 0, 0, 0xFF000000), corner(0, 16, 20, 0, 0, 0xFF000000)), tFlags::DepthTest);
	CHECK_EQ(m.get32(target), 0xFF123456);
	for (size_t i = 1; i < t.size(); i++)
		m.put32(list + static_cast<u32>(i - 1) * 4, t[i]);
	m.command(tCommands::TriangleList, { list, 1, tTriangleMode::Textured }, tFlags::DepthTest | tFlags::DepthWrite);
	CHECK_EQ(m.get32(target), 0xFFFF0000);
	CHECK_EQ(m.get32(target + 12 * 4), 0xFF00FF00);	// (u 1.56: texel 1)
	CHECK_EQ(m.gpu.readRegister(tRegisters::Status) & tStatus::Error, 0);
	// A depth surface of the wrong format: BadSurface.
	m.command(tCommands::SetDepth, { depth, 16, 16, 0, eFormat::ARGB32 });
	m.command(tCommands::ClearDepth, { 0 });
	CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::BadSurface);
}

// ---- Shaders: the assembler, the interpreter, Dispatch and DrawTriangles ----
static float fl(u32 v) { return std::bit_cast<float>(v); }
static u32 bits(float v) { return std::bit_cast<u32>(v); }

// The binary's words as the guest has them (big-endian), in a byte vector.
static std::vector<u8> to_bytes(const std::vector<u32>& words)
{
	std::vector<u8> out(words.size() * 4);
	for (size_t i = 0; i < words.size(); i++)
	{
		out[i * 4] = static_cast<u8>(words[i] >> 24); out[i * 4 + 1] = static_cast<u8>(words[i] >> 16);
		out[i * 4 + 2] = static_cast<u8>(words[i] >> 8); out[i * 4 + 3] = static_cast<u8>(words[i]);
	}
	return out;
}

// Runs a compute program on one wave of n lanes; lane l's results: buffer 0 at l * 16 .. (4 words).
static std::vector<u32> run_wave(const char* source, u32 n, bool* budgetOk = nullptr)
{
	auto r = shader::assemble(source);
	if (!r.ok)
	{
		std::printf("  (assembly: %s)\n", r.error.c_str());
		return {};
	}
	auto bytes = to_bytes(r.words);
	shader::tProgram program;
	std::string error;
	if (!shader::decode(bytes.data(), static_cast<u32>(r.words.size()), program, error))
	{
		std::printf("  (decode: %s)\n", error.c_str());
		return {};
	}
	std::vector<u8> buffer(n * 16, 0);
	shader::tBindings b;
	b.buffers.push_back({ buffer.data(), static_cast<u32>(buffer.size()), true });
	const u32 constants[2] = { 7, bits(0.25f) };
	b.constants = constants;
	b.constantCount = 2;
	static shader::tWave wave;
	wave.lanes = n;
	for (u32 l = 0; l < n; l++)
		wave.sys[shader::eSys::GlobalX][l] = l;
	std::vector<u32> regs;
	const bool ok = shader::run(program, b, wave, regs);
	if (budgetOk)
		*budgetOk = ok;
	std::vector<u32> out(n * 4);
	for (u32 i = 0; i < n * 4; i++)
		out[i] = (static_cast<u32>(buffer[i * 4]) << 24) | (static_cast<u32>(buffer[i * 4 + 1]) << 16) | (static_cast<u32>(buffer[i * 4 + 2]) << 8) | buffer[i * 4 + 3];
	return out;
}

static void test_shader_isa(void)
{
	g_test = "shader ISA";
	// The assembler: what it reads back from its own text is the same binary.
	const char* text = R"(
		.compute 8 4 1          ; a comment
		sys r0, global.x
		movi r1, 1.5
		movi r2, -3
		fmad r3, r1, r1, r1     // 1.5 * 1.5 + 1.5
		ldc r4, 1
		ldc r5, 0, r0
		ld r6, b0, r0, 8
		st r6, b1, r0
		atomadd r7, b0, r0, r2
		tex r8, s2, r0, bilinear repeat
		texsize r12, s2
		imgst r6, s3, r0
		if r0
			break
		endif
	)";
	// (in a loop: its break is the decoder's to check)
	const std::string wrapped = std::string(".compute 8 4 1\nloop\n") + std::string(text).substr(std::string(text).find("sys")) + "endloop\n";
	auto a = shader::assemble(wrapped);
	CHECK(a.ok);
	CHECK_EQ(a.words.size(), shader::HeaderWords + 17 * 2);
	CHECK_EQ(a.words[1] & 0xFF, shader::eKind::Compute);
	CHECK_EQ((a.words[1] >> 8) & 0x1FF, 14);		// r0 .. r13 (texsize: 2 from r12)
	CHECK_EQ(a.words[3], 8u | (4u << 16));
	auto again = shader::assemble(shader::disassemble(a.words));
	CHECK(again.ok);
	CHECK(again.words == a.words);
	std::string error;
	shader::tProgram program;
	auto bytes = to_bytes(a.words);
	CHECK(shader::decode(bytes.data(), static_cast<u32>(a.words.size()), program, error));
	CHECK_EQ(program.group[0], 8); CHECK_EQ(program.group[1], 4);
	CHECK(program.bufferReads.size() == 1 && program.bufferWrites.size() == 2 && program.textures.size() == 1 && program.imageWrites.size() == 1);
	// The assembler's errors.
	CHECK(shader::assemble("movi r1, 1").error.find("no .compute") != std::string::npos);
	CHECK(shader::assemble(".compute\nfrob r1").error == "line 2: unknown instruction 'frob'");
	CHECK(shader::assemble(".compute\nfadd r1, r2").error.find("bad operands") != std::string::npos);
	CHECK(shader::assemble(".compute\nsys r1, nothing").error.find("unknown system value") != std::string::npos);
	CHECK(shader::assemble(".compute\nmovi r300, 1").error.find("bad operands") != std::string::npos);
	// The decoder's.
	auto decode_error = [&](const char* src) {
		auto r = shader::assemble(src);
		if (!r.ok) return std::string("asm: ") + r.error;
		auto b = to_bytes(r.words);
		shader::tProgram p;
		std::string e;
		return shader::decode(b.data(), static_cast<u32>(r.words.size()), p, e) ? std::string("ok") : e;
	};
	CHECK_EQ(decode_error(".compute\nif r0\nmov r1, r0").find("isn't closed") != std::string::npos, true);
	CHECK_EQ(decode_error(".compute\nelse").find("else without") != std::string::npos, true);
	CHECK_EQ(decode_error(".compute\nbreak").find("outside a loop") != std::string::npos, true);
	CHECK_EQ(decode_error(".compute\ndiscard").find("discard") != std::string::npos, true);
	CHECK_EQ(decode_error(".compute\nout 0, r1").find("out:") != std::string::npos, true);
	CHECK_EQ(decode_error(".fragment 1\nin r0, 1").find("in:") != std::string::npos, true);
	CHECK(decode_error(".compute 64 32 1") == "a group of more than 1024 lanes");
	CHECK(decode_error(".registers 2\n.compute\nmov r0, r1") == "ok");
	CHECK_EQ(decode_error(".compute\n.registers 2\nunpack r0, r1").find("asm:") != std::string::npos, true);
	std::vector<u8> junk(64, 0);
	CHECK(!shader::decode(junk.data(), 16, program, error) && error.find("magic") != std::string::npos);

	// The interpreter: values, then control flow, on one wave.
	CHECK(shader::assemble(".compute\nior r1, r2, r3").error.find("unknown instruction 'ior'") != std::string::npos);
	std::vector<u32> v = run_wave(R"(
		.compute 64
		sys r0, global.x
		movi r1, 16
		imul r2, r0, r1
		movi r3, 3
		iadd r4, r0, r3
		st r4, b0, r2, 0
		itof r5, r0
		movi r6, 0.5
		fmul r7, r5, r6
		st r7, b0, r2, 4
		ldc r8, 0
		ldc r9, 1
		ftoi r10, r9
		idiv r12, r8, r10
		iadd r12, r12, r8
		st r12, b0, r2, 8
		ldc r13, 5
		st r13, b0, r2, 12
	)", 40);
	CHECK_EQ(v.size(), 160);
	if (v.size() == 160)
	{
		CHECK_EQ(v[0], 3); CHECK_EQ(v[39 * 4], 42);
		CHECK(fl(v[11 * 4 + 1]) == 5.5f);
		CHECK_EQ(v[5 * 4 + 2], 7);		// 7 / 0 = 0, + 7
		CHECK_EQ(v[5 * 4 + 3], 0);		// past the constants: 0
	}
	// if / else, a loop with break and continue, ret, per lane.
	v = run_wave(R"(
		.compute 64
		sys r0, global.x
		movi r1, 16
		imul r2, r0, r1
		movi r3, 2
		urem r4, r0, r3          ; odd?
		movi r5, 100
		movi r6, 200
		if r4
			st r5, b0, r2
		else
			st r6, b0, r2
		endif
		movi r7, 0               ; i
		movi r8, 0               ; sum
		movi r9, 1
		loop
			iadd r7, r7, r9
			ilt r10, r0, r7      ; lane < i: break
			break r10
			urem r11, r7, r3
			ieq r12, r11, r3     ; never
			ine r13, r11, r9     ; i even: continue
			cont r13
			iadd r8, r8, r7      ; odd i up to lane: summed
		endloop
		st r8, b0, r2, 4
		movi r14, 5
		ilt r15, r0, r14
		ret r15                  ; lanes 0 .. 4 end here
		st r9, b0, r2, 8
	)", 64);
	if (v.size() == 256)
	{
		CHECK_EQ(v[0], 200); CHECK_EQ(v[4], 100); CHECK_EQ(v[63 * 4], 100);
		// lane 9: the loop runs i = 1 .. 10 (breaks at 10): odd i <= 9: 1 + 3 + 5 + 7 + 9
		CHECK_EQ(v[9 * 4 + 1], 25);
		CHECK_EQ(v[0 * 4 + 1], 0);
		CHECK_EQ(v[2 * 4 + 1], 1);
		CHECK_EQ(v[4 * 4 + 2], 0); CHECK_EQ(v[5 * 4 + 2], 1); CHECK_EQ(v[63 * 4 + 2], 1);
	}
	// A loop that never ends: the budget stops it.
	bool budgetOk = true;
	run_wave(".compute 64\nloop\nendloop\n", 4, &budgetOk);
	CHECK(!budgetOk);
	// Floats: pack and unpack, the functions.
	v = run_wave(R"(
		.compute 64
		sys r0, global.x
		movi r1, 16
		imul r2, r0, r1
		movi r3, 1.0
		movi r4, 0.5
		movi r5, 0.0
		movi r6, 1.0
		pack r7, r3              ; r, g, b, a = 1, 0.5, 0, 1
		st r7, b0, r2
		unpack r8, r7
		st r9, b0, r2, 4         ; g: 0.5 (128 / 255)
		movi r12, 2.0
		fsqrt r13, r12
		st r13, b0, r2, 8
		movi r14, -2.5
		ftoi r15, r14
		st r15, b0, r2, 12
	)", 1);
	if (v.size() == 4)
	{
		CHECK_EQ(v[0], 0xFFFF8000);
		CHECK(std::fabs(fl(v[1]) - 128.0f / 255.0f) < 1e-6f);
		CHECK(std::fabs(fl(v[2]) - 1.41421356f) < 1e-6f);
		CHECK_EQ(static_cast<i32>(v[3]), -2);
	}
}

static void test_shader_commands(void)
{
	g_test = "shader commands";
	for (int threaded = 0; threaded < 2; threaded++)
	{
		Machine m;
		m.size = 4096;
		m.gpu.writeRegister(tRegisters::RingSize, m.size);
		tConfig config;
		config.shaderThreads = threaded ? 4 : 1;
		m.gpu.configure(config);
		const u32 code = Machine::Base + 0x200000, table = Machine::Base + 0x201000, buffers = Machine::Base + 0x202000;
		const u32 image = Machine::Base + 0x100000, counter = Machine::Base + 0x203000, consts = Machine::Base + 0x212000;
		auto load = [&](u32 at, const char* src) {
			auto r = shader::assemble(src);
			CHECK(r.ok);
			if (!r.ok) std::printf("  (%s)\n", r.error.c_str());
			for (size_t i = 0; i < r.words.size(); i++)
				m.put32(at + static_cast<u32>(i) * 4, r.words[i]);
			return static_cast<u32>(r.words.size());
		};
		// A compute shader: each pixel of a 64 x 48 image from its x, y and a constant; a counter of lanes.
		const u32 words = load(code, R"(
			.compute 8 8 1
			sys r0, global.x
			sys r1, global.y
			ldc r2, 0                ; the color's blue
			movi r3, 16
			shl r4, r0, r3           ; x << 16
			movi r3, 8
			shl r5, r1, r3           ; y << 8
			or r6, r4, r5
			or r6, r6, r2
			movi r7, 0xFF000000
			or r6, r6, r7
			imgst r6, s0, r0
			movi r8, 0
			movi r9, 1
			atomadd r10, b0, r8, r9
		)");
		m.put32(table, image); m.put32(table + 4, 64); m.put32(table + 8, 48); m.put32(table + 12, 0); m.put32(table + 16, eFormat::ARGB32);
		m.put32(buffers, counter); m.put32(buffers + 4, 4); m.put32(buffers + 8, 1);
		m.put32(consts, 0x5A);
		m.command(tCommands::SetShader, { code, words });
		m.command(tCommands::SetSurfaces, { table, 1 });
		m.command(tCommands::SetBuffers, { buffers, 1 });
		m.command(tCommands::SetConstants, { consts, 1 });
		m.command(tCommands::Dispatch, { 8, 6, 1 });
		CHECK_EQ(m.gpu.readRegister(tRegisters::Status) & tStatus::Error, 0);
		CHECK_EQ(m.get32(counter), 64 * 48);
		bool all = true;
		for (u32 y = 0; y < 48; y++)
			for (u32 x = 0; x < 64; x++)
				all = all && m.get32(image + (y * 64 + x) * 4) == (0xFF000000 | (x << 16) | (y << 8) | 0x5A);
		CHECK(all);
		// A Dispatch without a shader of its kind; a bad binary; a never-ending one; too large.
		m.command(tCommands::SetShader, { 0, 0 });
		m.command(tCommands::Dispatch, { 1, 1, 1 });
		CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::BadShader);
		m.put32(code + 4096, 0x12345678);
		m.command(tCommands::SetShader, { code + 4096, 8 });
		CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::BadShader);
		m.gpu.writeRegister(tRegisters::Status, 0);
		const u32 forever = load(code + 8192, ".compute 64\nloop\nendloop\n");
		m.command(tCommands::SetShader, { code + 8192, forever });
		m.command(tCommands::Dispatch, { 2, 1, 1 });
		CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::ShaderBudget);
		m.command(tCommands::Dispatch, { 65535, 65535, 1 });
		CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::TooLarge);
		// A buffer slot past the table.
		const u32 reader = load(code + 12288, ".compute 1\nmovi r0, 0\nld r1, b3, r0\n");
		m.command(tCommands::SetShader, { code + 12288, reader });
		m.gpu.writeRegister(tRegisters::Status, 0);
		m.command(tCommands::Dispatch, { 1, 1, 1 });
		CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::BadBuffer);

		// DrawTriangles: a vertex shader pulls x, y, color from a buffer (and an instance's offset),
		// a fragment shader draws the color; indexed, 2 instances, with a discard.
		const u32 target = Machine::Base + 0x110000, verts = Machine::Base + 0x210000, idx = Machine::Base + 0x211000;
		for (u32 i = 0; i < 32 * 32; i++)
			m.put32(target + i * 4, 0);
		const u32 vw = load(code + 16384, R"(
			.vertex 4
			sys r0, vertex
			movi r1, 12
			imul r2, r0, r1          ; 3 words a vertex
			ld r3, b0, r2, 0         ; x
			ld r4, b0, r2, 4         ; y
			ld r5, b0, r2, 8         ; color
			sys r6, instance
			movi r7, 16.0
			itof r8, r6
			fmul r9, r8, r7          ; instance * 16 to the right
			fadd r3, r3, r9
			out 0, r3
			out 1, r4
			movi r10, 0.0
			out 2, r10
			unpack r11, r5
			out 3, r11
			out 4, r12
			out 5, r13
			out 6, r14
		)");
		const u32 fw = load(code + 20480, R"(
			.fragment 4
			sys r0, frag.y
			movi r1, 4.0
			flt r2, r0, r1           ; the rows above y 4: discarded
			discard r2
			in r3, 0
			in r4, 1
			in r5, 2
			in r6, 3
			out 0, r3
			out 1, r4
			out 2, r5
			out 3, r6
		)");
		// A 16 x 16 square from 4 corners (red) and 6 indices.
		const float corners[4][2] = { { 0, 0 }, { 16, 0 }, { 16, 16 }, { 0, 16 } };
		for (u32 i = 0; i < 4; i++)
		{
			m.put32(verts + i * 12, bits(corners[i][0]));
			m.put32(verts + i * 12 + 4, bits(corners[i][1]));
			m.put32(verts + i * 12 + 8, 0xFFFF0000);
		}
		const u32 order[6] = { 0, 1, 2, 0, 2, 3 };
		for (u32 i = 0; i < 6; i++)
			m.put32(idx + i * 4, order[i]);
		m.put32(buffers, verts); m.put32(buffers + 4, 48); m.put32(buffers + 8, 0);
		m.put32(buffers + 16, idx); m.put32(buffers + 20, 24); m.put32(buffers + 24, 0);
		m.command(tCommands::SetBuffers, { buffers, 2 });
		m.command(tCommands::SetTarget, { target, 32, 32, 0, eFormat::ARGB32 });
		m.command(tCommands::SetShader, { code + 16384, vw });
		m.command(tCommands::SetShader, { code + 20480, fw });
		m.gpu.writeRegister(tRegisters::Status, 0);
		m.command(tCommands::DrawTriangles, { 6, 2, 1, 0 });
		CHECK_EQ(m.gpu.readRegister(tRegisters::Status) & tStatus::Error, 0);
		int red = 0, other = 0;
		for (u32 y = 0; y < 32; y++)
			for (u32 x = 0; x < 32; x++)
			{
				const u32 p = m.get32(target + (y * 32 + x) * 4);
				red += p == 0xFFFF0000;
				other += p != 0 && p != 0xFFFF0000;
			}
		CHECK_EQ(red, 32 * 12);		// both instances: 32 wide, rows 4 .. 15
		CHECK_EQ(other, 0);
		CHECK_EQ(m.get32(target + (3 * 32 + 5) * 4), 0);			// discarded
		CHECK_EQ(m.get32(target + (4 * 32 + 31) * 4), 0xFFFF0000);	// the second instance
		// Without a fragment shader: BadShader.
		m.command(tCommands::SetShader, { 0, 0 });
		m.command(tCommands::DrawTriangles, { 6, 1, 1, 0 });
		CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::BadShader);
		// The debugger's state keeps the bound shaders.
		m.command(tCommands::SetShader, { code + 16384, vw });
		GPU::tState st;
		m.gpu.saveState(st);
		CHECK_EQ(st.shaders[shader::eKind::Vertex][0], code + 16384);
		CHECK_EQ(st.buffers[1], 2);
	}
}

static void test_config(void)
{
	g_test = "config";
	// What a program finds out first: the GPU, its version, the sizes.
	Machine m;
	CHECK_EQ(m.gpu.readRegister(tRegisters::Id), IdValue);
	CHECK_EQ(m.gpu.readRegister8(tRegisters::Id), 'G');
	CHECK_EQ(m.gpu.readRegister(tRegisters::Version), VersionValue);
	CHECK_EQ(m.gpu.readRegister(tRegisters::MaxSize), (1920u << 16) | 1080u);
	CHECK_EQ(m.gpu.readRegister(tRegisters::PreferredSize), (640u << 16) | 480u);
	m.gpu.writeRegister(tRegisters::Id, 5);					// (read-only)
	m.gpu.writeRegister8(tRegisters::PreferredSize + 3, 1);
	CHECK_EQ(m.gpu.readRegister(tRegisters::Id), IdValue);
	CHECK_EQ(m.gpu.readRegister(tRegisters::PreferredSize), (640u << 16) | 480u);
	// The machine's size: what 0 means (clamped like the registers' sizes).
	m.gpu.configure({ true, 800, 600 });
	CHECK_EQ(m.gpu.readRegister(tRegisters::PreferredSize), (800u << 16) | 600u);
	GPU::tSurfaceDesc d;
	m.gpu.screen(d);
	CHECK_EQ(d.width, 800);
	CHECK_EQ(d.height, 600);
	m.gpu.configure({ true, 4000, 2 });
	CHECK_EQ(m.gpu.readRegister(tRegisters::PreferredSize), (MaxWidth << 16) | MinHeight);
	m.gpu.writeRegister(tRegisters::PixelWidth, 320);
	m.gpu.screen(d);
	CHECK_EQ(d.width, 320);
	CHECK_EQ(d.height, MinHeight);
	// A reset keeps the machine's settings.
	m.gpu.reset();
	CHECK_EQ(m.gpu.readRegister(tRegisters::PreferredSize), (MaxWidth << 16) | MinHeight);

	// The default palette: the text modes' 16 colors (Red is 3), the cube, the grays.
	CHECK_EQ(defaultPalette()[3], 0xFFBE2633);
	CHECK_EQ(defaultPalette()[15], 0xFFB2DCEF);
	CHECK_EQ(defaultPalette()[16 + 36 * 5 + 6 * 1 + 2], 0xFFFF5F87);
	CHECK_EQ(defaultPalette()[232], 0xFF080808);

	// No GPU: every register reads 0, writes do nothing, the ring doesn't run.
	Machine off;
	off.gpu.configure({ false, 640, 480 });
	CHECK(!off.gpu.enabled());
	CHECK_EQ(off.gpu.readRegister(tRegisters::Id), 0);
	CHECK_EQ(off.gpu.readRegister(tRegisters::MaxSize), 0);
	off.gpu.writeRegister(tRegisters::FrameAddr, Machine::Base + 0x20000);
	CHECK_EQ(off.gpu.readRegister(tRegisters::FrameAddr), 0);
	off.put32(off.ring, (2u << 16) | tCommands::Fence);
	off.put32(off.ring + 4, 77);
	off.gpu.writeRegister(tRegisters::RingHead, 8);
	off.gpu.configure({ true, 640, 480 });
	CHECK_EQ(off.gpu.readRegister(tRegisters::Fence), 0);
}

// blendOver, as it was before its opaque case: the exact formula, divided by the alpha.
static u32 reference_blend(u32 src, u32 dst)
{
	const u32 sa = src >> 24;
	if (sa == 255)
		return src;
	if (sa == 0)
		return dst;
	const u32 da = dst >> 24, dw = da * (255 - sa), oa = sa * 255 + dw;
	if (oa == 0)
		return 0;
	u32 out = ((oa + 127) / 255) << 24;
	for (u32 shift = 0; shift <= 16; shift += 8)
	{
		const u32 sc = (src >> shift) & 0xFF, dc = (dst >> shift) & 0xFF;
		out |= std::min<u32>((sc * sa * 255 + dc * dw + oa / 2) / oa, 255) << shift;
	}
	return out;
}

static void test_blend_exact(void)
{
	g_test = "blend exact";
	// Every alpha, every pair of channels (in each channel), onto an opaque pixel and others.
	int wrong = 0;
	for (u32 sa = 0; sa < 256; sa++)
		for (u32 sc = 0; sc < 256; sc++)
			for (u32 dc = 0; dc < 256; dc += (sa % 7 == 0 ? 1 : 5))
			{
				const u32 src = (sa << 24) | (sc << 16) | ((255 - sc) << 8) | (sc ^ 0x5A);
				const u32 dst = 0xFF000000 | (dc << 16) | (((dc * 7) & 0xFF) << 8) | (255 - dc);
				if (blendOver(src, dst) != reference_blend(src, dst))
					wrong++;
				const u32 half = (dst & 0x00FFFFFF) | (((dc * 3) & 0xFF) << 24);
				if (blendOver(src, half) != reference_blend(src, half))
					wrong++;
			}
	CHECK_EQ(wrong, 0);
	// A blended fill: the same as blendOver pixel by pixel, on opaque and on transparent pixels.
	Image img(64, 2, eFormat::ARGB32);
	for (i32 x = 0; x < 64; x++)
	{
		put_argb(img, x, 0, 0xFF000000 | (x * 0x040302));
		put_argb(img, x, 1, ((x * 4) << 24) | (x * 0x030201));
	}
	Image before = img;
	before.surface.base = before.bytes.data();
	tContext ctx = img.context();
	ctx.blend = true;
	fillRect(ctx, 0, 0, 64, 2, 0x9033CC77);
	for (i32 y = 0; y < 2; y++)
		for (i32 x = 0; x < 64; x++)
			CHECK_EQ(img.at(x, y), reference_blend(0x9033CC77, before.at(x, y)));
}

// The GPU split in bands across its threads: the same pixels as one thread.
static void draw_banded_scene(Machine& m, u32 frame, u32 window, u32 cells, u32 width, u32 height)
{
	m.gpu.writeRegister(tRegisters::PixelWidth, width);
	m.gpu.writeRegister(tRegisters::PixelHeight, height);
	m.gpu.writeRegister(tRegisters::PixelFormat, eFormat::ARGB32);
	m.gpu.writeRegister(tRegisters::FrameAddr, frame);
	// A window of its own: a gradient with alpha.
	for (u32 y = 0; y < 300; y++)
		for (u32 x = 0; x < 400; x++)
			m.put32(window + (y * 400 + x) * 4, ((x * 255 / 399) << 24) | (x << 14) | (y << 6) | (x ^ y));
	// A text grid of 90 x 28, its rows a ring.
	for (u32 i = 0; i < 90 * 28; i++)
		m.put32(cells + i * 4, ((i % 3 == 0 ? 'A' : i % 3 == 1 ? 'B' : ' ') << 24) | ((i % 256) << 16) | (((i / 90) * 9 % 256) << 8));
	m.command(tCommands::SetTarget, { 0, 0, 0, 0, 0 });
	m.command(tCommands::Clear, { 0xFF102030 });
	m.command(tCommands::FillRect, { 10, 10, width - 124, 700, 0x80FF8040 }, tFlags::Blend);
	m.command(tCommands::FillEllipse, { 100, 50, 800, 650, 0x6020FF20 }, tFlags::Blend);
	m.command(tCommands::SetSource, { window, 400, 300, 0, eFormat::ARGB32 });
	m.command(tCommands::Blit, { 0, 0, 400, 300, 300, 200, eBlit::Alpha, 0 });
	m.command(tCommands::Blit, { 0, 0, 400, 300, static_cast<u32>(-50), 500, eBlit::Copy, 0 });
	m.command(tCommands::StretchBlit, { 0, 0, 400, 300, 600, 0, 420, 700, eBlit::Alpha | (1u << 8), 0 });
	m.command(tCommands::SetFont, { 0, 0, 0 });
	m.command(tCommands::TextGrid, { cells, 90, 28, 0, 5, 3, 0, 7 });
	m.command(tCommands::TextGrid, { cells, 90, 28, 0, 40, 300, 0, 0 }, tFlags::NoBackground);
	// Within the screen, overlapping: one thread, as before.
	m.command(tCommands::SetSource, { 0, 0, 0, 0, 0 });
	m.command(tCommands::Blit, { 0, 0, 600, 600, 8, 8, eBlit::Copy, 0 });
}

static void test_bands(void)
{
	g_test = "bands";
	const u32 frame = Machine::Base + 0x100000, window = Machine::Base + 0x10000, cells = Machine::Base + 0x80000;
	// 4:3, and 16:9 with a width that isn't a multiple of 8 (bands end inside a row of 8 pixels).
	const u32 sizes[2][2] = { { 1024, 768 }, { 1366, 768 } };
	for (const auto& size : sizes)
	{
	const u32 width = size[0], height = size[1];
	std::vector<u8> pictures[2];
	for (int threaded = 0; threaded < 2; threaded++)
	{
		Machine m;
		m.ram.resize(8u << 20);			// (1366 x 768 ARGB32 from frame: 5 MiB)
		tConfig config;
		config.shaderThreads = threaded ? 6 : 1;
		m.gpu.configure(config);
		m.gpu.writeRegister(tRegisters::RingAddr, m.ring);
		m.gpu.writeRegister(tRegisters::RingSize, m.size);
		draw_banded_scene(m, frame, window, cells, width, height);
		CHECK(m.wait_idle());
		CHECK_EQ(m.gpu.readRegister(tRegisters::Status), 0);
		pictures[threaded].assign(m.ram.begin() + (frame - Machine::Base), m.ram.begin() + (frame - Machine::Base) + width * height * 4);
	}
	CHECK(pictures[0] == pictures[1]);
	u32 changes = 0;
	for (size_t i = 4 * 997; i < pictures[0].size(); i += 4 * 997)
		changes += std::memcmp(&pictures[0][i], &pictures[0][i - 4 * 997], 4) != 0;
	CHECK(changes > 100);		// (a scene, not one color)
	// The clear reached the last pixel (the bands cover the whole width): A R G B in memory.
	const u8 clear[4] = { 0xFF, 0x10, 0x20, 0x30 };
	CHECK(std::memcmp(&pictures[0][(static_cast<size_t>(width) * height - 1) * 4], clear, 4) == 0);
	}
}

static void test_text_grid(void)
{
	g_test = "text grid";
	std::vector<u8> sheet = make_font();
	tFont font { { sheet.data(), 48, 64, 48, eFormat::Indexed8 }, 3, 4 };
	// 3 x 2 cells: A B space / B A A, colors 1..; the pitch with room after each row.
	const u32 pitch = 16;
	std::vector<u8> cells(pitch * 2, 0);
	const u8 chars[6] = { 'A', 'B', ' ', 'B', 'A', 'A' };
	for (u32 i = 0; i < 6; i++)
	{
		u8* c = &cells[(i / 3) * pitch + (i % 3) * 4];
		c[0] = chars[i]; c[1] = static_cast<u8>(10 + i); c[2] = static_cast<u8>(20 + i);
	}
	u32 palette[256];
	for (u32 i = 0; i < 256; i++)
		palette[i] = 0xFF000000 | (i * 0x010101);
	// Indexed8: the numbers themselves.
	Image img(12, 10, eFormat::Indexed8);
	tContext ctx = img.context();
	drawTextGrid(ctx, font, 1, 1, cells.data(), 3, 2, pitch, 0, palette, false);
	CHECK_EQ(img.count(10), 12);			// A: all ink
	CHECK_EQ(img.count(20), 0);
	CHECK_EQ(img.count(11), 4);				// B: the middle column
	CHECK_EQ(img.count(21), 8);
	CHECK_EQ(img.count(22), 12);			// space: all background
	CHECK_EQ(img.count(13), 4);
	CHECK_EQ(img.count(14) + img.count(15), 24);
	CHECK_EQ(img.at(1, 1), 10);
	CHECK_EQ(img.at(4, 1), 21);
	CHECK_EQ(img.at(5, 1), 11);
	CHECK_EQ(img.at(0, 0), 0);
	CHECK_EQ(img.at(1, 5), 23);				// row 2's B: background, ink, background
	CHECK_EQ(img.at(2, 5), 13);
	// The ring: first row 1 puts B A A on top.
	Image ring(12, 10, eFormat::Indexed8);
	tContext rc = ring.context();
	drawTextGrid(rc, font, 0, 0, cells.data(), 3, 2, pitch, 1, palette, false);
	CHECK_EQ(ring.at(1, 0), 13);
	CHECK_EQ(ring.at(0, 4), 10);
	// ARGB32 through the palette; only the ink; a clip that cuts cells.
	Image argb(12, 10, eFormat::ARGB32);
	tContext ac = argb.context();
	ac.setClip(2, 2, 6, 3);
	drawTextGrid(ac, font, 1, 1, cells.data(), 3, 2, pitch, 0, palette, true);
	CHECK_EQ(argb.at(2, 2), palette[10]);
	CHECK_EQ(argb.at(1, 2), 0);				// (outside the clip)
	CHECK_EQ(argb.at(4, 2), 0);				// B's background: not drawn
	CHECK_EQ(argb.at(5, 2), palette[11]);
	CHECK_EQ(argb.at(2, 5), 0);
	CHECK_EQ(argb.at(5, 4), palette[11]);
	CHECK_EQ(argb.at(8, 4), 0);
	// Each of TextGrid's text cells with Text's characters: the same pixels.
	Image a(12, 10, eFormat::Indexed8), b(12, 10, eFormat::Indexed8);
	tContext a_ctx = a.context(), b_ctx = b.context();
	drawTextGrid(a_ctx, font, 2, 1, cells.data(), 3, 2, pitch, 0, palette, false);
	for (u32 i = 0; i < 6; i++)
		drawText(b_ctx, font, 2 + (i % 3) * 3, 1 + (i / 3) * 4, 10 + i, 20 + i, false, 1, &chars[i], 1);
	CHECK(a.bytes == b.bytes);

	// From the ring: the font and the palette, and what it refuses.
	Machine m;
	const u32 frame = Machine::Base + 0x10000, grid = Machine::Base + 0x20000, colors = Machine::Base + 0x21000;
	m.gpu.writeRegister(tRegisters::PixelWidth, 16);
	m.gpu.writeRegister(tRegisters::PixelHeight, 16);
	m.gpu.writeRegister(tRegisters::PixelFormat, eFormat::ARGB32);
	m.gpu.writeRegister(tRegisters::FrameAddr, frame);
	for (u32 i = 0; i < 256; i++)
		m.put32(colors + i * 4, 0xFF000000 | (i << 8));
	m.put32(grid, ('A' << 24) | (3 << 16) | (4 << 8));
	m.put32(grid + 4, ('B' << 24) | (5 << 16) | (6 << 8));
	m.command(tCommands::SetTarget, { 0, 0, 0, 0, 0 });
	m.command(tCommands::TextGrid, { grid, 2, 1, 0, 0, 0, colors, 0 });
	CHECK_EQ(m.gpu.readRegister(tRegisters::Status), 0);
	CHECK_EQ(m.get32(frame), 0xFF000300);
	CHECK_EQ(m.get32(frame + 3 * 4), 0xFF000600);
	CHECK_EQ(m.get32(frame + 4 * 4), 0xFF000500);
	m.command(tCommands::TextGrid, { grid, 1, 1, 0, 8, 8, 0, 0 });		// the screen's palette
	CHECK_EQ(m.get32(frame + (8 * 16 + 8) * 4), defaultPalette()[3]);
	m.command(tCommands::TextGrid, { grid, 2, 1, 4, 0, 0, 0, 0 });		// a pitch below a row
	CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::BadSurface);
	m.gpu.writeRegister(tRegisters::Status, 0);
	m.command(tCommands::TextGrid, { 0x100, 2, 1, 0, 0, 0, 0, 0 });		// cells not in RAM
	CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::NoAccess);
	m.gpu.writeRegister(tRegisters::Status, 0);
	m.command(tCommands::TextGrid, { grid, 2, 1, 0, 0, 0, 0x100, 0 });	// the palette not in RAM
	CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::NoAccess);
	m.gpu.writeRegister(tRegisters::Status, 0);
	m.command(tCommands::TextGrid, { grid, 2, 1, 0, 0, 0, 0 });			// a word short
	CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::TooShort);
}

// A font block for GlyphRun at addr: 'A' (2 x 2: 255 128 / 0 255, left 1, top 2, advance 4) and
// 'B' (1 x 1: 255, left 0, top 1, advance 3), on a 4 x 2 atlas.
static void put_glyph_font(Machine& m, u32 addr, u32 magic = GlyphFontMagic)
{
	const u32 table = 48, atlas = 48 + 2 * GlyphEntryBytes;
	const u32 header[12] = { magic, 1, 8, 10, 8, 'A', 2, 4, 2, table, atlas, 0 };
	for (u32 i = 0; i < 12; i++)
		m.put32(addr + i * 4, header[i]);
	m.put32(addr + table, (0 << 16) | 0);
	m.put32(addr + table + 4, (2u << 24) | (2 << 16) | (4 << 8));
	m.put32(addr + table + 8, (1u << 16) | 2);
	m.put32(addr + table + 12, (2 << 16) | 0);
	m.put32(addr + table + 16, (1u << 24) | (1 << 16) | (3 << 8));
	m.put32(addr + table + 20, (0u << 16) | 1);
	m.put32(addr + atlas, (255u << 24) | (128 << 16) | (255 << 8) | 0);	// row 0: A A B .
	m.put32(addr + atlas + 4, (0u << 24) | (255 << 16) | (0 << 8) | 0);	// row 1: . A . .
}

static void test_glyph_run(void)
{
	g_test = "glyph run";
	Machine m;
	const u32 frame = Machine::Base + 0x10000, font = Machine::Base + 0x20000;
	m.gpu.writeRegister(tRegisters::PixelWidth, 16);
	m.gpu.writeRegister(tRegisters::PixelHeight, 16);
	m.gpu.writeRegister(tRegisters::PixelFormat, eFormat::ARGB32);
	m.gpu.writeRegister(tRegisters::FrameAddr, frame);
	put_glyph_font(m, font);
	m.command(tCommands::SetTarget, { 0, 0, 0, 0, 0 });
	m.command(tCommands::Clear, { 0xFF000000 });
	// "AB?" from x 2, the baseline at 5: '?' isn't in the font (nothing, no advance)
	m.command(tCommands::GlyphRun, { font, 2, 5, 0xFFFF0000, 3, ('A' << 24) | ('B' << 16) | ('?' << 8) });
	CHECK_EQ(m.gpu.readRegister(tRegisters::Status), 0);
	auto px = [&](u32 x, u32 y) { return m.get32(frame + (y * 16 + x) * 4); };
	CHECK_EQ(px(3, 3), 0xFFFF0000u);							// A's full coverage
	CHECK_EQ(px(4, 3), blendOver(0x80FF0000u, 0xFF000000u));	// half
	CHECK_EQ(px(3, 4), 0xFF000000u);							// none
	CHECK_EQ(px(4, 4), 0xFFFF0000u);
	CHECK_EQ(px(6, 4), 0xFFFF0000u);							// B: after A's advance, top 1
	CHECK_EQ(px(2, 3), 0xFF000000u);
	CHECK_EQ(px(7, 4), 0xFF000000u);
	// A color with alpha: its alpha times the coverage
	m.command(tCommands::Clear, { 0xFF000000 });
	m.command(tCommands::GlyphRun, { font, 0, 2, 0x80FFFFFF, 1, ('A' << 24) });
	CHECK_EQ(px(1, 0), blendOver(0x80FFFFFFu, 0xFF000000u));
	CHECK_EQ(px(2, 0), blendOver(0x40FFFFFFu, 0xFF000000u));
	// The clip cuts a glyph
	m.command(tCommands::Clear, { 0xFF000000 });
	m.command(tCommands::SetClip, { 4, 0, 8, 8 });
	m.command(tCommands::GlyphRun, { font, 2, 5, 0xFF00FF00, 1, ('A' << 24) });
	CHECK_EQ(px(3, 3), 0xFF000000u);
	CHECK_EQ(px(4, 4), 0xFF00FF00u);
	m.command(tCommands::SetClip, { 0, 0, 0, 0 });
	// What it refuses
	put_glyph_font(m, font + 0x1000, 0x12345678);
	m.command(tCommands::GlyphRun, { font + 0x1000, 0, 5, 0xFFFFFFFF, 1, ('A' << 24) });
	CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::BadFont);
	m.gpu.writeRegister(tRegisters::Status, 0);
	m.command(tCommands::GlyphRun, { 0x100, 0, 5, 0xFFFFFFFF, 1, ('A' << 24) });
	CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::NoAccess);
	m.gpu.writeRegister(tRegisters::Status, 0);
	m.command(tCommands::GlyphRun, { font, 0, 5, 0xFFFFFFFF });
	CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::TooShort);
	m.gpu.writeRegister(tRegisters::Status, 0);
	// Indexed8: the color's index where the coverage is at least half
	std::vector<u8> block(48 + 2 * GlyphEntryBytes + 8, 0);
	std::memcpy(block.data(), &m.ram[font - Machine::Base], block.size());
	tGlyphFont gf { block.data() + 48, block.data() + 48 + 2 * GlyphEntryBytes, 'A', 2, 4, 2 };
	Image img(8, 8, eFormat::Indexed8);
	tContext ctx = img.context();
	const u8 text[1] = { 'A' };
	drawGlyphs(ctx, gf, 0, 2, 7, text, 1);
	CHECK_EQ(img.at(1, 0), 7);
	CHECK_EQ(img.at(2, 0), 7);
	CHECK_EQ(img.at(1, 1), 0);
	CHECK_EQ(img.count(7), 3);
}

static void test_glyph_grid(void)
{
	g_test = "glyph grid";
	Machine m;
	const u32 frame = Machine::Base + 0x10000, font = Machine::Base + 0x20000, grid = Machine::Base + 0x30000, pal = Machine::Base + 0x31000;
	m.gpu.writeRegister(tRegisters::PixelWidth, 16);
	m.gpu.writeRegister(tRegisters::PixelHeight, 16);
	m.gpu.writeRegister(tRegisters::PixelFormat, eFormat::ARGB32);
	m.gpu.writeRegister(tRegisters::FrameAddr, frame);
	put_glyph_font(m, font);								// line height 10, ascent 8
	for (u32 i = 0; i < 256; i++)
		m.put32(pal + i * 4, 0xFF000000u | i);
	m.put32(pal + 1 * 4, 0xFFFF0000u);						// 1 red, 2 blue
	m.put32(pal + 2 * 4, 0xFF0000FFu);
	// 2 x 2 cells, rows a ring: row 0 "AB" (red on blue), row 1 "  " (2 on 3)
	auto cell = [](u8 c, u8 fg, u8 bg) { return (u32(c) << 24) | (u32(fg) << 16) | (u32(bg) << 8); };
	m.put32(grid, cell('A', 1, 2));
	m.put32(grid + 4, cell('B', 1, 2));
	m.put32(grid + 8, cell(' ', 2, 3));
	m.put32(grid + 12, cell(' ', 2, 3));
	m.command(tCommands::SetTarget, { 0, 0, 0, 0, 0 });
	m.command(tCommands::Clear, { 0xFF000000 });
	// Cells of 5 x 6 from 1, 2: the baseline 8 + (6 - 10) / 2 = 6 below a cell's top
	m.command(tCommands::GlyphGrid, { font, grid, 2, 2, 0, 1, 2, pal, 0, 5, 6 });
	CHECK_EQ(m.gpu.readRegister(tRegisters::Status), 0);
	auto px = [&](u32 x, u32 y) { return m.get32(frame + (y * 16 + x) * 4); };
	CHECK_EQ(px(1, 2), 0xFF0000FFu);						// the first cell's background
	CHECK_EQ(px(2, 6), 0xFFFF0000u);						// A: left 1, top 2 above the baseline (2 + 6 - 2)
	CHECK_EQ(px(3, 6), blendOver(0x80FF0000u, 0xFF0000FFu));	// half, over the background
	CHECK_EQ(px(2, 7), 0xFF0000FFu);
	CHECK_EQ(px(3, 7), 0xFFFF0000u);
	CHECK_EQ(px(6, 7), 0xFFFF0000u);						// B: the second cell (x 6), top 1
	CHECK_EQ(px(11, 2), 0xFF000000u);						// past the two columns
	CHECK_EQ(px(1, 8), 0xFF000003u);						// row 1: palette 3
	CHECK_EQ(px(10, 14), 0xFF000000u);						// below the two rows
	// The first row: 1 (the ring: row 1 at the top, row 0 below it)
	m.command(tCommands::Clear, { 0xFF000000 });
	m.command(tCommands::GlyphGrid, { font, grid, 2, 2, 0, 1, 2, pal, 1, 5, 6 });
	CHECK_EQ(px(1, 2), 0xFF000003u);
	CHECK_EQ(px(2, 12), 0xFFFF0000u);
	// A glyph stays in its cell: cells 5 x 3 (the baseline 8 - 3 = 5: A's rows 3, 4 are below the cell)
	m.command(tCommands::Clear, { 0xFF000000 });
	m.command(tCommands::GlyphGrid, { font, grid, 2, 1, 0, 0, 0, pal, 0, 5, 3 });
	CHECK_EQ(px(1, 3), 0xFF000000u);
	CHECK_EQ(px(0, 0), 0xFF0000FFu);
	// NoBackground: only the ink; a pitch longer than the row; the clip
	m.command(tCommands::Clear, { 0xFF00FF00 });
	m.command(tCommands::GlyphGrid, { font, grid, 1, 1, 8, 1, 2, pal, 0, 5, 6 }, tFlags::NoBackground);
	CHECK_EQ(px(1, 2), 0xFF00FF00u);
	CHECK_EQ(px(2, 6), 0xFFFF0000u);
	CHECK_EQ(px(6, 7), 0xFF00FF00u);						// one column only
	m.command(tCommands::Clear, { 0xFF000000 });
	m.command(tCommands::SetClip, { 3, 0, 8, 16 });
	m.command(tCommands::GlyphGrid, { font, grid, 2, 2, 0, 1, 2, pal, 0, 5, 6 });
	CHECK_EQ(px(2, 6), 0xFF000000u);
	CHECK_EQ(px(3, 7), 0xFFFF0000u);
	m.command(tCommands::SetClip, { 0, 0, 0, 0 });
	// The screen's palette (palette 0): the background, number 3, is its own
	m.command(tCommands::GlyphGrid, { font, grid + 8, 1, 1, 0, 0, 0, 0, 0, 5, 6 });
	CHECK_EQ(m.gpu.readRegister(tRegisters::Status), 0);
	CHECK_EQ(px(0, 0), defaultPalette()[3]);
	// What it refuses
	m.command(tCommands::GlyphGrid, { font, grid, 2, 2, 0, 0, 0, pal, 0, 0, 6 });		// a cell of no width
	CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::BadSurface);
	m.gpu.writeRegister(tRegisters::Status, 0);
	m.command(tCommands::GlyphGrid, { font, grid, 2, 2, 4, 0, 0, pal, 0, 5, 6 });		// a pitch shorter than a row
	CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::BadSurface);
	m.gpu.writeRegister(tRegisters::Status, 0);
	put_glyph_font(m, font + 0x1000, 0x12345678);
	m.command(tCommands::GlyphGrid, { font + 0x1000, grid, 2, 2, 0, 0, 0, pal, 0, 5, 6 });
	CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::BadFont);
	m.gpu.writeRegister(tRegisters::Status, 0);
	m.command(tCommands::GlyphGrid, { font, 0x100, 2, 2, 0, 0, 0, pal, 0, 5, 6 });		// the cells not in RAM
	CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::NoAccess);
	m.gpu.writeRegister(tRegisters::Status, 0);
	m.command(tCommands::GlyphGrid, { font, grid, 2, 2, 0, 0, 0, pal, 0, 5 });			// a word short
	CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::TooShort);
	m.gpu.writeRegister(tRegisters::Status, 0);
	// Indexed8: the background's index, the foreground's where the coverage is at least half
	std::vector<u8> block(48 + 2 * GlyphEntryBytes + 8, 0);
	std::memcpy(block.data(), &m.ram[font - Machine::Base], block.size());
	tGlyphFont gf { block.data() + 48, block.data() + 48 + 2 * GlyphEntryBytes, 'A', 2, 4, 2 };
	Image img(8, 8, eFormat::Indexed8);
	tContext ctx = img.context();
	const u8 bytes[4] = { 'A', 7, 9, 0 };
	drawGlyphGrid(ctx, gf, 0, 0, 5, 6, 6, bytes, 1, 1, 4, 0, defaultPalette(), false);
	CHECK_EQ(img.at(0, 0), 9);
	CHECK_EQ(img.at(1, 4), 7);
	CHECK_EQ(img.at(2, 4), 7);
	CHECK_EQ(img.count(7), 3);
	CHECK_EQ(img.count(9), 27);
	// A character below 32 (code page 437's symbols) is drawn when the font has it: here the font
	// starts at 1, so 1 is A's glyph; 0 and the space are never drawn
	gf.first = 1;
	const u8 low[8] = { 1, 7, 9, 0, 0, 7, 9, 0 };
	Image lowImg(10, 6, eFormat::Indexed8);
	tContext lowCtx = lowImg.context();
	drawGlyphGrid(lowCtx, gf, 0, 0, 5, 6, 6, low, 2, 1, 8, 0, defaultPalette(), false);
	CHECK_EQ(lowImg.at(1, 4), 7);
	CHECK_EQ(lowImg.count(7), 3);
	CHECK_EQ(lowImg.count(9), 57);
	CHECK_EQ(m.gpu.readRegister(tRegisters::Version), VersionValue);
}

// A version 2 font block at addr: 2 phases; 'A' (1 x 1, advance 2.5: phase 0 the atlas's x 0, left 0;
// phase 1 x 1, left 1) and 'B' (1 x 1 at x 2, advance 3, both phases); A then B kerned -1 pixel; the
// atlas 255 200 255 128. a0: phase 0 of A's x in the atlas (3: coverage 128).
static void put_glyph_font2(Machine& m, u32 addr, u32 flags, u32 a0 = 0, u32 phases = 2, u32 version = 2, u32 index = 1)
{
	const u32 table = 64, kerning = 64 + 4 * GlyphEntryBytes, atlas = kerning + 12;
	const u32 header[16] = { GlyphFontMagic, version, 8, 10, 8, 'A', 2, 4, 1, table, atlas, 0, phases, kerning, 1, flags };
	for (u32 i = 0; i < 16; i++)
		m.put32(addr + i * 4, header[i]);
	const u32 entries[12] = {
		(a0 << 16), (1u << 24) | (1 << 16) | (2 << 8) | 128, 1,		// A, phase 0
		(1u << 16), (1u << 24) | (1 << 16) | (2 << 8) | 128, (1u << 16) | 1,	// A, phase 1
		(2u << 16), (1u << 24) | (1 << 16) | (3 << 8), 1,			// B
		(2u << 16), (1u << 24) | (1 << 16) | (3 << 8), 1 };
	for (u32 i = 0; i < 12; i++)
		m.put32(addr + table + i * 4, entries[i]);
	m.put32(addr + kerning, (0 << 8) | index);					// A: pair 0 on
	m.put32(addr + kerning + 4, 0);							// B: none
	m.put32(addr + kerning + 8, ('B' << 16) | 0xFF00);			// A B: -256 (-1 pixel)
	m.put32(addr + atlas, (255u << 24) | (200 << 16) | (255 << 8) | 128);
}

static void test_glyph_font2(void)
{
	g_test = "glyph font 2";
	Machine m;
	const u32 frame = Machine::Base + 0x10000, font = Machine::Base + 0x20000;
	m.gpu.writeRegister(tRegisters::PixelWidth, 16);
	m.gpu.writeRegister(tRegisters::PixelHeight, 10);
	m.gpu.writeRegister(tRegisters::PixelFormat, eFormat::ARGB32);
	m.gpu.writeRegister(tRegisters::FrameAddr, frame);
	auto px = [&](u32 x, u32 y) { return m.get32(frame + (y * 16 + x) * 4); };
	m.command(tCommands::SetTarget, { 0, 0, 0, 0, 0 });
	// "AAB" from x 0: the first A at the pen 0 (pixel 0, phase 0); the second at 2.5 (pixel 2, phase 1:
	// its glyph 1 to the right, at 3); B at 5 - 1 kerned = 4 (pixel 4, phase 0)
	put_glyph_font2(m, font, 0);
	m.command(tCommands::Clear, { 0xFF000000 });
	m.command(tCommands::GlyphRun, { font, 0, 1, 0xFFFFFFFF, 3, ('A' << 24) | ('A' << 16) | ('B' << 8) });
	CHECK_EQ(m.gpu.readRegister(tRegisters::Status), 0);
	CHECK_EQ(px(0, 0), 0xFFFFFFFFu);
	CHECK_EQ(px(1, 0), 0xFF000000u);
	CHECK_EQ(px(2, 0), 0xFF000000u);
	CHECK_EQ(px(3, 0), blendOver(0xC8FFFFFFu, 0xFF000000u));	// phase 1's glyph (200), blended as version 1
	CHECK_EQ(px(4, 0), 0xFFFFFFFFu);
	CHECK_EQ(px(5, 0), 0xFF000000u);
	// "BA": no pair (B A isn't kerned): A at 3 (pixel 3, phase 0)
	m.command(tCommands::Clear, { 0xFF000000 });
	m.command(tCommands::GlyphRun, { font, 0, 1, 0xFFFFFFFF, 2, ('B' << 24) | ('A' << 16) });
	CHECK_EQ(px(2, 0), 0xFF000000u);
	CHECK_EQ(px(3, 0), 0xFFFFFFFFu);
	// From x 1: the pens 1 and 3.5 (pixel 3, phase 1: at 4)
	m.command(tCommands::Clear, { 0xFF000000 });
	m.command(tCommands::GlyphRun, { font, 1, 1, 0xFFFFFFFF, 2, ('A' << 24) | ('A' << 16) });
	CHECK_EQ(px(1, 0), 0xFFFFFFFFu);
	CHECK_EQ(px(4, 0), blendOver(0xC8FFFFFFu, 0xFF000000u));
	// Linear (gamma 1.45): coverage 128 of white over black is 159 (half the "light"), not 128 (white: no
	// more contrast)
	put_glyph_font2(m, font + 0x1000, GlyphFontLinear, 3);
	m.command(tCommands::Clear, { 0xFF000000 });
	m.command(tCommands::GlyphRun, { font + 0x1000, 0, 1, 0xFFFFFFFF, 1, ('A' << 24) });
	CHECK_EQ(px(0, 0), 0xFF9F9F9Fu);
	// Black over white: the coverage's contrast raised first (c 0.6: 128 is 157), then 98 of white's
	// light left, 132
	m.command(tCommands::Clear, { 0xFFFFFFFF });
	m.command(tCommands::GlyphRun, { font + 0x1000, 0, 1, 0xFF000000, 1, ('A' << 24) });
	CHECK_EQ(px(0, 0), 0xFF848484u);
	m.command(tCommands::Clear, { 0xFF000000 });				// full coverage: the color
	m.command(tCommands::GlyphRun, { font + 0x1000, 0, 1, 0xFF336699, 1, ('B' << 24) });
	CHECK_EQ(px(0, 0), 0xFF336699u);
	// What it refuses: 0 or 5 phases, version 3, a character's pairs past the pairs
	put_glyph_font2(m, font + 0x2000, 0, 0, 5);
	put_glyph_font2(m, font + 0x3000, 0, 0, 0);
	put_glyph_font2(m, font + 0x4000, 0, 0, 2, 3);
	put_glyph_font2(m, font + 0x5000, 0, 0, 2, 2, 2);
	for (u32 bad = 0x2000; bad <= 0x5000; bad += 0x1000)
	{
		m.command(tCommands::GlyphRun, { font + bad, 0, 1, 0xFFFFFFFF, 1, ('A' << 24) });
		CHECK_EQ(m.gpu.readRegister(tRegisters::ErrorCode), tErrors::BadFont);
		m.gpu.writeRegister(tRegisters::Status, 0);
	}
	// GlyphGrid draws phase 0 in whole cells, not kerned (cells 3 x 10, the baseline at the ascent, 8:
	// the glyphs on row 7)
	const u32 grid = Machine::Base + 0x30000;
	m.put32(grid, ('A' << 24) | (1 << 16) | (0 << 8));
	m.put32(grid + 4, ('B' << 24) | (1 << 16) | (0 << 8));
	const u32 colors = Machine::Base + 0x31000;
	m.put32(colors, 0xFF000000);
	m.put32(colors + 4, 0xFFFFFFFF);
	m.command(tCommands::GlyphGrid, { font, grid, 2, 1, 0, 0, 0, colors, 0, 3, 10 });
	CHECK_EQ(m.gpu.readRegister(tRegisters::Status), 0);
	CHECK_EQ(px(0, 7), 0xFFFFFFFFu);
	CHECK_EQ(px(3, 7), 0xFFFFFFFFu);
	CHECK_EQ(px(1, 7), 0xFF000000u);
	CHECK_EQ(px(2, 7), 0xFF000000u);
}

// Smooth shapes (version 8): coverage from the distance to the edge, blended.
static void clear_argb(Image& img, u32 v)
{
	for (i32 y = 0; y < img.surface.height; y++)
		for (i32 x = 0; x < img.surface.width; x++)
			put_argb(img, x, y, v);
}
static bool partial(u32 v, u32 bg, u32 fg) { return v != bg && v != fg; }
static void test_smooth_shapes(void)
{
	g_test = "smooth ellipses";
	const u32 bg = 0xFF000000, fg = 0xFFFFFFFF;
	Image e(40, 40, eFormat::ARGB32);
	clear_argb(e, bg);
	smoothEllipse(e.context(), 5, 5, 30, 30, fg, 0);
	CHECK_EQ(e.at(20, 20), fg);
	CHECK_EQ(e.at(2, 20), bg);
	CHECK((e.at(5, 20) & 0xFF) >= 0xF0);			// (the edge at the pixel's left side: nearly all covered)
	int edges = 0, full = 0;
	for (i32 y = 0; y < 40; y++)
		for (i32 x = 0; x < 40; x++)
		{
			edges += partial(e.at(x, y), bg, fg);
			full += e.at(x, y) == fg;
			CHECK_EQ(e.at(x, y), e.at(39 - x, y));	// (symmetric)
			CHECK_EQ(e.at(x, y), e.at(x, 39 - y));
		}
	CHECK(edges > 40 && edges < 160);			// (a ring of pixels between)
	CHECK(full > 640 && full < 720);			// (pi * 15^2 = 707: the edge pixels aren't full)
	// A border: nothing in the middle, its pixels within the filled ellipse's.
	Image r(40, 40, eFormat::ARGB32);
	clear_argb(r, bg);
	smoothEllipse(r.context(), 5, 5, 30, 30, fg, 2);
	CHECK_EQ(r.at(20, 20), bg);
	CHECK_EQ(r.at(20, 6), fg);
	int outside = 0;
	for (i32 y = 0; y < 40; y++)
		for (i32 x = 0; x < 40; x++)
			outside += r.at(x, y) != bg && e.at(x, y) == bg;
	CHECK_EQ(outside, 0);
	// Indexed8: the pixels at least half covered.
	Image i8(40, 40, eFormat::Indexed8);
	smoothEllipse(i8.context(), 5, 5, 30, 30, 7, 0);
	CHECK(i8.count(7) > 680 && i8.count(7) < 730);

	g_test = "smooth lines";
	Image l(20, 20, eFormat::ARGB32);
	clear_argb(l, bg);
	smoothLine(l.context(), 2, 10, 17, 10, fg, 1);
	CHECK_EQ(l.at(2, 10), fg);
	CHECK_EQ(l.at(17, 10), fg);
	CHECK_EQ(l.at(10, 9), bg);
	CHECK_EQ(l.at(10, 11), bg);
	CHECK_EQ(l.at(1, 10), bg);
	clear_argb(l, bg);
	smoothLine(l.context(), 2, 2, 17, 12, fg, 2);			// (slanted: edges between)
	int mixed = 0;
	for (i32 y = 0; y < 20; y++)
		for (i32 x = 0; x < 20; x++)
			mixed += partial(l.at(x, y), bg, fg);
	CHECK(mixed > 10);
	CHECK_EQ(l.at(0, 19), bg);

	g_test = "round rects";
	Image b(40, 30, eFormat::ARGB32);
	clear_argb(b, bg);
	smoothRoundRect(b.context(), 5, 5, 30, 20, 6, fg, 0, 0);
	CHECK_EQ(b.at(20, 15), fg);
	CHECK_EQ(b.at(20, 5), fg);								// (the straight top: its row all covered)
	CHECK_EQ(b.at(20, 4), bg);
	CHECK_EQ(b.at(5, 5), bg);								// (the corner cut)
	CHECK(partial(b.at(6, 6), bg, fg) || b.at(6, 6) == bg);
	CHECK_EQ(b.at(34, 15), fg);
	CHECK_EQ(b.at(35, 15), bg);
	for (i32 y = 0; y < 30; y++)
		for (i32 x = 0; x < 40; x++)
			CHECK_EQ(b.at(x, y), b.at(39 - x, y));			// (symmetric)
	// A border: the middle untouched, the edge full.
	clear_argb(b, bg);
	smoothRoundRect(b.context(), 5, 5, 30, 20, 6, fg, 1, 0);
	CHECK_EQ(b.at(20, 15), bg);
	CHECK_EQ(b.at(20, 5), fg);
	CHECK_EQ(b.at(20, 6), bg);
	CHECK_EQ(b.at(5, 15), fg);
	// Soft: a shadow's fade, half at the edge, none past half the softness.
	clear_argb(b, 0xFFFFFFFF);
	smoothRoundRect(b.context(), 10, 10, 20, 10, 0, 0xFF000000, 0, 8);
	CHECK_EQ(b.at(20, 15), 0xFF000000);
	CHECK_EQ(b.at(20, 4), 0xFFFFFFFF);
	const u32 at_edge = b.at(20, 9) & 0xFF, inside = b.at(20, 11) & 0xFF;
	CHECK(at_edge > 0x80 && at_edge < 0xF0 && inside < at_edge);
	// Alpha: blended, the same over the whole inside.
	clear_argb(b, bg);
	smoothRoundRect(b.context(), 5, 5, 30, 20, 4, 0x80FFFFFF, 0, 0);
	CHECK_EQ(b.at(20, 15), b.at(10, 10));
	CHECK_EQ(b.at(20, 15), 0xFF808080);
	// The clip: nothing outside.
	clear_argb(b, bg);
	tContext clipped = b.context();
	clipped.setClip(0, 0, 20, 30);
	smoothRoundRect(clipped, 5, 5, 30, 20, 6, fg, 0, 4);
	CHECK_EQ(b.at(25, 15), bg);
	CHECK_EQ(b.at(15, 15), fg);

	g_test = "smooth commands";
	Machine m;
	const u32 frame = Machine::Base + 0x10000;
	m.gpu.writeRegister(tRegisters::PixelWidth, 64);
	m.gpu.writeRegister(tRegisters::PixelHeight, 64);
	m.gpu.writeRegister(tRegisters::PixelFormat, eFormat::ARGB32);
	m.gpu.writeRegister(tRegisters::FrameAddr, frame);
	m.gpu.writeRegister(tRegisters::RingAddr, m.ring);
	m.gpu.writeRegister(tRegisters::RingSize, m.size);
	m.command(tCommands::SetTarget, { 0, 0, 0, 0, 0 });
	m.command(tCommands::Clear, { bg });
	m.command(tCommands::FillEllipse, { 2, 2, 20, 20, fg }, tFlags::Smooth);
	m.command(tCommands::RoundRect, { 30, 30, 30, 30, 8, fg, 0, 0, 0 });
	m.command(tCommands::RoundRect, { 30, 2, 30, 20, 8, fg, 0, 0, 3 });			// (only the top corners round)
	m.command(tCommands::Line, { 0, 62, 63, 62, fg, 1 }, tFlags::Smooth);
	CHECK(m.wait_idle());
	CHECK_EQ(m.gpu.readRegister(tRegisters::Status), 0);
	auto px = [&](u32 x, u32 y) { return m.get32(frame + (y * 64 + x) * 4); };
	CHECK_EQ(px(12, 12), fg);
	CHECK(partial(px(3, 7), bg, fg) || partial(px(4, 6), bg, fg));
	CHECK_EQ(px(45, 45), fg);
	CHECK_EQ(px(30, 30), bg);
	CHECK_EQ(px(30, 2), bg);
	CHECK_EQ(px(30, 21), fg);
	CHECK_EQ(px(59, 21), fg);
	CHECK_EQ(px(59, 2), bg);
	CHECK_EQ(px(31, 62), fg);
	CHECK_EQ(px(31, 61), bg);
	CHECK_EQ(m.gpu.readRegister(tRegisters::Version), VersionValue);
	CHECK(VersionValue >= 8);
}

static void test_speed(void)
{
	g_test = "speed";
	// A 1024 x 768 ARGB32 screen: cleared, and covered with 1000 rectangles, in well under a second.
	Machine m;
	m.size = 64 * 1024;
	m.gpu.writeRegister(tRegisters::RingSize, m.size);
	m.gpu.writeRegister(tRegisters::PixelWidth, 1024);
	m.gpu.writeRegister(tRegisters::PixelHeight, 768);
	m.gpu.writeRegister(tRegisters::PixelFormat, eFormat::ARGB32);
	m.gpu.writeRegister(tRegisters::FrameAddr, Machine::Base + 0x100000);
	const auto start = std::chrono::steady_clock::now();
	m.command(tCommands::Clear, { 0xFF000000 });
	for (u32 i = 0; i < 1000; i++)
		m.command(tCommands::FillRect, { (i * 37) % 1000, (i * 53) % 740, 64, 32, 0xFF000000 | (i * 2654435761u >> 8) }, 0, false);
	m.doorbell();
	const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	std::printf("  (a 1024 x 768 clear and 1000 rectangles: %.2f ms)\n", ms);
	CHECK(ms < 1000);
	CHECK_EQ(m.gpu.readRegister(tRegisters::Status), 0);
}

int main(void)
{
	test_rects();
	test_blend();
	test_triangles();
	test_lines_and_ellipses();
	test_blits();
	test_text();
	test_ring();
	test_contexts();
	test_textures();
	test_textures_ring();
	test_shader_isa();
	test_shader_commands();
	test_config();
	test_blend_exact();
	test_bands();
	test_text_grid();
	test_glyph_run();
	test_glyph_grid();
	test_glyph_font2();
	test_smooth_shapes();
	test_speed();
	if (g_failures == 0)
		std::printf("gpu_test: all %d checks passed\n", g_checks);
	else
		std::printf("gpu_test: %d of %d checks failed\n", g_failures, g_checks);
	return g_failures == 0 ? 0 : 1;
}
