# Shared BOF3 content schema DTOs, prototype key builders, and cooked-content binary codecs.
# Depended on by both bof3_slice/game domains and bof3_importer without coupling importer -> game.

set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_schema STATIC
	cooked_areas.cpp
	cooked_catalog.cpp
	cooked_media.cpp
)
add_library(bof3::schema ALIAS bof3_schema)
target_compile_features(bof3_schema PUBLIC cxx_std_23)
target_sources(bof3_schema PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		prototype_keys.hpp
		battle_animation.hpp
		content.hpp
		cooked_content.hpp
		field_story.hpp
		map_geometry.hpp
		ui_art.hpp
		world_map_content.hpp
)
target_link_libraries(bof3_schema
	PUBLIC
		bof3::gameplay
		openbof::sdk_api
	PRIVATE
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_schema PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()
