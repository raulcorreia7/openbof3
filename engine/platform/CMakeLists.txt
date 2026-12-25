add_library(engine_platform_host STATIC
	window.cpp
	input_controller.cpp
	audio_device.cpp
	file_watcher.cpp
)
add_library(engine::platform_host ALIAS engine_platform_host)
target_compile_features(engine_platform_host PUBLIC cxx_std_23)
target_sources(engine_platform_host PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/.."
	FILES
		platform.hpp
		window.hpp
		input_controller.hpp
		audio_device.hpp
		file_watcher.hpp
)
target_link_libraries(engine_platform_host
	PUBLIC
		engine::core
		ankerl::unordered_dense
	PRIVATE
		engine::warnings
		tomlplusplus::tomlplusplus
)
if(ENGINE_SDL3_FOUND)
	target_link_libraries(engine_platform_host PRIVATE PkgConfig::ENGINE_SDL3)
	target_compile_definitions(engine_platform_host PRIVATE ENGINE_HAS_SDL3=1)
endif()

if(BUILD_TESTING)
	add_executable(engine_platform_host_tests
		tests/platform_host_test.cpp
	)
	target_link_libraries(engine_platform_host_tests
		PRIVATE
			engine::platform_host
			engine::test_main
			engine::warnings
	)
	add_test(NAME engine_platform_host_tests COMMAND engine_platform_host_tests)
	set_tests_properties(engine_platform_host_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
