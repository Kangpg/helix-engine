#include "Log.h"

#include "helix/engine_config.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace helix::log
{
	namespace
	{
		using Sinks = std::vector<std::unique_ptr<ILogSink>>;

		std::uint64_t NowMs()
		{
			using namespace std::chrono;
			return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
		}

		const char* LevelName(Level level) noexcept
		{
			switch (level)
			{
			case Level::Debug: return "DEBUG";
			case Level::Info:  return "INFO";
			case Level::Warn:  return "WARN";
			case Level::Error: return "ERROR";
			}
			return "?";
		}

		void Append(std::string& output, const Record& record)
		{
			const auto time = static_cast<std::time_t>(record.occurredUnixMs / 1000);
			std::tm tm{};
#if defined(_WIN32)
			localtime_s(&tm, &time);
#else
			localtime_r(&time, &tm);
#endif
			char timestamp[32];
			std::strftime(timestamp, sizeof(timestamp), "%Y-%m-%dT%H:%M:%S", &tm);
			output += timestamp;
			output += ' ';
			output += LevelName(record.level);
			output += "  ";
			output += record.message;
			output += '\n';
		}

		// 콘솔과 파일에 같은 형식으로 기록한다.
		class TextSink final : public ILogSink
		{
		public:
			explicit TextSink(const LogConfig& config) : _console(config.toStdout), _toFile(config.toFile)
			{
				if (_toFile)
				{
					_file.open(config.file, std::ios::out | std::ios::app);
					if (!_file) { std::fprintf(stderr, "Cannot open log file %s\n", config.file.c_str()); }
				}
			}

			void Write(std::span<const Record> batch) override
			{
				_output.clear();
				for (const auto& record : batch) { Append(_output, record); }
				if (_console)
				{
					std::fwrite(_output.data(), 1, _output.size(), stdout);
					std::fflush(stdout);
				}
				if (_toFile)
				{
					_file << _output;
					_file.flush();
					if (!_file && !_console) { std::fwrite(_output.data(), 1, _output.size(), stderr); }
				}
			}

		private:
			bool _console;
			bool _toFile;
			std::ofstream _file;
			std::string _output;
		};

		// 로그를 모아서 등록된 출력 대상에 전달한다.
		class AsyncLogger final : public ILogger
		{
		public:
			AsyncLogger(const LogConfig& config, Sinks sinks) : _config(config), _sinks(std::move(sinks))
			{
				if (!config.maxPending || !config.batchSize || !config.batchBytes) { throw std::invalid_argument("Invalid log queue limits"); }
				_config.batchSize = std::min(config.batchSize, config.maxPending);
				if (config.toStdout || config.toFile)
					_sinks.insert(_sinks.begin(), std::make_unique<TextSink>(config));
				_writer = std::jthread([this](std::stop_token stop) { WriteLoop(stop); });
			}

			void Write(Level level, std::string_view message) override
			{
				if (level < _config.level) { return; }
				Record record{ NowMs(), level, std::string(message) };
				bool notify = false;
				{
					std::unique_lock lock(_mutex);
					if (_pending >= _config.maxPending)
					{
						if (level < Level::Warn) { ++_dropped; return; }
						lock.unlock();
						std::fprintf(stderr, "%s  %s\n", LevelName(level), record.message.c_str());
						return;
					}
					notify = Enqueue(std::move(record));
				}
				if (notify) { _ready.notify_one(); }
			}

		private:
			using Clock = std::chrono::steady_clock;

			struct Batch
			{
				std::vector<Record> records;
				Clock::time_point deadline;
				std::size_t bytes = 0;
				bool ready = false;
			};

			bool Enqueue(Record record)
			{
				if (_queue.empty() || _queue.back().ready)
				{
					auto& next = _queue.emplace_back();
					next.deadline = Clock::now() + std::chrono::milliseconds(_config.flushIntervalMs);
				}
				auto& batch = _queue.back();
				batch.bytes += record.message.size();
				batch.records.push_back(std::move(record));
				++_pending;
				batch.ready = batch.records.size() >= _config.batchSize ||
				              batch.bytes >= _config.batchBytes || batch.records.back().level == Level::Error;
				return _pending == 1 || batch.ready;
			}

			bool TakeBatch(std::stop_token stop, std::vector<Record>& records)
			{
				std::unique_lock lock(_mutex);
				_ready.wait(lock, stop, [this] { return !_queue.empty(); });
				if (_queue.empty()) { return false; }

				auto& batch = _queue.front();
				if (_config.flushIntervalMs && !stop.stop_requested() && !batch.ready)
					_ready.wait_until(lock, stop, batch.deadline, [&batch] { return batch.ready; });

				records.swap(batch.records);
				_pending -= records.size();
				_queue.pop_front();
				if (_dropped)
				{
					Enqueue({ NowMs(), Level::Warn, "log queue full, dropped=" + std::to_string(_dropped) });
					_dropped = 0;
				}
				return true;
			}

			void WriteLoop(std::stop_token stop)
			{
				std::vector<Record> batch;
				while (TakeBatch(stop, batch))
				{
					for (auto& sink : _sinks)
					{
						try { sink->Write(batch); }
						catch (...) { std::fputs("Log sink failed\n", stderr); }
					}
					batch.clear();
				}
			}

			LogConfig _config;
			Sinks _sinks;
			std::mutex _mutex;
			std::condition_variable_any _ready;
			std::deque<Batch> _queue;
			std::size_t _pending = 0;
			std::size_t _dropped = 0;
			std::jthread _writer;
		};
	}

	Level ParseLevel(std::string_view s) noexcept
	{
		if (s == "debug") { return Level::Debug; }
		if (s == "warn")  { return Level::Warn; }
		if (s == "error") { return Level::Error; }
		return Level::Info;
	}

	std::shared_ptr<ILogger> CreateLogger(const LogConfig& config)
	{
		return std::make_shared<AsyncLogger>(config, Sinks{});
	}

	std::shared_ptr<ILogger> CreateLogger(const config::EngineConfig& ec, const SinkFactories& factories)
	{
		LogConfig config{ParseLevel(ec.logLevel), false, false, ec.logFile, ec.logMaxPending,
		                 ec.logBatchSize, ec.logBatchBytes, ec.logFlushIntervalMs};
		Sinks sinks;
		for (const auto& name : ec.logOutputs)
		{
			if (name == "console") { config.toStdout = true; }
			else if (name == "file") { config.toFile = true; }
			else
			{
				auto sink = factories.at(name)(ec);
				if (!sink) { throw std::runtime_error("Cannot create log sink: " + name); }
				sinks.push_back(std::move(sink));
			}
		}
		return std::make_shared<AsyncLogger>(config, std::move(sinks));
	}

	void Write(const std::shared_ptr<ILogger>& logger, Level level, std::string_view message)
	{
		if (logger) { logger->Write(level, message); }
		else if (level >= Level::Warn) { std::fprintf(stderr, "%s  %s\n", LevelName(level), std::string(message).c_str()); }
	}
}
