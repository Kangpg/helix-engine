#include "helix/helix.h"
#include "TestConfig.h"
#include "helix/mmo/delegate_policies.h"
#include "helix/mmo/world_instance.h"
#ifdef HELIX_HAS_PARALLEL_MMO
#include "helix/mmo/parallel_world.h"
#endif
#include "helix/protocol/serializer.h"
#ifdef HELIX_HAS_FLATBUFFERS
#include "helix/protocol/flatbuffers_serializer.h"
#endif
#ifdef HELIX_HAS_MEADOW
#include "Meadow.h"

namespace helix::meadow
{
	std::string HandleAction(World&, EntityId, std::string_view);
}
#endif
#include <functional>
#include <algorithm>
#include <condition_variable>
#include <csignal>
#include <iostream>
#include <thread>
#include <stdexcept>
#include <span>
#include <string_view>

using namespace helix::mmo;
using Config = helix::testing::TestConfig;
using Serializer = std::shared_ptr<const helix::protocol::IServerPacketSerializer>;
namespace msg = helix::protocol::messages;

namespace
{
	helix::Server* g_server = nullptr;

	void Stop(int)
	{
		if (g_server)
		{
			g_server->Stop();
		}
	}

	WorldBehaviors Behaviors(bool arena)
	{
		return {std::make_shared<DelegateMovementPolicy>([](const MovementContext& c)
		                                                 { return std::optional(c.request.destination); }),
		        std::make_shared<DelegateCombatRules>(
		            [arena](const CombatContext&) -> std::optional<std::int32_t>
		            { return arena ? std::optional<std::int32_t>(10) : std::nullopt; }),
		        std::make_shared<DelegateVisibilityPolicy>(
		            [](EntityId observer, std::span<const EntityState> entities)
		            {
			            std::vector<EntityId> ids;
			            for (const auto& entity : entities)
			            {
				            if (entity.id != observer)
				            {
					            ids.push_back(entity.id);
				            }
			            }
			            return ids;
		            })};
	}

	void SendReply(helix::Session& session, const msg::ServerPacket& packet,
	               const helix::protocol::IServerPacketSerializer& serializer)
	{
		std::string value;
		if (!serializer.EncodeServer(packet, value))
		{
			session.Close(helix::SessionCloseReason::IoError);
			return;
		}
		if (session.Send(helix::ByteSpan(reinterpret_cast<const std::byte*>(value.data()), value.size())) !=
		    helix::Status::Ok)
		{
			session.Close(helix::SessionCloseReason::IoError);
		}
	}
}

template <class TWorld> class WorldApp final : public helix::IServerApp
{
  public:
	WorldApp(
	    const Config& config, Serializer serializer, std::unique_ptr<TWorld> field,
	    std::unique_ptr<TWorld> arena,
	    std::function<void(TWorld&, TWorld&)> step =
	        [](TWorld& a, TWorld& b)
	    {
		    a.Tick();
		    b.Tick();
	    },
	    bool singleArena = false)
	    : _serializer(std::move(serializer)), _field(std::move(field)), _arena(std::move(arena)),
	      _actions(config.protocolSerializer == "protobuf"), _tickMs(config.worldTickMs),
	      _step(std::move(step)), _singleArena(singleArena)
	{
	}

	~WorldApp() override
	{
		OnStop();
	}

	void OnStart(helix::Server& server) override
	{
		_ticker = std::jthread([this, &server](std::stop_token stop) { TickLoop(server, stop); });
	}

	void OnStop() override
	{
		if (_ticker.joinable())
		{
			_ticker.request_stop();
			_ticker.join();
		}
	}

	void OnConnect(helix::Session& session) override
	{
		auto& world = World(session.Id());
		if (!world.QueueAdd({session.Id(), {}, 100}))
		{
			session.Close(helix::SessionCloseReason::Kicked);
			return;
		}
		Reply(session, {msg::Version, 0, msg::Welcome{session.Id(), world.Id()}});
	}

	void OnDisconnect(helix::Session& session, helix::SessionCloseReason) override
	{
		if (!World(session.Id()).QueueRemove(session.Id()))
		{
			std::cerr << "world removal queue full: " << session.Id() << '\n';
		}
	}

	void OnMessage(helix::Session& session, helix::ByteSpan bytes) override
	{
		if (TryHandleMeadowAction(session, bytes))
		{
			return;
		}

		msg::ClientPacket request;
		if (!_serializer->DecodeClient(bytes, request))
		{
			Reply(session, msg::MakeReply(0, msg::ReplyStatus::Invalid));
			return;
		}
		if (!msg::IsValid(request))
		{
			Reply(session, msg::MakeReply(request.requestId, msg::ReplyStatus::Invalid));
			return;
		}

		auto& world = World(session.Id());
		if (const auto* move = std::get_if<msg::Move>(&request.body))
		{
			const auto& destination = *move->destination;
			const bool queued =
			    world.QueueMove({session.Id(), {destination.x, destination.y, destination.z}});
			ReplyQueued(session, request.requestId, queued);
		}
		else if (const auto* attack = std::get_if<msg::Attack>(&request.body))
		{
			const bool queued = world.QueueAttack({session.Id(), attack->targetEntityId});
			ReplyQueued(session, request.requestId, queued);
		}
		else
		{
			ReplyState(session, world, request.requestId);
		}
	}

  private:
	void TickLoop(helix::Server& server, std::stop_token stop)
	{
		std::mutex mutex;
		std::condition_variable_any wake;
		std::unique_lock lock(mutex);
		while (!stop.stop_requested())
		{
			try
			{
				_step(_singleArena ? *_arena : *_field, *_arena);
			}
			catch (const std::exception& error)
			{
				std::cerr << "World tick failure: " << error.what() << std::endl;
				server.Stop();
				return;
			}
			wake.wait_for(lock, stop, std::chrono::milliseconds(_tickMs), [] { return false; });
		}
	}

	bool TryHandleMeadowAction(helix::Session& session, helix::ByteSpan bytes)
	{
#ifdef HELIX_HAS_MEADOW
		if constexpr (std::is_same_v<TWorld, helix::meadow::World>)
		{
			constexpr std::string_view prefix = "HMA1";
			if (!_actions || bytes.size() < prefix.size())
			{
				return false;
			}
			const std::string_view raw(reinterpret_cast<const char*>(bytes.data()), bytes.size());
			if (!raw.starts_with(prefix))
			{
				return false;
			}

			const auto payload = raw.substr(prefix.size());
			const auto reply = helix::meadow::HandleAction(World(session.Id()), session.Id(), payload);
			const helix::ByteSpan response(reinterpret_cast<const std::byte*>(reply.data()), reply.size());
			if (session.Send(response) != helix::Status::Ok)
			{
				session.Close(helix::SessionCloseReason::IoError);
			}
			return true;
		}
#endif
		return false;
	}

	void ReplyQueued(helix::Session& session, std::uint64_t requestId, bool queued)
	{
		const auto status = queued ? msg::ReplyStatus::Queued : msg::ReplyStatus::Busy;
		Reply(session, msg::MakeReply(requestId, status));
	}

	void ReplyState(helix::Session& session, TWorld& world, std::uint64_t requestId)
	{
		const auto snapshot = world.Snapshot();
		const auto entity = std::find_if(snapshot->entities.begin(), snapshot->entities.end(),
		                                 [&](const auto& e) { return e.id == session.Id(); });
		if (entity == snapshot->entities.end())
		{
			Reply(session, msg::MakeReply(requestId, msg::ReplyStatus::Pending));
			return;
		}
		msg::State state{entity->id,
		                 msg::Position{entity->position.x, entity->position.y, entity->position.z},
		                 entity->health, world.VisibleTo(session.Id()), snapshot->tick};
		Reply(session, {msg::Version, requestId, std::move(state)});
	}

	void Reply(helix::Session& session, const msg::ServerPacket& packet)
	{
		SendReply(session, packet, *_serializer);
	}

	TWorld& World(EntityId id)
	{
		return (!_singleArena && (id & 1)) ? *_field : *_arena;
	}

	Serializer _serializer;
	std::unique_ptr<TWorld> _field;
	std::unique_ptr<TWorld> _arena;
	bool _actions;
	std::uint32_t _tickMs;
	std::function<void(TWorld&, TWorld&)> _step;
	bool _singleArena;
	std::jthread _ticker;
};

namespace
{
	Serializer CreateSerializer(const Config& config)
	{
		helix::protocol::SerializerRegistry serializers;
#ifdef HELIX_HAS_FLATBUFFERS
		helix::protocol::RegisterFlatBuffers(serializers);
#endif
		return serializers.Create(config.protocolSerializer);
	}

#ifdef HELIX_HAS_MEADOW
	using namespace helix::meadow;

	struct MeadowOptions
	{
		bool singleArena;
		bool raid;
		bool probeLocks;
	};

	MeadowOptions ReadMeadowOptions(std::span<char*> args)
	{
		const std::string_view mode = args.empty() ? "" : args.front();

		const bool raid = mode == "--raid-stats";
		const bool singleArena = raid || mode == "--arena-stats";
		const bool probeLocks = singleArena && args.size() == 2 && std::string_view(args[1]) == "--probe-locks";
		return {singleArena, raid, probeLocks};
	}

	void WriteTickStats(const World& arena, const MeadowOptions& options, const Result& result,
	                    std::int64_t timestampMs, double elapsedUs)
	{
		const auto snapshot = arena.Snapshot();
		std::cout << "T," << timestampMs << ',' << snapshot->tick << ',' << snapshot->entities.size() << ','
		          << elapsedUs << ',' << result.aiUs << ',' << result.jobs << ',' << result.counts.processed
		          << ',' << result.counts.applied << ',' << result.counts.rejected << ',' << result.thoughts
		          << ',' << result.candidates << ',' << result.attacks << ',' << result.recovers << ','
		          << result.bursts << ',' << result.revives;
		if (options.raid || options.probeLocks)
		{
			std::uint64_t damage = 0, activeTargets = 0;
			if (options.raid)
			{
				const auto& entities = snapshot->entities;
				auto it = std::lower_bound(entities.begin(), entities.end(), RaidFirst,
				                           [](const auto& e, EntityId id) { return e.id < id; });
				for (; it != entities.end() && it->id < RaidFirst + RaidTargets; ++it)
				{
					damage += RaidHealth - it->health;
					activeTargets += it->health < RaidHealth;
				}
			}
			std::cout << ',' << result.locks.attempts << ',' << result.locks.misses << ','
			          << result.locks.waitNs << ',' << result.targetLocks.attempts << ','
			          << result.targetLocks.misses << ',' << result.targetLocks.waitNs << ',' << damage << ','
			          << activeTargets;
		}
		std::cout << std::endl;
	}

	void TickMeadow(Driver& driver, const MeadowOptions& options, World& field, World& arena)
	{
		if (!options.singleArena)
		{
			World* worlds[]{&field, &arena};
			driver.Tick(worlds);
			return;
		}

		World* worlds[]{&arena};
		const auto timestampMs = std::chrono::duration_cast<std::chrono::milliseconds>(
		                             std::chrono::system_clock::now().time_since_epoch())
		                             .count();
		const auto start = Clock::now();
		const auto result = driver.Tick(worlds);
		const auto elapsedUs = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
		WriteTickStats(arena, options, result, timestampMs, elapsedUs);
	}

	helix::ServerAppPtr CreateMeadowApp(const Config& config, Serializer serializer, MeadowOptions options)
	{
		if (options.singleArena && (config.engine.ip != "127.0.0.1" || config.engine.transport != "tcp"))
		{
			throw std::invalid_argument("Arena measurements require loopback TCP");
		}

		auto driver = std::make_shared<Driver>(config, options.probeLocks);
		auto arena = std::make_unique<World>(2, true, config);
		if (options.raid)
		{
			for (std::size_t i = 0; i < RaidTargets; ++i)
			{
				if (!arena->QueueAdd({RaidFirst + i, {}, RaidHealth}))
				{
					throw std::runtime_error("Raid target queue full");
				}
			}
		}

		auto field = options.singleArena ? nullptr : std::make_unique<World>(1, false, config);
		auto step = [driver, options](World& field, World& arena)
		{
			TickMeadow(*driver, options, field, arena);
		};
		return std::make_unique<WorldApp<World>>(config, serializer, std::move(field), std::move(arena),
		                                         std::move(step), options.singleArena);
	}
#endif

	helix::ServerAppPtr CreateWorldApp(const Config& config, std::span<char*> options)
	{
		auto serializer = CreateSerializer(config);
		std::cout << "serializer=" << config.protocolSerializer << std::endl;

		if (config.worldExecution.starts_with("meadow_"))
		{
#ifdef HELIX_HAS_MEADOW
			return CreateMeadowApp(config, serializer, ReadMeadowOptions(options));
#else
			throw std::invalid_argument("Meadow requires HELIX_BUILD_TASKS=ON");
#endif
		}

		const WorldLimits limits{config.worldMaxEntities, config.worldMaxPendingCommands,
		                         config.worldMaxCommandsPerTick};
		if (config.worldExecution == "parallel")
		{
#ifdef HELIX_HAS_PARALLEL_MMO
			auto executor = CreateTaskflowWorldExecutor(config.worldWorkerThreads);
			const ParallelWorldOptions parallel{config.worldBatchSize, config.worldCellSize,
			                                    config.worldVisibilityRadius, config.worldMaxHitsPerTick};
			auto field =
			    std::make_unique<ParallelWorldInstance>(1, limits, Behaviors(false), parallel, executor);
			auto arena =
			    std::make_unique<ParallelWorldInstance>(2, limits, Behaviors(true), parallel, executor);
			return std::make_unique<WorldApp<ParallelWorldInstance>>(config, serializer, std::move(field),
			                                                         std::move(arena));
#else
			throw std::invalid_argument("parallel world requires HELIX_BUILD_PARALLEL_MMO=ON");
#endif
		}

		auto field = std::make_unique<WorldInstance>(1, limits, Behaviors(false));
		auto arena = std::make_unique<WorldInstance>(2, limits, Behaviors(true));
		return std::make_unique<WorldApp<WorldInstance>>(config, serializer, std::move(field),
		                                                 std::move(arena));
	}
}

int main(int argc, char** argv)
{
	try
	{
		helix::Server server;
		const auto* engine = server.GetConfig();
		if (!engine) { return static_cast<int>(helix::Status::ConfigError); }
		helix::testing::TestConfigLoader loader;
		const auto config = loader.Read(*engine);
		if (!config)
		{
			std::cerr << loader.GetError() << std::endl;
			return static_cast<int>(helix::Status::ConfigError);
		}

		const auto options = std::span<char*>(argv, static_cast<std::size_t>(argc)).subspan(1);
		auto app = CreateWorldApp(*config, options);
		std::cout << "world_execution=" << config->worldExecution << std::endl;

		g_server = &server;
		std::signal(SIGINT, Stop);
		std::signal(SIGTERM, Stop);
		return server.Run(std::move(app));
	}
	catch (const std::exception& error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}
