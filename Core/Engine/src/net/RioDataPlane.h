#pragma once
#include "WindowsIocpBackend.h"
#include <mutex>
#include <unordered_map>

namespace helix::net
{
	class RioDataPlane final : public IIocpCompletionSource
	{
	public:
		static constexpr ULONG_PTR CompletionKey = 0xFFFFFFFEull;
		~RioDataPlane();
		bool Init(HANDLE iocp, const BackendConfig& config);
		void Shutdown(); // 워커와 입출력이 끝난 뒤 자원을 해제한다.
		NativeHandle CreateAcceptSocket();
		bool Register(NativeHandle handle);
		void CloseSocket(NativeHandle handle);
		IoContext* CreateContext(IoOp op);
		void DestroyContext(IoContext* context);
		bool Post(IoContext* context);
		int Drain(IoCompletion* out, int capacity) override;
	private:
		std::shared_ptr<log::ILogger> _logger;
		RIO_EXTENSION_FUNCTION_TABLE _functions{};
		RIO_CQ _cq = RIO_INVALID_CQ;
		OVERLAPPED _notification{};
		ULONG _bufferSize = 0;
		std::mutex _requestLock; // 같은 큐에 송수신 요청이 동시에 들어가지 않도록 한다.
		std::mutex _completionLock;
		std::unordered_map<NativeHandle, RIO_RQ> _requests;
	};
}
