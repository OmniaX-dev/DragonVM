#include "MachineLock.hpp"
#include <algorithm>
#include <filesystem>
#include <thread>

#ifdef _WIN32
	#define WIN32_LEAN_AND_MEAN
	#define NOMINMAX
	#include <windows.h>
#else
	#include <fcntl.h>
	#include <sys/file.h>
	#include <unistd.h>
#endif

namespace dragon
{
	namespace
	{
#ifdef _WIN32
		// (Locked bytes can't be read by others on Windows: these are far after the end of any file.)
		OVERLAPPED lock_place(void)
		{
			OVERLAPPED place {};
			place.OffsetHigh = 0x7FFFFFFF;
			return place;
		}

		i64 open_file(const String& path)
		{
			const HANDLE file = CreateFileW(std::filesystem::path(path.cpp_str()).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
			return file == INVALID_HANDLE_VALUE ? -1 : reinterpret_cast<i64>(file);
		}

		void close_file(i64 file) { CloseHandle(reinterpret_cast<HANDLE>(file)); }

		bool lock_file(i64 file, bool shared)
		{
			OVERLAPPED place = lock_place();
			return LockFileEx(reinterpret_cast<HANDLE>(file), LOCKFILE_FAIL_IMMEDIATELY | (shared ? 0 : LOCKFILE_EXCLUSIVE_LOCK), 0, 1, 0, &place) != 0;
		}
#else
		i64 open_file(const String& path) { return ::open(path.c_str(), O_RDONLY | O_CLOEXEC); }
		void close_file(i64 file) { ::close(static_cast<int>(file)); }
		// (An error other than "somebody has it": the file system has no locks, so nobody can hold one.)
		bool lock_file(i64 file, bool shared) { return ::flock(static_cast<int>(file), (shared ? LOCK_SH : LOCK_EX) | LOCK_NB) == 0 || errno != EWOULDBLOCK; }
#endif
	}

	bool MachineLock::acquire(const String& path)
	{
		std::error_code ec;
		const String real = std::filesystem::weakly_canonical(path.cpp_str(), ec).string();
		if (std::find(m_paths.begin(), m_paths.end(), real) != m_paths.end())
			return true;		// (two disks of the machine with the same image)
		const i64 file = open_file(path);
		if (file < 0)
			return true;
		// isHeld() takes it for a moment to look: that isn't a running machine.
		for (i32 i = 0; i < 10; i++)
		{
			if (lock_file(file, false))
			{
				m_handles.push_back(file);
				m_paths.push_back(real);
				return true;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
		}
		close_file(file);
		return false;
	}

	void MachineLock::release(void)
	{
		for (const i64 file : m_handles)
			close_file(file);
		m_handles.clear();
		m_paths.clear();
	}

	bool MachineLock::isHeld(const String& path)
	{
		const i64 file = open_file(path);
		if (file < 0)
			return false;
		const bool held = !lock_file(file, true);
		close_file(file);
		return held;
	}
}
