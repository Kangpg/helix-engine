#include "TestConfig.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <sstream>

namespace helix::testing
{
	namespace
	{
		std::string Lower(std::string s)
		{
			std::transform(s.begin(), s.end(), s.begin(),
			               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return s;
		}
	}

	std::optional<TestConfig> TestConfigLoader::Load(const std::string& path)
	{
		config::ConfigLoader loader;
		const auto engine = loader.Load(path);
		if (!engine)
		{
			_error = loader.GetError();
			return std::nullopt;
		}
		return Read(*engine);
	}

	std::optional<TestConfig> TestConfigLoader::Read(const config::EngineConfig& engine)
	{
		_error.clear();
		TestConfig c;
		c.engine = engine;
		const auto sectionLimit = [&engine](const char* section, const char* key, std::uint32_t fallback)
		{
			const auto text = engine.Value(section, key, std::to_string(fallback));
			std::uint32_t value = 0;
			const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
			return result.ec == std::errc{} && result.ptr == text.data() + text.size() ? value : 0u;
		};
		c.worldMaxEntities = sectionLimit("mmo", "max_entities", c.worldMaxEntities);
		c.worldMaxPendingCommands = sectionLimit("mmo", "max_pending_commands", c.worldMaxPendingCommands);
		c.worldMaxCommandsPerTick = sectionLimit("mmo", "max_commands_per_tick", c.worldMaxCommandsPerTick);
		c.worldTickMs = sectionLimit("mmo", "tick_ms", c.worldTickMs);
		c.worldExecution = Lower(engine.Value("mmo", "execution", c.worldExecution));
		c.worldWorkerThreads = sectionLimit("mmo", "worker_threads", c.worldWorkerThreads);
		c.worldBatchSize = sectionLimit("mmo", "batch_size", c.worldBatchSize);
		c.worldMaxHitsPerTick = sectionLimit("mmo", "max_hits_per_tick", c.worldMaxHitsPerTick);
		const auto mmoDouble = [&engine](const char* key, double fallback)
		{
			const auto text = engine.Value("mmo", key, std::to_string(fallback));
			double value = 0;
			const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
			return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() && std::isfinite(value) ? value : -1.0;
		};
		c.worldCellSize = mmoDouble("cell_size", c.worldCellSize);
		c.worldVisibilityRadius = mmoDouble("visibility_radius", c.worldVisibilityRadius);
		c.protocolSerializer = Lower(engine.Value("protocol", "serializer", c.protocolSerializer));
		c.dbWorkers = sectionLimit("db", "worker_threads", c.dbWorkers);
		c.dbMaxPending = sectionLimit("db", "max_pending", c.dbMaxPending);
		c.taskWorkers = sectionLimit("tasks", "worker_threads", c.taskWorkers);
		c.taskMaxPending = sectionLimit("tasks", "max_pending", c.taskMaxPending);
		// 룸 스레드 수와 봇 수를 읽는다.
		const auto roomThreads = engine.Value("tasks", "room_threads", std::to_string(c.taskRoomThreads));
		const auto bots = engine.Value("meadow", "bots", "0");
		const auto parsedBots = std::from_chars(bots.data(), bots.data()+bots.size(), c.meadowBots);
		const auto rooms = std::from_chars(roomThreads.data(), roomThreads.data() + roomThreads.size(), c.taskRoomThreads);
		c.serviceRpcListen = engine.Value("services", "rpc_listen", c.serviceRpcListen);
		c.serviceRpcTarget = engine.Value("services", "rpc_target", c.serviceRpcTarget);
		c.serviceDeadlineMs = sectionLimit("services", "deadline_ms", c.serviceDeadlineMs);
		c.serviceMaxPending = sectionLimit("services", "max_pending", c.serviceMaxPending);
		c.serviceMaxMessageBytes = sectionLimit("services", "max_message_bytes", c.serviceMaxMessageBytes);
		c.kafkaBrokers = engine.Value("kafka", "brokers", c.kafkaBrokers);
		c.kafkaTopic = engine.Value("kafka", "topic", c.kafkaTopic);
		c.kafkaClientId = engine.Value("kafka", "client_id", c.kafkaClientId);
		c.kafkaConsumerGroup = engine.Value("kafka", "consumer_group", c.kafkaConsumerGroup);
		c.kafkaDeliveryTimeoutMs = sectionLimit("kafka", "delivery_timeout_ms", c.kafkaDeliveryTimeoutMs);
		c.kafkaShutdownTimeoutMs = sectionLimit("kafka", "shutdown_timeout_ms", c.kafkaShutdownTimeoutMs);
		c.kafkaPollIntervalMs = sectionLimit("kafka", "poll_interval_ms", c.kafkaPollIntervalMs);


		std::ostringstream err;
		if (parsedBots.ec != std::errc{} || parsedBots.ptr != bots.data()+bots.size() ||
			c.meadowBots >= c.worldMaxEntities || c.meadowBots > 10000)
			{ err << "meadow.bots must be 0..10000 and below max_entities; "; }
		if (!c.dbWorkers || !c.dbMaxPending)
			{ err << "db.worker_threads and db.max_pending must be positive; "; }
		if (!c.taskWorkers || !c.taskMaxPending || rooms.ec != std::errc{} || rooms.ptr != roomThreads.data() + roomThreads.size())
			{ err << "tasks.worker_threads and max_pending must be positive; room_threads must be unsigned; "; }
		for (const auto limit : {c.serviceDeadlineMs, c.serviceMaxPending, c.serviceMaxMessageBytes,
			c.kafkaDeliveryTimeoutMs, c.kafkaShutdownTimeoutMs, c.kafkaPollIntervalMs})
			if (!limit || limit > 2147483647u) { err << "services/kafka limits must be 1..INT_MAX; "; break; }
		if (c.serviceMaxMessageBytes < 1000 || c.kafkaPollIntervalMs > c.kafkaDeliveryTimeoutMs || c.kafkaPollIntervalMs > c.kafkaShutdownTimeoutMs)
			err << "services.max_message_bytes must be >= 1000; kafka.poll_interval_ms must be <= delivery_timeout_ms and shutdown_timeout_ms; ";
		if (c.serviceRpcListen.empty() || c.serviceRpcTarget.empty() || c.kafkaBrokers.empty() ||
			c.kafkaTopic.empty() || c.kafkaClientId.empty() || c.kafkaConsumerGroup.empty())
			err << "services/kafka endpoints and identifiers are required; ";
		if (c.protocolSerializer.empty()) { err << "protocol.serializer is required; "; }
		if (c.worldExecution != "sequential" && c.worldExecution != "parallel" && c.worldExecution != "meadow_room" &&
			c.worldExecution != "meadow_parallel" && c.worldExecution != "meadow_graph" &&
			c.worldExecution != "meadow_locked" && c.worldExecution != "meadow_sector" &&
			c.worldExecution != "meadow_resource")
			{ err << "mmo.execution must be sequential|parallel|meadow_room|meadow_parallel|meadow_graph|meadow_locked|meadow_sector|meadow_resource; "; }
		if (c.worldWorkerThreads == 0 || c.worldBatchSize == 0 || c.worldMaxHitsPerTick == 0 ||
			c.worldCellSize <= 0 || c.worldVisibilityRadius < 0)
			{ err << "mmo parallel worker/batch/hit/cell limits must be positive; visibility_radius must be >= 0; "; }
		if (c.worldMaxEntities == 0 || c.worldMaxPendingCommands == 0 || c.worldMaxCommandsPerTick == 0 || c.worldTickMs == 0)
		{
			err << "mmo limits and tick_ms must be > 0; ";
		}
		if (!err.str().empty())
		{
			_error = err.str();
			return std::nullopt;
		}
		return c;
	}
}
