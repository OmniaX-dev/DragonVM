#include "ClientWidgets.hpp"
#include "../tools/SDLInclude.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>

namespace dragon
{
	using namespace ogfx::gui;

	namespace client_ui
	{
		void drawIcon(ogfx::BasicRenderer2D& gfx, eIcon icon, const Rectangle& area, const Color& color)
		{
			// On a 24 x 24 grid.
			const f32 k = std::min(area.w, area.h) / 24.0f;
			const f32 ox = area.x + (area.w - 24 * k) * 0.5f, oy = area.y + (area.h - 24 * k) * 0.5f;
			auto p = [&](f32 x, f32 y) { return Vec2 { ox + x * k, oy + y * k }; };
			auto r = [&](f32 x, f32 y, f32 w, f32 h) { return Rectangle { ox + x * k, oy + y * k, w * k, h * k }; };
			const i32 t = std::max(1, cast<i32>(std::lround(1.6f * k)));
			switch (icon)
			{
				case eIcon::New:
					gfx.drawRoundRect(r(3, 3, 18, 18), color, 3 * k, t);
					gfx.drawLine({ p(12, 7.5f), p(12, 16.5f) }, color, t);
					gfx.drawLine({ p(7.5f, 12), p(16.5f, 12) }, color, t);
					break;
				case eIcon::Open:
					gfx.drawLine({ p(3, 19), p(3, 5) }, color, t);
					gfx.drawLine({ p(3, 5), p(9, 5) }, color, t);
					gfx.drawLine({ p(9, 5), p(11, 8) }, color, t);
					gfx.drawLine({ p(11, 8), p(19, 8) }, color, t);
					gfx.drawLine({ p(19, 8), p(19, 11) }, color, t);
					gfx.drawLine({ p(3, 19), p(6, 11) }, color, t);
					gfx.drawLine({ p(6, 11), p(22, 11) }, color, t);
					gfx.drawLine({ p(22, 11), p(19, 19) }, color, t);
					gfx.drawLine({ p(19, 19), p(3, 19) }, color, t);
					break;
				case eIcon::Settings:
					for (i32 i = 0; i < 3; i++)
					{
						const f32 y = 6.0f + i * 6, x = (i == 1 ? 15.0f : 8.0f);
						gfx.drawLine({ p(3, y), p(21, y) }, color, t);
						gfx.fillCircle(p(x, y), 2.6f * k, color);
					}
					break;
				case eIcon::Start:
					gfx.fillTriangle(p(6, 3.5f), p(6, 20.5f), p(20.5f, 12), color);
					break;
				case eIcon::Debug:
					gfx.drawEllipse(r(7, 7, 10, 13), color, t);
					gfx.drawLine({ p(12, 8), p(12, 19) }, color, t);
					gfx.drawLine({ p(9, 7), p(7, 3.5f) }, color, t);
					gfx.drawLine({ p(15, 7), p(17, 3.5f) }, color, t);
					for (i32 i = 0; i < 3; i++)
					{
						gfx.drawLine({ p(7.5f, 10.0f + i * 3.5f), p(3, 8.5f + i * 5) }, color, t);
						gfx.drawLine({ p(16.5f, 10.0f + i * 3.5f), p(21, 8.5f + i * 5) }, color, t);
					}
					break;
				case eIcon::PowerOff:
				{
					Vec2 last = p(0, 0);
					for (i32 i = 0; i <= 24; i++)
					{
						const f32 angle = (-50.0f + i * 280.0f / 24) * 3.14159265f / 180;
						const Vec2 at = p(12 + 8.5f * std::cos(angle), 13 + 8.5f * std::sin(angle));
						if (i > 0)
							gfx.drawLine({ last, at }, color, t);
						last = at;
					}
					gfx.drawLine({ p(12, 3), p(12, 12) }, color, t);
					break;
				}
				case eIcon::Disk:
					gfx.drawRoundRect(r(4, 2.5f, 16, 19), color, 2.5f * k, t);
					gfx.drawCircle(p(12, 10), 5 * k, color, t);
					gfx.fillCircle(p(12, 10), 1.5f * k, color);
					gfx.drawLine({ p(7.5f, 18), p(12, 18) }, color, t);
					break;
				case eIcon::Chip:
					gfx.drawRoundRect(r(6, 6, 12, 12), color, 1.5f * k, t);
					gfx.drawRect(r(9.5f, 9.5f, 5, 5), color, t);
					for (i32 i = 0; i < 3; i++)
					{
						const f32 at = 8.5f + i * 3.5f;
						gfx.drawLine({ p(at, 2.5f), p(at, 6) }, color, t);
						gfx.drawLine({ p(at, 18), p(at, 21.5f) }, color, t);
						gfx.drawLine({ p(2.5f, at), p(6, at) }, color, t);
						gfx.drawLine({ p(18, at), p(21.5f, at) }, color, t);
					}
					break;
				case eIcon::Package:
					gfx.drawLine({ p(12, 2.5f), p(21, 7) }, color, t);
					gfx.drawLine({ p(21, 7), p(21, 17) }, color, t);
					gfx.drawLine({ p(21, 17), p(12, 21.5f) }, color, t);
					gfx.drawLine({ p(12, 21.5f), p(3, 17) }, color, t);
					gfx.drawLine({ p(3, 17), p(3, 7) }, color, t);
					gfx.drawLine({ p(3, 7), p(12, 2.5f) }, color, t);
					gfx.drawLine({ p(3, 7), p(12, 11.5f) }, color, t);
					gfx.drawLine({ p(21, 7), p(12, 11.5f) }, color, t);
					gfx.drawLine({ p(12, 11.5f), p(12, 21.5f) }, color, t);
					break;
				case eIcon::Monitor:
					gfx.drawRoundRect(r(2.5f, 4, 19, 13), color, 2 * k, t);
					gfx.drawLine({ p(8, 20.5f), p(16, 20.5f) }, color, t);
					gfx.drawLine({ p(12, 17), p(12, 20.5f) }, color, t);
					break;
			}
		}

		String formatMemory(i64 kb)
		{
			return kb % 1024 == 0 ? String("").add(kb / 1024).add(" MiB") : String("").add(kb).add(" KiB");
		}

		// A number and its unit's text ("1.5", "mhz").
		static bool split_number(const String& text, f64& outValue, std::string& outUnit)
		{
			const std::string value = text.new_trim().toLower().cpp_str();
			const size_t end = std::min(value.find_first_not_of("0123456789."), value.size());
			if (end == 0 || value.find_first_of("0123456789") == std::string::npos || std::count(value.begin(), value.begin() + end, '.') > 1 || end > 15)
				return false;
			outValue = 0;
			f64 scale = 0;
			for (size_t i = 0; i < end; i++)	// (not strtod: it follows the system's language)
			{
				if (value[i] == '.')
					scale = 1;
				else
				{
					outValue = outValue * 10 + (value[i] - '0');
					scale *= 10;
				}
			}
			if (scale > 1)
				outValue /= scale;
			const size_t unit = value.find_first_not_of(' ', end);
			outUnit = (unit == std::string::npos ? "" : value.substr(unit));
			return true;
		}

		bool parseMemory(const String& text, i64& outKB)
		{
			f64 value = 0;
			std::string unit;
			if (!split_number(text, value, unit))
				return false;
			if (unit == "" || unit == "m" || unit == "mb" || unit == "mib")
				value *= 1024;
			else if (unit != "k" && unit != "kb" && unit != "kib")
				return false;
			outKB = std::llround(value);
			return true;
		}

		String formatClock(i64 hz)
		{
			if (hz >= 1000000 && hz % 10000 == 0)
				return hz % 1000000 == 0 ? String("").add(hz / 1000000).add(" MHz") : String("").add(cast<f64>(hz) / 1000000, 2).add(" MHz");
			if (hz >= 1000 && hz % 1000 == 0)
				return String("").add(hz / 1000).add(" kHz");
			return String("").add(hz).add(" Hz");
		}

		bool parseClock(const String& text, i64& outHz)
		{
			f64 value = 0;
			std::string unit;
			if (!split_number(text, value, unit))
				return false;
			if (unit == "k" || unit == "khz")
				value *= 1e3;
			else if (unit == "m" || unit == "mhz")
				value *= 1e6;
			else if (unit == "g" || unit == "ghz")
				value *= 1e9;
			else if (unit != "" && unit != "hz")
				return false;
			outHz = std::llround(value);
			return true;
		}

		stdvec<String> wrap(ogfx::BasicRenderer2D& gfx, const String& text, f32 width, i32 fontSize)
		{
			stdvec<String> lines;
			std::string line;
			auto l_fits = [&](const std::string& value) { return gfx.getStringDimensions(value, fontSize).x <= width; };
			auto l_word = [&](std::string word) {
				if (!line.empty() && l_fits(line + " " + word))
				{
					line += " " + word;
					return;
				}
				if (!line.empty())
					lines.push_back(line);
				// Longer than a line (a path): cut where it has to.
				while (word.size() > 1 && !l_fits(word))
				{
					size_t count = word.size() - 1;
					while (count > 1 && (!l_fits(word.substr(0, count)) || (word[count] & 0xC0) == 0x80))
						count--;
					lines.push_back(word.substr(0, count));
					word = word.substr(count);
				}
				line = word;
			};
			std::string word;
			for (const char c : text.cpp_str() + "\n")
			{
				if (c != ' ' && c != '\n')
				{
					word += c;
					continue;
				}
				if (!word.empty())
					l_word(word);
				word.clear();
				if (c == '\n')
				{
					lines.push_back(line);
					line.clear();
				}
			}
			return lines;
		}

		String fit(ogfx::BasicRenderer2D& gfx, const String& text, f32 width, i32 fontSize)
		{
			if (gfx.getStringDimensions(text, fontSize).x <= width)
				return text;
			const std::string& value = text.cpp_str();
			size_t keep = value.size();
			while (keep > 4)
			{
				keep -= std::max<size_t>(1, keep / 24);
				size_t head = keep / 3, tail = value.size() - (keep - keep / 3);
				while (head > 0 && (value[head] & 0xC0) == 0x80)
					head--;
				while (tail < value.size() && (value[tail] & 0xC0) == 0x80)
					tail++;
				const std::string cut = value.substr(0, head) + "..." + value.substr(tail);
				if (gfx.getStringDimensions(cut, fontSize).x <= width)
					return cut;
			}
			return "...";
		}
	}

	using namespace client_ui;

	// (The theme has none of the categories below: the widgets draw their own colors.)




	//BarBackground
	BarBackground::BarBackground(Window& window, bool lineAbove) : Widget({ 0, 0, 0, 0 }, window), m_lineAbove(lineAbove)
	{
		setTypeName("dragon::BarBackground");
		setStylesheetCategoryName("dragonBarBackground");
		disableChildren();
		disableFocus();
		validate();
	}

	void BarBackground::onDraw(ogfx::BasicRenderer2D& gfx)
	{
		const Rectangle b = getGlobalBounds();
		gfx.fillRect(b, PanelColor);
		const f32 y = m_lineAbove ? b.y : b.y + b.h - 1;
		gfx.fillRect({ b.x, y, b.w, 1 }, LineColor);
	}




	//ActionButton
	ActionButton::ActionButton(Window& window) : Widget({ 0, 0, 0, 0 }, window)
	{
		setTypeName("dragon::ActionButton");
		setStylesheetCategoryName("dragonActionButton");
		disableChildren();
		validate();
	}

	void ActionButton::setup(eIcon icon, const String& text, const String& tooltip, std::function<void(void)> action, const Color& color)
	{
		setIcon(icon, text, color);
		m_action = std::move(action);
		setCallback(eCallback::ActionPerformed, [this](const Event&) { if (isEnabled() && m_action) m_action(); });		// (Return, Space)
		setTooltipText(tooltip);
		enableTooltip();
	}

	void ActionButton::onDraw(ogfx::BasicRenderer2D& gfx)
	{
		const Rectangle b = getGlobalBounds();
		const bool hovered = isEnabled() && isMouseInside();
		if (hovered)
			gfx.fillRoundRect(b, m_pressed ? SelectionColor : Color(255, 255, 255, 18), 5);
		const Color color = isEnabled() ? m_color : Color(84, 92, 86);
		drawIcon(gfx, m_icon, { b.x, b.y + 7, b.w, 26 }, color);
		gfx.drawCenteredString(m_text, Rectangle { b.x, b.y + 36, b.w, b.h - 38 }, isEnabled() ? TextColor : Color(96, 104, 98), 14);
	}

	void ActionButton::onMousePressed(const Event& event)
	{
		m_pressed = (event.mouse->button == ogfx::MouseEventData::eButton::Left && isEnabled());
		getWindow().getFocusManager().clearFocus();		// (only Tab gives it the focus)
	}

	void ActionButton::onMouseReleased(const Event& event)
	{
		const bool pressed = m_pressed;
		m_pressed = false;
		if (pressed && isInside(getGlobalBounds(), event) && m_action)
			m_action();
	}




	//WrappedText
	WrappedText::WrappedText(Window& window) : Widget({ 0, 0, 0, 0 }, window)
	{
		setTypeName("dragon::WrappedText");
		setStylesheetCategoryName("dragonWrappedText");
		disableChildren();
		disableFocus();
		validate();
	}

	void WrappedText::onDraw(ogfx::BasicRenderer2D& gfx)
	{
		if (m_text == "")
			return;
		const Rectangle b = getGlobalBounds();
		gfx.pushClippingRect(b, true);
		const f32 lineHeight = gfx.getStringDimensions("Ag", m_size).y + 3;
		f32 y = b.y;
		for (const auto& line : wrap(gfx, m_text, b.w, m_size))
		{
			gfx.drawString(line, { b.x, y }, m_color, m_size);
			y += lineHeight;
		}
		gfx.popClippingRect();
	}




	//MachineListView
	MachineListView::MachineListView(Window& window) : Widget({ 0, 0, 0, 0 }, window)
	{
		setTypeName("dragon::MachineListView");
		setStylesheetCategoryName("dragonMachineListView");
		disableChildren();
		enableFocus();
		validate();
	}

	void MachineListView::setMachines(const stdvec<std::shared_ptr<tMachine>>& machines)
	{
		m_machines = machines;
		clamp_scroll();
	}

	void MachineListView::select(const String& path)
	{
		const bool changed = path != m_selected;
		m_selected = path;
		for (size_t i = 0; i < m_machines.size(); i++)
		{
			if (m_machines[i]->path != path)
				continue;
			const f32 height = getGlobalBounds().h;
			if (height > 0)
				m_scroll = std::clamp(m_scroll, (i + 1) * RowHeight - height, i * RowHeight);
			clamp_scroll();
		}
		if (changed && m_onSelect)
			m_onSelect();
	}

	void MachineListView::clamp_scroll(void)
	{
		m_scroll = std::clamp(m_scroll, 0.0f, std::max(0.0f, m_machines.size() * RowHeight + 8 - getGlobalBounds().h));
	}

	i32 MachineListView::row_at(f32 y) const
	{
		const i32 row = cast<i32>(std::floor((y - getGlobalBounds().y - 4 + m_scroll) / RowHeight));
		return row >= 0 && row < cast<i32>(m_machines.size()) ? row : -1;
	}

	void MachineListView::onDraw(ogfx::BasicRenderer2D& gfx)
	{
		const Rectangle b = getGlobalBounds();
		gfx.fillRect(b, Color(21, 24, 22));
		gfx.fillRect({ b.x + b.w - 1, b.y, 1, b.h }, LineColor);
		gfx.pushClippingRect(b, true);
		if (m_machines.empty())
			gfx.drawString("No machines yet", { b.x + 16, b.y + 16 }, DimColor, 15);
		const Vec2 mouse = getWindow().getMousePosition();
		const i32 hovered = isMouseInside() ? row_at(mouse.y) : -1;
		for (size_t i = 0; i < m_machines.size(); i++)
		{
			const tMachine& machine = *m_machines[i];
			const Rectangle row { b.x + 4, b.y + 4 + i * RowHeight - m_scroll, b.w - 9, RowHeight - 4 };
			if (row.y > b.y + b.h || row.y + row.h < b.y)
				continue;
			if (machine.path == m_selected)
				gfx.fillRoundRect(row, SelectionColor, 5);
			else if (cast<i32>(i) == hovered)
				gfx.fillRoundRect(row, HoverColor, 5);
			String state = "Powered off";
			Color color = DimColor;
			if (machine.error != "")
			{
				state = "Can't be read";
				color = RedColor;
			}
			else if (machine.running)
			{
				state = "Running";
				color = GreenColor;
			}
			else if (!machine.canStart())
			{
				state = "Can't start: needs changes";
				color = YellowColor;
			}
			drawIcon(gfx, eIcon::Monitor, { row.x + 10, row.y + 11, 32, 32 }, machine.path == m_selected && color.r == DimColor.r ? TextColor : color);
			if (machine.running)
				drawIcon(gfx, eIcon::Start, { row.x + 20, row.y + 18, 12, 12 }, color);
			gfx.pushClippingRect({ row.x + 52, row.y, row.w - 58, row.h }, true);
			gfx.drawString(machine.getName(), { row.x + 52, row.y + 8 }, Color(236, 241, 237), 16);
			gfx.drawString(state, { row.x + 52, row.y + 30 }, machine.path == m_selected && color.r == DimColor.r ? Color(190, 205, 193) : color, 13);
			gfx.popClippingRect();
		}
		gfx.popClippingRect();
	}

	void MachineListView::onMousePressed(const Event& event)
	{
		const i32 row = row_at(event.mouse->position_y);
		if (row < 0)
			return;
		const String path = m_machines[row]->path;
		const bool left = event.mouse->button == ogfx::MouseEventData::eButton::Left;
		const u64 now = disk_ui::nowMs();
		const bool twice = left && row == m_lastClickRow && now - m_lastClickMs <= DebugListView::DoubleClickMs;
		m_lastClickMs = twice ? 0 : now;
		m_lastClickRow = row;
		select(path);
		if (twice && m_onActivate)
			m_onActivate();
		else if (event.mouse->button == ogfx::MouseEventData::eButton::Right && m_onMenu)
			m_onMenu({ event.mouse->position_x, event.mouse->position_y });
	}

	void MachineListView::onMouseScrolled(const Event& event)
	{
		m_scroll -= event.mouse->scrollAmount.y * RowHeight;
		clamp_scroll();
		event.handle();
	}

	void MachineListView::onKeyPressed(const Event& event)
	{
		const i32 key = event.keyboard->keyCode;
		i32 row = -1;
		for (size_t i = 0; i < m_machines.size(); i++)
			row = (m_machines[i]->path == m_selected ? cast<i32>(i) : row);
		if (key == ogfx::KeyCode::Up)
			row = std::max(0, row - 1);
		else if (key == ogfx::KeyCode::Down)
			row = std::min(cast<i32>(m_machines.size()) - 1, row + 1);
		else if (key == ogfx::KeyCode::Return)
		{
			if (row >= 0 && m_onActivate)
				m_onActivate();
			event.handle();
			return;
		}
		else
			return;
		if (row >= 0 && row < cast<i32>(m_machines.size()))
			select(m_machines[row]->path);
		event.handle();
	}




	//DetailsView
	DetailsView::DetailsView(Window& window) : Widget({ 0, 0, 0, 0 }, window)
	{
		setTypeName("dragon::DetailsView");
		setStylesheetCategoryName("dragonDetailsView");
		disableChildren();
		disableFocus();
		validate();
	}

	void DetailsView::setMachine(const tMachine* machine)
	{
		m_areas.clear();
		m_cards.clear();
		m_problems.clear();
		m_hasMachine = (machine != nullptr);
		if (machine == nullptr)
			return;
		if (m_path != machine->path)
			m_scroll = 0;
		m_name = machine->getName();
		m_path = machine->path;
		m_state = machine->running ? "Running" : machine->canStart() ? "Powered off" : "Can't start";
		m_stateColor = machine->running ? GreenColor : machine->canStart() ? DimColor : YellowColor;
		if (machine->error != "")
		{
			m_problems.push_back({ "", machine->error, RedColor });
			return;
		}
		for (const auto& problem : machine->problems)
			m_problems.push_back({ "", problem.message, problem.error ? RedColor : YellowColor });

		const auto& s = machine->file.settings;
		auto l_file = [](const String& path) { return String(std::filesystem::path(path.cpp_str()).filename().string()); };
		auto l_yes = [](bool value) { return String(value ? "Yes" : "No"); };
		auto l_list = [](const stdvec<String>& names) { String text = ""; for (const auto& n : names) text.add(text == "" ? "" : ", ").add(n); return text == "" ? String("none") : text; };
		String extensions = "";
		for (const auto& [on, name] : { std::pair { s.extmov, "extmov" }, { s.extalu, "extalu" }, { s.extfpu, "extfpu" } })
		{
			if (on)
				extensions.add(extensions == "" ? "" : ", ").add(name);
		}
		m_cards.push_back({ eSettingsPage::Processor, "Processor and memory", {
			{ "CPU", String(s.cpuModel).add(s.cores > 1 ? String(", ").add(s.cores).add(" cores") : String("")) },
			{ "Clock", formatClock(s.clockRate).add(s.fixedClock ? "" : " (not fixed)") },
			{ "Memory", formatMemory(s.memoryKB) },
			{ "Extensions", extensions == "" ? String("none") : extensions } } });
		Card disks { eSettingsPage::Disks, "Disks", {} };
		for (size_t i = 0; i < s.disks.size(); i++)
		{
			std::error_code ec;
			const u64 size = std::filesystem::file_size(machine->file.resolve(s.disks[i].file).cpp_str(), ec);
			String text = l_file(s.disks[i].file);
			text.add("  (").add(ec ? String("missing") : storage::formatSize(size)).add(s.disks[i].readOnly ? ", read only)" : ")");
			disks.rows.push_back({ String("Disk ").add(cast<u64>(i)), text, ec ? RedColor : disk_ui::ValueColor });
		}
		m_cards.push_back(disks);
		m_cards.push_back({ eSettingsPage::Display, "Display", {
			{ "Size", String("").add(s.columns).add(" x ").add(s.rows).add(" characters") },
			{ "Refresh", String("").add(s.redrawRate).add(" times a second") },
			{ "Palette", s.palette == 0 ? "Custom" : "BIOS" },
			{ "Pixels", s.gpuEnabled ? String("").add(s.gpuWidth).add(" x ").add(s.gpuHeight).add(s.gpuThread ? "" : ", no thread") : String("no GPU") },
			{ "Effects", s.crt && s.bloom ? "CRT, bloom" : s.crt ? "CRT" : s.bloom ? "Bloom" : "none" } } });
		m_cards.push_back({ eSettingsPage::Firmware, "Firmware", {
			{ "BIOS", s.bios == "" ? String("DragonVM's") : l_file(s.bios) },
			{ "CMOS", l_file(s.cmos) } } });
		m_cards.push_back({ eSettingsPage::Network, "Network", {
			{ "Access", s.network == "on" ? "Internet (HTTP, HTTPS)" : s.network == "folder" ? "A folder answers" : "None" },
			{ "Allowed", s.network == "off" ? String("-") : s.networkAllow.empty() ? String("every public address") : String("").add(cast<u64>(s.networkAllow.size())).add(s.networkAllow.size() == 1 ? " entry" : " entries") } } });
		m_cards.push_back({ eSettingsPage::Sharing, "Sharing", {
			{ "Clipboard", l_yes(s.clipboardShared) },
			{ "Folder", s.sharedFolder == "" ? String("none") : l_file(machine->file.resolve(s.sharedFolder)).add(s.sharedFolderWritable ? "" : "  (read only)") },
			{ "Host calls", l_list(s.hostServices) } } });
		m_cards.push_back({ eSettingsPage::Serial, "Serial port", {
			{ "Bound to", s.serial == "midi" ? String("MIDI: ").add(s.serialDevice) : String("nothing") } } });
	}

	void DetailsView::onDraw(ogfx::BasicRenderer2D& gfx)
	{
		const Rectangle b = getGlobalBounds();
		gfx.pushClippingRect(b, true);
		m_areas.clear();
		const f32 left = b.x + 24, width = b.w - 48;
		if (!m_hasMachine)
		{
			gfx.drawString("Welcome to DragonVM", { left, b.y + 24 }, TextColor, 24);
			f32 y = b.y + 66;
			for (const auto& line : wrap(gfx, "Press New to make a machine, or Open to add the .dvm file of one you have. Disks (empty ones, partitions, files) are made and changed with Disks.", width, 15))
			{
				gfx.drawString(line, { left, y }, DimColor, 15);
				y += 22;
			}
			gfx.popClippingRect();
			return;
		}
		m_scroll = std::clamp(m_scroll, 0.0f, std::max(0.0f, m_contentHeight - b.h));
		f32 y = b.y + 18 - m_scroll;
		const f32 stateWidth = gfx.getStringDimensions(m_state, 15).x + 28;
		gfx.drawString(fit(gfx, m_name, width - stateWidth - 20, 26), { left, y }, Color(240, 245, 241), 26);
		gfx.drawRoundRect({ left + width - stateWidth, y + 4, stateWidth, 26 }, m_stateColor, 13, 1);
		gfx.drawCenteredString(m_state, Rectangle { left + width - stateWidth, y + 4, stateWidth, 26 }, m_stateColor, 15);
		y += 38;
		gfx.drawString(fit(gfx, m_path, width, 14), { left, y }, DimColor, 14);
		y += 30;

		if (!m_problems.empty())
		{
			stdvec<std::pair<String, Color>> lines;
			for (const auto& problem : m_problems)
			{
				for (const auto& line : wrap(gfx, problem.value, width - 28, 14))
					lines.push_back({ line, problem.color });
			}
			const f32 height = lines.size() * 20 + 18;
			gfx.fillRoundRect({ left, y, width, height }, Color(46, 36, 32), 6);
			gfx.drawRoundRect({ left, y, width, height }, m_problems[0].color, 6, 1);
			for (size_t i = 0; i < lines.size(); i++)
				gfx.drawString(lines[i].first, { left + 14, y + 9 + i * 20 }, lines[i].second, 14);
			y += height + 14;
		}

		// Two columns, each card in the shorter one.
		const bool two = width >= 620;
		const f32 gap = 14, cardWidth = two ? (width - gap) * 0.5f : width;
		f32 columns[2] { y, y };
		const Vec2 mouse = getWindow().getMousePosition();
		for (const auto& card : m_cards)
		{
			const i32 column = two && columns[1] < columns[0] ? 1 : 0;
			const Rectangle area { left + column * (cardWidth + gap), columns[column], cardWidth, 44 + std::max<size_t>(1, card.rows.size()) * 23.0f };
			const bool hovered = isMouseInside() && area.contains(mouse, true);
			gfx.fillRoundRect(area, PanelColor, 6);
			gfx.drawRoundRect(area, hovered ? GreenColor : LineColor, 6, 1);
			gfx.drawString(card.title, { area.x + 14, area.y + 9 }, Color(172, 214, 178), 15);
			if (hovered)
			{
				const f32 w = gfx.getStringDimensions("Change", 13).x;
				gfx.drawString("Change", { area.x + area.w - w - 14, area.y + 10 }, GreenColor, 13);
			}
			for (size_t i = 0; i < card.rows.size(); i++)
			{
				const f32 rowY = area.y + 35 + i * 23;
				gfx.drawString(card.rows[i].name, { area.x + 14, rowY }, DimColor, 14);
				gfx.drawString(fit(gfx, card.rows[i].value, area.w - 124, 14), { area.x + 110, rowY }, card.rows[i].color, 14);
			}
			m_areas.push_back({ area, card.page });
			columns[column] += area.h + gap;
		}
		m_contentHeight = std::max(columns[0], columns[1]) + m_scroll - b.y + 10;
		gfx.popClippingRect();
	}

	void DetailsView::onMousePressed(const Event& event)
	{
		if (event.mouse->button != ogfx::MouseEventData::eButton::Left)
			return;
		for (const auto& [area, page] : stdvec<std::pair<Rectangle, eSettingsPage>>(m_areas))
		{
			if (isInside(area, event) && m_onCard)
				return m_onCard(page);
		}
	}

	void DetailsView::onMouseScrolled(const Event& event)
	{
		m_scroll -= event.mouse->scrollAmount.y * 46;
		event.handle();
	}




	//ConfirmDialog
	ConfirmDialog::ConfirmDialog(Window& window) : SubWindow(window, "")
	{
		setButtons(SubWindow::Buttons::Close);
		disableResizable();
		setModal();
	}

	void ConfirmDialog::build(void)
	{
		addWidget(m_text);
		disk_ui::place(m_text, 0, 0, 1, 1, 12, 8, -12, -50);
		m_text.setTextSize(15);
		addWidget(m_input);
		disk_ui::place(m_input, 0, 1, 1, 1, 12, -112, -12, -82);
		m_input.setFontSize(15);
		m_input.setCommitCallback([this](FieldInput& field) {
			if (field.isFocused())
				confirm();
		});
		addWidget(m_error);
		disk_ui::place(m_error, 0, 1, 1, 1, 12, -76, -12, -42);
		addWidget(m_cancelButton);
		disk_ui::place(m_cancelButton, 1, 1, 1, 1, -110, -38, -8, -8);
		disk_ui::setupButton(m_cancelButton, "Cancel", "");
		m_cancelButton.setCallback(Widget::eCallback::ActionPerformed, [this](const Event&) { close(); });
		for (Button* button : { &m_actionButton, &m_dangerButton })
		{
			button->addThemeID(button == &m_actionButton ? "primary" : "danger");
			addWidget(*button);
			disk_ui::place(*button, 1, 1, 1, 1, -270, -38, -118, -8);
			disk_ui::setupButton(*button, "", "");
			button->setCallback(Widget::eCallback::ActionPerformed, [this](const Event&) { confirm(); });
		}
		disk_ui::setTabOrder({ &m_input, &m_actionButton, &m_dangerButton, &m_cancelButton });
	}

	void ConfirmDialog::show(const String& title, const String& text, const String& action, bool danger, Callback callback)
	{
		setTitle(title);
		m_text.setText(text, TextColor);
		m_error.setText("");
		m_callback = std::move(callback);
		m_actionButton.setText(action);
		m_dangerButton.setText(action);
		m_actionButton.setVisible(!danger);
		m_dangerButton.setVisible(danger);
		m_input.setVisible(m_withText);
		open();
		const std::string value = text.cpp_str();
		setSize(540, m_withText ? 250.0f : 150.0f + std::count(value.begin(), value.end(), '\n') * 22.0f + value.size() / 70 * 22.0f);
		centerInParent();
	}

	void ConfirmDialog::ask(const String& title, const String& text, const String& action, bool danger, Callback callback)
	{
		m_withText = false;
		m_check = nullptr;
		show(title, text, action, danger, std::move(callback));
		getWindow().getFocusManager().requestFocus(danger ? m_cancelButton : m_actionButton);
	}

	void ConfirmDialog::askText(const String& title, const String& text, const String& initial, const String& action, std::function<String(const String&)> check, Callback callback)
	{
		m_withText = true;
		m_check = std::move(check);
		show(title, text, action, false, std::move(callback));
		m_input.setText(initial);
		m_input.selectAll();
		getWindow().getFocusManager().requestFocus(m_input);
	}

	void ConfirmDialog::confirm(void)
	{
		const String text = m_withText ? m_input.getText().new_trim() : String("");
		const String problem = m_check ? m_check(text) : String("");
		if (problem != "")
		{
			m_error.setText(problem, RedColor);
			return;
		}
		close();
		if (const Callback callback = m_callback; callback)
			callback(text);
	}




	//TextWindow
	TextWindow::TextWindow(Window& window) : SubWindow(window, "")
	{
		setButtons(SubWindow::Buttons::Close | SubWindow::Buttons::Maximize);
	}

	void TextWindow::build(void)
	{
		addWidget(m_view);
		disk_ui::place(m_view, 0, 0, 1, 1, 4, 4, -4, -44);
		addWidget(m_copyButton);
		disk_ui::place(m_copyButton, 1, 1, 1, 1, -216, -36, -112, -6);
		disk_ui::setupButton(m_copyButton, "Copy", "Copies the text to the clipboard");
		m_copyButton.setCallback(Widget::eCallback::ActionPerformed, [this](const Event&) { SDL_SetClipboardText(m_view.getAll().c_str()); });
		addWidget(m_closeButton);
		disk_ui::place(m_closeButton, 1, 1, 1, 1, -106, -36, -4, -6);
		disk_ui::setupButton(m_closeButton, "Close", "");
		m_closeButton.setCallback(Widget::eCallback::ActionPerformed, [this](const Event&) { close(); });
		disk_ui::setTabOrder({ &m_view, &m_copyButton, &m_closeButton });
	}

	void TextWindow::show(const String& title, const String& text, bool fromEnd)
	{
		setTitle(title);
		m_view.setText(text);
		open();
		disk_ui::fitSubWindow(*this, 820, 460, m_placed);
		if (fromEnd)
			m_view.scrollToBottom();
		else
			m_view.ensureRowVisible(0);
	}
}
