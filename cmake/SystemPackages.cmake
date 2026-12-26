# Resolve the selected build's system packages together so a clean machine
# gets one actionable list. The standalone SDK and engine::base IO do not use this.
if(EMSCRIPTEN)
	include("${CMAKE_CURRENT_LIST_DIR}/Emscripten.cmake")
	return()
endif()
set(missing_packages)
find_package(PkgConfig QUIET)
find_package(ZLIB 1.2.9 QUIET)

if(NOT PkgConfig_FOUND)
	list(APPEND missing_packages pkg-config)
endif()
if(NOT TARGET ZLIB::ZLIB)
	list(APPEND missing_packages "zlib >= 1.2.9")
endif()

macro(require_system_module name module)
	if(PkgConfig_FOUND)
		pkg_check_modules(${name} QUIET IMPORTED_TARGET "${module}")
	endif()
	if(NOT TARGET PkgConfig::${name})
		list(APPEND missing_packages "${module}")
	endif()
endmacro()

require_system_module(ENGINE_ZSTD libzstd)
if(ENGINE_ENABLE_AV1)
	require_system_module(ENGINE_DAV1D dav1d)
	require_system_module(ENGINE_OPUS opus)
endif()

if(OPENBOF_BUILD_CLIENT)
	require_system_module(ENGINE_HARFBUZZ harfbuzz)
	require_system_module(ENGINE_FREETYPE freetype2)
	if(ENABLE_SLANG)
		require_system_module(ENGINE_SHADERC shaderc)
	endif()
	if(NOT ENGINE_RHI_BACKEND STREQUAL "null")
		require_system_module(ENGINE_SDL3 sdl3)
	elseif(PkgConfig_FOUND)
		pkg_check_modules(ENGINE_SDL3 QUIET IMPORTED_TARGET sdl3)
	endif()
endif()

if(missing_packages)
	list(JOIN missing_packages "\n  - " missing_list)
	message(FATAL_ERROR
		"Missing system dependencies for this build:\n  - ${missing_list}\n"
		"Run 'make doctor' for setup instructions or 'make setup' to install build dependencies.\n"
		"For a custom prefix, set CMAKE_PREFIX_PATH and PKG_CONFIG_PATH.")
endif()
