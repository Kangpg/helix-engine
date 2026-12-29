#include <helix/helix.h>
#include <memory>
#ifdef HELIX_GAME_KAFKA_LOGGING
#include <helix/services/kafka_log_sink.h>
#endif

using namespace helix;

class GameServer final : public IServerApp
{
	void OnMessage(Session& session, ByteSpan message) override
	{
		if (session.Send(message) != Status::Ok) { session.Close(); }
	}
};

int main()
{
#ifdef HELIX_GAME_KAFKA_LOGGING
	Server server(log::SinkFactories{{"kafka", services::CreateKafkaLogSink}});
#else
	Server server;
#endif
	return server.Run(std::make_unique<GameServer>());
}
