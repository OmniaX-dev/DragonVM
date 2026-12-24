#include "ShaderAsm.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <sstream>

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
					// How an instruction's operands are written.
					enum class eForm
					{
						None,			// endif
						D,				// d
						DA,				// d, a
						DAB,			// d, a, b
						DABC,			// d, a, b, c
						DImm,			// d, imm
						DSys,			// d, system value
						Ldc,			// d, imm [, a]
						Mem,			// d, bN, a [, imm]
						Atom,			// d, bN, a, c
						Img,			// d, sN, a
						Tex,			// d, sN, a, sampler words
						TexSize,		// d, sN
						Cond,			// a
						OptCond,		// [a]
						In,				// d, imm
						Out,			// imm, a
					};
					struct tOpInfo { const char* name; std::uint8_t op; eForm form; int dRegs; int aRegs; };
					const tOpInfo OPS[] = {
						{ "nop", eOp::Nop, eForm::None, 0, 0 }, { "mov", eOp::Mov, eForm::DA, 1, 1 }, { "movi", eOp::Movi, eForm::DImm, 1, 0 },
						{ "sel", eOp::Sel, eForm::DABC, 1, 1 }, { "sys", eOp::Sys, eForm::DSys, 1, 0 }, { "ldc", eOp::Ldc, eForm::Ldc, 1, 1 },
						{ "iadd", eOp::Iadd, eForm::DAB, 1, 1 }, { "isub", eOp::Isub, eForm::DAB, 1, 1 }, { "imul", eOp::Imul, eForm::DAB, 1, 1 },
						{ "idiv", eOp::Idiv, eForm::DAB, 1, 1 }, { "udiv", eOp::Udiv, eForm::DAB, 1, 1 }, { "irem", eOp::Irem, eForm::DAB, 1, 1 },
						{ "urem", eOp::Urem, eForm::DAB, 1, 1 }, { "and", eOp::And, eForm::DAB, 1, 1 }, { "or", eOp::Or, eForm::DAB, 1, 1 },
						{ "xor", eOp::Xor, eForm::DAB, 1, 1 }, { "shl", eOp::Shl, eForm::DAB, 1, 1 }, { "shr", eOp::Shr, eForm::DAB, 1, 1 },
						{ "sar", eOp::Sar, eForm::DAB, 1, 1 }, { "imin", eOp::Imin, eForm::DAB, 1, 1 }, { "imax", eOp::Imax, eForm::DAB, 1, 1 },
						{ "umin", eOp::Umin, eForm::DAB, 1, 1 }, { "umax", eOp::Umax, eForm::DAB, 1, 1 }, { "ineg", eOp::Ineg, eForm::DA, 1, 1 },
						{ "not", eOp::Not, eForm::DA, 1, 1 }, { "iabs", eOp::Iabs, eForm::DA, 1, 1 },
						{ "ieq", eOp::Ieq, eForm::DAB, 1, 1 }, { "ine", eOp::Ine, eForm::DAB, 1, 1 }, { "ilt", eOp::Ilt, eForm::DAB, 1, 1 },
						{ "ile", eOp::Ile, eForm::DAB, 1, 1 }, { "ult", eOp::Ult, eForm::DAB, 1, 1 }, { "ule", eOp::Ule, eForm::DAB, 1, 1 },
						{ "feq", eOp::Feq, eForm::DAB, 1, 1 }, { "fne", eOp::Fne, eForm::DAB, 1, 1 }, { "flt", eOp::Flt, eForm::DAB, 1, 1 },
						{ "fle", eOp::Fle, eForm::DAB, 1, 1 },
						{ "fadd", eOp::Fadd, eForm::DAB, 1, 1 }, { "fsub", eOp::Fsub, eForm::DAB, 1, 1 }, { "fmul", eOp::Fmul, eForm::DAB, 1, 1 },
						{ "fdiv", eOp::Fdiv, eForm::DAB, 1, 1 }, { "fmad", eOp::Fmad, eForm::DABC, 1, 1 }, { "fmin", eOp::Fmin, eForm::DAB, 1, 1 },
						{ "fmax", eOp::Fmax, eForm::DAB, 1, 1 }, { "fneg", eOp::Fneg, eForm::DA, 1, 1 }, { "fabs", eOp::Fabs, eForm::DA, 1, 1 },
						{ "ffloor", eOp::Ffloor, eForm::DA, 1, 1 }, { "fceil", eOp::Fceil, eForm::DA, 1, 1 }, { "ffract", eOp::Ffract, eForm::DA, 1, 1 },
						{ "fsqrt", eOp::Fsqrt, eForm::DA, 1, 1 }, { "frsq", eOp::Frsq, eForm::DA, 1, 1 }, { "fsin", eOp::Fsin, eForm::DA, 1, 1 },
						{ "fcos", eOp::Fcos, eForm::DA, 1, 1 }, { "fexp2", eOp::Fexp2, eForm::DA, 1, 1 }, { "flog2", eOp::Flog2, eForm::DA, 1, 1 },
						{ "fpow", eOp::Fpow, eForm::DAB, 1, 1 }, { "fatan2", eOp::Fatan2, eForm::DAB, 1, 1 }, { "fround", eOp::Fround, eForm::DA, 1, 1 },
						{ "ftrunc", eOp::Ftrunc, eForm::DA, 1, 1 }, { "fmod", eOp::Fmod, eForm::DAB, 1, 1 },
						{ "itof", eOp::Itof, eForm::DA, 1, 1 }, { "utof", eOp::Utof, eForm::DA, 1, 1 }, { "ftoi", eOp::Ftoi, eForm::DA, 1, 1 },
						{ "ftou", eOp::Ftou, eForm::DA, 1, 1 }, { "pack", eOp::Pack, eForm::DA, 1, 4 }, { "unpack", eOp::Unpack, eForm::DA, 4, 1 },
						{ "ld", eOp::Ld, eForm::Mem, 1, 1 }, { "st", eOp::St, eForm::Mem, 1, 1 }, { "atomadd", eOp::Atomadd, eForm::Atom, 1, 1 },
						{ "imgld", eOp::Imgld, eForm::Img, 1, 2 }, { "imgst", eOp::Imgst, eForm::Img, 1, 2 }, { "tex", eOp::Tex, eForm::Tex, 4, 2 },
						{ "texsize", eOp::Texsize, eForm::TexSize, 2, 0 },
						{ "if", eOp::If, eForm::Cond, 0, 1 }, { "else", eOp::Else, eForm::None, 0, 0 }, { "endif", eOp::Endif, eForm::None, 0, 0 },
						{ "loop", eOp::Loop, eForm::None, 0, 0 }, { "endloop", eOp::Endloop, eForm::None, 0, 0 },
						{ "break", eOp::Break, eForm::OptCond, 0, 1 }, { "cont", eOp::Cont, eForm::OptCond, 0, 1 },
						{ "ret", eOp::Ret, eForm::OptCond, 0, 1 }, { "discard", eOp::Discard, eForm::OptCond, 0, 1 },
						{ "in", eOp::In, eForm::In, 1, 0 }, { "out", eOp::Out, eForm::Out, 0, 1 },
					};
					const char* SYS[eSys::Count] = { "global.x", "global.y", "global.z", "group.x", "group.y", "group.z", "local.x", "local.y", "local.z",
													 "groups.x", "groups.y", "groups.z", "vertex", "instance", "frag.x", "frag.y", "frag.z" };

					const tOpInfo* find_op(const std::string& name)
					{
						for (const auto& o : OPS)
							if (name == o.name)
								return &o;
						return nullptr;
					}
					const tOpInfo* find_op(std::uint8_t op)
					{
						for (const auto& o : OPS)
							if (o.op == op)
								return &o;
						return nullptr;
					}
					std::string lower(std::string s)
					{
						for (char& c : s)
							c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
						return s;
					}
					std::string trim(const std::string& s)
					{
						size_t a = 0, b = s.size();
						while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) a++;
						while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) b--;
						return s.substr(a, b - a);
					}
					// "r12" → 12; false if not a register.
					bool parse_reg(const std::string& t, std::uint32_t& out)
					{
						if (t.size() < 2 || (t[0] != 'r' && t[0] != 'R'))
							return false;
						char* end = nullptr;
						const unsigned long v = std::strtoul(t.c_str() + 1, &end, 10);
						if (*end != 0 || v >= MaxRegisters)
							return false;
						out = static_cast<std::uint32_t>(v);
						return true;
					}
					// "b3" / "s3" → 3.
					bool parse_slot(const std::string& t, char kind, std::uint32_t& out)
					{
						if (t.size() < 2 || std::tolower(static_cast<unsigned char>(t[0])) != kind)
							return false;
						char* end = nullptr;
						const unsigned long v = std::strtoul(t.c_str() + 1, &end, 10);
						if (*end != 0 || v > 255)
							return false;
						out = static_cast<std::uint32_t>(v);
						return true;
					}
					bool parse_imm(const std::string& t, std::uint32_t& out)
					{
						if (t.empty())
							return false;
						const bool isFloat = t.find('.') != std::string::npos || ((t.find('e') != std::string::npos || t.find('E') != std::string::npos) && t.find("0x") == std::string::npos);
						char* end = nullptr;
						if (isFloat)
						{
							std::string s = t;
							if (!s.empty() && (s.back() == 'f' || s.back() == 'F'))
								s.pop_back();
							const float v = std::strtof(s.c_str(), &end);
							if (*end != 0)
								return false;
							out = std::bit_cast<std::uint32_t>(v);
							return true;
						}
						const long long v = std::strtoll(t.c_str(), &end, 0);
						if (*end != 0 || v < INT32_MIN || v > static_cast<long long>(UINT32_MAX))
							return false;
						out = static_cast<std::uint32_t>(v);
						return true;
					}
					bool parse_sampler(const std::vector<std::string>& words, std::uint32_t& out)
					{
						out = 0;
						for (const auto& w0 : words)
						{
							const std::string w = lower(w0);
							if (w == "nearest") out &= ~1u;
							else if (w == "bilinear") out |= 1u;
							else if (w == "clamp") out &= ~0x1Eu;
							else if (w == "repeat") out = (out & ~0x1Eu) | (1u << 1) | (1u << 3);
							else if (w == "mirror") out = (out & ~0x1Eu) | (2u << 1) | (2u << 3);
							else if (w == "repeatu") out = (out & ~0x06u) | (1u << 1);
							else if (w == "repeatv") out = (out & ~0x18u) | (1u << 3);
							else if (w == "mirroru") out = (out & ~0x06u) | (2u << 1);
							else if (w == "mirrorv") out = (out & ~0x18u) | (2u << 3);
							else return false;
						}
						return true;
					}
				}

				const char* opName(std::uint8_t op)
				{
					const tOpInfo* o = find_op(op);
					return o ? o->name : "";
				}

				tAsmResult assemble(const std::string& source)
				{
					tAsmResult r;
					std::uint32_t kind = eKind::Compute, group[3] = { 1, 1, 1 }, varyings = 0, registers = 0, used = 0;
					bool kindSet = false;
					std::vector<std::uint32_t> code;
					std::istringstream in(source);
					std::string line;
					int number = 0;
					auto fail = [&](const std::string& why) { r.ok = false; r.error = "line " + std::to_string(number) + ": " + why; return r; };
					while (std::getline(in, line))
					{
						number++;
						for (const char* c : { ";", "#", "//" })
						{
							const size_t at = line.find(c);
							if (at != std::string::npos)
								line = line.substr(0, at);
						}
						line = trim(line);
						if (line.empty())
							continue;
						// The mnemonic, then operands split by commas (a sampler's words by spaces).
						size_t space = 0;
						while (space < line.size() && !std::isspace(static_cast<unsigned char>(line[space])))
							space++;
						const std::string name = lower(line.substr(0, space));
						std::vector<std::string> ops;
						{
							std::string rest = trim(line.substr(space)), cur;
							for (char c : rest)
							{
								if (c == ',') { ops.push_back(trim(cur)); cur.clear(); }
								else cur += c;
							}
							if (!trim(cur).empty() || !ops.empty())
								ops.push_back(trim(cur));
						}
						if (name[0] == '.')
						{
							std::istringstream args(line.substr(space));
							if (name == ".compute")
							{
								kind = eKind::Compute;
								group[0] = group[1] = group[2] = 1;
								for (int i = 0; i < 3 && (args >> group[i]); i++) {}
								kindSet = true;
							}
							else if (name == ".vertex" || name == ".fragment")
							{
								kind = name == ".vertex" ? eKind::Vertex : eKind::Fragment;
								varyings = 0;
								args >> varyings;
								if (varyings > MaxVaryings)
									return fail("at most 16 varyings");
								kindSet = true;
							}
							else if (name == ".registers")
							{
								if (!(args >> registers) || registers == 0 || registers > MaxRegisters)
									return fail(".registers: 1 to 256");
							}
							else
								return fail("unknown directive " + name);
							continue;
						}
						const tOpInfo* op = find_op(name);
						if (op == nullptr)
							return fail("unknown instruction '" + name + "'");
						std::uint32_t d = 0, a = 0, b = 0, imm = 0;
						auto need = [&](size_t n) { return ops.size() == n; };
						auto reg = [&](size_t i, std::uint32_t& out, int span) {
							if (i >= ops.size() || !parse_reg(ops[i], out))
								return false;
							used = std::max<std::uint32_t>(used, out + static_cast<std::uint32_t>(span));
							return true;
						};
						bool ok = true;
						switch (op->form)
						{
							case eForm::None: ok = ops.empty(); break;
							case eForm::D: ok = need(1) && reg(0, d, op->dRegs); break;
							case eForm::DA: ok = need(2) && reg(0, d, op->dRegs) && reg(1, a, op->aRegs); break;
							case eForm::DAB: ok = need(3) && reg(0, d, 1) && reg(1, a, 1) && reg(2, b, 1); break;
							case eForm::DABC: ok = need(4) && reg(0, d, 1) && reg(1, a, 1) && reg(2, b, 1) && reg(3, imm, 1); break;
							case eForm::DImm: ok = need(2) && reg(0, d, 1) && parse_imm(ops[1], imm); break;
							case eForm::DSys:
							{
								ok = need(2) && reg(0, d, 1);
								const std::string v = ok ? lower(ops[1]) : "";
								ok = false;
								for (std::uint32_t i = 0; i < eSys::Count; i++)
									if (v == SYS[i]) { imm = i; ok = true; }
								if (!ok && need(2))
									return fail("unknown system value '" + ops[1] + "'");
								break;
							}
							case eForm::Ldc:
								ok = (need(2) || need(3)) && reg(0, d, 1) && parse_imm(ops[1], imm);
								if (ok && ops.size() == 3) { ok = reg(2, a, 1); b = 1; }
								break;
							case eForm::Mem:
								ok = (need(3) || need(4)) && reg(0, d, 1) && parse_slot(ops[1], 'b', b) && reg(2, a, 1) && (ops.size() == 3 || parse_imm(ops[3], imm));
								break;
							case eForm::Atom: ok = need(4) && reg(0, d, 1) && parse_slot(ops[1], 'b', b) && reg(2, a, 1) && reg(3, imm, 1); break;
							case eForm::Img: ok = need(3) && reg(0, d, 1) && parse_slot(ops[1], 's', b) && reg(2, a, 2); break;
							case eForm::Tex:
							{
								ok = (need(3) || need(4)) && reg(0, d, 4) && parse_slot(ops[1], 's', b) && reg(2, a, 2);
								if (ok && ops.size() == 4)
								{
									std::istringstream ws(ops[3]);
									std::vector<std::string> words;
									for (std::string w; ws >> w;)
										words.push_back(w);
									if (!parse_sampler(words, imm))
										return fail("unknown sampler '" + ops[3] + "'");
								}
								break;
							}
							case eForm::TexSize: ok = need(2) && reg(0, d, 2) && parse_slot(ops[1], 's', b); break;
							case eForm::Cond: ok = need(1) && reg(0, a, 1); break;
							case eForm::OptCond:
								if (ops.empty())
									imm = 1;
								else
									ok = need(1) && reg(0, a, 1);
								break;
							case eForm::In: ok = need(2) && reg(0, d, 1) && parse_imm(ops[1], imm); break;
							case eForm::Out: ok = need(2) && parse_imm(ops[0], imm) && reg(1, a, 1); break;
						}
						if (!ok)
							return fail("bad operands for " + name);
						code.push_back(encode(op->op, static_cast<std::uint8_t>(d), static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(b)));
						code.push_back(imm);
					}
					if (!kindSet)
					{
						number = 0;
						return fail("no .compute, .vertex or .fragment");
					}
					if (registers == 0)
						registers = std::max<std::uint32_t>(used, 1);
					else if (used > registers)
					{
						number = 0;
						return fail("the code uses more registers than .registers");
					}
					r.words = { Magic, kind | (registers << 8), static_cast<std::uint32_t>(code.size() / 2),
								kind == eKind::Compute ? (group[0] | (group[1] << 16)) : 0u,
								kind == eKind::Compute ? group[2] : (varyings << 16), 0, 0, 0 };
					r.words.insert(r.words.end(), code.begin(), code.end());
					r.ok = true;
					return r;
				}

				std::string disassemble(const std::vector<std::uint32_t>& words)
				{
					if (words.size() < HeaderWords || words[0] != Magic)
						return "";
					std::ostringstream out;
					const std::uint32_t kind = words[1] & 0xFF, count = words[2];
					if (kind == eKind::Compute)
						out << ".compute " << (words[3] & 0xFFFF) << " " << (words[3] >> 16) << " " << (words[4] & 0xFFFF) << "\n";
					else
						out << (kind == eKind::Vertex ? ".vertex " : ".fragment ") << ((words[4] >> 16) & 0xFF) << "\n";
					out << ".registers " << ((words[1] >> 8) & 0x1FF) << "\n";
					for (std::uint32_t i = 0; i < count && HeaderWords + i * 2 + 1 < words.size(); i++)
					{
						const std::uint32_t w0 = words[HeaderWords + i * 2], imm = words[HeaderWords + i * 2 + 1];
						const std::uint32_t d = (w0 >> 16) & 0xFF, a = (w0 >> 8) & 0xFF, b = w0 & 0xFF;
						const tOpInfo* op = find_op(static_cast<std::uint8_t>(w0 >> 24));
						if (op == nullptr)
						{
							out << "    ; unknown " << (w0 >> 24) << "\n";
							continue;
						}
						out << "    " << op->name;
						auto R = [](std::uint32_t n) { return "r" + std::to_string(n); };
						switch (op->form)
						{
							case eForm::None: break;
							case eForm::D: out << " " << R(d); break;
							case eForm::DA: out << " " << R(d) << ", " << R(a); break;
							case eForm::DAB: out << " " << R(d) << ", " << R(a) << ", " << R(b); break;
							case eForm::DABC: out << " " << R(d) << ", " << R(a) << ", " << R(b) << ", " << R(imm & 0xFF); break;
							case eForm::DImm: out << " " << R(d) << ", " << imm; break;
							case eForm::DSys: out << " " << R(d) << ", " << (imm < eSys::Count ? SYS[imm] : "?"); break;
							case eForm::Ldc: out << " " << R(d) << ", " << imm; if (b & 1) out << ", " << R(a); break;
							case eForm::Mem: out << " " << R(d) << ", b" << b << ", " << R(a) << ", " << imm; break;
							case eForm::Atom: out << " " << R(d) << ", b" << b << ", " << R(a) << ", " << R(imm & 0xFF); break;
							case eForm::Img: out << " " << R(d) << ", s" << b << ", " << R(a); break;
							case eForm::Tex:
								out << " " << R(d) << ", s" << b << ", " << R(a) << ", " << ((imm & 1) ? "bilinear" : "nearest");
								for (int axis = 0; axis < 2; axis++)
								{
									const std::uint32_t w = (imm >> (axis == 0 ? 1 : 3)) & 3;
									out << (w == 1 ? (axis == 0 ? " repeatu" : " repeatv") : (w == 2 ? (axis == 0 ? " mirroru" : " mirrorv") : ""));
								}
								break;
							case eForm::TexSize: out << " " << R(d) << ", s" << b; break;
							case eForm::Cond: out << " " << R(a); break;
							case eForm::OptCond: if ((imm & 1) == 0) out << " " << R(a); break;
							case eForm::In: out << " " << R(d) << ", " << imm; break;
							case eForm::Out: out << " " << imm << ", " << R(a); break;
						}
						out << "\n";
					}
					return out.str();
				}
			}
		}
	}
}
