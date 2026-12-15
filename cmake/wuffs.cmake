# Google Wuffs v0.4 (Apache-2.0 OR MIT), pinned offline-first for memory-safe image decoding.
# Supports local override directory (WUFFS_SOURCE_DIR), vendored third_party/wuffs,
# or graceful fallback to stb_image when ENABLE_WUFFS=OFF.

option(ENABLE_WUFFS "Enable Google Wuffs memory-safe primary image decoder" ON)
set(WUFFS_SOURCE_DIR "" CACHE PATH "Offline local override directory for wuffs-v0.4.c")

if(ENABLE_WUFFS AND NOT TARGET wuffs::wuffs)
	if(WUFFS_SOURCE_DIR)
		set(_wuffs_dir "${WUFFS_SOURCE_DIR}")
	else()
		set(_wuffs_dir "${CMAKE_CURRENT_LIST_DIR}/../third_party/wuffs")
	endif()

	if(EXISTS "${_wuffs_dir}/wuffs-v0.4.c")
		add_library(wuffs_headers INTERFACE)
		target_include_directories(wuffs_headers SYSTEM INTERFACE "${_wuffs_dir}")
		add_library(wuffs::wuffs ALIAS wuffs_headers)
	else()
		message(STATUS "ENABLE_WUFFS=ON requested, but wuffs-v0.4.c not found under '${_wuffs_dir}'; falling back to stb_image.")
	endif()
endif()
