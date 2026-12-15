add_library(bof3_legacy SHARED
	src/retail_adapter.cpp
	src/field_catalog.cpp
	src/field_sprites.cpp
	src/sound.cpp
	src/retail_tables.cpp
	src/script_lowerer.cpp
)
add_library(bof3::legacy ALIAS bof3_legacy)
target_compile_features(bof3_legacy PUBLIC cxx_std_23)
target_sources(bof3_legacy PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/bof3/legacy/retail_adapter.hpp
		include/bof3/legacy/retail_tables.hpp
		include/bof3/legacy/script_lowerer.hpp
)
# The adapter produces AudioClip data and synth callbacks. Only playback tests need the client runtime.
target_include_directories(bof3_legacy PUBLIC "$<TARGET_PROPERTY:engine::client,HEADER_DIRS>")
target_link_libraries(bof3_legacy
	PUBLIC
		engine::core
		bof3::slice
	PRIVATE
		openbof3::sdk_content_retail
		openbof3::sdk_content_localization
		openbof3::warnings
)

if(BUILD_TESTING)
	add_executable(games_bof3_legacy_tests)
	target_link_libraries(games_bof3_legacy_tests PRIVATE
		bof3::legacy
		openbof3::sdk_client
		openbof3::sdk_content_retail
		openbof3::test_main
		openbof3::warnings
	)
	add_doctest_source(games_bof3_legacy_tests games_bof3_legacy tests/legacy_adapter_test.cpp)
	foreach(name IN ITEMS retail_tables areas_enumerating script_lowerer media_overlays)
		add_doctest_source(games_bof3_legacy_tests games_bof3_${name}_parity tests/${name}_parity_test.cpp)
	endforeach()
endif()
