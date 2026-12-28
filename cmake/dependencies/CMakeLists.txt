cmake_minimum_required(VERSION 3.21)
project(HelixDependencies LANGUAGES C CXX)

# Build the pinned tools and runtime once, outside the developer solution.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_DEBUG_POSTFIX d)
set(BUILD_TESTING OFF CACHE BOOL "")
set(protobuf_FORCE_FETCH_DEPENDENCIES ON CACHE BOOL "")
set(CMAKE_DISABLE_FIND_PACKAGE_Protobuf ON)
include(../HelixProtobuf.cmake)
include(../HelixFlatBuffers.cmake)

install(PROGRAMS "${HELIX_PROTOC_EXECUTABLE}" DESTINATION bin)
if(HELIX_FLATC_EXECUTABLE)
	install(PROGRAMS "${HELIX_FLATC_EXECUTABLE}" DESTINATION bin)
else()
	# A single host compiler works for both Debug and Release consumers.
	set_property(TARGET flatc PROPERTY EXCLUDE_FROM_DEFAULT_BUILD_DEBUG TRUE)
	install(TARGETS flatc RUNTIME DESTINATION bin CONFIGURATIONS Release)
endif()
install(DIRECTORY "${helix_flatbuffers_SOURCE_DIR}/include/flatbuffers" DESTINATION include)
install(FILES "${helix_flatbuffers_SOURCE_DIR}/LICENSE" DESTINATION share/helix/licenses RENAME flatbuffers-LICENSE)
