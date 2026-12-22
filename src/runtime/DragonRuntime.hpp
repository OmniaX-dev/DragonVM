#pragma once

#include <ostd/io/IOHandlers.hpp>

#include "../hardware/VirtualCPU.hpp"
#include "../hardware/MemoryMapper.hpp"
#include "../hardware/VirtualRAM.hpp"
#include "../hardware/VirtualIODevices.hpp"
#include "../hardware/SerialPort.hpp"
#include "../hardware/NetworkCard.hpp"
#include "../hardware/CryptoDevice.hpp"
#include "../hardware/ClipboardDevice.hpp"
#include "../hardware/HostCall.hpp"
#include "../hardware/SharedFolder.hpp"
#include "../hardware/VirtualHardDrive.hpp"
#include "../hardware/VirtualDisplay.hpp"

#include "../tools/GlobalData.hpp"

#include "ConfigLoader.hpp"
#include "MachineLock.hpp"

namespace dragon
{
	class DragonRuntime
	{
		public: class SignalListener : public ostd::Object
		{
			public:
				inline SignalListener(void) {  }
				void init(void);
				void handleSignal(ostd::Signal& signal) override;

			public:
				inline static const i32 Signal_HardwareInterruptOccurred = ostd::SignalHandler::newCustomSignal(8129);
		};
		public: struct tCommandLineArgs
		{
			String machine_config_path = "";
			bool verbose_load = false;
			bool force_load = false;
			String force_load_file = "";
			u32 force_load_mem_offset = 0x00;
		};
		public: struct tRuntimeInitInfo
		{
			String configFilePath;
			bool verboseLoad { false };
			bool debugModeEnabled { false };
			bool shareClipboard { true };	// the machine config's "clipboard.shared" (false: never the host's)
			bool shareFolder { true };		// the machine config's "shared_folder" (false: only the one below)
			String sharedFolder { "" };		// instead of the machine config's
			bool sharedFolderWritable { false };
			bool bindSerial { true };		// the machine config's "serial" (false: nothing on the serial port)
			bool lockFiles { true };		// the machine can't run twice, the client sees that it runs (false: tests, many at once)
			String network { "" };			// instead of the machine config's "network" (empty: the config's)
			String cpu { "" };				// "<model>[:<cores>]": instead of the config's cpu.model and cpu.cores (empty: the config's)
		};
		public:
			static void processErrors(void);
			static std::vector<data::ErrorHandler::tError> getErrorList(void);
			static i32 loadArguments(int argc, char** argv, tCommandLineArgs& args);
			static i32 initMachine(const tRuntimeInitInfo& info);
			static void shutdownMachine(void);
			static void forceLoad(const String& filePath, u32 loadAddress);
			// Restarts the machine, as the reset line of a real one: the CPU, the RAM, the
			// interrupt vector, the video card, the keyboard and the disk interface go back to
			// their power-on state; the BIOS, the CMOS (but its system signals) and the disks
			// keep their contents. Requested by the Reboot system signal (CMOS), checked before
			// every instruction.
			static void resetMachine(void);
			// Incremented by every resetMachine(): lets the views (the window's display) notice.
			inline static u32 getResetCount(void) { return s_resetCount; }
			// The CMOS MachineFlags' EscapeQuits: whether ESC closes the window (the windows' handleSignal).
			inline static bool escapeQuits(void) { return ((cast<u8>(vCMOS.read8(data::CMOSRegisters::MachineFlags)) >> data::MachineFlags::EscapeQuits) & 1) != 0; }

			// A clock rate for people: "850 Hz", "12.3 kHz", "280.4 kHz", "4.02 MHz", "1.20 GHz" (the
			// unit chosen by the size; 2 decimals under 10, 1 above).
			static String formatFrequency(f64 hz);

			inline static bool hasError(void) { return data::ErrorHandler::hasError(); }

			// ---- The cores ----
			// cpu is core 0, the one that starts; a dragon2 can have more (cpu.cores), parked
			// until a core starts them (CPU control StartCore).
			inline static u32 coreCount(void) { return 1 + cast<u32>(s_extraCores.size()); }
			inline static hw::VirtualCPU& core(u32 index) { return (index == 0 || index > s_extraCores.size() ? cpu : *s_extraCores[index - 1]); }
			// The core whose instruction runs now: the devices ask it (supervisor mode, its CPU
			// control registers, its core-local page). Between instructions: core 0.
			inline static hw::VirtualCPU& running(void) { return (s_running != nullptr ? *s_running : cpu); }
			// The core the debugger shows (and its views read).
			inline static hw::VirtualCPU& viewed(void) { return core(s_viewedCore); }
			inline static u32 viewedCore(void) { return s_viewedCore; }
			inline static void setViewedCore(u32 index) { s_viewedCore = (index < coreCount() ? index : 0); }
			// One cycle: an instruction of every core that isn't idle (parked, halted, or waiting
			// for an interrupt), from core 0 on. False when one of them failed (as cpu.execute()).
			static bool cycle(void);
			// No core will run an instruction again: every one is halted or parked, or waits with
			// interrupts disabled.
			static bool isHalted(void);
			// Every core that isn't parked waits for an interrupt (the runtime can sleep a little).
			static bool isWaiting(void);
			// A device's interrupt, for core 0 (keyboard, disk, VSync): taken now between two
			// instructions, before core 0's next one while another core runs. Unless it's in
			// service already (when onlyIfIdle: the timer's and VSync's rule).
			static void raiseInterrupt(u8 code, bool onlyIfIdle = false);
			// The same for every core that runs (the timer: each core has its tick).
			static void raiseInterruptEverywhere(u8 code, bool onlyIfIdle = true);
			// Where the runtime prints (loading info, errors): the terminal by default; the
			// debugger sends it to its console.
			inline static ostd::OutputHandlerBase& output(void) { return *s_output; }
			inline static void setOutputHandler(ostd::OutputHandlerBase& handler) { s_output = &handler; }
			inline static void resetOutputHandler(void) { s_output = &out; }

		private:
			static void __print_application_help(void);
			inline static u32 s_resetCount { 0 };
			inline static MachineLock s_lock;
			inline static std::vector<std::unique_ptr<data::CPUExtension>> s_extensions;		// (the CPU points at them)
			inline static std::vector<std::unique_ptr<hw::VirtualCPU>> s_extraCores;		// cores 1, 2, ...
			inline static hw::VirtualCPU* s_running { nullptr };
			inline static u32 s_viewedCore { 0 };

		public:
			inline static ostd::ConsoleOutputHandler out;
			inline static ostd::OutputHandlerBase* s_output { &out };

			inline static hw::MemoryMapper memMap;
			inline static hw::VirtualCPU cpu { memMap };
			inline static hw::VirtualRAM ram;
			inline static hw::InterruptVector intVec;
			inline static hw::VirtualBIOS vBIOS;
			inline static hw::interface::CMOS vCMOS;
			inline static hw::VirtualKeyboard vKeyboard;
			inline static hw::VirtualTimer vTimer;
			inline static hw::VirtualRandom vRandom;
			inline static hw::VirtualCPUControl vCPUControl;
			inline static hw::CoreLocalPage vCoreLocal;
			inline static hw::VirtualMouse vMouse;
			inline static hw::interface::Disk vDiskInterface { memMap, cpu };
			inline static hw::interface::Graphics vGraphicsInterface;
			inline static hw::interface::SerialPort vSerialInterface;
			inline static hw::interface::NetworkCard vNetworkCard { memMap };
			inline static hw::interface::CryptoDevice vCryptoDevice { memMap };
			inline static hw::interface::ClipboardDevice vClipboardDevice { memMap };
			inline static hw::interface::SharedFolder vSharedFolder { memMap };
			inline static hw::interface::HostCall vHostCall { memMap };

			inline static std::unordered_map<i32, hw::VirtualHardDrive> vDisks;

			inline static tMachineConfig machine_config;

		private:
			inline static SignalListener s_signalListener;

		public:
			inline static const i32 RETURN_VAL_CLOSE_DEBUGGER = 128;
			inline static const i32 RETURN_VAL_CLOSE_RUNTIME = 256;
			inline static const i32 RETURN_VAL_INVALID_MACHINE_CONFIG = 1;
			inline static const i32 RETURN_VAL_NO_DISK = 2;
			inline static const i32 RETURN_VAL_TOO_FEW_ARGUMENTS = 3;
			inline static const i32 RETURN_VAL_MISSING_PARAM = 4;
			inline static const i32 RETURN_VAL_PARAMETER_NOT_NUMERIC = 5;
			inline static const i32 RETURN_VAL_ALREADY_RUNNING = 6;
			inline static const i32 RETURN_VAL_EXIT_SUCCESS = 0;

		friend class SignalListener;
	};
}
