set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_party STATIC
	dragon.cpp
	equipment.cpp
	growth_table.cpp
	masters.cpp
	progression.cpp
	systems_inventory.cpp
	systems_party.cpp
	systems_stats.cpp
)
add_library(bof3::party ALIAS bof3_party)
target_compile_features(bof3_party PUBLIC cxx_std_23)
target_sources(bof3_party PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		dragon.hpp
		equipment.hpp
		growth_table.hpp
		masters.hpp
		progression.hpp
		../rules/systems/inventory.hpp
		../rules/systems/party.hpp
		../rules/systems/post_battle_recovery.hpp
		../rules/systems/stats.hpp
)
target_link_libraries(bof3_party
	PUBLIC
		bof3::core
		bof3::modding
		bof3::schema
		engine::core
		engine::sim
	PRIVATE
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_party PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_party_tests
		tests/party_test.cpp
	)
	target_link_libraries(bof3_party_tests
		PRIVATE
			bof3::party
			engine::test_main
			engine::warnings
	)
	add_test(NAME bof3_party_tests COMMAND bof3_party_tests)
	set_tests_properties(bof3_party_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
