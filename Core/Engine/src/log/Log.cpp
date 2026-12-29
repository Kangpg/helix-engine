#include "Log.h"

#include <condition_variable>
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
		struct Record
		{
			std::time_t time;
			Level level;
			std::string message;
		};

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
			std::tm tm{};
#if defined(_WIN32)
			localtime_s(&tm, &record.time);
#else
			localtime_r(&record.time, &tm);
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

		// 여러 스레드가 보낸 로그를 한 워커에서 모아 쓴다.
		class AsyncLogger final : public ILogger
		{
		public:
			explicit AsyncLogger(const LogConfig& config) : _config(config)
			{
				if (!_config.maxPending) { throw std::invalid_argument("logging.max_pending must be positive"); }
				if (_config.toFile)
				{
					_file.open(_config.file, std::ios::out | std::ios::app);
					if (!_file) { std::fprintf(stderr, "Cannot open log file %s\n", _config.file.c_str()); }
				}
				_writer = std::jthread([this](std::stop_token stop) { WriteLoop(stop); });
			}

			void Write(Level level, std::string_view message) override
			{
				if (level < _config.level) { return; }
				Record record{ std::time(nullptr), level, std::string(message) };
				{
					std::unique_lock lock(_mutex);
					if (_queue.size() >= _config.maxPending)
					{
						if (level < Level::Warn) { ++_dropped; return; }
						lock.unlock();
						std::fprintf(stderr, "%s  %s\n", LevelName(level), record.message.c_str());
						return;
					}
					_queue.push_back(std::move(record));
				}
				_ready.notify_one();
			}

		private:
			void WriteLoop(std::stop_token stop)
			{
				std::vector<Record> batch;
				std::string output;
				for (;;)
				{
					std::size_t dropped;
					{
						std::unique_lock lock(_mutex);
						_ready.wait(lock, stop, [this] { return !_queue.empty(); });
						if (_queue.empty()) { return; }
						batch.swap(_queue);
						dropped = std::exchange(_dropped, 0);
					}
					output.clear();
					for (const auto& record : batch) { Append(output, record); }
					batch.clear();
					if (dropped)
					{
						Append(output, { std::time(nullptr), Level::Warn, "log queue full, dropped=" + std::to_string(dropped) });
					}
					if (_config.toStdout)
					{
						std::fwrite(output.data(), 1, output.size(), stdout);
						std::fflush(stdout);
					}
					if (_config.toFile)
					{
						_file << output;
						_file.flush();
						if (!_file && !_config.toStdout) { std::fwrite(output.data(), 1, output.size(), stderr); }
					}
				}
			}

			LogConfig _config;
			std::ofstream _file;
			std::mutex _mutex;
			std::condition_variable_any _ready;
			std::vector<Record> _queue;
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
		return std::make_shared<AsyncLogger>(config);
	}

	void Write(const std::shared_ptr<ILogger>& logger, Level level, std::string_view message)
	{
		if (logger) { logger->Write(level, message); }
		else if (level >= Level::Warn) { std::fprintf(stderr, "%s  %s\n", LevelName(level), std::string(message).c_str()); }
	}
}
