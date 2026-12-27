cmake_minimum_required(VERSION 3.25)
project(CoreConsumer LANGUAGES CXX)

add_subdirectory(../.. core)
if(TARGET engine::platform OR TARGET engine::archive OR TARGET engine::core OR TARGET ZLIB::ZLIB)
	message(FATAL_ERROR "The standalone virtual filesystem must not require platform or runtime adapters")
endif()

add_executable(core_consumer main.cpp)
target_link_libraries(core_consumer PRIVATE engine::io)
enable_testing()
add_test(NAME core_consumer COMMAND core_consumer)
