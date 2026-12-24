#pragma once

#include <ogfx/gui/Window.hpp>
#include <ogfx/gui/Widgets.hpp>
#include <unordered_map>

// Tab, Return, Space and Escape in the tools' windows.

namespace dragon
{
	namespace disk_ui
	{
		// Tab goes through the widgets in this order (of one SubWindow, or of the main window).
		void setTabOrder(const stdvec<ogfx::gui::Widget*>& widgets);
		// The first one of a SubWindow that can be used gets the focus (if it isn't inside already).
		void focusFirst(ogfx::gui::SubWindow& subWindow);
		bool hasTabOrder(ogfx::gui::SubWindow& subWindow);
		// The one in front, not minimized; or nullptr.
		ogfx::gui::SubWindow* getFrontSubWindow(ogfx::gui::Window& window);
		// The ScrollableWidgets around it scroll (up or down) until all of it is in view, if it fits.
		void scrollIntoView(ogfx::gui::Widget& widget);
	}

	// ============================================================================
	// KeyboardNavigation — what a window lets pass to the framework. The framework
	// moves the focus and presses the buttons when a key is released, whatever had
	// the focus when it was pressed: a Return that closes a dialog would also press
	// what gets the focus after it, Alt+Tab would move the focus, and a disabled
	// button would work. Call filter() first in the window's handleSignal().
	// ============================================================================
	class KeyboardNavigation
	{
		public:
			// true: done with it, the window must not see it.
			bool filter(ogfx::gui::Window& window, ostd::Signal& signal);
			// Escape closes the SubWindow that has the focus. With this, the one in front without it
			// too, and never the window itself.
			inline void setEscapeClosesSubWindows(bool closes) { m_escapeClosesSubWindows = closes; }

		private:
			bool tab_pressed(ogfx::gui::Window& window, const ogfx::KeyEventData& key);
			bool escape_released(ogfx::gui::Window& window);

		private:
			bool m_escapeClosesSubWindows { false };
			bool m_tabTaken { false };
			bool m_escapeOnMenu { false };
			const void* m_escapeOn { nullptr };						// the window in front when Escape was pressed
			std::unordered_map<i32, const void*> m_pressed;		// the keys that are down: what had the focus
	};
}
