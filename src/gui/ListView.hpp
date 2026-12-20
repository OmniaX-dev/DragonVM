#pragma once

#include <ogfx/gui/Window.hpp>
#include <ogfx/gui/Widgets.hpp>

// The list and the text line that the debugger's and the client's windows share.

namespace dragon
{
	using ostd::Color;
	using ostd::Vec2;
	using ostd::Rectangle;

	// ============================================================================
	// DebugListView — the base of the tools' lists (tracker, call trace,
	// breakpoints, registers): a header with columns and virtualized rows (only the visible
	// ones are drawn, the rows come from the subclass), in the monospace font.
	//
	// Columns have a width in characters; the last one takes the remaining space.
	// Mouse: wheel scrolls, the scrollbar on the right can be dragged, clicks go to
	// onRowClicked() (with the column; double-clicks flagged). Keyboard (focused):
	// Up / Down / PageUp / PageDown / Home / End move the selection, Return
	// activates it (as a double-click).
	// ============================================================================
	class DebugListView : public ogfx::gui::Widget
	{
		public: struct Column
		{
			String title { "" };
			f32 chars { 10 };
		};
		public: using AddressCallback = std::function<void(u32 address)>;

		public:
			DebugListView(ogfx::gui::Window& window);
			void setColumns(const stdvec<Column>& columns);

			virtual i32 getRowCount(void) const = 0;
			// Draws a cell's content (clipped to the cell).
			virtual void drawCell(ogfx::BasicRenderer2D& gfx, i32 row, i32 column, const Rectangle& bounds) = 0;
			// Tint of a row's background (alpha 0 = none).
			inline virtual Color getRowColor(i32 row) const { return { 0, 0, 0, 0 }; }
			inline virtual void onRowClicked(i32 row, i32 column, ogfx::MouseEventData::eButton button, bool doubleClick) {  }
			// true: the arrow keys do what a click on the row does (the list chooses what something else shows).
			inline virtual bool selectsWithKeys(void) const { return false; }
			// Shown when there are no rows.
			inline virtual String getEmptyText(void) const { return ""; }

			inline i32 getSelectedRow(void) const { return m_selectedRow; }
			void setSelectedRow(i32 row);
			void ensureRowVisible(i32 row, bool centered = false);
			void scrollToBottom(void);
			// Sticks to the bottom when rows are added (while the view is at the bottom).
			inline void enableFollowTail(bool follow = true) { m_followTail = follow; }
			i32 getVisibleRowCount(void) const;

			void onDraw(ogfx::BasicRenderer2D& gfx) override;
			void onUpdate(void) override;
			void onMousePressed(const ogfx::gui::Event& event) override;
			void onMouseReleased(const ogfx::gui::Event& event) override;
			void onMouseMoved(const ogfx::gui::Event& event) override;
			void onMouseDragged(const ogfx::gui::Event& event) override;
			void onMouseExited(const ogfx::gui::Event& event) override;
			void onMouseScrolled(const ogfx::gui::Event& event) override;
			void onKeyPressed(const ogfx::gui::Event& event) override;

		protected:
			// Draws text in the monospace font.
			void text(ogfx::BasicRenderer2D& gfx, const String& str, f32 x, f32 y, const Color& color);
			inline f32 charWidth(void) const { return m_charSize.x; }
			inline f32 rowHeight(void) const { return m_charSize.y + 4.0f; }
			Rectangle rowsArea(void) const;
			i32 rowAt(const Vec2& position) const;
			i32 columnAt(f32 x) const;
			// The x range of a column (global).
			Rectangle columnBounds(i32 column) const;
			f32 maxScroll(void) const;
			void clampScroll(void);
			Rectangle scrollbarTrack(void) const;
			Rectangle scrollbarThumb(void) const;

		protected:
			stdvec<Column> m_columns;
			i32 m_selectedRow { -1 };
			i32 m_hoveredRow { -1 };
			f32 m_scroll { 0 };		// rows
			bool m_followTail { false };
			i32 m_lastRowCount { 0 };
			bool m_draggingScrollbar { false };
			f32 m_dragGrab { 0 };
			u64 m_lastClickMs { 0 };
			i32 m_lastClickRow { -1 };
			Vec2 m_charSize { 9, 18 };
			i32 m_metricsFontSize { 0 };

		public:
			inline static const Color BackgroundColor { 18, 20, 18 };
			inline static const Color HeaderColor { 32, 38, 32 };
			inline static const Color HeaderTextColor { 230, 200, 90 };
			inline static const Color TextColor { 210, 215, 210 };
			inline static const Color DimTextColor { 120, 128, 120 };
			inline static const Color GridColor { 48, 54, 48 };
			inline static const Color SelectionColor { 47, 140, 220, 90 };
			inline static const Color HoverColor { 255, 255, 255, 14 };
			inline static const Color ChangedColor { 255, 150, 60 };
			inline static constexpr f32 ScrollbarWidth { 12 };
			inline static constexpr u64 DoubleClickMs { 400 };
	};




	// ============================================================================
	// MessageLine — a few lines of colored text (the managers' info and result
	// lines). Lines are split at '\n'; what doesn't fit is clipped.
	// ============================================================================
	class MessageLine : public ogfx::gui::Widget
	{
		public:
			MessageLine(ogfx::gui::Window& window);
			inline void setMessage(const String& text, const Color& color = DebugListView::TextColor) { m_text = text; m_color = color; }
			inline const String& getMessage(void) const { return m_text; }
			inline void setTextSize(i32 size) { m_textSize = size; }
			void onDraw(ogfx::BasicRenderer2D& gfx) override;

		private:
			String m_text { "" };
			Color m_color { DebugListView::TextColor };
			i32 m_textSize { 14 };
	};




	// Lines of text that don't change (a log, a result), in the monospace font.
	class TextListView : public DebugListView
	{
		public:
			TextListView(ogfx::gui::Window& window);
			void setText(const String& text);
			void append(const String& text);
			inline void setEmptyText(const String& text) { m_emptyText = text; }
			inline String getEmptyText(void) const override { return m_emptyText; }
			String getAll(void) const;
			// (A line longer than the view takes more rows.)
			inline i32 getRowCount(void) const override { return cast<i32>(m_rows.size()); }
			void onDraw(ogfx::BasicRenderer2D& gfx) override;
			void drawCell(ogfx::BasicRenderer2D& gfx, i32 row, i32 column, const Rectangle& bounds) override;

		private:
			void wrap(void);

		private:
			stdvec<String> m_lines;
			stdvec<String> m_rows;
			size_t m_wrapAt { 0 };			// characters
			bool m_openLine { false };		// the last line has no end yet
			String m_emptyText { "" };
	};
}
