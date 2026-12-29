#pragma once

// 서버 실행에 필요한 설정을 모은다.

#include <cstdint>
#include <iosfwd>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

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
		std::uint32_t logMaxPending = 4096;
		std::uint32_t logBatchSize = 256;
		std::uint32_t logBatchBytes = 65536;
		std::uint32_t logFlushIntervalMs = 0;
		std::vector<std::string> logOutputs;

		// 서버 종료
		std::uint32_t drainTimeoutMs = 5000;  // 종료 지연을 확인하는 기준 시간

		// 서버 간 연결
		bool clusterEnabled = false;
		std::string clusterBackend = "redis";
		std::string clusterUrl = "redis://127.0.0.1:6379/0";
		std::uint32_t nodeId = 0;                              // 서버 식별자
		std::uint32_t sessionTtlSec = 30;                     // 세션 등록 유지 시간
		std::uint32_t heartbeatMs = 10000;                    // 세션 등록 갱신 주기

		// 설정 파일과 환경변수에서 값을 찾는다.
		[[nodiscard]] std::string Value(const std::string& section, const std::string& key,
		                                const std::string& fallback) const;

	private:
		friend class ConfigLoader;
		std::unordered_map<std::string, std::string> _kv;
	};

	class ConfigLoader
	{
	public:
		// 앱에서 제공하는 로그 출력을 등록한다.
		void AllowLogSink(const std::string& name) { _extraSinks.push_back(name); }

		// 실행 파일 옆에서 config/helix_setup.toml을 읽는다.
		[[nodiscard]] std::optional<EngineConfig> LoadSetup();

		// 파일에 환경변수 값을 반영한 뒤 설정을 검증한다.
		[[nodiscard]] std::optional<EngineConfig> Load(const std::string& path);

		[[nodiscard]] const std::string& GetError() const noexcept { return _error; }

	private:
		std::optional<EngineConfig> Parse(std::ifstream& in);
		std::vector<std::string> _extraSinks;
		std::string _error;
	};
}
