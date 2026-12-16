add_subdirectory(compat)

add_library(bof3_slice STATIC
	src/field_triggers.cpp
	src/sys/input.cpp
	src/sys/flags.cpp
	src/sys/fade.cpp
	src/ui/canvas.cpp
	src/title/title_screen.cpp
	src/menu/start_screen.cpp
	src/menu/name_entry.cpp
	src/menu/config_window.cpp
	src/camera/camera.cpp
	src/area/area_renderer.cpp
	src/runtime.cpp
)
add_library(bof3::slice ALIAS bof3_slice)
target_compile_features(bof3_slice PUBLIC cxx_std_23)
target_include_directories(bof3_slice PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_sources(bof3_slice PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/bof3/battle_animation.hpp
		include/bof3/content.hpp
		include/bof3/field_story.hpp
		include/bof3/field_triggers.hpp
		include/bof3/map_geometry.hpp
		include/bof3/rpg_formulas.hpp
		include/bof3/session.hpp
		include/bof3/ui_art.hpp
		include/bof3/world_map_content.hpp
)
target_link_libraries(bof3_slice
	PUBLIC
		openbof3::sdk_api
		openbof3::sdk_pack
		openbof3::sdk_modding
	PRIVATE
		foundation::host
		openbof3::warnings
)

# Zero-legacy game module: MUST link ZERO sdk_content_retail and ZERO game_legacy.{dll,so,dylib}!
add_library(bof3_game SHARED
	src/game.cpp
)
target_compile_features(bof3_game PRIVATE cxx_std_23)
target_include_directories(bof3_game PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(
	bof3_game
	PRIVATE
		bof3::slice
		openbof3::sdk_api
		foundation::host
		openbof3::warnings
)
if(UNIX AND NOT APPLE)
	target_compile_options(bof3_slice PRIVATE -fno-gnu-unique)
	target_compile_options(bof3_game PRIVATE -fno-gnu-unique)
endif()

if(BUILD_TESTING)
	add_executable(bof3_runtime_tests)
	target_include_directories(bof3_runtime_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
	target_link_libraries(bof3_runtime_tests
		PRIVATE
			bof3::slice
			bof3::compat
			openbof3::sdk_client
			foundation::host
			openbof3::test_main
			openbof3::warnings
	)
	target_compile_definitions(bof3_runtime_tests PRIVATE
		GAME_LIB_PATH="$<TARGET_FILE:bof3_game>"
		VANILLA_CAPS_LUAU="${CMAKE_CURRENT_SOURCE_DIR}/packs/vanilla_caps/scripts/control.luau"
	)
	add_dependencies(bof3_runtime_tests bof3_game)
	add_doctest_source(bof3_runtime_tests bof3_runtime tests/runtime_test.cpp)
	add_doctest_source(bof3_runtime_tests bof3_native_oracle_parity tests/native_oracle_parity_test.cpp)
endif()
