set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_save STATIC
	memory_card.cpp
	ps1_save_data.cpp
	world_snapshot.cpp
)
add_library(bof3::save ALIAS bof3_save)
target_compile_features(bof3_save PUBLIC cxx_std_23)
target_sources(bof3_save PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		memory_card.hpp
		ps1_save_data.hpp
		world_snapshot.hpp
)
target_link_libraries(bof3_save
	PUBLIC
		engine::core
	PRIVATE
		engine::warnings
)

if(BUILD_TESTING)
	add_executable(bof3_save_tests
		tests/save_test.cpp
	)
	target_link_libraries(bof3_save_tests
		PRIVATE
			bof3::save
			engine::test_main
			engine::warnings
	)
	add_test(NAME bof3_save_tests COMMAND bof3_save_tests)
	set_tests_properties(bof3_save_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
