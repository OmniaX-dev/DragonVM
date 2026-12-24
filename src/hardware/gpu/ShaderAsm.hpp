#pragma once

#include "ShaderISA.hpp"

#include <cstdint>
#include <string>
#include <vector>

// The shader assembler (dtools shader-asm, the tests): text to a shader binary. One instruction a
// line; ';', '#' or "//" start a comment.
//
//     .compute 16 16 1         the kind: .compute x y z (group size), .vertex n, .fragment n (varyings)
//     .registers 40            (optional: else as many as the code uses)
//         sys    r0, global.x  sys values: global.x/y/z, group.x/y/z, local.x/y/z, groups.x/y/z, vertex, instance, frag.x/y/z
//         movi   r1, 1.5       an immediate: an integer (decimal, 0x hex, negative) or a float (with a '.' or an 'e')
//         fmad   r2, r0, r1, r2
//         ldc    r3, 4         a constant (ldc r3, 4, r5: constant 4 + r5)
//         ld     r4, b0, r2, 8 buffer 0, byte r2 + 8 (st: the same, d is the value; atomadd d, b0, r2, r3)
//         imgst  r5, s1, r6    surface 1 of the table at x r6, y r7 (imgld the same)
//         tex    r8, s2, r6, bilinear repeat   (samplers: nearest, bilinear, clamp, repeat, mirror; repeatu, mirrorv ...)
//         texsize r8, s2
//         if r1 / else / endif, loop / break [r1] / cont [r1] / endloop, ret [r1], discard [r1]
//         in r1, 0  ;  out 0, r1
namespace dragon
{
	namespace hw
	{
		namespace gpu
		{
			namespace shader
			{
				struct tAsmResult
				{
					bool ok { false };
					std::vector<std::uint32_t> words;		// the binary (host order; big-endian in the guest's memory)
					std::string error;						// "line n: why"
				};
				tAsmResult assemble(const std::string& source);
				// A binary as text the assembler reads again (empty: not a valid header).
				std::string disassemble(const std::vector<std::uint32_t>& words);
				// The instruction's name (empty: unknown).
				const char* opName(std::uint8_t op);
			}
		}
	}
}
