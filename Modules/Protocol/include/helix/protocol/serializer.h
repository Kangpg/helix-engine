#pragma once
#include "messages.h"
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>

namespace helix::protocol
{
	// 요청과 응답을 바이트로 변환하고 복원한다.
	class IClientPacketSerializer
	{
	public:
		virtual ~IClientPacketSerializer() = default;
		virtual bool EncodeClient(const messages::ClientPacket&, std::string&) const = 0;
		virtual bool DecodeServer(std::span<const std::byte>, messages::ServerPacket&) const = 0;
	};
	class IServerPacketSerializer
	{
	public:
		virtual ~IServerPacketSerializer() = default;
		virtual bool DecodeClient(std::span<const std::byte>, messages::ClientPacket&) const = 0;
		virtual bool EncodeServer(const messages::ServerPacket&, std::string&) const = 0;
	};
	// 서버와 클라이언트의 변환 기능을 함께 제공한다.
	class IPacketSerializer : public IClientPacketSerializer, public IServerPacketSerializer
	{
	public:
		~IPacketSerializer() override = default;
		virtual std::uint8_t FormatId() const noexcept = 0;
	};
	class ProtobufSerializer final : public IPacketSerializer
	{
	public:
		std::uint8_t FormatId() const noexcept override { return 1; }
		bool EncodeClient(const messages::ClientPacket&, std::string&) const override;
		bool DecodeClient(std::span<const std::byte>, messages::ClientPacket&) const override;
		bool EncodeServer(const messages::ServerPacket&, std::string&) const override;
		bool DecodeServer(std::span<const std::byte>, messages::ServerPacket&) const override;
	};
	// 메시지의 형식과 방향을 구분한다.
	class WireSerializer final : public IPacketSerializer
	{
	public:
		explicit WireSerializer(std::shared_ptr<const IPacketSerializer> serializer);
		std::uint8_t FormatId() const noexcept override { return _serializer->FormatId(); }
		bool EncodeClient(const messages::ClientPacket&, std::string&) const override;
		bool DecodeClient(std::span<const std::byte>, messages::ClientPacket&) const override;
		bool EncodeServer(const messages::ServerPacket&, std::string&) const override;
		bool DecodeServer(std::span<const std::byte>, messages::ServerPacket&) const override;
	private:
		void Wrap(std::string&, std::uint8_t) const;
		bool Unwrap(std::span<const std::byte>&, std::uint8_t) const;
		std::shared_ptr<const IPacketSerializer> _serializer;
	};
	class SerializerRegistry
	{
		// 사용할 직렬화 방식을 미리 등록한다.
	public:
		using Factory = std::function<std::shared_ptr<const IPacketSerializer>()>;
		SerializerRegistry(); // 기본으로 Protobuf를 등록한다.
		void Register(std::string name, std::uint8_t formatId, Factory factory);
		std::shared_ptr<const IPacketSerializer> Create(const std::string& name = "protobuf") const;
	private:
		struct Entry { std::uint8_t id; Factory factory; };
		std::unordered_map<std::string, Entry> _factories;
	};
}
