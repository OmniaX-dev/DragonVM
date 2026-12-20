#pragma once

#include <ostd/string/String.hpp>

namespace dragon
{
	// The files that come with the program (the font, the icons, the themes, the BIOS). They are next to
	// the executable, so that it can be started from any directory. (On macOS, in an .app: its Resources.)
	class AppPaths
	{
		public:
			// The full path of one of them, e.g. "font.bmp".
			static String resource(const String& name);
			// The BIOS of the machines that don't name one.
			inline static String defaultBIOS(void) { return resource("dragon/bios.bin"); }
	};
}
