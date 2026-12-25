set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_shell STATIC
	scene_host.cpp
	shell_content.cpp
	shell_dev.cpp
	shell_render.cpp
	shell_render_world.cpp
	shell_snapshot.cpp
	shell_transitions.cpp
)
add_library(bof3::shell ALIAS bof3_shell)
target_compile_features(bof3_shell PUBLIC cxx_std_23)
target_sources(bof3_shell PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		scene_host.hpp
)
target_link_libraries(bof3_shell
	PUBLIC
		bof3::core
		bof3::media
		bof3::party
		bof3::modding
		bof3::ui
		bof3::save
		bof3::field
		bof3::script
		bof3::dialogue
		bof3::battle
		bof3::menu
		bof3::overlays::title
		bof3::overlays_shared
		bof3::overlays_plchar
		bof3::overlays_scenario
		bof3::overlays_area
		bof3::overlays_bmagic
		bof3::overlays_boss
		bof3::worldmap
		bof3::minigames
		openbof::sdk_api
	PRIVATE
		engine::platform
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_shell PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_shell_tests
		tests/shell_test.cpp
		${PROJECT_SOURCE_DIR}/tests/fixtures/allocation_counter.cpp
	)
	target_include_directories(bof3_shell_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests")
	target_link_libraries(bof3_shell_tests
		PRIVATE
			bof3::shell
			engine::test_main
			engine::warnings
	)
	add_test(NAME bof3_shell_tests COMMAND bof3_shell_tests)
	set_tests_properties(bof3_shell_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
