#include "helix/worker_queue.h"

#include <condition_variable>
#include <exception>
#include <list>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace helix
{
	namespace
	{
		struct Job
		{
			std::optional<std::uint64_t> key;
			std::function<void()> run;
			std::promise<void> done;
		};

		class WorkerQueue final : public IWorkerQueue
		{
		public:
			explicit WorkerQueue(WorkerQueueOptions options) : _limit(options.maxPending)
			{
				_workers.reserve(options.workers);
				for (std::size_t i = 0; i < options.workers; ++i)
				{
					_workers.emplace_back([this](std::stop_token stop) { WorkerLoop(stop); });
				}
			}

			~WorkerQueue() override
			{
				Close();
				for (auto& worker : _workers) { worker.join(); }
			}

			std::future<void> TrySubmit(std::function<void()> job) override
			{
				return Enqueue(std::nullopt, std::move(job));
			}

			std::future<void> TrySubmit(std::uint64_t key, std::function<void()> job) override
			{
				return Enqueue(key, std::move(job));
			}

			void Close() override
			{
				{
					std::lock_guard lock(_mutex);
					_closed = true;
				}
				_ready.notify_all();
			}

		private:
			std::future<void> Enqueue(std::optional<std::uint64_t> key, std::function<void()> job)
			{
				if (!job) { return {}; }
				std::list<Job> incoming;
				auto& item = incoming.emplace_back(key, std::move(job), std::promise<void>{});
				auto result = item.done.get_future();
				{
					std::lock_guard lock(_mutex);
					if (_closed || _pending >= _limit) { return {}; }
					if (key)
					{
						auto [entry, first] = _waiting.try_emplace(*key);
						if (!first)
						{
							entry->second.splice(entry->second.end(), incoming);
							++_pending;
							return result;
						}
					}
					_runnable.splice(_runnable.end(), incoming);
					++_pending;
				}
				_ready.notify_one();
				return result;
			}

			void WorkerLoop(std::stop_token stop)
			{
				for (;;)
				{
					std::list<Job> current;
					{
						std::unique_lock lock(_mutex);
						_ready.wait(lock, stop, [this] { return _closed || !_runnable.empty(); });
						if (_runnable.empty()) { return; }
						current.splice(current.end(), _runnable, _runnable.begin());
					}
					auto& job = current.front();
					std::exception_ptr error;
					try { job.run(); }
					catch (...) { error = std::current_exception(); }
					Finish(job, error);
				}
			}

			// 같은 키로 기다리는 다음 작업을 실행 큐에 넣는다.
			void Finish(Job& job, std::exception_ptr error)
			{
				{
					std::lock_guard lock(_mutex);
					--_pending;
					if (error) { job.done.set_exception(error); }
					else { job.done.set_value(); }
					if (!job.key) { return; }
					auto entry = _waiting.find(*job.key);
					auto& queue = entry->second;
					if (queue.empty())
					{
						_waiting.erase(entry);
						return;
					}
					_runnable.splice(_runnable.end(), queue, queue.begin());
				}
				_ready.notify_one();
			}

			const std::size_t _limit;
			std::mutex _mutex;
			std::condition_variable_any _ready;
			bool _closed = false;
			std::size_t _pending = 0;
			std::list<Job> _runnable;
			std::unordered_map<std::uint64_t, std::list<Job>> _waiting;
			std::vector<std::jthread> _workers;
		};
	}

	std::unique_ptr<IWorkerQueue> CreateWorkerQueue(WorkerQueueOptions options)
	{
		if (!options.workers || !options.maxPending) { throw std::invalid_argument("Expected positive workers and maxPending"); }
		return std::make_unique<WorkerQueue>(options);
	}
}
