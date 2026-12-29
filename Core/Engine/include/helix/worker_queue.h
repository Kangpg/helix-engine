#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>

namespace helix
{
	struct WorkerQueueOptions
	{
		std::size_t workers;
		std::size_t maxPending;
	};

	// 별도 워커에서 작업을 실행한다.
	class IWorkerQueue
	{
	public:
		virtual ~IWorkerQueue() = default;

		// 빈 워커에 작업을 맡긴다.
		[[nodiscard]] virtual std::future<void> TrySubmit(std::function<void()> job) = 0;

		// 같은 키의 작업을 접수 순서대로 실행한다.
		[[nodiscard]] virtual std::future<void> TrySubmit(std::uint64_t key, std::function<void()> job) = 0;

		// 새 작업 접수를 중단한다.
		virtual void Close() = 0;
	};

	[[nodiscard]] std::unique_ptr<IWorkerQueue> CreateWorkerQueue(WorkerQueueOptions options);
}
