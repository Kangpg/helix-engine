# 빌드와 검증

## 코어 단독 빌드

C++20 컴파일러와 CMake 3.21 이상이 필요하다. Windows에서 Visual Studio 2022 C++ 도구를 설치한 뒤 루트에서 `./Setup.cmd core`를 실행하면 Debug와 Release SDK가 `build/CoreSDK`에 설치된다. 개발용 솔루션은 `build/Helix/Helix.slnf`다. 기본 코어는 운영체제 기본 통신 기능과 스레드를 사용한다.

[Core](../Core/CMakeLists.txt) 폴더만 복사해도 빌드할 수 있다. 아래 예시는 저장소 루트에서 시작한다.

```sh
cmake -S Core -B build/core-only -DCMAKE_BUILD_TYPE=Release
cmake --build build/core-only --config Release --parallel 4
cmake --install build/core-only --config Release --prefix build/CoreSDK
cmake -S GameServer -B build/game-only -Dhelix_DIR="$PWD/build/CoreSDK/lib/cmake/helix" -DCMAKE_BUILD_TYPE=Release
cmake --build build/game-only --config Release
```

다른 앱은 설치된 SDK를 CMake의 `CMAKE_PREFIX_PATH`에 지정하거나 `helix_DIR`에 SDK의 `lib/cmake/helix` 절대 경로를 지정한다.

```cmake
find_package(helix CONFIG REQUIRED)
target_link_libraries(GameServer PRIVATE helix::helix)
```

## 선택 모듈

루트 또는 `cpp`에서 구성할 때 필요한 옵션을 켠다. 선택 모듈마다 설치 패키지가 따로 있다. 같은 경로에 모듈을 설치해도 `find_package(helix)`는 모듈을 불러오지 않는다.

| 옵션 | 설치 패키지 | 링크 대상 |
|---|---|---|
| 기본 코어 | `helix` | `helix::helix` |
| `HELIX_BUILD_CAPI` | `helix` | `helix::helix_capi` |
| `HELIX_BUILD_TASKS` | `helixTasks` | `helix::tasks` |
| `HELIX_BUILD_PROTOCOL` | `helixProtocol` | `helix::protocol` |
| `HELIX_BUILD_SERVICES` | `helixServices` | `helix::services` |

Tasks 빌드는 Taskflow를 사용한다. Protocol은 Protobuf, Services는 Protobuf와 gRPC, RdKafka가 필요하다. 테스트와 샘플 또는 벤치마크를 처음 구성하면 Protocol이 기본으로 켜진다. MMO와 FlatBuffers 어댑터는 테스트용으로만 빌드한다.

### Kafka 로그 빌드

기본 `GameServer`는 코어만 링크한다. Kafka를 사용할 때는 `helixServices`를 설치하고 앱에서 `HELIX_GAME_KAFKA_LOGGING=ON`을 지정한다. 아래 예는 Windows에서 호환되는 Services 의존성과 protoc를 준비한 경우다. 설치 경로는 로컬에 맞춘다.

```powershell
$deps = "$PWD/build/services-deps/install"
$sdk = "$PWD/build/log-install"
cmake -S . -B build/log-services -G "Visual Studio 17 2022" -A x64 -DHELIX_BUILD_SERVICES=ON -DHELIX_BUILD_PROTOCOL=OFF "-DCMAKE_PREFIX_PATH=$deps" "-DHELIX_PROTOC_EXECUTABLE=$PWD/build/helix-deps/bin/protoc.exe"
cmake --build build/log-services --config Release --parallel 4
cmake --install build/log-services --config Release --prefix "$sdk"
cmake -S GameServer -B build/log-game-on -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=$sdk;$deps" -DHELIX_GAME_KAFKA_LOGGING=ON
cmake --build build/log-game-on --config Release
```

실행할 때 [출력 설정](CONFIGURATION.md#선택-kafka-출력)의 `sink`에 `kafka`를 포함하거나 `$env:HELIX_LOGGING__SINK = "console,file,kafka"`로 지정한다. `HELIX_BUILD_TESTS=ON`을 켠 Services 빌드에서는 `python Tests/Tools/verify_services.py --executable build/log-services/Release/helix_services_integration_test.exe`로 준비된 로컬 Kafka 브로커에서 송수신을 확인할 수 있다.

## Windows C++

### C++ 테스트 솔루션

저장소 루트에서 `./Setup.cmd`를 실행하면 코어를 먼저 설치하고 [GameServer](../GameServer/CMakeLists.txt)와 [테스트 프로젝트](../Tests/CMakeLists.txt)를 각각 구성한다. 처음에는 Git과 네트워크가 필요하다. 테스트 의존성은 `build/helix-deps`에서 가져오고 Tasks와 Protocol은 테스트 빌드에서 컴파일한다. 내부 구현을 확인하는 일부 테스트는 같은 버전의 코어 비공개 헤더를 사용한다.

| 열 파일 | 용도 |
|---|---|
| `build/Helix/Helix.slnf` | 네트워크 코어 |
| `build/GameServer/GameServer.slnf` | 설치된 SDK를 사용하는 앱 |
| `Tests/HelixTests.slnf` | 테스트, 샘플과 벤치마크. F5로 Meadow TCP 서버 시작 |

월드 서버는 `Tests/Config/meadow-tcp.toml`을 실행 파일 옆 `config/helix_setup.toml`로 복사한다. `helix_meadow_benchmark --check`는 모델별 동작을 비교한다. 코어 변경 후에는 SDK를 다시 설치한다.

```powershell
cmake --build build/Tests --config Release --parallel 4
ctest --test-dir build/Tests -C Release --no-tests=error --output-on-failure
```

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
python Tests/Tools/echo_bot.py echo --port 5000 --clients 200 --messages 50 --size 256
python Tests/Tools/echo_bot.py churn --port 5000 --clients 500 --rounds 20
```

MMO Python 도구 준비와 C++ 두 실행 모드 검증:

```powershell
python -m pip install --target build/protobuf-python -r Tests/Tools/requirements-protobuf.txt
python Tests/Tools/generate_protocol.py
python Tests/Tools/verify_parallel_world.py --backend iocp_rio
# 빌드·다른 검증이 끝난 뒤 순차 측정
python Tests/Tools/parallel_world_benchmark.py
```

`verify_parallel_world.py`는 로컬 C++ 순차·병렬 서버를 생성·종료하며 C#은 빌드하지 않는다. 기본 실행 파일 경로는 Windows Release다. 다른 빌드 디렉터리/플랫폼은 `--exe`, Linux는 `--backend epoll`을 전달한다. Python 생성에는 protoc 36.2가 필요하며 독립 빌드 경로는 `generate_protocol.py --protoc <경로>` 또는 `HELIX_PROTOC`로 지정한다.

두 엔진 출력을 모두 검증할 환경에서는 `python Tests/Tools/verify_engines.py`를 사용한다. 통신 도구의 프로세스 강제 종료는 graceful shutdown 검증이 아니다. benchmark의 로컬 결과·실행 조건은 `out/`에 생성하며 Git에는 포함하지 않는다.

## 설치 소비자 검증

```powershell
cmake --install build/cpp --config Release --prefix D:/sdk/helix
```

설치 경로를 `-DCMAKE_PREFIX_PATH=D:/sdk/helix`로 전달한다. 코어만 사용하는 앱은 `find_package(helix CONFIG REQUIRED)`로 `helix::helix`를 가져온다. `helixProtocol`을 추가로 사용하는 앱은 Protobuf 36.2.0 패키지도 준비한다.

## 선택 C++ 병렬 월드

```powershell
cmake --preset windows-x64-full -DHELIX_BUILD_PARALLEL_MMO=ON
cmake --build --preset windows-full-release --parallel 8
ctest --test-dir build/windows-x64 -C Release --output-on-failure
$env:HELIX_MMO__EXECUTION="parallel"
./build/windows-x64/Release/helix_world_server.exe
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
