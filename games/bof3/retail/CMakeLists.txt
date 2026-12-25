set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_retail STATIC
	emi.cpp
	module.cpp
	cues.cpp
	sep.cpp
	vab.cpp
	xa.cpp
	animation.cpp
	font.cpp
	packed_sprite.cpp
	sprite.cpp
	texture.cpp
	localization_registry.cpp
	area.cpp
	cells.cpp
	memcard.cpp
	memcard_saves.cpp
	registry.cpp
	script.cpp
	abilities.cpp
	actors.cpp
	encounters.cpp
	messages.cpp
	records.cpp
	reserve.cpp
	resources.cpp
	str.cpp
)
add_library(bof3::retail ALIAS bof3_retail)
target_compile_features(bof3_retail PUBLIC cxx_std_23)
target_link_libraries(bof3_retail PUBLIC engine::scalars content::localization)
target_compile_options(bof3_retail PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra>)
target_sources(bof3_retail PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		abilities.hpp
		actors.hpp
		addresses.hpp
		animation.hpp
		area.hpp
		cells.hpp
		cues.hpp
		emi.hpp
		encounters.hpp
		font.hpp
		localization_registry.hpp
		memcard.hpp
		messages.hpp
		module.hpp
		packed_sprite.hpp
		records.hpp
		registry.hpp
		reserve.hpp
		resources.hpp
		script.hpp
		sep.hpp
		sprite.hpp
		str.hpp
		texture.hpp
		vab.hpp
		xa.hpp
)

if(TARGET engine::io)
	add_library(bof3_retail_mounted STATIC
		mounted.cpp
		memcard_save_bridge.cpp
	)
	add_library(bof3::retail_mounted ALIAS bof3_retail_mounted)
	target_sources(bof3_retail_mounted PUBLIC
		FILE_SET HEADERS
		BASE_DIRS "${_games_root}"
		FILES
			mounted.hpp
			memcard_save_bridge.hpp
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
	add_test(NAME bof3_retail_tests COMMAND bof3_retail_tests)
	set_tests_properties(bof3_retail_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
