#include "MeadowMock.h"
#include "../src/SpatialIndex.h"
#include <algorithm>
#include <numeric>
#include <random>
#include <stdexcept>

namespace helix::meadow::mock
{
	namespace
	{
		Id GroupSize(Scene scene)
		{
			switch (scene)
			{
			case Scene::Hunting:
				return 8;
			case Scene::Town:
				return 24;
			case Scene::Raid:
				return 64;
			case Scene::War:
				return 32;
			}
			throw std::invalid_argument("unknown mock scene");
		}

		int ManhattanDistance(int x, int z, int otherX, int otherZ)
		{
			return std::abs(x - otherX) + std::abs(z - otherZ);
		}

		int ManhattanDistance(const Actor& actor, const Actor& other)
		{
			return ManhattanDistance(actor.x, actor.z, other.x, other.z);
		}

		bool Hostile(const Actor& actor, const Actor& other)
		{
			return actor.faction != other.faction;
		}
	}

	World::World(Settings settings) : _settings(settings), _groupSize(GroupSize(settings.scene))
	{
		const auto playerCount = settings.players;
		if (playerCount < 2 || playerCount > 1000000 || !settings.scope ||
		    std::accumulate(settings.mix.begin(), settings.mix.end(), std::uint64_t{0}) != 100)
		{
			throw std::invalid_argument("invalid population, world or mix");
		}
		const auto groups = (playerCount + _groupSize - 1) / _groupSize;
		_state.bags.resize(playerCount);
		_state.parties.resize(PartyOf(playerCount - 1) + 1);
		_state.guilds.resize(GuildOf(playerCount - 1) + 1);
		for (Id i = 0; i < groups; ++i)
		{
			_state.drops.push_back({int(i % 128) * 80, int(i / 128) * 80});
		}
		for (Id i = 0; i < playerCount; ++i)
		{
			const auto& home = _state.drops[i / _groupSize];
			const auto slot = i % _groupSize;
			const unsigned faction = settings.scene == Scene::War ? unsigned((slot / 4) % 2) : 0;
			_state.actors.push_back({home.x + int(slot % 8) - 4, home.z + int(slot / 8) - 4, 100, faction});
		}
		for (const auto& home : _state.drops)
		{
			_state.actors.push_back({home.x, home.z + 5, settings.scene == Scene::Raid ? 50000 : 1200, 2});
		}
	}

	std::vector<Command> World::Generate(Id count) const
	{
		std::seed_seq seed{_settings.seed, std::uint32_t(_state.tick), std::uint32_t(_state.tick >> 32)};
		std::mt19937 rng(seed);
		std::array<Kind, 100> deck;
		auto pos = deck.begin();
		for (Id i = 0; i < _settings.mix.size(); ++i)
		{
			pos = std::fill_n(pos, _settings.mix[i], Kind(i));
		}
		std::vector<Command> commands;
		commands.reserve(count);
		const Id playerCount = _settings.players;
		for (Id i = 0; i < count; ++i)
		{
			if (i % 100 == 0)
			{
				std::shuffle(deck.begin(), deck.end(), rng);
			}
			const auto kind = deck[i % 100];
			const Id player = rng() % playerCount, group = player / _groupSize;
			const Id start = group * _groupSize, size = std::min(_groupSize, playerCount - start);
			const Id peer = size > 1 ? start + (player - start + 1) % size : player - 1;
			const Id monster = playerCount + group;
			Command command{kind, player};
			switch (kind)
			{
			case Kind::Move:
				command.dx = (rng() % 2) ? 1 : -1;
				if (rng() % 2)
				{
					std::swap(command.dx, command.dz);
				}
				break;
			case Kind::Attack:
				command.target =
				    _settings.scene == Scene::War && (player ^ 4u) < playerCount ? (player ^ 4u) : monster;
				break;
			case Kind::Think:
				command.actor = monster;
				break;
			case Kind::Loot:
				command.target = group;
				break;
			case Kind::Effect:
				command.target = (rng() % 2) ? player : monster;
				break;
			case Kind::Trade:
				command.target = peer;
				break;
			default:
				break;
			}
			commands.push_back(command);
		}
		return commands;
	}

	bool World::IsValid(const Command& command) const
	{
		if (Id(command.kind) >= Id(Kind::Count) || command.actor >= _state.actors.size())
		{
			return false;
		}
		const bool isBot = command.actor >= _settings.players;
		if (isBot != (command.kind == Kind::Think))
		{
			return false;
		}

		switch (command.kind)
		{
		case Kind::Attack:
		case Kind::Effect:
			return command.target < _state.actors.size();
		case Kind::Trade:
			return command.target < _settings.players && command.actor != command.target;
		case Kind::Loot:
			return command.target < _state.drops.size();
		case Kind::Move:
			return (command.dx == 0 && (command.dz == -1 || command.dz == 1)) ||
			       (command.dz == 0 && (command.dx == -1 || command.dx == 1));
		default:
			return true;
		}
	}

	std::span<const Action> World::Prepare(std::span<const Command> input)
	{

		for (const auto& command : input)
		{
			if (!IsValid(command))
			{
				throw std::invalid_argument("invalid mock command");
			}
		}
		_prior = _state.actors;
		_occupied.clear();
		std::vector<mmo::EntityState> entities;
		entities.reserve(_prior.size());
		for (Id i = 0; i < _prior.size(); ++i)
		{
			const auto& actor = _prior[i];
			if (actor.hp > 0)
			{
				_occupied.emplace(std::pair{actor.x, actor.z}, true);
			}
			entities.push_back({i + 1, {double(actor.x), 0, double(actor.z)}, actor.hp});
		}
		mmo::detail::SpatialIndex grid(16);
		grid.Build(entities);
		std::vector<Action> actions;
		actions.reserve(input.size());
		for (const auto& command : input)
		{
			auto& action = actions.emplace_back(Action{command, {}, {}});
			auto addResource = [&](Object kind, Id id)
			{
				action.keys.push_back({std::uint64_t(kind), id, _settings.scope});
			};
			auto addTarget = [&](Id id)
			{
				action.targets.push_back(id);
				addResource(Object::Actor, id);
			};
			addResource(Object::Actor, command.actor);
			switch (command.kind)
			{
			case Kind::Attack:
			case Kind::Effect:
				addTarget(command.target);
				break;
			case Kind::Area:
			case Kind::Think:
			{
				const auto range = command.kind == Kind::Area ? 8 : 16;
				const auto& actor = _prior[command.actor];
				auto near = grid.Query(entities, entities[command.actor].position, range);
				std::erase_if(near,
				              [&](Id i)
				              {
					              return _prior[i].hp <= 0 || !Hostile(actor, _prior[i]) ||
					                     ManhattanDistance(actor, _prior[i]) > range;
				              });
				const Id targetCount = std::min<Id>(near.size(), command.kind == Kind::Area ? 6 : 1);
				std::partial_sort(near.begin(), near.begin() + targetCount, near.end(),
				                  [&](Id x, Id y)
				                  {
					                  return std::pair{ManhattanDistance(actor, _prior[x]), x} <
					                         std::pair{ManhattanDistance(actor, _prior[y]), y};
				                  });
				for (Id i = 0; i < targetCount; ++i)
				{
					addTarget(near[i]);
				}
				break;
			}
			case Kind::Loot:
				addResource(Object::Inventory, command.actor);
				addResource(Object::Drop, command.target);
				break;
			case Kind::Party:
				addResource(Object::Inventory, command.actor);
				addResource(Object::Party, PartyOf(command.actor));
				break;
			case Kind::Guild:
				addResource(Object::Inventory, command.actor);
				addResource(Object::Guild, GuildOf(command.actor));
				break;
			case Kind::Trade:
				addTarget(command.target);
				addResource(Object::Inventory, command.actor);
				addResource(Object::Inventory, command.target);
				break;
			default:
				break;
			}
			auto reserveCell = [&](int dx, int dz)
			{
				const int x = _prior[command.actor].x + dx, z = _prior[command.actor].z + dz;
				_occupied.try_emplace({x, z}, false);
				action.keys.push_back({std::uint64_t(Object::Cell),
				                       (std::uint64_t(std::uint32_t(x)) << 32) | std::uint32_t(z),
				                       _settings.scope});
			};
			if (command.kind == Kind::Move)
			{
				reserveCell(command.dx, command.dz);
			}
			if (command.kind == Kind::Think && !action.targets.empty())
			{
				reserveCell(1, 0);
				reserveCell(-1, 0);
				reserveCell(0, 1);
				reserveCell(0, -1);
			}
			std::sort(action.keys.begin(), action.keys.end());
			action.keys.erase(std::unique(action.keys.begin(), action.keys.end()), action.keys.end());
		}
		_actions.swap(actions);
		++_state.tick;
		return _actions;
	}

	bool World::Execute(Id index)
	{
		const auto& action = _actions.at(index);
		const auto& command = action.request;
		auto& actor = _state.actors[command.actor];
		if (actor.hp <= 0)
		{
			return false;
		}
		const auto now = _state.tick;
		auto move = [&](int dx, int dz)
		{
			const auto x = actor.x + dx, z = actor.z + dz;
			if (actor.x != _prior[command.actor].x || actor.z != _prior[command.actor].z)
			{
				return false;
			}
			if (std::abs(x) > 2000000 || std::abs(z) > 2000000)
			{
				return false;
			}
			auto& occupied = _occupied.at({x, z});
			if (occupied)
			{
				return false;
			}
			occupied = true;
			actor.x = x;
			actor.z = z;
			return true;
		};
		auto hit = [&](Id id, int range, int power)
		{
			auto& victim = _state.actors[id];
			if (victim.hp <= 0 || !Hostile(actor, victim) || ManhattanDistance(actor, victim) > range)
			{
				return false;
			}
			if (actor.weakenUntil > now)
			{
				power /= 2;
			}
			if (victim.shieldUntil > now)
			{
				power /= 2;
			}
			victim.hp = std::max(0, victim.hp - std::max(1, power));
			return true;
		};
		switch (command.kind)
		{
		case Kind::Move:
			return move(command.dx, command.dz);
		case Kind::Attack:
			return hit(command.target, 16, 10);
		case Kind::Area:
		{
			bool any = false;
			for (Id id : action.targets)
			{
				any |= hit(id, 8, 7);
			}
			return any;
		}
		case Kind::Think:
		{
			if (action.targets.empty())
			{
				return false;
			}
			const auto& victim = _state.actors[action.targets.front()];
			if (victim.hp <= 0 || ManhattanDistance(actor, victim) > 16)
			{
				return false;
			}
			if (ManhattanDistance(actor, victim) <= 2)
			{
				return hit(action.targets.front(), 2, 6);
			}
			if (actor.x != victim.x && move(actor.x < victim.x ? 1 : -1, 0))
			{
				return true;
			}
			return actor.z != victim.z && move(0, actor.z < victim.z ? 1 : -1);
		}
		case Kind::Effect:
		{
			auto& victim = _state.actors[command.target];
			if (victim.hp <= 0 || ManhattanDistance(actor, victim) > 16)
			{
				return false;
			}
			(Hostile(actor, victim) ? victim.weakenUntil : victim.shieldUntil) = now + 3;
			return true;
		}
		case Kind::Loot:
		{
			auto& drop = _state.drops[command.target];
			if (drop.readyAt > now || ManhattanDistance(actor.x, actor.z, drop.x, drop.z) > 10)
			{
				return false;
			}
			drop.readyAt = now + 4;
			++_state.bags[command.actor].items;
			return true;
		}
		case Kind::Party:
		case Kind::Guild:
		{
			auto& bag = _state.bags[command.actor];
			const bool party = command.kind == Kind::Party;
			auto& pool =
			    party ? _state.parties[PartyOf(command.actor)] : _state.guilds[GuildOf(command.actor)];
			const unsigned amount = party ? 1 : 3;
			if (bag.gold < amount)
			{
				return false;
			}
			bag.gold -= amount;
			pool += amount;
			return true;
		}
		case Kind::Trade:
		{
			const auto& other = _state.actors[command.target];
			auto& seller = _state.bags[command.actor];
			auto& buyer = _state.bags[command.target];
			if (other.hp <= 0 || ManhattanDistance(actor, other) > 12 || !seller.items || buyer.gold < 5)
			{
				return false;
			}
			--seller.items;
			++buyer.items;
			buyer.gold -= 5;
			seller.gold += 5;
			return true;
		}
		default:
			return false;
		}
	}
}
