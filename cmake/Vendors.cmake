# Consolidated offline-first third-party vendor targets.
# Provenance, pinned hashes, and license notices live in third_party/vendor.toml and docs/notices/*.txt.
include_guard(GLOBAL)

set(_vendors_tp "${CMAKE_CURRENT_LIST_DIR}/../third_party")

# ---------------------------------------------------------------------------
# EnTT v4.0.0 (MIT)
# ---------------------------------------------------------------------------
set(OPENBOF3_ENTT_SOURCE_DIR "" CACHE PATH "Offline local override directory for EnTT source tree")
option(OPENBOF3_PREFER_SYSTEM_ENTT "Try installed EnTT before using the vendored source" OFF)

if(OPENBOF3_PREFER_SYSTEM_ENTT AND NOT OPENBOF3_ENTT_SOURCE_DIR AND NOT TARGET EnTT::EnTT)
	find_package(EnTT 4.0.0 CONFIG QUIET)
endif()

if(NOT TARGET EnTT::EnTT)
	if(OPENBOF3_ENTT_SOURCE_DIR)
		set(_entt_root "${OPENBOF3_ENTT_SOURCE_DIR}")
	else()
		set(_entt_root "${_vendors_tp}/entt")
	endif()
	if(EXISTS "${_entt_root}/src/entt/entt.hpp")
		set(_entt_inc "${_entt_root}/src")
	elseif(EXISTS "${_entt_root}/entt/entt.hpp")
		set(_entt_inc "${_entt_root}")
	else()
		message(FATAL_ERROR "EnTT headers not found under '${_entt_root}' (offline-first build; no network fetch)")
	endif()
	add_library(EnTT INTERFACE)
	add_library(EnTT::EnTT ALIAS EnTT)
	target_compile_features(EnTT INTERFACE cxx_std_23)
	target_include_directories(EnTT SYSTEM INTERFACE $<BUILD_INTERFACE:${_entt_inc}>)
endif()

if(TARGET EnTT)
	set(_entt_target EnTT)
else()
	set(_entt_target EnTT::EnTT)
endif()
target_compile_definitions(${_entt_target} INTERFACE
	ENTT_ID_TYPE=std::uint64_t
	ENTT_USE_ATOMIC
)

# ---------------------------------------------------------------------------
# toml++ v3.5.1 (MIT)
# ---------------------------------------------------------------------------
set(OPENBOF3_TOMLPLUSPLUS_SOURCE_DIR "" CACHE PATH "Offline local override directory for tomlplusplus source tree")
option(OPENBOF3_PREFER_SYSTEM_TOMLPLUSPLUS "Try installed tomlplusplus before using the vendored source" OFF)

if(OPENBOF3_PREFER_SYSTEM_TOMLPLUSPLUS AND NOT OPENBOF3_TOMLPLUSPLUS_SOURCE_DIR AND NOT TARGET tomlplusplus::tomlplusplus)
	find_package(tomlplusplus CONFIG QUIET)
endif()

if(NOT TARGET tomlplusplus::tomlplusplus)
	if(OPENBOF3_TOMLPLUSPLUS_SOURCE_DIR)
		set(_toml_root "${OPENBOF3_TOMLPLUSPLUS_SOURCE_DIR}")
	else()
		set(_toml_root "${_vendors_tp}/tomlplusplus")
	endif()
	if(EXISTS "${_toml_root}/include/toml++/toml.hpp")
		set(_toml_inc "${_toml_root}/include")
	elseif(EXISTS "${_toml_root}/toml++/toml.hpp")
		set(_toml_inc "${_toml_root}")
	else()
		message(FATAL_ERROR "tomlplusplus headers not found under '${_toml_root}' (offline-first build; no network fetch)")
	endif()
	add_library(tomlplusplus INTERFACE)
	add_library(tomlplusplus::tomlplusplus ALIAS tomlplusplus)
	target_compile_features(tomlplusplus INTERFACE cxx_std_23)
	target_include_directories(tomlplusplus SYSTEM INTERFACE $<BUILD_INTERFACE:${_toml_inc}>)
endif()

# ---------------------------------------------------------------------------
# Luau 0.750 (MIT)
# ---------------------------------------------------------------------------
set(OPENBOF3_LUAU_SOURCE_DIR "" CACHE PATH "Offline local override directory for Luau source tree")
option(OPENBOF3_LUAU_CODEGEN "Enable Luau native CodeGen when CodeGen sources are present" ON)

if(NOT TARGET Luau::VM)
	if(OPENBOF3_LUAU_SOURCE_DIR)
		set(_luau_dir "${OPENBOF3_LUAU_SOURCE_DIR}")
	else()
		set(_luau_dir "${_vendors_tp}/luau")
	endif()
	if(NOT EXISTS "${_luau_dir}/CMakeLists.txt")
		message(FATAL_ERROR "Luau source not found under '${_luau_dir}' (offline-first build; no network fetch)")
	endif()
	add_subdirectory("${_luau_dir}" "${PROJECT_BINARY_DIR}/third_party/luau" EXCLUDE_FROM_ALL)
	add_library(Luau::Common ALIAS Luau.Common)
	add_library(Luau::Ast ALIAS Luau.Ast)
	add_library(Luau::Bytecode ALIAS Luau.Bytecode)
	add_library(Luau::Compiler ALIAS Luau.Compiler)
	add_library(Luau::VM ALIAS Luau.VM)
	if(OPENBOF3_LUAU_CODEGEN AND TARGET Luau.CodeGen)
		add_library(Luau::CodeGen ALIAS Luau.CodeGen)
	endif()
endif()

# ---------------------------------------------------------------------------
# ankerl::unordered_dense v5.4.0 (MIT)
# ---------------------------------------------------------------------------
set(OPENBOF3_UNORDERED_DENSE_SOURCE_DIR "" CACHE PATH "Offline local override for ankerl::unordered_dense")
if(NOT TARGET ankerl::unordered_dense)
	if(OPENBOF3_UNORDERED_DENSE_SOURCE_DIR)
		set(_ud_dir "${OPENBOF3_UNORDERED_DENSE_SOURCE_DIR}")
	else()
		set(_ud_dir "${_vendors_tp}/unordered_dense/include")
	endif()
	add_library(ankerl_unordered_dense INTERFACE)
	add_library(ankerl::unordered_dense ALIAS ankerl_unordered_dense)
	target_compile_features(ankerl_unordered_dense INTERFACE cxx_std_23)
	target_include_directories(ankerl_unordered_dense SYSTEM INTERFACE $<BUILD_INTERFACE:${_ud_dir}>)
endif()

# ---------------------------------------------------------------------------
# ankerl::nanobench v4.3.11 (MIT, benchmarks only)
# ---------------------------------------------------------------------------
if(ENABLE_BENCHMARKS)
	set(OPENBOF3_NANOBENCH_SOURCE_DIR "" CACHE PATH "Offline local override for ankerl::nanobench")
	if(NOT TARGET ankerl::nanobench)
		if(OPENBOF3_NANOBENCH_SOURCE_DIR)
			set(_nb_dir "${OPENBOF3_NANOBENCH_SOURCE_DIR}")
		else()
			set(_nb_dir "${_vendors_tp}/nanobench/include")
		endif()
		add_library(ankerl_nanobench INTERFACE)
		add_library(ankerl::nanobench ALIAS ankerl_nanobench)
		target_compile_features(ankerl_nanobench INTERFACE cxx_std_23)
		target_include_directories(ankerl_nanobench SYSTEM INTERFACE $<BUILD_INTERFACE:${_nb_dir}>)
	endif()
endif()

# ---------------------------------------------------------------------------
# Google Wuffs v0.4 (Apache-2.0 OR MIT)
# ---------------------------------------------------------------------------
set(WUFFS_SOURCE_DIR "" CACHE PATH "Offline local override directory for wuffs-v0.4.c")
if(NOT TARGET wuffs::wuffs)
	if(WUFFS_SOURCE_DIR)
		set(_wuffs_dir "${WUFFS_SOURCE_DIR}")
	else()
		set(_wuffs_dir "${_vendors_tp}/wuffs")
	endif()
	if(EXISTS "${_wuffs_dir}/wuffs-v0.4.c")
		add_library(wuffs_headers INTERFACE)
		target_include_directories(wuffs_headers SYSTEM INTERFACE "${_wuffs_dir}")
		add_library(wuffs::wuffs ALIAS wuffs_headers)
	else()
		message(FATAL_ERROR "wuffs-v0.4.c not found under '${_wuffs_dir}' (set WUFFS_SOURCE_DIR or restore third_party/wuffs)")
	endif()
endif()

# ---------------------------------------------------------------------------
# stb_image v2.30 (MIT OR Unlicense, strictly guarded fallback)
# ---------------------------------------------------------------------------
set(OPENBOF3_STB_SOURCE_DIR "" CACHE PATH "Offline local override for stb_image.h")
if(NOT TARGET stb::stb)
	if(OPENBOF3_STB_SOURCE_DIR)
		set(_stb_dir "${OPENBOF3_STB_SOURCE_DIR}")
	else()
		set(_stb_dir "${_vendors_tp}/stb")
	endif()
	if(EXISTS "${_stb_dir}/stb_image.h")
		add_library(stb_headers INTERFACE)
		add_library(stb::stb ALIAS stb_headers)
		target_include_directories(stb_headers SYSTEM INTERFACE $<BUILD_INTERFACE:${_stb_dir}>)
	else()
		message(FATAL_ERROR "stb_image.h not found under '${_stb_dir}' (set OPENBOF3_STB_SOURCE_DIR or restore third_party/stb/stb_image.h)")
	endif()
endif()

# ---------------------------------------------------------------------------
# cgltf v1.15 (MIT)
# ---------------------------------------------------------------------------
set(OPENBOF3_CGLTF_SOURCE_DIR "" CACHE PATH "Offline local override for cgltf.h")
if(NOT TARGET cgltf::cgltf)
	if(OPENBOF3_CGLTF_SOURCE_DIR)
		set(_cgltf_dir "${OPENBOF3_CGLTF_SOURCE_DIR}")
	else()
		set(_cgltf_dir "${_vendors_tp}/cgltf")
	endif()
	add_library(cgltf_headers INTERFACE)
	add_library(cgltf::cgltf ALIAS cgltf_headers)
	target_include_directories(cgltf_headers SYSTEM INTERFACE $<BUILD_INTERFACE:${_cgltf_dir}>)
endif()

# ---------------------------------------------------------------------------
# md4c 0.5.3 (MIT)
# ---------------------------------------------------------------------------
set(OPENBOF3_MD4C_SOURCE_DIR "" CACHE PATH "Offline local override for md4c source tree")
option(OPENBOF_PREFER_SYSTEM_MD4C "Prefer ABI-compatible installed system md4c for public <md4c.h> consumers" ON)

set(_md4c_pinned_version "0.5.3")
set(_md4c_pinned_url "https://codeload.github.com/mity/md4c/tar.gz/refs/tags/release-0.5.3")
set(_md4c_pinned_sha256 "353c346f376b87c954a13f3415ede2d51264cc61dc5abcd38ff1d2aa0d059b9e")

if(NOT TARGET md4c::md4c)
	if(OPENBOF3_MD4C_SOURCE_DIR)
		set(_md4c_root "${OPENBOF3_MD4C_SOURCE_DIR}")
	else()
		set(_md4c_root "${_vendors_tp}/md4c")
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

# ---------------------------------------------------------------------------
# Box3D (MIT, Erin Catto)
# ---------------------------------------------------------------------------
option(ENABLE_BOX3D "Enable Box3D C17 3D physics backend" ON)
set(BOX3D_SOURCE_DIR "" CACHE PATH "Offline local override directory for Box3D source tree")

if(ENABLE_BOX3D AND NOT TARGET box3d::box3d)
	if(BOX3D_SOURCE_DIR)
		set(_box3d_dir "${BOX3D_SOURCE_DIR}")
	else()
		set(_box3d_dir "${_vendors_tp}/box3d")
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

# ---------------------------------------------------------------------------
# Recast & Detour (Zlib)
# ---------------------------------------------------------------------------
option(ENABLE_RECAST "Enable Recast & Detour navigation mesh backend when installed" ON)

if(ENABLE_RECAST)
	find_package(recastnavigation CONFIG QUIET)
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

# ---------------------------------------------------------------------------
# mimalloc v3.7.2 (MIT)
# ---------------------------------------------------------------------------
set(OPENBOF3_MIMALLOC_SOURCE_DIR "" CACHE PATH "Offline local override for mimalloc")
set(OPENBOF3_ALLOCATOR "system" CACHE STRING "Process heap allocator behind engine_alloc: system | mimalloc")

if((OPENBOF3_ALLOCATOR STREQUAL "mimalloc" OR ENABLE_BENCHMARKS) AND NOT TARGET mimalloc-static)
	if(OPENBOF3_MIMALLOC_SOURCE_DIR)
		set(_mi_dir "${OPENBOF3_MIMALLOC_SOURCE_DIR}")
	else()
		set(_mi_dir "${_vendors_tp}/mimalloc")
	endif()
	set(MI_BUILD_SHARED OFF CACHE BOOL "" FORCE)
	set(MI_BUILD_STATIC ON CACHE BOOL "" FORCE)
	set(MI_BUILD_OBJECT OFF CACHE BOOL "" FORCE)
	set(MI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
	set(MI_OVERRIDE OFF CACHE BOOL "" FORCE)
	set(MI_INSTALL_TOPLEVEL OFF CACHE BOOL "" FORCE)
	add_subdirectory("${_mi_dir}" "${PROJECT_BINARY_DIR}/third_party/mimalloc" EXCLUDE_FROM_ALL)
	if(TARGET mimalloc-static)
		target_compile_options(mimalloc-static PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/W0,-w>)
	endif()
endif()
set(ENGINE_ALLOCATOR "${OPENBOF3_ALLOCATOR}")

# ---------------------------------------------------------------------------
# Optional RmlUi 6.x backend (OFF by default)
# ---------------------------------------------------------------------------
option(OPENBOF_ENABLE_RMLUI "Enable optional RmlUi 6.x UI backend" OFF)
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

# ---------------------------------------------------------------------------
# doctest v2.5.3 (MIT, tests only)
# ---------------------------------------------------------------------------
if(BUILD_TESTING)
	set(OPENBOF3_DOCTEST_SOURCE_DIR "" CACHE PATH "Offline local override directory for doctest source tree")
	if(NOT TARGET doctest::doctest)
		if(OPENBOF3_DOCTEST_SOURCE_DIR)
			set(_doctest_dir "${OPENBOF3_DOCTEST_SOURCE_DIR}")
		else()
			set(_doctest_dir "${_vendors_tp}/doctest")
		endif()
		if(NOT EXISTS "${_doctest_dir}/doctest/doctest.h")
			message(FATAL_ERROR "doctest header not found under '${_doctest_dir}' (offline-first build; no network fetch)")
		endif()
		add_library(doctest INTERFACE)
		add_library(doctest::doctest ALIAS doctest)
		target_include_directories(doctest SYSTEM INTERFACE "${_doctest_dir}")
	endif()

	if(NOT TARGET engine::test_main)
		add_library(engine_test_main STATIC "${_vendors_tp}/doctest/doctest_main.cpp")
		add_library(engine::test_main ALIAS engine_test_main)
		target_compile_features(engine_test_main PUBLIC cxx_std_23)
		target_include_directories(engine_test_main INTERFACE "${CMAKE_CURRENT_LIST_DIR}/../tests")
		target_link_libraries(engine_test_main PUBLIC doctest::doctest)
	endif()

	function(add_doctest_source target name source)
		target_sources(${target} PRIVATE "${source}")
		cmake_path(GET source FILENAME filename)
		add_test(NAME ${name} COMMAND ${target} "--source-file=*/${filename},*\\${filename}")
		set_tests_properties(${name} PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
	endfunction()
endif()
