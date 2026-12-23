#pragma once

// What an assembly works on: Assembler.cpp and AsmCode.cpp. One State, made again for each
// assembly, except its tables: they are cleared, as the first dasm's were (an unordered_map keeps
// its buckets then, and the order its entries come out in, in the disassembly and the symbols,
// depends on them).

#include "Assembler.hpp"
#include "AsmText.hpp"
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace dragon
{
	namespace code
	{
		namespace assembly
		{
			struct Symbol
			{
				std::vector<u8> bytes;
				u32 address = 0;
			};
			struct Label
			{
				std::vector<u32> references;	// offsets in the code of the (forward) references
				u32 address = 0;
			};
			struct StructMember
			{
				std::string name;
				std::vector<u8> data;
				i32 position = 0;
			};
			struct StructDefinition
			{
				std::string name;
				std::vector<StructMember> members;
				i32 size = 0;
			};
			struct ExportSpec
			{
				std::string fileName;
				std::vector<std::string> lines;
			};
			// A source file of the program (.srcfile <index> <path>), saved in the disassembly.
			struct SourceFile
			{
				std::string path;
				std::string text;
				bool loaded = false;
			};
			// $label in a data list naming a code label (a sub's address in a table): patched once
			// the code's labels have their addresses (entry: the data symbol, offset: in its bytes).
			struct DataRef
			{
				std::string entry;
				u32 offset = 0;
				std::string target;
				std::string line;
			};

			enum class Operand { Register = 0, Immediate, DerefMemory, DerefRegister, Label, Error };

			struct State
			{
				std::vector<std::string> lines;
				std::vector<std::string> dataSection;
				std::vector<std::string> codeSection;
				std::vector<u8> code;
				std::vector<DataRef> codeDataRefs;
				std::vector<StructDefinition> structs;
				std::vector<Assembler::tDisassemblyLine> disassembly;
				std::map<i32, SourceFile> sourceFiles;

				u32 fixedSize = 0;
				u32 librariesSize = 0;
				u8 fixedFill = 0x00;
				u32 loadAddress = 0;
				u32 dataAddress = 0;			// where the next data symbol goes
				u32 dataSize = 0;
				u32 programSize = 0;
				std::string entryLabel;
				std::string header;

				// The location the next instructions get (from the last .loc marker).
				i32 locFile = -1;
				i32 locLine = 0;
				u8 locInline = 0;
				bool locStatement = false;
			};

			// The tables (cleared before each assembly: see above). The keys have their '$'.
			struct Tables
			{
				std::unordered_map<std::string, Symbol> symbols;
				std::unordered_map<std::string, Label> labels;
				std::unordered_map<std::string, ExportSpec> exports;
			};

			State& state(void);
			Tables& tables(void);

			// The code section: labels and instructions (AsmCode.cpp).
			void parseCodeSection(void);
			// The source markers .srcfile and .loc (false if the line is something else).
			bool parseSourceMarker(std::string_view line, bool inCode);

			// A message, as the first dasm wrote them (on stdout).
			void say(const std::string& text);
			// A message, then the end of the program (exit 1), as the first dasm did.
			[[noreturn]] void fail(const std::string& text);
		}
	}
}
