option(OPENBOF3_CONTENT_DATA "Build campaign and add-on JSON readers" ON)
if(OPENBOF3_CONTENT_DATA)
	find_package(PkgConfig REQUIRED)
	pkg_check_modules(JSONC REQUIRED IMPORTED_TARGET json-c)
	add_library(content_data STATIC src/data/addon.cpp src/data/campaign.cpp)
	add_library(content::data ALIAS content_data)
	target_compile_features(content_data PUBLIC cxx_std_23)
	target_include_directories(content_data PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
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
target_compile_features(content_retail PUBLIC cxx_std_23)
target_include_directories(content_retail PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

add_library(content_localization STATIC
	src/localization/font.cpp
	src/localization/text.cpp
	src/localization/registry.cpp
)
add_library(content::localization ALIAS content_localization)
target_compile_features(content_localization PUBLIC cxx_std_23)
target_include_directories(content_localization PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(content_localization PUBLIC content::retail)

if(TARGET foundation::io)
	add_library(content_mounted STATIC src/retail/mounted.cpp)
	add_library(content::mounted ALIAS content_mounted)
	target_link_libraries(content_mounted PUBLIC content::retail foundation::io)
endif()
