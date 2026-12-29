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
	// Application-defined identity. Use scope for instance-local IDs.
	struct Resource
	{
		std::uint64_t kind;
		std::uint64_t id;
		std::uint64_t scope = 0;
		auto operator<=>(const Resource&) const = default;
	};

	// Inline runs on the caller. Parallel uses the pool without ordering.
	// Room routes id % roomThreads to a fixed FIFO, independent of Resource keys.
	struct Inline {};
	struct Parallel {};
	struct Room { std::uint64_t id; };
	struct Serial { Resource key; };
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
		// Destroy on the owner thread after all submitters stop. Destruction drains
		// accepted work. Callbacks must not wait on this scheduler or destroy it.
		virtual ~IScheduler() = default;
		// Reject further submissions without waiting for work already accepted.
		virtual void Close() = 0;
		// Equal keys share submission order across Serial and Exclusive in this
		// scheduler. Completion includes failure; a successor must recheck state.
		// Invalid future = full or closed. get() propagates the handler exception.
		[[nodiscard]] virtual std::future<void> TrySubmit(Execution execution, std::function<void()> work) = 0;
	};

	[[nodiscard]] std::unique_ptr<IScheduler> CreateScheduler(SchedulerOptions options);
}
