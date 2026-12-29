#pragma once

// 클라이언트의 연결 요청을 받아 세션을 만든다.

#include "INetBackend.h"
#include "helix/types.h"

#include <cstdint>
#include <vector>
#include <atomic>
#include <mutex>

namespace helix::core { class SessionManager; }

namespace helix::net
{
	class Acceptor
	{
	public:
		Acceptor(INetBackend& backend, helix::core::SessionManager& mgr);
		~Acceptor();

		bool Listen(const helix::Endpoint& ep, std::uint32_t backlog, int concurrentAccepts);
		void Stop();
		std::uint32_t PendingCount() const noexcept { return _pendingAccepts.load(); }

		// 완료된 연결 요청을 처리한다.
		void OnAcceptComplete(IoContext* ctx, const std::error_code& ec);

	private:
		bool PostOneAccept(IoContext* ctx);
		[[nodiscard]] NativeHandle CreateAcceptSocket() const;

		INetBackend& _backend;
		helix::core::SessionManager& _mgr;
		NativeHandle _listen = kInvalidHandle;
		std::vector<IoContext*> _acceptCtxs;
		bool _stopped = false;
		std::mutex _acceptLock;
		std::atomic<std::uint32_t> _pendingAccepts{0};
	};
}
