#pragma once

#include "INetBackend.h"

#include <memory>

namespace helix::net
{
	// 운영체제와 설정에 맞는 입출력 백엔드를 만든다.
	std::unique_ptr<INetBackend> CreateNetBackend(const BackendConfig& cfg);
}
