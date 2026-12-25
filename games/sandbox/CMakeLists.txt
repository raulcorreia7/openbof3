cmake_minimum_required(VERSION 3.25)

openbof_add_game(sandbox_game
	PACK packs/base
	world.cpp
	world_commands.cpp
	game_module.cpp
)
target_compile_features(sandbox_game PRIVATE cxx_std_23)
target_include_directories(sandbox_game PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(sandbox_game PRIVATE EnTT::EnTT engine::scalars engine::warnings)

if(BUILD_TESTING)
	add_executable(sandbox_tests tests/sandbox_test.cpp)
	target_compile_features(sandbox_tests PRIVATE cxx_std_23)
	target_link_libraries(sandbox_tests
		PRIVATE
			engine::sim
			engine::modding
			engine::core
			engine::platform
			engine::test_main
			engine::warnings
	)
	target_compile_definitions(sandbox_tests PRIVATE
		SANDBOX_GAME_LIB_PATH="$<TARGET_FILE:sandbox_game>"
		SANDBOX_PACK_DIR="${CMAKE_CURRENT_SOURCE_DIR}/packs/base"
	)
	add_dependencies(sandbox_tests sandbox_game)
	add_test(NAME sandbox_tests COMMAND sandbox_tests)
	set_tests_properties(sandbox_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	if(TARGET openbof_headless)
		add_test(NAME sandbox_headless_zero_alloc
			COMMAND $<TARGET_FILE:openbof_headless>
				--pack "${CMAKE_CURRENT_SOURCE_DIR}/packs/base"
				--game "$<TARGET_FILE:sandbox_game>"
				--ticks 120
				--verify-zero-alloc
		)
	endif()
endif()
