#pragma once

#include <helix/engine_config.h>

namespace helix::testing
{
	struct TestConfig
	{
		config::EngineConfig engine;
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
		std::uint32_t dbWorkers = 2;
		std::uint32_t dbMaxPending = 1024;
		std::uint32_t meadowBots = 0; // 월드당 봇 수
	};

	class TestConfigLoader
	{
	public:
		[[nodiscard]] std::optional<TestConfig> Load(const std::string& path);
		[[nodiscard]] std::optional<TestConfig> Read(const config::EngineConfig& engine);
		[[nodiscard]] const std::string& GetError() const noexcept { return _error; }

	private:
		std::string _error;
	};
}
