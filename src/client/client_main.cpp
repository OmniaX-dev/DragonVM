#include "ClientWindow.hpp"
#include "../runtime/AppPaths.hpp"
#include <cstring>
#include <iostream>

// dragonvm [machine.dvm]
int main(int argc, char** argv)
{
	if (argc > 1 && (std::strcmp(argv[1], "--version") == 0 || std::strcmp(argv[1], "--help") == 0))
	{
		std::cout << "DragonVM " << VERSION_STR << "\n";
		if (std::strcmp(argv[1], "--help") == 0)
			std::cout << "\ndragonvm [<machine file>]   The machines' window (and that machine in its list).\ndvm <machine file>          Starts a machine.\n";
		return 0;
	}
	dragon::ClientWindow window;
	window.initialize(1180, 760, "DragonVM");
	window.enableResizable();
	window.setIcon(dragon::AppPaths::resource("icon.png"));
	// Nothing moves on its own: drawn when something happens, and a few times a second.
	window.enableBlockingEvents();
	window.setBlockingEventsRefreshFPS(10);
	if (argc > 1)
		window.openMachine(argv[1]);
	window.mainLoop();
	return 0;
}
