#include "Assembler.hpp"
#include <cstdlib>
#include <unordered_map>
#include <limits>
#include <bit>
#include <ostd/io/File.hpp>
#include <iostream>
#include <cctype>
#include <fstream>
#include <algorithm>
#include <cstdio>
#include <iterator>
#include <set>
#include <ostd/io/FileSystem.hpp>
#include "../tools/LegacyOstdSerial.hpp"
#include <ostd/io/IOHandlers.hpp>
#include <ostd/io/Memory.hpp>
#include <ostd/math/MathUtils.hpp>

#include "../tools/GlobalData.hpp"
#include "../hardware/VirtualHardDrive.hpp"
#include "../hardware/CPUExtensions.hpp"

namespace dragon
{
	namespace code
	{
		void Assembler::pushHalf(i32 half)
		{
			const u16 h = cast<u16>(half);
			m_code.push_back(cast<i8>((h >> 8) & 0xFF));
			m_code.push_back(cast<i8>(h & 0xFF));
		}

		void Assembler::pushWord(i32 word)
		{
			// Words are 32 bits, big endian.
			const u32 w = cast<u32>(word);
			m_code.push_back(cast<i8>((w >> 24) & 0xFF));
			m_code.push_back(cast<i8>((w >> 16) & 0xFF));
			m_code.push_back(cast<i8>((w >> 8) & 0xFF));
			m_code.push_back(cast<i8>(w & 0xFF));
		}

		ostd::ByteStream Assembler::assembleFromFile(String fileName)
		{
			return assemble(IncludePreprocessor::loadEntryFile(fileName));
		}

		ostd::ByteStream Assembler::assembleFromLines(const std::vector<String>& lines, const String& directory)
		{
			return assemble(IncludePreprocessor::loadEntryLines(lines, directory));
		}

		ostd::ByteStream Assembler::assemble(const std::vector<String>& sourceLines)
		{
			m_rawSource = "";
			m_code.clear();
			m_lines.clear();
			m_rawDataSection.clear();
			m_rawCodeSection.clear();
			m_symbolTable.clear();
			m_labelTable.clear();
			m_codeDataRefs.clear();
			m_disassembly.clear();
			m_sourceFiles.clear();
			m_locFile = -1;
			m_locLine = 0;
			m_locInline = 0;
			m_locStatement = false;
			m_structDefs.clear();
			m_fixedSize = 0;
			m_librariesSize = 0;
			m_fixedFillValue = 0x00;
			m_loadAddress = defaultLoadAddress;
			m_currentDataAddr = defaultLoadAddress + EntryJumpSize;
			m_dataSize = 0x0000;
			m_programSize = 0;
			m_entry_lbl = "";
			m_headerStr = "";
			m_exports.clear();
			m_lines = sourceLines;
			if (m_lines.size() == 0)
				return {  }; //TODO: Error
			// for (auto& line : m_lines)
			//     std::cout << line  << "\n";
			removeComments();
			parseExportSpecifications();
			createExports();
			replaceExportBuiltinVars();
			replaceGroupDefines();
			replaceDefines();
			parseStructures();
			replaceDefines();
			parseSections();
			parseStructInstances();
			parseDataSection();
			parseCodeSection();
			replaceLabelRefs();
			combineDataAndCode();
			createExportFiles();
			if (Application::args.final_stage_path.trim() != "")
				saveCurrentStageToFile();
			m_programSize = m_code.size();
			if (m_fixedSize > 0 && m_code.size() > m_fixedSize)
				std::cout << "Warning: Fixed size specified but exceeded: (" << (int)m_code.size() << "/" << (int)m_fixedSize << " bytes)\n";
			else if (m_fixedSize > 0 && m_code.size() < m_fixedSize)
			{
				for (u32 i = cast<u32>(m_code.size()); i < m_fixedSize; i++)
					m_code.push_back(m_fixedFillValue);
			}
			insertHeader();
			return m_code;
		}

		ostd::ByteStream Assembler::assembleToFile(String sourceFileName, String binaryFileName)
		{
			assembleFromFile(sourceFileName);
			if (m_code.size() == 0) return {  };
			ostd::Memory::saveByteStreamToFile(m_code, binaryFileName);
			return m_code;
		}

		ostd::ByteStream Assembler::assembleToVirtualDisk(String fileName, hw::VirtualHardDrive& vhdd, u32 address)
		{
			assembleFromFile(fileName);
			if (m_code.size() == 0) return {  };
			for (i32 i = 0; i < m_code.size(); i++)
				vhdd.write(address + i, m_code[i]);
			return m_code;
		}

		bool Assembler::saveDisassemblyToFile(String fileName, String programName)
		{
			// The file: a header string, then entries (address: u32, size: u16, a string):
			//   { NAME } <program>      { VERSION } <n>     (pseudo entries, address 0)
			//   the instructions; { DATA } then the data symbols; { LABELS } then the labels
			// Version 2 adds:
			//   { LINES }    per instruction with a location: address, the source file's index
			//                (as the size), "<line> <inline depth> <statement: 0/1>"
			//   { SOURCES }  per source file used by the lines: the index (as the address),
			//                "<path>\n<the file's text>"
			const std::vector<tDisassemblyLine> entries = disassemblyEntries(programName);
			if (entries.empty()) return false;
			return saveDisassemblyEntries(fileName, entries);
		}

		std::vector<Assembler::tDisassemblyLine> Assembler::disassemblyEntries(String programName)
		{
			std::vector<tDisassemblyLine> entries;
			if (m_code.size() == 0 || m_disassembly.size() == 0) return entries;
			// The program's name, as the first (pseudo) line: the file itself is named after a hash.
			entries.push_back({ 0, String("{ NAME } ").add(programName), 0 });
			entries.push_back({ 0, String("{ VERSION } ").add(DisassemblyVersion), 0 });
			std::set<i32> usedFiles;
			std::vector<tDisassemblyLine> lines;
			for (auto& da : m_disassembly)
			{
				entries.push_back(da);
				if (da.srcFile >= 0 && da.srcLine > 0 && m_sourceFiles.count(da.srcFile))
				{
					usedFiles.insert(da.srcFile);
					lines.push_back({ da.addr, String("").add(da.srcLine).add(" ").add(cast<i32>(da.inlineDepth)).add(da.statement ? " 1" : " 0"), cast<u16>(da.srcFile) });
				}
			}
			if (!lines.empty())
			{
				entries.push_back({ 0xFFFFFF02, "{ LINES }" });
				entries.insert(entries.end(), lines.begin(), lines.end());
				entries.push_back({ 0xFFFFFF03, "{ SOURCES }" });
				for (i32 index : usedFiles)
				{
					const tSourceFile& file = m_sourceFiles[index];
					entries.push_back({ cast<u32>(index), String(file.path).add("\n").add(file.text), 0 });
				}
			}
			return entries;
		}

		bool Assembler::saveDisassemblyEntries(String fileName, const std::vector<tDisassemblyLine>& entries)
		{
			const String header_string = "{ DRAGON_DEBUG_DISASSEMBLY }";
			u64 da_size = (header_string.len() + 1) * ostd::tTypeSize::BYTE;
			for (auto& da : entries)
				da_size += ostd::tTypeSize::DWORD + ostd::tTypeSize::WORD + (da.code.len() + 1) * ostd::tTypeSize::BYTE;
			ostd::serial::SerialIO serializer(da_size, ostd::serial::SerialIO::tEndianness::BigEndian);
			ostd::StreamIndex stream_addr = 0;
			serializer.w_String(stream_addr, header_string);
			stream_addr += (header_string.len() + 1) * ostd::tTypeSize::BYTE;
			for (auto& da : entries)
			{
				serializer.w_DWord(stream_addr, da.addr);
				stream_addr += ostd::tTypeSize::DWORD;
				serializer.w_Word(stream_addr, (i16)da.size);
				stream_addr += ostd::tTypeSize::WORD;
				serializer.w_String(stream_addr, da.code);
				stream_addr += (da.code.len() + 1) * ostd::tTypeSize::BYTE;
			}
			return serializer.saveToFile(fileName);
		}

		// 512 B, 1.5 KiB (1536 bytes), 16 MiB (16777216 bytes): two decimals at most, cut (not rounded).
		static String sizeText(u32 bytes)
		{
			if (bytes < 1024)
				return String(std::to_string(bytes) + " B");
			const u64 unit = (bytes < 1024 * 1024) ? 1024 : 1024 * 1024;
			const u64 hundredths = (u64)bytes * 100 / unit;
			std::string text = std::to_string(hundredths / 100);
			const u64 decimals = hundredths % 100;
			if (decimals != 0)
			{
				text += "." + std::to_string(decimals / 10);
				if (decimals % 10 != 0)
					text += std::to_string(decimals % 10);
			}
			return String(text + (unit == 1024 ? " KiB (" : " MiB (") + std::to_string(bytes) + " bytes)");
		}

		void Assembler::printProgramInfo(i32 verbose_level)
		{
			if (verbose_level == 0xFF) return;
			i32 symbol_len = 30;
			out.nl();

			if (verbose_level == 0 || verbose_level == 2)
			{
				if (m_symbolTable.size() > 0)
					out.fg(ostd::ConsoleColors::Yellow).p("Symbols:").nl();
				for (auto& symbol : m_symbolTable)
				{
					out.fg(ostd::ConsoleColors::Red).p(String::getHexStr(symbol.second.address, true, 4));
					out.fg(ostd::ConsoleColors::Magenta).p("  ").p(symbol.first);
					out.fg(ostd::ConsoleColors::Blue).nl().p("  ");
					for (auto& b : symbol.second.bytes)
						out.p(String::getHexStr(b, false, 1)).p(".");
					out.nl();
				}
				if (m_symbolTable.size() > 0)
					out.nl();

				if (m_labelTable.size() > 0)
					out.fg(ostd::ConsoleColors::Yellow).p("Labels:").nl();
				for (auto& label : m_labelTable)
				{
					out.fg(ostd::ConsoleColors::Magenta).p(label.first.new_fixedLength(symbol_len));
					out.fg(ostd::ConsoleColors::Red).p(String::getHexStr(label.second.address, true, 4)).nl();
				}
				if (m_labelTable.size() > 0)
					out.nl();

				if (m_structDefs.size() > 0)
					out.fg(ostd::ConsoleColors::Yellow).p("Structures:").nl();
				for (auto& str : m_structDefs)
				{
					out.fg(ostd::ConsoleColors::Magenta).p(str.name.new_fixedLength(symbol_len));
					out.fg(ostd::ConsoleColors::Red).p(str.size).p(" bytes").nl();
				}
				if (m_structDefs.size() > 0)
					out.nl();
			}

			if (verbose_level == 0 || verbose_level == 1)
			{
				out.fg(ostd::ConsoleColors::Yellow).p("Program data:").nl();
				out.fg(ostd::ConsoleColors::Cyan).p(String("Fixed Size:  ").new_fixedLength(symbol_len)).fg(ostd::ConsoleColors::BrightRed).p(sizeText(m_fixedSize)).nl();
				out.fg(ostd::ConsoleColors::Cyan).p(String("Program Size:").new_fixedLength(symbol_len)).fg(ostd::ConsoleColors::BrightRed).p(sizeText(m_programSize)).nl();
				if (m_librariesSize > 0)
					out.fg(ostd::ConsoleColors::Cyan).p(String("Libs:        ").new_fixedLength(symbol_len)).fg(ostd::ConsoleColors::BrightRed).p(sizeText(m_librariesSize)).nl();
				out.fg(ostd::ConsoleColors::Cyan).p(String("Data Size:   ").new_fixedLength(symbol_len)).fg(ostd::ConsoleColors::BrightRed).p(sizeText(m_dataSize)).nl();
				if (m_fixedSize > 0)
				{
					// (m_programSize already has the data section and the libraries in it.)
					const u64 hundredths = (u64)m_programSize * 10000 / m_fixedSize;
					const u64 decimals = hundredths % 100;
					out.fg(ostd::ConsoleColors::Cyan).p(String("Used:        ").new_fixedLength(symbol_len)).fg(ostd::ConsoleColors::BrightRed)
						.p(String(std::to_string(hundredths / 100) + "." + (decimals < 10 ? "0" : "") + std::to_string(decimals) + "%")).nl();
				}
				out.fg(ostd::ConsoleColors::Cyan).p(String("Fixed Fill:  ").new_fixedLength(symbol_len)).fg(ostd::ConsoleColors::BrightRed).p(String::getHexStr(m_fixedFillValue, true, 1)).nl();
				out.fg(ostd::ConsoleColors::Cyan).p(String("Load Address:").new_fixedLength(symbol_len)).fg(ostd::ConsoleColors::BrightRed).p(String::getHexStr(m_loadAddress, true, 4)).nl();
				out.fg(ostd::ConsoleColors::Cyan).p(String("Entry Point: ").new_fixedLength(symbol_len)).fg(ostd::ConsoleColors::BrightRed).p(String::getHexStr(m_dataSize + m_loadAddress + EntryJumpSize, true, 4)).nl();
			}

			out.reset().nl();
		}



		ostd::ByteStream Assembler::headerBytes(String name)
		{
			ostd::ByteStream header;
			name.toLower().trim();
			//TODO: Expand header functionality to allow for custom values maybe
			if (name == "kernel0_boot")
			{
				header.push_back((u8)((data::DPTStructure::BootPart_ID_CODE & 0xFF00) >> 8));
				header.push_back((u8)(data::DPTStructure::BootPart_ID_CODE & 0x00FF));
				for (i32 i = 0; i < 30; i++)
					header.push_back(0xFF);
			}
			return header;
		}

		void Assembler::insertHeader(void)
		{
			if (m_code.size() == 0) return;
			m_headerStr.toLower().trim();
			if (m_headerStr == "") return;
			ostd::ByteStream header = headerBytes(m_headerStr);
			if (header.empty())
			{
				std::cout << "Invalid .header value: " << m_headerStr << "\n";
				return;
			}
			m_code.insert(m_code.begin(), header.begin(), header.end());
		}



		void Assembler::removeComments(void)
		{
			std::vector<String> newLines;
			String lineEdit;
			for (auto& line : m_lines)
			{
				lineEdit = line;
				if (lineEdit.new_trim().startsWith("##"))
					continue;
				if (lineEdit.contains("##"))
					lineEdit.substr(0, lineEdit.indexOf("##"));
				newLines.push_back(lineEdit);
			}
			m_lines.clear();
			m_lines = newLines;
		}

		void Assembler::replaceDefines(void)
		{
			auto listContainsDefine = [](const std::vector<tDefine>& list, const String& name) -> bool {
				for (auto& def : list)
				{
					if (def.name == name)
						return true;
				}
				return false;
			};
			// auto exportExists = [](const std::unordered_map<String, tExportSpec>& exports, const String& name) -> bool {
			//     return exports.count(name) > 0;
			// };
			std::vector<tDefine> defines;
			std::vector<String> newLines;
			String lineEdit;
			String tmpLineEdit;
			for (auto& line : m_lines)
			{
				lineEdit = line;
				lineEdit.trim();
				tmpLineEdit = lineEdit;
				// String export_name = "";
				// if (tmpLineEdit.toLower().startsWith("@export_comment "))
				// {
				//     lineEdit.substr(16).trim();
				//     if (!lineEdit.startsWith("/") || !lineEdit.contains(" "))
				//     {
				//         std::cout << "Invalid @export_comment directive: export specification not found: " << line << "\n";
				//         return;
				//     }
				//     export_name = lineEdit.new_substr(1, lineEdit.indexOf(" ")).trim();
				//     lineEdit.substr(lineEdit.indexOf(" ") + 1).trim();
				//     if (!lineEdit.startsWith("\"") || !lineEdit.endsWith("\""))
				//     {
				//         std::cout << "Invalid @export_comment directive: comment not found: " << line << "\n";
				//         return;
				//     }
				//     lineEdit.substr(1, lineEdit.len() - 1);
				//     if (!exportExists(m_exportSpecifications, export_name))
				//     {
				//         std::cout << "Invalid export specification: " << line << "\n";
				//         return;
				//     }
				//     m_exportSpecifications[export_name].content.push_back({ "## -- ", lineEdit });
				//     continue;
				// } else
				if (tmpLineEdit.toLower().startsWith("@define "))
				{
					lineEdit.substr(8).trim();
					if (lineEdit.startsWith("/"))
					{
						if (!lineEdit.contains(" "))
						{
							std::cout << "Invalid export definition for group: " << line << "\n";
							return;
						}
						// export_name = lineEdit.new_substr(1, lineEdit.indexOf(" ")).trim();
						lineEdit.substr(lineEdit.indexOf(" ") + 1).trim();
					}
					if (!lineEdit.contains(" "))
					{
						std::cout << "Invalid @define directive: " << line << "\n";
						return;
					}
					String define_name = lineEdit.new_substr(0, lineEdit.indexOf(" ")).trim();
					String define_value = lineEdit.new_substr(lineEdit.indexOf(" ") + 1).trim();
					if (listContainsDefine(defines, define_name))
					{
						std::cout << "Redefinition of @define value: " << line << "\n";
						return;
					}
					defines.push_back({ define_name, define_value });
					// if (export_name != "")
					// {
					//     if (!exportExists(m_exportSpecifications, export_name))
					//     {
					//         std::cout << "Invalid export specification: " << line << "\n";
					//         return;
					//     }
					//     m_exportSpecifications[export_name].content.push_back({ define_name, define_value });
					// }
					continue;
				}
				newLines.push_back(lineEdit);
			}
			for (auto& line : newLines)
			{
				String lineEdit(line);
				if (lineEdit.startsWith(".srcfile ") || lineEdit.startsWith(".loc "))
					continue;    // source markers: paths and numbers, no defines
				for (i32 i = defines.size() - 1; i >= 0; i--)
					lineEdit.replaceAll(defines[i].name, defines[i].value.new_trim());
				line = lineEdit;
			}
			// for (auto& exp : m_exportSpecifications)
			// {
			//     for (auto& def : exp.second.content)
			//     {
			//         for (i32 i = defines.size() - 1; i >= 0; i--)
			//             def.value.replaceAll(defines[i].name, defines[i].value.new_trim());
			//     }
			// }
			m_lines.clear();
			m_lines = newLines;
		}

		void Assembler::replaceGroupDefines(void)
		{
			std::vector<String> newLines;
			String lineEdit;
			bool in_group = false;
			String group_name = "";
			String export_name = "";
			for (auto& line : m_lines)
			{
				lineEdit = line;
				lineEdit.trim();
				if (lineEdit.new_toLower().startsWith("@group "))
				{
					if (in_group)
					{
						std::cout << "Nested define groups not allowed: " << line << "\n";
						return;
					}
					lineEdit.substr(6).trim();
					if (lineEdit.startsWith("/"))
					{
						if (!lineEdit.contains(" "))
						{
							std::cout << "Invalid export definition for group: " << line << "\n";
							return;
						}
						export_name = lineEdit.new_substr(0, lineEdit.indexOf(" ")).trim();
						lineEdit.substr(lineEdit.indexOf(" ") + 1).trim();
					}
					if (lineEdit == "")
					{
						std::cout << "Group name cannot be empty: " << line << "\n";
						return;
					}
					group_name = lineEdit;
					in_group = true;
					continue;
				}
				else if (in_group && lineEdit.new_toLower() == "@end")
				{
					if (!in_group)
					{
						std::cout << "Missing group declaration for @end directive: " << line << "\n";
						return;
					}
					export_name = "";
					in_group = false;
					continue;
				}
				if (!in_group)
				{
					newLines.push_back(lineEdit);
					continue;
				}
				if (!lineEdit.contains(" "))
				{
					std::cout << "Invalid definition inside group: " << line << "\n";
					return;
				}
				String newLine = "@define " + export_name + " ";
				newLine.add(group_name).add(".").add(lineEdit);
				newLines.push_back(newLine);
			}
			m_lines.clear();
			m_lines = newLines;
		}

		void Assembler::parseStructures(void)
		{
			std::vector<String> newLines;
			String lineEdit;
			bool in_struct = false;
			String struct_name = "";
			tStructDefinition struct_def;
			i32 member_index = 0;
			for (auto& line : m_lines)
			{
				lineEdit = line;
				lineEdit.trim();
				if (lineEdit.new_toLower().startsWith("@struct "))
				{
					if (in_struct)
					{
						std::cout << "Nested structs not allowed: " << line << "\n";
						return;
					}
					lineEdit.substr(7).trim();
					if (lineEdit == "")
					{
						std::cout << "Struct name cannot be empty: " << line << "\n";
						return;
					}
					struct_name = lineEdit;
					struct_def.members.clear();
					struct_def.name = struct_name;
					member_index = 0;
					in_struct = true;
					continue;
				}
				else if (in_struct && lineEdit.new_toLower() == "@end")
				{
					if (!in_struct)
					{
						std::cout << "Missing struct declaration for @end directive: " << line << "\n";
						return;
					}
					struct_def.size = 0;
					for (auto& data : struct_def.members)
						struct_def.size += data.data.size();
					std::sort(struct_def.members.begin(), struct_def.members.end());
					m_structDefs.push_back(struct_def);
					String size_def = "@define ";
					size_def.add(struct_def.name).add(".").add("SIZE").add(" ");
					size_def.add(String::getHexStr(struct_def.size, true, 2));
					newLines.push_back(size_def);
					in_struct = false;
					continue;
				}
				if (!in_struct)
				{
					newLines.push_back(lineEdit);
					continue;
				}
				if (!lineEdit.contains(":"))
				{
					std::cout << "Invalid definition inside struct. Size specification missing: " << line << "\n";
					return;
				}
				String member_name = lineEdit.new_substr(0, lineEdit.indexOf(":")).trim();
				String member_data = "";
				lineEdit.substr(lineEdit.indexOf(":") + 1).trim();
				if (member_name.contains(" "))
				{
					std::cout << "Invalid definition inside struct. Member name cannot contain spaces: " << line << "\n";
					return;
				}
				if (lineEdit.contains(">"))
				{
					member_data = lineEdit.new_substr(lineEdit.indexOf(">") + 1).trim();
					lineEdit.substr(0, lineEdit.indexOf(">")).trim();
				}
				if (!lineEdit.isNumeric())
				{
					std::cout << "Invalid definition inside struct. Member size must be numeric: " << line << "\n";
					return;
				}
				i32 bytes = lineEdit.toInt();
				if (bytes < 1)
				{
					std::cout << "Invalid definition inside struct. Member must be at least 1 Byte: " << line << "\n";
					return;
				}
				tStructMember member;
				member.position = member_index++;
				member.name = member_name;
				if (member_data == "")
				{
					for (i32 i = 0; i < bytes; i++)
						member.data.push_back(0x00);
				}
				else
				{
					auto tokens = member_data.tokenize(",");
					if (tokens.count() == 1)
					{
						String tok = tokens.next();
						if (tok.isNumeric())
						{
							u8 data = (u8)tok.toInt();
							for (i32 i = 0; i < bytes; i++)
								member.data.push_back(data);
						}
						else
						{
							std::cout << "Invalid definition inside struct. Member data must be numeric: " << line << "\n";
							return;
						}
					}
					else
					{
						if (tokens.count() != bytes)
						{
							std::cout << "Invalid definition inside struct. Member data count and size mismatch: " << line << "\n";
							return;
						}
						while (tokens.hasNext())
						{
							String tok = tokens.next();
							if (tok.isNumeric())
							{
								u8 data = (u8)tok.toInt();
								member.data.push_back(data);
							}
							else
							{
								std::cout << "Invalid definition inside struct. Member data must be numeric: " << line << "\n";
								return;
							}
						}
					}
				}
				struct_def.members.push_back(member);
			}
			m_lines.clear();
			m_lines = newLines;

			// for (auto& str : m_structDefs)
			// {
			//     std::cout << str.name << "\n";
			//     for(auto& d : str.memberData)
			//     {
			//         std::cout << "  " << d.first << "  ";
			//         for (auto& b : d.second)
			//             std::cout << String::getHexStr(b) << " ";
			//     }
			//     std::cout << "\n";
			// }
			// std::cin.get();
		}

		void Assembler::parseStructInstances(void)
		{
			std::vector<String> newLines;
			String lineEdit;
			for (auto& line : m_rawDataSection)
			{
				lineEdit = line;
				lineEdit.trim();
				if (!lineEdit.startsWith("$"))
				{
					continue;
				}
				String symbolName = lineEdit.new_substr(0, lineEdit.indexOf(" "));
				symbolName.trim();
				lineEdit.substr(lineEdit.indexOf(" ") + 1);
				lineEdit.trim();
				String initialization_data = "";
				bool has_init_data = false;
				if (lineEdit.startsWith("<") && lineEdit.contains("="))
				{
					initialization_data = lineEdit.new_substr(lineEdit.indexOf("=") + 1).trim();
					if (initialization_data.startsWith("(") && initialization_data.endsWith(")"))
					{
						initialization_data.substr(1, initialization_data.len() - 1).trim();
						has_init_data = initialization_data != "";
					}
					else
					{
						std::cout << "Invalid initialization data: " << lineEdit << "\n";
						return;
					}
					lineEdit.substr(0, lineEdit.indexOf("=")).trim();
				}
				if (lineEdit.startsWith("<") && lineEdit.endsWith(">") && lineEdit.len() > 2)
				{
					lineEdit = lineEdit.substr(1, lineEdit.len() - 1);
					std::vector<u8> init_data;
					if (has_init_data)
					{
						auto tokens = initialization_data.tokenize(",");
						while (tokens.hasNext())
						{
							String tok = tokens.next();
							if (!tok.isNumeric())
							{
								std::cout << "Invalid initialization data: " << lineEdit << "\n";
								return;
							}
							init_data.push_back((u8)tok.toInt());
						}
					}
					tStructDefinition struct_def;
					bool found = false;
					for (auto& _struct : m_structDefs)
					{
						if (_struct.name == lineEdit)
						{
							struct_def = _struct;
							found = true;
							break;
						}
					}
					if (!found)
					{
						std::cout << "Unknown Structure name: " << lineEdit << "\n";
						return;
					}
					if (has_init_data && struct_def.size != init_data.size())
					{
						std::cout << "Structure size must match initialization data size: " << lineEdit << "\n";
						return;
					}
					i32 data_index = 0;
					newLines.push_back("!" + symbolName);
					for (auto& member : struct_def.members)
					{
						String newLine = symbolName;
						newLine.add(".").add(member.name).add(" ");
						for (i32 i = 0; i < member.data.size(); i++, data_index++)
						{
							if (has_init_data)
								newLine.add(String::getHexStr(init_data[data_index], true, 2));
							else
								newLine.add(String::getHexStr(member.data[i], true, 2));
							newLine.add(",");
						}
						newLine.substr(0, newLine.len() - 1);
						newLines.push_back(newLine);
					}
					continue;
				}
				newLines.push_back(line);
			}
			m_rawDataSection.clear();
			m_rawDataSection = newLines;
		}



		void Assembler::parseExportSpecifications(void)
		{
			std::vector<String> newLines;
			String lineEdit;
			for (auto& line : m_lines)
			{
				lineEdit = line;
				if (!lineEdit.new_toLower().trim().startsWith("@export "))
				{
					newLines.push_back(line);
					continue;
				}
				lineEdit.trim().substr(8).trim();
				if (!lineEdit.contains(" "))
				{
					std::cout << "Invalid @export directive: " << line << "\n";
					return;
				}
				String exportName = lineEdit.new_substr(0, lineEdit.indexOf(" ")).trim();
				String exportPath = lineEdit.new_substr(lineEdit.indexOf(" ") + 1).trim();
				m_exports[exportName] = { exportPath, {  } };
			}
			m_lines.clear();
			m_lines = newLines;
		}

		void Assembler::createExports(void)
		{
			std::vector<String> newLines;
			String lineEdit;
			auto exportExists = [](const std::unordered_map<String, tExportSpec>& exportList, const String& exportName) -> bool {
				return exportList.count(exportName) > 0;
			};
			bool export_start = false;
			String open_export = "";
			for (auto& line : m_lines)
			{
				lineEdit = line;
				lineEdit.trim();
				if (lineEdit.new_toLower().startsWith("@export_comment "))
				{
					if (export_start)
					{
						std::cout << "Invalid @export_comment directive inside an open raw export block: " << line << "\n";
						return;
					}
					lineEdit.substr(16).trim();
					if (!lineEdit.contains(" "))
					{
						std::cout << "Invalid @export_comment directive: " << line << "\n";
						return;
					}
					String exportName = lineEdit.new_substr(0, lineEdit.indexOf(" ")).trim();
					String exportComment = lineEdit.new_substr(lineEdit.indexOf(" ") + 1).trim();
					if (!exportExists(m_exports, exportName))
					{
						std::cout << "Invalid export name in @export_comment directive: " << line << "\n";
						return;
					}
					if (!exportComment.startsWith("\"") || !exportComment.endsWith("\""))
					{
						std::cout << "Invalid export comment in @export_comment directive: " << line << "\n";
						return;
					}
					exportComment.substr(1, exportComment.len() - 1).replaceAll("\\n", "\n");
					m_exports[exportName].lines.push_back(String("##").add(exportComment));
				}
				else if (lineEdit.startsWith("@raw_export_start "))
				{
					if (export_start)
					{
						std::cout << "Error: raw export block already open: " << line << "\n";
						return;
					}
					lineEdit.substr(18).trim();
					if (lineEdit.len() <= 0)
					{
						std::cout << "Missing export name in @raw_export_start directive: " << line << "\n";
						return;
					}
					if (!exportExists(m_exports, lineEdit))
					{
						std::cout << "Invalid export name in @raw_export_start directive: " << line << "\n";
						return;
					}
					export_start = true;
					open_export = lineEdit;
				}
				else if (lineEdit.startsWith("@raw_export_end"))
				{
					if (!export_start)
					{
						std::cout << "Error: reached @raw_export_end without an open raw export block: " << line << "\n";
						return;
					}
					export_start = false;
					open_export = "";
				}
				else
				{
					if (export_start)
						m_exports[open_export].lines.push_back(line);
					newLines.push_back(line);
				}
			}
			m_lines.clear();
			m_lines = newLines;
		}

		void Assembler::replaceExportBuiltinVars(void)
		{
			if (!saveExports) return;
			auto getVersionStr = []() -> String {
				return String("").add(MAJ_V).add(".").add(MIN_V).add(".").add(BUILD_NR);
			};
			for (auto&[name, exportSpec] : m_exports)
			{
				for (auto& exportLine : exportSpec.lines)
				{
					exportLine.replaceAll("%dasm_version%", getVersionStr());
				}
			}
		}

		void Assembler::createExportFiles(void)
		{
			if (!saveExports) return;
			for (auto[name, exportSpec] : m_exports)
			{
				std::ofstream outFile(exportSpec.fileName.c_str());
				for (auto& line : exportSpec.lines)
					outFile << line << "\n";
				outFile.close();
				std::cout << "Created export file: " << exportSpec.fileName << " (" << name << ")\n";
			}
		}

		void Assembler::saveCurrentStageToFile(void)
		{
			// std::cout << "LINES: " << (int)m_lines.size() << "\n";
			ostd::FileSystem::writeTextFile(Application::args.final_stage_path, m_lines);
		}



		void Assembler::parseSections(void)
		{
			constexpr u8 DATA_SECTION = 0x01;
			constexpr u8 CODE_SECTION = 0x02;

			u8 currentSection = 0x00;

			for (auto& line : m_lines)
			{
				String lineEdit(line);
				lineEdit.trim();
				if (lineEdit.startsWith(".srcfile ") || lineEdit.startsWith(".loc "))
				{
					// Source markers: the files are kept, the locations only in the code.
					if (lineEdit.startsWith(".srcfile "))
						parseSourceMarker(lineEdit, false);
					else if (currentSection == CODE_SECTION)
						m_rawCodeSection.push_back(lineEdit);
					continue;
				}
				if (lineEdit.startsWith(".data"))
					currentSection = DATA_SECTION;
				else if (lineEdit.startsWith(".code"))
					currentSection = CODE_SECTION;
				else if (lineEdit.startsWith(".fixed "))
				{
					if (lineEdit.len() < 8)
					{
						//TODO: Error
						std::cout << "Invalid .fixed value: " << lineEdit << "\n";
						return;
					}
					lineEdit = lineEdit.substr(7);
					lineEdit.trim();
					if (!lineEdit.contains(","))
					{
						//TODO: Error
						std::cout << "Invalid .fixed value: " << lineEdit << "\n";
						return;
					}
					String fixedSizeEdit = lineEdit.new_substr(0, lineEdit.indexOf(","));
					fixedSizeEdit.trim();
					lineEdit = lineEdit.substr(lineEdit.indexOf(",") + 1);
					lineEdit.trim();
					if (!lineEdit.isNumeric())
					{
						//TODO: Error
						std::cout << "Invalid .fixed size value: " << lineEdit << "\n";
						return;
					}
					m_fixedFillValue = lineEdit.toInt();
					if (!fixedSizeEdit.isNumeric())
					{
						//TODO: Error
						std::cout << "Invalid .fixed fill value: " << lineEdit << "\n";
						return;
					}
					m_fixedSize = cast<u32>(fixedSizeEdit.toInt());
					continue;
				}
				else if (lineEdit.startsWith(".entry "))
				{
					if (lineEdit.len() < 8)
					{
						//TODO: Error
						std::cout << "Invalid .entry value: " << lineEdit << "\n";
						return;
					}
					lineEdit.substr(7).trim();
					m_entry_lbl = lineEdit;
					continue;
				}
				else if (lineEdit.startsWith(".header "))
				{
					if (lineEdit.len() < 9)
					{
						//TODO: Error
						std::cout << "Invalid .header value: " << lineEdit << "\n";
						return;
					}
					lineEdit.substr(8).trim();
					m_headerStr = lineEdit;
					continue;
				}
				else if (lineEdit.startsWith(".load "))
				{
					if (lineEdit.len() < 7)
					{
						//TODO: Error
						std::cout << "Invalid .load value: " << lineEdit << "\n";
						return;
					}
					lineEdit = lineEdit.substr(6);
					lineEdit.trim();
					if (!lineEdit.isNumeric())
					{
						//TODO: Error
						std::cout << "Invalid .load value: " << lineEdit << "\n";
						return;
					}
					m_loadAddress = cast<u32>(lineEdit.toInt()) & data::AddressMask;
					m_currentDataAddr = m_loadAddress + EntryJumpSize;
					continue;
				}
				else if (lineEdit.startsWith("."))
				{
					//TODO: Error
					std::cout << "Invalid section: " << lineEdit << "\n";
					return;
				}
				else
				{
					if (currentSection == DATA_SECTION)
						m_rawDataSection.push_back(line);
					else if (currentSection == CODE_SECTION)
						m_rawCodeSection.push_back(line);
					else
					{
						//TODO: Error
						std::cout << "Invalid section: " << lineEdit << "\n";
						return;
					}
				}
			}
		}

		bool Assembler::parseSourceMarker(const String& line, bool inCode)
		{
			// .srcfile <index> <path>
			// .loc <index> <line> [<inline depth> [<statement: 1, 0 for a continuation>]]
			// .loc -   (no location)
			std::string text = String(line).new_trim().cpp_str();
			if (text.rfind(".srcfile ", 0) == 0)
			{
				text = text.substr(9);
				const size_t space = text.find(' ');
				if (space == std::string::npos)
					return true;
				const i32 index = std::atoi(text.substr(0, space).c_str());
				const String path = String(text.substr(space + 1)).trim();
				if (m_sourceFiles.count(index) == 0)
				{
					tSourceFile file;
					file.path = path;
					std::ifstream in(path.cpp_str(), std::ios::binary);
					if (in)
					{
						file.text = String(std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()));
						file.loaded = true;
					}
					m_sourceFiles[index] = file;
				}
				return true;
			}
			if (text.rfind(".loc ", 0) != 0)
				return false;
			if (!inCode)
				return true;
			text = text.substr(5);
			if (text.size() > 0 && text[0] == '-')
			{
				m_locFile = -1;
				m_locLine = 0;
				m_locInline = 0;
				m_locStatement = false;
				return true;
			}
			// The 4th number: 0 for a continuation (the rest of a line, e.g. after an inlined
			// sub): not the start of a statement.
			i32 file = -1, lineNr = 0, depth = 0, statement = 1;
			if (std::sscanf(text.c_str(), "%d %d %d %d", &file, &lineNr, &depth, &statement) < 2)
				return true;
			if (file != m_locFile || lineNr != m_locLine || depth != m_locInline)
				m_locStatement = (statement != 0);
			m_locFile = file;
			m_locLine = lineNr;
			m_locInline = cast<u8>(std::clamp(depth, 0, 255));
			return true;
		}

		void Assembler::parseDataSection(void)
		{
			// $symbol in a data list: the 4-byte address of a data symbol (big endian), patched
			// below once every data symbol has its address.
			struct tDataRef { String entry; u32 offset; String target; String line; };
			std::vector<tDataRef> dataRefs;
			for (auto& line : m_rawDataSection)
			{
				String lineEdit(line);
				tSymbol symbol;
				String symbolName = "";
				bool array = false;
				if (lineEdit.startsWith("!"))
				{
					if (lineEdit.contains(" "))
					{
						std::cout << "Invalid phantom data entry: " << lineEdit << "\n";
						continue;
					}
					lineEdit.substr(1).trim();
					symbol.bytes.clear();
					symbol.address = m_currentDataAddr;
					m_symbolTable[lineEdit] = symbol;
					continue;
				}
				if (!lineEdit.startsWith("$"))
				{
					std::cout << "Invalid data entry (name must start with $): " << line << "\n";
					continue;
				}
				if (lineEdit.contains(":") && (!lineEdit.contains("\"") || lineEdit.indexOf(":") < lineEdit.indexOf("\"")))
				{
					if (lineEdit.indexOf(":") < 2 || lineEdit.indexOf(":") == lineEdit.len() - 1)
					{
						std::cout << "Invalid array data entry: " << line << "\n";
						continue;
					}
					symbolName = lineEdit.new_substr(0, lineEdit.indexOf(":")).trim();
					lineEdit.substr(lineEdit.indexOf(":") + 1).trim();
					if (!lineEdit.isNumeric())
					{
						std::cout << "Invalid array data entry size (must be numeric): " << line << "\n";
						continue;
					}
					array = true;
				}
				else if (lineEdit.indexOf(" ") >= 2)
				{
					symbolName = lineEdit.new_substr(0, lineEdit.indexOf(" ")).trim();
					lineEdit.substr(lineEdit.indexOf(" ") + 1).trim();
				}
				else
				{
					std::cout << "Invalid data entry1: " << line << "\n";
					continue;
				}

				if (array)
				{
					u32 array_size = cast<u32>(lineEdit.toInt());
					if (array_size == 0)
					{
						std::cout << "Invalid array data entry size (must be greater than 0): " << line << "\n";
						continue;
					}
					// $name:N: N zero bytes, reserved directly (not as an "0x00, 0x00, ..." list to parse:
					// that was very slow for big arrays, e.g. the kernel's process table)
					symbol.bytes.assign(array_size, 0x00);
					symbol.address = m_currentDataAddr;
					m_currentDataAddr += array_size;
					m_symbolTable[symbolName] = symbol;
					continue;
				}

				if (lineEdit.isNumeric())
				{
					// union valueSplit {
					//     u16 value;
					//     u8 bytes[2];
					// } split;
					// split.value = lineEdit.toInt();
					// symbol.bytes.push_back(split.bytes[0]);
					// symbol.bytes.push_back(split.bytes[1]);
					// symbol.address = m_currentDataAddr;
					// m_currentDataAddr += 2;
					i8 value = lineEdit.toInt();
					symbol.bytes.push_back(value);
					symbol.address = m_currentDataAddr;
					m_currentDataAddr += 1;
					m_symbolTable[symbolName] = symbol;
					continue;
				}
				else if (lineEdit.startsWith("\"") && lineEdit.endsWith("\"") && lineEdit.len() > 2)
				{
					lineEdit = lineEdit.substr(1, lineEdit.len() - 1);
					for (auto c : lineEdit)
						symbol.bytes.push_back((u8)c);
					symbol.bytes.push_back((u8)0);   //NULL Termination
					symbol.address = m_currentDataAddr;
					m_currentDataAddr += symbol.bytes.size();
					m_symbolTable[symbolName] = symbol;
					continue;
				}
				else if (lineEdit.contains(",") || (lineEdit.startsWith("$") && !lineEdit.contains(" ")))
				{
					auto tokens = lineEdit.tokenize(",");
					if (tokens.count() < 2 && !lineEdit.startsWith("$"))
					{
						std::cout << "Invalid data entry2: " << line << "\n";
						return;
					}
					for (auto& token : tokens)
					{
						lineEdit = token;
						lineEdit.trim();
						if (lineEdit.startsWith("$"))
						{
							dataRefs.push_back({ symbolName, cast<u32>(symbol.bytes.size()), lineEdit, line });
							for (i32 i = 0; i < data::WordSize; i++)
								symbol.bytes.push_back(0x00);
							continue;
						}
						if (!lineEdit.isNumeric())
						{
							std::cout << "Invalid byte in data entry: " << lineEdit << "\n";
							return;
						}
						symbol.bytes.push_back((u8)lineEdit.toInt());
					}
					symbol.address = m_currentDataAddr;
					m_currentDataAddr += symbol.bytes.size();
					m_symbolTable[symbolName] = symbol;
					continue;
				}
				else
				{
					std::cout << "Invalid data entry3: " << line << "\n";
					continue;
				}
			}

			for (auto& ref : dataRefs)
			{
				if (m_symbolTable.count(ref.target) == 0)
				{
					// (maybe a code label: once the code is parsed)
					m_codeDataRefs.push_back({ ref.entry, ref.offset, ref.target, ref.line });
					continue;
				}
				const u32 address = m_symbolTable[ref.target].address;
				auto& bytes = m_symbolTable[ref.entry].bytes;
				for (i32 i = 0; i < data::WordSize; i++)
					bytes[ref.offset + i] = cast<u8>(address >> (8 * (data::WordSize - 1 - i)));
			}
			for (auto& symbol : m_symbolTable)
			{
				m_dataSize += symbol.second.bytes.size();
			}
		}

		void Assembler::parseCodeSection(void)
		{
			for (auto& line : m_rawCodeSection)
			{
				String lineEdit(line);
				u32 commaCount = lineEdit.count(",");
				u32 spaceCount = lineEdit.count(" ");
				if (lineEdit.endsWith(":") && commaCount == 0 && spaceCount == 0) //Labels
				{
					lineEdit = lineEdit.substr(0, lineEdit.len() - 1);
					lineEdit.trim();
					m_labelTable["$" + lineEdit] = { { }, 0x0000 };
					continue;
				}
			}

			tDisassemblyLine _disassembly_line;
			// Every instruction gets the location of the last .loc marker.
			auto l_push = [](tDisassemblyLine line) {
				line.srcFile = m_locFile;
				line.srcLine = m_locLine;
				line.inlineDepth = m_locInline;
				line.statement = m_locStatement && m_locFile >= 0;
				m_locStatement = false;
				m_disassembly.push_back(line);
			};
			for (auto& line : m_rawCodeSection)
			{
				String lineEdit(line);
				if (lineEdit.startsWith(".loc "))
				{
					parseSourceMarker(lineEdit, true);
					continue;
				}
				u32 commaCount = lineEdit.count(",");
				u32 spaceCount = lineEdit.count(" ");
				if (lineEdit.endsWith(":") && commaCount == 0 && spaceCount == 0) //Labels
				{
					// _disassembly_line.addr = m_dataSize + m_loadAddress + m_code.size() + EntryJumpSize;
					// _disassembly_line.code = lineEdit;
					// l_push(_disassembly_line);
					lineEdit = lineEdit.substr(0, lineEdit.len() - 1);
					lineEdit.trim();
					m_labelTable["$" + lineEdit].address = m_dataSize + m_loadAddress + m_code.size() + EntryJumpSize;
					continue;
				}
				else if (lineEdit.startsWith("%low ")) //Low level code injection
				{
					_disassembly_line.addr = m_dataSize + m_loadAddress + m_code.size() + EntryJumpSize;
					lineEdit.substr(4).trim();
					auto tok = lineEdit.tokenize();
					for (auto& token : tok)
					{
						if (!token.isNumeric())
						{
							std::cout << "Invalid code in .low directive. Must be numeric byte strem, space-separated: " << line << "\n";
							return;
						}
						m_code.push_back((i8)token.toInt());
					}
					_disassembly_line.code = lineEdit;
					_disassembly_line.code.add(" (%low)");
					l_push(_disassembly_line);
					continue;
				}
				else if (commaCount == 0 && spaceCount <= 0) //0 Operands
				{
					_disassembly_line.addr = m_dataSize + m_loadAddress + m_code.size() + EntryJumpSize;
					String _tmp_edit(lineEdit);
					if (_tmp_edit.toLower().trim().startsWith("debug_"))
						parseDebugOperands(lineEdit);
					else
						parse0Operand(lineEdit);
					_disassembly_line.code = lineEdit;
					l_push(_disassembly_line);
					continue;
				}
				else if (commaCount == 0) //1 Operands
				{
					_disassembly_line.addr = m_dataSize + m_loadAddress + m_code.size() + EntryJumpSize;
					lineEdit = replaceSymbols(lineEdit);
					String _tmp_edit(lineEdit);
					if (_tmp_edit.toLower().trim().startsWith("debug_"))
						parseDebugOperands(lineEdit);
					else
						parse1Operand(lineEdit);
					_disassembly_line.code = lineEdit;
					l_push(_disassembly_line);
					continue;
				}
				else if (commaCount == 1) //2 Operands
				{
					_disassembly_line.addr = m_dataSize + m_loadAddress + m_code.size() + EntryJumpSize;
					lineEdit = replaceSymbols(lineEdit);
					String _tmp_edit(lineEdit);
					if (_tmp_edit.toLower().trim().startsWith("debug_"))
						parseDebugOperands(lineEdit);
					else
						parse2Operand(lineEdit);
					_disassembly_line.code = lineEdit;
					l_push(_disassembly_line);
					continue;
				}
				else if (commaCount == 2) // 3 Operands
				{
					_disassembly_line.addr = m_dataSize + m_loadAddress + m_code.size() + EntryJumpSize;
					lineEdit = replaceSymbols(lineEdit);
					String _tmp_edit(lineEdit);
					if (_tmp_edit.toLower().trim().startsWith("debug_"))
						parseDebugOperands(lineEdit);
					else
						parse3Operand(lineEdit);
					_disassembly_line.code = lineEdit;
					l_push(_disassembly_line);
					continue;
				}
				else
				{
					std::cout << "Invalid syntax: " << lineEdit << "\n";
					return;
				}
			}
		}



		void Assembler::parseDebugOperands(String line)
		{
			if (String(line).toLower().startsWith("debug_print"))
			{
				// Always assembled (not only in debug mode): the string goes to the host's terminal.
				String lineEdit(line);
				String opEdit(lineEdit.new_substr(lineEdit.indexOf(" ") + 1));
				opEdit.trim();
				i32 word = 0x00000000;
				m_code.push_back(0x00);
				eOperandType opType = parseOperand(opEdit, word);
				if (opType == eOperandType::Immediate || opType == eOperandType::Label)
				{
					m_code[m_code.size() - 1] = data::OpCodes::DEBUG_PrintImm;
					pushWord(word);
				}
				else if (opType == eOperandType::Register)
				{
					m_code[m_code.size() - 1] = data::OpCodes::DEBUG_PrintReg;
					m_code.push_back((u8)word);
				}
				else
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Register or Immediate (Label) required\n";
					exit(1);
				}
				return;
			}
			if (String(line).toLower().startsWith("debug_drx_load") || String(line).toLower().startsWith("debug_drx_unload"))
			{
				// Always assembled: they tell the debugger where a DRX program is (a no-op without one).
				const bool load = String(line).toLower().startsWith("debug_drx_load");
				String lineEdit(line);
				String opEdit(lineEdit.indexOf(" ") > 0 ? lineEdit.new_substr(lineEdit.indexOf(" ") + 1) : String(""));
				opEdit.trim();
				i32 word = 0x00000000;
				if (parseOperand(opEdit, word) != eOperandType::Register)
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Register required\n";
					exit(1);
				}
				m_code.push_back(load ? data::OpCodes::DEBUG_DrxLoad : data::OpCodes::DEBUG_DrxUnload);
				m_code.push_back((u8)word);
				return;
			}
			if (!debugMode)
				return;
			if (String(line).toLower().startsWith("debug_break"))
			{
				m_code.push_back(data::OpCodes::DEBUG_Break);
				return;
			}
			else if (String(line).toLower().startsWith("debug_ram_dump"))
			{
				m_code.push_back(data::OpCodes::DEBUG_DumpRAM);
				return;
			}
			else if (String(line).toLower().startsWith("debug_profile_stop"))
			{
				m_code.push_back(data::OpCodes::DEBUG_StopProfile);
				return;
			}
			else if (String(line).toLower().startsWith("debug_profile_start"))
			{
				String lineEdit(line);
				String instEdit(lineEdit.new_substr(0, lineEdit.indexOf(" ")));
				instEdit.trim().toLower();
				String opEdit(lineEdit.new_substr(lineEdit.indexOf(" ") + 1));
				opEdit.trim();
				i32 word1 = 0x00000000;
				i32 word2 = 0x00000000;
				auto st = opEdit.tokenize(",");
				eOperandType opType1 = parseOperand(st.next(), word1);
				if (opType1 == eOperandType::Immediate)
				{
					eOperandType opType2 = parseOperand(st.next(), word2);
					switch (opType2)
					{
						case eOperandType::Immediate:
							m_code.push_back(data::OpCodes::DEBUG_StartProfile);
							m_code.push_back(static_cast<u8>(word1));
							m_code.push_back(static_cast<u8>(word2));
						break;
						default:
							std::cout << "Invalid operand2 type; " << line << " (" << opEdit << ")\n";
							exit(1);
						break;
					}
				}
				else
				{
					std::cout << "Invalid operand1 type; " << line << " (" << opEdit << ")\n";
					exit(1);
				}

				return;
			}
		}

		void Assembler::parse0Operand(String line)
		{
			if (parseSys(line))
				return;
			if (String(line).toLower().startsWith("nop"))
			{
				m_code.push_back(data::OpCodes::NoOp);
				return;
			}
			else if (String(line).toLower().startsWith("ret"))
			{
				m_code.push_back(data::OpCodes::Ret);
				return;
			}
			else if (String(line).toLower().startsWith("rti"))
			{
				m_code.push_back(data::OpCodes::RetInt);
				return;
			}
			else if (String(line).toLower().startsWith("hlt"))
			{
				m_code.push_back(data::OpCodes::Halt);
				return;
			}
			else if (String(line).toLower().startsWith("umode"))
			{
				// Supervisor mode -> user mode (privileged).
				m_code.push_back(data::OpCodes::ModeImm);
				m_code.push_back(0x00);
				return;
			}
		}

		void Assembler::parse1Operand(String line)
		{
			String lineEdit(line);
			String instEdit(lineEdit.new_substr(0, lineEdit.indexOf(" ")));
			instEdit.trim().toLower();
			String opEdit(lineEdit.new_substr(lineEdit.indexOf(" ") + 1));
			opEdit.trim();
			i32 word = 0x00000000;
			if (parseSys(line))
				return;
			if (parseFpu1Operand(line, instEdit, opEdit))
				return;
			if (STDVEC_CONTAINS(cpuExtensions, "extalu"))
			{
				if (instEdit == "notip")
				{
					m_code.push_back(data::OpCodes::Ext02);
					eOperandType opType = parseOperand(opEdit, word);
					if (opType != eOperandType::Register)
					{
						std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Register required\n";
						exit(1);
						return;
					}
					m_code.push_back(hw::cpuext::ExtAlu::OpCodes::notip_reg);
					m_code.push_back((u8)word);
					return;
				}
			}
			else if (instEdit == "notip")
			{
				std::cout << "ExtAlu instruction detected, please add '--extalu' flag to dasm.\n";
				exit(1);
				return;
			}

			if (instEdit == "inc")
			{
				eOperandType opType = parseOperand(opEdit, word);
				if (opType != eOperandType::Register)
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Register required\n";
					exit(1);
					return;
				}
				m_code.push_back(data::OpCodes::IncReg);
				m_code.push_back((u8)word);
				return;
			}
			else if (instEdit == "dec")
			{
				eOperandType opType = parseOperand(opEdit, word);
				if (opType != eOperandType::Register)
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Register required\n";
					exit(1);
					return;
				}
				m_code.push_back(data::OpCodes::DecReg);
				m_code.push_back((u8)word);
				return;
			}
			else if (instEdit == "arg")
			{
				eOperandType opType = parseOperand(opEdit, word);
				if (opType != eOperandType::Register)
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Register required\n";
					exit(1);
					return;
				}
				m_code.push_back(data::OpCodes::ArgReg);
				m_code.push_back((u8)word);
				return;
			}
			else if (instEdit == "push")
			{
				m_code.push_back(0x00);
				eOperandType opType = parseOperand(opEdit, word);
				if (opType == eOperandType::Immediate || opType == eOperandType::Label)
				{
					// if (opType == eOperandType::Label)
					//     std::cout << String::getHexStr(word, true, 2) << "\n";
					m_code[m_code.size() - 1] = data::OpCodes::PushImm;
					// m_code.push_back(data::OpCodes::PushImm);
					pushWord(word);
				}
				else if (opType == eOperandType::Register)
				{
					// m_code.push_back(data::OpCodes::PushReg);
					m_code[m_code.size() - 1] = data::OpCodes::PushReg;
					m_code.push_back((u8)word);
				}
				else
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Register or Immediate required\n";
					exit(1);
				}
				return;
			}
			else if (instEdit == "pop")
			{
				eOperandType opType = parseOperand(opEdit, word);
				if (opType != eOperandType::Register)
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Register required\n";
					exit(1);
					return;
				}
				m_code.push_back(data::OpCodes::PopReg);
				m_code.push_back((u8)word);
				return;
			}
			else if (instEdit == "call")
			{
				m_code.push_back(0x00);
				eOperandType opType = parseOperand(opEdit, word);
				if (opType == eOperandType::Immediate || opType == eOperandType::Label)
				{
					m_code[m_code.size() - 1] = data::OpCodes::CallImm;
					pushWord(word);
				}
				else if (opType == eOperandType::Register)
				{
					m_code[m_code.size() - 1] = data::OpCodes::CallReg;
					m_code.push_back((u8)word);
				}
				else
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Register or Immediate (Label) required\n";
					exit(1);
				}
				return;
			}
			else if (instEdit == "not")
			{
				eOperandType opType = parseOperand(opEdit, word);
				if (opType != eOperandType::Register)
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Register required\n";
					exit(1);
					return;
				}
				m_code.push_back(data::OpCodes::NotReg);
				m_code.push_back((u8)word);
				return;
			}
			else if (instEdit == "neg")
			{
				eOperandType opType = parseOperand(opEdit, word);
				if (opType != eOperandType::Register)
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Register required\n";
					exit(1);
					return;
				}
				m_code.push_back(data::OpCodes::NegReg);
				m_code.push_back((u8)word);
				return;
			}
			else if (instEdit == "negb")
			{
				eOperandType opType = parseOperand(opEdit, word);
				if (opType != eOperandType::Register)
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Register required\n";
					exit(1);
					return;
				}
				m_code.push_back(data::OpCodes::NegByteReg);
				m_code.push_back((u8)word);
				return;
			}
			else if (instEdit == "jmp")
			{
				m_code.push_back(data::OpCodes::Jmp);
				eOperandType opType = parseOperand(opEdit, word);
				if (opType != eOperandType::Label && opType != eOperandType::Immediate)
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Immediate (or label) required\n";
					exit(1);
					return;
				}
				pushWord(word);
				return;
			}
			else if (instEdit == "int")
			{
				m_code.push_back(0x00);
				eOperandType opType = parseOperand(opEdit, word);
				if (opType == eOperandType::Immediate)
				{
					m_code[m_code.size() - 1] = data::OpCodes::IntImm;
					m_code.push_back((u8)word);
				}
				else if (opType == eOperandType::Register)
				{
					m_code[m_code.size() - 1] = data::OpCodes::IntReg;
					m_code.push_back((u8)word);
				}
				else
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Register or Immediate required\n";
					exit(1);
					return;
				}
				return;
			}
			else if (instEdit == "zflg")
			{
				eOperandType opType = parseOperand(opEdit, word);
				if (opType != eOperandType::Immediate)
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Immediate required\n";
					exit(1);
					return;
				}
				m_code.push_back(data::OpCodes::ZeroFlag);
				m_code.push_back((u8)word);
				return;
			}
			else if (instEdit == "sflg")
			{
				eOperandType opType = parseOperand(opEdit, word);
				if (opType != eOperandType::Immediate)
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Immediate required\n";
					exit(1);
					return;
				}
				m_code.push_back(data::OpCodes::SetFlag);
				m_code.push_back((u8)word);
				return;
			}
			else if (instEdit == "tflg")
			{
				eOperandType opType = parseOperand(opEdit, word);
				if (opType != eOperandType::Immediate)
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Immediate required\n";
					exit(1);
					return;
				}
				m_code.push_back(data::OpCodes::ToggleFlag);
				m_code.push_back((u8)word);
				return;
			}
			else
			{
				std::cout << "Unknown instruction 1; " << line << " (" << instEdit << ")\n";
				exit(1);
			}
		}

		void Assembler::parse2Operand(String line)
		{
			String lineEdit(line);
			String instEdit(lineEdit.new_substr(0, lineEdit.indexOf(" ")));
			instEdit.trim().toLower();
			String opEdit(lineEdit.new_substr(lineEdit.indexOf(" ") + 1));
			opEdit.trim();
			i32 word = 0x00000000;
			if (parseSys(line))
				return;
			auto st = opEdit.tokenize(",");
			{
				auto fst = opEdit.tokenize(",");
				const String op1 = fst.next();
				const String op2 = fst.next();
				if (parseFpu2Operand(line, instEdit, op1, op2))
					return;
			}
			if (STDVEC_CONTAINS(cpuExtensions, "extalu"))
			{
				auto st = opEdit.tokenize(",");
				if (instEdit == "addipu" || instEdit == "subipu" || instEdit == "mulipu" || instEdit == "divipu" || instEdit == "addip" || instEdit == "subip" || instEdit == "mulip" || instEdit == "divip" || instEdit == "orip" || instEdit == "andip" || instEdit == "xorip")
				{
					m_code.push_back(data::OpCodes::Ext02);
					m_code.push_back(0x00);
					eOperandType opType = parseOperand(st.next(), word);
					if (opType != eOperandType::Register)
					{
						std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Register required\n";
						exit(1);
						return;
					}
					m_code.push_back((u8)word);
					opType = parseOperand(st.next(), word);

					if (opType == eOperandType::Immediate)
					{
						if (instEdit == "addip") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::addip_imm_in_reg;
						else if (instEdit == "subip") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::subip_imm_in_reg;
						else if (instEdit == "mulip") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::mulip_imm_in_reg;
						else if (instEdit == "divip") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::divip_imm_in_reg;
						else if (instEdit == "addipu") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::addipu_imm_in_reg;
						else if (instEdit == "subipu") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::subipu_imm_in_reg;
						else if (instEdit == "mulipu") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::mulipu_imm_in_reg;
						else if (instEdit == "divipu") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::divipu_imm_in_reg;
						else if (instEdit == "orip") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::orip_imm_in_reg;
						else if (instEdit == "andip") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::andip_imm_in_reg;
						else if (instEdit == "xorip") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::xorip_imm_in_reg;
						pushWord(word);
					}
					else if (opType == eOperandType::Register)
					{
						if (instEdit == "addip") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::addip_reg_in_reg;
						else if (instEdit == "subip") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::subip_reg_in_reg;
						else if (instEdit == "mulip") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::mulip_reg_in_reg;
						else if (instEdit == "divip") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::divip_reg_in_reg;
						else if (instEdit == "addipu") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::addipu_reg_in_reg;
						else if (instEdit == "subipu") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::subipu_reg_in_reg;
						else if (instEdit == "mulipu") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::mulipu_reg_in_reg;
						else if (instEdit == "divipu") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::divipu_reg_in_reg;
						else if (instEdit == "orip") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::orip_reg_in_reg;
						else if (instEdit == "andip") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::andip_reg_in_reg;
						else if (instEdit == "xorip") m_code[m_code.size() - 2] = hw::cpuext::ExtAlu::OpCodes::xorip_reg_in_reg;
						m_code.push_back((u8)word);
					}
					else
					{
						std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Immediate or register required\n";
						exit(1);
						return;
					}
					return;
				}
			}
			else if (instEdit == "addipu" || instEdit == "subipu" || instEdit == "mulipu" || instEdit == "divipu" || instEdit == "addip" || instEdit == "subip" || instEdit == "mulip" || instEdit == "divip"
						|| instEdit == "orip" || instEdit == "andip" || instEdit == "xorip" || instEdit == "notip")
			{
				std::cout << "ExtAlu instruction detected, please add '--extalu' flag to dasm.\n";
				exit(1);
				return;
			}

			if (instEdit == "mov")
			{
				m_code.push_back(0x00);
				i32 word1 = 0x00000000;
				i32 word2 = 0x00000000;
				eOperandType opType1 = parseOperand(st.next(), word1);
				if (opType1 == eOperandType::Register)
				{
					m_code.push_back((u8)word1);
					eOperandType opType2 = parseOperand(st.next(), word2);
					switch (opType2)
					{
						case eOperandType::Immediate:
						case eOperandType::Label:
							m_code[m_code.size() - 2] = data::OpCodes::MovImmReg;
							pushWord(word2);
						break;
						case eOperandType::Register:
							m_code[m_code.size() - 2] = data::OpCodes::MovRegReg;
							m_code.push_back((u8)word2);
						break;
						case eOperandType::DerefMemory:
							m_code[m_code.size() - 2] = data::OpCodes::MovMemReg;
							pushWord(word2);
						break;
						case eOperandType::DerefRegister:
							m_code[m_code.size() - 2] = data::OpCodes::MovDerefRegReg;
							m_code.push_back((u8)word2);
							return;
						break;
						default:
							std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
							exit(1);
						break;
					}
				}
				else if (opType1 == eOperandType::DerefMemory)
				{
					pushWord(word1);
					eOperandType opType2 = parseOperand(st.next(), word2);
					switch (opType2)
					{
						case eOperandType::Register:
							m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::MovRegMem;
							m_code.push_back((u8)word2);
						break;
						case eOperandType::DerefRegister:
							m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::MovDerefRegMem;
							m_code.push_back((u8)word2);
						break;
						case eOperandType::Immediate:
						case eOperandType::Label:
							m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::MovImmMem;
							pushWord(word2);
						break;
						default:
							std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
							exit(1);
						break;
					}
				}
				else if (opType1 == eOperandType::DerefRegister)
				{
					m_code.push_back((u8)word1);
					eOperandType opType2 = parseOperand(st.next(), word2);
					switch (opType2)
					{
						case eOperandType::Register:
							m_code[m_code.size() - 2] = data::OpCodes::MovRegDerefReg;
							m_code.push_back((u8)word2);
						break;
						case eOperandType::DerefMemory:
							m_code[m_code.size() - 2] = data::OpCodes::MovMemDerefReg;
							pushWord(word2);
						break;
						case eOperandType::Immediate:
						case eOperandType::Label:
							m_code[m_code.size() - 2] = data::OpCodes::MovImmDerefReg;
							pushWord(word2);
						break;
						case eOperandType::DerefRegister:
							m_code[m_code.size() - 2] = data::OpCodes::MovDerefRegDerefReg;
							m_code.push_back((u8)word2);
							return;
						break;
						default:
							std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
							exit(1);
						break;
					}
				}
				else
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
					exit(1);
				}
				return;
			}
			else if (instEdit == "movb")
			{
				m_code.push_back(0x00);
				i32 word1 = 0x00000000;
				i32 word2 = 0x00000000;
				eOperandType opType1 = parseOperand(st.next(), word1);
				if (opType1 == eOperandType::DerefMemory)
				{
					pushWord(word1);
					eOperandType opType2 = parseOperand(st.next(), word2);
					switch (opType2)
					{
						case eOperandType::Immediate:
							m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::MovByteImmMem;
							m_code.push_back((u8)word2);
						break;
						case eOperandType::DerefRegister:
							m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::MovByteDerefRegMem;
							m_code.push_back((u8)word2);
						break;
						case eOperandType::Register:
							m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::MovByteRegMem;
							m_code.push_back((u8)word2);
						break;
						default:
							std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
							exit(1);
						break;
					}
				}
				else if (opType1 == eOperandType::DerefRegister)
				{
					m_code.push_back((u8)word1);
					eOperandType opType2 = parseOperand(st.next(), word2);
					switch (opType2)
					{
						case eOperandType::Register:
							m_code[m_code.size() - 2] = data::OpCodes::MovByteRegDerefReg;
							m_code.push_back((u8)word2);
						break;
						case eOperandType::DerefMemory:
							m_code[m_code.size() - 2] = data::OpCodes::MovByteMemDerefReg;
							pushWord(word2);
						break;
						case eOperandType::Immediate:
							m_code[m_code.size() - 2] = data::OpCodes::MovByteImmDerefReg;
							m_code.push_back((u8)word2);
						break;
						case eOperandType::DerefRegister:
							m_code[m_code.size() - 2] = data::OpCodes::MovByteDerefRegDerefReg;
							m_code.push_back((u8)word2);
							return;
						break;
						default:
							std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
							exit(1);
						break;
					}
				}
				else if (opType1 == eOperandType::Register)
				{
					m_code.push_back((u8)word1);
					eOperandType opType2 = parseOperand(st.next(), word2);
					switch (opType2)
					{
						case eOperandType::Immediate:
							m_code[m_code.size() - 2] = data::OpCodes::MovByteImmReg;
							m_code.push_back((u8)word2);
						break;
						case eOperandType::DerefMemory:
							m_code[m_code.size() - 2] = data::OpCodes::MovByteMemReg;
							pushWord(word2);
						break;
						case eOperandType::DerefRegister:
							m_code[m_code.size() - 2] = data::OpCodes::MovByteDerefRegReg;
							m_code.push_back((u8)word2);
							return;
						break;
						default:
							std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
							exit(1);
						break;
					}
				}
				else
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
					exit(1);
				}
				return;
			}
			else if (instEdit == "movw")
			{
				m_code.push_back(0x00);
				i32 word1 = 0x00000000;
				i32 word2 = 0x00000000;
				eOperandType opType1 = parseOperand(st.next(), word1);
				if (opType1 == eOperandType::DerefMemory)
				{
					pushWord(word1);
					eOperandType opType2 = parseOperand(st.next(), word2);
					switch (opType2)
					{
						case eOperandType::Immediate:
							m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::MovWordImmMem;
							pushHalf(word2);
						break;
						case eOperandType::DerefRegister:
							m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::MovWordDerefRegMem;
							m_code.push_back((u8)word2);
						break;
						case eOperandType::Register:
							m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::MovWordRegMem;
							m_code.push_back((u8)word2);
						break;
						default:
							std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
							exit(1);
						break;
					}
				}
				else if (opType1 == eOperandType::DerefRegister)
				{
					m_code.push_back((u8)word1);
					eOperandType opType2 = parseOperand(st.next(), word2);
					switch (opType2)
					{
						case eOperandType::Register:
							m_code[m_code.size() - 2] = data::OpCodes::MovWordRegDerefReg;
							m_code.push_back((u8)word2);
						break;
						case eOperandType::DerefMemory:
							m_code[m_code.size() - 2] = data::OpCodes::MovWordMemDerefReg;
							pushWord(word2);
						break;
						case eOperandType::Immediate:
							m_code[m_code.size() - 2] = data::OpCodes::MovWordImmDerefReg;
							pushHalf(word2);
						break;
						case eOperandType::DerefRegister:
							m_code[m_code.size() - 2] = data::OpCodes::MovWordDerefRegDerefReg;
							m_code.push_back((u8)word2);
							return;
						break;
						default:
							std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
							exit(1);
						break;
					}
				}
				else if (opType1 == eOperandType::Register)
				{
					m_code.push_back((u8)word1);
					eOperandType opType2 = parseOperand(st.next(), word2);
					switch (opType2)
					{
						case eOperandType::Immediate:
							m_code[m_code.size() - 2] = data::OpCodes::MovWordImmReg;
							pushHalf(word2);
						break;
						case eOperandType::DerefMemory:
							m_code[m_code.size() - 2] = data::OpCodes::MovWordMemReg;
							pushWord(word2);
						break;
						case eOperandType::DerefRegister:
							m_code[m_code.size() - 2] = data::OpCodes::MovWordDerefRegReg;
							m_code.push_back((u8)word2);
							return;
						break;
						default:
							std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
							exit(1);
						break;
					}
				}
				else
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
					exit(1);
				}
				return;
			}
			else if (instEdit == "add" || instEdit == "sub" || instEdit == "mul" || instEdit == "div")
			{
				m_code.push_back(0x00);
				eOperandType opType = parseOperand(st.next(), word);
				if (opType != eOperandType::Register)
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Register required\n";
					exit(1);
					return;
				}
				m_code.push_back((u8)word);
				opType = parseOperand(st.next(), word);

				if (opType == eOperandType::Immediate)
				{
					if (instEdit == "add") m_code[m_code.size() - 2] = data::OpCodes::AddImmReg;
					else if (instEdit == "sub") m_code[m_code.size() - 2] = data::OpCodes::SubImmReg;
					else if (instEdit == "mul") m_code[m_code.size() - 2] = data::OpCodes::MulImmReg;
					else if (instEdit == "div") m_code[m_code.size() - 2] = data::OpCodes::DivImmReg;
					pushWord(word);
				}
				else if (opType == eOperandType::Register)
				{
					if (instEdit == "add") m_code[m_code.size() - 2] = data::OpCodes::AddRegReg;
					else if (instEdit == "sub") m_code[m_code.size() - 2] = data::OpCodes::SubRegReg;
					else if (instEdit == "mul") m_code[m_code.size() - 2] = data::OpCodes::MulRegReg;
					else if (instEdit == "div") m_code[m_code.size() - 2] = data::OpCodes::DivRegReg;
					m_code.push_back((u8)word);
				}
				else
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Immediate or register required\n";
					exit(1);
					return;
				}
				return;
			}
			else if (instEdit == "lsh" || instEdit == "rsh" || instEdit == "and" || instEdit == "or" || instEdit == "xor")
			{
				eOperandType opType = parseOperand(st.next(), word);
				if (opType != eOperandType::Register)
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Register required\n";
					exit(1);
					return;
				}
				u8 regAddr = (u8)word;
				opType = parseOperand(st.next(), word);
				if (opType == eOperandType::Immediate)
				{
					if (instEdit == "lsh") m_code.push_back(data::OpCodes::LShiftRegImm);
					else if (instEdit == "rsh") m_code.push_back(data::OpCodes::RShiftRegImm);
					else if (instEdit == "and") m_code.push_back(data::OpCodes::AndRegImm);
					else if (instEdit == "or") m_code.push_back(data::OpCodes::OrRegImm);
					else if (instEdit == "xor") m_code.push_back(data::OpCodes::XorRegImm);
					pushWord(word);
					m_code.push_back((u8)regAddr);
				}
				else if (opType == eOperandType::Register)
				{
					if (instEdit == "lsh") m_code.push_back(data::OpCodes::LShiftRegReg);
					else if (instEdit == "rsh") m_code.push_back(data::OpCodes::RShiftRegReg);
					else if (instEdit == "and") m_code.push_back(data::OpCodes::AndRegReg);
					else if (instEdit == "or") m_code.push_back(data::OpCodes::OrRegReg);
					else if (instEdit == "xor") m_code.push_back(data::OpCodes::XorRegReg);
					m_code.push_back((u8)word);
					m_code.push_back((u8)regAddr);
				}
				else
				{
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Register or immediate required\n";
					exit(1);
					return;
				}
				return;
			}
			else if (instEdit == "jne" || instEdit == "jeq" || instEdit == "jgr" || instEdit == "jls" || instEdit == "jge" || instEdit == "jle"
					|| instEdit == "jgru" || instEdit == "jlsu" || instEdit == "jgeu" || instEdit == "jleu")
			{
				m_code.push_back(0x00);
				eOperandType opType = parseOperand(st.next(), word);
				if (opType != eOperandType::Immediate && opType != eOperandType::Label)
				{
					std::cout << (int)opType << "\n";
					std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  Immediate (or label) required\n";
					exit(1);
					return;
				}
				pushWord(word);
				opType = parseOperand(st.next(), word);

				if (opType == eOperandType::Immediate)
				{
					if (instEdit == "jeq") m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::JmpEqImm;
					else if (instEdit == "jne") m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::JmpNotEqImm;
					else if (instEdit == "jgr") m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::JmpGrImm;
					else if (instEdit == "jls") m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::JmpLessImm;
					else if (instEdit == "jge") m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::JmpGeImm;
					else if (instEdit == "jle") m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::JmpLeImm;
					else if (instEdit == "jgru") m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::JmpGrUImm;
					else if (instEdit == "jlsu") m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::JmpLessUImm;
					else if (instEdit == "jgeu") m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::JmpGeUImm;
					else if (instEdit == "jleu") m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::JmpLeUImm;
					pushWord(word);
				}
				else if (opType == eOperandType::Register)
				{
					if (instEdit == "jeq") m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::JmpEqReg;
					else if (instEdit == "jne") m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::JmpNotEqReg;
					else if (instEdit == "jgr") m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::JmpGrReg;
					else if (instEdit == "jls") m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::JmpLessReg;
					else if (instEdit == "jge") m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::JmpGeReg;
					else if (instEdit == "jle") m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::JmpLeReg;
					else if (instEdit == "jgru") m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::JmpGrUReg;
					else if (instEdit == "jlsu") m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::JmpLessUReg;
					else if (instEdit == "jgeu") m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::JmpGeUReg;
					else if (instEdit == "jleu") m_code[m_code.size() - (1 + data::WordSize)] = data::OpCodes::JmpLeUReg;
					m_code.push_back((u8)word);
				}
				else
				{
					std::cout << "Invalid operand type: " << line << " (" << opEdit << ")  ->  Immediate or register required\n";
					exit(1);
					return;
				}
				return;
			}
			else
			{
				std::cout << "Unknown instruction 2: " << line << " (" << instEdit << ")\n";
				exit(1);
			}
		}

		void Assembler::parse3Operand(String line)
		{
			String lineEdit(line);
			String instEdit(lineEdit.new_substr(0, lineEdit.indexOf(" ")));
			instEdit.trim().toLower();
			String opEdit(lineEdit.new_substr(lineEdit.indexOf(" ") + 1));
			opEdit.trim();
			if (parseSys(line))
				return;
			if (STDVEC_CONTAINS(cpuExtensions, "extmov") && (instEdit == "omov" || instEdit == "omovw" || instEdit == "omovb"))
			{
				// omov* *dreg, reg, offset: a register's value at dreg + offset.
				auto pt = opEdit.tokenize(",");
				if (pt.count() == 3)
				{
					i32 w1 = 0, w2 = 0, w3 = 0;
					String s1 = pt.next(), s2 = pt.next(), s3 = pt.next();
					s1.trim(); s2.trim(); s3.trim();
					if (parseOperand(s1, w1) == eOperandType::DerefRegister && parseOperand(s2, w2) == eOperandType::Register)
					{
						bool word_offset = false;
						if (s3.startsWith("dword") || s3.startsWith("word"))
						{
							s3.substr(s3.startsWith("dword") ? 5 : 4).trim();
							word_offset = true;
						}
						using Ops = hw::cpuext::ExtMov::OpCodes;
						const u8 first = (instEdit == "omov") ? Ops::wreg_in_dreg_immoffw : (instEdit == "omovw" ? Ops::hreg_in_dreg_immoffw : Ops::breg_in_dreg_immoffw);
						const eOperandType t3 = parseOperand(s3, w3);
						m_code.push_back(data::OpCodes::Ext01);
						if (t3 == eOperandType::Immediate)
						{
							m_code.push_back(word_offset ? first : cast<u8>(first + 2));
							m_code.push_back((u8)w1);
							m_code.push_back((u8)w2);
							if (word_offset)
								pushWord(w3);
							else
								m_code.push_back((u8)w3);
						}
						else if (t3 == eOperandType::Register)
						{
							m_code.push_back(cast<u8>(first + 1));
							m_code.push_back((u8)w1);
							m_code.push_back((u8)w2);
							m_code.push_back((u8)w3);
						}
						else
						{
							std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  the offset must be an immediate or a register\n";
							exit(1);
						}
						return;
					}
				}
			}
			if (STDVEC_CONTAINS(cpuExtensions, "extmov"))
			{
				u16 code_offset = 1;
				i32 word1 = 0x00000000;
				i32 word2 = 0x00000000;
				i32 word3 = 0x00000000;
				auto st = opEdit.tokenize(",");
				if (instEdit == "omov")
				{
					m_code.push_back(data::OpCodes::Ext01);
					m_code.push_back(0x00);
					if (st.count() != 3)
					{
						std::cout << "Invalid operand number; " << line << "3  ->  3 required\n";
						exit(1);
						return;
					}
					eOperandType opType1 = parseOperand(st.next(), word1);
					if (opType1 == eOperandType::DerefRegister)
					{
						m_code.push_back((u8)word1);
						code_offset++;
						eOperandType opType2 = parseOperand(st.next(), word2);
						String op3 = st.next();
						bool word_offset = false;
						if (op3.startsWith("dword") || op3.startsWith("word"))
						{
							op3.substr(op3.startsWith("dword") ? 5 : 4).trim();
							word_offset = true;
						}
						eOperandType opType3 = parseOperand(op3, word3);
						switch (opType2)
						{
							case eOperandType::Immediate:
							case eOperandType::Label:
								pushWord(word2);
								code_offset += data::WordSize;
							break;
							case eOperandType::DerefRegister:
								m_code.push_back((u8)word2);
								code_offset++;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
						switch (opType3)
						{
							case eOperandType::Immediate:
							case eOperandType::Label:
								if (word_offset)
								{
									if (opType2 == eOperandType::Immediate || opType2 == eOperandType::Label)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::wimm_in_dreg_immoffw;
									else if (opType2 == eOperandType::DerefRegister)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::wdreg_in_dreg_immoffw;
									else
									{
										std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
										exit(1);
									}
									pushWord(word3);
									code_offset += data::WordSize;
								}
								else
								{
									if (opType2 == eOperandType::Immediate || opType2 == eOperandType::Label)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::wimm_in_dreg_immoffb;
									else if (opType2 == eOperandType::DerefRegister)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::wdreg_in_dreg_immoffb;
									else
									{
										std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
										exit(1);
									}
									m_code.push_back((u8)word3);
									code_offset++;
								}
							break;
							case eOperandType::Register:
								if (opType2 == eOperandType::Immediate || opType2 == eOperandType::Label)
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::wimm_in_dreg_regoff;
								else if (opType2 == eOperandType::DerefRegister)
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::wdreg_in_dreg_regoff;
								else
								{
									std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
									exit(1);
								}
								m_code.push_back((u8)word3);
								code_offset++;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
					}
					else if (opType1 == eOperandType::DerefMemory)
					{
						pushWord(word1);
						code_offset += data::WordSize;
						eOperandType opType2 = parseOperand(st.next(), word2);
						String op3 = st.next();
						bool word_offset = false;
						if (op3.startsWith("dword") || op3.startsWith("word"))
						{
							op3.substr(op3.startsWith("dword") ? 5 : 4).trim();
							word_offset = true;
						}
						eOperandType opType3 = parseOperand(op3, word3);
						switch (opType2)
						{
							case eOperandType::Immediate:
							case eOperandType::Label:
								pushWord(word2);
								code_offset += data::WordSize;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
						switch (opType3)
						{
							case eOperandType::Immediate:
							case eOperandType::Label:
								if (word_offset)
								{
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::wimm_in_mem_immoffw;
									pushWord(word3);
									code_offset += data::WordSize;
								}
								else
								{
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::wimm_in_mem_immoffb;
									m_code.push_back((u8)word3);
									code_offset++;
								}
							break;
							case eOperandType::Register:
								m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::wimm_in_mem_regoff;
								m_code.push_back((u8)word3);
								code_offset++;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
					}
					else
					{
						std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  DerefRegister or Pointer required\n";
						exit(1);
						return;
					}
				}
				else if (instEdit == "omovb")
				{
					m_code.push_back(data::OpCodes::Ext01);
					m_code.push_back(0x00);
					if (st.count() != 3)
					{
						std::cout << "Invalid operand number; " << line << "3  ->  3 required\n";
						exit(1);
						return;
					}
					eOperandType opType1 = parseOperand(st.next(), word1);
					if (opType1 == eOperandType::DerefRegister)
					{
						m_code.push_back((u8)word1);
						code_offset++;
						eOperandType opType2 = parseOperand(st.next(), word2);
						String op3 = st.next();
						bool word_offset = false;
						if (op3.startsWith("dword") || op3.startsWith("word"))
						{
							op3.substr(op3.startsWith("dword") ? 5 : 4).trim();
							word_offset = true;
						}
						eOperandType opType3 = parseOperand(op3, word3);
						switch (opType2)
						{
							case eOperandType::Immediate:
							case eOperandType::Label:
								m_code.push_back((u8)word2);
								code_offset += 1;
							break;
							case eOperandType::DerefRegister:
								m_code.push_back((u8)word2);
								code_offset++;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
						switch (opType3)
						{
							case eOperandType::Immediate:
							case eOperandType::Label:
								if (word_offset)
								{
									if (opType2 == eOperandType::Immediate || opType2 == eOperandType::Label)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::bimm_in_dreg_immoffw;
									else if (opType2 == eOperandType::DerefRegister)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::bdreg_in_dreg_immoffw;
									else
									{
										std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
										exit(1);
									}
									pushWord(word3);
									code_offset += data::WordSize;
								}
								else
								{
									if (opType2 == eOperandType::Immediate || opType2 == eOperandType::Label)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::bimm_in_dreg_immoffb;
									else if (opType2 == eOperandType::DerefRegister)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::bdreg_in_dreg_immoffb;
									else
									{
										std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
										exit(1);
									}
									m_code.push_back((u8)word3);
									code_offset++;
								}
							break;
							case eOperandType::Register:
								if (opType2 == eOperandType::Immediate || opType2 == eOperandType::Label)
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::bimm_in_dreg_regoff;
								else if (opType2 == eOperandType::DerefRegister)
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::bdreg_in_dreg_regoff;
								else
								{
									std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
									exit(1);
								}
								m_code.push_back((u8)word3);
								code_offset++;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
					}
					else if (opType1 == eOperandType::DerefMemory)
					{
						pushWord(word1);
						code_offset += data::WordSize;
						eOperandType opType2 = parseOperand(st.next(), word2);
						String op3 = st.next();
						bool word_offset = false;
						if (op3.startsWith("dword") || op3.startsWith("word"))
						{
							op3.substr(op3.startsWith("dword") ? 5 : 4).trim();
							word_offset = true;
						}
						eOperandType opType3 = parseOperand(op3, word3);
						switch (opType2)
						{
							case eOperandType::Immediate:
							case eOperandType::Label:
								m_code.push_back((u8)word2);
								code_offset += 1;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
						switch (opType3)
						{
							case eOperandType::Immediate:
							case eOperandType::Label:
								if (word_offset)
								{
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::bimm_in_mem_immoffw;
									pushWord(word3);
									code_offset += data::WordSize;
								}
								else
								{
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::bimm_in_mem_immoffb;
									m_code.push_back((u8)word3);
									code_offset++;
								}
							break;
							case eOperandType::Register:
								m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::bimm_in_mem_regoff;
								m_code.push_back((u8)word3);
								code_offset++;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
					}
					else
					{
						std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  DerefRegister or Pointer required\n";
						exit(1);
						return;
					}
				}
				else if (instEdit == "omovw")
				{
					m_code.push_back(data::OpCodes::Ext01);
					m_code.push_back(0x00);
					if (st.count() != 3)
					{
						std::cout << "Invalid operand number; " << line << "3  ->  3 required\n";
						exit(1);
						return;
					}
					eOperandType opType1 = parseOperand(st.next(), word1);
					if (opType1 == eOperandType::DerefRegister)
					{
						m_code.push_back((u8)word1);
						code_offset++;
						eOperandType opType2 = parseOperand(st.next(), word2);
						String op3 = st.next();
						bool word_offset = false;
						if (op3.startsWith("dword") || op3.startsWith("word"))
						{
							op3.substr(op3.startsWith("dword") ? 5 : 4).trim();
							word_offset = true;
						}
						eOperandType opType3 = parseOperand(op3, word3);
						switch (opType2)
						{
							case eOperandType::Immediate:
							case eOperandType::Label:
								pushHalf(word2);
								code_offset += 2;
							break;
							case eOperandType::DerefRegister:
								m_code.push_back((u8)word2);
								code_offset++;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
						switch (opType3)
						{
							case eOperandType::Immediate:
							case eOperandType::Label:
								if (word_offset)
								{
									if (opType2 == eOperandType::Immediate || opType2 == eOperandType::Label)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::himm_in_dreg_immoffw;
									else if (opType2 == eOperandType::DerefRegister)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::hdreg_in_dreg_immoffw;
									else
									{
										std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
										exit(1);
									}
									pushWord(word3);
									code_offset += data::WordSize;
								}
								else
								{
									if (opType2 == eOperandType::Immediate || opType2 == eOperandType::Label)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::himm_in_dreg_immoffb;
									else if (opType2 == eOperandType::DerefRegister)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::hdreg_in_dreg_immoffb;
									else
									{
										std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
										exit(1);
									}
									m_code.push_back((u8)word3);
									code_offset++;
								}
							break;
							case eOperandType::Register:
								if (opType2 == eOperandType::Immediate || opType2 == eOperandType::Label)
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::himm_in_dreg_regoff;
								else if (opType2 == eOperandType::DerefRegister)
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::hdreg_in_dreg_regoff;
								else
								{
									std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
									exit(1);
								}
								m_code.push_back((u8)word3);
								code_offset++;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
					}
					else if (opType1 == eOperandType::DerefMemory)
					{
						pushWord(word1);
						code_offset += data::WordSize;
						eOperandType opType2 = parseOperand(st.next(), word2);
						String op3 = st.next();
						bool word_offset = false;
						if (op3.startsWith("dword") || op3.startsWith("word"))
						{
							op3.substr(op3.startsWith("dword") ? 5 : 4).trim();
							word_offset = true;
						}
						eOperandType opType3 = parseOperand(op3, word3);
						switch (opType2)
						{
							case eOperandType::Immediate:
							case eOperandType::Label:
								pushHalf(word2);
								code_offset += 2;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
						switch (opType3)
						{
							case eOperandType::Immediate:
							case eOperandType::Label:
								if (word_offset)
								{
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::himm_in_mem_immoffw;
									pushWord(word3);
									code_offset += data::WordSize;
								}
								else
								{
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::himm_in_mem_immoffb;
									m_code.push_back((u8)word3);
									code_offset++;
								}
							break;
							case eOperandType::Register:
								m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::himm_in_mem_regoff;
								m_code.push_back((u8)word3);
								code_offset++;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
					}
					else
					{
						std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  DerefRegister or Pointer required\n";
						exit(1);
						return;
					}
				}
				else if (instEdit == "movo")
				{
					m_code.push_back(data::OpCodes::Ext01);
					m_code.push_back(0x00);
					if (st.count() != 3)
					{
						std::cout << "Invalid operand number; " << line << "3  ->  3 required\n";
						exit(1);
						return;
					}
					eOperandType opType1 = parseOperand(st.next(), word1);
					if (opType1 == eOperandType::Register)
					{
						m_code.push_back((u8)word1);
						code_offset++;
						eOperandType opType2 = parseOperand(st.next(), word2);
						String op3 = st.next();
						bool word_offset = false;
						if (op3.startsWith("dword") || op3.startsWith("word"))
						{
							op3.substr(op3.startsWith("dword") ? 5 : 4).trim();
							word_offset = true;
						}
						eOperandType opType3 = parseOperand(op3, word3);
						switch (opType2)
						{
							case eOperandType::DerefMemory:
								pushWord(word2);
								code_offset += data::WordSize;
							break;
							case eOperandType::DerefRegister:
								m_code.push_back((u8)word2);
								code_offset++;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
						switch (opType3)
						{
							case eOperandType::Immediate:
							case eOperandType::Label:
								if (word_offset)
								{
									if (opType2 == eOperandType::DerefMemory)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::wmem_immoffw_in_reg;
									else if (opType2 == eOperandType::DerefRegister)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::wdreg_immoffw_in_reg;
									else
									{
										std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
										exit(1);
									}
									pushWord(word3);
									code_offset += data::WordSize;
								}
								else
								{
									if (opType2 == eOperandType::DerefMemory)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::wmem_immoffb_in_reg;
									else if (opType2 == eOperandType::DerefRegister)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::wdreg_immoffb_in_reg;
									else
									{
										std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
										exit(1);
									}
									m_code.push_back((u8)word3);
									code_offset++;
								}
							break;
							case eOperandType::Register:
								if (opType2 == eOperandType::DerefMemory)
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::wmem_regoff_in_reg;
								else if (opType2 == eOperandType::DerefRegister)
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::wdreg_regoff_in_reg;
								else
								{
									std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
									exit(1);
								}
								m_code.push_back((u8)word3);
								code_offset++;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
					}
					else if (opType1 == eOperandType::DerefRegister)
					{
						m_code.push_back((u8)word1);
						code_offset++;
						eOperandType opType2 = parseOperand(st.next(), word2);
						String op3 = st.next();
						bool word_offset = false;
						if (op3.startsWith("dword") || op3.startsWith("word"))
						{
							op3.substr(op3.startsWith("dword") ? 5 : 4).trim();
							word_offset = true;
						}
						eOperandType opType3 = parseOperand(op3, word3);
						switch (opType2)
						{
							case eOperandType::DerefRegister:
								m_code.push_back((u8)word2);
								code_offset++;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
						switch (opType3)
						{
							case eOperandType::Immediate:
							case eOperandType::Label:
								if (word_offset)
								{
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::wdreg_immoffw_in_dreg;
									pushWord(word3);
									code_offset += data::WordSize;
								}
								else
								{
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::wdreg_immoffb_in_dreg;
									m_code.push_back((u8)word3);
									code_offset++;
								}
							break;
							case eOperandType::Register:
								m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::wdreg_regoff_in_dreg;
								m_code.push_back((u8)word3);
								code_offset++;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
					}
					else
					{
						std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  DerefRegister or Pointer required\n";
						exit(1);
						return;
					}
				}
				else if (instEdit == "movbo")
				{
					m_code.push_back(data::OpCodes::Ext01);
					m_code.push_back(0x00);
					if (st.count() != 3)
					{
						std::cout << "Invalid operand number; " << line << "3  ->  3 required\n";
						exit(1);
						return;
					}
					eOperandType opType1 = parseOperand(st.next(), word1);
					if (opType1 == eOperandType::Register)
					{
						m_code.push_back((u8)word1);
						code_offset++;
						eOperandType opType2 = parseOperand(st.next(), word2);
						String op3 = st.next();
						bool word_offset = false;
						if (op3.startsWith("dword") || op3.startsWith("word"))
						{
							op3.substr(op3.startsWith("dword") ? 5 : 4).trim();
							word_offset = true;
						}
						eOperandType opType3 = parseOperand(op3, word3);
						switch (opType2)
						{
							case eOperandType::DerefMemory:
								pushWord(word2);
								code_offset += data::WordSize;
							break;
							case eOperandType::DerefRegister:
								m_code.push_back((u8)word2);
								code_offset++;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
						switch (opType3)
						{
							case eOperandType::Immediate:
							case eOperandType::Label:
								if (word_offset)
								{
									if (opType2 == eOperandType::DerefMemory)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::bmem_immoffw_in_reg;
									else if (opType2 == eOperandType::DerefRegister)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::bdreg_immoffw_in_reg;
									else
									{
										std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
										exit(1);
									}
									pushWord(word3);
									code_offset += data::WordSize;
								}
								else
								{
									if (opType2 == eOperandType::DerefMemory)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::bmem_immoffb_in_reg;
									else if (opType2 == eOperandType::DerefRegister)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::bdreg_immoffb_in_reg;
									else
									{
										std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
										exit(1);
									}
									m_code.push_back((u8)word3);
									code_offset++;
								}
							break;
							case eOperandType::Register:
								if (opType2 == eOperandType::DerefMemory)
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::bmem_regoff_in_reg;
								else if (opType2 == eOperandType::DerefRegister)
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::bdreg_regoff_in_reg;
								else
								{
									std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
									exit(1);
								}
								m_code.push_back((u8)word3);
								code_offset++;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
					}
					else if (opType1 == eOperandType::DerefRegister)
					{
						m_code.push_back((u8)word1);
						code_offset++;
						eOperandType opType2 = parseOperand(st.next(), word2);
						String op3 = st.next();
						bool word_offset = false;
						if (op3.startsWith("dword") || op3.startsWith("word"))
						{
							op3.substr(op3.startsWith("dword") ? 5 : 4).trim();
							word_offset = true;
						}
						eOperandType opType3 = parseOperand(op3, word3);
						switch (opType2)
						{
							case eOperandType::DerefRegister:
								m_code.push_back((u8)word2);
								code_offset++;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
						switch (opType3)
						{
							case eOperandType::Immediate:
							case eOperandType::Label:
								if (word_offset)
								{
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::bdreg_immoffw_in_dreg;
									pushWord(word3);
									code_offset += data::WordSize;
								}
								else
								{
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::bdreg_immoffb_in_dreg;
									m_code.push_back((u8)word3);
									code_offset++;
								}
							break;
							case eOperandType::Register:
								m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::bdreg_regoff_in_dreg;
								m_code.push_back((u8)word3);
								code_offset++;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
					}
					else
					{
						std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  DerefRegister or Pointer required\n";
						exit(1);
						return;
					}
				}
				else if (instEdit == "movwo")
				{
					m_code.push_back(data::OpCodes::Ext01);
					m_code.push_back(0x00);
					if (st.count() != 3)
					{
						std::cout << "Invalid operand number; " << line << "3  ->  3 required\n";
						exit(1);
						return;
					}
					eOperandType opType1 = parseOperand(st.next(), word1);
					if (opType1 == eOperandType::Register)
					{
						m_code.push_back((u8)word1);
						code_offset++;
						eOperandType opType2 = parseOperand(st.next(), word2);
						String op3 = st.next();
						bool word_offset = false;
						if (op3.startsWith("dword") || op3.startsWith("word"))
						{
							op3.substr(op3.startsWith("dword") ? 5 : 4).trim();
							word_offset = true;
						}
						eOperandType opType3 = parseOperand(op3, word3);
						switch (opType2)
						{
							case eOperandType::DerefMemory:
								pushWord(word2);
								code_offset += data::WordSize;
							break;
							case eOperandType::DerefRegister:
								m_code.push_back((u8)word2);
								code_offset++;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
						switch (opType3)
						{
							case eOperandType::Immediate:
							case eOperandType::Label:
								if (word_offset)
								{
									if (opType2 == eOperandType::DerefMemory)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::hmem_immoffw_in_reg;
									else if (opType2 == eOperandType::DerefRegister)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::hdreg_immoffw_in_reg;
									else
									{
										std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
										exit(1);
									}
									pushWord(word3);
									code_offset += data::WordSize;
								}
								else
								{
									if (opType2 == eOperandType::DerefMemory)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::hmem_immoffb_in_reg;
									else if (opType2 == eOperandType::DerefRegister)
										m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::hdreg_immoffb_in_reg;
									else
									{
										std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
										exit(1);
									}
									m_code.push_back((u8)word3);
									code_offset++;
								}
							break;
							case eOperandType::Register:
								if (opType2 == eOperandType::DerefMemory)
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::hmem_regoff_in_reg;
								else if (opType2 == eOperandType::DerefRegister)
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::hdreg_regoff_in_reg;
								else
								{
									std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
									exit(1);
								}
								m_code.push_back((u8)word3);
								code_offset++;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
					}
					else if (opType1 == eOperandType::DerefRegister)
					{
						m_code.push_back((u8)word1);
						code_offset++;
						eOperandType opType2 = parseOperand(st.next(), word2);
						String op3 = st.next();
						bool word_offset = false;
						if (op3.startsWith("dword") || op3.startsWith("word"))
						{
							op3.substr(op3.startsWith("dword") ? 5 : 4).trim();
							word_offset = true;
						}
						eOperandType opType3 = parseOperand(op3, word3);
						switch (opType2)
						{
							case eOperandType::DerefRegister:
								m_code.push_back((u8)word2);
								code_offset++;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
						switch (opType3)
						{
							case eOperandType::Immediate:
							case eOperandType::Label:
								if (word_offset)
								{
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::hdreg_immoffw_in_dreg;
									pushWord(word3);
									code_offset += data::WordSize;
								}
								else
								{
									m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::hdreg_immoffb_in_dreg;
									m_code.push_back((u8)word3);
									code_offset++;
								}
							break;
							case eOperandType::Register:
								m_code[m_code.size() - code_offset] = hw::cpuext::ExtMov::OpCodes::hdreg_regoff_in_dreg;
								m_code.push_back((u8)word3);
								code_offset++;
							break;
							default:
								std::cout << "Invalid operand type; " << line << " (" << opEdit << ")\n";
								exit(1);
							break;
						}
					}
					else
					{
						std::cout << "Invalid operand type; " << line << " (" << opEdit << ")  ->  DerefRegister or Pointer required\n";
						exit(1);
						return;
					}
				}
				return;
			}
			else if (instEdit == "omov" || instEdit == "omovb" || instEdit == "omovw" || instEdit == "movo" || instEdit == "movbo" || instEdit == "movwo")
			{
				std::cout << "ExtMov instruction detected, please add '--extmov' flag to dasm.\n";
				exit(1);
				return;
			}
		}

		void Assembler::combineDataAndCode(void)
		{
			u32 entryAddr = m_dataSize + m_loadAddress + EntryJumpSize;
			if (m_entry_lbl != "")
			{
				if (m_labelTable.count("$" + m_entry_lbl) == 0)
				{
					std::cout << "Invalid entry label: " << m_entry_lbl << ".\n";
					exit(1);
					return;
				}
				auto lbl = m_labelTable["$" + m_entry_lbl];
				entryAddr = lbl.address;
			}
			for (auto& ref : m_codeDataRefs)
			{
				if (m_labelTable.count(ref.target) == 0)
				{
					std::cout << "Unknown data symbol or label in data entry: " << ref.target << " (" << ref.line << ")\n";
					exit(1);
				}
				const u32 address = m_labelTable[ref.target].address;
				auto& bytes = m_symbolTable[ref.entry].bytes;
				for (i32 i = 0; i < data::WordSize; i++)
					bytes[ref.offset + i] = cast<u8>(address >> (8 * (data::WordSize - 1 - i)));
			}
			std::vector<tSymbol> symbols;
			ostd::ByteStream newCode;
			newCode.push_back(data::OpCodes::Jmp);
			for (i32 shift = 24; shift >= 0; shift -= 8)
				newCode.push_back(cast<i8>((entryAddr >> shift) & 0xFF));
			if (m_dataSize > 0)
				m_disassembly.insert(m_disassembly.begin(), { m_loadAddress + EntryJumpSize, "[----------DATA_SECTION----------]" });
			m_disassembly.insert(m_disassembly.begin(), { m_loadAddress, String("jmp ").add(String::getHexStr(entryAddr, true, 4)) });
			for (auto& d : m_symbolTable)
			{
				symbols.push_back(d.second);
				for (i32 i = 0; i < d.second.bytes.size(); i++)
					newCode.push_back(0x00);
			}
			for (i32 i = symbols.size() - 1; i >= 0; i--)
			{
				for (i32 j = 0; j < symbols[i].bytes.size(); j++)
					newCode[symbols[i].address - m_loadAddress + j] = symbols[i].bytes[j];
			}
			for (auto& b : m_code)
				newCode.push_back(b);
			m_code = newCode;

			m_disassembly.push_back({ 0xFFFFFF00, "{ DATA }" });
			for (auto& d : m_symbolTable)
			{
				m_disassembly.push_back({ d.second.address, d.first, cast<u16>(std::min<size_t>(d.second.bytes.size(), 0xFFFF)) });
			}
			m_disassembly.push_back({ 0xFFFFFF01, "{ LABELS }" });
			for (auto& l : m_labelTable)
			{
				m_disassembly.push_back({ l.second.address, l.first });
			}
		}



		std::vector<std::pair<std::string, u32>> Assembler::symbolAddresses(void)
		{
			std::vector<std::pair<std::string, u32>> out;
			for (const auto& label : m_labelTable)
				out.push_back({ label.first.new_substr(1).cpp_str(), label.second.address });
			for (const auto& symbol : m_symbolTable)
				out.push_back({ symbol.first.new_substr(1).cpp_str(), symbol.second.address });
			return out;
		}

		String Assembler::replaceSymbols(String line)
		{
			String lineEdit(line);
			for (auto& symbol : m_symbolTable)
			{
				String regex = "\\" + symbol.first.new_regexReplace("\\.", "\\.") + "(?!\\.)(?!\\w)";

				// std::cout << "SYMBOL: " << symbol.first << "\n";
				// std::cout << "LINE: " << lineEdit << "\n";
				// std::cout << "REGEX: " << regex << "\n";
				lineEdit.regexReplace(regex, String::getHexStr(symbol.second.address, true, 4), false);
				// std::cout << "NEW_LINE: " << lineEdit << "\n\n";
			}
			return lineEdit;
		}

		void Assembler::replaceLabelRefs(void)
		{
			for (auto& label : m_labelTable)
			{
				for (auto& addr : label.second.references)
				{
					for (u32 i = 0; i < data::WordSize; i++)
						m_code[addr + i] = cast<i8>((label.second.address >> (8 * (data::WordSize - 1 - i))) & 0xFF);
				}
			}
		}

		Assembler::eOperandType Assembler::parseOperand(String op, i32& outOp)
		{
			String opEdit(op);
			bool derefReg = false;
			if (opEdit.startsWith("*"))
			{
				opEdit = opEdit.substr(1);
				opEdit.trim();
				derefReg = true;
			}
			u8 reg = parseRegister(opEdit);
			if (reg != data::Registers::Last)
			{
				outOp = (i32)reg;
				if (derefReg)
					return eOperandType::DerefRegister;
				return eOperandType::Register;
			}
			else if (opEdit.startsWith("reg(") && opEdit.endsWith(")"))
			{
				opEdit.substr(4, opEdit.len() - 1);
				opEdit.trim();
				if (!opEdit.isNumeric())
				{
					std::cout << "Invalid numeric value: " << opEdit << "\n";
					return eOperandType::Error;
				}
				u8 _reg = opEdit.toInt();
				if (_reg >= data::Registers::Last)
				{
					std::cout << "Invalid Register: " << opEdit << "\n";
					return eOperandType::Error;
				}
				outOp = (i32)_reg;
				if (derefReg)
					return eOperandType::DerefRegister;
				return eOperandType::Register;
			}
			if (derefReg)
			{
				std::cout << "Invalid Register Dereferencing: " << op << "\n";
				return eOperandType::Error;
			}
			if (opEdit.isNumeric())
			{
				outOp = (i32)opEdit.toInt();
				return eOperandType::Immediate;
			}
			if (opEdit.startsWith("$"))
			{
				if (m_labelTable.count(opEdit) == 0)
				{
					std::cout << "Unknown symbol: " << opEdit << "\n";
					return eOperandType::Error;
				}
				u32 labelAddr = m_labelTable[opEdit].address;
				if (labelAddr == 0x0000)
					m_labelTable[opEdit].references.push_back(m_code.size());
				outOp = (i32)labelAddr;
				// std::cout << "LABEL: " << opEdit << "\n";
				// std::cout << "     : " << String::getHexStr(labelAddr, true, 2) << "\n";
				// std::cout << "     : " << String::getHexStr(outOp, true, 2) << "\n";
				return eOperandType::Label;
			}
			if (opEdit.startsWith("{") && opEdit.endsWith("}"))
			{
				opEdit = opEdit.substr(1, opEdit.len() - 1);
				opEdit.trim();
				outOp = (i32)ostd::MathUtils::solveIntegerExpression(opEdit);
				return eOperandType::Immediate;
			}
			if (opEdit.startsWith("[") && opEdit.endsWith("]"))
			{
				opEdit = opEdit.substr(1, opEdit.len() - 1);
				opEdit.trim();
				if (opEdit.startsWith("{") && opEdit.endsWith("}"))
				{
					opEdit = opEdit.substr(1, opEdit.len() - 1);
					opEdit.trim();
					outOp = (i32)ostd::MathUtils::solveIntegerExpression(opEdit);
					return eOperandType::DerefMemory;
				}
				if (!opEdit.isNumeric())
				{
					std::cout << "Invalid numeric value: " << opEdit << "\n";
					return eOperandType::Error;
				}
				outOp = (i32)opEdit.toInt();
				return eOperandType::DerefMemory;
			}
			return eOperandType::Error;
		}

		bool Assembler::parseFloatImmediate(String op, i32& outBits)
		{
			std::string text = op.new_trim().cpp_str();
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
			std::string lower = text;
			for (auto& c : lower)
				c = cast<char>(std::tolower(cast<unsigned char>(c)));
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

		bool Assembler::parseFpu1Operand(const String& line, const String& inst, const String& op)
		{
			using F = hw::cpuext::ExtFpu::OpCodes;
			static const std::unordered_map<std::string, u8> ops = {
				{ "fneg", F::fneg_reg }, { "fabs", F::fabs_reg }, { "fsqrt", F::fsqrt_reg }, { "ffloor", F::ffloor_reg },
				{ "fceil", F::fceil_reg }, { "fround", F::fround_reg }, { "ftrunc", F::ftrunc_reg }, { "fsin", F::fsin_reg },
				{ "fcos", F::fcos_reg }, { "ftan", F::ftan_reg }, { "fexp", F::fexp_reg }, { "flog", F::flog_reg },
				{ "itof", F::itof_reg }, { "utof", F::utof_reg }, { "ftoi", F::ftoi_reg }, { "ftou", F::ftou_reg }
			};
			auto it = ops.find(inst.cpp_str());
			if (it == ops.end())
				return false;
			if (!STDVEC_CONTAINS(cpuExtensions, "extfpu"))
			{
				std::cout << "ExtFpu instruction detected, but the extfpu extension is disabled: " << line << "\n";
				exit(1);
			}
			i32 reg = 0;
			if (parseOperand(op, reg) != eOperandType::Register)
			{
				std::cout << "Invalid operand type; " << line << " (" << op << ")  ->  Register required\n";
				exit(1);
			}
			m_code.push_back(data::OpCodes::Ext03);
			m_code.push_back(it->second);
			m_code.push_back(cast<u8>(reg));
			return true;
		}

		bool Assembler::parseFpu2Operand(const String& line, const String& inst, const String& op1, const String& op2)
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
			auto it = ops.find(inst.cpp_str());
			if (it == ops.end())
				return false;
			if (!STDVEC_CONTAINS(cpuExtensions, "extfpu"))
			{
				std::cout << "ExtFpu instruction detected, but the extfpu extension is disabled: " << line << "\n";
				exit(1);
			}
			i32 reg = 0;
			if (parseOperand(op1, reg) != eOperandType::Register)
			{
				std::cout << "Invalid operand type; " << line << " (" << op1 << ")  ->  Register required\n";
				exit(1);
			}
			i32 second = 0;
			m_code.push_back(data::OpCodes::Ext03);
			if (parseRegister(op2) != data::Registers::Last && parseOperand(op2, second) == eOperandType::Register)
			{
				m_code.push_back(it->second.first);
				m_code.push_back(cast<u8>(reg));
				m_code.push_back(cast<u8>(second));
			}
			else if (parseFloatImmediate(op2, second))
			{
				m_code.push_back(it->second.second);
				m_code.push_back(cast<u8>(reg));
				pushWord(second);
			}
			else
			{
				std::cout << "Invalid operand type; " << line << " (" << op2 << ")  ->  Register or float immediate required\n";
				exit(1);
			}
			return true;
		}

		bool Assembler::parseSys(const String& line)
		{
			using X = hw::cpuext::ExtSys::OpCodes;
			String lineEdit(line);
			lineEdit.trim();
			const i32 space = lineEdit.indexOf(" ");
			String inst = (space < 0 ? lineEdit : lineEdit.new_substr(0, space));
			inst.trim().toLower();
			struct tForm { u8 code; std::vector<eOperandType> operands; };
			static const std::unordered_map<std::string, tForm> forms = {
				{ "cas", { X::cas_dreg_reg_reg, { eOperandType::DerefRegister, eOperandType::Register, eOperandType::Register } } },
				{ "xchg", { X::xchg_dreg_reg, { eOperandType::DerefRegister, eOperandType::Register } } },
				{ "xadd", { X::xadd_dreg_reg, { eOperandType::DerefRegister, eOperandType::Register } } },
				{ "fence", { X::fence, { } } },
				{ "pause", { X::pause, { } } },
				{ "wfi", { X::wfi, { } } },
				{ "coreid", { X::coreid_reg, { eOperandType::Register } } }
			};
			auto it = forms.find(inst.cpp_str());
			if (it == forms.end())
				return false;
			if (!STDVEC_CONTAINS(cpuExtensions, "extsys"))
			{
				std::cout << "extsys instruction (" << inst << ") detected, but the target is a dragon1 (it needs --arch dragon2): " << line << "\n";
				exit(1);
			}
			std::vector<String> operands;
			if (space >= 0)
			{
				auto st = lineEdit.new_substr(space + 1).tokenize(",");
				while (st.hasNext())
					operands.push_back(st.next().trim());
			}
			if (operands.size() != it->second.operands.size())
			{
				std::cout << inst << " needs " << it->second.operands.size() << " operand(s): " << line << "\n";
				exit(1);
			}
			m_code.push_back(data::OpCodes::Ext04);
			m_code.push_back(it->second.code);
			for (size_t i = 0; i < operands.size(); i++)
			{
				i32 value = 0;
				const eOperandType type = parseOperand(operands[i], value);
				if (type != it->second.operands[i])
				{
					std::cout << "Invalid operand type; " << line << " (" << operands[i] << ")  ->  " << (it->second.operands[i] == eOperandType::DerefRegister ? "*register" : "register") << " required\n";
					exit(1);
				}
				m_code.push_back(cast<u8>(value));
			}
			return true;
		}

		u8 Assembler::parseRegister(String op)
		{
			String opEdit(op);
			opEdit.trim().toLower();
			// R1..R20, and their halves R1L / R1H .. R20L / R20H.
			if (opEdit.len() >= 2 && opEdit.cpp_str()[0] == 'r' && std::isdigit(cast<u8>(opEdit.cpp_str()[1])))
			{
				String num = opEdit.new_substr(1);
				u8 view = data::Registers::ViewFull;
				if (num.endsWith("l") || num.endsWith("h"))
				{
					view = (num.endsWith("l") ? data::Registers::ViewLow : data::Registers::ViewHigh);
					num.substr(0, num.len() - 1);
				}
				if (num.len() == 0 || num.len() > 2 || !num.isNumeric() || num.startsWith("0"))
					return data::Registers::Last;
				const i64 n = num.toInt();
				if (n < 1 || n > data::Registers::GeneralCount)
					return data::Registers::Last;
				return cast<u8>(data::Registers::general(cast<u8>(n)) | view);
			}
			if (opEdit == "acc") return data::Registers::ACC;
			if (opEdit == "fp") return data::Registers::FP;
			if (opEdit == "sp") return data::Registers::SP;
			if (opEdit == "ip") return data::Registers::IP;
			if (opEdit == "pp") return data::Registers::PP;
			if (opEdit == "rv") return data::Registers::RV;
			if (opEdit == "fl") return data::Registers::FL;
			return data::Registers::Last;
		}
	}
}
