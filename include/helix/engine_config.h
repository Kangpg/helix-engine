#pragma once

// 서버 실행에 필요한 설정을 모은다.

#include <cstdint>
#include <iosfwd>
#include <optional>
#include <string>
#include <unordered_map>

namespace helix::config
{
	struct EngineConfig
	{
		// 네트워크 연결
		std::string ip = "0.0.0.0";
		std::uint16_t port = 5000;
		std::string transport = "tcp";
		std::string backend = "auto";
		std::uint32_t maxConnections = 10000;
		std::uint32_t backlog = 128;
		std::uint32_t ioThreads = 0;          // 0이면 논리 프로세서 수에 맞춘다.
		std::uint32_t concurrentAccepts = 16;
		// Windows RIO 버퍼
		std::uint32_t rioBufferSize = 16384;
		std::uint32_t rioCompletionQueueSize = 32768;

		// 송수신 버퍼와 메시지 길이
		std::uint32_t recvBufSize = 8192;
		std::uint32_t maxSendQueue = 1024;
		std::uint32_t frameHeaderSize = 4;
		bool frameBigEndian = true;
		std::uint32_t maxMessageSize = 1u << 20;

		// 로그 출력
		std::string logLevel = "info";
		std::string logSink = "stdout";
		std::string logFile = "helix.log";

		// 서버 종료
		std::uint32_t drainTimeoutMs = 5000;  // 종료 지연을 확인하는 기준 시간

		// 서버 간 연결
		bool clusterEnabled = false;
		std::string clusterBackend = "redis";
		std::string clusterUrl = "redis://127.0.0.1:6379/0";
		std::uint32_t nodeId = 0;                              // 서버 식별자
		std::uint32_t sessionTtlSec = 30;                     // 세션 등록 유지 시간
		std::uint32_t heartbeatMs = 10000;                    // 세션 등록 갱신 주기

		// 월드 실행
		std::uint32_t worldMaxEntities = 10000;
		std::uint32_t worldMaxPendingCommands = 4096;
		std::uint32_t worldMaxCommandsPerTick = 1024;
		std::uint32_t worldTickMs = 50;
		std::string worldExecution = "sequential"; // 월드 실행 방식
		std::uint32_t worldWorkerThreads = 4;
		std::uint32_t worldBatchSize = 128;
		double worldCellSize = 16.0;
		double worldVisibilityRadius = 50.0;
		std::uint32_t worldMaxHitsPerTick = 65536;
		// 서버 간 요청과 이벤트 전달
		std::string serviceRpcListen = "127.0.0.1:7000";
		std::string serviceRpcTarget = "127.0.0.1:7000";
		std::uint32_t serviceDeadlineMs = 10000;
		std::uint32_t serviceMaxPending = 1024;
		std::uint32_t serviceMaxMessageBytes = 65536;
		std::string kafkaBrokers = "127.0.0.1:9092";
		std::string kafkaTopic = "helix.events";
		std::string kafkaClientId = "helix";
		std::string kafkaConsumerGroup = "helix.sample";
		std::uint32_t kafkaDeliveryTimeoutMs = 5000;
		std::uint32_t kafkaShutdownTimeoutMs = 5000;
		std::uint32_t kafkaPollIntervalMs = 10;
		// 패킷 직렬화
		std::string protocolSerializer = "protobuf";

		// 작업 스케줄러
		std::uint32_t taskWorkers = 4;
		std::uint32_t taskRoomThreads = 0;
		std::uint32_t taskMaxPending = 4096;
		std::uint32_t meadowBots = 0; // 월드당 봇 수
	};

	class ConfigLoader
	{
	public:
		// 실행 파일 옆에서 config/helix_setup.toml을 읽는다.
		[[nodiscard]] std::optional<EngineConfig> LoadSetup();

		// 파일에 환경변수 값을 반영한 뒤 설정을 검증한다.
		[[nodiscard]] std::optional<EngineConfig> Load(const std::string& path);

		[[nodiscard]] const std::string& GetError() const noexcept { return _error; }

	private:
		std::optional<EngineConfig> Parse(std::ifstream& in);
		// 환경변수와 파일에서 값을 찾고 없으면 기본값을 쓴다.
		[[nodiscard]] std::string Value(const std::string& section,
		                                const std::string& key,
		                                const std::string& def) const;

		std::unordered_map<std::string, std::string> _kv;
		std::string _error;
	};
}
