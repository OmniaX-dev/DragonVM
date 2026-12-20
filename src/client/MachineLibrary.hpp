#pragma once

#include "MachineFile.hpp"
#include <memory>

namespace dragon
{
	// A machine of the list.
	struct tMachine
	{
		MachineFile file;
		String path { "" };
		bool own { false };				// in the machines' folder: the client can clone and delete it
		bool running { false };
		String error { "" };			// the file can't be read
		stdvec<tConfigProblem> problems;

		// What it's called: its name, or the file's.
		String getName(void) const;
		bool canStart(void) const;

		i64 fileTime { 0 };
	};

	// What a new machine starts with.
	struct tNewMachine
	{
		enum class eDisk : u8 { New = 0, Copy, Existing };

		String name { "" };
		i64 memoryKB { 131072 };
		i64 clockRate { 5000000 };
		eDisk disk { eDisk::New };
		u64 diskSize { 64ull * 1024 * 1024 };	// New
		String diskFile { "" };					// Copy, Existing
	};

	// ============================================================================
	// MachineLibrary — the machines the client knows: the ones in the machines'
	// folder (~/DragonVM: one folder each, with the machine file, its CMOS and its
	// disks), and the files that were opened from elsewhere. That list, and where
	// the folder is, are in the user's preferences (client.json).
	// ============================================================================
	class MachineLibrary
	{
		public:
			void load(void);
			// Looks at the folder and the files again. Returns whether something changed.
			bool refresh(void);
			inline const stdvec<std::shared_ptr<tMachine>>& getMachines(void) const { return m_machines; }
			std::shared_ptr<tMachine> find(const String& path) const;

			inline const String& getFolder(void) const { return m_folder; }
			bool setFolder(const String& folder, String& outError);

			// A machine file from anywhere, into the list.
			bool add(const String& path, String& outError);
			// Out of the list: its files stay.
			void forget(const String& path);

			// The machine file's path, or "" (and nothing is left of it).
			String create(const tNewMachine& info, String& outError);
			String clone(const tMachine& machine, const String& name, String& outError);
			// The files a machine has in its own folder: what erase() deletes.
			static stdvec<String> getOwnFiles(const tMachine& machine);
			bool erase(const tMachine& machine, String& outError);

			// Why a name can't be a machine's (its folder is called like this), or "".
			String checkName(const String& name) const;

		private:
			bool save(String& outError) const;

		private:
			String m_preferences { "" };	// the file
			String m_folder { "" };
			stdvec<String> m_added;
			stdvec<std::shared_ptr<tMachine>> m_machines;
	};
}
