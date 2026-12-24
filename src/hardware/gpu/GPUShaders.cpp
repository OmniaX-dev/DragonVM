#include "GPU.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

// The GPU's shaders: SetShader (decoded once, kept by address and contents), the bindings a
// shader uses (constants, buffers, the surface table's surfaces), Dispatch (compute) and
// DrawTriangles (a vertex shader, then the triangles' pixels in bands of rows, a fragment shader
// for each). The work is shared by the shader threads (tWorkers); each band and each group gives
// the same pixels whichever thread does it, so the result doesn't depend on how many there are
// (except where lanes race: atomics, two lanes writing one place).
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
				inline float as_float(u32 v) { return std::bit_cast<float>(v); }
				inline u32 as_bits(float v) { return std::bit_cast<u32>(v); }
				inline u32 c8(float x) { return std::isnan(x) ? 0u : static_cast<u32>(std::clamp(x, 0.0f, 1.0f) * 255.0f + 0.5f); }

				u64 fnv(const u8* p, size_t n)
				{
					u64 h = 1469598103934665603ull;
					for (size_t i = 0; i < n; i++)
					{
						h ^= p[i];
						h *= 1099511628211ull;
					}
					return h;
				}
				bool contains(const std::vector<u32>& v, u32 x) { return std::find(v.begin(), v.end(), x) != v.end(); }

				// The per-thread scratch of a shader run.
				struct tScratch
				{
					shader::tWave wave;
					std::vector<u32> registers;
				};
				tScratch& scratch(void)
				{
					thread_local tScratch s;
					return s;
				}
			}

			void GPU::resetShaders(void)
			{
				for (auto& s : m_shaders)
					s = {};
				m_constants[0] = m_constants[1] = 0;
				m_buffers[0] = m_buffers[1] = 0;
			}

			void GPU::setShader(u32 addr, u32 words)
			{
				if (addr == 0)
				{
					for (auto& s : m_shaders)
						s = {};
					return;
				}
				if (words < shader::HeaderWords || words > shader::HeaderWords + shader::MaxInstructions * 2)
				{
					fail(tErrors::BadShader);
					return;
				}
				const u8* bytes = access(addr, words * 4, false);
				if (bytes == nullptr)
				{
					fail(m_denied ? tErrors::NoAccess : tErrors::BadShader);
					return;
				}
				const auto key = std::make_pair(addr, fnv(bytes, static_cast<size_t>(words) * 4) ^ words);
				std::shared_ptr<const shader::tProgram> program;
				if (auto it = m_shaderCache.find(key); it != m_shaderCache.end())
					program = it->second;
				else
				{
					auto decoded = std::make_shared<shader::tProgram>();
					std::string error;
					if (!shader::decode(bytes, words, *decoded, error))
					{
						fail(tErrors::BadShader);
						return;
					}
					if (m_shaderCache.size() >= 256)
						m_shaderCache.clear();
					m_shaderCache[key] = decoded;
					program = decoded;
				}
				m_shaders[program->kind] = { addr, words, program };
			}

			bool GPU::bind(const shader::tProgram& program, shader::tBindings& out, std::vector<u32>& constants)
			{
				out = {};
				// The constants, as they are now.
				constants.clear();
				if (m_constants[1] > 0)
				{
					const u8* c = access(m_constants[0], m_constants[1] * 4, false);
					if (c == nullptr)
					{
						fail(m_denied ? tErrors::NoAccess : tErrors::BadBuffer);
						return false;
					}
					constants.resize(m_constants[1]);
					for (u32 i = 0; i < m_constants[1]; i++)
						constants[i] = get32(c + i * 4);
				}
				out.constants = constants.data();
				out.constantCount = static_cast<u32>(constants.size());
				// The buffers it uses.
				std::vector<u32> slots = program.bufferReads;
				for (u32 s : program.bufferWrites)
					if (!contains(slots, s))
						slots.push_back(s);
				for (u32 slot : slots)
				{
					if (slot >= m_buffers[1])
					{
						fail(tErrors::BadBuffer);
						return false;
					}
					const u8* e = access(m_buffers[0] + slot * 16, 16, false);
					if (e == nullptr)
					{
						fail(m_denied ? tErrors::NoAccess : tErrors::BadBuffer);
						return false;
					}
					const u32 addr = get32(e), bytes = get32(e + 4), flags = get32(e + 8);
					shader::tBuffer b;
					b.writable = (flags & 1) != 0 && contains(program.bufferWrites, slot);
					b.bytes = bytes;
					if (bytes > 0)
					{
						b.base = access(addr, bytes, b.writable);
						if (b.base == nullptr)
						{
							fail(m_denied ? tErrors::NoAccess : tErrors::BadBuffer);
							return false;
						}
					}
					if (out.buffers.size() <= slot)
						out.buffers.resize(slot + 1);
					out.buffers[slot] = b;
				}
				// The surfaces it uses, from the surface table.
				std::vector<u32> images = program.imageReads;
				for (const auto* list : { &program.imageWrites, &program.textures })
					for (u32 s : *list)
						if (!contains(images, s))
							images.push_back(s);
				for (u32 slot : images)
				{
					tSurfaceDesc desc;
					if (!tableEntry(slot, desc))
						return false;
					shader::tImage img;
					img.writable = contains(program.imageWrites, slot);
					if (!resolve(desc, img.surface, img.writable))
					{
						fail(m_denied ? tErrors::NoAccess : tErrors::BadSurface);
						return false;
					}
					if (out.images.size() <= slot)
						out.images.resize(slot + 1);
					out.images[slot] = img;
				}
				if (!program.textures.empty())
				{
					palette(m_paletteCache);
					out.palette = m_paletteCache;
				}
				return true;
			}

			void GPU::dispatch(u32 gx, u32 gy, u32 gz)
			{
				const auto program = m_shaders[shader::eKind::Compute].program;
				if (!program)
				{
					fail(tErrors::BadShader);
					return;
				}
				if (gx == 0 || gy == 0 || gz == 0)
					return;
				const u64 groups = static_cast<u64>(gx) * gy * gz;
				const u32 size = program->groupLanes();
				if (groups * size > MaxDispatchLanes)
				{
					fail(tErrors::TooLarge);
					return;
				}
				shader::tBindings bindings;
				std::vector<u32> constants;
				if (!bind(*program, bindings, constants))
					return;
				std::atomic<bool> budget { false };
				const u32 sx = program->group[0], sy = program->group[1];
				m_workers.run(static_cast<u32>(groups), [&](u32 g, u32) {
					tScratch& s = scratch();
					shader::tWave& wave = s.wave;
					const u32 group[3] = { g % gx, (g / gx) % gy, g / (gx * gy) };
					for (u32 first = 0; first < size; first += shader::WaveLanes)
					{
						wave.lanes = std::min<u32>(shader::WaveLanes, size - first);
						for (u32 l = 0; l < wave.lanes; l++)
						{
							const u32 li = first + l;
							const u32 local[3] = { li % sx, (li / sx) % sy, li / (sx * sy) };
							for (int k = 0; k < 3; k++)
							{
								wave.sys[shader::eSys::GlobalX + k][l] = group[k] * program->group[k] + local[k];
								wave.sys[shader::eSys::GroupX + k][l] = group[k];
								wave.sys[shader::eSys::LocalX + k][l] = local[k];
							}
							wave.sys[shader::eSys::GroupsX][l] = gx;
							wave.sys[shader::eSys::GroupsY][l] = gy;
							wave.sys[shader::eSys::GroupsZ][l] = gz;
						}
						if (!shader::run(*program, bindings, wave, s.registers))
							budget = true;
					}
				});
				if (budget)
					fail(tErrors::ShaderBudget);
			}

			void GPU::drawTriangles(tContext& ctx, u32 vertices, u32 instances, u32 indexSlot, u32 indexOffset)
			{
				const auto vs = m_shaders[shader::eKind::Vertex].program, fs = m_shaders[shader::eKind::Fragment].program;
				if (!vs || !fs || fs->varyings > vs->varyings)
				{
					fail(tErrors::BadShader);
					return;
				}
				if (ctx.target.format != eFormat::ARGB32)
				{
					fail(tErrors::Unsupported);
					return;
				}
				instances = std::max<u32>(instances, 1);
				const u32 perInstance = vertices / 3;
				if (perInstance == 0)
					return;
				if (static_cast<u64>(perInstance) * 3 * instances > MaxDrawVertices)
				{
					fail(tErrors::TooLarge);
					return;
				}
				shader::tBindings vb, fb;
				std::vector<u32> vconst, fconst;
				if (!bind(*vs, vb, vconst) || !bind(*fs, fb, fconst))
					return;
				// The index buffer (words), if there is one.
				const u8* indices = nullptr;
				u32 indexBytes = 0;
				if (indexSlot != NoIndex)
				{
					const u8* e = indexSlot < m_buffers[1] ? access(m_buffers[0] + indexSlot * 16, 16, false) : nullptr;
					const u32 addr = e ? get32(e) : 0, bytes = e ? get32(e + 4) : 0;
					if (e == nullptr || (bytes > 0 && (indices = access(addr, bytes, false)) == nullptr))
					{
						fail(m_denied ? tErrors::NoAccess : tErrors::BadBuffer);
						return;
					}
					indexBytes = bytes;
				}
				// ---- The vertices: x, y, z, then the varyings, for each ----
				const u32 stride = 3 + vs->varyings;
				const u32 count = perInstance * 3 * instances, used = perInstance * 3;
				std::vector<float> out(static_cast<size_t>(count) * stride, 0.0f);
				std::atomic<bool> budget { false };
				m_workers.run((count + shader::WaveLanes - 1) / shader::WaveLanes, [&](u32 w, u32) {
					tScratch& s = scratch();
					shader::tWave& wave = s.wave;
					const u32 first = w * shader::WaveLanes;
					wave.lanes = std::min<u32>(shader::WaveLanes, count - first);
					std::memset(wave.out, 0, sizeof(wave.out));
					for (u32 l = 0; l < wave.lanes; l++)
					{
						const u32 vi = first + l, instance = vi / used, v = vi % used;
						u32 id = v;
						if (indices != nullptr)
						{
							const u64 at = static_cast<u64>(indexOffset) + static_cast<u64>(v) * 4;
							id = at + 4 <= indexBytes ? get32(indices + at) : 0;
						}
						wave.sys[shader::eSys::Vertex][l] = id;
						wave.sys[shader::eSys::Instance][l] = instance;
					}
					if (!shader::run(*vs, vb, wave, s.registers))
						budget = true;
					for (u32 l = 0; l < wave.lanes; l++)
						for (u32 k = 0; k < stride; k++)
							out[static_cast<size_t>(first + l) * stride + k] = as_float(wave.out[k][l]);
				});
				// ---- The pixels, in bands of rows ----
				const u32 triangles = perInstance * instances, varyings = fs->varyings;
				const i32 rows = ctx.clip.y1 - ctx.clip.y0;
				if (rows <= 0 || ctx.clip.x0 >= ctx.clip.x1)
				{
					if (budget)
						fail(tErrors::ShaderBudget);
					return;
				}
				const u32 bands = std::clamp<u32>(m_workers.count() * 4, 1, static_cast<u32>(std::max(rows / 8, 1)));
				const bool useDepth = (ctx.depthTest || ctx.depthWrite) && ctx.depth.validDepth();
				m_workers.run(bands, [&](u32 band, u32) {
					tScratch& s = scratch();
					shader::tWave& wave = s.wave;
					tClip clip = ctx.clip;
					clip.y0 = ctx.clip.y0 + static_cast<i32>(static_cast<i64>(rows) * band / bands);
					clip.y1 = ctx.clip.y0 + static_cast<i32>(static_cast<i64>(rows) * (band + 1) / bands);
					if (clip.y0 >= clip.y1)
						return;
					struct tPlane { double at0, ddx, ddy; double at(double x, double y) const { return at0 + ddx * x + ddy * y; } };
					tPlane planes[1 + shader::MaxVaryings];		// z, then the varyings
					i32 px[shader::WaveLanes], py[shader::WaveLanes];
					u32 pz[shader::WaveLanes];
					auto flush = [&](void) {
						if (wave.lanes == 0)
							return;
						std::memset(wave.out, 0, sizeof(u32) * 4 * shader::WaveLanes);
						if (!shader::run(*fs, fb, wave, s.registers))
							budget = true;
						for (u32 l = 0; l < wave.lanes; l++)
						{
							if (wave.discarded & (1ull << l))
								continue;
							if (useDepth && ctx.depthWrite)
							{
								u8* d = ctx.depth.row(py[l]) + static_cast<size_t>(px[l]) * 2;
								d[0] = static_cast<u8>(pz[l] >> 8);
								d[1] = static_cast<u8>(pz[l]);
							}
							const u32 color = (c8(as_float(wave.out[3][l])) << 24) | (c8(as_float(wave.out[0][l])) << 16) | (c8(as_float(wave.out[1][l])) << 8) | c8(as_float(wave.out[2][l]));
							u8* p = ctx.target.row(py[l]) + static_cast<size_t>(px[l]) * 4;
							put32(p, ctx.blend ? blendOver(color, get32(p)) : color);
						}
						wave.lanes = 0;
					};
					wave.lanes = 0;
					for (u32 t = 0; t < triangles; t++)
					{
						const u32 base = (t / perInstance) * used + (t % perInstance) * 3;
						const float* c[3] = { &out[static_cast<size_t>(base) * stride], &out[static_cast<size_t>(base + 1) * stride], &out[static_cast<size_t>(base + 2) * stride] };
						const double xs[3] = { c[0][0], c[1][0], c[2][0] }, ys[3] = { c[0][1], c[1][1], c[2][1] };
						const double ymin = std::min({ ys[0], ys[1], ys[2] }), ymax = std::max({ ys[0], ys[1], ys[2] });
						if (!(ymax >= clip.y0 && ymin <= clip.y1))
							continue;
						const double det = (xs[1] - xs[0]) * (ys[2] - ys[0]) - (xs[2] - xs[0]) * (ys[1] - ys[0]);
						if (det == 0 || !std::isfinite(det))
							continue;
						for (u32 k = 0; k <= varyings; k++)
						{
							const u32 slot = k == 0 ? 2 : 2 + k;		// z, then varying k - 1
							const double a0 = c[0][slot], a1 = c[1][slot], a2 = c[2][slot];
							const double ddx = ((a1 - a0) * (ys[2] - ys[0]) - (a2 - a0) * (ys[1] - ys[0])) / det;
							const double ddy = ((a2 - a0) * (xs[1] - xs[0]) - (a1 - a0) * (xs[2] - xs[0])) / det;
							planes[k] = { a0 - ddx * xs[0] - ddy * ys[0], ddx, ddy };
						}
						triangleSpans(clip, xs, ys, [&](i32 row, i32 x0, i32 xe) {
							const double cy = row + 0.5;
							for (i32 x = x0; x < xe; x++)
							{
								const double cx = x + 0.5;
								const double zf = std::clamp(planes[0].at(cx, cy), 0.0, 65535.0);
								const u32 z = static_cast<u32>(zf + 0.5);
								if (useDepth)
								{
									if (row >= ctx.depth.height || x >= ctx.depth.width)
										continue;
									const u8* d = ctx.depth.row(row) + static_cast<size_t>(x) * 2;
									if (ctx.depthTest && z > ((static_cast<u32>(d[0]) << 8) | d[1]))
										continue;
								}
								const u32 l = wave.lanes++;
								px[l] = x; py[l] = row; pz[l] = z;
								wave.sys[shader::eSys::FragX][l] = as_bits(static_cast<float>(cx));
								wave.sys[shader::eSys::FragY][l] = as_bits(static_cast<float>(cy));
								wave.sys[shader::eSys::FragZ][l] = as_bits(static_cast<float>(zf));
								for (u32 k = 0; k < varyings; k++)
									wave.in[k][l] = as_bits(static_cast<float>(planes[k + 1].at(cx, cy)));
								if (wave.lanes == shader::WaveLanes)
									flush();
							}
						});
						flush();		// (a wave never has two triangles: they may share pixels)
					}
				});
				if (budget)
					fail(tErrors::ShaderBudget);
			}
		}
	}
}
