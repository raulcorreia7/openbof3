if(NOT TARGET Engine::EditorFFI)
	get_filename_component(_engine_editor_ffi_prefix "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
	add_library(Engine::EditorFFI SHARED IMPORTED)
	if(WIN32)
		set_target_properties(Engine::EditorFFI PROPERTIES
			IMPORTED_LOCATION "${_engine_editor_ffi_prefix}/bin/${CMAKE_SHARED_LIBRARY_PREFIX}engine_editor_ffi${CMAKE_SHARED_LIBRARY_SUFFIX}"
			IMPORTED_IMPLIB "${_engine_editor_ffi_prefix}/lib/${CMAKE_IMPORT_LIBRARY_PREFIX}engine_editor_ffi${CMAKE_IMPORT_LIBRARY_SUFFIX}"
		)
	else()
		set_target_properties(Engine::EditorFFI PROPERTIES
			IMPORTED_LOCATION "${_engine_editor_ffi_prefix}/lib/${CMAKE_SHARED_LIBRARY_PREFIX}engine_editor_ffi${CMAKE_SHARED_LIBRARY_SUFFIX}"
		)
	endif()
	set_target_properties(Engine::EditorFFI PROPERTIES
		INTERFACE_INCLUDE_DIRECTORIES "${_engine_editor_ffi_prefix}/include"
	)
	unset(_engine_editor_ffi_prefix)
endif()
