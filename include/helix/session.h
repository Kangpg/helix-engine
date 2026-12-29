#pragma once

// 사용자가 클라이언트 연결을 제어하는 인터페이스다.

#include "types.h"

namespace helix
{
	class Session
	{
	public:
		virtual ~Session() = default;

		[[nodiscard]] virtual SessionId Id() const noexcept = 0;

		// 메시지에 길이를 붙여 순서대로 전송한다.
		virtual Status Send(ByteSpan message) = 0;

		// 연결 종료를 요청한다.
		virtual void Close(SessionCloseReason reason = SessionCloseReason::Kicked) = 0;

		[[nodiscard]] virtual Endpoint Remote() const = 0;

		[[nodiscard]] virtual TransportType Transport() const noexcept = 0;

		// 사용자가 세션에 연결한 데이터를 관리한다.
		virtual void  SetUserData(void* ptr) noexcept = 0;
		[[nodiscard]] virtual void* GetUserData() const noexcept = 0;

	protected:
		Session() = default;
	};
}
