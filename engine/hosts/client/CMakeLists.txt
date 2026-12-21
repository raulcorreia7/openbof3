if(NOT TARGET engine::slang)
	message(FATAL_ERROR "The client requires shader compilation")
endif()
add_executable(${ENGINE_CLIENT_TARGET} main.cpp renderer.cpp media.cpp retro.cpp)
target_link_libraries(${ENGINE_CLIENT_TARGET} PRIVATE foundation::host foundation::paths engine::client engine::warnings)
set_target_properties(${ENGINE_CLIENT_TARGET} PROPERTIES
	RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin"
)
