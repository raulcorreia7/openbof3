include(GNUInstallDirs)

set(_ffi_staged_inc "${CMAKE_CURRENT_BINARY_DIR}/include")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/ffi.h" "${_ffi_staged_inc}/openbof/ffi.h" COPYONLY)

engine_library(openbof_ffi
	TYPE SHARED
	ALIAS openbof::ffi
	HEADER_BASE "${_ffi_staged_inc}"
	SOURCES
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
	engine_test(sdk_ffi_c_test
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

# Canonical pure-C11 modern codecs ABI library (sdk::modern_abi).
set(BOF3_SDK_SOURCE_DIR "${PROJECT_SOURCE_DIR}/third_party/bof3-sdk" CACHE PATH "Offline path to bof3-sdk headers")
if(EXISTS "${BOF3_SDK_SOURCE_DIR}/include/bof3/abi/modern.h")
	add_library(bof3_sdk_modern_abi INTERFACE)
	add_library(sdk::modern_abi ALIAS bof3_sdk_modern_abi)
	target_include_directories(bof3_sdk_modern_abi SYSTEM INTERFACE
		$<BUILD_INTERFACE:${BOF3_SDK_SOURCE_DIR}/include>
		$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
	)

	engine_library(bof3_codecs_abi
		TYPE SHARED
		ALIAS bof3::codecs_abi
		HEADER_BASE "${BOF3_SDK_SOURCE_DIR}/include"
		SOURCES
			codecs_core.cpp
			codecs_zip.cpp
			codecs_plan.cpp
			codecs_texture.cpp
			codecs_material.cpp
			codecs_mesh.cpp
			codecs_vfx.cpp
		PUBLIC_LIBS sdk::modern_abi
		PRIVATE_LIBS
			engine::core
			engine::archive
			engine::io
			engine::text_codecs
			minizip::minizip
			cgltf::cgltf
			Zstd::Zstd
			ankerl::unordered_dense
		PRIVATE_DEFS BOF3_ABI_BUILD_SHARED=1
	)
	set_target_properties(bof3_codecs_abi PROPERTIES
		OUTPUT_NAME bof3_codecs
		EXPORT_NAME Codecs
		INTERFACE_COMPILE_FEATURES ""
		C_VISIBILITY_PRESET hidden
		CXX_VISIBILITY_PRESET hidden
		VISIBILITY_INLINES_HIDDEN ON
		INSTALL_RPATH "$ORIGIN"
		LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
		RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
	)
	if(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
		set(_codecs_exports "${CMAKE_CURRENT_BINARY_DIR}/codecs.ver")
		file(GENERATE OUTPUT "${_codecs_exports}"
			CONTENT "{ global: bof3_sdk_*; bof3_archive_*; bof3_zip_*; bof3_mod_plan_*; bof3_ktx2_*; bof3_material_*; bof3_mesh_*; bof3_vfx_*; local: *; };\n")
		set_property(TARGET bof3_codecs_abi APPEND PROPERTY LINK_DEPENDS "${_codecs_exports}")
		target_link_options(bof3_codecs_abi PRIVATE -Wl,-z,defs -Wl,--exclude-libs,ALL "-Wl,--version-script=${_codecs_exports}")
	endif()

	install(TARGETS bof3_codecs_abi
		LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT Codecs
		ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT Codecs
		RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}" COMPONENT Codecs
	)
	install(DIRECTORY "${BOF3_SDK_SOURCE_DIR}/include/bof3/"
		DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/bof3" COMPONENT Codecs
	)

	if(BUILD_TESTING)
		engine_test(sdk_codecs_c11_test
			SOURCES tests/codecs_c11_test.c
			LIBS bof3::codecs_abi
			NO_TEST_MAIN
			NO_WARNINGS
		)
		set_target_properties(sdk_codecs_c11_test PROPERTIES
			C_STANDARD 11
			C_STANDARD_REQUIRED ON
			C_EXTENSIONS OFF
		)
		target_compile_options(sdk_codecs_c11_test PRIVATE
			$<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wconversion -Wsign-conversion -Wstrict-prototypes>
			$<$<AND:$<BOOL:${ENABLE_STRICT_WARNINGS}>,$<C_COMPILER_ID:GNU,Clang,AppleClang>>:-Werror>
		)

		engine_test(sdk_codecs_cxx23_test
			SOURCES tests/codecs_cxx23_test.cpp
			LIBS bof3::codecs_abi engine::core
		)
		target_include_directories(sdk_codecs_cxx23_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
	endif()
endif()
