# Wave 10C doctest suites for clean-room scenario and battle domain headers.
foreach(suite IN ITEMS wave10c_scenario_act1 wave10c_scenario_act2 wave10c_scenario_act3 wave10c_battle)
	add_doctest_source(bof3_runtime_tests bof3_${suite} tests/domain/${suite}_test.cpp)
endforeach()
