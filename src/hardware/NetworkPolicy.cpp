#include "NetworkPolicy.hpp"
#include <algorithm>
#include <cctype>
#include <cstring>
#ifdef _WIN32
	#include <winsock2.h>
	#include <ws2tcpip.h>
#else
	#include <arpa/inet.h>
#endif

namespace dragon
{
	namespace hw
	{
		bool NetworkPolicy::parse_address(const std::string& text, std::vector<uint8_t>& out)
		{
			out.assign(4, 0);
			if (inet_pton(AF_INET, text.c_str(), out.data()) == 1)
				return true;
			out.assign(16, 0);
			return inet_pton(AF_INET6, text.c_str(), out.data()) == 1;
		}

		bool NetworkPolicy::in_range(const uint8_t* bytes, size_t size, const tRange& range)
		{
			if (size != range.address.size())
				return false;
			for (uint32_t bit = 0; bit < range.bits; bit++)
			{
				const uint8_t mask = static_cast<uint8_t>(0x80 >> (bit & 7));
				if (((bytes[bit / 8] ^ range.address[bit / 8]) & mask) != 0)
					return false;
			}
			return true;
		}

		bool NetworkPolicy::parse(const std::string& list, std::string& outError)
		{
			*this = NetworkPolicy();
			size_t start = 0;
			while (start <= list.size())
			{
				size_t end = list.find(',', start);
				if (end == std::string::npos)
					end = list.size();
				std::string entry = list.substr(start, end - start);
				start = end + 1;
				const size_t first = entry.find_first_not_of(" \t\r");
				if (first == std::string::npos)
					continue;
				entry = entry.substr(first, entry.find_last_not_of(" \t\r") - first + 1);
				std::transform(entry.begin(), entry.end(), entry.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

				if (m_hosts.empty() && m_ranges.empty() && !m_localhost)
					m_everyHost = false;		// (the first entry: from here on it is a list)
				if (entry == "*")
				{
					m_hosts.push_back(entry);
					continue;
				}
				if (entry == "localhost")
				{
					m_localhost = true;
					continue;
				}
				tRange range;
				const size_t slash = entry.find('/');
				if (parse_address(entry.substr(0, slash), range.address))
				{
					range.bits = static_cast<uint32_t>(range.address.size() * 8);
					if (slash != std::string::npos)
					{
						const std::string bits = entry.substr(slash + 1);
						if (bits.empty() || bits.size() > 3 || bits.find_first_not_of("0123456789") != std::string::npos
							|| static_cast<uint32_t>(std::stoul(bits)) > range.bits)
						{
							outError = entry;
							return false;
						}
						range.bits = static_cast<uint32_t>(std::stoul(bits));
					}
					m_ranges.push_back(range);
					continue;
				}
				// A host name: no scheme, port or path (they would silently match nothing).
				const std::string name = (entry.rfind("*.", 0) == 0 ? entry.substr(2) : entry);
				const bool valid = !name.empty() && std::all_of(name.begin(), name.end(), [](unsigned char c) {
					return std::isalnum(c) || c == '.' || c == '-' || c == '_' || c >= 0x80;
				});
				if (!valid)
				{
					outError = entry;
					return false;
				}
				m_hosts.push_back(entry);
			}
			return true;
		}

		bool NetworkPolicy::isHostAllowed(const std::string& host) const
		{
			if (m_everyHost)
				return true;
			std::vector<uint8_t> address;
			if (parse_address(host, address))
			{
				for (const auto& range : m_ranges)
				{
					if (in_range(address.data(), address.size(), range))
						return true;
				}
				if (m_localhost && (address.size() == 4 ? address[0] == 127 : address == std::vector<uint8_t>({ 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,1 })))
					return true;
			}
			else if (m_localhost && host == "localhost")
				return true;
			for (const auto& allowed : m_hosts)
			{
				if (allowed == "*" || allowed == host)
					return true;
				if (allowed[0] == '*')
				{
					const size_t suffix = allowed.size() - 1;		// ".example.org"
					if (host.size() > suffix && host.compare(host.size() - suffix, suffix, allowed, 1, suffix) == 0)
						return true;
				}
			}
			return false;
		}

		bool NetworkPolicy::isAddressAllowed(const uint8_t* bytes, size_t size) const
		{
			for (const auto& range : m_ranges)
			{
				if (in_range(bytes, size, range))
					return true;
			}
			if (m_localhost)
			{
				static const uint8_t loopback6[16] = { 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,1 };
				if ((size == 4 && bytes[0] == 127) || (size == 16 && std::memcmp(bytes, loopback6, 16) == 0))
					return true;
			}
			// (an IPv4 address written as an IPv6 one)
			static const uint8_t mapped[12] = { 0,0,0,0, 0,0,0,0, 0,0,0xFF,0xFF };
			if (size == 16 && std::memcmp(bytes, mapped, 12) == 0)
				return isAddressAllowed(bytes + 12, 4);
			return isPublic(bytes, size);
		}

		bool NetworkPolicy::isPublic(const uint8_t* b, size_t size)
		{
			if (size == 4)
			{
				if (b[0] == 0 || b[0] == 10 || b[0] == 127 || b[0] >= 224)					return false;	// this network, private, loopback, multicast and reserved
				if (b[0] == 100 && (b[1] & 0xC0) == 64)										return false;	// carrier NAT (also Tailscale)
				if (b[0] == 169 && b[1] == 254)												return false;	// link local (also cloud metadata)
				if (b[0] == 172 && (b[1] & 0xF0) == 16)										return false;	// private
				if (b[0] == 192 && (b[1] == 168 || (b[1] == 0 && (b[2] == 0 || b[2] == 2))))	return false;	// private, protocol assignments, documentation
				if (b[0] == 198 && ((b[1] & 0xFE) == 18 || (b[1] == 51 && b[2] == 100)))	return false;	// benchmarks, documentation
				if (b[0] == 203 && b[1] == 0 && b[2] == 113)								return false;	// documentation
				return true;
			}
			if (size != 16)
				return false;
			static const uint8_t mapped[12] = { 0,0,0,0, 0,0,0,0, 0,0,0xFF,0xFF };
			static const uint8_t nat64[12] = { 0x00,0x64,0xFF,0x9B, 0,0,0,0, 0,0,0,0 };
			if (std::memcmp(b, mapped, 12) == 0 || std::memcmp(b, nat64, 12) == 0)
				return isPublic(b + 12, 4);
			if (b[0] == 0x20 && b[1] == 0x02)
				return isPublic(b + 2, 4);		// 6to4
			if ((b[0] & 0xE0) != 0x20)
				return false;					// only 2000::/3 is public (not loopback, unique local, link local, multicast, ...)
			if (b[0] == 0x20 && b[1] == 0x01 && ((b[2] == 0x0D && b[3] == 0xB8) || (b[2] == 0 && b[3] == 0)))
				return false;					// documentation, Teredo
			return true;
		}
	}
}
