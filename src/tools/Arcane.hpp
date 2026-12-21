#pragma once

// Arcane, DragonOS's package manager (arc): the files of a repository, read and written on the host
// (dtools repo, ToolsRepo.cpp). The guest reads the same ones: other/info/dragon.html#arc-repo.
//
// A repository is a folder of static files, for any web server:
//
//   /arc/index        every package, version and group, as text (see Index)
//   /arc/index.sig    the Ed25519 signature of the index's bytes (64 bytes)
//   /arc/key.pub      the public key that checks it (32 bytes)
//   /packages/<name>/<name>-<version>.<arch>.arc     a binary package (see Archive)
//   /packages/<name>/<name>-<version>.src.arc        a source package
//
// Text is blocks of "name: value" lines, with empty lines between the blocks ('#': a comment line).
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace dragon
{
	namespace arcane
	{
		using Bytes = std::vector<uint8_t>;

		inline constexpr const char* IndexHeader = "arcane-index 1";
		inline constexpr const char* Arch = "dvm32";				// runs on every dragon CPU (the default)
		inline constexpr const char* ArchDragon2 = "dragon2";		// only on a dragon2: uses its instructions
		inline bool isArch(const std::string& arch) { return arch == Arch || arch == ArchDragon2; }
		inline constexpr size_t KeySize = 32;
		inline constexpr size_t SignatureSize = 64;
		inline constexpr size_t MaxIndex = 4 * 1024 * 1024;		// (what the crypto device checks a signature on)
		inline constexpr size_t MaxName = 40;
		inline constexpr size_t MaxPath = 255;					// (DragonOS's: std::fs::MaxPath with its 0)
		inline constexpr size_t MaxPathPart = 56;				// (DFS's)

		// ---- "name: value" lines ----
		struct Field { std::string name, value; uint32_t line { 0 }; };
		struct Block
		{
			std::vector<Field> fields;
			uint32_t line { 0 };								// where it starts

			const std::string* find(const std::string& name) const;
			std::string get(const std::string& name) const;		// ("": not there)
			void set(const std::string& name, const std::string& value);	// (value "": nothing)
		};
		// The text's blocks. A line that isn't a field: an error ("line 3: ...").
		bool parse(const std::string& text, std::vector<Block>& out, std::string& error, uint32_t firstLine = 1);
		std::string write(const Block& block);
		std::vector<std::string> split(const std::string& list);	// "a, b" -> a, b

		// ---- Versions: major.minor.patch-build (1.2.0-1). The build is for a new packaging of the
		// same version (or the same version built with other libraries). ----
		struct Version
		{
			uint32_t part[4] { 0, 0, 0, 0 };
			std::string str(void) const;
			int compare(const Version& o) const;				// -1, 0, 1
		};
		// complete: all of the four (a package's version); otherwise 1 to 3 numbers are enough, the
		// others are 0 (a dependency's: "libstd >= 0.3"); count: how many were written.
		bool parseVersion(const std::string& text, Version& out, bool complete, uint32_t* count = nullptr);

		// A dependency: "scores", or "libstd >= 0.3" (=, >=, >, <=, <). "=" compares what is written
		// ("= 1.2": any 1.2.x).
		struct Dependency
		{
			std::string name, op;
			Version version;
			uint32_t count { 0 };
			bool accepts(const Version& v) const;
		};
		bool parseDependency(const std::string& text, Dependency& out);
		// A library's interface, "libstd 8F21C0DE": what a program needs (abi), or a package has (provides).
		struct Abi { std::string library; uint32_t abi { 0 }; };
		bool parseAbi(const std::string& text, Abi& out);
		std::string str(const Abi& abi);

		bool validName(const std::string& name);				// a package's: a-z 0-9 + - . _ , starting with a letter or a number
		// The place a file is installed at: absolute ("/bin/snake"), or relative (a source package's).
		// The error, or "".
		std::string checkPath(const std::string& path, bool absolute);

		// ---- The index ----
		// The first line is IndexHeader, then a block about the repository (name, serial: one more at
		// each change, so that a reader can tell an older index), then one block per package version:
		//     package: snake
		//     version: 1.2.0-1
		//     kind: binary                        (source: build-depends, build; no arch)
		//     arch: dvm32                         (or dragon2: only for that CPU)
		//     summary: The classic
		//     depends: libstd >= 0.3, scores
		//     abi: libcore 0A1B2C3D, libstd 8F21C0DE    the libraries its programs were built with
		//     provides: libfoo 11223344                 the libraries in it
		//     file: packages/snake/snake-1.2.0-1.dvm32.arc
		//     size: 27880
		//     sha256: ...
		// and one per group: package, kind: group, summary, members.
		// Readers skip the fields, and the kinds, that they don't know.
		struct Index
		{
			Block info;
			std::vector<Block> entries;

			bool read(const std::string& text, std::string& error);
			std::string write(void) const;						// (the entries sorted: the same content, the same bytes)
			uint32_t serial(void) const;
		};
		bool sameEntry(const Block& a, const Block& b);			// the same package, version and kind (a group: the name)

		// ---- A .arc file (numbers big-endian, as the guest's) ----
		// 0x00 "ARC1"                  0x04 the file's size
		// 0x08 the manifest's size     0x0C how many files
		// 0x10 the file table          0x14 0
		// 0x18 0                       0x1C 0
		// 0x20 the manifest: one block, the index entry without file, size and sha256
		// The file table: 16 bytes a file: its path (where in the .arc, 0 terminated), its size,
		// where its bytes are, its permissions (Unix style). Every part starts at a multiple of 4.
		// Nothing is compressed. Directories aren't listed: the files' parents are made when missing.
		struct File { std::string path; Bytes data; uint16_t permissions { 0x1A4 }; };
		struct Archive
		{
			Block manifest;
			std::vector<File> files;

			Bytes write(void) const;
			bool read(const Bytes& bytes, std::string& error);
		};
		// The abi and provides fields from the files themselves: DRX2 programs and DRL libraries.
		// (A library the package has itself isn't in abi.) False: one of them is broken.
		bool readAbis(const std::vector<File>& files, std::string& abi, std::string& provides, std::string& error);

		// ---- Hashes and keys (OpenSSL) ----
		std::string hex(const uint8_t* bytes, size_t size);
		std::string sha256(const Bytes& bytes);					// in hex
		std::string fingerprint(const Bytes& publicKey);		// what people compare: the start of its SHA-256, "1A2B 3C4D ..."
		// The private key: a PEM file (if it has a password, OpenSSL asks for it).
		bool createKey(const std::string& path, std::string& error);	// (never over an existing file; only the user can read it)
		bool publicKeyOf(const std::string& path, Bytes& publicKey, std::string& error);
		bool sign(const std::string& path, const Bytes& data, Bytes& signature, Bytes& publicKey, std::string& error);
		bool verify(const Bytes& publicKey, const Bytes& signature, const Bytes& data);
	}
}
