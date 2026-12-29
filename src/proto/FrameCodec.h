#pragma once

// 메시지 길이를 헤더에 쓰고 읽는다.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace helix::proto
{
	struct FrameCodec
	{
		std::uint32_t headerSize = 4;            // 헤더 길이
		bool bigEndian = true;                   // 상위 바이트부터 기록할지 결정한다.
		std::uint32_t maxMessageSize = 1u << 20; // 메시지 크기 제한
	};

	// 메시지 길이를 헤더에 기록한다.
	inline bool EncodeHeader(const FrameCodec& c, std::uint32_t len, std::byte* out)
	{
		if (len > c.maxMessageSize) { return false; }
		if (c.headerSize == 2)
		{
			if (len > 0xFFFFu) { return false; }
			if (c.bigEndian) { out[0] = std::byte((len >> 8) & 0xFF); out[1] = std::byte(len & 0xFF); }
			else { out[0] = std::byte(len & 0xFF); out[1] = std::byte((len >> 8) & 0xFF); }
		}
		else
		{
			if (c.bigEndian)
			{
				out[0] = std::byte((len >> 24) & 0xFF); out[1] = std::byte((len >> 16) & 0xFF);
				out[2] = std::byte((len >> 8) & 0xFF);  out[3] = std::byte(len & 0xFF);
			}
			else
			{
				out[0] = std::byte(len & 0xFF);        out[1] = std::byte((len >> 8) & 0xFF);
				out[2] = std::byte((len >> 16) & 0xFF); out[3] = std::byte((len >> 24) & 0xFF);
			}
		}
		return true;
	}

	inline std::uint32_t DecodeHeader(const FrameCodec& c, const std::byte* in)
	{
		auto b = [&](int i) { return static_cast<std::uint32_t>(std::to_integer<unsigned char>(in[i])); };
		if (c.headerSize == 2)
		{
			return c.bigEndian ? ((b(0) << 8) | b(1)) : ((b(1) << 8) | b(0));
		}
		return c.bigEndian ? ((b(0) << 24) | (b(1) << 16) | (b(2) << 8) | b(3))
		                   : ((b(3) << 24) | (b(2) << 16) | (b(1) << 8) | b(0));
	}

	// 나뉘어 도착한 데이터를 메시지로 조립한다.
	class FrameReader
	{
	public:
		explicit FrameReader(const FrameCodec& codec) : _codec(codec) {}

		// 길이를 확인하고 완성된 메시지마다 콜백을 호출한다.
		bool Feed(const std::byte* data, std::uint32_t len,
		          const std::function<void(const std::byte*, std::uint32_t)>& cb)
		{
			_buf.insert(_buf.end(), data, data + len);

			const std::size_t hs = _codec.headerSize;
			std::size_t pos = 0;
			while (_buf.size() - pos >= hs)
			{
				const std::uint32_t plen = DecodeHeader(_codec, _buf.data() + pos);
				if (plen > _codec.maxMessageSize)
				{
					_buf.clear();
					return false;
				}
				if (_buf.size() - pos < hs + plen)
				{
					break;  // 나머지 데이터를 기다린다.
				}
				cb(_buf.data() + pos + hs, plen);
				pos += hs + plen;
			}
			if (pos > 0)
			{
				_buf.erase(_buf.begin(), _buf.begin() + static_cast<std::ptrdiff_t>(pos));
			}
			return true;
		}

	private:
		FrameCodec _codec;
		std::vector<std::byte> _buf;
	};
}
