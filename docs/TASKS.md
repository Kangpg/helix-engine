# C++ 핸들러별 실행 모델

앱이 `IScheduler` 하나를 여러 맵과 핸들러에 공유하고, 작업을 제출할 때마다 `Execution`을 선택한다. 예를 들어 같은 서버에서 던전 틱은 룸 스레드가 처리하고, 경로 계산은 워커 풀에 보내고, 길드 가입은 플레이어와 길드 양쪽에 순서를 걸 수 있다.

| 제출 방식 | 실행과 순서 | 사용 예 |
|---|---|---|
| `Inline{}` | 호출 스레드에서 반환 전에 실행 | 짧은 입력 검사 |
| `Room{roomId}` | `roomId % roomThreads`로 선택한 고정 스레드의 FIFO | 스레드에 귀속된 룸 상태 |
| `Parallel{}` | 워커 풀에서 순서 제약 없이 실행 | 불변 스냅샷의 독립 계산 |
| `Serial{key}` | 한 키의 제출 순서를 유지하고 실행 워커는 바뀔 수 있음 | 플레이어 닉네임 변경 |
| `Exclusive{{a, b}}` | 지정한 모든 키의 선행 작업이 끝나면 풀에서 실행 | 거래, 길드 가입, 주변 섹터 갱신 |

**같은 스케줄러 안에서 Serial과 Exclusive가 키별 순서를 공유한다.** Room, Inline, Parallel은 이 순서에 참여하지 않는다. 룸 전용 상태를 다른 경로에서 직접 갱신하지 말고 해당 룸에 결과를 보내거나, 그 상태를 다루는 모든 작업을 동일한 자원 키로 보호한다. 룸 수가 스레드 수보다 많으면 여러 룸이 한 FIFO를 공유하므로 긴 작업이 같은 스레드의 다른 룸을 지연시킬 수 있다.

## 필요한 자원을 핸들러에 선언하기

```cpp
#include <helix/tasks/scheduler.h>
using namespace helix::tasks;

// 앱 시작 시 한 번 생성한다. config는 테스트 앱의 TestConfig다.
auto jobs = CreateScheduler({config->taskWorkers, config->taskRoomThreads, config->taskMaxPending});

// 핸들러에서 플레이어와 길드의 수명이 보장되는 핸들을 값으로 캡처한다.
Resource playerKey{1, playerId};
Resource guildKey{2, guildId};
auto joined = jobs->TrySubmit(Exclusive{{playerKey, guildKey}}, [player, guild] {
    if (player->CanJoin(*guild)) { guild->Join(*player); }
});
if (!joined.valid()) { return ReplyBusy(); }
// 완료 결과는 앱의 응답 처리 경로로 넘긴다.
```

- 키는 `Resource{kind, id, scope}`다. 앱이 자원 종류와 ID를 일관되게 부여한다. 맵 안에서만 유일한 섹터는 `{sectorKind, sectorId, instanceId}`로 구분하고, 여러 맵에서 공유하는 길드는 기본 scope 0을 쓴다.
- 스케줄러는 등록 잠금 안에서 각 키의 마지막 미완료 작업을 찾고, 중복을 제거해 Taskflow 의존성으로 연결한 뒤 새 작업을 각 키의 마지막 작업으로 기록한다. 동시에 제출하면 이 등록 순서가 기준이다. 사용자가 작성한 함수는 등록 잠금을 잡지 않고 실행한다.
- 길드 초대가 길드장·길드·멤버를 선언했다면 초대 후 공지 변경(길드장·길드)과 멤버 닉네임 변경(멤버)은 동시에 실행 가능하다. 탈퇴(길드·멤버)는 두 작업을 기다린다. 길드장 닉네임 변경(길드장)은 공지 변경만 기다린다.
- 3×3 섹터를 함께 수정한다면 9개 키를 모두 선언한다. 겹치는 작업은 순서가 생기고 떨어진 작업은 진행할 수 있다. 읽기 전용 접근도 같은 키를 선언하면 직렬화된다. 전체 틱의 결과를 한꺼번에 공개하는 규칙이 있다면 앱이 별도로 완료를 모아야 한다.

## 수명과 실패 처리

- `TrySubmit`은 모든 모드에서 실행 중인 작업과 대기 중인 작업을 합산한다. 한도 도달 또는 종료 시 유효하지 않은 future를 반환한다. 이때 앱은 과부하를 응답하거나 입력을 제한한다. 빈 함수, 빈 Exclusive 목록, 비활성 Room 제출은 잘못된 인자다.
- 작업 예외는 future의 `get()`에서 전달된다. 선행 실패 후에도 후속 작업은 실행되므로 가입 여부, 권한, 대상의 유효성 등은 작업 실행 시점에 다시 검사한다.
- `OnMessage`에서는 메시지와 세션 ID를 복사한다. 비동기 작업에 `Session&`나 `ByteSpan`을 보관하지 않는다. I/O 콜백과 워커에서 다른 작업을 기다리지 않는다.
- `Close()`는 신규 제출을 막고 즉시 반환한다. 제출자를 멈추고 소유 스레드에서 스케줄러를 파괴하면 이미 받은 작업을 마칠 때까지 기다린다. 작업이 참조하는 상태는 그때까지 유지한다.
- 기존 `WorldInstance`의 틱은 단일 writer다. [병렬 월드](PARALLEL_MMO.md)의 단계별 실행기와 이 모듈의 풀은 별개다. 두 기능을 함께 쓰면 두 풀과 룸 스레드의 총수를 고려한다.

## DB 작업을 워커 큐로 보내기

[핸들러 예제](../Tests/Tasks/handlers.cpp)의 `LoadGold`는 플레이어 ID로 모의 조회를 제출한다. 조회가 끝나면 게임 스케줄러의 `Serial` 작업이 플레이어의 수명을 확인하고 결과를 반영한다. 실제 서버에서는 재접속이나 다른 요청으로 상태가 바뀌었는지 세션 ID와 요청 버전도 확인한다.

```cpp
auto db = helix::CreateWorkerQueue({ config->dbWorkers, config->dbMaxPending });
auto pending = db->TrySubmit(playerId, [playerId, &repository]
{
	repository.Save(playerId);
});
if (!pending.valid()) { return Busy; }
```

- 작업에 키를 주면 같은 큐에서 같은 키로 접수한 작업끼리 순서를 지킨다. 담당 스레드는 바뀔 수 있다. 순서가 필요 없는 경우 `TrySubmit(job)`을 쓴다.
- 이 큐와 게임 스케줄러는 순서를 공유하지 않는다. DB 호출 중 게임 상태를 직접 수정하지 않는다. 입출력 콜백은 결과를 기다리지 않는다. 예제의 `get()`은 종료 시 메인 스레드에서 실행한다.
- 큐가 찼거나 닫혔거나 함수가 비어 있으면 유효하지 않은 future를 반환한다. 작업에서 발생한 예외는 future에 전달된다.
- 종료할 때 제출자를 먼저 멈춘다. `Close()`로 접수를 중단하고 소유 스레드에서 큐를 파괴하면 기존 작업이 끝날 때까지 기다린다. 결과를 받는 게임 스케줄러와 DB 의존 객체는 그동안 유지한다.

## 빌드와 확인

```powershell
cmake -S cpp -B build/tasks -G "Visual Studio 17 2022" -A x64 -DHELIX_BUILD_TASKS=ON -DHELIX_BUILD_PROTOCOL=OFF -DHELIX_BUILD_TESTS=ON -DHELIX_BUILD_SAMPLES=ON
cmake --build build/tasks --config Release --parallel 4
ctest --test-dir build/tasks -C Release -R "^task-" --no-tests=error --output-on-failure
./build/tasks/Release/helix_task_handlers.exe config/helix.toml
```

`HELIX_BUILD_TASKS`는 기본 OFF이며 병렬 월드 옵션과 독립적이다. Tasks를 설치한 뒤 `find_package(helixTasks CONFIG REQUIRED)` 후 `helix::tasks`를 링크한다. `ConfigLoader`도 사용하면 `find_package(helix CONFIG REQUIRED)`로 `helix::helix`를 추가한다. Taskflow는 구현 내부에서만 사용한다.

[설정](CONFIGURATION.md) | [공개 API](../Modules/Tasks/include/helix/tasks/scheduler.h) | [실행 예제](../Tests/Tasks/handlers.cpp) | [동시성 테스트](../Tests/Tasks/scheduler_test.cpp)
