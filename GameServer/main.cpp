#include <helix/helix.h>
#include <memory>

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
	Server server;
	return server.Run(std::make_unique<GameServer>());
}
