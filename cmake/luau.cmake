# Luau 0.750, pinned offline-first for engine::sim.
# Release 0.750, MIT (docs/notices/luau.txt).
# Archive SHA-256: a9606cd79527923a1c9fb05678e81bee8fa4b3acc7e15085b965ebfbec2bf99c
# The local tree hash and verification command live in third_party/vendor.toml.
# Vendored in third_party/luau; nothing is downloaded at configure time.

set(OPENBOF3_LUAU_SOURCE_DIR "" CACHE PATH "Offline local override directory for Luau source tree")
option(OPENBOF3_LUAU_CODEGEN "Enable Luau native CodeGen when CodeGen sources are present" ON)

if(NOT TARGET Luau::VM)
	if(OPENBOF3_LUAU_SOURCE_DIR)
		set(_openbof3_luau_dir "${OPENBOF3_LUAU_SOURCE_DIR}")
	else()
		set(_openbof3_luau_dir "${CMAKE_CURRENT_LIST_DIR}/../third_party/luau")
	endif()

	if(NOT EXISTS "${_openbof3_luau_dir}/CMakeLists.txt")
		message(FATAL_ERROR "Luau source not found under '${_openbof3_luau_dir}' (offline-first build; no network fetch)")
	endif()

	add_subdirectory("${_openbof3_luau_dir}" "${PROJECT_BINARY_DIR}/third_party/luau" EXCLUDE_FROM_ALL)

	add_library(Luau::Common ALIAS Luau.Common)
	add_library(Luau::Ast ALIAS Luau.Ast)
	add_library(Luau::Bytecode ALIAS Luau.Bytecode)
	add_library(Luau::Compiler ALIAS Luau.Compiler)
	add_library(Luau::VM ALIAS Luau.VM)

	if(OPENBOF3_LUAU_CODEGEN AND TARGET Luau.CodeGen)
		add_library(Luau::CodeGen ALIAS Luau.CodeGen)
	endif()
endif()
