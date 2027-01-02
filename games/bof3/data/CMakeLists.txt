# Phase 2.1: Authoritative typed prototype schema & retail disc content compiler.
set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_data STATIC
	prototype_schema.cpp
	disc_content_compiler.cpp
	area_content_compiler.cpp
)
add_library(bof3::data ALIAS bof3_data)
target_compile_features(bof3_data PUBLIC cxx_std_23)
set_target_properties(bof3_data PROPERTIES POSITION_INDEPENDENT_CODE ON)

target_sources(bof3_data PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		prototype_schema.hpp
		disc_content_compiler.hpp
)

target_link_libraries(bof3_data
	PUBLIC
		engine::core
		engine::sim
	PRIVATE
		bof3::formats
		content::localization
		ankerl::unordered_dense
		engine::warnings
)

if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_data PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()
