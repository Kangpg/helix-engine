#include <helix/helix.h>
#include <atomic>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace std::chrono_literals;

namespace
{
	void Check(bool ok, const char* message)
	{
		if (!ok) { throw std::runtime_error(message); }
	}

	void CheckDispatch()
	{
		std::promise<void> started, release;
		auto gate = release.get_future();
		std::atomic<bool> firstDone = false;
		auto db = helix::CreateWorkerQueue({ 2, 3 });
		auto first = db->TrySubmit(42, [&]
		{
			started.set_value();
			Check(gate.wait_for(5s) == std::future_status::ready, "release timeout");
			firstDone = true;
		});
		started.get_future().get();
		auto second = db->TrySubmit(42, [&] { Check(firstDone, "key order"); });
		Check(!db->TrySubmit({}).valid(), "empty job");
		auto other = db->TrySubmit(44, [] {});
		Check(other.wait_for(2s) == std::future_status::ready, "unrelated key blocked");
		Check(second.wait_for(0s) == std::future_status::timeout, "same key overlapped");
		release.set_value();
		db->Close();
		Check(!db->TrySubmit([] {}).valid(), "submitted after close");
		db.reset();
		first.get();
		second.get();
		other.get();
	}

	void CheckLimitAndFailure()
	{
		std::promise<void> release;
		auto gate = release.get_future();
		auto db = helix::CreateWorkerQueue({ 1, 2 });
		auto failed = db->TrySubmit(0, [&]
		{
			gate.wait_for(3s);
			throw std::logic_error("query");
		});
		auto next = db->TrySubmit(0, [] {});
		Check(!db->TrySubmit([] {}).valid(), "capacity");
		release.set_value();
		db.reset();
		bool caught = false;
		try { failed.get(); }
		catch (const std::logic_error&) { caught = true; }
		Check(caught, "missing exception");
		next.get();
	}

	void CheckReuse()
	{
		auto db = helix::CreateWorkerQueue({ 2, 1 });
		for (int i = 0; i < 1000; ++i) { db->TrySubmit(1, [] {}).get(); }
	}

	void CheckDrain()
	{
		std::atomic<int> completed = 0;
		auto db = helix::CreateWorkerQueue({ 4, 4000 });
		std::vector<std::jthread> producers;
		for (int i = 0; i < 4; ++i)
		{
			producers.emplace_back([&]
			{
				for (int j = 0; j < 1000; ++j)
				{
					auto work = [&] { ++completed; };
					auto result = j % 2 ? db->TrySubmit(j % 7, work) : db->TrySubmit(work);
					if (!result.valid()) { return; }
				}
			});
		}
		producers.clear();
		db.reset();
		Check(completed == 4000, "shutdown lost jobs");
	}
}

int main()
{
	try
	{
		CheckDispatch();
		CheckLimitAndFailure();
		CheckReuse();
		CheckDrain();
	}
	catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
