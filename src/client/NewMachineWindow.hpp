#pragma once

#include "SettingsWindow.hpp"

namespace dragon
{
	// Makes a machine: its name, its memory and its first disk. The rest has good defaults, and is
	// changed in the settings.
	class NewMachineWindow : public ogfx::gui::SubWindow
	{
		public:
			NewMachineWindow(ogfx::gui::Window& window, MachineLibrary& library);
			void build(void);
			void openNew(void);
			inline void setCreatedCallback(std::function<void(const String& path)> callback) { m_onCreated = std::move(callback); }

		private:
			void update_enabled(void);
			void create(void);
			void browse(void);

		private:
			MachineLibrary& m_library;
			std::function<void(const String&)> m_onCreated { nullptr };

			FormPage m_page { getWindow() };
			FieldInput m_name { getWindow() };
			FieldInput m_memory { getWindow() };
			FieldInput m_clock { getWindow() };
			ToolCombo m_disk { getWindow() };
			FieldInput m_size { getWindow() };
			FieldInput m_file { getWindow() };
			ToolButton m_browseButton { getWindow() };
			WrappedText m_status { getWindow() };
			ToolButton m_createButton { getWindow() };
			ToolButton m_cancelButton { getWindow() };
	};
}
