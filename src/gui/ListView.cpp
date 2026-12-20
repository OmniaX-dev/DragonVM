#include "ListView.hpp"

namespace dragon
{
	using namespace ogfx::gui;
	using eButton = ogfx::MouseEventData::eButton;

	static u64 now_ms(void)
	{
		return SDL_GetTicks();
	}




	//DebugListView
	DebugListView::DebugListView(Window& window) : Widget({ 0, 0, 0, 0 }, window)
	{
		setTypeName("dragon::DebugListView");
		// Drawn with its own colors (a category the theme doesn't have).
		setStylesheetCategoryName("dragonDebugList");
		enableFocus();
		disableChildren();
		setFontSize(18);
		validate();
	}

	void DebugListView::setColumns(const stdvec<Column>& columns)
	{
		m_columns = columns;
	}

	void DebugListView::setSelectedRow(i32 row)
	{
		const i32 count = getRowCount();
		m_selectedRow = (count == 0 ? -1 : std::clamp(row, 0, count - 1));
		if (m_selectedRow >= 0)
			ensureRowVisible(m_selectedRow);
	}

	i32 DebugListView::getVisibleRowCount(void) const
	{
		return std::max(1, cast<i32>(std::floor(rowsArea().h / rowHeight())));
	}

	void DebugListView::ensureRowVisible(i32 row, bool centered)
	{
		const i32 visible = getVisibleRowCount();
		if (centered)
			m_scroll = cast<f32>(row - visible / 2);
		else if (row < cast<i32>(m_scroll))
			m_scroll = cast<f32>(row);
		else if (row >= cast<i32>(m_scroll) + visible)
			m_scroll = cast<f32>(row - visible + 1);
		clampScroll();
	}

	void DebugListView::scrollToBottom(void)
	{
		m_scroll = maxScroll();
	}

	Rectangle DebugListView::rowsArea(void) const
	{
		const Vec2 pos = getGlobalPosition();
		const f32 header = rowHeight() + 2.0f;
		return { pos.x, pos.y + header, std::max(0.0f, getw() - ScrollbarWidth), std::max(0.0f, geth() - header) };
	}

	i32 DebugListView::rowAt(const Vec2& position) const
	{
		const Rectangle area = rowsArea();
		if (!area.contains(position, true))
			return -1;
		const i32 row = cast<i32>(std::floor((position.y - area.y) / rowHeight() + m_scroll));
		return (row >= 0 && row < getRowCount()) ? row : -1;
	}

	Rectangle DebugListView::columnBounds(i32 column) const
	{
		const Rectangle area = rowsArea();
		f32 x = area.x + 4.0f;
		for (i32 i = 0; i < cast<i32>(m_columns.size()); i++)
		{
			const bool last = (i + 1 == cast<i32>(m_columns.size()));
			const f32 w = last ? std::max(0.0f, area.x + area.w - x) : m_columns[i].chars * m_charSize.x;
			if (i == column)
				return { x, area.y, w, area.h };
			x += w;
		}
		return { 0, 0, 0, 0 };
	}

	i32 DebugListView::columnAt(f32 x) const
	{
		for (i32 i = 0; i < cast<i32>(m_columns.size()); i++)
		{
			const Rectangle b = columnBounds(i);
			if (x >= b.x && x < b.x + b.w)
				return i;
		}
		return -1;
	}

	f32 DebugListView::maxScroll(void) const
	{
		return std::max(0.0f, cast<f32>(getRowCount() - getVisibleRowCount()));
	}

	void DebugListView::clampScroll(void)
	{
		m_scroll = std::clamp(m_scroll, 0.0f, maxScroll());
	}

	Rectangle DebugListView::scrollbarTrack(void) const
	{
		const Rectangle area = rowsArea();
		return { area.x + area.w, area.y, ScrollbarWidth, area.h };
	}

	Rectangle DebugListView::scrollbarThumb(void) const
	{
		const Rectangle track = scrollbarTrack();
		const i32 count = getRowCount();
		const i32 visible = getVisibleRowCount();
		if (count <= visible || track.h <= 0)
			return { 0, 0, 0, 0 };
		const f32 h = std::max(24.0f, track.h * cast<f32>(visible) / cast<f32>(count));
		const f32 y = track.y + (track.h - h) * (m_scroll / std::max(1.0f, maxScroll()));
		return { track.x + 2, y, track.w - 4, h };
	}

	void DebugListView::text(ogfx::BasicRenderer2D& gfx, const String& str, f32 x, f32 y, const Color& color)
	{
		gfx.drawString(str, { x, y }, color, getFontSize());
	}

	void DebugListView::onUpdate(void)
	{
		const i32 count = getRowCount();
		if (count != m_lastRowCount)
		{
			const bool atBottom = (m_scroll >= cast<f32>(m_lastRowCount - getVisibleRowCount()) - 0.5f);
			m_lastRowCount = count;
			if (m_followTail && atBottom)
				scrollToBottom();
			if (m_selectedRow >= count)
				m_selectedRow = count - 1;
		}
		clampScroll();
	}

	void DebugListView::onDraw(ogfx::BasicRenderer2D& gfx)
	{
		TTF_Font* font = gfx.getDefaultMonoFont(getFontSize());
		if (font == nullptr)
			return;
		if (m_metricsFontSize != getFontSize())
		{
			const Vec2 size = gfx.getStringDimensions("MMMMMMMMMM", getFontSize(), font);
			if (size.x > 0)
			{
				m_charSize = { size.x / 10.0f, size.y };
				m_metricsFontSize = getFontSize();
			}
		}
		const Rectangle bounds { getGlobalPosition(), { getw(), geth() } };
		gfx.fillRect(bounds, BackgroundColor);
		gfx.pushClippingRect(bounds, true);
		gfx.pushFont(font);

		// Header
		const f32 rh = rowHeight();
		gfx.fillRect({ bounds.x, bounds.y, bounds.w, rh + 2 }, HeaderColor);
		for (i32 c = 0; c < cast<i32>(m_columns.size()); c++)
		{
			const Rectangle col = columnBounds(c);
			text(gfx, m_columns[c].title, col.x + 2, bounds.y + 3, HeaderTextColor);
			if (c > 0)
				gfx.fillRect({ col.x - 3, bounds.y + 3, 1, rh - 4 }, GridColor);
		}

		// Rows
		const Rectangle area = rowsArea();
		const i32 count = getRowCount();
		gfx.pushClippingRect(area, true);
		if (count == 0)
			text(gfx, getEmptyText(), area.x + 8, area.y + 6, DimTextColor);
		const i32 first = std::max(0, cast<i32>(m_scroll));
		const f32 offset = (m_scroll - cast<f32>(first)) * rh;
		for (i32 row = first; row < count; row++)
		{
			const f32 y = area.y + cast<f32>(row - first) * rh - offset;
			if (y > area.y + area.h)
				break;
			const Rectangle rowRect { area.x, y, area.w, rh };
			const Color tint = getRowColor(row);
			if (tint.a > 0)
				gfx.fillRect(rowRect, tint);
			if (row == m_selectedRow)
				gfx.fillRect(rowRect, SelectionColor);
			else if (row == m_hoveredRow)
				gfx.fillRect(rowRect, HoverColor);
			for (i32 c = 0; c < cast<i32>(m_columns.size()); c++)
			{
				const Rectangle col = columnBounds(c);
				const Rectangle cell { col.x, y, std::max(0.0f, col.w - 6.0f), rh };
				gfx.pushClippingRect(cell, true);
				drawCell(gfx, row, c, { cell.x + 2, y + 2, cell.w - 2, rh - 4 });
				gfx.popClippingRect();
			}
		}
		gfx.popClippingRect();

		// Scrollbar
		const Rectangle track = scrollbarTrack();
		gfx.fillRect(track, Color(12, 14, 12));
		const Rectangle thumb = scrollbarThumb();
		if (thumb.w > 0)
			gfx.fillRoundRect(thumb, m_draggingScrollbar ? Color(110, 130, 110) : Color(70, 84, 70), 4);
		gfx.popFont();
		gfx.popClippingRect();
		if (isFocused())
			gfx.drawRect(bounds, Color(0, 117, 199), 1);
		else
			gfx.drawRect(bounds, Color(50, 56, 50), 1);
	}

	void DebugListView::onMousePressed(const Event& event)
	{
		const Vec2 pos { event.mouse->position_x, event.mouse->position_y };
		const Rectangle track = scrollbarTrack();
		if (track.contains(pos, true))
		{
			const Rectangle thumb = scrollbarThumb();
			if (thumb.w <= 0)
				return;
			m_draggingScrollbar = true;
			if (thumb.contains(pos, true))
				m_dragGrab = pos.y - thumb.y;
			else
			{
				m_dragGrab = thumb.h * 0.5f;
				onMouseDragged(event);
			}
			return;
		}
		const i32 row = rowAt(pos);
		if (row < 0)
			return;
		const u64 now = now_ms();
		const bool doubleClick = (event.mouse->button == eButton::Left && row == m_lastClickRow && now - m_lastClickMs <= DoubleClickMs);
		m_lastClickMs = doubleClick ? 0 : now;
		m_lastClickRow = row;
		m_selectedRow = row;
		onRowClicked(row, columnAt(pos.x), event.mouse->button, doubleClick);
	}

	void DebugListView::onMouseReleased(const Event& event)
	{
		m_draggingScrollbar = false;
	}

	void DebugListView::onMouseMoved(const Event& event)
	{
		m_hoveredRow = rowAt({ event.mouse->position_x, event.mouse->position_y });
	}

	void DebugListView::onMouseDragged(const Event& event)
	{
		if (!m_draggingScrollbar)
			return;
		const Rectangle track = scrollbarTrack();
		const Rectangle thumb = scrollbarThumb();
		const f32 range = track.h - thumb.h;
		if (range <= 0)
			return;
		const f32 t = std::clamp((event.mouse->position_y - m_dragGrab - track.y) / range, 0.0f, 1.0f);
		m_scroll = t * maxScroll();
	}

	void DebugListView::onMouseExited(const Event& event)
	{
		m_hoveredRow = -1;
	}

	void DebugListView::onMouseScrolled(const Event& event)
	{
		m_scroll -= event.mouse->scrollAmount.y * 3.0f;
		clampScroll();
		m_hoveredRow = rowAt(getWindow().getMousePosition());
		event.handle();
	}

	void DebugListView::onKeyPressed(const Event& event)
	{
		const u32 key = event.keyboard->keyCode;
		const i32 count = getRowCount();
		if (count == 0)
			return;
		const i32 page = std::max(1, getVisibleRowCount() - 1);
		const i32 row = std::max(0, m_selectedRow);
		const i32 before = m_selectedRow;
		if (key == ogfx::KeyCode::Up)
			setSelectedRow(m_selectedRow < 0 ? 0 : row - 1);
		else if (key == ogfx::KeyCode::Down)
			setSelectedRow(m_selectedRow < 0 ? 0 : row + 1);
		else if (key == ogfx::KeyCode::Pageup)
			setSelectedRow(row - page);
		else if (key == ogfx::KeyCode::Pagedown)
			setSelectedRow(row + page);
		else if (key == ogfx::KeyCode::Home)
			setSelectedRow(0);
		else if (key == ogfx::KeyCode::End)
			setSelectedRow(count - 1);
		else if ((key == ogfx::KeyCode::Return || key == ogfx::KeyCode::KpEnter) && m_selectedRow >= 0)
			onRowClicked(m_selectedRow, -1, eButton::Left, true);
		else
			return;
		if (m_selectedRow != before && selectsWithKeys())
			onRowClicked(m_selectedRow, -1, eButton::Left, false);
		event.handle();
	}




	//MessageLine
	MessageLine::MessageLine(Window& window) : Widget({ 0, 0, 0, 0 }, window)
	{
		setTypeName("dragon::MessageLine");
		setStylesheetCategoryName("dragonMessageLine");
		disableFocus();
		disableChildren();
		validate();
	}

	void MessageLine::onDraw(ogfx::BasicRenderer2D& gfx)
	{
		const Rectangle bounds = getGlobalBounds();
		const f32 lineHeight = gfx.getStringDimensions("Ag", m_textSize).y;
		gfx.pushClippingRect(bounds, true);
		const ostd::cpp_string& text = m_text.cpp_str();
		size_t begin = 0;
		f32 y = bounds.y + 2;
		while (begin <= text.size())
		{
			size_t end = text.find('\n', begin);
			if (end == ostd::cpp_string::npos)
				end = text.size();
			if (end > begin)
				gfx.drawString(String(text.substr(begin, end - begin)), { bounds.x + 2, y }, m_color, m_textSize);
			y += lineHeight;
			begin = end + 1;
		}
		gfx.popClippingRect();
	}




	//TextListView
	TextListView::TextListView(Window& window) : DebugListView(window)
	{
		setTypeName("dragon::TextListView");
		setColumns({ { "", 1 } });
		setFontSize(16);
	}

	void TextListView::setText(const String& text)
	{
		m_lines.clear();
		m_openLine = false;
		m_selectedRow = -1;
		append(text);
	}

	void TextListView::append(const String& text)
	{
		// Without the terminal's colors.
		std::string line = (m_openLine ? m_lines.back().cpp_str() : std::string());
		if (m_openLine)
			m_lines.pop_back();
		const std::string& value = text.cpp_str();
		for (size_t i = 0; i < value.size(); i++)
		{
			if (value[i] == '\x1b')
			{
				if (i + 1 < value.size() && value[i + 1] == '[')
					i++;
				while (i + 1 < value.size() && !std::isalpha(cast<u8>(value[i + 1])))
					i++;
				i++;
			}
			else if (value[i] == '\n')
			{
				m_lines.push_back(line);
				line.clear();
			}
			else if (value[i] == '\t')
				line += "    ";
			else if (cast<u8>(value[i]) >= 32)
				line += value[i];
		}
		m_openLine = !line.empty();
		if (m_openLine)
			m_lines.push_back(line);
		wrap();
	}

	void TextListView::wrap(void)
	{
		m_rows.clear();
		for (const auto& line : m_lines)
		{
			const std::string value = line.cpp_str();
			size_t start = 0, end = value.size();
			while (m_wrapAt > 0 && value.size() - start > m_wrapAt)
			{
				end = start + m_wrapAt;
				while (end > start + 1 && (value[end] & 0xC0) == 0x80)
					end--;
				m_rows.push_back(value.substr(start, end - start));
				start = end;
			}
			m_rows.push_back(value.substr(start));
		}
	}

	void TextListView::onDraw(ogfx::BasicRenderer2D& gfx)
	{
		const size_t fits = cast<size_t>(std::max(20.0f, (rowsArea().w - ScrollbarWidth - 12) / std::max(1.0f, charWidth())));
		if (fits != m_wrapAt)
		{
			const bool atEnd = m_scroll >= maxScroll();
			m_wrapAt = fits;
			wrap();
			if (atEnd)
				scrollToBottom();
			clampScroll();
		}
		DebugListView::onDraw(gfx);
	}

	String TextListView::getAll(void) const
	{
		String text = "";
		for (const auto& line : m_lines)
			text.add(line).add("\n");
		return text;
	}

	void TextListView::drawCell(ogfx::BasicRenderer2D& gfx, i32 row, i32 column, const Rectangle& bounds)
	{
		text(gfx, m_rows[row], bounds.x, bounds.y, TextColor);
	}
}
