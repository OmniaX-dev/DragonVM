#include "KeyboardNavigation.hpp"
#include "DiskWidgets.hpp"
#include <ogfx/utils/Keycodes.hpp>

namespace dragon
{
	using namespace ogfx::gui;
	using ogfx::KeyCode;

	namespace disk_ui
	{
		void setTabOrder(const stdvec<Widget*>& widgets)
		{
			i32 index = 0;
			for (Widget* widget : widgets)
			{
				widget->enableFocus();
				widget->setTabIndex(index++);
				if (dynamic_cast<DebugListView*>(widget) != nullptr)	// (it draws its own)
					continue;
				widget->enableFocusBorder();
				widget->setFocusBorderColor(AccentColor);
				widget->setFocusBorderWidth(1);
			}
		}

		static void find_first(Widget& parent, Widget*& first)
		{
			for (Widget* widget : parent.getChildren().getWidgets())
			{
				if (widget == nullptr || widget->isInvalid() || !widget->isVisible() || !widget->isEnabled())
					continue;
				if (widget->getTabIndex() >= 0 && widget->isFocusEnabled() && (first == nullptr || widget->getTabIndex() < first->getTabIndex()))
					first = widget;
				if (!widget->isTabGroupEnabled())
					find_first(*widget, first);
			}
		}

		bool hasTabOrder(SubWindow& subWindow)
		{
			Widget* first = nullptr;
			find_first(subWindow, first);
			return first != nullptr;
		}

		void focusFirst(SubWindow& subWindow)
		{
			FocusManager& focus = subWindow.getWindow().getFocusManager();
			for (Widget* widget = focus.getFocused(); widget != nullptr; widget = widget->getParent())
			{
				if (widget == &subWindow)
					return;
			}
			Widget* first = nullptr;
			find_first(subWindow, first);
			if (first != nullptr)
				focus.requestFocus(*first);
		}

		void scrollIntoView(Widget& widget)
		{
			for (Widget* parent = widget.getParent(); parent != nullptr; parent = parent->getParent())
			{
				auto* scrollable = dynamic_cast<ScrollableWidget*>(parent);
				if (scrollable == nullptr || !scrollable->needsVScroll())
					continue;
				const Rectangle view = scrollable->getGlobalPureContentBounds();
				const Rectangle bounds = widget.getGlobalBounds();
				const f32 margin = 8;
				f32 delta = 0;
				if (bounds.y - margin < view.y)
					delta = view.y - (bounds.y - margin);
				else if (bounds.y + bounds.h + margin > view.y + view.h)
					delta = std::max(view.y - (bounds.y - margin), (view.y + view.h) - (bounds.y + bounds.h + margin));
				if (delta != 0)
					scrollable->setScrollOffset(scrollable->getScrollOffset() + Vec2 { 0, delta });
			}
		}

		SubWindow* getFrontSubWindow(Window& window)
		{
			if (SubWindow* modal = window.getModalSubWindow(); modal != nullptr)
				return modal;
			const auto& widgets = window.getRootWidget().getChildren().getWidgets();
			for (size_t i = widgets.size(); i-- > 0;)
			{
				SubWindow* subWindow = dynamic_cast<SubWindow*>(widgets[i]);
				if (subWindow != nullptr && !subWindow->isInvalid() && subWindow->isVisible() && !subWindow->isMinimized())
					return subWindow;
			}
			return nullptr;
		}
	}




	//KeyboardNavigation
	bool KeyboardNavigation::filter(Window& window, ostd::Signal& signal)
	{
		const bool pressed = signal.ID == ostd::BuiltinSignals::KeyPressed;
		if (signal.ID == ostd::BuiltinSignals::WindowLostFocus)
			m_pressed.clear();		// (their releases go to another window)
		if ((!pressed && signal.ID != ostd::BuiltinSignals::KeyReleased) || signal.userData == nullptr)
			return false;
		const auto& key = *cast<ogfx::KeyEventData*>(signal.userData);
		Widget* focused = window.getFocusManager().getFocused();
		if (pressed)
		{
			const bool first = m_pressed.emplace(key.keyCode, focused).second;		// (not a repeat)
			if (key.keyCode == KeyCode::Escape && first)
			{
				m_escapeOn = disk_ui::getFrontSubWindow(window);
				m_escapeOnMenu = window.isContextMenuVisible();
			}
			return key.keyCode == KeyCode::Tab && tab_pressed(window, key);
		}

		const auto it = m_pressed.find(key.keyCode);
		const bool known = it != m_pressed.end();
		const void* focusedThen = known ? it->second : nullptr;
		if (known)
			m_pressed.erase(it);
		switch (key.keyCode)
		{
			case KeyCode::Tab:
				return !known || m_tabTaken;
			case KeyCode::Space:
			case KeyCode::Return:
			case KeyCode::Return2:
			case KeyCode::KpEnter:
				return !known || focused != focusedThen || (focused != nullptr && !focused->isEnabled());
			case KeyCode::Escape:
				return known ? escape_released(window) : m_escapeClosesSubWindows;
			default:
				return false;
		}
	}

	bool KeyboardNavigation::tab_pressed(Window& window, const ogfx::KeyEventData& key)
	{
		FocusManager& focus = window.getFocusManager();
		Widget* focused = focus.getFocused();
		const bool modal = window.getModalSubWindow() != nullptr;
		const auto& modifiers = key.modifiers;
		// A widget without a place in the order (ddb's command line): the framework's way.
		m_tabTaken = modal || focused == nullptr || focused->getTabIndex() >= 0 || modifiers.ctrl || modifiers.alt || modifiers.meta;
		if (!m_tabTaken || modifiers.ctrl || modifiers.alt || modifiers.meta || window.isContextMenuVisible())
			return m_tabTaken;
		SubWindow* front = disk_ui::getFrontSubWindow(window);
		if (focused == nullptr && front != nullptr)
			disk_ui::focusFirst(*front);
		else
			focus.focusNext(modifiers.anyShift());
		if (auto* field = dynamic_cast<FieldInput*>(focus.getFocused()); field != nullptr && field != focused)
			field->selectAll();
		if (Widget* now = focus.getFocused(); now != nullptr && now != focused)
			disk_ui::scrollIntoView(*now);
		return true;
	}

	bool KeyboardNavigation::escape_released(Window& window)
	{
		if (m_escapeOnMenu)
		{
			window.hideContextMenu();
			return true;
		}
		SubWindow* front = disk_ui::getFrontSubWindow(window);
		bool inside = false;
		for (Widget* widget = window.getFocusManager().getFocused(); widget != nullptr; widget = widget->getParent())
			inside = inside || (widget == front && disk_ui::hasTabOrder(*front));	// (not ddb's screen: Escape is the guest's)
		if (front != nullptr && front == m_escapeOn && (inside || m_escapeClosesSubWindows))
		{
			front->close();
			return true;
		}
		return m_escapeClosesSubWindows;
	}
}
