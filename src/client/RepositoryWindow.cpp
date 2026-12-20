#include "RepositoryWindow.hpp"
#include "../tools/Arcane.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>

namespace dragon
{
	using namespace ogfx::gui;
	using namespace client_ui;
	namespace fs = std::filesystem;




	//RepositoryWindow::PackageView
	RepositoryWindow::PackageView::PackageView(Window& window) : DebugListView(window)
	{
		setTypeName("dragon::PackageView");
		setColumns({ { "Package", 18 }, { "Version", 12 }, { "Kind", 8 }, { "Summary", 40 } });
		setFontSize(16);
	}

	void RepositoryWindow::PackageView::drawCell(ogfx::BasicRenderer2D& gfx, i32 row, i32 column, const Rectangle& bounds)
	{
		const tPackage& package = m_packages[row];
		const String* texts[] = { &package.name, &package.version, &package.kind, &package.summary };
		text(gfx, *texts[std::clamp(column, 0, 3)], bounds.x, bounds.y, column == 0 ? DebugListView::TextColor : DimTextColor);
	}




	//RepositoryWindow
	RepositoryWindow::RepositoryWindow(Window& window, ConfirmDialog& confirm) : SubWindow(window, "Package repositories"), m_confirm(confirm)
	{
		setButtons(SubWindow::Buttons::Close | SubWindow::Buttons::Maximize | SubWindow::Buttons::Minimize);
	}

	void RepositoryWindow::build(void)
	{
		auto l_button = [this](Button& button, const String& text, const String& tooltip, std::function<void(void)> action) {
			addWidget(button);
			disk_ui::setupButton(button, text, tooltip);
			button.setCallback(eCallback::ActionPerformed, [action](const Event&) { action(); });
		};
		addWidget(m_folderTitle);
		disk_ui::place(m_folderTitle, 0, 0, 0, 0, 8, 6, 100, 36);
		m_folderTitle.setText("Repository");
		addWidget(m_folderInput);
		disk_ui::place(m_folderInput, 0, 0, 1, 0, 104, 6, -216, 36);
		m_folderInput.setFontSize(15);
		m_folderInput.setCommitCallback([this](FieldInput& field) {
			if (field.getText().new_trim() != m_folder)
				open_folder(field.getText().new_trim());
		});
		l_button(m_openButton, "Open...", "The folder of a repository", [this](void) {
			const String folder = getWindow().showOpenFolderDialog();
			if (folder != "")
				open_folder(folder);
		});
		disk_ui::place(m_openButton, 1, 0, 1, 0, -208, 6, -112, 36);
		l_button(m_newButton, "New...", "Makes a repository in an empty folder (and the key, when its file doesn't exist)", [this](void) { new_repository(); });
		disk_ui::place(m_newButton, 1, 0, 1, 0, -104, 6, -8, 36);
		addWidget(m_keyTitle);
		disk_ui::place(m_keyTitle, 0, 0, 0, 0, 8, 42, 100, 72);
		m_keyTitle.setText("Private key");
		addWidget(m_keyInput);
		disk_ui::place(m_keyInput, 0, 0, 1, 0, 104, 42, -112, 72);
		m_keyInput.setFontSize(15);
		m_keyInput.setTooltipText("The file of the key that signs the repository (not in its folder, which is published)");
		m_keyInput.enableTooltip();
		m_keyInput.setCommitCallback([this](FieldInput&) { update_enabled(); });
		l_button(m_keyButton, "Browse...", "", [this](void) {
			const String path = getWindow().showOpenFileDialog({ { "Keys", { "pem" } }, { "All files", { "*" } } });
			if (path != "")
				m_keyInput.setText(path);
			update_enabled();
		});
		disk_ui::place(m_keyButton, 1, 0, 1, 0, -104, 42, -8, 72);
		addWidget(m_info);
		disk_ui::place(m_info, 0, 0, 1, 0, 8, 80, -8, 102);
		addWidget(m_packages);
		disk_ui::place(m_packages, 0, 0, 1, 1, 8, 106, -8, -236);
		m_packages.setSelectCallback([this](void) { update_enabled(); });
		l_button(m_addButton, "Add package...", "Packs what a description file says, and adds it (or its new version)", [this](void) { add_package(); });
		disk_ui::place(m_addButton, 0, 1, 0, 1, 8, -228, 138, -198);
		l_button(m_removeButton, "Remove...", "Takes the selected package out of the index", [this](void) { remove_package(); });
		disk_ui::place(m_removeButton, 0, 1, 0, 1, 146, -228, 246, -198);
		l_button(m_signButton, "Sign", "Signs the index with the private key", [this](void) { run({ "repo", "sign", m_folder, "--key", m_keyInput.getText().new_trim() }); });
		disk_ui::place(m_signButton, 0, 1, 0, 1, 254, -228, 334, -198);
		l_button(m_checkButton, "Check", "Checks the signature, the files and the dependencies", [this](void) { run({ "repo", "check", m_folder }); });
		disk_ui::place(m_checkButton, 0, 1, 0, 1, 342, -228, 422, -198);
		l_button(m_showButton, "Look in a package...", "What is in an .arc file", [this](void) { show_package(); });
		disk_ui::place(m_showButton, 1, 1, 1, 1, -168, -228, -8, -198);
		addWidget(m_output);
		disk_ui::place(m_output, 0, 1, 1, 1, 8, -190, -8, -8);
		m_output.setEmptyText("What the commands print.");
		disk_ui::setTabOrder({ &m_folderInput, &m_openButton, &m_newButton, &m_keyInput, &m_keyButton, &m_packages, &m_addButton, &m_removeButton, &m_signButton, &m_checkButton, &m_showButton, &m_output });
		update_enabled();
	}

	void RepositoryWindow::show(void)
	{
		open();
		disk_ui::fitSubWindow(*this, 900, 640, m_placed);
		load_index();
	}

	void RepositoryWindow::onUpdate(void)
	{
		SubWindow::onUpdate();
		if (!m_running)
			return;
		const bool running = m_process->isRunning();
		const String text = m_process->read();
		if (text != "")
		{
			m_output.append(text);
			m_output.scrollToBottom();
		}
		if (running)
			return;
		m_running = false;
		if (m_process->getExitCode() != 0)
			m_output.append(String("(It failed: ").add(m_process->getExitCode()).add(")\n"));
		m_output.scrollToBottom();
		load_index();
	}

	void RepositoryWindow::open_folder(const String& folder)
	{
		m_folder = folder;
		m_folderInput.setText(folder);
		load_index();
	}

	void RepositoryWindow::load_index(void)
	{
		m_isRepository = false;
		stdvec<tPackage> packages;
		if (m_folder == "")
			m_info.setMessage("Open a repository's folder, or make a new one.", DimColor);
		else
		{
			const fs::path arc = fs::path(m_folder.cpp_str()) / "arc";
			std::ifstream file(arc / "index", std::ios::binary);
			std::ostringstream content;
			content << file.rdbuf();
			arcane::Index index;
			std::string error;
			if (!file)
				m_info.setMessage("This folder isn't a repository: it has no arc/index.", YellowColor);
			else if (!index.read(content.str(), error))
				m_info.setMessage(String("arc/index: ").add(String(error)), RedColor);
			else
			{
				m_isRepository = true;
				for (const auto& entry : index.entries)
					packages.push_back({ entry.get("package"), entry.get("version"), entry.get("kind"), entry.get("summary") });
				const std::string name = index.info.get("name");
				std::error_code ec;
				const bool isSigned = fs::exists(arc / "index.sig", ec);
				m_info.setMessage(String(name == "" ? "Repository" : name).add(": ").add(cast<u64>(packages.size())).add(packages.size() == 1 ? " entry" : " entries").add(", change number ").add(cast<u64>(index.serial())).add(isSigned ? "" : ", not signed"), isSigned ? TextColor : YellowColor);
			}
		}
		m_packages.setPackages(packages);
		update_enabled();
	}

	void RepositoryWindow::update_enabled(void)
	{
		const bool ready = m_isRepository && !m_running;
		m_newButton.enable(!m_running);
		m_addButton.enable(ready);
		m_removeButton.enable(ready && m_packages.getSelected() != nullptr);
		m_signButton.enable(ready && m_keyInput.getText().new_trim() != "");
		m_checkButton.enable(ready);
		m_showButton.enable(!m_running);
	}

	void RepositoryWindow::run(const stdvec<String>& arguments)
	{
		if (m_running)
			return;
		m_output.append("\n> dtools");
		for (const auto& argument : arguments)
			m_output.append(argument.contains(" ") ? String(" \"").add(argument).add("\"") : String(" ").add(argument));
		m_output.append("\n");
		String error = "";
		m_process = std::make_unique<ChildProcess>();
		m_running = m_process->start("dtools", arguments, "", error);
		if (!m_running)
			m_output.append(String(error).add("\n"));
		update_enabled();
	}

	void RepositoryWindow::new_repository(void)
	{
		const String key = m_keyInput.getText().new_trim();
		if (key == "")
		{
			m_info.setMessage("First the private key's file: one you have, or the path of a new one (outside the repository's folder).", YellowColor);
			return;
		}
		const String folder = getWindow().showOpenFolderDialog();
		if (folder == "")
			return;
		m_confirm.askText("New repository", String("A new repository in ").add(folder).add(", signed with ").add(key).add(". Its name, as arc shows it:"), "My repository", "Create",
			[](const String& name) { return name == "" ? String("It needs a name.") : String(""); },
			[this, folder, key](const String& name) {
				m_folder = folder;
				m_folderInput.setText(folder);
				run({ "repo", "new", folder, "--key", key, "--name", name });
			});
	}

	void RepositoryWindow::add_package(void)
	{
		const String description = getWindow().showOpenFileDialog({ { "All files", { "*" } } });
		if (description == "")
			return;
		stdvec<String> arguments { "repo", "add", m_folder, description };
		if (const String key = m_keyInput.getText().new_trim(); key != "")
		{
			arguments.push_back("--key");
			arguments.push_back(key);
		}
		run(arguments);
	}

	void RepositoryWindow::remove_package(void)
	{
		const tPackage* selected = m_packages.getSelected();
		if (selected == nullptr)
			return;
		const tPackage package = *selected;
		m_confirm.ask("Remove package", String("Remove ").add(package.name).add(" ").add(package.version).add(" (").add(package.kind).add(") from the repository, and delete its file?"), "Remove", true, [this, package](const String&) {
			stdvec<String> arguments { "repo", "remove", m_folder, package.version == "" ? package.name : String(package.name).add("=").add(package.version), "--delete-files" };
			if (package.kind == "source" || package.kind == "binary")
				arguments.push_back(String("--").add(package.kind));
			if (const String key = m_keyInput.getText().new_trim(); key != "")
			{
				arguments.push_back("--key");
				arguments.push_back(key);
			}
			run(arguments);
		});
	}

	void RepositoryWindow::show_package(void)
	{
		const String path = getWindow().showOpenFileDialog({ { "Arcane packages", { "arc" } }, { "All files", { "*" } } });
		if (path != "")
			run({ "repo", "show", path });
	}
}
