#pragma once

// =============================================================================
// 내부 추상화 #2 — 전송 계층 (TCP / KCP / QUIC)
//
// 세션/프레이밍 위에서 전송을 갈아끼운다. 동일 IServerApp이 전송과 무관하게
// 동작한다.
//   - TCP : INetBackend(IOCP/epoll)의 raw 소켓을 사용.
//   - KCP : HELIX_BUILD_KCP=ON 빌드에서 자체 UDP 소켓과 스레드를 사용.
//   - QUIC: 예약된 전송 종류이며 아직 구현하지 않음.
//
// 콜백은 ITransportSink(ServerCore가 구현)로 올라간다.
// =============================================================================

#include "helix/types.h"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace helix::net { class INetBackend; }

namespace helix::transport
{
	// 전송 수준 연결 식별자(코어의 SessionId와 1:1 매핑되기 전 단계).
	using ConnId = std::uint64_t;
	inline constexpr ConnId kInvalidConn = 0;

	// 전송 → 코어 방향 콜백.
	class ITransportSink
	{
	public:
		virtual ~ITransportSink() = default;
		virtual void OnAccepted(ConnId conn, const helix::Endpoint& remote) = 0;
		// 프레이밍 이전의 raw 바이트 스트림(또는 KCP/QUIC 단위). 누적/프레이밍은 코어가 담당.
		virtual void OnData(ConnId conn, helix::ByteSpan bytes) = 0;
		virtual void OnClosed(ConnId conn, helix::SessionCloseReason reason) = 0;
	};

	struct TransportConfig
	{
		helix::Endpoint bind{};            // 리슨 주소
		std::uint32_t backlog = 128;
		std::uint32_t maxConnections = 10000;
		// QUIC/KCP 등 전송별 세부는 구현에서 설정 객체를 추가로 읽는다.
	};

	class ITransport
	{
	public:
		virtual ~ITransport() = default;

		// 자체 소켓을 소유한 KCP에는 backend로 nullptr가 전달된다.
		virtual bool Init(const TransportConfig& cfg, ITransportSink& sink,
		                   helix::net::INetBackend* backend) = 0;
		virtual bool Listen() = 0;
		virtual void Stop() = 0;

		// 전송 큐로 바이트 송신(세션별 직렬화/백프레셔는 코어 또는 구현에서).
		virtual bool Send(ConnId conn, helix::ByteSpan bytes) = 0;
		virtual void Close(ConnId conn, helix::SessionCloseReason reason) = 0;

		[[nodiscard]] virtual helix::TransportType Kind() const noexcept = 0;
	};

	// 팩토리: 설정의 TransportKind에 따라 구현 생성.
	std::unique_ptr<ITransport> CreateTransport(helix::TransportType kind);
}
