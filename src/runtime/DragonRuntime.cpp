#include <fstream>
#include <iostream>
#include "../hardware/CPUExtensions.hpp"
#include "DragonRuntime.hpp"
#include <algorithm>
#include <chrono>
#include "../hardware/SerialBackends.hpp"
#include "../hardware/NetworkBackends.hpp"
#include "../tools/DRX.hpp"
#include "../tools/HostCall.hpp"
#include "../tools/BiosFlash.hpp"
#include <filesystem>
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
		const u8 flashed = flashStagedBios();
		vBIOS.init(machine_config.bios_path);

		if (info.verboseLoad)
			out.fg(ostd::ConsoleColors::Magenta).p("  Loading vCMOS file: ").fg(ostd::ConsoleColors::BrightYellow).p(machine_config.cmos_path.cpp_str()).nl();
		vCMOS.init(machine_config.cmos_path);
		vCMOS.write8(data::CMOSRegisters::BiosFlash, cast<i8>(flashed));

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
		memMap.mapDevice(vBIOS, dragon::data::MemoryMapAddresses::BIOS_Start, dragon::data::MemoryMapAddresses::BIOS_End, false, "BIOS", false);		// (safe without the device lock: see MemoryMapper::DeviceLock)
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
		memMap.mapDevice(intVec, dragon::data::MemoryMapAddresses::IntVector_Start, dragon::data::MemoryMapAddresses::IntVector_End, true, "intVec", false);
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
		vKeyboard.setMacOSMode(machine_config.macos_keyboard);
		if (info.verboseLoad && vKeyboard.isMacOSMode())
			out.fg(ostd::ConsoleColors::BrightYellow).p("      macOS mode: Command is Control").nl();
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
		memMap.mapDevice(vTimer, dragon::data::MemoryMapAddresses::Timer_Start, dragon::data::MemoryMapAddresses::Timer_End, true, "Timer", false);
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
		memMap.mapDevice(vCPUControl, dragon::data::MemoryMapAddresses::CPUControl_Start, dragon::data::MemoryMapAddresses::CPUControl_End, true, "CPUCtl", false);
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
		// The GPU draws in RAM only (not in the BIOS or a device), and its Fence interrupt goes to
		// core 0 at its next instruction (from the GPU's thread too).
		vGraphicsInterface.gpu().setMemory([](u32 addr, u32 size) -> u8* {
			const u64 ramEnd = cast<u64>(data::MemoryMapAddresses::Memory_Start) + cast<u64>(machine_config.ram_size_kb) * 1024;
			if (addr < data::MemoryMapAddresses::Memory_Start || size == 0 || cast<u64>(addr) + size > ramEnd)
				return nullptr;
			return memMap.writableSpan(addr, size);
		});
		vGraphicsInterface.gpu().setInterrupt([](void) {
			if (!raiseOnWaitingCore(data::InterruptCodes::GPU))
				cpu.postInterrupt(data::InterruptCodes::GPU);
		});
		vGraphicsInterface.gpu().configure({ machine_config.gpu_enabled, cast<u32>(machine_config.gpu_width), cast<u32>(machine_config.gpu_height), cast<u32>(machine_config.gpu_shader_threads) });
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
			// Flashing: only the machine's own ROM (not the one that comes with the program, which other
			// machines use too), and only if the file says so.
			std::string rom;
			if (machine_config.host_flash_bios && !machine_config.bios_own)
				std::cerr << "Warning: host_call.flash_bios: the machine file has no \"bios\" of its own, so its BIOS can't be flashed\n";
			else if (machine_config.host_flash_bios)
			{
				std::error_code ec;
				rom = std::filesystem::absolute(machine_config.bios_path.cpp_str(), ec).string();
			}
			vHostCall.setBiosFlash(rom);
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
		memMap.mapDevice(ram, dragon::data::MemoryMapAddresses::Memory_Start, ram_end, true, "RAM", false);
		memMap.setRam(&ram, dragon::data::MemoryMapAddresses::Memory_Start, ram_end);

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
		cpu.index_extensions();

		// The other cores: the same extensions and stack top, parked.
		cpu.setCoreIndex(0);
		s_extraCores.clear();
		s_runnableValid = false;			// (it points at them)
		s_running = nullptr;
		s_viewedCore = 0;
		for (u32 c = 1; c < machine_config.cpu_cores; c++)
		{
			auto core = std::make_unique<hw::VirtualCPU>(memMap);
			core->setCoreIndex(cast<u8>(c));
			for (i32 i = 0; i < 16; i++)
				core->m_extensions[i] = cpu.m_extensions[i];
			core->index_extensions();
			core->m_debugModeEnabled = cpu.m_debugModeEnabled;
			core->setStackTop(stack_top);
			core->reset();
			s_extraCores.push_back(std::move(core));
		}
		if (machine_config.isDragon2())
		{
			vCoreLocal.init(machine_config.cpu_cores);
			memMap.mapDevice(vCoreLocal, data::MemoryMapAddresses::CoreLocal_Start, data::MemoryMapAddresses::CoreLocal_End, true, "CoreLocal", false);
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
		vCMOS.write8(data::CMOSRegisters::MachineFlags, cast<i8>(data::MachineFlags::withCursorMode(machine_config.cursor_mode)));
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
		const u8 flashed = flashStagedBios();
		if (flashed != data::BiosFlashStates::None)
			vBIOS.init(machine_config.bios_path);
		vCMOS.write8(data::CMOSRegisters::BiosFlash, cast<i8>(flashed));
		vCMOS.write16(data::CMOSRegisters::SystemSignals, 0);
		s_powerOffRequested.store(false, std::memory_order_release);
		vCMOS.write8(data::CMOSRegisters::MachineFlags, cast<i8>(data::MachineFlags::withCursorMode(machine_config.cursor_mode)));
		vCMOS.write8(data::CMOSRegisters::StartedFrom, 0);
		// (a kernel may have given the boot stack away: dr::cpu::release_boot_stack)
		vCMOS.write32(data::CMOSRegisters::StackSize, cast<i32>(std::min<u32>(data::DefaultValues::DefaultStackSize, cast<u32>(ram.getSize()) / 2)));
		s_resetCount++;
	}

	u8 DragonRuntime::flashStagedBios(void)
	{
		const std::string rom = machine_config.bios_path.cpp_str();
		std::string error;
		const bios::eApplied applied = bios::apply(rom, error);
		if (applied == bios::eApplied::Nothing)
			return data::BiosFlashStates::None;
		if (applied == bios::eApplied::Failed)
		{
			std::cerr << "Error: the BIOS wasn't flashed: " << error << "\n";
			return data::BiosFlashStates::None;
		}
		std::cerr << "The BIOS was flashed: " << rom << " (the one before it: " << bios::oldPath(rom) << ")\n";
		return applied == bios::eApplied::Flashed ? data::BiosFlashStates::Flashed : data::BiosFlashStates::FlashedNoScreen;
	}

	bool DragonRuntime::cycle(void)
	{
		if (isPoweredOff())
			return false;
		if (s_parallel)
		{
			// The others run in their threads: core 0's instruction, and what they asked for.
			if (s_resetRequested.load(std::memory_order_acquire))
			{
				pause_cores();
				resetMachine();
				for (auto& t : s_coreThreads)
				{
					std::lock_guard<std::mutex> lock(t->mutex);
					t->startRequested = false;		// (the reset parked every core)
					t->failed = false;
				}
				s_resetRequested.store(false, std::memory_order_release);
				resume_cores();
			}
			if (s_coreFailed.load(std::memory_order_acquire))
			{
				// (their errors are the main thread's now: processErrors shows them)
				std::lock_guard<std::mutex> lock(s_coreErrorsLock);
				for (const auto& error : s_coreErrors)
					data::ErrorHandler::pushError(error);
				s_coreErrors.clear();
				return false;
			}
			s_running = &cpu;
			const bool result = cpu.execute();
			s_running = nullptr;
			return result;
		}
		const u32 resets = s_resetCount;
		bool result = true;
		const u32 count = coreCount();
		// Each core that isn't parked, in their order. (The parked ones aren't looked at: the
		// list changes when one is parked or started; when that happens during this cycle, its
		// rest goes through every core, as the list would have then.)
		const u32 generation = hw::VirtualCPU::parkGeneration();
		if (!s_runnableValid || generation != s_runnableGeneration)
		{
			s_runnable.clear();
			for (u32 i = 0; i < count; i++)
			{
				if (i == 0 || !core(i).isParked())
					s_runnable.push_back(&core(i));
			}
			s_runnableGeneration = generation;
			s_runnableValid = true;
		}
		for (hw::VirtualCPU* c : s_runnable)
		{
			s_running = c;
			result = c->execute() && result;
			s_running = nullptr;
			if (s_resetCount != resets)
				return result;			// (rebooted: every core starts over)
			if (hw::VirtualCPU::parkGeneration() != generation)
			{
				for (u32 i = c->getCoreIndex() + 1u; i < count; i++)
				{
					hw::VirtualCPU& other = core(i);
					if (other.isParked())
						continue;
					s_running = &other;
					result = other.execute() && result;
					s_running = nullptr;
					if (s_resetCount != resets)
						break;
				}
				break;
			}
		}
		return result;
	}

	bool DragonRuntime::isHalted(void)
	{
		const u32 count = (s_parallel ? 1 : coreCount());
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
		if (s_parallel)
			return (cpu.isWaiting() || cpu.isHalted()) && !cpu.hasPendingInterrupt();
		const u32 count = coreCount();
		for (u32 i = 0; i < count; i++)
		{
			const hw::VirtualCPU& c = core(i);
			if (!c.isParked() && !c.isWaiting() && !c.isHalted())
				return false;
		}
		return true;
	}

	bool DragonRuntime::runs_here(const hw::VirtualCPU& target)
	{
		// One thread: between two instructions (nothing runs) it's every core's. Parallel: core 0
		// is the main thread's, each other core its own thread's.
		if (s_running == &target)
			return true;
		return s_running == nullptr && (!s_parallel || &target == &cpu);
	}

	void DragonRuntime::raiseInterrupt(u8 code, bool onlyIfIdle)
	{
		hw::VirtualCPU& target = cpu;
		if (runs_here(target) || !s_parallel)
		{
			if (onlyIfIdle && (target.isInterruptInService(code) || target.isInterruptPending(code)))
				return;
			if (runs_here(target))
				target.handleInterrupt(code, true);
			else
				target.postInterrupt(code);
		}
		else if (!onlyIfIdle || !target.isInterruptPending(code))
			target.postInterrupt(code, onlyIfIdle);		// (its thread checks whether a handler still runs)
	}

	bool DragonRuntime::raiseOnWaitingCore(u8 code, bool onlyIfIdle)
	{
		if (!s_parallel)
			return false;
		const u32 count = coreCount();
		for (u32 i = 1; i < count; i++)
		{
			hw::VirtualCPU& target = core(i);
			if (target.isParked() || !target.isWaiting())
				continue;
			target.postInterrupt(code, onlyIfIdle);		// (its thread wakes: wake_core)
			return true;
		}
		return false;
	}

	void DragonRuntime::raiseInterruptEverywhere(u8 code, bool onlyIfIdle)
	{
		const u32 count = coreCount();
		for (u32 i = 0; i < count; i++)
		{
			hw::VirtualCPU& target = core(i);
			if (target.isParked())
				continue;
			if (!runs_here(target) && s_parallel)
			{
				if (!onlyIfIdle || !target.isInterruptPending(code))
					target.postInterrupt(code, onlyIfIdle);
				continue;
			}
			if (onlyIfIdle && (target.isInterruptInService(code) || target.isInterruptPending(code)))
				continue;
			if (runs_here(target))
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

	void DragonRuntime::requestReset(void)
	{
		if (!s_parallel)
		{
			resetMachine();
			return;
		}
		s_resetRequested.store(true, std::memory_order_release);
	}

	void DragonRuntime::startCore(u32 index, u32 ip, u32 sp, u32 stackSize)
	{
		if (!s_parallel || index == 0 || index > s_coreThreads.size())
		{
			vCPUControl.set(hw::VirtualCPUControl::tRegisters::KernelStackTop, sp, index);
			vCPUControl.set(hw::VirtualCPUControl::tRegisters::KernelStackSize, stackSize, index);
			core(index).start(ip, sp);
			return;
		}
		// Its own thread does it (it may be running: "started again"), and this waits, so that what
		// the caller does next (an IPI) finds it started, as with one thread.
		tCoreThread& t = *s_coreThreads[index - 1];
		std::unique_lock<std::mutex> lock(t.mutex);
		t.startRequested = true;
		t.startIP = ip;
		t.startSP = sp;
		t.startStackSize = stackSize;
		const u64 done = t.starts + 1;
		t.signaled = true;
		t.wake.notify_one();
		// (a pause, for a reset, ends the wait too: the core may be paused before it saw the request)
		t.started.wait(lock, [&](void) { return t.starts >= done || s_stopCores.load() || s_pauseCores.load(); });
	}

	void DragonRuntime::apply_start(tCoreThread& t, hw::VirtualCPU& c)
	{
		u32 ip = 0, sp = 0, stackSize = 0;
		{
			std::lock_guard<std::mutex> lock(t.mutex);
			if (!t.startRequested)
				return;
			t.startRequested = false;
			ip = t.startIP;
			sp = t.startSP;
			stackSize = t.startStackSize;
		}
		const u32 index = c.getCoreIndex();
		vCPUControl.set(hw::VirtualCPUControl::tRegisters::KernelStackTop, sp, index);
		vCPUControl.set(hw::VirtualCPUControl::tRegisters::KernelStackSize, stackSize, index);
		c.start(ip, sp);
		t.failed = false;
		std::lock_guard<std::mutex> lock(t.mutex);
		t.starts++;
		t.started.notify_all();
	}

	void DragonRuntime::signal_core(tCoreThread& t)
	{
		std::lock_guard<std::mutex> lock(t.mutex);
		t.signaled = true;
		t.wake.notify_one();
	}

	void DragonRuntime::wake_core(hw::VirtualCPU& c)
	{
		// (core 0: the main thread takes it, isWaiting() is false meanwhile)
		const u32 index = c.getCoreIndex();
		if (index == 0 || index > s_coreThreads.size())
			return;
		signal_core(*s_coreThreads[index - 1]);
	}

	void DragonRuntime::pause_cores(void)
	{
		std::unique_lock<std::mutex> lock(s_control);
		s_pauseCores.store(true, std::memory_order_release);
		lock.unlock();
		for (auto& t : s_coreThreads)
		{
			std::lock_guard<std::mutex> coreLock(t->mutex);
			t->signaled = true;
			t->wake.notify_one();
			t->started.notify_all();			// (a startCore that waits: see there)
		}
		lock.lock();
		s_controlChanged.wait(lock, [](void) { return s_pausedCores == s_coreThreads.size(); });
	}

	void DragonRuntime::resume_cores(void)
	{
		{
			std::lock_guard<std::mutex> lock(s_control);
			s_pauseCores.store(false, std::memory_order_release);
		}
		s_controlChanged.notify_all();
	}

	void DragonRuntime::core_thread(u32 index)
	{
		tCoreThread& t = *s_coreThreads[index - 1];
		hw::VirtualCPU& c = core(index);
		s_running = &c;
		data::ErrorHandler::useStack(&t.errors);
		// Its speed: the clock rate, in batches (a host thread can't sleep for one instruction).
		using clock = std::chrono::steady_clock;
		const u32 rate = s_parallelClock;
		const u32 batch = (rate == 0 ? 4096 : std::clamp<u32>(rate / 2000, 1, 4096));
		clock::time_point paceStart = clock::now();
		u64 paced = 0;
		while (!s_stopCores.load(std::memory_order_acquire))
		{
			apply_start(t, c);
			if (s_pauseCores.load(std::memory_order_acquire))
			{
				std::unique_lock<std::mutex> lock(s_control);
				s_pausedCores++;
				s_controlChanged.notify_all();
				s_controlChanged.wait(lock, [](void) { return !s_pauseCores.load() || s_stopCores.load(); });
				s_pausedCores--;
				paceStart = clock::now();
				paced = 0;
				continue;
			}
			const bool wakes = c.hasPendingInterrupt() && c.readFlag(data::Flags::InterruptsEnabled);
			if (t.failed || c.isParked() || c.isHalted() || (c.isWaiting() && !wakes) || s_resetRequested.load(std::memory_order_acquire) || isPoweredOff())
			{
				// Nothing to run: until something comes (an interrupt, a start, a pause, the end).
				std::unique_lock<std::mutex> lock(t.mutex);
				t.wake.wait_for(lock, std::chrono::milliseconds(50), [&](void) { return t.signaled || s_stopCores.load() || s_pauseCores.load(); });
				t.signaled = false;
				paceStart = clock::now();
				paced = 0;
				continue;
			}
			u32 done = 0;
			while (done < batch)
			{
				const bool ok = c.execute();
				done++;
				if (!ok || data::ErrorHandler::hasError())
				{
					// The machine stops (as with one thread): the main thread shows the errors.
					t.failed = true;
					std::lock_guard<std::mutex> lock(s_coreErrorsLock);
					for (const auto& error : t.errors)
						s_coreErrors.push_back(error);
					if (t.errors.empty())
						s_coreErrors.push_back({ data::ErrorCodes::NoError, String("Core ").add(index).add(" stopped."), 0 });
					t.errors.clear();
					s_coreFailed.store(true, std::memory_order_release);
					break;
				}
				if (c.isWaiting() || c.isHalted())
					break;
			}
			if (rate == 0)
				continue;
			paced += done;
			const auto due = paceStart + std::chrono::nanoseconds(cast<i64>(paced * 1000000000ull / rate));
			const auto now = clock::now();
			if (due > now)
				std::this_thread::sleep_until(due);
			else if (now - due > std::chrono::milliseconds(100))
			{
				// (far behind, e.g. the host was busy: from now on, not making up for it)
				paceStart = now;
				paced = 0;
			}
		}
		s_running = nullptr;
		data::ErrorHandler::useStack(nullptr);
	}

	bool DragonRuntime::startParallelCores(u32 clockRate)
	{
		if (s_parallel || !machine_config.cpu_parallel || coreCount() < 2)
			return false;
		s_parallelClock = clockRate;
		s_stopCores = false;
		s_pauseCores = false;
		s_resetRequested = false;
		s_coreFailed = false;
		s_pausedCores = 0;
		s_coreErrors.clear();
		hw::MemoryMapper::DeviceLock::enable(true);
		ram.trackDirtyPages(false);
		hw::VirtualCPU::setWakeHook(&wake_core);
		s_parallel = true;
		s_coreThreads.clear();
		for (u32 c = 1; c < coreCount(); c++)
			s_coreThreads.push_back(std::make_unique<tCoreThread>());
		for (u32 c = 1; c < coreCount(); c++)
			s_coreThreads[c - 1]->thread = std::thread(&DragonRuntime::core_thread, c);
		return true;
	}

	void DragonRuntime::stopParallelCores(void)
	{
		if (!s_parallel)
			return;
		{
			std::lock_guard<std::mutex> lock(s_control);
			s_stopCores.store(true, std::memory_order_release);
		}
		s_controlChanged.notify_all();
		for (auto& t : s_coreThreads)
		{
			signal_core(*t);
			std::lock_guard<std::mutex> lock(t->mutex);
			t->started.notify_all();
		}
		for (auto& t : s_coreThreads)
		{
			if (t->thread.joinable())
				t->thread.join();
		}
		s_coreThreads.clear();
		s_parallel = false;
		hw::VirtualCPU::setWakeHook(nullptr);
		ram.trackDirtyPages(!vGraphicsInterface.gpu().threaded());
		hw::MemoryMapper::DeviceLock::enable(false);
	}

	void DragonRuntime::startGPUThread(void)
	{
		auto& gpu = vGraphicsInterface.gpu();
		if (!machine_config.gpu_thread || !gpu.enabled() || gpu.threaded())
			return;
		ram.trackDirtyPages(false);
		gpu.startThread();		// (the GPU's commands don't hold up the core that sends them)
	}

	void DragonRuntime::stopGPUThread(void)
	{
		auto& gpu = vGraphicsInterface.gpu();
		if (!gpu.threaded())
			return;
		gpu.stopThread();
		ram.trackDirtyPages(!s_parallel);
	}

	void DragonRuntime::shutdownMachine(void)
	{
		stopParallelCores();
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
		hw::bytes::load_file(filePath, code);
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
