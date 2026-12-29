#pragma once
#include "movement_policy.h"
#include "combat_rules.h"
#include "visibility_policy.h"
#include <memory>
#include <optional>

namespace helix::mmo
{
	struct WorldBehaviors
	{
		std::shared_ptr<const IMovementPolicy> movement;
		std::shared_ptr<const ICombatRules> combat;
		std::shared_ptr<const IVisibilityPolicy> visibility;
	};

	// 대기 중인 명령을 틱마다 월드에 반영한다.
	class WorldInstance final
	{
	public:
		WorldInstance(std::uint64_t id, WorldLimits limits, WorldBehaviors behaviors);
		~WorldInstance();
		WorldInstance(const WorldInstance&) = delete;
		WorldInstance& operator=(const WorldInstance&) = delete;

		[[nodiscard]] std::uint64_t Id() const noexcept;
		bool QueueAdd(EntityState entity);
		bool QueueRemove(EntityId entity);
		bool QueueMove(MoveRequest request);
		bool QueueAttack(AttackRequest request);
		void ReplaceMovement(std::shared_ptr<const IMovementPolicy> policy);
		void ReplaceCombat(std::shared_ptr<const ICombatRules> rules);
		void ReplaceVisibility(std::shared_ptr<const IVisibilityPolicy> policy);
		// 이번 틱이 시작된 뒤 들어온 요청은 다음 틱에 처리한다.
		TickResult Tick();
		[[nodiscard]] std::shared_ptr<const WorldSnapshot> Snapshot() const;
		[[nodiscard]] std::optional<EntityState> Find(EntityId id) const;
		[[nodiscard]] std::vector<EntityId> VisibleTo(EntityId observer) const;

	private:
		struct Impl;
		std::unique_ptr<Impl> _impl;
	};
}
