include(GNUInstallDirs)

set(_ffi_staged_inc "${CMAKE_CURRENT_BINARY_DIR}/include")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/ffi.h" "${_ffi_staged_inc}/openbof/ffi.h" COPYONLY)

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
