# 빌드와 검증

> 갱신: 2026-12-28. 모든 명령은 저장소 루트 기준이다. 과거 검증 이력은 [Phase 기록](phases/)에 보존한다.

## 요구 환경과 독립 빌드

C++은 CMake 3.21 이상·C++20 컴파일러가 필요하다. Windows 정본은 Visual Studio 2022 C++ 도구와 루트 프리셋이다. C#은 .NET 10 SDK, Python 검증 도구는 Python 3.10 이상을 사용한다. C++과 C#은 서로 빌드하거나 네이티브 DLL을 공유하지 않는다.

| 구성 | 기본값 | 의존성과 출력 |
|---|---|---|
| C++ Engine·기존 MMO | ON | 정적 `helix::helix`, `helix::mmo` |
| `HELIX_BUILD_PROTOCOL` | ON | 고정 Protobuf 36.2/protoc 사용. 샘플을 켜면 MMO 서버 포함 |
| `HELIX_BUILD_FLATBUFFERS` | ON | Protocol 사용 시 고정 FlatBuffers adapter |
| `HELIX_BUILD_KCP` | OFF | C++ 신뢰 UDP 전송. 활성화할 때만 고정된 [KCP 원본](https://github.com/skywind3000/kcp/tree/7346e366f1928dd727ecbb53253454fdaecaebb7)을 받아 SDK에 포함한다. |
| `HELIX_BUILD_CAPI` | OFF | C ABI 공유 라이브러리, C# 실행 경로와 별개 |
| `HELIX_BUILD_BENCHMARKS` | OFF | native 직렬화 benchmark |
| `HELIX_BUILD_PARALLEL_MMO` | OFF | Taskflow 4.1.0과 `helix::mmo_parallel`. 테스트와 도메인 벤치마크는 각각 테스트, 샘플 옵션을 따름 |
| `HELIX_BUILD_SAMPLES` | OFF | 샘플·데모 실행 파일(`03 Samples`) |
| `HELIX_BUILD_TESTS` | OFF | 테스트 실행 파일과 CTest 등록(`04 Tests`). `BUILD_TESTING=OFF`이면 생성하지 않음 |

루트와 `cpp/` 직접 구성, `add_subdirectory` 모두 샘플과 테스트를 명시적으로 켠다. 기존 CMake 캐시의 값은 유지된다. 외부 의존성을 처음 복원할 때 Git과 네트워크 연결이 필요하다. KCP 소스가 이미 있으면 `-DFETCHCONTENT_SOURCE_DIR_HELIX_KCP=<절대경로>`로 `ikcp.c`, `ikcp.h`, `LICENSE`가 있는 폴더를 지정할 수 있다.

## Windows C++

### 개발용 솔루션

저장소 루트에서 `./Setup.cmd`를 실행한다. `cmake/dependencies`가 Protobuf·Abseil·utf8_range와 protoc·FlatBuffers·flatc를 별도 빌드해 `build/helix-deps`에 설치한다. 엔진을 Debug와 Release로 빌드해 `build/SDK`에 설치하고 예제 솔루션까지 생성한다. 외부 패키지의 버전이나 빌드 도구가 바뀌면 다시 실행한다.

| 열 파일 | 용도 |
|---|---|
| `build/Helix/Helix.slnf` | 기본 4개 라이브러리와 활성화한 선택 모듈만 표시 |
| `build/GameServer/GameServer.slnf` | 설치한 SDK를 쓰는 독립 C++ 앱 한 개. F5로 실행 |
| `build/windows-x64/helix-engine.sln` | 별도 전체 검증 구성. 샘플, 테스트, 외부 의존성까지 확인 |

필터는 CMake가 생성한다. 원본 `.sln`에는 빌드 보조 프로젝트가 포함된다. 개발용 `windows-x64`와 기존 `windows-x64-engine-only` 프리셋은 사전 설치한 패키지를 사용한다. 개발용 SDK를 수정한 뒤에는 사용하는 구성에 맞춰 다시 설치하고 앱을 빌드한다.

```powershell
cmake --preset windows-x64
cmake --build --preset windows-release --parallel 4
cmake --install build/Helix --config Release --prefix build/SDK
cmake --build build/GameServer --config Release
```

Debug에서는 `windows-debug`와 `--config Debug`를 사용한다. 별도 SDK 소비자에게는 `build/SDK`와 `build/helix-deps` 두 경로를 `CMAKE_PREFIX_PATH`에 전달한다. gRPC·Kafka 모듈은 의존성을 별도 준비한 경우에만 `HELIX_BUILD_SERVICES=ON`으로 켠다.

### 전체 빌드와 테스트

`windows-x64-full`은 Setup 없이도 원본 의존성을 복원한다. 기존 통신 도구와 같은 `build/windows-x64`를 사용한다. Debug는 `windows-full-debug`와 `-C Debug`로 바꾼다.

```powershell
cmake --preset windows-x64-full
cmake --build --preset windows-full-release --parallel 4
ctest --test-dir build/windows-x64 -C Release --no-tests=error --output-on-failure
```

C++만 별도 디렉터리에서 구성할 때:

```powershell
cmake -S cpp -B build/cpp -DHELIX_BUILD_TESTS=ON -DHELIX_BUILD_SAMPLES=ON -G "Visual Studio 17 2022" -A x64
cmake --build build/cpp --config Release --parallel 8
ctest --test-dir build/cpp -C Release --output-on-failure
```

기존 코어/오프라인 MMO만 필요하면 새 디렉터리에 `-DHELIX_BUILD_PROTOCOL=OFF -DHELIX_BUILD_PARALLEL_MMO=OFF`를 지정한다. 이미 구성한 디렉터리의 선택 값은 CMake cache에 남으므로 필요한 ON/OFF 값을 명시한다.

## Linux C++

```sh
cmake -S cpp -B build/cpp-linux -DHELIX_BUILD_TESTS=ON -DHELIX_BUILD_SAMPLES=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/cpp-linux --parallel 2
ctest --test-dir build/cpp-linux --output-on-failure
```

Linux TCP는 epoll이며 Windows RIO는 사용할 수 없다. 선택 병렬 월드의 Windows/Linux CI 정의는 `.github/workflows/parallel-mmo-ci.yml`에 있다. 정의 추가와 실제 CI 성공은 별도다. 2026-11-03 병렬 실험의 로컬 Linux 실행은 미검증이다.

## 순수 C#

```powershell
dotnet build csharp/Helix.sln -c Release -m:1
dotnet run --project csharp/samples/Helix.Echo -c Release -- config/helix.toml
dotnet run --project csharp/tests/Helix.Tests -c Release
```

`helix.dll`이나 C++ 빌드 출력이 필요하지 않다. C# 테스트는 실행형 테스트 프로젝트다(`dotnet test`로는 실행되지 않는다). 샘플·테스트를 뺀 라이브러리 5개만 열거나 빌드하려면 솔루션 필터 `csharp/Helix.Engine.slnf`를 사용한다. 선택 직렬화 모듈은 [예제 메시지 계약](SERIALIZATION.md), 별도 benchmark 명령은 [성능 측정 가이드](BENCHMARKS.md)를 따른다. C++ 병렬 변경만 검증할 때 이 관리 빌드를 수행할 필요는 없다.

## 실제 통신과 성능

TCP echo 서버를 실행한 뒤 다른 터미널에서:

```powershell
python tools/echo_bot.py --port 5000 --clients 200 --messages 50 --size 256
python tools/echo_bot.py churn --port 5000 --clients 500 --rounds 20
```

MMO Python 도구 준비와 C++ 두 실행 모드 검증:

```powershell
python -m pip install --target build/protobuf-python -r tools/requirements-protobuf.txt
python tools/generate_protocol.py
python tools/verify_parallel_world.py --backend iocp_rio
# 빌드·다른 검증이 끝난 뒤 순차 측정
python tools/parallel_world_benchmark.py
```

`verify_parallel_world.py`는 로컬 C++ 순차·병렬 서버를 생성·종료하며 C#은 빌드하지 않는다. 기본 실행 파일 경로는 Windows Release다. 다른 빌드 디렉터리/플랫폼은 `--exe`, Linux는 `--backend epoll`을 전달한다. Python 생성에는 protoc 36.2가 필요하며 독립 빌드 경로는 `generate_protocol.py --protoc <경로>` 또는 `HELIX_PROTOC`로 지정한다.

두 엔진 출력을 모두 검증할 환경에서는 `python tools/verify_engines.py`를 사용한다. 통신 도구의 프로세스 강제 종료는 graceful shutdown 검증이 아니다. benchmark의 로컬 결과·실행 조건은 `out/`에 생성하며 Git에는 포함하지 않는다.

## 설치 소비자 검증

```powershell
cmake --install build/cpp --config Release --prefix D:/sdk/helix
```

외부 프로젝트에서 `find_package(helix CONFIG REQUIRED)`와 설치된 `helix::helix`·`helix::mmo`·선택 `helix::mmo_parallel`을 사용한다. 소비자 구성에 `-DCMAKE_PREFIX_PATH=D:/sdk/helix`를 전달한다. Protocol ON 설치물은 Protobuf 36.2.0 EXACT CMake 패키지를 찾는다. Protocol OFF SDK로 도메인 소비자를 검증하면 Protobuf 복원이 필요하지 않으며, 병렬 소비자에게 Taskflow 헤더를 노출하지 않는다.

## 선택 C++ 병렬 월드

```powershell
cmake --preset windows-x64-full -DHELIX_BUILD_PARALLEL_MMO=ON
cmake --build --preset windows-full-release --parallel 8
ctest --test-dir build/windows-x64 -C Release --output-on-failure
$env:HELIX_MMO__EXECUTION="parallel"
./build/windows-x64/Release/helix_world_server.exe config/helix.toml
# 서버 종료 후
Remove-Item Env:HELIX_MMO__EXECUTION
```

프로토콜 없이 도메인만 검증할 수도 있다.

```powershell
cmake -S cpp -B build/parallel -DHELIX_BUILD_TESTS=ON -DHELIX_BUILD_PROTOCOL=OFF -DHELIX_BUILD_PARALLEL_MMO=ON
cmake --build build/parallel --config Release --parallel 8
ctest --test-dir build/parallel -C Release --output-on-failure
```

이 구성에도 Taskflow 복원은 필요하다. 네트워크 샘플 `helix_world_server`는 Protocol ON에서 생성된다. 테스트와 benchmark는 [단계별 규칙과 측정 경계](PARALLEL_MMO.md)를 따른다.
