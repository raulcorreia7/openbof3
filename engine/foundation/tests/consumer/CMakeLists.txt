cmake_minimum_required(VERSION 3.24)
project(FoundationConsumer LANGUAGES CXX)

add_subdirectory(../.. foundation)
if(TARGET foundation::host OR TARGET foundation::archive OR TARGET ZLIB::ZLIB)
	message(FATAL_ERROR "The standalone virtual filesystem must not require platform adapters")
endif()

add_executable(foundation_consumer main.cpp)
target_link_libraries(foundation_consumer PRIVATE foundation::io)
enable_testing()
add_test(NAME foundation_consumer COMMAND foundation_consumer)
