#pragma once

#include <ogfx/gui/Window.hpp>
#include <chrono>

#include "../hardware/VirtualDisplay.hpp"

namespace dragon
{
	// The runtime's window: just the machine's screen (a VirtualDisplay widget filling the window).
	//
	// runMachine() runs the machine until the CPU stops (or the window is closed). The window is
	// driven one step per CPU cycle (see __main_loop()), instead of gui::Window's blocking loop.
	class RuntimeWindow : public ogfx::gui::Window
	{
		public:
			// Opens the window (as large as the screen, or as fits on the monitor) and sets up the
			// screen; the machine config must already be loaded.
			void create(const String& title, const String& fontPath);
			void runMachine(void);

			inline hw::VirtualDisplay& getDisplay(void) { return m_display; }

			void onInitialize(void) override;
			// ESC closes the window only while the CMOS MachineFlags' EscapeQuits is set.
			void handleSignal(ostd::Signal& signal) override;
			// Ctrl+Shift+F11: fullscreen (the monitor's own size, the screen scaled into it) or back.
			// Fullscreen grabs the keyboard: the host's shortcuts (Alt+Tab, Alt+F4, Super...) go to the
			// guest. Ctrl+Alt, pressed and released without another key, lets them go to the host
			// again, until a click in the window; Ctrl+Shift+F11 still leaves fullscreen.
			void onSDLEvent(SDL_Event& event) override;
			void toggleFullscreen(void);

		protected:
			// One step per call: handles the video signal, while events and drawing run at the
			// window's own frame rate.
			void __main_loop(void) override;

		private:
			void fit_monitor(void);
			void set_keyboard_grab(bool grab);
			// Ctrl+Alt alone: the grab let go (a key down or up).
			void watch_release_chord(const SDL_KeyboardEvent& key);

		private:
			hw::VirtualDisplay m_display { *this };
			String m_fontPath { "" };
			std::chrono::steady_clock::time_point m_lastWindowStep;
			bool m_grabReleased { false };		// fullscreen, but Ctrl+Alt let the keyboard go
			bool m_chordArmed { false };		// Ctrl and Alt are held, and nothing else came since
			bool m_chordSpoiled { false };		// another key came while Ctrl or Alt were held
	};
}
