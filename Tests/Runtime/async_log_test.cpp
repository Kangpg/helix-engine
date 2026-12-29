#include "log/Log.h"
#include "TestConfig.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <thread>
#include <vector>

namespace
{
	bool CheckConfig(const std::filesystem::path& file)
	{
		helix::testing::TestConfigLoader loader;
		std::ofstream(file) << "[logging]\nmax_pending=12\n[db]\nworker_threads=3\nmax_pending=20\n";
		auto config = loader.Load(file.string());
		if (!config || config->engine.logMaxPending != 12 || config->dbWorkers != 3 || config->dbMaxPending != 20) { return false; }
		for (const char* invalid : { "[logging]\nmax_pending=0", "[db]\nworker_threads=-1", "[db]\nmax_pending=4294967296" })
		{
			std::ofstream(file) << invalid << '\n';
			if (loader.Load(file.string())) { return false; }
		}
		return true;
	}

	bool CheckLogger(const std::filesystem::path& file)
	{
		using namespace helix::log;
		{
			auto logger = CreateLogger({ Level::Info, false, true, file.string(), 4000 });
			logger->Write(Level::Debug, "filtered");
			std::vector<std::jthread> threads;
			for (int i = 0; i < 4; ++i)
			{
				threads.emplace_back([&, i]
				{
					for (int j = 0; j < 1000; ++j)
					{
						logger->Write(Level::Info, std::to_string(i * 1000 + j));
					}
				});
			}
		}
		std::ifstream input(file);
		std::set<std::string> messages;
		for (std::string line; std::getline(input, line);)
		{
			const auto pos = line.find(" INFO  ");
			if (pos == std::string::npos || !messages.insert(line.substr(pos + 7)).second) { return false; }
		}
		for (int i = 0; i < 4000; ++i)
		{
			if (!messages.contains(std::to_string(i))) { return false; }
		}
		return messages.size() == 4000;
	}
}

int main(int argc, char**)
{
	if (argc == 2)
	{
		helix::testing::TestConfigLoader loader;
		auto settings = loader.Load("");
		return settings && settings->engine.logMaxPending == 33 && settings->dbWorkers == 5 && settings->dbMaxPending == 19 ? 0 : 1;
	}
	const auto id = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
	auto base = std::filesystem::temp_directory_path() / ("helix-log-" + id);
	auto config = base.string() + ".toml";
	auto file = base.string() + ".log";
	const bool ok = CheckConfig(config) && CheckLogger(file);
	std::filesystem::remove(config);
	std::filesystem::remove(file);
	if (!ok) { std::cerr << "Log or config verification failed\n"; return 1; }
}
