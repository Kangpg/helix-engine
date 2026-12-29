// =============================================================================
// Helix public SDK — Server
//
// 사용 예시:
//
//   // IServerApp 인터페이스를 상속받은 서버 구현체를 unique ptr 로 Server 에 넘기고 코어 내부에서 수명을 관리한다.
//   class GameServer : public helix::IServerApp {
//     void OnMessage(helix::Session& s, helix::ByteSpan m) override { s.Send(m); }
//   };
//
//   int main() {
//     helix::Server server;
//     return server.Run(std::make_unique<GameServer>());
//   }
//
// 구현은 pimpl 뒤에 숨긴다.
// =============================================================================

#pragma once

#include "types.h"
#include "engine_config.h"
#include "log_sink.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace helix
{
	class Session;
	class IServerApp;

	using ServerAppPtr = std::unique_ptr<IServerApp>;

	// 서버를 시작하고 종료한다.
	class Server
	{
	public:
		// 실행 파일 옆의 config/helix_setup.toml을 읽는다.
		Server();
		explicit Server(const log::SinkFactories& sinks);

		// 지정한 파일에서 서버 설정을 읽는다.
		[[nodiscard]] static Server LoadConfig(std::string_view configPath = "./config/helix.toml",
		                                       const log::SinkFactories& sinks = {});

		// 서버 로그 큐에 기록을 보낸다.
		void Log(log::Level level, std::string_view message) const;

		// 서버가 읽은 설정을 반환한다.
		[[nodiscard]] const config::EngineConfig* GetConfig() const noexcept;

		Server(Server&&) noexcept;
		Server& operator=(Server&&) noexcept;
		Server(const Server&) = delete;
		Server& operator=(const Server&) = delete;
		~Server();

		// 앱을 실행하고 서버가 종료될 때까지 기다린다.
		int Run(ServerAppPtr app);

		// 서버 종료를 요청한다.
		void Stop();

		// ID로 연결된 세션을 찾는다.
		[[nodiscard]] Session* FindSession(SessionId id) noexcept;

		// 연결된 세션 수를 반환한다.
		[[nodiscard]] std::size_t SessionCount() const noexcept;

		// 대상 세션에 메시지를 보낸다.
		Status RouteToSession(SessionId target, ByteSpan message);

		// 모든 노드에 데이터 버전을 알린다.
		void PublishDataVersion(std::string_view channel, std::uint64_t version);

		// 클러스터에 값을 저장한다.
		bool ClusterKvSet(std::string_view key, std::string_view value, std::uint32_t ttlSec = 0);

		// 클러스터에 저장된 값을 조회한다.
		[[nodiscard]] std::optional<std::string> ClusterKvGet(std::string_view key);

	private:
		Server(std::optional<std::string_view> configPath, const log::SinkFactories& sinks);
		struct Impl;
		std::unique_ptr<Impl> _impl;
	};
}
