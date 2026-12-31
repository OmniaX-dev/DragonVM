#include "SettingsWindow.hpp"
#include "../runtime/AppPaths.hpp"
#include "../runtime/MachineLock.hpp"
#include "../tools/GlobalData.hpp"
#include "../tools/HostCall.hpp"
#include <osnd/midi/MidiInput.hpp>
#include <algorithm>
#include <filesystem>

namespace dragon
{
	using namespace ogfx::gui;
	using namespace client_ui;
	namespace fs = std::filesystem;




	//FormPage
	FormPage::FormPage(Window& window) : ScrollableWidget(window)
	{
		setTypeName("dragon::FormPage");
		setStylesheetCategoryName("dragonFormPage");
		disableFocus();
		validate();
	}

	FieldLabel& FormPage::label(const String& text, f32 top, f32 height)
	{
		auto widget = std::make_unique<FieldLabel>(getWindow());
		FieldLabel& label = *widget;
		label.setText(text);
		addWidget(label);
		disk_ui::place(label, 0, 0, 0, 0, 12, top, FieldX - 8, top + height);
		m_owned.push_back(std::move(widget));
		return label;
	}

	void FormPage::row(const String& title, Widget& field, f32 width, const String& hint, Button* button, Button* button2)
	{
		m_rowY = m_y;
		if (title != "")
			label(title, m_y, 30);
		addWidget(field);
		field.setFontSize(15);
		f32 right = -12;
		for (Button* other : { button2, button })
		{
			if (other == nullptr)
				continue;
			const bool fixed = width > 0;
			addWidget(*other);
			if (fixed)
				disk_ui::place(*other, 0, 0, 0, 0, FieldX + width + 8, m_y, FieldX + width + 108, m_y + 30);
			else
				disk_ui::place(*other, 1, 0, 1, 0, right - 92, m_y, right, m_y + 30);
			right -= 100;
		}
		for (Widget* widget : std::initializer_list<Widget*> { &field, button, button2 })
		{
			if (widget != nullptr)
				addField(*widget);
		}
		if (width > 0)
			disk_ui::place(field, 0, 0, 0, 0, FieldX, m_y, FieldX + width, m_y + 30);
		else
			disk_ui::place(field, 0, 0, 1, 0, FieldX, m_y, right, m_y + 30);
		m_y += 34;
		if (hint != "")
		{
			auto widget = std::make_unique<WrappedText>(getWindow());
			widget->setText(hint);
			widget->setTextSize(13);
			addWidget(*widget);
			// (Two lines when it's long: about 90 characters fit on one.)
			const f32 height = hint.len() > 74 ? 40 : 20;
			disk_ui::place(*widget, 0, 0, 1, 0, FieldX, m_y, -12, m_y + height);
			m_owned.push_back(std::move(widget));
			m_y += height;
		}
		m_y += 8;
	}

	void FormPage::beside(Widget& field, f32 x, f32 width)
	{
		addWidget(field);
		field.setFontSize(15);
		addField(field);
		disk_ui::place(field, 0, 0, 0, 0, FieldX + x, m_rowY, FieldX + x + width, m_rowY + 30);
	}

	void FormPage::block(Widget& field, f32 height)
	{
		addWidget(field);
		disk_ui::place(field, 0, 0, 1, 0, 12, m_y, -12, m_y + height);
		m_y += height + 8;
	}

	void FormPage::text(const String& text, f32 height, const Color& color)
	{
		auto widget = std::make_unique<WrappedText>(getWindow());
		widget->setText(text, color);
		block(*widget, height);
		m_owned.push_back(std::move(widget));
	}

	void FormPage::heading(const String& title)
	{
		auto widget = std::make_unique<WrappedText>(getWindow());
		widget->setText(title, Color(172, 214, 178));
		widget->setTextSize(16);
		block(*widget, 24);
		m_owned.push_back(std::move(widget));
	}




	//PageList
	PageList::PageList(Window& window) : Widget({ 0, 0, 0, 0 }, window)
	{
		setTypeName("dragon::PageList");
		setStylesheetCategoryName("dragonPageList");
		disableChildren();
		validate();
	}

	void PageList::onDraw(ogfx::BasicRenderer2D& gfx)
	{
		const Rectangle b = getGlobalBounds();
		gfx.fillRect(b, Color(21, 24, 22));
		gfx.fillRect({ b.x + b.w - 1, b.y, 1, b.h }, LineColor);
		const Vec2 mouse = getWindow().getMousePosition();
		for (size_t i = 0; i < m_pages.size(); i++)
		{
			const Rectangle row { b.x + 4, b.y + 4 + i * RowHeight, b.w - 9, RowHeight - 2 };
			if (cast<i32>(i) == m_selected)
				gfx.fillRoundRect(row, SelectionColor, 4);
			else if (isMouseInside() && row.contains(mouse, true))
				gfx.fillRoundRect(row, HoverColor, 4);
			const f32 y = row.y + (row.h - gfx.getStringDimensions("Ag", 15).y) * 0.5f;
			gfx.drawString(m_pages[i], { row.x + 12, y }, TextColor, 15);
		}
	}

	void PageList::onMousePressed(const Event& event)
	{
		const i32 row = cast<i32>((event.mouse->position_y - getGlobalBounds().y - 4) / RowHeight);
		if (row >= 0 && row < cast<i32>(m_pages.size()) && m_callback)
			m_callback(row);
	}

	void PageList::onKeyPressed(const Event& event)
	{
		const i32 key = event.keyboard->keyCode;
		if (key != ogfx::KeyCode::Up && key != ogfx::KeyCode::Down)
			return;
		const i32 page = std::clamp(m_selected + (key == ogfx::KeyCode::Down ? 1 : -1), 0, cast<i32>(m_pages.size()) - 1);
		if (page != m_selected && m_callback)
			m_callback(page);
		event.handle();
	}




	//MachineDisksView
	MachineDisksView::MachineDisksView(Window& window) : DebugListView(window)
	{
		setTypeName("dragon::MachineDisksView");
		setColumns({ { "#", 3 }, { "Size", 11 }, { "Use", 11 }, { "File", 30 } });
		setFontSize(16);
	}

	void MachineDisksView::drawCell(ogfx::BasicRenderer2D& gfx, i32 row, i32 column, const Rectangle& bounds)
	{
		const auto& disk = m_file->settings.disks[row];
		switch (column)
		{
			case 0: text(gfx, String("").add(row), bounds.x, bounds.y, DimTextColor); break;
			case 1:
			{
				std::error_code ec;
				const u64 size = fs::file_size(m_file->resolve(disk.file).cpp_str(), ec);
				text(gfx, ec ? String("missing") : storage::formatSize(size), bounds.x, bounds.y, ec ? RedColor : DebugListView::TextColor);
				break;
			}
			case 2: text(gfx, row == m_bootDisk ? "boot" : disk.readOnly ? "read only" : "", bounds.x, bounds.y, row == m_bootDisk ? GreenColor : YellowColor); break;
			case 3: text(gfx, disk.file, bounds.x, bounds.y, DebugListView::TextColor); break;
			default: break;
		}
	}




	//SettingsWindow
	SettingsWindow::SettingsWindow(Window& window) : SubWindow(window, "Settings")
	{
		// (Not modal: the framework's combo boxes don't open in modal windows.)
		setButtons(SubWindow::Buttons::Close);
	}

	void SettingsWindow::build(void)
	{
		m_pageList.setPages({ "General", "Processor, memory", "Firmware", "Disks", "Display", "Serial port", "Network", "Sharing" });
		m_pageList.setCallback([this](i32 page) { show_page(page); });
		addWidget(m_pageList);
		disk_ui::place(m_pageList, 0, 0, 0, 1, 0, 0, 176, -58);
		build_pages();
		m_disks.setDisks(&m_file, 0);
		addWidget(m_status);
		disk_ui::place(m_status, 0, 1, 1, 1, 8, -48, -250, -4);
		addWidget(m_cancelButton);
		disk_ui::place(m_cancelButton, 1, 1, 1, 1, -110, -42, -6, -10);
		disk_ui::setupButton(m_cancelButton, "Cancel", "");
		m_cancelButton.setCallback(eCallback::ActionPerformed, [this](const Event&) { close(); });
		m_saveButton.addThemeID("primary");
		addWidget(m_saveButton);
		disk_ui::place(m_saveButton, 1, 1, 1, 1, -234, -42, -118, -10);
		disk_ui::setupButton(m_saveButton, "Save", "");
		m_saveButton.setCallback(eCallback::ActionPerformed, [this](const Event&) { save(); });
		setCloseCallback([this](SubWindow&) { cancel(); return true; });
		stdvec<Widget*> order { &m_pageList };
		for (const auto& page : m_pages)
			order.insert(order.end(), page->getFields().begin(), page->getFields().end());
		order.push_back(&m_saveButton);
		order.push_back(&m_cancelButton);
		disk_ui::setTabOrder(order);
	}

	void SettingsWindow::build_pages(void)
	{
		for (i32 i = 0; i < cast<i32>(eSettingsPage::Count); i++)
		{
			auto page = std::make_unique<FormPage>(getWindow());
			addWidget(*page);
			disk_ui::place(*page, 0, 0, 1, 1, 182, 0, 0, -58);
			m_pages.push_back(std::move(page));
		}
		auto l_page = [this](eSettingsPage page) -> FormPage& { return *m_pages[cast<i32>(page)]; };
		auto l_check = [this](CheckBox& box, const String& text, bool updates = false) {
			box.setText(text);
			box.setStateChangedCallback([this, updates](CheckBox&, bool) { if (updates) update_enabled(); });
		};
		auto l_button = [](Button& button, const String& text, const String& tooltip, std::function<void(void)> action) {
			disk_ui::setupButton(button, text, tooltip);
			button.setCallback(eCallback::ActionPerformed, [action](const Event&) { action(); });
		};

		auto& general = l_page(eSettingsPage::General);
		general.heading("General");
		general.row("Name", m_name, 0, "Shown in the list and in the machine's window. Empty: the machine file's name.");
		general.row("Machine file", m_filePath, 0, "Its folder is where the other files' relative paths start from.");
		general.heading("Keyboard");
		l_check(m_macKeyboard, "macOS mode: Command works as Ctrl");
		general.row("", m_macKeyboard, 380, "Cmd+C, Cmd+V, Cmd+Z... are Ctrl+C, Ctrl+V, Ctrl+Z in the machine. Ctrl still works; Cmd+Q, W, H and M stay macOS's.");

		auto& processor = l_page(eSettingsPage::Processor);
		processor.heading("Processor");
		m_model.addMenuItem("dragon1");
		m_model.addMenuItem("dragon2");
		m_model.setItemCallback([this](const ContextMenu::Entry&) { update_enabled(); });
		processor.row("Model", m_model, 300, "dragon2: also several cores, the extsys instructions (atomics, wfi) and a page each core has its own.");
		processor.row("Cores", m_cores, 150, "dragon2: 1 to 16.");
		l_check(m_parallel, "At the same time");
		processor.row("", m_parallel, 300, "Each core on a thread of this computer. Off: in turn, one instruction each (as in the debugger).");
		processor.row("Clock", m_clock, 150, "Instructions a second: 5 MHz, 800 kHz, 1500 Hz...");
		l_check(m_fixed, "Keep that speed");
		processor.row("", m_fixed, 300, "Off: as fast as this computer can. The machine's timer stays right.");
		processor.row("In the debugger", m_debugClock, 150, "The clock that ddb uses. 0: the same.");
		l_check(m_extmov, "extmov");
		l_check(m_extalu, "extalu");
		l_check(m_extfpu, "extfpu");
		processor.row("Extensions", m_extmov, 110);
		processor.space(-42);
		const f32 y = processor.getY();
		for (CheckBox* box : { &m_extalu, &m_extfpu })
		{
			processor.addWidget(*box);
			processor.addField(*box);
			box->setFontSize(15);
			const f32 x = FormPage::FieldX + (box == &m_extalu ? 120 : 240);
			disk_ui::place(*box, 0, 0, 0, 0, x, y, x + 110, y + 30);
		}
		processor.space(34);
		processor.text("Programs made for DragonOS need all three of them.", 24);
		processor.heading("Memory");
		l_button(m_memoryMax, "Maximum", "", [this](void) { m_memory.setText(formatMemory(data::DefaultValues::MaxRAMSizeKB)); });
		processor.row("Size", m_memory, 150, "From 20 to 239 MiB (at most 245696 KiB).", &m_memoryMax);

		auto& firmware = l_page(eSettingsPage::Firmware);
		firmware.heading("BIOS");
		l_check(m_ownBios, "Another one than DragonVM's", true);
		firmware.row("", m_ownBios, 320, "DragonVM's is updated with the program.");
		l_button(m_biosBrowse, "Browse...", "", [this](void) { browse_file(m_bios, "BIOS", { "bin" }); });
		firmware.row("BIOS file", m_bios, 0, "", &m_biosBrowse);
		firmware.heading("CMOS");
		l_button(m_cmosBrowse, "Browse...", "", [this](void) { browse_file(m_cmos, "CMOS", { "dr", "cmos" }); });
		l_button(m_cmosNew, "New", "Makes a CMOS file with the default settings next to the machine file", [this](void) { new_cmos(); });
		firmware.row("CMOS file", m_cmos, 0, "The chip's 128 bytes: the machine writes to them, so each machine needs a file of its own. The CMOS editor of the main window shows and changes them.", &m_cmosBrowse, &m_cmosNew);

		auto& disks = l_page(eSettingsPage::Disks);
		disks.heading("Disks");
		m_disks.setSelectCallback([this](void) { update_enabled(); });
		disks.block(m_disks, 170);
		disks.addField(m_disks);
		{
			const f32 top = disks.getY();
			auto l_place = [&](Widget& widget, f32 x, f32 width, f32 line) {
				disks.addWidget(widget);
				disks.addField(widget);
				disk_ui::place(widget, 0, 0, 0, 0, x, top + line * 38, x + width, top + line * 38 + 30);
			};
			l_button(m_diskAdd, "Add an image...", "Adds a disk image that exists", [this](void) { add_disk(); });
			l_place(m_diskAdd, 12, 130, 0);
			l_button(m_diskNew, "Add a new disk", "Makes an empty disk of this size next to the machine file, and adds it", [this](void) { new_disk(); });
			l_place(m_diskNew, 154, 130, 0);
			m_diskSize.setFontSize(15);
			m_diskSize.setText("64M");
			m_diskSize.setTooltipText("Size of the new disk: 64M, 1G, 8192K...");
			m_diskSize.enableTooltip();
			l_place(m_diskSize, 290, 80, 0);
			l_button(m_diskRemove, "Remove", "Takes the disk out of the machine: its file stays", [this](void) { remove_disk(); });
			l_place(m_diskRemove, 12, 90, 1);
			l_button(m_diskUp, "Up", "Programs know the disks by their number", [this](void) { move_disk(-1); });
			l_place(m_diskUp, 110, 60, 1);
			l_button(m_diskDown, "Down", "Programs know the disks by their number", [this](void) { move_disk(1); });
			l_place(m_diskDown, 176, 60, 1);
			l_button(m_diskBoot, "Boot from it", "The disk the BIOS starts the system from (written in the CMOS)", [this](void) { m_bootDisk = m_disks.getSelectedRow(); update_disks(); });
			l_place(m_diskBoot, 250, 110, 1);
			m_diskReadOnly.setText("Read only");
			m_diskReadOnly.setFontSize(15);
			m_diskReadOnly.setTooltipText("The machine's writes to it fail: the image stays as it is");
			m_diskReadOnly.enableTooltip();
			m_diskReadOnly.setStateChangedCallback([this](CheckBox&, bool checked) {
				const i32 row = m_disks.getSelectedRow();
				if (row >= 0 && row < cast<i32>(m_file.settings.disks.size()))
					m_file.settings.disks[row].readOnly = checked;
			});
			l_place(m_diskReadOnly, 374, 130, 1);
			disks.space(86);
		}
		disks.heading("Disk interface");
		disks.row("Block size", m_blockSize, 150, "Bytes it copies in a cycle, from 1 to 1048576: more is faster.");

		auto& display = l_page(eSettingsPage::Display);
		display.heading("Display");
		display.row("Columns, rows", m_columns, 70, "The text screen: from 80 to 240 columns, from 20 to 100 rows.");
		display.beside(m_rows, 80, 70);
		display.row("Refresh rate", m_redraw, 150, "Redraws a second, from 1 to 255.");
		m_palette.addMenuItem("Custom: programs can change it");
		m_palette.addMenuItem("The BIOS's colors");
		m_palette.setItemCallback([](const ContextMenu::Entry&) {  });
		display.row("Palette", m_palette, 300, "The 16 colors a machine starts with.");
		display.heading("Teletype mode");
		display.row("Text color", m_foreground, 60);
		display.row("Background", m_background, 60, "The two colors until a system sets another mode.");
		display.heading("The look of an old monitor");
		l_check(m_crt, "Curved screen with lines (CRT)");
		l_check(m_bloom, "Glow (bloom)");
		display.row("", m_crt, 260, "They need a graphics card with shaders.");
		display.beside(m_bloom, 270, 150);
		display.heading("Pixel mode");
		l_check(m_gpuEnabled, "A GPU: programs draw pixels", true);
		l_check(m_gpuThread, "On a thread of its own");
		display.row("", m_gpuEnabled, 260, "Its own thread: the processor goes on while it draws.");
		display.beside(m_gpuThread, 270, 200);
		display.row("Width, height", m_gpuWidth, 70, "Until a program chooses: from 16 x 16 to 1920 x 1080 (4:3, 16:9, ...).");
		display.beside(m_gpuHeight, 80, 70);
		display.row("Shader threads", m_gpuShaderThreads, 70, "The host's threads for its shaders: 0, as many as it has cores.");
		m_cursor.addMenuItem("Both");
		m_cursor.addMenuItem("The guest's");
		m_cursor.addMenuItem("This computer's");
		m_cursor.setItemCallback([](const ContextMenu::Entry&) {  });
		display.row("Pointer", m_cursor, 200, "Whose pointer shows: the guest's alone hides this one over the screen.");

		auto& serial = l_page(eSettingsPage::Serial);
		serial.heading("Serial port");
		m_serial.addMenuItem("Nothing");
		m_serial.addMenuItem("A MIDI input device");
		m_serial.setItemCallback([this](const ContextMenu::Entry&) { update_enabled(); });
		serial.row("Bound to", m_serial, 260, "With a MIDI device, the machine's serial port receives what is played on it.");
		m_device.setItemCallback([](const ContextMenu::Entry&) {  });
		l_button(m_deviceRefresh, "Refresh", "Looks for the devices of this computer again", [this](void) {
			const i32 row = m_device.getSelectedEntry().id;
			if (row >= 0 && row < cast<i32>(m_devices.size()))
				m_file.settings.serialDevice = m_devices[row];
			load_devices();
			update_enabled();
		});
		serial.row("Device", m_device, 0, "One that isn't connected is only a warning: the machine starts.", &m_deviceRefresh);

		auto& network = l_page(eSettingsPage::Network);
		network.heading("Network card");
		m_network.addMenuItem("No network");
		m_network.addMenuItem("This computer's (HTTP and HTTPS)");
		m_network.addMenuItem("A folder that answers");
		m_network.setItemCallback([this](const ContextMenu::Entry&) { update_enabled(); });
		network.row("Network", m_network, 320, "This computer makes the requests of the machine's programs.");
		l_button(m_networkBrowse, "Browse...", "", [this](void) { browse_folder(m_networkFolder); });
		network.row("Folder", m_networkFolder, 0, "Without a network: http://<host>/<file> is the file <folder>/<host>/<file>.", &m_networkBrowse);
		network.row("Allowed hosts", m_allow, 0, "Separated by commas: repo.example.org, *.example.org, 192.168.1.10, 10.0.0.0/8, localhost. Empty: every public address.");
		network.text("Private addresses (this computer, the local network) can only be reached when they are listed as addresses.", 44);

		auto& sharing = l_page(eSettingsPage::Sharing);
		sharing.heading("Clipboard");
		l_check(m_clipboard, "Share the clipboard with this computer");
		sharing.row("", m_clipboard, 380, "In both directions: every program in the machine can read what you copy here.");
		sharing.heading("Folder");
		l_check(m_share, "Share a folder of this computer", true);
		sharing.row("", m_share, 380, "DragonOS shows it as /mnt/host.");
		l_button(m_sharedBrowse, "Browse...", "", [this](void) { browse_folder(m_sharedFolder); });
		sharing.row("Folder", m_sharedFolder, 0, "", &m_sharedBrowse);
		l_check(m_sharedWritable, "The machine can change it");
		sharing.row("", m_sharedWritable, 380);
		sharing.heading("Programs");
		sharing.row("Host calls", m_hostServices, 0, "This computer's programs the machine may use, separated by commas: dsc (DragonOS's dsc is then this one), dtools (libimg's pictures, DragonOS's flash). Empty: none.");
		l_check(m_flashBios, "The machine can flash its BIOS");
		sharing.row("", m_flashBios, 380, "DragonOS's flash (through dtools) replaces the machine's BIOS file when it starts again; the old one is kept as .old. Only for a machine with a BIOS file of its own (General).");
	}

	void SettingsWindow::openFor(const String& path, eSettingsPage page)
	{
		if (getParent() != nullptr && isVisible())		// (its changes aren't saved yet)
		{
			bringToFront();
			if (path == m_file.getPath())
				show_page(cast<i32>(page));
			else
				set_status("Save or cancel these settings first.", YellowColor);
			return;
		}
		String error = "";
		MachineFile file;
		if (MachineLock::isHeld(path))
			error = "The machine is running: its settings can be changed when it's off.";
		if (error != "" || !file.load(path, error))
		{
			getWindow().messageBox("Settings", error);
			return;
		}
		m_file = file;
		m_created.clear();
		load_fields();
		setTitle(String("Settings: ").add(m_file.settings.name != "" ? m_file.settings.name : String(fs::path(path.cpp_str()).stem().string())));
		if (m_file.hasComments())
			set_status("The file has comments: saving keeps the original as .bak, the new one won't have them.", YellowColor);
		else
			set_status("", DimColor);
		open();
		const Rectangle area = getWindow().getRootWidget().getGlobalBounds();
		setSize(std::min(860.0f, area.w - 20), std::min(590.0f, area.h - 20));
		centerInParent();
		show_page(cast<i32>(page));
		disk_ui::focusFirst(*this);
	}

	void SettingsWindow::show_page(i32 page)
	{
		m_page = page;
		m_pageList.setSelected(page);
		for (size_t i = 0; i < m_pages.size(); i++)
			m_pages[i]->setVisible(cast<i32>(i) == page);
	}

	void SettingsWindow::load_fields(void)
	{
		const auto& s = m_file.settings;
		m_name.setText(s.name);
		m_filePath.setText(m_file.getPath());
		m_model.setSelectedItem(s.cpuModel == "dragon2" ? 1 : 0);
		m_cores.setText(String("").add(s.cores));
		m_parallel.setChecked(s.parallel);
		m_clock.setText(formatClock(s.clockRate));
		m_fixed.setChecked(s.fixedClock);
		m_debugClock.setText(s.debugClockRate == 0 ? String("0") : formatClock(s.debugClockRate));
		m_extmov.setChecked(s.extmov);
		m_extalu.setChecked(s.extalu);
		m_extfpu.setChecked(s.extfpu);
		m_memory.setText(formatMemory(s.memoryKB));
		m_ownBios.setChecked(s.bios != "");
		m_bios.setText(s.bios);
		m_cmos.setText(s.cmos);
		m_blockSize.setText(String("").add(s.diskBlockSize));
		m_columns.setText(String("").add(s.columns));
		m_rows.setText(String("").add(s.rows));
		m_redraw.setText(String("").add(s.redrawRate));
		m_palette.setSelectedItem(s.palette == 1 ? 1 : 0);
		m_foreground.setColor(s.foreground);
		m_background.setColor(s.background);
		m_crt.setChecked(s.crt);
		m_bloom.setChecked(s.bloom);
		m_gpuEnabled.setChecked(s.gpuEnabled);
		m_gpuThread.setChecked(s.gpuThread);
		m_gpuWidth.setText(String("").add(s.gpuWidth));
		m_gpuHeight.setText(String("").add(s.gpuHeight));
		m_gpuShaderThreads.setText(String("").add(s.gpuShaderThreads));
		m_cursor.setSelectedItem(s.cursor == "guest" ? 1 : s.cursor == "host" ? 2 : 0);
		m_serial.setSelectedItem(s.serial == "midi" ? 1 : 0);
		load_devices();
		m_network.setSelectedItem(s.network == "on" ? 1 : s.network == "folder" ? 2 : 0);
		m_networkFolder.setText(s.networkFolder);
		String allow = "";
		for (const auto& host : s.networkAllow)
			allow.add(allow == "" ? "" : ", ").add(host);
		m_allow.setText(allow);
		m_macKeyboard.setChecked(s.keyboard == "macos");
		m_clipboard.setChecked(s.clipboardShared);
		m_share.setChecked(s.sharedFolder != "");
		m_sharedFolder.setText(s.sharedFolder);
		m_sharedWritable.setChecked(s.sharedFolderWritable);
		String services = "";
		for (const auto& service : s.hostServices)
			services.add(services == "" ? "" : ", ").add(service);
		m_hostServices.setText(services);
		m_flashBios.setChecked(s.hostFlashBios);

		m_bootCMOS = m_file.resolve(s.cmos);
		stdvec<u8> cmos;
		String error = "";
		m_savedBootDisk = storage::readFile(m_bootCMOS, cmos, error) && cmos.size() > data::CMOSRegisters::BootDisk ? cmos[data::CMOSRegisters::BootDisk] : 0;
		m_bootDisk = m_savedBootDisk;
		m_disks.setSelectedRow(s.disks.empty() ? -1 : 0);
		update_disks();
	}

	bool SettingsWindow::read_fields(void)
	{
		auto& s = m_file.settings;
		auto l_wrong = [this](eSettingsPage page, const String& text) {
			show_page(cast<i32>(page));
			set_status(text, RedColor);
			return false;
		};
		auto l_number = [](const FieldInput& field, i64& out) {
			const std::string text = field.getText().new_trim().cpp_str();
			if (text.empty() || text.size() > 12 || text.find_first_not_of("0123456789") != std::string::npos)
				return false;
			out = std::stoll(text);
			return true;
		};
		s.name = m_name.getText().new_trim();
		if (!parseClock(m_clock.getText(), s.clockRate))
			return l_wrong(eSettingsPage::Processor, String("The clock '").add(m_clock.getText()).add("' isn't a frequency (5 MHz, 800 kHz, 1500 Hz)."));
		if (!parseClock(m_debugClock.getText(), s.debugClockRate))
			return l_wrong(eSettingsPage::Processor, String("The debugger's clock '").add(m_debugClock.getText()).add("' isn't a frequency (5 MHz, 800 kHz, 0 for the same)."));
		s.cpuModel = (m_model.getSelectedEntry().id == 1 ? "dragon2" : "dragon1");
		{
			const String cores = m_cores.getText().new_trim();
			s.cores = (cores.isNumeric() && cores.len() <= 2 ? cores.toInt() : 0);
			if (s.cpuModel == "dragon1")
				s.cores = 1;
			if (s.cores < 1 || s.cores > cast<i64>(data::DefaultValues::MaxCores))
				return l_wrong(eSettingsPage::Processor, String("The cores '").add(cores).add("': 1 to ").add(data::DefaultValues::MaxCores).add("."));
		}
		s.parallel = m_parallel.isChecked();
		s.fixedClock = m_fixed.isChecked();
		s.extmov = m_extmov.isChecked();
		s.extalu = m_extalu.isChecked();
		s.extfpu = m_extfpu.isChecked();
		if (!parseMemory(m_memory.getText(), s.memoryKB))
			return l_wrong(eSettingsPage::Processor, String("The memory '").add(m_memory.getText()).add("' isn't a size (128 MiB, 65536 KiB)."));
		if (m_ownBios.isChecked() && m_bios.getText().new_trim() == "")
			return l_wrong(eSettingsPage::Firmware, "Which BIOS file?");
		s.bios = m_ownBios.isChecked() ? m_bios.getText().new_trim() : String("");
		s.cmos = m_cmos.getText().new_trim();
		if (!l_number(m_blockSize, s.diskBlockSize))
			return l_wrong(eSettingsPage::Disks, "The block size isn't a number.");
		if (!l_number(m_columns, s.columns))
			return l_wrong(eSettingsPage::Display, "The number of columns isn't a number.");
		if (!l_number(m_rows, s.rows))
			return l_wrong(eSettingsPage::Display, "The number of rows isn't a number.");
		if (!l_number(m_redraw, s.redrawRate))
			return l_wrong(eSettingsPage::Display, "The refresh rate isn't a number.");
		s.palette = m_palette.getSelectedEntry().id == 1 ? 1 : 0;
		s.foreground = m_foreground.getColor();
		s.background = m_background.getColor();
		s.crt = m_crt.isChecked();
		s.bloom = m_bloom.isChecked();
		s.gpuEnabled = m_gpuEnabled.isChecked();
		s.gpuThread = m_gpuThread.isChecked();
		if (!l_number(m_gpuWidth, s.gpuWidth) || !l_number(m_gpuHeight, s.gpuHeight))
			return l_wrong(eSettingsPage::Display, "The pixel mode's width and height aren't numbers.");
		if (!l_number(m_gpuShaderThreads, s.gpuShaderThreads))
			return l_wrong(eSettingsPage::Display, "The shader threads aren't a number.");
		s.cursor = m_cursor.getSelectedEntry().id == 1 ? "guest" : m_cursor.getSelectedEntry().id == 2 ? "host" : "both";
		const i32 device = m_device.getSelectedEntry().id;
		s.serial = m_serial.getSelectedEntry().id == 1 ? "midi" : "none";
		if (device >= 0 && device < cast<i32>(m_devices.size()))
			s.serialDevice = m_devices[device];
		if (s.serial == "midi" && s.serialDevice == "")
			return l_wrong(eSettingsPage::Serial, "There is no MIDI device to bind the serial port to.");
		const i32 mode = m_network.getSelectedEntry().id;
		s.network = mode == 1 ? "on" : mode == 2 ? "folder" : "off";
		s.networkFolder = m_networkFolder.getText().new_trim();
		if (mode == 2 && s.networkFolder == "")
			return l_wrong(eSettingsPage::Network, "Which folder answers for the network?");
		s.networkAllow.clear();
		std::string host;
		for (const char c : m_allow.getText().cpp_str() + ",")
		{
			if (c != ',' && c != ' ')
				host += c;
			else if (!host.empty())
			{
				s.networkAllow.push_back(host);
				host.clear();
			}
		}
		s.keyboard = m_macKeyboard.isChecked() ? "macos" : "standard";
		s.clipboardShared = m_clipboard.isChecked();
		if (m_share.isChecked() && m_sharedFolder.getText().new_trim() == "")
			return l_wrong(eSettingsPage::Sharing, "Which folder is shared?");
		s.sharedFolder = m_share.isChecked() ? m_sharedFolder.getText().new_trim() : String("");
		s.sharedFolderWritable = m_sharedWritable.isChecked();
		s.hostFlashBios = m_flashBios.isChecked();
		s.hostServices.clear();
		std::string service;
		for (const char c : m_hostServices.getText().cpp_str() + ",")
		{
			if (c != ',' && c != ' ')
				service += c;
			else if (!service.empty())
			{
				if (!hostcall::isServiceName(service))
					return l_wrong(eSettingsPage::Sharing, String("Not a program's name: ").add(service).add(" (a-z, 0-9, - and _)"));
				s.hostServices.push_back(service);
				service.clear();
			}
		}
		return true;
	}

	void SettingsWindow::save(void)
	{
		if (!read_fields())
			return;
		// The page that has the first error.
		for (const auto& problem : m_file.check())
		{
			if (!problem.error)
				continue;
			const std::pair<const char*, eSettingsPage> pages[] = {
				{ "cpu", eSettingsPage::Processor }, { "memory", eSettingsPage::Processor }, { "bios", eSettingsPage::Firmware }, { "cmos", eSettingsPage::Firmware },
				{ "disk", eSettingsPage::Disks }, { "display", eSettingsPage::Display }, { "serial", eSettingsPage::Serial }, { "network", eSettingsPage::Network }, { "shared", eSettingsPage::Sharing } };
			for (const auto& [start, page] : pages)
			{
				if (problem.message.cpp_str().rfind(start, 0) == 0)
					show_page(cast<i32>(page));
			}
			set_status(problem.message, RedColor);
			return;
		}
		String error = "";
		const String cmos = m_file.resolve(m_file.settings.cmos);
		if (MachineLock::isHeld(m_file.getPath()))
			error = "The machine was started meanwhile: turn it off first.";
		else if (MachineLock::isHeld(cmos))
			error = "Another machine that is running uses that CMOS file.";
		else if (m_file.save(error) && (cmos != m_bootCMOS || m_bootDisk != m_savedBootDisk))
		{
			storage::FileDisk file;
			const u8 value = cast<u8>(std::max(0, m_bootDisk));
			if (!file.open(cmos) || !file.write(data::CMOSRegisters::BootDisk, std::span<const u8>(&value, 1)))
				error = String("The settings were saved, but not the boot disk: unable to write ").add(cmos);
		}
		if (error != "")
		{
			set_status(error, RedColor);
			return;
		}
		m_created.clear();
		close();
		if (m_onSaved)
			m_onSaved(m_file.getPath());
	}

	void SettingsWindow::cancel(void)
	{
		// (Empty after Save.)
		for (const auto& file : m_created)
		{
			std::error_code ec;
			fs::remove(file.cpp_str(), ec);
		}
		m_created.clear();
	}

	void SettingsWindow::set_status(const String& text, const Color& color)
	{
		m_status.setText(text, color);
	}

	void SettingsWindow::update_enabled(void)
	{
		m_filePath.enable(false);
		m_cores.enable(m_model.getSelectedEntry().id == 1);
		m_parallel.enable(m_model.getSelectedEntry().id == 1);
		m_gpuThread.enable(m_gpuEnabled.isChecked());
		m_gpuWidth.enable(m_gpuEnabled.isChecked());
		m_gpuHeight.enable(m_gpuEnabled.isChecked());
		m_gpuShaderThreads.enable(m_gpuEnabled.isChecked());
		m_cursor.enable(m_gpuEnabled.isChecked());
		if (m_model.getSelectedEntry().id != 1)
			m_cores.setText("1");
		m_bios.enable(m_ownBios.isChecked());
		m_biosBrowse.enable(m_ownBios.isChecked());
		const i32 row = m_disks.getSelectedRow(), count = cast<i32>(m_file.settings.disks.size());
		const bool selected = row >= 0 && row < count;
		m_diskRemove.enable(selected);
		m_diskUp.enable(selected && row > 0);
		m_diskDown.enable(selected && row < count - 1);
		m_diskBoot.enable(selected && row != m_bootDisk);
		m_diskReadOnly.enable(selected);
		m_diskReadOnly.setChecked(selected && m_file.settings.disks[row].readOnly);
		const bool midi = m_serial.getSelectedEntry().id == 1;
		m_device.enable(midi);
		m_deviceRefresh.enable(midi);
		const i32 mode = m_network.getSelectedEntry().id;
		m_networkFolder.enable(mode == 2);
		m_networkBrowse.enable(mode == 2);
		m_allow.enable(mode != 0);
		m_sharedFolder.enable(m_share.isChecked());
		m_sharedBrowse.enable(m_share.isChecked());
		m_sharedWritable.enable(m_share.isChecked());
	}

	void SettingsWindow::update_disks(void)
	{
		m_disks.setDisks(&m_file, m_bootDisk);
		update_enabled();
	}

	void SettingsWindow::add_disk(void)
	{
		const String path = getWindow().showOpenFileDialog({ { "Disk images", { "drd", "dr" } }, { "All files", { "*" } } });
		if (path == "")
			return;
		m_file.settings.disks.push_back({ m_file.toStored(path), false });
		m_disks.setSelectedRow(cast<i32>(m_file.settings.disks.size()) - 1);
		update_disks();
	}

	String SettingsWindow::free_file(const String& base, const String& extension) const
	{
		std::error_code ec;
		for (i32 i = 1; ; i++)
		{
			const String name = String(base).add(i == 1 ? String("") : String("").add(i)).add(".").add(extension);
			if (!fs::exists(fs::path(m_file.getFolder().cpp_str()) / name.cpp_str(), ec))
				return name;
		}
	}

	void SettingsWindow::new_disk(void)
	{
		u64 size = 0;
		if (!storage::parseSize(m_diskSize.getText(), size) || size == 0 || size > 0x100000000ull)
		{
			set_status("The new disk's size must be a number up to 4G: 64M, 1G, 8192K...", RedColor);
			return;
		}
		const String name = free_file("disk", "drd");
		const String path = m_file.resolve(name);
		String error = "";
		if (!storage::createDiskFile(path, size, error))
		{
			std::error_code ec;
			fs::remove(path.cpp_str(), ec);
			set_status(error, RedColor);
			return;
		}
		m_created.push_back(path);
		m_file.settings.disks.push_back({ name, false });
		m_disks.setSelectedRow(cast<i32>(m_file.settings.disks.size()) - 1);
		set_status(String("Made ").add(name).add(" (").add(storage::formatSize(size)).add("): empty, without partitions."), GreenColor);
		update_disks();
	}

	void SettingsWindow::remove_disk(void)
	{
		auto& disks = m_file.settings.disks;
		const i32 row = m_disks.getSelectedRow();
		if (row < 0 || row >= cast<i32>(disks.size()))
			return;
		disks.erase(disks.begin() + row);
		if (m_bootDisk > row)
			m_bootDisk--;
		else if (m_bootDisk == row)
			m_bootDisk = 0;
		m_disks.setSelectedRow(std::min(row, cast<i32>(disks.size()) - 1));
		update_disks();
	}

	void SettingsWindow::move_disk(i32 by)
	{
		auto& disks = m_file.settings.disks;
		const i32 row = m_disks.getSelectedRow(), to = row + by;
		if (row < 0 || to < 0 || std::max(row, to) >= cast<i32>(disks.size()))
			return;
		std::swap(disks[row], disks[to]);
		if (m_bootDisk == row)
			m_bootDisk = to;
		else if (m_bootDisk == to)
			m_bootDisk = row;
		m_disks.setSelectedRow(to);
		update_disks();
	}

	void SettingsWindow::new_cmos(void)
	{
		const String name = free_file("cmos", "dr");
		std::error_code ec;
		if (!fs::copy_file(AppPaths::resource("dragon/default_cmos.dr").cpp_str(), m_file.resolve(name).cpp_str(), ec) || ec)
		{
			set_status(String("Unable to make ").add(m_file.resolve(name)), RedColor);
			return;
		}
		m_created.push_back(m_file.resolve(name));
		m_cmos.setText(name);
		set_status(String("Made ").add(name).add(" with the default settings."), GreenColor);
	}

	void SettingsWindow::browse_file(FieldInput& field, const String& kind, const stdvec<String>& extensions)
	{
		const String path = getWindow().showOpenFileDialog({ { kind, extensions }, { "All files", { "*" } } });
		if (path != "")
			field.setText(m_file.toStored(path));
	}

	void SettingsWindow::browse_folder(FieldInput& field)
	{
		const String path = getWindow().showOpenFolderDialog();
		if (path != "")
			field.setText(m_file.toStored(path));
	}

	void SettingsWindow::load_devices(void)
	{
		m_devices.clear();
		m_device.clearMenuItems();
		i32 selected = -1;
		for (const auto& device : osnd::MidiInput::getDevices())
		{
			if (device.name == m_file.settings.serialDevice)
				selected = cast<i32>(m_devices.size());
			m_devices.push_back(device.name);
			m_device.addMenuItem(device.name);
		}
		if (selected < 0 && m_file.settings.serialDevice != "")
		{
			selected = cast<i32>(m_devices.size());
			m_devices.push_back(m_file.settings.serialDevice);
			m_device.addMenuItem(String(m_file.settings.serialDevice).add("  (not connected)"));
		}
		if (m_devices.empty())
			m_device.addMenuItem("No MIDI input devices");
		m_device.setSelectedItem(std::max(0, selected));
	}
}
