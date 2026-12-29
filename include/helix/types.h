#pragma once

// 서버와 앱이 함께 쓰는 기본 타입을 정의한다.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace helix
{
	using uint64 = std::uint64_t;
	using uint32 = std::uint32_t;
	using uint16 = std::uint16_t;
	using uint8 = std::uint8_t;
	
	using int64 = std::int64_t;
	using int32 = std::int32_t;
	using int16 = std::int16_t;
	using int8 = std::int8_t;

	// 세션 식별자
	using SessionId = uint64;

	inline constexpr SessionId kInvalidSessionId = 0;

	// 노드 번호와 일련번호를 합쳐 세션 ID를 만든다.
	inline constexpr int kSessionNodeShift = 40;
	inline constexpr SessionId kSessionSeqMask = (SessionId{ 1 } << kSessionNodeShift) - 1;

	[[nodiscard]] inline constexpr SessionId MakeSessionId(uint32 nodeId, uint64 seq) noexcept
	{
		return (static_cast<SessionId>(nodeId) << kSessionNodeShift) | (seq & kSessionSeqMask);
	}

	// 세션 ID에서 노드 번호를 꺼낸다.
	[[nodiscard]] inline constexpr uint32 NodeOf(SessionId id) noexcept
	{
		return static_cast<uint32>(id >> kSessionNodeShift);
	}

	// 메시지의 바이트 범위
	using ByteSpan = std::span<const std::byte>;

	// 전송 방식
	enum class TransportType : uint8
	{
		Tcp = 0,

		// Kcp는 HELIX_BUILD_KCP=ON으로 빌드한 C++ SDK의 신뢰 UDP 전송이다.
		Kcp,

		// UDP 기반 표준 프로토콜 (Microsoft의 msquic 라이브러리를 랩핑)
		// TLS 1.3 암호화가 프로토콜에 내장
		// 한 연결 안에서 여러 스트림을 독립적으로 굴리는 스트림 멀티플렉싱과, IP가 바뀌어도 연결을 유지하는 connection migration(모바일 망 전환에 유리)을 제공
		Quic,
	};

	// 세션 종료 사유
	enum class SessionCloseReason : uint8
	{
		Normal = 0,		// 정상 종료
		PeerClosed,		// 상대방의 연결 종료
		IdleTimeout,		// 유휴 시간 초과
		IoError,			// 통신 오류
		ProtocolError,	// 메시지 형식 오류
		ServerShutdown,	// 서버 종료
		Kicked,			// 앱의 종료 요청
	};

	// 서버 작업 결과
	enum class Status : int32
	{
		Ok = 0,
		ConfigError,        // 설정 오류
		AlreadyRunning,
		NotRunning,
		InvalidSession,
		BackpressureFull,   // 송신 큐 포화
		TransportError,
		InternalError,
	};
	// 통신 상대의 주소와 포트
	struct Endpoint
	{
		std::string ip;
		uint16 port = 0;
	};

	[[nodiscard]] constexpr std::string_view ToString(SessionCloseReason reason) noexcept
	{
		switch (reason)
		{
		case SessionCloseReason::Normal:         return "Normal";
		case SessionCloseReason::PeerClosed:     return "PeerClosed";
		case SessionCloseReason::IdleTimeout:    return "IdleTimeout";
		case SessionCloseReason::IoError:        return "IoError";
		case SessionCloseReason::ProtocolError:  return "ProtocolError";
		case SessionCloseReason::ServerShutdown: return "ServerShutdown";
		case SessionCloseReason::Kicked:         return "Kicked";
		}
		return "Unknown";
	}
}
