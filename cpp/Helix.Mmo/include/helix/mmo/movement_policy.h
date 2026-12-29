#pragma once
#include "types.h"
#include <optional>

namespace helix::mmo
{
	// 이동 가능 여부와 도착 위치를 결정한다.
	class IMovementPolicy
	{
	public:
		virtual ~IMovementPolicy() = default;
		virtual std::optional<Position> Resolve(const MovementContext& context) const = 0;
	};
}
