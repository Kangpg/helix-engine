#include "log/Log.h"
#include <helix/server.h>
#include "TestConfig.h"
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <set>
#include <stdexcept>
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
		for (const char* invalid : { "[logging]\nmax_pending=0", "[logging]\nbatch_size=0",
			"[logging]\nflush_interval_ms=-1", "[logging]\nsink=file,", "[logging]\nsink=missing",
			"[logging]\nbatch_bytes=0", "[db]\nworker_threads=-1", "[db]\nmax_pending=4294967296" })
		{
			std::ofstream(file) << invalid << '\n';
			if (loader.Load(file.string())) { return false; }
		}
		return true;
	}

	struct Capture
	{
		std::mutex mutex;
		std::condition_variable ready;
		std::vector<std::vector<std::string>> batches;

		bool WaitFor(std::size_t count)
		{
			std::unique_lock lock(mutex);
			return ready.wait_for(lock, std::chrono::seconds(3), [&] { return batches.size() >= count; });
		}
	};

	class CaptureSink final : public helix::log::ILogSink
	{
	public:
		explicit CaptureSink(Capture& capture) : _capture(capture) {}

		void Write(std::span<const helix::log::Record> batch) override
		{
			std::lock_guard lock(_capture.mutex);
			auto& messages = _capture.batches.emplace_back();
			for (const auto& record : batch) { messages.push_back(record.message); }
			_capture.ready.notify_one();
		}

	private:
		Capture& _capture;
	};

	class BrokenSink final : public helix::log::ILogSink
	{
	public:
		void Write(std::span<const helix::log::Record>) override { throw std::runtime_error("test failure"); }
	};

	bool CheckBatching(const std::filesystem::path& path)
	{
		using namespace helix::log;
		Capture capture;
		SinkFactories factories{
			{"broken", [](const auto&) { return std::make_unique<BrokenSink>(); }},
			{"capture", [&](const auto&) { return std::make_unique<CaptureSink>(capture); }}
		};
		std::ofstream(path) << "[logging]\nsink=\"broken, capture,capture\"\nbatch_size=3\nflush_interval_ms=30000\n";
		if (helix::Server::LoadConfig(path.string()).GetConfig()) { return false; }
		{
			auto server = helix::Server::LoadConfig(path.string(), factories);
			if (!server.GetConfig()) { return false; }
			server.Log(Level::Debug, "filtered");
			server.Log(Level::Info, "first");
			server.Log(Level::Warn, "second");
			if (!capture.WaitFor(1)) { return false; }
			server.Log(Level::Error, "urgent");
			if (!capture.WaitFor(2)) { return false; }
			server.Log(Level::Info, "drain");
		}
		auto& batches = capture.batches;
		if (batches.size() != 3 || batches[0].size() != 3 || !batches[0][0].starts_with("config loaded: ") ||
		    batches[0][1] != "first" || batches[0][2] != "second" ||
		    batches[1] != std::vector<std::string>{"urgent"} || batches[2] != std::vector<std::string>{"drain"})
			return false;

		std::ofstream(path) << "[logging]\nsink=capture\nlevel=warn\nbatch_bytes=5\nflush_interval_ms=30000\n";
		{
			auto server = helix::Server::LoadConfig(path.string(), factories);
			server.Log(Level::Warn, "abc");
			server.Log(Level::Warn, "de");
			if (!capture.WaitFor(4)) { return false; }
		}
		if (capture.batches[3] != std::vector<std::string>{"abc", "de"}) { return false; }
		std::ofstream(path) << "[logging]\nsink=capture\nbatch_size=10\nflush_interval_ms=30\n";
		auto server = helix::Server::LoadConfig(path.string(), factories);
		return server.GetConfig() && capture.WaitFor(5);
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
		return settings && settings->engine.logMaxPending == 33 && settings->engine.logBatchSize == 7 &&
		       settings->engine.logBatchBytes == 123 && settings->engine.logFlushIntervalMs == 14 &&
		       settings->dbWorkers == 5 && settings->dbMaxPending == 19 ? 0 : 1;
	}
	const auto id = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
	auto base = std::filesystem::temp_directory_path() / ("helix-log-" + id);
	auto config = base.string() + ".toml";
	auto file = base.string() + ".log";
	const bool ok = CheckConfig(config) && CheckBatching(config) && CheckLogger(file);
	std::filesystem::remove(config);
	std::filesystem::remove(file);
	if (!ok) { std::cerr << "Log or config verification failed\n"; return 1; }
}
