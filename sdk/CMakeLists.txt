cmake_minimum_required(VERSION 3.25)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	project(EngineGameSDK LANGUAGES NONE)
	include(CTest)
	set(ENGINE_HEADLESS "" CACHE FILEPATH "Optional headless host for the installed SDK test")
elseif(TARGET host_headless AND NOT TARGET Engine::Headless)
	set(ENGINE_HEADLESS "$<TARGET_FILE:host_headless>")
endif()

if(NOT TARGET Engine::GameSDK)
	add_subdirectory(abi)
endif()
install(TARGETS engine_game_sdk EXPORT EngineSDK
	FILE_SET HEADERS DESTINATION include COMPONENT GameSDK
)
install(EXPORT EngineSDK NAMESPACE Engine:: FILE EngineSDKTargets.cmake
	DESTINATION share/cmake/EngineSDK COMPONENT GameSDK
)

install(FILES cmake/EngineSDKConfig.cmake cmake/game.cmake
	DESTINATION share/cmake/EngineSDK COMPONENT GameSDK
)

if(BUILD_TESTING)
	set(consumer_platform)
	foreach(key IN ITEMS CMAKE_TOOLCHAIN_FILE CMAKE_SYSTEM_NAME CMAKE_SYSTEM_PROCESSOR CMAKE_C_COMPILER
			CMAKE_CXX_COMPILER CMAKE_RC_COMPILER CMAKE_SYSROOT ANDROID_ABI ANDROID_PLATFORM ANDROID_STL)
		if(DEFINED ${key} AND (CMAKE_CROSSCOMPILING OR CMAKE_TOOLCHAIN_FILE))
			list(APPEND consumer_platform "-D${key}=${${key}}")
		endif()
	endforeach()
	# Match the sanitizer runtime in the installed libraries, including dynamically loaded games.
	string(REGEX MATCH "-fsanitize=[^ ]+" sanitizer_flag "${CMAKE_C_FLAGS} ${CMAKE_CXX_FLAGS}")
	if(sanitizer_flag)
		foreach(lang IN ITEMS C CXX)
			list(APPEND consumer_platform "-DCMAKE_${lang}_COMPILER=${CMAKE_${lang}_COMPILER}"
				"-DCMAKE_${lang}_FLAGS=${sanitizer_flag}")
		endforeach()
	endif()
	add_test(NAME sdk_external_c_game
		COMMAND "${CMAKE_COMMAND}"
			"-DCONSUMER_PLATFORM=${consumer_platform}"
			"-DGENERATOR=${CMAKE_GENERATOR}"
			"-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
			"-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
			"-DCROSS=${CMAKE_CROSSCOMPILING}"
			"-DHOST=${ENGINE_HEADLESS}"
			"-DCLIENT=$<$<TARGET_EXISTS:host_desktop>:$<TARGET_FILE:host_desktop>>"
			"-DROOT=${PROJECT_BINARY_DIR}"
			"-DREQUIRE_HOST=$<TARGET_EXISTS:Engine::Headless>"
			"-DHAS_EDITOR_FFI=$<TARGET_EXISTS:engine_editor_ffi>"
			"-DCONFIG=$<CONFIG>"
			-P "${CMAKE_CURRENT_SOURCE_DIR}/tests/external.cmake"
	)
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	return()
endif()

include(cmake/game.cmake)

set(_sdk_staged_inc "${CMAKE_CURRENT_BINARY_DIR}/include")
foreach(_h IN ITEMS types.hpp runtime.hpp game_api.hpp host_bridge.hpp render.hpp ui.hpp)
	configure_file("${CMAKE_CURRENT_SOURCE_DIR}/cpp/${_h}" "${_sdk_staged_inc}/sdk/${_h}" COPYONLY)
endforeach()

engine_library(engine_sdk_api
	TYPE INTERFACE
	ALIAS sdk::api
	HEADER_BASE "${_sdk_staged_inc}"
	HEADERS
		"${_sdk_staged_inc}/sdk/types.hpp"
		"${_sdk_staged_inc}/sdk/runtime.hpp"
		"${_sdk_staged_inc}/sdk/game_api.hpp"
		"${_sdk_staged_inc}/sdk/host_bridge.hpp"
	PUBLIC_LIBS Engine::GameSDK engine::sim engine::core engine::primitives
)

if(TARGET engine_client)
	engine_library(engine_sdk_client
		TYPE INTERFACE
		ALIAS sdk::client
		HEADER_BASE "${_sdk_staged_inc}"
		HEADERS
			"${_sdk_staged_inc}/sdk/render.hpp"
			"${_sdk_staged_inc}/sdk/ui.hpp"
		PUBLIC_LIBS sdk::api engine::client
	)
	if(TARGET engine::slang)
		target_link_libraries(engine_sdk_client INTERFACE engine::slang)
	endif()
endif()

if(ENGINE_BUILD_CONTENT)
	add_subdirectory(content)
endif()

engine_library(engine_sdk
	TYPE INTERFACE
	ALIAS sdk::sdk
	PUBLIC_LIBS sdk::api
)

set(_editor_ffi_staged_inc "${CMAKE_CURRENT_BINARY_DIR}/editor_ffi_include")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/editor_ffi.h" "${_editor_ffi_staged_inc}/sdk/editor_ffi.h" COPYONLY)

engine_library(engine_editor_ffi
	TYPE SHARED
	ALIAS engine::editor_ffi Engine::EditorFFI
	HEADER_BASE "${_editor_ffi_staged_inc}"
	SOURCES
		ffi/editor_session_vfs.cpp
		ffi/editor_session_prototypes.cpp
		ffi/editor_session_runtime.cpp
		ffi/editor_session_api.cpp
	HEADERS
		"${_editor_ffi_staged_inc}/sdk/editor_ffi.h"
	PRIVATE_LIBS
		engine::sim
		engine::modding
		engine::core
		engine::platform
		engine::io
		engine::primitives
		engine::game_abi
	PRIVATE_DEFS
		ENGINE_EDITOR_FFI_BUILD=1
)
if(TARGET engine_client AND ENGINE_RHI_BACKEND STREQUAL "sdl_gpu")
	target_link_libraries(engine_editor_ffi PRIVATE engine::client)
	target_compile_definitions(engine_editor_ffi PRIVATE ENGINE_EDITOR_NATIVE_RENDERER=1)
endif()
set_target_properties(engine_editor_ffi PROPERTIES
	EXPORT_NAME EditorFFI
	INTERFACE_COMPILE_FEATURES ""
	C_VISIBILITY_PRESET hidden
	CXX_VISIBILITY_PRESET hidden
	VISIBILITY_INLINES_HIDDEN ON
	INSTALL_RPATH "$ORIGIN"
	LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
	RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
)
if(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
	set(editor_exports "${CMAKE_CURRENT_BINARY_DIR}/editor_ffi.ver")
	file(GENERATE OUTPUT "${editor_exports}" CONTENT "{ global: engine_editor_*; local: *; };\n")
	set_property(TARGET engine_editor_ffi APPEND PROPERTY LINK_DEPENDS "${editor_exports}")
	target_link_options(engine_editor_ffi PRIVATE "-Wl,--version-script=${editor_exports}")
endif()

set(ENGINE_EDITOR_FFI_VERSION "1.0.0")
set(ENGINE_EDITOR_FFI_PC_PREFIX_REL "../..")
if(NOT WIN32)
	set(ENGINE_EDITOR_FFI_PC_RPATH " -Wl,-rpath,\${libdir}")
endif()
configure_file(
	"${CMAKE_CURRENT_SOURCE_DIR}/cmake/engine_editor_ffi.pc.in"
	"${CMAKE_CURRENT_BINARY_DIR}/engine_editor_ffi.pc"
	@ONLY
)

if(PROJECT_IS_TOP_LEVEL AND MINGW AND CMAKE_CROSSCOMPILING)
	set(editor_runtime_deps RUNTIME_DEPENDENCY_SET EditorFFI)
endif()
install(TARGETS engine_editor_ffi ${editor_runtime_deps}
	FILE_SET HEADERS DESTINATION include COMPONENT EditorFFI
	LIBRARY DESTINATION lib COMPONENT EditorFFI
	ARCHIVE DESTINATION lib COMPONENT EditorFFI
	RUNTIME DESTINATION bin COMPONENT EditorFFI
)
install(FILES cmake/EngineEditorFFIConfig.cmake
	DESTINATION share/cmake/EngineEditorFFI COMPONENT EditorFFI
)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/engine_editor_ffi.pc"
	DESTINATION lib/pkgconfig COMPONENT EditorFFI
)

if(BUILD_TESTING)
	find_package(Threads REQUIRED)
	add_library(test_editor_ffi_starter_game MODULE tests/external/game.cpp)
	target_compile_features(test_editor_ffi_starter_game PRIVATE cxx_std_17)
	set_target_properties(test_editor_ffi_starter_game PROPERTIES
		CXX_VISIBILITY_PRESET hidden
		VISIBILITY_INLINES_HIDDEN ON
		LIBRARY_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/tests"
		RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/tests"
	)
	target_link_libraries(test_editor_ffi_starter_game PRIVATE Engine::GameSDK)

	engine_test(sdk_editor_ffi_c_test
		SOURCES ffi/tests/editor_ffi_c_test.c
		LIBS engine::editor_ffi Threads::Threads
		DEFS
			EDITOR_FFI_TEST_MODULE_PATH="$<TARGET_FILE:test_editor_ffi_starter_game>"
			EDITOR_FFI_TEST_PACK_PATH="${CMAKE_CURRENT_SOURCE_DIR}/tests/external"
		NO_TEST_MAIN
		NO_WARNINGS
	)
	add_dependencies(sdk_editor_ffi_c_test test_editor_ffi_starter_game)
	if(TARGET engine_client AND ENGINE_RHI_BACKEND STREQUAL "sdl_gpu")
		target_compile_definitions(sdk_editor_ffi_c_test PRIVATE EDITOR_FFI_TEST_GPU=1)
	endif()
	set_target_properties(sdk_editor_ffi_c_test PROPERTIES
		C_STANDARD 11
		C_STANDARD_REQUIRED ON
		C_EXTENSIONS OFF
	)
	target_compile_options(sdk_editor_ffi_c_test PRIVATE
		$<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wconversion -Wsign-conversion>
		$<$<AND:$<BOOL:${ENABLE_STRICT_WARNINGS}>,$<C_COMPILER_ID:GNU,Clang,AppleClang>>:-Werror>
	)
endif()
