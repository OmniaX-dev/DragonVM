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
			const size_t arrow = line.find("->");
			std::string from = line.substr(0, arrow), to = arrow == std::string::npos ? "" : line.substr(arrow + 2);
			from.erase(from.find_last_not_of(' ') + 1);
			to.erase(0, to.find_first_not_of(' ') == std::string::npos ? to.size() : to.find_first_not_of(' '));
			if (from.empty() || to.empty())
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

		// A description's block: the index entry, and for a package its .arc.
		bool pack(const Block& description, const fs::path& base, Block& entry, Bytes& bytes, Strings& notes, std::string& error)
		{
			static const std::set<std::string> known { "package", "version", "kind", "arch", "summary", "depends", "build-depends", "build", "members", "install", "after", "config" };
			auto at = [](const Field& f) { return "line " + std::to_string(f.line) + ": " + f.name + ": "; };
			std::set<std::string> seen;
			for (const auto& f : description.fields)
			{
				if (known.count(f.name) == 0)
					error = at(f) + "unknown field";
				else if (f.value.empty())
					error = at(f) + "is empty";
				else if (f.name != "install" && !seen.insert(f.name).second)
					error = at(f) + "is written twice";
				if (!error.empty())
					return false;
			}
			const std::string kind = description.find("kind") == nullptr ? "binary" : description.get("kind");
			const bool binary = kind == "binary", group = kind == "group";
			entry = {};
			entry.set("package", description.get("package"));
			entry.set("version", description.get("version"));
			entry.set("kind", kind);
			if (binary)
				entry.set("arch", description.find("arch") == nullptr ? Arch : description.get("arch"));
			for (const char* name : { "summary", "members", "depends", "build-depends", "build", "after", "config" })
				entry.set(name, description.get(name));
			auto onlyFor = [&](const char* name, bool allowed) {
				if (error.empty() && !allowed && description.find(name) != nullptr)
					error = std::string(name) + ": isn't for a " + kind + (group ? "" : " package");
			};
			onlyFor("members", group);
			onlyFor("version", !group);
			onlyFor("install", !group);
			onlyFor("depends", !group);
			onlyFor("arch", binary);
			onlyFor("after", binary);
			onlyFor("config", binary);
			for (const auto& c : split(description.get("config")))
			{
				if (error.empty() && (c.empty() || c[0] != '/'))
					error = "config: '" + c + "' must be a path in DragonOS, as /boot/drake/config.cfg";
			}
			onlyFor("build", kind == "source");
			onlyFor("build-depends", kind == "source");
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
			if (a == "--key" || a == "--name" || a == "--from")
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
			{ "add", { 1, { "--key", "--from" } } },
			{ "remove", { 1, { "--key", "--source", "--binary", "--delete-files" } } },
			{ "sign", { 0, { "--key" } } },
			{ "check", { 0, {} } },
			{ "unpack", { 1, { "--from" } } },
			{ "show", { 0, {} } }
		};
		const auto it = commands.find(command);
		if (it == commands.end())
			return repo_fail("unknown command '" + command + "' (dtools --help lists them)");
		if (args.size() != it->second.count && !(command == "unpack" && args.size() > 1))
			return repo_fail("repo " + command + ": too " + (args.size() < it->second.count ? "few" : "many") + " arguments (dtools --help shows them)");
		for (const auto& o : options)
		{
			if (it->second.options.count(o.first) == 0)
				return repo_fail(o.first + " isn't an option of repo " + command);
		}

		std::string error;
		if (command == "show")
			return repo_show(path);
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

		// add: everything is packed and checked before anything is written.
		Bytes text;
		std::vector<Block> descriptions;
		if (!readFile(args[0], text))
			return repo_fail("unable to read '" + args[0] + "'");
		if (!parse(std::string(text.begin(), text.end()), descriptions, error))
			return repo_fail(args[0] + ": " + error);
		if (descriptions.empty())
			return repo_fail(args[0] + " describes nothing");
		const fs::path base = options.count("--from") ? fs::path(options["--from"]) : fs::path(args[0]).parent_path();
		struct tPacked { Block entry; Bytes bytes; };
		std::vector<tPacked> packed;
		Strings notes;
		for (const auto& d : descriptions)
		{
			tPacked p;
			if (!pack(d, base, p.entry, p.bytes, notes, error))
				return repo_fail(args[0] + ": " + error);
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

	void Tools::print_repo_help(void)
	{
		out.fg(ConsoleColors::Blue).p("repo <command> <folder> [...]").nl();
		out.fg(ConsoleColors::Green).p("The <repo> tool makes the repositories of Arcane, DragonOS's package manager: folders of static files.").nl();
		out.p("    new <folder> --key <file> [--name TEXT]").nl();
		out.p("                                 A new repository. The private key's file is made when it doesn't").nl();
		out.p("                                 exist; it can't be in <folder>, which is published.").nl();
		out.p("    add <folder> <description> [--from DIR] [--key <file>]").nl();
		out.p("                                 Packs what the description file says (its paths start from --from,").nl();
		out.p("                                 or from where the description is) and adds it to the index.").nl();
		out.p("    remove <folder> <name>[=<version>] [--source | --binary] [--delete-files] [--key <file>]").nl();
		out.p("    sign <folder> --key <file>   Signs the index: after the changes, before publishing.").nl();
		out.p("                                 (add and remove do it themselves with --key.)").nl();
		out.p("    check <folder>               Checks everything: the signature, the files, the dependencies.").nl();
		out.p("    unpack <folder> <description>... [--from DIR]").nl();
		out.p("                                 The packages' files in <folder>, as arc would install them, and").nl();
		out.p("                                 /arc/installed, so that arc knows them: for making a disk image.").nl();
		out.p("    show <file.arc>              What is in a package.").nl().nl().reset();
	}
}
