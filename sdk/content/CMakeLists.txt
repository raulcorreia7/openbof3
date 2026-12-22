option(OPENBOF3_CONTENT_DATA "Build campaign and add-on JSON readers" ON)
if(OPENBOF3_CONTENT_DATA)
	add_library(content_data STATIC src/data/manifest.cpp)
	add_library(content::data ALIAS content_data)
	target_compile_features(content_data PUBLIC cxx_std_23)
	target_sources(content_data PUBLIC
		FILE_SET HEADERS
		BASE_DIRS include
		FILES
			include/content/data/addon.hpp
			include/content/data/campaign.hpp
	)
	target_link_libraries(content_data PUBLIC foundation::scalars PRIVATE PkgConfig::SIMDJSON)
endif()

add_library(content_retail STATIC
	src/retail/archive/emi.cpp
	src/retail/archive/module.cpp
	src/retail/audio/cues.cpp
	src/retail/audio/sep.cpp
	src/retail/audio/vab.cpp
	src/retail/audio/xa.cpp
	src/retail/graphics/animation.cpp
	src/retail/graphics/packed_sprite.cpp
	src/retail/graphics/sprite.cpp
	src/retail/graphics/texture.cpp
	src/retail/map/area.cpp
	src/retail/map/cells.cpp
	src/retail/memcard.cpp
	src/retail/registry.cpp
	src/retail/script/script.cpp
	src/retail/tables/abilities.cpp
	src/retail/tables/actors.cpp
	src/retail/tables/encounters.cpp
	src/retail/tables/messages.cpp
	src/retail/tables/records.cpp
	src/retail/tables/reserve.cpp
	src/retail/tables/resources.cpp
	src/retail/video/str.cpp
)
add_library(content::retail ALIAS content_retail)
add_library(openbof3::sdk_content_retail ALIAS content_retail)
target_compile_features(content_retail PUBLIC cxx_std_23)
target_link_libraries(content_retail PUBLIC foundation::scalars)
target_compile_options(content_retail PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra>)
target_sources(content_retail PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/content/retail/abilities.hpp
		include/content/retail/actors.hpp
		include/content/retail/addresses.hpp
		include/content/retail/animation.hpp
		include/content/retail/area.hpp
		include/content/retail/cells.hpp
		include/content/retail/cues.hpp
		include/content/retail/emi.hpp
		include/content/retail/encounters.hpp
		include/content/retail/memcard.hpp
		include/content/retail/messages.hpp
		include/content/retail/module.hpp
		include/content/retail/packed_sprite.hpp
		include/content/retail/records.hpp
		include/content/retail/registry.hpp
		include/content/retail/reserve.hpp
		include/content/retail/resources.hpp
		include/content/retail/script.hpp
		include/content/retail/sep.hpp
		include/content/retail/sprite.hpp
		include/content/retail/str.hpp
		include/content/retail/texture.hpp
		include/content/retail/vab.hpp
		include/content/retail/xa.hpp
)

add_library(content_localization STATIC
	src/localization/font.cpp
	src/localization/text.cpp
	src/localization/registry.cpp
)
add_library(content::localization ALIAS content_localization)
add_library(openbof3::sdk_content_localization ALIAS content_localization)
target_compile_features(content_localization PUBLIC cxx_std_23)
target_compile_options(content_localization PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra>)
target_sources(content_localization PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/content/localization/font.hpp
		include/content/localization/registry.hpp
		include/content/localization/text.hpp
)
target_link_libraries(content_localization PUBLIC content::retail)

if(TARGET foundation::io)
	add_library(content_mounted STATIC src/retail/mounted.cpp)
	add_library(content::mounted ALIAS content_mounted)
	target_sources(content_mounted PUBLIC
		FILE_SET HEADERS
		BASE_DIRS include
		FILES
			include/content/retail/mounted.hpp
	)
	target_link_libraries(content_mounted PUBLIC content::retail foundation::io)
	target_compile_options(content_mounted PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra>)
endif()

if(BUILD_TESTING)
	add_executable(sdk_content_tests
		tests/retail/abilities.cpp
		tests/retail/actors.cpp
		tests/retail/animation.cpp
		tests/retail/area.cpp
		tests/retail/cells.cpp
		tests/retail/cues.cpp
		tests/retail/emi.cpp
		tests/retail/encounters.cpp
		tests/retail/golden.cpp
		tests/retail/memcard.cpp
		tests/retail/messages.cpp
		tests/retail/module.cpp
		tests/retail/packed_sprite.cpp
		tests/retail/records.cpp
		tests/retail/registry.cpp
		tests/retail/reserve.cpp
		tests/retail/resources.cpp
		tests/retail/script.cpp
		tests/retail/sep.cpp
		tests/retail/sprite.cpp
		tests/retail/str.cpp
		tests/retail/texture.cpp
		tests/retail/vab.cpp
		tests/retail/xa.cpp
		tests/localization/font.cpp
		tests/localization/text.cpp
	)
	target_include_directories(sdk_content_tests PRIVATE tests)
	target_link_libraries(sdk_content_tests PRIVATE content::retail content::mounted content::localization foundation::host openbof3::test_main)

	if(TARGET content::data)
		target_sources(sdk_content_tests PRIVATE tests/addon_test.cpp tests/campaign_test.cpp)
		target_link_libraries(sdk_content_tests PRIVATE content::data)
		add_test(NAME sdk_content_data COMMAND sdk_content_tests --test-case=sdk_content_addon,sdk_content_campaign)
		set_tests_properties(sdk_content_data PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
	endif()

	target_sources(sdk_content_tests PRIVATE tests/retail/mounted.cpp)
	add_test(NAME sdk_content_disc COMMAND sdk_content_tests --test-case=sdk_content_disc_*)
	set_tests_properties(sdk_content_disc PROPERTIES SKIP_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_test(NAME sdk_content_retail COMMAND sdk_content_tests --test-case=sdk_content_retail_*)
	set_tests_properties(sdk_content_retail PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")

	add_test(NAME sdk_content_localization COMMAND sdk_content_tests --test-case=sdk_content_localization_*)
	set_tests_properties(sdk_content_localization PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
