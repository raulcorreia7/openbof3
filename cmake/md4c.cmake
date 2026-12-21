# md4c 0.5.3 (MIT), pinned offline-first for CommonMark/GFM decoding.
set(OPENBOF3_MD4C_SOURCE_DIR "" CACHE PATH "Offline local override for md4c source tree")

if(NOT TARGET md4c::md4c)
	if(OPENBOF3_MD4C_SOURCE_DIR)
		set(_openbof3_md4c_root "${OPENBOF3_MD4C_SOURCE_DIR}")
	else()
		set(_openbof3_md4c_root "${CMAKE_CURRENT_LIST_DIR}/../third_party/md4c")
	endif()

	if(NOT EXISTS "${_openbof3_md4c_root}/md4c.c" OR NOT EXISTS "${_openbof3_md4c_root}/entity.c")
		message(FATAL_ERROR "md4c sources not found under '${_openbof3_md4c_root}' (set OPENBOF3_MD4C_SOURCE_DIR or restore third_party/md4c)")
	endif()

	add_library(md4c_parser STATIC
		"${_openbof3_md4c_root}/md4c.c"
		"${_openbof3_md4c_root}/entity.c"
	)
	add_library(md4c::md4c ALIAS md4c_parser)
	set_target_properties(md4c_parser PROPERTIES
		C_STANDARD 11
		C_STANDARD_REQUIRED ON
		POSITION_INDEPENDENT_CODE ON
	)
	target_include_directories(md4c_parser SYSTEM PUBLIC $<BUILD_INTERFACE:${_openbof3_md4c_root}>)
endif()
