#include "helix/tasks/scheduler.h"
#include "RoomThread.h"
#include <taskflow/taskflow.hpp>
#include <algorithm>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>

namespace helix::tasks
{
	namespace
	{
		struct Job
		{
			std::vector<Resource> keys;
			std::function<void()> work;
			std::promise<void> completion;
		};

		struct Tail
		{
			Job* owner = nullptr; // identity only, owned by the Taskflow callback
			tf::AsyncTask handle;
		};

		class Scheduler final : public IScheduler
		{
		public:
			explicit Scheduler(SchedulerOptions options) : _limit(options.maxPending), _pool(options.workers), _rooms(options.roomThreads) {}
			~Scheduler() override
			{
				Close();
				_rooms.clear(); // jthread stop + join drains each FIFO
				_pool.wait_for_all();
			}

			void Close() override
			{
				std::lock_guard lock(_mutex);
				_closed = true;
			}

			std::future<void> TrySubmit(Execution execution, std::function<void()> work) override
			{
				if (!work) { throw std::invalid_argument("Empty task"); }
				auto job = std::make_shared<Job>();
				job->work = std::move(work);
				if (auto* serial = std::get_if<Serial>(&execution)) { job->keys.push_back(serial->key); }
				if (auto* exclusive = std::get_if<Exclusive>(&execution))
				{
					job->keys = std::move(exclusive->keys);
					if (job->keys.empty()) { throw std::invalid_argument("Exclusive requires resources"); }
					std::sort(job->keys.begin(), job->keys.end());
					job->keys.erase(std::unique(job->keys.begin(), job->keys.end()), job->keys.end());
				}

				auto result = job->completion.get_future();
				std::unique_lock lock(_mutex);
				if (_closed || _pending == _limit) { return {}; }
				if (auto* room = std::get_if<Room>(&execution))
				{
					if (_rooms.empty()) { throw std::invalid_argument("Room threads disabled"); }
					_rooms[room->id % _rooms.size()].Push([this, job] { Run(*job); });
				}
				else if (std::holds_alternative<Parallel>(execution))
				{
					_pool.silent_async([this, job] { Run(*job); });
				}
				else if (!job->keys.empty()) { Schedule(job); }
				else
				{
					++_pending;
					lock.unlock();
					Run(*job);
					return result;
				}
				++_pending;
				return result;
			}

		private:
			// Discover predecessors and publish all new tails under one lock.
			// Every edge goes from an earlier submission to a later one.
			void Schedule(const std::shared_ptr<Job>& job)
			{
				std::set<Job*> seen;
				std::vector<tf::AsyncTask> previous;
				for (auto key : job->keys)
				{
					auto& tail = _tails[key];
					if (tail.owner && seen.insert(tail.owner).second) { previous.push_back(tail.handle); }
				}
				auto handle = _pool.silent_dependent_async([this, job] { Run(*job); }, previous.begin(), previous.end());
				for (auto key : job->keys) { _tails.at(key) = { job.get(), handle }; }
			}

			void Run(Job& job)
			{
				std::exception_ptr failure;
				try { job.work(); }
				catch (...) { failure = std::current_exception(); }
				job.work = {}; // release user captures outside the scheduler lock
				{
					std::lock_guard lock(_mutex);
					for (auto key : job.keys)
					{
						auto it = _tails.find(key);
						if (it->second.owner == &job) { _tails.erase(it); }
					}
					--_pending;
				}
				if (failure) { job.completion.set_exception(failure); }
				else { job.completion.set_value(); }
			}

			std::mutex _mutex;
			std::map<Resource, Tail> _tails;
			bool _closed = false;
			std::size_t _pending = 0;
			const std::size_t _limit;
			tf::Executor _pool;
			std::vector<detail::RoomThread> _rooms;
		};
	}

	std::unique_ptr<IScheduler> CreateScheduler(SchedulerOptions options)
	{
		if (!options.workers || !options.maxPending) { throw std::invalid_argument("Workers and maxPending must be positive"); }
		return std::make_unique<Scheduler>(options);
	}
}
