#pragma once

#include "NetworkCard.hpp"

namespace dragon
{
	namespace hw
	{
		// Connects the card to what the machine config's "network" says:
		//     off                nothing (the same as leaving it out)
		//     on                 the internet, through libcurl: http and https. allow: see NetworkPolicy
		//     folder:<path>      no network: http(s)://<host>/<file> is the file <path>/<host>/<file>
		//                        (404 if it isn't there). For tests: always the same, offline
		// False (the network stays off, outError says why) when that isn't possible.
		bool bindNetworkBackend(interface::NetworkCard& card, const String& description, const String& allow, String& outError);
	}
}
