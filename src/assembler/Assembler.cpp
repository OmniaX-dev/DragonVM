#include "AsmState.hpp"
#include "../tools/Files.hpp"
#include "../tools/LegacyOstdSerial.hpp"
#include "../tools/GlobalData.hpp"
#include "../hardware/VirtualHardDrive.hpp"

#include <ostd/io/FileSystem.hpp>
#include <ostd/io/Memory.hpp>
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <set>

// The text's steps (see Assembler.hpp), the data section, and what an assembly gives (the image,
// the disassembly, the symbols, the report). Each step does what the first dasm's did, its
// mistakes too: a line that is wrong is said, and then, as before, the step either goes on, stops
// where it is (the steps after it still run), or ends the program.

namespace dragon
{
	namespace code
	{
		namespace assembly
		{
			State& state(void)
			{
				static State s;
				return s;
			}
			Tables& tables(void)
			{
				static Tables t;
				return t;
			}
			void say(const std::string& text) { std::cout << text << "\n"; }
			void fail(const std::string& text)
			{
				std::cout << text << "\n";
				exit(1);
			}

			namespace
			{
				using namespace text;

				struct Define
				{
					std::string name;
					std::string value;
				};

				// ## and what comes after it (a line that starts with it: gone).
				void removeComments(void)
				{
					auto& lines = state().lines;
					std::vector<std::string> out;
					out.reserve(lines.size());
					for (auto& line : lines)
					{
						if (startsWith(trimmed(line), "##"))
							continue;
						const size_t at = line.find("##");
						if (at != std::string::npos)
							line.resize(at);
						out.push_back(std::move(line));
					}
					lines = std::move(out);
				}

				// A line that may be a directive (its first character, after spaces, is @).
				bool mayBeDirective(std::string_view line)
				{
					const std::string_view t = trimmed(line);
					return !t.empty() && t[0] == '@';
				}

				// @export <name> <file>
				void parseExportSpecifications(void)
				{
					auto& lines = state().lines;
					std::vector<std::string> out;
					out.reserve(lines.size());
					for (auto& line : lines)
					{
						if (!mayBeDirective(line) || !startsWithNoCase(trimmed(line), "@export "))
						{
							out.push_back(line);
							continue;
						}
						const std::string_view rest = trimmed(sub(trimmed(line), 8));
						if (!contains(rest, ' '))
							return say("Invalid @export directive: " + line);
						const i32 space = indexOf(rest, ' ');
						tables().exports[trimmedCopy(sub(rest, 0, space))] = { trimmedCopy(sub(rest, space + 1)), {} };
					}
					lines = std::move(out);
				}

				// @export_comment <name> "text", and the lines between @raw_export_start <name> and
				// @raw_export_end: what goes in the export files.
				void createExports(void)
				{
					auto& lines = state().lines;
					auto& exports = tables().exports;
					std::vector<std::string> out;
					out.reserve(lines.size());
					bool open = false;
					std::string openName;
					for (auto& line : lines)
					{
						if (!mayBeDirective(line))
						{
							if (open)
								exports[openName].lines.push_back(line);
							out.push_back(line);
							continue;
						}
						const std::string_view t = trimmed(line);
						if (startsWithNoCase(t, "@export_comment "))
						{
							if (open)
								return say("Invalid @export_comment directive inside an open raw export block: " + line);
							const std::string_view rest = trimmed(sub(t, 16));
							if (!contains(rest, ' '))
								return say("Invalid @export_comment directive: " + line);
							const i32 space = indexOf(rest, ' ');
							const std::string name = trimmedCopy(sub(rest, 0, space));
							const std::string_view comment = trimmed(sub(rest, space + 1));
							if (exports.count(name) == 0)
								return say("Invalid export name in @export_comment directive: " + line);
							if (!startsWith(comment, "\"") || !endsWith(comment, "\""))
								return say("Invalid export comment in @export_comment directive: " + line);
							std::string text(sub(comment, 1, cast<i32>(comment.size()) - 1));
							replaceAll(text, "\\n", "\n");
							exports[name].lines.push_back("##" + text);
						}
						else if (startsWith(t, "@raw_export_start "))
						{
							if (open)
								return say("Error: raw export block already open: " + line);
							const std::string name = trimmedCopy(sub(t, 18));
							if (name.empty())
								return say("Missing export name in @raw_export_start directive: " + line);
							if (exports.count(name) == 0)
								return say("Invalid export name in @raw_export_start directive: " + line);
							open = true;
							openName = name;
						}
						else if (startsWith(t, "@raw_export_end"))
						{
							if (!open)
								return say("Error: reached @raw_export_end without an open raw export block: " + line);
							open = false;
							openName.clear();
						}
						else
						{
							if (open)
								exports[openName].lines.push_back(line);
							out.push_back(line);
						}
					}
					lines = std::move(out);
				}

				void replaceExportBuiltinVars(void)
				{
					if (!Assembler::saveExports)
						return;
					const std::string version = String("").add(MAJ_V).add(".").add(MIN_V).add(".").add(BUILD_NR).cpp_str();
					for (auto& [name, spec] : tables().exports)
					{
						for (auto& line : spec.lines)
							replaceAll(line, "%dasm_version%", version);
					}
				}

				void createExportFiles(void)
				{
					if (!Assembler::saveExports)
						return;
					for (auto [name, spec] : tables().exports)
					{
						std::ofstream file(spec.fileName.c_str());
						for (auto& line : spec.lines)
							file << line << "\n";
						file.close();
						std::cout << "Created export file: " << spec.fileName << " (" << name << ")\n";
					}
				}

				// @group [/<export>] <name> ... @end: each line "A value" is "@define <name>.A value".
				// From here on the lines are trimmed.
				void replaceGroupDefines(void)
				{
					auto& lines = state().lines;
					std::vector<std::string> out;
					out.reserve(lines.size());
					bool inGroup = false;
					std::string group, exportName;
					for (auto& line : lines)
					{
						std::string_view t = trimmed(line);
						if (!t.empty() && t[0] == '@')
						{
							if (startsWithNoCase(t, "@group "))
							{
								if (inGroup)
									return say("Nested define groups not allowed: " + line);
								std::string_view rest = trimmed(sub(t, 6));
								if (startsWith(rest, "/"))
								{
									if (!contains(rest, ' '))
										return say("Invalid export definition for group: " + line);
									const i32 space = indexOf(rest, ' ');
									exportName = trimmedCopy(sub(rest, 0, space));
									rest = trimmed(sub(rest, space + 1));
								}
								if (rest.empty())
									return say("Group name cannot be empty: " + line);
								group = std::string(rest);
								inGroup = true;
								continue;
							}
							if (inGroup && equalsNoCase(t, "@end"))
							{
								exportName.clear();
								inGroup = false;
								continue;
							}
						}
						if (!inGroup)
						{
							out.emplace_back(t);
							continue;
						}
						if (!contains(t, ' '))
							return say("Invalid definition inside group: " + line);
						out.push_back("@define " + exportName + " " + group + "." + std::string(t));
					}
					lines = std::move(out);
				}

				// @define <name> <value> (@define /<export> <name> <value>): the name, wherever it is in
				// the lines after it (in the lines, not words: as a text), becomes the value.
				void replaceDefines(void)
				{
					auto& lines = state().lines;
					std::vector<Define> defines;
					std::vector<std::string> out;
					out.reserve(lines.size());
					for (auto& line : lines)
					{
						const std::string_view t = trimmed(line);
						if (t.empty() || t[0] != '@' || !startsWithNoCase(t, "@define "))
						{
							out.emplace_back(t);
							continue;
						}
						std::string_view rest = trimmed(sub(t, 8));
						if (startsWith(rest, "/"))
						{
							if (!contains(rest, ' '))
								return say("Invalid export definition for group: " + line);
							rest = trimmed(sub(rest, indexOf(rest, ' ') + 1));
						}
						if (!contains(rest, ' '))
							return say("Invalid @define directive: " + line);
						const i32 space = indexOf(rest, ' ');
						Define d { trimmedCopy(sub(rest, 0, space)), trimmedCopy(sub(rest, space + 1)) };
						for (const auto& other : defines)
						{
							if (other.name == d.name)
								return say("Redefinition of @define value: " + line);
						}
						defines.push_back(std::move(d));
					}
					if (!defines.empty())
					{
						for (auto& line : out)
						{
							if (startsWith(line, ".srcfile ") || startsWith(line, ".loc "))
								continue;			// source markers: paths and numbers, no defines
							for (size_t i = defines.size(); i-- > 0; )
							{
								if (line.find(defines[i].name) != std::string::npos)
									replaceAll(line, defines[i].name, defines[i].value);
							}
						}
					}
					lines = std::move(out);
				}

				// @struct <name> ... @end: members "<name>: <size> [> <bytes>]"; its size is the
				// define <name>.SIZE.
				void parseStructures(void)
				{
					auto& lines = state().lines;
					auto& structs = state().structs;
					std::vector<std::string> out;
					out.reserve(lines.size());
					bool inStruct = false;
					StructDefinition def;
					i32 memberIndex = 0;
					std::vector<std::string_view> tokens;
					for (auto& line : lines)
					{
						const std::string_view t = trimmed(line);
						if (!t.empty() && t[0] == '@')
						{
							if (startsWithNoCase(t, "@struct "))
							{
								if (inStruct)
									return say("Nested structs not allowed: " + line);
								const std::string_view name = trimmed(sub(t, 7));
								if (name.empty())
									return say("Struct name cannot be empty: " + line);
								def.members.clear();
								def.name = std::string(name);
								memberIndex = 0;
								inStruct = true;
								continue;
							}
							if (inStruct && equalsNoCase(t, "@end"))
							{
								def.size = 0;
								for (auto& member : def.members)
									def.size += cast<i32>(member.data.size());
								std::sort(def.members.begin(), def.members.end(), [](const StructMember& a, const StructMember& b) { return a.position < b.position; });
								structs.push_back(def);
								out.push_back("@define " + def.name + ".SIZE " + hex(cast<u64>(def.size), 2));
								inStruct = false;
								continue;
							}
						}
						if (!inStruct)
						{
							out.emplace_back(t);
							continue;
						}
						if (!contains(t, ':'))
							return say("Invalid definition inside struct. Size specification missing: " + line);
						const std::string name = trimmedCopy(sub(t, 0, indexOf(t, ':')));
						std::string_view size = trimmed(sub(t, indexOf(t, ':') + 1));
						std::string_view data;
						if (contains(name, ' '))
							return say("Invalid definition inside struct. Member name cannot contain spaces: " + line);
						if (contains(size, '>'))
						{
							data = trimmed(sub(size, indexOf(size, '>') + 1));
							size = trimmed(sub(size, 0, indexOf(size, '>')));
						}
						if (!isInt(size))
							return say("Invalid definition inside struct. Member size must be numeric: " + line);
						const i32 bytes = cast<i32>(toInt(size));
						if (bytes < 1)
							return say("Invalid definition inside struct. Member must be at least 1 Byte: " + line);
						StructMember member;
						member.position = memberIndex++;
						member.name = name;
						if (data.empty())
							member.data.assign(cast<size_t>(bytes), 0x00);
						else
						{
							tokenize(data, ',', tokens);
							if (tokens.size() == 1)
							{
								if (!isInt(tokens[0]))
									return say("Invalid definition inside struct. Member data must be numeric: " + line);
								member.data.assign(cast<size_t>(bytes), cast<u8>(toInt(tokens[0])));
							}
							else
							{
								if (cast<i32>(tokens.size()) != bytes)
									return say("Invalid definition inside struct. Member data count and size mismatch: " + line);
								for (auto token : tokens)
								{
									if (!isInt(token))
										return say("Invalid definition inside struct. Member data must be numeric: " + line);
									member.data.push_back(cast<u8>(toInt(token)));
								}
							}
						}
						def.members.push_back(member);
					}
					lines = std::move(out);
				}

				// The directives (.data, .code, .fixed, .entry, .header, .load), and the lines of each
				// section.
				void parseSections(void)
				{
					constexpr u8 DATA_SECTION = 0x01;
					constexpr u8 CODE_SECTION = 0x02;
					State& s = state();
					u8 section = 0x00;
					for (auto& line : s.lines)
					{
						const std::string_view t = trimmed(line);
						if (!t.empty() && t[0] == '.')
						{
							if (startsWith(t, ".srcfile ") || startsWith(t, ".loc "))
							{
								// Source markers: the files are kept, the locations only in the code.
								if (startsWith(t, ".srcfile "))
									parseSourceMarker(t, false);
								else if (section == CODE_SECTION)
									s.codeSection.emplace_back(t);
								continue;
							}
							if (startsWith(t, ".data"))
								section = DATA_SECTION;
							else if (startsWith(t, ".code"))
								section = CODE_SECTION;
							else if (startsWith(t, ".fixed "))
							{
								if (t.size() < 8)
									return say("Invalid .fixed value: " + std::string(t));
								std::string_view rest = trimmed(sub(t, 7));
								if (!contains(rest, ','))
									return say("Invalid .fixed value: " + std::string(rest));
								const std::string_view size = trimmed(sub(rest, 0, indexOf(rest, ',')));
								const std::string_view fill = trimmed(sub(rest, indexOf(rest, ',') + 1));
								if (!isInt(fill))
									return say("Invalid .fixed size value: " + std::string(fill));
								s.fixedFill = cast<u8>(toInt(fill));
								if (!isInt(size))
									return say("Invalid .fixed fill value: " + std::string(fill));
								s.fixedSize = cast<u32>(toInt(size));
							}
							else if (startsWith(t, ".entry "))
							{
								if (t.size() < 8)
									return say("Invalid .entry value: " + std::string(t));
								s.entryLabel = trimmedCopy(sub(t, 7));
							}
							else if (startsWith(t, ".header "))
							{
								if (t.size() < 9)
									return say("Invalid .header value: " + std::string(t));
								s.header = trimmedCopy(sub(t, 8));
							}
							else if (startsWith(t, ".load "))
							{
								if (t.size() < 7)
									return say("Invalid .load value: " + std::string(t));
								const std::string_view address = trimmed(sub(t, 6));
								if (!isInt(address))
									return say("Invalid .load value: " + std::string(address));
								s.loadAddress = cast<u32>(toInt(address)) & data::AddressMask;
								s.dataAddress = s.loadAddress + Assembler::EntryJumpSize;
							}
							else
								return say("Invalid section: " + std::string(t));
							continue;
						}
						if (section == DATA_SECTION)
							s.dataSection.push_back(line);
						else if (section == CODE_SECTION)
							s.codeSection.push_back(line);
						else
							return say("Invalid section: " + std::string(t));
					}
				}

				// $name <Struct> and $name <Struct> = (bytes ...): a phantom symbol $name (its address),
				// and a symbol $name.<member> for each member.
				void parseStructInstances(void)
				{
					State& s = state();
					std::vector<std::string> out;
					out.reserve(s.dataSection.size());
					std::vector<std::string_view> tokens;
					for (auto& line : s.dataSection)
					{
						std::string_view t = trimmed(line);
						if (!startsWith(t, "$"))
							continue;
						const std::string name = trimmedCopy(sub(t, 0, indexOf(t, ' ')));
						t = trimmed(sub(t, cast<u32>(indexOf(t, ' ') + 1)));
						std::string_view init;
						bool hasInit = false;
						if (startsWith(t, "<") && contains(t, '='))
						{
							init = trimmed(sub(t, indexOf(t, '=') + 1));
							if (startsWith(init, "(") && endsWith(init, ")"))
							{
								init = trimmed(sub(init, 1, cast<i32>(init.size()) - 1));
								hasInit = !init.empty();
							}
							else
								return say("Invalid initialization data: " + std::string(t));
							t = trimmed(sub(t, 0, indexOf(t, '=')));
						}
						if (!(startsWith(t, "<") && endsWith(t, ">") && t.size() > 2))
						{
							out.push_back(line);
							continue;
						}
						const std::string structName(sub(t, 1, cast<i32>(t.size()) - 1));
						std::vector<u8> initData;
						if (hasInit)
						{
							tokenize(init, ',', tokens);
							for (auto token : tokens)
							{
								if (!isInt(token))
									return say("Invalid initialization data: " + structName);
								initData.push_back(cast<u8>(toInt(token)));
							}
						}
						const StructDefinition* def = nullptr;
						for (const auto& d : s.structs)
						{
							if (d.name == structName)
							{
								def = &d;
								break;
							}
						}
						if (def == nullptr)
							return say("Unknown Structure name: " + structName);
						if (hasInit && cast<size_t>(def->size) != initData.size())
							return say("Structure size must match initialization data size: " + structName);
						size_t dataIndex = 0;
						out.push_back("!" + name);
						for (const auto& member : def->members)
						{
							std::string entry = name + "." + member.name + " ";
							for (size_t i = 0; i < member.data.size(); i++, dataIndex++)
							{
								entry += hex(hasInit ? initData[dataIndex] : member.data[i], 2);
								entry += ',';
							}
							entry.pop_back();
							out.push_back(std::move(entry));
						}
					}
					s.dataSection = std::move(out);
				}

				// The data: $name <byte>, $name "text", $name <byte>, <byte>, $other, ..., $name:<size>,
				// and !name (a phantom: only an address).
				void parseDataSection(void)
				{
					State& s = state();
					auto& symbols = tables().symbols;
					std::vector<DataRef> dataRefs;		// $symbol in a data list: patched below
					std::vector<std::string_view> tokens;
					for (auto& line : s.dataSection)
					{
						std::string_view t = line;
						Symbol symbol;
						std::string name;
						bool array = false;
						if (startsWith(t, "!"))
						{
							if (contains(t, ' '))
							{
								say("Invalid phantom data entry: " + line);
								continue;
							}
							symbol.address = s.dataAddress;
							symbols[trimmedCopy(sub(t, 1))] = symbol;
							continue;
						}
						if (!startsWith(t, "$"))
						{
							say("Invalid data entry (name must start with $): " + line);
							continue;
						}
						if (contains(t, ':') && (!contains(t, '"') || indexOf(t, ':') < indexOf(t, '"')))
						{
							if (indexOf(t, ':') < 2 || indexOf(t, ':') == cast<i32>(t.size()) - 1)
							{
								say("Invalid array data entry: " + line);
								continue;
							}
							name = trimmedCopy(sub(t, 0, indexOf(t, ':')));
							t = trimmed(sub(t, indexOf(t, ':') + 1));
							if (!isInt(t))
							{
								say("Invalid array data entry size (must be numeric): " + line);
								continue;
							}
							array = true;
						}
						else if (indexOf(t, ' ') >= 2)
						{
							name = trimmedCopy(sub(t, 0, indexOf(t, ' ')));
							t = trimmed(sub(t, indexOf(t, ' ') + 1));
						}
						else
						{
							say("Invalid data entry1: " + line);
							continue;
						}

						if (array)
						{
							const u32 size = cast<u32>(toInt(t));
							if (size == 0)
							{
								say("Invalid array data entry size (must be greater than 0): " + line);
								continue;
							}
							// $name:N: N zero bytes, reserved directly
							symbol.bytes.assign(size, 0x00);
							symbol.address = s.dataAddress;
							s.dataAddress += size;
							symbols[name] = std::move(symbol);
							continue;
						}
						if (isInt(t))
						{
							symbol.bytes.push_back(cast<u8>(cast<i8>(toInt(t))));
							symbol.address = s.dataAddress;
							s.dataAddress += 1;
							symbols[name] = std::move(symbol);
						}
						else if (startsWith(t, "\"") && endsWith(t, "\"") && t.size() > 2)
						{
							const std::string_view chars = sub(t, 1, cast<i32>(t.size()) - 1);
							symbol.bytes.assign(chars.begin(), chars.end());
							symbol.bytes.push_back(0);		// the end of the text
							symbol.address = s.dataAddress;
							s.dataAddress += cast<u32>(symbol.bytes.size());
							symbols[name] = std::move(symbol);
						}
						else if (contains(t, ',') || (startsWith(t, "$") && !contains(t, ' ')))
						{
							tokenize(t, ',', tokens);
							if (tokens.size() < 2 && !startsWith(t, "$"))
								return say("Invalid data entry2: " + line);
							for (auto token : tokens)
							{
								if (startsWith(token, "$"))
								{
									dataRefs.push_back({ name, cast<u32>(symbol.bytes.size()), std::string(token), line });
									symbol.bytes.insert(symbol.bytes.end(), data::WordSize, 0x00);
									continue;
								}
								if (!isInt(token))
									return say("Invalid byte in data entry: " + std::string(token));
								symbol.bytes.push_back(cast<u8>(toInt(token)));
							}
							symbol.address = s.dataAddress;
							s.dataAddress += cast<u32>(symbol.bytes.size());
							symbols[name] = std::move(symbol);
						}
						else
							say("Invalid data entry3: " + line);
					}

					for (auto& ref : dataRefs)
					{
						if (symbols.count(ref.target) == 0)
						{
							// (maybe a code label: once the code is parsed)
							s.codeDataRefs.push_back(ref);
							continue;
						}
						const u32 address = symbols[ref.target].address;
						auto& bytes = symbols[ref.entry].bytes;
						for (u32 i = 0; i < data::WordSize; i++)
							bytes[ref.offset + i] = cast<u8>(address >> (8 * (data::WordSize - 1 - i)));
					}
					for (auto& symbol : symbols)
						s.dataSize += cast<u32>(symbol.second.bytes.size());
				}

				// The labels used before they were defined get their addresses.
				void replaceLabelRefs(void)
				{
					auto& code = state().code;
					for (auto& label : tables().labels)
					{
						for (u32 at : label.second.references)
						{
							for (u32 i = 0; i < data::WordSize && at + i < code.size(); i++)
								code[at + i] = cast<u8>((label.second.address >> (8 * (data::WordSize - 1 - i))) & 0xFF);
						}
					}
				}

				// The image: jmp <entry>, the data, the code. And the disassembly's tables.
				void combineDataAndCode(void)
				{
					State& s = state();
					auto& symbols = tables().symbols;
					auto& labels = tables().labels;
					u32 entry = s.dataSize + s.loadAddress + Assembler::EntryJumpSize;
					if (!s.entryLabel.empty())
					{
						if (labels.count("$" + s.entryLabel) == 0)
							fail("Invalid entry label: " + s.entryLabel + ".");
						entry = labels["$" + s.entryLabel].address;
					}
					for (auto& ref : s.codeDataRefs)
					{
						if (labels.count(ref.target) == 0)
							fail("Unknown data symbol or label in data entry: " + ref.target + " (" + ref.line + ")");
						const u32 address = labels[ref.target].address;
						auto& bytes = symbols[ref.entry].bytes;
						for (u32 i = 0; i < data::WordSize; i++)
							bytes[ref.offset + i] = cast<u8>(address >> (8 * (data::WordSize - 1 - i)));
					}
					std::vector<u8> image;
					size_t dataBytes = 0;
					for (auto& d : symbols)
						dataBytes += d.second.bytes.size();
					image.reserve(Assembler::EntryJumpSize + dataBytes + s.code.size());
					image.push_back(data::OpCodes::Jmp);
					for (i32 shift = 24; shift >= 0; shift -= 8)
						image.push_back(cast<u8>((entry >> shift) & 0xFF));
					image.resize(image.size() + dataBytes, 0x00);
					// Each symbol's bytes where it is (in the reverse of the table's order, as before).
					std::vector<const Symbol*> list;
					list.reserve(symbols.size());
					for (auto& d : symbols)
						list.push_back(&d.second);
					for (size_t i = list.size(); i-- > 0; )
					{
						const Symbol& symbol = *list[i];
						const u32 at = symbol.address - s.loadAddress;
						for (size_t j = 0; j < symbol.bytes.size() && at + j < image.size(); j++)
							image[at + j] = symbol.bytes[j];
					}
					image.insert(image.end(), s.code.begin(), s.code.end());
					s.code = std::move(image);

					std::vector<Assembler::tDisassemblyLine> head;
					head.push_back({ s.loadAddress, String("jmp ").add(hex(entry, 4)) });
					if (s.dataSize > 0)
						head.push_back({ s.loadAddress + Assembler::EntryJumpSize, "[----------DATA_SECTION----------]" });
					s.disassembly.insert(s.disassembly.begin(), head.begin(), head.end());

					s.disassembly.push_back({ 0xFFFFFF00, "{ DATA }" });
					for (auto& d : symbols)
						s.disassembly.push_back({ d.second.address, String(d.first), cast<u16>(std::min<size_t>(d.second.bytes.size(), 0xFFFF)) });
					s.disassembly.push_back({ 0xFFFFFF01, "{ LABELS }" });
					for (auto& l : labels)
						s.disassembly.push_back({ l.second.address, String(l.first) });
				}

				void insertHeader(void)
				{
					State& s = state();
					if (s.code.empty())
						return;
					const std::string name = lowerCopy(trimmed(s.header));
					if (name.empty())
						return;
					const ostd::ByteStream header = Assembler::headerBytes(String(name));
					if (header.empty())
					{
						std::cout << "Invalid .header value: " << name << "\n";
						return;
					}
					s.code.insert(s.code.begin(), header.begin(), header.end());
				}

				// The source files' texts, read once for every assembly of this program (dsc
				// assembles it up to three times).
				const SourceFile& sourceFile(const std::string& path)
				{
					static std::unordered_map<std::string, SourceFile> cache;
					auto it = cache.find(path);
					if (it == cache.end())
					{
						SourceFile file;
						file.path = path;
						file.loaded = files::read(path, file.text);
						if (!file.loaded)
							file.text.clear();
						it = cache.emplace(path, std::move(file)).first;
					}
					return it->second;
				}

				ostd::ByteStream toByteStream(const std::vector<u8>& bytes)
				{
					return ostd::ByteStream(bytes.begin(), bytes.end());
				}
			}

			bool parseSourceMarker(std::string_view line, bool inCode)
			{
				// .srcfile <index> <path>
				// .loc <index> <line> [<inline depth> [<statement: 1, 0 for a continuation>]]
				// .loc -   (no location)
				State& s = state();
				std::string_view t = text::trimmed(line);
				if (text::startsWith(t, ".srcfile "))
				{
					t = t.substr(9);
					const size_t space = t.find(' ');
					if (space == std::string_view::npos)
						return true;
					const i32 index = std::atoi(std::string(t.substr(0, space)).c_str());
					if (s.sourceFiles.count(index) == 0)
						s.sourceFiles[index] = sourceFile(text::trimmedCopy(t.substr(space + 1)));
					return true;
				}
				if (!text::startsWith(t, ".loc "))
					return false;
				if (!inCode)
					return true;
				t = t.substr(5);
				if (!t.empty() && t[0] == '-')
				{
					s.locFile = -1;
					s.locLine = 0;
					s.locInline = 0;
					s.locStatement = false;
					return true;
				}
				// The 4th number: 0 for a continuation (the rest of a line, e.g. after an inlined
				// sub): not the start of a statement.
				i32 file = -1, lineNr = 0, depth = 0, statement = 1;
				if (std::sscanf(std::string(t).c_str(), "%d %d %d %d", &file, &lineNr, &depth, &statement) < 2)
					return true;
				if (file != s.locFile || lineNr != s.locLine || depth != s.locInline)
					s.locStatement = (statement != 0);
				s.locFile = file;
				s.locLine = lineNr;
				s.locInline = cast<u8>(std::clamp(depth, 0, 255));
				return true;
			}
		}

		using namespace assembly;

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
			State& s = state();
			s = State();
			Tables& t = tables();
			t.symbols.clear();
			t.labels.clear();
			t.exports.clear();
			s.loadAddress = defaultLoadAddress;
			s.dataAddress = defaultLoadAddress + EntryJumpSize;
			if (sourceLines.empty())
				return {  };
			s.lines.reserve(sourceLines.size());
			for (const auto& line : sourceLines)
				s.lines.push_back(line.cpp_str());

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
			{
				std::vector<String> lines(s.lines.begin(), s.lines.end());
				ostd::FileSystem::writeTextFile(Application::args.final_stage_path, lines);
			}
			s.programSize = cast<u32>(s.code.size());
			if (s.fixedSize > 0 && s.code.size() > s.fixedSize)
				std::cout << "Warning: Fixed size specified but exceeded: (" << (int)s.code.size() << "/" << (int)s.fixedSize << " bytes)\n";
			else if (s.fixedSize > 0 && s.code.size() < s.fixedSize)
				s.code.resize(s.fixedSize, s.fixedFill);
			insertHeader();
			return toByteStream(s.code);
		}

		ostd::ByteStream Assembler::assembleToFile(String sourceFileName, String binaryFileName)
		{
			assembleFromFile(sourceFileName);
			const auto& code = state().code;
			if (code.empty())
				return {  };
			const ostd::ByteStream bytes = toByteStream(code);
			ostd::Memory::saveByteStreamToFile(bytes, binaryFileName);
			return bytes;
		}

		ostd::ByteStream Assembler::assembleToVirtualDisk(String fileName, hw::VirtualHardDrive& vhdd, u32 address)
		{
			assembleFromFile(fileName);
			const auto& code = state().code;
			if (code.empty())
				return {  };
			for (size_t i = 0; i < code.size(); i++)
				vhdd.write(address + cast<u32>(i), cast<i8>(code[i]));
			return toByteStream(code);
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
			if (entries.empty())
				return false;
			return saveDisassemblyEntries(fileName, entries);
		}

		std::vector<Assembler::tDisassemblyLine> Assembler::disassemblyEntries(String programName)
		{
			State& s = state();
			std::vector<tDisassemblyLine> entries;
			if (s.code.empty() || s.disassembly.empty())
				return entries;
			// The program's name, as the first (pseudo) line: the file itself is named after a hash.
			entries.reserve(s.disassembly.size() * 2 + 8);
			entries.push_back({ 0, String("{ NAME } ").add(programName), 0 });
			entries.push_back({ 0, String("{ VERSION } ").add(DisassemblyVersion), 0 });
			std::set<i32> usedFiles;
			std::vector<tDisassemblyLine> lines;
			for (auto& da : s.disassembly)
			{
				entries.push_back(da);
				if (da.srcFile >= 0 && da.srcLine > 0 && s.sourceFiles.count(da.srcFile))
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
					const SourceFile& file = s.sourceFiles[index];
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
			State& s = state();
			auto& symbols = tables().symbols;
			auto& labels = tables().labels;
			i32 symbol_len = 30;
			out.nl();

			if (verbose_level == 0 || verbose_level == 2)
			{
				if (symbols.size() > 0)
					out.fg(ostd::ConsoleColors::Yellow).p("Symbols:").nl();
				for (auto& symbol : symbols)
				{
					out.fg(ostd::ConsoleColors::Red).p(String::getHexStr(symbol.second.address, true, 4));
					out.fg(ostd::ConsoleColors::Magenta).p("  ").p(String(symbol.first));
					out.fg(ostd::ConsoleColors::Blue).nl().p("  ");
					for (auto& b : symbol.second.bytes)
						out.p(String::getHexStr(b, false, 1)).p(".");
					out.nl();
				}
				if (symbols.size() > 0)
					out.nl();

				if (labels.size() > 0)
					out.fg(ostd::ConsoleColors::Yellow).p("Labels:").nl();
				for (auto& label : labels)
				{
					out.fg(ostd::ConsoleColors::Magenta).p(String(label.first).new_fixedLength(symbol_len));
					out.fg(ostd::ConsoleColors::Red).p(String::getHexStr(label.second.address, true, 4)).nl();
				}
				if (labels.size() > 0)
					out.nl();

				if (s.structs.size() > 0)
					out.fg(ostd::ConsoleColors::Yellow).p("Structures:").nl();
				for (auto& str : s.structs)
				{
					out.fg(ostd::ConsoleColors::Magenta).p(String(str.name).new_fixedLength(symbol_len));
					out.fg(ostd::ConsoleColors::Red).p(str.size).p(" bytes").nl();
				}
				if (s.structs.size() > 0)
					out.nl();
			}

			if (verbose_level == 0 || verbose_level == 1)
			{
				out.fg(ostd::ConsoleColors::Yellow).p("Program data:").nl();
				out.fg(ostd::ConsoleColors::Cyan).p(String("Fixed Size:  ").new_fixedLength(symbol_len)).fg(ostd::ConsoleColors::BrightRed).p(sizeText(s.fixedSize)).nl();
				out.fg(ostd::ConsoleColors::Cyan).p(String("Program Size:").new_fixedLength(symbol_len)).fg(ostd::ConsoleColors::BrightRed).p(sizeText(s.programSize)).nl();
				if (s.librariesSize > 0)
					out.fg(ostd::ConsoleColors::Cyan).p(String("Libs:        ").new_fixedLength(symbol_len)).fg(ostd::ConsoleColors::BrightRed).p(sizeText(s.librariesSize)).nl();
				out.fg(ostd::ConsoleColors::Cyan).p(String("Data Size:   ").new_fixedLength(symbol_len)).fg(ostd::ConsoleColors::BrightRed).p(sizeText(s.dataSize)).nl();
				if (s.fixedSize > 0)
				{
					// (programSize already has the data section and the libraries in it.)
					const u64 hundredths = (u64)s.programSize * 10000 / s.fixedSize;
					const u64 decimals = hundredths % 100;
					out.fg(ostd::ConsoleColors::Cyan).p(String("Used:        ").new_fixedLength(symbol_len)).fg(ostd::ConsoleColors::BrightRed)
						.p(String(std::to_string(hundredths / 100) + "." + (decimals < 10 ? "0" : "") + std::to_string(decimals) + "%")).nl();
				}
				out.fg(ostd::ConsoleColors::Cyan).p(String("Fixed Fill:  ").new_fixedLength(symbol_len)).fg(ostd::ConsoleColors::BrightRed).p(String::getHexStr(s.fixedFill, true, 1)).nl();
				out.fg(ostd::ConsoleColors::Cyan).p(String("Load Address:").new_fixedLength(symbol_len)).fg(ostd::ConsoleColors::BrightRed).p(String::getHexStr(s.loadAddress, true, 4)).nl();
				out.fg(ostd::ConsoleColors::Cyan).p(String("Entry Point: ").new_fixedLength(symbol_len)).fg(ostd::ConsoleColors::BrightRed).p(String::getHexStr(s.dataSize + s.loadAddress + EntryJumpSize, true, 4)).nl();
			}

			out.reset().nl();
		}

		ostd::ByteStream Assembler::headerBytes(String name)
		{
			ostd::ByteStream header;
			name.toLower().trim();
			if (name == "kernel0_boot")
			{
				header.push_back((u8)((data::DPTStructure::BootPart_ID_CODE & 0xFF00) >> 8));
				header.push_back((u8)(data::DPTStructure::BootPart_ID_CODE & 0x00FF));
				for (i32 i = 0; i < 30; i++)
					header.push_back(0xFF);
			}
			return header;
		}

		void Assembler::setFixedInfo(u32 size, u8 fill)
		{
			state().fixedSize = size;
			state().fixedFill = fill;
		}

		void Assembler::setLibrariesInfo(u32 size)
		{
			state().librariesSize = size;
			state().programSize += size;
		}

		std::vector<std::pair<std::string, u32>> Assembler::symbolAddresses(void)
		{
			std::vector<std::pair<std::string, u32>> out;
			for (const auto& label : tables().labels)
				out.push_back({ label.first.substr(1), label.second.address });
			for (const auto& symbol : tables().symbols)
				out.push_back({ symbol.first.substr(1), symbol.second.address });
			return out;
		}
	}
}
