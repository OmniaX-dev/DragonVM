#include "VirtualDisplay.hpp"
#include "Text16Console.hpp"
#include "../runtime/DragonRuntime.hpp"
#include "../tools/GlobalData.hpp"
#include <ogfx/gui/Window.hpp>
#include <cctype>
#include <cstring>

namespace dragon
{
	namespace hw
	{
		using ogfx::gui::TextConsoleCanvas;

		VirtualDisplay::VirtualDisplay(ogfx::gui::Window& window) : TextConsoleCanvas(window, getScreenWidth(), getScreenHeight())
		{
			setTypeName("dragon::hw::VirtualDisplay");
			setLetterboxColor({ 0, 0, 0 });
		}

		VirtualDisplay::~VirtualDisplay(void)
		{
			for (auto* palette : m_text16_palettes)
				delete palette;
			m_text16_palettes.clear();
		}

		i32 VirtualDisplay::getColumns(void) { return DragonRuntime::vGraphicsInterface.getColumns(); }
		i32 VirtualDisplay::getRows(void) { return DragonRuntime::vGraphicsInterface.getRows(); }

		void VirtualDisplay::initialize(const String& fontPath)
		{
			// (The debugger's widget is made before the machine file is read.)
			setResolution(getScreenWidth(), getScreenHeight());
			auto& config = DragonRuntime::machine_config;
			m_singlePalette.setColor(SingleForeground, config.singleColor_foreground);
			m_singlePalette.setColor(SingleBackground, config.singleColor_background);

			text16_load_palettes();
			text16_reset_palette();

			if (!m_font.loadFromFile(fontPath, 16, 16, 0))
				return;
			setFont(m_font);
			enter_text_mode();
		}

		void VirtualDisplay::enter_text_mode(void)
		{
			if (m_textModeActive || !m_font.isLoaded())
				return;
			// Cells are always CharWidth x CharHeight, so the screen has the right size whatever
			// the font's own cell size.
			enterTextConsoleMode(m_cells, 0, m_singlePalette, CharWidth, CharHeight);
			m_textModeActive = isTextConsoleMode();
			m_videoMode = 0xFF; // re-applied on the next frame
		}

		void VirtualDisplay::apply_video_mode(u8 videoMode)
		{
			if (videoMode == m_videoMode || !m_textModeActive)
				return;
			m_videoMode = videoMode;
			auto& config = DragonRuntime::machine_config;
			if (videoMode == tVideoModeValues::Text16Colors)
			{
				setPalette(m_text16Palette);
				text16_apply_palette();
			}
			else
			{
				setPalette(m_singlePalette);
				setDefaultColors(config.singleColor_foreground, config.singleColor_background);
			}
			m_redrawScreen = true;
		}

		void VirtualDisplay::onUpdate(void)
		{
			if (m_autoRedraw)
				update();
			// Shown smaller than it is (a window that has to fit on the monitor, a panel of the debugger),
			// whole rows of pixels would be left out, and thin lines with them: smooth scaling keeps
			// them. Otherwise the pixels stay sharp.
			const bool smaller = getw() * getWindow().getScaleFactor() < getScreenWidth() || geth() * getWindow().getScaleFactor() < getScreenHeight();
			if (smaller != isSmoothScaling())
				setSmoothScaling(smaller);
			TextConsoleCanvas::onUpdate();
		}

		void VirtualDisplay::mouse_move(const ogfx::gui::Event& event)
		{
			const Rectangle bounds = getCanvasDisplayBounds();
			if (bounds.w <= 0 || bounds.h <= 0)
				return;
			// (Outside of the screen, while a button is down: the nearest character.)
			f32 x = (event.mouse->position_x - bounds.x) / bounds.w * 2 - 1;
			f32 y = (event.mouse->position_y - bounds.y) / bounds.h * 2 - 1;
			if (isCRTEffectEnabled())
			{
				// The glass is curved: what is seen at a place isn't the character that would be there
				// (the same as warp() in ogfx's crt.frag.hlsl).
				const f32 curvature = getCRTParams().curvature;
				const f32 flatX = x;
				x *= 1 + curvature * y * y;
				y *= 1 + curvature * flatX * flatX;
			}
			x = (x + 1) / 2 * cast<f32>(getColumns());
			y = (y + 1) / 2 * cast<f32>(getRows());
			DragonRuntime::vMouse.move(cast<u32>(std::clamp(cast<i32>(x), 0, getColumns() - 1)), cast<u32>(std::clamp(cast<i32>(y), 0, getRows() - 1)), VirtualKeyboard::currentModifiers());
		}

		void VirtualDisplay::mouse_button(const ogfx::gui::Event& event, bool down)
		{
			using eButton = ogfx::MouseEventData::eButton;
			const eButton button = event.mouse->button;
			mouse_move(event);
			if (button == eButton::None)
				return;
			const u32 number = (button == eButton::Left ? VirtualMouse::tButtons::Left : (button == eButton::Right ? VirtualMouse::tButtons::Right : VirtualMouse::tButtons::Middle));
			DragonRuntime::vMouse.button(number, down, VirtualKeyboard::currentModifiers());
		}

		void VirtualDisplay::onMouseScrolled(const ogfx::gui::Event& event)
		{
			mouse_move(event);
			DragonRuntime::vMouse.wheel(event.mouse->scrollAmount.y, VirtualKeyboard::currentModifiers());
		}

		void VirtualDisplay::update(void)
		{
			auto& mem = DragonRuntime::memMap;
			const u32 vga_addr = data::MemoryMapAddresses::VideoCardInterface_Start;
			if (m_resetCount != DragonRuntime::getResetCount())
			{
				// The machine was reset: nothing of the previous run stays on the screen.
				m_resetCount = DragonRuntime::getResetCount();
				single_text_clear_screen();
				text16_reset_palette();
				m_videoMode = 0xFF;
				m_redrawScreen = true;
			}
			apply_video_mode(mem.read8(vga_addr + tRegisters::VideoMode));
			m_redrawScreen = m_redrawScreen && !DragonRuntime::vGraphicsInterface.readFlag(hw::interface::Graphics::tFlags::ScreenRedrawDisabled);
			if (m_redrawScreen)
				__redraw_screen();
			if (m_vsyncPending)
			{
				// After the redraw, so the handler runs with the new frame on the screen. Skipped
				// while the previous VSync handler is still running: a handler slower than the
				// screen timer would otherwise be restarted (nested) at every tick, and never finish.
				m_vsyncPending = false;
				DragonRuntime::raiseInterrupt(data::InterruptCodes::VSync, true);
			}
		}

		void VirtualDisplay::refresh(void)
		{
			const bool redraw = m_redrawScreen;
			m_videoMode = 0xFF;
			apply_video_mode(DragonRuntime::memMap.peek8(data::MemoryMapAddresses::VideoCardInterface_Start + tRegisters::VideoMode));
			to_cells();
			m_redrawScreen = redraw;
		}

		void VirtualDisplay::saveState(u8* outState) const
		{
			const i32 columns = getColumns(), rows = getRows();
			std::memset(outState, 0, getStateSize());
			u8* p = outState;
			*p++ = cast<u8>(std::min(m_singleTextLines.size(), cast<size_t>(rows)));
			for (i32 i = 0; i < rows; i++, p += 1 + columns * 4)
			{
				if (cast<size_t>(i) >= m_singleTextLines.size())
					continue;
				const auto& line = m_singleTextLines[i];
				const size_t len = std::min(line.size(), cast<size_t>(columns));
				p[0] = cast<u8>(len);
				std::memcpy(p + 1, line.data(), len * 4);
			}
			const auto& buffer = m_singleTextBuffer.cpp_str();
			const size_t bufferLen = std::min(buffer.size(), cast<size_t>(columns));
			*p++ = cast<u8>(bufferLen);
			std::memcpy(p, buffer.data(), bufferLen);
			p += columns;
			*p = (m_redrawScreen ? 1 : 0) | (m_vsyncPending ? 2 : 0);
		}

		void VirtualDisplay::loadState(const u8* state)
		{
			const i32 columns = getColumns(), rows = getRows();
			const u8* p = state;
			const u8 lineCount = std::min<u8>(*p++, cast<u8>(rows));
			m_singleTextLines.clear();
			for (i32 i = 0; i < rows; i++, p += 1 + columns * 4)
			{
				if (i >= lineCount)
					continue;
				const u8 len = std::min<u8>(p[0], cast<u8>(columns));
				stdvec<u32> line(len);
				std::memcpy(line.data(), p + 1, cast<size_t>(len) * 4);
				m_singleTextLines.push_back(std::move(line));
			}
			const u8 bufferLen = std::min<u8>(*p++, cast<u8>(columns));
			m_singleTextBuffer = String(std::string(reinterpret_cast<const char*>(p), bufferLen));
			p += columns;
			m_redrawScreen = (*p & 1) != 0;
			m_vsyncPending = (*p & 2) != 0;
		}

		void VirtualDisplay::processSignal(void)
		{
			auto& mem = DragonRuntime::memMap;
			const u32 vga_addr = data::MemoryMapAddresses::VideoCardInterface_Start;
			const u8 signal = mem.read8(vga_addr + tRegisters::Signal);
			if (signal == tSignalValues::Continue)
				return;
			const u8 video_mode = mem.read8(vga_addr + tRegisters::VideoMode);
			if (video_mode == tVideoModeValues::TextSingleColor)
			{
				switch (signal)
				{
					case tSignalValues::TextSingleColor_DirectPrintChar:
						single_text_add_char_to_line((char)mem.read8(vga_addr + tRegisters::TextSingleCharacter));
						break;
					case tSignalValues::TextSingleColor_DirectPrintString:
					{
						u32 char_addr = cast<u32>(mem.read32(vga_addr + tRegisters::TextSingleString));
						for (char c = (char)mem.read8(char_addr); c != 0; c = (char)mem.read8(++char_addr))
							single_text_add_char_to_line(c);
						break;
					}
					case tSignalValues::TextSingleColor_StoreChar:
						single_text_add_char_to_buffer((char)mem.read8(vga_addr + tRegisters::TextSingleCharacter));
						break;
					case tSignalValues::TextSingleColor_DirectPrintBuffNoFlush:
						single_text_print_buffer_no_flush();
						break;
					case tSignalValues::TextSingleColor_DirectPrintBuffAndFlush:
						single_text_print_buffer_and_flush();
						break;
					case tSignalValues::TextSingleColor_FlushBuffer:
						single_text_flush_buffer();
						break;
					case tSignalValues::ClearSCreen:
						single_text_clear_screen();
						break;
					case tSignalValues::RefreshScreen:
						// The text is turned into cells on every redraw: nothing to do.
						break;
					default:
						break;
				}
			}
			else if (video_mode == tVideoModeValues::Text16Colors)
			{
				auto& graphics = DragonRuntime::vGraphicsInterface;
				auto l_copyFrame = [&](void) {
					u32 frame_addr = cast<u32>(mem.read32(vga_addr + tRegisters::Text16FrameAddr));
					u32 frame_size = cast<u32>(mem.read32(vga_addr + tRegisters::Text16FrameSize));
					u32 frame_y_offset = cast<u32>(mem.read32(vga_addr + tRegisters::Text16FrameYOffset));
					graphics.writeVRAMFrame_16Colors(frame_addr, frame_size, frame_y_offset);
				};
				auto l_swapBuffers = [&](void) {
					graphics.swapBuffers_16Colors();
					__redraw_screen();
				};
				switch (signal)
				{
					case tSignalValues::Text16Color_WriteMemory:
					{
						const u8 fg = mem.read8(vga_addr + tRegisters::MemControllerFGCol);
						const u8 bg = mem.read8(vga_addr + tRegisters::MemControllerBGCol);
						const u8 character = mem.read8(vga_addr + tRegisters::MemControllerChar);
						const i32 x = mem.read32(vga_addr + tRegisters::MemControllerX);
						const i32 y = mem.read32(vga_addr + tRegisters::MemControllerY);
						graphics.writeVRAM_16Colors(static_cast<u8>(x), static_cast<u8>(y), character, bg, fg);
						break;
					}
					case tSignalValues::Text16Color_PrintString:
					{
						u32 char_addr = cast<u32>(mem.read32(vga_addr + tRegisters::Text16String));
						const u32 cell_addr = cast<u32>(mem.read32(vga_addr + tRegisters::Text16StringCell));
						// VGAText16Cell: character, foreground, background, x, y
						const u8 fg = mem.read8(cell_addr + 1);
						const u8 bg = mem.read8(cell_addr + 2);
						u8 x = mem.read8(cell_addr + 3);
						const u8 y = mem.read8(cell_addr + 4);
						for (char c = (char)mem.read8(char_addr); c != 0; c = (char)mem.read8(++char_addr))
							graphics.writeVRAM_16Colors(x++, y, c, bg, fg);
						break;
					}
					case tSignalValues::Text16Color_ConsolePrintString:
						text16console::print(mem, cast<u32>(mem.read32(vga_addr + tRegisters::Text16ConsoleAddr)), cast<u32>(mem.read32(vga_addr + tRegisters::Text16String)));
						break;
					case tSignalValues::Text16Color_CopyFrame:
					{
						l_copyFrame();
						break;
					}
					case tSignalValues::Text16Color_CopyFrameAndSwap:
					{
						l_copyFrame();
						l_swapBuffers();
						break;
					}
					case tSignalValues::Text16Color_SetCustomPalette:
						text16_set_colors(0, 16);
						break;
					case tSignalValues::Text16Color_SetPaletteColors:
						text16_set_colors(cast<u32>(mem.read32(vga_addr + tRegisters::Text16PaletteFirst)), cast<u32>(mem.read32(vga_addr + tRegisters::Text16PaletteCount)));
						break;
					case tSignalValues::Text16Color_SelectPalette:
					{
						// An unknown ID selects the default palette (the register then says which).
						m_currentText16PaletteID = cast<u8>(mem.read8(vga_addr + tRegisters::Palette));
						text16_apply_palette();
						break;
					}
					case tSignalValues::ClearSCreen:
					{
						const u8 fg = mem.read8(vga_addr + tRegisters::MemControllerFGCol);
						const u8 bg = mem.read8(vga_addr + tRegisters::MemControllerBGCol);
						const u8 character = mem.read8(vga_addr + tRegisters::MemControllerChar);
						const u32 softwareBufferAddr = mem.read32(vga_addr + tRegisters::Text16ClearSoftwareBufferAddr);
						graphics.clearVRAM_16Colors(character, bg, fg, softwareBufferAddr);
						m_redrawScreen = true;
						break;
					}
					case tSignalValues::RedrawScreen:
						__redraw_screen();
						break;
					case tSignalValues::Text16Color_SwapBuffers:
						l_swapBuffers();
						break;
					case tSignalValues::Text16Color_Scroll:
						graphics.scroll_16Colors();
						__redraw_screen();
						break;
					default:
						break;
				}
			}
			else
			{
				return;
			}
			mem.write8(vga_addr + tRegisters::Signal, tSignalValues::Continue);
		}

		void VirtualDisplay::__redraw_screen(void)
		{
			if (m_textModeActive)
			{
				const u8 video_mode = DragonRuntime::memMap.read8(data::MemoryMapAddresses::VideoCardInterface_Start + tRegisters::VideoMode);
				apply_video_mode(video_mode);
				to_cells();
			}
			m_redrawScreen = false;
		}

		void VirtualDisplay::to_cells(void)
		{
			if (!m_textModeActive)
				return;
			if (m_videoMode == tVideoModeValues::Text16Colors)
				text16_to_cells();
			else if (m_videoMode == tVideoModeValues::TextSingleColor)
				single_text_to_cells();
		}



		// ===================================================== SINGLE COLOR MODE =====================================================
		void VirtualDisplay::single_text_add_char_to_line(char c)
		{
			const u32 vga_addr = data::MemoryMapAddresses::VideoCardInterface_Start;
			const bool invert = DragonRuntime::memMap.read8(vga_addr + tRegisters::TextSingleInvertColors) != 0;
			if (m_singleTextLines.empty())
				m_singleTextLines.emplace_back();
			if (c == '\n')
			{
				m_singleTextLines.emplace_back();
			}
			else if (std::isprint(cast<u8>(c)))
			{
				if (m_singleTextLines.back().size() >= cast<size_t>(getColumns()))
					m_singleTextLines.emplace_back();
				const u8 fg = invert ? SingleBackground : SingleForeground;
				const u8 bg = invert ? SingleForeground : SingleBackground;
				m_singleTextLines.back().push_back(TextConsoleCanvas::makeCell(cast<u8>(c), fg, bg));
			}
			else
			{
				return;
			}
			while (m_singleTextLines.size() > cast<size_t>(getRows()))
				m_singleTextLines.pop_front();
		}

		void VirtualDisplay::single_text_add_char_to_buffer(char c)
		{
			if (c == '\n' || m_singleTextBuffer.len() == cast<u32>(getColumns()))
			{
				single_text_print_buffer_and_flush();
				single_text_add_char_to_line(c);
			}
			else
			{
				m_singleTextBuffer.addChar(c);
			}
		}

		void VirtualDisplay::single_text_flush_buffer(void)
		{
			m_singleTextBuffer = "";
		}

		void VirtualDisplay::single_text_print_buffer_and_flush(void)
		{
			single_text_print_buffer_no_flush();
			single_text_flush_buffer();
		}

		void VirtualDisplay::single_text_print_buffer_no_flush(void)
		{
			for (const char c : m_singleTextBuffer.cpp_str())
				single_text_add_char_to_line(c);
		}

		void VirtualDisplay::single_text_clear_screen(void)
		{
			m_singleTextLines.clear();
		}

		void VirtualDisplay::single_text_to_cells(void)
		{
			const i32 columns = getColumns(), rows = getRows();
			// The lines go to the first screen of the cell buffer (the canvas shows only that).
			for (i32 row = 0; row < rows; row++)
			{
				u32* dst = m_cells.data() + cast<size_t>(row) * columns;
				const stdvec<u32>* line = cast<size_t>(row) < m_singleTextLines.size() ? &m_singleTextLines[row] : nullptr;
				const size_t used = line ? std::min(line->size(), cast<size_t>(columns)) : 0;
				if (used > 0)
					std::copy(line->begin(), line->begin() + used, dst);
				std::fill(dst + used, dst + columns, 0);
			}
		}
		// ===================================================== SINGLE COLOR MODE =====================================================



		// ===================================================== TEXT 16 COLORS MODE =====================================================
		void VirtualDisplay::text16_to_cells(void)
		{
			const i32 columns = getColumns(), rows = getRows();
			hw::interface::Graphics::tText16_Cell cell;
			for (i32 y = 0; y < rows; y++)
			{
				for (i32 x = 0; x < columns; x++)
				{
					if (!DragonRuntime::vGraphicsInterface.readVRAM_16Colors(cast<u8>(x), cast<u8>(y), cell))
						continue;
					m_cells[cast<size_t>(y) * columns + x] = TextConsoleCanvas::makeCell(cell.character, cell.foregroundColor, cell.backgroundColor);
				}
			}
		}

		void VirtualDisplay::text16_load_palettes(void)
		{
			if (m_text16_palettes.empty())
			{
				m_text16_palettes.push_back(new data::CustomText16Palette);
				m_text16_palettes.push_back(new data::BiosVideoDefaultPalette);
			}
		}

		void VirtualDisplay::text16_set_colors(u32 first, u32 count)
		{
			if (first >= 256 || count == 0 || count > 256 - first)
				return;
			auto& mem = DragonRuntime::memMap;
			const u32 addr = cast<u32>(mem.read32(data::MemoryMapAddresses::VideoCardInterface_Start + tRegisters::Text16CustomPaletteAddr));
			const u8* colors = mem.directSpan(addr, count * 3);        // r, g, b: a u8 each
			if (colors == nullptr)
			{
				data::ErrorHandler::pushError(data::ErrorCodes::Graphics_MemoryReadFailed, String("Custom palette: cannot read ").add(count).add(" colors (r g b) at ").add(String::getHexStr(addr, true, 4)));
				return;
			}
			cast<data::CustomText16Palette&>(*m_text16_palettes[0]).setColors(colors, first, count);
			m_currentText16PaletteID = 0; // Custom palette index
			text16_apply_palette();
		}

		void VirtualDisplay::text16_apply_palette(void)
		{
			if (m_currentText16PaletteID >= m_text16_palettes.size())
				m_currentText16PaletteID = 1;
			m_text16_Currentpalette = m_text16_palettes[m_currentText16PaletteID];
			// VM color i is palette entry i (the screen draws with m_text16Palette: setColor makes
			// it redraw). Entry 0 can't hold a color (it is the console's default), so the
			// console's default colors are set to VM color 0 in this mode.
			for (u32 i = 1; i < 256; i++)
				m_text16Palette.setColor(cast<u8>(i), m_text16_Currentpalette->getColor(cast<u8>(i)));
			if (m_videoMode == tVideoModeValues::Text16Colors)
			{
				const ostd::Color color0 = m_text16_Currentpalette->getColor(0);
				setDefaultColors(color0, color0);
			}
			DragonRuntime::vGraphicsInterface.write8(tRegisters::Palette, cast<i8>(m_currentText16PaletteID));
			m_redrawScreen = true;
		}

		void VirtualDisplay::text16_reset_palette(void)
		{
			if (!m_text16_palettes.empty())
				cast<data::CustomText16Palette&>(*m_text16_palettes[0]).loadDefaults();
			m_currentText16PaletteID = DragonRuntime::machine_config.text16_palette;
			text16_apply_palette();
		}
		// ===================================================== TEXT 16 COLORS MODE =====================================================
	}
}
