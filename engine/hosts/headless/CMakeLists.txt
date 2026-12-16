add_executable(openbof3_headless
	src/main.cpp
)
set_target_properties(openbof3_headless PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")
target_compile_features(openbof3_headless PRIVATE cxx_std_23)
target_link_libraries(openbof3_headless
	PRIVATE
		engine::rhi_null
		engine::sim
		engine::core
		foundation::host
		tomlplusplus::tomlplusplus
		openbof3::warnings
)
if(UNIX AND NOT APPLE)
	target_compile_options(openbof3_headless PRIVATE -fno-gnu-unique)
	target_link_options(openbof3_headless PRIVATE -Wl,--exclude-libs,ALL)
endif()
