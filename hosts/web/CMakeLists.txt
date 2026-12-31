add_executable(host_web
	platform.cpp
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
		engine::warnings
)
engine_configure_wasm_executable(host_web WEB)

foreach(asset IN ITEMS index.html styles.css sources.toml.example)
	configure_file("${PROJECT_SOURCE_DIR}/web/${asset}" "${PROJECT_BINARY_DIR}/web/${asset}" COPYONLY)
endforeach()

set(_web_ts_sources
	"${PROJECT_SOURCE_DIR}/web/app.ts"
	"${PROJECT_SOURCE_DIR}/web/archive_extractor.ts"
	"${PROJECT_SOURCE_DIR}/web/sources_loader.ts"
)
set(_web_bundle_out "${PROJECT_BINARY_DIR}/web/app.js")
find_program(ESBUILD_EXECUTABLE NAMES esbuild)
find_program(TSC_EXECUTABLE NAMES tsc)
find_program(DENO_EXECUTABLE NAMES deno)
if(ESBUILD_EXECUTABLE)
	add_custom_command(
		OUTPUT "${_web_bundle_out}"
		COMMAND "${CMAKE_COMMAND}" -E make_directory "${PROJECT_BINARY_DIR}/web"
		COMMAND "${ESBUILD_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/web/app.ts"
			--bundle --format=esm --target=es2022 --platform=browser
			"--outfile=${_web_bundle_out}"
		DEPENDS ${_web_ts_sources}
		COMMENT "Compiling web TypeScript bundle app.js with esbuild"
		VERBATIM
	)
elseif(TSC_EXECUTABLE)
	add_custom_command(
		OUTPUT "${_web_bundle_out}"
		COMMAND "${CMAKE_COMMAND}" -E make_directory "${PROJECT_BINARY_DIR}/web"
		COMMAND "${TSC_EXECUTABLE}" --target ES2022 --module ESNext --moduleResolution Bundler
			--lib ES2022,DOM,DOM.Iterable --strict --rewriteRelativeImportExtensions
			--outDir "${PROJECT_BINARY_DIR}/web" ${_web_ts_sources}
		DEPENDS ${_web_ts_sources}
		COMMENT "Compiling web TypeScript modules with tsc"
		VERBATIM
	)
elseif(DENO_EXECUTABLE)
	add_custom_command(
		OUTPUT "${_web_bundle_out}"
		COMMAND "${CMAKE_COMMAND}" -E make_directory "${PROJECT_BINARY_DIR}/web"
		COMMAND "${DENO_EXECUTABLE}" bundle --platform=browser --format=esm
			"--output=${_web_bundle_out}" "${PROJECT_SOURCE_DIR}/web/app.ts"
		DEPENDS ${_web_ts_sources}
		COMMENT "Compiling web TypeScript bundle app.js with deno"
		VERBATIM
	)
else()
	message(FATAL_ERROR "Building host_web requires esbuild, tsc, or deno to compile web/*.ts into app.js")
endif()
add_custom_target(host_web_assets DEPENDS "${_web_bundle_out}")
add_dependencies(host_web host_web_assets)
