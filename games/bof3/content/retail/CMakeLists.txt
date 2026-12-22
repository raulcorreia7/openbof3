add_library(bof3_retail STATIC
	src/archive/emi.cpp
	src/archive/module.cpp
	src/audio/cues.cpp
	src/audio/sep.cpp
	src/audio/vab.cpp
	src/audio/xa.cpp
	src/graphics/animation.cpp
	src/graphics/font.cpp
	src/graphics/packed_sprite.cpp
	src/graphics/sprite.cpp
	src/graphics/texture.cpp
	src/localization_registry.cpp
	src/map/area.cpp
	src/map/cells.cpp
	src/memcard.cpp
	src/memcard_saves.cpp
	src/registry.cpp
	src/script/script.cpp
	src/tables/abilities.cpp
	src/tables/actors.cpp
	src/tables/encounters.cpp
	src/tables/messages.cpp
	src/tables/records.cpp
	src/tables/reserve.cpp
	src/tables/resources.cpp
	src/video/str.cpp
)
add_library(bof3::retail ALIAS bof3_retail)
target_compile_features(bof3_retail PUBLIC cxx_std_23)
target_link_libraries(bof3_retail PUBLIC engine::scalars content::localization)
target_compile_options(bof3_retail PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra>)
target_sources(bof3_retail PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/bof3/content/retail/abilities.hpp
		include/bof3/content/retail/actors.hpp
		include/bof3/content/retail/addresses.hpp
		include/bof3/content/retail/animation.hpp
		include/bof3/content/retail/area.hpp
		include/bof3/content/retail/cells.hpp
		include/bof3/content/retail/cues.hpp
		include/bof3/content/retail/emi.hpp
		include/bof3/content/retail/encounters.hpp
		include/bof3/content/retail/font.hpp
		include/bof3/content/retail/localization_registry.hpp
		include/bof3/content/retail/memcard.hpp
		include/bof3/content/retail/messages.hpp
		include/bof3/content/retail/module.hpp
		include/bof3/content/retail/packed_sprite.hpp
		include/bof3/content/retail/records.hpp
		include/bof3/content/retail/registry.hpp
		include/bof3/content/retail/reserve.hpp
		include/bof3/content/retail/resources.hpp
		include/bof3/content/retail/script.hpp
		include/bof3/content/retail/sep.hpp
		include/bof3/content/retail/sprite.hpp
		include/bof3/content/retail/str.hpp
		include/bof3/content/retail/texture.hpp
		include/bof3/content/retail/vab.hpp
		include/bof3/content/retail/xa.hpp
)

if(TARGET engine::io)
	add_library(bof3_retail_mounted STATIC
		src/mounted.cpp
		src/memcard_save_bridge.cpp
	)
	add_library(bof3::retail_mounted ALIAS bof3_retail_mounted)
	target_sources(bof3_retail_mounted PUBLIC
		FILE_SET HEADERS
		BASE_DIRS include
		FILES
			include/bof3/content/retail/mounted.hpp
			include/bof3/content/retail/memcard_save_bridge.hpp
	)
	target_link_libraries(bof3_retail_mounted PUBLIC bof3::retail engine::io)
	target_compile_options(bof3_retail_mounted PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra>)
endif()

if(BUILD_TESTING)
	add_executable(bof3_retail_tests
		tests/abilities.cpp
		tests/actors.cpp
		tests/animation.cpp
		tests/area.cpp
		tests/cells.cpp
		tests/cues.cpp
		tests/emi.cpp
		tests/encounters.cpp
		tests/font.cpp
		tests/golden.cpp
		tests/memcard.cpp
		tests/messages.cpp
		tests/module.cpp
		tests/packed_sprite.cpp
		tests/records.cpp
		tests/registry.cpp
		tests/reserve.cpp
		tests/resources.cpp
		tests/script.cpp
		tests/sep.cpp
		tests/sprite.cpp
		tests/str.cpp
		tests/text_disc.cpp
		tests/texture.cpp
		tests/vab.cpp
		tests/xa.cpp
	)
	target_include_directories(bof3_retail_tests PRIVATE tests)
	target_compile_definitions(bof3_retail_tests PRIVATE OPENBOF_GOLDEN_DIR_ENV="BOF3_GOLDEN_DIR")
	target_link_libraries(bof3_retail_tests PRIVATE bof3::retail bof3::retail_mounted content::localization engine::platform engine::test_main)

	target_sources(bof3_retail_tests PRIVATE tests/mounted.cpp)
	add_test(NAME bof3_retail_disc COMMAND bof3_retail_tests --test-case=bof3_retail_disc_*)
	add_test(NAME bof3_retail_codecs COMMAND bof3_retail_tests --test-case=bof3_retail_* --test-case-exclude=bof3_retail_disc_*,bof3_retail_font)
	set_tests_properties(bof3_retail_codecs PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
	add_test(NAME bof3_retail_font COMMAND bof3_retail_tests --test-case=bof3_retail_font)
	set_tests_properties(bof3_retail_font PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
