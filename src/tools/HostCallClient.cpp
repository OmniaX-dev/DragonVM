#include "HostCallClient.hpp"
#include "HostCall.hpp"
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <streambuf>
#include <algorithm>
#ifdef _WIN32
	#include <fcntl.h>
	#include <io.h>
	#define dup _dup
	#define dup2 _dup2
	#define write _write
	#define fileno _fileno
#else
	#include <unistd.h>
#endif

namespace dragon
{
	namespace hostcall
	{
		namespace
		{
			int g_out = -1;			// where the frames go (the real stdout: fd 1 is stderr's now)

			void writeAll(const char* data, size_t size)
			{
				while (size > 0)
				{
					const auto n = write(g_out, data, (unsigned)size);
					if (n <= 0)
						std::_Exit(1);		// (dvm closed the pipe: the guest is gone)
					data += n;
					size -= (size_t)n;
				}
			}

			void send(const std::string& message)
			{
				std::string frame;
				putWord(frame, (uint32_t)message.size());
				frame += message;
				writeAll(frame.data(), frame.size());
			}

			void readAll(char* data, size_t size)
			{
				if (size > 0 && std::fread(data, 1, size, stdin) != size)
					std::_Exit(1);
			}

			// std::cout and std::cerr: the text, as Out and Err messages (a line at a time).
			class MessageBuffer : public std::streambuf
			{
				public:
					explicit MessageBuffer(char kind) : m_kind(kind) {  }
					void send_text(void)
					{
						if (!m_text.empty())
							Client::print(m_kind, m_text);
						m_text.clear();
					}

				protected:
					int_type overflow(int_type c) override
					{
						if (c == traits_type::eof())
							return 0;
						m_text += (char)c;
						if (c == '\n' || m_text.size() >= 4096)
							send_text();
						return c;
					}
					std::streamsize xsputn(const char* s, std::streamsize n) override
					{
						for (std::streamsize i = 0; i < n; i++)
							overflow((unsigned char)s[i]);
						return n;
					}
					int sync(void) override
					{
						send_text();
						return 0;
					}

				private:
					char m_kind;
					std::string m_text;
			};

			MessageBuffer* g_out_text = nullptr;
			MessageBuffer* g_err_text = nullptr;

			// The guest's files.
			class GuestFiles : public files::GuestPaths
			{
				public:
					using GuestPaths::GuestPaths;

					files::eType type(const std::string& path) override
					{
						std::string request(1, Kinds::Stat);
						request += canonical(path);
						const std::string answer = Client::ask(request);
						const int32_t result = (int32_t)getWord(answer, 0);
						return result == 1 ? files::eType::File : result == 2 ? files::eType::Directory : files::eType::None;
					}
					bool read(const std::string& path, std::string& out) override
					{
						out.clear();
						const std::string file = canonical(path);
						while (true)
						{
							std::string request(1, Kinds::Read);
							putWord(request, (uint32_t)out.size());
							putWord(request, MaxData);
							request += file;
							const std::string answer = Client::ask(request);
							const int32_t n = (int32_t)getWord(answer, 0);
							if (n < 0 || answer.size() < 4 + (size_t)n)
								return false;
							out.append(answer, 4, (size_t)n);
							if ((uint32_t)n < MaxData)
								return true;
						}
					}
					bool write(const std::string& path, const std::string& data) override
					{
						const std::string file = canonical(path);
						size_t at = 0;
						do
						{
							const size_t size = std::min<size_t>(data.size() - at, MaxData);
							std::string request(1, Kinds::Write);
							putWord(request, (uint32_t)at);
							putWord(request, (uint32_t)file.size());
							request += file;
							request.append(data, at, size);
							const int32_t n = (int32_t)getWord(Client::ask(request), 0);
							if (n != (int32_t)size)
								return false;
							at += size;
						} while (at < data.size());
						return true;
					}
					bool makeDirs(const std::string& path) override
					{
						std::string request(1, Kinds::MakeDirs);
						request += canonical(path);
						return (int32_t)getWord(Client::ask(request), 0) >= 0;
					}
			};
		}

		void Client::start(const std::string& cwd)
		{
			#ifdef _WIN32
				_setmode(_fileno(stdin), _O_BINARY);
				_setmode(_fileno(stdout), _O_BINARY);
			#endif
			// The frames get the real stdout; whatever else writes to it (printf) goes to stderr,
			// which dvm passes on as Err.
			std::fflush(stdout);
			g_out = dup(fileno(stdout));
			dup2(fileno(stderr), fileno(stdout));
			g_out_text = new MessageBuffer(Kinds::Out);
			g_err_text = new MessageBuffer(Kinds::Err);
			std::cout.rdbuf(g_out_text);
			std::cerr.rdbuf(g_err_text);
			std::atexit(flush);
			files::use(std::make_unique<GuestFiles>(cwd));
		}

		std::string Client::ask(const std::string& request)
		{
			flush();							// (what was printed before the request, first)
			hostcall::send(request);
			const std::string answer = next();
			if (answer[0] != Kinds::Answer)
				std::_Exit(1);
			return answer.substr(1);
		}

		void Client::send(const std::string& message)
		{
			flush();
			hostcall::send(message);
		}

		std::string Client::next(void)
		{
			char size[4];
			readAll(size, 4);
			const uint32_t n = getWord(std::string(size, 4), 0);
			if (n == 0 || n > MaxMessage)
				std::_Exit(1);
			std::string message(n, '\0');
			readAll(message.data(), n);
			return message;
		}

		void Client::print(char kind, const std::string& text)
		{
			for (size_t at = 0; at < text.size(); at += MaxData)
				hostcall::send(std::string(1, kind) + text.substr(at, MaxData));
		}

		void Client::flush(void)
		{
			if (g_out_text != nullptr)
				g_out_text->send_text();
			if (g_err_text != nullptr)
				g_err_text->send_text();
		}
	}
}
