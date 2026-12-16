cmake_minimum_required(VERSION 3.28)
project(Bof3Transition LANGUAGES C CXX)

# Enhanced defines its own bof3_game. Keep its targets and cache outside the host build.
if(NOT PROJECT_IS_TOP_LEVEL)
	message(FATAL_ERROR "Configure the transitional runtime as a separate build.")
endif()
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(UNIX AND NOT APPLE)
	add_compile_options("$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
endif()

find_package(Git REQUIRED)
find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
set(COMPAT_DECOMP_DIR "" CACHE PATH "Local Git repository containing the pinned enhanced Decomp source")
set(BOF3_ENHANCED_DIR "" CACHE PATH "Local Enhanced repository with its PsyZ submodule")
set(pin "${CMAKE_CURRENT_SOURCE_DIR}/../compat/revision.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${pin}")
file(STRINGS "${pin}" revision LIMIT_COUNT 1)
set(host_revision 4a6e84a7a26679464f36b885ddcefeba6fbf3f00)

# Generators run in private snapshots. Neither checkout needs to be on the pinned branch.
function(snapshot dir repo commit)
	if(NOT IS_DIRECTORY "${repo}")
		message(FATAL_ERROR "Missing local repository at '${repo}'. Set COMPAT_DECOMP_DIR and BOF3_ENHANCED_DIR.")
	endif()
	string(SHA256 key "${commit};${ARGN}")
	if(NOT EXISTS "${dir}/.ready-${key}")
		file(MAKE_DIRECTORY "${dir}")
		execute_process(
			COMMAND "${GIT_EXECUTABLE}" --no-replace-objects -C "${repo}" archive
				--output=${dir}/source.tar "${commit}" -- ${ARGN}
			COMMAND_ERROR_IS_FATAL ANY
		)
		file(ARCHIVE_EXTRACT INPUT "${dir}/source.tar" DESTINATION "${dir}")
		file(REMOVE "${dir}/source.tar")
		file(TOUCH "${dir}/.ready-${key}")
	endif()
endfunction()

set(_bof3_decomp_resolved "${CMAKE_CURRENT_BINARY_DIR}/decomp-${revision}")
set(enhanced "${CMAKE_CURRENT_BINARY_DIR}/enhanced-${host_revision}")
snapshot("${_bof3_decomp_resolved}" "${COMPAT_DECOMP_DIR}" "${revision}"
	CMakeLists.txt asm cmake config include src tools LICENSE NOTICE)
snapshot("${enhanced}" "${BOF3_ENHANCED_DIR}" "${host_revision}"
	src/api src/base src/console src/formats src/game src/runtime src/platform/video/software_video.cpp tools
	third_party/CMakeLists.txt third_party/minicoro third_party/sha1 LICENSE NOTICE)
execute_process(COMMAND "${GIT_EXECUTABLE}" --no-replace-objects -C "${BOF3_ENHANCED_DIR}"
	rev-parse "${host_revision}:third_party/psyz"
	OUTPUT_VARIABLE provider_revision OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
snapshot("${enhanced}/third_party/psyz" "${BOF3_ENHANCED_DIR}/third_party/psyz" "${provider_revision}"
	decomp psyz LICENSE)

function(add_machine)
	set(PROJECT_SOURCE_DIR "${enhanced}")
	set(BOF3_BUILD_GAME ON)
	set(BOF3_HAS_SDL OFF)
	set(BOF3_ENHANCED OFF)
	set(BOF3_NATIVE_EMIT_CACHE "" CACHE PATH "Optional private generator cache")
	add_library(bof3_warnings INTERFACE)
	add_library(bof3_minicoro INTERFACE)
	target_include_directories(bof3_minicoro SYSTEM INTERFACE "${enhanced}/third_party/minicoro")
	add_subdirectory("${enhanced}/third_party" provider EXCLUDE_FROM_ALL)
	foreach(part base console runtime game)
		add_subdirectory("${enhanced}/src/${part}" "${part}" EXCLUDE_FROM_ALL)
	endforeach()
endfunction()
add_machine()

# Retail Logo_Main reads only PADstart. Keep the pinned source intact and narrow
# Enhanced's extra Confirm shortcut at the movie boundary, never in the pad driver.
set(movie_dir "${enhanced}/src/console/cdrom")
file(READ "${movie_dir}/movie.cpp" movie)
string(REPLACE "kSkipButtons = PADstart | PADRdown;" "kSkipButtons = PADstart;" retail_movie "${movie}")
if(movie STREQUAL retail_movie)
	message(FATAL_ERROR "Review the opening skip policy for the new Enhanced revision.")
endif()
file(CONFIGURE OUTPUT retail_movie.cpp CONTENT "${retail_movie}" @ONLY)
set_source_files_properties("${movie_dir}/movie.cpp" TARGET_DIRECTORY bof3_psx PROPERTIES HEADER_FILE_ONLY ON)
target_sources(bof3_psx PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/retail_movie.cpp")
set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/retail_movie.cpp" TARGET_DIRECTORY bof3_psx
	PROPERTIES INCLUDE_DIRECTORIES "${movie_dir}")

add_library(title_observer OBJECT observe.c)
target_link_libraries(title_observer PRIVATE bof3_psyq_compat)
target_compile_options(title_observer PRIVATE "$<TARGET_PROPERTY:bof3_native_bindings,COMPILE_OPTIONS>")
add_executable(bof3_transition_boot boot.cpp)
target_link_libraries(bof3_transition_boot PRIVATE title_observer bof3_game bof3_code bof3_machine
	"$<LINK_GROUP:RESCAN,bof3_psx,bof3_psx_backend>")
enable_testing()
foreach(input idle start mine)
	add_test(NAME boot_${input} COMMAND bof3_transition_boot "${input}")
	set_tests_properties(boot_${input} PROPERTIES TIMEOUT 30)
endforeach()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	set(raster "${enhanced}/src/platform/video/software_video.cpp")
	add_custom_command(OUTPUT software.inc
		COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/raster.py" "${raster}" software.inc
		DEPENDS raster.py "${raster}"
		VERBATIM)
	add_library(bof3_transition SHARED session.cpp software.inc)
	# The scalar rasterizer runs for every displayed pixel. Preserve explicit build modes.
	if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
		target_compile_options(bof3_transition PRIVATE "$<$<CXX_COMPILER_ID:GNU,Clang>:-O2>")
	endif()
	target_include_directories(bof3_transition PRIVATE ../include "${CMAKE_CURRENT_BINARY_DIR}")
	target_link_libraries(bof3_transition PRIVATE bof3_game bof3_code bof3_machine
		"$<LINK_GROUP:RESCAN,bof3_psx,bof3_psx_backend>")
	# Enhanced's Linux diagnostic stack walk needs the module's actual text bounds.
	target_link_options(bof3_transition PRIVATE
		"LINKER:--defsym=__executable_start=ADDR(.text)"
		"LINKER:--version-script=${CMAKE_CURRENT_SOURCE_DIR}/exports.map" "LINKER:-z,defs")
	set_property(TARGET bof3_transition APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/exports.map")

	# Count compiled inputs, even when the linker discards some archive members.
	set(support "")
	foreach(target bof3_core bof3_platform bof3_psx bof3_machine bof3_game bof3_native_bindings
			bof3_native_runtime bof3_data_tables psyz bof3_transition)
		string(APPEND support "$<JOIN:$<TARGET_OBJECTS:${target}>,\n>\n")
	endforeach()
	file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/support.txt" CONTENT "${support}")
	add_custom_target(bof3_retirement ALL
		COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/retirement.py"
			"${CMAKE_OBJDUMP}" "${revision}" "${enhanced}"
		DEPENDS bof3_transition_boot bof3_transition
		VERBATIM
	)
endif()
