add_library(bof3_media STATIC
	src/reverb_presets.cpp
	src/spu_dsp.cpp
	src/spu_reverb.cpp
	src/spu_synth.cpp
	src/str_stream_player.cpp
)
add_library(bof3::media ALIAS bof3_media)
target_compile_features(bof3_media PUBLIC cxx_std_23)
target_sources(bof3_media PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/bof3/media/media.hpp
		include/bof3/media/reverb_presets.hpp
		include/bof3/media/spu_synth.hpp
		include/bof3/media/str_stream_player.hpp
)
target_link_libraries(bof3_media
	PUBLIC
		engine::base
	PRIVATE
		engine::warnings
)

if(BUILD_TESTING)
	add_executable(bof3_media_tests
		tests/media_test.cpp
	)
	target_link_libraries(bof3_media_tests
		PRIVATE
			bof3::media
			engine::test_main
			engine::warnings
	)
	add_test(NAME bof3_media_tests COMMAND bof3_media_tests)
	set_tests_properties(bof3_media_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
