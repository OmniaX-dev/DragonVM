#pragma once

#include "../gui/DiskManager.hpp"
#include "../gui/CMOSManager.hpp"
#include "NewMachineWindow.hpp"
#include "RepositoryWindow.hpp"
#include "ChildProcess.hpp"
#include <map>

namespace dragon
{
	// ============================================================================
	// ClientWindow — the machines, their settings, and the tools for their files.
	//
	// A machine runs in its own program (dvm, or ddb to debug it), started from
	// here: it goes on when the client is closed. What it prints is kept in
	// <machine file>.log, shown when it doesn't start. The lock a running machine
	// has on its files (MachineLock) says which ones are running, whoever started
	// them, and the tools don't write to files that are in use.
	// ============================================================================
	class ClientWindow : public ogfx::gui::Window, public ToolHost
	{
		public:
			void onInitialize(void) override;
			void onUpdate(f64 delta) override;
			void handleSignal(ostd::Signal& signal) override;
			// A machine file from the command line.
			bool openMachine(const String& path);

			String whyLocked(const String& path) override;
			void reportError(const String& tool, const String& text) override;
			void reportResult(const String& title, const stdvec<String>& lines) override;

		private:
			void build_menu(void);
			void update_menu(void);
			stdvec<ogfx::gui::ContextMenu::Entry> machine_entries(void) const;
			void build_layout(void);
			std::shared_ptr<tMachine> selected(void) const;
			void refresh(void);
			void machine_changed(void);
			void set_status(const String& text, const Color& color = client_ui::DimColor);

			void start_machine(bool debug);
			void power_off(void);
			void open_settings(eSettingsPage page);
			void open_machine_file(void);
			void clone_machine(void);
			void delete_machine(void);
			void choose_folder(void);
			void show_folder(void);
			void show_log(void);
			void open_disks(void);
			void open_cmos(void);
			void show_menu(const Vec2& position);
			void run_command(i32 id);
			ogfx::gui::ContextMenu::Entry command(const String& text, i32 id, bool enabled = true) const;
			void watch_processes(void);

		private: struct tStarted
		{
			std::unique_ptr<ChildProcess> process;
			bool stopping { false };
		};

		private:
			ostd::Stylesheet m_theme;
			MachineLibrary m_library;
			std::map<std::string, tStarted> m_started;	// by machine file (String has no order)
			f64 m_timer { 0 };
			std::string m_menuState { "" };
			KeyboardNavigation m_keyboard;
			bool m_disksPlaced { false };
			bool m_cmosPlaced { false };

			BarBackground m_bar { *this };
			ActionButton m_newButton { *this };
			ActionButton m_openButton { *this };
			ActionButton m_startButton { *this };
			ActionButton m_debugButton { *this };
			ActionButton m_settingsButton { *this };
			ActionButton m_disksButton { *this };
			ActionButton m_cmosButton { *this };
			ActionButton m_packagesButton { *this };
			MachineListView m_list { *this };
			DetailsView m_details { *this };
			BarBackground m_statusBar { *this, true };
			MessageLine m_status { *this };

			ConfirmDialog m_confirm { *this };
			TextWindow m_text { *this };
			SettingsWindow m_settings { *this };
			NewMachineWindow m_newMachine { *this, m_library };
			RepositoryWindow m_repositories { *this, m_confirm };
			DiskManagerWindow m_disks { *this, *this };
			CMOSManagerWindow m_cmos { *this, *this };
	};
}
