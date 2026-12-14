add_executable(openbof3_headless
	src/main.cpp
)
target_compile_features(openbof3_headless PRIVATE cxx_std_23)
target_link_libraries(openbof3_headless
	PRIVATE
		engine::rhi
		engine::sim
		engine::core
		foundation::host
		tomlplusplus::tomlplusplus
		openbof3::warnings
)
