#pragma once

// 세션의 생성과 해제를 알린다.

#include "helix/types.h"

namespace helix::core
{
	class ISessionObserver
	{
	public:
		virtual ~ISessionObserver() = default;

		// 세션이 생성되면 호출된다.
		virtual void OnSessionOpened(helix::SessionId id) = 0;

		// 세션이 해제되면 호출된다.
		virtual void OnSessionClosed(helix::SessionId id) = 0;
	};
}
