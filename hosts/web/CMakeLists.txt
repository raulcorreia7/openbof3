set(ENGINE_WEB_GAME_MODULE_TARGET "" CACHE STRING "Optional static game module CMake target for host_web")

add_executable(host_web
	platform.cpp
	save_share.cpp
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
if(ENGINE_WEB_GAME_MODULE_TARGET)
	if(NOT TARGET "${ENGINE_WEB_GAME_MODULE_TARGET}")
		message(FATAL_ERROR "Missing web game module '${ENGINE_WEB_GAME_MODULE_TARGET}'. Check the game build options and submodules.")
	endif()
	target_link_libraries(host_web PRIVATE "${ENGINE_WEB_GAME_MODULE_TARGET}")
	target_compile_definitions(host_web PRIVATE ENGINE_WEB_HAS_STATIC_GAME_MODULE=1)
endif()
engine_configure_wasm_executable(host_web WEB)

foreach(asset IN ITEMS index.html styles.css sources.toml.example)
	configure_file("${PROJECT_SOURCE_DIR}/web/${asset}" "${PROJECT_BINARY_DIR}/web/${asset}" COPYONLY)
endforeach()

set(_web_wgsl_outputs "")
find_program(WEB_SLANGC_EXECUTABLE NAMES slangc)
if(WEB_SLANGC_EXECUTABLE)
	set(_web_slang_dir "${PROJECT_SOURCE_DIR}/engine/client/shaders/slang")
	set(_web_wgsl_dir "${PROJECT_BINARY_DIR}/web/shaders")
	file(GLOB _web_slang_deps "${_web_slang_dir}/*.slang")
	set(_web_wgsl_entries
		"present.vert.slang:vertex:main:present.vert.wgsl"
		"present.frag.slang:fragment:main:present.frag.wgsl"
		"light_ao.frag.slang:fragment:main:light_ao.frag.wgsl"
		"light_composite.frag.slang:fragment:main:light_composite.frag.wgsl"
		"shadow_map_pbr.slang:fragment:shadowMapPbrMain:shadow_map_pbr.wgsl"
		"weather_particle.vert.slang:vertex:main:weather_particle.vert.wgsl"
		"weather_particle.frag.slang:fragment:main:weather_particle.frag.wgsl"
	)
	foreach(_entry IN LISTS _web_wgsl_entries)
		string(REPLACE ":" ";" _parts "${_entry}")
		list(GET _parts 0 _src_rel)
		list(GET _parts 1 _stage)
		list(GET _parts 2 _entry_fn)
		list(GET _parts 3 _dst_rel)
		set(_src "${_web_slang_dir}/${_src_rel}")
		set(_dst "${_web_wgsl_dir}/${_dst_rel}")
		if(EXISTS "${_src}")
			add_custom_command(
				OUTPUT "${_dst}"
				COMMAND "${CMAKE_COMMAND}" -E make_directory "${_web_wgsl_dir}"
				COMMAND "${WEB_SLANGC_EXECUTABLE}"
					-std 2026
					-target wgsl
					-stage ${_stage}
					-entry ${_entry_fn}
					-I "${_web_slang_dir}"
					"${_src}"
					-o "${_dst}"
				DEPENDS "${_src}" ${_web_slang_deps}
				COMMENT "Slang -> WGSL (web): ${_dst_rel}"
				VERBATIM
			)
			list(APPEND _web_wgsl_outputs "${_dst}")
		endif()
	endforeach()
endif()

set(_web_ts_sources
	"${PROJECT_SOURCE_DIR}/web/app.ts"
	"${PROJECT_SOURCE_DIR}/web/archive_extractor.ts"
	"${PROJECT_SOURCE_DIR}/web/audio_worklet.ts"
	"${PROJECT_SOURCE_DIR}/web/audio_worklet_processor.ts"
	"${PROJECT_SOURCE_DIR}/web/dev_console.ts"
	"${PROJECT_SOURCE_DIR}/web/disc_cache.ts"
	"${PROJECT_SOURCE_DIR}/web/disc_worker.ts"
	"${PROJECT_SOURCE_DIR}/web/embed.ts"
	"${PROJECT_SOURCE_DIR}/web/handle_store.ts"
	"${PROJECT_SOURCE_DIR}/web/input.ts"
	"${PROJECT_SOURCE_DIR}/web/modal.ts"
	"${PROJECT_SOURCE_DIR}/web/save_share.ts"
	"${PROJECT_SOURCE_DIR}/web/sources_loader.ts"
	"${PROJECT_SOURCE_DIR}/web/touch_pad.ts"
	"${PROJECT_SOURCE_DIR}/web/wasm_host.ts"
	"${PROJECT_SOURCE_DIR}/web/webgpu_presenter.ts"
)
set(_web_bundle_out "${PROJECT_BINARY_DIR}/web/app.js")
set(_web_worklet_out "${PROJECT_BINARY_DIR}/web/audio_worklet_processor.js")
set(_web_disc_out "${PROJECT_BINARY_DIR}/web/disc_worker.js")
find_program(ESBUILD_EXECUTABLE NAMES esbuild HINTS "${PROJECT_SOURCE_DIR}/web/node_modules/.bin")
find_program(TSC_EXECUTABLE NAMES tsc HINTS "${PROJECT_SOURCE_DIR}/web/node_modules/.bin")
find_program(DENO_EXECUTABLE NAMES deno)
if(ESBUILD_EXECUTABLE)
	add_custom_command(
		OUTPUT "${_web_bundle_out}" "${_web_worklet_out}" "${_web_disc_out}"
		COMMAND "${CMAKE_COMMAND}" -E make_directory "${PROJECT_BINARY_DIR}/web"
		COMMAND "${ESBUILD_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/web/app.ts"
			--bundle --format=esm --target=es2022 --platform=browser
			"--outfile=${_web_bundle_out}"
		COMMAND "${ESBUILD_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/web/audio_worklet_processor.ts"
			--bundle --format=esm --target=es2022 --platform=browser
			"--outfile=${_web_worklet_out}"
		COMMAND "${ESBUILD_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/web/disc_worker.ts"
			--bundle --format=iife --target=es2022 --platform=browser
			"--outfile=${_web_disc_out}"
		DEPENDS ${_web_ts_sources}
		COMMENT "Compiling browser and worker bundles with esbuild"
		VERBATIM
	)
elseif(TSC_EXECUTABLE)
	add_custom_command(
		OUTPUT "${_web_bundle_out}" "${_web_worklet_out}" "${_web_disc_out}"
		COMMAND "${CMAKE_COMMAND}" -E make_directory "${PROJECT_BINARY_DIR}/web"
		COMMAND "${TSC_EXECUTABLE}" -p "${PROJECT_SOURCE_DIR}/web/tsconfig.json"
			--noEmit false --rewriteRelativeImportExtensions
			--outDir "${PROJECT_BINARY_DIR}/web"
		DEPENDS ${_web_ts_sources} "${PROJECT_SOURCE_DIR}/web/tsconfig.json"
		COMMENT "Compiling web TypeScript modules with tsc"
		VERBATIM
	)
elseif(DENO_EXECUTABLE)
	add_custom_command(
		OUTPUT "${_web_bundle_out}" "${_web_worklet_out}" "${_web_disc_out}"
		COMMAND "${CMAKE_COMMAND}" -E make_directory "${PROJECT_BINARY_DIR}/web"
		COMMAND "${DENO_EXECUTABLE}" bundle --platform=browser --format=esm
			"--output=${_web_bundle_out}" "${PROJECT_SOURCE_DIR}/web/app.ts"
		COMMAND "${DENO_EXECUTABLE}" bundle --platform=browser --format=esm
			"--output=${_web_worklet_out}" "${PROJECT_SOURCE_DIR}/web/audio_worklet_processor.ts"
		COMMAND "${DENO_EXECUTABLE}" bundle --platform=browser --format=iife
			"--output=${_web_disc_out}" "${PROJECT_SOURCE_DIR}/web/disc_worker.ts"
		DEPENDS ${_web_ts_sources}
		COMMENT "Compiling browser and worker bundles with deno"
		VERBATIM
	)
else()
	message(FATAL_ERROR "Building host_web requires esbuild, tsc, or deno to compile web/*.ts into app.js")
endif()
add_custom_target(host_web_assets DEPENDS "${_web_bundle_out}" "${_web_worklet_out}" "${_web_disc_out}" ${_web_wgsl_outputs})
add_dependencies(host_web host_web_assets)
