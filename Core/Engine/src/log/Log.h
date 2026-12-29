#pragma once

#include "helix/log_sink.h"
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>

namespace helix::log
{
	[[nodiscard]] Level ParseLevel(std::string_view s) noexcept;

	struct LogConfig
	{
		Level level = Level::Info;
		bool toStdout = true;
		bool toFile = false;
		std::string file = "helix.log";
		std::size_t maxPending = 4096;
		std::size_t batchSize = 256;
		std::size_t batchBytes = 65536;
		std::uint32_t flushIntervalMs = 0;
	};

	// 서버 로그를 기록한다.
	class ILogger
	{
	public:
		virtual ~ILogger() = default;
		virtual void Write(Level level, std::string_view message) = 0;
	};

	[[nodiscard]] std::shared_ptr<ILogger> CreateLogger(const LogConfig& config);
	[[nodiscard]] std::shared_ptr<ILogger> CreateLogger(const config::EngineConfig& config, const SinkFactories& sinks);
	void Write(const std::shared_ptr<ILogger>& logger, Level level, std::string_view message);
}
