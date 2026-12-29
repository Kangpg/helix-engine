#include "TestConfig.h"
#include <helix/helix.h>
#include <iostream>
#include <string_view>
#include <type_traits>
#include <utility>

using namespace helix;

static_assert(
    std::is_same_v<decltype(std::declval<const Server&>().GetConfig()), const config::EngineConfig*>);

int main(int argc, char** argv)
{
	Server server;
	if (argc == 2 && std::string_view(argv[1]) == "--isolation")
	{
		const auto* core = server.GetConfig();
		testing::TestConfigLoader loader;
		return core && !loader.Read(*core) ? 0 : 1;
	}
	if (argc == 2 && std::string_view(argv[1]) == "--invalid")
	{
		if (server.GetConfig())
		{
			return 1;
		}
		return server.Run(nullptr) == static_cast<int>(Status::ConfigError) ? 0 : 1;
	}

	const auto* engine = server.GetConfig();
	if (!engine || engine->transport != "tcp") { return 1; }
	testing::TestConfigLoader loader;
	const auto settings = loader.Read(*engine);
	if (!settings || settings->worldExecution != "meadow_room" || settings->meadowBots != 32 ||
	    settings->taskWorkers != 3)
	{
		std::cerr << "Expected Meadow settings with a worker count override.\n";
		return 1;
	}

	auto defaults = Server::LoadConfig("");
	if (!defaults.GetConfig() || defaults.GetConfig() == engine) { return 1; }
	const auto other = loader.Read(*defaults.GetConfig());
	if (!other || other->worldExecution != "sequential" || other->taskWorkers != 3) { return 1; }
	auto moved = std::move(server);
	return moved.GetConfig() == engine && engine->Value("mmo", "execution", "") == "meadow_room" ? 0 : 1;
}
