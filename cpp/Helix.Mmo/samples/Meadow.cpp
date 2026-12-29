#include "Meadow.h"
#include "MeadowAI.h"
#include <atomic>
#include <map>
#include <mutex>
#include <stdexcept>
#include <variant>
#include <unordered_map>

namespace helix::meadow
{
	namespace
	{
		struct Remove { EntityId id; };
		struct Burst { EntityId id; };
		struct Recover { EntityId id; };
		using Command = std::variant<EntityState, Remove, MoveRequest, AttackRequest, Burst, Recover>;
		struct View
		{
			WorldSnapshot snapshot;
			std::vector<ai::Action> actions;
			detail::SpatialIndex index;
			explicit View(double size) : index(size) {}
		};
		struct Move { std::size_t slot; Position destination; };
		enum class Damage { Basic, Bot, Burst };
		struct Hit { std::size_t source, target; Damage type = Damage::Basic; };
		struct Block
		{
			std::vector<std::size_t> bots;
			std::vector<Move> moves;
			std::vector<Hit> hits;
			std::size_t applied = 0, attacks = 0, bursts = 0;
			LockStats locks, targetLocks;
		};

		std::size_t Locate(std::span<const EntityState> entities, EntityId id)
		{
			auto it = std::lower_bound(entities.begin(), entities.end(), id, [](const auto& e, auto value) { return e.id < value; });
			return it != entities.end() && it->id == id ? it - entities.begin() : entities.size();
		}

		// Always join accepted callbacks, including when submission or a handler fails.
		struct Jobs
		{
			std::vector<std::future<void>> pending;
			~Jobs() { for (auto& f : pending) { if (f.valid()) { f.wait(); } } }
			void Join()
			{
				for (auto& f : pending) { f.get(); }
				pending.clear();
			}
		};
	}

	struct World::Impl
	{
		const std::uint64_t id;
		const bool arena;
		const std::size_t grain;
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
		std::size_t budget;
		std::size_t planned = 0;

		Impl(std::uint64_t world, bool combat, const config::EngineConfig& c)
			: id(world), arena(combat), grain(c.worldBatchSize), cell(c.worldCellSize), radius(c.worldVisibilityRadius),
			limits{ c.worldMaxEntities, c.worldMaxPendingCommands, c.worldMaxCommandsPerTick }, published(std::make_shared<View>(cell)), decisions(c.meadowBots), budget(c.worldMaxHitsPerTick)
		{
			if (!id || !grain || !limits.maxCommandsPerTick || !limits.maxPendingCommands || !limits.maxEntities ||
				!std::isfinite(cell) || cell <= 0 || !std::isfinite(radius) || radius < 0)
				{ throw std::invalid_argument("Invalid Meadow world"); }
			if (c.meadowBots >= limits.maxEntities) { throw std::invalid_argument("Bot limit"); }
			auto initial = std::make_shared<View>(cell);
			initial->actions.resize(decisions.size());
			for (std::size_t i = 0; i < decisions.size(); ++i)
				{ initial->snapshot.entities.push_back({ai::First+i, ai::Home(i,decisions.size()), 100}); }
			initial->index.Build(initial->snapshot.entities);
			published.store(initial);
		}
		bool Push(Command cmd)
		{
			std::lock_guard lock(inputLock);
			if (input.size() >= limits.maxPendingCommands) { return false; }
			input.push_back(cmd);
			return true;
		}

		// Rebuild only at a membership boundary. No table mutation while jobs run.
		struct LockedSlot { std::size_t slot; std::mutex mutex; };
		std::unordered_map<EntityId, LockedSlot> players;
		bool locked = false, spatial = false, byEntity = false, probeLocks = false;
		std::vector<std::size_t> owner;
		std::vector<std::uint64_t> sectorIds;

		std::size_t Group(std::size_t slot) const { return byEntity ? slot : (spatial ? owner[slot] : slot/grain); }
		Block& DamageBatch(std::size_t source, std::size_t target)
		{
			// Keep actions from the same sender together for both ID-based models.
			return blocks[Group((locked || byEntity) ? source : target)];
		}

		void Partition(bool changed)
		{
			if (byEntity)
			{
				// Slots only stage commands. Dependencies always use stable IDs.
				blocks.resize(moved.size());
				return;
			}
			if (locked && (changed || players.size() != moved.size()))
			{
				players.clear();
				players.reserve(moved.size());
				for (std::size_t i=0; i<moved.size(); ++i) { players[moved[i].id].slot = i; }
			}
			if (!spatial)
			{
				blocks.resize(moved.size() / grain + (moved.size() % grain != 0));
				return;
			}
			// Freeze ownership for this tick. The published index exposes crossings next tick.
			std::unordered_map<std::uint64_t,std::size_t> groups;
			sectorIds.clear();
			owner.resize(moved.size());
			auto coord = [this](double v) { return static_cast<std::uint32_t>(static_cast<std::int32_t>(std::floor(v/cell))); };
			for (std::size_t i=0; i<moved.size(); ++i)
			{
				const auto p = moved[i].position;
				const auto key = (std::uint64_t(coord(p.x)) << 32) | coord(p.z);
				auto [it, inserted] = groups.emplace(key, groups.size());
				if (inserted) { sectorIds.push_back(key); }
				owner[i] = it->second;
			}
			blocks.resize(groups.size());
			for (auto& b : blocks) { b.bots.clear(); }
			for (std::size_t i=0; i<decisions.size(); ++i)
				{ blocks[owner[moved.size()-decisions.size()+i]].bots.push_back(i); }
		}

		void Prepare()
		{
			std::vector<Command> batch;
			{
				std::lock_guard lock(inputLock);
				auto n = std::min(input.size(), limits.maxCommandsPerTick);
				batch.assign(input.begin(), input.begin() + n);
				input.erase(input.begin(), input.begin() + n);
			}
			counts = { batch.size(), 0, 0 };
			prior = published.load();
			const auto& previous = prior;
			planned = 0;
			moved = previous->snapshot.entities;
			next = std::make_shared<View>(cell);
			next->snapshot.tick = previous->snapshot.tick + 1;
			const bool changed = std::any_of(batch.begin(), batch.end(), [](const auto& c) { return c.index() < 2; });
			if (changed)
			{
				std::map<EntityId, EntityState> entities;
				for (auto& e : moved) { entities.emplace(e.id, e); }
				for (auto& cmd : batch)
				{
					if (auto* e = std::get_if<EntityState>(&cmd))
					{
						if (e->id && (decisions.empty() || e->id < ai::First) && e->health > 0 && next->index.CanIndex(e->position) && entities.size() < limits.maxEntities)
							{ counts.applied += entities.emplace(e->id, *e).second; }
					}
					else if (auto* r = std::get_if<Remove>(&cmd)) { if (decisions.empty() || r->id < ai::First) { counts.applied += entities.erase(r->id); } }
				}
				moved.clear();
				for (auto& [key, e] : entities) { moved.push_back(e); }
			}
			next->snapshot.entities = moved;
			Partition(changed);
			for (auto& b : blocks) { b.moves.clear(); b.hits.clear(); b.applied = b.attacks = b.bursts = 0; b.locks = {}; b.targetLocks = {}; }
			next->actions.resize(decisions.size());
			std::vector<bool> usedBurst, usedRecover;
			for (auto& cmd : batch)
			{
				if (auto* m = std::get_if<MoveRequest>(&cmd))
				{
					auto slot = Locate(moved, m->entity);
					if (slot < moved.size()) { blocks[Group(slot)].moves.push_back({ slot, m->destination }); }
				}
				else if (auto* a = std::get_if<AttackRequest>(&cmd))
				{
					auto from = Locate(moved, a->attacker), to = Locate(moved, a->target);
					if (from < moved.size() && to < moved.size() && planned < budget)
						{ DamageBatch(from,to).hits.push_back({ from, to }); ++planned; }
				}
				else if (auto* heal = std::get_if<Recover>(&cmd))
				{
					auto slot = Locate(moved, heal->id);
					if (slot == moved.size() || moved[slot].health <= 0 || moved[slot].health >= 100) { continue; }
					if (usedRecover.empty()) { usedRecover.resize(moved.size()); }
					if (usedRecover[slot]) { continue; }
					usedRecover[slot] = true;
					moved[slot].health = std::min(100, moved[slot].health+15);
					next->snapshot.entities[slot].health = moved[slot].health;
					++counts.applied;
				}
				else if (auto* cast = std::get_if<Burst>(&cmd))
				{
					// Lock targets on the previous snapshot. An accepted cast may miss after movement.
					auto source = Locate(moved, cast->id);
					if (!arena || source == moved.size() || moved[source].health <= 0 || decisions.empty()) { continue; }
					if (usedBurst.empty()) { usedBurst.resize(moved.size()); }
					if (usedBurst[source]) { continue; }
					usedBurst[source] = true;
					auto& states = previous->snapshot.entities;
					std::vector<std::size_t> picks;
					for (auto slot : previous->index.Query(states, moved[source].position, std::min(9., radius)))
					{
						if (states[slot].id < ai::First || states[slot].health <= 0) { continue; }
						picks.push_back(Locate(moved, states[slot].id));
						if (picks.size() == 6) { break; }
					}
					if (picks.empty() || picks.size() > budget-planned) { continue; }
					for (auto to : picks) { DamageBatch(source,to).hits.push_back({source, to, Damage::Burst}); }
					planned += picks.size();
					++counts.applied;
				}
			}
			if (decisions.empty()) { prior.reset(); }
		}
		void Think(std::size_t start)
		{
			const auto& states = prior->snapshot.entities;
			auto think = [&](std::size_t i)
			{
				const auto& actor = states[states.size()-decisions.size()+i];
				decisions[i] = ai::Think(prior->snapshot, prior->index, actor, decisions.size(), arena, radius);
			};
			if (spatial) { for (auto i : blocks[start].bots) { think(i); } }
			else { for (auto i=start; i<std::min(start+grain,decisions.size()); ++i) { think(i); } }
		}
		void Route(Result& result)
		{
			// Merge by stable bot index, never by worker completion order.
			for (std::size_t i = 0; i < decisions.size(); ++i)
			{
				const auto slot = moved.size()-decisions.size()+i;
				auto& e = moved[slot];
				auto& intent = decisions[i];
				next->actions[i] = intent.action;
				++result.thoughts;
				result.candidates += intent.candidates;
				if (intent.action == ai::Action::Down)
				{
					if ((next->snapshot.tick+i)%20 == 0)
					{
						e.position = intent.destination; e.health = 100;
						next->snapshot.entities[slot] = e;
						next->actions[i] = ai::Action::Patrol;
						++result.revives;
					}
					continue;
				}
				if (intent.action == ai::Action::Recover)
				{
					e.health = std::min(100,e.health+20);
					next->snapshot.entities[slot].health = e.health;
					++result.recovers;
				}
				else if (intent.action == ai::Action::Attack)
				{
					if (planned >= budget) { continue; }
					auto to = moved.size()-decisions.size()+static_cast<std::size_t>(intent.target-ai::First);
					DamageBatch(slot,to).hits.push_back({slot,to,Damage::Bot});
					++planned;
				}
				else { blocks[Group(slot)].moves.push_back({slot,intent.destination}); }
			}
			prior.reset();
		}

		// Each block is single-writer. Count on the worker, reduce after Join.
		std::unique_lock<std::mutex> Acquire(Block& block, LockedSlot& player)
		{
			if (!probeLocks) { return std::unique_lock(player.mutex); }
			std::unique_lock guard(player.mutex, std::defer_lock);
			LockStats one{1,0,0};
			if (!guard.try_lock())
			{
				const auto start = Clock::now();
				guard.lock();
				one.waitNs = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
				one.misses = 1;
			}
			block.locks.Merge(one);
			const auto eid = moved[player.slot].id;
			if (eid >= RaidFirst && eid < RaidFirst + RaidTargets) { block.targetLocks.Merge(one); }
			return guard;
		}

		void MoveBlock(std::size_t i)
		{
			auto& b = blocks[i];
			for (auto& m : b.moves)
			{
				std::unique_lock<std::mutex> guard;
				auto slot = m.slot;
				if (locked)
				{
					auto& player = players.at(moved[slot].id);
					guard = Acquire(b,player);
					slot = player.slot;
				}
				auto& actor = moved[slot];
				if (actor.health <= 0 || !next->index.CanIndex(m.destination)) { continue; }
				actor.position = m.destination;
				next->snapshot.entities[slot].position = actor.position;
				if (decisions.empty() || actor.id < ai::First) { ++b.applied; }
			}
		}
		void HitBlock(std::size_t i) { HitRange(i, blocks[i].hits); }
		void HitRange(std::size_t i, std::span<const Hit> hits)
		{
			// Read post-move, pre-damage state. Target ownership, ID dependencies or locks protect HP.
			auto& b = blocks[i];
			for (const auto& h : hits)
			{
				auto source = h.source, target = h.target;
				std::unique_lock<std::mutex> first, second;
				if (locked)
				{
					auto& a = players.at(moved[source].id);
					auto& victim = players.at(moved[target].id);
					source = a.slot;
					target = victim.slot;
					first = Acquire(b,source <= target ? a : victim);
					if (source != target) { second = Acquire(b,source < target ? victim : a); }
				}
				const auto& from = moved[source];
				const auto& to = moved[target];
				const auto range = h.type == Damage::Bot ? std::min(3., radius) : h.type == Damage::Burst ? std::min(9., radius) : radius;
				if (!arena || from.health <= 0 || to.health <= 0 || !detail::Within(from.position, to.position, range)) { continue; }
				auto& hp = next->snapshot.entities[target].health;
				hp -= std::min<std::int32_t>(hp, h.type == Damage::Burst ? 18 : 10);
				if (h.type == Damage::Bot) { ++b.attacks; }
				else if (h.type == Damage::Burst) { ++b.bursts; }
				else { ++b.applied; }
			}
		}
		tasks::Resource EntityKey(std::size_t slot) const
		{
			// Entity IDs share one namespace for players, AI and raid targets within a world.
			return {3, moved[slot].id, id};
		}

		template<class Submit>
		void SubmitEntityJobs(Submit& submit)
		{
			// Submit all moves before the first attack. No global move barrier.
			for (std::size_t i=0; i<blocks.size(); ++i)
			{
				if (blocks[i].moves.empty()) { continue; }
				submit(tasks::Serial{EntityKey(i)}, [this,i] { MoveBlock(i); });
			}
			for (std::size_t i=0; i<blocks.size(); ++i)
			{
				std::span<const Hit> pending = blocks[i].hits;
				while (!pending.empty())
				{
					// Each normal strike is a job. The one allowed burst per caster
					// contributes consecutive hits and owns all chosen targets together.
					std::size_t n = 1;
					if (pending.front().type == Damage::Burst)
					{
						while (n < pending.size() && pending[n].type == Damage::Burst) { ++n; }
					}
					auto action = pending.first(n);
					tasks::Exclusive keys{{EntityKey(i)}};
					for (const auto& hit : action) { keys.keys.push_back(EntityKey(hit.target)); }
					// The sender key also serializes updates to this sender's counters.
					submit(std::move(keys), [this,i,action] { HitRange(i,action); });
					pending = pending.subspan(n);
				}
			}
		}
		tasks::Resource Key(std::size_t i) const { return { 1, spatial ? sectorIds[i] : i, id }; }
		tasks::Exclusive HitKeys(std::size_t i) const
		{
			tasks::Exclusive keys{{ Key(i) }};
			for (const auto& h : blocks[i].hits) { keys.keys.push_back(Key(Group(h.source))); }
			return keys;
		}
	};

	World::World(std::uint64_t id, bool arena, const config::EngineConfig& config) : _state(std::make_unique<Impl>(id, arena, config)) {}
	World::~World() = default;
	std::uint64_t World::Id() const { return _state->id; }
	bool World::QueueAdd(EntityState e) { return _state->Push(e); }
	bool World::QueueRemove(EntityId id) { return _state->Push(Remove{ id }); }
	bool World::QueueMove(MoveRequest m) { return _state->Push(m); }
	bool World::QueueAttack(AttackRequest a) { return _state->Push(a); }
	bool World::QueueBurst(EntityId id) { return _state->Push(Burst{ id }); }
	bool World::QueueRecover(EntityId id) { return _state->Push(Recover{ id }); }
	Nearby World::Radar(EntityId id) const
	{
		auto view = _state->published.load();
		const auto& entities = view->snapshot.entities;
		const auto index = Locate(entities,id);
		if (index == entities.size()) { return {}; }
		Nearby data{ view->snapshot.tick, view->actions.size(), {} };
		const auto p = entities[index].position;
		auto slots = view->index.Query(entities,p,_state->radius);
		std::erase_if(slots, [&](auto i) { return entities[i].id < ai::First || entities[i].id-ai::First >= data.population; });
		const auto count = std::min<std::size_t>(16,slots.size());
		auto distance = [&](auto i) { const auto q = entities[i].position; return std::hypot(q.x-p.x,q.z-p.z); };
		std::partial_sort(slots.begin(), slots.begin()+count, slots.end(), [&](auto a, auto b) {
			const auto da = distance(a), db = distance(b);
			return da==db ? a<b : da<db;
		});
		for (std::size_t i = 0; i < count; ++i)
		{
			const auto& e = entities[slots[i]];
			data.bots.push_back({e, static_cast<std::uint32_t>(view->actions[e.id-ai::First])});
		}
		return data;
	}
	std::shared_ptr<const WorldSnapshot> World::Snapshot() const
	{
		auto view = _state->published.load();
		return { view, &view->snapshot };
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
				{ if (j != i) { ids.push_back(entities[j].id); } }
		}
		return ids;
	}

	Driver::Driver(const config::EngineConfig& c, bool probeLocks) : _model(c.worldExecution), _probeLocks(probeLocks)
	{
		if (_model != "meadow_room" && _model != "meadow_parallel" && _model != "meadow_graph" &&
			_model != "meadow_locked" && _model != "meadow_sector" && _model != "meadow_resource")
			{ throw std::invalid_argument("Unknown Meadow model"); }
		// Keep the same thread allocation across runs. Only one set of workers receives work.
		_pool = tasks::CreateScheduler({ c.taskWorkers, c.taskWorkers, c.taskMaxPending });
	}

	Result Driver::Tick(std::span<World* const> worlds)
	{
		using namespace helix::tasks;
		struct Guards
		{
			std::vector<World::Impl*> states;
			~Guards() { for (auto* w : states) { w->busy.clear(); } }
		} guard;
		auto& states = guard.states;
		states.reserve(worlds.size());
		for (auto* world : worlds)
		{
			if (!world || world->_state->busy.test_and_set()) { throw std::logic_error("Invalid or overlapping Meadow tick"); }
			states.push_back(world->_state.get());
		}
		std::size_t capacity = 0;
		for (auto* w : states)
		{
			w->probeLocks = _probeLocks;
			w->locked = _model == "meadow_locked";
			w->spatial = _model == "meadow_sector";
			w->byEntity = _model == "meadow_resource";
			w->Prepare();
			capacity += 1 + 2 * w->blocks.size();
		}
		Result result;
		auto start = Clock::now();
		Jobs jobs;
		jobs.pending.reserve(capacity);
		auto submit = [&](Execution mode, auto work)
		{
			auto f = _pool->TrySubmit(std::move(mode), std::move(work));
			if (!f.valid()) { throw std::runtime_error("Meadow scheduler saturated"); }
			jobs.pending.push_back(std::move(f));
			++result.jobs;
		};
		if (std::any_of(states.begin(),states.end(),[](auto* w) { return !w->decisions.empty(); }))
		{
			for (auto* w : states)
			{
				if (w->decisions.empty()) { continue; }
				if (w->spatial)
				{
					for (std::size_t i=0; i<w->blocks.size(); ++i)
					{
						if (!w->blocks[i].bots.empty()) { submit(Serial{w->Key(i)},[w,i] { w->Think(i); }); }
					}
					continue;
				}
				if (_model == "meadow_room")
				{
					submit(Room{w->id},[w] { for (std::size_t i=0; i<w->decisions.size(); i+=w->grain) { w->Think(i); } });
					continue;
				}
				for (std::size_t i=0; i<w->decisions.size(); i+=w->grain)
				{
					submit(_model == "meadow_graph" ? Execution(Serial{ Resource{2,i,w->id} }) : Execution(Parallel{}),
						[w,i] { w->Think(i); });
				}
			}
			jobs.Join();
			for (auto* w : states) { w->Route(result); }
			result.aiUs = std::chrono::duration<double,std::micro>(Clock::now()-start).count();
		}
		if (_model == "meadow_resource")
		{
			for (auto* w : states) { w->SubmitEntityJobs(submit); }
		}
		else if (_model == "meadow_room")
		{
			for (auto* w : states)
			{
				submit(Room{ w->id }, [w]
				{
					for (std::size_t i = 0; i < w->blocks.size(); ++i) { w->MoveBlock(i); }
					for (std::size_t i = 0; i < w->blocks.size(); ++i) { w->HitBlock(i); }
				});
			}
		}
		else
		{
			const bool graph = _model == "meadow_graph" || _model == "meadow_sector";
			for (auto* w : states)
			{
				for (std::size_t i = 0; i < w->blocks.size(); ++i)
				{
					if (w->blocks[i].moves.empty()) { continue; }
					submit(graph ? Execution(Serial{ w->Key(i) }) : Execution(Parallel{}), [w, i] { w->MoveBlock(i); });
				}
			}
			if (!graph) { jobs.Join(); }
			for (auto* w : states)
			{
				for (std::size_t i = 0; i < w->blocks.size(); ++i)
				{
					if (w->blocks[i].hits.empty()) { continue; }
					submit(graph ? Execution(w->HitKeys(i)) : Execution(Parallel{}), [w, i] { w->HitBlock(i); });
				}
			}
		}
		jobs.Join();
		result.dispatchUs = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
		for (auto* w : states)
		{
			for (auto& b : w->blocks)
			{
				w->counts.applied += b.applied;
				result.attacks += b.attacks;
				result.bursts += b.bursts;
				result.locks.Merge(b.locks);
				result.targetLocks.Merge(b.targetLocks);
			}
			result.counts.processed += w->counts.processed;
			result.counts.applied += w->counts.applied;
			w->next->index.Build(w->next->snapshot.entities);
		}
		result.counts.rejected = result.counts.processed - result.counts.applied;
		for (auto* w : states) { w->published.store(std::move(w->next)); }
		return result;
	}
}
