#pragma once

#include <ostd/string/String.hpp>

struct SDL_Process;

namespace dragon
{
	// One of the other programs (dvm, ddb, dtools: next to this one). It goes on when this object, or
	// the client, goes away.
	class ChildProcess
	{
		public:
			inline ChildProcess(void) = default;
			ChildProcess(const ChildProcess&) = delete;
			ChildProcess& operator=(const ChildProcess&) = delete;
			~ChildProcess(void);

			// What it prints goes to the file log, or is kept for read() when that is "".
			bool start(const String& program, const stdvec<String>& arguments, const String& log, String& outError);
			// Whether it's still running. Afterwards getExitCode() says how it ended (negative: killed, or crashed).
			bool isRunning(void);
			inline i32 getExitCode(void) const { return m_exitCode; }
			// What it printed since the last call.
			String read(void);
			// Asks it to end, as when the user logs out.
			void stop(void);

		private:
			SDL_Process* m_process { nullptr };
			i32 m_exitCode { 0 };
			bool m_ended { false };
	};
}
