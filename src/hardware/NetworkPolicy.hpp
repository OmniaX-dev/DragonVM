#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace dragon
{
	namespace hw
	{
		// What the guest may reach (the machine config's "network.allow", here a comma separated list):
		//     repo.example.org         that host
		//     *.example.org            every host under it (not example.org itself)
		//     *                        every host
		//     192.168.1.10, fd00::/8   an address or a range (also the private ones)
		//     localhost                this computer
		// No list: every host. Whatever the names say, the address a connection really goes to has to
		// be public, or in the list as an address: a name can't lead into the local network.
		class NetworkPolicy
		{
			public:
				// False: an entry that makes no sense (outError: which).
				bool parse(const std::string& list, std::string& outError);
				// host: a name or an address (without the []), lower case.
				bool isHostAllowed(const std::string& host) const;
				// bytes: 4 (IPv4) or 16 (IPv6), in network order.
				bool isAddressAllowed(const uint8_t* bytes, size_t size) const;

				static bool isPublic(const uint8_t* bytes, size_t size);

			private:
				struct tRange
				{
					std::vector<uint8_t> address;
					uint32_t bits { 0 };
				};
				static bool parse_address(const std::string& text, std::vector<uint8_t>& out);
				static bool in_range(const uint8_t* bytes, size_t size, const tRange& range);

			private:
				bool m_everyHost { true };
				bool m_localhost { false };
				std::vector<std::string> m_hosts;		// names, and "*.name"
				std::vector<tRange> m_ranges;
		};
	}
}
