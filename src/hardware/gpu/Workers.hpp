#pragma once

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

// The GPU's shader cores: host threads that share a job's items (run: items 0 .. count - 1, each
// once, by whichever thread is free; the caller works too). Started on the first job.
namespace dragon
{
	namespace hw
	{
		namespace gpu
		{
			class tWorkers
			{
				public:
					using Job = std::function<void(std::uint32_t item, std::uint32_t worker)>;

					~tWorkers(void) { stop(); }
					// threads: 0 as many as the host has cores (at most 16), 1 none (the caller alone).
					void setThreads(std::uint32_t threads)
					{
						stop();
						m_wanted = threads;
					}
					// The workers a job may have (the caller included): workers' numbers are 0 .. count() - 1.
					std::uint32_t count(void)
					{
						if (m_wanted == 0)
							return std::clamp<std::uint32_t>(std::thread::hardware_concurrency(), 1, 16);
						return std::min<std::uint32_t>(m_wanted, 64);
					}
					void run(std::uint32_t items, const Job& job)
					{
						const std::uint32_t workers = count();
						if (workers <= 1 || items <= 1)
						{
							for (std::uint32_t i = 0; i < items; i++)
								job(i, 0);
							return;
						}
						start(workers - 1);
						{
							std::lock_guard<std::mutex> lock(m_lock);
							m_job = &job;
							m_items = items;
							m_next.store(0);
							m_busy = static_cast<std::uint32_t>(m_threads.size());
							m_generation++;
						}
						m_wake.notify_all();
						work(0);
						std::unique_lock<std::mutex> lock(m_lock);
						m_done.wait(lock, [this] { return m_busy == 0; });
						m_job = nullptr;
					}
					void stop(void)
					{
						{
							std::lock_guard<std::mutex> lock(m_lock);
							m_quit = true;
						}
						m_wake.notify_all();
						for (auto& t : m_threads)
							t.join();
						m_threads.clear();
						m_quit = false;
					}

				private:
					void start(std::uint32_t threads)
					{
						if (m_threads.size() == threads)
							return;
						stop();
						for (std::uint32_t i = 0; i < threads; i++)
							m_threads.emplace_back([this, i] { thread_main(i + 1); });
					}
					void work(std::uint32_t worker)
					{
						for (;;)
						{
							const std::uint32_t item = m_next.fetch_add(1);
							if (item >= m_items)
								return;
							(*m_job)(item, worker);
						}
					}
					void thread_main(std::uint32_t worker)
					{
						std::uint64_t seen = 0;
						for (;;)
						{
							{
								std::unique_lock<std::mutex> lock(m_lock);
								m_wake.wait(lock, [&] { return m_quit || m_generation != seen; });
								if (m_quit)
									return;
								seen = m_generation;
							}
							work(worker);
							{
								std::lock_guard<std::mutex> lock(m_lock);
								if (--m_busy == 0)
									m_done.notify_all();
							}
						}
					}

					std::uint32_t m_wanted { 0 };
					std::vector<std::thread> m_threads;
					std::mutex m_lock;
					std::condition_variable m_wake, m_done;
					const Job* m_job { nullptr };
					std::uint32_t m_items { 0 };
					std::atomic<std::uint32_t> m_next { 0 };
					std::uint32_t m_busy { 0 };
					std::uint64_t m_generation { 0 };
					bool m_quit { false };
			};
		}
	}
}
