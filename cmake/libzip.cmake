# libzip 1.12.1, pinned offline-first for foundation::host.
# Release 1.12.1, tag v1.12.1 = commit 8e037534ccd62f444abbe4ce265443ee74bbfeb3, BSD-3-Clause
# (docs/notices/libzip.txt), vendored in third_party/libzip; nothing is downloaded at configure time.

function(foundation_add_libzip)
	foreach(feature COMMONCRYPTO GNUTLS MBEDTLS OPENSSL WINDOWS_CRYPTO BZIP2 LZMA ZSTD)
		set(ENABLE_${feature} OFF)
	endforeach()
	foreach(part TOOLS REGRESS OSSFUZZ EXAMPLES DOC)
		set(BUILD_${part} OFF)
	endforeach()
	set(BUILD_SHARED_LIBS OFF)
	set(LIBZIP_DO_INSTALL OFF)
	set(CMAKE_POSITION_INDEPENDENT_CODE ON)
	add_subdirectory("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../third_party/libzip"
		"${CMAKE_BINARY_DIR}/third_party/libzip" EXCLUDE_FROM_ALL)
	if(MINGW)
		include(CheckCXXSymbolExists)
		check_cxx_symbol_exists(DWORD_MAX "windows.h" FOUNDATION_HAVE_DWORD_MAX)
		if(NOT FOUNDATION_HAVE_DWORD_MAX)
			target_compile_definitions(zip PRIVATE DWORD_MAX=MAXDWORD)
		endif()
	endif()
endfunction()

option(FOUNDATION_PREFER_SYSTEM_LIBZIP "Try installed libzip before building the vendored source" ON)
if(FOUNDATION_PREFER_SYSTEM_LIBZIP AND NOT TARGET libzip::zip)
	find_package(libzip 1.12.1 CONFIG QUIET)
endif()
if(NOT TARGET libzip::zip)
	foundation_add_libzip()
endif()
