#include "Assembler.hpp"
#include "AsmText.hpp"
#include "../tools/Files.hpp"

#include <algorithm>
#include <cstdlib>

// @include <file> and @guard <name>, and the source markers of the files (.srcfile, .loc).

namespace dragon
{
	namespace code
	{
		using namespace text;

		std::vector<String> IncludePreprocessor::loadEntryFile(const String& filePath)
		{
			m_guards.clear();
			m_lines.clear();
			m_directory = "";
			m_nextSourceIndex = 0;
			m_lines = __load_file(filePath);

			if (m_lines.size() == 0) return {  };
			if (filePath.contains("/"))
				m_directory = filePath.new_substr(0, filePath.lastIndexOf("/") + 1);
			if (!__can_file_be_included(m_lines))
				return {  };
			if (!__include_loop()) return {  };
			return __finish();
		}

		std::vector<String> IncludePreprocessor::loadEntryLines(const std::vector<String>& lines, const String& directory)
		{
			m_guards.clear();
			m_lines = lines;
			m_directory = directory;
			// Lines with their own source files (dsc's): the included files are numbered after them.
			m_nextSourceIndex = 0;
			for (auto& line : m_lines)
			{
				const std::string_view t = trimmed(line.cpp_str());
				if (startsWith(t, ".srcfile "))
					m_nextSourceIndex = std::max(m_nextSourceIndex, cast<i32>(std::atoi(std::string(t.substr(9)).c_str())) + 1);
			}
			if (m_directory != "" && !m_directory.endsWith("/"))
				m_directory.add("/");
			if (m_lines.size() == 0) return {  };
			if (!__can_file_be_included(m_lines))
				return {  };
			if (!__include_loop()) return {  };
			return __finish();
		}

		std::vector<String> IncludePreprocessor::__finish(void)
		{
			// The lines that aren't blank.
			std::vector<String> lines;
			lines.reserve(m_lines.size());
			for (auto& line : m_lines)
			{
				if (!trimmed(line.cpp_str()).empty())
					lines.push_back(std::move(line));
			}
			m_lines = std::move(lines);
			return m_lines;
		}

		bool IncludePreprocessor::__can_file_be_included(std::vector<String>& lines)
		{
			std::string guard;
			for (auto& line : lines)
			{
				const std::string_view t = trimmed(line.cpp_str());
				if (startsWithNoCase(t, "@guard "))
				{
					guard = trimmedCopy(t.substr(7));
					line = "";
					break;
				}
			}
			if (guard.empty()) return true;
			for (auto& other : m_guards)
			{
				if (other.cpp_str() == guard)
					return false;
			}
			m_guards.push_back(String(guard));
			return true;
		}

		bool IncludePreprocessor::__include_loop(void)
		{
			// Each @include <file> is replaced with the file's lines (whose own @includes come next).
			// A file that is already in (its @guard) stops the includes there, as it always did.
			std::vector<String>& lines = m_lines;
			for (size_t i = 0; i < lines.size(); i++)
			{
				const std::string_view t = trimmed(lines[i].cpp_str());
				if (!(startsWithNoCase(t, "@include") && t.size() > 8))
					continue;
				std::string_view name = trimmed(t.substr(8));
				if (!startsWith(name, "<") || !endsWith(name, ">"))
					return false;
				name = trimmed(name.substr(1, name.size() - 2));
				auto fileLines = __load_file(String(std::string(name)));
				if (fileLines.size() == 0)
					return false;
				lines.erase(lines.begin() + cast<i64>(i));
				if (!__can_file_be_included(fileLines))
					break;
				lines.insert(lines.begin() + cast<i64>(i), std::make_move_iterator(fileLines.begin()), std::make_move_iterator(fileLines.end()));
				i--;			// (the file's first line is next)
			}
			return true;
		}

		std::vector<String> IncludePreprocessor::__split_with_markers(const String& path, const String& source)
		{
			// The lines that aren't blank (as before), with a .loc marker before each one that can
			// be an instruction: not a directive, a label, a data symbol, a comment, or inside a
			// @group / @struct / @raw_export block. The assembler keeps the markers of the code
			// section only (see Assembler::parseSourceMarker).
			const std::string& text = source.cpp_str();
			const bool hasMarkers = (text.find(".srcfile ") != std::string::npos);
			const i32 index = m_nextSourceIndex;
			std::vector<String> lines;
			if (!hasMarkers)
			{
				m_nextSourceIndex++;
				lines.push_back(String(".srcfile ").add(index).add(" ").add(path));
			}
			i32 lineNr = 0;
			const char* blockEnd = nullptr;
			size_t start = 0;
			while (start <= text.size())
			{
				size_t end = text.find('\n', start);
				if (end == std::string::npos)
					end = text.size();
				lineNr++;
				std::string line = text.substr(start, end - start);
				replaceAll(line, "\t", "    ");
				start = end + 1;
				const std::string_view t = trimmed(line);
				if (t.empty())
				{
					if (end == text.size())
						break;
					continue;
				}
				if (!hasMarkers)
				{
					if (blockEnd != nullptr)
					{
						if (startsWithNoCase(t, blockEnd))
							blockEnd = nullptr;
					}
					else if (startsWithNoCase(t, "@group ") || startsWithNoCase(t, "@struct "))
						blockEnd = "@end";
					else if (startsWithNoCase(t, "@raw_export_start "))
						blockEnd = "@raw_export_end";
					else if (!startsWith(t, "@") && !startsWith(t, ".") && !startsWith(t, "$") && !startsWith(t, "##")
							&& !(endsWith(t, ":") && !contains(t, ' ') && !contains(t, ',')))
						lines.push_back(String(".loc ").add(index).add(" ").add(lineNr));
				}
				lines.push_back(String(line));
				if (end == text.size())
					break;
			}
			return lines;
		}

		std::vector<String> IncludePreprocessor::__load_file(const String& filePath)
		{
			const auto& include_dirs = Assembler::Application::args.include_directories;
			std::string text;
			const String here = m_directory + filePath;
			if (files::isFile(here.cpp_str()) && files::read(here.cpp_str(), text))
				return __split_with_markers(here, String(text));

			for (const auto& dir : include_dirs)
			{
				const String there = dir + filePath;
				if (files::isFile(there.cpp_str()) && files::read(there.cpp_str(), text))
					return __split_with_markers(there, String(text));
			}

			return { };
		}
	}
}
