#include "Tools.hpp"
#include "Arcane.hpp"
#include "DynamicLinking.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>

// dtools repo <command> [...]: the repositories of Arcane, DragonOS's package manager (see
// print_repo_help() for the commands, Arcane.hpp for the files).

namespace dragon
{
	namespace
	{
		using ostd::ConsoleColors;
		using namespace arcane;
		namespace fs = std::filesystem;
		using Strings = std::vector<std::string>;

		constexpr uint64_t MaxArchive = 256ull * 1024 * 1024;

		bool readFile(const fs::path& path, Bytes& out)
		{
			std::error_code ec;
			if (!fs::is_regular_file(path, ec))
				return false;
			std::ifstream in(path, std::ios::binary);
			out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
			return !in.bad();
		}

		// Written next to it, then moved over it: never a half written one.
		bool writeFile(const fs::path& path, const Bytes& bytes, std::string& error)
		{
			std::error_code ec;
			fs::create_directories(path.parent_path(), ec);
			fs::path temp = path;
			temp += ".new";
			{
				std::ofstream file(temp, std::ios::binary | std::ios::trunc);
				file.write(reinterpret_cast<const char*>(bytes.data()), (std::streamsize)bytes.size());
				file.close();
				if (!file)
				{
					error = "unable to write '" + temp.string() + "'";
					fs::remove(temp, ec);
					return false;
				}
			}
			fs::rename(temp, path, ec);
			if (ec)
			{
				error = "unable to write '" + path.string() + "'";
				fs::remove(temp, ec);
			}
			return error.empty();
		}

		Bytes toBytes(const std::string& s) { return Bytes(s.begin(), s.end()); }
		bool isFolder(const fs::path& path) { std::error_code ec; return fs::is_directory(path, ec); }

		// The repository's folder and its index.
		struct Repo
		{
			fs::path folder;
			Index index;

			fs::path indexFile(void) const { return folder / "arc" / "index"; }
			fs::path signatureFile(void) const { return folder / "arc" / "index.sig"; }
			fs::path keyFile(void) const { return folder / "arc" / "key.pub"; }

			bool open(const std::string& path, std::string& error)
			{
				folder = path;
				Bytes bytes;
				if (!readFile(indexFile(), bytes))
				{
					error = "'" + path + "' isn't a repository: it has no arc/index (dtools repo new makes one)";
					return false;
				}
				if (!index.read(std::string(bytes.begin(), bytes.end()), error))
				{
					error = indexFile().string() + ": " + error;
					return false;
				}
				return true;
			}

			// The index changed: one more in its serial.
			bool save(std::string& error)
			{
				index.info.set("serial", std::to_string(index.serial() + 1));
				const Bytes bytes = toBytes(index.write());
				if (bytes.size() > MaxIndex)
				{
					error = "the index would be larger than " + std::to_string(MaxIndex) + " bytes, the most DragonOS can check";
					return false;
				}
				return writeFile(indexFile(), bytes, error);
			}

			// Is the key file in the folder that gets published?
			bool contains(const std::string& path) const
			{
				std::error_code ec;
				const fs::path inside = fs::weakly_canonical(path, ec), root = fs::weakly_canonical(folder, ec);
				const auto end = std::mismatch(root.begin(), root.end(), inside.begin(), inside.end());
				return end.first == root.end();
			}

			bool sign(const std::string& key, std::string& fingerprint, std::string& error)
			{
				if (contains(key))
				{
					error = "the private key is in the repository's folder, where it would be published: move it out";
					return false;
				}
				Bytes bytes, signature, publicKey, old;
				if (!readFile(indexFile(), bytes))
				{
					error = "unable to read '" + indexFile().string() + "'";
					return false;
				}
				if (!arcane::sign(key, bytes, signature, publicKey, error))
					return false;
				// Whoever uses the repository has accepted its key: another one locks them all out.
				if (readFile(keyFile(), old) && old != publicKey)
				{
					error = "this isn't the repository's key (arc/key.pub: " + arcane::fingerprint(old) + "; this one: " + arcane::fingerprint(publicKey)
						+ "). To change the key for good, delete arc/key.pub first: everyone who uses the repository will have to accept the new one";
					return false;
				}
				fingerprint = arcane::fingerprint(publicKey);
				return writeFile(keyFile(), publicKey, error) && writeFile(signatureFile(), signature, error);
			}
		};

		std::string label(const Block& e)
		{
			const std::string kind = e.get("kind");
			return e.get("package") + (kind == "group" ? " (group)" : " " + e.get("version") + (kind == "source" ? " (source)" : ""));
		}

		// Where an entry's .arc is, in the repository.
		std::string fileOf(const Block& e)
		{
			const std::string name = e.get("package");
			return "packages/" + name + "/" + name + "-" + e.get("version") + "." + (e.get("kind") == "source" ? std::string("src") : e.get("arch")) + ".arc";
		}

		// "from -> to": false when it isn't one.
		bool splitArrow(const std::string& line, std::string& from, std::string& to)
		{
			const size_t arrow = line.find("->");
			from = line.substr(0, arrow);
			to = arrow == std::string::npos ? "" : line.substr(arrow + 2);
			from.erase(from.find_last_not_of(' ') + 1);
			to.erase(0, to.find_first_not_of(' ') == std::string::npos ? to.size() : to.find_first_not_of(' '));
			return !from.empty() && !to.empty() && arrow != std::string::npos;
		}
		std::vector<std::string> all(const Block& e, const std::string& name)
		{
			std::vector<std::string> out;
			for (const auto& f : e.fields)
			{
				if (f.name == name)
					out.push_back(f.value);
			}
			return out;
		}
		bool validOption(const std::string& name)
		{
			if (name.empty() || name.size() > 24 || !std::islower((unsigned char)name[0]))
				return false;
			return std::all_of(name.begin(), name.end(), [](char c) { return std::islower((unsigned char)c) || std::isdigit((unsigned char)c) || c == '_'; });
		}
		// "midi off Music through the MIDI port": the name, on, the summary. false: it isn't one.
		bool parseOption(const std::string& text, std::string& name, bool& on, std::string& summary)
		{
			const size_t a = text.find(' ');
			const size_t b = a == std::string::npos ? a : text.find(' ', a + 1);
			if (b == std::string::npos)
				return false;
			name = text.substr(0, a);
			const std::string state = text.substr(a + 1, b - a - 1);
			summary = text.substr(text.find_first_not_of(' ', b) == std::string::npos ? text.size() : text.find_first_not_of(' ', b));
			on = state == "on";
			return validOption(name) && (state == "on" || state == "off") && !summary.empty();
		}
		// "libmidi >= 0.2 for midi": the dependency and the option.
		bool parseOptional(const std::string& text, std::string& dependency, std::string& option)
		{
			const size_t at = text.rfind(" for ");
			if (at == std::string::npos)
				return false;
			dependency = text.substr(0, at);
			option = text.substr(at + 5);
			option.erase(0, option.find_first_not_of(' ') == std::string::npos ? option.size() : option.find_first_not_of(' '));
			Dependency d;
			return parseDependency(dependency, d) && validOption(option);
		}
		// A source package's own fields (other/info/dragon.html#arc-make/source-packages): "", or the first problem.
		std::string checkSourceFields(const Block& e)
		{
			std::set<std::string> options;
			for (const auto& o : all(e, "option"))
			{
				std::string name, summary;
				bool on = false;
				if (!parseOption(o, name, on, summary))
					return "option: '" + o + "' must be as \"midi off Music through the MIDI port\" (a name of a-z 0-9 _, on or off, what it does)";
				if (!options.insert(name).second)
					return "option: " + name + " is written twice";
			}
			for (const auto& o : all(e, "optional"))
			{
				std::string dependency, option;
				if (!parseOptional(o, dependency, option))
					return "optional: '" + o + "' must be as \"libmidi >= 0.2 for midi\"";
				if (options.count(option) == 0)
					return "optional: " + option + " isn't one of the options";
			}
			if (all(e, "build").empty())
				return "build: is missing (the commands that build it)";
			const auto results = all(e, "result");
			if (results.empty())
				return "result: is missing (what the build makes, and where it goes)";
			for (const auto& r : results)
			{
				std::string from, to;
				if (!splitArrow(r, from, to))
					return "result: '" + r + "' must be as \"snake.drx -> /bin/snake\"";
				std::string wrong = checkPath(from, false);
				if (wrong.empty())
					wrong = checkPath(to, true);
				if (!wrong.empty())
					return "result: '" + r + "': " + wrong;
			}
			const std::string dir = e.get("build-dir");
			if (!dir.empty() && !checkPath(dir, false).empty())
				return "build-dir: '" + dir + "': " + checkPath(dir, false);
			return "";
		}

		// What is wrong with an entry's fields (an index's, a manifest's or a description's): "", or the first.
		std::string checkFields(const Block& e)
		{
			const std::string kind = e.get("kind");
			if (!validName(e.get("package")))
				return "package: '" + e.get("package") + "' isn't a valid name (a-z 0-9 + - . _ , at most " + std::to_string(MaxName) + " characters)";
			if (kind != "binary" && kind != "source" && kind != "group")
				return "kind: must be binary, source or group";
			if (e.get("summary").empty())
				return "summary: is missing";
			if (kind == "group")
			{
				const Strings members = split(e.get("members"));
				for (const auto& m : members)
				{
					if (!validName(m))
						return "members: '" + m + "' isn't a valid name";
				}
				return members.empty() ? "members: is missing" : "";
			}
			Version version;
			if (!parseVersion(e.get("version"), version, true))
				return "version: must be major.minor.patch-build, as 1.2.0-1";
			if (kind == "binary" && !isArch(e.get("arch")))
				return std::string("arch: must be ") + Arch + " (any dragon CPU) or " + ArchDragon2;
			for (const char* field : { "depends", "build-depends" })
			{
				for (const auto& d : split(e.get(field)))
				{
					Dependency dependency;
					if (!parseDependency(d, dependency))
						return std::string(field) + ": '" + d + "' must be a name, or as \"libstd >= 0.3\" (=, >=, >, <=, <)";
				}
			}
			if (kind == "source")
			{
				const std::string wrong = checkSourceFields(e);
				if (!wrong.empty())
					return wrong;
			}
			for (const char* field : { "abi", "provides" })
			{
				for (const auto& a : split(e.get(field)))
				{
					Abi abi;
					if (!parseAbi(a, abi))
						return std::string(field) + ": '" + a + "' must be as \"libstd 8F21C0DE\"";
				}
			}
			return "";
		}

		// What an entry needs that isn't in this index (it may be in another repository).
		Strings missing(const Index& index, const Block& e)
		{
			Strings out;
			auto any = [&](auto&& accepts) { return std::any_of(index.entries.begin(), index.entries.end(), accepts); };
			for (const auto& m : split(e.get("members")))
			{
				if (!any([&](const Block& o) { return o.get("package") == m; }))
					out.push_back("member " + m);
			}
			for (const auto& text : split(e.get("depends")))
			{
				Dependency d;
				parseDependency(text, d);
				if (!any([&](const Block& o) { Version v; return o.get("package") == d.name && o.get("kind") == "binary" && parseVersion(o.get("version"), v, true) && d.accepts(v); }))
					out.push_back("package " + text);
			}
			for (const auto& text : split(e.get("abi")))
			{
				if (!any([&](const Block& o) { const Strings p = split(o.get("provides")); return std::find(p.begin(), p.end(), text) != p.end(); }))
					out.push_back("library " + text);
			}
			return out;
		}

		// ---- Descriptions: what dtools repo add packs ----
		// One file of "installs": from (on the host) and to.
		bool addFiles(const fs::path& base, const std::string& line, bool absolute, Archive& arc, Strings& notes, std::string& error)
		{
			std::string from, to;
			if (!absolute && line.find("->") == std::string::npos)
				from = to = line;							// (a source package's: in the same place)
			else if (!splitArrow(line, from, to))
			{
				error = "must be as \"snake.drx -> /bin/snake\"";
				return false;
			}
			std::vector<std::pair<fs::path, std::string>> found;
			const fs::path source = base / from;
			std::error_code ec;
			if (fs::is_directory(source, ec))
			{
				while (to.size() > 1 && to.back() == '/')
					to.pop_back();
				for (auto it = fs::recursive_directory_iterator(source, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
				{
					const std::string relative = it->path().lexically_relative(source).generic_string();
					if (it->path().filename().string()[0] == '.')		// (.git, .DS_Store, ...)
					{
						notes.push_back("left out: " + (source / relative).generic_string());
						if (it->is_directory())
							it.disable_recursion_pending();
					}
					else if (it->is_symlink())
					{
						error = "'" + it->path().string() + "' is a link: put what it points to in its place";
						return false;
					}
					else if (it->is_regular_file())
						found.push_back({ it->path(), (to == "/" ? "" : (to == "." ? "" : to)) + (to == "." ? "" : "/") + relative });
				}
				if (ec)
				{
					error = "unable to read '" + source.string() + "'";
					return false;
				}
				std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
				if (found.empty())
				{
					error = "'" + source.string() + "' has no files";
					return false;
				}
			}
			else
				found.push_back({ source, to + (to.back() == '/' ? source.filename().string() : "") });

			for (const auto& f : found)
			{
				File file;
				file.path = f.second;
				const std::string wrong = checkPath(file.path, absolute);
				if (!wrong.empty())
					error = "'" + file.path + "': " + wrong;
				else if (std::any_of(arc.files.begin(), arc.files.end(), [&](const File& o) { return o.path == file.path; }))
					error = "'" + file.path + "' is written twice";
				else if (!readFile(f.first, file.data))
					error = "unable to read '" + f.first.string() + "'";
				if (!error.empty())
					return false;
				if (dyn::isProgram(file.data) || drx::isDRX(file.data))
					file.permissions = 0x1ED;							// 0755
				arc.files.push_back(std::move(file));
			}
			return true;
		}

		// $VERSION: the package's version ("0.9.0-1"); $RELEASE: without the build ("0.9.0").
		std::string expandVersion(const Block& description, std::string text)
		{
			const std::string version = description.get("version");
			const std::string release = version.substr(0, version.find('-'));
			for (const auto& v : std::vector<std::pair<std::string, std::string>> { { "$VERSION", version }, { "$RELEASE", release } })
			{
				for (size_t at = text.find(v.first); at != std::string::npos; at = text.find(v.first, at + v.second.size()))
					text.replace(at, v.first.size(), v.second);
			}
			return text;
		}

		// "dragon-os/default = $RELEASE": a file the source package gets with that text (and a new line).
		// $VERSION is the package's version, $RELEASE without the build ("0.9.0").
		bool addText(const Block& description, const std::string& line, Archive& arc, std::string& error)
		{
			const size_t equals = line.find(" = ");
			if (equals == std::string::npos)
			{
				error = "must be as \"dragon-os/default = $RELEASE\"";
				return false;
			}
			File file;
			file.path = line.substr(0, equals);
			const std::string text = expandVersion(description, line.substr(equals + 3));
			error = checkPath(file.path, false);
			if (error.empty() && std::any_of(arc.files.begin(), arc.files.end(), [&](const File& o) { return o.path == file.path; }))
				error = "'" + file.path + "' is written twice";
			if (!error.empty())
				return false;
			file.data = toBytes(text + "\n");
			arc.files.push_back(std::move(file));
			return true;
		}

		// A source package also gets what its .ds files #include from the sources (and what those include),
		// so that it builds by itself: "#include(../common/fstab.ds)" from user_programs/disk/main.ds is
		// user_programs/common/fstab.ds. (One in an #if is taken too: that only adds a file. One that isn't in
		// the sources is left to the -I folders.)
		bool addIncludes(const fs::path& base, Archive& arc, std::string& error)
		{
			for (size_t i = 0; i < arc.files.size(); i++)
			{
				if (fs::path(arc.files[i].path).extension() != ".ds")
					continue;
				const std::string text(arc.files[i].data.begin(), arc.files[i].data.end());
				const fs::path folder = fs::path(arc.files[i].path).parent_path();
				for (size_t at = text.find("#include("); at != std::string::npos; at = text.find("#include(", at + 9))
				{
					const size_t start = text.find_last_of('\n', at) == std::string::npos ? 0 : text.find_last_of('\n', at) + 1;
					if (text.find_first_not_of(" \t", start) != at)
						continue;								// (only at a line's start)
					const size_t end = text.find(')', at);
					if (end == std::string::npos)
						continue;
					std::string name = text.substr(at + 9, end - at - 9);
					if (name.size() >= 2 && name.front() == '"' && name.back() == '"')
						name = name.substr(1, name.size() - 2);
					if (name.empty() || name[0] == '<')
						continue;
					const std::string path = (folder / name).lexically_normal().generic_string();
					if (path.rfind("..", 0) == 0)
					{
						error = arc.files[i].path + " includes " + name + ", which is outside the sources";
						return false;
					}
					if (std::any_of(arc.files.begin(), arc.files.end(), [&](const File& o) { return o.path == path; }))
						continue;
					File file;
					file.path = path;
					if (!readFile(base / path, file.data))
						continue;
					arc.files.push_back(std::move(file));
				}
			}
			std::sort(arc.files.begin(), arc.files.end(), [](const File& a, const File& b) { return a.path < b.path; });
			return true;
		}

		// The source package that a binary description makes by itself (dtools repo add --sources): its folder
		// (folder: from the sources' root) and what it includes, built as cmake/DScript.cmake builds it, with
		// the results where the binary's install: lines put them. false: an install: line it can't make (a
		// source.txt next to it says how, or source: no).
		bool autoSource(const Block& binary, const fs::path& sources, const std::string& folder, Block& out, std::string& error)
		{
			out = {};
			out.line = binary.line;
			auto add = [&](const std::string& name, const std::string& value) { if (!value.empty()) out.fields.push_back({ name, value, binary.line }); };
			add("package", binary.get("package"));
			add("version", binary.get("version"));
			add("kind", "source");
			add("summary", binary.get("summary"));
			add("depends", binary.get("depends"));
			add("build-depends", "dsc");
			add("after", binary.get("after"));
			add("config", binary.get("config"));
			for (const auto& f : binary.fields)
			{
				if (f.name == "mode")
					add("mode", f.value);
			}
			const std::string arch = binary.get("arch") == ArchDragon2 ? "dragon2" : "$ARCH";
			const std::string linking = binary.get("linking") == "static" ? "" : " --dynamic";
			bool library = false;
			std::vector<std::string> builds, results;
			for (const auto& f : binary.fields)
			{
				if (f.name != "install")
					continue;
				std::string from, to;
				splitArrow(f.value, from, to);
				const fs::path path(from);
				const std::string stem = path.stem().string();
				if (path.parent_path() == "programs" && path.extension() == ".drx")
				{
					builds.push_back("dsc " + folder + "/main.ds -o " + stem + ".drx" + linking + " -O --arch " + arch);
					results.push_back(stem + ".drx -> " + to);
				}
				else if ((path.parent_path() == "lib" && path.extension() == ".drl") || (path.parent_path() == "lib/guest" && path.extension() == ".dlib"))
				{
					library = true;
					results.push_back(stem + path.extension().string() + " -> " + to);
				}
				else if (!path.empty() && *path.begin() == binary.get("package") && path != binary.get("package") && fs::exists(sources / folder / path.lexically_relative(binary.get("package"))))
				{
					// (Data that the build copies from the package's folder, a folder or a file: dcurses/themes is
					// libs/dcurses/themes.)
					results.push_back((fs::path(folder) / path.lexically_relative(binary.get("package"))).generic_string() + " -> " + to);
				}
				else
				{
					error = "install: " + f.value + ": a source package can't be made from it by itself. Write a source.txt next to it, or add \"source: no\"";
					return false;
				}
			}
			// The package's folder; a library's without lib/, where the build puts what it made.
			std::vector<std::string> installs;
			if (!library)
				installs.push_back(folder);
			else
			{
				installs.push_back(folder + "/src");
				installs.push_back(folder + "/package.txt");
				for (const auto& r : results)
				{
					std::string from, to;
					splitArrow(r, from, to);
					if (from.find('/') != std::string::npos)
						installs.push_back(from);			// (its data)
				}
			}
			for (const auto& i : installs)
				add("install", i);
			if (library)
			{
				const bool shared = std::any_of(results.begin(), results.end(), [](const std::string& r) { return r.find(".drl ->") != std::string::npos; });
				builds.insert(builds.begin(), "dsc --lib" + std::string(shared ? " --shared" : "") + " $SOURCES(" + folder + "/src) -o "
					+ binary.get("package") + ".dlib -O --arch dragon1 --strip-debug");
			}
			for (const auto& b : builds)
				add("build", b);
			for (const auto& r : results)
				add("result", r);
			return true;
		}

		// A build line's $SOURCES(folder): the .ds files in it and below, from the sources' root, sorted as cmake's
		// GLOB_RECURSE has them (a library is compiled from all of its files, in that order).
		bool expandSources(const fs::path& base, std::string& line, std::string& error)
		{
			for (size_t at = line.find("$SOURCES("); at != std::string::npos; at = line.find("$SOURCES(", at))
			{
				const size_t end = line.find(')', at);
				if (end == std::string::npos)
				{
					error = "$SOURCES( without its )";
					return false;
				}
				const std::string folder = line.substr(at + 9, end - at - 9);
				std::vector<std::string> files;
				std::error_code ec;
				for (auto it = fs::recursive_directory_iterator(base / folder, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
				{
					if (it->is_regular_file() && it->path().extension() == ".ds")
						files.push_back((fs::path(folder) / it->path().lexically_relative(base / folder)).generic_string());
				}
				std::sort(files.begin(), files.end());
				if (files.empty())
				{
					error = "$SOURCES(" + folder + "): " + (base / folder).string() + " has no .ds files";
					return false;
				}
				std::string list;
				for (const auto& f : files)
					list += (list.empty() ? "" : " ") + f;
				line.replace(at, end + 1 - at, list);
				at += list.size();
			}
			return true;
		}

		// A mode: line, "/bin/sudo 4755": the path and the permissions (octal, at most 07777).
		bool parseMode(const std::string& value, std::string& path, uint16_t& permissions)
		{
			const size_t space = value.find_last_of(' ');
			if (space == std::string::npos || space == 0 || value[0] != '/')
				return false;
			path = value.substr(0, space);
			while (!path.empty() && path.back() == ' ')
				path.pop_back();
			const std::string digits = value.substr(space + 1);
			if (digits.empty() || digits.size() > 4 || digits.find_first_not_of("01234567") != std::string::npos)
				return false;
			permissions = (uint16_t)std::stoul(digits, nullptr, 8);
			return true;
		}

		// A description's block: the index entry, and for a package its .arc.
		bool pack(const Block& description, const fs::path& base, Block& entry, Bytes& bytes, Strings& notes, std::string& error)
		{
			static const std::set<std::string> known { "package", "version", "kind", "arch", "summary", "depends", "build-depends", "build", "members", "install", "after", "config",
				"source", "linking", "option", "optional", "result", "build-dir", "text", "mode" };
			static const std::set<std::string> repeated { "install", "build", "option", "optional", "result", "text", "mode" };
			auto at = [](const Field& f) { return "line " + std::to_string(f.line) + ": " + f.name + ": "; };
			std::set<std::string> seen;
			for (const auto& f : description.fields)
			{
				if (known.count(f.name) == 0)
					error = at(f) + "unknown field";
				else if (f.value.empty())
					error = at(f) + "is empty";
				else if (repeated.count(f.name) == 0 && !seen.insert(f.name).second)
					error = at(f) + "is written twice";
				if (!error.empty())
					return false;
			}
			const std::string kind = description.find("kind") == nullptr ? "binary" : description.get("kind");
			const bool binary = kind == "binary", group = kind == "group", source = kind == "source";
			entry = {};
			entry.set("package", description.get("package"));
			entry.set("version", description.get("version"));
			entry.set("kind", kind);
			if (binary)
				entry.set("arch", description.find("arch") == nullptr ? Arch : description.get("arch"));
			for (const char* name : { "summary", "members", "depends", "build-depends", "build-dir", "after", "config" })
				entry.set(name, description.get(name));
			// (In order: the builds run so, and the options are shown so.)
			for (const auto& f : description.fields)
			{
				std::string value = f.name == "result" ? expandVersion(description, f.value) : f.value;
				if (f.name == "build" && !expandSources(base, value, error))
				{
					error = at(f) + error;
					return false;
				}
				if (f.name == "option" || f.name == "optional" || f.name == "build" || f.name == "result" || (f.name == "mode" && source))
					entry.fields.push_back({ f.name, value, 0 });
				std::string path;
				uint16_t permissions = 0;
				if (f.name == "mode" && error.empty() && !parseMode(value, path, permissions))
					error = at(f) + "must be as \"/bin/sudo 4755\": a path in DragonOS and its permissions in octal (at most 7777)";
			}
			auto onlyFor = [&](const char* name, bool allowed) {
				if (error.empty() && !allowed && description.find(name) != nullptr)
					error = std::string(name) + ": isn't for a " + kind + (group ? "" : " package");
			};
			onlyFor("members", group);
			onlyFor("version", !group);
			onlyFor("install", !group);
			onlyFor("mode", !group);
			onlyFor("depends", !group);
			onlyFor("arch", binary);
			onlyFor("after", !group);
			onlyFor("config", !group);
			onlyFor("source", binary);
			onlyFor("linking", binary);
			if (error.empty() && description.find("source") != nullptr && description.get("source") != "no")
				error = "source: can only be no (no source package made from it)";
			if (error.empty() && description.find("linking") != nullptr && description.get("linking") != "static")
				error = "linking: can only be static (its programs don't use /lib's .drl: arc and dinit)";
			for (const char* name : { "option", "optional", "result", "build-dir", "text" })
				onlyFor(name, source);
			for (const auto& c : split(description.get("config")))
			{
				if (error.empty() && (c.empty() || c[0] != '/'))
					error = "config: '" + c + "' must be a path in DragonOS, as /boot/drake/config.cfg";
			}
			onlyFor("build", source);
			onlyFor("build-depends", source);
			if (error.empty())
				error = checkFields(entry);
			if (!error.empty())
			{
				error = "line " + std::to_string(description.line) + ": " + error;
				return false;
			}
			if (group)
				return true;

			Archive arc;
			uint64_t total = 0;
			for (const auto& f : description.fields)
			{
				if (f.name == "install" && !addFiles(base, f.value, binary, arc, notes, error))
				{
					error = at(f) + error;
					return false;
				}
				if (f.name == "text" && !addText(description, f.value, arc, error))
				{
					error = at(f) + error;
					return false;
				}
			}
			// mode: the permissions of a file it has (setuid root: sudo's 4755).
			for (const auto& f : description.fields)
			{
				std::string path;
				uint16_t permissions = 0;
				if (f.name != "mode" || source)
					continue;
				parseMode(f.value, path, permissions);
				const auto file = std::find_if(arc.files.begin(), arc.files.end(), [&](const File& o) { return o.path == path; });
				if (file == arc.files.end())
				{
					error = at(f) + "the package has no " + path;
					return false;
				}
				file->permissions = permissions;
			}
			if (source && !addIncludes(base, arc, error))
			{
				error = "line " + std::to_string(description.line) + ": " + error;
				return false;
			}
			for (const auto& f : arc.files)
				total += f.data.size();
			if (arc.files.empty() || total > MaxArchive)
			{
				error = "line " + std::to_string(description.line) + ": " + (arc.files.empty() ? "install: is missing (what the package has in it)" : "the package is larger than 256 MiB");
				return false;
			}
			if (binary)
			{
				std::string abi, provides;
				if (!readAbis(arc.files, abi, provides, error))
					return false;
				entry.set("abi", abi);
				entry.set("provides", provides);
			}
			arc.manifest = entry;
			bytes = arc.write();
			entry.set("file", fileOf(entry));
			entry.set("size", std::to_string(bytes.size()));
			entry.set("sha256", sha256(bytes));
			return true;
		}
	}

	i32 Tools::repo_fail(const String& what)
	{
		out.fg(ConsoleColors::Red).p("Error: ").p(what).p(".").reset().nl();
		return ErrorRepoFailed;
	}

	i32 Tools::tool_repo(int argc, char** argv)
	{
		if (argc < 4)
		{
			print_repo_help();
			return ErrorRepoTooFewArgs;
		}
		const std::string command = argv[2], path = argv[3];
		std::map<std::string, std::string> options;
		Strings args;
		for (i32 i = 4; i < argc; i++)
		{
			const std::string a = argv[i];
			if (a == "--key" || a == "--name" || a == "--from" || a == "--sources")
			{
				if (i + 1 >= argc)
					return repo_fail(a + " needs a value");
				options[a] = argv[++i];
			}
			else if (a == "--source" || a == "--binary" || a == "--delete-files")
				options[a] = "yes";
			else if (a.rfind("--", 0) == 0)
				return repo_fail("unknown option " + a);
			else
				args.push_back(a);
		}
		struct tCommand { size_t count; std::set<std::string> options; };
		static const std::map<std::string, tCommand> commands {
			{ "new", { 0, { "--key", "--name" } } },
			{ "add", { 1, { "--key", "--from", "--sources" } } },
			{ "remove", { 1, { "--key", "--source", "--binary", "--delete-files" } } },
			{ "sign", { 0, { "--key" } } },
			{ "check", { 0, {} } },
			{ "unpack", { 1, { "--from" } } },
			{ "show", { 0, {} } },
			{ "extract", { 1, {} } }
		};
		const auto it = commands.find(command);
		if (it == commands.end())
			return repo_fail("unknown command '" + command + "' (dtools --help lists them)");
		if (args.size() != it->second.count && !((command == "unpack" || command == "add") && args.size() > 1))
			return repo_fail("repo " + command + ": too " + (args.size() < it->second.count ? "few" : "many") + " arguments (dtools --help shows them)");
		for (const auto& o : options)
		{
			if (it->second.options.count(o.first) == 0)
				return repo_fail(o.first + " isn't an option of repo " + command);
		}

		std::string error;
		if (command == "show")
			return repo_show(path);
		if (command == "extract")
			return repo_extract(path, args[0]);
		if (command == "unpack")
			return repo_unpack(path, args, options.count("--from") ? options["--from"] : "");
		Repo repo;
		const std::string key = options.count("--key") ? options["--key"] : "";
		// After a change: signed at once with --key; otherwise the old signature is wrong now.
		auto finish = [&](void) -> i32 {
			std::string print;
			if (key.empty())
			{
				out.fg(ConsoleColors::Yellow).p("Not signed yet: dtools repo sign ").p(path).p(" --key <file>, before you publish it.").reset().nl();
				return ErrorNoError;
			}
			if (!repo.sign(key, print, error))
				return repo_fail(error);
			out.fg(ConsoleColors::Green).p("Signed. The key's fingerprint: ").p(print).reset().nl();
			return ErrorNoError;
		};

		if (command == "new")
		{
			if (key.empty())
				return repo_fail("repo new needs --key <file>: the private key's file, outside the repository (made when it doesn't exist)");
			repo.folder = path;
			std::error_code ec;
			if (fs::exists(repo.indexFile(), ec))
				return repo_fail("'" + path + "' already is a repository");
			if (repo.contains(key))
				return repo_fail("the private key can't be in the repository's folder: it would be published");
			const std::string name = options.count("--name") ? options["--name"] : "";
			std::vector<Block> test;
			if (!parse("name: " + name, test, error))
				return repo_fail("--name: only plain ASCII characters are allowed");
			if (!fs::exists(key, ec))
			{
				if (!createKey(key, error))
					return repo_fail(error);
				out.fg(ConsoleColors::Green).p("New private key: ").p(key).reset().nl();
				out.p("Keep a copy somewhere safe, and never publish it: whoever has it can sign packages as you.").nl();
			}
			repo.index.info.set("name", name);
			if (!repo.save(error))
				return repo_fail(error);
			out.fg(ConsoleColors::Green).p("New repository: ").p(path).reset().nl();
			return finish();
		}
		if (!repo.open(path, error))
			return repo_fail(error);
		if (command == "check")
			return repo_check(path);
		if (command == "sign")
			return key.empty() ? repo_fail("repo sign needs --key <file>") : finish();
		if (!key.empty() && repo.contains(key))
			return repo_fail("the private key is in the repository's folder, where it would be published: move it out");

		if (command == "remove")
		{
			const size_t equals = args[0].find('=');
			const std::string name = args[0].substr(0, equals), version = equals == std::string::npos ? "" : args[0].substr(equals + 1);
			std::vector<Block> kept, gone;
			for (const auto& e : repo.index.entries)
			{
				const bool source = e.get("kind") == "source";
				const bool match = e.get("package") == name && (version.empty() || e.get("version") == version)
					&& (options.count("--source") == 0 || source) && (options.count("--binary") == 0 || !source);
				(match ? gone : kept).push_back(e);
			}
			if (gone.empty())
				return repo_fail("the index has no " + args[0] + (options.count("--source") ? " (source)" : ""));
			repo.index.entries = kept;
			if (!repo.save(error))
				return repo_fail(error);
			for (const auto& e : gone)
			{
				out.p("Removed ").p(label(e)).nl();
				std::error_code ec;
				if (options.count("--delete-files") && e.get("kind") != "group" && checkFields(e).empty())
					fs::remove(repo.folder / fileOf(e), ec);
			}
			if (options.count("--delete-files") == 0)
				out.p("(The .arc files are still there: --delete-files deletes them too.)").nl();
			return finish();
		}

		// add: everything is packed and checked before anything is written. With --sources, each binary
		// package also gets its source package: the one in source.txt next to its description, or one made
		// from it (autoSource).
		struct tDescription { Block block; fs::path base; std::string file; };
		std::vector<tDescription> descriptions;
		const bool withSources = options.count("--sources") > 0;
		const fs::path sources = withSources ? fs::path(options["--sources"]) : fs::path();
		for (const auto& file : args)
		{
			Bytes text;
			std::vector<Block> blocks;
			if (!readFile(file, text))
				return repo_fail("unable to read '" + file + "'");
			if (!parse(std::string(text.begin(), text.end()), blocks, error))
				return repo_fail(file + ": " + error);
			if (blocks.empty())
				return repo_fail(file + " describes nothing");
			const fs::path base = options.count("--from") ? fs::path(options["--from"]) : fs::path(file).parent_path();
			for (const auto& b : blocks)
				descriptions.push_back({ b, base, file });
			if (!withSources)
				continue;
			std::error_code ec;
			const fs::path parent = fs::weakly_canonical(fs::absolute(file).parent_path(), ec);
			const std::string folder = parent.lexically_relative(fs::weakly_canonical(fs::absolute(sources), ec)).generic_string();
			if (folder.empty() || folder.rfind("..", 0) == 0)
				return repo_fail(file + " isn't in --sources " + sources.string());
			std::vector<Block> written;
			const fs::path sourceTxt = parent / "source.txt";
			if (fs::exists(sourceTxt, ec))
			{
				if (!readFile(sourceTxt, text) || !parse(std::string(text.begin(), text.end()), written, error))
					return repo_fail(sourceTxt.string() + ": " + (error.empty() ? "unable to read it" : error));
				for (auto& w : written)
				{
					if (w.find("kind") == nullptr)
						w.set("kind", "source");
					// What it doesn't say is as in the binary package's description: one version to raise.
					for (const auto& binary : blocks)
					{
						if (binary.get("package") != w.get("package"))
							continue;
						for (const char* name : { "version", "summary", "depends", "after", "config" })
						{
							if (w.find(name) == nullptr && !binary.get(name).empty())
								w.fields.push_back({ name, binary.get(name), w.line });
						}
					}
					if (w.get("kind") != "source")
						return repo_fail(sourceTxt.string() + ": line " + std::to_string(w.line) + ": kind: must be source");
					descriptions.push_back({ w, sources, sourceTxt.string() });
				}
			}
			for (const auto& b : blocks)
			{
				const bool binary = b.find("kind") == nullptr || b.get("kind") == "binary";
				const bool written_here = std::any_of(written.begin(), written.end(), [&](const Block& w) { return w.get("package") == b.get("package"); });
				if (!binary || b.get("source") == "no" || written_here)
					continue;
				Block made;
				if (!autoSource(b, sources, folder, made, error))
					return repo_fail(file + ": line " + std::to_string(b.line) + ": " + error);
				descriptions.push_back({ made, sources, file + " (its source package)" });
			}
		}
		struct tPacked { Block entry; Bytes bytes; };
		std::vector<tPacked> packed;
		Strings notes;
		for (const auto& d : descriptions)
		{
			tPacked p;
			if (!pack(d.block, d.base, p.entry, p.bytes, notes, error))
				return repo_fail(d.file + ": " + error);
			const bool group = p.entry.get("kind") == "group";
			auto& entries = repo.index.entries;
			for (const auto& e : entries)
			{
				if (e.get("package") == p.entry.get("package") && (e.get("kind") == "group") != group)
					return repo_fail(p.entry.get("package") + " is already the name of a " + (group ? "package" : "group"));
			}
			const auto same = std::find_if(entries.begin(), entries.end(), [&](const Block& e) { return sameEntry(e, p.entry); });
			// (A published file never changes: caches keep it, and so do the ones who installed it.)
			Bytes old;
			if (!group && ((readFile(repo.folder / fileOf(p.entry), old) && old != p.bytes) || (same != entries.end() && same->get("sha256") != p.entry.get("sha256"))))
				return repo_fail(label(p.entry) + " is already published, and isn't the same: raise its version, or the build number after the '-'");
			if (same != entries.end())
				*same = p.entry;
			else
				entries.push_back(p.entry);
			packed.push_back(std::move(p));
		}
		for (const auto& p : packed)
		{
			if (!p.bytes.empty() && !writeFile(repo.folder / fileOf(p.entry), p.bytes, error))
				return repo_fail(error);
		}
		if (!repo.save(error))
			return repo_fail(error);
		for (const auto& n : notes)
			out.p(n).nl();
		for (const auto& p : packed)
		{
			out.fg(ConsoleColors::Green).p("Added ").p(label(p.entry)).reset();
			if (!p.bytes.empty())
				out.p(": ").p(p.entry.get("file")).p(", ").p(p.entry.get("size")).p(" bytes");
			out.nl();
			for (const auto& m : missing(repo.index, p.entry))
				out.fg(ConsoleColors::Yellow).p("  It needs the ").p(m).p(", which isn't in this repository.").reset().nl();
		}
		return finish();
	}

	// Packages as arc leaves them on a disk, without a repository: their files in folder, and for each one
	// what arc keeps about it, in /arc/installed (the format: installed.ds). For making disk images.
	i32 Tools::repo_unpack(const String& folder, const std::vector<std::string>& descriptions, const std::string& from)
	{
		std::string error;
		Strings notes;
		std::map<std::string, std::string> owners;
		const fs::path root = folder.cpp_str();
		std::vector<std::pair<fs::path, Bytes>> files;
		u32 count = 0;
		for (const auto& name : descriptions)
		{
			Bytes text;
			std::vector<Block> blocks;
			if (!readFile(name, text))
				return repo_fail("unable to read '" + name + "'");
			if (!parse(std::string(text.begin(), text.end()), blocks, error))
				return repo_fail(name + ": " + error);
			for (const auto& d : blocks)
			{
				Block entry;
				Bytes bytes;
				Archive arc;
				if (!pack(d, from.empty() ? fs::path(name).parent_path() : fs::path(from), entry, bytes, notes, error))
					return repo_fail(name + ": " + error);
				if (entry.get("kind") != "binary")
					continue;
				if (!arc.read(bytes, error))
					return repo_fail(name + ": " + error);
				Block record = arc.manifest;
				record.set("reason", "asked");
				for (const auto& f : arc.files)
				{
					const auto owner = owners.insert({ f.path, entry.get("package") });
					if (!owner.second)
						return repo_fail(f.path + " is in " + owner.first->second + " and in " + entry.get("package"));
					record.fields.push_back({ "path", sha256(f.data) + " " + f.path });
					files.push_back({ root / f.path.substr(1), f.data });
				}
				files.push_back({ root / "arc" / "installed" / entry.get("package"), toBytes(write(record)) });
				count++;
			}
		}
		for (const auto& f : files)
		{
			if (!writeFile(f.first, f.second, error))
				return repo_fail(error);
		}
		out.fg(ConsoleColors::Green).p(std::to_string(count)).p(count == 1 ? " package in " : " packages in ").p(folder).reset().nl();
		return ErrorNoError;
	}

	// Everything in the repository against everything else. Problems: what arc would refuse.
	i32 Tools::repo_check(const String& path)
	{
		Repo repo;
		std::string error;
		if (!repo.open(path.cpp_str(), error))
			return repo_fail(error);
		u32 problems = 0, notes = 0;
		auto problem = [&](const std::string& s) { problems++; out.fg(ConsoleColors::Red).p("Problem: ").p(s).reset().nl(); };
		auto note = [&](const std::string& s) { notes++; out.fg(ConsoleColors::Yellow).p("Note: ").p(s).reset().nl(); };

		Bytes index, signature, key;
		readFile(repo.indexFile(), index);
		if (index.size() > MaxIndex)
			problem("arc/index is larger than " + std::to_string(MaxIndex) + " bytes");
		if (repo.index.serial() == 0)
			problem("arc/index: serial: must be a number from 1");
		if (!readFile(repo.keyFile(), key) || key.size() != KeySize)
			problem("arc/key.pub is missing, or isn't a key");
		else if (!readFile(repo.signatureFile(), signature) || signature.size() != SignatureSize)
			problem("arc/index.sig is missing, or isn't a signature: the index isn't signed");
		else if (!verify(key, signature, index))
			problem("arc/index.sig isn't the signature of arc/index: sign it again");

		std::set<std::string> files;
		std::map<std::string, std::string> owners;				// an installed path -> the first package that has it
		for (size_t i = 0; i < repo.index.entries.size(); i++)
		{
			const Block& e = repo.index.entries[i];
			const std::string name = label(e);
			const std::string wrong = checkFields(e);
			if (!wrong.empty())
			{
				problem("arc/index, line " + std::to_string(e.line) + ": " + wrong);
				continue;
			}
			for (size_t j = 0; j < i; j++)
			{
				if (sameEntry(repo.index.entries[j], e))
					problem(name + " is in the index twice");
			}
			for (const auto& m : missing(repo.index, e))
				note(name + " needs the " + m + ", which isn't in this repository");
			if (e.get("kind") == "group")
				continue;

			const std::string file = fileOf(e);
			if (e.get("file") != file)
				problem(name + ": file: must be " + file);
			files.insert(file);
			Bytes bytes;
			if (!readFile(repo.folder / file, bytes))
			{
				problem(name + ": " + file + " is missing");
				continue;
			}
			if (e.get("size") != std::to_string(bytes.size()) || e.get("sha256") != sha256(bytes))
			{
				problem(name + ": " + file + " isn't the file in the index (its size or its SHA-256)");
				continue;
			}
			Archive arc;
			if (!arc.read(bytes, error))
			{
				problem(name + ": " + file + ": " + error);
				error.clear();
				continue;
			}
			Block manifest = e;
			for (const char* field : { "file", "size", "sha256" })
				manifest.set(field, "");
			if (write(manifest) != write(arc.manifest))
				problem(name + ": the index and the manifest in " + file + " don't say the same");
			std::string abi, provides;
			const bool binary = e.get("kind") == "binary";
			if (binary && !readAbis(arc.files, abi, provides, error))
				problem(name + ": " + error);
			else if (binary && (abi != e.get("abi") || provides != e.get("provides")))
				problem(name + ": abi or provides isn't what its programs and libraries say");
			error.clear();
			std::set<std::string> paths;
			for (const auto& f : arc.files)
			{
				const std::string bad = checkPath(f.path, binary);
				if (!bad.empty())
					problem(name + ": '" + f.path + "': " + bad);
				if (!paths.insert(f.path).second)
					problem(name + ": '" + f.path + "' is in it twice");
				if (!binary)
					continue;
				const auto owner = owners.insert({ f.path, e.get("package") });
				if (!owner.second && owner.first->second != e.get("package"))
					note(name + " and " + owner.first->second + " both have " + f.path + ": they can't be installed together");
			}
		}
		// Files nobody points to: harmless, only published for nothing.
		std::error_code ec;
		for (auto it = fs::recursive_directory_iterator(repo.folder / "packages", ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
		{
			const std::string file = it->path().lexically_relative(repo.folder).generic_string();
			if (it->is_regular_file() && files.count(file) == 0)
				note(file + " isn't in the index");
		}
		for (const char* name : { "arc/index.new", "arc/index.sig.new", "arc/key.pub.new" })
		{
			if (fs::exists(repo.folder / name, ec))
				note(std::string(name) + " is left from a write that didn't finish");
		}

		out.p("Serial ").p(std::to_string(repo.index.serial())).p(", ").p(std::to_string(repo.index.entries.size())).p(" entries");
		if (key.size() == KeySize)
			out.p(", key ").p(fingerprint(key));
		out.p(".").nl();
		if (problems > 0)
			return repo_fail(std::to_string(problems) + (problems == 1 ? " problem" : " problems"));
		out.fg(ConsoleColors::Green).p("The repository is good").p(notes > 0 ? ", with the notes above." : ".").reset().nl();
		return ErrorNoError;
	}

	i32 Tools::repo_show(const String& path)
	{
		Bytes bytes;
		Archive arc;
		std::string error;
		if (!readFile(path.cpp_str(), bytes))
			return repo_fail("unable to read '" + path.cpp_str() + "'");
		if (!arc.read(bytes, error))
			return repo_fail(path.cpp_str() + ": " + error);
		out.p(write(arc.manifest)).p("sha256: ").p(sha256(bytes)).nl().nl();
		for (const auto& f : arc.files)
		{
			char line[32];
			std::snprintf(line, sizeof(line), "%04o %9zu  ", (unsigned)f.permissions, f.data.size());
			out.p(line).p(f.path).nl();
		}
		return ErrorNoError;
	}

	// The files of a .arc in folder, as they are in it (a source package's: to look at it, or build it by hand).
	i32 Tools::repo_extract(const String& path, const std::string& folder)
	{
		Bytes bytes;
		Archive arc;
		std::string error;
		if (!readFile(path.cpp_str(), bytes))
			return repo_fail("unable to read '" + path.cpp_str() + "'");
		if (!arc.read(bytes, error))
			return repo_fail(path.cpp_str() + ": " + error);
		for (const auto& f : arc.files)
		{
			const std::string wrong = checkPath(f.path, f.path[0] == '/');
			if (!wrong.empty())
				return repo_fail(f.path + ": " + wrong);
			if (!writeFile(fs::path(folder) / (f.path[0] == '/' ? f.path.substr(1) : f.path), f.data, error))
				return repo_fail(error);
		}
		out.fg(ConsoleColors::Green).p(std::to_string(arc.files.size())).p(" files in ").p(folder).reset().nl();
		return ErrorNoError;
	}

	void Tools::print_repo_help(void)
	{
		out.fg(ConsoleColors::Blue).p("repo <command> <folder> [...]").nl();
		out.fg(ConsoleColors::Green).p("The <repo> tool makes the repositories of Arcane, DragonOS's package manager: folders of static files.").nl();
		out.p("    new <folder> --key <file> [--name TEXT]").nl();
		out.p("                                 A new repository. The private key's file is made when it doesn't").nl();
		out.p("                                 exist; it can't be in <folder>, which is published.").nl();
		out.p("    add <folder> <description>... [--from DIR] [--sources DIR] [--key <file>]").nl();
		out.p("                                 Packs what the description files say (their paths start from --from,").nl();
		out.p("                                 or from where each description is) and adds it to the index. With").nl();
		out.p("                                 --sources (extra/ds): each binary package's source package too, from").nl();
		out.p("                                 the source.txt next to it, or made by itself (unless source: no).").nl();
		out.p("    remove <folder> <name>[=<version>] [--source | --binary] [--delete-files] [--key <file>]").nl();
		out.p("    sign <folder> --key <file>   Signs the index: after the changes, before publishing.").nl();
		out.p("                                 (add and remove do it themselves with --key.)").nl();
		out.p("    check <folder>               Checks everything: the signature, the files, the dependencies.").nl();
		out.p("    unpack <folder> <description>... [--from DIR]").nl();
		out.p("                                 The packages' files in <folder>, as arc would install them, and").nl();
		out.p("                                 /arc/installed, so that arc knows them: for making a disk image.").nl();
		out.p("    show <file.arc>              What is in a package.").nl();
		out.p("    extract <file.arc> <folder>  Its files in <folder>.").nl().nl().reset();
	}
}
