// 받은 메시지를 그대로 돌려준다.

#include "helix/helix.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <memory>
#include <string>
#include <thread>

using namespace helix;

namespace
{
	// 서버에서 교체할 배너 데이터를 보관한다.
	Snapshot<std::string> g_banner;

	Server* g_server = nullptr;
	std::atomic<bool> g_run{ true };

	void OnSignal(int)
	{
		g_run.store(false);
		if (g_server != nullptr) { g_server->Stop(); }
	}
}

class EchoApp final : public IServerApp
{
public:
	void OnConnect(Session& s) override
	{
		// 현재 배너를 읽는다.
		auto banner = g_banner.Load();
		std::printf("[+] sid=%llu  banner=\"%s\"\n",
		            static_cast<unsigned long long>(s.Id()),
		            banner ? banner->c_str() : "(none)");
	}

	void OnMessage(Session& s, ByteSpan msg) override
	{
		auto banner = g_banner.Load();
		(void)banner;
		s.Send(msg);
	}

	void OnDisconnect(Session&, SessionCloseReason) override {}
};

int main()
{
	g_banner.Store(std::make_shared<const std::string>("helix banner v0"));

	// 백그라운드에서 배너를 주기적으로 교체한다.
	std::thread swapper([]
	{
		int v = 1;
		while (g_run.load())
		{
			std::this_thread::sleep_for(std::chrono::seconds(2));
			g_banner.Store(std::make_shared<const std::string>("helix banner v" + std::to_string(v++)));
		}
	});

	auto server = Server::LoadConfig("./config/helix.toml");
	g_server = &server;
	std::signal(SIGINT, OnSignal);
	std::signal(SIGTERM, OnSignal);

	std::printf("Helix echo + hot-swap (Phase 5) — Ctrl-C/SIGTERM으로 graceful 종료\n");
	const int rc = server.Run(std::make_unique<EchoApp>());

	g_run.store(false);
	if (swapper.joinable()) { swapper.join(); }
	return rc;
}
