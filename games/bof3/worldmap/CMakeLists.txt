set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_worldmap STATIC
	region_registry.cpp
	world_map_controller.cpp
)
add_library(bof3::worldmap ALIAS bof3_worldmap)
target_compile_features(bof3_worldmap PUBLIC cxx_std_23)
target_sources(bof3_worldmap PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		region_registry.hpp
		world_map_controller.hpp
)
target_link_libraries(bof3_worldmap
	PUBLIC
		bof3::core
		bof3::field
		bof3::gameplay
		bof3::overlays_shared
		bof3::schema
		engine::core
		engine::sim
		openbof::sdk_api
	PRIVATE
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_worldmap PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_worldmap_tests
		tests/world_map_test.cpp
	)
	target_link_libraries(bof3_worldmap_tests
		PRIVATE
			bof3::worldmap
			bof3::importer
			engine::test_main
			engine::warnings
	)
	add_test(NAME bof3_worldmap_tests COMMAND bof3_worldmap_tests)
	set_tests_properties(bof3_worldmap_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
