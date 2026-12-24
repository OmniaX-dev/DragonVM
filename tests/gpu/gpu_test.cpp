// gpu_test — tests for the video card's GPU (src/hardware/gpu): the drawing, and the command ring,
// on memory of its own. Run: ./bin/gpu_test   (exit code 0: all passed)

#include "../../src/hardware/gpu/GPU.hpp"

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
	test_speed();
	if (g_failures == 0)
		std::printf("gpu_test: all %d checks passed\n", g_checks);
	else
		std::printf("gpu_test: %d of %d checks failed\n", g_failures, g_checks);
	return g_failures == 0 ? 0 : 1;
}
