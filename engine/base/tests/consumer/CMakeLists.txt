cmake_minimum_required(VERSION 3.25)
project(BaseConsumer LANGUAGES CXX)

add_subdirectory(../.. base)
if(TARGET engine::platform OR TARGET engine::archive OR TARGET engine::base OR TARGET ZLIB::ZLIB)
	message(FATAL_ERROR "The standalone virtual filesystem must not require platform or runtime adapters")
endif()

add_executable(base_consumer main.cpp)
target_link_libraries(base_consumer PRIVATE engine::io)
enable_testing()
add_test(NAME base_consumer COMMAND base_consumer)
