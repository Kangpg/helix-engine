#pragma once

#include <helix/log_sink.h>

namespace helix::services
{
	// 서버 설정으로 카프카 로그 출력을 만든다.
	[[nodiscard]] std::unique_ptr<log::ILogSink> CreateKafkaLogSink(const config::EngineConfig& config);
}
