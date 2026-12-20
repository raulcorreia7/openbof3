cmake_minimum_required(VERSION 3.24)
project(GameplayConsumer LANGUAGES CXX)

set(OPENBOF_BUILD_GAMEPLAY ON)
set(BUILD_TESTING OFF)
add_subdirectory("../../../.." openbof EXCLUDE_FROM_ALL)
if(TARGET bof3_game OR TARGET bof3_legacy OR TARGET bof3_session OR TARGET bof3_slice)
	message(FATAL_ERROR "Gameplay-only builds must leave the campaign and importer disabled")
endif()

add_executable(conversion main.cpp)
target_link_libraries(conversion PRIVATE bof3::gameplay)
enable_testing()
add_test(NAME gameplay_consumer COMMAND conversion)
