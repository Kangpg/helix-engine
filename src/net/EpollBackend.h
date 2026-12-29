#pragma once

// Linux에서 epoll로 소켓 입출력을 처리한다.

#include "INetBackend.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace helix::net
{
	class EpollBackend final : public INetBackend
	{
	public:
		EpollBackend() = default;
		~EpollBackend() override;

		bool Init(const BackendConfig& cfg) override;
		void Shutdown() override;

		bool Register(NativeHandle handle) override;
		NativeHandle CreateAcceptSocket() override { return kInvalidHandle; }
		void CloseSocket(NativeHandle handle) override;

		IoContext* CreateContext(IoOp op) override;
		void DestroyContext(IoContext* ctx) override;

		bool PostAccept(IoContext* ctx) override;
		bool PostRecv(IoContext* ctx) override;
		bool PostSend(IoContext* ctx) override;

		int Poll(IoCompletion* out, int maxOut, int timeoutMs) override;
		void Wake(int count = 1) override;

		[[nodiscard]] const char* Name() const noexcept override { return "epoll"; }

	private:
		// 소켓별로 대기 중인 입출력 요청을 보관한다.
		struct FdState
		{
			int fd = -1;
			IoContext* pendingRecv = nullptr;  // 수신 또는 연결 수락 요청
			IoContext* pendingSend = nullptr;  // 송신 요청
		};

		// 잠금을 잡은 상태에서 감시할 이벤트를 갱신한다.
		bool RearmLocked(FdState& st);

		// 요청을 저장하고 소켓 감시를 재개한다.
		bool ArmRecv(IoContext* ctx);
		bool ArmSend(IoContext* ctx);

		int _epfd = -1;
		int _wakefd = -1;                 // 워커를 깨우는 신호
		std::uint32_t _maxConnections = 0;

		std::mutex _mtx;
		std::unordered_map<int, std::unique_ptr<FdState>> _fds;  // 소켓별 상태
	};
}
