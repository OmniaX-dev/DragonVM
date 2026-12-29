#include "Tools.hpp"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>

// dtools man-index and man-check: DragonOS's man pages (.man files, the format: the page man-format,
// extra/ds/user_programs/man/man/man-format.man). A package's pages are a folder (its man/); its name is
// the package.txt next to that folder says, or --package.
//
//   man-index <pages folder> <out folder> [--package <name>]: checks the folder's pages, copies them to the
//       out folder and writes its index there, which DragonOS's man reads: a line for each name, alias,
//       entry and heading, "<kind>\t<name>\t<file>\t<anchor>\t<section>\t<summary>" (kind: p a e h).
//   man-check <pages folder>...: checks them all together: the format, and that every link and every
//       "see:" leads to a page (and its anchor) of one of them, and that no name is there twice.

namespace dragon
{
	namespace
	{
		namespace fs = std::filesystem;

		const std::set<std::string> Sections = { "programs", "language", "library", "system", "calls", "files" };

		struct Link { std::string target; int line; };
		struct Entry { std::string name, anchor, summary; };
		struct Heading { std::string text, anchor; };
		struct Page
		{
			std::string package, path, file;			// (file: in its folder)
			std::string name, section, summary;
			std::vector<std::string> aliases, see;
			std::set<std::string> anchors;
			std::vector<Entry> entries;
			std::vector<Heading> headings;
			std::vector<Link> links;
		};

		struct Checker
		{
			int errors = 0;
			void error(const std::string& path, int line, const std::string& what)
			{
				std::cerr << path;
				if (line > 0)
					std::cerr << ":" << line;
				std::cerr << ": " << what << "\n";
				errors++;
			}
		};

		std::string trim(const std::string& s)
		{
			size_t a = s.find_first_not_of(" \t\r");
			if (a == std::string::npos)
				return "";
			size_t b = s.find_last_not_of(" \t\r");
			return s.substr(a, b - a + 1);
		}
		std::vector<std::string> split_list(const std::string& s)
		{
			std::vector<std::string> out;
			std::stringstream in(s);
			for (std::string item; std::getline(in, item, ',');)
				if (!trim(item).empty())
					out.push_back(trim(item));
			return out;
		}
		// A heading's anchor: its letters and digits in lower case, the rest one '-'.
		std::string slug(const std::string& text)
		{
			std::string out;
			for (unsigned char c : text)
			{
				if (std::isalnum(c))
					out += (char)std::tolower(c);
				else if (!out.empty() && out.back() != '-')
					out += '-';
			}
			while (!out.empty() && out.back() == '-')
				out.pop_back();
			return out;
		}
		bool valid_name(const std::string& n)
		{
			if (n.empty())
				return false;
			for (unsigned char c : n)
				if (!(std::isalnum(c) || c == '_' || c == '-' || c == ':' || c == '.' || c == '/' || c == '+'))
					return false;
			return true;
		}
		bool is_option_term(const std::string& line)
		{
			return line.size() >= 2 && line[0] == '-' && (std::isalnum((unsigned char)line[1]) || line[1] == '?' ||
					(line[1] == '-' && line.size() >= 3 && std::isalnum((unsigned char)line[2])));
		}
		// An option's anchor: its first word ("-l" of "-l, --long <n>").
		std::string option_anchor(const std::string& line)
		{
			size_t end = line.find_first_of(" ,=\t");
			return line.substr(0, end);
		}

		// A `code` span that starts at i (a run of backticks): where the same run closes it (the index after
		// it), or npos. Inside, every character is itself, \ too.
		size_t code_end(const std::string& line, size_t i)
		{
			size_t k = 0;
			while (i + k < line.size() && line[i + k] == '`') k++;
			for (size_t j = i + k; j < line.size();)
			{
				if (line[j] != '`') { j++; continue; }
				size_t r = 0;
				while (j + r < line.size() && line[j + r] == '`') r++;
				if (r == k) return j + r;
				j += r;
			}
			return std::string::npos;
		}
		// The cells of a table's row (its | that aren't in code or after a \).
		int cell_count(const std::string& line)
		{
			int bars = 0;
			for (size_t i = 0; i < line.size(); i++)
			{
				if (line[i] == '\\') { i++; continue; }
				if (line[i] == '`') { size_t e = code_end(line, i); if (e == std::string::npos) break; i = e - 1; continue; }
				if (line[i] == '|') bars++;
			}
			return std::max(bars - 1, 0);
		}

		// The links of a line ([[target]], [[target|text]]), and whether its `code` spans end on it.
		void inline_check(Checker& c, Page& p, const std::string& line, int n)
		{
			for (size_t i = 0; i < line.size(); i++)
			{
				if (line[i] == '\\' && i + 1 < line.size()) { i++; continue; }
				if (line[i] == '`')
				{
					size_t e = code_end(line, i);
					if (e == std::string::npos) { c.error(p.path, n, "a `code` span that doesn't end on its line"); return; }
					i = e - 1;
					continue;
				}
				if (line.compare(i, 2, "[[") == 0)
				{
					size_t end = line.find("]]", i + 2);
					if (end == std::string::npos) { c.error(p.path, n, "a [[link]] that isn't closed on its line"); return; }
					std::string inner = line.substr(i + 2, end - i - 2);
					std::string target = trim(inner.substr(0, inner.find('|')));
					if (target.empty())
						c.error(p.path, n, "an empty [[link]]");
					else
						p.links.push_back({ target, n });
					i = end + 1;
				}
			}
		}

		bool parse(Checker& c, const fs::path& path, const std::string& package, Page& p)
		{
			p.package = package;
			p.path = path.string();
			p.file = path.filename().string();
			std::ifstream in(path, std::ios::binary);
			if (!in) { c.error(p.path, 0, "can't be read"); return false; }
			std::vector<std::string> lines;
			for (std::string l; std::getline(in, l);)
			{
				if (!l.empty() && l.back() == '\r')
					l.pop_back();
				lines.push_back(l);
			}
			int before = c.errors;
			for (size_t i = 0; i < lines.size(); i++)
				for (unsigned char ch : lines[i])
					if (ch >= 0x80 || (ch < 0x20 && ch != '\t'))
					{
						c.error(p.path, (int)i + 1, "only ASCII: DragonOS's screen has its own characters above 127");
						break;
					}
			// The header, up to "---".
			size_t at = 0;
			bool ended = false;
			for (; at < lines.size(); at++)
			{
				const std::string line = trim(lines[at]);
				if (line == "---") { at++; ended = true; break; }
				if (line.empty() || line[0] == '#')
					continue;
				size_t colon = line.find(':');
				if (colon == std::string::npos) { c.error(p.path, (int)at + 1, "the header has \"key: value\" lines, and ends with ---"); continue; }
				const std::string key = trim(line.substr(0, colon)), value = trim(line.substr(colon + 1));
				if (key == "name") p.name = value;
				else if (key == "section") p.section = value;
				else if (key == "summary") p.summary = value;
				else if (key == "aliases") p.aliases = split_list(value);
				else if (key == "see") p.see = split_list(value);
				else c.error(p.path, (int)at + 1, "the header has no \"" + key + "\" (name, section, summary, aliases, see)");
			}
			if (!ended) c.error(p.path, 0, "the header doesn't end (a line ---)");
			if (!valid_name(p.name)) c.error(p.path, 0, "name: missing, or not a name (letters, digits, _ - : . / +)");
			if (Sections.count(p.section) == 0) c.error(p.path, 0, "section: one of programs, language, library, system, calls, files");
			if (p.summary.empty()) c.error(p.path, 0, "summary: missing");
			for (auto& a : p.aliases)
				if (!valid_name(a)) c.error(p.path, 0, "aliases: \"" + a + "\" isn't a name");

			// The body.
			auto add_anchor = [&](const std::string& anchor, int n) {
				if (anchor.empty()) { c.error(p.path, n, "a heading without letters or digits: give it an {#anchor}"); return; }
				if (!p.anchors.insert(anchor).second)
					c.error(p.path, n, "the anchor \"" + anchor + "\" is there twice (a heading can say {#another})");
			};
			std::string fence;
			int fence_line = 0;
			int table_columns = -1;
			for (; at < lines.size(); at++)
			{
				const std::string& raw = lines[at];
				const int n = (int)at + 1;
				const std::string line = trim(raw);
				// (A block that starts with n backticks ends with a line of n: ```` shows ``` in it.)
				if (!fence.empty())
				{
					if (line == fence) fence.clear();
					continue;
				}
				if (line.rfind("```", 0) == 0)
				{
					fence = line.substr(0, line.find_first_not_of('`'));
					fence_line = n;
					table_columns = -1;
					continue;
				}
				if (line.empty()) { table_columns = -1; continue; }
				const bool indented = raw[0] == ' ' || raw[0] == '\t';
				if (line[0] == '|' && !indented)
				{
					const int cells = cell_count(line);
					if (line.back() != '|')
						c.error(p.path, n, "a table's row ends with |");
					else if (table_columns < 0)
						table_columns = cells;
					else if (cells != table_columns)
						c.error(p.path, n, "this row has " + std::to_string(cells) + " cells, the table's first " + std::to_string(table_columns));
					if (line.find_first_not_of("|-: ") != std::string::npos)
						inline_check(c, p, line, n);
					continue;
				}
				table_columns = -1;
				if (!indented && line[0] == '#')
				{
					size_t level = line.find_first_not_of('#');
					if (level > 3 || level >= line.size() || line[level] != ' ') { c.error(p.path, n, "a heading is #, ## or ###, and a space"); continue; }
					std::string text = trim(line.substr(level));
					std::string anchor;
					size_t brace = text.rfind("{#");
					if (brace != std::string::npos && text.back() == '}')
					{
						anchor = text.substr(brace + 2, text.size() - brace - 3);
						text = trim(text.substr(0, brace));
					}
					else
						anchor = slug(text);
					add_anchor(anchor, n);
					p.headings.push_back({ text, anchor });
					inline_check(c, p, text, n);
					continue;
				}
				if (!indented && line.rfind("@ ", 0) == 0)
				{
					std::string rest = trim(line.substr(2)), name = rest, summary;
					size_t sep = rest.find(": ");
					if (sep != std::string::npos) { name = trim(rest.substr(0, sep)); summary = trim(rest.substr(sep + 2)); }
					if (!valid_name(name)) { c.error(p.path, n, "an entry (@ name: summary) needs a name"); continue; }
					add_anchor(name, n);
					p.entries.push_back({ name, name, summary });
					inline_check(c, p, summary, n);
					continue;
				}
				if (!indented && line.rfind("synopsis:", 0) == 0)
				{
					int square = 0, angle = 0;
					for (char ch : line.substr(9))
					{
						square += ch == '[' ? 1 : ch == ']' ? -1 : 0;
						angle += ch == '<' ? 1 : ch == '>' ? -1 : 0;
						if (square < 0 || angle < 0) break;
					}
					if (square != 0 || angle != 0) c.error(p.path, n, "a synopsis whose [ ] or < > don't pair");
					if (trim(line.substr(9)).empty()) c.error(p.path, n, "an empty synopsis");
					continue;
				}
				if (!indented && is_option_term(line))
				{
					const std::string anchor = option_anchor(line);
					if (!p.anchors.insert(anchor).second)
						c.error(p.path, n, "the option " + anchor + " is described twice");
					continue;
				}
				inline_check(c, p, line, n);
			}
			if (!fence.empty()) c.error(p.path, fence_line, "a ``` block that doesn't end");
			return c.errors == before;
		}

		// The package's name: the package.txt next to the pages' folder says it.
		std::string package_of(const fs::path& folder)
		{
			std::ifstream in(folder.parent_path() / "package.txt");
			for (std::string l; std::getline(in, l);)
				if (l.rfind("package:", 0) == 0)
					return trim(l.substr(8));
			return "";
		}

		bool read_folder(Checker& c, const fs::path& folder, std::string package, std::vector<Page>& pages)
		{
			std::error_code ec;
			if (!fs::is_directory(folder, ec)) { c.error(folder.string(), 0, "not a folder"); return false; }
			if (package.empty())
				package = package_of(fs::absolute(folder).lexically_normal());
			if (package.empty()) { c.error(folder.string(), 0, "no package.txt next to it (or --package <name>)"); return false; }
			std::vector<fs::path> files;
			for (auto& e : fs::directory_iterator(folder))
				if (e.is_regular_file() && e.path().extension() == ".man")
					files.push_back(e.path());
			std::sort(files.begin(), files.end());
			if (files.empty()) { c.error(folder.string(), 0, "no pages (.man files) in it"); return false; }
			const size_t first = pages.size();
			for (auto& f : files)
			{
				Page p;
				parse(c, f, package, p);
				pages.push_back(p);
			}
			// (In the order of their names, as man lists them: arc before arc-package, which arc-package.man isn't.)
			std::stable_sort(pages.begin() + first, pages.end(), [](const Page& a, const Page& b) { return a.name < b.name; });
			return true;
		}

		// Names are found across every page, and are each there once.
		void check_links(Checker& c, const std::vector<Page>& pages)
		{
			std::map<std::string, std::pair<const Page*, std::string>> names;		// name -> (page, anchor)
			auto add = [&](const std::string& name, const Page& p, const std::string& anchor) {
				auto it = names.find(name);
				if (it != names.end() && !(it->second.first == &p && it->second.second == anchor))
					c.error(p.path, 0, "the name \"" + name + "\" is also " + it->second.first->path + "'s");
				else
					names[name] = { &p, anchor };
			};
			for (auto& p : pages)
			{
				add(p.name, p, "");
				for (auto& a : p.aliases) add(a, p, "");
				for (auto& e : p.entries) add(e.name, p, e.anchor);
			}
			auto resolve = [&](const Page& from, const std::string& target, int line) {
				std::string name = target, anchor;
				size_t hash = target.find('#');
				if (hash != std::string::npos) { name = target.substr(0, hash); anchor = target.substr(hash + 1); }
				const Page* page = &from;
				if (!name.empty())
				{
					auto it = names.find(name);
					if (it == names.end()) { c.error(from.path, line, "no page or entry \"" + name + "\""); return; }
					page = it->second.first;
				}
				if (!anchor.empty() && page->anchors.count(anchor) == 0)
					c.error(from.path, line, page->name + " has no \"#" + anchor + "\" (a heading, an entry or an option)");
			};
			for (auto& p : pages)
			{
				for (auto& l : p.links) resolve(p, l.target, l.line);
				for (auto& s : p.see) resolve(p, s, 0);
			}
		}

		std::string clean(std::string s)
		{
			std::replace(s.begin(), s.end(), '\t', ' ');
			return s;
		}
	}

	i32 Tools::tool_man_index(int argc, char** argv)
	{
		std::string from, to, package;
		for (int i = 2; i < argc; i++)
		{
			const std::string a = argv[i];
			if (a == "--package" && i + 1 < argc) package = argv[++i];
			else if (from.empty()) from = a;
			else if (to.empty()) to = a;
			else from.clear(), i = argc;
		}
		if (to.empty())
			to = from;
		if (from.empty())
		{
			std::cerr << "Usage: dtools man-index <pages folder> [<out folder>] [--package <name>]\n"
				<< "  Checks the pages and writes their index (without an out folder, or the same: next to them; else copies them too)\n";
			return ErrorInvalidArgs;
		}
		Checker c;
		std::vector<Page> pages;
		read_folder(c, from, package, pages);
		if (c.errors > 0)
		{
			std::cerr << "dtools: man-index: " << c.errors << " problem(s) in " << from << "\n";
			return ErrorInvalidArgs;
		}
		std::error_code ec;
		fs::create_directories(to, ec);
		// (The same folder: only its index, which the package then installs with its pages.)
		const bool in_place = fs::equivalent(from, to, ec);
		std::ostringstream index;
		for (auto& p : pages)
		{
			if (!in_place)
				fs::copy_file(p.path, fs::path(to) / p.file, fs::copy_options::overwrite_existing, ec);
			if (ec) { std::cerr << "dtools: man-index: " << p.path << ": " << ec.message() << "\n"; return ErrorInvalidArgs; }
			const std::string tail = "\t" + p.section + "\t" + clean(p.summary) + "\n";
			index << "p\t" << p.name << "\t" << p.file << "\t" << tail;
			for (auto& a : p.aliases) index << "a\t" << a << "\t" << p.file << "\t" << tail;
			for (auto& e : p.entries)
				index << "e\t" << e.name << "\t" << p.file << "\t" << e.anchor << "\t" << p.section << "\t" << clean(e.summary.empty() ? p.summary : e.summary) << "\n";
			for (auto& h : p.headings)
				index << "h\t" << clean(h.text) << "\t" << p.file << "\t" << h.anchor << tail;
		}
		// (Only rewritten when it changes: the build's later steps go by the time.)
		const fs::path out = fs::path(to) / "index";
		std::ifstream old(out, std::ios::binary);
		std::stringstream was;
		was << old.rdbuf();
		if (!old || was.str() != index.str())
		{
			std::ofstream f(out, std::ios::binary | std::ios::trunc);
			f << index.str();
			if (!f) { std::cerr << "dtools: man-index: can't write " << out.string() << "\n"; return ErrorInvalidArgs; }
		}
		return ErrorNoError;
	}

	i32 Tools::tool_man_check(int argc, char** argv)
	{
		if (argc < 3)
		{
			std::cerr << "Usage: dtools man-check <pages folder>...\n";
			return ErrorInvalidArgs;
		}
		Checker c;
		std::vector<Page> pages;
		pages.reserve(4096);
		size_t folders = 0;
		for (int i = 2; i < argc; i++, folders++)
			read_folder(c, argv[i], "", pages);
		check_links(c, pages);
		if (c.errors > 0)
		{
			std::cerr << "dtools: man-check: " << c.errors << " problem(s)\n";
			return ErrorInvalidArgs;
		}
		std::cout << pages.size() << " pages in " << folders << " packages: no problems\n";
		return ErrorNoError;
	}
}
