#pragma once

// 서버 실행 중에 데이터 사본을 교체한다.

#include <atomic>
#include <cstdint>
#include <memory>
#include <utility>

namespace helix
{
	template <class T>
	class Snapshot
	{
	public:
		using Ptr = std::shared_ptr<const T>;

		Snapshot() = default;
		explicit Snapshot(Ptr initial) : _ptr(std::move(initial)) {}

		// 현재 데이터를 읽고 사용하는 동안 유지한다.
		[[nodiscard]] Ptr Load() const noexcept
		{
			return _ptr.load(std::memory_order_acquire);
		}

		// 새 데이터를 공개한다.
		void Store(Ptr next) noexcept
		{
			_ptr.store(std::move(next), std::memory_order_release);
		}

		// 새 데이터로 교체하고 이전 데이터를 반환한다.
		[[nodiscard]] Ptr Exchange(Ptr next) noexcept
		{
			return _ptr.exchange(std::move(next), std::memory_order_acq_rel);
		}

	private:
		std::atomic<Ptr> _ptr;
	};

	// 데이터와 버전을 함께 보관한다.
	template <class T>
	struct Versioned
	{
		std::uint64_t version = 0;
		std::shared_ptr<const T> data;
	};
}
