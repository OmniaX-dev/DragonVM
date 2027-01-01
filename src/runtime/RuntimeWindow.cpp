#include "RuntimeWindow.hpp"
#include "DragonRuntime.hpp"
#include "../tools/SDLInclude.hpp"
#include <ostd/utils/Time.hpp>
#include <chrono>
#include <thread>

namespace dragon
{
	void RuntimeWindow::create(const String& title, const String& fontPath)
	{
		m_fontPath = fontPath;
		// (With the keyboard grabbed, Alt+Tab is the guest's too: SDL would leave it to the host.)
		SDL_SetHint(SDL_HINT_ALLOW_ALT_TAB_WHILE_GRABBED, "0");
		initialize(hw::VirtualDisplay::getScreenWidth(), hw::VirtualDisplay::getScreenHeight(), title);
		fit_monitor();
	}

	// A screen with many characters can be larger than the monitor: the window is then made smaller, with
	// the same proportions (the display scales what it shows).
	void RuntimeWindow::fit_monitor(void)
	{
		SDL_Window* window = getSDLWindow();
		SDL_Rect area;
		if (!SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(window), &area))
			return;
		// (Not all of it: panels and the title bar, which not every system tells about.)
		const f64 scale = std::min(area.w * 0.95 / getWindowWidth(false), area.h * 0.9 / getWindowHeight(false));
		if (scale >= 1.0)
			return;
		setSize(cast<i32>(getWindowWidth() * scale), cast<i32>(getWindowHeight() * scale));
		SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
	}

	void RuntimeWindow::onInitialize(void)
	{
		// The runtime drives this window one step per CPU cycle: waiting for events would
		// stall the CPU.
		enableBlockingEvents(false);
		setClearColor({ 0, 0, 0 });

		addWidget(m_display);
		m_display.setAnchorPreset(ogfx::gui::eAnchorPreset::FullRect);
		m_display.initialize(m_fontPath);
		m_display.enableCRTEffect(DragonRuntime::machine_config.crt_effect);
		m_display.enableBloomEffect(DragonRuntime::machine_config.bloom_effect);
	}

	void RuntimeWindow::handleSignal(ostd::Signal& signal)
	{
		// (gui::Window closes on ESC released: the machine still gets the key, through vKeyboard's
		// own listener.)
		if (signal.ID == ostd::BuiltinSignals::KeyReleased && signal.userData != nullptr && !DragonRuntime::escapeQuits())
		{
			if (cast<ogfx::KeyEventData*>(signal.userData)->keyCode == ogfx::KeyCode::Escape)
				return;
		}
		ogfx::gui::Window::handleSignal(signal);
	}

	void RuntimeWindow::onSDLEvent(SDL_Event& event)
	{
		switch (event.type)
		{
			case SDL_EVENT_KEY_DOWN:
				if (!event.key.repeat && DragonRuntime::vKeyboard.isFullscreenShortcut(cast<i32>(event.key.key)))
					toggleFullscreen();
				else if (!event.key.repeat)
					watch_release_chord(event.key);
				break;
			case SDL_EVENT_KEY_UP:
				watch_release_chord(event.key);
				break;
			case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
				m_grabReleased = false;
				set_keyboard_grab(true);
				break;
			case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
				m_grabReleased = false;
				set_keyboard_grab(false);
				break;
			case SDL_EVENT_MOUSE_BUTTON_DOWN:
				// A click in the window takes the keyboard again (the guest gets the click too).
				if (m_grabReleased && (SDL_GetWindowFlags(getSDLWindow()) & SDL_WINDOW_FULLSCREEN) != 0)
				{
					m_grabReleased = false;
					set_keyboard_grab(true);
				}
				break;
			default:
				break;
		}
	}

	void RuntimeWindow::set_keyboard_grab(bool grab)
	{
		if (!SDL_SetWindowKeyboardGrab(getSDLWindow(), grab) && grab)
			SDL_Log("Keyboard grab failed: %s", SDL_GetError());
	}

	void RuntimeWindow::watch_release_chord(const SDL_KeyboardEvent& key)
	{
		const bool chordKey = key.key == SDLK_LCTRL || key.key == SDLK_RCTRL || key.key == SDLK_LALT || key.key == SDLK_RALT;
		// (the event's mod: the state with this key pressed, or without it released)
		const bool control = (key.mod & SDL_KMOD_CTRL) != 0;
		const bool alt = (key.mod & SDL_KMOD_ALT) != 0;
		if (key.down)
		{
			if (!chordKey)
			{
				m_chordSpoiled = true;
				m_chordArmed = false;
			}
			else if (control && alt && !m_chordSpoiled && (key.mod & (SDL_KMOD_SHIFT | SDL_KMOD_GUI)) == 0)
				m_chordArmed = true;
			return;
		}
		if (chordKey && m_chordArmed && SDL_GetWindowKeyboardGrab(getSDLWindow()))
		{
			m_grabReleased = true;
			set_keyboard_grab(false);
		}
		if (chordKey)
			m_chordArmed = false;
		if (!control && !alt)
			m_chordSpoiled = false;
	}

	void RuntimeWindow::toggleFullscreen(void)
	{
		// (Borderless, at the desktop's resolution: the monitor's mode doesn't change. The display
		// fills the window and scales the screen into it, with bars where the proportions differ.)
		SDL_Window* window = getSDLWindow();
		const bool full = (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
		SDL_SetWindowFullscreenMode(window, nullptr);
		SDL_SetWindowFullscreen(window, !full);
	}

	void RuntimeWindow::__main_loop(void)
	{
		// (a signal written: the machine's loop does it after the instruction that wrote it; with
		// parallel cores, the video card calls it when the Signal register is written)
		if (!DragonRuntime::parallelCores() && DragonRuntime::vGraphicsInterface.takeSignal())
			m_display.processSignal();
		// Events, updates and drawing run on gui::Window's own timers (60 fps); checking them
		// at most every millisecond keeps the per-cycle cost down at high clock rates.
		const auto now = std::chrono::steady_clock::now();
		if (now - m_lastWindowStep < std::chrono::milliseconds(1))
			return;
		m_lastWindowStep = now;
		// The keyboard, the mouse and the screen: the cores' threads use them too.
		hw::MemoryMapper::DeviceLock lock;
		handle_events();
		m_fixedUpdateTimer.update();
		m_mainLoopTimer.update();
	}

	void RuntimeWindow::runMachine(void)
	{
		auto& disk = DragonRuntime::vDiskInterface;
		auto& timer = DragonRuntime::vTimer;
		// Real time, also uncapped: the machine's milliseconds count from here.
		timer.reset();
		bool running = true;
		u8 screenRedrawRate = DragonRuntime::vCMOS.read8(data::CMOSRegisters::ScreenRedrawRate);
		f64 cycleUPS = (DragonRuntime::machine_config.fixed_clock ? DragonRuntime::machine_config.clock_rate_sec : -1.0);
		u64 speedCycles = 0;
		// Cores 1, 2... in threads of their own (a dragon2 with more cores, unless the machine
		// says otherwise): this loop then runs core 0, the window and the devices.
		const bool parallel = DragonRuntime::startParallelCores(cycleUPS > 0.0 ? cast<u32>(cycleUPS) : 0);
		DragonRuntime::startGPUThread();
		if (parallel)
		{
			DragonRuntime::vGraphicsInterface.setSignalHandler([this](void) { m_display.processSignal(); });
			disk.setStepOnSignal(true);
		}
		// The cycles run in batches of up to `batch` (at most a tenth of a millisecond of the
		// machine's time): the window's events, the screen and the clock rate's pacing come around
		// between two. Within a batch every cycle is whole: the devices that need it after each
		// instruction get it (the disk's transfer, one block a cycle; a video signal written, done
		// at once without parallel cores; the timer's cycles), and it ends early when every core
		// waits for an interrupt (wfi), the machine stopped or an error came.
		auto& graphics = DragonRuntime::vGraphicsInterface;
		const u32 batch = (cycleUPS > 0.0 ? std::clamp<u32>(cast<u32>(cycleUPS / 10000.0), 1, 1024) : 1024);
		auto run_batch = [&](u32 count) {
			mainLoop();
			u32 done = 0;
			while (done < count)
			{
				running = DragonRuntime::cycle() && isRunning();
				if (!parallel)
				{
					if (disk.isBusy() || disk.takeAttention())
						disk.cycleStep();
					if (graphics.takeSignal())
						m_display.processSignal();
				}
				else if (disk.isBusy() || disk.takeAttention())
				{
					hw::MemoryMapper::DeviceLock lock;
					disk.cycleStep();
				}
				timer.cycleStep();
				done++;
				if (!running || dragon::data::ErrorHandler::hasError())
					break;
				if (DragonRuntime::isWaiting() && !disk.isBusy())
					break;
			}
			timer.updateTime();
			speedCycles += done;
		};
		ostd::StepTimer cycleTimer;
		cycleTimer.create(cycleUPS > 0.0 ? cycleUPS / batch : cycleUPS, [&](f64 dt) {
			run_batch(batch);
			// Every core waits for an interrupt (wfi): the rest of the cycles due would do
			// nothing. The loop below sleeps instead, until one comes.
			if (DragonRuntime::isWaiting() && !disk.isBusy())
				cycleTimer.reset();
		});
		// The measured speed in the title bar, twice a second: "DragonVM - 3.98 MHz (set: 4.00 MHz)",
		// or "DragonVM - 25.3 MHz (uncapped)".
		const String baseTitle = getTitle();
		const String clockText = (cycleUPS > 0.0 ? String("set: ").add(DragonRuntime::formatFrequency(cycleUPS)) : String("uncapped"));
		auto speedTime = std::chrono::steady_clock::now();
		u32 speedChecks = 0;
		auto update_speed = [&](void) {
			if ((++speedChecks & 0x3FF) != 0)		// the clock every 1024 loops: cheap at any speed
				return;
			const auto now = std::chrono::steady_clock::now();
			const f64 elapsed = std::chrono::duration<f64>(now - speedTime).count();
			if (elapsed < 0.5)
				return;
			const f64 speed = cast<f64>(speedCycles) / elapsed;
			setTitle(String(baseTitle).add(" - ").add(DragonRuntime::formatFrequency(speed)).add(" (").add(clockText).add(")"));
			speedCycles = 0;
			speedTime = now;
		};
		ostd::StepTimer screenTimer(screenRedrawRate, [&](f64 dt) {
			hw::MemoryMapper::DeviceLock lock;
			m_display.vsync();
		});
		while (running || disk.isBusy())
		{
			if ((DragonRuntime::isHalted() || DragonRuntime::isWaiting()) && !disk.isBusy())
			{
				// Stopped for good (nothing wakes a halted CPU), or every core waits for an
				// interrupt (wfi): only the window and the timer go on, without keeping one of
				// the host's cores busy.
				run_batch(1);
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			else
				cycleTimer.update();
			screenTimer.update();
			update_speed();
			if (dragon::data::ErrorHandler::hasError())
			{
				DragonRuntime::stopGPUThread();
				DragonRuntime::stopParallelCores();
				DragonRuntime::processErrors();
				break;
			}
		}
		DragonRuntime::stopGPUThread();
		DragonRuntime::stopParallelCores();
		DragonRuntime::vGraphicsInterface.setSignalHandler(nullptr);
		disk.setStepOnSignal(false);
	}
}
