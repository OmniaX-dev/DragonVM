#pragma once

#include "ClientWidgets.hpp"
#include <ogfx/gui/widgets/ColorPickerSkins.hpp>
#include <ogfx/gui/widgets/Scrollbar.hpp>

namespace dragon
{
	// A page of fields: each row a title, the field, sometimes a button, and a line that explains it.
	// Taller than the window: it scrolls (the wheel, its bar; Tab brings the field into view).
	class FormPage : public ogfx::gui::ScrollableWidget
	{
		public:
			FormPage(ogfx::gui::Window& window);
			inline void afterDraw(ogfx::BasicRenderer2D& gfx) override { drawScrollbars(gfx); }
			// width: 0 takes what is there.
			void row(const String& title, ogfx::gui::Widget& field, f32 width = 0, const String& hint = "", ogfx::gui::Button* button = nullptr, ogfx::gui::Button* button2 = nullptr);
			// Another field in the line of the last row(), at x from where its field starts.
			void beside(ogfx::gui::Widget& field, f32 x, f32 width);
			// A row with the field as tall as given.
			void block(ogfx::gui::Widget& field, f32 height);
			void text(const String& text, f32 height, const Color& color = client_ui::DimColor);
			void heading(const String& title);
			inline void space(f32 height) { m_y += height; }
			inline f32 getY(void) const { return m_y; }
			// What Tab goes through, in this order: row() adds its own.
			inline void addField(ogfx::gui::Widget& field) { m_fields.push_back(&field); }
			inline const stdvec<ogfx::gui::Widget*>& getFields(void) const { return m_fields; }

		private:
			FieldLabel& label(const String& text, f32 top, f32 height);

		private:
			f32 m_y { 8 };
			f32 m_rowY { 8 };		// where the last row() starts
			stdvec<ogfx::gui::Widget*> m_fields;
			stdvec<std::unique_ptr<ogfx::gui::Widget>> m_owned;

		public:
			inline static constexpr f32 FieldX { 170 };
	};

	// Space opens the colors.
	class ToolColor : public Guarded<ogfx::gui::ColorButton>
	{
		public:
			using Guarded::Guarded;
			inline void onKeyReleased(const ogfx::gui::Event& event) override
			{
				if (isEnabled() && event.keyboard->keyCode == ogfx::KeyCode::Space && !isPopupOpen())
					openPopup();
			}
	};

	// The names of the pages, one under the other: Up and Down go through them.
	class PageList : public ogfx::gui::Widget
	{
		public:
			PageList(ogfx::gui::Window& window);
			inline void setPages(const stdvec<String>& pages) { m_pages = pages; }
			inline void setSelected(i32 page) { m_selected = page; }
			inline void setCallback(std::function<void(i32)> callback) { m_callback = std::move(callback); }
			void onDraw(ogfx::BasicRenderer2D& gfx) override;
			void onMousePressed(const ogfx::gui::Event& event) override;
			void onKeyPressed(const ogfx::gui::Event& event) override;

		private:
			stdvec<String> m_pages;
			i32 m_selected { 0 };
			std::function<void(i32)> m_callback { nullptr };

		public:
			inline static constexpr f32 RowHeight { 36 };
	};

	// The disks of the machine that is being edited.
	class MachineDisksView : public DebugListView
	{
		public:
			MachineDisksView(ogfx::gui::Window& window);
			inline void setDisks(const MachineFile* file, i32 bootDisk) { m_file = file; m_bootDisk = bootDisk; }
			inline void setSelectCallback(std::function<void(void)> callback) { m_onSelect = std::move(callback); }
			inline i32 getRowCount(void) const override { return m_file == nullptr ? 0 : cast<i32>(m_file->settings.disks.size()); }
			void drawCell(ogfx::BasicRenderer2D& gfx, i32 row, i32 column, const Rectangle& bounds) override;
			inline void onRowClicked(i32 row, i32 column, ogfx::MouseEventData::eButton button, bool doubleClick) override { if (m_onSelect) m_onSelect(); }
			inline bool selectsWithKeys(void) const override { return true; }
			inline String getEmptyText(void) const override { return "No disks: a machine needs one."; }

		private:
			const MachineFile* m_file { nullptr };
			i32 m_bootDisk { -1 };
			std::function<void(void)> m_onSelect { nullptr };
	};

	// ============================================================================
	// SettingsWindow — everything a machine file says, in pages. The changes are
	// in a copy until Save: they're checked as dvm does, and a wrong one is shown
	// instead of being written. The boot disk isn't in the machine file but in the
	// CMOS: it's written there.
	// ============================================================================
	class SettingsWindow : public ogfx::gui::SubWindow
	{
		public:
			SettingsWindow(ogfx::gui::Window& window);
			void build(void);
			void openFor(const String& path, eSettingsPage page);
			inline void setSavedCallback(std::function<void(const String& path)> callback) { m_onSaved = std::move(callback); }

		private:
			void build_pages(void);
			void show_page(i32 page);
			void load_fields(void);
			// false: a field's text isn't a value (said in the status).
			bool read_fields(void);
			void save(void);
			void cancel(void);
			void set_status(const String& text, const Color& color);
			void update_enabled(void);
			void update_disks(void);
			void add_disk(void);
			void new_disk(void);
			void remove_disk(void);
			void move_disk(i32 by);
			void new_cmos(void);
			// A file next to the machine file that doesn't exist yet: <base>.<ext>, <base>2.<ext>, ...
			String free_file(const String& base, const String& extension) const;
			void browse_file(FieldInput& field, const String& kind, const stdvec<String>& extensions);
			void browse_folder(FieldInput& field);
			void load_devices(void);

		private:
			MachineFile m_file;
			i32 m_bootDisk { 0 };
			i32 m_savedBootDisk { 0 };		// in the CMOS
			String m_bootCMOS { "" };		// which one that is
			stdvec<String> m_created;		// by this window since it was opened: deleted with Cancel
			stdvec<String> m_devices;
			i32 m_page { 0 };
			std::function<void(const String&)> m_onSaved { nullptr };

			PageList m_pageList { getWindow() };
			stdvec<std::unique_ptr<FormPage>> m_pages;
			WrappedText m_status { getWindow() };
			ToolButton m_saveButton { getWindow() };
			ToolButton m_cancelButton { getWindow() };

			// General
			FieldInput m_name { getWindow() };
			FieldInput m_filePath { getWindow() };
			// Processor and memory
			ToolCombo m_model { getWindow() };
			FieldInput m_cores { getWindow() };
			ToolCheck m_parallel { getWindow() };
			FieldInput m_clock { getWindow() };
			ToolCheck m_fixed { getWindow() };
			FieldInput m_debugClock { getWindow() };
			ToolCheck m_extmov { getWindow() };
			ToolCheck m_extalu { getWindow() };
			ToolCheck m_extfpu { getWindow() };
			FieldInput m_memory { getWindow() };
			ToolButton m_memoryMax { getWindow() };
			// Firmware
			ToolCheck m_ownBios { getWindow() };
			FieldInput m_bios { getWindow() };
			ToolButton m_biosBrowse { getWindow() };
			FieldInput m_cmos { getWindow() };
			ToolButton m_cmosBrowse { getWindow() };
			ToolButton m_cmosNew { getWindow() };
			// Disks
			MachineDisksView m_disks { getWindow() };
			BarBackground m_diskBar { getWindow() };
			ToolButton m_diskAdd { getWindow() };
			ToolButton m_diskNew { getWindow() };
			FieldInput m_diskSize { getWindow() };
			ToolButton m_diskRemove { getWindow() };
			ToolButton m_diskUp { getWindow() };
			ToolButton m_diskDown { getWindow() };
			ToolCheck m_diskReadOnly { getWindow() };
			ToolButton m_diskBoot { getWindow() };
			FieldInput m_blockSize { getWindow() };
			// Display
			FieldInput m_columns { getWindow() };
			FieldInput m_rows { getWindow() };
			FieldInput m_redraw { getWindow() };
			ToolCombo m_palette { getWindow() };
			ToolColor m_foreground { getWindow() };
			ToolColor m_background { getWindow() };
			ToolCheck m_crt { getWindow() };
			ToolCheck m_bloom { getWindow() };
			ToolCheck m_gpuEnabled { getWindow() };
			ToolCheck m_gpuThread { getWindow() };
			FieldInput m_gpuWidth { getWindow() };
			FieldInput m_gpuHeight { getWindow() };
			FieldInput m_gpuShaderThreads { getWindow() };
			ToolCombo m_cursor { getWindow() };
			// General
			ToolCheck m_macKeyboard { getWindow() };
			// Serial
			ToolCombo m_serial { getWindow() };
			ToolCombo m_device { getWindow() };
			ToolButton m_deviceRefresh { getWindow() };
			// Network
			ToolCombo m_network { getWindow() };
			FieldInput m_networkFolder { getWindow() };
			ToolButton m_networkBrowse { getWindow() };
			FieldInput m_allow { getWindow() };
			// Sharing
			ToolCheck m_clipboard { getWindow() };
			ToolCheck m_share { getWindow() };
			FieldInput m_sharedFolder { getWindow() };
			ToolButton m_sharedBrowse { getWindow() };
			ToolCheck m_sharedWritable { getWindow() };
			FieldInput m_hostServices { getWindow() };
			ToolCheck m_flashBios { getWindow() };
	};
}
