# Emscripten / WebAssembly toolchain and dependency wiring.
# Included from cmake/SystemPackages.cmake only when EMSCRIPTEN is active.

set(OPENBOF_RUNTIME_LIB_TYPE STATIC CACHE INTERNAL "Static runtime linkage for Emscripten")
set(OPENBOF3_LUAU_CODEGEN OFF CACHE BOOL "Native Luau CodeGen is unavailable on wasm32" FORCE)
set(ENABLE_RECAST OFF CACHE BOOL "RecastNavigation is disabled on wasm32" FORCE)
set(ENABLE_BENCHMARKS OFF CACHE BOOL "Host microbenchmarks are disabled on wasm32" FORCE)
set(ENABLE_BOX3D OFF CACHE BOOL "Use deterministic built-in physics on wasm32" FORCE)

# Exception handling and dynamic memory defaults shared across every WASM target.
add_compile_options(-fwasm-exceptions)
add_link_options(-fwasm-exceptions)

# Synthesize ZLIB::ZLIB from Emscripten's built-in zlib port.
if(NOT TARGET ZLIB::ZLIB)
	add_library(ZLIB::ZLIB INTERFACE IMPORTED)
	set_target_properties(ZLIB::ZLIB PROPERTIES
		INTERFACE_COMPILE_OPTIONS "-sUSE_ZLIB=1"
		INTERFACE_LINK_OPTIONS "-sUSE_ZLIB=1"
	)
endif()

# Header-only GLM discovery (override with -DGLM_INCLUDE_DIR=/path/to/glm).
# Never pass /usr/include directly to Emscripten or host C headers shadow libc++.
if(NOT GLM_INCLUDE_DIR)
	find_path(_host_glm_root glm/glm.hpp HINTS /usr/include /usr/local/include NO_CMAKE_FIND_ROOT_PATH)
	if(_host_glm_root STREQUAL "/usr/include" OR _host_glm_root STREQUAL "/usr/local/include")
		set(_wasm_glm_root "${CMAKE_BINARY_DIR}/wasm_deps")
		file(COPY "${_host_glm_root}/glm" DESTINATION "${_wasm_glm_root}")
		set(GLM_INCLUDE_DIR "${_wasm_glm_root}" CACHE PATH "Isolated GLM headers for wasm32" FORCE)
	elseif(_host_glm_root)
		set(GLM_INCLUDE_DIR "${_host_glm_root}" CACHE PATH "GLM headers for wasm32" FORCE)
	endif()
endif()
if(NOT GLM_INCLUDE_DIR)
	message(FATAL_ERROR "Emscripten build requires header-only GLM (glm/glm.hpp). Pass -DGLM_INCLUDE_DIR=<path>.")
endif()

# simdjson v5.4.1 single-header source compiled for wasm32 (offline override supported).
if(NOT TARGET PkgConfig::SIMDJSON)
	set(OPENBOF_SIMDJSON_SOURCE_DIR "" CACHE PATH "Offline local override for simdjson singleheader")
	set(_simdjson_root "${OPENBOF_SIMDJSON_SOURCE_DIR}")
	if(NOT _simdjson_root)
		include(FetchContent)
		FetchContent_Declare(
			openbof_simdjson
			URL "https://codeload.github.com/simdjson/simdjson/tar.gz/refs/tags/v5.4.1"
			URL_HASH "SHA256=69441a278d01f834d3af21b6298ed7943afebfd04053b3830d584b2c4149f646"
			DOWNLOAD_EXTRACT_TIMESTAMP TRUE
		)
		FetchContent_MakeAvailable(openbof_simdjson)
		set(_simdjson_root "${openbof_simdjson_SOURCE_DIR}/singleheader")
	endif()
	if(NOT EXISTS "${_simdjson_root}/simdjson.h" OR NOT EXISTS "${_simdjson_root}/simdjson.cpp")
		message(FATAL_ERROR "simdjson singleheader files not found under '${_simdjson_root}'")
	endif()
	add_library(openbof_simdjson_wasm STATIC "${_simdjson_root}/simdjson.cpp")
	target_compile_features(openbof_simdjson_wasm PUBLIC cxx_std_17)
	target_include_directories(openbof_simdjson_wasm SYSTEM PUBLIC "${_simdjson_root}")
	target_compile_options(openbof_simdjson_wasm PRIVATE -w)
	add_library(PkgConfig::SIMDJSON ALIAS openbof_simdjson_wasm)
endif()

function(openbof_configure_wasm_executable target)
	set(options WEB)
	cmake_parse_arguments(ARG "${options}" "" "" ${ARGN})
	set_target_properties(${target} PROPERTIES SUFFIX ".js")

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
			"-sENVIRONMENT=web,node"
			"-sMODULARIZE=1"
			"-sEXPORT_NAME=createOpenBOF"
			"-sMIN_WEBGL_VERSION=2"
			"-sMAX_WEBGL_VERSION=2"
			"-lidbfs.js"
			"-sEXPORTED_RUNTIME_METHODS=ccall,cwrap,FS,IDBFS,UTF8ToString,stringToUTF8"
			"-sEXPORTED_FUNCTIONS=_openbof_web_init,_openbof_web_mount_pack_file,_openbof_web_step_ticks,_openbof_web_push_input,_openbof_web_sync_saves,_openbof_web_status_json,_openbof_web_shutdown,_malloc,_free"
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
