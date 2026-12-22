# Multi-state realistic simulation scenario tests.
add_executable(bof3_scenario_tests)
target_link_libraries(bof3_scenario_tests
	PRIVATE
		bof3::slice
		engine::client
		engine::sim
		openbof::modding
		engine::io
		engine::base
		engine::test_main
		engine::warnings
)
foreach(suite IN ITEMS
	world_locations
	multi_region_battles
	boss_affix_roguelike
	live_swap_and_save_v2)
	add_doctest_source(bof3_scenario_tests bof3_scenario_${suite} tests/scenarios/${suite}_test.cpp)
endforeach()
