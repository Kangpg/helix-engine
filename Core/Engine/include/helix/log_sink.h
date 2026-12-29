#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>

namespace helix::config { struct EngineConfig; }

namespace helix::log
{
	enum class Level : int { Debug, Info, Warn, Error };

	struct Record
	{
		std::uint64_t occurredUnixMs;
		Level level;
		std::string message;
	};

	// 로그 워커가 모은 기록을 출력한다.
	class ILogSink
	{
	public:
		virtual ~ILogSink() = default;
		virtual void Write(std::span<const Record> batch) = 0;
	};

	using SinkFactory = std::function<std::unique_ptr<ILogSink>(const config::EngineConfig&)>;
	using SinkFactories = std::unordered_map<std::string, SinkFactory>;
}
