add_library(bof3_legacy SHARED
	src/retail_adapter.cpp
)
add_library(bof3::legacy ALIAS bof3_legacy)
target_compile_features(bof3_legacy PUBLIC cxx_std_23)
target_sources(bof3_legacy PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/bof3/legacy/retail_adapter.hpp
)
target_link_libraries(bof3_legacy
	PUBLIC
		openbof3::sdk_client
		engine::core
	PRIVATE
		openbof3::sdk_content_retail
		openbof3::warnings
)

if(BUILD_TESTING)
	add_executable(games_bof3_legacy_test tests/legacy_adapter_test.cpp)
	target_link_libraries(games_bof3_legacy_test PRIVATE bof3::legacy openbof3::warnings)
	add_test(NAME games_bof3_legacy COMMAND games_bof3_legacy_test)
endif()
