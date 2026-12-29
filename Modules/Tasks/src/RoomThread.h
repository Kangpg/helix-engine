#pragma once
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace helix::tasks::detail
{
	// 담당하는 룸의 작업을 접수 순서대로 실행한다.
	class RoomThread final
	{
	public:
		RoomThread() : _thread([this](std::stop_token stop)
		{
			for (;;)
			{
				std::function<void()> job;
				{
					std::unique_lock lock(_mutex);
					_ready.wait(lock, stop, [this] { return !_queue.empty(); });
					if (_queue.empty()) { return; }
					job = std::move(_queue.front());
					_queue.pop_front();
				}
				job();
			}
		}) {}

		void Push(std::function<void()> job)
		{
			{
				std::lock_guard lock(_mutex);
				_queue.push_back(std::move(job));
			}
			_ready.notify_one();
		}

	private:
		std::mutex _mutex;
		std::condition_variable_any _ready;
		std::deque<std::function<void()>> _queue;
		std::jthread _thread;
	};
}
