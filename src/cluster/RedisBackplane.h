#pragma once

// Redis로 서버 간 메시지와 세션 정보를 공유한다.

#include "IBackplane.h"
#include "RespClient.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>

namespace helix::cluster
{
	class RedisBackplane final : public IBackplane
	{
	public:
		RedisBackplane() = default;
		~RedisBackplane() override;

		bool Connect(const BackplaneConfig& cfg, IBackplaneSink& sink) override;
		void Disconnect() override;

		void RegisterSession(helix::SessionId sid) override;
		void UnregisterSession(helix::SessionId sid) override;
		[[nodiscard]] std::optional<NodeId> Locate(helix::SessionId sid) override;
		void Heartbeat() override;

		bool RouteToSession(helix::SessionId target, helix::ByteSpan payload) override;
		void PublishDataVersion(std::string_view channel, std::uint64_t version) override;

		bool KvSet(std::string_view key, std::string_view value, std::uint32_t ttlSec) override;
		[[nodiscard]] std::optional<std::string> KvGet(std::string_view key) override;

	private:
		void SubscribeLoop();              // 구독이 끊기면 다시 연결한다.
		bool OpenSubscriber();             // 구독할 채널에 연결한다.
		void Dispatch(const std::string& channel, const std::string& payload);
		bool EnsureCmd();                  // 명령 전송에 필요한 연결을 확인한다.
		[[nodiscard]] std::optional<NodeId> GetNodeLocked(helix::SessionId sid); // 세션이 속한 노드를 찾는다.

		[[nodiscard]] std::string SessKey(helix::SessionId sid) const;

		BackplaneConfig _cfg;
		IBackplaneSink* _sink = nullptr;

		std::string _host = "127.0.0.1";
		std::uint16_t _port = 6379;
		int _db = 0;

		std::string _routeChannel;   // 메시지 전달 채널
		std::string _dataChannel;    // 데이터 버전 알림 채널

		RespConn _cmd;
		std::mutex _cmdMx;

		RespConn _sub;               // 구독 전용 연결
		std::thread _subThread;
		std::atomic<bool> _running{ false };

		std::mutex _localMx;
		std::unordered_set<helix::SessionId> _local; // 등록을 갱신할 세션
	};
}
