#pragma once

#include <ogfx/gui/widgets/TextConsoleCanvas.hpp>
#include <ogfx/render/PixelFont.hpp>
#include <deque>

namespace dragon
{
	namespace data { class IBiosVideoPalette; }
	namespace hw
	{
		// The machine's screen: a TextConsoleCanvas widget (a grid of character cells), so it
		// can be placed in any ogfx::gui::Window (the runtime's window, the debugger, ...). The video
		// card protocol (registers + signals in the VGA memory area) is:
		//   - TextSingleColor: a teletype. Characters are appended to lines (directly, or through
		//     a line buffer), lines scroll up when the screen is full, and the "invert" register
		//     swaps the two colors (of the characters written while it is set).
		//   - Text16Colors: the BIOS writes cells into VRAM through the Graphics interface;
		//     the screen shows VRAM, colored with the configured palette.
		//   - Pixels: the screen shows a frame in RAM (the GPU's registers say where, its size and
		//     format: see gpu::GPU). The widget leaves text mode (a plain PixelCanvas) and, at every
		//     canvas frame, compares the frame with the copy it showed last, 32 x 32 pixels at a
		//     time, and converts and uploads only what changed. A flip (NextFrameAddr) happens at
		//     the screen timer's tick, as the VSync interrupt.
		// What is shown only changes when the screen is redrawn (a screen timer tick, vsync(), or
		// a redraw/swap/scroll signal), unless redrawing is disabled by the ScreenRedrawDisabled
		// flag. Every timer tick also raises the VSync interrupt (in every video mode, also while
		// redrawing is disabled), unless its previous handler is still running: then that tick
		// is skipped. Redraws asked by the program (signals) don't raise it.
		//
		// processSignal() must be called by the owner once per CPU cycle: it handles the video
		// signal right away (the BIOS doesn't wait for it to be consumed). Redraws happen in the
		// widget's update (at the window's frame rate), also while the widget is hidden.
		class VirtualDisplay : public ogfx::gui::TextConsoleCanvas
		{
			public: struct tRegisters
			{
				inline static constexpr u8 VideoMode = 0x00;
				inline static constexpr u8 ClearColor = 0x01;
				inline static constexpr u8 Palette = 0x02;
				inline static constexpr u8 Signal = 0x03;
				inline static constexpr u8 TextSingleCharacter = 0x04;
				inline static constexpr u8 TextSingleInvertColors = 0x05;
				inline static constexpr u8 TextSingleString = 0x08;        // 4 bytes (address)
				inline static constexpr u8 SingleColorForeground = 0x0C;   // 4 bytes, 0xRRGGBBAA: the single color mode's colors now
				inline static constexpr u8 SingleColorBackground = 0x10;   // (0: the CMOS's, else the machine file's; 0 at reset)

				inline static constexpr u8 Text16CustomPaletteAddr = 0x24;        // 4 bytes (address pointing to u8[n*(r,g,b)])
				inline static constexpr u8 Text16ConsoleAddr = 0x28;        // 4 bytes (address of a dr::Text16Console)
				inline static constexpr u8 Text16ClearSoftwareBufferAddr = 0x2C;        // 4 bytes (address)
				inline static constexpr u8 Text16String = 0x30;        // 4 bytes (address)
				inline static constexpr u8 Text16StringCell = 0x34;        // 4 bytes (address)

				inline static constexpr u8 Text16FrameAddr = 0x38;        // 4 bytes (address)
				inline static constexpr u8 Text16FrameSize = 0x3C;        // 4 bytes (address)
				inline static constexpr u8 Text16FrameYOffset = 0x40;        // 4 bytes
				inline static constexpr u8 Text16PaletteFirst = 0x44;        // 4 bytes: Text16Color_SetPaletteColors' first color ...
				inline static constexpr u8 Text16PaletteCount = 0x48;        // 4 bytes: ... and how many

				inline static constexpr u8 Flags = 0x7C;                    // 4 bytes

				inline static constexpr u8 MemControllerX = 0x80;            // 4 bytes
				inline static constexpr u8 MemControllerY = 0x84;            // 4 bytes
				inline static constexpr u8 MemControllerChar = 0x88;
				inline static constexpr u8 MemControllerBGCol = 0x89;
				inline static constexpr u8 MemControllerFGCol = 0x8A;
			};
			public: struct tVideoModeValues
			{
				inline static constexpr u8 TextSingleColor = 0x00;
				inline static constexpr u8 Text16Colors = 0x01;
				inline static constexpr u8 Pixels = 0x02;
			};
			public: struct tSignalValues
			{
				inline static constexpr u8 Continue = 0x00;

				inline static constexpr u8 TextSingleColor_DirectPrintChar = 0x02;
				inline static constexpr u8 TextSingleColor_StoreChar = 0x03;
				inline static constexpr u8 TextSingleColor_DirectPrintBuffAndFlush = 0x04;
				inline static constexpr u8 TextSingleColor_FlushBuffer = 0x05;
				inline static constexpr u8 TextSingleColor_DirectPrintBuffNoFlush = 0x06;
				inline static constexpr u8 TextSingleColor_DirectPrintString = 0x07;

				inline static constexpr u8 Text16Color_SwapBuffers = 0x10;
				inline static constexpr u8 Text16Color_WriteMemory = 0x11;
				inline static constexpr u8 Text16Color_Scroll = 0x12;
				inline static constexpr u8 Text16Color_PrintString = 0x13;
				inline static constexpr u8 Text16Color_CopyFrame = 0x14;
				inline static constexpr u8 Text16Color_ConsolePrintString = 0x15;    // Text16Console::print(Text16String), see Text16Console.hpp
				inline static constexpr u8 Text16Color_CopyFrameAndSwap = 0x16;
				inline static constexpr u8 Text16Color_SetCustomPalette = 0x17;     // colors 0 - 15 of the custom palette, and selects it
				inline static constexpr u8 Text16Color_SelectPalette = 0x18;     // the palette whose ID is in the Palette register (0: the custom one)
				inline static constexpr u8 Text16Color_SetPaletteColors = 0x19;  // colors Text16PaletteFirst.. of the custom palette, and selects it

				inline static constexpr u8 RefreshScreen = 0xE0;
				inline static constexpr u8 ClearSCreen = 0xE1;
				inline static constexpr u8 RedrawScreen = 0xE2;
			};

			public:
				// The size of a character cell in pixels (the font's cell size). How many there are is in
				// the machine file: getColumns(), getRows().
				inline static constexpr i32 CharWidth = 11;
				inline static constexpr i32 CharHeight = 26;
				// The pixel mode: the canvas frames a second, and the tiles compared and uploaded.
				inline static constexpr f32 PixelFrameRate = 60.0f;
				inline static constexpr i32 TileSize = 32;

			public:
				VirtualDisplay(ogfx::gui::Window& window);
				~VirtualDisplay(void);
				// Sets up the palettes from the machine config and loads the screen font (a 16 x 6
				// grid of CharWidth x CharHeight glyphs). Call once the machine config is loaded.
				void initialize(const String& fontPath);

				// The text screen's size, in characters (the video card's).
				static i32 getColumns(void);
				static i32 getRows(void);
				// And in pixels.
				inline static i32 getScreenWidth(void) { return getColumns() * CharWidth; }
				inline static i32 getScreenHeight(void) { return getRows() * CharHeight; }

				// The font as the GPU's built-in one (Text with SetFont address 0): its glyphs as the text
				// screen draws them, CharWidth x CharHeight, ink where they're at least half covered.
				// (initialize() does it; drun, which has no screen, too.)
				static void giveFontToGPU(const ogfx::PixelFont& font);

				// Handles the pending video signal, if any (once per CPU cycle).
				void processSignal(void);
				// The screen timer's tick (display.redraw_rate): requests a redraw and the
				// VSync interrupt (both done by the next update()).
				inline void vsync(void) { m_redrawScreen = true; m_vsyncPending = true; }
				// The machine side of the screen: applies the video mode, does the requested redraw
				// and raises the requested VSync interrupt. Called by the widget's
				// update while auto redraw is on (the default); otherwise call it yourself, e.g.
				// once per CPU cycle, so redraws happen at exact points of the program.
				void update(void);
				inline void enableAutoRedraw(bool enable = true) { m_autoRedraw = enable; }
				inline bool isAutoRedrawEnabled(void) const { return m_autoRedraw; }
				// Shows the current state (video mode, text, VRAM) without touching the machine:
				// no interrupt, no pending redraw consumed (e.g. after the debugger restored a state).
				void refresh(void) override;

				// The display's own state (single color text and line buffer, pending redraw), as
				// getStateSize() plain bytes (for the debugger). Unused bytes are zeroed.
				void saveState(u8* outState) const;
				void loadState(const u8* state);

				void onUpdate(void) override;

				// The machine's mouse: the pointer over the screen's characters.
				void onMousePressed(const ogfx::gui::Event& event) override { mouse_button(event, true); }
				void onMouseReleased(const ogfx::gui::Event& event) override { mouse_button(event, false); }
				void onMouseMoved(const ogfx::gui::Event& event) override { mouse_move(event); }
				void onMouseDragged(const ogfx::gui::Event& event) override { mouse_move(event); }
				void onMouseScrolled(const ogfx::gui::Event& event) override;
				// display.cursor "guest": the host's cursor is hidden over the screen in the pixel mode
				// (the guest draws its own pointer), and back elsewhere.
				void onMouseExited(const ogfx::gui::Event& event) override { show_host_cursor(true); }

			public:
				// lines (1) + rows x (length (1) + columns cells (4)) + buffer length (1) + columns
				// characters + pending redraw / VSync (1: bit 0 redraw, bit 1 VSync)
				inline static size_t getStateSize(void) { return 1 + cast<size_t>(getRows()) * (1 + getColumns() * 4) + 1 + getColumns() + 1; }

			protected:
				void onCanvasUpdate(f64 deltaTime) override;

			private:
				// The pixel mode: what changed in the frame, onto the canvas.
				void present_pixels(void);
				void mouse_move(const ogfx::gui::Event& event);
				void mouse_button(const ogfx::gui::Event& event, bool down);
				void show_host_cursor(bool show);

				void __redraw_screen(void);
				void to_cells(void);
				void enter_text_mode(void);
				void apply_video_mode(u8 videoMode);

				void single_text_add_char_to_line(char c);
				void single_text_add_char_to_buffer(char c);
				void single_text_flush_buffer(void);
				void single_text_print_buffer_and_flush(void);
				void single_text_print_buffer_no_flush(void);
				void single_text_clear_screen(void);
				void single_text_to_cells(void);
				// The single color mode's colors: the VGA registers', else the CMOS's, else the machine
				// file's. Looked at for every frame; when they change, the whole screen gets them.
				void single_update_colors(void);

				void text16_to_cells(void);
				void text16_load_palettes(void);
				// Colors of the custom palette, from the address in Text16CustomPaletteAddr. Selects it.
				void text16_set_colors(u32 first, u32 count);
				// Makes palette m_currentText16PaletteID (clamped) the one the screen draws with,
				// and writes its ID to the Palette register.
				void text16_apply_palette(void);
				// The machine's palette at start / after a reset: the config's (the custom one back
				// to the default colors).
				void text16_reset_palette(void);

			private:
				// Single color mode palette entries (index 0 is the console's default: background).
				inline static constexpr u8 SingleForeground = 1;
				inline static constexpr u8 SingleBackground = 2;

				ogfx::PixelFont m_font;
				stdvec<u32> m_cells;
				bool m_textModeActive { false };
				u32 m_resetCount { 0 };        // DragonRuntime::getResetCount() last seen
				u8 m_videoMode { 0xFF };
				bool m_hostCursorHidden { false };

				ColorPalette256 m_singlePalette;
				u32 m_singleForeground { 0 };	// (0xRRGGBBAA, as m_singlePalette has them now; 0: not yet)
				u32 m_singleBackground { 0 };
				ColorPalette256 m_text16Palette;

				// Single color mode: the lines of text, as cells (character + colors).
				std::deque<stdvec<u32>> m_singleTextLines;
				String m_singleTextBuffer { "" };

				stdvec<data::IBiosVideoPalette*> m_text16_palettes;
				data::IBiosVideoPalette* m_text16_Currentpalette { nullptr };
				u8 m_currentText16PaletteID { 0 };

				bool m_redrawScreen { true };
				bool m_vsyncPending { false };
				bool m_autoRedraw { true };

				// The pixel mode: the frame as last shown (rows of width * bytes per pixel), and with
				// what palette.
				stdvec<u8> m_shadow;
				bool m_shadowValid { false };
				// Shown larger than it is by a factor that isn't whole (1920 x 1080 on 2560 x 1440): each
				// pixel drawn m_prescale x m_prescale in the canvas (the smallest whole factor at least as
				// large), then the canvas shrunk smoothly to the window ("sharp bilinear"): every pixel
				// as wide, its edges soft only where it meets the next. 1: the canvas is the frame.
				i32 m_prescale { 1 };
				u32 m_shownFormat { 0 };
				u32 m_palette[256] {};
				u32 m_shownPalette[256] {};
		};
	}
}
