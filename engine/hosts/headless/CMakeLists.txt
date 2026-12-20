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

if(PROJECT_IS_TOP_LEVEL AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
	add_executable(OpenBOF::Headless ALIAS openbof3_headless)
	set_target_properties(openbof3_headless PROPERTIES EXPORT_NAME Headless INSTALL_RPATH "$ORIGIN/../lib")
	set_target_properties(engine_sim engine_core PROPERTIES INSTALL_RPATH "$ORIGIN")
	install(TARGETS openbof3_headless EXPORT OpenBOF RUNTIME DESTINATION bin COMPONENT GameSDK)
	install(TARGETS engine_sim engine_core LIBRARY DESTINATION lib COMPONENT GameSDK)
endif()
