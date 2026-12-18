// What the network card lets the guest reach (hw::NetworkPolicy).
#include "../../src/hardware/NetworkPolicy.hpp"
#include <cstdio>
#ifdef _WIN32
	#include <winsock2.h>
	#include <ws2tcpip.h>
#else
	#include <arpa/inet.h>
#endif

using dragon::hw::NetworkPolicy;

static int s_failed = 0, s_passed = 0;
static void check(bool ok, const char* what)
{
	(ok ? s_passed : s_failed)++;
	if (!ok)
		std::printf("FAILED: %s\n", what);
}
#define CHECK(condition) check((condition), #condition)

static bool address(const NetworkPolicy& policy, const char* text)
{
	uint8_t bytes[16];
	if (inet_pton(AF_INET, text, bytes) == 1) return policy.isAddressAllowed(bytes, 4);
	if (inet_pton(AF_INET6, text, bytes) == 1) return policy.isAddressAllowed(bytes, 16);
	check(false, text);
	return false;
}

int main(void)
{
	std::string error;
	NetworkPolicy p;
	CHECK(p.parse("", error));
	CHECK(p.isHostAllowed("example.org") && p.isHostAllowed("1.1.1.1"));
	for (const char* a : { "1.1.1.1", "93.184.216.34", "172.15.0.1", "172.32.0.1", "100.63.0.1", "100.128.0.1", "192.167.1.1", "223.255.255.254", "2606:4700::1111", "::ffff:1.1.1.1", "64:ff9b::101:101" })
		check(address(p, a), a);
	for (const char* a : { "0.0.0.0", "10.1.2.3", "127.0.0.1", "127.9.9.9", "100.64.0.1", "169.254.169.254", "172.16.0.1", "172.31.255.255", "192.168.1.1", "198.18.0.1", "224.0.0.1", "255.255.255.255",
						   "::", "::1", "fe80::1", "fc00::1", "fd12:3456::1", "ff02::1", "::ffff:127.0.0.1", "::ffff:192.168.1.1", "64:ff9b::a00:1", "2002:c0a8:101::1", "2001:db8::1", "::127.0.0.1" })
		check(!address(p, a), a);

	CHECK(p.parse(" Repo.Example.org , *.github.io", error));
	CHECK(p.isHostAllowed("repo.example.org") && p.isHostAllowed("a.github.io") && p.isHostAllowed("a.b.github.io"));
	CHECK(!p.isHostAllowed("example.org") && !p.isHostAllowed("github.io") && !p.isHostAllowed("evilgithub.io") && !p.isHostAllowed("repo.example.org.evil.com"));
	CHECK(!p.isHostAllowed("1.1.1.1") && !p.isHostAllowed("localhost"));
	CHECK(address(p, "1.1.1.1") && !address(p, "192.168.1.10"));		// (an allowed name may not lead there)

	CHECK(p.parse("*, 192.168.1.10, 10.0.0.0/8, fd00::/8", error));
	CHECK(p.isHostAllowed("anything.com") && p.isHostAllowed("192.168.1.10"));
	CHECK(address(p, "192.168.1.10") && address(p, "::ffff:192.168.1.10") && !address(p, "192.168.1.11") && address(p, "10.200.1.1") && address(p, "fd00::5") && !address(p, "fe80::1"));

	CHECK(p.parse("192.168.1.10", error));
	CHECK(p.isHostAllowed("192.168.1.10") && !p.isHostAllowed("192.168.1.11") && !p.isHostAllowed("example.org"));

	CHECK(p.parse("localhost", error));
	CHECK(p.isHostAllowed("localhost") && p.isHostAllowed("127.0.0.1") && p.isHostAllowed("::1") && !p.isHostAllowed("example.org"));
	CHECK(address(p, "127.0.0.1") && address(p, "::1") && !address(p, "192.168.1.1"));

	for (const char* bad : { "https://example.org", "example.org:8080", "example.org/repo", "10.0.0.0/33", "10.0.0.0/x", "10.0.0.0/", "*.", "a b" })
		check(!p.parse(bad, error) && !error.empty(), bad);

	std::printf("%d passed, %d failed\n", s_passed, s_failed);
	return s_failed == 0 ? 0 : 1;
}
