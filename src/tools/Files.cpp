#include "Files.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>

namespace dragon
{
	namespace files
	{
		namespace
		{
			// This computer's files.
			class HostFiles : public IFiles
			{
				public:
					eType type(const std::string& path) override
					{
						std::error_code ec;
						const auto status = std::filesystem::status(path, ec);
						if (ec || !std::filesystem::exists(status))
							return eType::None;
						return std::filesystem::is_directory(status) ? eType::Directory : eType::File;
					}
					bool read(const std::string& path, std::string& out) override
					{
						std::ifstream file(path, std::ios::binary);
						if (!file || isDirectory(path))
							return false;
						std::stringstream content;
						content << file.rdbuf();
						out = content.str();
						return true;
					}
					bool write(const std::string& path, const std::string& data) override
					{
						std::ofstream file(path, std::ios::binary);
						if (!file)
							return false;
						file.write(data.data(), (std::streamsize)data.size());
						return (bool)file;
					}
					bool makeDirs(const std::string& path) override
					{
						std::error_code ec;
						std::filesystem::create_directories(path, ec);
						return std::filesystem::is_directory(path, ec);
					}
					bool isAbsolute(const std::string& path) override { return std::filesystem::path(path).is_absolute(); }
					std::string join(const std::string& directory, const std::string& path) override { return (std::filesystem::path(directory) / path).string(); }
					std::string parent(const std::string& path) override { return std::filesystem::path(path).parent_path().string(); }
					std::string normal(const std::string& path) override { return std::filesystem::path(path).lexically_normal().string(); }
					std::string canonical(const std::string& path) override
					{
						std::error_code ec;
						const auto absolute = std::filesystem::absolute(path, ec);
						if (ec)
							return path;
						const auto result = std::filesystem::weakly_canonical(absolute, ec);
						return ec ? absolute.lexically_normal().string() : result.string();
					}
					std::string relative(const std::string& path, const std::string& base) override
					{
						return std::filesystem::path(path).lexically_relative(base).string();
					}
			};

			std::unique_ptr<IFiles> g_files;
			HostFiles g_host;
		}

		void use(std::unique_ptr<IFiles> files) { g_files = std::move(files); }
		bool isRemote(void) { return g_files != nullptr; }
		IFiles& current(void) { return g_files != nullptr ? *g_files : static_cast<IFiles&>(g_host); }

		bool read(const std::string& path, std::vector<uint8_t>& out)
		{
			std::string data;
			if (!read(path, data))
				return false;
			out.assign(data.begin(), data.end());
			return true;
		}

		bool write(const std::string& path, const std::vector<uint8_t>& data)
		{
			return write(path, std::string(data.begin(), data.end()));
		}

		// ---- The guest's paths ----

		namespace
		{
			std::string slashes(std::string path)
			{
				for (char& c : path)
				{
					if (c == '\\')
						c = '/';
				}
				return path;
			}

			std::vector<std::string> parts(const std::string& path)
			{
				std::vector<std::string> out;
				size_t start = 0;
				while (start <= path.size())
				{
					size_t end = path.find('/', start);
					if (end == std::string::npos)
						end = path.size();
					if (end > start)
						out.push_back(path.substr(start, end - start));
					start = end + 1;
				}
				return out;
			}
		}

		bool GuestPaths::isAbsolute(const std::string& path) { return !path.empty() && (path[0] == '/' || path[0] == '\\'); }

		std::string GuestPaths::join(const std::string& directory, const std::string& path)
		{
			if (isAbsolute(path) || directory.empty())
				return slashes(path);
			std::string d = slashes(directory);
			return d.back() == '/' ? d + slashes(path) : d + "/" + slashes(path);
		}

		std::string GuestPaths::parent(const std::string& path)
		{
			const std::string p = slashes(path);
			size_t slash = p.find_last_of('/');
			if (slash == std::string::npos)
				return "";
			while (slash > 0 && p[slash - 1] == '/')
				slash--;
			return slash == 0 ? "/" : p.substr(0, slash);
		}

		std::string GuestPaths::normal(const std::string& path)
		{
			const std::string p = slashes(path);
			const bool absolute = isAbsolute(p);
			std::vector<std::string> out;
			for (const auto& part : parts(p))
			{
				if (part == ".")
					continue;
				if (part == ".." && !out.empty() && out.back() != "..")
					out.pop_back();
				else if (part == ".." && absolute)
					continue;							// (/.. is /)
				else
					out.push_back(part);
			}
			std::string result = absolute ? "/" : "";
			for (size_t i = 0; i < out.size(); i++)
				result += (i > 0 ? "/" : "") + out[i];
			return result.empty() ? "." : result;
		}

		std::string GuestPaths::canonical(const std::string& path)
		{
			return normal(isAbsolute(path) ? path : m_cwd + "/" + path);
		}

		std::string GuestPaths::relative(const std::string& path, const std::string& base)
		{
			const auto to = parts(normal(path)), from = parts(normal(base));
			if (isAbsolute(path) != isAbsolute(base))
				return "";
			size_t same = 0;
			while (same < to.size() && same < from.size() && to[same] == from[same])
				same++;
			std::string result;
			for (size_t i = same; i < from.size(); i++)
				result += (result.empty() ? "" : "/") + std::string("..");
			for (size_t i = same; i < to.size(); i++)
				result += (result.empty() ? "" : "/") + to[i];
			return result.empty() ? "." : result;
		}
	}
}
