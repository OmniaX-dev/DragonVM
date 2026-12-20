#include "ClientWindow.hpp"
#include "../gui/Theme.hpp"
#include "../runtime/MachineLock.hpp"
#include "../tools/SDLInclude.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>

namespace dragon
{
	using namespace ogfx::gui;
	using namespace client_ui;
	namespace fs = std::filesystem;

	namespace
	{
		enum eCommand : i32 { CmdNew = 1, CmdOpen, CmdFolder, CmdQuit, CmdStart, CmdDebug, CmdPowerOff, CmdSettings, CmdClone, CmdShowFolder, CmdLog, CmdDelete, CmdDisks, CmdCMOS, CmdPackages, CmdAbout };

		String read_text(const String& path)
		{
			std::ifstream file(path.cpp_str(), std::ios::binary);
			std::ostringstream content;
			content << file.rdbuf();
			return content.str();
		}

		// A path as a "file://" address.
		String file_url(const String& path)
		{
			std::string url = "file://";
			const std::string& value = path.cpp_str();
			if (!value.empty() && value[0] != '/')	// (C:/...)
				url += '/';
			for (const char c : value)
			{
				const u8 byte = cast<u8>(c);
				if (std::isalnum(byte) || std::strchr("/-_.~:", c) != nullptr)
					url += c;
				else
				{
					char code[4];
					std::snprintf(code, sizeof(code), "%%%02X", cast<u32>(byte));
					url += code;
				}
			}
			return url;
		}
	}

	void ClientWindow::onInitialize(void)
	{
		loadTheme(m_theme, "res/debugger_theme.oss", true, getDefaultStylesheetVariableList());
		loadTheme(m_theme, "res/client_theme.oss", false, getDefaultStylesheetVariableList());
		setTheme(m_theme);
		setClearColor(BackgroundColor);
		m_library.load();
		build_menu();
		showMenuBar();		// (once: in a desktop with a global menu the framework hides it after this)
		build_layout();
		m_confirm.build();
		m_text.build();
		m_settings.build();
		m_settings.setSavedCallback([this](const String& path) {
			m_library.refresh();
			refresh();
			set_status("Settings saved.", GreenColor);
		});
		m_newMachine.build();
		m_newMachine.setCreatedCallback([this](const String& path) {
			refresh();
			m_list.select(path);
			set_status(String("Made ").add(path), GreenColor);
		});
		m_repositories.build();
		m_disks.build();
		m_cmos.build();
		m_rootWidget.reloadTheme(true);
		refresh();
		if (!m_library.getMachines().empty())
			m_list.select(m_library.getMachines()[0]->path);
		machine_changed();
		getFocusManager().requestFocus(m_list);
	}

	ContextMenu::Entry ClientWindow::command(const String& text, i32 id, bool enabled) const
	{
		ContextMenu::Entry entry(text, id);
		entry.enabled = enabled;
		return entry;
	}

	stdvec<ContextMenu::Entry> ClientWindow::machine_entries(void) const
	{
		const auto machine = selected();
		const bool any = machine != nullptr, running = any && machine->running;
		return {
			command("Start", CmdStart, any && machine->canStart()), command("Start in the debugger", CmdDebug, any && machine->canStart()), command("Power off", CmdPowerOff, running), disk_ui::menuSeparator(),
			command("Settings...", CmdSettings, any && !running), command("Clone...", CmdClone, any && !running && machine->error == ""), command("Show its folder", CmdShowFolder, any), command("Show the last run's log", CmdLog, any), disk_ui::menuSeparator(),
			command(any && !machine->own ? "Remove from the list..." : "Delete...", CmdDelete, any && !running) };
	}

	// Replacing the menus closes the one that's open: only when they change, and not while one is.
	void ClientWindow::update_menu(void)
	{
		if (isContextMenuVisible())
			return;
		std::string state;
		for (const auto& entry : machine_entries())
			state += entry.text.cpp_str() + (entry.enabled ? "+" : "-");
		if (state == m_menuState)
			return;
		m_menuState = state;
		build_menu();
	}

	void ClientWindow::build_menu(void)
	{
		ContextMenu::Instance file, machines, tools, help;
		file.entries = { command("New machine...", CmdNew), command("Open a machine file...", CmdOpen), command("Machines' folder...", CmdFolder), disk_ui::menuSeparator(), command("Quit", CmdQuit) };
		machines.entries = machine_entries();
		tools.entries = { command("Disks and partitions", CmdDisks), command("CMOS editor", CmdCMOS), command("Package repositories", CmdPackages) };
		help.entries = { command("About DragonVM", CmdAbout) };
		MenuBar& bar = getMenuBar();
		bar.clearMenus();
		for (auto [label, menu] : { std::pair { "File", &file }, { "Machine", &machines }, { "Tools", &tools }, { "Help", &help } })
		{
			menu->onActivate = [this](const ContextMenu::Entry& entry) { run_command(entry.id); };
			bar.addMenu(label, *menu);
		}
	}

	void ClientWindow::build_layout(void)
	{
		addWidget(m_bar);
		disk_ui::place(m_bar, 0, 0, 1, 0, 0, 0, 0, 74);
		f32 x = 8;
		auto l_action = [&](ActionButton& button, eIcon icon, const String& text, const String& tooltip, i32 id, const Color& color = TextColor) {
			addWidget(button);
			disk_ui::place(button, 0, 0, 0, 0, x, 6, x + 80, 68);
			button.setup(icon, text, tooltip, [this, id](void) { run_command(id); }, color);
			x += 84;
		};
		l_action(m_newButton, eIcon::New, "New", "Makes a machine", CmdNew);
		l_action(m_openButton, eIcon::Open, "Open", "Adds the machine file (.dvm) of a machine you have", CmdOpen);
		x += 18;
		l_action(m_startButton, eIcon::Start, "Start", "Starts the machine in its own window", CmdStart, GreenColor);
		l_action(m_debugButton, eIcon::Debug, "Debug", "Starts the machine in the debugger", CmdDebug);
		l_action(m_settingsButton, eIcon::Settings, "Settings", "Everything the machine is made of", CmdSettings);
		x += 18;
		l_action(m_disksButton, eIcon::Disk, "Disks", "Disk images: their bytes, partitions and files", CmdDisks);
		l_action(m_cmosButton, eIcon::Chip, "CMOS", "The settings in a CMOS file", CmdCMOS);
		l_action(m_packagesButton, eIcon::Package, "Packages", "The repositories of DragonOS's package manager", CmdPackages);

		addWidget(m_list);
		disk_ui::place(m_list, 0, 0, 0, 1, 0, 74, 290, -28);
		m_list.setSelectCallback([this](void) { machine_changed(); });
		m_list.setActivateCallback([this](void) { start_machine(false); });
		m_list.setMenuCallback([this](const Vec2& position) { show_menu(position); });
		addWidget(m_details);
		disk_ui::place(m_details, 0, 0, 1, 1, 290, 74, 0, -28);
		disk_ui::setTabOrder({ &m_newButton, &m_openButton, &m_startButton, &m_debugButton, &m_settingsButton, &m_disksButton, &m_cmosButton, &m_packagesButton, &m_list });
		m_keyboard.setEscapeClosesSubWindows(true);
		m_details.setCardCallback([this](eSettingsPage page) { open_settings(page); });
		addWidget(m_statusBar);
		disk_ui::place(m_statusBar, 0, 1, 1, 1, 0, -28, 0, 0);
		addWidget(m_status);
		disk_ui::place(m_status, 0, 1, 1, 1, 12, -23, -12, -2);
	}

	std::shared_ptr<tMachine> ClientWindow::selected(void) const
	{
		return m_library.find(m_list.getSelected());
	}

	void ClientWindow::refresh(void)
	{
		m_list.setMachines(m_library.getMachines());
		if (selected() == nullptr)
			m_list.select(m_library.getMachines().empty() ? String("") : m_library.getMachines()[0]->path);
		machine_changed();
	}

	void ClientWindow::machine_changed(void)
	{
		const auto machine = selected();
		m_details.setMachine(machine.get());
		const bool running = machine != nullptr && machine->running;
		if (running)
			m_startButton.setIcon(eIcon::PowerOff, "Power off", RedColor);
		else
			m_startButton.setIcon(eIcon::Start, "Start", GreenColor);
		m_startButton.setTooltipText(running ? "Turns the machine off" : "Starts the machine in its own window");
		m_startButton.enable(machine != nullptr && (running || machine->canStart()));
		m_debugButton.enable(machine != nullptr && machine->canStart());
		m_settingsButton.enable(machine != nullptr && !running && machine->error == "");
		update_menu();
	}

	void ClientWindow::set_status(const String& text, const Color& color)
	{
		m_status.setMessage(text, color);
	}

	void ClientWindow::handleSignal(ostd::Signal& signal)
	{
		if (!m_keyboard.filter(*this, signal))
			Window::handleSignal(signal);
	}

	void ClientWindow::onUpdate(f64 delta)
	{
		update_menu();
		m_timer += delta;
		if (m_timer < 0.5)
			return;
		m_timer = 0;
		watch_processes();
		if (m_library.refresh())
			refresh();
		m_disks.syncWithMachine();
		m_cmos.syncWithMachine();
	}

	void ClientWindow::run_command(i32 id)
	{
		const auto machine = selected();
		switch (id)
		{
			case CmdNew: m_newMachine.openNew(); break;
			case CmdOpen: open_machine_file(); break;
			case CmdFolder: choose_folder(); break;
			case CmdQuit: close(); break;
			case CmdStart:
				if (machine != nullptr && machine->running)
					power_off();
				else
					start_machine(false);
				break;
			case CmdDebug: start_machine(true); break;
			case CmdPowerOff: power_off(); break;
			case CmdSettings: open_settings(eSettingsPage::General); break;
			case CmdClone: clone_machine(); break;
			case CmdShowFolder: show_folder(); break;
			case CmdLog: show_log(); break;
			case CmdDelete: delete_machine(); break;
			case CmdDisks: open_disks(); break;
			case CmdCMOS: open_cmos(); break;
			case CmdPackages: m_repositories.show(); break;
			case CmdAbout:
				messageBox("About DragonVM", String("DragonVM ").add(VERSION_STR).add("\n\nA virtual machine, its assembler and its compiler (DScript),\nand the system that runs on it: DragonOS.\n\nMachines' folder: ").add(m_library.getFolder()));
				break;
			default: break;
		}
	}

	void ClientWindow::show_menu(const Vec2& position)
	{
		ContextMenu::Instance menu;
		menu.entries = machine_entries();
		menu.onActivate = [this](const ContextMenu::Entry& entry) { run_command(entry.id); };
		showContextMenu(menu, position);
	}

	//Machines
	bool ClientWindow::openMachine(const String& path)
	{
		String error = "";
		if (!m_library.add(path, error))
		{
			messageBox("Open a machine", error);
			return false;
		}
		refresh();
		for (const auto& machine : m_library.getMachines())
		{
			std::error_code ec;
			if (fs::equivalent(machine->path.cpp_str(), path.cpp_str(), ec))
				m_list.select(machine->path);
		}
		return true;
	}

	void ClientWindow::open_machine_file(void)
	{
		const String path = showOpenFileDialog({ { "Machine files", { "dvm" } }, { "All files", { "*" } } });
		if (path != "")
			openMachine(path);
	}

	void ClientWindow::choose_folder(void)
	{
		m_confirm.askText("Machines' folder", "The folder where the machines are: each one has a folder of its own in it. (The machines that exist aren't moved.)", m_library.getFolder(), "Change",
			[](const String& folder) {
				const fs::path path(folder.cpp_str());
				std::error_code ec;
				if (!path.is_absolute())
					return String("It must be a full path.");
				return fs::exists(path, ec) && !fs::is_directory(path, ec) ? String("That is a file.") : String("");
			},
			[this](const String& folder) {
				String error = "";
				if (!m_library.setFolder(folder, error))
					messageBox("Machines' folder", error);
				refresh();
			});
	}

	void ClientWindow::start_machine(bool debug)
	{
		const auto machine = selected();
		if (machine == nullptr || !machine->canStart())
			return;
		// What the tools have open of it must be on the disk before the machine reads it.
		tStarted started;
		started.process = std::make_unique<ChildProcess>();
		String error = "";
		const String program = debug ? "ddb" : "dvm";
		if (!started.process->start(program, { machine->path }, String(machine->path).add(".log"), error))
		{
			messageBox("Start", error);
			return;
		}
		m_started[machine->path.cpp_str()] = std::move(started);
		set_status(String(machine->getName()).add(debug ? " started in the debugger." : " started: it goes on when this window is closed."), GreenColor);
		m_timer = 0;
	}

	void ClientWindow::watch_processes(void)
	{
		for (auto it = m_started.begin(); it != m_started.end();)
		{
			if (it->second.process->isRunning())
			{
				++it;
				continue;
			}
			const i32 code = it->second.process->getExitCode();
			const bool failed = code != 0 && !it->second.stopping;
			const String path = it->first;
			it = m_started.erase(it);
			const auto machine = m_library.find(path);
			const String name = machine == nullptr ? path : machine->getName();
			if (failed)
			{
				const String log = read_text(String(path).add(".log"));
				m_text.show(String(name).add(code < 0 ? ": it stopped by an error" : ": it didn't start"), log.new_trim() == "" ? String("It ended with code ").add(code).add(" and printed nothing.") : log, true);
				set_status(String(name).add(" ended with an error."), RedColor);
			}
			else
				set_status(String(name).add(" is off."));
		}
	}

	void ClientWindow::power_off(void)
	{
		const auto machine = selected();
		if (machine == nullptr || !machine->running)
			return;
		if (m_started.count(machine->path.cpp_str()) == 0)
		{
			messageBox("Power off", "This machine wasn't started by this window:\nclose its own window to turn it off.");
			return;
		}
		const String path = machine->path;
		m_confirm.ask("Power off", String("Turn ").add(machine->getName()).add(" off now? What its programs haven't written to the disk is lost: shutting the system down from inside is better."), "Power off", true, [this, path](const String&) {
			if (const auto it = m_started.find(path.cpp_str()); it != m_started.end())
			{
				it->second.stopping = true;
				it->second.process->stop();
			}
		});
	}

	void ClientWindow::open_settings(eSettingsPage page)
	{
		const auto machine = selected();
		if (machine != nullptr)
			m_settings.openFor(machine->path, page);
	}

	void ClientWindow::clone_machine(void)
	{
		const auto machine = selected();
		if (machine == nullptr)
			return;
		const String path = machine->path;
		String name = String(machine->getName()).add(" copy");
		for (i32 i = 2; m_library.checkName(name) != "" && i < 1000; i++)
			name = String(machine->getName()).add(" copy ").add(i);
		m_confirm.askText("Clone", String("A copy of ").add(machine->getName()).add(" with its own disks (the read only ones are shared). Its name:"), name, "Clone",
			[this](const String& text) { return m_library.checkName(text); },
			[this, path](const String& text) {
				const auto source = m_library.find(path);
				String error = "The machine isn't there anymore.";
				const String made = source == nullptr ? String("") : m_library.clone(*source, text, error);
				if (made == "")
				{
					messageBox("Clone", error);
					return;
				}
				refresh();
				m_list.select(made);
				set_status(String("Made ").add(made), GreenColor);
			});
	}

	void ClientWindow::delete_machine(void)
	{
		const auto machine = selected();
		if (machine == nullptr || machine->running)
			return;
		const String path = machine->path;
		if (!machine->own)
		{
			m_confirm.ask("Remove from the list", String("Take ").add(machine->getName()).add(" out of the list? Its files stay where they are: ").add(path), "Remove", false, [this, path](const String&) {
				m_library.forget(path);
				refresh();
			});
			return;
		}
		const stdvec<String> files = MachineLibrary::getOwnFiles(*machine);
		String text = String("Delete ").add(machine->getName()).add(" and its files? They can't be recovered.\n");
		for (const auto& file : files)
			text.add("\n").add(fs::path(file.cpp_str()).filename().string());
		m_confirm.ask("Delete", text, "Delete", true, [this, path, files](const String&) {
			const auto target = m_library.find(path);
			if (target == nullptr)
				return;
			for (const auto& file : files)
				m_disks.closeImage(file);
			const String name = target->getName();
			String error = "";
			if (!m_library.erase(*target, error))
				messageBox("Delete", error);
			else
				set_status(String("Deleted ").add(name).add("."));
			refresh();
		});
	}

	void ClientWindow::show_folder(void)
	{
		const auto machine = selected();
		if (machine != nullptr && !SDL_OpenURL(file_url(fs::path(machine->path.cpp_str()).parent_path().generic_string()).c_str()))
			set_status(String("Unable to open the folder: ").add(SDL_GetError()), RedColor);
	}

	void ClientWindow::show_log(void)
	{
		const auto machine = selected();
		if (machine == nullptr)
			return;
		const String log = read_text(String(machine->path).add(".log"));
		m_text.show(String("Log: ").add(machine->getName()), log == "" ? String("Nothing: the machine wasn't started from here, or it printed nothing.") : log, true);
	}

	//Tools
	void ClientWindow::open_disks(void)
	{
		const auto machine = selected();
		m_disks.open();
		disk_ui::fitSubWindow(m_disks, 980, 640, m_disksPlaced);
		if (machine == nullptr || machine->error != "")
			return;
		const auto& disks = machine->file.settings.disks;
		// (The first one last: it's the one shown.)
		for (size_t i = disks.size(); i-- > 0;)
			m_disks.openImage(machine->file.resolve(disks[i].file));
	}

	void ClientWindow::open_cmos(void)
	{
		const auto machine = selected();
		m_cmos.open();
		disk_ui::fitSubWindow(m_cmos, 900, 620, m_cmosPlaced);
		if (machine != nullptr && machine->error == "")
			m_cmos.openFile(machine->file.resolve(machine->file.settings.cmos));
	}

	String ClientWindow::whyLocked(const String& path)
	{
		return MachineLock::isHeld(path) ? "a machine that is running uses it." : "";
	}

	void ClientWindow::reportError(const String& tool, const String& text)
	{
		set_status(String(tool).add(": ").add(text), RedColor);
	}

	void ClientWindow::reportResult(const String& title, const stdvec<String>& lines)
	{
		String text = "";
		for (const auto& line : lines)
			text.add(line).add("\n");
		m_text.show(title, text);
	}
}
