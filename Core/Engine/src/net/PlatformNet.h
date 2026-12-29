#pragma once

// 운영체제별 소켓 함수와 타입의 차이를 처리한다.

#if defined(_WIN32)

#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <WinSock2.h>
#  include <WS2tcpip.h>
#  include <MSWSock.h>

#else

#  include <sys/socket.h>
#  include <sys/types.h>
#  include <sys/time.h>
#  include <netinet/in.h>
#  include <netinet/tcp.h>
#  include <arpa/inet.h>
#  include <netdb.h>
#  include <unistd.h>
#  include <fcntl.h>
#  include <cerrno>

// 소켓 핸들과 상수를 정의한다.
using SOCKET = int;
inline constexpr SOCKET INVALID_SOCKET = -1;
inline constexpr int    SOCKET_ERROR   = -1;
inline constexpr int    WSA_FLAG_OVERLAPPED = 0;

// Windows의 연결 수락 옵션을 정의한다.
#  ifndef SO_UPDATE_ACCEPT_CONTEXT
inline constexpr int SO_UPDATE_ACCEPT_CONTEXT = 0;
#  endif

inline int closesocket(SOCKET s) noexcept { return ::close(s); }
inline int WSAGetLastError() noexcept { return errno; }

// POSIX 소켓을 만든다.
inline SOCKET WSASocketW(int af, int type, int proto,
                         void* /*lpProtocolInfo*/, unsigned int /*group*/,
                         unsigned int /*flags*/) noexcept
{
	return ::socket(af, type, proto);
}

// Windows와 같은 초기화 함수를 제공한다.
struct WSADATA { int _unused; };
inline int WSAStartup(unsigned short /*version*/, WSADATA* /*data*/) noexcept { return 0; }
inline int WSACleanup() noexcept { return 0; }

#  ifndef MAKEWORD
#    define MAKEWORD(a, b) \
	((unsigned short)(((unsigned char)(a)) | ((unsigned short)((unsigned char)(b))) << 8))
#  endif

#endif
