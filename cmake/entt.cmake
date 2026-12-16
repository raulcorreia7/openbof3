# EnTT v4.0.0, pinned offline-first for OpenBOF3.
# Upstream tag v4.0.0 = commit 85c6bba014049b5de8fad49d25424df2f1f6a8c1, MIT (docs/notices/entt.txt).
# Archive: https://codeload.github.com/skypjack/entt/tar.gz/85c6bba014049b5de8fad49d25424df2f1f6a8c1
# SHA-256: 1160aaa50e9f28dc0e250079d6bc507e1566a9ee6db5f4f968a29d357ef17a00
# Vendored header-only in third_party/entt; nothing is downloaded at configure time.

set(OPENBOF3_ENTT_SOURCE_DIR "" CACHE PATH "Offline local override directory for EnTT source tree")
option(OPENBOF3_PREFER_SYSTEM_ENTT "Try installed EnTT before using the vendored source" OFF)

if(OPENBOF3_PREFER_SYSTEM_ENTT AND NOT OPENBOF3_ENTT_SOURCE_DIR AND NOT TARGET EnTT::EnTT)
	find_package(EnTT 4.0.0 CONFIG QUIET)
endif()

if(NOT TARGET EnTT::EnTT)
	if(OPENBOF3_ENTT_SOURCE_DIR)
		set(_openbof3_entt_root "${OPENBOF3_ENTT_SOURCE_DIR}")
	else()
		set(_openbof3_entt_root "${CMAKE_CURRENT_LIST_DIR}/../third_party/entt")
	endif()

	if(EXISTS "${_openbof3_entt_root}/src/entt/entt.hpp")
		set(_openbof3_entt_include "${_openbof3_entt_root}/src")
	elseif(EXISTS "${_openbof3_entt_root}/entt/entt.hpp")
		set(_openbof3_entt_include "${_openbof3_entt_root}")
	else()
		message(FATAL_ERROR "EnTT headers not found under '${_openbof3_entt_root}' (offline-first build; no network fetch)")
	endif()

	add_library(EnTT INTERFACE)
	add_library(EnTT::EnTT ALIAS EnTT)
	target_compile_features(EnTT INTERFACE cxx_std_23)
	target_include_directories(EnTT SYSTEM INTERFACE
		$<BUILD_INTERFACE:${_openbof3_entt_include}>
	)
endif()

if(TARGET EnTT)
	set(_openbof3_entt_target EnTT)
else()
	set(_openbof3_entt_target EnTT::EnTT)
endif()
target_compile_definitions(${_openbof3_entt_target} INTERFACE
	ENTT_ID_TYPE=std::uint64_t
	ENTT_USE_ATOMIC
)
