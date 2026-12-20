#pragma once

#include <ostd/string/String.hpp>

namespace dragon
{
	// A running machine (dvm, ddb) holds its files: the machine file, its CMOS, the disks it writes to.
	// So the same machine can't run twice, and the client knows which ones are running and doesn't
	// change their files. It's a lock of the system on the file: it goes away with the process, also
	// when that crashes. Only this class looks at it: other programs can still open the files.
	class MachineLock
	{
		public:
			inline MachineLock(void) = default;
			MachineLock(const MachineLock&) = delete;
			MachineLock& operator=(const MachineLock&) = delete;
			inline ~MachineLock(void) { release(); }

			// False: another process holds it. (A file that can't be opened isn't an error here.)
			bool acquire(const String& path);
			void release(void);
			// Whether a running machine has the file.
			static bool isHeld(const String& path);

		private:
			stdvec<i64> m_handles;
			stdvec<String> m_paths;
	};
}
