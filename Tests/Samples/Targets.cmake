foreach(sample echo_phase1 route_phase6 chat_room)
	add_executable(helix_${sample} Samples/${sample}/main.cpp)
	target_link_libraries(helix_${sample} PRIVATE helix::helix)
	set_target_properties(helix_${sample} PROPERTIES FOLDER "07 Samples" VS_DEBUGGER_WORKING_DIRECTORY "${HELIX_SOURCE_ROOT}")
endforeach()

if(TARGET helix::tasks)
	add_executable(helix_task_handlers Tasks/handlers.cpp)
	target_link_libraries(helix_task_handlers PRIVATE helix::tasks helix_test_config)
	set_target_properties(helix_task_handlers PROPERTIES FOLDER "02 Tasks and World"
		VS_DEBUGGER_WORKING_DIRECTORY "${HELIX_SOURCE_ROOT}"
		VS_DEBUGGER_COMMAND_ARGUMENTS "config/helix.toml")
	if(HELIX_ENABLE_TESTS)
		add_test(NAME task-handlers COMMAND helix_task_handlers "${HELIX_SOURCE_ROOT}/config/helix.toml")
		set_tests_properties(task-handlers PROPERTIES TIMEOUT 20
			ENVIRONMENT "HELIX_TASKS__WORKER_THREADS=3;HELIX_TASKS__MAX_PENDING=32"
			PASS_REGULAR_EXPRESSION "workers=3 room_threads=2 capacity=32 room_ticks=1 name=Knight")
	endif()
endif()
if(TARGET helix::services)
	add_executable(helix_service_demo Services/samples/main.cpp)
	target_link_libraries(helix_service_demo PRIVATE helix::services helix_test_config)
	set_property(TARGET helix_service_demo PROPERTY FOLDER "06 Services")
endif()
