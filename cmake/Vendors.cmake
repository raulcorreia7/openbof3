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
# toml++ v3.5.2 (MIT)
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
# Luau 0.751 (MIT)
# ---------------------------------------------------------------------------
set(OPENBOF3_LUAU_SOURCE_DIR "" CACHE PATH "Offline local override directory for Luau source tree")
if(ANDROID OR EMSCRIPTEN)
	# Android API 29+ restricts W^X anonymous executable pages; wasm32 has no native JIT.
	set(OPENBOF3_LUAU_CODEGEN OFF CACHE BOOL "Enable Luau native CodeGen when CodeGen sources are present" FORCE)
else()
	option(OPENBOF3_LUAU_CODEGEN "Enable Luau native CodeGen when CodeGen sources are present" ON)
endif()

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
	foreach(_luau_tgt IN ITEMS Luau.Common Luau.Ast Luau.Bytecode Luau.Compiler Luau.VM Luau.CodeGen)
		if(TARGET ${_luau_tgt})
			set_target_properties(${_luau_tgt} PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
			target_compile_options(${_luau_tgt} PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/W0,-w>)
		endif()
	endforeach()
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
# yyjson 0.13.0 (MIT)
# ---------------------------------------------------------------------------
set(OPENBOF3_YYJSON_SOURCE_DIR "" CACHE PATH "Offline local override for yyjson source tree")
if(NOT TARGET yyjson::yyjson)
	if(OPENBOF3_YYJSON_SOURCE_DIR)
		set(_yyjson_dir "${OPENBOF3_YYJSON_SOURCE_DIR}")
	else()
		set(_yyjson_dir "${_vendors_tp}/yyjson")
	endif()
	if(NOT EXISTS "${_yyjson_dir}/yyjson.c" OR NOT EXISTS "${_yyjson_dir}/yyjson.h")
		message(FATAL_ERROR "yyjson sources not found under '${_yyjson_dir}' (offline-first build; no network fetch)")
	endif()
	add_library(yyjson STATIC "${_yyjson_dir}/yyjson.c")
	add_library(yyjson::yyjson ALIAS yyjson)
	set_target_properties(yyjson PROPERTIES
		C_STANDARD 90
		C_STANDARD_REQUIRED ON
		POSITION_INDEPENDENT_CODE ON
	)
	target_include_directories(yyjson SYSTEM PUBLIC $<BUILD_INTERFACE:${_yyjson_dir}>)
	target_compile_options(yyjson PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/W0,-w>)
endif()

# ---------------------------------------------------------------------------
# GLM 1.0.3 (MIT, header-only)
# ---------------------------------------------------------------------------
set(OPENBOF3_GLM_SOURCE_DIR "" CACHE PATH "Offline local override for GLM headers")
if(NOT TARGET glm::glm)
	if(OPENBOF3_GLM_SOURCE_DIR)
		set(_glm_dir "${OPENBOF3_GLM_SOURCE_DIR}")
	else()
		set(_glm_dir "${_vendors_tp}/glm")
	endif()
	if(NOT EXISTS "${_glm_dir}/glm/glm.hpp")
		message(FATAL_ERROR "GLM headers not found under '${_glm_dir}' (offline-first build; no network fetch)")
	endif()
	add_library(glm_headers INTERFACE)
	add_library(glm::glm ALIAS glm_headers)
	target_include_directories(glm_headers SYSTEM INTERFACE $<BUILD_INTERFACE:${_glm_dir}>)
	set(GLM_INCLUDE_DIR "${_glm_dir}" CACHE PATH "Vendored GLM include root" FORCE)
endif()

# ---------------------------------------------------------------------------
# miniaudio 0.11.26 (MIT-0 OR Unlicense, decoder-only)
# ---------------------------------------------------------------------------
set(OPENBOF3_MINIAUDIO_SOURCE_DIR "" CACHE PATH "Offline local override for miniaudio.h")
if(NOT TARGET miniaudio::miniaudio)
	if(OPENBOF3_MINIAUDIO_SOURCE_DIR)
		set(_ma_dir "${OPENBOF3_MINIAUDIO_SOURCE_DIR}")
	else()
		set(_ma_dir "${_vendors_tp}/miniaudio")
	endif()
	if(NOT EXISTS "${_ma_dir}/miniaudio.h")
		message(FATAL_ERROR "miniaudio.h not found under '${_ma_dir}' (offline-first build; no network fetch)")
	endif()
	add_library(miniaudio_headers INTERFACE)
	add_library(miniaudio::miniaudio ALIAS miniaudio_headers)
	target_include_directories(miniaudio_headers SYSTEM INTERFACE $<BUILD_INTERFACE:${_ma_dir}>)
endif()

# ---------------------------------------------------------------------------
# minizip-ng 4.2.2 (Zlib, ZIP/ZIP64 reader + writer with Zlib + Zstd, no crypto)
# ---------------------------------------------------------------------------
set(OPENBOF3_MINIZIP_NG_SOURCE_DIR "" CACHE PATH "Offline local override for minizip-ng source tree")
if(TARGET ZLIB::ZLIB AND NOT TARGET minizip::minizip)
	if(OPENBOF3_MINIZIP_NG_SOURCE_DIR)
		set(_mz_dir "${OPENBOF3_MINIZIP_NG_SOURCE_DIR}")
	else()
		set(_mz_dir "${_vendors_tp}/minizip-ng")
	endif()
	if(NOT EXISTS "${_mz_dir}/mz_zip.c" OR NOT EXISTS "${_mz_dir}/mz.h")
		message(FATAL_ERROR "minizip-ng sources not found under '${_mz_dir}' (offline-first build; no network fetch)")
	endif()
	set(_mz_sources
		"${_mz_dir}/mz_crypt.c"
		"${_mz_dir}/mz_os.c"
		"${_mz_dir}/mz_strm.c"
		"${_mz_dir}/mz_strm_buf.c"
		"${_mz_dir}/mz_strm_mem.c"
		"${_mz_dir}/mz_strm_zlib.c"
		"${_mz_dir}/mz_zip.c"
	)
	if(WIN32)
		list(APPEND _mz_sources "${_mz_dir}/mz_os_win32.c" "${_mz_dir}/mz_strm_os_win32.c")
	else()
		list(APPEND _mz_sources "${_mz_dir}/mz_os_posix.c" "${_mz_dir}/mz_strm_os_posix.c")
	endif()
	set(_mz_has_zstd OFF)
	if(TARGET PkgConfig::ENGINE_ZSTD AND NOT EMSCRIPTEN)
		list(APPEND _mz_sources "${_mz_dir}/mz_strm_zstd.c")
		set(_mz_has_zstd ON)
	endif()
	set(_mz_gen_dir "${PROJECT_BINARY_DIR}/third_party/minizip-ng")
	file(MAKE_DIRECTORY "${_mz_gen_dir}")
	set(_mz_cfg_content "#pragma once\n#define HAVE_STDINT_H 1\n#define HAVE_INTTYPES_H 1\n#if !defined(_WIN32)\n#define HAVE_DIRENT_H 1\n#define HAVE_PDIR 1\n#define HAVE_UNISTD_H 1\n#endif\n")
	if(EXISTS "${_mz_gen_dir}/mz_config.h")
		file(READ "${_mz_gen_dir}/mz_config.h" _mz_cfg_existing)
	else()
		set(_mz_cfg_existing "")
	endif()
	if(NOT _mz_cfg_existing STREQUAL _mz_cfg_content)
		file(WRITE "${_mz_gen_dir}/mz_config.h" "${_mz_cfg_content}")
	endif()
	add_library(minizip_ng STATIC ${_mz_sources})
	add_library(minizip::minizip ALIAS minizip_ng)
	set_target_properties(minizip_ng PROPERTIES
		C_STANDARD 11
		C_STANDARD_REQUIRED ON
		POSITION_INDEPENDENT_CODE ON
	)
	target_include_directories(minizip_ng SYSTEM PUBLIC
		$<BUILD_INTERFACE:${_mz_dir}>
		$<BUILD_INTERFACE:${_mz_gen_dir}>
	)
	target_compile_definitions(minizip_ng
		PUBLIC HAVE_ZLIB ZLIB_COMPAT MZ_ZIP_NO_CRYPTO MZ_ZIP_NO_SIGNING
	)
	if(UNIX AND NOT APPLE)
		target_compile_definitions(minizip_ng PRIVATE _POSIX_C_SOURCE=200809L)
	endif()
	target_link_libraries(minizip_ng PUBLIC ZLIB::ZLIB)
	if(_mz_has_zstd)
		target_compile_definitions(minizip_ng PUBLIC HAVE_ZSTD)
		target_link_libraries(minizip_ng PUBLIC PkgConfig::ENGINE_ZSTD)
	endif()
	target_compile_options(minizip_ng PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/W0,-w>)
endif()

# ---------------------------------------------------------------------------
# ankerl::unordered_dense v5.5.0 (MIT)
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
# ankerl::nanobench v4.7.0 (MIT, benchmarks only)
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
# md4c 0.6.0 (MIT, offline-first pinned)
# ---------------------------------------------------------------------------
set(OPENBOF3_MD4C_SOURCE_DIR "" CACHE PATH "Offline local override for md4c source tree")
option(OPENBOF_PREFER_SYSTEM_MD4C "Prefer ABI-compatible installed system md4c for public <md4c.h> consumers" OFF)

if(NOT TARGET md4c::md4c)
	if(OPENBOF3_MD4C_SOURCE_DIR)
		set(_md4c_root "${OPENBOF3_MD4C_SOURCE_DIR}")
	else()
		set(_md4c_root "${_vendors_tp}/md4c")
	endif()
	if(NOT EXISTS "${_md4c_root}/md4c.c" OR NOT EXISTS "${_md4c_root}/entity.c")
		message(FATAL_ERROR "md4c sources not found under '${_md4c_root}' (offline-first build; no network fetch)")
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
	target_compile_options(md4c_parser PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/W0,-w>)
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
				# Vendored md4c is 0.6.0 (includes MD_SPAN_INS); require >= 0.6.0 if preferring system md4c.
				if(NOT TARGET md4c_parser OR ENGINE_MD4C_VERSION VERSION_GREATER_EQUAL "0.6.0")
					target_link_libraries(md4c_client INTERFACE PkgConfig::ENGINE_MD4C)
					set(_md4c_use_system ON)
				else()
					message(VERBOSE "md4c: skipping system md4c ${ENGINE_MD4C_VERSION} to preserve 0.6.x enum ABI with md4c_parser")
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
		if(TARGET box3d)
			set_target_properties(box3d PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON)
			target_compile_options(box3d PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/W0,-w>)
			if(NOT TARGET box3d::box3d)
				add_library(box3d::box3d ALIAS box3d)
			endif()
		endif()
	else()
		message(STATUS "ENABLE_BOX3D=ON requested, but Box3D source not found under '${_box3d_dir}'; falling back to built-in deterministic physics.")
	endif()
endif()

# ---------------------------------------------------------------------------
# mimalloc v3.7.3 (MIT)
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
	# Never override global malloc/free: dlopen RTLD_LOCAL, Windows CRT, macOS two-level
	# namespaces, and Android Bionic crash across DSO/plugin boundaries.
	set(MI_OVERRIDE OFF CACHE BOOL "" FORCE)
	set(MI_INSTALL_TOPLEVEL OFF CACHE BOOL "" FORCE)
	add_subdirectory("${_mi_dir}" "${PROJECT_BINARY_DIR}/third_party/mimalloc" EXCLUDE_FROM_ALL)
	if(TARGET mimalloc-static)
		target_compile_options(mimalloc-static PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/W0,-w>)
	endif()
endif()
set(ENGINE_ALLOCATOR "${OPENBOF3_ALLOCATOR}")

# ---------------------------------------------------------------------------
# Optional RmlUi 6.x (6.3+) backend (OFF by default, offline-first)
# ---------------------------------------------------------------------------
option(OPENBOF_ENABLE_RMLUI "Enable optional RmlUi 6.x UI backend" OFF)
set(OPENBOF_RMLUI_SOURCE_DIR "" CACHE PATH "Offline local override for RmlUi 6.x source tree")

if(OPENBOF_ENABLE_RMLUI AND NOT TARGET RmlUi::Core)
	set(RMLUI_BACKEND "none" CACHE STRING "RmlUi backend" FORCE)
	set(RMLUI_FONT_ENGINE "none" CACHE STRING "RmlUi font engine" FORCE)
	set(RMLUI_SAMPLES OFF CACHE BOOL "" FORCE)
	set(RMLUI_TESTS OFF CACHE BOOL "" FORCE)
	set(RMLUI_THIRDPARTY_CONTAINERS OFF CACHE BOOL "" FORCE)
	if(OPENBOF_RMLUI_SOURCE_DIR)
		set(_rmlui_dir "${OPENBOF_RMLUI_SOURCE_DIR}")
	else()
		set(_rmlui_dir "${_vendors_tp}/rmlui")
	endif()
	if(EXISTS "${_rmlui_dir}/CMakeLists.txt")
		add_subdirectory("${_rmlui_dir}" "${PROJECT_BINARY_DIR}/third_party/rmlui" EXCLUDE_FROM_ALL)
	else()
		find_package(RmlUi CONFIG QUIET)
		if(NOT RmlUi_FOUND)
			message(FATAL_ERROR "OPENBOF_ENABLE_RMLUI=ON requires local RmlUi at '${_rmlui_dir}' or installed RmlUi CONFIG (offline-first build; no network fetch)")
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
