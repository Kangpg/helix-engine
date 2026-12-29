#pragma once
#include "helix_mmo.pb.h"
#include "messages.h"
#include <cstddef>
#include <span>
#include <string>

namespace helix::protocol
{
	inline constexpr std::uint32_t kProtocolVersion = messages::Version;
	// 메시지의 형식을 변환한다.
	bool TryDecodeClient(std::span<const std::byte> bytes, wire::ClientPacket& packet);
	bool IsValid(const wire::ClientPacket& packet);
	bool TryEncode(const wire::ServerPacket& packet, std::string& bytes);
	wire::ServerPacket MakeReply(std::uint64_t requestId, wire::ReplyStatus status);
}
