cmake_minimum_required(VERSION 3.21)
project(helix-engine VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
	add_compile_options(/utf-8)
endif()

find_package(Threads REQUIRED)

set(HELIX_SOURCES
	${CMAKE_CURRENT_SOURCE_DIR}/src/core/Server.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/src/core/ServerCore.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/src/session/Session.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/src/session/SessionManager.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/src/net/NetBackendFactory.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/src/net/Acceptor.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/src/config/EngineConfig.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/src/core/WorkerQueue.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/src/log/Log.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/src/cluster/RespClient.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/src/cluster/RedisBackplane.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/src/cluster/BackplaneFactory.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/src/proto/FrameCodec.h
)

if(WIN32)
	list(APPEND HELIX_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/net/WindowsIocpBackend.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/src/net/WindowsRioBackend.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/src/net/RioDataPlane.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/src/net/RioBuffer.cpp)
else()
	list(APPEND HELIX_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/net/EpollBackend.cpp)          # epoll (Phase 4)
endif()

function(helix_platform_setup tgt)
	if(WIN32)
		target_link_libraries(${tgt} PUBLIC ws2_32 mswsock)
		target_compile_definitions(${tgt} PUBLIC
			_WIN32_WINNT=0x0A00   # Windows 10+
			WIN32_LEAN_AND_MEAN
			NOMINMAX
			_CRT_SECURE_NO_WARNINGS)
	else()
		target_link_libraries(${tgt} PUBLIC Threads::Threads)
	endif()
endfunction()

set(HELIX_PUBLIC_HEADERS
	${CMAKE_CURRENT_SOURCE_DIR}/include/helix/helix.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/helix/types.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/helix/session.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/helix/server_app.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/helix/server.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/helix/helix_c.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/helix/engine_config.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/helix/runtime_data.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/helix/log_sink.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/helix/worker_queue.h
)

add_library(helix STATIC ${HELIX_SOURCES} ${HELIX_PUBLIC_HEADERS})
add_library(helix::helix ALIAS helix)

target_include_directories(helix
	PUBLIC
		$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
		$<INSTALL_INTERFACE:include>                          # 설치 후 소비자: <prefix>/include
	PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_compile_features(helix PUBLIC cxx_std_20)
helix_platform_setup(helix)

if(HELIX_BUILD_CAPI)
add_library(helix_capi SHARED ${HELIX_SOURCES} ${HELIX_PUBLIC_HEADERS} ${CMAKE_CURRENT_SOURCE_DIR}/src/capi/helix_c.cpp)
target_include_directories(helix_capi
	PUBLIC
		$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
		$<INSTALL_INTERFACE:include>
	PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_compile_features(helix_capi PUBLIC cxx_std_20)
helix_platform_setup(helix_capi)
target_compile_definitions(helix_capi PUBLIC
	HELIX_BUILD_DLL          # helix_c.h 의 HELIX_API → export (Win: __declspec / POSIX: visibility)
)
set_target_properties(helix_capi PROPERTIES
	RUNTIME_OUTPUT_NAME "helix"      # → helix.dll
	ARCHIVE_OUTPUT_NAME "helix_capi" # → helix_capi.lib (import lib, 충돌 회피)
)
endif()

message(STATUS "[Helix] C++ engine configured; optional C ABI: ${HELIX_BUILD_CAPI}")

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(HELIX_INSTALL_TARGETS helix)
if(HELIX_BUILD_CAPI)
	list(APPEND HELIX_INSTALL_TARGETS helix_capi)
endif()
install(TARGETS ${HELIX_INSTALL_TARGETS}
	EXPORT helixTargets
	ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
	LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
	RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

install(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

install(EXPORT helixTargets
	FILE helixTargets.cmake
	NAMESPACE helix::
	DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/helix)

write_basic_package_version_file(
	"${CMAKE_CURRENT_BINARY_DIR}/helixConfigVersion.cmake"
	VERSION ${PROJECT_VERSION}
	COMPATIBILITY SameMajorVersion)   # SemVer: 동일 major 내 호환

configure_package_config_file(
	"${CMAKE_CURRENT_SOURCE_DIR}/helixConfig.cmake.in"
	"${CMAKE_CURRENT_BINARY_DIR}/helixConfig.cmake"
	INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/helix)

install(FILES
	"${CMAKE_CURRENT_BINARY_DIR}/helixConfig.cmake"
	"${CMAKE_CURRENT_BINARY_DIR}/helixConfigVersion.cmake"
	DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/helix)
