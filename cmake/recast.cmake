# Recast & Detour (Zlib license), declarative CMake seam for engine::nav.
# Links system recastnavigation when installed; falls back cleanly when absent.

option(ENABLE_RECAST "Enable Recast & Detour navigation mesh backend when installed" ON)

if(ENABLE_RECAST)
	find_package(recastnavigation CONFIG QUIET)
	# Debian 13 packages the headers and libraries without a CMake config.
	if(NOT recastnavigation_FOUND)
		find_path(RECAST_INCLUDE_DIR Recast.h PATH_SUFFIXES recastnavigation)
		find_library(RECAST_LIBRARY NAMES Recast)
		find_library(DETOUR_LIBRARY NAMES Detour)
		if(RECAST_INCLUDE_DIR AND RECAST_LIBRARY AND DETOUR_LIBRARY)
			foreach(component IN ITEMS Recast Detour)
				string(TOUPPER "${component}" name)
				add_library(RecastNavigation::${component} UNKNOWN IMPORTED)
				set_target_properties(RecastNavigation::${component} PROPERTIES
					IMPORTED_LOCATION "${${name}_LIBRARY}"
					INTERFACE_INCLUDE_DIRECTORIES "${RECAST_INCLUDE_DIR}")
			endforeach()
		endif()
	endif()
	if(TARGET RecastNavigation::Recast AND TARGET RecastNavigation::Detour)
		set(ENGINE_RECAST_FOUND TRUE)
	else()
		set(ENGINE_RECAST_FOUND FALSE)
		message(STATUS "ENABLE_RECAST=ON requested, but recastnavigation not found; engine::nav will use fallback backend.")
	endif()
else()
	set(ENGINE_RECAST_FOUND FALSE)
endif()
