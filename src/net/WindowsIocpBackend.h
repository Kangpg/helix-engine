#pragma once

// Windows에서 IOCP로 연결과 송수신을 처리한다.

#include "INetBackend.h"

#include <WinSock2.h>
#include <MSWSock.h>
#include <Windows.h>

#include <atomic>

namespace helix::net
{
	class IIocpCompletionSource
	{
	public:
		virtual ~IIocpCompletionSource() = default;
		virtual int Drain(IoCompletion* out, int capacity) = 0;
	};
	class WindowsIocpBackend final : public INetBackend
	{
	public:
		WindowsIocpBackend() = default;
		~WindowsIocpBackend() override;

		bool Init(const BackendConfig& cfg) override;
		void Shutdown() override;

		bool Register(NativeHandle handle) override;
		NativeHandle CreateAcceptSocket() override;
		void CloseSocket(NativeHandle handle) override;
		HANDLE CompletionPort() const noexcept { return _iocp; }
		void SetCompletionSource(ULONG_PTR key, IIocpCompletionSource* source) noexcept { _sourceKey = key; _source = source; }

		IoContext* CreateContext(IoOp op) override;
		void DestroyContext(IoContext* ctx) override;

		bool PostAccept(IoContext* ctx) override;
		bool PostRecv(IoContext* ctx) override;
		bool PostSend(IoContext* ctx) override;

		int Poll(IoCompletion* out, int maxOut, int timeoutMs) override;
		void Wake(int count = 1) override;

		[[nodiscard]] const char* Name() const noexcept override { return _name; }

		// 연결을 수락하는 함수 주소를 반환한다.
		[[nodiscard]] LPFN_ACCEPTEX AcceptExFn() const noexcept { return _acceptEx; }

	private:
		bool LoadAcceptEx();

		HANDLE _iocp = nullptr;
		LPFN_ACCEPTEX _acceptEx = nullptr;
		ULONG_PTR _sourceKey = 0;
		IIocpCompletionSource* _source = nullptr;
		const char* _name = "iocp";
		std::atomic<bool> _initialized{ false };
	};
}
