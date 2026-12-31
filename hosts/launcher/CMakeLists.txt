add_executable(host_launcher
	main.cpp
	config.cpp
)
set_target_properties(host_launcher PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
target_include_directories(host_launcher PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(host_launcher PRIVATE cxx_std_23)
target_link_libraries(host_launcher PRIVATE engine::client engine::platform engine::core engine::platform_os engine::warnings)

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(host_launcher_tests
		tests/launcher_test.cpp
		config.cpp
	)
	target_include_directories(host_launcher_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
	target_link_libraries(host_launcher_tests PRIVATE engine::client engine::platform engine::core engine::platform_os engine::test_main engine::warnings)
	add_test(NAME host_launcher_tests COMMAND host_launcher_tests)
	set_tests_properties(host_launcher_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
