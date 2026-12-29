#include "../samples/MeadowMock.h"
#include <algorithm>
#include <iostream>
#include <future>
#include <initializer_list>
#include <span>
#include <stdexcept>

namespace
{
	using namespace helix::meadow::mock;

	void Check(bool ok, const char* why)
	{
		if (!ok)
		{
			throw std::runtime_error(why);
		}
	}

	std::vector<int> RunTick(World& world, std::span<const Command> input)
	{
		const auto actions = world.Prepare(input);
		std::vector<int> result;
		for (Id i = 0; i < actions.size(); ++i)
		{
			result.push_back(world.Execute(i));
		}
		return result;
	}

	std::vector<int> RunTick(World& world, std::initializer_list<Command> commands)
	{
		return RunTick(world, std::span<const Command>(commands.begin(), commands.size()));
	}

	void CheckInventoryAndMovement()
	{
		using enum Kind;
		World world({Scene::Hunting, 8, 71, 4});
		Check(RunTick(world, {{Move, 0, 0, 1, 0}, {Move, 0, 0, 0, -1}}) == std::vector<int>{0, 1},
		      "occupied origin");
		Check(RunTick(world, {{Move, 0, 0, 1, 0}, {Move, 1, 0, 0, -1}}) == std::vector<int>{1, 0},
		      "destination contention");
		Check(RunTick(world, {{Loot, 0, 0}, {Loot, 1, 0}}) == std::vector<int>{1, 0}, "double loot");
		Check(world.Inspect().bags[0].items == 4 && world.Inspect().bags[1].items == 3, "loot ownership");
		Check(RunTick(world, {{Trade, 1, 2}, {Trade, 1, 2}, {Trade, 1, 2}}) == std::vector<int>{1, 1, 1},
		      "trade");
		const auto bagsBeforeTrade = world.Inspect().bags;
		Check(!RunTick(world, {{Trade, 1, 2}})[0] && world.Inspect().bags == bagsBeforeTrade,
		      "partial trade");
		Check(RunTick(world, {{Guild, 2}, {Party, 3}}) == std::vector<int>{1, 1}, "contributions");
		Check(world.Inspect().guilds[0] == 3 && world.Inspect().parties[0] == 1, "pool ownership");
		Check(RunTick(world, {{Loot, 1, 0}})[0], "drop cooldown");
		const auto tick = world.Inspect().tick;
		bool rejected = false;
		try
		{
			RunTick(world, {{Attack, 0, 999}});
		}
		catch (const std::invalid_argument&)
		{
			rejected = true;
		}
		Check(rejected && world.Inspect().tick == tick, "invalid input changed tick");
	}

	void CheckCombatAndEffects()
	{
		using enum Kind;
		World battle({Scene::War, 32, 72, 8});
		Check(RunTick(battle, {{Effect, 4, 4}, {Effect, 4, 0}, {Attack, 0, 4}}) == std::vector<int>{1, 1, 1},
		      "effects");
		Check(battle.Inspect().actors[4].hp == 98, "damage under effects");
		for (int tick = 0; tick < 2; ++tick)
		{
			RunTick(battle, {});
		}
		Check(RunTick(battle, {{Attack, 0, 4}})[0] && battle.Inspect().actors[4].hp == 88, "expiration");
		Command area[] = {{Area, 4}};
		auto action = battle.Prepare(area).front();
		Check(action.targets.size() == 6 && action.keys.size() == 7, "area keys");
		Check(battle.Execute(0), "area damage");
		for (auto i : action.targets)
		{
			Check(battle.Inspect().actors[i].hp == 93, "area target");
		}
		auto bot = battle.Inspect().actors[32];
		Check(RunTick(battle, {{Think, 32}})[0] && battle.Inspect().actors[32] != bot, "AI pursuit");
		std::vector<Command> hits(11, Command{Attack, 0, 4});
		battle.Prepare(hits);
		for (Id i = 0; i < 9; ++i)
		{
			Check(battle.Execute(i), "live target");
		}
		Check(!battle.Execute(9) && !battle.Execute(10) && !battle.Inspect().actors[4].hp,
		      "dead target recheck");
	}

	void CheckInputMix(std::span<const Command> input)
	{
		Mix counts{};
		for (const auto& command : input)
		{
			++counts[Id(command.kind)];
		}
		for (Id kind = 0; kind < counts.size(); ++kind)
		{
			Check(counts[kind] == 4 * DefaultMix[kind], "wrong mix");
		}
	}

	void CheckResourceKeys(std::span<const Action> actions, std::uint64_t scope)
	{
		for (const auto& action : actions)
		{
			const auto& keys = action.keys;
			Check(!keys.empty(), "action has no resource");
			Check(std::is_sorted(keys.begin(), keys.end()), "resource order");
			Check(std::adjacent_find(keys.begin(), keys.end()) == keys.end(), "duplicate resource");
			for (const auto& key : keys)
			{
				Check(key.scope == scope, "resource scope");
			}
		}
	}

	void CheckTotalGold(const State& state, Id players)
	{
		std::uint64_t total = 0;
		for (const auto& bag : state.bags)
		{
			total += bag.gold;
		}
		for (auto gold : state.parties)
		{
			total += gold;
		}
		for (auto gold : state.guilds)
		{
			total += gold;
		}
		Check(total == players * 100, "gold conservation");
	}

	std::vector<int> ExecuteGraph(World& world, std::span<const Action> actions,
	                              helix::tasks::IScheduler& scheduler)
	{
		std::vector<int> results(actions.size());
		std::vector<std::future<void>> pending;
		pending.reserve(actions.size());
		try
		{
			for (Id i = 0; i < actions.size(); ++i)
			{
				auto job = scheduler.TrySubmit(helix::tasks::Exclusive{actions[i].keys},
				                               [&world, &results, i] { results[i] = world.Execute(i); });
				Check(job.valid(), "submit");
				pending.push_back(std::move(job));
			}
		}
		catch (...)
		{
			for (auto& job : pending)
			{
				job.wait();
			}
			throw;
		}
		for (auto& job : pending)
		{
			job.wait();
		}
		for (auto& job : pending)
		{
			job.get();
		}
		return results;
	}

	void CheckReplay(Scene scene)
	{
		const Settings settings{scene, 128, 123, 42};
		World serial(settings);
		World graph(settings);
		auto scheduler = helix::tasks::CreateScheduler({4, 0, 1024});

		for (int tick = 0; tick < 12; ++tick)
		{
			const auto input = serial.Generate(400);
			Check(input == graph.Generate(400), "input repeatability");
			CheckInputMix(input);

			const auto expected = RunTick(serial, input);
			const auto actions = graph.Prepare(input);
			CheckResourceKeys(actions, settings.scope);
			const auto actual = ExecuteGraph(graph, actions, *scheduler);

			Check(actual == expected, "command results differ");
			Check(serial.Inspect() == graph.Inspect(), "world state differs");
			CheckTotalGold(serial.Inspect(), settings.players);
		}
	}
}

int main()
{
	try
	{
		CheckInventoryAndMovement();
		CheckCombatAndEffects();
		for (auto scene : {Scene::Hunting, Scene::Town, Scene::Raid, Scene::War})
		{
			CheckReplay(scene);
		}
		std::cout << "PASS Meadow mock rules, resource order and serial replay\n";
		return 0;
	}
	catch (const std::exception& e)
	{
		std::cerr << e.what() << '\n';
		return 1;
	}
}
