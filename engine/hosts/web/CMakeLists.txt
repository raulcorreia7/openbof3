add_executable(openbof_web
	src/web_platform.cpp
	src/main.cpp
)
set_target_properties(openbof_web PROPERTIES
	RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/web"
)
target_compile_features(openbof_web PRIVATE cxx_std_23)
target_link_libraries(openbof_web
	PRIVATE
		engine::rhi
		engine::sim
		engine::base
		engine::archive
		engine::platform
		engine::paths
		tomlplusplus::tomlplusplus
		engine::warnings
)
openbof_configure_wasm_executable(openbof_web WEB)

foreach(asset IN ITEMS index.html styles.css app.js sources_loader.mjs sources.toml.example)
	configure_file("${PROJECT_SOURCE_DIR}/web/${asset}" "${PROJECT_BINARY_DIR}/web/${asset}" COPYONLY)
endforeach()
