# Plane 4 read-only View Adapter, Option D Hybrid 3D Shadow Projector,
# Audio/UI Projector, and 4-Plane ModernGameSession.
# Strictly zero GPU driver, Vulkan, OpenGL, SDL, or bof3-decomp dependencies.
set(_games_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(bof3_view STATIC
	scene_projector.cpp
	scene_assets.cpp
	scene_materials.cpp
	scene_overrides.cpp
	scene_presentation.cpp
	scene_terrain.cpp
	shadow_projector.cpp
	audio_ui_projector.cpp
	ui_action_router.cpp
	modern_game_session.cpp
	modern_state_codec.cpp
)
add_library(bof3::view ALIAS bof3_view)
engine_enable_pch(bof3_view scene_projector.hpp)
target_compile_features(bof3_view PUBLIC cxx_std_23)
set_target_properties(bof3_view PROPERTIES POSITION_INDEPENDENT_CODE ON)

target_sources(bof3_view PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_games_root}"
	FILES
		../adapter/legacy_coord_adapter.hpp
		view_policy.hpp
		scene_projector.hpp
		scene_presentation.hpp
		shadow_projector.hpp
		audio_ui_projector.hpp
		ui_action_router.hpp
		modern_game_session.hpp
)

target_link_libraries(bof3_view
	PUBLIC
		engine::core
		engine::sim
		engine::modding
		sdk::api
		bof3::data
		bof3::sim_rules
		bof3::sim_party
		bof3::sim_world
		bof3::sim_battle
		bof3::sim_minigames
		bof3::sim_field
	PRIVATE
		bof3::field_assets
		bof3::formats
		engine::warnings
)

if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_compile_options(bof3_view PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()
