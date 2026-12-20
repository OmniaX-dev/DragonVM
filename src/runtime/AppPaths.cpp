#include "AppPaths.hpp"
#include "../tools/SDLInclude.hpp"

namespace dragon
{
	String AppPaths::resource(const String& name)
	{
		const char* folder = SDL_GetBasePath();		// (ends with a '/'; nullptr when the system can't tell)
		return String(folder == nullptr ? "" : folder).add(name);
	}
}
