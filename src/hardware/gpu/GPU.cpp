#include "GPU.hpp"
#include <algorithm>
#include <cstring>

namespace dragon
{
	namespace hw
	{
		namespace gpu
		{
			namespace
			{
				inline u32 get32(const u8* p) { return (static_cast<u32>(p[0]) << 24) | (static_cast<u32>(p[1]) << 16) | (static_cast<u32>(p[2]) << 8) | static_cast<u32>(p[3]); }
				inline constexpr u32 MaxRingSize = 16u * 1024 * 1024;
				// The most a surface may be in each direction (a surface is any block of RAM, not only a screen).
				inline constexpr u32 MaxSurfaceSide = 16384;

				// Each command's length in words, the header included (Pixels, Text, Nop: at least).
				u32 required_words(u8 command)
				{
					switch (command)
					{
						case tCommands::Nop: return 1;
						case tCommands::Fence: return 2;
						case tCommands::SetTarget: return 6;
						case tCommands::SetClip: return 5;
						case tCommands::SetSource: return 6;
						case tCommands::SetFont: return 4;
						case tCommands::Flip: return 2;
						case tCommands::Clear: return 2;
						case tCommands::FillRect: return 6;
						case tCommands::Rect: return 7;
						case tCommands::Line: return 7;
						case tCommands::FillEllipse: return 6;
						case tCommands::Ellipse: return 7;
						case tCommands::FillTriangle: return 8;
						case tCommands::Pixels: return 2;
						case tCommands::Blit: return 9;
						case tCommands::CopyRect: return 7;
						case tCommands::Text: return 7;
						default: return 0;		// unknown
					}
				}
			}

			GPU::GPU(void)
			{
				for (auto& r : m_registers)
					r.store(0, std::memory_order_relaxed);
			}

			GPU::~GPU(void)
			{
				stopThread();
			}

			void GPU::setBuiltinFont(std::vector<u8> sheet, i32 cellWidth, i32 cellHeight)
			{
				std::lock_guard<std::mutex> work(m_work);
				m_builtinFont = std::move(sheet);
				m_builtinCellWidth = cellWidth;
				m_builtinCellHeight = cellHeight;
			}



			// ===================================================== REGISTERS =====================================================
			u32 GPU::readRegister(u32 offset) const
			{
				if (!owns(offset))
					return 0;
				return reg(offset & ~3u);
			}

			void GPU::writeRegister(u32 offset, u32 value)
			{
				if (!owns(offset))
					return;
				offset &= ~3u;
				switch (offset)
				{
					case tRegisters::FrameCount:
					case tRegisters::RingTail:
					case tRegisters::Fence:
					case tRegisters::ErrorCode:
					case tRegisters::ErrorOffset:
						return;		// read-only
					case tRegisters::Status:
						m_registers[(tRegisters::Status - tRegisters::First) / 4].fetch_and(~tStatus::Error, std::memory_order_acq_rel);
						return;
					case tRegisters::RingAddr:
					case tRegisters::RingSize:
					{
						// A new ring: empty (once the commands in progress are done).
						std::lock_guard<std::mutex> work(m_work);
						set(offset, value);
						set(tRegisters::RingHead, 0);
						set(tRegisters::RingTail, 0);
						return;
					}
					case tRegisters::RingHead:
						set(offset, value);
						kick();
						return;
					default:
						set(offset, value);
						return;
				}
			}

			u8 GPU::readRegister8(u32 offset) const
			{
				const u32 word = readRegister(offset & ~3u);
				return static_cast<u8>(word >> (24 - 8 * (offset & 3)));
			}

			void GPU::writeRegister8(u32 offset, u8 value)
			{
				if (!owns(offset))
					return;
				const u32 shift = 24 - 8 * (offset & 3);
				const u32 word = (reg(offset & ~3u) & ~(0xFFu << shift)) | (static_cast<u32>(value) << shift);
				writeRegister(offset & ~3u, word);
			}
			// ===================================================== REGISTERS =====================================================



			// ===================================================== THE DISPLAY'S SIDE =====================================================
			void GPU::vsync(void)
			{
				auto& next = m_registers[(tRegisters::NextFrameAddr - tRegisters::First) / 4];
				if (next.load(std::memory_order_acquire) != 0)
				{
					const u32 addr = next.exchange(0, std::memory_order_acq_rel);
					if (addr != 0)
						set(tRegisters::FrameAddr, addr);
				}
				m_registers[(tRegisters::FrameCount - tRegisters::First) / 4].fetch_add(1, std::memory_order_acq_rel);
			}

			bool GPU::screen(tSurfaceDesc& out) const
			{
				u32 w = reg(tRegisters::PixelWidth), h = reg(tRegisters::PixelHeight);
				w = (w == 0 ? 640 : std::clamp(w, MinWidth, MaxWidth));
				h = (h == 0 ? 480 : std::clamp(h, MinHeight, MaxHeight));
				const u32 format = (reg(tRegisters::PixelFormat) == eFormat::ARGB32 ? eFormat::ARGB32 : eFormat::Indexed8);
				const u32 pitch = reg(tRegisters::FramePitch);
				out = { reg(tRegisters::FrameAddr), w, h, pitch == 0 ? w * bytesPerPixel(static_cast<u8>(format)) : pitch, format };
				return true;
			}

			void GPU::palette(u32* out) const
			{
				const u32 addr = reg(tRegisters::PaletteAddr);
				const u8* bytes = (addr != 0 && m_memory ? m_memory(addr, 256 * 4) : nullptr);
				if (bytes == nullptr)
				{
					std::memcpy(out, defaultPalette(), 256 * sizeof(u32));
					return;
				}
				for (u32 i = 0; i < 256; i++)
					out[i] = get32(bytes + i * 4);
			}
			// ===================================================== THE DISPLAY'S SIDE =====================================================



			// ===================================================== WHERE COMMANDS RUN =====================================================
			void GPU::startThread(void)
			{
				if (m_thread.joinable())
					return;
				{
					std::lock_guard<std::mutex> lock(m_wakeLock);
					m_stop = false;
					m_kicked = true;		// (commands already waiting)
				}
				m_thread = std::thread([this](void) { thread_main(); });
			}

			void GPU::stopThread(void)
			{
				if (!m_thread.joinable())
					return;
				{
					std::lock_guard<std::mutex> lock(m_wakeLock);
					m_stop = true;
				}
				m_wake.notify_all();
				m_thread.join();
			}

			void GPU::kick(void)
			{
				if (!m_thread.joinable())
				{
					process();
					return;
				}
				{
					std::lock_guard<std::mutex> lock(m_wakeLock);
					m_kicked = true;
				}
				m_wake.notify_one();
			}

			void GPU::thread_main(void)
			{
				for (;;)
				{
					{
						std::unique_lock<std::mutex> lock(m_wakeLock);
						m_wake.wait(lock, [this](void) { return m_kicked || m_stop; });
						if (m_stop)
							return;
						m_kicked = false;
					}
					process();
				}
			}

			void GPU::reset(void)
			{
				std::lock_guard<std::mutex> work(m_work);
				for (auto& r : m_registers)
					r.store(0, std::memory_order_release);
				m_target = {};
				m_source = {};
				std::fill(std::begin(m_clip), std::end(m_clip), 0);
				std::fill(std::begin(m_font), std::end(m_font), 0);
			}

			void GPU::saveState(tState& out)
			{
				std::lock_guard<std::mutex> work(m_work);
				for (u32 i = 0; i < tRegisters::Count; i++)
					out.registers[i] = m_registers[i].load(std::memory_order_acquire);
				out.target = m_target;
				out.source = m_source;
				std::copy(std::begin(m_clip), std::end(m_clip), out.clip);
				std::copy(std::begin(m_font), std::end(m_font), out.font);
			}

			void GPU::loadState(const tState& state)
			{
				std::lock_guard<std::mutex> work(m_work);
				for (u32 i = 0; i < tRegisters::Count; i++)
					m_registers[i].store(state.registers[i], std::memory_order_release);
				m_target = state.target;
				m_source = state.source;
				std::copy(std::begin(state.clip), std::end(state.clip), m_clip);
				std::copy(std::begin(state.font), std::end(state.font), m_font);
			}
			// ===================================================== WHERE COMMANDS RUN =====================================================



			// ===================================================== THE COMMANDS =====================================================
			void GPU::fail(u32 code, u32 offset)
			{
				set(tRegisters::ErrorCode, code);
				set(tRegisters::ErrorOffset, offset);
				m_registers[(tRegisters::Status - tRegisters::First) / 4].fetch_or(tStatus::Error, std::memory_order_acq_rel);
			}

			void GPU::process(void)
			{
				auto& status = m_registers[(tRegisters::Status - tRegisters::First) / 4];
				for (;;)
				{
					// A command at a time (a reset can come in between).
					std::lock_guard<std::mutex> work(m_work);
					const u32 head = reg(tRegisters::RingHead), tail = reg(tRegisters::RingTail);
					if (head == tail)
					{
						status.fetch_and(~tStatus::Busy, std::memory_order_acq_rel);
						return;
					}
					status.fetch_or(tStatus::Busy, std::memory_order_acq_rel);
					const u32 size = reg(tRegisters::RingSize), addr = reg(tRegisters::RingAddr);
					if (size < 16 || size % 4 != 0 || size > MaxRingSize || head >= size || head % 4 != 0 || tail >= size || !m_memory || m_memory(addr, size) == nullptr)
					{
						fail(tErrors::BadRing, tail);
						set(tRegisters::RingTail, head);
						continue;
					}
					execute(tail);
				}
			}

			void GPU::execute(u32 offset)
			{
				const u32 size = reg(tRegisters::RingSize), head = reg(tRegisters::RingHead);
				const u8* ring = m_memory(reg(tRegisters::RingAddr), size);
				const u32 available = (head + size - offset) % size;
				const u32 header = get32(ring + offset);
				const u32 words = header >> 16;
				if (words == 0 || static_cast<u64>(words) * 4 > available)
				{
					fail(tErrors::Truncated, offset);
					set(tRegisters::RingTail, head);
					return;
				}
				// The command's bytes (it may go on at the ring's start).
				const u32 bytes = words * 4;
				m_command.resize(bytes);
				const u32 first = std::min(bytes, size - offset);
				std::memcpy(m_command.data(), ring + offset, first);
				if (first < bytes)
					std::memcpy(m_command.data() + first, ring, bytes - first);
				set(tRegisters::RingTail, (offset + bytes) % size);

				const u8 command = static_cast<u8>(header & 0xFF);
				const u32 flags = (header >> 8) & 0xFF;
				const u32 needed = required_words(command);
				if (needed == 0)
				{
					fail(tErrors::UnknownCommand, offset);
					return;
				}
				if (words < needed)
				{
					fail(tErrors::TooShort, offset);
					return;
				}
				auto w = [this](u32 i) -> u32 { return get32(m_command.data() + i * 4); };
				auto s = [&w](u32 i) -> i32 { return static_cast<i32>(w(i)); };
				tContext ctx;
				switch (command)
				{
					case tCommands::Nop:
						return;
					case tCommands::Fence:
						set(tRegisters::Fence, w(1));
						if ((flags & tFlags::Interrupt) != 0 && m_interrupt)
							m_interrupt();
						return;
					case tCommands::SetTarget:
						m_target = { w(1), w(2), w(3), w(4), w(5) };
						std::fill(std::begin(m_clip), std::end(m_clip), 0);
						return;
					case tCommands::SetClip:
						m_clip[0] = s(1); m_clip[1] = s(2); m_clip[2] = s(3); m_clip[3] = s(4);
						return;
					case tCommands::SetSource:
						m_source = { w(1), w(2), w(3), w(4), w(5) };
						return;
					case tCommands::SetFont:
						m_font[0] = w(1); m_font[1] = w(2); m_font[2] = w(3);
						return;
					case tCommands::Flip:
						set(tRegisters::NextFrameAddr, w(1));
						return;
					default:
						break;
				}
				if (!context(ctx, (flags & tFlags::Blend) != 0, offset))
					return;
				switch (command)
				{
					case tCommands::Clear:
						fillRect(ctx, ctx.clip.x0, ctx.clip.y0, ctx.clip.x1 - ctx.clip.x0, ctx.clip.y1 - ctx.clip.y0, w(1));
						break;
					case tCommands::FillRect:
						fillRect(ctx, s(1), s(2), s(3), s(4), w(5));
						break;
					case tCommands::Rect:
						drawRect(ctx, s(1), s(2), s(3), s(4), w(5), s(6));
						break;
					case tCommands::Line:
						drawLine(ctx, s(1), s(2), s(3), s(4), w(5), std::min(s(6), 1024));
						break;
					case tCommands::FillEllipse:
						fillEllipse(ctx, s(1), s(2), s(3), s(4), w(5));
						break;
					case tCommands::Ellipse:
						drawEllipse(ctx, s(1), s(2), s(3), s(4), w(5), s(6));
						break;
					case tCommands::FillTriangle:
						fillTriangle(ctx, s(1), s(2), s(3), s(4), s(5), s(6), w(7));
						break;
					case tCommands::Pixels:
					{
						const u32 color = w(1);
						for (u32 i = 2; i < words; i++)
						{
							const u32 v = w(i);
							plot(ctx, static_cast<std::int16_t>(v >> 16), static_cast<std::int16_t>(v & 0xFFFF), color);
						}
						break;
					}
					case tCommands::Blit:
					{
						tSurface source;
						if (!resolve(m_source, source))
						{
							fail(tErrors::BadSurface, offset);
							break;
						}
						if (source.format == eFormat::Indexed8 && ctx.target.format == eFormat::ARGB32)
						{
							palette(m_paletteCache);
							ctx.palette = m_paletteCache;
						}
						if (!blit(ctx, source, s(1), s(2), s(3), s(4), s(5), s(6), w(7), w(8)))
							fail(tErrors::Unsupported, offset);
						break;
					}
					case tCommands::CopyRect:
						copyRect(ctx, s(1), s(2), s(3), s(4), s(5), s(6));
						break;
					case tCommands::Text:
					{
						tFont font;
						if (m_font[0] == 0)
						{
							font.cellWidth = m_builtinCellWidth;
							font.cellHeight = m_builtinCellHeight;
							font.sheet = { m_builtinFont.data(), m_builtinCellWidth * 16, m_builtinCellHeight * 16, static_cast<u32>(m_builtinCellWidth * 16), eFormat::Indexed8 };
							if (m_builtinFont.size() < font.sheet.byteSize())
								font.sheet.base = nullptr;
						}
						else
						{
							font.cellWidth = static_cast<i32>(std::min<u32>(m_font[1], 256));
							font.cellHeight = static_cast<i32>(std::min<u32>(m_font[2], 256));
							resolve({ m_font[0], m_font[1] * 16, m_font[2] * 16, m_font[1] * 16, eFormat::Indexed8 }, font.sheet);
						}
						if (!font.valid())
						{
							fail(tErrors::BadFont, offset);
							break;
						}
						const u32 count = std::min(w(6), bytes - 28);
						drawText(ctx, font, s(1), s(2), w(3), w(4), (flags & tFlags::NoBackground) != 0, s(5), m_command.data() + 28, count);
						break;
					}
					default:
						break;
				}
			}

			bool GPU::resolve(const tSurfaceDesc& desc, tSurface& out) const
			{
				tSurfaceDesc d = desc;
				if (d.addr == 0)
				{
					screen(d);
					if (d.addr == 0)
						return false;
				}
				if (d.width == 0 || d.height == 0 || d.width > MaxSurfaceSide || d.height > MaxSurfaceSide || d.format > eFormat::ARGB32)
					return false;
				tSurface surface { nullptr, static_cast<i32>(d.width), static_cast<i32>(d.height), d.pitch, static_cast<u8>(d.format) };
				if (surface.pitch < surface.rowBytes() || surface.pitch > MaxSurfaceSide * 4)
					return false;
				const u64 bytes = surface.byteSize();
				if (bytes > 0x10000000 || !m_memory)
					return false;
				surface.base = m_memory(d.addr, static_cast<u32>(bytes));
				if (surface.base == nullptr)
					return false;
				out = surface;
				return true;
			}

			bool GPU::context(tContext& ctx, bool blend, u32 offset)
			{
				if (!resolve(m_target, ctx.target))
				{
					fail(tErrors::BadSurface, offset);
					return false;
				}
				ctx.setClip(m_clip[0], m_clip[1], m_clip[2], m_clip[3]);
				ctx.blend = blend;
				return true;
			}
			// ===================================================== THE COMMANDS =====================================================
		}
	}
}
