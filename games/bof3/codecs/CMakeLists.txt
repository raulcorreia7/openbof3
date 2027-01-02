include(GNUInstallDirs)

set(_bof3_sdk_dir "${PROJECT_SOURCE_DIR}/third_party/bof3-sdk")
if(DEFINED BOF3_SDK_SOURCE_DIR AND NOT "${BOF3_SDK_SOURCE_DIR}" STREQUAL "")
	set(_bof3_sdk_dir "${BOF3_SDK_SOURCE_DIR}")
endif()

if(NOT EXISTS "${_bof3_sdk_dir}/legacy-include/bof3/psx/codecs.h")
	return()
endif()

add_library(bof3_sdk_legacy_psx_abi INTERFACE)
add_library(sdk::legacy_psx_abi ALIAS bof3_sdk_legacy_psx_abi)
target_include_directories(bof3_sdk_legacy_psx_abi SYSTEM INTERFACE
	$<BUILD_INTERFACE:${_bof3_sdk_dir}/include>
	$<BUILD_INTERFACE:${_bof3_sdk_dir}/legacy-include>
	$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/bof3-legacy>
)

engine_library(bof3_codecs_psx
	TYPE SHARED
	ALIAS bof3::codecs_psx
	HEADER_BASE "${_bof3_sdk_dir}/legacy-include"
	SOURCES
		psx_core.cpp
		psx_cdrom.cpp
		psx_emi.cpp
		psx_tim.cpp
		psx_audio.cpp
		psx_memcard.cpp
		psx_text.cpp
	PUBLIC_LIBS sdk::legacy_psx_abi
	PRIVATE_LIBS
		bof3::formats
		bof3::codecs
		content::localization
		engine::platform
		engine::core
		engine::io
		ankerl::unordered_dense
	PRIVATE_DEFS BOF3_ABI_BUILD_SHARED=1
)
set_target_properties(bof3_codecs_psx PROPERTIES
	OUTPUT_NAME bof3_codecs_psx
	EXPORT_NAME CodecsPSX
	INTERFACE_COMPILE_FEATURES ""
	C_VISIBILITY_PRESET hidden
	CXX_VISIBILITY_PRESET hidden
	VISIBILITY_INLINES_HIDDEN ON
	INSTALL_RPATH "$ORIGIN"
	LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
	RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
)
if(UNIX AND NOT APPLE)
	set(_psx_exports "${CMAKE_CURRENT_BINARY_DIR}/codecs_psx.ver")
	file(GENERATE OUTPUT "${_psx_exports}"
		CONTENT "{ global: bof3_legacy_psx_*; bof3_cdrom_*; bof3_emi_*; bof3_lz77_*; bof3_lzss_*; bof3_tim_*; bof3_clut_*; bof3_adpcm_*; bof3_xa_*; bof3_vab_*; bof3_sep_*; bof3_str_*; bof3_memcard_*; bof3_text_*; local: *; };\n")
	set_property(TARGET bof3_codecs_psx APPEND PROPERTY LINK_DEPENDS "${_psx_exports}")
	target_link_options(bof3_codecs_psx PRIVATE -Wl,-z,defs -Wl,--exclude-libs,ALL "-Wl,--version-script=${_psx_exports}")
endif()

install(TARGETS bof3_codecs_psx
	LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT CodecsPSX
	ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT CodecsPSX
	RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}" COMPONENT CodecsPSX
)
install(DIRECTORY "${_bof3_sdk_dir}/legacy-include/bof3/"
	DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/bof3-legacy/bof3" COMPONENT CodecsPSX
)

if(BUILD_TESTING)
	engine_test(bof3_codecs_psx_c11_test
		SOURCES tests/psx_codecs_c11_test.c
		LIBS bof3::codecs_psx
		NO_TEST_MAIN
		NO_WARNINGS
	)
	set_target_properties(bof3_codecs_psx_c11_test PROPERTIES
		C_STANDARD 11
		C_STANDARD_REQUIRED ON
		C_EXTENSIONS OFF
	)
	target_compile_options(bof3_codecs_psx_c11_test PRIVATE
		$<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wconversion -Wsign-conversion -Wstrict-prototypes>
		$<$<AND:$<BOOL:${ENABLE_STRICT_WARNINGS}>,$<C_COMPILER_ID:GNU,Clang,AppleClang>>:-Werror>
	)
endif()
