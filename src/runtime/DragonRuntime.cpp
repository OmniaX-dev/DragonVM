#include <fstream>
#include <iostream>
#include "../hardware/CPUExtensions.hpp"
#include "DragonRuntime.hpp"
#include "../hardware/SerialBackends.hpp"
#include "../hardware/NetworkBackends.hpp"
#include "../tools/DRX.hpp"
#include "../tools/HostCall.hpp"
#include <ostd/io/Memory.hpp>
#include <ostd/utils/Time.hpp>

namespace dragon
{
	void DragonRuntime::SignalListener::init(void)
	{
		setTypeName("dragon::DragonRuntime::SignalListener");
		validate();
		enableSignals();
		connectSignal(Signal_HardwareInterruptOccurred);
	}

	void DragonRuntime::SignalListener::handleSignal(ostd::Signal& signal)
	{
		if (signal.ID == Signal_HardwareInterruptOccurred)
		{
		}
	}




	String DragonRuntime::formatFrequency(f64 hz)
	{
		if (hz < 0.0)
			hz = 0.0;
		const char* units[] = { "Hz", "kHz", "MHz", "GHz" };
		u8 unit = 0;
		// (what would round up to 1000 is shown in the next unit: 999.97 kHz as 1.00 MHz)
		while (unit < 3 && hz >= (unit == 0 ? 999.5 : 999.95))
		{
			hz /= 1000.0;
			unit++;
		}
		if (unit == 0)
			return String("").add(cast<u64>(hz + 0.5)).add(" Hz");
		const u8 decimals = (hz < 10.0 ? 2 : 1);
		return String("").add(hz, decimals).add(" ").add(units[unit]);
	}

	void DragonRuntime::processErrors(void)
	{
		auto& out = output();
		while (dragon::data::ErrorHandler::hasError())
		{
			auto err = dragon::data::ErrorHandler::popError();
			out.nl().fg(ostd::ConsoleColors::Red).p("Error ").p(String::getHexStr(err.code, true, 8).cpp_str()).p(": ").p(err.text.cpp_str()).nl();
		}
	}

	std::vector<data::ErrorHandler::tError> DragonRuntime::getErrorList(void)
	{
		std::vector<data::ErrorHandler::tError> list;
		if (!hasError())
			return list;
		while (dragon::data::ErrorHandler::hasError())
		{
			auto err = dragon::data::ErrorHandler::popError();
			list.push_back(err);
		}
		return list;
	}

	i32 DragonRuntime::loadArguments(int argc, char** argv, tCommandLineArgs& args)
	{
		auto& out = output();
		if (argc < 2)
		{
			out.fg(ostd::ConsoleColors::Red).p("Error: too few arguments.").nl();
			out.fg(ostd::ConsoleColors::Red).p("Use the --help option for more info.").reset().nl();
			return dragon::DragonRuntime::RETURN_VAL_TOO_FEW_ARGUMENTS;
		}
		else
		{
			args.machine_config_path = argv[1];
			if (args.machine_config_path == "--version")
			{
				std::cout << "DragonVM " << VERSION_STR << "\n";
				return RETURN_VAL_CLOSE_RUNTIME;
			}
			if (args.machine_config_path == "--help")
			{
				__print_application_help();
				return DragonRuntime::RETURN_VAL_CLOSE_RUNTIME;
			}
			for (i32 i = 2; i < argc; i++)
			{
				String edit(argv[i]);
				if (edit == "--verbose-load")
					args.verbose_load = true;
				else if (edit == "--force-load")
				{
					if ((argc - 1) - i < 2)
						return RETURN_VAL_MISSING_PARAM;
					i++;
					args.force_load_file = argv[i];
					i++;
					edit = argv[i];
					if (!edit.isNumeric())
						return RETURN_VAL_PARAMETER_NOT_NUMERIC;
					args.force_load_mem_offset = cast<u32>(edit.toInt());
					args.force_load = true;
				}
				else if (edit == "--help")
				{
					__print_application_help();
					return RETURN_VAL_CLOSE_RUNTIME;
				}
			}
		}
		return RETURN_VAL_EXIT_SUCCESS;
	}

	i32 DragonRuntime::initMachine(const tRuntimeInitInfo& info)
	{
		auto& out = output();
		s_signalListener.init();
		vKeyboard.init();
		if (info.verboseLoad)
			out.fg(ostd::ConsoleColors::Magenta).p("Loading machine config: ").fg(ostd::ConsoleColors::BrightYellow).p(info.configFilePath.cpp_str()).nl();
		machine_config = dragon::MachineConfigLoader::loadConfig(info.configFilePath);
		if (info.cpu != "")
		{
			String model = info.cpu;
			u32 cores = 1;
			if (model.contains(":"))
			{
				const String count = model.new_substr(model.indexOf(":") + 1);
				cores = (count.isNumeric() ? cast<u32>(count.toInt()) : 0);
				model = model.new_substr(0, model.indexOf(":"));
			}
			machine_config.cpu_model = model;
			machine_config.cpu_cores = cores;
			if ((model != "dragon1" && model != "dragon2") || cores < 1 || cores > data::DefaultValues::MaxCores || (cores > 1 && model != "dragon2"))
				machine_config.problems.push_back({ true, String("cpu: not a CPU: ").add(info.cpu).add(" (dragon1, or dragon2:<1 to ").add(data::DefaultValues::MaxCores).add(">)") });
		}
		const bool valid = machine_config.isValid();
		for (const auto& problem : machine_config.problems)
		{
			// (an error ends the program: on the terminal, the debugger's console never shows up)
			const String text = String(info.configFilePath).add(": ").add(problem.message);
			if (!valid)
				std::cerr << (problem.error ? "Error: " : "Warning: ") << text << "\n";
			else
				out.fg(ostd::ConsoleColors::Yellow).p("Warning: ").p(text).reset().nl();
		}
		if (!valid) return RETURN_VAL_INVALID_MACHINE_CONFIG;
		// A disk whose file can't be written is a read-only one, also when the machine file doesn't say so.
		for (const auto& [id, path] : machine_config.vdisk_paths)
		{
			if (machine_config.vdisk_read_only.count(id) > 0 || std::fstream(path.cpp_str(), std::ios::in | std::ios::out | std::ios::binary))
				continue;
			if (!std::ifstream(path.cpp_str(), std::ios::binary))
				continue;							// (it can't be read either: an error, below)
			machine_config.vdisk_read_only.insert(id);
			std::cerr << "Warning: " << path << " can't be written: it is used as a read-only disk\n";
		}
		if (info.lockFiles)
		{
			// The machine file, and what the machine writes to.
			std::vector<String> files { info.configFilePath, machine_config.cmos_path };
			for (const auto& [id, path] : machine_config.vdisk_paths)
			{
				if (machine_config.vdisk_read_only.count(id) == 0)
					files.push_back(path);
			}
			for (const auto& file : files)
			{
				if (s_lock.acquire(file))
					continue;
				std::cerr << "Error: " << info.configFilePath << ": " << (file == info.configFilePath ? String("this machine is already running") : String("another machine that is running uses ").add(file)) << "\n";
				s_lock.release();
				return RETURN_VAL_ALREADY_RUNNING;
			}
		}

		if (info.verboseLoad)
			out.fg(ostd::ConsoleColors::Magenta).p("  Initializing virtual disks:").nl();
		vDiskInterface.setBlockSize(machine_config.disk_block_size);
		for (auto const& disk_path : machine_config.vdisk_paths)
		{
			const bool readOnly = machine_config.vdisk_read_only.count(disk_path.first) > 0;
			vDisks[disk_path.first] = dragon::hw::VirtualHardDrive(disk_path.second, readOnly);
			vDiskInterface.connectDisk(vDisks[disk_path.first], disk_path.first);
			if (info.verboseLoad)
				out.fg(ostd::ConsoleColors::BrightYellow).p("    Disk").p(disk_path.first).p(" connected: ").p(disk_path.second.cpp_str()).p(readOnly ? " (read only)" : "").nl();
		}
		if (info.verboseLoad)
			out.fg(ostd::ConsoleColors::BrightYellow).p("    Disk block size: ").p(vDiskInterface.getBlockSize()).p(" bytes per cycle").nl();

		if (info.verboseLoad)
			out.fg(ostd::ConsoleColors::Magenta).p("  Loading vBIOS file: ").fg(ostd::ConsoleColors::BrightYellow).p(machine_config.bios_path.cpp_str()).nl();
		vBIOS.init(machine_config.bios_path);

		if (info.verboseLoad)
			out.fg(ostd::ConsoleColors::Magenta).p("  Loading vCMOS file: ").fg(ostd::ConsoleColors::BrightYellow).p(machine_config.cmos_path.cpp_str()).nl();
		vCMOS.init(machine_config.cmos_path);

		const u32 ram_size = machine_config.ram_size_kb * 1024;
		const u32 ram_end = data::MemoryMapAddresses::Memory_Start + ram_size - 1;
		if (info.verboseLoad)
			out.fg(ostd::ConsoleColors::Magenta).p("  Initializing RAM: ").fg(ostd::ConsoleColors::BrightYellow).p(machine_config.ram_size_kb).p(" KiB").nl();
		ram.init(ram_size);
		vGraphicsInterface.setScreenSize(machine_config.screen_columns, machine_config.screen_rows);
		memMap.clear();

		if (info.verboseLoad)
		{
			out.fg(ostd::ConsoleColors::Magenta).p("  Initializing Memory Mapper:").nl();
			out.fg(ostd::ConsoleColors::Magenta).p("    vBIOS: ");
			out.fg(ostd::ConsoleColors::BrightYellow);
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::BIOS_Start, true, 4).cpp_str());
			out.p(" to ");
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::BIOS_End, true, 4).cpp_str());
			out.p(" (remap=false)").nl();
		}
		memMap.mapDevice(vBIOS, dragon::data::MemoryMapAddresses::BIOS_Start, dragon::data::MemoryMapAddresses::BIOS_End, false, "BIOS");
		if (info.verboseLoad)
		{
			out.fg(ostd::ConsoleColors::Magenta).p("    vCMOS: ");
			out.fg(ostd::ConsoleColors::BrightYellow);
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::CMOS_Start, true, 4).cpp_str());
			out.p(" to ");
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::CMOS_End, true, 4).cpp_str());
			out.p(" (remap=true)").nl();
		}
		memMap.mapDevice(vCMOS, dragon::data::MemoryMapAddresses::CMOS_Start, dragon::data::MemoryMapAddresses::CMOS_End, true, "CMOS");
		if (info.verboseLoad)
		{
			out.fg(ostd::ConsoleColors::Magenta).p("    intVec: ");
			out.fg(ostd::ConsoleColors::BrightYellow);
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::IntVector_Start, true, 4).cpp_str());
			out.p(" to ");
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::IntVector_End, true, 4).cpp_str());
			out.p(" (remap=true)").nl();
		}
		memMap.mapDevice(intVec, dragon::data::MemoryMapAddresses::IntVector_Start, dragon::data::MemoryMapAddresses::IntVector_End, true, "intVec");
		if (info.verboseLoad)
		{
			out.fg(ostd::ConsoleColors::Magenta).p("    vKeyboard: ");
			out.fg(ostd::ConsoleColors::BrightYellow);
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::Keyboard_Start, true, 4).cpp_str());
			out.p(" to ");
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::Keyboard_End, true, 4).cpp_str());
			out.p(" (remap=false)").nl();
		}
		memMap.mapDevice(vKeyboard, dragon::data::MemoryMapAddresses::Keyboard_Start, dragon::data::MemoryMapAddresses::Keyboard_End, true, "Keyb.");
		if (info.verboseLoad)
		{
			out.fg(ostd::ConsoleColors::Magenta).p("    vMouse: ");
			out.fg(ostd::ConsoleColors::BrightYellow);
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::Mouse_Start, true, 4).cpp_str());
			out.p(" to ");
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::Mouse_End, true, 4).cpp_str());
			out.p(" (remap=true)").nl();
		}
		memMap.mapDevice(vMouse, dragon::data::MemoryMapAddresses::Mouse_Start, dragon::data::MemoryMapAddresses::Mouse_End, true, "Mouse");
		if (info.verboseLoad)
		{
			out.fg(ostd::ConsoleColors::Magenta).p("    vTimer: ");
			out.fg(ostd::ConsoleColors::BrightYellow);
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::Timer_Start, true, 4).cpp_str());
			out.p(" to ");
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::Timer_End, true, 4).cpp_str());
			out.p(" (remap=true)").nl();
		}
		vTimer.init();
		vTimer.setTimeSource(hw::VirtualTimer::eTimeSource::WallClock, machine_config.clock_rate_sec);
		memMap.mapDevice(vTimer, dragon::data::MemoryMapAddresses::Timer_Start, dragon::data::MemoryMapAddresses::Timer_End, true, "Timer");
		if (info.verboseLoad)
		{
			out.fg(ostd::ConsoleColors::Magenta).p("    vRandom: ");
			out.fg(ostd::ConsoleColors::BrightYellow);
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::Random_Start, true, 4).cpp_str());
			out.p(" to ");
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::Random_End, true, 4).cpp_str());
			out.p(" (remap=true)").nl();
		}
		vRandom.init();
		memMap.mapDevice(vRandom, dragon::data::MemoryMapAddresses::Random_Start, dragon::data::MemoryMapAddresses::Random_End, true, "Random");
		if (info.verboseLoad)
		{
			out.fg(ostd::ConsoleColors::Magenta).p("    vCPUControl: ");
			out.fg(ostd::ConsoleColors::BrightYellow);
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::CPUControl_Start, true, 4).cpp_str());
			out.p(" to ");
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::CPUControl_End, true, 4).cpp_str());
			out.p(" (remap=true)").nl();
		}
		vCPUControl.init(machine_config.cpu_cores, machine_config.isDragon2());
		memMap.mapDevice(vCPUControl, dragon::data::MemoryMapAddresses::CPUControl_Start, dragon::data::MemoryMapAddresses::CPUControl_End, true, "CPUCtl");
		if (info.verboseLoad)
		{
			out.fg(ostd::ConsoleColors::Magenta).p("    vDiskInterface: ");
			out.fg(ostd::ConsoleColors::BrightYellow);
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::DiskInterface_Start, true, 4).cpp_str());
			out.p(" to ");
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::DiskInterface_End, true, 4).cpp_str());
			out.p(" (remap=true)").nl();
		}
		memMap.mapDevice(vDiskInterface, dragon::data::MemoryMapAddresses::DiskInterface_Start, dragon::data::MemoryMapAddresses::DiskInterface_End, true, "Disk");
		if (info.verboseLoad)
		{
			out.fg(ostd::ConsoleColors::Magenta).p("    vGraphicsInterface: ");
			out.fg(ostd::ConsoleColors::BrightYellow);
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::VideoCardInterface_Start, true, 4).cpp_str());
			out.p(" to ");
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::VideoCardInterface_End, true, 4).cpp_str());
			out.p(" (remap=true)").nl();
		}
		memMap.mapDevice(vGraphicsInterface, dragon::data::MemoryMapAddresses::VideoCardInterface_Start, dragon::data::MemoryMapAddresses::VideoCardInterface_End, true, "VGA");
		if (info.verboseLoad)
		{
			out.fg(ostd::ConsoleColors::Magenta).p("    vSerialInterface: ");
			out.fg(ostd::ConsoleColors::BrightYellow);
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::SerialInterface_Start, true, 4).cpp_str());
			out.p(" to ");
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::SerialInterface_End, true, 4).cpp_str());
			out.p(" (remap=true)").nl();
		}
		memMap.mapDevice(vSerialInterface, dragon::data::MemoryMapAddresses::SerialInterface_Start, dragon::data::MemoryMapAddresses::SerialInterface_End, true, "serial");
		if (info.bindSerial)
		{
			String error = "";
			if (!hw::bindSerialBackend(vSerialInterface, machine_config.serial, error))
				out.fg(ostd::ConsoleColors::Red).p("Serial port: ").p(error).p(" (see: dtools midi-devices)").reset().nl();
			else if (info.verboseLoad && vSerialInterface.isBound())
				out.fg(ostd::ConsoleColors::BrightYellow).p("      Bound to: ").p(machine_config.serial).nl();
		}
		if (info.verboseLoad)
		{
			out.fg(ostd::ConsoleColors::Magenta).p("    vCryptoDevice: ");
			out.fg(ostd::ConsoleColors::BrightYellow);
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::CryptoDevice_Start, true, 4).cpp_str());
			out.p(" to ");
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::CryptoDevice_End, true, 4).cpp_str());
			out.p(" (remap=true)").nl();
		}
		memMap.mapDevice(vCryptoDevice, dragon::data::MemoryMapAddresses::CryptoDevice_Start, dragon::data::MemoryMapAddresses::CryptoDevice_End, true, "Crypto");
		if (info.verboseLoad)
		{
			out.fg(ostd::ConsoleColors::Magenta).p("    vClipboardDevice: ");
			out.fg(ostd::ConsoleColors::BrightYellow);
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::ClipboardDevice_Start, true, 4).cpp_str());
			out.p(" to ");
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::ClipboardDevice_End, true, 4).cpp_str());
			out.p(" (remap=true)").nl();
		}
		memMap.mapDevice(vClipboardDevice, dragon::data::MemoryMapAddresses::ClipboardDevice_Start, dragon::data::MemoryMapAddresses::ClipboardDevice_End, true, "Clipboard");
		vClipboardDevice.setShared(info.shareClipboard && machine_config.clipboard_shared);
		if (info.verboseLoad && vClipboardDevice.isShared())
			out.fg(ostd::ConsoleColors::BrightYellow).p("      Shared with the host").nl();
		if (info.verboseLoad)
		{
			out.fg(ostd::ConsoleColors::Magenta).p("    vSharedFolder: ");
			out.fg(ostd::ConsoleColors::BrightYellow);
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::SharedFolder_Start, true, 4).cpp_str());
			out.p(" to ");
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::SharedFolder_End, true, 4).cpp_str());
			out.p(" (remap=true)").nl();
		}
		memMap.mapDevice(vSharedFolder, dragon::data::MemoryMapAddresses::SharedFolder_Start, dragon::data::MemoryMapAddresses::SharedFolder_End, true, "SharedFolder");
		const bool ownFolder = (info.sharedFolder.len() > 0);
		const String folder = (ownFolder ? info.sharedFolder : info.shareFolder ? machine_config.shared_folder : String(""));
		vSharedFolder.unshare();
		if (folder.len() > 0 && !vSharedFolder.share(folder.cpp_str(), ownFolder ? info.sharedFolderWritable : machine_config.shared_folder_writable))
			out.fg(ostd::ConsoleColors::Yellow).p("Warning: the shared folder isn't there: ").p(folder).reset().nl();
		if (info.verboseLoad && vSharedFolder.isConnected())
			out.fg(ostd::ConsoleColors::BrightYellow).p("      ").p(vSharedFolder.getFolder().string().c_str()).p(vSharedFolder.isWritable() ? "" : " (read only)").nl();
		if (info.verboseLoad)
		{
			out.fg(ostd::ConsoleColors::Magenta).p("    vHostCall: ");
			out.fg(ostd::ConsoleColors::BrightYellow);
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::HostCall_Start, true, 4).cpp_str());
			out.p(" to ");
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::HostCall_End, true, 4).cpp_str());
			out.p(" (remap=true)").nl();
		}
		memMap.mapDevice(vHostCall, dragon::data::MemoryMapAddresses::HostCall_Start, dragon::data::MemoryMapAddresses::HostCall_End, true, "HostCall");
		{
			std::vector<std::string> services;
			for (const auto& service : machine_config.host_services)
			{
				if (!hostcall::isServiceName(service.cpp_str()))
					out.fg(ostd::ConsoleColors::Yellow).p("Warning: host_call: not a service's name: ").p(service).reset().nl();
				else
					services.push_back(service.cpp_str());
			}
			vHostCall.setServices(services);
			if (info.verboseLoad && !services.empty())
			{
				out.fg(ostd::ConsoleColors::BrightYellow).p("      Services:");
				for (const auto& service : services)
					out.p(" ").p(service);
				out.nl();
			}
		}
		if (info.verboseLoad)
		{
			out.fg(ostd::ConsoleColors::Magenta).p("    vNetworkCard: ");
			out.fg(ostd::ConsoleColors::BrightYellow);
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::NetworkCard_Start, true, 4).cpp_str());
			out.p(" to ");
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::NetworkCard_End, true, 4).cpp_str());
			out.p(" (remap=true)").nl();
		}
		memMap.mapDevice(vNetworkCard, dragon::data::MemoryMapAddresses::NetworkCard_Start, dragon::data::MemoryMapAddresses::NetworkCard_End, true, "Network");
		{
			const String& network = (info.network.empty() ? machine_config.network : info.network);
			String error = "";
			if (!hw::bindNetworkBackend(vNetworkCard, network, machine_config.network_allow, error))
				out.fg(ostd::ConsoleColors::Red).p("Network card: ").p(error).p(". The network is off.").reset().nl();
			else if (info.verboseLoad)
				out.fg(ostd::ConsoleColors::BrightYellow).p("      Network: ").p(vNetworkCard.isBound() ? network : String("off")).nl();
		}
		if (info.verboseLoad)
		{
			out.fg(ostd::ConsoleColors::Magenta).p("    RAM: ");
			out.fg(ostd::ConsoleColors::BrightYellow);
			out.p(String::getHexStr(dragon::data::MemoryMapAddresses::Memory_Start, true, 4).cpp_str());
			out.p(" to ");
			out.p(String::getHexStr(ram_end, true, 4).cpp_str());
			out.p(" (remap=true)").nl();
		}
		memMap.mapDevice(ram, dragon::data::MemoryMapAddresses::Memory_Start, ram_end, true, "RAM");

		if (info.verboseLoad)
			out.fg(ostd::ConsoleColors::Magenta).p("  Initializing vCPU reset sequence:").nl();

		u32 reset_ip_addr = 0x00000000;
		if (info.verboseLoad)
			out.fg(ostd::ConsoleColors::BrightYellow).p("    Reset IP register: ").p(String::getHexStr(reset_ip_addr, true, 4).cpp_str()).nl();
		cpu.writeRegister32(dragon::data::Registers::IP, cast<i32>(reset_ip_addr));

		// The stack grows down from the last word of the RAM.
		const u32 stack_top = ram_end + 1 - data::WordSize;
		if (info.verboseLoad)
			out.fg(ostd::ConsoleColors::BrightYellow).p("    Stack top: ").p(String::getHexStr(stack_top, true, 4).cpp_str()).nl();
		cpu.setStackTop(stack_top);

		if (info.verboseLoad)
			out.fg(ostd::ConsoleColors::BrightYellow).p("    Debug mode enabled: ").p(STR_BOOL(info.debugModeEnabled)).nl();
		cpu.m_debugModeEnabled = info.debugModeEnabled;

		if (info.verboseLoad)
			out.fg(ostd::ConsoleColors::BrightYellow).p("    Supervisor mode").nl();
		cpu.m_supervisor = true;

		s_extensions.clear();
		for (const auto& name : machine_config.cpu_extensions)
		{
			if (name == "extmov") s_extensions.push_back(std::make_unique<hw::cpuext::ExtMov>());
			else if (name == "extalu") s_extensions.push_back(std::make_unique<hw::cpuext::ExtAlu>());
			else if (name == "extfpu") s_extensions.push_back(std::make_unique<hw::cpuext::ExtFpu>());
		}
		if (machine_config.isDragon2())
			s_extensions.push_back(std::make_unique<hw::cpuext::ExtSys>());		// (part of the model)
		if (s_extensions.size() > 0)
		{
			if (info.verboseLoad)
				out.fg(ostd::ConsoleColors::BrightYellow).p("    Loading CPU Extensions").nl();
			for (i32 i = 0; i < cast<i32>(s_extensions.size()); i++)
			{
				cpu.m_extensions[i] = s_extensions[i].get();
				if (info.verboseLoad)
					out.fg(ostd::ConsoleColors::BrightYellow).p("        ").p(i + 1).p(": ").p(s_extensions[i]->m_name).nl();
			}
		}

		// The other cores: the same extensions and stack top, parked.
		cpu.setCoreIndex(0);
		s_extraCores.clear();
		s_running = nullptr;
		s_viewedCore = 0;
		for (u32 c = 1; c < machine_config.cpu_cores; c++)
		{
			auto core = std::make_unique<hw::VirtualCPU>(memMap);
			core->setCoreIndex(cast<u8>(c));
			for (i32 i = 0; i < 16; i++)
				core->m_extensions[i] = cpu.m_extensions[i];
			core->m_debugModeEnabled = cpu.m_debugModeEnabled;
			core->setStackTop(stack_top);
			core->reset();
			s_extraCores.push_back(std::move(core));
		}
		if (machine_config.isDragon2())
		{
			vCoreLocal.init(machine_config.cpu_cores);
			memMap.mapDevice(vCoreLocal, data::MemoryMapAddresses::CoreLocal_Start, data::MemoryMapAddresses::CoreLocal_End, true, "CoreLocal");
		}
		if (info.verboseLoad)
			out.fg(ostd::ConsoleColors::BrightYellow).p("    CPU: ").p(machine_config.cpu_model).p(", ").p(machine_config.cpu_cores).p(machine_config.cpu_cores == 1 ? " core" : " cores").nl();

		if (info.verboseLoad)
		{
			out.fg(ostd::ConsoleColors::BrightYellow).p("    Fixed clock enabled: ").p(STR_BOOL(machine_config.fixed_clock)).nl();
			if (machine_config.fixed_clock)
				out.fg(ostd::ConsoleColors::BrightYellow).p("    Clock speed: ").p(machine_config.clock_rate_sec).p(" Hz").nl();
			out.fg(ostd::ConsoleColors::BrightYellow).p("    Screen: ").p(machine_config.screen_columns).p(" x ").p(machine_config.screen_rows).p(" characters").nl();
			out.fg(ostd::ConsoleColors::BrightYellow).p("    Screen redraw rate: ").p((i32)machine_config.screen_redraw_rate_per_second).p(" Hz").nl();
		}

		vCMOS.write32(data::CMOSRegisters::MemoryStart, cast<i32>(data::MemoryMapAddresses::Memory_Start));
		vCMOS.write32(data::CMOSRegisters::MemorySize, cast<i32>(ram_size));
		vCMOS.write32(data::CMOSRegisters::ClockSpeed, machine_config.clock_rate_sec);
		vCMOS.write8(data::CMOSRegisters::ScreenRedrawRate, machine_config.screen_redraw_rate_per_second);
		vCMOS.write32(data::CMOSRegisters::ScreenWidth, vGraphicsInterface.getColumns());
		vCMOS.write32(data::CMOSRegisters::ScreenHeight, vGraphicsInterface.getRows());
		vCMOS.write16(data::CMOSRegisters::SystemSignals, 0);	// (2 bytes: HeapStart follows)
		vCMOS.write8(data::CMOSRegisters::MachineFlags, data::MachineFlags::Default);
		vCMOS.write8(data::CMOSRegisters::StartedFrom, 0);
		vCMOS.write32(data::CMOSRegisters::StackSize, cast<i32>(std::min<u32>(data::DefaultValues::DefaultStackSize, ram_size / 2)));
		vDiskInterface.writeBlockSize();
		ostd::BitField_32 disk_list_bitfield;
		disk_list_bitfield.value = 0;
		for (i32 i = 0; i < 32; i++)
		{
			if (vDisks.count(i) > 0)
				ostd::Bits::set(disk_list_bitfield, i);
		}
		vCMOS.write32(data::CMOSRegisters::DiskList, cast<i32>(disk_list_bitfield.value));
		if (info.verboseLoad)
			out.fg(ostd::ConsoleColors::BrightYellow).p("    Loading CMOS Machine info").nl();

		out.nl().nl();
		return RETURN_VAL_EXIT_SUCCESS;
	}

	void DragonRuntime::resetMachine(void)
	{
		cpu.reset();
		for (auto& core : s_extraCores)
			core->reset();				// (parked)
		vCoreLocal.reset();
		ram.init(ram.getSize());		// zeroed, every page marked as written
		intVec.reset();
		vGraphicsInterface.reset();
		vKeyboard.resetState();
		vMouse.reset();
		vTimer.reset();
		vRandom.autoSeed();
		vCPUControl.reset();
		vDiskInterface.reset();
		vSerialInterface.reset();
		vNetworkCard.reset();
		vCryptoDevice.reset();
		vClipboardDevice.reset();
		vSharedFolder.reset();
		vHostCall.reset();
		vCMOS.write16(data::CMOSRegisters::SystemSignals, 0);
		vCMOS.write8(data::CMOSRegisters::MachineFlags, data::MachineFlags::Default);
		vCMOS.write8(data::CMOSRegisters::StartedFrom, 0);
		// (a kernel may have given the boot stack away: dr::cpu::release_boot_stack)
		vCMOS.write32(data::CMOSRegisters::StackSize, cast<i32>(std::min<u32>(data::DefaultValues::DefaultStackSize, cast<u32>(ram.getSize()) / 2)));
		s_resetCount++;
	}

	bool DragonRuntime::cycle(void)
	{
		const u32 resets = s_resetCount;
		bool result = true;
		const u32 count = coreCount();
		for (u32 i = 0; i < count; i++)
		{
			hw::VirtualCPU& c = core(i);
			if (i > 0 && c.isParked())
				continue;
			s_running = &c;
			result = c.execute() && result;
			s_running = nullptr;
			if (s_resetCount != resets)
				break;					// (rebooted: every core starts over)
		}
		return result;
	}

	bool DragonRuntime::isHalted(void)
	{
		const u32 count = coreCount();
		for (u32 i = 0; i < count; i++)
		{
			const hw::VirtualCPU& c = core(i);
			if (c.isParked() || c.isHalted())
				continue;
			if (c.isWaiting() && !const_cast<hw::VirtualCPU&>(c).readFlag(data::Flags::InterruptsEnabled))
				continue;
			return false;
		}
		return true;
	}

	bool DragonRuntime::isWaiting(void)
	{
		const u32 count = coreCount();
		for (u32 i = 0; i < count; i++)
		{
			const hw::VirtualCPU& c = core(i);
			if (!c.isParked() && !c.isWaiting() && !c.isHalted())
				return false;
		}
		return true;
	}

	void DragonRuntime::raiseInterrupt(u8 code, bool onlyIfIdle)
	{
		hw::VirtualCPU& target = cpu;
		if (onlyIfIdle && (target.isInterruptInService(code) || target.isInterruptPending(code)))
			return;
		if (s_running == nullptr || s_running == &target)
			target.handleInterrupt(code, true);
		else
			target.postInterrupt(code);
	}

	void DragonRuntime::raiseInterruptEverywhere(u8 code, bool onlyIfIdle)
	{
		const u32 count = coreCount();
		for (u32 i = 0; i < count; i++)
		{
			hw::VirtualCPU& target = core(i);
			if (target.isParked())
				continue;
			if (onlyIfIdle && (target.isInterruptInService(code) || target.isInterruptPending(code)))
				continue;
			if (s_running == nullptr || s_running == &target)
			{
				hw::VirtualCPU* was = s_running;
				s_running = &target;		// (its trap reads its own CPU control bank)
				target.handleInterrupt(code, true);
				s_running = was;
			}
			else
				target.postInterrupt(code);
		}
	}

	void DragonRuntime::shutdownMachine(void)
	{
		vSerialInterface.unbind();
		vNetworkCard.unbind();
		vSharedFolder.unshare();
		vHostCall.setServices({});				// (ends the programs it started)
		s_lock.release();
	}

	void DragonRuntime::forceLoad(const String& filePath, u32 loadAddress)
	{
		// loadAddress is an offset in the RAM. DRX programs (dsc's output) are relocated there.
		ostd::ByteStream code;
		ostd::Memory::loadByteStreamFromFile(filePath, code);
		std::vector<uint8_t> bytes(code.begin(), code.end());
		if (drx::isDRX(bytes))
		{
			drx::Program program;
			std::string message;
			if (!drx::read(bytes, program, message))
			{
				output().fg(ostd::ConsoleColors::Red).p("Invalid DRX file: ").p(filePath).p(" (").p(message).p(")").reset().nl();
				return;
			}
			const u32 base = data::MemoryMapAddresses::Memory_Start + loadAddress;
			bytes = drx::relocate(program, base);
			output().fg(ostd::ConsoleColors::BrightYellow).p("DRX program loaded at ").p(String::getHexStr(base, true, 4)).p(", entry ")
				.p(String::getHexStr(base + program.entry, true, 4)).p(" (").p((i32)program.relocations.size()).p(" relocations)").reset().nl();
		}
		u32 index = 0;
		for (auto& b : bytes)
		{
			ram.write8(loadAddress + index, cast<i8>(b));
			index++;
		}
	}

	void DragonRuntime::__print_application_help(void)
	{
		auto& out = output();
		i32 commandLength = 46;

		out.nl().fg(ostd::ConsoleColors::Yellow).p("List of available parameters:").reset().nl();
		String tmpCommand = "--verbose-load";
		tmpCommand.addRightPadding(commandLength);
		out.fg(ostd::ConsoleColors::Blue).p(tmpCommand).fg(ostd::ConsoleColors::Green).p("Used to show more information while loading the virtual machine.").reset().nl();
		tmpCommand = "--force-load <binary-file> <ram-offset>";
		tmpCommand.addRightPadding(commandLength);
		out.fg(ostd::ConsoleColors::Blue).p(tmpCommand).fg(ostd::ConsoleColors::Green).p("Injects the specified binary into RAM at the specified offset.").reset().nl();
		tmpCommand = "--version";
		tmpCommand.addRightPadding(commandLength);
		out.fg(ostd::ConsoleColors::Blue).p(tmpCommand).fg(ostd::ConsoleColors::Green).p("Displays the version (alone, without a machine file).").reset().nl();
		tmpCommand = "--help";
		tmpCommand.addRightPadding(commandLength);
		out.fg(ostd::ConsoleColors::Blue).p(tmpCommand).fg(ostd::ConsoleColors::Green).p("Displays this help message.").reset().nl();

		out.nl().fg(ostd::ConsoleColors::Magenta).p("Usage: ./dvm <machine-config-file> [...options...]").reset().nl();
		out.nl();
	}
}
