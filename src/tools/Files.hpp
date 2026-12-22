#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// Where the compiler and the assembler find their files, and where they write them: the host's
// file system, or another one (dsc --host-call: DragonOS's, through the host call device, so the
// paths are the guest's). Everything dsc and dasm read or write goes through here, so that a
// compilation for the guest never touches the host's files.
namespace dragon
{
	namespace files
	{
		enum class eType { None = 0, File = 1, Directory = 2 };

		class IFiles
		{
			public:
				virtual ~IFiles(void) = default;
				virtual eType type(const std::string& path) = 0;
				virtual bool read(const std::string& path, std::string& out) = 0;
				virtual bool write(const std::string& path, const std::string& data) = 0;
				virtual bool makeDirs(const std::string& path) = 0;

				// Paths: the host's rules, or the guest's ('/' only, absolute when they start with it).
				virtual bool isAbsolute(const std::string& path) = 0;
				virtual std::string join(const std::string& directory, const std::string& path) = 0;
				virtual std::string parent(const std::string& path) = 0;
				virtual std::string normal(const std::string& path) = 0;			// without "." and "x/.."
				virtual std::string canonical(const std::string& path) = 0;			// absolute and normal
				// path from base (both canonical): "" if it can't be said.
				virtual std::string relative(const std::string& path, const std::string& base) = 0;
		};

		// From now on (nullptr: the host's again).
		void use(std::unique_ptr<IFiles> files);
		// Whether they are another computer's (then the host's files can't be reached at all).
		bool isRemote(void);
		IFiles& current(void);

		inline eType type(const std::string& path) { return current().type(path); }
		inline bool exists(const std::string& path) { return type(path) != eType::None; }
		inline bool isFile(const std::string& path) { return type(path) == eType::File; }
		inline bool isDirectory(const std::string& path) { return type(path) == eType::Directory; }
		inline bool read(const std::string& path, std::string& out) { return current().read(path, out); }
		bool read(const std::string& path, std::vector<uint8_t>& out);
		inline bool write(const std::string& path, const std::string& data) { return current().write(path, data); }
		bool write(const std::string& path, const std::vector<uint8_t>& data);
		inline bool makeDirs(const std::string& path) { return current().makeDirs(path); }
		inline bool isAbsolute(const std::string& path) { return current().isAbsolute(path); }
		inline std::string join(const std::string& directory, const std::string& path) { return current().join(directory, path); }
		inline std::string parent(const std::string& path) { return current().parent(path); }
		inline std::string normal(const std::string& path) { return current().normal(path); }
		inline std::string canonical(const std::string& path) { return current().canonical(path); }
		inline std::string relative(const std::string& path, const std::string& base) { return current().relative(path, base); }

		// The guest's path rules ('/', no drive letters; "\" counts as "/"), for an IFiles that
		// gets its files from somewhere else. cwd: what relative paths start from.
		class GuestPaths : public IFiles
		{
			public:
				inline explicit GuestPaths(const std::string& cwd) : m_cwd(normal("/" + cwd)) {  }
				bool isAbsolute(const std::string& path) override;
				std::string join(const std::string& directory, const std::string& path) override;
				std::string parent(const std::string& path) override;
				std::string normal(const std::string& path) override;
				std::string canonical(const std::string& path) override;
				std::string relative(const std::string& path, const std::string& base) override;

			private:
				std::string m_cwd;
		};
	}
}
