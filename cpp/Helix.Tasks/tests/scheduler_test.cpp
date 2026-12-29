#include <helix/tasks/scheduler.h>
#include <atomic>
#include <string>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace helix::tasks;
using namespace std::chrono_literals;
namespace
{
	void Check(bool ok, const char* text)
	{
		if (!ok) { throw std::runtime_error(text); }
	}

	void Guild()
	{
		const Resource master{ 1, 1 }, member{ 1, 2 }, guild{ 2, 1 };
		std::promise<void> release;
		auto gate = release.get_future().share();
		std::atomic<unsigned> completed = 0;
		auto action = [&](unsigned need, unsigned bit)
		{
			return [&, need, bit]
			{
				Check((completed.load() & need) == need, "missing predecessor");
				if (bit == 4) { Check(gate.wait_for(5s) == std::future_status::ready, "guild gate"); }
				Check((completed.fetch_or(bit) & bit) == 0, "duplicate");
			};
		};
		auto scheduler = CreateScheduler({ 2, 0, 16 });
		auto create = scheduler->TrySubmit(Serial(master), action(0, 1));
		auto invite = scheduler->TrySubmit(Exclusive({ master, guild, member }), action(1, 2));
		auto rename = scheduler->TrySubmit(Serial(member), action(2, 4));
		auto notice = scheduler->TrySubmit(Exclusive({ guild, master, guild }), action(2, 8));
		auto chief = scheduler->TrySubmit(Serial(master), action(8, 16));
		auto leave = scheduler->TrySubmit(Exclusive({ member, guild }), action(4 | 8, 32));
		const auto progress = chief.wait_for(2s);
		const auto before = completed.load();
		release.set_value();
		for (auto* f : { &create, &invite, &rename, &notice, &chief, &leave }) { f->get(); }
		Check(progress == std::future_status::ready && before == 27 && completed == 63, "guild ordering");
	}

	void Modes()
	{
		const auto caller = std::this_thread::get_id();
		std::promise<void> release, entered;
		auto gate = release.get_future().share();
		auto started = entered.get_future();
		std::thread::id owner;
		auto scheduler = CreateScheduler({ 2, 2, 16 });
		auto sync = scheduler->TrySubmit(Inline{}, [&] { Check(std::this_thread::get_id() == caller, "inline"); });
		Check(sync.wait_for(0s) == std::future_status::ready, "inline return");
		sync.get();

		auto first = scheduler->TrySubmit(Room{ 3 }, [&]
		{
			owner = std::this_thread::get_id();
			entered.set_value();
			Check(gate.wait_for(5s) == std::future_status::ready, "room gate");
		});
		started.wait();
		auto next = scheduler->TrySubmit(Room{ 3 }, [&] { Check(owner == std::this_thread::get_id(), "room affinity"); });
		auto other = scheduler->TrySubmit(Room{ 4 }, [&] { Check(owner != std::this_thread::get_id(), "room shards"); });
		std::promise<void> busyStarted;
		auto busy = scheduler->TrySubmit(Parallel{}, [gate, &busyStarted] { busyStarted.set_value(); gate.wait_for(5s); });
		busyStarted.get_future().wait();
		auto free = scheduler->TrySubmit(Parallel{}, [&] { Check(caller != std::this_thread::get_id(), "pool"); });
		bool ok = other.wait_for(2s) == std::future_status::ready && free.wait_for(2s) == std::future_status::ready &&
			next.wait_for(0s) == std::future_status::timeout;
		release.set_value();
		for (auto* f : { &first, &next, &other, &busy, &free }) { f->get(); }
		Check(ok, "room FIFO and pool progress");
	}

	void Shutdown()
	{
		std::future<void> afterFailure, failed;
		std::atomic<int> count = 0;
		const Resource key{ 1, 7 };
		{
			std::promise<void> release;
			auto gate = release.get_future().share();
			auto scheduler = CreateScheduler({ 1, 1, 2 });
			failed = scheduler->TrySubmit(Serial{ key }, [gate]
			{
				gate.wait_for(3s);
				throw std::runtime_error("test error");
			});
			afterFailure = scheduler->TrySubmit(Exclusive{{ key, key }}, [&] { ++count; });
			bool rejected = !scheduler->TrySubmit(Parallel{}, [&] { ++count; }).valid();
			scheduler->Close();
			release.set_value();
			Check(rejected, "saturated");
			Check(!scheduler->TrySubmit(Inline{}, [] {}).valid(), "closed");
		}
		Check(afterFailure.wait_for(0s) == std::future_status::ready && count == 1, "drain");
		afterFailure.get();
		bool caught = false;
		try { failed.get(); }
		catch (const std::runtime_error& e) { caught = std::string(e.what()) == "test error"; }
		Check(caught, "future error");
		auto scheduler = CreateScheduler({ 1, 1, 1 });
		auto room = scheduler->TrySubmit(Room{ 2 }, [&] { ++count; });
		scheduler.reset();
		room.get();
		Check(count == 2, "room drain");
	}

	void ConcurrentProducers()
	{
		const Resource x{ 1, 9, 1 }, y{ 1, 9, 2 }, guild{ 2, 9 };
		auto scheduler = CreateScheduler({ 4, 0, 2048 });
		std::atomic<int> active = 0, finished = 0;
		std::atomic<bool> overlap = false;
		{
			std::vector<std::jthread> producers;
			for (int p = 0; p < 4; ++p)
			{
				producers.emplace_back([&, p]
				{
					for (int i = 0; i < 250; ++i)
					{
						auto task = scheduler->TrySubmit(p % 2 ? Exclusive{{ x, y, guild }} : Exclusive{{ guild, y, x }}, [&]
						{
							if (++active != 1) { overlap = true; }
							std::this_thread::yield();
							--active;
							++finished;
						});
						if (!task.valid()) { overlap = true; }
					}
				});
			}
		}
		scheduler.reset();
		Check(!overlap && finished == 1000, "concurrent resource registration");
	}

	void ScopeAndValidation()
	{
		auto scheduler = CreateScheduler({ 2, 0, 8 });
		for (Execution bad : std::vector<Execution>{ Room{ 1 }, Exclusive{} })
		{
			bool rejected = false;
			try { (void)scheduler->TrySubmit(bad, [] {}); }
			catch (const std::invalid_argument&) { rejected = true; }
			Check(rejected, "invalid route");
		}
		std::promise<void> release, started;
		auto gate = release.get_future().share();
		auto held = scheduler->TrySubmit(Serial{{ 1, 9, 1 }}, [&]
		{
			started.set_value();
			gate.wait_for(5s);
		});
		started.get_future().wait();
		auto secondMap = scheduler->TrySubmit(Serial{{ 1, 9, 2 }}, [] {});
		auto secondKind = scheduler->TrySubmit(Serial{{ 2, 9, 1 }}, [] {});
		bool ok = secondMap.wait_for(1s) == std::future_status::ready &&
			secondKind.wait_for(1s) == std::future_status::ready;
		release.set_value();
		held.get(); secondMap.get(); secondKind.get();
		Check(ok, "kind and instance scope");
	}
}

int main()
{
	try
	{
		Guild();
		Modes();
		Shutdown();
		ConcurrentProducers();
		ScopeAndValidation();
		std::cout << "PASS task scheduler\n";
	}
	catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
