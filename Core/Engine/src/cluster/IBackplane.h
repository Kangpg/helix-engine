#pragma once
#include "../log/Log.h"

#include "helix/types.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace helix::cluster
{
	using NodeId = uint32;

	struct BackplaneConfig
	{
		std::string url;                 // 접속 주소
		NodeId nodeId = 0;               // 현재 노드 번호
		uint32 sessionTtlSec = 30; // 세션 등록 유지 시간
		std::shared_ptr<log::ILogger> logger;
	};

	// 다른 노드에서 보낸 알림을 받는다.
	class IBackplaneSink
	{
	public:
		virtual ~IBackplaneSink() = default;
		// 현재 노드의 세션에 메시지를 전달한다.
		virtual void OnRouted(helix::SessionId target, helix::ByteSpan payload) = 0;
		// 새 데이터 버전을 알린다.
		virtual void OnDataVersion(std::string_view channel, std::uint64_t version) = 0;
	};

	// 서버 노드 사이에서 메시지와 데이터를 공유한다.
	class IBackplane
	{
	public:
		virtual ~IBackplane() = default;

		virtual bool Connect(const BackplaneConfig& cfg, IBackplaneSink& sink) = 0;
		virtual void Disconnect() = 0;

		// 세션이 연결된 노드를 관리한다.
		virtual void RegisterSession(helix::SessionId sid) = 0;
		virtual void UnregisterSession(helix::SessionId sid) = 0;
		[[nodiscard]] virtual std::optional<NodeId> Locate(helix::SessionId sid) = 0;
		virtual void Heartbeat() = 0;                                  // 세션의 등록 시간을 갱신한다.

		// 대상 세션이 있는 노드로 메시지를 보낸다.
		virtual bool RouteToSession(helix::SessionId target, helix::ByteSpan payload) = 0;

		// 모든 노드에 새 데이터 버전을 알린다.
		virtual void PublishDataVersion(std::string_view channel, std::uint64_t version) = 0;

		// 노드 간에 공유하는 값을 저장하고 조회한다.
		virtual bool KvSet(std::string_view key, std::string_view value, std::uint32_t ttlSec) = 0;
		[[nodiscard]] virtual std::optional<std::string> KvGet(std::string_view key) = 0;
	};
}
