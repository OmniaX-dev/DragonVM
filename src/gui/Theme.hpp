#pragma once

#include <ogfx/gui/Window.hpp>
#include "../runtime/AppPaths.hpp"

namespace dragon
{
	// A theme that comes with the program, e.g. "res/debugger_theme.oss". Its file("...") paths start
	// from the program's folder too, wherever it was started from.
	void loadTheme(ostd::Stylesheet& theme, const String& name, bool clear, ostd::Stylesheet::VariableList& variables);
}
