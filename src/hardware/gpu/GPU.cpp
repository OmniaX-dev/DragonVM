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
				inline void put32(u8* p, u32 v) { p[0] = static_cast<u8>(v >> 24); p[1] = static_cast<u8>(v >> 16); p[2] = static_cast<u8>(v >> 8); p[3] = static_cast<u8>(v); }
				inline constexpr u32 MaxRingSize = 16u * 1024 * 1024;
				inline constexpr u32 MaxListWords = 4u * 1024 * 1024;		// a Call's list: 16 MiB
				inline constexpr u32 MaxListEntries = 1024 * 1024;			// FillRectList, BlitList
				inline constexpr u32 MaxTableEntries = 65535;
				inline constexpr u32 TableEntryBytes = 32;
				// The most a surface may be in each direction (a surface is any block of RAM, not only a screen).
				inline constexpr u32 MaxSurfaceSide = 16384;
				inline constexpr u32 MaxGridSide = 4096;					// TextGrid's columns and rows
				// bands(): a command is split when it covers this many pixels, in bands of at least BandRows.
				inline constexpr i64 BandPixels = 65536;
				inline constexpr i64 BandRows = 16;

				// Whether two surfaces share memory (then a copy between them isn't split in bands).
				inline bool overlaps(const tSurface& a, const tSurface& b)
				{
					const u8* a1 = a.base + a.byteSize();
					const u8* b1 = b.base + b.byteSize();
					return a.base < b1 && b.base < a1;
				}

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
						case tCommands::SetContext: return 8;
						case tCommands::Call: return 3;
						case tCommands::SetSurfaces: return 3;
						case tCommands::FillRectList: return 3;
						case tCommands::BlitList: return 3;
						case tCommands::SetDepth: return 6;
						case tCommands::ClearDepth: return 2;
						case tCommands::Triangle: return 20;
						case tCommands::TriangleList: return 4;
						case tCommands::StretchBlit: return 11;
						case tCommands::SetShader: return 3;
						case tCommands::SetConstants: return 3;
						case tCommands::SetBuffers: return 3;
						case tCommands::Dispatch: return 4;
						case tCommands::DrawTriangles: return 5;
						case tCommands::Clear: return 2;
						case tCommands::FillRect: return 6;
						case tCommands::Rect: return 7;
						case tCommands::Line: return 7;
						case tCommands::FillEllipse: return 6;
						case tCommands::Ellipse: return 7;
						case tCommands::FillTriangle: return 8;
						case tCommands::RoundRect: return 10;
						case tCommands::Pixels: return 2;
						case tCommands::Blit: return 9;
						case tCommands::CopyRect: return 7;
						case tCommands::Text: return 7;
						case tCommands::TextGrid: return 9;
						case tCommands::GlyphRun: return 6;
						case tCommands::GlyphGrid: return 12;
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



			void GPU::configure(const tConfig& config)
			{
				m_config = config;
				m_config.width = std::clamp(config.width, MinWidth, MaxWidth);
				m_config.height = std::clamp(config.height, MinHeight, MaxHeight);
				m_workers.setThreads(m_config.shaderThreads);
			}



			// ===================================================== REGISTERS =====================================================
			u32 GPU::readRegister(u32 offset) const
			{
				if (!owns(offset) || !m_config.enabled)
					return 0;
				switch (offset & ~3u)
				{
					case tRegisters::Id: return IdValue;
					case tRegisters::Version: return VersionValue;
					case tRegisters::MaxSize: return (MaxWidth << 16) | MaxHeight;
					case tRegisters::PreferredSize: return (m_config.width << 16) | m_config.height;
					default: return reg(offset & ~3u);
				}
			}

			void GPU::writeRegister(u32 offset, u32 value)
			{
				if (!owns(offset) || !m_config.enabled)
					return;
				offset &= ~3u;
				switch (offset)
				{
					case tRegisters::Id:
					case tRegisters::Version:
					case tRegisters::MaxSize:
					case tRegisters::PreferredSize:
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
				w = (w == 0 ? m_config.width : std::clamp(w, MinWidth, MaxWidth));
				h = (h == 0 ? m_config.height : std::clamp(h, MinHeight, MaxHeight));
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
				m_depth = {};
				std::fill(std::begin(m_clip), std::end(m_clip), 0);
				std::fill(std::begin(m_font), std::end(m_font), 0);
				m_ctx = {};
				m_mapBytes = nullptr;
				m_table[0] = m_table[1] = 0;
				forget();
				resetShaders();
				m_shaderCache.clear();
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
				out.context = m_ctx;
				out.table[0] = m_table[0];
				out.table[1] = m_table[1];
				out.depth = m_depth;
				for (int k = 0; k < 3; k++)
				{
					out.shaders[k][0] = m_shaders[k].addr;
					out.shaders[k][1] = m_shaders[k].words;
				}
				out.constants[0] = m_constants[0]; out.constants[1] = m_constants[1];
				out.buffers[0] = m_buffers[0]; out.buffers[1] = m_buffers[1];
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
				m_ctx = state.context;
				m_mapBytes = (m_ctx.map != 0 && m_memory ? m_memory(m_ctx.map, PermissionMapBytes) : nullptr);
				m_table[0] = state.table[0];
				m_table[1] = state.table[1];
				m_depth = state.depth;
				resetShaders();
				for (int k = 0; k < 3; k++)
					if (state.shaders[k][0] != 0)
						setShader(state.shaders[k][0], state.shaders[k][1]);
				m_constants[0] = state.constants[0]; m_constants[1] = state.constants[1];
				m_buffers[0] = state.buffers[0]; m_buffers[1] = state.buffers[1];
				for (u32 i = 0; i < tRegisters::Count; i++)			// (as saved: a shader that's gone from memory doesn't leave an error)
					m_registers[i].store(state.registers[i], std::memory_order_release);
				forget();
			}
			// ===================================================== WHERE COMMANDS RUN =====================================================



			// ===================================================== THE COMMANDS =====================================================
			void GPU::fail(u32 code)
			{
				set(tRegisters::ErrorCode, code);
				set(tRegisters::ErrorOffset, m_errorRing);
				m_registers[(tRegisters::Status - tRegisters::First) / 4].fetch_or(tStatus::Error, std::memory_order_acq_rel);
				if (m_ctx.status != 0 && m_memory)
				{
					// (only the first: the kernel clears it when it has read it)
					u8* word = m_memory(m_ctx.status, 4);
					if (word != nullptr && get32(word) == 0)
						put32(word, (code << 24) | (m_errorList & 0xFFFFFF));
				}
			}

			void GPU::forget(void)
			{
				m_targetCache.valid = false;
				m_sourceCache.valid = false;
				m_depthCache.valid = false;
			}

			bool GPU::allowed(u32 addr, u32 size, bool write) const
			{
				if (m_mapBytes == nullptr || size == 0)
					return false;
				const u64 last = static_cast<u64>(addr) + size - 1;
				if ((last >> 12) >= PermissionMapBytes * 4)
					return false;
				const u8 need = (write ? 0x02 : 0x01);
				for (u32 page = addr >> 12; page <= static_cast<u32>(last >> 12); page++)
				{
					// (the kernel may change the map on a core meanwhile)
					const u8 bits = __atomic_load_n(&m_mapBytes[page >> 2], __ATOMIC_RELAXED);
					if (((bits >> ((page & 3) * 2)) & need) == 0)
						return false;
				}
				return true;
			}

			u8* GPU::access(u32 addr, u32 size, bool write)
			{
				m_denied = false;
				if (size == 0 || !m_memory)
					return nullptr;
				if (m_ctx.map != 0 && !allowed(addr, size, write))
				{
					m_denied = true;
					return nullptr;
				}
				return m_memory(addr, size);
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
						m_errorRing = tail;
						m_errorList = 0;
						fail(tErrors::BadRing);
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
				m_errorRing = offset;
				m_errorList = 0;
				if (words == 0 || static_cast<u64>(words) * 4 > available)
				{
					fail(tErrors::Truncated);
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
				run(words, 0);
			}

			void GPU::call(u32 addr, u32 words, u32 depth)
			{
				if (depth >= MaxCallDepth)
				{
					fail(tErrors::CallTooDeep);
					return;
				}
				if (words == 0)
					return;
				if (words > MaxListWords)
				{
					fail(tErrors::Truncated);
					return;
				}
				const u8* list = access(addr, words * 4, false);
				if (list == nullptr)
				{
					fail(tErrors::NoAccess);
					return;
				}
				for (u32 at = 0; at < words;)
				{
					if (depth == 0)
						m_errorList = at;
					// A copy: the CPU may write the list meanwhile (the command is read as it was).
					const u32 header = get32(list + static_cast<size_t>(at) * 4);
					const u32 length = header >> 16;
					if (length == 0 || length > words - at)
					{
						fail(tErrors::Truncated);
						return;
					}
					m_command.assign(list + static_cast<size_t>(at) * 4, list + static_cast<size_t>(at + length) * 4);
					if (get32(m_command.data()) != header)
					{
						fail(tErrors::Truncated);		// (changed while it was copied)
						return;
					}
					run(length, depth + 1);
					at += length;
				}
			}

			void GPU::run(u32 words, u32 depth)
			{
				const u32 header = get32(m_command.data());
				const u32 bytes = words * 4;
				const u8 command = static_cast<u8>(header & 0xFF);
				const u32 flags = (header >> 8) & 0xFF;
				const bool byIndex = (flags & tFlags::Table) != 0 && (command == tCommands::SetTarget || command == tCommands::SetSource || command == tCommands::SetDepth);
				const u32 needed = (byIndex ? 2 : required_words(command));
				if (needed == 0)
				{
					fail(tErrors::UnknownCommand);
					return;
				}
				if (words < needed)
				{
					fail(tErrors::TooShort);
					return;
				}
				if (depth > 0 && (command == tCommands::Fence || command == tCommands::Flip || command == tCommands::SetContext))
				{
					fail(tErrors::Privileged);
					return;
				}
				auto w = [this](u32 i) -> u32 { return get32(m_command.data() + i * 4); };
				auto s = [&w](u32 i) -> i32 { return static_cast<i32>(w(i)); };
				// SetTarget, SetSource: the words, or the table's entry (flag Table).
				auto surface_arg = [&](tSurfaceDesc& out) {
					if ((flags & tFlags::Table) == 0)
					{
						out = { w(1), w(2), w(3), w(4), w(5) };
						return;
					}
					if (!tableEntry(w(1), out))
						out = { 1, 0, 0, 0, 0 };		// (not a surface: nothing is drawn until another)
				};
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
					case tCommands::SetContext:
						m_ctx = { w(1), w(2), { w(3), w(4), w(5), w(6), w(7) } };
						m_mapBytes = (m_ctx.map != 0 && m_memory ? m_memory(m_ctx.map, PermissionMapBytes) : nullptr);
						// A context starts with nothing of the one before.
						m_target = {};
						m_source = {};
						m_depth = {};
						std::fill(std::begin(m_clip), std::end(m_clip), 0);
						std::fill(std::begin(m_font), std::end(m_font), 0);
						m_table[0] = m_table[1] = 0;
						forget();
						resetShaders();
						return;
					case tCommands::Call:
					{
						const u32 addr = w(1), length = w(2);
						call(addr, length, depth);
						return;
					}
					case tCommands::SetSurfaces:
						m_table[0] = w(1);
						m_table[1] = std::min(w(2), MaxTableEntries);
						return;
					case tCommands::SetTarget:
						surface_arg(m_target);
						std::fill(std::begin(m_clip), std::end(m_clip), 0);
						return;
					case tCommands::SetClip:
						m_clip[0] = s(1); m_clip[1] = s(2); m_clip[2] = s(3); m_clip[3] = s(4);
						return;
					case tCommands::SetSource:
						surface_arg(m_source);
						return;
					case tCommands::SetDepth:
						surface_arg(m_depth);
						return;
					case tCommands::SetShader:
						setShader(w(1), w(2));
						return;
					case tCommands::SetConstants:
						m_constants[0] = w(1);
						m_constants[1] = std::min(w(2), shader::MaxConstants);
						return;
					case tCommands::SetBuffers:
						m_buffers[0] = w(1);
						m_buffers[1] = std::min(w(2), MaxBuffers);
						return;
					case tCommands::Dispatch:
						dispatch(w(1), w(2), w(3));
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
				if (!context(ctx, (flags & tFlags::Blend) != 0))
					return;
				switch (command)
				{
					case tCommands::Clear:
						bands(ctx, ctx.clip.x0, ctx.clip.y0, ctx.clip.x1 - ctx.clip.x0, ctx.clip.y1 - ctx.clip.y0, [&](const tContext& c) {
							fillRect(c, c.clip.x0, c.clip.y0, c.clip.x1 - c.clip.x0, c.clip.y1 - c.clip.y0, w(1));
						});
						break;
					case tCommands::FillRect:
						bands(ctx, s(1), s(2), s(3), s(4), [&](const tContext& c) { fillRect(c, s(1), s(2), s(3), s(4), w(5)); });
						break;
					case tCommands::Rect:
						drawRect(ctx, s(1), s(2), s(3), s(4), w(5), s(6));
						break;
					case tCommands::Line:
						if ((flags & tFlags::Smooth) != 0)
							smoothLine(ctx, s(1), s(2), s(3), s(4), w(5), std::clamp(s(6), 1, 1024));
						else
							drawLine(ctx, s(1), s(2), s(3), s(4), w(5), std::min(s(6), 1024));
						break;
					case tCommands::FillEllipse:
						if ((flags & tFlags::Smooth) != 0)
							bands(ctx, s(1) - 1, s(2) - 1, s(3) + 2, s(4) + 2, [&](const tContext& c) { smoothEllipse(c, s(1), s(2), s(3), s(4), w(5), 0); });
						else
							bands(ctx, s(1), s(2), s(3), s(4), [&](const tContext& c) { fillEllipse(c, s(1), s(2), s(3), s(4), w(5)); });
						break;
					case tCommands::Ellipse:
						if ((flags & tFlags::Smooth) != 0)
							smoothEllipse(ctx, s(1), s(2), s(3), s(4), w(5), std::max(s(6), 1));
						else
							drawEllipse(ctx, s(1), s(2), s(3), s(4), w(5), s(6));
						break;
					case tCommands::RoundRect:
					{
						// (softness: at most 255 pixels; the fade reaches half of it past the rectangle)
						const i32 soft = std::clamp(s(8), 0, 255), reach = soft / 2 + 2;
						bands(ctx, s(1) - reach, s(2) - reach, s(3) + 2 * reach, s(4) + 2 * reach, [&](const tContext& c) {
							smoothRoundRect(c, s(1), s(2), s(3), s(4), s(5), w(6), std::max(s(7), 0), soft, w(9));
						});
						break;
					}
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
					case tCommands::FillRectList:
					{
						const u32 count = w(2);
						if (count == 0)
							break;
						const u8* entries = (count <= MaxListEntries ? access(w(1), count * 20, false) : nullptr);
						if (entries == nullptr)
						{
							fail(count <= MaxListEntries ? tErrors::NoAccess : tErrors::TooShort);
							break;
						}
						auto all = [&](const tContext& c) {
							for (u32 i = 0; i < count; i++)
							{
								const u8* e = entries + static_cast<size_t>(i) * 20;
								fillRect(c, static_cast<i32>(get32(e)), static_cast<i32>(get32(e + 4)), static_cast<i32>(get32(e + 8)), static_cast<i32>(get32(e + 12)), get32(e + 16));
							}
						};
						// In bands when the rectangles cover much (each band goes through all of them).
						i64 area = 0;
						for (u32 i = 0; i < count && area < BandPixels * 4; i++)
						{
							const u8* e = entries + static_cast<size_t>(i) * 20;
							area += std::max<i64>(static_cast<i32>(get32(e + 8)), 0) * std::max<i64>(static_cast<i32>(get32(e + 12)), 0);
						}
						if (area >= BandPixels * 4 && count <= 4096)
							bands(ctx, ctx.clip.x0, ctx.clip.y0, ctx.clip.x1 - ctx.clip.x0, ctx.clip.y1 - ctx.clip.y0, all);
						else
							all(ctx);
						break;
					}
					case tCommands::Blit:
					{
						tSurface source;
						if (!resolveCached(m_source, source, false, m_sourceCache))
						{
							fail(m_denied ? tErrors::NoAccess : tErrors::BadSurface);
							break;
						}
						if (source.format == eFormat::Indexed8 && ctx.target.format == eFormat::ARGB32)
						{
							palette(m_paletteCache);
							ctx.palette = m_paletteCache;
						}
						if (overlaps(source, ctx.target))
						{
							if (!blit(ctx, source, s(1), s(2), s(3), s(4), s(5), s(6), w(7), w(8)))
								fail(tErrors::Unsupported);
							break;
						}
						std::atomic<bool> ok { true };
						bands(ctx, s(5), s(6), s(3), s(4), [&](const tContext& c) {
							if (!blit(c, source, s(1), s(2), s(3), s(4), s(5), s(6), w(7), w(8)))
								ok = false;
						});
						if (!ok)
							fail(tErrors::Unsupported);
						break;
					}
					case tCommands::BlitList:
					{
						const u32 count = w(2);
						if (count == 0)
							break;
						const u8* entries = (count <= MaxListEntries ? access(w(1), count * 32, false) : nullptr);
						if (entries == nullptr)
						{
							fail(count <= MaxListEntries ? tErrors::NoAccess : tErrors::TooShort);
							break;
						}
						bool havePalette = false;
						for (u32 i = 0; i < count; i++)
						{
							const u8* e = entries + static_cast<size_t>(i) * 32;
							const u32 first = get32(e);
							const u32 index = first & 0xFFFF;
							tSurfaceDesc desc = m_source;
							if (index != NoSource && !tableEntry(index, desc))
								continue;
							tSurface source;
							if (!resolveCached(desc, source, false, m_sourceCache))
							{
								fail(m_denied ? tErrors::NoAccess : tErrors::BadSurface);
								continue;
							}
							if (source.format == eFormat::Indexed8 && ctx.target.format == eFormat::ARGB32)
							{
								if (!havePalette)
									palette(m_paletteCache);
								havePalette = true;
								ctx.palette = m_paletteCache;
							}
							auto v = [e](u32 k) { return static_cast<i32>(get32(e + k * 4)); };
							if (!blit(ctx, source, v(1), v(2), v(3), v(4), v(5), v(6), (first >> 16) & 0xFF, get32(e + 28)))
								fail(tErrors::Unsupported);
						}
						break;
					}
					case tCommands::CopyRect:
						copyRect(ctx, s(1), s(2), s(3), s(4), s(5), s(6));
						break;
					case tCommands::StretchBlit:
					{
						tSurface src;
						if (!source(ctx, src))
							break;
						std::atomic<bool> ok { true };
						auto stretch = [&](const tContext& c) {
							if (!stretchBlit(c, src, s(1), s(2), s(3), s(4), s(5), s(6), s(7), s(8), w(9) & 0xFF, w(10), tSampler::from((w(9) >> 8) & eSampler::Mask)))
								ok = false;
						};
						if (overlaps(src, ctx.target))
							stretch(ctx);
						else
							bands(ctx, s(5), s(6), s(7), s(8), stretch);
						if (!ok)
							fail(tErrors::Unsupported);
						break;
					}
					case tCommands::Triangle:
						triangles(ctx, m_command.data() + 8, 1, w(1), flags);
						break;
					case tCommands::TriangleList:
					{
						const u32 count = w(2);
						if (count == 0)
							break;
						const u8* entries = (count <= MaxListEntries ? access(w(1), count * 72, false) : nullptr);
						if (entries == nullptr)
						{
							fail(count <= MaxListEntries ? tErrors::NoAccess : tErrors::TooShort);
							break;
						}
						triangles(ctx, entries, count, w(3), flags);
						break;
					}
					case tCommands::ClearDepth:
						if (depthContext(ctx, false, true))
							clearDepth(ctx, w(1));
						break;
					case tCommands::DrawTriangles:
						if (depthContext(ctx, (flags & tFlags::DepthTest) != 0, (flags & tFlags::DepthWrite) != 0))
							drawTriangles(ctx, w(1), w(2), w(3), w(4));
						break;
					case tCommands::Text:
					{
						tFont font;
						if (!currentFont(font))
							break;
						const u32 count = std::min(w(6), bytes - 28);
						drawText(ctx, font, s(1), s(2), w(3), w(4), (flags & tFlags::NoBackground) != 0, s(5), m_command.data() + 28, count);
						break;
					}
					case tCommands::GlyphRun:
					{
						tGlyphFont font;
						if (!glyphFont(w(1), font, nullptr, nullptr))
							break;
						const u32 count = std::min(w(5), bytes - 24);
						drawGlyphs(ctx, font, s(2), s(3), w(4), m_command.data() + 24, count);
						break;
					}
					case tCommands::GlyphGrid:
					{
						tGlyphFont font;
						u32 line = 0, ascent = 0;
						if (!glyphFont(w(1), font, &line, &ascent))
							break;
						const u32 columns = w(3), rows = w(4), pitch = (w(5) == 0 ? w(3) * 4 : w(5)), cellWidth = w(10), cellHeight = w(11);
						if (columns == 0 || rows == 0)
							break;
						if (columns > MaxGridSide || rows > MaxGridSide || pitch < columns * 4 || cellWidth == 0 || cellHeight == 0 || cellWidth > 255 || cellHeight > 255)
						{
							fail(tErrors::BadSurface);
							break;
						}
						const u8* cells = access(w(2), pitch * (rows - 1) + columns * 4, false);
						if (cells == nullptr)
						{
							fail(tErrors::NoAccess);
							break;
						}
						u32 colors[256];
						if (w(8) == 0)
							palette(colors);
						else
						{
							const u8* p = access(w(8), 256 * 4, false);
							if (p == nullptr)
							{
								fail(tErrors::NoAccess);
								break;
							}
							for (u32 i = 0; i < 256; i++)
								colors[i] = get32(p + i * 4);
						}
						const bool transparent = (flags & tFlags::NoBackground) != 0;
						const u32 firstRow = w(9) % rows;
						// The baseline: the font's ascent, the line centered in a taller (or shorter) cell.
						const i32 baseline = static_cast<i32>(ascent) + (static_cast<i32>(cellHeight) - static_cast<i32>(line)) / 2;
						bands(ctx, s(6), s(7), static_cast<i64>(columns) * cellWidth, static_cast<i64>(rows) * cellHeight, [&](const tContext& c) {
							drawGlyphGrid(c, font, s(6), s(7), static_cast<i32>(cellWidth), static_cast<i32>(cellHeight), baseline, cells, columns, rows, pitch, firstRow, colors, transparent);
						});
						break;
					}
					case tCommands::TextGrid:
					{
						tFont font;
						if (!currentFont(font))
							break;
						const u32 columns = w(2), rows = w(3), pitch = (w(4) == 0 ? w(2) * 4 : w(4));
						if (columns == 0 || rows == 0)
							break;
						if (columns > MaxGridSide || rows > MaxGridSide || pitch < columns * 4)
						{
							fail(tErrors::BadSurface);
							break;
						}
						const u8* cells = access(w(1), pitch * (rows - 1) + columns * 4, false);
						if (cells == nullptr)
						{
							fail(tErrors::NoAccess);
							break;
						}
						u32 colors[256];
						if (w(7) == 0)
							palette(colors);
						else
						{
							const u8* p = access(w(7), 256 * 4, false);
							if (p == nullptr)
							{
								fail(tErrors::NoAccess);
								break;
							}
							for (u32 i = 0; i < 256; i++)
								colors[i] = get32(p + i * 4);
						}
						const bool transparent = (flags & tFlags::NoBackground) != 0;
						const u32 firstRow = w(8) % rows;
						bands(ctx, s(5), s(6), static_cast<i64>(columns) * font.cellWidth, static_cast<i64>(rows) * font.cellHeight, [&](const tContext& c) {
							drawTextGrid(c, font, s(5), s(6), cells, columns, rows, pitch, firstRow, colors, transparent);
						});
						break;
					}
					default:
						break;
				}
			}

			bool GPU::glyphFont(u32 addr, tGlyphFont& font, u32* line, u32* ascent)
			{
				// The font block: a header of 12 words (version 2: 16), its glyphs' table, (version 2)
				// its kerning, its atlas (one byte of coverage a pixel). Checked whole, as the context's
				// map allows it.
				const u8* h = access(addr, GlyphFontHeaderBytes, false);
				if (h == nullptr)
				{
					fail(tErrors::NoAccess);
					return false;
				}
				const u32 version = get32(h + 4);
				if (version == 2 && (h = access(addr, GlyphFontHeaderBytes2, false)) == nullptr)
				{
					fail(tErrors::NoAccess);
					return false;
				}
				font.first = get32(h + 20);
				font.count = get32(h + 24);
				font.atlasWidth = get32(h + 28);
				font.atlasHeight = get32(h + 32);
				font.phases = version == 2 ? get32(h + 48) : 1;
				const u32 kerningOffset = version == 2 ? get32(h + 52) : 0;
				font.pairs = version == 2 ? get32(h + 56) : 0;
				font.flags = version == 2 ? get32(h + 60) : 0;
				const u32 headerBytes = version == 2 ? GlyphFontHeaderBytes2 : GlyphFontHeaderBytes;
				const u32 tableOffset = get32(h + 36), atlasOffset = get32(h + 40);
				const u64 tableEnd = static_cast<u64>(tableOffset) + static_cast<u64>(font.count) * font.phases * GlyphEntryBytes;
				const u64 atlasEnd = static_cast<u64>(atlasOffset) + static_cast<u64>(font.atlasWidth) * font.atlasHeight;
				const u64 kerningEnd = kerningOffset == 0 ? 0 : static_cast<u64>(kerningOffset) + (static_cast<u64>(font.count) + font.pairs) * 4;
				if (get32(h) != GlyphFontMagic || (version != 1 && version != 2) || font.count == 0 || font.first + font.count > 256
					|| font.atlasWidth == 0 || font.atlasHeight == 0 || font.atlasWidth > MaxGlyphAtlasSide || font.atlasHeight > MaxGlyphAtlasSide
					|| tableOffset < headerBytes || atlasOffset < headerBytes || font.phases == 0 || font.phases > MaxGlyphPhases
					|| (kerningOffset != 0 && kerningOffset < headerBytes) || (kerningOffset == 0 && font.pairs != 0) || font.pairs > 65536)
				{
					fail(tErrors::BadFont);
					return false;
				}
				if (line != nullptr)
					*line = get32(h + 12);
				if (ascent != nullptr)
					*ascent = get32(h + 16);
				const u8* block = access(addr, static_cast<u32>(std::max({ tableEnd, atlasEnd, kerningEnd })), false);
				if (block == nullptr)
				{
					fail(tErrors::NoAccess);
					return false;
				}
				font.table = block + tableOffset;
				font.atlas = block + atlasOffset;
				font.kerning = kerningOffset == 0 ? nullptr : block + kerningOffset;
				if (font.kerning != nullptr)
				{
					// Every character's pairs within the pairs (their order isn't checked: a wrong one
					// only misses pairs).
					for (u32 i = 0; i < font.count; i++)
					{
						const u32 index = get32(font.kerning + i * 4);
						if ((index >> 8) + (index & 0xFF) > font.pairs)
						{
							fail(tErrors::BadFont);
							return false;
						}
					}
				}
				return true;
			}

			bool GPU::tableEntry(u32 index, tSurfaceDesc& out)
			{
				if (index >= m_table[1])
				{
					fail(tErrors::BadIndex);
					return false;
				}
				const u8* e = access(m_table[0] + index * TableEntryBytes, TableEntryBytes, false);
				if (e == nullptr)
				{
					fail(tErrors::NoAccess);
					return false;
				}
				out = { get32(e), get32(e + 4), get32(e + 8), get32(e + 12), get32(e + 16) };
				return true;
			}

			bool GPU::resolve(const tSurfaceDesc& desc, tSurface& out, bool write, bool depth)
			{
				m_denied = false;
				tSurfaceDesc d = desc;
				if (d.addr == 0)
				{
					// The context's frame; without one, the screen (a context without a map only).
					if (m_ctx.frame.addr != 0)
						d = m_ctx.frame;
					else if (m_ctx.map == 0)
						screen(d);
					if (d.addr == 0)
						return false;
				}
				if (d.width == 0 || d.height == 0 || d.width > MaxSurfaceSide || d.height > MaxSurfaceSide || (depth ? d.format != eFormat::Depth16 : d.format > eFormat::ARGB32))
					return false;
				tSurface surface { nullptr, static_cast<i32>(d.width), static_cast<i32>(d.height), d.pitch, static_cast<u8>(d.format) };
				if (surface.pitch == 0)
					surface.pitch = surface.rowBytes();				// (as FramePitch 0)
				if (surface.pitch < surface.rowBytes() || surface.pitch > MaxSurfaceSide * 4)
					return false;
				const u64 bytes = surface.byteSize();
				if (bytes > 0x10000000)
					return false;
				surface.base = access(d.addr, static_cast<u32>(bytes), write);
				if (surface.base == nullptr)
					return false;
				out = surface;
				return true;
			}

			bool GPU::resolveCached(const tSurfaceDesc& desc, tSurface& out, bool write, tCached& cache, bool depth)
			{
				// Address 0 without a context frame is the screen's registers, which change: not kept.
				const bool keep = (desc.addr != 0 || m_ctx.frame.addr != 0);
				if (keep && cache.valid && cache.desc == desc)
				{
					out = cache.surface;
					return true;
				}
				if (!resolve(desc, out, write, depth))
					return false;
				if (keep)
					cache = { desc, out, true };
				return true;
			}

			bool GPU::currentFont(tFont& font)
			{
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
					if (!resolve({ m_font[0], m_font[1] * 16, m_font[2] * 16, m_font[1] * 16, eFormat::Indexed8 }, font.sheet, false) && m_denied)
					{
						fail(tErrors::NoAccess);
						return false;
					}
				}
				if (!font.valid())
				{
					fail(tErrors::BadFont);
					return false;
				}
				return true;
			}

			void GPU::bands(const tContext& ctx, i64 x, i64 y, i64 w, i64 h, const std::function<void(const tContext&)>& draw)
			{
				const i64 x0 = std::max<i64>(x, ctx.clip.x0), x1 = std::min<i64>(x + std::max<i64>(w, 0), ctx.clip.x1);
				const i64 y0 = std::max<i64>(y, ctx.clip.y0), y1 = std::min<i64>(y + std::max<i64>(h, 0), ctx.clip.y1);
				const u32 workers = m_workers.count();
				if (x0 >= x1 || y0 >= y1 || workers <= 1 || (x1 - x0) * (y1 - y0) < BandPixels || y1 - y0 < 2 * BandRows)
				{
					draw(ctx);
					return;
				}
				const i64 rows = y1 - y0;
				const u32 count = static_cast<u32>(std::min<i64>(workers, rows / BandRows));
				m_workers.run(count, [&](u32 band, u32) {
					tContext c = ctx;
					c.clip.y0 = static_cast<i32>(y0 + rows * band / count);
					c.clip.y1 = static_cast<i32>(y0 + rows * (band + 1) / count);
					draw(c);
				});
			}

			bool GPU::context(tContext& ctx, bool blend)
			{
				if (!resolveCached(m_target, ctx.target, true, m_targetCache))
				{
					fail(m_denied ? tErrors::NoAccess : tErrors::BadSurface);
					return false;
				}
				ctx.setClip(m_clip[0], m_clip[1], m_clip[2], m_clip[3]);
				ctx.blend = blend;
				return true;
			}

			bool GPU::depthContext(tContext& ctx, bool test, bool write)
			{
				ctx.depthTest = test;
				ctx.depthWrite = write;
				if (!test && !write)
					return true;
				if (m_depth.addr == 0 || !resolveCached(m_depth, ctx.depth, true, m_depthCache, true))
				{
					fail(m_denied ? tErrors::NoAccess : tErrors::BadSurface);
					return false;
				}
				return true;
			}

			bool GPU::source(tContext& ctx, tSurface& out)
			{
				if (!resolveCached(m_source, out, false, m_sourceCache))
				{
					fail(m_denied ? tErrors::NoAccess : tErrors::BadSurface);
					return false;
				}
				if (out.format == eFormat::Indexed8 && ctx.target.format == eFormat::ARGB32)
				{
					palette(m_paletteCache);
					ctx.palette = m_paletteCache;
				}
				return true;
			}

			// A corner of Triangle's: x, y (16.16, pixels), z, u, v (16.16, texels), color.
			static tVertex corner(const u8* w)
			{
				auto fixed = [](u32 v) { return static_cast<double>(static_cast<i32>(v)) / 65536.0; };
				auto word = [w](int i) { return (static_cast<u32>(w[i * 4]) << 24) | (static_cast<u32>(w[i * 4 + 1]) << 16) | (static_cast<u32>(w[i * 4 + 2]) << 8) | w[i * 4 + 3]; };
				tVertex v;
				v.x = fixed(word(0));
				v.y = fixed(word(1));
				v.z = static_cast<double>(std::min<u32>(word(2), 0xFFFF));
				v.u = fixed(word(3));
				v.v = fixed(word(4));
				v.color = word(5);
				return v;
			}

			void GPU::triangles(tContext& ctx, const u8* corners, u32 count, u32 mode, u32 flags)
			{
				if (!depthContext(ctx, (flags & tFlags::DepthTest) != 0, (flags & tFlags::DepthWrite) != 0))
					return;
				tSurface texture;
				const bool textured = (mode & tTriangleMode::Textured) != 0;
				if (textured && !source(ctx, texture))
					return;
				const tSampler sampler = tSampler::from(mode & eSampler::Mask);
				for (u32 i = 0; i < count; i++)
				{
					const u8* e = corners + static_cast<size_t>(i) * 72;
					const tVertex v[3] = { corner(e), corner(e + 24), corner(e + 48) };
					if (!drawTriangle(ctx, v, textured ? &texture : nullptr, sampler))
					{
						fail(tErrors::Unsupported);
						return;
					}
				}
			}
			// ===================================================== THE COMMANDS =====================================================
		}
	}
}
