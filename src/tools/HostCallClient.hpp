#pragma once

#include "Files.hpp"
#include <string>

// The service's side of a host call (HostCall.hpp): a host program started with --host-call by
// dvm. start() turns the program into one: its files are the guest's from then on (files::), and
// what it prints on std::cout and std::cerr goes to the guest.
namespace dragon
{
	namespace hostcall
	{
		class Client
		{
			public:
				// Once, before anything is read, written or printed. cwd: the guest's working directory.
				static void start(const std::string& cwd);
				// What the guest says to a request (the message without its kind): result, then the bytes.
				// The guest is gone: the program ends.
				static std::string ask(const std::string& request);
				// Out or Err (Kinds).
				static void print(char kind, const std::string& text);
				// Everything printed, sent.
				static void flush(void);
				// For a service that keeps running (dsls): a message of its own to the guest (its kind
				// first), and the guest's next message, whatever its kind. The guest is gone: the
				// program ends.
				static void send(const std::string& message);
				static std::string next(void);
		};
	}
}
