#pragma once

// Redis 명령을 보내고 응답을 읽는다.

#include <cstdint>
#include <string>
#include <vector>

namespace helix::cluster
{
	// Redis 응답 한 건을 보관한다.
	struct RespValue
	{
		enum class Type : std::uint8_t { Nil, Simple, Error, Integer, Bulk, Array };

		Type type = Type::Nil;
		std::string str;
		long long integer = 0;
		std::vector<RespValue> elements;

		[[nodiscard]] bool IsNil() const noexcept { return type == Type::Nil; }
		[[nodiscard]] bool IsError() const noexcept { return type == Type::Error; }
	};

	// 한 번에 하나의 스레드가 Redis 연결을 사용한다.
	class RespConn
	{
	public:
		RespConn() = default;
		~RespConn();

		RespConn(const RespConn&) = delete;
		RespConn& operator=(const RespConn&) = delete;

		// Redis 서버에 연결한다.
		bool Connect(const std::string& host, std::uint16_t port, int recvTimeoutMs = 0);
		void Close() noexcept;
		[[nodiscard]] bool IsOpen() const noexcept;

		// 명령을 보내고 응답을 받는다.
		bool Command(const std::vector<std::string>& args, RespValue& out);

		// 응답을 기다리지 않고 명령을 보낸다.
		bool SendCommand(const std::vector<std::string>& args);

		// 응답 한 건을 읽는다.
		bool ReadReply(RespValue& out);

	private:
		bool SendAll(const char* data, std::size_t len);
		bool Fill();                       // 데이터를 더 받는다.
		bool ReadLine(std::string& line);  // 한 줄을 읽는다.
		bool ReadBytes(std::size_t n, std::string& out); // 지정한 길이의 데이터와 줄 끝 문자를 읽는다.
		bool ParseValue(RespValue& out);

		std::uintptr_t _sock = ~static_cast<std::uintptr_t>(0);
		std::string _rx;          // 수신 버퍼
		std::size_t _pos = 0;     // 다음에 읽을 위치
	};
}
