#pragma once

#include "../net/INetBackend.h"
#include "../net/Acceptor.h"
#include "../session/SessionManager.h"
#include "../session/ISessionObserver.h"
#include "../proto/FrameCodec.h"
#include "../cluster/IBackplane.h"
#include "../transport/ITransport.h"
#include "helix/types.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

namespace helix { class IServerApp; class Session; }

namespace helix::core
{
	class TransportSession;

	struct ServerCoreConfig
	{
		helix::Endpoint bind{ "0.0.0.0", 5000 };
		net::IoBackendKind backend = net::IoBackendKind::Auto;
		std::uint32_t maxConnections = 10000;
		std::uint32_t backlog = 128;
		std::uint32_t ioThreads = 0;            // 0이면 논리 프로세서 수에 맞춘다.
		int concurrentAccepts = 16;
		std::uint32_t rioBufferSize = 16384;
		std::uint32_t rioCompletionQueueSize = 32768;
		std::uint32_t recvBufSize = 8192;
		std::uint32_t maxSendQueue = 1024;
		std::uint32_t drainTimeoutMs = 5000;   // 종료 대기 기준 시간
		proto::FrameCodec frame{};

		// 서버 간 연결 설정
		helix::TransportType transport = helix::TransportType::Tcp;

		// --- scale-out (Phase 6) ---
		bool clusterEnabled = false;
		std::string clusterBackend = "redis";
		std::string clusterUrl = "redis://127.0.0.1:6379/0";
		std::uint32_t nodeId = 0;
		std::uint32_t sessionTtlSec = 30;
		std::uint32_t heartbeatMs = 10000;
	};

	// 클라이언트 연결과 입출력 워커를 관리한다.
	class ServerCore final
		: public cluster::IBackplaneSink
		, public ISessionObserver
		, public transport::ITransportSink
	{
	public:
		explicit ServerCore(const ServerCoreConfig& cfg);
		~ServerCore() override;

		bool Start(helix::IServerApp* app);   // 연결 수락을 준비하고 워커를 시작한다.
		void Run();                           // 종료 요청을 기다린 뒤 서버 자원을 정리한다.
		void Stop();                          // 서버 종료를 요청한다.

		[[nodiscard]] helix::Session* Find(helix::SessionId id);
		[[nodiscard]] std::size_t SessionCount() const;
		[[nodiscard]] const char* BackendName() const noexcept;

		// 대상 세션이 있는 노드로 메시지를 전달한다.
		helix::Status RouteToSession(helix::SessionId target, helix::ByteSpan message);
		void PublishDataVersion(std::string_view channel, std::uint64_t version);
		bool KvSet(std::string_view key, std::string_view value, std::uint32_t ttlSec);
		[[nodiscard]] std::optional<std::string> KvGet(std::string_view key);

		// 다른 노드가 보낸 메시지와 데이터 버전을 받는다.
		void OnRouted(helix::SessionId target, helix::ByteSpan payload) override;
		void OnDataVersion(std::string_view channel, std::uint64_t version) override;

		// 세션의 연결 상태를 알린다.
		void OnSessionOpened(helix::SessionId id) override;
		void OnSessionClosed(helix::SessionId id) override;

		// --- ITransportSink (KCP/QUIC 경로, 전송 스레드에서 호출) ---
		void OnAccepted(transport::ConnId conn, const helix::Endpoint& remote) override;
		void OnData(transport::ConnId conn, helix::ByteSpan bytes) override;
		void OnClosed(transport::ConnId conn, helix::SessionCloseReason reason) override;

	private:
		void WorkerLoop(std::uint32_t index);
		void HeartbeatLoop();

		ServerCoreConfig _cfg;
		helix::IServerApp* _app = nullptr;
		std::unique_ptr<net::INetBackend> _backend;
		std::unique_ptr<cluster::IBackplane> _backplane;
		std::unique_ptr<SessionManager> _sessions;
		std::unique_ptr<net::Acceptor> _acceptor;
		std::vector<std::thread> _workers;
		std::atomic<bool> _running{ false };
		bool _wsaInit = false;

		// 세션 등록을 주기적으로 갱신한다.
		bool _txMode = false;
		std::unique_ptr<transport::ITransport> _transport;
		mutable std::mutex _txMx;
		std::unordered_map<helix::SessionId, std::shared_ptr<TransportSession>> _txSessions;
		std::unordered_map<transport::ConnId, helix::SessionId> _connToSid;
		std::atomic<std::uint64_t> _txSeq{ 1 };

		// heartbeat(디렉터리 TTL 갱신) 전용 스레드.
		std::thread _hbThread;
		std::atomic<bool> _hbRunning{ false };

		// 종료 요청을 대기 중인 스레드에 알린다.
		std::mutex _stopMx;
		std::condition_variable _stopCv;
		bool _stopRequested = false;
	};
}
