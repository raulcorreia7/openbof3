add_executable(${ENGINE_HEADLESS_TARGET}
	src/main.cpp
	src/options.cpp
)
set_target_properties(${ENGINE_HEADLESS_TARGET} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")
target_compile_features(${ENGINE_HEADLESS_TARGET} PRIVATE cxx_std_23)
target_link_libraries(${ENGINE_HEADLESS_TARGET}
	PRIVATE
		engine::rhi_null
		engine::sim
		engine::base
		engine::platform
		engine::paths
		tomlplusplus::tomlplusplus
		engine::warnings
)
if(EMSCRIPTEN)
	openbof_configure_wasm_executable(${ENGINE_HEADLESS_TARGET})
elseif(UNIX AND NOT APPLE)
	target_compile_options(${ENGINE_HEADLESS_TARGET} PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
	target_link_options(${ENGINE_HEADLESS_TARGET} PRIVATE -Wl,--exclude-libs,ALL)
endif()
