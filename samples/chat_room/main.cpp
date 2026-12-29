// 접속 중인 모든 사용자에게 채팅 메시지를 보낸다.

#include "helix/helix.h"

#include <atomic>
#include <csignal>
#include <cstdio>
#include <memory>
#include <mutex>
#include <set>
#include <vector>

using namespace helix;

namespace
{
	Server* g_server = nullptr;
	void OnSignal(int) { if (g_server != nullptr) { g_server->Stop(); } }
}

class ChatApp final : public IServerApp
{
public:
	void OnStart(Server& s) override { g_server = &s; }

	void OnConnect(Session& s) override
	{
		std::size_t n;
		{
			std::lock_guard<std::mutex> lk(_mx);
			_members.insert(s.Id());
			n = _members.size();
		}
		std::printf("[+] join sid=%llu (members=%zu)\n",
		            static_cast<unsigned long long>(s.Id()), n);
	}

	void OnMessage(Session& /*from*/, ByteSpan msg) override
	{
		// 사용자 목록을 복사한 뒤 잠금을 풀고 전송한다.
		std::vector<SessionId> ids;
		{
			std::lock_guard<std::mutex> lk(_mx);
			ids.assign(_members.begin(), _members.end());
		}
		if (g_server == nullptr) { return; }
		for (const SessionId id : ids)
		{
			if (Session* peer = g_server->FindSession(id)) { peer->Send(msg); }
		}
	}

	void OnDisconnect(Session& s, SessionCloseReason) override
	{
		{
			std::lock_guard<std::mutex> lk(_mx);
			_members.erase(s.Id());
		}
		std::printf("[-] leave sid=%llu\n", static_cast<unsigned long long>(s.Id()));
	}

private:
	std::mutex _mx;
	std::set<SessionId> _members;
};

int main()
{
	auto server = Server::LoadConfig("./config/helix.toml");
	g_server = &server;
	std::signal(SIGINT, OnSignal);
	std::signal(SIGTERM, OnSignal);

	std::printf("Helix chat room — broadcast to all members. Ctrl-C/SIGTERM으로 종료\n");
	return server.Run(std::make_unique<ChatApp>());
}
