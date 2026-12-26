# Optional BOF3 disc Asset Provider plugin implementing pure C11 sdk/abi/mount_provider.h.
# Disc-free total conversions and new games omit bof3_disc_provider.so completely.

add_library(bof3_disc_provider SHARED
	provider_abi.cpp
)
add_library(bof3::disc_provider ALIAS bof3_disc_provider)
set_target_properties(bof3_disc_provider PROPERTIES PREFIX "" OUTPUT_NAME bof3_disc_provider)
if(UNIX AND NOT APPLE)
	target_compile_options(bof3_disc_provider PRIVATE "$<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fno-gnu-unique>")
	target_link_options(bof3_disc_provider PRIVATE -Wl,--exclude-libs,ALL)
endif()
target_compile_features(bof3_disc_provider PUBLIC cxx_std_23)
target_link_libraries(bof3_disc_provider
	PRIVATE
		engine::game_abi
		bof3::importer
		bof3::codecs
		bof3::formats
		engine::warnings
)

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(bof3_disc_provider_tests tests/provider_test.cpp)
	target_link_libraries(bof3_disc_provider_tests PRIVATE
		engine::modding
		engine::core
		bof3::formats
		engine::test_main
		engine::warnings
	)
	target_compile_definitions(bof3_disc_provider_tests PRIVATE
		BOF3_DISC_PROVIDER_PATH="$<TARGET_FILE:bof3_disc_provider>"
		BOF3_GAME_MODULE_PATH="$<TARGET_FILE:bof3_game>"
	)
	add_dependencies(bof3_disc_provider_tests bof3_disc_provider bof3_game)
	add_test(NAME bof3_disc_provider_tests COMMAND bof3_disc_provider_tests)
	set_tests_properties(bof3_disc_provider_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
