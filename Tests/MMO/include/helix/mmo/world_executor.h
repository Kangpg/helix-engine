#pragma once
#include <cstddef>
#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace helix::mmo
{
	struct WorldTask
	{
		std::function<void()> run;
		std::vector<std::size_t> predecessors;
	};

	// 작업을 실행하고 모두 끝난 뒤 오류를 전달한다.
	class IWorldExecutor
	{
	public:
		virtual ~IWorldExecutor() = default;
		virtual void Execute(std::span<const WorldTask> tasks) = 0;
	};

	// 같은 단계별 작업을 순차 또는 병렬로 실행한다.
	std::shared_ptr<IWorldExecutor> CreateSequentialWorldExecutor();
	std::shared_ptr<IWorldExecutor> CreateTaskflowWorldExecutor(std::size_t workers);
}
