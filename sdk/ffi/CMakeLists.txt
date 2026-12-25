include(GNUInstallDirs)

set(_ffi_staged_inc "${CMAKE_CURRENT_BINARY_DIR}/include")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/ffi.h" "${_ffi_staged_inc}/openbof/ffi.h" COPYONLY)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/editor_host.h" "${_ffi_staged_inc}/openbof/editor_host.h" COPYONLY)

add_library(openbof_ffi SHARED
	abi.cpp
	memcard.cpp
	emi.cpp
	tim.cpp
	vab.cpp
)
add_library(openbof::ffi ALIAS openbof_ffi)

target_compile_features(openbof_ffi PRIVATE cxx_std_23)
target_compile_definitions(openbof_ffi PRIVATE OPENBOF_FFI_BUILD=1)
target_sources(openbof_ffi PUBLIC
	FILE_SET HEADERS
	BASE_DIRS "${_ffi_staged_inc}"
	FILES
		"${_ffi_staged_inc}/openbof/ffi.h"
)
if(TARGET bof3::retail)
	target_link_libraries(openbof_ffi PRIVATE bof3::retail)
endif()

set_target_properties(openbof_ffi PROPERTIES
	EXPORT_NAME FFI
	C_VISIBILITY_PRESET hidden
	CXX_VISIBILITY_PRESET hidden
	VISIBILITY_INLINES_HIDDEN ON
	LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
	RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
)
target_compile_options(openbof_ffi PRIVATE
	$<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wconversion -Wsign-conversion>
	$<$<AND:$<BOOL:${ENABLE_STRICT_WARNINGS}>,$<CXX_COMPILER_ID:GNU,Clang,AppleClang>>:-Werror>
	"$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>"
	"$<$<COMPILE_LANG_AND_ID:C,GNU>:-fno-gnu-unique>"
)
target_link_options(openbof_ffi PRIVATE
	$<$<AND:$<PLATFORM_ID:Linux>,$<CXX_COMPILER_ID:GNU,Clang>>:-Wl,--exclude-libs,ALL>
)

set(OPENBOF_FFI_VERSION "2.0.0")
file(RELATIVE_PATH OPENBOF_FFI_PC_PREFIX_REL "/${CMAKE_INSTALL_LIBDIR}/pkgconfig" "/")
string(REGEX REPLACE "/+$" "" OPENBOF_FFI_PC_PREFIX_REL "${OPENBOF_FFI_PC_PREFIX_REL}")
configure_file(
	"${CMAKE_CURRENT_SOURCE_DIR}/cmake/openbof_ffi.pc.in"
	"${CMAKE_CURRENT_BINARY_DIR}/openbof_ffi.pc"
	@ONLY
)

install(TARGETS openbof_ffi EXPORT OpenBOFFFI
	FILE_SET HEADERS DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}" COMPONENT FFI
	LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT FFI
	ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT FFI
	RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}" COMPONENT FFI
)
install(EXPORT OpenBOFFFI NAMESPACE OpenBOF:: FILE OpenBOFFFITargets.cmake
	DESTINATION share/cmake/OpenBOFFFI COMPONENT FFI
)
install(FILES cmake/OpenBOFFFIConfig.cmake
	DESTINATION share/cmake/OpenBOFFFI COMPONENT FFI
)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/openbof_ffi.pc"
	DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig" COMPONENT FFI
)

if(BUILD_TESTING)
	add_executable(sdk_ffi_c_test tests/ffi_c_test.c)
	set_target_properties(sdk_ffi_c_test PROPERTIES
		C_STANDARD 11
		C_STANDARD_REQUIRED ON
		C_EXTENSIONS OFF
	)
	target_link_libraries(sdk_ffi_c_test PRIVATE openbof::ffi)
	target_compile_options(sdk_ffi_c_test PRIVATE
		$<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wconversion -Wsign-conversion>
		$<$<AND:$<BOOL:${ENABLE_STRICT_WARNINGS}>,$<C_COMPILER_ID:GNU,Clang,AppleClang>>:-Werror>
	)
	add_test(NAME sdk_ffi_c_test COMMAND sdk_ffi_c_test)
endif()

if(TARGET engine_client)
	add_library(openbof_editor_host SHARED
		editor_host/lifecycle.cpp
		editor_host/session.cpp
		editor_host/raster.cpp
		editor_host/entity_json.cpp
		editor_host/console.cpp
		editor_host/live_edit.cpp
		editor_host/runtime_control.cpp
		editor_host/state_domains.cpp
	)
	add_library(openbof::editor_host ALIAS openbof_editor_host)

	target_compile_features(openbof_editor_host PRIVATE cxx_std_23)
	target_compile_definitions(openbof_editor_host PRIVATE OPENBOF_EDITOR_HOST_BUILD=1)
	target_sources(openbof_editor_host PUBLIC
		FILE_SET HEADERS
		BASE_DIRS "${_ffi_staged_inc}"
		FILES
			"${_ffi_staged_inc}/openbof/editor_host.h"
	)
	target_link_libraries(openbof_editor_host PRIVATE
		engine::client
		engine::sim
		engine::core
		engine::primitives
		PkgConfig::SIMDJSON
	)

	set_target_properties(openbof_editor_host PROPERTIES
		EXPORT_NAME EditorHost
		C_VISIBILITY_PRESET hidden
		CXX_VISIBILITY_PRESET hidden
		VISIBILITY_INLINES_HIDDEN ON
		INSTALL_RPATH "$ORIGIN"
		LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
		RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
	)
	target_compile_options(openbof_editor_host PRIVATE
		$<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wconversion -Wsign-conversion>
		$<$<AND:$<BOOL:${ENABLE_STRICT_WARNINGS}>,$<CXX_COMPILER_ID:GNU,Clang,AppleClang>>:-Werror>
		"$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>"
		"$<$<COMPILE_LANG_AND_ID:C,GNU>:-fno-gnu-unique>"
	)
	target_link_options(openbof_editor_host PRIVATE
		$<$<AND:$<PLATFORM_ID:Linux>,$<CXX_COMPILER_ID:GNU,Clang>>:-Wl,--exclude-libs,ALL>
	)

	set(OPENBOF_EDITOR_HOST_VERSION "1.0.0")
	file(RELATIVE_PATH OPENBOF_EDITOR_HOST_PC_PREFIX_REL "/${CMAKE_INSTALL_LIBDIR}/pkgconfig" "/")
	string(REGEX REPLACE "/+$" "" OPENBOF_EDITOR_HOST_PC_PREFIX_REL "${OPENBOF_EDITOR_HOST_PC_PREFIX_REL}")
	configure_file(
		"${CMAKE_CURRENT_SOURCE_DIR}/cmake/openbof_editor_host.pc.in"
		"${CMAKE_CURRENT_BINARY_DIR}/openbof_editor_host.pc"
		@ONLY
	)

	install(TARGETS openbof_editor_host
		FILE_SET HEADERS DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}" COMPONENT EditorHost
		LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT EditorHost
		ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT EditorHost
		RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}" COMPONENT EditorHost
	)
	install(FILES cmake/OpenBOFEditorHostConfig.cmake
		DESTINATION share/cmake/OpenBOFEditorHost COMPONENT EditorHost
	)
	install(FILES "${CMAKE_CURRENT_BINARY_DIR}/openbof_editor_host.pc"
		DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig" COMPONENT EditorHost
	)

	if(BUILD_TESTING)
		add_library(test_editor_module SHARED tests/editor_test_module.cpp)
		target_compile_features(test_editor_module PRIVATE cxx_std_23)
		target_link_libraries(test_editor_module PRIVATE engine::game_abi engine::scalars engine::warnings)
		target_compile_options(test_editor_module PRIVATE
			"$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>"
			-fvisibility=hidden -fvisibility-inlines-hidden
		)
		set_target_properties(test_editor_module PROPERTIES
			LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
			RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
		)

		add_executable(sdk_editor_host_c_test tests/editor_host_c_test.c)
		set_target_properties(sdk_editor_host_c_test PROPERTIES
			C_STANDARD 11
			C_STANDARD_REQUIRED ON
			C_EXTENSIONS OFF
		)
		target_link_libraries(sdk_editor_host_c_test PRIVATE openbof::editor_host)
		if(UNIX)
			target_link_libraries(sdk_editor_host_c_test PRIVATE m)
		endif()
		target_compile_definitions(sdk_editor_host_c_test PRIVATE
			OPENBOF_EDITOR_TEST_MODULE_PATH="$<TARGET_FILE:test_editor_module>"
		)
		target_compile_options(sdk_editor_host_c_test PRIVATE
			$<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wconversion -Wsign-conversion>
			$<$<AND:$<BOOL:${ENABLE_STRICT_WARNINGS}>,$<C_COMPILER_ID:GNU,Clang,AppleClang>>:-Werror>
		)
		add_dependencies(sdk_editor_host_c_test test_editor_module)
		add_test(NAME sdk_editor_host_c_test COMMAND sdk_editor_host_c_test)
	endif()
endif()
