openbof_add_game(sandbox_game src/sandbox_game.cpp)
target_link_libraries(sandbox_game PRIVATE openbof3::warnings)

if(BUILD_TESTING)
	set(sandbox_command
		$<TARGET_FILE:openbof3_headless>
		--pack ${CMAKE_CURRENT_SOURCE_DIR}
		--game $<TARGET_FILE:sandbox_game>
		--ticks 120
		--verify-zero-alloc
		--verify-formats
	)
	add_test(NAME games_sandbox_tc COMMAND ${sandbox_command})
	set_tests_properties(games_sandbox_tc PROPERTIES FAIL_REGULAR_EXPRESSION "physics_hash=[1-9]")
	add_test(NAME games_sandbox_override
		COMMAND $<TARGET_FILE:openbof3_headless>
			--pack ${CMAKE_CURRENT_SOURCE_DIR}/tests/overrides
			--game $<TARGET_FILE:sandbox_game> --ticks 120 --verify-zero-alloc
	)
	set_tests_properties(games_sandbox_override PROPERTIES
		PASS_REGULAR_EXPRESSION "rover override active"
		FAIL_REGULAR_EXPRESSION "FAILED;failed"
	)
	add_test(NAME games_sandbox_physics COMMAND ${sandbox_command} --physics)
	set_tests_properties(games_sandbox_physics PROPERTIES
		PASS_REGULAR_EXPRESSION "prototypes=3 physics_hash=[1-9][0-9]* body_y=0[.]9 .*steady_state_allocs=0"
	)

	add_executable(sandbox_module_tests tests/sandbox_module_test.cpp)
	target_compile_features(sandbox_module_tests PRIVATE cxx_std_23)
	target_link_libraries(sandbox_module_tests PRIVATE engine::sim engine::core doctest::doctest openbof3::warnings)
	target_compile_definitions(sandbox_module_tests PRIVATE
		SANDBOX_GAME_PATH="$<TARGET_FILE:sandbox_game>"
	)
	add_dependencies(sandbox_module_tests sandbox_game)
	add_test(NAME games_sandbox_module_abi COMMAND sandbox_module_tests)
endif()
