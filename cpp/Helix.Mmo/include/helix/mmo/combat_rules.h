#pragma once
#include "types.h"
#include <optional>

namespace helix::mmo
{
	// 월드가 적용할 피해량을 계산한다.
	class ICombatRules
	{
	public:
		virtual ~ICombatRules() = default;
		virtual std::optional<std::int32_t> Resolve(const CombatContext& context) const = 0;
	};
}
