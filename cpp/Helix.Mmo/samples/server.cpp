#include "helix/helix.h"
#include "helix/engine_config.h"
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
#include <string_view>
namespace helix::meadow { std::string HandleAction(World&, EntityId, std::string_view); }
#endif
#include <functional>
#include <algorithm>
#include <condition_variable>
#include <csignal>
#include <iostream>
#include <thread>

using namespace helix::mmo;
namespace msg = helix::protocol::messages;
namespace
{
	helix::Server* g_server = nullptr;
	void Stop(int) { if (g_server) { g_server->Stop(); } }
	WorldBehaviors Behaviors(bool arena)
	{
		return {
			std::make_shared<DelegateMovementPolicy>([](const MovementContext& c) { return std::optional(c.request.destination); }),
			std::make_shared<DelegateCombatRules>([arena](const CombatContext&) -> std::optional<std::int32_t> { return arena ? std::optional<std::int32_t>(10) : std::nullopt; }),
			std::make_shared<DelegateVisibilityPolicy>([](EntityId observer, std::span<const EntityState> entities)
			{
				std::vector<EntityId> ids;
				for (const auto& entity : entities) { if (entity.id != observer) { ids.push_back(entity.id); } }
				return ids;
			})
		};
	}
	void SendReply(helix::Session& session, const msg::ServerPacket& packet, const helix::protocol::IServerPacketSerializer& serializer)
	{
		std::string value;
		if (!serializer.EncodeServer(packet, value)) { session.Close(helix::SessionCloseReason::IoError); return; }
		if (session.Send(helix::ByteSpan(reinterpret_cast<const std::byte*>(value.data()), value.size())) != helix::Status::Ok)
			{ session.Close(helix::SessionCloseReason::IoError); }
	}
}

// 포맷 독립 메시지를 월드 요청으로 변환한다. 직렬화 구현은 조립 지점에서 주입한다.
template<class TWorld>
class WorldApp final : public helix::IServerApp
{
public:
	WorldApp(const helix::config::EngineConfig& config, std::shared_ptr<const helix::protocol::IServerPacketSerializer> serializer,
		std::unique_ptr<TWorld> field, std::unique_ptr<TWorld> arena,
		std::function<void(TWorld&, TWorld&)> step = [](TWorld& a, TWorld& b) { a.Tick(); b.Tick(); },
		bool singleArena = false)
		: _serializer(std::move(serializer)), _field(std::move(field)), _arena(std::move(arena)),
		  _actions(config.protocolSerializer == "protobuf"), _tickMs(config.worldTickMs), _step(std::move(step)), _singleArena(singleArena) {}
	~WorldApp() override { OnStop(); }
	void OnStart(helix::Server&) override
	{
		_ticker = std::jthread([this](std::stop_token stop)
		{
			std::mutex mutex;
			std::condition_variable_any wake;
			std::unique_lock lock(mutex);
			while (!stop.stop_requested())
			{
				try { _step(_singleArena ? *_arena : *_field, *_arena); }
				catch (const std::exception& e)
				{
					std::cerr << "World tick failure: " << e.what() << std::endl;
					g_server->Stop();
					return;
				}
				wake.wait_for(lock, stop, std::chrono::milliseconds(_tickMs), [] { return false; });
			}
		});
	}
	void OnStop() override { if (_ticker.joinable()) { _ticker.request_stop(); _ticker.join(); } }
	void OnConnect(helix::Session& session) override
	{
		auto& world = World(session.Id());
		if (!world.QueueAdd({ session.Id(), {}, 100 })) { session.Close(helix::SessionCloseReason::Kicked); return; }
		Reply(session, { msg::Version, 0, msg::Welcome{ session.Id(), world.Id() } });
	}
	void OnDisconnect(helix::Session& session, helix::SessionCloseReason) override
	{
		// 큐 초과는 무시하지 않는다. 샘플은 운영자가 관찰할 수 있게 보고한다.
		if (!World(session.Id()).QueueRemove(session.Id())) { std::cerr << "world removal queue full: " << session.Id() << '\n'; }
	}
	void OnMessage(helix::Session& session, helix::ByteSpan bytes) override
	{
#ifdef HELIX_HAS_MEADOW
		if constexpr (std::is_same_v<TWorld, helix::meadow::World>)
		{
			if (_actions && bytes.size() >= 4)
			{
				std::string_view raw(reinterpret_cast<const char*>(bytes.data()), bytes.size());
				if (raw.starts_with("HMA1"))
				{
					const auto reply = helix::meadow::HandleAction(World(session.Id()), session.Id(), raw.substr(4));
					if (session.Send(helix::ByteSpan(reinterpret_cast<const std::byte*>(reply.data()), reply.size())) != helix::Status::Ok)
						{ session.Close(helix::SessionCloseReason::IoError); }
					return;
				}
			}
		}
#endif
		msg::ClientPacket request;
		if (!_serializer->DecodeClient(bytes, request))
			{ Reply(session, msg::MakeReply(0, msg::ReplyStatus::Invalid)); return; }
		if (!msg::IsValid(request))
			{ Reply(session, msg::MakeReply(request.requestId, msg::ReplyStatus::Invalid)); return; }
		auto& world = World(session.Id());
		if (const auto* move = std::get_if<msg::Move>(&request.body))
		{
			const auto& p = *move->destination;
			Reply(session, msg::MakeReply(request.requestId, world.QueueMove({ session.Id(), { p.x, p.y, p.z } })
				? msg::ReplyStatus::Queued : msg::ReplyStatus::Busy));
		}
		else if (const auto* attack = std::get_if<msg::Attack>(&request.body))
		{
			Reply(session, msg::MakeReply(request.requestId, world.QueueAttack({ session.Id(), attack->targetEntityId })
				? msg::ReplyStatus::Queued : msg::ReplyStatus::Busy));
		}
		else
		{
			const auto snapshot = world.Snapshot();
			const auto entity = std::find_if(snapshot->entities.begin(), snapshot->entities.end(), [&](const auto& e) { return e.id == session.Id(); });
			if (entity == snapshot->entities.end()) { Reply(session, msg::MakeReply(request.requestId, msg::ReplyStatus::Pending)); return; }
			msg::State state{ entity->id, msg::Position{ entity->position.x, entity->position.y, entity->position.z },
				entity->health, world.VisibleTo(session.Id()), snapshot->tick };
			Reply(session, { msg::Version, request.requestId, std::move(state) });
		}
	}
private:
	void Reply(helix::Session& session, const msg::ServerPacket& packet) { SendReply(session, packet, *_serializer); }
	std::shared_ptr<const helix::protocol::IServerPacketSerializer> _serializer;
	TWorld& World(EntityId id) { return (!_singleArena && (id & 1)) ? *_field : *_arena; }
	std::unique_ptr<TWorld> _field;
	std::unique_ptr<TWorld> _arena;
	bool _actions;
	std::uint32_t _tickMs;
	std::function<void(TWorld&, TWorld&)> _step;
	bool _singleArena;
	std::jthread _ticker;
};

int main(int argc, char** argv)
{
	const std::string path = argc > 1 ? argv[1] : "config/helix.toml";
	helix::config::ConfigLoader loader;
	const auto config = loader.Load(path);
	if (!config) { std::cerr << loader.GetError(); return 1; }
	helix::protocol::SerializerRegistry serializers;
#ifdef HELIX_HAS_FLATBUFFERS
	helix::protocol::RegisterFlatBuffers(serializers);
#endif
	std::shared_ptr<const helix::protocol::IPacketSerializer> serializer;
	try { serializer = serializers.Create(config->protocolSerializer); }
	catch (const std::exception& e) { std::cerr << e.what(); return 1; }
	std::cout << "serializer=" << config->protocolSerializer << std::endl;
	std::unique_ptr<helix::IServerApp> app;
	const WorldLimits limits{ config->worldMaxEntities, config->worldMaxPendingCommands, config->worldMaxCommandsPerTick };
	if (config->worldExecution.starts_with("meadow_"))
	{
#ifdef HELIX_HAS_MEADOW
		using namespace helix::meadow;
		const std::string_view option = argc >= 3 ? argv[2] : "";
		const bool raid = option == "--raid-stats";
		const bool single = raid || option == "--arena-stats";
		const bool probe = single && argc == 4 && std::string_view(argv[3]) == "--probe-locks";
		if (single && (config->ip != "127.0.0.1" || config->transport != "tcp"))
			{ std::cerr << "Arena measurements require loopback TCP"; return 1; }
		auto driver = std::make_shared<Driver>(*config,probe);
		auto arena = std::make_unique<World>(2,true,*config);
		if (raid)
		{
			for (std::size_t i=0; i<RaidTargets; ++i)
			{
				if (!arena->QueueAdd({RaidFirst+i,{},RaidHealth})) { std::cerr << "Raid target queue full"; return 1; }
			}
		}
		app = std::make_unique<WorldApp<World>>(*config, serializer,
			single ? nullptr : std::make_unique<World>(1, false, *config), std::move(arena),
			[driver,single,raid,probe](World& a, World& b)
			{
				World* worlds[]{ &a, &b };
				if (!single) { driver->Tick(worlds); return; }
				const auto stamp = std::chrono::duration_cast<std::chrono::milliseconds>(
					std::chrono::system_clock::now().time_since_epoch()).count();
				const auto start = Clock::now();
				const auto r = driver->Tick(std::span<World* const>(worlds+1,1));
				const double us = std::chrono::duration<double,std::micro>(Clock::now()-start).count();
				const auto state = b.Snapshot();
				std::cout << "T," << stamp << ',' << state->tick << ',' << state->entities.size() << ',' << us
					<< ',' << r.aiUs << ',' << r.jobs << ',' << r.counts.processed << ',' << r.counts.applied
					<< ',' << r.counts.rejected << ',' << r.thoughts << ',' << r.candidates << ',' << r.attacks
					<< ',' << r.recovers << ',' << r.bursts << ',' << r.revives;
				if (raid || probe)
				{
					std::uint64_t damage = 0, active = 0;
					if (raid)
					{
						const auto& all = state->entities;
						auto it = std::lower_bound(all.begin(),all.end(),RaidFirst,[](const auto& e, EntityId id) {return e.id < id;});
						for (; it!=all.end() && it->id<RaidFirst+RaidTargets; ++it)
						{
							damage += RaidHealth-it->health;
							active += it->health<RaidHealth;
						}
					}
					std::cout << ',' << r.locks.attempts << ',' << r.locks.misses << ',' << r.locks.waitNs
						<< ',' << r.targetLocks.attempts << ',' << r.targetLocks.misses << ',' << r.targetLocks.waitNs
						<< ',' << damage << ',' << active;
				}
				std::cout << std::endl;
			}, single);
#else
		std::cerr << "Meadow requires HELIX_BUILD_TASKS=ON\n";
		return 1;
#endif
	}
	else if (config->worldExecution == "parallel")
	{
#ifdef HELIX_HAS_PARALLEL_MMO
		auto executor = CreateTaskflowWorldExecutor(config->worldWorkerThreads);
		const ParallelWorldOptions options{ config->worldBatchSize, config->worldCellSize, config->worldVisibilityRadius, config->worldMaxHitsPerTick };
		app = std::make_unique<WorldApp<ParallelWorldInstance>>(*config, serializer,
			std::make_unique<ParallelWorldInstance>(1, limits, Behaviors(false), options, executor),
			std::make_unique<ParallelWorldInstance>(2, limits, Behaviors(true), options, executor));
#else
		std::cerr << "parallel world requires HELIX_BUILD_PARALLEL_MMO=ON\n";
		return 1;
#endif
	}
	else
	{
		app = std::make_unique<WorldApp<WorldInstance>>(*config, serializer,
			std::make_unique<WorldInstance>(1, limits, Behaviors(false)), std::make_unique<WorldInstance>(2, limits, Behaviors(true)));
	}
	std::cout << "world_execution=" << config->worldExecution << std::endl;
	auto server = helix::Server::LoadConfig(path);
	g_server = &server;
	std::signal(SIGINT, Stop); std::signal(SIGTERM, Stop);
	return server.Run(std::move(app));
}
