#include "helix/server.h"
#include "helix/server_app.h"
#include "helix/session.h"

#include "ServerCore.h"
#include "../log/Log.h"

#include <exception>
#include <string>

namespace helix
{
	namespace
	{
		net::IoBackendKind ParseBackend(const std::string& s) noexcept
		{
			if (s == "iocp")     { return net::IoBackendKind::Iocp; }
			if (s == "iocp_rio") { return net::IoBackendKind::IocpRio; }
			if (s == "epoll")    { return net::IoBackendKind::Epoll; }
			return net::IoBackendKind::Auto;
		}
	}

	struct Server::Impl
	{
		std::optional<config::EngineConfig> settings;
		core::ServerCoreConfig cfg;
		std::unique_ptr<core::ServerCore> core;
		std::unique_ptr<IServerApp> app;
	};

	Server::Server() : Server(std::nullopt, {}) {}
	Server::Server(const log::SinkFactories& sinks) : Server(std::nullopt, sinks) {}
	Server::Server(Server&&) noexcept = default;
	Server& Server::operator=(Server&&) noexcept = default;
	Server::~Server() = default;

	Server Server::LoadConfig(std::string_view configPath, const log::SinkFactories& sinks)
	{
		return Server(configPath, sinks);
	}

	Server::Server(std::optional<std::string_view> configPath, const log::SinkFactories& sinks) : _impl(std::make_unique<Impl>())
	{
		config::ConfigLoader loader;
		for (const auto& [name, create] : sinks) { if (create) { loader.AllowLogSink(name); } }
		_impl->settings = configPath ? loader.Load(std::string(*configPath)) : loader.LoadSetup();
		if (!_impl->settings)
		{
			_impl->cfg.logger = log::CreateLogger({});
			log::Write(_impl->cfg.logger, log::Level::Error, "config load failed: " + loader.GetError());
			return;
		}
		const auto& ec = *_impl->settings;

		try
		{
			_impl->cfg.logger = log::CreateLogger(ec, sinks);
		}
		catch (const std::exception& error)
		{
			_impl->settings.reset();
			log::Write({}, log::Level::Error, error.what());
			return;
		}

		const auto source = configPath.value_or("config/helix_setup.toml (executable directory)");
		log::Write(_impl->cfg.logger, log::Level::Info, "config loaded: " + std::string(source.empty() ? "(defaults)" : source));

		// 네트워크 코어에 필요한 설정을 옮긴다.
		auto& c = _impl->cfg;
		c.bind = helix::Endpoint{ ec.ip, ec.port };
		c.backend = ParseBackend(ec.backend);
		c.maxConnections = ec.maxConnections;
		c.backlog = ec.backlog;
		c.ioThreads = ec.ioThreads;
		c.concurrentAccepts = static_cast<int>(ec.concurrentAccepts);
		c.rioBufferSize = ec.rioBufferSize;
		c.rioCompletionQueueSize = ec.rioCompletionQueueSize;
		c.recvBufSize = ec.recvBufSize;
		c.maxSendQueue = ec.maxSendQueue;
		c.frame.headerSize = ec.frameHeaderSize;
		c.frame.bigEndian = ec.frameBigEndian;
		c.frame.maxMessageSize = ec.maxMessageSize;
		c.drainTimeoutMs = ec.drainTimeoutMs;
		c.clusterEnabled = ec.clusterEnabled;
		c.clusterBackend = ec.clusterBackend;
		c.clusterUrl = ec.clusterUrl;
		c.nodeId = ec.nodeId;
		c.sessionTtlSec = ec.sessionTtlSec;
		c.heartbeatMs = ec.heartbeatMs;
	}

	const config::EngineConfig* Server::GetConfig() const noexcept
	{
		return _impl && _impl->settings ? &*_impl->settings : nullptr;
	}

	void Server::Log(log::Level level, std::string_view message) const
	{
		log::Write(_impl->cfg.logger, level, message);
	}

	int Server::Run(ServerAppPtr app)
	{
		if (!GetConfig())
		{
			log::Write(_impl->cfg.logger, log::Level::Error, "refusing to start due to config error");
			return static_cast<int>(Status::ConfigError);
		}

		_impl->app = std::move(app);
		_impl->core = std::make_unique<core::ServerCore>(_impl->cfg);

		if (!_impl->core->Start(_impl->app.get()))
		{
			log::Write(_impl->cfg.logger, log::Level::Error, "server failed to start (bind/backend)");
			return static_cast<int>(Status::TransportError);
		}
		if (_impl->app) { _impl->app->OnStart(*this); }

		_impl->core->Run();

		if (_impl->app) { _impl->app->OnStop(); }
		return 0;
	}

	void Server::Stop()
	{
		if (_impl->core) { _impl->core->Stop(); }
	}

	Session* Server::FindSession(SessionId id) noexcept
	{
		return _impl->core ? _impl->core->Find(id) : nullptr;
	}

	std::size_t Server::SessionCount() const noexcept
	{
		return _impl->core ? _impl->core->SessionCount() : 0;
	}

	Status Server::RouteToSession(SessionId target, ByteSpan message)
	{
		return _impl->core ? _impl->core->RouteToSession(target, message) : Status::NotRunning;
	}

	void Server::PublishDataVersion(std::string_view channel, std::uint64_t version)
	{
		if (_impl->core) { _impl->core->PublishDataVersion(channel, version); }
	}

	bool Server::ClusterKvSet(std::string_view key, std::string_view value, std::uint32_t ttlSec)
	{
		return _impl->core ? _impl->core->KvSet(key, value, ttlSec) : false;
	}

	std::optional<std::string> Server::ClusterKvGet(std::string_view key)
	{
		return _impl->core ? _impl->core->KvGet(key) : std::nullopt;
	}
}
