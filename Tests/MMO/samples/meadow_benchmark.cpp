#include "Meadow.h"
#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>

using namespace helix::meadow;
using Config = helix::testing::TestConfig;

namespace
{
	struct Scenario
	{
		const char* label;
		std::size_t rooms, players, batch;
		bool boss = false;
		std::uint32_t bots = 0;
	};

	constexpr std::array benchmarkModels{"meadow_room", "meadow_parallel", "meadow_graph"};

	void Require(bool ok, const char* what)
	{
		if (!ok)
		{
			throw std::runtime_error(what);
		}
	}

	Position GridPosition(std::size_t i, std::size_t tick, bool boss)
	{
		const auto spacing = boss ? .125 : 3.;
		return {double(i % 64) * spacing + double(tick % 160) * .25 - 24., double((i + tick) % 8) * .125,
		        double(i / 64) * spacing - double(tick % 240) * .125};
	}

	struct Sample
	{
		double us, dispatch;
		std::size_t jobs, applied, rejected;
		std::uint64_t hash;
		Result stats;

		bool Matches(const Sample& rhs) const
		{
			return applied == rhs.applied && rejected == rhs.rejected && hash == rhs.hash;
		}
	};

	Position PlayerPosition(const Scenario& scenario, std::size_t player, std::size_t tick)
	{
		if (!scenario.bots)
		{
			return GridPosition(player, tick, scenario.boss);
		}
		const auto side = static_cast<std::size_t>(std::ceil(std::sqrt(double(scenario.players))));
		return Position{(double(player % side) - double(side - 1) * .5) * 3. + std::sin(.08 * tick + player),
		                0,
		                (double(player / side) - double(side - 1) * .5) * 3. + std::cos(.08 * tick + player)};
	}

	void QueuePlayerActions(World& world, const Scenario& scenario, std::size_t tick)
	{
		for (std::size_t player = 0; player < scenario.players; ++player)
		{
			Require(world.QueueMove({player + 1, PlayerPosition(scenario, player, tick)}), "move queue full");
			auto target = scenario.boss ? 0 : (player + (player % 4 == 0 ? 64 : 1)) % scenario.players;
			if (target == player)
			{
				target = (player + 1) % scenario.players;
			}
			if (scenario.bots && (tick + player) % 8 == 0)
			{
				Require(world.QueueBurst(player + 1), "burst queue full");
			}
			else if (scenario.bots && (tick + player) % 2 == 1)
			{
				Require(world.QueueRecover(player + 1), "recover queue full");
			}
			else
			{
				Require(world.QueueAttack({player + 1, target + 1}), "attack queue full");
			}
		}
	}

	std::uint64_t StateHash(std::span<World* const> worlds, const Scenario& scenario, std::size_t tick,
	                        const Result& result)
	{
		std::uint64_t digest = 14695981039346656037ull;
		auto mix = [&](std::uint64_t value)
		{
			digest = (digest ^ value) * 1099511628211ull;
		};
		Require(result.thoughts == scenario.rooms * scenario.bots, "missing AI update");
		mix(result.thoughts);
		mix(result.attacks);
		mix(result.bursts);
		mix(result.recovers);
		mix(result.revives);
		mix(result.candidates);
		for (auto* world : worlds)
		{
			if (scenario.bots)
			{
				const auto radar = world->Radar(1 + tick % scenario.players);
				Require(radar.population == scenario.bots && radar.bots.size() <= 16, "radar population");
				for (auto& bot : radar.bots)
				{
					mix(bot.state.id);
					mix(bot.action);
				}
			}
			const auto view = world->Snapshot();
			mix(world->Id());
			mix(view->tick);
			mix(view->entities.size());
			for (const auto& entity : view->entities)
			{
				mix(entity.id);
				mix(entity.health);
				mix(std::bit_cast<std::uint64_t>(entity.position.x));
				mix(std::bit_cast<std::uint64_t>(entity.position.y));
				mix(std::bit_cast<std::uint64_t>(entity.position.z));
			}
			const auto visible = world->VisibleTo(1 + tick % scenario.players);
			mix(visible.size());
			for (auto id : visible)
			{
				mix(id);
			}
		}

		return digest;
	}

	std::vector<Sample> Run(Config config, const Scenario& scenario, const char* model, std::size_t ticks)
	{
		config.worldBatchSize = static_cast<std::uint32_t>(scenario.batch);
		config.worldExecution = model;
		config.meadowBots = scenario.bots;
		Driver driver(config);

		std::vector<std::unique_ptr<World>> storage;
		std::vector<World*> worlds;
		const int initialHealth = scenario.bots ? 100 : 1'000'000'000;
		for (std::size_t room = 1; room <= scenario.rooms; ++room)
		{
			auto& world = *storage.emplace_back(std::make_unique<World>(room, true, config));
			worlds.push_back(&world);
			for (std::size_t player = 0; player < scenario.players; ++player)
			{
				const auto position = PlayerPosition(scenario, player, 0);
				Require(world.QueueAdd({player + 1, position, initialHealth}), "add queue full");
			}
		}

		const auto population = scenario.rooms * scenario.players;
		Require(driver.Tick(worlds).counts.applied == population, "seed incomplete");
		std::vector<Sample> samples;
		samples.reserve(ticks);
		for (std::size_t tick = 1; tick <= ticks; ++tick)
		{
			for (auto* world : worlds)
			{
				QueuePlayerActions(*world, scenario, tick);
			}

			const auto start = Clock::now();
			const auto result = driver.Tick(worlds);
			const auto elapsedUs = std::chrono::duration<double, std::micro>(Clock::now() - start).count();

			Require(result.counts.processed == population * 2, "incomplete frame");
			const auto hash = StateHash(worlds, scenario, tick, result);
			samples.push_back({elapsedUs, result.dispatchUs, result.jobs, result.counts.applied,
			                   result.counts.rejected, hash, result});
		}
		return samples;
	}

	constexpr std::array checkModels{"meadow_room",   "meadow_parallel", "meadow_graph",
	                                 "meadow_locked", "meadow_sector",   "meadow_resource"};

	void CheckMovementAndCombat(const Config& config)
	{
		Driver driver(config);
		World field(1, false, config), arena(2, true, config);
		World* worlds[]{&field, &arena};
		for (auto world : worlds)
		{
			Require(world->QueueAdd({1, {}, 100}) && world->QueueAdd({2, {99, 0, 0}, 100}), "spawn");
			Require(world->QueueMove({2, {1, 0, 0}}) && world->QueueAttack({1, 2}), "queue");
		}
		const auto result = driver.Tick(worlds);
		Require(result.counts.applied == 7 && field.Snapshot()->entities[1].health == 100 &&
		            arena.Snapshot()->entities[1].health == 90 &&
		            arena.VisibleTo(1) == std::vector<EntityId>{2},
		        "attack ordering");
		auto originalSnapshot = arena.Snapshot();
		arena.QueueMove({1, {-88, 0, 0}});
		arena.QueueAttack({1, 2});
		Require(driver.Tick(worlds).counts.rejected == 1 && arena.VisibleTo(2).empty() &&
		            originalSnapshot->entities[0].position.x == 0,
		        "range");
		arena.QueueRemove(2);
		Require(driver.Tick(worlds).counts.applied == 1 && arena.Snapshot()->entities.size() == 1, "remove");
	}

	void CheckRaidContention(const Config& config)
	{
		Driver driver(config, true);
		World arena(2, true, config);
		World* worlds[]{&arena};
		Require(arena.QueueAdd({RaidFirst, {}, RaidHealth}), "raid boss");
		for (EntityId i = 1; i <= 128; ++i)
		{
			Require(arena.QueueAdd({i, {double(i % 20), 0, 0}, 100}) && arena.QueueAttack({i, RaidFirst}),
			        "raid queue");
		}
		const auto result = driver.Tick(worlds);
		Require(arena.Snapshot()->entities.back().health == RaidHealth - 1280, "raid damage mismatch");
		Require(result.targetLocks.attempts == (config.worldExecution == "meadow_locked" ? 128u : 0u) &&
		            result.targetLocks.misses <= result.targetLocks.attempts,
		        "raid lock counters");
	}

	void CheckEntityDependencies()
	{
		Config config;
		config.worldExecution = "meadow_resource";
		config.taskWorkers = 4;
		config.worldBatchSize = 64;
		Driver driver(config);
		World world(7, true, config);
		World* worlds[]{&world};
		for (EntityId id : {10, 20, 30, 40})
		{
			Require(world.QueueAdd({id, {}, 100}), "resource spawn");
		}
		driver.Tick(worlds);
		Require(world.QueueMove({10, {60, 0, 0}}) && world.QueueMove({10, {1, 0, 0}}) &&
		            world.QueueMove({20, {2, 0, 0}}) && world.QueueAttack({10, 30}) &&
		            world.QueueAttack({20, 30}) && world.QueueAttack({10, 40}),
		        "resource commands");
		const auto result = driver.Tick(worlds);
		const auto state = world.Snapshot();
		Require(result.jobs == 5 && result.counts.applied == 6 && state->entities[0].position.x == 1 &&
		            state->entities[2].health == 80 && state->entities[3].health == 90,
		        "entity job granularity");
		config.meadowBots = 6;
		World swarm(8, true, config);
		World* swarmWorlds[]{&swarm};
		Require(swarm.QueueAdd({1, {}, 100}) && swarm.QueueBurst(1), "resource burst");
		const auto cast = driver.Tick(swarmWorlds);
		Require(cast.bursts == 6 && cast.jobs == 8, "one burst must own all six targets");
	}

	void CheckModelParity(const Config& config, const Scenario& scenario)
	{
		const auto reference = Run(config, scenario, benchmarkModels[0], 20);
		if (scenario.bots)
		{
			Require(std::any_of(reference.begin(), reference.end(),
			                    [](auto& s) { return s.stats.attacks && s.stats.bursts; }),
			        "AI combat");
		}
		for (auto model : checkModels)
		{
			auto samples = Run(config, scenario, model, 20);
			for (std::size_t i = 0; i < samples.size(); ++i)
			{
				Require(samples[i].Matches(reference[i]), "model mismatch");
			}
		}
	}

	void Check()
	{
		Config config;
		config.taskWorkers = 3;
		config.worldBatchSize = 1;
		for (auto model : checkModels)
		{
			config.worldExecution = model;
			CheckMovementAndCombat(config);
		}
		for (auto model : checkModels)
		{
			config.worldExecution = model;
			CheckRaidContention(config);
		}

		CheckEntityDependencies();
		constexpr Scenario scenarios[]{{"odd", 3, 131, 17},
		                               {"dense", 2, 119, 16, true},
		                               {"ai", 3, 17, 7, false, 63},
		                               {"cross", 1, 149, 16, false, 257}};
		for (const auto& scenario : scenarios)
		{
			CheckModelParity(config, scenario);
		}
		std::cout << "PASS Meadow models, AOI, staged attacks, snapshot stability and frame parity\n";
	}

	int ParseCount(const char* s)
	{
		int v = 0;
		auto end = s + std::char_traits<char>::length(s);
		auto result = std::from_chars(s, end, v);
		Require(result.ec == std::errc{} && result.ptr == end && v > 0 && v <= 100000, "invalid count");
		return v;
	}

	std::vector<Scenario> BenchmarkScenarios(bool withAI)
	{
		if (withAI)
		{
			return {{"small", 2, 4, 64, false, 64},
			        {"open", 1, 4096, 64},
			        {"ai", 1, 256, 64, false, 3840},
			        {"rooms", 32, 8, 64, false, 120},
			        {"wide", 1, 256, 256, false, 3840}};
		}
		return {{"small", 2, 4, 64},
		        {"open", 1, 4096, 64},
		        {"rooms", 64, 64, 64},
		        {"boss", 1, 4096, 64, true},
		        {"wide", 1, 4096, 256}};
	}

	void WriteSample(std::ostream& out, const Scenario& scenario, std::uint32_t workers, int round, int order,
	                 const char* model, int tick, const Sample& sample)
	{
		out << scenario.label << ',' << scenario.rooms << ',' << scenario.players << ',' << scenario.batch
		    << ',' << workers << ',' << round << ',' << order << ',' << model << ',' << tick << ','
		    << sample.us << ',' << sample.dispatch << ',' << sample.jobs << ',' << sample.applied << ','
		    << sample.rejected << ',' << sample.hash << ',' << scenario.bots << ',' << sample.stats.aiUs
		    << ',' << sample.stats.thoughts << ',' << sample.stats.candidates << ',' << sample.stats.attacks
		    << ',' << sample.stats.recovers << ',' << sample.stats.bursts << ',' << sample.stats.revives
		    << '\n';
	}

	void RunScenario(const Config& config, const Scenario& scenario, int rounds, int warmup, int ticks,
	                 std::ostream& out)
	{
		constexpr int orders[][3] = {{0, 1, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0}, {1, 0, 2}, {0, 2, 1}};
		std::vector<Sample> reference;
		for (int round = 0; round < rounds; ++round)
		{
			int order = 0;
			for (int index : orders[round % std::size(orders)])
			{
				const auto model = benchmarkModels[index];
				const auto samples = Run(config, scenario, model, warmup + ticks);
				if (reference.empty())
				{
					reference = samples;
				}
				++order;

				for (int i = 0; i < warmup + ticks; ++i)
				{
					Require(samples[i].Matches(reference[i]), "replay mismatch");
					if (i < warmup)
					{
						continue;
					}
					WriteSample(out, scenario, config.taskWorkers, round + 1, order, model, i - warmup + 1,
					            samples[i]);
				}
			}
		}
		out.flush();
		std::cout << scenario.label << " parity OK, " << rounds << " rounds x " << ticks << " ticks"
		          << std::endl;
	}

	void RunBenchmark(int argc, char** argv)
	{
#ifndef NDEBUG
		throw std::runtime_error("Use a Release build");
#endif
		const bool withAI = argc == 7 && std::string_view(argv[6]) == "--ai";
		Require(argc == 6 || withAI,
		        "usage: helix_meadow_benchmark config output.csv rounds warmup ticks [--ai]");
		helix::testing::TestConfigLoader loader;
		Require(std::ifstream(argv[1]).good(), "config not found");
		const auto config = loader.Load(argv[1]);
		if (!config)
		{
			throw std::runtime_error(loader.GetError());
		}

		const int rounds = ParseCount(argv[3]);
		const int warmup = ParseCount(argv[4]);
		const int ticks = ParseCount(argv[5]);
		std::ofstream out(argv[2]);
		out.exceptions(std::ios::failbit | std::ios::badbit);
		out << "case,rooms,players_per_room,batch,workers,round,order,model,tick,tick_us,dispatch_us,jobs,applied,rejected,hash,bots_per_room,ai_us,thoughts,candidates,bot_attacks,bot_recovers,burst_hits,respawns\n";
		for (const auto& scenario : BenchmarkScenarios(withAI))
		{
			RunScenario(*config, scenario, rounds, warmup, ticks, out);
		}
	}
}

int main(int argc, char** argv)
{
	try
	{
		if (argc == 2 && std::string_view(argv[1]) == "--check")
		{
			Check();
		}
		else
		{
			RunBenchmark(argc, argv);
		}
		return 0;
	}
	catch (const std::exception& error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}
