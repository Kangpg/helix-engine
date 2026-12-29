#include "Meadow.h"
#include "MeadowAI.h"
#include <atomic>
#include <map>
#include <mutex>
#include <stdexcept>
#include <variant>
#include <string_view>
#include <unordered_map>

namespace helix::meadow
{
	namespace
	{
		struct Remove
		{
			EntityId id;
		};

		struct Burst
		{
			EntityId id;
		};

		struct Recover
		{
			EntityId id;
		};

		using Command = std::variant<EntityState, Remove, MoveRequest, AttackRequest, Burst, Recover>;

		struct View
		{
			WorldSnapshot snapshot;
			std::vector<ai::Action> actions;
			detail::SpatialIndex index;

			explicit View(double size) : index(size) {}
		};

		struct Move
		{
			std::size_t slot;
			Position destination;
		};
		enum class Damage
		{
			Basic,
			Bot,
			Burst
		};

		struct Hit
		{
			std::size_t source, target;
			Damage type = Damage::Basic;
		};

		struct Block
		{
			std::vector<std::size_t> bots;
			std::vector<Move> moves;
			std::vector<Hit> hits;
			std::size_t applied = 0, attacks = 0, bursts = 0;
			LockStats locks, targetLocks;

			void Reset()
			{
				moves.clear();
				hits.clear();
				applied = attacks = bursts = 0;
				locks = {};
				targetLocks = {};
			}
		};

		std::size_t Locate(std::span<const EntityState> entities, EntityId id)
		{
			auto it = std::lower_bound(entities.begin(), entities.end(), id,
			                           [](const auto& e, auto value) { return e.id < value; });
			return it != entities.end() && it->id == id ? it - entities.begin() : entities.size();
		}

		struct TickJobs
		{
			std::vector<std::future<void>> pending;

			~TickJobs()
			{
				for (auto& f : pending)
				{
					if (f.valid())
					{
						f.wait();
					}
				}
			}

			void Join()
			{
				for (auto& f : pending)
				{
					f.get();
				}
				pending.clear();
			}
		};
	}

	struct World::Impl
	{
		const std::uint64_t id;
		const bool arena;
		const std::size_t batchSize;
		const double cell, radius;
		const WorldLimits limits;
		std::mutex inputLock;
		std::vector<Command> input;
		std::atomic<std::shared_ptr<const View>> published;
		std::atomic_flag busy{};
		std::shared_ptr<View> next;
		std::vector<EntityState> moved;
		std::vector<Block> blocks;
		TickResult counts;
		std::vector<ai::Intent> decisions;
		std::shared_ptr<const View> prior;
		std::size_t hitBudget;
		std::size_t plannedHits = 0;

		Impl(std::uint64_t world, bool combat, const config::EngineConfig& c)
		    : id(world), arena(combat), batchSize(c.worldBatchSize), cell(c.worldCellSize),
		      radius(c.worldVisibilityRadius),
		      limits{c.worldMaxEntities, c.worldMaxPendingCommands, c.worldMaxCommandsPerTick},
		      published(std::make_shared<View>(cell)), decisions(c.meadowBots),
		      hitBudget(c.worldMaxHitsPerTick)
		{
			if (!id || !batchSize || !limits.maxCommandsPerTick || !limits.maxPendingCommands ||
			    !limits.maxEntities || !std::isfinite(cell) || cell <= 0 || !std::isfinite(radius) ||
			    radius < 0)
			{
				throw std::invalid_argument("Invalid Meadow world");
			}
			if (c.meadowBots >= limits.maxEntities)
			{
				throw std::invalid_argument("Bot limit");
			}
			auto initial = std::make_shared<View>(cell);
			initial->actions.resize(decisions.size());
			for (std::size_t i = 0; i < decisions.size(); ++i)
			{
				initial->snapshot.entities.push_back({ai::First + i, ai::Home(i, decisions.size()), 100});
			}
			initial->index.Build(initial->snapshot.entities);
			published.store(initial);
		}

		bool Push(Command cmd)
		{
			std::lock_guard lock(inputLock);
			if (input.size() >= limits.maxPendingCommands)
			{
				return false;
			}
			input.push_back(cmd);
			return true;
		}

		struct LockedSlot
		{
			std::size_t slot;
			std::mutex mutex;
		};

		std::unordered_map<EntityId, LockedSlot> players;
		bool lockPlayers = false, useSectorKeys = false, useEntityKeys = false, measureLocks = false;
		std::vector<std::size_t> owner;
		std::vector<std::uint64_t> sectorIds;

		std::size_t BlockIndex(std::size_t slot) const
		{
			return useEntityKeys ? slot : (useSectorKeys ? owner[slot] : slot / batchSize);
		}

		Block& HitBlockFor(std::size_t source, std::size_t target)
		{
			return blocks[BlockIndex((lockPlayers || useEntityKeys) ? source : target)];
		}

		void Partition(bool changed)
		{
			if (useEntityKeys)
			{
				blocks.resize(moved.size());
				return;
			}
			if (lockPlayers && (changed || players.size() != moved.size()))
			{
				players.clear();
				players.reserve(moved.size());
				for (std::size_t i = 0; i < moved.size(); ++i)
				{
					players[moved[i].id].slot = i;
				}
			}
			if (!useSectorKeys)
			{
				blocks.resize(moved.size() / batchSize + (moved.size() % batchSize != 0));
				return;
			}
			std::unordered_map<std::uint64_t, std::size_t> groups;
			sectorIds.clear();
			owner.resize(moved.size());
			auto coord = [this](double v)
			{
				return static_cast<std::uint32_t>(static_cast<std::int32_t>(std::floor(v / cell)));
			};
			for (std::size_t i = 0; i < moved.size(); ++i)
			{
				const auto p = moved[i].position;
				const auto key = (std::uint64_t(coord(p.x)) << 32) | coord(p.z);
				auto [it, inserted] = groups.emplace(key, groups.size());
				if (inserted)
				{
					sectorIds.push_back(key);
				}
				owner[i] = it->second;
			}
			blocks.resize(groups.size());
			for (auto& b : blocks)
			{
				b.bots.clear();
			}
			for (std::size_t i = 0; i < decisions.size(); ++i)
			{
				blocks[owner[moved.size() - decisions.size() + i]].bots.push_back(i);
			}
		}

		std::vector<Command> TakeInputBatch()
		{
			std::vector<Command> batch;
			std::lock_guard lock(inputLock);
			auto count = std::min(input.size(), limits.maxCommandsPerTick);
			batch.assign(input.begin(), input.begin() + count);
			input.erase(input.begin(), input.begin() + count);
			return batch;
		}

		void ApplyMembershipChanges(std::span<const Command> batch)
		{
			std::map<EntityId, EntityState> entities;
			for (auto& entity : moved)
			{
				entities.emplace(entity.id, entity);
			}
			for (auto& command : batch)
			{
				if (auto* entity = std::get_if<EntityState>(&command))
				{
					if (entity->id && (decisions.empty() || entity->id < ai::First) && entity->health > 0 &&
					    next->index.CanIndex(entity->position) && entities.size() < limits.maxEntities)
					{
						counts.applied += entities.emplace(entity->id, *entity).second;
					}
				}
				else if (auto* removal = std::get_if<Remove>(&command))
				{
					if (decisions.empty() || removal->id < ai::First)
					{
						counts.applied += entities.erase(removal->id);
					}
				}
			}
			moved.clear();
			for (auto& [key, entity] : entities)
			{
				moved.push_back(entity);
			}
		}

		void StageActions(std::span<const Command> batch)
		{
			std::vector<bool> usedBurst, usedRecover;
			for (auto& command : batch)
			{
				if (auto* move = std::get_if<MoveRequest>(&command))
				{
					auto slot = Locate(moved, move->entity);
					if (slot < moved.size())
					{
						blocks[BlockIndex(slot)].moves.push_back({slot, move->destination});
					}
				}
				else if (auto* attack = std::get_if<AttackRequest>(&command))
				{
					auto from = Locate(moved, attack->attacker), to = Locate(moved, attack->target);
					if (from < moved.size() && to < moved.size() && plannedHits < hitBudget)
					{
						HitBlockFor(from, to).hits.push_back({from, to});
						++plannedHits;
					}
				}
				else if (auto* heal = std::get_if<Recover>(&command))
				{
					auto slot = Locate(moved, heal->id);
					if (slot == moved.size() || moved[slot].health <= 0 || moved[slot].health >= 100)
					{
						continue;
					}
					if (usedRecover.empty())
					{
						usedRecover.resize(moved.size());
					}
					if (usedRecover[slot])
					{
						continue;
					}
					usedRecover[slot] = true;
					moved[slot].health = std::min(100, moved[slot].health + 15);
					next->snapshot.entities[slot].health = moved[slot].health;
					++counts.applied;
				}
				else if (auto* cast = std::get_if<Burst>(&command))
				{
					auto source = Locate(moved, cast->id);
					if (!arena || source == moved.size() || moved[source].health <= 0 || decisions.empty())
					{
						continue;
					}
					if (usedBurst.empty())
					{
						usedBurst.resize(moved.size());
					}
					if (usedBurst[source])
					{
						continue;
					}
					usedBurst[source] = true;
					auto& states = prior->snapshot.entities;
					std::vector<std::size_t> targets;
					for (auto slot : prior->index.Query(states, moved[source].position, std::min(9., radius)))
					{
						if (states[slot].id < ai::First || states[slot].health <= 0)
						{
							continue;
						}
						targets.push_back(Locate(moved, states[slot].id));
						if (targets.size() == 6)
						{
							break;
						}
					}
					if (targets.empty() || targets.size() > hitBudget - plannedHits)
					{
						continue;
					}
					for (auto to : targets)
					{
						HitBlockFor(source, to).hits.push_back({source, to, Damage::Burst});
					}
					plannedHits += targets.size();
					++counts.applied;
				}
			}
		}

		void Prepare()
		{
			const auto batch = TakeInputBatch();
			counts = {batch.size(), 0, 0};
			plannedHits = 0;
			prior = published.load();
			moved = prior->snapshot.entities;
			next = std::make_shared<View>(cell);
			next->snapshot.tick = prior->snapshot.tick + 1;

			const bool membershipChanged =
			    std::any_of(batch.begin(), batch.end(),
			                [](const Command& command)
			                {
				                return std::holds_alternative<EntityState>(command) ||
				                       std::holds_alternative<Remove>(command);
			                });
			if (membershipChanged)
			{
				ApplyMembershipChanges(batch);
			}
			next->snapshot.entities = moved;
			Partition(membershipChanged);

			for (auto& block : blocks)
			{
				block.Reset();
			}
			next->actions.resize(decisions.size());
			StageActions(batch);
			if (decisions.empty())
			{
				prior.reset();
			}
		}

		void Think(std::size_t start)
		{
			const auto& states = prior->snapshot.entities;
			auto think = [&](std::size_t i)
			{
				const auto& actor = states[states.size() - decisions.size() + i];
				decisions[i] =
				    ai::Think(prior->snapshot, prior->index, actor, decisions.size(), arena, radius);
			};
			if (useSectorKeys)
			{
				for (auto i : blocks[start].bots)
				{
					think(i);
				}
			}
			else
			{
				for (auto i = start; i < std::min(start + batchSize, decisions.size()); ++i)
				{
					think(i);
				}
			}
		}

		void RouteBotDecisions(Result& result)
		{
			for (std::size_t i = 0; i < decisions.size(); ++i)
			{
				const auto slot = moved.size() - decisions.size() + i;
				auto& e = moved[slot];
				auto& intent = decisions[i];
				next->actions[i] = intent.action;
				++result.thoughts;
				result.candidates += intent.candidates;
				if (intent.action == ai::Action::Down)
				{
					if ((next->snapshot.tick + i) % 20 == 0)
					{
						e.position = intent.destination;
						e.health = 100;
						next->snapshot.entities[slot] = e;
						next->actions[i] = ai::Action::Patrol;
						++result.revives;
					}
					continue;
				}
				if (intent.action == ai::Action::Recover)
				{
					e.health = std::min(100, e.health + 20);
					next->snapshot.entities[slot].health = e.health;
					++result.recovers;
				}
				else if (intent.action == ai::Action::Attack)
				{
					if (plannedHits >= hitBudget)
					{
						continue;
					}
					auto to =
					    moved.size() - decisions.size() + static_cast<std::size_t>(intent.target - ai::First);
					HitBlockFor(slot, to).hits.push_back({slot, to, Damage::Bot});
					++plannedHits;
				}
				else
				{
					blocks[BlockIndex(slot)].moves.push_back({slot, intent.destination});
				}
			}
			prior.reset();
		}

		std::unique_lock<std::mutex> Acquire(Block& block, LockedSlot& player)
		{
			if (!measureLocks)
			{
				return std::unique_lock(player.mutex);
			}
			std::unique_lock guard(player.mutex, std::defer_lock);
			LockStats one{1, 0, 0};
			if (!guard.try_lock())
			{
				const auto start = Clock::now();
				guard.lock();
				one.waitNs =
				    std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
				one.misses = 1;
			}
			block.locks.Merge(one);
			const auto eid = moved[player.slot].id;
			if (eid >= RaidFirst && eid < RaidFirst + RaidTargets)
			{
				block.targetLocks.Merge(one);
			}
			return guard;
		}

		void MoveBlock(std::size_t i)
		{
			auto& block = blocks[i];
			for (auto& move : block.moves)
			{
				std::unique_lock<std::mutex> guard;
				auto slot = move.slot;
				if (lockPlayers)
				{
					auto& player = players.at(moved[slot].id);
					guard = Acquire(block, player);
					slot = player.slot;
				}
				auto& actor = moved[slot];
				if (actor.health <= 0 || !next->index.CanIndex(move.destination))
				{
					continue;
				}
				actor.position = move.destination;
				next->snapshot.entities[slot].position = actor.position;
				if (decisions.empty() || actor.id < ai::First)
				{
					++block.applied;
				}
			}
		}

		void HitBlock(std::size_t i)
		{
			HitRange(i, blocks[i].hits);
		}

		void HitRange(std::size_t i, std::span<const Hit> hits)
		{
			auto& block = blocks[i];
			for (const auto& hit : hits)
			{
				auto source = hit.source, target = hit.target;
				std::unique_lock<std::mutex> first, second;
				if (lockPlayers)
				{
					auto& attacker = players.at(moved[source].id);
					auto& victim = players.at(moved[target].id);
					source = attacker.slot;
					target = victim.slot;
					first = Acquire(block, source <= target ? attacker : victim);
					if (source != target)
					{
						second = Acquire(block, source < target ? victim : attacker);
					}
				}
				const auto& from = moved[source];
				const auto& to = moved[target];
				const auto range = hit.type == Damage::Bot     ? std::min(3., radius)
				                   : hit.type == Damage::Burst ? std::min(9., radius)
				                                               : radius;
				if (!arena || from.health <= 0 || to.health <= 0 ||
				    !detail::Within(from.position, to.position, range))
				{
					continue;
				}
				auto& hp = next->snapshot.entities[target].health;
				hp -= std::min<std::int32_t>(hp, hit.type == Damage::Burst ? 18 : 10);
				if (hit.type == Damage::Bot)
				{
					++block.attacks;
				}
				else if (hit.type == Damage::Burst)
				{
					++block.bursts;
				}
				else
				{
					++block.applied;
				}
			}
		}

		tasks::Resource EntityKey(std::size_t slot) const
		{
			return {3, moved[slot].id, id};
		}

		template <class Submit> void SubmitBotDecisions(std::string_view model, Submit& submit)
		{
			using namespace helix::tasks;
			if (decisions.empty())
			{
				return;
			}
			if (useSectorKeys)
			{
				for (std::size_t sector = 0; sector < blocks.size(); ++sector)
				{
					if (!blocks[sector].bots.empty())
					{
						submit(Serial{Key(sector)}, [this, sector] { Think(sector); });
					}
				}
				return;
			}
			if (model == "meadow_room")
			{
				submit(Room{id},
				       [this]
				       {
					       for (std::size_t start = 0; start < decisions.size(); start += batchSize)
					       {
						       Think(start);
					       }
				       });
				return;
			}

			for (std::size_t start = 0; start < decisions.size(); start += batchSize)
			{
				auto mode = model == "meadow_graph" ? Execution(Serial{Resource{2, start, id}})
				                                    : Execution(Parallel{});
				submit(std::move(mode), [this, start] { Think(start); });
			}
		}

		void RunRoomActions()
		{
			for (std::size_t i = 0; i < blocks.size(); ++i)
			{
				MoveBlock(i);
			}
			for (std::size_t i = 0; i < blocks.size(); ++i)
			{
				HitBlock(i);
			}
		}

		template <class Submit> void SubmitMoves(bool useDependencies, Submit& submit)
		{
			using namespace helix::tasks;
			for (std::size_t i = 0; i < blocks.size(); ++i)
			{
				if (blocks[i].moves.empty())
				{
					continue;
				}
				auto mode = useDependencies ? Execution(Serial{Key(i)}) : Execution(Parallel{});
				submit(std::move(mode), [this, i] { MoveBlock(i); });
			}
		}

		template <class Submit> void SubmitHits(bool useDependencies, Submit& submit)
		{
			using namespace helix::tasks;
			for (std::size_t i = 0; i < blocks.size(); ++i)
			{
				if (blocks[i].hits.empty())
				{
					continue;
				}
				auto mode = useDependencies ? Execution(HitKeys(i)) : Execution(Parallel{});
				submit(std::move(mode), [this, i] { HitBlock(i); });
			}
		}

		template <class Submit> void SubmitEntityJobs(Submit& submit)
		{
			for (std::size_t i = 0; i < blocks.size(); ++i)
			{
				if (blocks[i].moves.empty())
				{
					continue;
				}
				submit(tasks::Serial{EntityKey(i)}, [this, i] { MoveBlock(i); });
			}
			for (std::size_t i = 0; i < blocks.size(); ++i)
			{
				std::span<const Hit> pending = blocks[i].hits;
				while (!pending.empty())
				{
					std::size_t n = 1;
					if (pending.front().type == Damage::Burst)
					{
						while (n < pending.size() && pending[n].type == Damage::Burst)
						{
							++n;
						}
					}
					auto action = pending.first(n);
					tasks::Exclusive keys{{EntityKey(i)}};
					for (const auto& hit : action)
					{
						keys.keys.push_back(EntityKey(hit.target));
					}
					submit(std::move(keys), [this, i, action] { HitRange(i, action); });
					pending = pending.subspan(n);
				}
			}
		}

		tasks::Resource Key(std::size_t i) const
		{
			return {1, useSectorKeys ? sectorIds[i] : i, id};
		}

		tasks::Exclusive HitKeys(std::size_t i) const
		{
			tasks::Exclusive keys{{Key(i)}};
			for (const auto& h : blocks[i].hits)
			{
				keys.keys.push_back(Key(BlockIndex(h.source)));
			}
			return keys;
		}
	};

	World::World(std::uint64_t id, bool arena, const config::EngineConfig& config)
	    : _state(std::make_unique<Impl>(id, arena, config))
	{
	}

	World::~World() = default;

	std::uint64_t World::Id() const
	{
		return _state->id;
	}

	bool World::QueueAdd(EntityState e)
	{
		return _state->Push(e);
	}

	bool World::QueueRemove(EntityId id)
	{
		return _state->Push(Remove{id});
	}

	bool World::QueueMove(MoveRequest m)
	{
		return _state->Push(m);
	}

	bool World::QueueAttack(AttackRequest a)
	{
		return _state->Push(a);
	}

	bool World::QueueBurst(EntityId id)
	{
		return _state->Push(Burst{id});
	}

	bool World::QueueRecover(EntityId id)
	{
		return _state->Push(Recover{id});
	}

	Nearby World::Radar(EntityId id) const
	{
		auto view = _state->published.load();
		const auto& entities = view->snapshot.entities;
		const auto index = Locate(entities, id);
		if (index == entities.size())
		{
			return {};
		}
		Nearby data{view->snapshot.tick, view->actions.size(), {}};
		const auto p = entities[index].position;
		auto slots = view->index.Query(entities, p, _state->radius);
		std::erase_if(
		    slots, [&](auto i)
		    { return entities[i].id < ai::First || entities[i].id - ai::First >= data.population; });
		const auto count = std::min<std::size_t>(16, slots.size());
		auto distance = [&](auto i)
		{
			const auto q = entities[i].position;
			return std::hypot(q.x - p.x, q.z - p.z);
		};
		std::partial_sort(slots.begin(), slots.begin() + count, slots.end(),
		                  [&](auto a, auto b)
		                  {
			                  const auto da = distance(a), db = distance(b);
			                  return da == db ? a < b : da < db;
		                  });
		for (std::size_t i = 0; i < count; ++i)
		{
			const auto& e = entities[slots[i]];
			data.bots.push_back({e, static_cast<std::uint32_t>(view->actions[e.id - ai::First])});
		}
		return data;
	}

	std::shared_ptr<const WorldSnapshot> World::Snapshot() const
	{
		auto view = _state->published.load();
		return {view, &view->snapshot};
	}

	std::vector<EntityId> World::VisibleTo(EntityId id) const
	{
		auto view = _state->published.load();
		const auto& entities = view->snapshot.entities;
		std::vector<EntityId> ids;
		auto i = Locate(entities, id);
		if (i < entities.size())
		{
			for (auto j : view->index.Query(entities, entities[i].position, _state->radius))
			{
				if (j != i)
				{
					ids.push_back(entities[j].id);
				}
			}
		}
		return ids;
	}

	Driver::Driver(const config::EngineConfig& c, bool measureLocks)
	    : _model(c.worldExecution), _probeLocks(measureLocks)
	{
		if (_model != "meadow_room" && _model != "meadow_parallel" && _model != "meadow_graph" &&
		    _model != "meadow_locked" && _model != "meadow_sector" && _model != "meadow_resource")
		{
			throw std::invalid_argument("Unknown Meadow model");
		}
		_pool = tasks::CreateScheduler({c.taskWorkers, c.taskWorkers, c.taskMaxPending});
	}

	Result Driver::Tick(std::span<World* const> worlds)
	{
		using namespace helix::tasks;

		struct TickGuard
		{
			std::vector<World::Impl*> states;

			~TickGuard()
			{
				for (auto* state : states)
				{
					state->busy.clear();
				}
			}
		} guard;

		auto& states = guard.states;
		states.reserve(worlds.size());
		for (auto* world : worlds)
		{
			if (!world || world->_state->busy.test_and_set())
			{
				throw std::logic_error("Invalid or overlapping Meadow tick");
			}
			states.push_back(world->_state.get());
		}
		std::size_t capacity = 0;
		for (auto* state : states)
		{
			state->measureLocks = _probeLocks;
			state->lockPlayers = _model == "meadow_locked";
			state->useSectorKeys = _model == "meadow_sector";
			state->useEntityKeys = _model == "meadow_resource";
			state->Prepare();
			capacity += 1 + 2 * state->blocks.size();
		}
		Result result;
		auto start = Clock::now();
		TickJobs jobs;
		jobs.pending.reserve(capacity);
		auto submit = [&](Execution mode, auto work)
		{
			auto future = _pool->TrySubmit(std::move(mode), std::move(work));
			if (!future.valid())
			{
				throw std::runtime_error("Meadow scheduler saturated");
			}
			jobs.pending.push_back(std::move(future));
			++result.jobs;
		};

		const bool hasBots =
		    std::any_of(states.begin(), states.end(), [](auto* state) { return !state->decisions.empty(); });
		if (hasBots)
		{
			for (auto* state : states)
			{
				state->SubmitBotDecisions(_model, submit);
			}
			jobs.Join();
			for (auto* state : states)
			{
				state->RouteBotDecisions(result);
			}
			result.aiUs = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
		}

		if (_model == "meadow_resource")
		{
			for (auto* state : states)
			{
				state->SubmitEntityJobs(submit);
			}
		}
		else if (_model == "meadow_room")
		{
			for (auto* state : states)
			{
				submit(Room{state->id}, [state] { state->RunRoomActions(); });
			}
		}
		else
		{
			const bool useDependencies = _model == "meadow_graph" || _model == "meadow_sector";
			for (auto* state : states)
			{
				state->SubmitMoves(useDependencies, submit);
			}
			if (!useDependencies)
			{
				jobs.Join();
			}
			for (auto* state : states)
			{
				state->SubmitHits(useDependencies, submit);
			}
		}

		jobs.Join();
		result.dispatchUs = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
		for (auto* state : states)
		{
			for (auto& block : state->blocks)
			{
				state->counts.applied += block.applied;
				result.attacks += block.attacks;
				result.bursts += block.bursts;
				result.locks.Merge(block.locks);
				result.targetLocks.Merge(block.targetLocks);
			}
			result.counts.processed += state->counts.processed;
			result.counts.applied += state->counts.applied;
			state->next->index.Build(state->next->snapshot.entities);
		}
		result.counts.rejected = result.counts.processed - result.counts.applied;
		for (auto* state : states)
		{
			state->published.store(std::move(state->next));
		}
		return result;
	}
}
