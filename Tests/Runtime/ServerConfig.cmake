# 설정 검증용 서버를 등록한다.
function(helix_add_server_config_test engine)
	add_executable(helix_server_config_test "${HELIX_SOURCE_ROOT}/Tests/Runtime/server_config_test.cpp")
	target_link_libraries(helix_server_config_test PRIVATE ${engine})
	set_target_properties(helix_server_config_test PROPERTIES
		RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/server-config"
		VS_DEBUGGER_ENVIRONMENT "HELIX_TASKS__WORKER_THREADS=3")
	file(GENERATE OUTPUT "$<TARGET_FILE_DIR:helix_server_config_test>/config/helix_setup.toml"
		CONTENT "[mmo]\nexecution = \"meadow_room\"\n[meadow]\nbots = 32\n[tasks]\nworker_threads = 2\n")
	add_test(NAME server-config COMMAND helix_server_config_test)
	set_tests_properties(server-config PROPERTIES ENVIRONMENT "HELIX_TASKS__WORKER_THREADS=3")
	add_test(NAME server-config-invalid COMMAND helix_server_config_test --invalid)
	set_tests_properties(server-config-invalid PROPERTIES ENVIRONMENT "HELIX_NETWORK__BACKEND=invalid")
	add_test(NAME server-config-invalid-transport COMMAND helix_server_config_test --invalid)
	set_tests_properties(server-config-invalid-transport PROPERTIES ENVIRONMENT "HELIX_NETWORK__TRANSPORT=udp")
	add_test(NAME core-config-isolation COMMAND helix_server_config_test --isolation)
	set_tests_properties(core-config-isolation PROPERTIES ENVIRONMENT "HELIX_MMO__EXECUTION=invalid")
endfunction()
