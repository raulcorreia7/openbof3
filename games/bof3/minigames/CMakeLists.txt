set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_minigames STATIC
	fishing_catalog.cpp
	fishing_controller.cpp
	fairy_village_controller.cpp
	menu_overlay_helpers.cpp
)
add_library(bof3::minigames ALIAS bof3_minigames)
target_compile_features(bof3_minigames PUBLIC cxx_std_23)
target_sources(bof3_minigames PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		fishing_controller.hpp
		fairy_village_controller.hpp
		menu_overlay_helpers.hpp
)
target_link_libraries(bof3_minigames
	PUBLIC
		bof3::core
		bof3::gameplay
		bof3::menu
		bof3::overlays_shared
		bof3::party
		bof3::save
		bof3::schema
		engine::core
		engine::sim
		openbof::sdk_api
	PRIVATE
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_minigames PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_minigames_tests
		tests/minigames_test.cpp
	)
	target_link_libraries(bof3_minigames_tests
		PRIVATE
			bof3::minigames
			bof3::importer
			engine::test_main
			engine::warnings
	)
	add_test(NAME bof3_minigames_tests COMMAND bof3_minigames_tests)
	set_tests_properties(bof3_minigames_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
