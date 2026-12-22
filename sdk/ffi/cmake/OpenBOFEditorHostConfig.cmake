if(NOT TARGET OpenBOF::EditorHost)
	get_filename_component(_openbof_editor_prefix "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
	find_library(_openbof_editor_lib
		NAMES openbof_editor_host libopenbof_editor_host
		HINTS "${_openbof_editor_prefix}/lib" "${_openbof_editor_prefix}/lib64"
		NO_DEFAULT_PATH
	)
	if(_openbof_editor_lib)
		add_library(OpenBOF::EditorHost SHARED IMPORTED)
		set_target_properties(OpenBOF::EditorHost PROPERTIES
			IMPORTED_LOCATION "${_openbof_editor_lib}"
			INTERFACE_INCLUDE_DIRECTORIES "${_openbof_editor_prefix}/include"
		)
	endif()
	unset(_openbof_editor_lib)
	unset(_openbof_editor_prefix)
endif()
