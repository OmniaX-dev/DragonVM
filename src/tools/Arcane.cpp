#include "Arcane.hpp"
#include "DynamicLinking.hpp"

#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <memory>
#include <set>
#include <tuple>

#ifdef _WIN32
	#include <io.h>
#endif
#include <fcntl.h>
#include <sys/stat.h>

namespace dragon
{
	namespace arcane
	{
		namespace
		{
			std::string trim(const std::string& s)
			{
				const size_t a = s.find_first_not_of(" \t\r");
				if (a == std::string::npos)
					return "";
				return s.substr(a, s.find_last_not_of(" \t\r") - a + 1);
			}

			bool fieldName(const std::string& s)
			{
				return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; });
			}

			// A number without a sign or a leading 0 (two spellings of a version would be two files).
			bool number(const std::string& s, uint32_t& out)
			{
				if (s.empty() || s.size() > 9 || (s.size() > 1 && s[0] == '0') || !std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
					return false;
				out = (uint32_t)std::stoul(s);
				return true;
			}

			using Key = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
			using Context = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>;
			using CFile = std::unique_ptr<std::FILE, int(*)(std::FILE*)>;

			Key readKey(const std::string& path, std::string& error)
			{
				CFile file(std::fopen(path.c_str(), "rb"), &std::fclose);
				Key key(file ? PEM_read_PrivateKey(file.get(), nullptr, nullptr, nullptr) : nullptr, &EVP_PKEY_free);
				ERR_clear_error();
				if (!file)
					error = "unable to open the key file '" + path + "'";
				else if (!key || EVP_PKEY_id(key.get()) != EVP_PKEY_ED25519)
				{
					error = "'" + path + "' isn't an Ed25519 private key (dtools repo new makes one)";
					key.reset();
				}
				return key;
			}

			bool rawPublic(EVP_PKEY* key, Bytes& out)
			{
				size_t size = KeySize;
				out.assign(KeySize, 0);
				return EVP_PKEY_get_raw_public_key(key, out.data(), &size) == 1 && size == KeySize;
			}
		}

		// ---- Text ----
		const std::string* Block::find(const std::string& name) const
		{
			for (const auto& f : fields)
			{
				if (f.name == name)
					return &f.value;
			}
			return nullptr;
		}

		std::string Block::get(const std::string& name) const
		{
			const std::string* v = find(name);
			return v == nullptr ? "" : *v;
		}

		void Block::set(const std::string& name, const std::string& value)
		{
			for (auto it = fields.begin(); it != fields.end(); ++it)
			{
				if (it->name != name)
					continue;
				if (value.empty())
					fields.erase(it);
				else
					it->value = value;
				return;
			}
			if (!value.empty())
				fields.push_back({ name, value, 0 });
		}

		bool parse(const std::string& text, std::vector<Block>& out, std::string& error, uint32_t firstLine)
		{
			uint32_t number = firstLine;
			bool open = false;
			for (size_t at = 0; at < text.size(); number++)
			{
				size_t end = text.find('\n', at);
				if (end == std::string::npos)
					end = text.size();
				const std::string line = trim(text.substr(at, end - at));
				at = end + 1;
				if (line.empty())
				{
					open = false;
					continue;
				}
				if (line[0] == '#')
					continue;
				const std::string where = "line " + std::to_string(number) + ": ";
				const size_t colon = line.find(':');
				if (colon == std::string::npos || !fieldName(line.substr(0, colon)))
				{
					error = where + "expected \"name: value\"";
					return false;
				}
				// (The guest's screen has no other characters, and a control one has no business here.)
				if (!std::all_of(line.begin(), line.end(), [](unsigned char c) { return c >= 0x20 && c < 0x7F; }))
				{
					error = where + "only plain ASCII characters are allowed";
					return false;
				}
				if (!open)
				{
					out.push_back({});
					out.back().line = number;
					open = true;
				}
				out.back().fields.push_back({ line.substr(0, colon), trim(line.substr(colon + 1)), number });
			}
			return true;
		}

		std::string write(const Block& block)
		{
			std::string s;
			for (const auto& f : block.fields)
				s += f.name + ": " + f.value + "\n";
			return s;
		}

		std::vector<std::string> split(const std::string& list)
		{
			std::vector<std::string> out;
			for (size_t at = 0; at <= list.size();)
			{
				size_t end = list.find(',', at);
				if (end == std::string::npos)
					end = list.size();
				const std::string item = trim(list.substr(at, end - at));
				if (!item.empty())
					out.push_back(item);
				at = end + 1;
			}
			return out;
		}

		// ---- Versions, dependencies ----
		std::string Version::str(void) const
		{
			return std::to_string(part[0]) + "." + std::to_string(part[1]) + "." + std::to_string(part[2]) + "-" + std::to_string(part[3]);
		}

		int Version::compare(const Version& o) const
		{
			for (int i = 0; i < 4; i++)
			{
				if (part[i] != o.part[i])
					return part[i] < o.part[i] ? -1 : 1;
			}
			return 0;
		}

		bool parseVersion(const std::string& text, Version& out, bool complete, uint32_t* count)
		{
			out = {};
			const size_t dash = text.find('-');
			const std::string numbers = text.substr(0, dash);
			uint32_t n = 0;
			for (size_t at = 0; at <= numbers.size(); n++)
			{
				size_t end = numbers.find('.', at);
				if (end == std::string::npos)
					end = numbers.size();
				if (n == 3 || !number(numbers.substr(at, end - at), out.part[n]))
					return false;
				at = end + 1;
			}
			if (dash != std::string::npos)
			{
				if (n != 3 || !number(text.substr(dash + 1), out.part[3]))
					return false;
				n = 4;
			}
			if (count != nullptr)
				*count = n;
			return !complete || n == 4;
		}

		bool Dependency::accepts(const Version& v) const
		{
			if (op.empty())
				return true;
			// Only as many numbers as were written count: ">= 1.2" and "> 1.2" see 1.2.5-3 as 1.2.
			Version a;
			for (uint32_t i = 0; i < count; i++)
				a.part[i] = v.part[i];
			const int c = a.compare(version);
			if (op == "=") return c == 0;
			if (op == ">=") return c >= 0;
			if (op == ">") return c > 0;
			if (op == "<=") return c <= 0;
			return c < 0;
		}

		bool parseDependency(const std::string& text, Dependency& out)
		{
			out = {};
			const size_t at = text.find_first_of("<>=");
			out.name = trim(text.substr(0, at));
			if (!validName(out.name))
				return false;
			if (at == std::string::npos)
				return true;
			const size_t end = text.find_first_not_of("<>=", at);
			if (end == std::string::npos)
				return false;
			out.op = text.substr(at, end - at);
			if (out.op != "=" && out.op != ">=" && out.op != ">" && out.op != "<=" && out.op != "<")
				return false;
			return parseVersion(trim(text.substr(end)), out.version, false, &out.count);
		}

		bool parseAbi(const std::string& text, Abi& out)
		{
			const size_t space = text.find(' ');
			if (space == std::string::npos || space == 0)
				return false;
			const std::string value = trim(text.substr(space));
			if (value.size() != 8 || !std::all_of(value.begin(), value.end(), [](unsigned char c) { return std::isdigit(c) != 0 || (c >= 'A' && c <= 'F'); }))
				return false;
			out.library = text.substr(0, space);
			out.abi = (uint32_t)std::stoul(value, nullptr, 16);
			return true;
		}

		std::string str(const Abi& abi)
		{
			char text[12];
			std::snprintf(text, sizeof(text), "%08X", abi.abi);
			return abi.library + " " + text;
		}

		bool validName(const std::string& name)
		{
			if (name.empty() || name.size() > MaxName || !((name[0] >= 'a' && name[0] <= 'z') || std::isdigit((unsigned char)name[0])))
				return false;
			return std::all_of(name.begin(), name.end(), [](unsigned char c) { return (c >= 'a' && c <= 'z') || std::isdigit(c) != 0 || c == '+' || c == '-' || c == '.' || c == '_'; });
		}

		std::string checkPath(const std::string& path, bool absolute)
		{
			if (path.empty() || path.size() > MaxPath)
				return path.empty() ? "it is empty" : "it is longer than " + std::to_string(MaxPath) + " characters";
			if (!std::all_of(path.begin(), path.end(), [](unsigned char c) { return c >= 0x20 && c < 0x7F; }))
				return "only plain ASCII characters are allowed";
			if (absolute != (path[0] == '/'))
				return absolute ? "it must start with '/'" : "a source package's paths don't start with '/'";
			for (size_t at = absolute ? 1 : 0; at <= path.size();)
			{
				size_t end = path.find('/', at);
				if (end == std::string::npos)
					end = path.size();
				const std::string part = path.substr(at, end - at);
				if (part.empty() || part == "." || part == "..")
					return "it has an empty part, \".\" or \"..\"";
				if (part.size() > MaxPathPart)
					return "'" + part + "' is longer than " + std::to_string(MaxPathPart) + " characters";
				at = end + 1;
			}
			// Arcane's own files, and the devices.
			if (path == "/arc" || path.rfind("/arc/", 0) == 0 || path == "/dev" || path.rfind("/dev/", 0) == 0)
				return "packages can't put files in /arc or /dev";
			return "";
		}

		// ---- The index ----
		bool sameEntry(const Block& a, const Block& b)
		{
			if (a.get("package") != b.get("package"))
				return false;
			const bool groupA = a.get("kind") == "group", groupB = b.get("kind") == "group";
			if (groupA || groupB)
				return true;									// (a group and a package can't have the same name)
			return a.get("version") == b.get("version") && a.get("kind") == b.get("kind") && a.get("arch") == b.get("arch");
		}

		bool Index::read(const std::string& text, std::string& error)
		{
			info = {};
			entries.clear();
			const size_t end = text.find('\n');
			const std::string first = trim(text.substr(0, end));
			if (first != IndexHeader)
			{
				error = first.rfind("arcane-index ", 0) == 0 ? "it is of another version of the format (" + first + ")" : "it isn't an index (its first line isn't \"" + std::string(IndexHeader) + "\")";
				return false;
			}
			if (end == std::string::npos)
				return true;
			std::vector<Block> blocks;
			if (!parse(text.substr(end + 1), blocks, error, 2))
				return false;
			for (size_t i = 0; i < blocks.size(); i++)
			{
				if (blocks[i].find("package") != nullptr)
					entries.push_back(blocks[i]);
				else if (i == 0)
					info = blocks[i];
				else
				{
					error = "line " + std::to_string(blocks[i].line) + ": a block without \"package\"";
					return false;
				}
			}
			return true;
		}

		std::string Index::write(void) const
		{
			std::vector<Block> sorted = entries;
			std::stable_sort(sorted.begin(), sorted.end(), [](const Block& a, const Block& b) {
				const std::string nameA = a.get("package"), nameB = b.get("package");
				if (nameA != nameB)
					return nameA < nameB;
				Version va, vb;
				parseVersion(a.get("version"), va, false);
				parseVersion(b.get("version"), vb, false);
				const int c = va.compare(vb);
				return c != 0 ? c < 0 : std::make_tuple(a.get("kind"), a.get("arch")) < std::make_tuple(b.get("kind"), b.get("arch"));
			});
			std::string s = std::string(IndexHeader) + "\n" + arcane::write(info);
			for (const auto& e : sorted)
				s += "\n" + arcane::write(e);
			return s;
		}

		uint32_t Index::serial(void) const
		{
			uint32_t n = 0;
			return number(info.get("serial"), n) ? n : 0;
		}

		// ---- .arc ----
		namespace
		{
			constexpr size_t HeaderSize = 0x20;
			constexpr size_t EntrySize = 16;
			inline size_t align(size_t n) { return (n + 3) & ~(size_t)3; }
		}

		Bytes Archive::write(void) const
		{
			const std::string text = arcane::write(manifest);
			const size_t table = align(HeaderSize + text.size());
			size_t at = table + files.size() * EntrySize;
			std::vector<size_t> paths, data;
			for (const auto& f : files)
			{
				paths.push_back(at);
				at += f.path.size() + 1;
			}
			at = align(at);
			for (const auto& f : files)
			{
				data.push_back(at);
				at = align(at + f.data.size());
			}
			Bytes out(at, 0);
			std::memcpy(&out[0], "ARC1", 4);
			drx::writeU32(&out[0x04], (uint32_t)at);
			drx::writeU32(&out[0x08], (uint32_t)text.size());
			drx::writeU32(&out[0x0C], (uint32_t)files.size());
			drx::writeU32(&out[0x10], (uint32_t)table);
			std::copy(text.begin(), text.end(), out.begin() + HeaderSize);
			for (size_t i = 0; i < files.size(); i++)
			{
				uint8_t* e = &out[table + i * EntrySize];
				drx::writeU32(e, (uint32_t)paths[i]);
				drx::writeU32(e + 4, (uint32_t)files[i].data.size());
				drx::writeU32(e + 8, (uint32_t)data[i]);
				drx::writeU32(e + 12, files[i].permissions);
				std::copy(files[i].path.begin(), files[i].path.end(), out.begin() + (std::ptrdiff_t)paths[i]);
				std::copy(files[i].data.begin(), files[i].data.end(), out.begin() + (std::ptrdiff_t)data[i]);
			}
			return out;
		}

		bool Archive::read(const Bytes& bytes, std::string& error)
		{
			manifest = {};
			files.clear();
			auto fits = [&](uint64_t at, uint64_t size) { return at + size <= bytes.size(); };
			if (bytes.size() < HeaderSize || std::memcmp(bytes.data(), "ARC1", 4) != 0)
			{
				error = "it isn't a .arc file";
				return false;
			}
			const uint32_t textSize = drx::readU32(&bytes[0x08]), count = drx::readU32(&bytes[0x0C]), table = drx::readU32(&bytes[0x10]);
			if (drx::readU32(&bytes[0x04]) != bytes.size() || !fits(HeaderSize, textSize) || !fits(table, (uint64_t)count * EntrySize))
			{
				error = "it is cut short";
				return false;
			}
			std::vector<Block> blocks;
			if (!parse(std::string(bytes.begin() + HeaderSize, bytes.begin() + HeaderSize + textSize), blocks, error) || blocks.size() != 1)
			{
				error = "its manifest: " + (error.empty() ? std::string("not one block") : error);
				return false;
			}
			manifest = blocks[0];
			for (uint32_t i = 0; i < count; i++)
			{
				const uint8_t* e = &bytes[table + i * EntrySize];
				const uint32_t path = drx::readU32(e), size = drx::readU32(e + 4), data = drx::readU32(e + 8);
				File f;
				f.permissions = (uint16_t)(drx::readU32(e + 12) & 0xFFF);
				const auto end = path < bytes.size() ? std::find(bytes.begin() + path, bytes.end(), 0) : bytes.end();
				if (end == bytes.end() || !fits(data, size))
				{
					error = "the place of file " + std::to_string(i + 1) + " isn't in it";
					return false;
				}
				f.path.assign(bytes.begin() + path, end);
				f.data.assign(bytes.begin() + data, bytes.begin() + data + size);
				files.push_back(std::move(f));
			}
			return true;
		}

		bool readAbis(const std::vector<File>& files, std::string& abi, std::string& provides, std::string& error)
		{
			std::set<std::pair<std::string, uint32_t>> needed, given;
			for (const auto& f : files)
			{
				std::string message;
				if (dyn::isProgram(f.data))
				{
					dyn::Program p;
					if (!dyn::read(f.data, p, message))
					{
						error = f.path + ": " + message;
						return false;
					}
					for (const auto& l : p.libraries)
						needed.insert({ l.name, l.abi });
				}
				else if (dyn::isLibrary(f.data))
				{
					dyn::Library l;
					if (!dyn::read(f.data, l, message))
					{
						error = f.path + ": " + message;
						return false;
					}
					given.insert({ l.name, l.abi });
					for (const auto& d : l.dependencies)
						needed.insert({ d.name, d.abi });
				}
			}
			abi.clear();
			provides.clear();
			auto add = [](std::string& list, const std::pair<std::string, uint32_t>& l) { list += (list.empty() ? "" : ", ") + str(Abi { l.first, l.second }); };
			for (const auto& l : needed)
			{
				if (given.count(l) == 0)
					add(abi, l);
			}
			for (const auto& l : given)
				add(provides, l);
			return true;
		}

		// ---- Hashes and keys ----
		std::string hex(const uint8_t* bytes, size_t size)
		{
			static const char* digits = "0123456789abcdef";
			std::string s;
			for (size_t i = 0; i < size; i++)
			{
				s += digits[bytes[i] >> 4];
				s += digits[bytes[i] & 15];
			}
			return s;
		}

		std::string sha256(const Bytes& bytes)
		{
			uint8_t digest[32] = { 0 };
			if (EVP_Digest(bytes.data(), bytes.size(), digest, nullptr, EVP_sha256(), nullptr) != 1)
				return "";
			return hex(digest, sizeof(digest));
		}

		std::string fingerprint(const Bytes& publicKey)
		{
			const std::string h = sha256(publicKey);
			std::string s;
			for (size_t i = 0; i < 32 && i < h.size(); i++)
			{
				if (i > 0 && i % 4 == 0)
					s += ' ';
				s += (char)std::toupper((unsigned char)h[i]);
			}
			return s;
		}

		bool createKey(const std::string& path, std::string& error)
		{
			EVP_PKEY* raw = nullptr;
			std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> context(EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, nullptr), &EVP_PKEY_CTX_free);
			if (!context || EVP_PKEY_keygen_init(context.get()) != 1 || EVP_PKEY_keygen(context.get(), &raw) != 1)
			{
				ERR_clear_error();
				error = "unable to make a key";
				return false;
			}
			Key key(raw, &EVP_PKEY_free);
			// A new file, that only the user can read from the moment it exists.
#ifdef _WIN32
			const int fd = _open(path.c_str(), _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY, _S_IREAD | _S_IWRITE);
			CFile file(fd < 0 ? nullptr : _fdopen(fd, "wb"), &std::fclose);
#else
			const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, S_IRUSR | S_IWUSR);
			CFile file(fd < 0 ? nullptr : ::fdopen(fd, "wb"), &std::fclose);
#endif
			if (!file)
			{
				error = "unable to create the key file '" + path + "'";
				return false;
			}
			const bool written = PEM_write_PrivateKey(file.get(), key.get(), nullptr, nullptr, 0, nullptr, nullptr) == 1;
			if (std::fclose(file.release()) != 0 || !written)
			{
				error = "unable to write the key file '" + path + "'";
				return false;
			}
			return true;
		}

		bool publicKeyOf(const std::string& path, Bytes& publicKey, std::string& error)
		{
			Key key = readKey(path, error);
			if (!key)
				return false;
			if (!rawPublic(key.get(), publicKey))
				error = "unable to get the public key of '" + path + "'";
			return error.empty();
		}

		bool sign(const std::string& path, const Bytes& data, Bytes& signature, Bytes& publicKey, std::string& error)
		{
			Key key = readKey(path, error);
			if (!key)
				return false;
			Context context(EVP_MD_CTX_new(), &EVP_MD_CTX_free);
			size_t size = SignatureSize;
			signature.assign(SignatureSize, 0);
			if (!context || !rawPublic(key.get(), publicKey) || EVP_DigestSignInit(context.get(), nullptr, nullptr, nullptr, key.get()) != 1
				|| EVP_DigestSign(context.get(), signature.data(), &size, data.data(), data.size()) != 1 || size != SignatureSize)
			{
				ERR_clear_error();
				error = "unable to sign";
				return false;
			}
			return true;
		}

		bool verify(const Bytes& publicKey, const Bytes& signature, const Bytes& data)
		{
			if (publicKey.size() != KeySize || signature.size() != SignatureSize)
				return false;
			Key key(EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, publicKey.data(), KeySize), &EVP_PKEY_free);
			Context context(EVP_MD_CTX_new(), &EVP_MD_CTX_free);
			const bool good = key && context && EVP_DigestVerifyInit(context.get(), nullptr, nullptr, nullptr, key.get()) == 1
				&& EVP_DigestVerify(context.get(), signature.data(), SignatureSize, data.data(), data.size()) == 1;
			ERR_clear_error();
			return good;
		}
	}
}
