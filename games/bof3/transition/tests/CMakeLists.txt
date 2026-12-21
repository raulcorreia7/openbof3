add_library(campaign_observer OBJECT observe.c)
target_link_libraries(campaign_observer PRIVATE bof3_psyq_compat)
target_compile_options(campaign_observer PRIVATE "$<TARGET_PROPERTY:bof3_native_bindings,COMPILE_OPTIONS>")
set(mine_replay "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/replays/dauna-exit.replay")
add_custom_command(OUTPUT mine_replay.inc
	COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/boot_fixture.py" "${mine_replay}" mine_replay.inc
	DEPENDS boot_fixture.py ../../tools/image_trace.py ../../tools/replay.py ../../tools/disc_source.py "${mine_replay}"
	VERBATIM)
add_executable(bof3_transition_boot_tests boot_test.cpp ../../src/sys/input.cpp mine_replay.inc)
target_include_directories(bof3_transition_boot_tests PRIVATE .. ../../include ../../src ../../tests/fixtures "${CMAKE_CURRENT_BINARY_DIR}")
set_target_properties(bof3_transition_boot_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests")
target_link_libraries(bof3_transition_boot_tests PRIVATE campaign_observer session_media_source bof3_game bof3_code bof3_machine
	"$<LINK_GROUP:RESCAN,bof3_psx,bof3_psx_backend>")
foreach(input images idle start mine look)
	add_test(NAME boot_${input} COMMAND bof3_transition_boot_tests "${input}")
	set_tests_properties(boot_${input} PROPERTIES TIMEOUT 30)
endforeach()

if(TARGET bof3_transition)
	target_sources(bof3_transition_boot_tests PRIVATE ../video_adapter.cpp video_adapter_test.cpp ../session_disc.cpp session_disc_test.cpp)
	target_link_libraries(bof3_transition_boot_tests PRIVATE bof3::video)
	target_compile_definitions(bof3_transition_boot_tests PRIVATE BOF3_TEST_RASTER)
	add_test(NAME boot_raster COMMAND bof3_transition_boot_tests raster)
	add_test(NAME boot_session_disc COMMAND bof3_transition_boot_tests disc)
endif()
