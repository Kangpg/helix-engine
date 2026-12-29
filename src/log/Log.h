#pragma once

// 로그 수준에 따라 콘솔과 파일에 기록한다.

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
	};

	void Init(const LogConfig& cfg);
	void Write(Level lvl, std::string_view msg);
	[[nodiscard]] Level CurrentLevel() noexcept;
}

#define HLOG(lvl, msg)                                                   \
	do {                                                                 \
		if (static_cast<int>(lvl) >= static_cast<int>(::helix::log::CurrentLevel())) \
			::helix::log::Write((lvl), (msg));                           \
	} while (0)

#define HLOG_DEBUG(msg) HLOG(::helix::log::Level::Debug, msg)
#define HLOG_INFO(msg)  HLOG(::helix::log::Level::Info,  msg)
#define HLOG_WARN(msg)  HLOG(::helix::log::Level::Warn,  msg)
#define HLOG_ERROR(msg) HLOG(::helix::log::Level::Error, msg)
