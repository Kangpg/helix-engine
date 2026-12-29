#pragma once
#include "../src/SpatialIndex.h"

namespace helix::meadow::ai
{
	using namespace helix::mmo;
	inline constexpr EntityId First = 1ull << 60;
	enum class Action : std::uint32_t
	{
		Patrol,
		Chase,
		Attack,
		Recover,
		Down,
		Ready
	};

	struct Intent
	{
		Position destination{};
		EntityId target = 0;
		Action action = Action::Patrol;
		std::size_t candidates = 0;
	};

	inline Position Home(std::size_t botIndex, std::size_t count)
	{
		const auto side = static_cast<std::size_t>(std::ceil(std::sqrt(double(count))));
		return {(double(botIndex % side) - double(side - 1) * .5) * 4.0, 0,
		        (double(botIndex / side) - double(side - 1) * .5) * 4.0};
	}

	inline Intent Think(const WorldSnapshot& view, const detail::SpatialIndex& grid, const EntityState& self,
	                    std::size_t total, bool arena, double sight)
	{
		auto position = self.position;
		const auto botIndex = self.id - First;
		const auto botTick = view.tick + botIndex;
		if (self.health <= 0)
		{
			return {Home(botIndex, total), 0, Action::Down};
		}
		if (self.health <= 35 && botTick % 11 == 0)
		{
			return {position, 0, Action::Recover};
		}
		EntityId target = 0;
		double nearestDistanceSquared = std::numeric_limits<double>::max();
		const auto nearby = grid.Query(view.entities, position, std::min(sight, 12.0));
		Position goal{};
		for (auto slot : nearby)
		{
			const auto& candidate = view.entities[slot];
			if (!arena || candidate.id < First || candidate.health <= 0 ||
			    ((candidate.id ^ self.id) & 1) == 0)
			{
				continue;
			}
			const double dx = candidate.position.x - position.x, dz = candidate.position.z - position.z;
			const auto distanceSquared = dx * dx + dz * dz;
			if (distanceSquared < nearestDistanceSquared)
			{
				nearestDistanceSquared = distanceSquared;
				goal = candidate.position;
				target = candidate.id;
			}
		}
		if (target && nearestDistanceSquared <= 2.5 * 2.5)
		{
			if (botTick % 7 == 0)
			{
				return {position, target, Action::Attack, nearby.size()};
			}
			const double phase = double(botTick % 1000) * .09;
			goal = {goal.x + 1.65 * std::cos(phase), 0, goal.z + 1.65 * std::sin(phase)};
		}
		if (!target)
		{
			goal = Home(botIndex, total);
			const double phase = double(botTick % 1000) * .055;
			goal.x += 3.5 * std::cos(phase);
			goal.z += 3.5 * std::sin(phase);
		}
		const double dx = goal.x - position.x, dz = goal.z - position.z;
		const double scale = .24 / std::max(.24, std::hypot(dx, dz));
		position.x += dx * scale;
		position.z += dz * scale;
		return {position, target, target ? Action::Chase : Action::Patrol, nearby.size()};
	}
}
