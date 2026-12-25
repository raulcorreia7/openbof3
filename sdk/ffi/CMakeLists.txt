include(GNUInstallDirs)

set(_ffi_staged_inc "${CMAKE_CURRENT_BINARY_DIR}/include")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/ffi.h" "${_ffi_staged_inc}/openbof/ffi.h" COPYONLY)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/editor_host.h" "${_ffi_staged_inc}/openbof/editor_host.h" COPYONLY)

openbof_library(openbof_ffi
	TYPE SHARED
	ALIAS openbof::ffi
	HEADER_BASE "${_ffi_staged_inc}"
	SOURCES
		abi.cpp
		memcard.cpp
		emi.cpp
		tim.cpp
		vab.cpp
	HEADERS "${_ffi_staged_inc}/openbof/ffi.h"
	PRIVATE_DEFS OPENBOF_FFI_BUILD=1
)
if(TARGET bof3::formats)
	target_link_libraries(openbof_ffi PRIVATE bof3::formats)
endif()

set_target_properties(openbof_ffi PROPERTIES
	EXPORT_NAME FFI
	C_VISIBILITY_PRESET hidden
	CXX_VISIBILITY_PRESET hidden
	VISIBILITY_INLINES_HIDDEN ON
	LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
	RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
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
	openbof_test(sdk_ffi_c_test
		SOURCES tests/ffi_c_test.c
		LIBS openbof::ffi
		NO_TEST_MAIN
		NO_WARNINGS
	)
	set_target_properties(sdk_ffi_c_test PROPERTIES
		C_STANDARD 11
		C_STANDARD_REQUIRED ON
		C_EXTENSIONS OFF
	)
	target_compile_options(sdk_ffi_c_test PRIVATE
		$<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wconversion -Wsign-conversion>
		$<$<AND:$<BOOL:${ENABLE_STRICT_WARNINGS}>,$<C_COMPILER_ID:GNU,Clang,AppleClang>>:-Werror>
	)
endif()

if(TARGET engine_client)
	openbof_library(openbof_editor_host
		TYPE SHARED
		ALIAS openbof::editor_host
		HEADER_BASE "${_ffi_staged_inc}"
		SOURCES
			editor_host/lifecycle.cpp
			editor_host/session.cpp
			editor_host/raster.cpp
			editor_host/entity_json.cpp
			editor_host/console.cpp
			editor_host/live_edit.cpp
			editor_host/runtime_control.cpp
			editor_host/state_domains.cpp
		HEADERS "${_ffi_staged_inc}/openbof/editor_host.h"
		PRIVATE_LIBS
			engine::client
			engine::sim
			engine::core
			engine::primitives
			ankerl::unordered_dense
			PkgConfig::SIMDJSON
		PRIVATE_DEFS OPENBOF_EDITOR_HOST_BUILD=1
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
		openbof_library(test_editor_module
			TYPE SHARED
			SOURCES tests/editor_test_module.cpp
			PRIVATE_LIBS engine::game_abi engine::scalars
		)
		target_compile_options(test_editor_module PRIVATE -fvisibility=hidden -fvisibility-inlines-hidden)
		set_target_properties(test_editor_module PROPERTIES
			LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
			RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
		)

		openbof_test(sdk_editor_host_c_test
			SOURCES tests/editor_host_c_test.c
			LIBS openbof::editor_host
			DEFS OPENBOF_EDITOR_TEST_MODULE_PATH="$<TARGET_FILE:test_editor_module>"
			NO_TEST_MAIN
			NO_WARNINGS
		)
		set_target_properties(sdk_editor_host_c_test PROPERTIES
			C_STANDARD 11
			C_STANDARD_REQUIRED ON
			C_EXTENSIONS OFF
		)
		if(UNIX)
			target_link_libraries(sdk_editor_host_c_test PRIVATE m)
		endif()
		target_compile_options(sdk_editor_host_c_test PRIVATE
			$<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wconversion -Wsign-conversion>
			$<$<AND:$<BOOL:${ENABLE_STRICT_WARNINGS}>,$<C_COMPILER_ID:GNU,Clang,AppleClang>>:-Werror>
		)
		add_dependencies(sdk_editor_host_c_test test_editor_module)
	endif()
endif()
