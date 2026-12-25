set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_codecs STATIC
	adpcm.cpp
	mdec.cpp
	str.cpp
	xa.cpp
)
add_library(bof3::codecs ALIAS bof3_codecs)
target_compile_features(bof3_codecs PUBLIC cxx_std_23)
target_sources(bof3_codecs PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		adpcm.hpp
		mdec.hpp
		str.hpp
		xa.hpp
)
target_link_libraries(bof3_codecs
	PUBLIC
		engine::io
		engine::primitives
	PRIVATE
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_codecs PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_codecs_tests
		tests/codecs_test.cpp
	)
	target_link_libraries(bof3_codecs_tests
		PRIVATE
			bof3::codecs
			engine::test_main
			engine::warnings
	)
	add_test(NAME bof3_codecs_tests COMMAND bof3_codecs_tests)
	set_tests_properties(bof3_codecs_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
