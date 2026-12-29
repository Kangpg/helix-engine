#pragma once

#include "types.h"

namespace helix
{
	class Session;
	class Server;

	// 사용자가 서버 이벤트를 처리하는 인터페이스다.
	class IServerApp
	{
	public:
		virtual ~IServerApp() = default;

		// 서버가 시작되면 호출된다.
		virtual void OnStart(Server& /*server*/) {}

		// 새 연결을 처리한다.
		virtual void OnConnect(Session& /*session*/) {}

		// 수신한 메시지를 처리한다.
		virtual void OnMessage(Session& session, ByteSpan message) = 0;

		// 연결 종료를 처리한다.
		virtual void OnDisconnect(Session& /*session*/, SessionCloseReason /*reason*/) {}

		// 새 데이터 버전을 전달받는다.
		virtual void OnDataVersion(std::string_view /*channel*/, std::uint64_t /*version*/) {}

		// 서버 종료 시 앱을 정리한다.
		virtual void OnStop() {}

	protected:
		IServerApp() = default;
	};
}
