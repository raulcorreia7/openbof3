add_executable(host_web
	web_platform.cpp
	main.cpp
)
set_target_properties(host_web PROPERTIES
	RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/web"
)
target_compile_features(host_web PRIVATE cxx_std_23)
target_link_libraries(host_web
	PRIVATE
		engine::rhi
		engine::sim
		engine::core
		engine::archive
		engine::platform
		engine::paths
		tomlplusplus::tomlplusplus
		engine::warnings
)
engine_configure_wasm_executable(host_web WEB)

foreach(asset IN ITEMS index.html styles.css app.js sources_loader.mjs sources.toml.example)
	configure_file("${PROJECT_SOURCE_DIR}/web/${asset}" "${PROJECT_BINARY_DIR}/web/${asset}" COPYONLY)
endforeach()
