#include <algorithm>
#include <fstream>
#include <initializer_list>
#include <set>
#include <sstream>
#include <stdexcept>
#include "ConfigLoader.hpp"
#include <ostd/vendor/nlohmann/json.hpp>
#include "../hardware/CPUExtensions.hpp"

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

		data::CPUExtension* new_extension(const std::string& name)
		{
			if (name == "extmov") return new hw::cpuext::ExtMov;
			if (name == "extalu") return new hw::cpuext::ExtAlu;
			if (name == "extfpu") return new hw::cpuext::ExtFpu;
			return nullptr;
		}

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
		if (is_old_format(content.str()))
		{
			config.problems.push_back({ true, "this is the old format (name = value): machine files are JSON now, see other/info/dragon.html#vm-config" });
			return config;
		}
		json document;
		try { document = parse(content.str()); }
		catch (const std::exception& e)
		{
			std::string message = e.what();		// (without the library's "[json.exception...] ")
			if (const size_t end = message.find("] "); message[0] == '[' && end != std::string::npos)
				message = message.substr(end + 2);
			config.problems.push_back({ true, String("not valid JSON: ").add(String(message)) });
			return config;
		}
		read_machine(document, config);
		config.m_loaded = true;
		return config;
	}

	void MachineConfigLoader::read_machine(const nlohmann::json& document, tMachineConfig& config)
	{
		using data::DefaultValues;
		const Section machine(document, "", config.problems, { "bios", "cmos", "cpu", "memory", "disks", "disk_interface", "display", "serial", "network", "clipboard", "shared_folder" });

		machine.text("bios", config.bios_path, true);
		machine.text("cmos", config.cmos_path, true);

		const Section cpu = machine.section("cpu", { "extensions", "clock" });
		cpu.array("extensions", [&](const json& value, const std::string& name) {
			data::CPUExtension* extension = (value.is_string() ? new_extension(value.get<std::string>()) : nullptr);
			if (extension == nullptr)
				return cpu.error(name, "must be \"extmov\", \"extalu\" or \"extfpu\"");
			config.cpuext_list[cast<i32>(config.cpuext_list.size())] = extension;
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
			section.text("file", config.vdisk_paths[disk], true);
			section.boolean("read_only", readOnly);
			if (readOnly)
				config.vdisk_read_only.insert(disk);
			disk++;
		});
		if (disk == 0)
			machine.error("disks", "at least one is needed: [ { \"file\": \"...\" } ]");
		machine.section("disk_interface", { "block_size" }).integer("block_size", DefaultValues::MinDiskBlockSize, DefaultValues::MaxDiskBlockSize, config.disk_block_size);

		const Section display = machine.section("display", { "redraw_rate", "single_color", "palette", "effects" });
		display.integer("redraw_rate", 1, 255, config.screen_redraw_rate_per_second);
		display.integer("palette", 0, 1, config.text16_palette);
		const Section colors = display.section("single_color", { "foreground", "background" });
		colors.color("foreground", config.singleColor_foreground);
		colors.color("background", config.singleColor_background);
		const Section effects = display.section("effects", { "crt", "bloom" });
		effects.boolean("crt", config.crt_effect);
		effects.boolean("bloom", config.bloom_effect);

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
		String mode = "off", folder;
		network.text("mode", mode);
		if (mode == "folder")
		{
			if (network.text("folder", folder, true))
				config.network = String("folder:").add(folder);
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

		machine.section("clipboard", { "shared" }).boolean("shared", config.clipboard_shared);

		if (machine.find("shared_folder") != nullptr)
		{
			const Section shared = machine.section("shared_folder", { "path", "writable" });
			shared.text("path", config.shared_folder, true);
			shared.boolean("writable", config.shared_folder_writable);
		}
	}
}
