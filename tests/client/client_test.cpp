// client_test — tests for the client's model (src/client): machine files, the machines' folder, locks.
// Run: ./bin/client_test   (exit code 0: all passed; it works in a folder of its own in the temporary one)

#include "../../src/client/MachineLibrary.hpp"
#include "../../src/client/ChildProcess.hpp"
#include "../../src/runtime/MachineLock.hpp"
#include <SDL3/SDL.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

using namespace dragon;
namespace fs = std::filesystem;

static int g_checks = 0, g_failures = 0;
#define CHECK(condition) do { g_checks++; if (!(condition)) { g_failures++; std::printf("%s:%d: FAILED: %s\n", __FILE__, __LINE__, #condition); } } while (0)

static std::string read(const fs::path& path)
{
	std::ifstream file(path, std::ios::binary);
	std::ostringstream content;
	content << file.rdbuf();
	return content.str();
}

static void write(const fs::path& path, const std::string& content)
{
	std::ofstream(path, std::ios::binary) << content;
}

static void test_machine_file(const fs::path& folder)
{
	write(folder / "cmos.dr", std::string(128, '\0'));
	write(folder / "disk.drd", std::string(4096, '\0'));
	write(folder / "bios.bin", "x");
	const fs::path path = folder / "m.dvm";
	const std::string original = "{\n\t// A comment\n\t\"bios\": \"bios.bin\",\n\t\"cmos\": \"cmos.dr\",\n\t\"memory\": { \"size_kb\": 65536 },\n\t\"disks\": [ { \"file\": \"disk.drd\" } ]\n}\n";
	write(path, original);
	String error = "";
	MachineFile file;
	CHECK(file.load(path.string(), error));
	CHECK(file.hasComments());
	CHECK(file.settings.cmos == "cmos.dr" && file.settings.memoryKB == 65536 && file.settings.disks.size() == 1 && file.settings.network == "off");
	CHECK(file.check().empty());

	// Nothing changed: the defaults aren't added, the order stays, the original is kept once.
	CHECK(file.save(error));
	CHECK(read(path) == "{\n\t\"bios\": \"bios.bin\",\n\t\"cmos\": \"cmos.dr\",\n\t\"memory\": {\n\t\t\"size_kb\": 65536\n\t},\n\t\"disks\": [\n\t\t{\n\t\t\t\"file\": \"disk.drd\"\n\t\t}\n\t]\n}\n");
	CHECK(read(folder / "m.dvm.bak") == original);
	CHECK(!file.hasComments());

	// Every setting, there and back.
	auto& s = file.settings;
	s.name = "Mia \"macchina\" è qui";
	s.extmov = s.extfpu = true;
	s.clockRate = 5000000;
	s.debugClockRate = 1000;
	s.fixedClock = false;
	s.parallel = false;
	s.memoryKB = 245696;
	s.disks.push_back({ "disk.drd", true });
	s.diskBlockSize = 4096;
	s.columns = 120;
	s.rows = 40;
	s.redrawRate = 60;
	s.palette = 1;
	s.foreground = ostd::Color(1, 2, 3, 4);
	s.background = ostd::Color(250, 251, 252, 253);
	s.crt = s.bloom = true;
	s.gpuEnabled = false;
	s.gpuWidth = 800;
	s.gpuHeight = 600;
	s.gpuThread = false;
	s.gpuShaderThreads = 3;
	s.serial = "midi";
	s.serialDevice = "A device";
	s.network = "folder";
	s.networkFolder = ".";
	s.networkAllow = { "*.example.org", "10.0.0.0/8" };
	s.keyboard = "macos";
	s.clipboardShared = true;
	s.sharedFolder = ".";
	s.sharedFolderWritable = true;
	s.hostServices = { "dsc", "my-tool" };
	s.hostFlashBios = true;
	const tMachineSettings wanted = s;
	CHECK(file.save(error));
	MachineFile again;
	CHECK(again.load(path.string(), error));
	const auto& r = again.settings;
	CHECK(r.name == wanted.name && r.bios == wanted.bios && r.cmos == wanted.cmos);
	CHECK(r.extmov && !r.extalu && r.extfpu && r.clockRate == 5000000 && r.debugClockRate == 1000 && !r.fixedClock && !r.parallel);
	CHECK(r.memoryKB == 245696 && r.disks == wanted.disks && r.diskBlockSize == 4096);
	CHECK(r.columns == 120 && r.rows == 40 && r.redrawRate == 60 && r.palette == 1 && r.crt && r.bloom);
	CHECK(!r.gpuEnabled && r.gpuWidth == 800 && r.gpuHeight == 600 && !r.gpuThread && r.gpuShaderThreads == 3);
	CHECK(r.foreground.r == 1 && r.foreground.g == 2 && r.foreground.b == 3 && r.foreground.a == 4 && r.background.a == 253);
	CHECK(r.serial == "midi" && r.serialDevice == "A device" && r.network == "folder" && r.networkFolder == "." && r.networkAllow == wanted.networkAllow);
	CHECK(r.keyboard == "macos");
	CHECK(r.clipboardShared && r.sharedFolder == "." && r.sharedFolderWritable && r.hostServices == wanted.hostServices && r.hostFlashBios);
	// What the runtime makes of it.
	const tMachineConfig config = MachineConfigLoader::loadConfig(path.string());
	CHECK(config.isValid() && config.problems.empty());
	CHECK(config.name == wanted.name && config.cpu_extensions.size() == 2 && config.vdisk_paths.size() == 2 && config.vdisk_read_only.count(1) == 1 && config.ram_size_kb == 245696 && !config.cpu_parallel);
	CHECK(config.macos_keyboard);
	CHECK(config.host_services.size() == 2 && config.host_services[1] == "my-tool" && config.host_flash_bios && config.bios_own);
	CHECK(!config.gpu_enabled && config.gpu_width == 800 && config.gpu_height == 600 && !config.gpu_thread && config.gpu_shader_threads == 3);

	// Back to nothing: what is gone is gone from the file.
	again.settings = tMachineSettings();
	again.settings.cmos = "cmos.dr";
	again.settings.bios = "bios.bin";
	again.settings.disks = { { "disk.drd", false } };
	CHECK(again.save(error));
	CHECK(read(path).find("shared_folder") == std::string::npos && read(path).find("allow") == std::string::npos && read(path).find("\"name\"") == std::string::npos);
	CHECK(read(path).find("host_call") == std::string::npos);

	// Wrong settings: refused, the file stays.
	const std::string before = read(path);
	again.settings.memoryKB = 5;
	CHECK(!again.save(error) && error.contains("memory.size_kb"));
	again.settings.memoryKB = 65536;
	again.settings.name = std::string("\xff\xfe");
	CHECK(!again.save(error));
	CHECK(read(path) == before);
	again.settings.name = "";
	again.settings.hostServices = { "../dsc" };
	CHECK(!again.save(error) && error.contains("host_call"));
	CHECK(read(path) == before);
	again.settings.hostServices.clear();
	again.settings.gpuWidth = 2000;
	CHECK(!again.save(error) && error.contains("display.gpu.width"));
	CHECK(read(path) == before);
	again.settings.gpuWidth = 640;

	// Names this version doesn't know stay.
	write(path, "{ \"cmos\": \"cmos.dr\", \"bios\": \"bios.bin\", \"future\": { \"a\": [ 1 ] }, \"disks\": [ { \"file\": \"disk.drd\" } ] }");
	CHECK(file.load(path.string(), error) && file.save(error));
	CHECK(read(path).find("\"future\"") != std::string::npos);

	// Paths.
	CHECK(file.toStored((folder / "disk.drd").string()) == "disk.drd");
	CHECK(file.toStored((folder / ".." / "other.drd").string()) != "../other.drd");
	CHECK(file.resolve("disk.drd") == String((folder / "disk.drd").generic_string()));
	CHECK(!file.load((folder / "nothing.dvm").string(), error));
	write(path, "{ oops");
	CHECK(!file.load(path.string(), error));
}

static void test_library(const fs::path& folder)
{
	MachineLibrary library;
	library.load();
	String error = "";
	const fs::path machines = folder / "Machines";
	CHECK(library.setFolder(machines.string(), error));
	CHECK(library.getMachines().empty());
	tNewMachine info;
	info.name = "One";
	info.diskSize = 1 << 20;
	const String one = library.create(info, error);
	CHECK(error == "" && one == String((machines / "One" / "One.dvm").generic_string()));
	CHECK(fs::file_size(machines / "One" / "disk.drd") == 1 << 20 && fs::file_size(machines / "One" / "cmos.dr") == 128);
	CHECK(library.getMachines().size() == 1 && library.find(one) != nullptr && library.find(one)->own);
	CHECK(library.create(info, error) == "" && error != "");		// the name is taken
	for (const char* name : { "", ".", "..", "a/b", "a\\b", "a:b", " a", "a ", ".hidden" })
		CHECK(library.checkName(name) != "");
	// A failed one leaves nothing.
	info.name = "Two";
	info.disk = tNewMachine::eDisk::Copy;
	info.diskFile = (folder / "nothing.drd").string();
	error = "";
	CHECK(library.create(info, error) == "" && error != "" && !fs::exists(machines / "Two"));
	write(folder / "image.drd", std::string(5000, 'i'));
	fs::permissions(folder / "image.drd", fs::perms::owner_read);
	info.diskFile = (folder / "image.drd").string();
	error = "";
	const String two = library.create(info, error);
	CHECK(two != "" && read(machines / "Two" / "disk.drd") == std::string(5000, 'i'));
	CHECK((fs::status(machines / "Two" / "disk.drd").permissions() & fs::perms::owner_write) != fs::perms::none);
	info.name = "Three";
	info.disk = tNewMachine::eDisk::Existing;
	const String three = library.create(info, error);
	CHECK(three != "" && library.find(three)->file.settings.disks[0].file == String((folder / "image.drd").generic_string()));

	// A clone has its own disk; a disk from elsewhere isn't deleted with the machine.
	write(machines / "One" / "disk.drd", "content");
	const String clone = library.clone(*library.find(one), "One bis", error);
	CHECK(clone != "" && read(machines / "One bis" / "disk.drd") == "content" && library.find(clone)->getName() == "One bis");
	CHECK(library.getMachines().size() == 4);
	write(machines / "Three" / "mine.txt", "keep");
	CHECK(library.erase(*library.find(three), error));
	CHECK(fs::exists(folder / "image.drd") && fs::exists(machines / "Three" / "mine.txt") && !fs::exists(machines / "Three" / "Three.dvm"));
	CHECK(library.erase(*library.find(two), error) && !fs::exists(machines / "Two"));

	// One from elsewhere: remembered, forgotten, never deleted.
	CHECK(library.add((machines / "One" / "One.dvm").string(), error) && library.getMachines().size() == 2);
	fs::create_directories(folder / "Elsewhere");
	fs::copy_file(machines / "One" / "One.dvm", folder / "Elsewhere" / "e.dvm");
	CHECK(library.add((folder / "Elsewhere" / "e.dvm").string(), error) && library.getMachines().size() == 3);
	MachineLibrary second;
	second.load();
	CHECK(second.getFolder() == library.getFolder() && second.getMachines().size() == 3);
	const auto elsewhere = second.find((folder / "Elsewhere" / "e.dvm").generic_string());
	CHECK(elsewhere != nullptr && !elsewhere->own && !elsewhere->canStart() && !elsewhere->problems.empty());
	if (elsewhere != nullptr)
	{
		CHECK(!second.erase(*elsewhere, error));
		second.forget(elsewhere->path);
	}
	CHECK(second.getMachines().size() == 2 && fs::exists(folder / "Elsewhere" / "e.dvm"));

	// A running one.
	error = "";
	MachineLock lock, other;
	CHECK(lock.acquire(one) && lock.acquire(one) && !other.acquire(one));
	CHECK(second.refresh() && second.find(one)->running && !second.find(one)->canStart());
	CHECK(!second.erase(*second.find(one), error) && fs::exists(one.cpp_str()));
	CHECK(second.clone(*second.find(one), "Copy", error) == "");
	lock.release();
	CHECK(second.refresh() && !second.find(one)->running && !second.refresh());
}

static void test_process(const fs::path& folder)
{
	String error = "";
	ChildProcess missing;
	CHECK(!missing.start("no_such_program", {}, "", error) && error != "");
	auto l_wait = [](ChildProcess& process) {
		String output = "";
		for (int i = 0; i < 500 && process.isRunning(); i++)
		{
			output.add(process.read());
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}
		return output.add(process.read());
	};
	ChildProcess tools;
	CHECK(tools.start("dtools", { "new-vdisk", (folder / "a name.drd").string(), "4096" }, "", error));
	CHECK(l_wait(tools) != "" && tools.getExitCode() == 0 && fs::exists(folder / "a name.drd"));
	ChildProcess logged;
	CHECK(logged.start("dtools", { "read-dpt", (folder / "nothing").string() }, (folder / "log").string(), error));
	CHECK(l_wait(logged) == "" && logged.getExitCode() != 0 && !read(folder / "log").empty());
}

int main(void)
{
	const fs::path folder = fs::weakly_canonical(fs::temp_directory_path()) / ("dragon_client_test_" + std::to_string(SDL_GetPerformanceCounter()));
	fs::create_directories(folder / "file");
	fs::create_directories(folder / "home");
	// (The preferences too: not the user's.)
	SDL_setenv_unsafe("XDG_DATA_HOME", (folder / "home").string().c_str(), 1);
	SDL_setenv_unsafe("HOME", (folder / "home").string().c_str(), 1);
	SDL_setenv_unsafe("APPDATA", (folder / "home").string().c_str(), 1);
	test_machine_file(folder / "file");
	char* preferences = SDL_GetPrefPath(nullptr, "DragonVM");
	const bool isolated = preferences != nullptr && std::string(preferences).find("dragon_client_test_") != std::string::npos;
	SDL_free(preferences);
	if (isolated)
		test_library(folder);
	else
		std::printf("client_test: the library's tests skipped (the preferences can't be moved on this system)\n");
	test_process(folder);
	fs::remove_all(folder);
	if (g_failures == 0)
		std::printf("client_test: all %d checks passed\n", g_checks);
	else
		std::printf("client_test: %d of %d checks FAILED\n", g_failures, g_checks);
	return g_failures == 0 ? 0 : 1;
}
