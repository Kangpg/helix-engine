#pragma once

// 세션을 생성하고 연결된 세션을 관리한다.

#include "helix/types.h"
#include "../net/INetBackend.h"
#include "../proto/FrameCodec.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <unordered_map>

namespace helix { class IServerApp; }

namespace helix::core
{
	class Session;
	class ISessionObserver;

	struct SessionFactoryConfig
	{
		std::uint32_t recvBufSize = 8192;
		std::uint32_t maxSendQueue = 1024;
		proto::FrameCodec frame{};
	};

	class SessionManager
	{
	public:
		// 노드 번호로 서버별 세션 ID를 구분한다.
		// 세션의 생성과 해제를 알린다.
		SessionManager(net::INetBackend& backend, std::uint32_t maxConnections,
		               const SessionFactoryConfig& factory, helix::IServerApp* app,
		               std::uint32_t nodeId = 0, ISessionObserver* observer = nullptr);
		~SessionManager();

		// 수락한 연결에 세션을 만든다.
		[[nodiscard]] Session* Create(net::NativeHandle sock, const helix::Endpoint& remote);

		[[nodiscard]] Session* Find(helix::SessionId id);

		// 세션이 해제될 때 목록에서 제거한다.
		void Remove(helix::SessionId id);

		[[nodiscard]] std::size_t Count() const;

		void CloseAll();

	private:
		net::INetBackend& _backend;
		std::uint32_t _maxConnections;
		SessionFactoryConfig _factory;
		helix::IServerApp* _app;
		std::uint32_t _nodeId;
		ISessionObserver* _observer;

		std::atomic<std::uint64_t> _nextSeq{ 1 };
		mutable std::mutex _lock;
		std::unordered_map<helix::SessionId, Session*> _sessions;
	};
}
