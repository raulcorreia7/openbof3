# Emscripten / WebAssembly toolchain and dependency wiring.
# Included from cmake/SystemPackages.cmake only when EMSCRIPTEN is active.

set(ENGINE_RUNTIME_LIB_TYPE STATIC CACHE INTERNAL "Static runtime linkage for Emscripten")
set(ENGINE_LUAU_CODEGEN OFF CACHE BOOL "Native Luau CodeGen is unavailable on wasm32" FORCE)
set(ENGINE_ENABLE_AV1 OFF CACHE BOOL "AV1 WebM decoder is disabled on wasm32" FORCE)
set(ENABLE_BENCHMARKS OFF CACHE BOOL "Host microbenchmarks are disabled on wasm32" FORCE)
set(ENABLE_BOX3D OFF CACHE BOOL "Use deterministic built-in physics on wasm32" FORCE)

# Asyncify fibers need JS exceptions. Treat ABI signature mismatches as
# link errors for both executables and shared modules.
add_compile_options(-fexceptions)
add_link_options(-fexceptions "-Wl,--fatal-warnings")

# Synthesize ZLIB::ZLIB from Emscripten's built-in zlib port.
if(NOT TARGET ZLIB::ZLIB)
	add_library(ZLIB::ZLIB INTERFACE IMPORTED)
	set_target_properties(ZLIB::ZLIB PROPERTIES
		INTERFACE_COMPILE_OPTIONS "-sUSE_ZLIB=1"
		INTERFACE_LINK_OPTIONS "-sUSE_ZLIB=1"
	)
endif()

function(engine_configure_wasm_executable target)
	set(options WEB)
	cmake_parse_arguments(ARG "${options}" "" "" ${ARGN})
	set_target_properties(${target} PROPERTIES SUFFIX ".js")
	get_target_property(_output_dir ${target} RUNTIME_OUTPUT_DIRECTORY)
	configure_file("${PROJECT_SOURCE_DIR}/docs/notices/zstd.txt" "${_output_dir}/zstd.txt" COPYONLY)

	target_link_options(${target} PRIVATE
		"-sUSE_ZLIB=1"
		"-sALLOW_MEMORY_GROWTH=1"
		"-sINITIAL_MEMORY=67108864"
		"-sMAXIMUM_MEMORY=1073741824"
		"-sSTACK_SIZE=2097152"
		"-sFORCE_FILESYSTEM=1"
		"$<$<CONFIG:Release>:-O3>"
	)

	if(ARG_WEB)
		target_link_options(${target} PRIVATE
			"-sENVIRONMENT=web,worker,node"
			"-sMODULARIZE=1"
			"-sEXPORT_NAME=createEngine"
			"-sMIN_WEBGL_VERSION=2"
			"-sMAX_WEBGL_VERSION=2"
			"-sASYNCIFY=1"
			"-sASYNCIFY_STACK_SIZE=65536"
			"-lidbfs.js"
			"-sEXPORTED_RUNTIME_METHODS=ccall,cwrap,FS,IDBFS,UTF8ToString,stringToUTF8,HEAPF32,HEAPU32"
			"-sEXPORTED_FUNCTIONS=_host_web_init,_host_web_mount_pack_file,_host_web_step_ticks,_host_web_push_input,_host_web_sync_saves,_host_web_status_json,_host_web_shutdown,_malloc,_free"
		)
	else()
		target_link_options(${target} PRIVATE
			"-sENVIRONMENT=node,web"
			"-sNODERAWFS=0"
			"-sEXIT_RUNTIME=1"
			"-sEXPORTED_RUNTIME_METHODS=FS,callMain"
		)
	endif()
endfunction()
