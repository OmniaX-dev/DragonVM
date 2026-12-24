#include "Shader.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <mutex>

namespace dragon
{
	namespace hw
	{
		namespace gpu
		{
			namespace shader
			{
				namespace
				{
					inline u32 get32(const u8* p) { return (static_cast<u32>(p[0]) << 24) | (static_cast<u32>(p[1]) << 16) | (static_cast<u32>(p[2]) << 8) | static_cast<u32>(p[3]); }
					inline void put32(u8* p, u32 v) { p[0] = static_cast<u8>(v >> 24); p[1] = static_cast<u8>(v >> 16); p[2] = static_cast<u8>(v >> 8); p[3] = static_cast<u8>(v); }
					inline float f(u32 v) { return std::bit_cast<float>(v); }
					inline u32 u(float v) { return std::bit_cast<u32>(v); }

					// What an instruction's fields are: registers to check, how many after them.
					struct tShape
					{
						bool known { false };
						int d { -1 }, a { -1 }, b { -1 };		// -1: not a register; else the registers used from it (1, 2 or 4)
						bool cInImm { false };					// c (imm bits 0-7) is a register
					};
					tShape shape(std::uint8_t op)
					{
						using namespace eOp;
						tShape s;
						s.known = true;
						switch (op)
						{
							case Nop: case Else: case Endif: case Loop: case Endloop: break;
							case Mov: case Ineg: case Not: case Iabs: case Fneg: case Fabs: case Ffloor: case Fceil: case Ffract:
							case Fsqrt: case Frsq: case Fsin: case Fcos: case Fexp2: case Flog2: case Fround: case Ftrunc:
							case Itof: case Utof: case Ftoi: case Ftou:
								s.d = 1; s.a = 1; break;
							case Movi: case Sys: case In: s.d = 1; break;
							case Ldc: s.d = 1; s.a = 1; break;
							case Sel: s.d = 1; s.a = 1; s.b = 1; s.cInImm = true; break;
							case Fmad: s.d = 1; s.a = 1; s.b = 1; s.cInImm = true; break;
							case Iadd: case Isub: case Imul: case Idiv: case Udiv: case Irem: case Urem: case And: case Or: case Xor:
							case Shl: case Shr: case Sar: case Imin: case Imax: case Umin: case Umax:
							case Ieq: case Ine: case Ilt: case Ile: case Ult: case Ule: case Feq: case Fne: case Flt: case Fle:
							case Fadd: case Fsub: case Fmul: case Fdiv: case Fmin: case Fmax: case Fpow: case Fatan2: case Fmod:
								s.d = 1; s.a = 1; s.b = 1; break;
							case Pack: s.d = 1; s.a = 4; break;
							case Unpack: s.d = 4; s.a = 1; break;
							case Ld: case St: s.d = 1; s.a = 1; break;
							case Atomadd: s.d = 1; s.a = 1; s.cInImm = true; break;
							case Imgld: case Imgst: s.d = 1; s.a = 2; break;
							case Tex: s.d = 4; s.a = 2; break;
							case Texsize: s.d = 2; break;
							case If: case Break: case Cont: case Ret: case Discard: s.a = 1; break;
							case Out: s.a = 1; break;
							default: s.known = false; break;
						}
						return s;
					}
					void add_slot(std::vector<u32>& v, u32 slot)
					{
						if (std::find(v.begin(), v.end(), slot) == v.end())
							v.push_back(slot);
					}
				}

				bool decode(const u8* bytes, u32 words, tProgram& out, std::string& error)
				{
					out = {};
					if (bytes == nullptr || words < HeaderWords)
					{
						error = "shorter than its header";
						return false;
					}
					if (get32(bytes) != Magic)
					{
						error = "not a shader (magic)";
						return false;
					}
					const u32 w1 = get32(bytes + 4), count = get32(bytes + 8), w3 = get32(bytes + 12), w4 = get32(bytes + 16);
					out.kind = static_cast<std::uint8_t>(w1 & 0xFF);
					out.registers = (w1 >> 8) & 0x1FF;
					if (out.kind > eKind::Fragment)
					{
						error = "an unknown kind";
						return false;
					}
					if (out.registers == 0 || out.registers > MaxRegisters)
					{
						error = "registers: 1 to 256";
						return false;
					}
					if (count > MaxInstructions || static_cast<std::uint64_t>(count) * 2 + HeaderWords > words)
					{
						error = "more instructions than words";
						return false;
					}
					if (out.kind == eKind::Compute)
					{
						out.group[0] = std::max<u32>(w3 & 0xFFFF, 1);
						out.group[1] = std::max<u32>(w3 >> 16, 1);
						out.group[2] = std::max<u32>(w4 & 0xFFFF, 1);
						if (static_cast<std::uint64_t>(out.group[0]) * out.group[1] * out.group[2] > MaxGroupLanes)
						{
							error = "a group of more than 1024 lanes";
							return false;
						}
					}
					else
					{
						out.varyings = (w4 >> 16) & 0xFF;
						if (out.varyings > MaxVaryings)
						{
							error = "more than 16 varyings";
							return false;
						}
					}
					out.code.resize(count);
					std::vector<u32> stack;			// the open ifs and loops (their indexes)
					auto inLoop = [&](void) { for (u32 i : stack) if (out.code[i].op == eOp::Loop) return true; return false; };
					for (u32 i = 0; i < count; i++)
					{
						const u8* p = bytes + (HeaderWords + i * 2) * 4;
						const u32 w0 = get32(p);
						tInstr& in = out.code[i];
						in.op = static_cast<std::uint8_t>(w0 >> 24);
						in.d = static_cast<std::uint8_t>(w0 >> 16);
						in.a = static_cast<std::uint8_t>(w0 >> 8);
						in.b = static_cast<std::uint8_t>(w0);
						in.imm = get32(p + 4);
						const tShape s = shape(in.op);
						auto bad = [&](const char* why) { error = std::string(why) + " (instruction " + std::to_string(i) + ")"; return false; };
						if (!s.known)
							return bad("an unknown instruction");
						if ((s.d > 0 && in.d + s.d > out.registers) || (s.a > 0 && in.a + s.a > out.registers) || (s.b > 0 && in.b + s.b > out.registers) || (s.cInImm && (in.imm & 0xFF) >= out.registers))
							return bad("a register past the shader's");
						using namespace eOp;
						switch (in.op)
						{
							case If:
							case Loop:
								if (stack.size() >= MaxDepth)
									return bad("ifs and loops more than 32 deep");
								stack.push_back(i);
								break;
							case Else:
								if (stack.empty() || out.code[stack.back()].op != If || out.code[stack.back()].jump != 0)
									return bad("else without its if");
								out.code[stack.back()].jump = i;
								break;
							case Endif:
							{
								if (stack.empty() || out.code[stack.back()].op != If)
									return bad("endif without its if");
								tInstr& opener = out.code[stack.back()];
								if (opener.jump != 0)
									out.code[opener.jump].jump = i;		// (else: to here)
								else
									opener.jump = i;
								stack.pop_back();
								break;
							}
							case Endloop:
								if (stack.empty() || out.code[stack.back()].op != Loop)
									return bad("endloop without its loop");
								out.code[stack.back()].jump = i;
								in.jump = stack.back();
								stack.pop_back();
								break;
							case Break:
							case Cont:
								if (!inLoop())
									return bad("break or continue outside a loop");
								break;
							case Sys:
								if (in.imm >= eSys::Count)
									return bad("an unknown system value");
								break;
							case In:
								if (out.kind != eKind::Fragment || in.imm >= out.varyings)
									return bad("in: a fragment shader's varying");
								break;
							case Out:
								if (out.kind == eKind::Compute || in.imm >= (out.kind == eKind::Vertex ? 3 + out.varyings : 4))
									return bad("out: a vertex shader's position or varying, a fragment shader's color");
								break;
							case Discard:
								if (out.kind != eKind::Fragment)
									return bad("discard outside a fragment shader");
								break;
							case Ld: add_slot(out.bufferReads, in.b); break;
							case St: add_slot(out.bufferWrites, in.b); break;
							case Atomadd: add_slot(out.bufferReads, in.b); add_slot(out.bufferWrites, in.b); break;
							case Imgld: add_slot(out.imageReads, in.b); break;
							case Imgst: add_slot(out.imageWrites, in.b); break;
							case Tex: add_slot(out.textures, in.b); break;
							case Texsize: add_slot(out.textures, in.b); break;
							default: break;
						}
					}
					if (!stack.empty())
					{
						error = "an if or a loop that isn't closed";
						return false;
					}
					return true;
				}

				bool run(const tProgram& program, const tBindings& bindings, tWave& wave, std::vector<u32>& registers)
				{
					using namespace eOp;
					using u64 = std::uint64_t;
					const u32 lanes = std::min<u32>(wave.lanes, WaveLanes);
					if (lanes == 0)
						return true;
					registers.assign(static_cast<size_t>(program.registers) * WaveLanes, 0);
					u32* R = registers.data();
					auto reg = [R](u32 r) { return R + static_cast<size_t>(r) * WaveLanes; };
					const u64 all = lanes == 64 ? ~0ull : ((1ull << lanes) - 1);
					u64 mask = all, exited = 0;
					wave.discarded = 0;
					struct tLevel { bool loop; u64 saved, taken, brk, cont; };
					tLevel stack[MaxDepth];
					u32 depth = 0;
					auto loopLevel = [&](void) -> tLevel* { for (u32 k = depth; k > 0; k--) if (stack[k - 1].loop) return &stack[k - 1]; return nullptr; };
					std::uint64_t budget = Budget;
					const u32 n = static_cast<u32>(program.code.size());
#define LANES for (u64 m_ = mask; m_ != 0; m_ &= m_ - 1) if (const u32 l = static_cast<u32>(std::countr_zero(m_)); true)
#define UNARY(expr) { u32* D = reg(in.d); const u32* A = reg(in.a); LANES { const u32 a = A[l]; (void)a; D[l] = (expr); } break; }
#define BINARY(expr) { u32* D = reg(in.d); const u32* A = reg(in.a); const u32* B = reg(in.b); LANES { const u32 a = A[l], b = B[l]; D[l] = (expr); } break; }
					for (u32 pc = 0; pc < n; pc++)
					{
						if (budget-- == 0)
							return false;
						const tInstr& in = program.code[pc];
						switch (in.op)
						{
							case Nop: break;
							case Mov: UNARY(a)
							case Movi: { u32* D = reg(in.d); LANES D[l] = in.imm; break; }
							case Sel: { u32* D = reg(in.d); const u32* A = reg(in.a); const u32* B = reg(in.b); const u32* C = reg(in.imm & 0xFF); LANES D[l] = C[l] != 0 ? A[l] : B[l]; break; }
							case Sys: { u32* D = reg(in.d); const u32* S = wave.sys[in.imm]; LANES D[l] = S[l]; break; }
							case Ldc:
							{
								u32* D = reg(in.d); const u32* A = reg(in.a);
								LANES
								{
									const std::uint64_t i = static_cast<std::uint64_t>(in.imm) + ((in.b & 1) ? A[l] : 0);
									D[l] = i < bindings.constantCount ? bindings.constants[i] : 0;
								}
								break;
							}
							case Iadd: BINARY(a + b)
							case Isub: BINARY(a - b)
							case Imul: BINARY(a * b)
							case Idiv: BINARY(b == 0 ? 0u : (static_cast<i32>(a) == INT32_MIN && static_cast<i32>(b) == -1 ? a : static_cast<u32>(static_cast<i32>(a) / static_cast<i32>(b))))
							case Udiv: BINARY(b == 0 ? 0u : a / b)
							case Irem: BINARY(b == 0 ? 0u : (static_cast<i32>(b) == -1 ? 0u : static_cast<u32>(static_cast<i32>(a) % static_cast<i32>(b))))
							case Urem: BINARY(b == 0 ? 0u : a % b)
							case And: BINARY(a & b)
							case Or: BINARY(a | b)
							case Xor: BINARY(a ^ b)
							case Shl: BINARY(a << (b & 31))
							case Shr: BINARY(a >> (b & 31))
							case Sar: BINARY(static_cast<u32>(static_cast<i32>(a) >> (b & 31)))
							case Imin: BINARY(static_cast<i32>(a) < static_cast<i32>(b) ? a : b)
							case Imax: BINARY(static_cast<i32>(a) > static_cast<i32>(b) ? a : b)
							case Umin: BINARY(std::min(a, b))
							case Umax: BINARY(std::max(a, b))
							case Ineg: UNARY(0u - a)
							case Not: UNARY(~a)
							case Iabs: UNARY(static_cast<i32>(a) < 0 ? 0u - a : a)
							case Ieq: BINARY(a == b ? 1u : 0u)
							case Ine: BINARY(a != b ? 1u : 0u)
							case Ilt: BINARY(static_cast<i32>(a) < static_cast<i32>(b) ? 1u : 0u)
							case Ile: BINARY(static_cast<i32>(a) <= static_cast<i32>(b) ? 1u : 0u)
							case Ult: BINARY(a < b ? 1u : 0u)
							case Ule: BINARY(a <= b ? 1u : 0u)
							case Feq: BINARY(f(a) == f(b) ? 1u : 0u)
							case Fne: BINARY(f(a) != f(b) ? 1u : 0u)
							case Flt: BINARY(f(a) < f(b) ? 1u : 0u)
							case Fle: BINARY(f(a) <= f(b) ? 1u : 0u)
							case Fadd: BINARY(u(f(a) + f(b)))
							case Fsub: BINARY(u(f(a) - f(b)))
							case Fmul: BINARY(u(f(a) * f(b)))
							case Fdiv: BINARY(u(f(a) / f(b)))
							case Fmad: { u32* D = reg(in.d); const u32* A = reg(in.a); const u32* B = reg(in.b); const u32* C = reg(in.imm & 0xFF); LANES D[l] = u(f(A[l]) * f(B[l]) + f(C[l])); break; }
							case Fmin: BINARY(u(std::fmin(f(a), f(b))))
							case Fmax: BINARY(u(std::fmax(f(a), f(b))))
							case Fneg: UNARY(a ^ 0x80000000u)
							case Fabs: UNARY(a & 0x7FFFFFFFu)
							case Ffloor: UNARY(u(std::floor(f(a))))
							case Fceil: UNARY(u(std::ceil(f(a))))
							case Ffract: UNARY(u(f(a) - std::floor(f(a))))
							case Fsqrt: UNARY(u(std::sqrt(f(a))))
							case Frsq: UNARY(u(1.0f / std::sqrt(f(a))))
							case Fsin: UNARY(u(std::sin(f(a))))
							case Fcos: UNARY(u(std::cos(f(a))))
							case Fexp2: UNARY(u(std::exp2(f(a))))
							case Flog2: UNARY(u(std::log2(f(a))))
							case Fpow: BINARY(u(std::pow(f(a), f(b))))
							case Fatan2: BINARY(u(std::atan2(f(a), f(b))))
							case Fround: UNARY(u(std::round(f(a))))
							case Ftrunc: UNARY(u(std::trunc(f(a))))
							case Fmod: BINARY(u(f(a) - f(b) * std::floor(f(a) / f(b))))
							case Itof: UNARY(u(static_cast<float>(static_cast<i32>(a))))
							case Utof: UNARY(u(static_cast<float>(a)))
							case Ftoi: UNARY(std::isnan(f(a)) ? 0u : static_cast<u32>(static_cast<i32>(std::clamp(static_cast<double>(f(a)), -2147483648.0, 2147483647.0))))
							case Ftou: UNARY(std::isnan(f(a)) ? 0u : static_cast<u32>(std::clamp(static_cast<double>(f(a)), 0.0, 4294967295.0)))
							case Pack:
							{
								u32* D = reg(in.d); const u32* Cr = reg(in.a); const u32* Cg = reg(in.a + 1); const u32* Cb = reg(in.a + 2); const u32* Ca = reg(in.a + 3);
								auto c8 = [](u32 v) { const float x = f(v); return std::isnan(x) ? 0u : static_cast<u32>(std::clamp(x, 0.0f, 1.0f) * 255.0f + 0.5f); };
								LANES D[l] = (c8(Ca[l]) << 24) | (c8(Cr[l]) << 16) | (c8(Cg[l]) << 8) | c8(Cb[l]);
								break;
							}
							case Unpack:
							{
								const u32* A = reg(in.a); u32* Dr = reg(in.d); u32* Dg = reg(in.d + 1); u32* Db = reg(in.d + 2); u32* Da = reg(in.d + 3);
								LANES
								{
									const u32 c = A[l];
									Dr[l] = u(((c >> 16) & 0xFF) / 255.0f); Dg[l] = u(((c >> 8) & 0xFF) / 255.0f);
									Db[l] = u((c & 0xFF) / 255.0f); Da[l] = u((c >> 24) / 255.0f);
								}
								break;
							}
							case Ld:
							case St:
							case Atomadd:
							{
								const tBuffer* buf = in.b < bindings.buffers.size() ? &bindings.buffers[in.b] : nullptr;
								u32* D = reg(in.d); const u32* A = reg(in.a);
								const u32* C = reg(in.imm & 0xFF);
								LANES
								{
									const std::uint64_t at = static_cast<std::uint64_t>(A[l]) + (in.op == Atomadd ? 0 : in.imm);
									const bool ok = buf != nullptr && buf->base != nullptr && at % 4 == 0 && at + 4 <= buf->bytes;
									if (in.op == Ld)
										D[l] = ok ? get32(buf->base + at) : 0;
									else if (in.op == St)
									{
										if (ok && buf->writable)
											put32(buf->base + at, D[l]);
									}
									else if (ok && buf->writable && reinterpret_cast<std::uintptr_t>(buf->base + at) % 4 != 0)
									{
										// (a buffer that isn't at a multiple of 4: the host's atomics need one)
										static std::mutex unaligned;
										std::lock_guard<std::mutex> lock(unaligned);
										const u32 old = get32(buf->base + at);
										put32(buf->base + at, old + C[l]);
										D[l] = old;
									}
									else if (ok && buf->writable)
									{
										u32* word = reinterpret_cast<u32*>(buf->base + at);
										u32 old = __atomic_load_n(word, __ATOMIC_RELAXED);
										for (;;)
										{
											const u32 value = std::byteswap(std::byteswap(old) + C[l]);
											if (__atomic_compare_exchange_n(word, &old, value, true, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
												break;
										}
										D[l] = std::byteswap(old);
									}
									else
										D[l] = 0;
								}
								break;
							}
							case Imgld:
							case Imgst:
							{
								const tImage* img = in.b < bindings.images.size() ? &bindings.images[in.b] : nullptr;
								const tSurface* s = (img != nullptr && img->surface.base != nullptr) ? &img->surface : nullptr;
								u32* D = reg(in.d); const u32* X = reg(in.a); const u32* Y = reg(in.a + 1);
								LANES
								{
									const i32 x = static_cast<i32>(X[l]), y = static_cast<i32>(Y[l]);
									const bool inside = s != nullptr && x >= 0 && y >= 0 && x < s->width && y < s->height;
									if (in.op == Imgld)
									{
										if (!inside)
											D[l] = 0;
										else
										{
											const u8* p = s->row(y) + static_cast<size_t>(x) * bytesPerPixel(s->format);
											D[l] = s->format == eFormat::ARGB32 ? get32(p) : p[0];
										}
									}
									else if (inside && img->writable)
									{
										u8* p = s->row(y) + static_cast<size_t>(x) * bytesPerPixel(s->format);
										if (s->format == eFormat::ARGB32)
											put32(p, D[l]);
										else
											p[0] = static_cast<u8>(D[l]);
									}
								}
								break;
							}
							case Tex:
							{
								const tImage* img = in.b < bindings.images.size() ? &bindings.images[in.b] : nullptr;
								const tSurface* s = (img != nullptr && img->surface.base != nullptr) ? &img->surface : nullptr;
								const tSampler sampler = tSampler::from(in.imm & eSampler::Mask);
								const u32* U = reg(in.a); const u32* V = reg(in.a + 1);
								u32* Dr = reg(in.d); u32* Dg = reg(in.d + 1); u32* Db = reg(in.d + 2); u32* Da = reg(in.d + 3);
								LANES
								{
									const u32 c = s == nullptr ? 0 : sample(*s, bindings.palette, static_cast<double>(f(U[l])) * s->width, static_cast<double>(f(V[l])) * s->height, sampler);
									Dr[l] = u(((c >> 16) & 0xFF) / 255.0f); Dg[l] = u(((c >> 8) & 0xFF) / 255.0f);
									Db[l] = u((c & 0xFF) / 255.0f); Da[l] = u((c >> 24) / 255.0f);
								}
								break;
							}
							case Texsize:
							{
								const tImage* img = in.b < bindings.images.size() ? &bindings.images[in.b] : nullptr;
								const bool there = img != nullptr && img->surface.base != nullptr;
								u32* W = reg(in.d); u32* H = reg(in.d + 1);
								LANES { W[l] = there ? static_cast<u32>(img->surface.width) : 0; H[l] = there ? static_cast<u32>(img->surface.height) : 0; }
								break;
							}
							case In: { u32* D = reg(in.d); const u32* S = wave.in[in.imm]; LANES D[l] = S[l]; break; }
							case Out: { const u32* A = reg(in.a); u32* O = wave.out[in.imm]; LANES O[l] = A[l]; break; }
							// ---- Control ----
							case If:
							{
								const u32* A = reg(in.a);
								u64 taken = 0;
								LANES if (A[l] != 0) taken |= 1ull << l;
								stack[depth++] = { false, mask, taken, 0, 0 };
								mask = taken;
								if (mask == 0)
									pc = in.jump - 1;		// (the else or the endif runs next)
								break;
							}
							case Else:
							{
								tLevel& lv = stack[depth - 1];
								mask = lv.saved & ~lv.taken & ~exited;
								if (mask == 0)
									pc = in.jump - 1;
								break;
							}
							case Endif:
							{
								const tLevel lv = stack[--depth];
								mask = lv.saved & ~exited;
								if (tLevel* loop = loopLevel())
									mask &= ~(loop->brk | loop->cont);
								break;
							}
							case Loop:
								stack[depth++] = { true, mask, 0, 0, 0 };
								if (mask == 0)
									pc = in.jump - 1;
								break;
							case Endloop:
							{
								tLevel& lv = stack[depth - 1];
								const u64 again = lv.saved & ~lv.brk & ~exited;
								if (again != 0)
								{
									lv.cont = 0;
									mask = again;
									pc = in.jump;		// (the loop's next instruction next)
								}
								else
								{
									mask = lv.saved & ~exited;
									depth--;
								}
								break;
							}
							case Break:
							case Cont:
							case Ret:
							case Discard:
							{
								u64 lanesHit = 0;
								if (in.imm & 1)
									lanesHit = mask;
								else
								{
									const u32* A = reg(in.a);
									LANES if (A[l] != 0) lanesHit |= 1ull << l;
								}
								mask &= ~lanesHit;
								if (in.op == Break) loopLevel()->brk |= lanesHit;
								else if (in.op == Cont) loopLevel()->cont |= lanesHit;
								else
								{
									exited |= lanesHit;
									if (in.op == Discard)
										wave.discarded |= lanesHit;
								}
								break;
							}
							default:
								break;
						}
					}
#undef LANES
#undef UNARY
#undef BINARY
					return true;
				}
			}
		}
	}
}
