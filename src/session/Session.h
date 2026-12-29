#pragma once

// TCP 연결 하나의 송수신과 종료를 관리한다.

#include "helix/types.h"
#include "helix/session.h"
#include "../net/INetBackend.h"
#include "../proto/FrameCodec.h"

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <vector>

namespace helix { class IServerApp; }

namespace helix::core
{
	class SessionManager;

	class Session final : public helix::Session
	{
	public:
		Session(helix::SessionId id, net::NativeHandle sock,
		        net::INetBackend& backend, SessionManager& mgr,
		        std::uint32_t recvBufSize, const proto::FrameCodec& codec,
		        helix::IServerApp* app, const helix::Endpoint& remote,
		        std::uint32_t maxSendQueue);
		~Session() override;

		[[nodiscard]] helix::SessionId Id() const noexcept override { return _id; }
		helix::Status Send(helix::ByteSpan message) override;
		void Close(helix::SessionCloseReason reason) override;
		[[nodiscard]] helix::Endpoint Remote() const override { return _remote; }
		[[nodiscard]] helix::TransportType Transport() const noexcept override { return helix::TransportType::Tcp; }
		void SetUserData(void* p) noexcept override { _userData = p; }
		[[nodiscard]] void* GetUserData() const noexcept override { return _userData; }

		[[nodiscard]] net::NativeHandle Socket() const noexcept { return _sock; }
		bool Start();   // 연결을 알리고 수신을 시작한다.

		void AddRef() noexcept;
		void Release() noexcept;

		void OnRecvComplete(std::uint32_t bytes);
		void OnSendComplete(std::uint32_t bytes);

	private:
		bool PostRecv();
		// 길이 헤더가 붙은 메시지를 송신 큐에 넣는다.
		bool EnqueueRaw(std::vector<std::byte>&& framed);
		bool StartNextSendLocked();
		bool PostSendLocked();
		void OnData(const std::byte* data, std::uint32_t len);  // 완성된 메시지를 앱에 전달한다.

		helix::SessionId _id;
		std::atomic<net::NativeHandle> _sock;
		net::INetBackend& _backend;
		SessionManager& _mgr;

		proto::FrameCodec _codec;
		proto::FrameReader _reader;
		helix::IServerApp* _app;
		helix::Endpoint _remote;
		void* _userData = nullptr;
		std::uint32_t _maxSendQueue;

		net::IoContext* _recvCtx = nullptr;
		net::IoContext* _sendCtx = nullptr;
		std::vector<std::byte> _recvBuf;

		std::mutex _sendLock;
		std::mutex _ioLock; // 소켓 종료와 새 입출력 요청이 겹치지 않도록 한다.
		std::deque<std::vector<std::byte>> _sendQueue;
		std::vector<std::byte> _sendInFlight;
		bool _sendBusy = false;
		std::size_t _sendOffset = 0;

		std::atomic<int> _ref{ 1 };
		std::atomic<bool> _closed{ false };
	};
}
