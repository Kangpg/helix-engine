#pragma once
#include "helix/engine_config.h"
#include "helix/mmo/types.h"
#include "helix/tasks/scheduler.h"
#include <chrono>
#include <memory>

namespace helix::meadow
{
	using namespace helix::mmo;
	using Clock = std::chrono::steady_clock;
	struct BotInfo { EntityState state; std::uint32_t action; };
	struct Nearby { std::uint64_t tick = 0; std::size_t population = 0; std::vector<BotInfo> bots; };
	// Loopback benchmark targets are outside the session and AI ID ranges.
	inline constexpr EntityId RaidFirst = 1u << 28;
	inline constexpr std::size_t RaidTargets = 64;
	inline constexpr std::int32_t RaidHealth = 100000000;
	struct LockStats
	{
		std::uint64_t attempts = 0, misses = 0, waitNs = 0;
		void Merge(const LockStats& other)
		{
			attempts += other.attempts;
			misses += other.misses;
			waitNs += other.waitNs;
		}
	};
	struct Result
	{
		TickResult counts;
		double dispatchUs = 0;
		std::size_t jobs = 0;
		std::size_t thoughts = 0, candidates = 0, attacks = 0, recovers = 0, bursts = 0, revives = 0;
		double aiUs = 0;
		LockStats locks, targetLocks;
	};

	// Single tick coordinator, bounded concurrent producers and immutable readers.
	class World final
	{
	public:
		World(std::uint64_t id, bool arena, const config::EngineConfig& config);
		~World();
		std::uint64_t Id() const;
		bool QueueAdd(EntityState);
		bool QueueRemove(EntityId);
		bool QueueMove(MoveRequest);
		bool QueueAttack(AttackRequest);
		bool QueueBurst(EntityId);
		bool QueueRecover(EntityId);
		Nearby Radar(EntityId) const;
		std::shared_ptr<const WorldSnapshot> Snapshot() const;
		std::vector<EntityId> VisibleTo(EntityId) const;
	private:
		friend class Driver;
		struct Impl;
		std::unique_ptr<Impl> _state;
	};

	class Driver final
	{
	public:
		explicit Driver(const config::EngineConfig& config, bool probeLocks = false);
		Result Tick(std::span<World* const> worlds);
	private:
		std::string _model;
		bool _probeLocks;
		std::unique_ptr<tasks::IScheduler> _pool;
	};
}
