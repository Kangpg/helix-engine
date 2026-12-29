#include "EngineConfig.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#if defined(_WIN32)
#include <Windows.h>
#endif

namespace helix::config
{
	namespace
	{
		std::filesystem::path ExecutableDirectory()
		{
#if defined(_WIN32)
			std::wstring path(MAX_PATH, L'\0');
			for (;;)
			{
				const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
				if (length == 0) { return {}; }
				if (length < path.size())
				{
					path.resize(length);
					return std::filesystem::path(path).parent_path();
				}
				path.resize(path.size() * 2);
			}
#else
			std::error_code error;
			return std::filesystem::read_symlink("/proc/self/exe", error).parent_path();
#endif
		}

		std::string Trim(const std::string& s)
		{
			std::size_t b = 0, e = s.size();
			while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) { ++b; }
			while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) { --e; }
			return s.substr(b, e - b);
		}

		std::string Lower(std::string s)
		{
			std::transform(s.begin(), s.end(), s.begin(),
			               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return s;
		}

		std::string Upper(std::string s)
		{
			std::transform(s.begin(), s.end(), s.begin(),
			               [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
			return s;
		}

		// 따옴표 안의 내용은 보존하고 뒤쪽 주석을 제거한다.
		std::string ParseValueToken(std::string v)
		{
			v = Trim(v);
			if (!v.empty() && (v.front() == '"' || v.front() == '\''))
			{
				const char q = v.front();
				const std::size_t end = v.find(q, 1);
				if (end != std::string::npos)
				{
					return v.substr(1, end - 1);
				}
				return v.substr(1);
			}
			const std::size_t h = v.find_first_of("#;");
			if (h != std::string::npos)
			{
				v = v.substr(0, h);
			}
			return Trim(v);
		}

		std::uint32_t ParseUInt(const std::string& s, std::uint32_t def)
		{
			try { return static_cast<std::uint32_t>(std::stoul(s)); }
			catch (...) { return def; }
		}

		bool ParseBool(const std::string& s, bool def)
		{
			const std::string l = Lower(Trim(s));
			if (l == "true" || l == "1" || l == "yes" || l == "on") { return true; }
			if (l == "false" || l == "0" || l == "no" || l == "off") { return false; }
			return def;
		}
	}

	std::string EngineConfig::Value(const std::string& section, const std::string& key,
	                                const std::string& fallback) const
	{
		// 환경변수를 먼저 확인한다.
		const std::string envName = "HELIX_" + Upper(section) + "__" + Upper(key);
		if (const char* e = std::getenv(envName.c_str()))
		{
			return std::string(e);
		}
		// 설정 파일에서 값을 찾는다.
		const auto it = _kv.find(Lower(section) + "." + Lower(key));
		if (it != _kv.end())
		{
			return it->second;
		}
		// 기본값을 반환한다.
		return fallback;
	}

	std::optional<EngineConfig> ConfigLoader::LoadSetup()
	{
		const auto directory = ExecutableDirectory();
		if (directory.empty())
		{
			_error = "cannot resolve executable directory";
			return std::nullopt;
		}
		std::ifstream in(directory / "config" / "helix_setup.toml");
		if (!in)
		{
			_error = "cannot open config/helix_setup.toml beside the executable";
			return std::nullopt;
		}
		return Parse(in);
	}

	std::optional<EngineConfig> ConfigLoader::Load(const std::string& path)
	{
		std::ifstream in(path);
		return Parse(in);
	}

	std::optional<EngineConfig> ConfigLoader::Parse(std::ifstream& in)
	{
		EngineConfig c;
		_error.clear();

		if (in.is_open())
		{
			std::string line;
			std::string section;
			while (std::getline(in, line))
			{
				std::string t = Trim(line);
				if (t.empty() || t[0] == '#' || t[0] == ';') { continue; }
				if (t.front() == '[' && t.back() == ']')
				{
					section = Lower(Trim(t.substr(1, t.size() - 2)));
					continue;
				}
				const std::size_t eq = t.find('=');
				if (eq == std::string::npos) { continue; }
				const std::string key = Lower(Trim(t.substr(0, eq)));
				c._kv[section + "." + key] = ParseValueToken(t.substr(eq + 1));
			}
		}

		if (in.bad())
		{
			_error = "failed to read configuration file";
			return std::nullopt;
		}

		c.ip               = c.Value("network", "ip", c.ip);
		c.port             = static_cast<std::uint16_t>(ParseUInt(c.Value("network", "port", std::to_string(c.port)), c.port));
		c.transport        = Lower(c.Value("network", "transport", c.transport));
		c.backend          = Lower(c.Value("network", "backend", c.backend));
		c.maxConnections   = ParseUInt(c.Value("network", "max_connections", std::to_string(c.maxConnections)), c.maxConnections);
		c.backlog          = ParseUInt(c.Value("network", "backlog", std::to_string(c.backlog)), c.backlog);
		c.ioThreads        = ParseUInt(c.Value("network", "io_threads", std::to_string(c.ioThreads)), c.ioThreads);
		c.concurrentAccepts= ParseUInt(c.Value("network", "concurrent_accepts", std::to_string(c.concurrentAccepts)), c.concurrentAccepts);

		c.recvBufSize      = ParseUInt(c.Value("buffers", "recv_buffer_size", std::to_string(c.recvBufSize)), c.recvBufSize);
		c.maxSendQueue     = ParseUInt(c.Value("buffers", "max_send_queue", std::to_string(c.maxSendQueue)), c.maxSendQueue);

		c.frameHeaderSize  = ParseUInt(c.Value("framing", "header_size", std::to_string(c.frameHeaderSize)), c.frameHeaderSize);
		c.frameBigEndian   = ParseBool(c.Value("framing", "big_endian", c.frameBigEndian ? "true" : "false"), c.frameBigEndian);
		c.maxMessageSize   = ParseUInt(c.Value("framing", "max_message_size", std::to_string(c.maxMessageSize)), c.maxMessageSize);

		c.logLevel         = Lower(c.Value("logging", "level", c.logLevel));
		c.logSink          = Lower(c.Value("logging", "sink", c.logSink));
		c.logFile          = c.Value("logging", "file", c.logFile);

		c.drainTimeoutMs   = ParseUInt(c.Value("shutdown", "drain_timeout_ms", std::to_string(c.drainTimeoutMs)), c.drainTimeoutMs);

		c.clusterEnabled   = ParseBool(c.Value("cluster", "enabled", c.clusterEnabled ? "true" : "false"), c.clusterEnabled);
		c.clusterBackend   = Lower(c.Value("cluster", "backend", c.clusterBackend));
		c.clusterUrl       = c.Value("cluster", "url", c.clusterUrl);
		c.nodeId           = ParseUInt(c.Value("cluster", "node_id", std::to_string(c.nodeId)), c.nodeId);
		c.sessionTtlSec    = ParseUInt(c.Value("cluster", "session_ttl_sec", std::to_string(c.sessionTtlSec)), c.sessionTtlSec);
		c.heartbeatMs      = ParseUInt(c.Value("cluster", "heartbeat_ms", std::to_string(c.heartbeatMs)), c.heartbeatMs);
		const auto sectionLimit = [&c](const char* section, const char* key, std::uint32_t fallback)
		{
			const auto text = c.Value(section, key, std::to_string(fallback));
			std::uint32_t value = 0;
			const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
			return result.ec == std::errc{} && result.ptr == text.data() + text.size() ? value : 0u;
		};
		c.rioBufferSize = sectionLimit("rio", "buffer_size", c.rioBufferSize);
		c.rioCompletionQueueSize = sectionLimit("rio", "completion_queue_size", c.rioCompletionQueueSize);
		c.logMaxPending = sectionLimit("logging", "max_pending", c.logMaxPending);
		c.logBatchSize = sectionLimit("logging", "batch_size", c.logBatchSize);
		c.logBatchBytes = sectionLimit("logging", "batch_bytes", c.logBatchBytes);

		std::ostringstream err;
		if (!c.logMaxPending) { err << "logging.max_pending must be positive; "; }
		if (c.rioBufferSize == 0 || c.rioCompletionQueueSize == 0 ||
			(c.backend == "iocp_rio" && static_cast<std::uint64_t>(c.rioCompletionQueueSize) < 2ull * c.maxConnections))
			{ err << "rio limits must be > 0 and completion_queue_size >= 2 * max_connections for iocp_rio; "; }
		if (c.port == 0) { err << "network.port must be 1..65535; "; }
		if (c.transport != "tcp")
		{
			err << "network.transport must be tcp; ";
		}
		if (c.backend != "auto" && c.backend != "iocp" && c.backend != "iocp_rio" && c.backend != "epoll")
		{
			err << "network.backend must be auto|iocp|iocp_rio|epoll (got '" << c.backend << "'); ";
		}
		if (c.frameHeaderSize != 2 && c.frameHeaderSize != 4)
		{
			err << "framing.header_size must be 2 or 4; ";
		}
		if (c.maxMessageSize == 0) { err << "framing.max_message_size must be > 0; "; }
		if (c.logLevel != "debug" && c.logLevel != "info" && c.logLevel != "warn" && c.logLevel != "error")
		{
			err << "logging.level must be debug|info|warn|error; ";
		}
		if (!c.logBatchBytes) { err << "logging.batch_bytes must be positive; "; }
		if (!c.logBatchSize) { err << "logging.batch_size must be positive; "; }
		const auto interval = c.Value("logging", "flush_interval_ms", "0");
		const auto end = interval.data() + interval.size();
		const auto parsed = std::from_chars(interval.data(), end, c.logFlushIntervalMs);
		if (parsed.ec != std::errc{} || parsed.ptr != end)
			err << "logging.flush_interval_ms must be an unsigned integer; ";

		std::string outputs = c.logSink == "both" ? "console,file" : c.logSink;
		for (std::size_t start = 0;;)
		{
			const auto comma = outputs.find(',', start);
			auto name = Trim(outputs.substr(start, comma - start));
			if (name == "stdout") { name = "console"; }
			if (name.empty() || (name != "console" && name != "file" &&
			    std::find(_extraSinks.begin(), _extraSinks.end(), name) == _extraSinks.end()))
			{
				err << "logging.sink is not registered: '" << name << "'; ";
				break;
			}
			if (std::find(c.logOutputs.begin(), c.logOutputs.end(), name) == c.logOutputs.end())
				c.logOutputs.push_back(name);
			if (comma == std::string::npos) { break; }
			start = comma + 1;
		}
		if (c.clusterEnabled)
		{
			if (c.clusterBackend != "redis")
			{
				err << "cluster.backend must be 'redis' (got '" << c.clusterBackend << "'); ";
			}
			if (c.nodeId >= (1u << 24))
			{
				err << "cluster.node_id must be < 16777216 (24-bit, embedded in SessionId); ";
			}
			if (c.sessionTtlSec == 0) { err << "cluster.session_ttl_sec must be > 0; "; }
			if (c.heartbeatMs == 0 || c.heartbeatMs >= c.sessionTtlSec * 1000)
			{
				err << "cluster.heartbeat_ms must be > 0 and < session_ttl_sec*1000; ";
			}
		}

		if (!err.str().empty())
		{
			_error = err.str();
			return std::nullopt;
		}
		return c;
	}
}
