add_library(helix_tasks STATIC src/Scheduler.cpp src/RoomThread.h include/helix/tasks/scheduler.h)
add_library(helix::tasks ALIAS helix_tasks)
target_compile_features(helix_tasks PUBLIC cxx_std_20)
target_link_libraries(helix_tasks PUBLIC Threads::Threads)
target_include_directories(helix_tasks PUBLIC
	$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
	$<INSTALL_INTERFACE:include>)
target_include_directories(helix_tasks SYSTEM PRIVATE "${helix_taskflow_SOURCE_DIR}")
set_target_properties(helix_tasks PROPERTIES EXPORT_NAME tasks)
if(MSVC)
	target_compile_options(helix_tasks PUBLIC /utf-8)
endif()
helix_install_module(Tasks helix_tasks)

if(NOT HELIX_STANDALONE_TESTS)
	install(FILES "${helix_taskflow_SOURCE_DIR}/LICENSE" DESTINATION share/helix/licenses/taskflow)
endif()
