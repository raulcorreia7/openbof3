add_library(openbof_ffi SHARED src/ffi.cpp)
add_library(openbof::ffi ALIAS openbof_ffi)

target_compile_features(openbof_ffi PRIVATE cxx_std_23)
target_compile_definitions(openbof_ffi PRIVATE OPENBOF_FFI_BUILD=1)
target_sources(openbof_ffi PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/openbof/ffi.h
)
target_link_libraries(openbof_ffi PRIVATE content::retail)

set_target_properties(openbof_ffi PROPERTIES
	C_VISIBILITY_PRESET hidden
	CXX_VISIBILITY_PRESET hidden
	VISIBILITY_INLINES_HIDDEN ON
	LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
	RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
)
target_compile_options(openbof_ffi PRIVATE
	$<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wconversion -Wsign-conversion>
	$<$<AND:$<BOOL:${ENABLE_STRICT_WARNINGS}>,$<CXX_COMPILER_ID:GNU,Clang,AppleClang>>:-Werror>
	"$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>"
	"$<$<COMPILE_LANG_AND_ID:C,GNU>:-fno-gnu-unique>"
)
target_link_options(openbof_ffi PRIVATE
	$<$<AND:$<PLATFORM_ID:Linux>,$<CXX_COMPILER_ID:GNU,Clang>>:-Wl,--exclude-libs,ALL>
)

if(BUILD_TESTING)
	add_executable(sdk_ffi_c_test tests/ffi_c_test.c)
	set_target_properties(sdk_ffi_c_test PROPERTIES
		C_STANDARD 11
		C_STANDARD_REQUIRED ON
		C_EXTENSIONS OFF
	)
	target_link_libraries(sdk_ffi_c_test PRIVATE openbof::ffi)
	target_compile_options(sdk_ffi_c_test PRIVATE
		$<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wconversion -Wsign-conversion>
		$<$<AND:$<BOOL:${ENABLE_STRICT_WARNINGS}>,$<C_COMPILER_ID:GNU,Clang,AppleClang>>:-Werror>
	)
	add_test(NAME sdk_ffi_c_test COMMAND sdk_ffi_c_test)
endif()
