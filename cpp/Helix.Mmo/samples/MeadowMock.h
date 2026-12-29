#pragma once

#include "helix/tasks/scheduler.h"
#include <array>
#include <cstdint>
#include <span>
#include <map>
#include <utility>
#include <vector>

namespace helix::meadow::mock
{
	enum class Scene { Hunting, Town, Raid, War };
	enum class Kind { Move, Attack, Area, Think, Loot, Effect, Party, Guild, Trade, Count };
	enum class Object : std::uint64_t { Actor = 100, Inventory, Drop, Party, Guild, Cell };
	using Id = std::size_t; // Fixed zero-based slots, unique within a world and object kind.
	using Mix = std::array<unsigned, static_cast<Id>(Kind::Count)>;
	inline constexpr Mix DefaultMix{30,20,15,10,8,7,4,3,3};
	struct Settings
	{
		Scene scene;
		Id players;
		std::uint64_t scope;
		std::uint32_t seed;
		Mix mix = DefaultMix;
	};
	struct Command
	{
		Kind kind;
		Id actor;
		Id target = 0; // Actor for attacks, effects and trades. Drop index for loot.
		int dx = 0, dz = 0;
		bool operator==(const Command&) const = default;
	};
	struct Action
	{
		Command request;
		std::vector<Id> targets;
		std::vector<tasks::Resource> keys;
	};
	struct Actor
	{
		int x, z, hp;
		unsigned faction;
		std::uint64_t shieldUntil = 0, weakenUntil = 0;
		bool operator==(const Actor&) const = default;
	};
	struct Bag
	{
		std::uint64_t gold = 100, items = 3;
		bool operator==(const Bag&) const = default;
	};
	struct Drop
	{
		int x, z;
		std::uint64_t readyAt = 0;
		bool operator==(const Drop&) const = default;
	};
	struct State
	{
		std::uint64_t tick = 0;
		std::vector<Actor> actors;
		std::vector<Bag> bags;
		std::vector<Drop> drops;
		std::vector<std::uint64_t> parties, guilds;
		bool operator==(const State&) const = default;
	};

	// Prepare and Inspect are coordinator operations. Each prepared index may
	// execute once. Join all jobs before starting a new tick or reading state.
	class World
	{
	public:
		explicit World(Settings settings);
		std::vector<Command> Generate(Id count) const;
		std::span<const Action> Prepare(std::span<const Command> input);
		bool Execute(Id index);
		const State& Inspect() const { return _state; }
	private:
		Settings _settings;
		Id _groupSize;
		State _state;
		std::vector<Action> _actions;
		std::vector<Actor> _prior;
		std::map<std::pair<int,int>,bool> _occupied;
		Id PartyOf(Id player) const { return player/4; }
		Id GuildOf(Id player) const { return player/16; }
	};
}
