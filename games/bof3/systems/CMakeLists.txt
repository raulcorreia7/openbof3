# Shared BOF3 rule-pipeline catalog used by games/bof3/bridge/ (ModHookBridge / DecompGameHost).
set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_systems STATIC
	core/rule_pipelines.cpp
)
add_library(bof3::systems ALIAS bof3_systems)
target_compile_features(bof3_systems PUBLIC cxx_std_23)
target_sources(bof3_systems PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		core/rule_pipelines.hpp
)
target_link_libraries(bof3_systems
	PUBLIC
		engine::core
		engine::sim
	PRIVATE
		engine::warnings
)
if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_systems PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()
