#pragma once

#include "ClientWidgets.hpp"
#include "ChildProcess.hpp"

namespace dragon
{
	// ============================================================================
	// RepositoryWindow — the repositories of Arcane (arc), DragonOS's package
	// manager: what is in one, and the commands of "dtools repo" on it, with what
	// they print. (The private key is only given to dtools by its path.)
	// ============================================================================
	class RepositoryWindow : public ogfx::gui::SubWindow
	{
		public: struct tPackage
		{
			String name { "" };
			String version { "" };
			String kind { "" };
			String summary { "" };
		};
		public: class PackageView : public DebugListView
		{
			public:
				PackageView(ogfx::gui::Window& window);
				inline void setPackages(const stdvec<tPackage>& packages) { m_packages = packages; setSelectedRow(-1); }
				inline const tPackage* getSelected(void) const { return getSelectedRow() >= 0 && getSelectedRow() < getRowCount() ? &m_packages[getSelectedRow()] : nullptr; }
				inline void setSelectCallback(std::function<void(void)> callback) { m_onSelect = std::move(callback); }
				inline i32 getRowCount(void) const override { return cast<i32>(m_packages.size()); }
				inline String getEmptyText(void) const override { return "No packages."; }
				void drawCell(ogfx::BasicRenderer2D& gfx, i32 row, i32 column, const Rectangle& bounds) override;
				inline void onRowClicked(i32 row, i32 column, ogfx::MouseEventData::eButton button, bool doubleClick) override { if (m_onSelect) m_onSelect(); }
				inline bool selectsWithKeys(void) const override { return true; }

			private:
				stdvec<tPackage> m_packages;
				std::function<void(void)> m_onSelect { nullptr };
		};

		public:
			RepositoryWindow(ogfx::gui::Window& window, ConfirmDialog& confirm);
			void build(void);
			void show(void);
			void onUpdate(void) override;

		private:
			void open_folder(const String& folder);
			void load_index(void);
			void update_enabled(void);
			// One at a time; its output goes to the list at the bottom.
			void run(const stdvec<String>& arguments);
			void new_repository(void);
			void add_package(void);
			void remove_package(void);
			void show_package(void);

		private:
			ConfirmDialog& m_confirm;
			String m_folder { "" };
			bool m_isRepository { false };
			bool m_running { false };
			bool m_placed { false };
			std::unique_ptr<ChildProcess> m_process;

			FieldLabel m_folderTitle { getWindow() };
			FieldInput m_folderInput { getWindow() };
			ToolButton m_openButton { getWindow() };
			ToolButton m_newButton { getWindow() };
			FieldLabel m_keyTitle { getWindow() };
			FieldInput m_keyInput { getWindow() };
			ToolButton m_keyButton { getWindow() };
			MessageLine m_info { getWindow() };
			PackageView m_packages { getWindow() };
			ToolButton m_addButton { getWindow() };
			ToolButton m_removeButton { getWindow() };
			ToolButton m_signButton { getWindow() };
			ToolButton m_checkButton { getWindow() };
			ToolButton m_showButton { getWindow() };
			TextListView m_output { getWindow() };
	};
}
