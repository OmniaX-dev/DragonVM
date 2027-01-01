#pragma once

#include <cstdint>
#include <string>

// Host calls: a program of DragonOS has a program of the host (a "service": dsc, ...) do some work
// for it, through the host call device (src/hardware/HostCall.hpp). What they say to each other are
// messages, which the device and dvm only pass on:
//
//   - dvm starts the service as "<service> --host-call <cwd> <the guest's arguments...>", the
//     program next to dvm (only the services the machine file lists). Its stdin and stdout carry
//     the messages, each as a frame: its size (a big endian word), then its bytes. What it writes
//     to stderr becomes Err messages.
//   - The guest's side (std::host::run in libstd) answers the service's file requests with its
//     own files, and prints what the service prints. When the service ends, dvm adds Exit.
//
// A message: its kind (a byte, Kinds), then its fields, words big endian (the guest's order).
// Service -> guest:
//   Stat  path                              -> Answer: the type (1 file, 2 directory; < 0: an error), the size
//   Read  offset, max, path                 -> Answer: the bytes read (< 0: an error), the bytes
//   Write offset, path size, path, data     -> Answer: the bytes written (< 0: an error). Offset 0
//                                              makes the file anew (empty), the others add to it.
//   MakeDirs path                           -> Answer: 0 (< 0: an error), the directory and the ones above it
//   Out text, Err text                      (no answer) what the guest prints, on stdout and stderr
//   Exit code                               (dvm's, the last one) how the service ended (< 0: it crashed, or was ended)
//   Data bytes                              (no answer) a service's own (dsls: what a check found)
// Guest -> service: Answer, a result (a word), and the bytes that go with it; or Query bytes, a
// service's own (dsls: check this), which a service that keeps running waits for (and which the
// guest only sends while the service isn't asking it anything).
// The paths are the guest's, as the guest knows them (absolute: the service resolves them, with
// the cwd it was started in).
namespace dragon
{
	namespace hostcall
	{
		inline constexpr uint32_t MaxMessage = 65536;				// the kind and the fields too
		inline constexpr uint32_t MaxData = MaxMessage - 512;		// a Read's or Write's bytes, at most
		inline constexpr uint32_t MaxPath = 256;					// (dr::fs::MaxPath)

		struct Kinds
		{
			inline static constexpr char Stat = 'S';
			inline static constexpr char Read = 'R';
			inline static constexpr char Write = 'W';
			inline static constexpr char MakeDirs = 'M';
			inline static constexpr char Out = 'O';
			inline static constexpr char Err = 'E';
			inline static constexpr char Exit = 'X';
			inline static constexpr char Data = 'D';
			inline static constexpr char Query = 'Q';
			inline static constexpr char Answer = 'a';
		};

		// What a service can be called (a program next to dvm): a-z, 0-9, - and _, at most 31 of them.
		inline bool isServiceName(const std::string& name)
		{
			if (name.empty() || name.size() > 31)
				return false;
			for (char c : name)
			{
				if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_'))
					return false;
			}
			return true;
		}

		inline void putWord(std::string& out, uint32_t value)
		{
			out += (char)(value >> 24);
			out += (char)(value >> 16);
			out += (char)(value >> 8);
			out += (char)value;
		}
		inline uint32_t getWord(const std::string& in, size_t at)
		{
			if (at + 4 > in.size())
				return 0;
			return ((uint32_t)(uint8_t)in[at] << 24) | ((uint32_t)(uint8_t)in[at + 1] << 16) | ((uint32_t)(uint8_t)in[at + 2] << 8) | (uint32_t)(uint8_t)in[at + 3];
		}
	}
}
