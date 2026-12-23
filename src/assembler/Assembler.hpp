#pragma once

#include <ostd/io/IOHandlers.hpp>
#include <map>
#include <unordered_map>
#include <vector>

namespace dragon
{
	namespace hw
	{
		class VirtualHardDrive;
	}
	namespace code
	{
		class IncludePreprocessor
		{
			public:
				static std::vector<String> loadEntryFile(const String& filePath);
				static std::vector<String> loadEntryLines(const std::vector<String>& lines, const String& directory);

			private:
				// Splits a file into lines and puts source markers in it (.srcfile once,
				// .loc before each line that can be an instruction), unless it has its own
				// (dsc's output).
				static std::vector<String> __split_with_markers(const String& path, const String& source);
				// Takes its @guard line out: false if a file with that guard is in already.
				static bool __can_file_be_included(std::vector<String>& lines);
				static bool __include_loop(void);
				static std::vector<String> __finish(void);
				static std::vector<String> __load_file(const String& filePath);

			private:
				inline static std::vector<String> m_lines;
				inline static std::vector<String> m_guards;
				inline static String m_directory { "" };
				inline static i32 m_nextSourceIndex { 0 };
		};

		// dasm: DragonVM's assembler (what dsc's output becomes a binary with). The source goes
		// through these steps, in Assembler.cpp (the text) and AsmCode.cpp (the instructions):
		// comments; @export; @group and @define; @struct; the sections (.data, .code, .load,
		// .entry, .fixed, .header); the data; the code (labels, then each instruction); the
		// labels used before they were defined; the image (a jmp to the entry, the data, the
		// code). The binaries are what the first dasm (before its rewrite, Dec 2026) made, byte
		// for byte, with its disassembly and its messages.
		class Assembler
		{
			public: struct tDisassemblyLine
			{
				u32 addr = 0;
				String code = "";
				u16 size = 1;
				// Where the instruction comes from (.loc markers): an index in the source files
				// (-1: unknown), the line (1-based) and how many inlined subs deep it is.
				// `statement`: the first instruction of a marker (the start of a statement).
				i32 srcFile = -1;
				i32 srcLine = 0;
				u8 inlineDepth = 0;
				bool statement = false;
				inline bool operator<(const tDisassemblyLine& second) const { return addr < second.addr; }
				inline bool operator>(const tDisassemblyLine& second) const { return addr > second.addr; }
			};

			public: class Application
			{
				public: struct tCommandLineArgs
				{
					inline tCommandLineArgs(void) {  }
					String source_file_path { "" };
					String dest_file_path { "" };
					bool save_disassembly { false };
					i32 verbose_level { 0xFF };
					bool debug_mode { false };
					bool save_exports { true };
					String disassembly_file_path { "" };
					String final_stage_path { "" };
					std::vector<String> cpu_extensions;
					std::vector<String> include_directories;
				};

				public:
					static i32 loadArguments(int argc, char** argv);
					static void print_application_help(void);

				public:
					inline static tCommandLineArgs args;
					inline static const i32 RETURN_VAL_EXIT_SUCCESS = 0;
					inline static const i32 RETURN_VAL_CLOSE_PROGRAM = 512;
					inline static const i32 RETURN_VAL_TOO_FEW_ARGUMENTS = 1;
					inline static const i32 RETURN_VAL_MISSING_PARAM = 2;
					inline static const i32 RETURN_VAL_INVALID_PARAM = 3;
			};

			public:
				static ostd::ByteStream assembleFromFile(String fileName);
				// Assembles source lines (@include paths relative to `directory`).
				static ostd::ByteStream assembleFromLines(const std::vector<String>& lines, const String& directory = "");
				static ostd::ByteStream assembleToFile(String sourceFileName, String binaryFileName);
				static ostd::ByteStream assembleToVirtualDisk(String fileName, hw::VirtualHardDrive& vhdd, u32 address);
				static bool saveDisassemblyToFile(String fileName, String programName = "");
				// What saveDisassemblyToFile writes (after an assembly; empty if there is nothing),
				// and writing such a list (dsc adds the code of the libraries it links to it).
				static std::vector<tDisassemblyLine> disassemblyEntries(String programName = "");
				static bool saveDisassemblyEntries(String fileName, const std::vector<tDisassemblyLine>& entries);
				static void printProgramInfo(i32 verbose_level = 1);
				// The .fixed values to report: dsc pads the image itself when it links libraries.
				// The bytes of a .header (e.g. "KERNEL0_BOOT"); empty for an unknown name.
				static ostd::ByteStream headerBytes(String name);
				static void setFixedInfo(u32 size, u8 fill);
				// dsc links libraries after the assembly: their size (with alignment) goes in the report.
				static void setLibrariesInfo(u32 size);
				// After an assembly: every label and data symbol (without '$') and its address.
				static std::vector<std::pair<std::string, u32>> symbolAddresses(void);

			private:
				static ostd::ByteStream assemble(const std::vector<String>& sourceLines);
				inline static ostd::ConsoleOutputHandler out;		// (dasm's messages)

			public:
				// Every program starts with a jump to its entry point (opcode + 32-bit address).
				inline static constexpr u32 EntryJumpSize = 5;
				// The disassembly file's version: 2 adds the source lines and files.
				inline static constexpr i32 DisassemblyVersion = 2;
				inline static bool saveExports { false };
				// The load address of programs without a .load directive.
				inline static u32 defaultLoadAddress { 0x00000000 };
				inline static bool debugMode { false };
				inline static std::vector<String> cpuExtensions;
		};
	}
}
