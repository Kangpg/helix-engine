#include <helix/services/kafka_log_sink.h>
#include <helix/services/kafka.h>
#include <helix/engine_config.h>

#include <atomic>
#include <charconv>
#include <cstdio>
#include <random>
#include <stdexcept>
#include <utility>

namespace helix::services
{
	namespace
	{
		KafkaOptions ReadOptions(const config::EngineConfig& config)
		{
			auto number = [&](const char* key, std::uint32_t fallback)
			{
				const auto text = config.Value("kafka_logging", key, std::to_string(fallback));
				std::uint32_t value = 0;
				const auto end = text.data() + text.size();
				const auto parsed = std::from_chars(text.data(), end, value);
				if (parsed.ec != std::errc{} || parsed.ptr != end)
					throw std::invalid_argument(std::string("Invalid kafka_logging.") + key);
				return value;
			};

			KafkaOptions options;
			options.brokers = config.Value("kafka_logging", "brokers", "127.0.0.1:9092");
			options.topic = config.Value("kafka_logging", "topic", "game.logs");
			options.clientId = config.Value("kafka_logging", "client_id", "helix");
			options.maxPending = number("max_pending", 4096);
			options.maxMessageBytes = number("max_message_bytes", 1048576);
			options.deliveryTimeoutMs = number("delivery_timeout_ms", 5000);
			options.shutdownTimeoutMs = number("shutdown_timeout_ms", 5000);
			options.pollIntervalMs = number("poll_interval_ms", 10);
			options.batchMessages = number("batch_messages", 10000);
			options.lingerMs = number("linger_ms", 5);
			return options;
		}

		const char* EventType(log::Level level)
		{
			switch (level)
			{
			case log::Level::Debug: return "log.debug";
			case log::Level::Info:  return "log.info";
			case log::Level::Warn:  return "log.warn";
			case log::Level::Error: return "log.error";
			}
			return "log.unknown";
		}

		std::string InstanceId()
		{
			std::random_device random;
			return std::to_string(random()) + "-" + std::to_string(random()) + "-";
		}

		// 전송 실패가 반복되면 누적 건수만 알린다.
		struct Failures
		{
			std::atomic<std::uint64_t> count{0};

			void Report()
			{
				const auto n = ++count;
				if ((n & (n - 1)) == 0)
					std::fprintf(stderr, "Kafka log delivery failures: %llu\n", static_cast<unsigned long long>(n));
			}
		};

		class KafkaLogSink final : public log::ILogSink
		{
		public:
			KafkaLogSink(const KafkaOptions& options, std::uint32_t nodeId)
				: _nodeId(nodeId), _key(options.clientId + ":" + std::to_string(nodeId)),
				  _prefix(_key + ":" + InstanceId()), _producer(options) {}

			void Write(std::span<const log::Record> batch) override
			{
				for (const auto& record : batch)
				{
					Event event{1, _prefix + std::to_string(++_sequence), _key, EventType(record.level),
					            record.message, _nodeId, record.occurredUnixMs};
					auto result = _producer.TryPublish(event, [failures = _failures](PublishResult delivery)
					{
						if (delivery.status != PublishStatus::Delivered) { failures->Report(); }
					});
					if (result != EnqueueResult::Accepted) { _failures->Report(); }
				}
			}

		private:
			std::uint32_t _nodeId;
			std::string _key;
			std::string _prefix;
			std::uint64_t _sequence = 0;
			std::shared_ptr<Failures> _failures = std::make_shared<Failures>();
			KafkaProducer _producer;
		};
	}

	std::unique_ptr<log::ILogSink> CreateKafkaLogSink(const config::EngineConfig& config)
	{
		return std::make_unique<KafkaLogSink>(ReadOptions(config), config.nodeId);
	}
}
