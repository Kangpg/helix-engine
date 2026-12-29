#pragma once
#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <variant>
#include <vector>

namespace helix::tasks
{
	// 작업이 사용하는 자원을 구분한다.
	struct Resource
	{
		std::uint64_t kind;
		std::uint64_t id;
		std::uint64_t scope = 0;
		auto operator<=>(const Resource&) const = default;
	};

	// 호출한 스레드에서 바로 실행한다.
	struct Inline {};
	// 워커 풀에서 실행한다.
	struct Parallel {};
	// 룸 번호로 정해진 스레드에서 순서대로 실행한다.
	struct Room { std::uint64_t id; };
	// 같은 자원을 쓰는 작업을 순서대로 실행한다.
	struct Serial { Resource key; };
	// 자원이 겹치는 앞선 작업이 끝나면 실행한다.
	struct Exclusive { std::vector<Resource> keys; };
	using Execution = std::variant<Inline, Parallel, Room, Serial, Exclusive>;

	struct SchedulerOptions
	{
		std::size_t workers;
		std::size_t roomThreads;
		std::size_t maxPending;
	};

	class IScheduler
	{
	public:
		// 제출을 마친 뒤 소유 스레드에서 남은 작업을 정리한다.
		virtual ~IScheduler() = default;
		// 새 작업의 접수를 중단한다.
		virtual void Close() = 0;
		// 선택한 실행 방식으로 작업을 접수한다.
		[[nodiscard]] virtual std::future<void> TrySubmit(Execution execution, std::function<void()> work) = 0;
	};

	[[nodiscard]] std::unique_ptr<IScheduler> CreateScheduler(SchedulerOptions options);
}
