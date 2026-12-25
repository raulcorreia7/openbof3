# Shared BOF3 content schema DTOs, prototype key builders, and cooked-content binary codecs.
# Depended on by both bof3_slice/game domains and bof3_importer without coupling importer -> game.

add_library(bof3_schema STATIC
	src/cooked_content.cpp
)
add_library(bof3::schema ALIAS bof3_schema)
target_compile_features(bof3_schema PUBLIC cxx_std_23)
target_sources(bof3_schema PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/bof3/types.hpp
		include/bof3/prototype_keys.hpp
		include/bof3/battle_animation.hpp
		include/bof3/content.hpp
		include/bof3/cooked_content.hpp
		include/bof3/field_story.hpp
		include/bof3/map_geometry.hpp
		include/bof3/ui_art.hpp
		include/bof3/world_map_content.hpp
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
