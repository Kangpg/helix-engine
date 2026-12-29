find_package(gRPC 1.85.0 EXACT CONFIG REQUIRED)
find_package(RdKafka 2.16.0 EXACT CONFIG REQUIRED)
set(_generated "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${_generated}")
set(_schema "${HELIX_SOURCE_ROOT}/protos/helix_services.proto")
add_custom_command(
	OUTPUT "${_generated}/helix_services.pb.cc" "${_generated}/helix_services.pb.h"
		"${_generated}/helix_services.grpc.pb.cc" "${_generated}/helix_services.grpc.pb.h"
	COMMAND protobuf::protoc --proto_path=${HELIX_SOURCE_ROOT}/protos
		--cpp_out=${_generated} --grpc_out=${_generated}
		--plugin=protoc-gen-grpc=$<TARGET_FILE:gRPC::grpc_cpp_plugin> ${_schema}
	DEPENDS "${_schema}" protobuf::protoc gRPC::grpc_cpp_plugin VERBATIM)
add_library(helix_services STATIC src/Event.cpp src/KafkaProducer.cpp src/KafkaConsumer.cpp src/KafkaLogSink.cpp src/EventRpc.cpp
	"${_generated}/helix_services.pb.cc" "${_generated}/helix_services.grpc.pb.cc")
add_library(helix::services ALIAS helix_services)
set_target_properties(helix_services PROPERTIES EXPORT_NAME services)
target_compile_features(helix_services PUBLIC cxx_std_20)
target_include_directories(helix_services PUBLIC
	$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include> $<INSTALL_INTERFACE:include>
	PRIVATE "${_generated}")
target_link_libraries(helix_services PUBLIC helix::helix PRIVATE gRPC::grpc++ protobuf::libprotobuf RdKafka::rdkafka)
if(MSVC)
	target_compile_options(helix_services PUBLIC /utf-8 PRIVATE /bigobj)
endif()
helix_install_module(Services helix_services)
if(NOT HELIX_STANDALONE_TESTS)
	install(FILES "${_schema}" DESTINATION share/helix/protos)
endif()
