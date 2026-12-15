# Google Wuffs v0.4 (Apache-2.0 OR MIT), pinned offline-first for memory-safe image decoding (PNG/JPEG/BMP/GIF/TGA/WebP/QOI).
set(WUFFS_SOURCE_DIR "" CACHE PATH "Offline local override directory for wuffs-v0.4.c")

if(NOT TARGET wuffs::wuffs)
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
		message(FATAL_ERROR "wuffs-v0.4.c not found under '${_wuffs_dir}' (set WUFFS_SOURCE_DIR or restore third_party/wuffs)")
	endif()
endif()
