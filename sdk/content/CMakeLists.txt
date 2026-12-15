option(OPENBOF3_CONTENT_DATA "Build campaign and add-on JSON readers" ON)
if(OPENBOF3_CONTENT_DATA)
	find_package(PkgConfig REQUIRED)
	pkg_check_modules(JSONC REQUIRED IMPORTED_TARGET json-c)
	add_library(content_data STATIC src/data/addon.cpp src/data/campaign.cpp)
	add_library(content::data ALIAS content_data)
	target_compile_features(content_data PUBLIC cxx_std_23)
	target_sources(content_data PUBLIC
		FILE_SET HEADERS
		BASE_DIRS include
		FILES
			include/content/addon.hpp
			include/content/campaign.hpp
			include/content/data/addon.hpp
			include/content/data/campaign.hpp
	)
	target_link_libraries(content_data PUBLIC PkgConfig::JSONC)
endif()

add_library(content_retail STATIC
	src/retail/abilities.cpp
	src/retail/actors.cpp
	src/retail/animation.cpp
	src/retail/area.cpp
	src/retail/cells.cpp
	src/retail/emi.cpp
	src/retail/encounters.cpp
	src/retail/packed_sprite.cpp
	src/retail/records.cpp
	src/retail/vab.cpp
	src/retail/sep.cpp
	src/retail/cues.cpp
	src/retail/xa.cpp
	src/retail/str.cpp
	src/retail/messages.cpp
	src/retail/resources.cpp
	src/retail/module.cpp
	src/retail/reserve.cpp
	src/retail/registry.cpp
	src/retail/script.cpp
	src/retail/sprite.cpp
	src/retail/texture.cpp
)
add_library(content::retail ALIAS content_retail)
add_library(openbof3::sdk_content_retail ALIAS content_retail)
target_compile_features(content_retail PUBLIC cxx_std_23)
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
	option(OPENBOF3_CONTENT_RUST_ORACLE "Enable external Rust oracle comparison tests (oracle.cpp / player.cpp)" OFF)

	add_executable(sdk_content_addon_test tests/addon_test.cpp)
	target_link_libraries(sdk_content_addon_test PRIVATE content::data openbof3::test_main)
	add_test(NAME sdk_content_addon COMMAND sdk_content_addon_test)

	add_executable(sdk_content_campaign_test tests/campaign_test.cpp)
	target_link_libraries(sdk_content_campaign_test PRIVATE content::data openbof3::test_main)
	add_test(NAME sdk_content_campaign COMMAND sdk_content_campaign_test)

	set(OPENBOF3_CONTENT_SYNTHETIC_TESTS
		emi
		area
		cells
		texture
		sprite
		vab
		sep
		xa
		script
		registry
		abilities
		actors
		animation
		cues
		encounters
		messages
		module
		packed_sprite
		records
		reserve
		resources
		str
	)
	foreach(test_name IN LISTS OPENBOF3_CONTENT_SYNTHETIC_TESTS)
		add_executable(sdk_content_${test_name}_test tests/retail/${test_name}.cpp)
		target_include_directories(sdk_content_${test_name}_test PRIVATE tests)
		target_link_libraries(sdk_content_${test_name}_test PRIVATE content::retail content::localization openbof3::test_main)
		add_test(NAME sdk_content_${test_name} COMMAND sdk_content_${test_name}_test)
	endforeach()

	if(TARGET content::mounted)
		add_executable(sdk_content_mounted_test tests/retail/mounted.cpp)
		target_include_directories(sdk_content_mounted_test PRIVATE tests)
		target_link_libraries(sdk_content_mounted_test PRIVATE content::mounted openbof3::test_main)
		add_test(NAME sdk_content_mounted COMMAND sdk_content_mounted_test)
	endif()

	add_executable(sdk_content_localization_font_test tests/localization/font.cpp)
	target_include_directories(sdk_content_localization_font_test PRIVATE tests)
	target_link_libraries(sdk_content_localization_font_test PRIVATE content::localization openbof3::test_main)
	add_test(NAME sdk_content_localization_font COMMAND sdk_content_localization_font_test)

	add_executable(sdk_content_localization_text_test tests/localization/text.cpp)
	target_include_directories(sdk_content_localization_text_test PRIVATE tests)
	target_link_libraries(sdk_content_localization_text_test PRIVATE content::localization openbof3::test_main)
	add_test(NAME sdk_content_localization_text COMMAND sdk_content_localization_text_test)
endif()
