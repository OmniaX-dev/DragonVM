#include <algorithm>
#include <fstream>
#include <initializer_list>
#include <set>
#include <sstream>
#include <stdexcept>
#include "ConfigLoader.hpp"
#include "AppPaths.hpp"
#include "../tools/HostCall.hpp"
#include "../hardware/gpu/GPU.hpp"
#include <ostd/vendor/nlohmann/json.hpp>

// The machine file: JSON (with // and /* */ comments), described in other/info/dragon.html#vm-config.
// Every problem is collected (tMachineConfig::problems), so that one run shows all of them. A name
// that isn't known is a warning, a value that can't be used is an error: the machine doesn't start.

namespace dragon
{
	namespace
	{
		using json = nlohmann::json;

		// One object of the file: it knows its path ("cpu.clock") for the messages.
		class Section
		{
			public:
				Section(const json& object, const std::string& path, std::vector<tConfigProblem>& problems, std::initializer_list<const char*> names) : m_object(&object), m_path(path), m_problems(&problems)
				{
					if (!object.is_object())
					{
						error("", "must be an object: { ... }");
						m_object = nullptr;
						return;
					}
					std::string known;
					for (const char* name : names)
						known += (known.empty() ? "" : ", ") + std::string(name);
					for (const auto& [name, value] : object.items())
					{
						if (std::find(names.begin(), names.end(), name) == names.end())
							m_problems->push_back({ false, String(pathOf(name) + ": unknown name, ignored (known here: " + known + ")") });
					}
				}

				void error(const std::string& name, const std::string& message) const { m_problems->push_back({ true, String(pathOf(name) + ": " + message) }); }

				const json* find(const std::string& name) const
				{
					if (m_object == nullptr)
						return nullptr;
					const auto it = m_object->find(name);
					return it == m_object->end() ? nullptr : &*it;
				}

				// The object called name; nothing in it when it's missing.
				Section section(const std::string& name, std::initializer_list<const char*> names) const
				{
					static const json empty = json::object();
					const json* value = find(name);
					return Section(value == nullptr ? empty : *value, pathOf(name), *m_problems, names);
				}

				template<typename T> void integer(const std::string& name, i64 min, i64 max, T& out) const
				{
					const json* value = find(name);
					if (value == nullptr)
						return;
					const std::string range = "from " + std::to_string(min) + " to " + std::to_string(max);
					if (!value->is_number_integer())
						return error(name, "must be a whole number, " + range);
					// (a number over 63 bits is unsigned: never a valid one here)
					const bool huge = value->is_number_unsigned() && value->get<u64>() > cast<u64>(max);
					if (huge || value->get<i64>() < min || value->get<i64>() > max)
						return error(name, "is " + value->dump() + ", must be " + range);
					out = cast<T>(value->get<i64>());
				}

				void boolean(const std::string& name, bool& out) const
				{
					const json* value = find(name);
					if (value == nullptr)
						return;
					if (!value->is_boolean())
						return error(name, "must be true or false");
					out = value->get<bool>();
				}

				bool text(const std::string& name, String& out, bool required = false) const
				{
					const json* value = find(name);
					if (value == nullptr)
					{
						if (required && m_object != nullptr)
							error(name, "is missing");
						return false;
					}
					if (!value->is_string() || value->get<std::string>().empty())
					{
						error(name, "must be a text");
						return false;
					}
					out = value->get<std::string>();
					return true;
				}

				// A path; a relative one starts from folder. must_exist: it's the path of a file that is there.
				bool path(const std::string& name, const std::filesystem::path& folder, String& out, bool must_exist) const
				{
					if (!text(name, out, true))
						return false;
					const std::filesystem::path given(out.cpp_str());
					const std::filesystem::path full = (given.is_absolute() ? given : folder / given).lexically_normal();
					out = full.generic_string();
					std::error_code ignored;
					if (!must_exist || std::filesystem::is_regular_file(full, ignored))
						return true;
					error(name, "there is no such file: " + full.generic_string() + (given.is_absolute() ? "" : " (paths start from the machine file's folder)"));
					return false;
				}

				void color(const std::string& name, ostd::Color& out) const
				{
					String value;
					if (!text(name, value))
						return;
					const std::string digits = value.cpp_str().substr(1);
					if (value.cpp_str()[0] != '#' || (digits.size() != 6 && digits.size() != 8) || digits.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
						return error(name, "must be a color: \"#RRGGBB\" or \"#RRGGBBAA\"");
					out.set(value);
				}

				// The array called name: use(element, "name[i]") for each.
				template<typename F> void array(const std::string& name, F use) const
				{
					const json* value = find(name);
					if (value == nullptr)
						return;
					if (!value->is_array())
						return error(name, "must be an array: [ ... ]");
					for (size_t i = 0; i < value->size(); i++)
						use((*value)[i], name + "[" + std::to_string(i) + "]");
				}

				std::string pathOf(const std::string& name) const
				{
					if (m_path.empty() || name.empty())
						return m_path.empty() && name.empty() ? std::string("the machine file") : m_path + name;
					return m_path + "." + name;
				}

			private:
				const json* m_object;
				std::string m_path;
				std::vector<tConfigProblem>* m_problems;
		};

		// Parses text; a name written twice in the same object is an error (JSON would silently
		// keep the last one). Throws std::exception with the place of the problem.
		json parse(const std::string& text)
		{
			std::vector<std::set<std::string>> names;
			auto l_event = [&names](int, json::parse_event_t event, json& parsed) -> bool {
				if (event == json::parse_event_t::object_start)
					names.emplace_back();
				else if (event == json::parse_event_t::object_end)
					names.pop_back();
				else if (event == json::parse_event_t::key && !names.back().insert(parsed.get<std::string>()).second)
					throw std::runtime_error("\"" + parsed.get<std::string>() + "\" is written twice in the same object");
				return true;
			};
			return json::parse(text, l_event, true, true);
		}

		// The machine files were "name = value" lines once.
		bool is_old_format(const std::string& text)
		{
			std::istringstream lines(text);
			for (std::string line; std::getline(lines, line);)
			{
				const size_t first = line.find_first_not_of(" \t\r");
				if (first == std::string::npos || line[first] == '#')
					continue;
				return line[first] != '{' && line[first] != '/' && line.find('=') != std::string::npos;
			}
			return false;
		}
	}

	bool tMachineConfig::isValid(void) const
	{
		return m_loaded && std::none_of(problems.begin(), problems.end(), [](const tConfigProblem& p) { return p.error; });
	}

	const tMachineConfig MachineConfigLoader::loadConfig(const String& configFilePath)
	{
		tMachineConfig config;
		std::ifstream file(configFilePath.cpp_str(), std::ios::binary);
		std::ostringstream content;
		if (file)
			content << file.rdbuf();
		if (!file)
		{
			config.problems.push_back({ true, "the file doesn't exist, or can't be read" });
			return config;
		}
		return loadText(content.str(), std::filesystem::path(configFilePath.cpp_str()).parent_path());
	}

	tMachineConfig MachineConfigLoader::loadText(const std::string& text, const std::filesystem::path& folder)
	{
		tMachineConfig config;
		if (is_old_format(text))
		{
			config.problems.push_back({ true, "this is the old format (name = value): machine files are JSON now, see other/info/dragon.html#vm-config" });
			return config;
		}
		json document;
		try { document = parse(text); }
		catch (const std::exception& e)
		{
			std::string message = e.what();		// (without the library's "[json.exception...] ")
			if (const size_t end = message.find("] "); message[0] == '[' && end != std::string::npos)
				message = message.substr(end + 2);
			config.problems.push_back({ true, String("not valid JSON: ").add(String(message)) });
			return config;
		}
		read_machine(document, folder, config);
		config.m_loaded = true;
		return config;
	}

	void MachineConfigLoader::read_machine(const nlohmann::json& document, const std::filesystem::path& folder, tMachineConfig& config)
	{
		using data::DefaultValues;
		const Section machine(document, "", config.problems, { "name", "bios", "cmos", "cpu", "memory", "disks", "disk_interface", "display", "serial", "network", "keyboard", "clipboard", "shared_folder", "host_call" });

		machine.text("name", config.name);
		if (machine.find("bios") != nullptr)
		{
			machine.path("bios", folder, config.bios_path, true);
			config.bios_own = true;
		}
		else
		{
			config.bios_path = AppPaths::defaultBIOS();
			std::error_code ignored;
			if (!std::filesystem::is_regular_file(config.bios_path.cpp_str(), ignored))
				machine.error("bios", "is missing, and there is none that comes with the program: " + config.bios_path.cpp_str());
		}
		machine.path("cmos", folder, config.cmos_path, true);

		const Section cpu = machine.section("cpu", { "model", "cores", "parallel", "extensions", "clock" });
		cpu.text("model", config.cpu_model);
		if (config.cpu_model != "dragon1" && config.cpu_model != "dragon2")
			cpu.error("model", "must be \"dragon1\" or \"dragon2\"");
		i32 cores = cast<i32>(config.cpu_cores);
		cpu.integer("cores", 1, cast<i32>(data::DefaultValues::MaxCores), cores);
		config.cpu_cores = cast<u32>(cores);
		if (config.cpu_cores > 1 && !config.isDragon2())
			cpu.error("cores", "more than 1 needs \"model\": \"dragon2\"");
		cpu.boolean("parallel", config.cpu_parallel);
		cpu.array("extensions", [&](const json& value, const std::string& name) {
			const std::string extension = (value.is_string() ? value.get<std::string>() : "");
			if (extension != "extmov" && extension != "extalu" && extension != "extfpu")
				return cpu.error(name, "must be \"extmov\", \"extalu\" or \"extfpu\"");
			config.cpu_extensions.push_back(extension);
		});
		const Section clock = cpu.section("clock", { "rate", "debug_rate", "fixed" });
		clock.integer("rate", 1, 2000000000, config.clock_rate_sec);
		clock.integer("debug_rate", 0, 2000000000, config.debug_clock_rate_sec);
		clock.boolean("fixed", config.fixed_clock);

		machine.section("memory", { "size_kb" }).integer("size_kb", DefaultValues::MinRAMSizeKB, DefaultValues::MaxRAMSizeKB, config.ram_size_kb);

		i32 disk = 0;
		machine.array("disks", [&](const json& value, const std::string& name) {
			const Section section(value, name, config.problems, { "file", "read_only" });
			bool readOnly = false;
			section.path("file", folder, config.vdisk_paths[disk], true);
			section.boolean("read_only", readOnly);
			if (readOnly)
				config.vdisk_read_only.insert(disk);
			disk++;
		});
		if (disk == 0)
			machine.error("disks", "at least one is needed: [ { \"file\": \"...\" } ]");
		machine.section("disk_interface", { "block_size" }).integer("block_size", DefaultValues::MinDiskBlockSize, DefaultValues::MaxDiskBlockSize, config.disk_block_size);

		const Section display = machine.section("display", { "columns", "rows", "redraw_rate", "single_color", "palette", "effects", "gpu", "cursor" });
		display.integer("columns", DefaultValues::MinScreenColumns, DefaultValues::MaxScreenColumns, config.screen_columns);
		display.integer("rows", DefaultValues::MinScreenRows, DefaultValues::MaxScreenRows, config.screen_rows);
		display.integer("redraw_rate", 1, 255, config.screen_redraw_rate_per_second);
		display.integer("palette", 0, 1, config.text16_palette);
		String cursor = "both";
		display.text("cursor", cursor);
		if (cursor == "both" || cursor == "guest" || cursor == "host")
			config.cursor_mode = (cursor == "both" ? 0 : (cursor == "guest" ? 1 : 2));
		else
			display.error("cursor", "must be \"both\", \"guest\" or \"host\"");
		const Section colors = display.section("single_color", { "foreground", "background" });
		colors.color("foreground", config.singleColor_foreground);
		colors.color("background", config.singleColor_background);
		const Section effects = display.section("effects", { "crt", "bloom" });
		effects.boolean("crt", config.crt_effect);
		effects.boolean("bloom", config.bloom_effect);
		const Section gpu = display.section("gpu", { "enabled", "width", "height", "thread", "shader_threads" });
		gpu.boolean("enabled", config.gpu_enabled);
		gpu.integer("width", cast<i32>(hw::gpu::MinWidth), cast<i32>(hw::gpu::MaxWidth), config.gpu_width);
		gpu.integer("height", cast<i32>(hw::gpu::MinHeight), cast<i32>(hw::gpu::MaxHeight), config.gpu_height);
		gpu.boolean("thread", config.gpu_thread);
		gpu.integer("shader_threads", 0, 64, config.gpu_shader_threads);

		// What the serial port and the network are bound to is one text for the hardware
		// ("midi:<device>", "folder:<path>": hw::bindSerialBackend, hw::bindNetworkBackend).
		const Section serial = machine.section("serial", { "backend", "device" });
		String backend = "none", device;
		serial.text("backend", backend);
		if (backend == "midi")
		{
			if (serial.text("device", device, true))
				config.serial = String("midi:").add(device);
		}
		else if (backend != "none")
			serial.error("backend", "must be \"none\" or \"midi\"");

		const Section network = machine.section("network", { "mode", "folder", "allow" });
		String mode = "off", answers;
		network.text("mode", mode);
		if (mode == "folder")
		{
			if (network.path("folder", folder, answers, false))
				config.network = String("folder:").add(answers);
		}
		else if (mode == "on" || mode == "off")
			config.network = mode;
		else
			network.error("mode", "must be \"off\", \"on\" or \"folder\"");
		if (const json* allow = network.find("allow"); allow != nullptr && allow->is_array() && allow->empty())
			network.error("allow", "is empty: leave it out to allow every public address, or use \"mode\": \"off\"");
		std::string allowed;
		network.array("allow", [&](const json& value, const std::string& name) {
			const std::string entry = (value.is_string() ? value.get<std::string>() : "");
			if (entry.empty() || entry.find(',') != std::string::npos)
				return network.error(name, "must be a host name or an address");
			allowed += (allowed.empty() ? "" : ",") + entry;
		});
		config.network_allow = allowed;

		const Section keyboard = machine.section("keyboard", { "mode" });
		String keyboardMode = "standard";
		keyboard.text("mode", keyboardMode);
		if (keyboardMode != "standard" && keyboardMode != "macos")
			keyboard.error("mode", "must be \"standard\" or \"macos\"");
		config.macos_keyboard = (keyboardMode == "macos");

		machine.section("clipboard", { "shared" }).boolean("shared", config.clipboard_shared);

		if (machine.find("shared_folder") != nullptr)
		{
			const Section shared = machine.section("shared_folder", { "path", "writable" });
			shared.path("path", folder, config.shared_folder, false);
			shared.boolean("writable", config.shared_folder_writable);
		}

		const Section hostCall = machine.section("host_call", { "services", "flash_bios" });
		hostCall.boolean("flash_bios", config.host_flash_bios);
		hostCall.array("services", [&](const json& value, const std::string& name) {
			const std::string service = (value.is_string() ? value.get<std::string>() : "");
			if (!hostcall::isServiceName(service))
				return hostCall.error(name, "must be a program's name (a-z, 0-9, - and _), as dsc");
			config.host_services.push_back(String(service));
		});
	}
}
