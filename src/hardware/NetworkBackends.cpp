#include "NetworkBackends.hpp"
#include "NetworkPolicy.hpp"
#include <curl/curl.h>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <list>
#include <thread>
#ifndef _WIN32
	#include <netinet/in.h>
	#include <sys/socket.h>
#endif

namespace dragon
{
	namespace hw
	{
		using interface::NetworkChannel;
		using interface::tNetworkRequest;
		using interface::tNetErrors;

		namespace
		{
			std::string to_lower(std::string text)
			{
				std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return cast<char>(std::tolower(c)); });
				return text;
			}

			// An http(s) URL's parts, as curl understands them (no scheme: https).
			struct tUrl
			{
				std::string full, scheme, host, path;		// host: lower case, without []; path: decoded

				bool parse(const std::string& text)
				{
					CURLU* url = curl_url();
					if (url == nullptr)
						return false;
					bool ok = text.find('\0') == std::string::npos
						&& curl_url_set(url, CURLUPART_URL, text.c_str(), CURLU_DEFAULT_SCHEME | CURLU_URLENCODE) == CURLUE_OK;
					auto l_get = [&](CURLUPart part, std::string& out, u32 flags) -> bool {
						char* value = nullptr;
						if (curl_url_get(url, part, &value, flags) != CURLUE_OK || value == nullptr)
							return false;
						out = value;
						curl_free(value);
						return true;
					};
					ok = ok && l_get(CURLUPART_SCHEME, scheme, 0) && l_get(CURLUPART_HOST, host, 0)
						&& l_get(CURLUPART_PATH, path, CURLU_URLDECODE) && l_get(CURLUPART_URL, full, 0);
					curl_url_cleanup(url);
					scheme = to_lower(scheme);
					host = to_lower(host);
					if (host.size() > 2 && host.front() == '[' && host.back() == ']')
						host = host.substr(1, host.size() - 2);
					if (!host.empty() && host.back() == '.')
						host.pop_back();
					return ok && !host.empty() && (scheme == "http" || scheme == "https");
				}
			};



			// Files instead of a network. Everything happens in the calls: no thread.
			class FolderBackend : public interface::INetworkBackend
			{
				public:
					inline FolderBackend(const std::string& path) : m_root(path) {  }

					i32 start(const tNetworkRequest& request, std::shared_ptr<NetworkChannel> channel) override
					{
						tUrl url;
						if (!url.parse(request.url))
							return tNetErrors::BadUrl;
						const std::filesystem::path relative(url.path.substr(url.path.find_first_not_of('/') == std::string::npos ? url.path.size() : url.path.find_first_not_of('/')));
						bool found = !relative.empty() && !relative.is_absolute() && url.host.find_first_of("/\\") == std::string::npos && url.host.find("..") == std::string::npos;
						for (const auto& part : relative)
							found = found && part != "..";
						const auto file = m_root / url.host / relative;
						std::error_code error;
						found = found && std::filesystem::is_regular_file(file, error);
						if (request.method == tNetworkRequest::eMethod::Post)
							return respond_text(*channel, 405, "Method not allowed\n");
						if (!found)
							return respond_text(*channel, 404, "Not found\n");
						auto stream = std::make_unique<std::ifstream>(file, std::ios::binary);
						if (!*stream)
							return respond_text(*channel, 403, "Forbidden\n");
						channel->respond(200, cast<u32>(std::filesystem::file_size(file, error)), "application/octet-stream");
						if (request.method == tNetworkRequest::eMethod::Head)
						{
							channel->finish();
							return 0;
						}
						m_files.push_back({ std::move(channel), std::move(stream) });
						wake();
						return 0;
					}

					void wake(void) override
					{
						m_files.remove_if([](tFile& file) -> bool {
							std::vector<u8> block(16 * 1024);
							while (!file.channel->isCancelled() && file.channel->hasRoom())
							{
								file.stream->read(reinterpret_cast<char*>(block.data()), cast<std::streamsize>(block.size()));
								const u32 count = cast<u32>(file.stream->gcount());
								if (count > 0)
									file.channel->push(block.data(), count);
								if (count < block.size())
								{
									file.channel->finish();
									return true;
								}
							}
							return file.channel->isCancelled();
						});
					}

				private:
					static i32 respond_text(NetworkChannel& channel, u32 status, const char* text)
					{
						const u32 size = cast<u32>(std::strlen(text));
						channel.respond(status, size, "text/plain");
						channel.push(reinterpret_cast<const u8*>(text), size);
						channel.finish();
						return 0;
					}

				private:
					struct tFile
					{
						std::shared_ptr<NetworkChannel> channel;
						std::unique_ptr<std::ifstream> stream;
					};
					std::filesystem::path m_root;
					std::list<tFile> m_files;
			};



			// The real network: every transfer on one thread, through a curl multi handle.
			class CurlBackend : public interface::INetworkBackend
			{
				private: struct tTransfer
				{
					CurlBackend* backend { nullptr };
					CURL* easy { nullptr };
					curl_slist* headers { nullptr };
					tNetworkRequest request;
					tUrl url;
					std::shared_ptr<NetworkChannel> channel;
					u32 redirects { 0 };
					bool paused { false };
					bool responded { false };
					bool blocked { false };			// the policy refused an address
					// The response being read:
					bool redirecting { false };
					bool hasLocation { false };
					bool encoded { false };			// (its length isn't the body's)
					u32 length { NetworkChannel::UnknownLength };
					std::string type;

					~tTransfer(void)
					{
						if (easy != nullptr) curl_easy_cleanup(easy);
						curl_slist_free_all(headers);
					}
				};

				public:
					inline static constexpr u32 MaxRedirects = 10;

				public:
					inline CurlBackend(const NetworkPolicy& policy) : m_policy(policy)
					{
						curl_global_init(CURL_GLOBAL_DEFAULT);
						m_multi = curl_multi_init();
						if (m_multi != nullptr)
							m_thread = std::thread([this](void) { run(); });
					}
					~CurlBackend(void)
					{
						m_stop = true;
						if (m_multi != nullptr)
						{
							curl_multi_wakeup(m_multi);
							m_thread.join();
							curl_multi_cleanup(m_multi);
						}
						curl_global_cleanup();
					}
					inline bool isValid(void) const { return m_multi != nullptr; }

					i32 start(const tNetworkRequest& request, std::shared_ptr<NetworkChannel> channel) override
					{
						auto transfer = std::make_unique<tTransfer>();
						if (!transfer->url.parse(request.url))
							return tNetErrors::BadUrl;
						if (!m_policy.isHostAllowed(transfer->url.host))
							return tNetErrors::Blocked;
						transfer->backend = this;
						transfer->request = request;
						transfer->channel = std::move(channel);
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							m_new.push_back(std::move(transfer));
						}
						curl_multi_wakeup(m_multi);
						return 0;
					}
					void wake(void) override { curl_multi_wakeup(m_multi); }

				private:
					void run(void)
					{
						while (!m_stop)
						{
							std::list<std::unique_ptr<tTransfer>> added;
							{
								std::lock_guard<std::mutex> lock(m_mutex);
								added.swap(m_new);
							}
							for (auto& transfer : added)
							{
								transfer->easy = curl_easy_init();
								if (transfer->easy == nullptr)
								{
									transfer->channel->finish(tNetErrors::ConnectFailed);
									continue;
								}
								begin(*transfer);
								m_transfers.push_back(std::move(transfer));
							}
							m_transfers.remove_if([this](std::unique_ptr<tTransfer>& transfer) -> bool {
								if (!transfer->channel->isCancelled())
									return false;
								curl_multi_remove_handle(m_multi, transfer->easy);
								return true;
							});
							for (auto& transfer : m_transfers)
							{
								if (transfer->paused && transfer->channel->hasRoom())
								{
									transfer->paused = false;		// (before: the call may pause it again)
									curl_easy_pause(transfer->easy, CURLPAUSE_CONT);
								}
							}

							int running = 0;
							curl_multi_perform(m_multi, &running);
							int left = 0;
							while (CURLMsg* message = curl_multi_info_read(m_multi, &left))
							{
								if (message->msg == CURLMSG_DONE)
									done(message->easy_handle, message->data.result);
							}
							curl_multi_poll(m_multi, nullptr, 0, 1000, nullptr);
						}
						for (auto& transfer : m_transfers)
							curl_multi_remove_handle(m_multi, transfer->easy);
						m_transfers.clear();
					}

					// (Re)starts a transfer at its url.
					void begin(tTransfer& transfer)
					{
						CURL* easy = transfer.easy;
						curl_easy_reset(easy);
						curl_slist_free_all(transfer.headers);
						transfer.headers = curl_slist_append(nullptr, "Expect:");
						for (const auto& header : transfer.request.headers)
							transfer.headers = curl_slist_append(transfer.headers, header.c_str());
						transfer.redirecting = false;
						transfer.blocked = false;

						curl_easy_setopt(easy, CURLOPT_PRIVATE, &transfer);
						curl_easy_setopt(easy, CURLOPT_URL, transfer.url.full.c_str());
						curl_easy_setopt(easy, CURLOPT_PROTOCOLS_STR, "http,https");
						curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 0L);		// (done(): each one is checked)
						curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
						// No proxy: it would make the connections, and the addresses couldn't be checked.
						curl_easy_setopt(easy, CURLOPT_PROXY, "");
						// (a generic name; a "User-Agent" header of the guest's replaces it)
						curl_easy_setopt(easy, CURLOPT_USERAGENT, (std::string("curl/") + curl_version_info(CURLVERSION_NOW)->version).c_str());
						curl_easy_setopt(easy, CURLOPT_ACCEPT_ENCODING, "");		// everything curl can decode
						curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT, 15L);
						curl_easy_setopt(easy, CURLOPT_LOW_SPEED_LIMIT, 1L);		// (nothing at all for 30 s)
						curl_easy_setopt(easy, CURLOPT_LOW_SPEED_TIME, 30L);
						curl_easy_setopt(easy, CURLOPT_HTTPHEADER, transfer.headers);
						curl_easy_setopt(easy, CURLOPT_HEADERFUNCTION, &CurlBackend::on_header);
						curl_easy_setopt(easy, CURLOPT_HEADERDATA, &transfer);
						curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, &CurlBackend::on_data);
						curl_easy_setopt(easy, CURLOPT_WRITEDATA, &transfer);
						curl_easy_setopt(easy, CURLOPT_OPENSOCKETFUNCTION, &CurlBackend::on_open_socket);
						curl_easy_setopt(easy, CURLOPT_OPENSOCKETDATA, &transfer);
						#ifdef _WIN32
							curl_easy_setopt(easy, CURLOPT_SSL_OPTIONS, (long)CURLSSLOPT_NATIVE_CA);
						#endif
						if (transfer.request.method == tNetworkRequest::eMethod::Head)
							curl_easy_setopt(easy, CURLOPT_NOBODY, 1L);
						else if (transfer.request.method == tNetworkRequest::eMethod::Post)
						{
							curl_easy_setopt(easy, CURLOPT_POST, 1L);
							curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE_LARGE, cast<curl_off_t>(transfer.request.body.size()));
							curl_easy_setopt(easy, CURLOPT_POSTFIELDS, transfer.request.body.data());
						}
						curl_multi_add_handle(m_multi, easy);
					}

					void done(CURL* easy, CURLcode result)
					{
						char* data = nullptr;
						curl_easy_getinfo(easy, CURLINFO_PRIVATE, &data);
						tTransfer& transfer = *reinterpret_cast<tTransfer*>(data);
						i32 error = get_error(transfer, result);
						if (error == 0 && transfer.redirecting)
						{
							char* location = nullptr;
							long status = 0;
							curl_easy_getinfo(easy, CURLINFO_REDIRECT_URL, &location);
							curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &status);
							const std::string target = (location != nullptr ? location : "");
							curl_multi_remove_handle(m_multi, easy);
							error = redirect(transfer, target, cast<u32>(status));
							if (error == 0)
							{
								begin(transfer);
								return;
							}
						}
						else
							curl_multi_remove_handle(m_multi, easy);
						if (error == 0 && !transfer.responded)
							error = tNetErrors::BadResponse;
						transfer.channel->finish(error);
						m_transfers.remove_if([&](const std::unique_ptr<tTransfer>& t) { return t.get() == &transfer; });
					}

					// The transfer's next request, checked like the first one.
					i32 redirect(tTransfer& transfer, const std::string& target, u32 status)
					{
						tUrl url;
						if (++transfer.redirects > MaxRedirects)
							return tNetErrors::TooManyRedirects;
						if (!url.parse(target))
							return tNetErrors::BadResponse;
						if (!m_policy.isHostAllowed(url.host) || (transfer.url.scheme == "https" && url.scheme != "https"))
							return tNetErrors::Blocked;
						if (url.host != transfer.url.host || url.scheme != transfer.url.scheme)
						{
							// (secrets meant for the first site)
							auto& headers = transfer.request.headers;
							headers.erase(std::remove_if(headers.begin(), headers.end(), [](const std::string& header) -> bool {
								const std::string name = to_lower(header.substr(0, header.find(':')));
								return name == "authorization" || name == "cookie";
							}), headers.end());
						}
						if (transfer.request.method == tNetworkRequest::eMethod::Post && status != 307 && status != 308)
						{
							transfer.request.method = tNetworkRequest::eMethod::Get;
							transfer.request.body.clear();
						}
						transfer.url = url;
						return 0;
					}

					static i32 get_error(const tTransfer& transfer, CURLcode result)
					{
						switch (result)
						{
							case CURLE_OK: return 0;
							case CURLE_URL_MALFORMAT:
							case CURLE_UNSUPPORTED_PROTOCOL: return tNetErrors::BadUrl;
							case CURLE_COULDNT_RESOLVE_HOST: return tNetErrors::HostNotFound;
							case CURLE_COULDNT_CONNECT: return transfer.blocked ? tNetErrors::Blocked : tNetErrors::ConnectFailed;
							case CURLE_SSL_CONNECT_ERROR:
							case CURLE_PEER_FAILED_VERIFICATION:
							case CURLE_SSL_CACERT_BADFILE:
							case CURLE_SSL_CERTPROBLEM:
							case CURLE_SSL_CIPHER:
							case CURLE_SSL_ISSUER_ERROR: return tNetErrors::TlsFailed;
							case CURLE_OPERATION_TIMEDOUT: return tNetErrors::Timeout;
							case CURLE_PARTIAL_FILE:
							case CURLE_GOT_NOTHING:
							case CURLE_SEND_ERROR:
							case CURLE_RECV_ERROR: return tNetErrors::ConnectionLost;
							default: return transfer.blocked ? tNetErrors::Blocked : tNetErrors::BadResponse;
						}
					}

					static size_t on_header(char* data, size_t size, size_t count, void* user)
					{
						tTransfer& transfer = *static_cast<tTransfer*>(user);
						const size_t bytes = size * count;
						std::string line(data, bytes);
						while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
							line.pop_back();
						if (transfer.responded)
							return bytes;		// (trailers, after the body)
						if (line.rfind("HTTP/", 0) == 0)
						{
							transfer.hasLocation = false;
							transfer.encoded = false;
							transfer.length = NetworkChannel::UnknownLength;
							transfer.type.clear();
							return bytes;
						}
						if (!line.empty())
						{
							const size_t colon = line.find(':');
							if (colon == std::string::npos)
								return bytes;
							const std::string name = to_lower(line.substr(0, colon));
							const size_t first = line.find_first_not_of(" \t", colon + 1);
							const std::string value = (first == std::string::npos ? "" : line.substr(first));
							if (name == "location")
								transfer.hasLocation = !value.empty();
							else if (name == "content-type")
								transfer.type = value;
							else if (name == "content-encoding")
								transfer.encoded = to_lower(value) != "identity";
							else if (name == "content-length" && !value.empty() && value.size() <= 10 && value.find_first_not_of("0123456789") == std::string::npos)
								transfer.length = cast<u32>(std::min<u64>(std::stoull(value), NetworkChannel::UnknownLength));
							return bytes;
						}
						// The empty line: the head's end.
						long status = 0;
						curl_easy_getinfo(transfer.easy, CURLINFO_RESPONSE_CODE, &status);
						if (status < 200)
							return bytes;		// (100 Continue: the response is still to come)
						transfer.redirecting = transfer.hasLocation && (status == 301 || status == 302 || status == 303 || status == 307 || status == 308);
						if (!transfer.redirecting)
						{
							transfer.responded = true;
							transfer.channel->respond(cast<u32>(status), transfer.encoded ? NetworkChannel::UnknownLength : transfer.length, transfer.type);
						}
						return bytes;
					}

					static size_t on_data(char* data, size_t size, size_t count, void* user)
					{
						tTransfer& transfer = *static_cast<tTransfer*>(user);
						const size_t bytes = size * count;
						if (transfer.channel->isCancelled())
							return CURL_WRITEFUNC_ERROR;
						if (transfer.redirecting || bytes == 0)
							return bytes;
						if (transfer.channel->push(reinterpret_cast<const u8*>(data), cast<u32>(bytes)))
							return bytes;
						transfer.paused = true;
						return CURL_WRITEFUNC_PAUSE;
					}

					// The address a connection goes to, whatever name led there.
					static curl_socket_t on_open_socket(void* user, curlsocktype purpose, curl_sockaddr* address)
					{
						tTransfer& transfer = *static_cast<tTransfer*>(user);
						const auto& policy = transfer.backend->m_policy;
						bool allowed = false;
						if (purpose == CURLSOCKTYPE_IPCXN && address->family == AF_INET)
							allowed = policy.isAddressAllowed(reinterpret_cast<const u8*>(&reinterpret_cast<const sockaddr_in*>(&address->addr)->sin_addr), 4);
						else if (purpose == CURLSOCKTYPE_IPCXN && address->family == AF_INET6)
							allowed = policy.isAddressAllowed(reinterpret_cast<const u8*>(&reinterpret_cast<const sockaddr_in6*>(&address->addr)->sin6_addr), 16);
						if (!allowed)
						{
							transfer.blocked = true;
							return CURL_SOCKET_BAD;
						}
						return socket(address->family, address->socktype, address->protocol);
					}

				private:
					const NetworkPolicy m_policy;
					CURLM* m_multi { nullptr };
					std::thread m_thread;
					std::atomic<bool> m_stop { false };
					std::mutex m_mutex;								// guards m_new
					std::list<std::unique_ptr<tTransfer>> m_new;
					std::list<std::unique_ptr<tTransfer>> m_transfers;	// (the thread's)
			};
		}

		bool bindNetworkBackend(interface::NetworkCard& card, const String& description, const String& allow, String& outError)
		{
			card.unbind();
			String text = description;
			text.trim();
			const String kind = text.new_toLower();
			if (text.empty() || kind == "off")
				return true;
			if (kind == "on")
			{
				NetworkPolicy policy;
				std::string entry;
				if (!policy.parse(allow.cpp_str(), entry))
				{
					outError = String("network.allow: not a host name or an address: ").add(entry);
					return false;
				}
				auto backend = std::make_unique<CurlBackend>(policy);
				if (!backend->isValid())
				{
					outError = "unable to start libcurl";
					return false;
				}
				card.bind(std::move(backend));
				return true;
			}
			if (kind.cpp_str().rfind("folder:", 0) == 0)
			{
				String path = text.cpp_str().substr(7);
				path.trim();
				std::error_code error;
				if (!std::filesystem::is_directory(path.cpp_str(), error))
				{
					outError = String("not a folder: ").add(path);
					return false;
				}
				card.bind(std::make_unique<FolderBackend>(path.cpp_str()));
				return true;
			}
			outError = String("unknown network: ").add(text).add(" (expected off, on, or folder:<path>)");
			return false;
		}
	}
}
