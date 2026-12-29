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
using Config = helix::config::EngineConfig;
namespace
{
	struct Load
	{
		const char* label;
		std::size_t rooms, players, batch;
		bool boss = false;
		std::uint32_t bots = 0;
	};
	constexpr std::array models{ "meadow_room", "meadow_parallel", "meadow_graph" };
	void Require(bool ok, const char* what) { if (!ok) { throw std::runtime_error(what); } }

	Position Point(std::size_t i, std::size_t tick, bool boss)
	{
		const auto spacing = boss ? .125 : 3.;
		return { double(i % 64) * spacing + double(tick % 160) * .25 - 24.,
			double((i + tick) % 8) * .125, double(i / 64) * spacing - double(tick % 240) * .125 };
	}
	struct Sample
	{
		double us, dispatch;
		std::size_t jobs, applied, rejected;
		std::uint64_t hash;
		Result stats;
		bool Same(const Sample& rhs) const
		{
			return applied == rhs.applied && rejected == rhs.rejected && hash == rhs.hash;
		}
	};
	std::vector<Sample> Run(Config config, Load load, const char* mode, std::size_t ticks)
	{
		config.worldBatchSize = static_cast<std::uint32_t>(load.batch);
		config.worldExecution = mode;
		config.meadowBots = load.bots;
		Driver driver(config);
		std::vector<std::unique_ptr<World>> storage;
		std::vector<World*> worlds;
		auto spawn = [&](std::size_t j, std::size_t tick)
		{
			if (!load.bots) { return Point(j,tick,load.boss); }
			const auto side = static_cast<std::size_t>(std::ceil(std::sqrt(double(load.players))));
			return Position{ (double(j%side)-double(side-1)*.5)*3.+std::sin(.08*tick+j), 0,
				(double(j/side)-double(side-1)*.5)*3.+std::cos(.08*tick+j) };
		};
		for (std::size_t i = 1; i <= load.rooms; ++i)
		{
			storage.emplace_back(std::make_unique<World>(i, true, config));
			auto& w = *storage.back();
			worlds.push_back(&w);
			for (std::size_t j = 0; j < load.players; ++j)
				{ Require(w.QueueAdd({ j+1, spawn(j,0), load.bots ? 100 : 1000000000 }), "add queue full"); }
		}
		const auto n = load.rooms * load.players;
		Require(driver.Tick(worlds).counts.applied == n, "seed incomplete");
		std::vector<Sample> samples;
		samples.reserve(ticks);
		for (std::size_t tick = 1; tick <= ticks; ++tick)
		{
			for (auto* w : worlds)
			{
				for (std::size_t j = 0; j < load.players; ++j)
				{
					Require(w->QueueMove({ j+1, spawn(j, tick) }), "move queue full");
					// Across batch boundaries every fourth strike. Wrap vertical neighbours at the edge.
					auto target = load.boss ? 0 : (j + (j % 4 == 0 ? 64 : 1)) % load.players;
					if (target == j) { target = (j+1) % load.players; }
					if (load.bots && (tick+j)%8 == 0) { Require(w->QueueBurst(j+1), "burst queue full"); }
					else if (load.bots && (tick+j)%2 == 1) { Require(w->QueueRecover(j+1), "recover queue full"); }
					else { Require(w->QueueAttack({ j+1, target+1 }), "attack queue full"); }
				}
			}
			auto begin = Clock::now();
			const auto result = driver.Tick(worlds);
			const auto us = std::chrono::duration<double, std::micro>(Clock::now() - begin).count();
			Require(result.counts.processed == n*2, "incomplete frame");
			// Hash every state bit and one rotating observer's actual AOI per room, outside the timer.
			std::uint64_t digest = 14695981039346656037ull;
			auto mix = [&](std::uint64_t value) { digest = (digest ^ value) * 1099511628211ull; };
			Require(result.thoughts == load.rooms*load.bots, "missing AI update");
			mix(result.thoughts); mix(result.attacks); mix(result.bursts); mix(result.recovers); mix(result.revives); mix(result.candidates);
			for (auto* w : worlds)
			{
				if (load.bots)
				{
					const auto radar = w->Radar(1+tick%load.players);
					Require(radar.population == load.bots && radar.bots.size() <= 16, "radar population");
					for (auto& b : radar.bots) { mix(b.state.id); mix(b.action); }
				}
				const auto view = w->Snapshot();
				mix(w->Id()); mix(view->tick); mix(view->entities.size());
				for (const auto& e : view->entities)
				{
					mix(e.id); mix(e.health);
					mix(std::bit_cast<std::uint64_t>(e.position.x));
					mix(std::bit_cast<std::uint64_t>(e.position.y));
					mix(std::bit_cast<std::uint64_t>(e.position.z));
				}
				const auto visible = w->VisibleTo(1 + tick % load.players);
				mix(visible.size());
				for (auto id : visible) { mix(id); }
			}
			samples.push_back({ us, result.dispatchUs, result.jobs, result.counts.applied, result.counts.rejected, digest, result });
		}
		return samples;
	}

	void Check()
	{
		constexpr std::array checkModels{ "meadow_room", "meadow_parallel", "meadow_graph", "meadow_locked", "meadow_sector", "meadow_resource" };
		Config c;
		c.taskWorkers = 3;
		c.worldBatchSize = 1;
		for (auto model : checkModels)
		{
			c.worldExecution = model;
			Driver d(c);
			World field(1, false, c), arena(2, true, c);
			World* worlds[]{ &field, &arena };
			for (auto w : worlds)
			{
				Require(w->QueueAdd({ 1, {}, 100 }) && w->QueueAdd({ 2, { 99,0,0 }, 100 }), "spawn");
				Require(w->QueueMove({ 2, { 1,0,0 } }) && w->QueueAttack({ 1,2 }), "queue");
			}
			const auto r = d.Tick(worlds);
			Require(r.counts.applied == 7 && field.Snapshot()->entities[1].health == 100 &&
				arena.Snapshot()->entities[1].health == 90 && arena.VisibleTo(1) == std::vector<EntityId>{2}, "attack ordering");
			auto old = arena.Snapshot();
			arena.QueueMove({1, {-88,0,0}});
			arena.QueueAttack({1,2});
			Require(d.Tick(worlds).counts.rejected == 1 && arena.VisibleTo(2).empty() && old->entities[0].position.x == 0, "range");
			arena.QueueRemove(2);
			Require(d.Tick(worlds).counts.applied == 1 && arena.Snapshot()->entities.size() == 1, "remove");
		}
		for (auto model : checkModels)
		{
			c.worldExecution = model;
			Driver d(c,true);
			World arena(2,true,c);
			World* worlds[]{&arena};
			Require(arena.QueueAdd({RaidFirst,{},RaidHealth}), "raid boss");
			for (EntityId i=1; i<=128; ++i)
			{
				Require(arena.QueueAdd({i,{double(i%20),0,0},100}) && arena.QueueAttack({i,RaidFirst}), "raid queue");
			}
			const auto result = d.Tick(worlds);
			Require(arena.Snapshot()->entities.back().health==RaidHealth-1280, "raid damage mismatch");
			Require(result.targetLocks.attempts==(c.worldExecution=="meadow_locked" ? 128u : 0u) &&
				result.targetLocks.misses<=result.targetLocks.attempts, "raid lock counters");
		}
		// One cell and one array block. Entity IDs must still be distinct resources.
		{
			Config rc;
			rc.worldExecution = "meadow_resource";
			rc.taskWorkers = 4;
			rc.worldBatchSize = 64;
			Driver driver(rc);
			World world(7,true,rc);
			World* list[]{&world};
			for (EntityId id : {10,20,30,40}) { Require(world.QueueAdd({id,{},100}), "resource spawn"); }
			driver.Tick(list);
			Require(world.QueueMove({10,{60,0,0}}) && world.QueueMove({10,{1,0,0}}) &&
				world.QueueMove({20,{2,0,0}}) && world.QueueAttack({10,30}) &&
				world.QueueAttack({20,30}) && world.QueueAttack({10,40}), "resource commands");
			const auto result = driver.Tick(list);
			const auto state = world.Snapshot();
			Require(result.jobs==5 && result.counts.applied==6 && state->entities[0].position.x==1 &&
				state->entities[2].health==80 && state->entities[3].health==90, "entity job granularity");
			rc.meadowBots = 6;
			World swarm(8,true,rc);
			World* many[]{&swarm};
			Require(swarm.QueueAdd({1,{},100}) && swarm.QueueBurst(1), "resource burst");
			const auto cast = driver.Tick(many);
			Require(cast.bursts==6 && cast.jobs==8, "one burst must own all six targets");
		}
		for (auto load : {Load{"odd",3,131,17}, Load{"dense",2,119,16,true}, Load{"ai",3,17,7,false,63}, Load{"cross",1,149,16,false,257}})
		{
			const auto reference = Run(c, load, models[0], 20);
			if (load.bots)
			{
				Require(std::any_of(reference.begin(),reference.end(),[](auto& s) {return s.stats.attacks && s.stats.bursts;}), "AI combat");
			}
			for (auto model : checkModels)
			{
				auto other = Run(c, load, model, 20);
				for (std::size_t i = 0; i < other.size(); ++i) { Require(other[i].Same(reference[i]), "model mismatch"); }
			}
		}
		std::cout << "PASS Meadow models, AOI, staged attacks, snapshot stability and frame parity\n";
	}

	int Number(const char* s)
	{
		int v = 0;
		auto end = s + std::char_traits<char>::length(s);
		auto result = std::from_chars(s, end, v);
		Require(result.ec == std::errc{} && result.ptr == end && v > 0 && v <= 100000, "invalid count");
		return v;
	}
}

int main(int argc, char** argv)
{
	try
	{
		if (argc == 2 && std::string_view(argv[1]) == "--check") { Check(); return 0; }
#ifndef NDEBUG
		throw std::runtime_error("Use a Release build");
#endif
		const bool ai = argc == 7 && std::string_view(argv[6]) == "--ai";
		Require(argc == 6 || ai, "usage: helix_meadow_benchmark config output.csv rounds warmup ticks [--ai]");
		helix::config::ConfigLoader loader;
		Require(std::ifstream(argv[1]).good(), "config not found");
		const auto config = loader.Load(argv[1]);
		if (!config) { throw std::runtime_error(loader.GetError()); }
		const auto rounds = Number(argv[3]), warmup = Number(argv[4]), ticks = Number(argv[5]);
		std::ofstream out(argv[2]);
		out.exceptions(std::ios::failbit | std::ios::badbit);
		out << "case,rooms,players_per_room,batch,workers,round,order,model,tick,tick_us,dispatch_us,jobs,applied,rejected,hash,bots_per_room,ai_us,thoughts,candidates,bot_attacks,bot_recovers,burst_hits,respawns\n";
		constexpr int orders[][3] = {{0,1,2},{1,2,0},{2,0,1},{2,1,0},{0,2,1},{1,0,2}};
		std::vector<Load> loads{{"small",2,4,64}, {"open",1,4096,64}, {"rooms",64,64,64},
			{"boss",1,4096,64,true}, {"wide",1,4096,256}};
		if (ai)
		{
			loads = {{"small",2,4,64,false,64}, {"open",1,4096,64}, {"ai",1,256,64,false,3840},
				{"rooms",32,8,64,false,120}, {"wide",1,256,256,false,3840}};
		}
		for (Load load : loads)
		{
			std::vector<Sample> ref;
			for (int round = 0; round < rounds; ++round)
			{
				int order = 0;
				for (int index : orders[round % 6])
				{
					const auto samples = Run(*config, load, models[index], warmup + ticks);
					if (ref.empty()) { ref = samples; }
					++order;
					for (int i = 0; i < warmup + ticks; ++i)
					{
						const auto& s = samples[i];
						Require(s.Same(ref[i]), "replay mismatch");
						if (i < warmup) { continue; }
						out << load.label << ',' << load.rooms << ',' << load.players << ',' << load.batch << ','
							<< config->taskWorkers << ',' << round+1 << ',' << order << ',' << models[index] << ',' << i-warmup+1
							<< ',' << s.us << ',' << s.dispatch << ',' << s.jobs << ',' << s.applied << ',' << s.rejected << ',' << s.hash
							<< ',' << load.bots << ',' << s.stats.aiUs << ',' << s.stats.thoughts << ',' << s.stats.candidates
							<< ',' << s.stats.attacks << ',' << s.stats.recovers << ',' << s.stats.bursts << ',' << s.stats.revives << '\n';
					}
				}
			}
			out.flush();
			std::cout << load.label << " parity OK, " << rounds << " rounds x " << ticks << " ticks" << std::endl;
		}
		return 0;
	}
	catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
