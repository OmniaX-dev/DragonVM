// DScript compiler (dsc): shader subs, compiled to the GPU's instructions (src/hardware/gpu/ShaderISA.hpp).
//
//     struct Wave { var time: f32; var width: u32; };
//     shader(compute, 8, 8) sub plasma(var p: const ref Wave) {
//         var x: f32 = cast<f32>(global_x());
//         var v: f32 = sin(x * 0.05 + p.time);
//         image_store(0, global_x(), global_y(), rgba(v, 0.5, 1.0 - v));
//     }
//
// A shader sub is DScript with scalars only (u32, i32, f32, bool locals; if, while, for, do, break,
// continue, return), its constants in its parameter (a struct of 4-byte fields: params.field,
// params.array[i]), and built-ins for the lanes' values, math, buffers, images, textures and the
// pipeline (see the table in builtin()). It is run by many lanes at once: a lane's locals are its own
// registers (256 at most), and its ifs and loops mask the lanes that don't take them (the GPU's
// structured control flow), so there are no calls, pointers, globals or structs of its own.
//
// Its name is a global of type std::gpu::ShaderOf<P>: the binary (the struct is its header).

#include "CodeGen.hpp"
#include "../hardware/gpu/ShaderISA.hpp"

#include <cstring>

namespace dscript
{
	namespace isa = dragon::hw::gpu::shader;

	struct ShaderCompiler
	{
		// A value in a register: its type ('i' i32, 'u' u32, 'f' f32, 'b' bool).
		struct Val { int reg { 0 }; char t { 'i' }; };
		struct Local { int reg; char t; };

		CodeGen& cg;
		Node* fn { nullptr };
		int kind { 0 };
		std::vector<uint32_t> code;
		int next { 0 };
		int maxReg { 1 };
		std::vector<std::map<std::string, Local>> scopes;
		std::string paramName;
		StructInfo* params { nullptr };
		int loops { 0 };
		int depth { 0 };
		int varyings { 0 };				// vertex: the outputs past x, y, z; fragment: the inputs

		explicit ShaderCompiler(CodeGen& c) : cg(c) { }

		static const char* typeName(char t) { return t == 'i' ? "i32" : t == 'u' ? "u32" : t == 'f' ? "f32" : "bool"; }

		int temp(const SourcePos& pos, int n = 1)
		{
			const int r = next;
			next += n;
			if (next > (int)isa::MaxRegisters)
				error(pos, "the shader needs more than " + std::to_string(isa::MaxRegisters) + " registers (its locals and the values of its expressions): make it simpler");
			if (next > maxReg)
				maxReg = next;
			return r;
		}
		void emit(uint8_t op, int d, int a, int b, uint32_t imm = 0)
		{
			code.push_back(isa::encode(op, (uint8_t)d, (uint8_t)a, (uint8_t)b));
			code.push_back(imm);
		}
		int movi(const SourcePos& pos, uint32_t value)
		{
			const int r = temp(pos);
			emit(isa::eOp::Movi, r, 0, 0, value);
			return r;
		}
		static uint32_t floatBits(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }

		char typeOf(Type* t, const SourcePos& pos, const std::string& what)
		{
			if (t->kind == Type::Kind::Bool) return 'b';
			if (t->kind == Type::Kind::I32) return 'i';
			if (t->kind == Type::Kind::U32) return 'u';
			if (t->kind == Type::Kind::F32) return 'f';
			error(pos, what + " is a " + t->name() + ": a shader has u32, i32, f32 and bool (32 bits each)");
		}
		char resolveType(TypeSyntax* ts, const SourcePos& pos, const std::string& what)
		{
			return typeOf(cg.resolveType(ts), pos, what);
		}

		const Local* local(const std::string& name)
		{
			for (size_t i = scopes.size(); i-- > 0; )
			{
				auto it = scopes[i].find(name);
				if (it != scopes[i].end())
					return &it->second;
			}
			return nullptr;
		}
		static std::string written(Node* n) { return n->text.empty() ? n->name : n->text; }
		// A built-in's name: what was written, without its scope (std::gpu::sin is sin).
		static std::string shortName(Node* n)
		{
			std::string s = written(n);
			const size_t sep = s.rfind("::");
			return sep == std::string::npos ? s : s.substr(sep + 2);
		}

		// ---- Constants ----
		// Whether e is known when compiling: a literal, a constant, an enum's member (no locals,
		// no parameter, no built-ins).
		bool isConstant(Node* e)
		{
			switch (e->kind)
			{
				case NodeKind::IntLit: case NodeKind::FloatLit: case NodeKind::BoolLit: case NodeKind::SizeofType:
					return true;
				case NodeKind::Ident:
					return local(e->name) == nullptr && e->name != paramName;
				case NodeKind::Member:
					return isConstant(e->a) && !(e->a->kind == NodeKind::Ident && e->a->name == paramName);
				case NodeKind::Unary: return e->name != "*" && e->name != "&" && isConstant(e->a);
				case NodeKind::Binary: return isConstant(e->a) && isConstant(e->b);
				case NodeKind::Ternary: return isConstant(e->a) && isConstant(e->b) && isConstant(e->c);
				case NodeKind::Cast: return isConstant(e->a);
				default: return false;
			}
		}
		// A constant's value as t (want: the type the other side has, 0: its own).
		Val constant(Node* e, char want)
		{
			char t = 0;
			uint32_t bits = 0;
			if (e->kind == NodeKind::IntLit && (want == 'f' || want == 0 || want == 'i' || want == 'u' || want == 'b'))
			{
				t = want == 'f' ? 'f' : want == 'u' || e->name == "u" ? 'u' : 'i';
				if (want == 'b')
					t = 'i';
				bits = t == 'f' ? floatBits((float)e->value) : (uint32_t)e->value;
			}
			else
			{
				cg.check(e);
				if (!e->isConst || e->type == nullptr || !(e->type->isInteger() || e->type->isFloat()))
					error(e->pos, "a shader's value must be a number, a local, its constants (" + (paramName.empty() ? std::string("params") : paramName) + ".field) or a built-in");
				Type* ty = cg.decay(e->type);
				if (ty->isFloat())
				{
					t = 'f';
					bits = (uint32_t)e->constValue;
				}
				else if (ty->kind == Type::Kind::Bool)
				{
					t = 'b';
					bits = e->constValue != 0 ? 1 : 0;
				}
				else
				{
					t = ty->isSigned() ? 'i' : 'u';
					bits = (uint32_t)e->constValue;
					if (want == 'f')
					{
						// (an integer constant where a float is: its value as one)
						t = 'f';
						bits = floatBits(ty->isSigned() ? (float)(int32_t)bits : (float)bits);
					}
					else if (want == 'u' || want == 'i')
						t = want;
				}
			}
			const int r = movi(e->pos, bits);
			return { r, t };
		}
		// A slot, a sampler, a varying's number: an integer known when compiling.
		uint32_t constantInt(Node* e, const std::string& what, uint32_t max)
		{
			if (!isConstant(e))
				error(e->pos, what + " must be a constant (a number known when compiling)");
			int64_t v = e->kind == NodeKind::IntLit ? e->value : cg.constExpr(e, what);
			if (v < 0 || v > (int64_t)max)
				error(e->pos, what + " is from 0 to " + std::to_string(max) + ", not " + std::to_string(v));
			return (uint32_t)v;
		}

		// ---- Expressions ----
		static bool isLiteral(Node* e)
		{
			return e->kind == NodeKind::IntLit || e->kind == NodeKind::FloatLit || (e->kind == NodeKind::Unary && e->name == "-" && isLiteral(e->a));
		}
		Val toBool(Val v, const SourcePos& pos)
		{
			if (v.t == 'b')
				return v;
			if (v.t == 'f')
				error(pos, "an f32 is not a condition: compare it (x != 0.0)");
			const int zero = movi(pos, 0);
			const int r = temp(pos);
			emit(isa::eOp::Ine, r, v.reg, zero);
			return { r, 'b' };
		}
		Val cond(Node* e) { return toBool(expr(e), e->pos); }
		// Both sides of a binary operator, the literal side as the other side's type.
		void operands(Node* n, char want, Val& l, Val& r)
		{
			// (the side that says its type first: not a constant, else not a plain number)
			const bool ca = isConstant(n->a), cb = isConstant(n->b);
			if ((ca && !cb) || (ca && cb && isLiteral(n->a) && !isLiteral(n->b)))
			{
				r = expr(n->b, want);
				l = expr(n->a, r.t);
			}
			else
			{
				l = expr(n->a, want);
				r = expr(n->b, l.t);
			}
			if (l.t != r.t)
			{
				if ((l.t == 'i' && r.t == 'u') || (l.t == 'u' && r.t == 'i'))
				{
					l.t = r.t = 'u';
					return;
				}
				error(n->pos, std::string("'") + n->name + "' of a " + typeName(l.t) + " and a " + typeName(r.t) + ": convert one (cast<" + typeName(l.t == 'f' || r.t == 'f' ? 'f' : 'i') + ">(...))");
			}
		}
		Val binary(Node* n, char want)
		{
			const std::string& op = n->name;
			const SourcePos& pos = n->pos;
			if (op == "&&" || op == "||")
			{
				const Val a = cond(n->a), b = cond(n->b);		// (both: lanes don't branch)
				const int d = temp(pos);
				emit(op == "&&" ? isa::eOp::And : isa::eOp::Or, d, a.reg, b.reg);
				return { d, 'b' };
			}
			const bool compare = op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=";
			Val a, b;
			operands(n, compare ? 0 : want, a, b);
			const char t = a.t;
			const int d = temp(pos);
			if (compare)
			{
				const bool swap = op == ">" || op == ">=";
				const Val x = swap ? b : a, y = swap ? a : b;
				uint8_t o = 0;
				if (op == "==" || op == "!=")
					o = t == 'f' ? (op == "==" ? isa::eOp::Feq : isa::eOp::Fne) : (op == "==" ? isa::eOp::Ieq : isa::eOp::Ine);
				else
				{
					if (t == 'b')
						error(pos, "bools are not ordered ('" + op + "'): compare them with == or !=");
					const bool strict = op == "<" || op == ">";
					o = t == 'f' ? (strict ? isa::eOp::Flt : isa::eOp::Fle) : t == 'i' ? (strict ? isa::eOp::Ilt : isa::eOp::Ile) : (strict ? isa::eOp::Ult : isa::eOp::Ule);
				}
				emit(o, d, x.reg, y.reg);
				return { d, 'b' };
			}
			if (t == 'b' && op != "&" && op != "|" && op != "^")
				error(pos, "'" + op + "' of bools (and, or: && ||; &, |, ^ also work)");
			uint8_t o = 0;
			if (t == 'f')
			{
				if (op == "+") o = isa::eOp::Fadd;
				else if (op == "-") o = isa::eOp::Fsub;
				else if (op == "*") o = isa::eOp::Fmul;
				else if (op == "/") o = isa::eOp::Fdiv;
				else if (op == "%") o = isa::eOp::Fmod;
				else error(pos, "'" + op + "' is for integers, not f32 (bitcast<u32>(x) gives its bits)");
			}
			else
			{
				if (op == "+") o = isa::eOp::Iadd;
				else if (op == "-") o = isa::eOp::Isub;
				else if (op == "*") o = isa::eOp::Imul;
				else if (op == "/") o = t == 'i' ? isa::eOp::Idiv : isa::eOp::Udiv;
				else if (op == "%") o = t == 'i' ? isa::eOp::Irem : isa::eOp::Urem;
				else if (op == "&") o = isa::eOp::And;
				else if (op == "|") o = isa::eOp::Or;
				else if (op == "^") o = isa::eOp::Xor;
				else if (op == "<<") o = isa::eOp::Shl;
				else if (op == ">>") o = t == 'i' ? isa::eOp::Sar : isa::eOp::Shr;
				else error(pos, "'" + op + "' isn't in shaders");
			}
			emit(o, d, a.reg, b.reg);
			return { d, t };
		}
		Val convert(Val v, char to, const SourcePos& pos, bool bits)
		{
			if (v.t == to)
				return v;
			if (bits)
			{
				if (v.t == 'b' || to == 'b')
					error(pos, "bitcast between a bool and a 32-bit value: use a comparison, or cast<>");
				return { v.reg, to };
			}
			const int d = temp(pos);
			if (to == 'f')
				emit(v.t == 'i' ? isa::eOp::Itof : isa::eOp::Utof, d, v.reg, 0);
			else if (v.t == 'f')
			{
				if (to == 'b')
				{
					const int zero = movi(pos, 0);
					emit(isa::eOp::Fne, d, v.reg, zero);
				}
				else
					emit(to == 'i' ? isa::eOp::Ftoi : isa::eOp::Ftou, d, v.reg, 0);
			}
			else if (to == 'b')
				return toBool(v, pos);
			else
				return { v.reg, to };		// (i32, u32, bool: the same bits)
			return { d, to };
		}
		// A field of the constants (params.a.b, params.list[i]): the word it starts at, and its type.
		bool constantField(Node* e, uint32_t& word, Node*& index, Type*& type)
		{
			index = nullptr;
			std::vector<Node*> path;
			Node* n = e;
			while (n->kind == NodeKind::Member || n->kind == NodeKind::Index)
			{
				path.push_back(n);
				n = n->a;
			}
			if (n->kind != NodeKind::Ident || paramName.empty() || n->name != paramName)
				return false;
			Type* t = cg.m_types.structType(params);
			uint32_t offset = 0;
			for (size_t i = path.size(); i-- > 0; )
			{
				Node* p = path[i];
				if (p->kind == NodeKind::Member)
				{
					if (t->kind != Type::Kind::Struct)
						error(p->pos, "'" + p->name + "': not a struct");
					cg.resolveStruct(t->structInfo, p->pos);
					const StructField* f = nullptr;
					for (const StructField& sf : t->structInfo->fields)
						if (sf.name == p->name)
							f = &sf;
					if (f == nullptr)
						error(p->namePos, t->structInfo->name + " has no field '" + p->name + "'");
					offset += f->offset;
					t = f->type;
				}
				else
				{
					if (t->kind != Type::Kind::Array)
						error(p->pos, "[] of a field that is not an array");
					if (index != nullptr || i != 0)
						error(p->pos, "the constants have one index, last (params.list[i])");
					if (isConstant(p->b))
						offset += constantInt(p->b, "the index", t->count == 0 ? 0xFFFF : t->count - 1) * t->base->size();
					else
						index = p->b;
					t = t->base;
				}
			}
			if (t->size() != 4 || offset % 4 != 0)
				error(e->pos, "the constants are read in words: this field is a " + t->name() + " at byte " + std::to_string(offset) + " (use u32, i32 and f32 fields)");
			word = offset / 4;
			type = t;
			return true;
		}
		Val expr(Node* e, char want = 0)
		{
			const SourcePos& pos = e->pos;
			switch (e->kind)
			{
				case NodeKind::IntLit:
				case NodeKind::FloatLit:
				case NodeKind::BoolLit:
				case NodeKind::SizeofType:
					return constant(e, want);
				case NodeKind::Ident:
				{
					if (const Local* l = local(e->name))
						return { l->reg, l->t };
					if (!paramName.empty() && e->name == paramName)
						error(pos, "the constants are read by field (" + paramName + ".field)");
					if (cg.m_globals.count(e->name) > 0 && cg.m_consts.count(e->name) == 0)
						error(pos, "'" + written(e) + "' is a global: a shader reads its constants, buffers and images (the GPU doesn't see the program's memory)");
					return constant(e, want);
				}
				case NodeKind::Member:
				case NodeKind::Index:
				{
					uint32_t word = 0;
					Node* index = nullptr;
					Type* t = nullptr;
					if (constantField(e, word, index, t))
					{
						const char ty = typeOf(t, pos, "this constant");
						const int d = temp(pos);
						if (index != nullptr)
						{
							Val i = expr(index, 'u');
							if (i.t == 'f' || i.t == 'b')
								error(index->pos, "an index is an integer");
							emit(isa::eOp::Ldc, d, i.reg, 1, word);
						}
						else
							emit(isa::eOp::Ldc, d, 0, 0, word);
						return { d, ty };
					}
					if (isConstant(e))
						return constant(e, want);
					error(pos, e->kind == NodeKind::Index ? "a shader's arrays are its constants' (params.list[i]) and its buffers (load(slot, byte))" : "a shader's locals are scalars: '.' is for its constants (params.field)");
				}
				case NodeKind::Unary:
				{
					if (e->name == "*" || e->name == "&")
						error(pos, "a shader has no pointers");
					if (isConstant(e) && isLiteral(e))
					{
						// (-1, -0.5: a number)
						Val v = constant(e->a, want);
						const int d = temp(pos);
						emit(v.t == 'f' ? isa::eOp::Fneg : isa::eOp::Ineg, d, v.reg, 0);
						return { d, v.t == 'u' ? 'i' : v.t };
					}
					if (e->name == "!")
					{
						const Val v = cond(e->a);
						const int zero = movi(pos, 0);
						const int d = temp(pos);
						emit(isa::eOp::Ieq, d, v.reg, zero);
						return { d, 'b' };
					}
					const Val v = expr(e->a, want);
					const int d = temp(pos);
					if (e->name == "-")
					{
						if (v.t == 'b')
							error(pos, "'-' of a bool");
						emit(v.t == 'f' ? isa::eOp::Fneg : isa::eOp::Ineg, d, v.reg, 0);
					}
					else if (e->name == "~")
					{
						if (v.t == 'f' || v.t == 'b')
							error(pos, "'~' is for integers");
						emit(isa::eOp::Not, d, v.reg, 0);
					}
					else
						error(pos, "'" + e->name + "' isn't in shaders");
					return { d, v.t };
				}
				case NodeKind::Binary:
					return binary(e, want);
				case NodeKind::Ternary:
				{
					const Val c = cond(e->a);
					Val a, b;
					if (isConstant(e->b) && !isConstant(e->c))
					{
						b = expr(e->c, want);
						a = expr(e->b, b.t);
					}
					else
					{
						a = expr(e->b, want);
						b = expr(e->c, a.t);
					}
					if (a.t != b.t)
						error(pos, std::string("?: of a ") + typeName(a.t) + " and a " + typeName(b.t));
					const int d = temp(pos);
					emit(isa::eOp::Sel, d, a.reg, b.reg, (uint32_t)c.reg);
					return { d, a.t };
				}
				case NodeKind::Cast:
				{
					if (e->value >= 2)
						error(pos, "static_cast and dynamic_cast are for pointers: cast<T>(x) converts a number");
					const char to = resolveType(e->typeSyntax, pos, "the cast's type");
					if (isConstant(e))
						return constant(e, want == 0 ? to : to);
					const Val v = expr(e->a);
					return convert(v, to, pos, e->value == 1);
				}
				case NodeKind::Call:
					return call(e, want, true);
				case NodeKind::Assign:
				case NodeKind::PreInc: case NodeKind::PreDec: case NodeKind::PostInc: case NodeKind::PostDec:
					error(pos, "in a shader, assignments and ++ / -- are statements of their own");
				case NodeKind::StrLit:
					error(pos, "a shader has no strings");
				case NodeKind::Null:
					error(pos, "a shader has no pointers");
				default:
					error(pos, "this expression isn't in shaders");
			}
		}

		// ---- Built-ins ----
		Val sys(uint32_t which, char t, const SourcePos& pos)
		{
			const int d = temp(pos);
			emit(isa::eOp::Sys, d, 0, 0, which);
			return { d, t };
		}
		Val number(Node* arg, char want, const std::string& fn)
		{
			Val v = expr(arg, want);
			if (want != 0 && v.t != want)
			{
				if (want == 'f' && (v.t == 'i' || v.t == 'u'))
					error(arg->pos, fn + " takes an f32 here, not a " + typeName(v.t) + " (cast<f32>(...))");
				if ((want == 'i' || want == 'u') && (v.t == 'i' || v.t == 'u'))
					return { v.reg, want };
				error(arg->pos, fn + " takes a " + typeName(want) + ", not a " + typeName(v.t));
			}
			return v;
		}
		// count registers in a row holding the values (for the instructions that take a, a+1, ...).
		int consecutive(const std::vector<Val>& vals, const SourcePos& pos)
		{
			const int base = temp(pos, (int)vals.size());
			for (size_t i = 0; i < vals.size(); i++)
				emit(isa::eOp::Mov, base + (int)i, vals[i].reg, 0);
			return base;
		}
		void needKind(int k, const std::string& fn, const SourcePos& pos)
		{
			static const char* kinds[] = { "compute", "vertex", "fragment" };
			if (kind != k)
				error(pos, fn + "() is a " + kinds[k] + " shader's (this one is a " + kinds[kind] + " shader)");
		}
		void args(Node* n, size_t min, size_t max, const std::string& fn, const std::string& help)
		{
			if (n->list.size() < min || n->list.size() > max)
				error(n->pos, fn + "(" + help + ")");
		}
		Val call(Node* n, char want, bool needValue)
		{
			const SourcePos& pos = n->pos;
			if (n->a->kind != NodeKind::Ident)
				error(pos, "a shader calls only its built-ins (sin(x), load(slot, byte), image_store(slot, x, y, color), ...)");
			const std::string fn = shortName(n->a);
			auto& a = n->list;
			Val none { 0, 'i' };
			auto l_void = [&](void) -> Val {
				if (needValue)
					error(pos, fn + "() gives no value");
				return none;
			};
			// The lanes' own values.
			struct SysName { const char* name; uint32_t which; int kind; char t; };
			static const SysName sysNames[] = {
				{ "global_x", isa::eSys::GlobalX, 0, 'u' }, { "global_y", isa::eSys::GlobalY, 0, 'u' }, { "global_z", isa::eSys::GlobalZ, 0, 'u' },
				{ "group_x", isa::eSys::GroupX, 0, 'u' }, { "group_y", isa::eSys::GroupY, 0, 'u' }, { "group_z", isa::eSys::GroupZ, 0, 'u' },
				{ "local_x", isa::eSys::LocalX, 0, 'u' }, { "local_y", isa::eSys::LocalY, 0, 'u' }, { "local_z", isa::eSys::LocalZ, 0, 'u' },
				{ "groups_x", isa::eSys::GroupsX, 0, 'u' }, { "groups_y", isa::eSys::GroupsY, 0, 'u' }, { "groups_z", isa::eSys::GroupsZ, 0, 'u' },
				{ "vertex_id", isa::eSys::Vertex, 1, 'u' }, { "instance_id", isa::eSys::Instance, 1, 'u' },
				{ "frag_x", isa::eSys::FragX, 2, 'f' }, { "frag_y", isa::eSys::FragY, 2, 'f' }, { "frag_z", isa::eSys::FragZ, 2, 'f' },
			};
			for (const SysName& s : sysNames)
				if (fn == s.name)
				{
					args(n, 0, 0, fn, "");
					needKind(s.kind, fn, pos);
					return sys(s.which, s.t, pos);
				}
			// Math of floats: one argument.
			struct Op1 { const char* name; uint8_t op; };
			static const Op1 floats1[] = {
				{ "sqrt", isa::eOp::Fsqrt }, { "rsqrt", isa::eOp::Frsq }, { "sin", isa::eOp::Fsin }, { "cos", isa::eOp::Fcos },
				{ "exp2", isa::eOp::Fexp2 }, { "log2", isa::eOp::Flog2 }, { "floor", isa::eOp::Ffloor }, { "ceil", isa::eOp::Fceil },
				{ "fract", isa::eOp::Ffract }, { "round", isa::eOp::Fround }, { "trunc", isa::eOp::Ftrunc },
			};
			for (const Op1& o : floats1)
				if (fn == o.name)
				{
					args(n, 1, 1, fn, "x: f32");
					const Val x = number(a[0], 'f', fn);
					const int d = temp(pos);
					emit(o.op, d, x.reg, 0);
					return { d, 'f' };
				}
			if (fn == "pow" || fn == "atan2" || fn == "fmod")
			{
				args(n, 2, 2, fn, fn == "atan2" ? "y: f32, x: f32" : "x: f32, y: f32");
				const Val x = number(a[0], 'f', fn), y = number(a[1], 'f', fn);
				const int d = temp(pos);
				emit(fn == "pow" ? isa::eOp::Fpow : fn == "atan2" ? isa::eOp::Fatan2 : isa::eOp::Fmod, d, x.reg, y.reg);
				return { d, 'f' };
			}
			if (fn == "fma")
			{
				args(n, 3, 3, fn, "a: f32, b: f32, c: f32: a * b + c");
				const Val x = number(a[0], 'f', fn), y = number(a[1], 'f', fn), z = number(a[2], 'f', fn);
				const int d = temp(pos);
				emit(isa::eOp::Fmad, d, x.reg, y.reg, (uint32_t)z.reg);
				return { d, 'f' };
			}
			if (fn == "mix")
			{
				args(n, 3, 3, fn, "a: f32, b: f32, t: f32: a + (b - a) * t");
				const Val x = number(a[0], 'f', fn), y = number(a[1], 'f', fn), t = number(a[2], 'f', fn);
				const int diff = temp(pos), d = temp(pos);
				emit(isa::eOp::Fsub, diff, y.reg, x.reg);
				emit(isa::eOp::Fmad, d, diff, t.reg, (uint32_t)x.reg);
				return { d, 'f' };
			}
			// Math of floats or integers.
			if (fn == "abs")
			{
				args(n, 1, 1, fn, "x");
				const Val x = expr(a[0], want);
				if (x.t == 'b')
					error(pos, "abs() of a bool");
				if (x.t == 'u')
					return x;
				const int d = temp(pos);
				emit(x.t == 'f' ? isa::eOp::Fabs : isa::eOp::Iabs, d, x.reg, 0);
				return { d, x.t };
			}
			if (fn == "min" || fn == "max" || fn == "clamp")
			{
				const bool clamp = fn == "clamp";
				args(n, clamp ? 3 : 2, clamp ? 3 : 2, fn, clamp ? "x, low, high" : "a, b");
				// (the first that isn't a constant decides the type)
				char t = want;
				for (Node* arg : a)
					if (!isConstant(arg))
					{
						t = expr(arg).t;
						break;
					}
				std::vector<Val> v;
				for (Node* arg : a)
					v.push_back(number(arg, t, fn));
				const char ty = v[0].t;
				if (ty == 'b')
					error(pos, fn + "() of bools");
				const uint8_t lo = ty == 'f' ? isa::eOp::Fmin : ty == 'i' ? isa::eOp::Imin : isa::eOp::Umin;
				const uint8_t hi = ty == 'f' ? isa::eOp::Fmax : ty == 'i' ? isa::eOp::Imax : isa::eOp::Umax;
				const int d = temp(pos);
				if (clamp)
				{
					emit(hi, d, v[0].reg, v[1].reg);
					emit(lo, d, d, v[2].reg);
				}
				else
					emit(fn == "min" ? lo : hi, d, v[0].reg, v[1].reg);
				return { d, ty };
			}
			// Colors: 0xAARRGGBB and its parts (0 to 1).
			if (fn == "rgba" || fn == "rgb")
			{
				const bool alpha = fn == "rgba";
				args(n, alpha ? 4 : 3, alpha ? 4 : 3, fn, alpha ? "r, g, b, a: f32 from 0 to 1" : "r, g, b: f32 from 0 to 1");
				std::vector<Val> v;
				for (Node* arg : a)
					v.push_back(number(arg, 'f', fn));
				if (!alpha)
					v.push_back({ movi(pos, floatBits(1.0f)), 'f' });
				const int base = consecutive(v, pos);
				const int d = temp(pos);
				emit(isa::eOp::Pack, d, base, 0);
				return { d, 'u' };
			}
			if (fn == "red" || fn == "green" || fn == "blue" || fn == "alpha")
			{
				args(n, 1, 1, fn, "color: u32 (0xAARRGGBB)");
				const Val c = number(a[0], 'u', fn);
				const int base = temp(pos, 4);
				emit(isa::eOp::Unpack, base, c.reg, 0);
				return { base + (fn == "red" ? 0 : fn == "green" ? 1 : fn == "blue" ? 2 : 3), 'f' };
			}
			// Buffers (by slot: Painter::buffers), at a byte offset (a multiple of 4).
			if (fn == "load" || fn == "loadf" || fn == "loadi")
			{
				args(n, 2, 2, fn, "slot, byte offset");
				const uint32_t slot = constantInt(a[0], "the buffer slot", 255);
				const Val at = number(a[1], 'u', fn);
				const int d = temp(pos);
				emit(isa::eOp::Ld, d, at.reg, (int)slot, 0);
				return { d, fn == "loadf" ? 'f' : fn == "loadi" ? 'i' : 'u' };
			}
			if (fn == "store")
			{
				args(n, 3, 3, fn, "slot, byte offset, value");
				const uint32_t slot = constantInt(a[0], "the buffer slot", 255);
				const Val at = number(a[1], 'u', fn);
				const Val v = expr(a[2], want);
				if (v.t == 'b')
					error(a[2]->pos, "store() writes words: a bool is cast<u32>(b)");
				emit(isa::eOp::St, v.reg, at.reg, (int)slot, 0);
				return l_void();
			}
			if (fn == "atomic_add")
			{
				args(n, 3, 3, fn, "slot, byte offset, value: u32 (the value before)");
				const uint32_t slot = constantInt(a[0], "the buffer slot", 255);
				const Val at = number(a[1], 'u', fn);
				const Val v = number(a[2], 'u', fn);
				const int d = temp(pos);
				emit(isa::eOp::Atomadd, d, at.reg, (int)slot, (uint32_t)v.reg);
				return { d, 'u' };
			}
			// Images and textures (by the surface table's number: Painter::surfaces).
			if (fn == "image_load")
			{
				args(n, 3, 3, fn, "slot, x, y: the pixel as stored (0xAARRGGBB, or an Indexed8 number)");
				const uint32_t slot = constantInt(a[0], "the surface", 255);
				const int xy = consecutive({ number(a[1], 'i', fn), number(a[2], 'i', fn) }, pos);
				const int d = temp(pos);
				emit(isa::eOp::Imgld, d, xy, (int)slot);
				return { d, 'u' };
			}
			if (fn == "image_store")
			{
				args(n, 4, 4, fn, "slot, x, y, color: u32");
				const uint32_t slot = constantInt(a[0], "the surface", 255);
				const int xy = consecutive({ number(a[1], 'i', fn), number(a[2], 'i', fn) }, pos);
				const Val c = number(a[3], 'u', fn);
				emit(isa::eOp::Imgst, c.reg, xy, (int)slot);
				return l_void();
			}
			if (fn == "texture")
			{
				args(n, 3, 4, fn, "slot, u, v (0 to 1: all of it), [sampler: gfx::Sampler's bits]");
				const uint32_t slot = constantInt(a[0], "the surface", 255);
				const int uv = consecutive({ number(a[1], 'f', fn), number(a[2], 'f', fn) }, pos);
				const uint32_t sampler = a.size() > 3 ? constantInt(a[3], "the sampler", 0x1F) : 0;
				const int rgba = temp(pos, 4);
				emit(isa::eOp::Tex, rgba, uv, (int)slot, sampler);
				const int d = temp(pos);
				emit(isa::eOp::Pack, d, rgba, 0);
				return { d, 'u' };
			}
			if (fn == "texture_width" || fn == "texture_height")
			{
				args(n, 1, 1, fn, "slot");
				const uint32_t slot = constantInt(a[0], "the surface", 255);
				const int wh = temp(pos, 2);
				emit(isa::eOp::Texsize, wh, 0, (int)slot);
				return { wh + (fn == "texture_width" ? 0 : 1), 'u' };
			}
			// The pipeline.
			if (fn == "position")
			{
				needKind(1, fn, pos);
				args(n, 2, 3, fn, "x, y [, z]: f32, in pixels (z: 0 near to 65535 far)");
				for (size_t i = 0; i < a.size(); i++)
					emit(isa::eOp::Out, 0, number(a[i], 'f', fn).reg, 0, (uint32_t)i);
				return l_void();
			}
			if (fn == "varying")
			{
				if (kind == 1)
				{
					args(n, 2, 2, fn, "number, value: f32 (mixed across the triangle for the fragment shader)");
					const uint32_t i = constantInt(a[0], "the varying", isa::MaxVaryings - 1);
					varyings = std::max(varyings, (int)i + 1);
					emit(isa::eOp::Out, 0, number(a[1], 'f', fn).reg, 0, 3 + i);
					return l_void();
				}
				needKind(2, fn, pos);
				args(n, 1, 1, fn, "number: the vertex shader's varying(number, value), mixed");
				const uint32_t i = constantInt(a[0], "the varying", isa::MaxVaryings - 1);
				varyings = std::max(varyings, (int)i + 1);
				const int d = temp(pos);
				emit(isa::eOp::In, d, 0, 0, i);
				return { d, 'f' };
			}
			if (fn == "color")
			{
				needKind(2, fn, pos);
				args(n, 1, 4, fn, "color: u32, or r, g, b [, a]: f32 from 0 to 1");
				if (a.size() == 2)
					error(pos, "color(color: u32) or color(r, g, b [, a])");
				if (a.size() == 1)
				{
					const Val c = number(a[0], 'u', fn);
					const int base = temp(pos, 4);
					emit(isa::eOp::Unpack, base, c.reg, 0);
					for (uint32_t i = 0; i < 4; i++)
						emit(isa::eOp::Out, 0, base + (int)i, 0, i);
					return l_void();
				}
				for (size_t i = 0; i < a.size(); i++)
					emit(isa::eOp::Out, 0, number(a[i], 'f', fn).reg, 0, (uint32_t)i);
				if (a.size() == 3)
					emit(isa::eOp::Out, 0, movi(pos, floatBits(1.0f)), 0, 3);
				return l_void();
			}
			if (fn == "discard")
			{
				needKind(2, fn, pos);
				args(n, 0, 0, fn, "");
				emit(isa::eOp::Discard, 0, 0, 0, 1);
				return l_void();
			}
			if (cg.m_funcs.count(n->a->name) > 0)
				error(pos, "a shader calls only its built-ins: '" + written(n->a) + "' is a sub of the program (the GPU runs only the shader)");
			error(pos, "'" + fn + "' is not a shader's built-in");
		}

		// ---- Statements ----
		static bool hasContinue(Node* n)
		{
			if (n == nullptr)
				return false;
			if (n->kind == NodeKind::Continue)
				return true;
			if (n->kind == NodeKind::While || n->kind == NodeKind::For || n->kind == NodeKind::DoWhile)
				return false;		// (its own)
			for (Node* c : { n->a, n->b, n->c, n->d })
				if (hasContinue(c))
					return true;
			for (Node* c : n->list)
				if (hasContinue(c))
					return true;
			return false;
		}
		void enter(const SourcePos& pos)
		{
			if (++depth > (int)isa::MaxDepth)
				error(pos, "ifs and loops more than " + std::to_string(isa::MaxDepth) + " deep");
		}
		// What an assignment changes: one of the shader's locals.
		const Local* target(Node* t)
		{
			Node* root = t;
			while (root->kind == NodeKind::Member || root->kind == NodeKind::Index)
				root = root->a;
			if (root->kind == NodeKind::Ident && !paramName.empty() && root->name == paramName)
				error(t->pos, "the constants are read-only (" + paramName + ": const ref)");
			const Local* l = t->kind == NodeKind::Ident ? local(t->name) : nullptr;
			if (l == nullptr)
				error(t->pos, "a shader assigns only its locals (buffers: store(slot, byte, value); images: image_store(...))");
			return l;
		}
		void assignTo(Node* t, Val v, const SourcePos& pos)
		{
			const Local* l = target(t);
			if (v.t != l->t)
			{
				if ((v.t == 'i' || v.t == 'u') && (l->t == 'i' || l->t == 'u'))
					v.t = l->t;
				else
					error(pos, std::string("a ") + typeName(v.t) + " given to '" + t->name + "', a " + typeName(l->t) + " (cast<" + typeName(l->t) + ">(...))");
			}
			if (v.reg != l->reg)
				emit(isa::eOp::Mov, l->reg, v.reg, 0);
		}
		void statement(Node* s)
		{
			const int mark = next;
			switch (s->kind)
			{
				case NodeKind::Block:
					scopes.emplace_back();
					for (Node* c : s->list)
						statement(c);
					scopes.pop_back();
				break;
				case NodeKind::VarDecl:
				{
					if (s->refKind != 0)
						error(s->pos, "a shader has no references");
					char t = 0;
					if (s->typeSyntax != nullptr)
						t = resolveType(s->typeSyntax, s->pos, "'" + s->name + "'");
					const int r = temp(s->pos);
					if (s->a != nullptr)
					{
						if (s->a->kind == NodeKind::InitList)
							error(s->a->pos, "a shader's locals are scalars");
						Val v = expr(s->a, t);
						if (t == 0)
							t = v.t;
						else if (v.t != t)
						{
							if ((v.t == 'i' || v.t == 'u') && (t == 'i' || t == 'u'))
								v.t = t;
							else
								error(s->a->pos, std::string("a ") + typeName(v.t) + " given to '" + s->name + "', a " + typeName(t) + " (cast<" + typeName(t) + ">(...))");
						}
						emit(isa::eOp::Mov, r, v.reg, 0);
					}
					else
					{
						if (t == 0)
							error(s->pos, "'" + s->name + "' needs a type or a value");
						emit(isa::eOp::Movi, r, 0, 0, 0);
					}
					next = r + 1;
					scopes.back()[s->name] = { r, t };
					return;
				}
				case NodeKind::ConstDecl:
					error(s->pos, "a shader's constants: write them outside it (const X: f32 = ...;), or in its parameter");
				case NodeKind::ExprStmt:
				{
					Node* e = s->a;
					if (e->kind == NodeKind::Assign)
					{
						target(e->a);
						if (e->name == "=")
						{
							char t = 0;
							if (e->a->kind == NodeKind::Ident)
								if (const Local* l = local(e->a->name))
									t = l->t;
							assignTo(e->a, expr(e->b, t), e->pos);
						}
						else
						{
							Node bin;
							bin.kind = NodeKind::Binary;
							bin.pos = e->pos;
							bin.name = e->name.substr(0, e->name.size() - 1);
							bin.a = e->a;
							bin.b = e->b;
							char t = 0;
							if (e->a->kind == NodeKind::Ident)
								if (const Local* l = local(e->a->name))
									t = l->t;
							assignTo(e->a, binary(&bin, t), e->pos);
						}
					}
					else if (e->kind == NodeKind::PreInc || e->kind == NodeKind::PreDec || e->kind == NodeKind::PostInc || e->kind == NodeKind::PostDec)
					{
						const Local* l = target(e->a);
						if (l->t == 'b')
							error(e->pos, "++ and -- of a bool");
						const bool up = e->kind == NodeKind::PreInc || e->kind == NodeKind::PostInc;
						const int one = movi(e->pos, l->t == 'f' ? floatBits(1.0f) : 1);
						emit(l->t == 'f' ? (up ? isa::eOp::Fadd : isa::eOp::Fsub) : (up ? isa::eOp::Iadd : isa::eOp::Isub), l->reg, l->reg, one);
					}
					else if (e->kind == NodeKind::Call)
						call(e, 0, false);
					else
						error(e->pos, "this statement does nothing (a shader's statements: assignments, ++, --, calls of built-ins)");
				}
				break;
				case NodeKind::If:
				{
					if (s->isConstexpr)
						error(s->pos, "if constexpr isn't in shaders (yet): use if");
					const Val c = cond(s->a);
					enter(s->pos);
					emit(isa::eOp::If, 0, c.reg, 0);
					next = mark;
					statement(s->b);
					if (s->c != nullptr)
					{
						emit(isa::eOp::Else, 0, 0, 0);
						statement(s->c);
					}
					emit(isa::eOp::Endif, 0, 0, 0);
					depth--;
				}
				break;
				case NodeKind::While:
				{
					enter(s->pos);
					emit(isa::eOp::Loop, 0, 0, 0);
					loops++;
					l_breakUnless(s->a);
					statement(s->b);
					loops--;
					emit(isa::eOp::Endloop, 0, 0, 0);
					depth--;
				}
				break;
				case NodeKind::DoWhile:
				{
					if (hasContinue(s->b))
						error(s->pos, "continue in a shader's do ... while: use while or for");
					enter(s->pos);
					emit(isa::eOp::Loop, 0, 0, 0);
					loops++;
					statement(s->b);
					l_breakUnless(s->a);
					loops--;
					emit(isa::eOp::Endloop, 0, 0, 0);
					depth--;
				}
				break;
				case NodeKind::For:
				{
					scopes.emplace_back();
					if (s->a != nullptr)
						statement(s->a);
					const int inner = next;
					const bool cont = hasContinue(s->d) && s->c != nullptr;
					int first = -1;
					if (cont)
					{
						// (continue goes back to the top: the step is there, but not the first time)
						first = temp(s->pos);
						emit(isa::eOp::Movi, first, 0, 0, 1);
					}
					enter(s->pos);
					emit(isa::eOp::Loop, 0, 0, 0);
					loops++;
					if (cont)
					{
						const int mark2 = next;
						const int zero = movi(s->pos, 0);
						const int later = temp(s->pos);
						emit(isa::eOp::Ieq, later, first, zero);
						enter(s->pos);
						emit(isa::eOp::If, 0, later, 0);
						l_step(s->c);
						emit(isa::eOp::Endif, 0, 0, 0);
						depth--;
						emit(isa::eOp::Movi, first, 0, 0, 0);
						next = mark2;
					}
					if (s->b != nullptr)
						l_breakUnless(s->b);
					statement(s->d);
					if (!cont && s->c != nullptr)
						l_step(s->c);
					loops--;
					emit(isa::eOp::Endloop, 0, 0, 0);
					depth--;
					(void)inner;
					scopes.pop_back();
				}
				break;
				case NodeKind::Break:
				case NodeKind::Continue:
					if (loops == 0)
						error(s->pos, std::string(s->kind == NodeKind::Break ? "break" : "continue") + " outside a loop");
					if (s->value != 0 || s->a != nullptr)
						error(s->pos, "a shader's break and continue are the innermost loop's");
					emit(s->kind == NodeKind::Break ? isa::eOp::Break : isa::eOp::Cont, 0, 0, 0, 1);
				break;
				case NodeKind::Return:
					if (s->a != nullptr)
						error(s->a->pos, "a shader sub returns nothing (return; ends the lane)");
					emit(isa::eOp::Ret, 0, 0, 0, 1);
				break;
				default:
					error(s->pos, "this statement isn't in shaders (they have locals, assignments, if, while, for, do, break, continue, return and the built-ins)");
			}
			next = mark;
		}
		void l_breakUnless(Node* c)
		{
			const int mark = next;
			const Val v = cond(c);
			const int zero = movi(c->pos, 0);
			const int stop = temp(c->pos);
			emit(isa::eOp::Ieq, stop, v.reg, zero);
			emit(isa::eOp::Break, 0, stop, 0, 0);
			next = mark;
		}
		void l_step(Node* e)
		{
			Node stmt;
			stmt.kind = NodeKind::ExprStmt;
			stmt.pos = e->pos;
			stmt.a = e;
			statement(&stmt);
		}

		std::vector<uint8_t> compile(Node* decl)
		{
			fn = decl->shader;
			kind = fn->shaderKind;
			scopes.emplace_back();
			if (!fn->list.empty())
			{
				Node* p = fn->list[0];
				paramName = p->name;
				Type* t = cg.resolveType(p->typeSyntax->base);
				if (t->kind != Type::Kind::Struct)
					error(p->pos, "a shader's parameter is a struct (its constants): " + t->name() + " isn't one");
				params = t->structInfo;
				cg.resolveStruct(params, p->pos);
				if (params->size > isa::MaxConstants * 4)
					error(p->pos, "the constants are at most " + std::to_string(isa::MaxConstants) + " words");
			}
			statement(fn->a);
			if (code.size() / 2 > isa::MaxInstructions)
				error(fn->pos, "the shader is more than " + std::to_string(isa::MaxInstructions) + " instructions");
			std::vector<uint32_t> words(isa::HeaderWords, 0);
			words[0] = isa::Magic;
			words[1] = (uint32_t)kind | ((uint32_t)std::max(maxReg, 1) << 8);
			words[2] = (uint32_t)(code.size() / 2);
			if (kind == 0)
			{
				const int lanes = fn->shaderGroup[0] * fn->shaderGroup[1] * fn->shaderGroup[2];
				if (lanes > (int)isa::MaxGroupLanes)
					error(fn->pos, "a group of " + std::to_string(lanes) + " lanes: at most " + std::to_string(isa::MaxGroupLanes));
				words[3] = (uint32_t)fn->shaderGroup[0] | ((uint32_t)fn->shaderGroup[1] << 16);
				words[4] = (uint32_t)fn->shaderGroup[2];
			}
			else
				words[4] = (uint32_t)varyings << 16;
			words.insert(words.end(), code.begin(), code.end());
			std::vector<uint8_t> bytes;
			for (uint32_t w : words)
				for (int s = 24; s >= 0; s -= 8)
					bytes.push_back((uint8_t)(w >> s));
			return bytes;
		}
	};

	std::vector<uint8_t> CodeGen::compileShader(Node* decl)
	{
		ShaderCompiler c(*this);
		return c.compile(decl);
	}
}
