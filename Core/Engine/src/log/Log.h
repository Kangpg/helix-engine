#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>

namespace helix::log
{
	enum class Level : int { Debug = 0, Info = 1, Warn = 2, Error = 3 };

	[[nodiscard]] Level ParseLevel(std::string_view s) noexcept;

	struct LogConfig
	{
		Level level = Level::Info;
		bool toStdout = true;
		bool toFile = false;
		std::string file = "helix.log";
		std::size_t maxPending = 4096;
	};

	// 서버 로그를 기록한다.
	class ILogger
	{
	public:
		virtual ~ILogger() = default;
		virtual void Write(Level level, std::string_view message) = 0;
	};

	[[nodiscard]] std::shared_ptr<ILogger> CreateLogger(const LogConfig& config);
	void Write(const std::shared_ptr<ILogger>& logger, Level level, std::string_view message);
}
