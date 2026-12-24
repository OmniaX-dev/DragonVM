#pragma once

#include <cstdint>

// The GPU's shader instruction set: what the GPU runs (Shader.cpp), the assembler writes
// (ShaderAsm.cpp: dtools shader-asm) and dsc's shader back end compiles to.
//
// SIMT and scalar, as real GPUs are: a shader is run by many lanes at once (a compute shader's
// threads, a vertex shader's vertices, a fragment shader's pixels), each lane with its own 256
// registers of 32 bits (an int, or a float's bits: the instruction says which). Vectors are
// several registers. Control flow is structured (if / else / endif, loop / break / continue /
// endloop): lanes that take another way wait, masked, so no instruction jumps.
//
// A shader in memory: HeaderWords words, then its instructions, 2 words each (big-endian, as all
// of the machine's words):
//     word 0  op << 24 | d << 16 | a << 8 | b      (d, a, b: registers, or a slot / a number)
//     word 1  an immediate (MOVI's value, LD's offset, SYS's value, TEX's sampler), or c (bits 0-7)
namespace dragon
{
	namespace hw
	{
		namespace gpu
		{
			namespace shader
			{
				inline constexpr std::uint32_t Magic = 0x44534831;		// "DSH1"
				inline constexpr std::uint32_t HeaderWords = 8;
				inline constexpr std::uint32_t MaxInstructions = 65536;
				inline constexpr std::uint32_t MaxRegisters = 256;
				inline constexpr std::uint32_t MaxDepth = 32;			// ifs and loops inside each other
				inline constexpr std::uint32_t MaxGroupLanes = 1024;	// a compute group's threads
				inline constexpr std::uint32_t MaxVaryings = 16;		// a vertex shader's outputs past x, y, z
				inline constexpr std::uint32_t MaxConstants = 4096;		// words
				inline constexpr std::uint32_t WaveLanes = 64;			// the lanes run together (the host's)

				// The header's words:
				//   0  Magic
				//   1  kind (bits 0-7) | registers used (bits 8-16: 1 to 256)
				//   2  instructions
				//   3  compute: group size x (bits 0-15) | y (bits 16-31)
				//   4  compute: group size z (bits 0-15); vertex: varyings out (bits 16-23); fragment: varyings in (bits 16-23)
				//   5 to 7  0
				namespace eKind
				{
					inline constexpr std::uint8_t Compute = 0;
					inline constexpr std::uint8_t Vertex = 1;
					inline constexpr std::uint8_t Fragment = 2;
				}

				namespace eOp
				{
					inline constexpr std::uint8_t Nop = 0x00;
					inline constexpr std::uint8_t Mov = 0x01;		// d = a
					inline constexpr std::uint8_t Movi = 0x02;		// d = imm
					inline constexpr std::uint8_t Sel = 0x03;		// d = c != 0 ? a : b
					inline constexpr std::uint8_t Sys = 0x04;		// d = a lane's value (eSys: imm)
					inline constexpr std::uint8_t Ldc = 0x05;		// d = constant word imm (+ a's value: flag in b bit 0)
					// Integers (32 bits, two's complement; a division by 0 gives 0)
					inline constexpr std::uint8_t Iadd = 0x10, Isub = 0x11, Imul = 0x12, Idiv = 0x13, Udiv = 0x14, Irem = 0x15, Urem = 0x16;
					inline constexpr std::uint8_t And = 0x17, Or = 0x18, Xor = 0x19, Shl = 0x1A, Shr = 0x1B, Sar = 0x1C;		// shifts: by b & 31
					inline constexpr std::uint8_t Imin = 0x1D, Imax = 0x1E, Umin = 0x1F, Umax = 0x20, Ineg = 0x21, Not = 0x22, Iabs = 0x23;
					// Comparisons: d = 1 or 0
					inline constexpr std::uint8_t Ieq = 0x28, Ine = 0x29, Ilt = 0x2A, Ile = 0x2B, Ult = 0x2C, Ule = 0x2D;
					inline constexpr std::uint8_t Feq = 0x2E, Fne = 0x2F, Flt = 0x30, Fle = 0x31;
					// Floats (32 bits)
					inline constexpr std::uint8_t Fadd = 0x38, Fsub = 0x39, Fmul = 0x3A, Fdiv = 0x3B, Fmad = 0x3C;		// fmad: d = a * b + c
					inline constexpr std::uint8_t Fmin = 0x3D, Fmax = 0x3E, Fneg = 0x3F, Fabs = 0x40, Ffloor = 0x41, Fceil = 0x42, Ffract = 0x43;
					inline constexpr std::uint8_t Fsqrt = 0x44, Frsq = 0x45, Fsin = 0x46, Fcos = 0x47, Fexp2 = 0x48, Flog2 = 0x49, Fpow = 0x4A;
					inline constexpr std::uint8_t Fatan2 = 0x4B, Fround = 0x4C, Ftrunc = 0x4D, Fmod = 0x4E;		// fmod: a - b * floor(a / b)
					// Conversions (ftoi, ftou: toward 0, saturated; NaN: 0)
					inline constexpr std::uint8_t Itof = 0x50, Utof = 0x51, Ftoi = 0x52, Ftou = 0x53;
					inline constexpr std::uint8_t Pack = 0x54;		// d = 0xAARRGGBB of a, a+1, a+2, a+3 (r, g, b, a: 0 to 1, clamped)
					inline constexpr std::uint8_t Unpack = 0x55;	// d, d+1, d+2, d+3 = r, g, b, a (0 to 1) of a's 0xAARRGGBB
					// Memory: buffers by slot (SetBuffers), images and textures by the surface table's number
					inline constexpr std::uint8_t Ld = 0x60;		// d = the word at byte a + imm of buffer b (past its end: 0)
					inline constexpr std::uint8_t St = 0x61;		// the word at byte a + imm of buffer b = d (past its end: nothing)
					inline constexpr std::uint8_t Atomadd = 0x62;	// d = the word at byte a of buffer b, then it + c's value (atomically)
					inline constexpr std::uint8_t Imgld = 0x68;		// d = the pixel at a, a+1 (x, y) of surface b, as stored (ARGB32: the word; Indexed8: the index); outside: 0
					inline constexpr std::uint8_t Imgst = 0x69;		// the pixel at a, a+1 of surface b = d (outside: nothing)
					inline constexpr std::uint8_t Tex = 0x6A;		// d .. d+3 = r, g, b, a (0 to 1) at a, a+1 (u, v: 0 to 1 is the surface) of surface b; sampler: imm (eSampler)
					inline constexpr std::uint8_t Texsize = 0x6B;	// d, d+1 = surface b's width, height
					// Control (structured)
					inline constexpr std::uint8_t If = 0x70;		// the lanes with a != 0, to else or endif
					inline constexpr std::uint8_t Else = 0x71;
					inline constexpr std::uint8_t Endif = 0x72;
					inline constexpr std::uint8_t Loop = 0x73;
					inline constexpr std::uint8_t Endloop = 0x74;	// back to loop, with the lanes that didn't break
					inline constexpr std::uint8_t Break = 0x75;		// the lanes with a != 0 (imm bit 0: all of them) leave the loop
					inline constexpr std::uint8_t Cont = 0x76;		// ... go to the next round
					inline constexpr std::uint8_t Ret = 0x77;		// the lanes with a != 0 (imm bit 0: all) are done
					inline constexpr std::uint8_t Discard = 0x78;	// fragment: the lanes with a != 0 (imm bit 0: all) draw nothing, and are done
					// The pipeline's values
					inline constexpr std::uint8_t In = 0x80;		// d = input imm (fragment: varying imm, interpolated)
					inline constexpr std::uint8_t Out = 0x81;		// output imm = a (vertex: 0 x, 1 y, 2 z, 3.. varyings; fragment: 0 to 3 r, g, b, a)
				}

				// Sys's values.
				namespace eSys
				{
					inline constexpr std::uint32_t GlobalX = 0, GlobalY = 1, GlobalZ = 2;		// compute: group * size + local
					inline constexpr std::uint32_t GroupX = 3, GroupY = 4, GroupZ = 5;
					inline constexpr std::uint32_t LocalX = 6, LocalY = 7, LocalZ = 8;
					inline constexpr std::uint32_t GroupsX = 9, GroupsY = 10, GroupsZ = 11;	// the dispatch's
					inline constexpr std::uint32_t Vertex = 12, Instance = 13;					// vertex: its index (or the index buffer's value), its instance
					inline constexpr std::uint32_t FragX = 14, FragY = 15;						// fragment: the pixel's center (floats)
					inline constexpr std::uint32_t FragZ = 16;									// fragment: its z (float, 0 to 65535)
					inline constexpr std::uint32_t Count = 17;
				}

				inline constexpr std::uint32_t encode(std::uint8_t op, std::uint8_t d, std::uint8_t a, std::uint8_t b) { return (static_cast<std::uint32_t>(op) << 24) | (static_cast<std::uint32_t>(d) << 16) | (static_cast<std::uint32_t>(a) << 8) | b; }
			}
		}
	}
}
