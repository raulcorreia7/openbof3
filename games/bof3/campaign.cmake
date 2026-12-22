# Enhanced owns a separate CMake project with overlapping target names. Only
# the content adapter links to it. Keep the game module and host independent.
if(BOF3_BUILD_CAMPAIGN)
	if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
		message(FATAL_ERROR "The campaign runtime currently requires Linux.")
	endif()
	if(BOF3_SESSION_LIBRARY)
		message(FATAL_ERROR "Select a source build or an external BOF3_SESSION_LIBRARY, not both.")
	endif()
	set(decomp "${PROJECT_SOURCE_DIR}/../decomp")
	if(IS_DIRECTORY "${PROJECT_SOURCE_DIR}/.cache/port/decomp.git")
		set(decomp "${PROJECT_SOURCE_DIR}/.cache/port/decomp.git")
	elseif(IS_DIRECTORY "${PROJECT_SOURCE_DIR}/build/port/decomp.git")
		set(decomp "${PROJECT_SOURCE_DIR}/build/port/decomp.git")
	endif()
	set(BOF3_DECOMP_DIR "${decomp}" CACHE PATH "Local Git repository containing the pinned decomp commit")
	set(BOF3_ENHANCED_DIR "${PROJECT_SOURCE_DIR}/../enhanced" CACHE PATH "Local Enhanced repository with PsyZ")
	set(runtime "${PROJECT_BINARY_DIR}/campaign")
	set(BOF3_SESSION_LIBRARY "${runtime}/libbof3_transition.so")
	find_program(BOF3_PYTHON NAMES python3 HINTS /usr/bin REQUIRED)
	include(ExternalProject)
	option(BOF3_TRANSITION_LIVE_PORT "Use live working trees for decomp/enhanced transition sources" OFF)
	ExternalProject_Add(campaign_runtime
		STEP_TARGETS configure
		SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/transition"
		BINARY_DIR "${runtime}"
		CMAKE_ARGS
			"-DCOMPAT_DECOMP_DIR=${BOF3_DECOMP_DIR}"
			"-DBOF3_ENHANCED_DIR=${BOF3_ENHANCED_DIR}"
			"-DBOF3_TRANSITION_LIVE_PORT=${BOF3_TRANSITION_LIVE_PORT}"
			"-DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}"
			"-DPython3_EXECUTABLE=${BOF3_PYTHON}"
			"-DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>"
		BUILD_COMMAND "${CMAKE_COMMAND}" --build <BINARY_DIR> --target bof3_retirement
		BUILD_ALWAYS TRUE
		BUILD_BYPRODUCTS "${BOF3_SESSION_LIBRARY}"
		INSTALL_COMMAND ""
	)
elseif(NOT EXISTS "${BOF3_SESSION_LIBRARY}")
	message(FATAL_ERROR "Missing BOF3_SESSION_LIBRARY. Use the linux-game preset to build it from source.")
endif()

add_library(bof3_transition SHARED IMPORTED GLOBAL)
get_filename_component(session_path "${BOF3_SESSION_LIBRARY}" ABSOLUTE)
set_target_properties(bof3_transition PROPERTIES IMPORTED_LOCATION "${session_path}")
add_library(bof3_session SHARED legacy/src/session.cpp legacy/src/session_media.cpp)
set_target_properties(bof3_session PROPERTIES PREFIX "" OUTPUT_NAME game_session)
target_include_directories(bof3_session PRIVATE include)
target_link_libraries(bof3_session PRIVATE openbof3::sdk_api openbof3::warnings engine::core bof3::emi ${CMAKE_DL_LIBS} bof3_transition)
if(TARGET campaign_runtime)
	add_dependencies(bof3_session campaign_runtime)
endif()
if(UNIX AND NOT APPLE)
	target_compile_options(bof3_session PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
	target_link_options(bof3_session PRIVATE -Wl,--exclude-libs,ALL)
endif()
