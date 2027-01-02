set(VFX_SOURCES
	"${CMAKE_CURRENT_SOURCE_DIR}/particles.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/surfaces.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/collisions.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/fluids.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/lights.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/decals.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/ribbons.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/presets.cpp"
	CACHE INTERNAL "Generic world-coupled VFX source files"
)

set(VFX_HEADERS
	"${CMAKE_CURRENT_SOURCE_DIR}/flags.hpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/types.hpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/particles.hpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/surfaces.hpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/collisions.hpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/fluids.hpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/lights.hpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/decals.hpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/ribbons.hpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/presets.hpp"
	CACHE INTERNAL "Generic world-coupled VFX header files"
)

set(_vfx_slang_hints)
if(DEFINED ENV{HOME} AND NOT "$ENV{HOME}" STREQUAL "")
	list(APPEND _vfx_slang_hints "$ENV{HOME}/.local/bin" "$ENV{HOME}/.local/share/mise/shims")
endif()
find_program(VFX_SLANGC_BIN NAMES slangc HINTS ${_vfx_slang_hints})
if(VFX_SLANGC_BIN)
	find_program(VFX_SPIRV_VAL_BIN NAMES spirv-val)
	set(_vfx_shader_dir "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
	set(_vfx_spv_dir "${CMAKE_CURRENT_BINARY_DIR}/spv")
	set(_vfx_wgsl_dir "${CMAKE_CURRENT_BINARY_DIR}/wgsl")
	set(_vfx_shader_outputs)

	set(_vfx_shader_entries
		"particles.slang:fragment:fragMain"
		"fluids.slang:compute:compMain"
		"distortion.slang:fragment:fragMain"
		"decals.slang:fragment:fragMain"
	)
	foreach(_spec IN LISTS _vfx_shader_entries)
		string(REPLACE ":" ";" _parts "${_spec}")
		list(GET _parts 0 _file)
		list(GET _parts 1 _stage)
		list(GET _parts 2 _entry)
		get_filename_component(_stem "${_file}" NAME_WE)
		set(_src "${_vfx_shader_dir}/${_file}")
		set(_spv "${_vfx_spv_dir}/${_stem}.spv")
		set(_wgsl "${_vfx_wgsl_dir}/${_stem}.wgsl")

		set(_spv_cmds
			COMMAND "${CMAKE_COMMAND}" -E make_directory "${_vfx_spv_dir}"
			COMMAND "${VFX_SLANGC_BIN}"
				-std 2026 -profile spirv_1_3 -target spirv
				-emit-spirv-directly -fvk-use-entrypoint-name -fp-mode precise
				-entry "${_entry}" -stage "${_stage}"
				-I "${_vfx_shader_dir}" "${_src}" -o "${_spv}"
		)
		if(VFX_SPIRV_VAL_BIN)
			list(APPEND _spv_cmds
				COMMAND "${VFX_SPIRV_VAL_BIN}" --target-env vulkan1.1 "${_spv}"
			)
		endif()
		add_custom_command(
			OUTPUT "${_spv}"
			${_spv_cmds}
			DEPENDS "${_src}"
			COMMENT "Compiling VFX Slang shader ${_file} (SPIR-V)"
			VERBATIM
		)
		add_custom_command(
			OUTPUT "${_wgsl}"
			COMMAND "${CMAKE_COMMAND}" -E make_directory "${_vfx_wgsl_dir}"
			COMMAND "${VFX_SLANGC_BIN}"
				-std 2026 -target wgsl -fp-mode precise
				-entry "${_entry}" -stage "${_stage}"
				-I "${_vfx_shader_dir}" "${_src}" -o "${_wgsl}"
			DEPENDS "${_src}"
			COMMENT "Compiling VFX Slang shader ${_file} (WGSL)"
			VERBATIM
		)
		list(APPEND _vfx_shader_outputs "${_spv}" "${_wgsl}")
	endforeach()
	add_custom_target(vfx_slang_shaders DEPENDS ${_vfx_shader_outputs})
endif()
