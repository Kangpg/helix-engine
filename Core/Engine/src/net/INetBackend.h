#pragma once
#include "../log/Log.h"

// 운영체제별 소켓 입출력을 같은 방식으로 처리한다.

#include <cstddef>
#include <cstdint>
#include <system_error>

namespace helix::net
{
	// 소켓 핸들
	using NativeHandle = std::uintptr_t;
	inline constexpr NativeHandle kInvalidHandle = static_cast<NativeHandle>(~0ull);

	// 입출력 처리 방식
	enum class IoBackendKind : std::uint8_t
	{
		Auto = 0,
		Iocp,
		IocpRio,
		Epoll,
	};

	[[nodiscard]] constexpr const char* ToString(IoBackendKind k) noexcept
	{
		switch (k)
		{
		case IoBackendKind::Auto:    return "auto";
		case IoBackendKind::Iocp:    return "iocp";
		case IoBackendKind::IocpRio: return "iocp+rio";
		case IoBackendKind::Epoll:   return "epoll";
		}
		return "unknown";
	}

	enum class IoOp : std::uint8_t { Accept, Recv, Send, Connect };

	// 비동기 입출력 요청 하나의 정보를 보관한다.
	struct IoContext
	{
		IoOp op = IoOp::Recv;
		NativeHandle handle = kInvalidHandle;  // 대상 소켓
		void* user = nullptr;                  // 요청을 보낸 객체
		std::byte* buffer = nullptr;
		std::uint32_t length = 0;

		// 새 연결을 받을 소켓
		NativeHandle acceptSocket = kInvalidHandle;

		virtual ~IoContext() = default;
	};

	// 입출력 결과나 워커를 깨우는 신호를 전달한다.
	struct IoCompletion
	{
		IoContext* ctx = nullptr;
		std::uint32_t bytesTransferred = 0;
		std::error_code error{};   // 작업 오류
	};

	struct BackendConfig
	{
		IoBackendKind kind = IoBackendKind::Auto;
		std::uint32_t maxConnections = 10000;
		std::uint32_t rioBufferSize = 16384;
		std::uint32_t rioCompletionQueueSize = 32768;
		std::shared_ptr<log::ILogger> logger;
	};

	class INetBackend
	{
	public:
		virtual ~INetBackend() = default;

		virtual bool Init(const BackendConfig& cfg) = 0;
		virtual void Shutdown() = 0;

		// 소켓을 등록한다.
		virtual bool Register(NativeHandle handle) = 0;
		// 새 연결을 받을 소켓을 만든다.
		virtual NativeHandle CreateAcceptSocket() = 0;
		virtual void CloseSocket(NativeHandle handle) = 0;

		// 입출력 요청에 필요한 공간을 할당한다.
		virtual IoContext* CreateContext(IoOp op) = 0;
		virtual void DestroyContext(IoContext* ctx) = 0;

		// 연결 수락과 송수신을 요청한다.
		virtual bool PostAccept(IoContext* ctx) = 0;
		virtual bool PostRecv(IoContext* ctx) = 0;
		virtual bool PostSend(IoContext* ctx) = 0;

		// 완료된 작업을 가져와 개수를 반환한다.
		virtual int Poll(IoCompletion* out, int maxOut, int timeoutMs) = 0;

		// 대기 중인 워커를 깨운다.
		virtual void Wake(int count = 1) = 0;

		// 사용 중인 입출력 방식의 이름을 반환한다.
		[[nodiscard]] virtual const char* Name() const noexcept = 0;
	};
}
