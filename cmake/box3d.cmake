# Box3D (MIT, Erin Catto), pinned offline-first for engine::physics.
# Supports local override directory (BOX3D_SOURCE_DIR), vendored third_party/box3d,
# or graceful fallback when ENABLE_BOX3D=OFF.

option(ENABLE_BOX3D "Enable Box3D C17 3D physics backend" ON)
set(BOX3D_SOURCE_DIR "" CACHE PATH "Offline local override directory for Box3D source tree")

if(ENABLE_BOX3D AND NOT TARGET box3d::box3d)
	if(BOX3D_SOURCE_DIR)
		set(_box3d_dir "${BOX3D_SOURCE_DIR}")
	else()
		set(_box3d_dir "${CMAKE_CURRENT_LIST_DIR}/../third_party/box3d")
	endif()

	if(EXISTS "${_box3d_dir}/CMakeLists.txt")
		set(BOX3D_COMPILE_WARNING_AS_ERROR OFF CACHE BOOL "" FORCE)
		set(BOX3D_VALIDATE OFF CACHE BOOL "" FORCE)
		set(BOX3D_PROFILE OFF CACHE BOOL "" FORCE)
		add_subdirectory("${_box3d_dir}" "${PROJECT_BINARY_DIR}/third_party/box3d" EXCLUDE_FROM_ALL)
		if(TARGET box3d AND NOT TARGET box3d::box3d)
			add_library(box3d::box3d ALIAS box3d)
		endif()
	else()
		message(STATUS "ENABLE_BOX3D=ON requested, but Box3D source not found under '${_box3d_dir}'; falling back to built-in deterministic physics.")
	endif()
endif()
