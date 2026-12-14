add_library(sandbox_game SHARED
	src/sandbox_game.cpp
)
target_compile_features(sandbox_game PRIVATE cxx_std_23)
target_link_libraries(sandbox_game PRIVATE openbof3::sdk_api openbof3::warnings)
if(UNIX AND NOT APPLE)
	target_compile_options(sandbox_game PRIVATE -fno-gnu-unique)
endif()

if(BUILD_TESTING)
	add_test(
		NAME games_sandbox_tc
		COMMAND $<TARGET_FILE:openbof3_headless>
			--pack ${CMAKE_CURRENT_SOURCE_DIR}
			--game $<TARGET_FILE:sandbox_game>
			--ticks 120
			--verify-zero-alloc
			--verify-formats
	)
endif()
