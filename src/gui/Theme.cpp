#include "Theme.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>

namespace dragon
{
	void loadTheme(ostd::Stylesheet& theme, const String& name, bool clear, ostd::Stylesheet::VariableList& variables)
	{
		const String path = AppPaths::resource(name);
		std::ifstream file(path.cpp_str(), std::ios::binary);
		std::ostringstream content;
		content << file.rdbuf();
		ostd::cpp_string text = content.str();
		const ostd::cpp_string start = "file(\"", folder = AppPaths::resource("").cpp_str();
		for (size_t at = text.find(start); at != ostd::cpp_string::npos; at = text.find(start, at + start.size()))
		{
			if (std::filesystem::path(text.substr(at + start.size(), 2)).is_relative())
				text.insert(at + start.size(), folder);
		}
		theme.loadFromString(text, path, clear, variables);
	}
}
