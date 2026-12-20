#pragma once

#include "../gui/DiskWidgets.hpp"
#include "MachineLibrary.hpp"

// The widgets of the client's window and dialogs.

namespace dragon
{
	namespace client_ui
	{
		inline const Color BackgroundColor { 25, 28, 26 };
		inline const Color PanelColor { 32, 36, 33 };
		inline const Color HeaderColor { 38, 43, 39 };
		inline const Color LineColor { 54, 61, 56 };
		inline const Color TextColor { 221, 228, 222 };
		inline const Color DimColor { 142, 153, 145 };
		inline const Color GreenColor { 96, 205, 108 };
		inline const Color RedColor { 238, 104, 100 };
		inline const Color YellowColor { 236, 200, 96 };
		inline const Color SelectionColor { 40, 92, 48 };
		inline const Color HoverColor { 255, 255, 255, 12 };

		enum class eIcon : u8 { New = 0, Open, Settings, Start, Debug, PowerOff, Disk, Chip, Package, Monitor };
		void drawIcon(ogfx::BasicRenderer2D& gfx, eIcon icon, const Rectangle& area, const Color& color);

		// "128 MiB", "245696 KiB"; parse: "128" is MiB, "128M", "131072K".
		String formatMemory(i64 kb);
		bool parseMemory(const String& text, i64& outKB);
		// "5 MHz", "1500 Hz"; parse: "5M", "5 MHz", "5000000", "1.5k".
		String formatClock(i64 hz);
		bool parseClock(const String& text, i64& outHz);
		// text in lines of at most width.
		stdvec<String> wrap(ogfx::BasicRenderer2D& gfx, const String& text, f32 width, i32 fontSize);
		// The text, cut with "..." in its middle to fit (paths).
		String fit(ogfx::BasicRenderer2D& gfx, const String& text, f32 width, i32 fontSize);
		inline bool isInside(const Rectangle& area, const ogfx::gui::Event& event) { return area.contains(Vec2 { event.mouse->position_x, event.mouse->position_y }, true); }
	}

	// A background with a line under it (the buttons' bar), or above it (the status).
	class BarBackground : public ogfx::gui::Widget
	{
		public:
			BarBackground(ogfx::gui::Window& window, bool lineAbove = false);
			void onDraw(ogfx::BasicRenderer2D& gfx) override;

		private:
			bool m_lineAbove { false };
	};

	// A button of the bar: an icon with its name under it.
	class ActionButton : public ogfx::gui::Widget
	{
		public:
			ActionButton(ogfx::gui::Window& window);
			void setup(client_ui::eIcon icon, const String& text, const String& tooltip, std::function<void(void)> action, const Color& color = client_ui::TextColor);
			inline void setIcon(client_ui::eIcon icon, const String& text, const Color& color) { m_icon = icon; m_text = text; m_color = color; }
			void onDraw(ogfx::BasicRenderer2D& gfx) override;
			void onMousePressed(const ogfx::gui::Event& event) override;
			void onMouseReleased(const ogfx::gui::Event& event) override;

		private:
			client_ui::eIcon m_icon { client_ui::eIcon::New };
			String m_text { "" };
			Color m_color { client_ui::TextColor };
			bool m_pressed { false };
			std::function<void(void)> m_action { nullptr };
	};

	// Text in lines, as long as the widget is wide.
	class WrappedText : public ogfx::gui::Widget
	{
		public:
			WrappedText(ogfx::gui::Window& window);
			inline void setText(const String& text, const Color& color = client_ui::DimColor) { m_text = text; m_color = color; }
			inline void setTextSize(i32 size) { m_size = size; }
			inline const String& getText(void) const { return m_text; }
			void onDraw(ogfx::BasicRenderer2D& gfx) override;

		private:
			String m_text { "" };
			Color m_color { client_ui::DimColor };
			i32 m_size { 14 };
	};

	// The machines: their name and what they are doing.
	class MachineListView : public ogfx::gui::Widget
	{
		public: using Callback = std::function<void(void)>;
		public:
			MachineListView(ogfx::gui::Window& window);
			void setMachines(const stdvec<std::shared_ptr<tMachine>>& machines);
			inline const String& getSelected(void) const { return m_selected; }
			void select(const String& path);
			inline void setSelectCallback(Callback callback) { m_onSelect = std::move(callback); }
			inline void setActivateCallback(Callback callback) { m_onActivate = std::move(callback); }
			inline void setMenuCallback(std::function<void(const Vec2& position)> callback) { m_onMenu = std::move(callback); }
			void onDraw(ogfx::BasicRenderer2D& gfx) override;
			void onMousePressed(const ogfx::gui::Event& event) override;
			void onMouseScrolled(const ogfx::gui::Event& event) override;
			void onKeyPressed(const ogfx::gui::Event& event) override;

		private:
			i32 row_at(f32 y) const;
			void clamp_scroll(void);

		private:
			stdvec<std::shared_ptr<tMachine>> m_machines;
			String m_selected { "" };
			f32 m_scroll { 0 };
			u64 m_lastClickMs { 0 };
			i32 m_lastClickRow { -1 };
			Callback m_onSelect { nullptr };
			Callback m_onActivate { nullptr };
			std::function<void(const Vec2&)> m_onMenu { nullptr };

		public:
			inline static constexpr f32 RowHeight { 58 };
	};

	// The pages of a machine's settings (the cards of the details too).
	enum class eSettingsPage : i32 { General = 0, Processor, Firmware, Disks, Display, Serial, Network, Sharing, Count };

	// What the selected machine is made of, in cards: a click on one opens those settings.
	class DetailsView : public ogfx::gui::Widget
	{
		public: struct Card
		{
			eSettingsPage page { eSettingsPage::General };
			String title { "" };
			stdvec<InfoTable::Row> rows;
		};

		public:
			DetailsView(ogfx::gui::Window& window);
			// nullptr: what to do when there is no machine.
			void setMachine(const tMachine* machine);
			inline void setCardCallback(std::function<void(eSettingsPage)> callback) { m_onCard = std::move(callback); }
			void onDraw(ogfx::BasicRenderer2D& gfx) override;
			void onMousePressed(const ogfx::gui::Event& event) override;
			void onMouseScrolled(const ogfx::gui::Event& event) override;

		private:
			bool m_hasMachine { false };
			String m_name { "" };
			String m_path { "" };
			String m_state { "" };
			Color m_stateColor { client_ui::DimColor };
			stdvec<InfoTable::Row> m_problems;
			stdvec<Card> m_cards;
			stdvec<std::pair<Rectangle, eSettingsPage>> m_areas;	// where the cards were drawn
			f32 m_scroll { 0 };
			f32 m_contentHeight { 0 };
			std::function<void(eSettingsPage)> m_onCard { nullptr };
	};

	// A question with a button that says what it does; with a text to enter when it has a field.
	class ConfirmDialog : public ogfx::gui::SubWindow
	{
		public: using Callback = std::function<void(const String& text)>;
		public:
			ConfirmDialog(ogfx::gui::Window& window);
			void build(void);
			void ask(const String& title, const String& text, const String& action, bool danger, Callback callback);
			// check: why the text can't be used, or "".
			void askText(const String& title, const String& text, const String& initial, const String& action, std::function<String(const String&)> check, Callback callback);

		private:
			void show(const String& title, const String& text, const String& action, bool danger, Callback callback);
			void confirm(void);

		private:
			bool m_withText { false };
			Callback m_callback { nullptr };
			std::function<String(const String&)> m_check { nullptr };
			WrappedText m_text { getWindow() };
			FieldInput m_input { getWindow() };
			WrappedText m_error { getWindow() };
			ToolButton m_actionButton { getWindow() };
			ToolButton m_dangerButton { getWindow() };
			ToolButton m_cancelButton { getWindow() };
	};

	// A log, a result.
	class TextWindow : public ogfx::gui::SubWindow
	{
		public:
			TextWindow(ogfx::gui::Window& window);
			void build(void);
			void show(const String& title, const String& text, bool fromEnd = false);

		private:
			bool m_placed { false };
			TextListView m_view { getWindow() };
			ToolButton m_copyButton { getWindow() };
			ToolButton m_closeButton { getWindow() };
	};
}
