# Recast & Detour (Zlib license), declarative CMake seam for engine::nav.
# Links system recastnavigation when installed; falls back cleanly when absent.

option(ENABLE_RECAST "Enable Recast & Detour navigation mesh backend when installed" ON)

if(ENABLE_RECAST)
	find_package(recastnavigation QUIET)
	if(TARGET RecastNavigation::Recast AND TARGET RecastNavigation::Detour)
		set(ENGINE_RECAST_FOUND TRUE)
	else()
		set(ENGINE_RECAST_FOUND FALSE)
		message(STATUS "ENABLE_RECAST=ON requested, but recastnavigation not found; engine::nav will use fallback backend.")
	endif()
else()
	set(ENGINE_RECAST_FOUND FALSE)
endif()
