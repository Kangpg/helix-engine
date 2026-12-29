#pragma once
#include "../src/SpatialIndex.h"

namespace helix::meadow::ai
{
	using namespace helix::mmo;
	inline constexpr EntityId First = 1ull << 60;
	enum class Action : std::uint32_t { Patrol, Chase, Attack, Recover, Down, Ready };
	struct Intent
	{
		Position destination{};
		EntityId target = 0;
		Action action = Action::Patrol;
		std::size_t candidates = 0;
	};
	inline Position Home(std::size_t i, std::size_t count)
	{
		const auto side = static_cast<std::size_t>(std::ceil(std::sqrt(double(count))));
		return { (double(i % side) - double(side-1)*.5)*4.0, 0, (double(i / side) - double(side-1)*.5)*4.0 };
	}

	// Every read is from the prior published frame. Sorted IDs break distance ties.
	inline Intent Think(const WorldSnapshot& view, const detail::SpatialIndex& grid,
		const EntityState& self, std::size_t total, bool arena, double sight)
	{
		auto p = self.position;
		const auto i = self.id - First;
		const auto time = view.tick + i;
		if (self.health <= 0) { return { Home(i,total), 0, Action::Down }; }
		if (self.health <= 35 && time % 11 == 0) { return {p, 0, Action::Recover}; }
		EntityId target = 0;
		double best = std::numeric_limits<double>::max();
		const auto near = grid.Query(view.entities, p, std::min(sight, 12.0));
		Position goal{};
		// NPCs duel the opposite faction. Clients can observe without being farmed.
		for (auto slot : near)
		{
			const auto& e = view.entities[slot];
			if (!arena || e.id < First || e.health <= 0 || ((e.id ^ self.id) & 1) == 0) { continue; }
			const double dx = e.position.x-p.x, dz = e.position.z-p.z;
			const auto d = dx*dx + dz*dz;
			if (d < best) { best = d; goal = e.position; target = e.id; }
		}
		if (target && best <= 2.5*2.5)
		{
			if (time % 7 == 0) { return {p, target, Action::Attack, near.size()}; }
			// Orbit while waiting for the next attack window.
			const double phase = double(time%1000)*.09;
			goal = {goal.x+1.65*std::cos(phase), 0, goal.z+1.65*std::sin(phase)};
		}
		if (!target)
		{
			goal = Home(i,total);
			const double phase = double(time%1000)*.055;
			goal.x += 3.5*std::cos(phase);
			goal.z += 3.5*std::sin(phase);
		}
		const double dx = goal.x-p.x, dz = goal.z-p.z;
		const double scale = .24 / std::max(.24,std::hypot(dx,dz));
		p.x += dx*scale; p.z += dz*scale;
		return {p, target, target ? Action::Chase : Action::Patrol, near.size()};
	}
}
