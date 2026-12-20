# First-party production target dependency DAG.
# Include after all targets are declared. Reads actual CMake link properties,
# resolves aliases, unwraps simple LINK_ONLY/BUILD_INTERFACE generator
# expressions, rejects reverse layer edges, and fails on any cycle.

function(openbof_check_dependency_graph)
	set(layer_foundation
		foundation_base
		foundation_io
		foundation_host
	)
	set(layer_core
		engine_core
	)
	set(layer_sim
		engine_sim
	)
	set(layer_engine_aux
		engine_rhi_null
		engine_rhi
		engine_slang
	)
	set(layer_client
		engine_client
	)
	set(layer_sdk
		openbof_game_sdk
		openbof3_sdk_api
		openbof3_sdk_client
		openbof3_sdk_pack
		openbof3_sdk_modding
		openbof3_sdk
		content_data
		content_retail
		content_localization
		content_mounted
	)
	set(layer_gameplay
		bof3_gameplay
		bof3_video
	)
	set(layer_game
		bof3_compat
		compat_native_mine
		bof3_emi
		bof3_slice
		bof3_game
		bof3_legacy
		bof3_session
		sandbox_game
	)
	set(layer_hosts
		openbof3_headless
		openbof3_client
	)

	set(rank_foundation 0)
	set(rank_core 1)
	set(rank_sim 2)
	set(rank_engine_aux 3)
	set(rank_client 4)
	set(rank_sdk 5)
	set(rank_gameplay 6)
	set(rank_game 7)
	set(rank_hosts 8)
	set(engine_layers foundation core sim engine_aux client sdk)

	set(layers foundation core sim engine_aux client sdk gameplay game hosts)
	set(production_targets)
	foreach(layer IN LISTS layers)
		list(APPEND production_targets ${layer_${layer}})
	endforeach()

	set(present)
	foreach(candidate IN LISTS production_targets)
		if(TARGET "${candidate}")
			list(APPEND present "${candidate}")
			foreach(layer IN LISTS layers)
				if(candidate IN_LIST layer_${layer})
					set(layer_of_${candidate} "${layer}")
					break()
				endif()
			endforeach()
		endif()
	endforeach()

	list(LENGTH present present_count)
	if(present_count EQUAL 0)
		message(FATAL_ERROR "dependency-graph: no first-party production targets found")
	endif()

	set(violations)

	foreach(target IN LISTS present)
		set(deps)
		set(raw_entries)
		foreach(property LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
			get_target_property(values "${target}" ${property})
			if(values)
				list(APPEND raw_entries ${values})
			endif()
		endforeach()

		foreach(entry IN LISTS raw_entries)
			set(dep "${entry}")
			while(dep)
				if(dep MATCHES "^\\$<LINK_ONLY:(.+)>$")
					set(dep "${CMAKE_MATCH_1}")
				elseif(dep MATCHES "^\\$<(BUILD_INTERFACE|BUILD_LOCAL_INTERFACE|INSTALL_INTERFACE|TARGET_NAME_IF_EXISTS):(.+)>$")
					set(dep "${CMAKE_MATCH_2}")
				else()
					break()
				endif()
			endwhile()
			if(dep STREQUAL "" OR NOT TARGET "${dep}")
				continue()
			endif()

			get_target_property(aliased "${dep}" ALIASED_TARGET)
			if(aliased)
				set(dep "${aliased}")
			endif()
			if(NOT dep IN_LIST present)
				continue()
			endif()
			if(NOT dep IN_LIST deps)
				list(APPEND deps "${dep}")
			endif()
		endforeach()

		list(SORT deps)
		set(edges_${target} "${deps}")
		if(deps)
			list(JOIN deps ", " dep_text)
		else()
			set(dep_text "(none)")
		endif()
		message(VERBOSE "dependency-graph: ${target} [${layer_of_${target}}] -> ${dep_text}")

		foreach(dep IN LISTS deps)
			set(source_layer "${layer_of_${target}}")
			set(dep_layer "${layer_of_${dep}}")
			if(rank_${dep_layer} GREATER rank_${source_layer})
				list(APPEND violations
					"forbidden reverse edge (${source_layer} -> ${dep_layer}): ${target} -> ${dep}")
			elseif(source_layer STREQUAL "hosts" AND dep_layer STREQUAL "game")
				list(APPEND violations "host must load a module dynamically: ${target} -> ${dep}")
			elseif((target STREQUAL "foundation_base" AND dep_layer STREQUAL "foundation")
					OR (target STREQUAL "foundation_io" AND dep STREQUAL "foundation_host"))
				list(APPEND violations "forbidden foundation dependency: ${target} -> ${dep}")
			elseif(source_layer STREQUAL "gameplay" AND dep_layer IN_LIST engine_layers)
				list(APPEND violations
					"forbidden reverse edge (gameplay -> engine): ${target} -> ${dep}")
			endif()
		endforeach()
	endforeach()

	# Repeatedly remove leaves. A remaining component must contain a cycle.
	set(finished)
	set(active ${present})
	while(active)
		set(previous ${active})
		foreach(node IN LISTS active)
			set(deps ${edges_${node}})
			list(REMOVE_ITEM deps ${finished})
			if(NOT deps)
				list(REMOVE_ITEM active "${node}")
				list(APPEND finished "${node}")
			endif()
		endforeach()
		if("${previous}" STREQUAL "${active}")
			list(GET active 0 current)
			set(path)
			while(NOT current IN_LIST path)
				list(APPEND path "${current}")
				set(deps ${edges_${current}})
				list(REMOVE_ITEM deps ${finished})
				list(GET deps 0 current)
			endwhile()
			list(FIND path "${current}" first)
			list(SUBLIST path ${first} -1 cycle)
			list(APPEND cycle "${current}")
			list(JOIN cycle " -> " detail)
			list(APPEND violations "dependency cycle: ${detail}")
			break()
		endif()
	endwhile()

	list(LENGTH violations violation_count)
	if(violation_count GREATER 0)
		list(JOIN violations "\n  " violation_text)
		message(FATAL_ERROR "dependency-graph: ${violation_count} violation(s):\n  ${violation_text}")
	endif()
	message(STATUS "dependency-graph: ${present_count} targets acyclic")
endfunction()

openbof_check_dependency_graph()
