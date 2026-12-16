if(NOT TARGET engine::slang)
	message(FATAL_ERROR "The client requires shader compilation")
endif()
add_executable(openbof3_client main.cpp renderer.cpp media.cpp retro.cpp)
target_link_libraries(openbof3_client PRIVATE foundation::host engine::client openbof3::warnings)
set_target_properties(openbof3_client PROPERTIES
	RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin"
	OUTPUT_NAME openbof
)
