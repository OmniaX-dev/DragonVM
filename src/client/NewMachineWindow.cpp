#include "NewMachineWindow.hpp"
#include "../tools/GlobalData.hpp"
#include <filesystem>

namespace dragon
{
	using namespace ogfx::gui;
	using namespace client_ui;

	NewMachineWindow::NewMachineWindow(Window& window, MachineLibrary& library) : SubWindow(window, "New machine"), m_library(library)
	{
		setButtons(SubWindow::Buttons::Close);
		disableResizable();
	}

	void NewMachineWindow::build(void)
	{
		addWidget(m_page);
		disk_ui::place(m_page, 0, 0, 1, 1, 0, 0, 0, -50);
		m_page.row("Name", m_name, 0, "The machine's files go in a folder with this name.");
		m_page.row("Memory", m_memory, 150, "From 20 to 239 MiB (at most 245696 KiB).");
		m_page.row("Clock", m_clock, 150, "Instructions a second: 5 MHz, 800 kHz...");
		m_disk.addMenuItem("A new, empty one");
		m_disk.addMenuItem("A copy of an image");
		m_disk.addMenuItem("An image, used where it is");
		m_disk.setItemCallback([this](const ContextMenu::Entry&) { update_enabled(); });
		m_page.row("Disk", m_disk, 280, "An empty disk has no system to start: for a machine with DragonOS, pick an image of it.");
		m_page.row("Size", m_size, 150, "Of the new disk: 64M, 1G, 8192K...");
		disk_ui::setupButton(m_browseButton, "Browse...", "");
		m_browseButton.setCallback(eCallback::ActionPerformed, [this](const Event&) { browse(); });
		m_page.row("Image", m_file, 0, "", &m_browseButton);
		addWidget(m_status);
		disk_ui::place(m_status, 0, 1, 1, 1, 12, -44, -250, -2);
		addWidget(m_cancelButton);
		disk_ui::place(m_cancelButton, 1, 1, 1, 1, -110, -38, -8, -8);
		disk_ui::setupButton(m_cancelButton, "Cancel", "");
		m_cancelButton.setCallback(eCallback::ActionPerformed, [this](const Event&) { close(); });
		m_createButton.addThemeID("primary");
		addWidget(m_createButton);
		disk_ui::place(m_createButton, 1, 1, 1, 1, -234, -38, -118, -8);
		disk_ui::setupButton(m_createButton, "Create", "");
		m_createButton.setCallback(eCallback::ActionPerformed, [this](const Event&) { create(); });
		for (FieldInput* input : { &m_name, &m_memory, &m_clock, &m_size, &m_file })
		{
			input->setCommitCallback([this](FieldInput& field) {
				if (field.isFocused())		// (Return, not the focus that goes elsewhere)
					create();
			});
		}
		stdvec<Widget*> order = m_page.getFields();
		order.push_back(&m_createButton);
		order.push_back(&m_cancelButton);
		disk_ui::setTabOrder(order);
	}

	void NewMachineWindow::openNew(void)
	{
		if (getParent() != nullptr && isVisible())
		{
			bringToFront();
			return;
		}
		String name = "Dragon";
		for (i32 i = 2; m_library.checkName(name) != "" && i < 1000; i++)
			name = String("Dragon ").add(i);
		const tNewMachine standard;
		m_name.setText(name);
		m_memory.setText(formatMemory(standard.memoryKB));
		m_clock.setText(formatClock(standard.clockRate));
		m_disk.setSelectedItem(0);
		m_size.setText("64M");
		m_file.setText("");
		m_status.setText("");
		update_enabled();
		open();
		setSize(640, 500);
		centerInParent();
		m_name.selectAll();
		getWindow().getFocusManager().requestFocus(m_name);
	}

	void NewMachineWindow::update_enabled(void)
	{
		const bool empty = m_disk.getSelectedEntry().id <= 0;
		m_size.enable(empty);
		m_file.enable(!empty);
		m_browseButton.enable(!empty);
	}

	void NewMachineWindow::browse(void)
	{
		const String path = getWindow().showOpenFileDialog({ { "Disk images", { "drd", "dr" } }, { "All files", { "*" } } });
		if (path != "")
			m_file.setText(path);
	}

	void NewMachineWindow::create(void)
	{
		tNewMachine info;
		info.name = m_name.getText().new_trim();
		info.disk = cast<tNewMachine::eDisk>(std::max(0, m_disk.getSelectedEntry().id));
		std::error_code ec;
		info.diskFile = m_file.getText().new_trim() == "" ? String("") : String(std::filesystem::absolute(m_file.getText().new_trim().cpp_str(), ec).generic_string());
		String error = "";
		if (!parseMemory(m_memory.getText(), info.memoryKB))
			error = "The memory isn't a size (128 MiB, 65536 KiB).";
		else if (!parseClock(m_clock.getText(), info.clockRate))
			error = "The clock isn't a frequency (5 MHz, 800 kHz).";
		else if (info.disk == tNewMachine::eDisk::New && (!storage::parseSize(m_size.getText(), info.diskSize) || info.diskSize == 0 || info.diskSize > 0x100000000ull))
			error = "The disk's size must be a number up to 4G: 64M, 8192K...";
		else if (info.disk != tNewMachine::eDisk::New && info.diskFile == "")
			error = "Which disk image?";
		const String path = (error == "" ? m_library.create(info, error) : String(""));
		if (path == "")
		{
			m_status.setText(error, RedColor);
			return;
		}
		close();
		if (m_onCreated)
			m_onCreated(path);
	}
}
