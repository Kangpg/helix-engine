// 다른 서버에 연결된 세션으로 메시지를 전달한다.

#include "helix/helix.h"

#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

using namespace helix;

namespace
{
	Server* g_server = nullptr;
	std::atomic<bool> g_run{ true };

	void OnSignal(int)
	{
		g_run.store(false);
		if (g_server != nullptr) { g_server->Stop(); }
	}

	void PutBe64(std::uint64_t v, std::byte* out)
	{
		for (int i = 0; i < 8; ++i)
		{
			out[i] = static_cast<std::byte>((v >> (8 * (7 - i))) & 0xFF);
		}
	}

	std::uint64_t GetBe64(const std::byte* p)
	{
		std::uint64_t v = 0;
		for (int i = 0; i < 8; ++i)
		{
			v = (v << 8) | static_cast<std::uint8_t>(p[i]);
		}
		return v;
	}
}

class RouteApp final : public IServerApp
{
public:
	void OnStart(Server& server) override { g_server = &server; }

	void OnConnect(Session& s) override
	{
		// 클라이언트에 세션 ID를 알려 준다.
		std::byte id[8];
		PutBe64(static_cast<std::uint64_t>(s.Id()), id);
		s.Send(ByteSpan(id, sizeof(id)));
		std::printf("[+] sid=%llu (node=%u)\n",
		            static_cast<unsigned long long>(s.Id()),
		            static_cast<unsigned>(NodeOf(s.Id())));
	}

	void OnMessage(Session& s, ByteSpan msg) override
	{
		if (msg.size() < 8 || g_server == nullptr)
		{
			return;
		}
		const SessionId target = static_cast<SessionId>(GetBe64(msg.data()));
		const ByteSpan payload(msg.data() + 8, msg.size() - 8);

		const Status st = g_server->RouteToSession(target, payload);
		if (st != Status::Ok)
		{
			std::printf("[route] sid=%llu -> %llu failed (status=%d)\n",
			            static_cast<unsigned long long>(s.Id()),
			            static_cast<unsigned long long>(target),
			            static_cast<int>(st));
		}
	}

	void OnDisconnect(Session&, SessionCloseReason) override {}
};

int main()
{
	auto server = Server::LoadConfig("./config/helix.toml");
	g_server = &server;
	std::signal(SIGINT, OnSignal);

	std::printf("Helix route sample (Phase 6 scale-out) — Ctrl-C로 graceful 종료\n");
	return server.Run(std::make_unique<RouteApp>());
}
