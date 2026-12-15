if(NOT TARGET engine::slang)
	message(FATAL_ERROR "The SDL GPU client requires shader compilation")
endif()
add_executable(openbof3_client main.cpp renderer.cpp media.cpp retro.cpp)
target_link_libraries(openbof3_client PRIVATE foundation::host engine::client pl_mpeg::pl_mpeg openbof3::warnings)
set_target_properties(openbof3_client PROPERTIES
	OUTPUT_NAME openbof
	RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin"
)

# Preserve the original build-tree launcher paths for existing scripts.
if(UNIX)
	foreach(launcher IN ITEMS openbof3_client openbof)
		add_custom_command(TARGET openbof3_client POST_BUILD
			COMMAND ${CMAKE_COMMAND} -E create_symlink "$<TARGET_FILE:openbof3_client>" "${CMAKE_CURRENT_BINARY_DIR}/${launcher}"
			VERBATIM)
	endforeach()
endif()
