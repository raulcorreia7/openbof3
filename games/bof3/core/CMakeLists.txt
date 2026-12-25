set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_core STATIC
	area_cache.cpp
	catalog_view.cpp
	flag_bank.cpp
	game_rand.cpp
)
add_library(bof3::core ALIAS bof3_core)
target_compile_features(bof3_core PUBLIC cxx_std_23)
target_sources(bof3_core PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		area_cache.hpp
		catalog_view.hpp
		flag_bank.hpp
		game_rand.hpp
		play_clock.hpp
		precision.hpp
		tick_cadence.hpp
		../rules/components.hpp
		../rules/events.hpp
		../rules/rpg_formulas.hpp
)
target_link_libraries(bof3_core
	PUBLIC
		bof3::gameplay
		bof3::schema
		engine::core
		engine::sim
	PRIVATE
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_core PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_core_tests
		tests/core_test.cpp
	)
	target_link_libraries(bof3_core_tests
		PRIVATE
			bof3::core
			engine::test_main
			engine::warnings
	)
	add_test(NAME bof3_core_tests COMMAND bof3_core_tests)
	set_tests_properties(bof3_core_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
