#include "TestConfig.h"
#include <helix/worker_queue.h>
#include <helix/tasks/scheduler.h>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

using namespace helix::tasks;

struct Player
{
	int guildId = 0;
	std::string name;
	int gold = 0;
};

int MockLoadGold(std::uint64_t playerId)
{
	return playerId == 42 ? 100 : 0;
}

std::future<void> LoadGold(helix::IWorkerQueue& db, IScheduler& game, Resource key,
                           std::weak_ptr<Player> player, std::future<void>& applied)
{
	return db.TrySubmit(key.id, [&game, key, player, &applied]
	{
		const int gold = MockLoadGold(key.id);
		applied = game.TrySubmit(Serial{ key }, [player, gold]
		{
			if (auto current = player.lock()) { current->gold = gold; }
		});
		if (!applied.valid()) { throw std::runtime_error("game queue full or closed"); }
	});
}

int main(int argc, char** argv)
{
	helix::testing::TestConfigLoader loader;
	const auto config = loader.Load(argc > 1 ? argv[1] : "config/helix.toml");
	if (!config) { std::cerr << loader.GetError() << '\n'; return 1; }

	struct Guild { int members = 0; };
	auto member = std::make_shared<Player>();
	auto guild = std::make_shared<Guild>();
	const Resource playerKey{ 1, 42 }, guildKey{ 2, 42 };
	int roomTicks = 0, score = 0;
	bool validated = false;
	auto scheduler = CreateScheduler({ config->taskWorkers, config->taskRoomThreads, config->taskMaxPending });
	std::future<void> applied;
	auto db = helix::CreateWorkerQueue({ config->dbWorkers, config->dbMaxPending });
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
		auto query = LoadGold(*db, *scheduler, playerKey, member, applied);
		if (!query.valid()) { throw std::runtime_error("DB queue full or closed"); }
		db->Close();
		query.get();
		scheduler->Close();
		applied.get();
		// 작업을 제출한 스레드에서 완료를 기다린다.
		for (auto& result : results) { result.get(); }
	}
	catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }

	std::cout << "workers=" << config->taskWorkers << " room_threads=" << config->taskRoomThreads
		<< " capacity=" << config->taskMaxPending << " room_ticks=" << roomTicks << " name=" << member->name << " gold=" << member->gold << '\n';
	return validated && roomTicks == (config->taskRoomThreads ? 1 : 0) && score == 42 &&
		member->gold == 100 && member->name == "Knight" && member->guildId == 0 && guild->members == 0 ? 0 : 1;
}
