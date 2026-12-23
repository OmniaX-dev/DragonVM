#include "AsmState.hpp"
#include "../tools/GlobalData.hpp"
#include "../hardware/CPUExtensions.hpp"

#include <ostd/math/MathUtils.hpp>
#include <algorithm>
#include <bit>
#include <cstdlib>
#include <iostream>
#include <limits>

// The code section: its labels, then each instruction. The encoders give what the first dasm gave,
// and they call parseOperand and add their bytes in its order: a label used before it is defined
// gets the place of its address where the code is when parseOperand sees it (that is where its
// address is written in the end), even where that isn't where the address goes (omov's third
// operand: the old dasm's choice, kept so that the binaries don't change).

namespace dragon
{
	namespace code
	{
		namespace assembly
		{
			namespace
			{
				using namespace text;
				using Op = Operand;

				// What the assembly needs of the CPU extensions (Assembler::cpuExtensions).
				struct Extensions
				{
					bool alu = false;
					bool mov = false;
					bool fpu = false;
					bool sys = false;
				};
				Extensions g_ext;
				// The data symbols are all $ and [A-Za-z0-9_.] (dsc's are): see replaceSymbols.
				bool g_simpleSymbols = true;

				std::vector<u8>& code(void) { return state().code; }
				void push(u8 byte) { state().code.push_back(byte); }
				void pushHalf(i32 half)
				{
					const u16 h = cast<u16>(half);
					push(cast<u8>((h >> 8) & 0xFF));
					push(cast<u8>(h & 0xFF));
				}
				void pushWord(i32 word)
				{
					// Words are 32 bits, big endian.
					const u32 w = cast<u32>(word);
					push(cast<u8>((w >> 24) & 0xFF));
					push(cast<u8>((w >> 16) & 0xFF));
					push(cast<u8>((w >> 8) & 0xFF));
					push(cast<u8>(w & 0xFF));
				}
				// The opcode of the instruction being encoded, `back` bytes before the end of the code.
				void setBack(size_t back, u8 opcode) { code()[code().size() - back] = opcode; }

				std::string str(std::string_view s) { return std::string(s); }

				// Its mnemonic (small letters) and its operands: before and after the first space.
				struct Parts
				{
					std::string inst;
					std::string_view ops;
				};
				Parts split(std::string_view line)
				{
					const i32 space = indexOf(line, ' ');
					return { lowerCopy(trimmed(sub(line, 0, space))), trimmed(sub(line, cast<u32>(space + 1))) };
				}

				u8 parseRegister(std::string_view op)
				{
					const std::string reg = lowerCopy(trimmed(op));
					// R1..R20, and their halves R1L / R1H .. R20L / R20H.
					if (reg.size() >= 2 && reg[0] == 'r' && std::isdigit(cast<u8>(reg[1])))
					{
						std::string_view num = std::string_view(reg).substr(1);
						u8 view = data::Registers::ViewFull;
						if (endsWith(num, "l") || endsWith(num, "h"))
						{
							view = (endsWith(num, "l") ? data::Registers::ViewLow : data::Registers::ViewHigh);
							num.remove_suffix(1);
						}
						if (num.empty() || num.size() > 2 || !isInt(num) || startsWith(num, "0"))
							return data::Registers::Last;
						const i64 n = toInt(num);
						if (n < 1 || n > data::Registers::GeneralCount)
							return data::Registers::Last;
						return cast<u8>(data::Registers::general(cast<u8>(n)) | view);
					}
					if (reg == "acc") return data::Registers::ACC;
					if (reg == "fp") return data::Registers::FP;
					if (reg == "sp") return data::Registers::SP;
					if (reg == "ip") return data::Registers::IP;
					if (reg == "pp") return data::Registers::PP;
					if (reg == "rv") return data::Registers::RV;
					if (reg == "fl") return data::Registers::FL;
					return data::Registers::Last;
				}

				i32 solve(std::string_view expression)
				{
					return ostd::MathUtils::solveIntegerExpression(String(str(expression)));
				}

				Op parseOperand(std::string_view op, i32& out)
				{
					std::string_view text = op;
					bool derefReg = false;
					if (startsWith(text, "*"))
					{
						text = trimmed(text.substr(1));
						derefReg = true;
					}
					const u8 reg = parseRegister(text);
					if (reg != data::Registers::Last)
					{
						out = cast<i32>(reg);
						return derefReg ? Op::DerefRegister : Op::Register;
					}
					if (startsWith(text, "reg(") && endsWith(text, ")"))
					{
						const std::string_view number = trimmed(sub(text, 4, cast<i32>(text.size()) - 1));
						if (!isInt(number))
						{
							say("Invalid numeric value: " + str(number));
							return Op::Error;
						}
						const u8 n = cast<u8>(toInt(number));
						if (n >= data::Registers::Last)
						{
							say("Invalid Register: " + str(number));
							return Op::Error;
						}
						out = cast<i32>(n);
						return derefReg ? Op::DerefRegister : Op::Register;
					}
					if (derefReg)
					{
						say("Invalid Register Dereferencing: " + str(op));
						return Op::Error;
					}
					if (isInt(text))
					{
						out = cast<i32>(toInt(text));
						return Op::Immediate;
					}
					if (startsWith(text, "$"))
					{
						auto& labels = tables().labels;
						auto it = labels.find(str(text));
						if (it == labels.end())
						{
							say("Unknown symbol: " + str(text));
							return Op::Error;
						}
						if (it->second.address == 0x0000)
							it->second.references.push_back(cast<u32>(code().size()));
						out = cast<i32>(it->second.address);
						return Op::Label;
					}
					if (startsWith(text, "{") && endsWith(text, "}"))
					{
						out = solve(trimmed(sub(text, 1, cast<i32>(text.size()) - 1)));
						return Op::Immediate;
					}
					if (startsWith(text, "[") && endsWith(text, "]"))
					{
						text = trimmed(sub(text, 1, cast<i32>(text.size()) - 1));
						if (startsWith(text, "{") && endsWith(text, "}"))
						{
							out = solve(trimmed(sub(text, 1, cast<i32>(text.size()) - 1)));
							return Op::DerefMemory;
						}
						if (!isInt(text))
						{
							say("Invalid numeric value: " + str(text));
							return Op::Error;
						}
						out = cast<i32>(toInt(text));
						return Op::DerefMemory;
					}
					return Op::Error;
				}

				// The operands of a line (split at the commas, trimmed, the empty ones left out), read
				// one after the other: "" after the last one.
				struct Operands
				{
					std::vector<std::string_view> list;
					size_t next = 0;
					explicit Operands(std::string_view ops) { tokenize(ops, ',', list); }
					std::string_view take(void) { return nth(list, next++); }
					size_t count(void) const { return list.size(); }
				};

				[[noreturn]] void badOperand(std::string_view line, std::string_view ops, const char* required = "")
				{
					fail("Invalid operand type; " + str(line) + " (" + str(ops) + ")" + required);
				}

				bool parseFloatImmediate(std::string_view op, i32& outBits)
				{
					std::string text = trimmedCopy(op);
					if (text.empty())
						return false;
					if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
					{
						char* end = nullptr;
						const unsigned long long bits = std::strtoull(text.c_str() + 2, &end, 16);
						if (end == nullptr || *end != '\0' || bits > 0xFFFFFFFFull)
							return false;
						outBits = cast<i32>(cast<u32>(bits));
						return true;
					}
					if (text.size() > 1 && (text.back() == 'f' || text.back() == 'F') && text != "inf" && text != "-inf")
						text.pop_back();
					const std::string lower = lowerCopy(text);
					f32 value = 0.0f;
					if (lower == "inf" || lower == "+inf")
						value = std::numeric_limits<f32>::infinity();
					else if (lower == "-inf")
						value = -std::numeric_limits<f32>::infinity();
					else if (lower == "nan")
						value = std::numeric_limits<f32>::quiet_NaN();
					else
					{
						char* end = nullptr;
						value = std::strtof(text.c_str(), &end);
						if (end == text.c_str() || *end != '\0')
							return false;
					}
					outBits = std::bit_cast<i32>(value);
					return true;
				}

				// extsys (dragon2): cas, xchg, xadd, fence, pause, wfi, coreid. False: not one of them.
				bool parseSys(std::string_view line)
				{
					using X = hw::cpuext::ExtSys::OpCodes;
					struct Form { u8 code; std::vector<Op> operands; };
					static const std::unordered_map<std::string, Form> forms = {
						{ "cas", { X::cas_dreg_reg_reg, { Op::DerefRegister, Op::Register, Op::Register } } },
						{ "xchg", { X::xchg_dreg_reg, { Op::DerefRegister, Op::Register } } },
						{ "xadd", { X::xadd_dreg_reg, { Op::DerefRegister, Op::Register } } },
						{ "fence", { X::fence, { } } },
						{ "pause", { X::pause, { } } },
						{ "wfi", { X::wfi, { } } },
						{ "coreid", { X::coreid_reg, { Op::Register } } }
					};
					const std::string_view text = trimmed(line);
					const i32 space = indexOf(text, ' ');
					const std::string inst = lowerCopy(trimmed(space < 0 ? text : sub(text, 0, space)));
					auto it = forms.find(inst);
					if (it == forms.end())
						return false;
					if (!g_ext.sys)
						fail("extsys instruction (" + inst + ") detected, but the target is a dragon1 (it needs --arch dragon2): " + str(line));
					std::vector<std::string_view> operands;
					if (space >= 0)
						tokenize(sub(text, cast<u32>(space + 1)), ',', operands);
					if (operands.size() != it->second.operands.size())
						fail(inst + " needs " + std::to_string(it->second.operands.size()) + " operand(s): " + str(line));
					push(data::OpCodes::Ext04);
					push(it->second.code);
					for (size_t i = 0; i < operands.size(); i++)
					{
						i32 value = 0;
						if (parseOperand(operands[i], value) != it->second.operands[i])
							fail("Invalid operand type; " + str(line) + " (" + str(operands[i]) + ")  ->  " + (it->second.operands[i] == Op::DerefRegister ? "*register" : "register") + " required");
						push(cast<u8>(value));
					}
					return true;
				}

				bool parseFpu1Operand(std::string_view line, const std::string& inst, std::string_view op)
				{
					using F = hw::cpuext::ExtFpu::OpCodes;
					static const std::unordered_map<std::string, u8> ops = {
						{ "fneg", F::fneg_reg }, { "fabs", F::fabs_reg }, { "fsqrt", F::fsqrt_reg }, { "ffloor", F::ffloor_reg },
						{ "fceil", F::fceil_reg }, { "fround", F::fround_reg }, { "ftrunc", F::ftrunc_reg }, { "fsin", F::fsin_reg },
						{ "fcos", F::fcos_reg }, { "ftan", F::ftan_reg }, { "fexp", F::fexp_reg }, { "flog", F::flog_reg },
						{ "itof", F::itof_reg }, { "utof", F::utof_reg }, { "ftoi", F::ftoi_reg }, { "ftou", F::ftou_reg }
					};
					auto it = ops.find(inst);
					if (it == ops.end())
						return false;
					if (!g_ext.fpu)
						fail("ExtFpu instruction detected, but the extfpu extension is disabled: " + str(line));
					i32 reg = 0;
					if (parseOperand(op, reg) != Op::Register)
						fail("Invalid operand type; " + str(line) + " (" + str(op) + ")  ->  Register required");
					push(data::OpCodes::Ext03);
					push(it->second);
					push(cast<u8>(reg));
					return true;
				}

				bool parseFpu2Operand(std::string_view line, const std::string& inst, std::string_view op1, std::string_view op2)
				{
					using F = hw::cpuext::ExtFpu::OpCodes;
					// mnemonic -> (register form, immediate form)
					static const std::unordered_map<std::string, std::pair<u8, u8>> ops = {
						{ "fadd", { F::fadd_reg_in_reg, F::fadd_imm_in_reg } }, { "fsub", { F::fsub_reg_in_reg, F::fsub_imm_in_reg } },
						{ "fmul", { F::fmul_reg_in_reg, F::fmul_imm_in_reg } }, { "fdiv", { F::fdiv_reg_in_reg, F::fdiv_imm_in_reg } },
						{ "fmin", { F::fmin_reg_in_reg, F::fmin_imm_in_reg } }, { "fmax", { F::fmax_reg_in_reg, F::fmax_imm_in_reg } },
						{ "fpow", { F::fpow_reg_in_reg, F::fpow_imm_in_reg } }, { "fatan2", { F::fatan2_reg_in_reg, F::fatan2_imm_in_reg } },
						{ "feq", { F::feq_reg_reg, F::feq_reg_imm } }, { "flt", { F::flt_reg_reg, F::flt_reg_imm } },
						{ "fle", { F::fle_reg_reg, F::fle_reg_imm } }
					};
					auto it = ops.find(inst);
					if (it == ops.end())
						return false;
					if (!g_ext.fpu)
						fail("ExtFpu instruction detected, but the extfpu extension is disabled: " + str(line));
					i32 reg = 0;
					if (parseOperand(op1, reg) != Op::Register)
						fail("Invalid operand type; " + str(line) + " (" + str(op1) + ")  ->  Register required");
					i32 second = 0;
					push(data::OpCodes::Ext03);
					if (parseRegister(op2) != data::Registers::Last && parseOperand(op2, second) == Op::Register)
					{
						push(it->second.first);
						push(cast<u8>(reg));
						push(cast<u8>(second));
					}
					else if (parseFloatImmediate(op2, second))
					{
						push(it->second.second);
						push(cast<u8>(reg));
						pushWord(second);
					}
					else
						fail("Invalid operand type; " + str(line) + " (" + str(op2) + ")  ->  Register or float immediate required");
					return true;
				}

				// debug_print and debug_drx_load/unload always; the others only in debug mode.
				void parseDebugOperands(std::string_view line)
				{
					if (startsWithNoCase(line, "debug_print"))
					{
						// Always assembled (not only in debug mode): the string goes to the host's terminal.
						const std::string_view op = trimmed(sub(line, cast<u32>(indexOf(line, ' ') + 1)));
						i32 word = 0;
						push(0x00);
						const Op type = parseOperand(op, word);
						if (type == Op::Immediate || type == Op::Label)
						{
							setBack(1, data::OpCodes::DEBUG_PrintImm);
							pushWord(word);
						}
						else if (type == Op::Register)
						{
							setBack(1, data::OpCodes::DEBUG_PrintReg);
							push(cast<u8>(word));
						}
						else
							badOperand(line, op, "  ->  Register or Immediate (Label) required");
						return;
					}
					if (startsWithNoCase(line, "debug_drx_load") || startsWithNoCase(line, "debug_drx_unload"))
					{
						// Always assembled: they tell the debugger where a DRX program is (a no-op without one).
						const bool load = startsWithNoCase(line, "debug_drx_load");
						const std::string_view op = indexOf(line, ' ') > 0 ? trimmed(sub(line, cast<u32>(indexOf(line, ' ') + 1))) : std::string_view();
						i32 word = 0;
						if (parseOperand(op, word) != Op::Register)
							badOperand(line, op, "  ->  Register required");
						push(load ? data::OpCodes::DEBUG_DrxLoad : data::OpCodes::DEBUG_DrxUnload);
						push(cast<u8>(word));
						return;
					}
					if (!Assembler::debugMode)
						return;
					if (startsWithNoCase(line, "debug_break"))
						push(data::OpCodes::DEBUG_Break);
					else if (startsWithNoCase(line, "debug_ram_dump"))
						push(data::OpCodes::DEBUG_DumpRAM);
					else if (startsWithNoCase(line, "debug_profile_stop"))
						push(data::OpCodes::DEBUG_StopProfile);
					else if (startsWithNoCase(line, "debug_profile_start"))
					{
						const std::string_view ops = trimmed(sub(line, cast<u32>(indexOf(line, ' ') + 1)));
						Operands st(ops);
						i32 word1 = 0, word2 = 0;
						if (parseOperand(st.take(), word1) != Op::Immediate)
							fail("Invalid operand1 type; " + str(line) + " (" + str(ops) + ")");
						if (parseOperand(st.take(), word2) != Op::Immediate)
							fail("Invalid operand2 type; " + str(line) + " (" + str(ops) + ")");
						push(data::OpCodes::DEBUG_StartProfile);
						push(cast<u8>(word1));
						push(cast<u8>(word2));
					}
				}

				void parse0Operand(std::string_view line)
				{
					if (parseSys(line))
						return;
					if (startsWithNoCase(line, "nop"))
						push(data::OpCodes::NoOp);
					else if (startsWithNoCase(line, "ret"))
						push(data::OpCodes::Ret);
					else if (startsWithNoCase(line, "rti"))
						push(data::OpCodes::RetInt);
					else if (startsWithNoCase(line, "hlt"))
						push(data::OpCodes::Halt);
					else if (startsWithNoCase(line, "umode"))
					{
						// Supervisor mode -> user mode (privileged).
						push(data::OpCodes::ModeImm);
						push(0x00);
					}
				}

				void parse1Operand(std::string_view line)
				{
					const Parts p = split(line);
					const std::string& inst = p.inst;
					const std::string_view op = p.ops;
					i32 word = 0;
					if (parseSys(line))
						return;
					if (parseFpu1Operand(line, inst, op))
						return;
					if (inst == "notip")
					{
						if (!g_ext.alu)
							fail("ExtAlu instruction detected, please add '--extalu' flag to dasm.");
						push(data::OpCodes::Ext02);
						if (parseOperand(op, word) != Op::Register)
							badOperand(line, op, "  ->  Register required");
						push(hw::cpuext::ExtAlu::OpCodes::notip_reg);
						push(cast<u8>(word));
						return;
					}
					// One register: the opcode after the operand is parsed.
					static const std::unordered_map<std::string, u8> registerOps = {
						{ "inc", data::OpCodes::IncReg }, { "dec", data::OpCodes::DecReg }, { "arg", data::OpCodes::ArgReg },
						{ "pop", data::OpCodes::PopReg }, { "not", data::OpCodes::NotReg }, { "neg", data::OpCodes::NegReg },
						{ "negb", data::OpCodes::NegByteReg }
					};
					// One immediate (a byte).
					static const std::unordered_map<std::string, u8> flagOps = {
						{ "zflg", data::OpCodes::ZeroFlag }, { "sflg", data::OpCodes::SetFlag }, { "tflg", data::OpCodes::ToggleFlag }
					};
					if (auto it = registerOps.find(inst); it != registerOps.end())
					{
						if (parseOperand(op, word) != Op::Register)
							badOperand(line, op, "  ->  Register required");
						push(it->second);
						push(cast<u8>(word));
						return;
					}
					if (auto it = flagOps.find(inst); it != flagOps.end())
					{
						if (parseOperand(op, word) != Op::Immediate)
							badOperand(line, op, "  ->  Immediate required");
						push(it->second);
						push(cast<u8>(word));
						return;
					}
					if (inst == "push" || inst == "call")
					{
						const bool isPush = (inst == "push");
						push(0x00);
						const Op type = parseOperand(op, word);
						if (type == Op::Immediate || type == Op::Label)
						{
							setBack(1, isPush ? data::OpCodes::PushImm : data::OpCodes::CallImm);
							pushWord(word);
						}
						else if (type == Op::Register)
						{
							setBack(1, isPush ? data::OpCodes::PushReg : data::OpCodes::CallReg);
							push(cast<u8>(word));
						}
						else
							badOperand(line, op, isPush ? "  ->  Register or Immediate required" : "  ->  Register or Immediate (Label) required");
						return;
					}
					if (inst == "jmp")
					{
						push(data::OpCodes::Jmp);
						const Op type = parseOperand(op, word);
						if (type != Op::Label && type != Op::Immediate)
							badOperand(line, op, "  ->  Immediate (or label) required");
						pushWord(word);
						return;
					}
					if (inst == "int")
					{
						push(0x00);
						const Op type = parseOperand(op, word);
						if (type == Op::Immediate)
							setBack(1, data::OpCodes::IntImm);
						else if (type == Op::Register)
							setBack(1, data::OpCodes::IntReg);
						else
							badOperand(line, op, "  ->  Register or Immediate required");
						push(cast<u8>(word));
						return;
					}
					fail("Unknown instruction 1; " + str(line) + " (" + inst + ")");
				}

				// mov: the destination, then the source; the opcode goes in the first byte at the end.
				void parseMov(std::string_view line, std::string_view ops, Operands& st)
				{
					using O = data::OpCodes;
					const size_t at = code().size();
					push(0x00);
					i32 word1 = 0, word2 = 0;
					const Op type1 = parseOperand(st.take(), word1);
					if (type1 == Op::Register)
					{
						push(cast<u8>(word1));
						switch (parseOperand(st.take(), word2))
						{
							case Op::Immediate: case Op::Label: code()[at] = O::MovImmReg; pushWord(word2); break;
							case Op::Register: code()[at] = O::MovRegReg; push(cast<u8>(word2)); break;
							case Op::DerefMemory: code()[at] = O::MovMemReg; pushWord(word2); break;
							case Op::DerefRegister: code()[at] = O::MovDerefRegReg; push(cast<u8>(word2)); break;
							default: badOperand(line, ops);
						}
					}
					else if (type1 == Op::DerefMemory)
					{
						pushWord(word1);
						switch (parseOperand(st.take(), word2))
						{
							case Op::Register: code()[at] = O::MovRegMem; push(cast<u8>(word2)); break;
							case Op::DerefRegister: code()[at] = O::MovDerefRegMem; push(cast<u8>(word2)); break;
							case Op::Immediate: case Op::Label: code()[at] = O::MovImmMem; pushWord(word2); break;
							default: badOperand(line, ops);
						}
					}
					else if (type1 == Op::DerefRegister)
					{
						push(cast<u8>(word1));
						switch (parseOperand(st.take(), word2))
						{
							case Op::Register: code()[at] = O::MovRegDerefReg; push(cast<u8>(word2)); break;
							case Op::DerefMemory: code()[at] = O::MovMemDerefReg; pushWord(word2); break;
							case Op::Immediate: case Op::Label: code()[at] = O::MovImmDerefReg; pushWord(word2); break;
							case Op::DerefRegister: code()[at] = O::MovDerefRegDerefReg; push(cast<u8>(word2)); break;
							default: badOperand(line, ops);
						}
					}
					else
						badOperand(line, ops);
				}

				// movb and movw: as mov, with a byte or a half word immediate (no labels, no register to register).
				struct SmallMov
				{
					u8 immMem, derefRegMem, regMem;
					u8 regDerefReg, memDerefReg, immDerefReg, derefRegDerefReg;
					u8 immReg, memReg, derefRegReg;
					bool half;
				};
				void parseSmallMov(std::string_view line, std::string_view ops, Operands& st, const SmallMov& m)
				{
					const size_t at = code().size();
					push(0x00);
					i32 word1 = 0, word2 = 0;
					auto immediate = [&m](i32 value) { if (m.half) pushHalf(value); else push(cast<u8>(value)); };
					const Op type1 = parseOperand(st.take(), word1);
					if (type1 == Op::DerefMemory)
					{
						pushWord(word1);
						switch (parseOperand(st.take(), word2))
						{
							case Op::Immediate: code()[at] = m.immMem; immediate(word2); break;
							case Op::DerefRegister: code()[at] = m.derefRegMem; push(cast<u8>(word2)); break;
							case Op::Register: code()[at] = m.regMem; push(cast<u8>(word2)); break;
							default: badOperand(line, ops);
						}
					}
					else if (type1 == Op::DerefRegister)
					{
						push(cast<u8>(word1));
						switch (parseOperand(st.take(), word2))
						{
							case Op::Register: code()[at] = m.regDerefReg; push(cast<u8>(word2)); break;
							case Op::DerefMemory: code()[at] = m.memDerefReg; pushWord(word2); break;
							case Op::Immediate: code()[at] = m.immDerefReg; immediate(word2); break;
							case Op::DerefRegister: code()[at] = m.derefRegDerefReg; push(cast<u8>(word2)); break;
							default: badOperand(line, ops);
						}
					}
					else if (type1 == Op::Register)
					{
						push(cast<u8>(word1));
						switch (parseOperand(st.take(), word2))
						{
							case Op::Immediate: code()[at] = m.immReg; immediate(word2); break;
							case Op::DerefMemory: code()[at] = m.memReg; pushWord(word2); break;
							case Op::DerefRegister: code()[at] = m.derefRegReg; push(cast<u8>(word2)); break;
							default: badOperand(line, ops);
						}
					}
					else
						badOperand(line, ops);
				}

				void parse2Operand(std::string_view line)
				{
					using O = data::OpCodes;
					using A = hw::cpuext::ExtAlu::OpCodes;
					const Parts p = split(line);
					const std::string& inst = p.inst;
					const std::string_view ops = p.ops;
					i32 word = 0;
					if (parseSys(line))
						return;
					Operands st(ops);
					if (parseFpu2Operand(line, inst, nth(st.list, 0), nth(st.list, 1)))
						return;

					// extalu: <register>, <immediate or register>  (immediate form, register form)
					static const std::unordered_map<std::string, std::pair<u8, u8>> ipOps = {
						{ "addip", { A::addip_imm_in_reg, A::addip_reg_in_reg } }, { "subip", { A::subip_imm_in_reg, A::subip_reg_in_reg } },
						{ "mulip", { A::mulip_imm_in_reg, A::mulip_reg_in_reg } }, { "divip", { A::divip_imm_in_reg, A::divip_reg_in_reg } },
						{ "addipu", { A::addipu_imm_in_reg, A::addipu_reg_in_reg } }, { "subipu", { A::subipu_imm_in_reg, A::subipu_reg_in_reg } },
						{ "mulipu", { A::mulipu_imm_in_reg, A::mulipu_reg_in_reg } }, { "divipu", { A::divipu_imm_in_reg, A::divipu_reg_in_reg } },
						{ "orip", { A::orip_imm_in_reg, A::orip_reg_in_reg } }, { "andip", { A::andip_imm_in_reg, A::andip_reg_in_reg } },
						{ "xorip", { A::xorip_imm_in_reg, A::xorip_reg_in_reg } }
					};
					if (auto it = ipOps.find(inst); it != ipOps.end() || (!g_ext.alu && inst == "notip"))
					{
						if (!g_ext.alu)
							fail("ExtAlu instruction detected, please add '--extalu' flag to dasm.");
						push(O::Ext02);
						const size_t at = code().size();
						push(0x00);
						if (parseOperand(st.take(), word) != Op::Register)
							badOperand(line, ops, "  ->  Register required");
						push(cast<u8>(word));
						const Op type = parseOperand(st.take(), word);
						if (type == Op::Immediate)
						{
							code()[at] = it->second.first;
							pushWord(word);
						}
						else if (type == Op::Register)
						{
							code()[at] = it->second.second;
							push(cast<u8>(word));
						}
						else
							badOperand(line, ops, "  ->  Immediate or register required");
						return;
					}

					if (inst == "mov")
						return parseMov(line, ops, st);
					if (inst == "movb")
						return parseSmallMov(line, ops, st, { O::MovByteImmMem, O::MovByteDerefRegMem, O::MovByteRegMem,
							O::MovByteRegDerefReg, O::MovByteMemDerefReg, O::MovByteImmDerefReg, O::MovByteDerefRegDerefReg,
							O::MovByteImmReg, O::MovByteMemReg, O::MovByteDerefRegReg, false });
					if (inst == "movw")
						return parseSmallMov(line, ops, st, { O::MovWordImmMem, O::MovWordDerefRegMem, O::MovWordRegMem,
							O::MovWordRegDerefReg, O::MovWordMemDerefReg, O::MovWordImmDerefReg, O::MovWordDerefRegDerefReg,
							O::MovWordImmReg, O::MovWordMemReg, O::MovWordDerefRegReg, true });

					// <register>, <immediate or register>: the opcode first (immediate form, register form).
					static const std::unordered_map<std::string, std::pair<u8, u8>> aluOps = {
						{ "add", { O::AddImmReg, O::AddRegReg } }, { "sub", { O::SubImmReg, O::SubRegReg } },
						{ "mul", { O::MulImmReg, O::MulRegReg } }, { "div", { O::DivImmReg, O::DivRegReg } }
					};
					if (auto it = aluOps.find(inst); it != aluOps.end())
					{
						const size_t at = code().size();
						push(0x00);
						if (parseOperand(st.take(), word) != Op::Register)
							badOperand(line, ops, "  ->  Register required");
						push(cast<u8>(word));
						const Op type = parseOperand(st.take(), word);
						if (type == Op::Immediate)
						{
							code()[at] = it->second.first;
							pushWord(word);
						}
						else if (type == Op::Register)
						{
							code()[at] = it->second.second;
							push(cast<u8>(word));
						}
						else
							badOperand(line, ops, "  ->  Immediate or register required");
						return;
					}
					// <register>, <immediate or register>: the register last.
					static const std::unordered_map<std::string, std::pair<u8, u8>> bitOps = {
						{ "lsh", { O::LShiftRegImm, O::LShiftRegReg } }, { "rsh", { O::RShiftRegImm, O::RShiftRegReg } },
						{ "and", { O::AndRegImm, O::AndRegReg } }, { "or", { O::OrRegImm, O::OrRegReg } }, { "xor", { O::XorRegImm, O::XorRegReg } }
					};
					if (auto it = bitOps.find(inst); it != bitOps.end())
					{
						if (parseOperand(st.take(), word) != Op::Register)
							badOperand(line, ops, "  ->  Register required");
						const u8 reg = cast<u8>(word);
						const Op type = parseOperand(st.take(), word);
						if (type == Op::Immediate)
						{
							push(it->second.first);
							pushWord(word);
						}
						else if (type == Op::Register)
						{
							push(it->second.second);
							push(cast<u8>(word));
						}
						else
							badOperand(line, ops, "  ->  Register or immediate required");
						push(reg);
						return;
					}
					// <address>, <immediate or register>
					static const std::unordered_map<std::string, std::pair<u8, u8>> jumpOps = {
						{ "jeq", { O::JmpEqImm, O::JmpEqReg } }, { "jne", { O::JmpNotEqImm, O::JmpNotEqReg } },
						{ "jgr", { O::JmpGrImm, O::JmpGrReg } }, { "jls", { O::JmpLessImm, O::JmpLessReg } },
						{ "jge", { O::JmpGeImm, O::JmpGeReg } }, { "jle", { O::JmpLeImm, O::JmpLeReg } },
						{ "jgru", { O::JmpGrUImm, O::JmpGrUReg } }, { "jlsu", { O::JmpLessUImm, O::JmpLessUReg } },
						{ "jgeu", { O::JmpGeUImm, O::JmpGeUReg } }, { "jleu", { O::JmpLeUImm, O::JmpLeUReg } }
					};
					if (auto it = jumpOps.find(inst); it != jumpOps.end())
					{
						const size_t at = code().size();
						push(0x00);
						Op type = parseOperand(st.take(), word);
						if (type != Op::Immediate && type != Op::Label)
						{
							std::cout << cast<int>(type) << "\n";
							badOperand(line, ops, "  ->  Immediate (or label) required");
						}
						pushWord(word);
						type = parseOperand(st.take(), word);
						if (type == Op::Immediate)
						{
							code()[at] = it->second.first;
							pushWord(word);
						}
						else if (type == Op::Register)
						{
							code()[at] = it->second.second;
							push(cast<u8>(word));
						}
						else
							fail("Invalid operand type: " + str(line) + " (" + str(ops) + ")  ->  Immediate or register required");
						return;
					}
					fail("Unknown instruction 2: " + str(line) + " (" + inst + ")");
				}

				// omov / omovb / omovw (extmov): a value at a dereferenced register or an address, plus
				// an offset. The value is an immediate (of the move's size) or a dereferenced register.
				struct OffsetStore
				{
					u8 immDregW, dregDregW, immDregB, dregDregB, immDregR, dregDregR;
					u8 immMemW, immMemB, immMemR;
					u8 immSize;		// 4, 1 or 2
				};
				// movo / movbo / movwo: a register (or a dereferenced one) gets a value from memory plus an offset.
				struct OffsetLoad
				{
					u8 memRegW, dregRegW, memRegB, dregRegB, memRegR, dregRegR;
					u8 dregDregW, dregDregB, dregDregR;
				};

				// "dword <n>" / "word <n>": a 32-bit offset.
				std::string_view offsetOperand(std::string_view op, bool& wordOffset)
				{
					wordOffset = false;
					if (startsWith(op, "dword") || startsWith(op, "word"))
					{
						op = trimmed(op.substr(startsWith(op, "dword") ? 5 : 4));
						wordOffset = true;
					}
					return op;
				}

				void parseOffsetStore(std::string_view line, std::string_view ops, Operands& st, const OffsetStore& m)
				{
					u16 back = 1;		// how far the opcode is from the end
					i32 word1 = 0, word2 = 0, word3 = 0;
					push(data::OpCodes::Ext01);
					push(0x00);
					if (st.count() != 3)
						fail("Invalid operand number; " + str(line) + "3  ->  3 required");
					const Op type1 = parseOperand(st.take(), word1);
					const bool dreg = (type1 == Op::DerefRegister);
					if (!dreg && type1 != Op::DerefMemory)
						badOperand(line, ops, "  ->  DerefRegister or Pointer required");
					if (dreg)
					{
						push(cast<u8>(word1));
						back++;
					}
					else
					{
						pushWord(word1);
						back += data::WordSize;
					}
					const Op type2 = parseOperand(st.take(), word2);
					bool wordOffset = false;
					const std::string_view op3 = offsetOperand(st.take(), wordOffset);
					const Op type3 = parseOperand(op3, word3);
					if (type2 == Op::Immediate || type2 == Op::Label)
					{
						if (m.immSize == 4) pushWord(word2);
						else if (m.immSize == 2) pushHalf(word2);
						else push(cast<u8>(word2));
						back += m.immSize;
					}
					else if (dreg && type2 == Op::DerefRegister)
					{
						push(cast<u8>(word2));
						back++;
					}
					else
						badOperand(line, ops);
					const bool imm = (type2 != Op::DerefRegister);
					switch (type3)
					{
						case Op::Immediate:
						case Op::Label:
							if (wordOffset)
							{
								setBack(back, dreg ? (imm ? m.immDregW : m.dregDregW) : m.immMemW);
								pushWord(word3);
							}
							else
							{
								setBack(back, dreg ? (imm ? m.immDregB : m.dregDregB) : m.immMemB);
								push(cast<u8>(word3));
							}
						break;
						case Op::Register:
							setBack(back, dreg ? (imm ? m.immDregR : m.dregDregR) : m.immMemR);
							push(cast<u8>(word3));
						break;
						default:
							badOperand(line, ops);
					}
				}

				void parseOffsetLoad(std::string_view line, std::string_view ops, Operands& st, const OffsetLoad& m)
				{
					u16 back = 1;
					i32 word1 = 0, word2 = 0, word3 = 0;
					push(data::OpCodes::Ext01);
					push(0x00);
					if (st.count() != 3)
						fail("Invalid operand number; " + str(line) + "3  ->  3 required");
					const Op type1 = parseOperand(st.take(), word1);
					const bool reg = (type1 == Op::Register);
					if (!reg && type1 != Op::DerefRegister)
						badOperand(line, ops, "  ->  DerefRegister or Pointer required");
					push(cast<u8>(word1));
					back++;
					const Op type2 = parseOperand(st.take(), word2);
					bool wordOffset = false;
					const std::string_view op3 = offsetOperand(st.take(), wordOffset);
					const Op type3 = parseOperand(op3, word3);
					if (reg && type2 == Op::DerefMemory)
					{
						pushWord(word2);
						back += data::WordSize;
					}
					else if (type2 == Op::DerefRegister)
					{
						push(cast<u8>(word2));
						back++;
					}
					else
						badOperand(line, ops);
					const bool mem = (type2 == Op::DerefMemory);
					switch (type3)
					{
						case Op::Immediate:
						case Op::Label:
							if (wordOffset)
							{
								setBack(back, reg ? (mem ? m.memRegW : m.dregRegW) : m.dregDregW);
								pushWord(word3);
							}
							else
							{
								setBack(back, reg ? (mem ? m.memRegB : m.dregRegB) : m.dregDregB);
								push(cast<u8>(word3));
							}
						break;
						case Op::Register:
							setBack(back, reg ? (mem ? m.memRegR : m.dregRegR) : m.dregDregR);
							push(cast<u8>(word3));
						break;
						default:
							badOperand(line, ops);
					}
				}

				void parse3Operand(std::string_view line)
				{
					using M = hw::cpuext::ExtMov::OpCodes;
					const Parts p = split(line);
					const std::string& inst = p.inst;
					const std::string_view ops = p.ops;
					if (parseSys(line))
						return;
					const bool omov = (inst == "omov" || inst == "omovw" || inst == "omovb");
					if (g_ext.mov && omov)
					{
						// omov* *dreg, reg, offset: a register's value at dreg + offset.
						Operands pt(ops);
						if (pt.count() == 3)
						{
							i32 w1 = 0, w2 = 0, w3 = 0;
							const std::string_view s1 = pt.take(), s2 = pt.take();
							if (parseOperand(s1, w1) == Op::DerefRegister && parseOperand(s2, w2) == Op::Register)
							{
								bool wordOffset = false;
								const std::string_view s3 = offsetOperand(pt.take(), wordOffset);
								const u8 first = (inst == "omov") ? M::wreg_in_dreg_immoffw : (inst == "omovw" ? M::hreg_in_dreg_immoffw : M::breg_in_dreg_immoffw);
								const Op t3 = parseOperand(s3, w3);
								push(data::OpCodes::Ext01);
								if (t3 == Op::Immediate)
								{
									push(wordOffset ? first : cast<u8>(first + 2));
									push(cast<u8>(w1));
									push(cast<u8>(w2));
									if (wordOffset)
										pushWord(w3);
									else
										push(cast<u8>(w3));
								}
								else if (t3 == Op::Register)
								{
									push(cast<u8>(first + 1));
									push(cast<u8>(w1));
									push(cast<u8>(w2));
									push(cast<u8>(w3));
								}
								else
									badOperand(line, ops, "  ->  the offset must be an immediate or a register");
								return;
							}
						}
					}
					const bool movo = (inst == "movo" || inst == "movbo" || inst == "movwo");
					if (g_ext.mov)
					{
						Operands st(ops);
						if (inst == "omov")
							parseOffsetStore(line, ops, st, { M::wimm_in_dreg_immoffw, M::wdreg_in_dreg_immoffw, M::wimm_in_dreg_immoffb, M::wdreg_in_dreg_immoffb,
								M::wimm_in_dreg_regoff, M::wdreg_in_dreg_regoff, M::wimm_in_mem_immoffw, M::wimm_in_mem_immoffb, M::wimm_in_mem_regoff, 4 });
						else if (inst == "omovb")
							parseOffsetStore(line, ops, st, { M::bimm_in_dreg_immoffw, M::bdreg_in_dreg_immoffw, M::bimm_in_dreg_immoffb, M::bdreg_in_dreg_immoffb,
								M::bimm_in_dreg_regoff, M::bdreg_in_dreg_regoff, M::bimm_in_mem_immoffw, M::bimm_in_mem_immoffb, M::bimm_in_mem_regoff, 1 });
						else if (inst == "omovw")
							parseOffsetStore(line, ops, st, { M::himm_in_dreg_immoffw, M::hdreg_in_dreg_immoffw, M::himm_in_dreg_immoffb, M::hdreg_in_dreg_immoffb,
								M::himm_in_dreg_regoff, M::hdreg_in_dreg_regoff, M::himm_in_mem_immoffw, M::himm_in_mem_immoffb, M::himm_in_mem_regoff, 2 });
						else if (inst == "movo")
							parseOffsetLoad(line, ops, st, { M::wmem_immoffw_in_reg, M::wdreg_immoffw_in_reg, M::wmem_immoffb_in_reg, M::wdreg_immoffb_in_reg,
								M::wmem_regoff_in_reg, M::wdreg_regoff_in_reg, M::wdreg_immoffw_in_dreg, M::wdreg_immoffb_in_dreg, M::wdreg_regoff_in_dreg });
						else if (inst == "movbo")
							parseOffsetLoad(line, ops, st, { M::bmem_immoffw_in_reg, M::bdreg_immoffw_in_reg, M::bmem_immoffb_in_reg, M::bdreg_immoffb_in_reg,
								M::bmem_regoff_in_reg, M::bdreg_regoff_in_reg, M::bdreg_immoffw_in_dreg, M::bdreg_immoffb_in_dreg, M::bdreg_regoff_in_dreg });
						else if (inst == "movwo")
							parseOffsetLoad(line, ops, st, { M::hmem_immoffw_in_reg, M::hdreg_immoffw_in_reg, M::hmem_immoffb_in_reg, M::hdreg_immoffb_in_reg,
								M::hmem_regoff_in_reg, M::hdreg_regoff_in_reg, M::hdreg_immoffw_in_dreg, M::hdreg_immoffb_in_dreg, M::hdreg_regoff_in_dreg });
						return;		// (anything else with 3 operands: nothing, as before)
					}
					if (omov || movo)
						fail("ExtMov instruction detected, please add '--extmov' flag to dasm.");
				}

				bool isNameChar(char c) { return std::isalnum(cast<unsigned char>(c)) || c == '_' || c == '.'; }
				bool isWordChar(char c) { return std::isalnum(cast<unsigned char>(c)) || c == '_'; }

				// What the first dasm did: for each data symbol (in the table's order), each "$name" not
				// followed by '.' or a letter, digit or '_' becomes its address.
				void replaceSymbolsInOrder(std::string& line)
				{
					for (auto& [name, symbol] : tables().symbols)
					{
						if (!g_simpleSymbols)
						{
							const String regex = "\\" + String(name).new_regexReplace("\\.", "\\.") + "(?!\\.)(?!\\w)";
							line = String(line).regexReplace(regex, String::getHexStr(symbol.address, true, 4), false).cpp_str();
							continue;
						}
						size_t at = 0;
						while ((at = line.find(name, at)) != std::string::npos)
						{
							const size_t end = at + name.size();
							if (end < line.size() && (line[end] == '.' || isWordChar(line[end])))
							{
								at++;
								continue;
							}
							const std::string address = hex(symbol.address, 4);
							line.replace(at, name.size(), address);
							at += address.size();
						}
					}
				}

				// The same, in one pass: a symbol's name is all of a "$" and the name characters after it.
				// (A symbol right before another one, "$a$b": the order mattered, so the first way.)
				void replaceSymbols(std::string& line)
				{
					if (line.find('$') == std::string::npos)
						return;
					if (!g_simpleSymbols)
						return replaceSymbolsInOrder(line);
					auto& symbols = tables().symbols;
					std::string out;
					std::string name;
					size_t copied = 0;
					size_t at = 0;
					bool replaced = false;
					while ((at = line.find('$', at)) != std::string::npos)
					{
						size_t end = at + 1;
						while (end < line.size() && isNameChar(line[end]))
							end++;
						name.assign(line, at, end - at);
						auto it = symbols.find(name);
						if (it == symbols.end())
						{
							at = end;
							continue;
						}
						if (end < line.size() && line[end] == '$')
							return replaceSymbolsInOrder(line);
						out.append(line, copied, at - copied);
						out += hex(it->second.address, 4);
						copied = end;
						at = end;
						replaced = true;
					}
					if (!replaced)
						return;
					out.append(line, copied, std::string::npos);
					line = std::move(out);
				}
			}

			void parseCodeSection(void)
			{
				State& s = state();
				auto& labels = tables().labels;
				const auto& extensions = Assembler::cpuExtensions;
				auto has = [&extensions](const char* name) { return std::find(extensions.begin(), extensions.end(), String(name)) != extensions.end(); };
				g_ext = { has("extalu"), has("extmov"), has("extfpu"), has("extsys") };
				g_simpleSymbols = true;
				for (auto& symbol : tables().symbols)
				{
					const std::string& name = symbol.first;
					if (name.empty() || name[0] != '$' || !std::all_of(name.begin() + 1, name.end(), isNameChar))
						g_simpleSymbols = false;
				}

				// A label: "name:" (no commas, no spaces).
				auto isLabel = [](std::string_view line) { return endsWith(line, ":") && count(line, ',') == 0 && count(line, ' ') == 0; };
				for (auto& line : s.codeSection)
				{
					if (isLabel(line))
						labels["$" + trimmedCopy(sub(line, 0, cast<i32>(line.size()) - 1))] = Label();
				}

				// Every instruction gets the location of the last .loc marker.
				auto addLine = [&s](std::string_view text, u32 address) {
					Assembler::tDisassemblyLine line;
					line.addr = address;
					line.code = String(str(text));
					line.srcFile = s.locFile;
					line.srcLine = s.locLine;
					line.inlineDepth = s.locInline;
					line.statement = s.locStatement && s.locFile >= 0;
					s.locStatement = false;
					s.disassembly.push_back(std::move(line));
				};
				auto here = [&s](void) { return cast<u32>(s.dataSize + s.loadAddress + s.code.size() + Assembler::EntryJumpSize); };
				auto isDebug = [](std::string_view line) { return startsWithNoCase(trimmed(line), "debug_"); };
				std::vector<std::string_view> bytes;
				std::string lineEdit;
				for (auto& line : s.codeSection)
				{
					if (startsWith(line, ".loc "))
					{
						parseSourceMarker(line, true);
						continue;
					}
					const u32 commas = count(line, ',');
					const u32 spaces = count(line, ' ');
					if (endsWith(line, ":") && commas == 0 && spaces == 0)
					{
						labels["$" + trimmedCopy(sub(line, 0, cast<i32>(line.size()) - 1))].address = here();
						continue;
					}
					if (startsWith(line, "%low "))
					{
						// Low level code injection: bytes, space-separated.
						const u32 address = here();
						const std::string_view rest = trimmed(sub(line, 4));
						tokenize(rest, ' ', bytes);
						for (auto byte : bytes)
						{
							if (!isInt(byte))
								return say("Invalid code in .low directive. Must be numeric byte strem, space-separated: " + line);
							s.code.push_back(cast<u8>(toInt(byte)));
						}
						addLine(str(rest) + " (%low)", address);
						continue;
					}
					if (commas > 2)
						return say("Invalid syntax: " + line);
					const u32 address = here();
					if (commas == 0 && spaces == 0)
					{
						if (isDebug(line))
							parseDebugOperands(line);
						else
							parse0Operand(line);
						addLine(line, address);
						continue;
					}
					lineEdit = line;
					replaceSymbols(lineEdit);
					if (isDebug(lineEdit))
						parseDebugOperands(lineEdit);
					else if (commas == 0)
						parse1Operand(lineEdit);
					else if (commas == 1)
						parse2Operand(lineEdit);
					else
						parse3Operand(lineEdit);
					addLine(lineEdit, address);
				}
			}
		}
	}
}
