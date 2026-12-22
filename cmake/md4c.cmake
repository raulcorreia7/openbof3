# md4c 0.5.3 (MIT), offline-first with FetchContent fallback (verified SHA-256)
# and ABI-matched system pkg-config/find_package discovery for public <md4c.h> consumers.
set(OPENBOF3_MD4C_SOURCE_DIR "" CACHE PATH "Offline local override for md4c source tree")
option(OPENBOF_PREFER_SYSTEM_MD4C "Prefer ABI-compatible installed system md4c for public <md4c.h> consumers" ON)

set(_md4c_pinned_version "0.5.3")
set(_md4c_pinned_url "https://codeload.github.com/mity/md4c/tar.gz/refs/tags/release-0.5.3")
set(_md4c_pinned_sha256 "353c346f376b87c954a13f3415ede2d51264cc61dc5abcd38ff1d2aa0d059b9e")

if(NOT TARGET md4c::md4c)
	if(OPENBOF3_MD4C_SOURCE_DIR)
		set(_md4c_root "${OPENBOF3_MD4C_SOURCE_DIR}")
	else()
		set(_md4c_root "${CMAKE_CURRENT_LIST_DIR}/../third_party/md4c")
	endif()

	if(NOT EXISTS "${_md4c_root}/md4c.c" OR NOT EXISTS "${_md4c_root}/entity.c")
		include(FetchContent)
		FetchContent_Declare(
			md4c_src
			URL "${_md4c_pinned_url}"
			URL_HASH "SHA256=${_md4c_pinned_sha256}"
			DOWNLOAD_EXTRACT_TIMESTAMP TRUE
		)
		FetchContent_MakeAvailable(md4c_src)
		if(EXISTS "${md4c_src_SOURCE_DIR}/src/md4c.c")
			set(_md4c_root "${md4c_src_SOURCE_DIR}/src")
		else()
			set(_md4c_root "${md4c_src_SOURCE_DIR}")
		endif()
	endif()

	if(NOT EXISTS "${_md4c_root}/md4c.c" OR NOT EXISTS "${_md4c_root}/entity.c")
		message(FATAL_ERROR "md4c sources not found under '${_md4c_root}'")
	endif()

	add_library(md4c_parser STATIC
		"${_md4c_root}/md4c.c"
		"${_md4c_root}/entity.c"
	)
	add_library(md4c::md4c ALIAS md4c_parser)
	set_target_properties(md4c_parser PROPERTIES
		C_STANDARD 11
		C_STANDARD_REQUIRED ON
		POSITION_INDEPENDENT_CODE ON
	)
	target_include_directories(md4c_parser SYSTEM PUBLIC $<BUILD_INTERFACE:${_md4c_root}>)
endif()

if(NOT TARGET md4c::client)
	add_library(md4c_client INTERFACE)
	add_library(md4c::client ALIAS md4c_client)

	set(_md4c_use_system OFF)
	if(OPENBOF_PREFER_SYSTEM_MD4C)
		find_package(PkgConfig QUIET)
		if(PkgConfig_FOUND)
			pkg_check_modules(ENGINE_MD4C QUIET IMPORTED_TARGET md4c)
			if(TARGET PkgConfig::ENGINE_MD4C)
				# md4c 0.6.0 inserted MD_SPAN_INS before MD_SPAN_DEL; avoid mixing headers with static 0.5.3.
				if(NOT TARGET md4c_parser OR ENGINE_MD4C_VERSION VERSION_LESS "0.6.0")
					target_link_libraries(md4c_client INTERFACE PkgConfig::ENGINE_MD4C)
					set(_md4c_use_system ON)
				else()
					message(VERBOSE "md4c: skipping system md4c ${ENGINE_MD4C_VERSION} to preserve 0.5.x enum ABI with md4c_parser")
				endif()
			endif()
		endif()
		if(NOT _md4c_use_system AND NOT TARGET md4c_parser)
			find_package(md4c CONFIG QUIET)
		endif()
	endif()

	if(NOT _md4c_use_system)
		target_link_libraries(md4c_client INTERFACE md4c::md4c)
	endif()
endif()
