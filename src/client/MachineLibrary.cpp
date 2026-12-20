#include "MachineLibrary.hpp"
#include "../runtime/AppPaths.hpp"
#include "../runtime/MachineLock.hpp"
#include "../storage/Disk.hpp"
#include "../tools/SDLInclude.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <ostd/vendor/nlohmann/json.hpp>

namespace dragon
{
	namespace fs = std::filesystem;
	using json = nlohmann::json;

	static i64 file_time(const String& path)
	{
		std::error_code ec;
		const auto time = fs::last_write_time(path.cpp_str(), ec);
		return ec ? 0 : cast<i64>(time.time_since_epoch().count());
	}

	static bool same_file(const String& a, const String& b)
	{
		std::error_code ec;
		return a == b || fs::equivalent(a.cpp_str(), b.cpp_str(), ec);
	}




	//tMachine
	String tMachine::getName(void) const
	{
		return file.settings.name != "" ? file.settings.name : String(fs::path(path.cpp_str()).stem().string());
	}

	bool tMachine::canStart(void) const
	{
		return error == "" && !running && std::none_of(problems.begin(), problems.end(), [](const tConfigProblem& p) { return p.error; });
	}




	//MachineLibrary
	void MachineLibrary::load(void)
	{
		if (char* folder = SDL_GetPrefPath(nullptr, "DragonVM"); folder != nullptr)
		{
			m_preferences = String(folder).add("client.json");
			SDL_free(folder);
		}
		const char* home = SDL_GetUserFolder(SDL_FOLDER_HOME);
		m_folder = (fs::path(home == nullptr ? "." : home) / "DragonVM").generic_string();
		std::ifstream file(m_preferences.cpp_str());
		const json document = json::parse(file, nullptr, false);
		if (document.is_object())
		{
			if (document.contains("machines_folder") && document["machines_folder"].is_string())
				m_folder = document["machines_folder"].get<std::string>();
			if (document.contains("machines") && document["machines"].is_array())
			{
				for (const auto& path : document["machines"])
				{
					if (path.is_string())
						m_added.push_back(path.get<std::string>());
				}
			}
		}
		refresh();
	}

	bool MachineLibrary::save(String& outError) const
	{
		json document = { { "machines_folder", m_folder.cpp_str() }, { "machines", json::array() } };
		for (const auto& path : m_added)
			document["machines"].push_back(path.cpp_str());
		std::ofstream file(m_preferences.cpp_str(), std::ios::trunc);
		file << document.dump(1, '\t') << "\n";
		file.close();
		if (!file)
			outError = String("Unable to write ").add(m_preferences);
		return !!file;
	}

	bool MachineLibrary::refresh(void)
	{
		// The .dvm files of each folder in the machines' folder.
		stdvec<std::pair<String, bool>> paths;
		std::error_code ec;
		for (auto folder = fs::directory_iterator(m_folder.cpp_str(), ec); !ec && folder != fs::directory_iterator(); folder.increment(ec))
		{
			std::error_code ec2;
			if (!folder->is_directory(ec2))
				continue;
			for (auto file = fs::directory_iterator(folder->path(), ec2); !ec2 && file != fs::directory_iterator(); file.increment(ec2))
			{
				if (file->path().extension() == ".dvm")
					paths.push_back({ file->path().generic_string(), true });
			}
		}
		for (const auto& path : m_added)
		{
			if (std::none_of(paths.begin(), paths.end(), [&](const auto& other) { return same_file(other.first, path); }))
				paths.push_back({ path, false });
		}

		bool changed = paths.size() != m_machines.size();
		stdvec<std::shared_ptr<tMachine>> machines;
		for (const auto& [path, own] : paths)
		{
			std::shared_ptr<tMachine> machine = find(path);
			const bool isNew = (machine == nullptr);
			if (isNew)
				machine = std::make_shared<tMachine>();
			machine->path = path;
			machine->own = own;
			const bool running = MachineLock::isHeld(path);
			const i64 time = file_time(path);
			changed = changed || isNew || running != machine->running;
			if (isNew || time != machine->fileTime)
			{
				machine->fileTime = time;
				machine->error = "";
				machine->file.load(path, machine->error);
				changed = true;
			}
			machine->running = running;
			// (Always: the files it names come and go.)
			stdvec<tConfigProblem> problems;
			if (machine->error == "")
				problems = MachineConfigLoader::loadConfig(path).problems;
			changed = changed || problems.size() != machine->problems.size();
			machine->problems = problems;
			machines.push_back(machine);
		}
		std::sort(machines.begin(), machines.end(), [](const auto& a, const auto& b) {
			const String nameA = a->getName().new_toLower(), nameB = b->getName().new_toLower();
			return nameA == nameB ? a->path.cpp_str() < b->path.cpp_str() : nameA.cpp_str() < nameB.cpp_str();
		});
		m_machines = std::move(machines);
		return changed;
	}

	std::shared_ptr<tMachine> MachineLibrary::find(const String& path) const
	{
		for (const auto& machine : m_machines)
		{
			if (machine->path == path)
				return machine;
		}
		return nullptr;
	}

	bool MachineLibrary::setFolder(const String& folder, String& outError)
	{
		// (The machines stay where they are: the ones of the old folder are still in it.)
		m_folder = fs::path(folder.cpp_str()).generic_string();
		const bool ok = save(outError);
		refresh();
		return ok;
	}

	bool MachineLibrary::add(const String& path, String& outError)
	{
		MachineFile file;
		if (!file.load(path, outError))
			return false;
		std::error_code ec;
		const String full = fs::absolute(path.cpp_str(), ec).lexically_normal().generic_string();
		for (const auto& machine : m_machines)
		{
			if (same_file(machine->path, full))
				return true;
		}
		m_added.push_back(full);
		const bool ok = save(outError);
		refresh();
		return ok;
	}

	void MachineLibrary::forget(const String& path)
	{
		std::erase_if(m_added, [&](const String& other) { return same_file(other, path); });
		String error = "";
		save(error);
		refresh();
	}

	String MachineLibrary::checkName(const String& name) const
	{
		const std::string& text = name.cpp_str();
		if (text.empty() || text.size() > 64)
			return "The name must have 1 to 64 characters.";
		// (What Windows doesn't allow either: a machine can be copied there.)
		if (text.find_first_of("/\\:*?\"<>|") != std::string::npos || std::any_of(text.begin(), text.end(), [](char c) { return cast<u8>(c) < 32; }))
			return "The name can't have any of / \\ : * ? \" < > |";
		if (text.front() == '.' || text.front() == ' ' || text.back() == '.' || text.back() == ' ')
			return "The name can't start or end with a dot or a space.";
		std::error_code ec;
		if (fs::exists(fs::path(m_folder.cpp_str()) / text, ec))
			return String("There is already a machine called ").add(name).add(".");
		return "";
	}

	String MachineLibrary::create(const tNewMachine& info, String& outError)
	{
		outError = checkName(info.name);
		if (outError != "")
			return "";
		const fs::path folder = fs::path(m_folder.cpp_str()) / info.name.cpp_str();
		std::error_code ec;
		if (!fs::create_directories(folder, ec) || ec)
		{
			outError = String("Unable to make the folder ").add(folder.generic_string());
			return "";
		}
		MachineFile machine = MachineFile::create((folder / (info.name.cpp_str() + ".dvm")).generic_string());
		auto& s = machine.settings;
		s.name = info.name;
		s.cmos = "cmos.dr";
		s.extmov = s.extalu = s.extfpu = true;
		s.clockRate = info.clockRate;
		s.memoryKB = info.memoryKB;
		s.redrawRate = 30;
		s.palette = 1;
		s.disks.push_back({ info.disk == tNewMachine::eDisk::Existing ? machine.toStored(info.diskFile) : String("disk.drd"), false });

		fs::copy_file(AppPaths::resource("dragon/default_cmos.dr").cpp_str(), folder / "cmos.dr", ec);
		if (ec)
			outError = "Unable to copy the default CMOS.";
		else if (info.disk == tNewMachine::eDisk::New)
			storage::createDiskFile((folder / "disk.drd").generic_string(), info.diskSize, outError);
		else if (info.disk == tNewMachine::eDisk::Copy && (!fs::copy_file(info.diskFile.cpp_str(), folder / "disk.drd", ec) || ec))
			outError = String("Unable to copy ").add(info.diskFile);
		else if (info.disk == tNewMachine::eDisk::Copy)	// (a copy of a write protected image)
			fs::permissions(folder / "disk.drd", fs::perms::owner_write, fs::perm_options::add, ec);
		if (outError == "" && machine.save(outError))
		{
			refresh();
			return machine.getPath();
		}
		fs::remove_all(folder, ec);		// (made above: there's only what was put in it here)
		return "";
	}

	String MachineLibrary::clone(const tMachine& machine, const String& name, String& outError)
	{
		outError = checkName(name);
		if (outError == "" && MachineLock::isHeld(machine.path))
			outError = "The machine is running.";
		MachineFile source;
		if (outError != "" || !source.load(machine.path, outError))
			return "";
		const fs::path folder = fs::path(m_folder.cpp_str()) / name.cpp_str();
		std::error_code ec;
		if (!fs::create_directories(folder, ec) || ec)
		{
			outError = String("Unable to make the folder ").add(folder.generic_string());
			return "";
		}
		MachineFile copy = MachineFile::create((folder / (name.cpp_str() + ".dvm")).generic_string());
		copy.settings = source.settings;
		copy.settings.name = name;
		// What it writes to is copied, whatever its name is there; the rest is used where it is.
		auto l_copy = [&](String& stored, const std::string& base) {
			if (outError != "")
				return;
			const fs::path from(source.resolve(stored).cpp_str());
			fs::path target = folder / from.filename();
			for (i32 i = 2; fs::exists(target, ec); i++)
				target = folder / (base + std::to_string(i) + from.extension().string());
			if (!fs::copy_file(from, target, ec) || ec)
				outError = String("Unable to copy ").add(from.generic_string());
			stored = target.filename().generic_string();
		};
		auto l_absolute = [&](String& stored) { stored = source.resolve(stored); };
		l_copy(copy.settings.cmos, "cmos");
		for (auto& disk : copy.settings.disks)
		{
			if (disk.readOnly)
				l_absolute(disk.file);
			else
				l_copy(disk.file, "disk");
		}
		l_absolute(copy.settings.bios);
		l_absolute(copy.settings.networkFolder);
		l_absolute(copy.settings.sharedFolder);
		if (outError == "" && copy.save(outError))
		{
			refresh();
			return copy.getPath();
		}
		fs::remove_all(folder, ec);
		return "";
	}

	stdvec<String> MachineLibrary::getOwnFiles(const tMachine& machine)
	{
		const fs::path folder(machine.file.getFolder().cpp_str());
		stdvec<String> candidates { machine.path, String(machine.path).add(".bak"), String(machine.path).add(".log") };
		candidates.push_back(machine.file.resolve(machine.file.settings.cmos));
		candidates.push_back(machine.file.resolve(machine.file.settings.bios));
		for (const auto& disk : machine.file.settings.disks)
			candidates.push_back(machine.file.resolve(disk.file));
		stdvec<String> files;
		for (const auto& path : candidates)
		{
			std::error_code ec;
			if (path != "" && fs::path(path.cpp_str()).parent_path() == folder && fs::is_regular_file(path.cpp_str(), ec) && std::find(files.begin(), files.end(), path) == files.end())
				files.push_back(path);
		}
		return files;
	}

	bool MachineLibrary::erase(const tMachine& machine, String& outError)
	{
		if (!machine.own || MachineLock::isHeld(machine.path))
		{
			outError = machine.own ? "The machine is running." : "The machine isn't in the machines' folder.";
			return false;
		}
		const fs::path folder(machine.file.getFolder().cpp_str());
		std::error_code ec;
		for (const auto& file : getOwnFiles(machine))
		{
			if (!fs::remove(file.cpp_str(), ec) || ec)
				outError = String("Unable to delete ").add(file);
		}
		// Only when it's empty: what the user put in it stays.
		fs::remove(folder, ec);
		refresh();
		return outError == "";
	}
}
