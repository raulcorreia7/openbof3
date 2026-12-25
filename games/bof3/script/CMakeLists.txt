set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_script STATIC
	setup_stream_vm.cpp
	actor_script_ops.cpp
	actor_script_vm.cpp
)
add_library(bof3::script ALIAS bof3_script)
target_compile_features(bof3_script PUBLIC cxx_std_23)
target_sources(bof3_script PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		setup_stream_vm.hpp
		actor_script_vm.hpp
)
target_link_libraries(bof3_script
	PUBLIC
		bof3::gameplay
		bof3::overlays_shared
		engine::core
		engine::math
	PRIVATE
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_script PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_script_tests
		tests/script_vm_test.cpp
	)
	target_link_libraries(bof3_script_tests
		PRIVATE
			bof3::script
			engine::test_main
			engine::warnings
	)
	add_test(NAME bof3_script_tests COMMAND bof3_script_tests)
	set_tests_properties(bof3_script_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
