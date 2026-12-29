#pragma once
#include "types.h"

namespace helix::mmo
{
	// 월드의 스냅샷에서 보이는 대상을 찾는다.
	class IVisibilityPolicy
	{
	public:
		virtual ~IVisibilityPolicy() = default;
		virtual std::vector<EntityId> Select(EntityId observer, std::span<const EntityState> entities) const = 0;
	};
}
