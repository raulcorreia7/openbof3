set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_modding STATIC
	rule_pipelines.cpp
)
add_library(bof3::modding ALIAS bof3_modding)
target_compile_features(bof3_modding PUBLIC cxx_std_23)
target_sources(bof3_modding PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		rule_pipelines.hpp
)
target_link_libraries(bof3_modding
	PUBLIC
		bof3::core
		engine::core
		engine::sim
	PRIVATE
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_modding PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_modding_tests
		tests/modding_test.cpp
	)
	target_link_libraries(bof3_modding_tests
		PRIVATE
			bof3::modding
			engine::test_main
			engine::warnings
	)
	target_compile_definitions(bof3_modding_tests PRIVATE
		BOF3_PACKS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../packs"
	)
	add_test(NAME bof3_modding_tests COMMAND bof3_modding_tests)
	set_tests_properties(bof3_modding_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
