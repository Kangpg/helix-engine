#include <helix/engine_config.h>
#include <helix/tasks/scheduler.h>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

using namespace helix::tasks;

// One scheduler per application. Handlers choose their own execution policy.
// In network callbacks copy IDs and payloads, and return busy on invalid future.
int main(int argc, char** argv)
{
	helix::config::ConfigLoader loader;
	const auto config = loader.Load(argc > 1 ? argv[1] : "config/helix.toml");
	if (!config) { std::cerr << loader.GetError() << '\n'; return 1; }

	struct Player { int guildId = 0; std::string name; };
	struct Guild { int members = 0; };
	auto member = std::make_shared<Player>();
	auto guild = std::make_shared<Guild>();
	const Resource playerKey{ 1, 42 }, guildKey{ 2, 42 };
	int roomTicks = 0, score = 0;
	bool validated = false;
	auto scheduler = CreateScheduler({ config->taskWorkers, config->taskRoomThreads, config->taskMaxPending });
	std::vector<std::future<void>> results;
	auto dispatch = [&](Execution mode, std::function<void()> work)
	{
		auto result = scheduler->TrySubmit(std::move(mode), std::move(work));
		if (!result.valid()) { throw std::runtime_error("scheduler busy or closed"); }
		results.push_back(std::move(result));
	};

	try
	{
		dispatch(Inline{}, [&] { validated = true; });
		if (config->taskRoomThreads) { dispatch(Room{ 7 }, [&] { ++roomTicks; }); }
		dispatch(Parallel{}, [&] { score = 6 * 7; });
		dispatch(Exclusive{{ playerKey, guildKey }}, [member, guild]
		{
			if (member->guildId != 0) { throw std::logic_error("already joined"); }
			member->guildId = 42;
			++guild->members;
		});
		dispatch(Serial{ playerKey }, [member]
		{
			if (member->guildId == 42) { member->name = "Knight"; }
		});
		dispatch(Exclusive{{ guildKey, playerKey }}, [member, guild]
		{
			if (member->guildId != 42) { throw std::logic_error("not a member"); }
			member->guildId = 0;
			--guild->members;
		});
		scheduler->Close();
		// Only the owner waits here. Never block a worker or the network callback.
		for (auto& result : results) { result.get(); }
	}
	catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }

	std::cout << "workers=" << config->taskWorkers << " room_threads=" << config->taskRoomThreads
		<< " capacity=" << config->taskMaxPending << " room_ticks=" << roomTicks << " name=" << member->name << '\n';
	return validated && roomTicks == (config->taskRoomThreads ? 1 : 0) && score == 42 &&
		member->name == "Knight" && member->guildId == 0 && guild->members == 0 ? 0 : 1;
}
