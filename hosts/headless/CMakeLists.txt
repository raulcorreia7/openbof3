add_executable(${ENGINE_HEADLESS_TARGET}
	allocations.cpp
	main.cpp
	options.cpp
)
set_target_properties(${ENGINE_HEADLESS_TARGET} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")
target_compile_features(${ENGINE_HEADLESS_TARGET} PRIVATE cxx_std_23)
target_link_libraries(${ENGINE_HEADLESS_TARGET}
	PRIVATE
		engine::rhi_null
		engine::sim
		engine::modding
		engine::core
		engine::platform
		engine::paths
		engine::warnings
)
if(EMSCRIPTEN)
	engine_configure_wasm_executable(${ENGINE_HEADLESS_TARGET})
elseif(UNIX AND NOT APPLE)
	target_link_options(${ENGINE_HEADLESS_TARGET} PRIVATE -Wl,--exclude-libs,ALL)
endif()
