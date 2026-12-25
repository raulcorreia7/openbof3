set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_media STATIC
	reverb_presets.cpp
	spu_dsp.cpp
	spu_reverb.cpp
	spu_sequencer.cpp
	spu_synth.cpp
	str_stream_player.cpp
)
add_library(bof3::media ALIAS bof3_media)
target_compile_features(bof3_media PUBLIC cxx_std_23)
target_sources(bof3_media PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		media.hpp
		reverb_presets.hpp
		spu_synth.hpp
		str_stream_player.hpp
)
target_link_libraries(bof3_media
	PUBLIC
		bof3::codecs
		engine::core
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
