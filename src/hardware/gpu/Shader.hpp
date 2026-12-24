#pragma once

#include "Rasterizer.hpp"
#include "ShaderISA.hpp"

#include <string>
#include <vector>

// Shaders: a binary checked and decoded once (decode), then run on waves of lanes (run). See
// ShaderISA.hpp for the instructions.
namespace dragon
{
	namespace hw
	{
		namespace gpu
		{
			namespace shader
			{
				struct tInstr
				{
					std::uint8_t op { 0 }, d { 0 }, a { 0 }, b { 0 };
					u32 imm { 0 };
					u32 jump { 0 };		// if: its else (or endif); else: its endif; loop: its endloop; endloop: its loop
				};

				struct tProgram
				{
					std::uint8_t kind { eKind::Compute };
					u32 registers { 1 };
					u32 group[3] { 1, 1, 1 };
					u32 varyings { 0 };
					std::vector<tInstr> code;
					// The slots the code uses: buffers (by SetBuffers' number), surfaces (by the surface table's).
					std::vector<u32> bufferReads, bufferWrites, imageReads, imageWrites, textures;
					inline u32 groupLanes(void) const { return group[0] * group[1] * group[2]; }
				};

				// The binary at bytes (words long, big-endian). False, with why in error.
				bool decode(const u8* bytes, u32 words, tProgram& out, std::string& error);

				struct tBuffer
				{
					u8* base { nullptr };		// (4-aligned)
					u32 bytes { 0 };
					bool writable { false };
				};
				struct tImage
				{
					tSurface surface;			// (base nullptr: not there)
					bool writable { false };
				};
				// What a run reads and writes. Buffers and images by slot (past the vectors: none).
				struct tBindings
				{
					const u32* constants { nullptr };
					u32 constantCount { 0 };
					std::vector<tBuffer> buffers;
					std::vector<tImage> images;
					const u32* palette { nullptr };	// Indexed8 textures
				};

				// A wave: up to WaveLanes lanes, their values in and out.
				struct tWave
				{
					u32 lanes { 0 };
					u32 sys[eSys::Count][WaveLanes];
					u32 in[MaxVaryings][WaveLanes];
					u32 out[3 + MaxVaryings][WaveLanes];
					std::uint64_t discarded { 0 };		// (fragment) the lanes that discarded
				};

				inline constexpr std::uint64_t Budget = 1ull << 24;		// instructions a wave may run

				// Runs the program on the wave's lanes. False: the budget ran out (the lanes stopped there).
				// registers: scratch (any vector: resized).
				bool run(const tProgram& program, const tBindings& bindings, tWave& wave, std::vector<u32>& registers);
			}
		}
	}
}
