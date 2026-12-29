cmake_minimum_required(VERSION 3.21)
project(HelixTests LANGUAGES CXX)
if(CMAKE_CONFIGURATION_TYPES)
	# SDK의 빌드 구성을 사용한다.
	set(CMAKE_CONFIGURATION_TYPES "Debug;Release")
endif()

# 설치한 SDK를 불러온다.
get_filename_component(HELIX_SOURCE_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(HELIX_DEPS_PREFIX "${HELIX_SOURCE_ROOT}/build/helix-deps" CACHE PATH "Tools and libraries installed by Setup.cmd")
list(PREPEND CMAKE_PREFIX_PATH "${HELIX_SOURCE_ROOT}/build/SDK" "${HELIX_DEPS_PREFIX}")
find_package(helix CONFIG QUIET)
if(NOT helix_FOUND)
	message(FATAL_ERROR "Helix SDK not found. Run Setup.cmd at the repository root.")
endif()
foreach(module helix mmo mmo_parallel tasks protocol protocol_flatbuffers)
	if(NOT TARGET helix::${module})
		message(FATAL_ERROR "Missing helix::${module} in SDK. Run Setup.cmd at the repository root.")
	endif()
endforeach()

include("${HELIX_SOURCE_ROOT}/cmake/HelixIdeFolders.cmake")
enable_testing()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
if(MSVC)
	add_compile_options(/utf-8)
endif()
set(cpp "${HELIX_SOURCE_ROOT}/cpp")
set(mmo "${cpp}/Helix.Mmo")
set(config "${HELIX_SOURCE_ROOT}/config")

function(helix_check name target source)
	add_executable(${target} "${source}")
	target_link_libraries(${target} PRIVATE ${ARGN})
	add_test(NAME ${name} COMMAND ${target})
	set_tests_properties(${name} PROPERTIES TIMEOUT 90)
endfunction()

# Meadow 패킷 코드를 생성한다.
set(schema "${HELIX_SOURCE_ROOT}/protos/helix_meadow.proto")
set(protoc "${HELIX_DEPS_PREFIX}/bin/protoc${CMAKE_EXECUTABLE_SUFFIX}")
set(wire "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${wire}")
add_custom_command(OUTPUT "${wire}/helix_meadow.pb.cc" "${wire}/helix_meadow.pb.h"
	COMMAND "${protoc}" "--proto_path=${HELIX_SOURCE_ROOT}/protos" "--cpp_out=${wire}" "${schema}"
	DEPENDS "${schema}" "${protoc}" VERBATIM)

add_library(helix_meadow STATIC
	"${mmo}/samples/Meadow.cpp" "${mmo}/samples/Meadow.h" "${mmo}/samples/MeadowAI.h"
	"${mmo}/samples/MeadowMock.cpp" "${mmo}/samples/MeadowMock.h")
target_link_libraries(helix_meadow PUBLIC helix::mmo helix::tasks helix::helix)
add_executable(helix_world_server "${mmo}/samples/server.cpp" "${mmo}/samples/MeadowWire.cpp"
	"${wire}/helix_meadow.pb.cc" "${wire}/helix_meadow.pb.h" "${schema}"
	"${config}/meadow-tcp.toml")
target_include_directories(helix_world_server PRIVATE "${wire}")
target_compile_definitions(helix_world_server PRIVATE HELIX_HAS_MEADOW=1 HELIX_HAS_PARALLEL_MMO=1 HELIX_HAS_FLATBUFFERS=1)
target_link_libraries(helix_world_server PRIVATE helix_meadow helix::protocol_flatbuffers helix::mmo_parallel)
source_group("TCP" FILES "${config}/meadow-tcp.toml" "${schema}")
source_group("Generated" FILES "${wire}/helix_meadow.pb.cc" "${wire}/helix_meadow.pb.h")
add_executable(helix_meadow_benchmark "${mmo}/samples/meadow_benchmark.cpp"
	"${config}/meadow-replay.toml" "${config}/meadow-ai.toml")
target_link_libraries(helix_meadow_benchmark PRIVATE helix_meadow)
add_test(NAME meadow-model-parity COMMAND helix_meadow_benchmark --check)
set_tests_properties(meadow-model-parity PROPERTIES TIMEOUT 45)

helix_check(meadow-mock-logic helix_meadow_mock_test "${mmo}/tests/meadow_mock_test.cpp" helix_meadow)
set_target_properties(helix_world_server helix_meadow helix_meadow_benchmark helix_meadow_mock_test
	PROPERTIES FOLDER "01 Meadow")
set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT helix_world_server)
set_property(TARGET helix_world_server PROPERTY VS_DEBUGGER_COMMAND_ARGUMENTS
	"config/meadow-tcp.toml --arena-stats")
set_property(TARGET helix_meadow_benchmark PROPERTY VS_DEBUGGER_COMMAND_ARGUMENTS "--check")

# 작업과 월드 테스트를 등록한다.
helix_check(task-scheduler helix_tasks_test "${cpp}/Helix.Tasks/tests/scheduler_test.cpp" helix::tasks)
add_executable(helix_task_handlers "${cpp}/Helix.Tasks/samples/handlers.cpp")
target_link_libraries(helix_task_handlers PRIVATE helix::tasks helix::helix)
set_property(TARGET helix_task_handlers PROPERTY VS_DEBUGGER_COMMAND_ARGUMENTS "config/helix.toml")
add_test(NAME task-handlers COMMAND helix_task_handlers "${config}/helix.toml")
set_tests_properties(task-handlers PROPERTIES TIMEOUT 20
	ENVIRONMENT "HELIX_TASKS__WORKER_THREADS=3;HELIX_TASKS__MAX_PENDING=32"
	PASS_REGULAR_EXPRESSION "workers=3 room_threads=2 capacity=32 room_ticks=1 name=Knight")
helix_check(world-instance helix_world_test "${mmo}/tests/world_instance_test.cpp" helix::mmo)
helix_check(parallel-world helix_parallel_world_test "${mmo}/tests/parallel_world_test.cpp" helix::mmo_parallel helix::helix)
add_executable(helix_parallel_world_benchmark "${mmo}/samples/parallel_benchmark.cpp")
target_link_libraries(helix_parallel_world_benchmark PRIVATE helix::mmo_parallel helix::helix)
set_property(TARGET helix_parallel_world_benchmark PROPERTY VS_DEBUGGER_COMMAND_ARGUMENTS
	"config/meadow-tcp.toml 1024 20 3 4 distributed 50 16")
set_target_properties(helix_tasks_test helix_task_handlers helix_world_test helix_parallel_world_test
	helix_parallel_world_benchmark PROPERTIES FOLDER "02 Tasks and World")

# 네트워크 테스트를 등록한다.
helix_check(session-partial-send helix_session_partial_test session_partial_test.cpp helix::helix)
set(network helix_session_partial_test)
if(WIN32)
	helix_check(windows-iocp-rio helix_windows_backend_test windows_backend_test.cpp helix::helix)
	list(APPEND network helix_windows_backend_test)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	helix_check(epoll-backend helix_epoll_backend_test epoll_backend_test.cpp helix::helix)
	helix_check(echo-e2e helix_echo_e2e_test echo_e2e_test.cpp helix::helix)
	list(APPEND network helix_epoll_backend_test helix_echo_e2e_test)
endif()
foreach(target IN LISTS network)
	target_include_directories(${target} PRIVATE "${HELIX_SOURCE_ROOT}/src")
	set_property(TARGET ${target} PROPERTY FOLDER "03 Network")
endforeach()

# 패킷 테스트를 등록한다.
helix_check(protocol-buffers helix_protocol_test "${cpp}/Helix.Protocol/tests/protocol_test.cpp" helix::protocol)
helix_check(packet-serializers helix_serializer_test "${cpp}/Helix.Protocol/tests/serializer_test.cpp" helix::protocol_flatbuffers)
target_compile_definitions(helix_serializer_test PRIVATE HELIX_HAS_FLATBUFFERS=1)
set_target_properties(helix_protocol_test helix_serializer_test PROPERTIES FOLDER "04 Protocol")

# 직렬화 벤치마크를 등록한다.
add_library(helix_protocol ALIAS helix::protocol)
add_library(helix_protocol_flatbuffers ALIAS helix::protocol_flatbuffers)
set(HELIX_BUILD_FLATBUFFERS ON)
set(HELIX_FLATC_EXECUTABLE "${HELIX_DEPS_PREFIX}/bin/flatc${CMAKE_EXECUTABLE_SUFFIX}" CACHE FILEPATH "Installed FlatBuffers compiler")
add_subdirectory("${cpp}/benchmarks" benchmarks)
set(benchmarks helix_wire_benchmark helix_wire_allocation_probe helix_serialization_benchmark)
foreach(target IN LISTS benchmarks)
	set_target_properties(${target} PROPERTIES FOLDER "05 Serialization Benchmarks"
		VS_DEBUGGER_COMMAND_ARGUMENTS "10000 9 ${target}.csv"
		VS_DEBUGGER_WORKING_DIRECTORY "$<TARGET_FILE_DIR:${target}>")
endforeach()

if(TARGET helix::services)
	helix_check(service-contracts helix_services_test "${cpp}/Helix.Services/tests/services_test.cpp" helix::services helix::helix)
	add_executable(helix_services_integration_test "${cpp}/Helix.Services/tests/integration_test.cpp")
	target_link_libraries(helix_services_integration_test PRIVATE helix::services helix::helix)
	set_target_properties(helix_services_test helix_services_integration_test PROPERTIES FOLDER "06 Services")
endif()

get_property(projects DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(target IN LISTS projects)
	set_property(TARGET ${target} PROPERTY VS_DEBUGGER_WORKING_DIRECTORY "${HELIX_SOURCE_ROOT}")
endforeach()
if(CMAKE_GENERATOR MATCHES "^Visual Studio")
	helix_write_solution_filter(HelixTests ${projects} ${benchmarks})
endif()
