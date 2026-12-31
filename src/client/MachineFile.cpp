#include "MachineFile.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <ostd/vendor/nlohmann/json.hpp>

namespace dragon
{
	namespace
	{
		using json = nlohmann::ordered_json;
		namespace fs = std::filesystem;

		// The value at "cpu.clock.rate", or nullptr.
		const json* find(const json& document, const std::string& path)
		{
			const json* at = &document;
			std::istringstream names(path);
			for (std::string name; std::getline(names, name, '.');)
			{
				if (!at->is_object() || !at->contains(name))
					return nullptr;
				at = &(*at)[name];
			}
			return at;
		}

		void get(const json& document, const std::string& path, i64& out)
		{
			if (const json* value = find(document, path); value != nullptr && value->is_number_integer())
				out = value->get<i64>();
		}

		void get(const json& document, const std::string& path, bool& out)
		{
			if (const json* value = find(document, path); value != nullptr && value->is_boolean())
				out = value->get<bool>();
		}

		void get(const json& document, const std::string& path, String& out)
		{
			if (const json* value = find(document, path); value != nullptr && value->is_string())
				out = value->get<std::string>();
		}

		void get(const json& document, const std::string& path, ostd::Color& out)
		{
			String text = "";
			get(document, path, text);
			const std::string& value = text.cpp_str();
			if ((value.size() == 7 || value.size() == 9) && value[0] == '#' && value.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string::npos)
				out.set(text);
		}

		std::string text(const ostd::Color& color)
		{
			char value[10];
			std::snprintf(value, sizeof(value), "#%02X%02X%02X%02X", cast<u32>(cast<u8>(color.r)), cast<u32>(cast<u8>(color.g)), cast<u32>(cast<u8>(color.b)), cast<u32>(cast<u8>(color.a)));
			return value;
		}

		void erase(json& document, const std::string& path)
		{
			json* at = &document;
			std::istringstream names(path);
			std::string name, next;
			std::getline(names, name, '.');
			while (std::getline(names, next, '.'))
			{
				if (!at->is_object() || !at->contains(name))
					return;
				at = &(*at)[name];
				name = next;
			}
			if (at->is_object())
				at->erase(name);
		}

		// A value that is the default isn't written, unless the setting is in the file already.
		void put(json& document, const std::string& path, const json& value, const json& standard)
		{
			if (value == standard && find(document, path) == nullptr)
				return;
			json* at = &document;
			std::istringstream names(path);
			for (std::string name; std::getline(names, name, '.');)
			{
				if (!at->is_object())
					*at = json::object();
				at = &(*at)[name];
			}
			*at = value;
		}

		bool inside(const fs::path& relative)
		{
			return !relative.empty() && relative.is_relative() && *relative.begin() != "..";
		}
	}

	MachineFile MachineFile::create(const String& path)
	{
		MachineFile file;
		file.m_path = path;
		return file;
	}

	bool MachineFile::load(const String& path, String& outError)
	{
		std::ifstream file(path.cpp_str(), std::ios::binary);
		std::ostringstream content;
		content << file.rdbuf();
		if (!file)
		{
			outError = String("Unable to read ").add(path);
			return false;
		}
		json document = json::parse(content.str(), nullptr, false, true);
		if (!document.is_object())
		{
			outError = String(path).add(" isn't a machine file (it isn't valid JSON).");
			return false;
		}
		m_path = path;
		m_text = content.str();
		tMachineSettings s;
		get(document, "name", s.name);
		get(document, "bios", s.bios);
		get(document, "cmos", s.cmos);
		if (const json* extensions = find(document, "cpu.extensions"); extensions != nullptr && extensions->is_array())
		{
			for (const auto& extension : *extensions)
			{
				s.extmov = s.extmov || extension == "extmov";
				s.extalu = s.extalu || extension == "extalu";
				s.extfpu = s.extfpu || extension == "extfpu";
			}
		}
		get(document, "cpu.model", s.cpuModel);
		get(document, "cpu.cores", s.cores);
		get(document, "cpu.parallel", s.parallel);
		get(document, "cpu.clock.rate", s.clockRate);
		get(document, "cpu.clock.debug_rate", s.debugClockRate);
		get(document, "cpu.clock.fixed", s.fixedClock);
		get(document, "memory.size_kb", s.memoryKB);
		if (const json* disks = find(document, "disks"); disks != nullptr && disks->is_array())
		{
			for (const auto& disk : *disks)
			{
				tMachineSettings::tDisk entry;
				get(disk, "file", entry.file);
				get(disk, "read_only", entry.readOnly);
				s.disks.push_back(entry);
			}
		}
		get(document, "disk_interface.block_size", s.diskBlockSize);
		get(document, "display.columns", s.columns);
		get(document, "display.rows", s.rows);
		get(document, "display.redraw_rate", s.redrawRate);
		get(document, "display.palette", s.palette);
		get(document, "display.single_color.foreground", s.foreground);
		get(document, "display.single_color.background", s.background);
		get(document, "display.effects.crt", s.crt);
		get(document, "display.effects.bloom", s.bloom);
		get(document, "display.gpu.enabled", s.gpuEnabled);
		get(document, "display.gpu.width", s.gpuWidth);
		get(document, "display.gpu.height", s.gpuHeight);
		get(document, "display.gpu.thread", s.gpuThread);
		get(document, "display.gpu.shader_threads", s.gpuShaderThreads);
		get(document, "display.cursor", s.cursor);
		get(document, "serial.backend", s.serial);
		get(document, "serial.device", s.serialDevice);
		get(document, "network.mode", s.network);
		get(document, "network.folder", s.networkFolder);
		if (const json* allow = find(document, "network.allow"); allow != nullptr && allow->is_array())
		{
			for (const auto& host : *allow)
			{
				if (host.is_string())
					s.networkAllow.push_back(host.get<std::string>());
			}
		}
		get(document, "keyboard.mode", s.keyboard);
		get(document, "clipboard.shared", s.clipboardShared);
		get(document, "shared_folder.path", s.sharedFolder);
		get(document, "shared_folder.writable", s.sharedFolderWritable);
		get(document, "host_call.flash_bios", s.hostFlashBios);
		if (const json* services = find(document, "host_call.services"); services != nullptr && services->is_array())
		{
			for (const auto& service : *services)
			{
				if (service.is_string())
					s.hostServices.push_back(service.get<std::string>());
			}
		}
		settings = s;
		return true;
	}

	std::string MachineFile::build(void) const
	{
		json document = json::parse(m_text, nullptr, false, true);
		if (!document.is_object())
			document = json::object();
		const tMachineSettings& s = settings;
		const tMachineSettings standard;
		put(document, "name", s.name.cpp_str(), "");
		if (s.name == "")
			erase(document, "name");
		if (s.bios == "")
			erase(document, "bios");
		else
			put(document, "bios", s.bios.cpp_str(), "");
		put(document, "cmos", s.cmos.cpp_str(), nullptr);
		json extensions = json::array();
		if (s.extmov) extensions.push_back("extmov");
		if (s.extalu) extensions.push_back("extalu");
		if (s.extfpu) extensions.push_back("extfpu");
		put(document, "cpu.model", s.cpuModel.cpp_str(), standard.cpuModel.cpp_str());
		put(document, "cpu.cores", s.cores, standard.cores);
		put(document, "cpu.parallel", s.parallel, standard.parallel);
		put(document, "cpu.extensions", extensions, json::array());
		put(document, "cpu.clock.rate", s.clockRate, standard.clockRate);
		put(document, "cpu.clock.debug_rate", s.debugClockRate, standard.debugClockRate);
		put(document, "cpu.clock.fixed", s.fixedClock, standard.fixedClock);
		put(document, "memory.size_kb", s.memoryKB, standard.memoryKB);
		json disks = json::array();
		for (const auto& disk : s.disks)
		{
			json entry = { { "file", disk.file.cpp_str() } };
			if (disk.readOnly)
				entry["read_only"] = true;
			disks.push_back(entry);
		}
		put(document, "disks", disks, nullptr);
		put(document, "disk_interface.block_size", s.diskBlockSize, standard.diskBlockSize);
		put(document, "display.columns", s.columns, standard.columns);
		put(document, "display.rows", s.rows, standard.rows);
		put(document, "display.redraw_rate", s.redrawRate, standard.redrawRate);
		put(document, "display.palette", s.palette, standard.palette);
		put(document, "display.single_color.foreground", text(s.foreground), text(standard.foreground));
		put(document, "display.single_color.background", text(s.background), text(standard.background));
		put(document, "display.effects.crt", s.crt, false);
		put(document, "display.effects.bloom", s.bloom, false);
		put(document, "display.gpu.enabled", s.gpuEnabled, standard.gpuEnabled);
		put(document, "display.gpu.width", s.gpuWidth, standard.gpuWidth);
		put(document, "display.cursor", s.cursor.cpp_str(), standard.cursor.cpp_str());
		put(document, "display.gpu.height", s.gpuHeight, standard.gpuHeight);
		put(document, "display.gpu.thread", s.gpuThread, standard.gpuThread);
		put(document, "display.gpu.shader_threads", s.gpuShaderThreads, standard.gpuShaderThreads);
		put(document, "serial.backend", s.serial.cpp_str(), standard.serial.cpp_str());
		if (s.serialDevice == "")
			erase(document, "serial.device");
		else
			put(document, "serial.device", s.serialDevice.cpp_str(), "");
		put(document, "network.mode", s.network.cpp_str(), standard.network.cpp_str());
		if (s.networkFolder == "")
			erase(document, "network.folder");
		else
			put(document, "network.folder", s.networkFolder.cpp_str(), "");
		if (s.networkAllow.empty())
			erase(document, "network.allow");
		else
		{
			json allow = json::array();
			for (const auto& host : s.networkAllow)
				allow.push_back(host.cpp_str());
			put(document, "network.allow", allow, json::array());
		}
		put(document, "keyboard.mode", s.keyboard.cpp_str(), standard.keyboard.cpp_str());
		put(document, "clipboard.shared", s.clipboardShared, false);
		if (s.sharedFolder == "")
			erase(document, "shared_folder");
		else
		{
			put(document, "shared_folder.path", s.sharedFolder.cpp_str(), "");
			put(document, "shared_folder.writable", s.sharedFolderWritable, false);
		}
		if (s.hostServices.empty() && !s.hostFlashBios)
			erase(document, "host_call");
		else
		{
			json services = json::array();
			for (const auto& service : s.hostServices)
				services.push_back(service.cpp_str());
			put(document, "host_call.services", services, json::array());
			put(document, "host_call.flash_bios", s.hostFlashBios, false);
		}
		return document.dump(1, '\t') + "\n";
	}

	stdvec<tConfigProblem> MachineFile::check(void) const
	{
		return MachineConfigLoader::loadText(build(), getFolder().cpp_str()).problems;
	}

	bool MachineFile::save(String& outError)
	{
		std::string content;
		try { content = build(); }
		catch (const std::exception&)	// (text that isn't UTF-8)
		{
			outError = "A name or a path has characters that can't be written.";
			return false;
		}
		for (const auto& problem : MachineConfigLoader::loadText(content, getFolder().cpp_str()).problems)
		{
			if (problem.error)
			{
				outError = problem.message;
				return false;
			}
		}
		// A link: the file it points to. Written next to it, then moved over it: never a half written one.
		std::error_code ec;
		fs::path target(m_path.cpp_str());
		if (fs::is_symlink(target, ec))
			target = fs::canonical(target, ec);
		fs::path backup = target, temporary = target;
		backup += ".bak";
		temporary += ".new";
		if (hasComments() && !fs::exists(backup, ec))
			fs::copy_file(target, backup, ec);
		std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
		file << content;
		file.close();
		if (file)
			fs::rename(temporary, target, ec);
		if (!file || ec)
		{
			outError = String("Unable to write ").add(m_path);
			fs::remove(temporary, ec);
			return false;
		}
		m_text = content;
		return true;
	}

	bool MachineFile::hasComments(void) const
	{
		return json::parse(m_text, nullptr, false, true).is_object() && !json::parse(m_text, nullptr, false, false).is_object();
	}

	String MachineFile::getFolder(void) const
	{
		return fs::path(m_path.cpp_str()).parent_path().generic_string();
	}

	String MachineFile::resolve(const String& path) const
	{
		if (path == "")
			return "";
		const fs::path given(path.cpp_str());
		return (given.is_absolute() ? given : fs::path(getFolder().cpp_str()) / given).lexically_normal().generic_string();
	}

	String MachineFile::toStored(const String& path) const
	{
		const fs::path given(path.cpp_str());
		if (given.is_relative())
			return path;
		std::error_code ec;
		const fs::path relative = fs::weakly_canonical(given, ec).lexically_relative(fs::weakly_canonical(getFolder().cpp_str(), ec));
		return inside(relative) ? relative.generic_string() : given.generic_string();
	}
}
