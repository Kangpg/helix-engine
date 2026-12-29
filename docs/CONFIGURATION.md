# 설정 레퍼런스

> 갱신: 2026-12-28. 범용 엔진의 연결·버퍼·프레이밍·로그 설정과 선택 모듈의 설정을 설명한다. 현재 지원 범위는 [README](../README.md)를 따른다. C#에는 platform backend 설정이 적용되지 않으며 cluster와 C++ 병렬 실행 설정은 미지원이다.

Helix는 **코드 밖 설정**을 원칙으로 한다. 레이어링(12-factor):

```
코드 기본값  →  TOML 파일  →  환경변수 오버라이드
```

- C++ `helix::Server` 기본 생성자가 실행 파일 옆의 `config/helix_setup.toml`을 자동으로 읽는다. 파일을 열 수 없거나 검증에 실패하면 `Run()`은 `Status::ConfigError`를 반환한다. GameServer 원본은 [GameServer/config/helix_setup.toml](../GameServer/config/helix_setup.toml)이다. HelixTests의 월드 서버는 [meadow-tcp.toml](../Tests/Config/meadow-tcp.toml), 일반 C++ 샘플 빌드는 [helix.toml](../config/helix.toml)을 같은 이름으로 배치한다.
- `Server::GetConfig()`는 서버 생성 시 검증한 설정을 반환한다. 호출할 때 파일과 환경변수를 다시 읽지 않는다. 반환값은 서버가 소유하는 읽기 전용 포인터이며 설정 오류 시 `nullptr`다. 서버가 파괴되거나 다른 서버로 교체된 뒤에는 이전 포인터를 사용하지 않는다.
- C++ 코어는 네트워크, 로그, 종료와 클러스터 설정을 검증한다. MMO, Meadow, 작업 스케줄러, DB, 서비스와 직렬화 설정은 [테스트 설정](../Tests/Config/TestConfig.h)으로 옮겼다. 이전에 해당 필드를 읽던 C++ 앱은 자체 설정 타입을 사용한다. `EngineConfig::Value`는 호출 시 환경변수를 먼저 조회한 뒤 이미 읽은 파일의 값과 기본값을 차례로 확인한다.
- 기존 `Server::LoadConfig("config/helix.toml")`은 지정한 경로를 사용한다. 상대 경로는 작업 디렉터리 기준이며, 파일이 없으면 기본값과 환경변수를 사용한다.
- 환경변수 규칙: **`HELIX_<SECTION>__<KEY>`** (대문자, 구분자는 언더스코어 **2개**).
  - 예: `HELIX_NETWORK__PORT=6000`, `HELIX_LOGGING__LEVEL=debug`, `HELIX_CLUSTER__ENABLED=true`
- 파서는 TOML/INI 공통 부분집합(`[section]` + `key = value`, `#`/`;` 주석, 인라인 주석 제거, 따옴표 해제)을 지원.
- 기동 시 **검증**한다. 실패하면 서버는 시작을 거부하고 `Status::ConfigError`로 종료(사유 로그).

bool 표기: `true/false`, `1/0`, `yes/no`, `on/off` 모두 허용.

---

## `[network]`

| 키 | 기본값 | 설명 |
|---|---|---|
| `ip` | `"0.0.0.0"` | 바인드 주소 |
| `port` | `5000` | 바인드 포트 (1..65535) |
| `transport` | `"tcp"` | TCP 전송 |
| `backend` | `"auto"` | `auto` \| `iocp` \| `iocp_rio` \| `epoll`. **C++ TCP 전용**, Windows IOCP/RIO·Linux epoll |
| `max_connections` | `10000` | 최대 동시 연결 |
| `backlog` | `128` | listen 백로그 (TCP) |
| `io_threads` | `0` | I/O 워커 스레드 수, `0`=CPU 코어 수 (TCP) |
| `concurrent_accepts` | `16` | 사전 게시 AcceptEx 수 (TCP) |

C++은 `network.transport`가 `tcp`일 때만 시작한다. 다른 값을 지정하면 `Status::ConfigError`를 반환한다.

**backend(`auto`) 동작** — Windows auto/iocp는 일반 IOCP, Linux auto는 epoll이다. iocp_rio는 IOCP AcceptEx + 실제 RIO 송수신이며 초기화 실패를 기동 실패로 보고한다. C#은 자체 async TCP 경로라 RIO를 사용하지 않는다.

## `[rio]` — Windows C++ TCP

| 키 | 기본값 | 설명 |
|---|---:|---|
| `buffer_size` | `16384` | 컨텍스트별 등록 버퍼 크기, 양수 |
| `completion_queue_size` | `32768` | CQ 크기, 양수. RIO 선택 시 `max_connections * 2` 이상 |

`HELIX_RIO__*`로 덮어쓴다. 큰 송신은 여러 chunk로 이어서 전송한다.

## `[protocol]`

`serializer="protobuf"`가 기본이며 `HELIX_PROTOCOL__SERIALIZER`로 덮어쓴다. C++/C# 공통 `flatbuffers`, C# 전용 `memorypack`을 선택할 수 있다. 이름은 C++ TestConfig와 C# EngineConfig에 저장하고 지원 여부는 앱의 SerializerRegistry에서 검사한다. 기동 시 고정하며 미등록 이름은 기동 실패다. Engine 바이트 framing과 별개이고 [wire/호환 규칙](SERIALIZATION.md)을 따른다.

## `[buffers]`

| 키 | 기본값 | 설명 |
|---|---|---|
| `recv_buffer_size` | `8192` | 세션당 수신 버퍼 바이트 |
| `max_send_queue` | `1024` | 세션당 송신 대기 한계. 초과 시 `Send`가 `Status::BackpressureFull` |

## `[framing]`

TCP는 **길이 프리픽스 프레이밍**으로 메시지 경계를 만든다.

| 키 | 기본값 | 설명 |
|---|---|---|
| `header_size` | `4` | 길이 헤더 바이트. `2` 또는 `4` |
| `big_endian` | `true` | 헤더 바이트 순서(네트워크 = big-endian) |
| `max_message_size` | `1048576` | 최대 메시지 바이트(과대/손상 패킷 가드). 초과 시 `ProtocolError`로 연결 종료 |

> 검증 봇(`Tests/Tools/echo_bot.py`)은 기본 4바이트 big-endian과 일치. 다르게 설정하면 `--header-size 2` / `--little`로 맞출 것.

## `[logging]`

C++에서 `sink`에 원하는 출력을 쉼표로 나열한다. `console`, `file`, `kafka` 중 한 가지 또는 여러 가지를 선택한다. `stdout`은 `console`의 이전 이름이고 `both`는 `console,file`과 같다. 같은 출력은 한 번만 사용한다. 미등록 출력, 빈 항목, 잘못된 숫자는 설정 오류로 처리한다.

| 키 | 코어 기본값 | 의미 |
|---|---|---|
| `level` | `"info"` | `debug`, `info`, `warn`, `error` 중 기록할 최소 수준 |
| `sink` | `"stdout"` | 출력 목록. 환경변수는 `HELIX_LOGGING__SINK` |
| `file` | `"helix.log"` | 파일 출력 경로. 상대 경로는 작업 디렉터리 기준 |
| `max_pending` | `4096` | 출력 대기 중인 로그 건수 상한 |
| `batch_size` | `256` | 한 배치의 최대 건수. 대기 상한보다 크면 대기 상한 적용 |
| `batch_bytes` | `65536` | 메시지 본문 바이트 합계가 이 값 이상이면 출력 |
| `flush_interval_ms` | `0` | 첫 로그부터 모으는 최대 시간. 0이면 추가 대기 없이 출력 |

건수, 바이트, 시간 중 먼저 도달한 조건으로 출력한다. 메시지를 나누지 않으므로 마지막 한 건으로 바이트 기준을 넘을 수 있다. Error가 들어오거나 로거가 정상 종료하면 추가 대기를 생략한다. 파일은 초기화 때 열고 각 배치 뒤에 flush한다. 대기 큐가 가득 차면 Debug와 Info는 생략하고 누락 건수를 기록한다. Warn과 Error는 호출 스레드가 표준 오류에 직접 쓴다.

[GameServer 설정](../GameServer/config/helix_setup.toml)의 기본 출력은 콘솔이고 대기 시간은 100ms다. 환경변수 `HELIX_LOGGING__BATCH_SIZE`, `HELIX_LOGGING__BATCH_BYTES`, `HELIX_LOGGING__FLUSH_INTERVAL_MS`로 덮어쓸 수 있다. 설정을 바꾼 뒤 설정 파일이 실행 파일 옆에 복사되도록 앱을 빌드하고 재시작한다.

### 선택 Kafka 출력

[Kafka 지원 빌드](BUILD.md#kafka-로그-빌드)에서 `sink`에 `kafka`를 추가한 경우에만 `[kafka_logging]`을 사용한다. 기존 서비스 이벤트용 `[kafka]`와 독립이다. 모듈을 빼고 빌드한 앱에서 `kafka`를 선택하면 시작 시 설정 오류를 반환한다.

```toml
[logging]
level = "info"
sink = "console,file,kafka"
file = "helix.log"
max_pending = 4096
batch_size = 256
batch_bytes = 65536
flush_interval_ms = 100

[kafka_logging]
brokers = "127.0.0.1:9092"
topic = "game.logs"
client_id = "game-server"
max_pending = 4096
max_message_bytes = 1048576
batch_messages = 10000
linger_ms = 5
delivery_timeout_ms = 5000
shutdown_timeout_ms = 5000
poll_interval_ms = 10
```

`batch_messages`와 `linger_ms`는 Kafka 프로듀서의 전송 배치에 적용한다. 예를 들어 `HELIX_KAFKA_LOGGING__TOPIC`으로 로그 토픽만 바꿀 수 있다. 로그 한 건을 기존 Protobuf `EventEnvelope` 한 건으로 보낸다. 키는 `client_id:node_id`이고 유형은 `log.info`처럼 로그 수준을 담는다. 본문은 원래 메시지다.

현재 어댑터는 로컬 테스트용 PLAINTEXT 연결을 사용한다. 브로커 장애나 전송 큐 포화 시 파일과 콘솔 출력은 계속되고 Kafka 전송 실패 누적 건수는 표준 오류에 표시된다. 실패한 로그를 디스크에 따로 저장하거나 재전송하지 않는다. 유실이 허용되지 않는 거래 기록에는 별도 저장 경로가 필요하다.

## `[db]` (C++)

| 키 | 기본값 | 환경변수 | 설명 |
|---|---:|---|---|
| `worker_threads` | 2 | `HELIX_DB__WORKER_THREADS` | 전용 워커 수 |
| `max_pending` | 1024 | `HELIX_DB__MAX_PENDING` | 대기 중이거나 실행 중인 작업의 합계 한도 |

세 항목 모두 양수다. 앱이 [워커 큐](TASKS.md)를 생성할 때 DB 설정을 전달한다. 기본 서버는 DB 연결이나 DB 워커를 자동으로 만들지 않는다.

## `[shutdown]`

| 키 | 기본값 | 설명 |
|---|---|---|
| `drain_timeout_ms` | `5000` | graceful 종료 예산(ms). native Windows는 초과 시 경고하고 세션/AcceptEx 취소 완료까지 소유자를 보존한다. 강제 deadline이 아니다. Linux는 기존 timeout 경로 |

## `[cluster]` — scale-out (선택)

기본 비활성(단일 노드). 활성 시 Redis 백플레인으로 노드 간 협업.

| 키 | 기본값 | 설명 |
|---|---|---|
| `enabled` | `false` | `true`면 백플레인 사용 |
| `backend` | `"redis"` | 현재 `redis`만 |
| `url` | `"redis://127.0.0.1:6379/0"` | Redis 접속 URL(`redis://host:port/db`) |
| `node_id` | `0` | 노드별 고유값(< 16777216). **SessionId 상위 24비트에 임베드**(전역 유일성·라우팅 대상 도출) |
| `session_ttl_sec` | `30` | 세션 디렉터리 엔트리 TTL(좀비 정리) |
| `heartbeat_ms` | `10000` | 디렉터리 TTL 갱신 주기. `session_ttl_sec*1000` 보다 작아야 함 |

- Redis 연결 실패 시 서버는 죽지 않고 **단일 노드로 폴백**한다.
- `node_id`는 노드마다 달라야 한다(같으면 SessionId 충돌). 다중 노드 예:
  ```
  노드0: HELIX_CLUSTER__ENABLED=true HELIX_CLUSTER__NODE_ID=0 HELIX_NETWORK__PORT=5000
  노드1: HELIX_CLUSTER__ENABLED=true HELIX_CLUSTER__NODE_ID=1 HELIX_NETWORK__PORT=5001
  ```
- 크로스노드 전달은 `Server::RouteToSession(sid, msg)`, 데이터 버전 브로드캐스트는 `Server::PublishDataVersion(...)`, 공유 KV는 `Server::ClusterKvSet/Get`. 자세한 건 [API.md](API.md).

## C++ 핸들러 스케줄러 설정 `[tasks]`

| 키 | 기본값 | 환경변수 | 의미 |
|---|---:|---|---|
| `worker_threads` | 4 | `HELIX_TASKS__WORKER_THREADS` | Parallel, Serial, Exclusive 공용 워커 수. 양수 |
| `room_threads` | 0 | `HELIX_TASKS__ROOM_THREADS` | Room 전용 스레드 수. 0은 비활성, 예제 파일은 2 |
| `max_pending` | 4096 | `HELIX_TASKS__MAX_PENDING` | 모든 모드에서 실행 중이거나 대기 중인 작업 수의 상한. 양수 |

세 값은 부호 없는 32비트 정수로 읽는다. 앱이 [스케줄러](TASKS.md)를 생성할 때 전달하며 실행 방식은 각 핸들러가 제출할 때 고른다. `[tasks]` 섹션 제목의 주석은 별도 줄에 쓴다.

## 선택 콘텐츠: `[mmo]` 실행 한도

`[mmo]`의 `max_entities=10000`, `max_pending_commands=4096`, `max_commands_per_tick=1024`, `tick_ms=50`을 사용한다. 각각 `HELIX_MMO__MAX_ENTITIES`, `HELIX_MMO__MAX_PENDING_COMMANDS`, `HELIX_MMO__MAX_COMMANDS_PER_TICK`, `HELIX_MMO__TICK_MS`로 덮어쓴다. 모두 양수이며 잘못된 MMO 정수값은 로드 오류다. C++ `TestConfig`와 C# `EngineConfig`는 동일 키를 사용하고 WorldLimits는 앱에서 이 값으로 구성한다.

C++ 전용 선택 병렬 실험은 다음 키를 추가한다. 동일한 `HELIX_MMO__*` 규칙으로 덮어쓴다.

| 키 | 기본값 | 의미·검증 |
|---|---:|---|
| `execution` | `"sequential"` | `sequential`, `parallel` 및 Meadow의 `meadow_room`, `meadow_parallel`, `meadow_graph`, TCP 비교의 `meadow_locked`, `meadow_sector` 및 엔티티 키 그래프의 `meadow_resource`. Meadow는 `HELIX_BUILD_TASKS=ON` 필요 |
| `worker_threads` | `4` | 프로세스에서 공유하는 콘텐츠 worker 수, 양수. I/O worker와 별도 |
| `batch_size` | `128` | 엔티티 배치 크기, 양수 |
| `cell_size` | `16.0` | XZ 셀 크기, 유한 양수 |
| `visibility_radius` | `50.0` | XYZ 거리 AOI 반경, 유한 0 이상 |
| `max_hits_per_tick` | `65536` | 단일·광역 피격 이벤트 계획 예산, 양수 |

잘못된 값은 C++ 설정 로드 오류다. `parallel`은 `HELIX_BUILD_PARALLEL_MMO=ON` 빌드를 요구하며 pool 구성은 기동 후 hot reload하지 않는다. 기본 C++ `WorldInstance`와 C# 실행 모드를 변경하는 값이 아니다. [단계별 의미와 소비 지점](PARALLEL_MMO.md)을 참고한다.

## `[meadow]` — C++ Meadow 샘플

`bots`는 월드마다 생성할 서버 AI 수다. 기본값 0이며 0~10000 사이에서 `mmo.max_entities`보다 작아야 한다. 환경 변수는 `HELIX_MEADOW__BOTS`다. 혼합 부하와 리플레이 설정을 참고한다.

---

## TCP·클러스터 설정 예시

아래는 일부 섹션의 예시다. `[mmo]`·`[protocol]`·`[rio]`를 포함한 전체 기본 설정은 추적 파일 [config/helix.toml](../config/helix.toml)을 기준으로 한다.

```toml
[network]
ip = "0.0.0.0"
port = 5000
transport = "tcp"
backend = "auto"           # auto | iocp | iocp_rio
max_connections = 10000
backlog = 128
io_threads = 0
concurrent_accepts = 16

[buffers]
recv_buffer_size = 8192
max_send_queue = 1024

[framing]
header_size = 4
big_endian = true
max_message_size = 1048576

[logging]
level = "info"
sink = "stdout"
file = "helix.log"

[shutdown]
drain_timeout_ms = 5000

[cluster]
enabled = false
backend = "redis"
url = "redis://127.0.0.1:6379/0"
node_id = 0
session_ttl_sec = 30
heartbeat_ms = 10000
```

배포 시: 이미지에는 기본값을 베이크하고, 배포별 값(포트/노드ID/Redis URL 등)은 환경변수로 주입한다.
