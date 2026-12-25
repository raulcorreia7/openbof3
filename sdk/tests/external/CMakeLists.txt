cmake_minimum_required(VERSION 3.25)
project(ExternalGame LANGUAGES C CXX)
find_package(OpenBOF CONFIG REQUIRED)
add_library(external_game MODULE game.c)
set_target_properties(external_game PROPERTIES C_VISIBILITY_PRESET hidden)
target_compile_features(external_game PRIVATE c_std_11)
target_link_libraries(external_game PRIVATE OpenBOF::GameSDK)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/module$<$<BOOL:$<CONFIG>>:-$<CONFIG>>.txt"
	CONTENT "$<TARGET_FILE:external_game>")
openbof_add_game(external_game_cpp game.cpp)
target_compile_features(external_game_cpp PRIVATE cxx_std_17)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/module_cpp$<$<BOOL:$<CONFIG>>:-$<CONFIG>>.txt"
	CONTENT "$<TARGET_FILE:external_game_cpp>")
if(REQUIRE_HOST)
	file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/host$<$<BOOL:$<CONFIG>>:-$<CONFIG>>.txt"
		CONTENT "$<TARGET_FILE:OpenBOF::Headless>")
endif()
