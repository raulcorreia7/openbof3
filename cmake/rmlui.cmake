# Optional RmlUi 6.x backend (OFF by default so offline builds remain zero-network).
# When OPENBOF_ENABLE_RMLUI=ON, prefers OPENBOF_RMLUI_SOURCE_DIR or installed RmlUi CONFIG package,
# and falls back to FetchContent with RMLUI_BACKEND=none.
set(OPENBOF_RMLUI_SOURCE_DIR "" CACHE PATH "Offline local override for RmlUi 6.x source tree")

if(OPENBOF_ENABLE_RMLUI AND NOT TARGET RmlUi::Core)
	set(RMLUI_BACKEND "none" CACHE STRING "RmlUi backend" FORCE)
	set(RMLUI_SAMPLES OFF CACHE BOOL "" FORCE)
	set(RMLUI_TESTS OFF CACHE BOOL "" FORCE)

	if(OPENBOF_RMLUI_SOURCE_DIR AND EXISTS "${OPENBOF_RMLUI_SOURCE_DIR}/CMakeLists.txt")
		add_subdirectory("${OPENBOF_RMLUI_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/_deps/rmlui" EXCLUDE_FROM_ALL)
	else()
		find_package(RmlUi CONFIG QUIET)
		if(NOT RmlUi_FOUND)
			include(FetchContent)
			FetchContent_Declare(
				rmlui_src
				GIT_REPOSITORY https://github.com/mikke89/RmlUi.git
				GIT_TAG 6.1
				GIT_SHALLOW TRUE
			)
			FetchContent_MakeAvailable(rmlui_src)
		endif()
	endif()
endif()
