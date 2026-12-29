# Phase 7 — C++ 선택 전송 KCP

> 최초 기록 2026-06-01 · 후속 검증 2026-12-29 · Windows x64에서 KCP 선택 빌드와 UDP 에코 검증 완료

## 2026-06-01 — 전송 추상화와 KCP 구현

동일한 `IServerApp`이 TCP와 KCP에서 동작하도록 전송 경로를 분리했다. 당시에는 원본 KCP를 저장소에 포함하는 방식을 택했고 런타임 검증은 이월했다.

### KCP 전송 (`ITransport` 구현)
- `src/transport/kcp/KcpTransport.{h,cpp}` — **신규**. ITransport 구현:
  - 전용 UDP 소켓과 수신·갱신 스레드를 사용한다. `INetBackend` 경로와 독립적으로 동작한다.
  - **remote 주소(sockaddr 바이트)로 연결 디먹스**. 새 주소 = 새 연결(`OnAccepted`). conv는 첫 패킷에서 `ikcp_getconv`.
  - `ikcp_input`→`ikcp_recv`로 조립한 바이트를 `OnData`. 송신은 `ikcp_send`+`ikcp_flush`, output 콜백이 `sendto`.
  - update 스레드가 10ms마다 `ikcp_update`(전 연결) + idle 타임아웃(기본 30s) 정리→`OnClosed`.
  - `ikcp_nodelay(1,10,2,1)` + `wndsize(256,256)` 저지연 모드. ikcp는 비스레드안전 → 단일 mutex로 직렬화.
- `src/transport/TransportFactory.cpp` — **신규**: `CreateTransport(kind)` (kcp→KcpTransport, tcp→nullptr=코어 기존경로, quic→후속).

### 코어 전송 경로 배선
- `src/core/TransportSession.{h,cpp}` — **신규**: ITransport 기반 공개 `helix::Session` 구현. Send=프레이밍 후 `ITransport::Send`. **ServerCore가 shared_ptr로 소유**(콜백 재진입 Close 시 use-after-free 방지). FrameReader로 수신 디프레이밍.
- `src/core/ServerCore.{h,cpp}` — **수정**: `ITransportSink` 추가 구현(`OnAccepted/OnData/OnClosed`).
  - `_txMode = (transport != Tcp)`. TCP는 기존 Acceptor/Session/IOCP 워커 경로를 유지하고 KCP는 전용 스레드로 처리한다.
  - `Start`: 백플레인(scale-out) 연결을 **두 경로 공통**으로 앞당김. txMode면 transport Init/Listen + heartbeat.
  - `Run`(txMode): stop 대기 → `transport->Stop()`(전 연결 OnClosed→OnDisconnect) → 백플레인 정리.
  - `OnAccepted`→TransportSession 생성 + `MakeSessionId(nodeId,seq)`(NodeId 임베드 동일) + 디렉터리 RegisterSession + `OnConnect`. `OnData`→FrameReader→`OnMessage`. `OnClosed`→`OnDisconnect`+Unregister.
  - KCP 세션에도 `Find`와 `SessionCount`를 제공하고 노드 간 라우팅 경로를 연결했다.
- `samples/kcp_echo_client/main.cpp` — Windows용 KCP 클라이언트로 기존 `helix_echo_phase1` 서버에 프레임을 보내 응답 순서와 내용을 대조한다.

## 2026-12-29 — 원본 소스 제거와 선택 빌드

- 저장소에서 원본 KCP 소스를 제거했다. `cpp/CMakeLists.txt`의 `HELIX_BUILD_KCP` 기본값은 `OFF`다. 기본 TCP 빌드에서는 KCP를 내려받거나 컴파일하지 않는다.
- `-DHELIX_BUILD_KCP=ON`이면 `cpp/Helix.Engine/CMakeLists.txt`에서 CMake `FetchContent`로 [skywind3000/kcp](https://github.com/skywind3000/kcp/tree/7346e366f1928dd727ecbb53253454fdaecaebb7)의 고정 커밋 `7346e366f1928dd727ecbb53253454fdaecaebb7`을 자동 복원한다. 엔진에 `ikcp.c`와 전송 어댑터를 포함하고 SDK에 MIT 라이선스를 설치한다.
- 실행 시 `[network]`의 `transport = "kcp"` 또는 `HELIX_NETWORK__TRANSPORT=kcp`로 KCP를 선택한다. 비활성 빌드는 이 설정을 거부한다.

### 검증 상태

Windows x64 Release에서 두 구성 모두 `HELIX_BUILD_PROTOCOL=OFF`, C ABI·샘플·테스트 ON으로 빌드했다.

| 구성 | CTest | 통신 및 설정 |
|---|---|---|
| 저장소 루트, KCP 기본 OFF | 3/3 통과 | TCP 에코 성공. KCP 요청 시 `ConfigError`로 종료(코드 1) |
| `cpp/` 직접 구성, KCP ON | 3/3 통과 | 고정 커밋 자동 복원 확인. UDP 기반 KCP 에코 128바이트 200/200건 성공, 불일치 0건 |

이번에는 Linux와 Redis 다중 노드 연동을 실행하지 않았다. QUIC(Phase 7b), KCP의 단일 mutex 경합 개선, C# KCP 지원은 후속 작업이다.

## 관련 문서
- [빌드와 검증](../BUILD.md) · [설정](../CONFIGURATION.md) · [이전 단계](PHASE6.md)
