# toml++ v3.5.1 (MIT), pinned in third_party/vendor.toml. See docs/notices/tomlplusplus.txt.
set(OPENBOF3_TOMLPLUSPLUS_SOURCE_DIR "" CACHE PATH "Offline local override directory for tomlplusplus source tree")
option(OPENBOF3_PREFER_SYSTEM_TOMLPLUSPLUS "Try installed tomlplusplus before using the vendored source" OFF)

if(OPENBOF3_PREFER_SYSTEM_TOMLPLUSPLUS AND NOT OPENBOF3_TOMLPLUSPLUS_SOURCE_DIR AND NOT TARGET tomlplusplus::tomlplusplus)
	find_package(tomlplusplus CONFIG QUIET)
endif()

if(NOT TARGET tomlplusplus::tomlplusplus)
	if(OPENBOF3_TOMLPLUSPLUS_SOURCE_DIR)
		set(_openbof3_toml_root "${OPENBOF3_TOMLPLUSPLUS_SOURCE_DIR}")
	else()
		set(_openbof3_toml_root "${CMAKE_CURRENT_LIST_DIR}/../third_party/tomlplusplus")
	endif()

	if(EXISTS "${_openbof3_toml_root}/include/toml++/toml.hpp")
		set(_openbof3_toml_include "${_openbof3_toml_root}/include")
	elseif(EXISTS "${_openbof3_toml_root}/toml++/toml.hpp")
		set(_openbof3_toml_include "${_openbof3_toml_root}")
	else()
		message(FATAL_ERROR "tomlplusplus headers not found under '${_openbof3_toml_root}' (offline-first build; no network fetch)")
	endif()

	add_library(tomlplusplus INTERFACE)
	add_library(tomlplusplus::tomlplusplus ALIAS tomlplusplus)
	target_compile_features(tomlplusplus INTERFACE cxx_std_23)
	target_include_directories(tomlplusplus SYSTEM INTERFACE
		$<BUILD_INTERFACE:${_openbof3_toml_include}>
	)
endif()
