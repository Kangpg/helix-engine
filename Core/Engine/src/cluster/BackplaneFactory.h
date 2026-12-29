#pragma once

// 설정에 맞는 서버 간 통신 객체를 만든다.

#include "IBackplane.h"

#include <memory>

namespace helix::cluster
{
	enum class BackplaneKind : uint8
	{
		None = 0,

		Redis,
	};

	[[nodiscard]] BackplaneKind ParseBackplaneKind(std::string_view s) noexcept;

	[[nodiscard]] std::unique_ptr<IBackplane> CreateBackplane(BackplaneKind kind);
}
