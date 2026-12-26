add_library(host_android_bridge STATIC
	android_bridge.cpp
)
target_include_directories(host_android_bridge PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(host_android_bridge PUBLIC cxx_std_23)
target_link_libraries(host_android_bridge
	PUBLIC
		engine::core
	PRIVATE
		engine::warnings
)

if(ANDROID)
	add_library(host_android SHARED android_bridge.cpp)
	target_include_directories(host_android PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
	target_compile_features(host_android PRIVATE cxx_std_23)
	target_link_libraries(host_android PRIVATE engine::core android log engine::warnings)
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	add_executable(host_android_tests tests/android_bridge_test.cpp)
	target_link_libraries(host_android_tests PRIVATE host_android_bridge engine::test_main engine::warnings)
	add_test(NAME host_android_tests COMMAND host_android_tests)
	set_tests_properties(host_android_tests PROPERTIES FAIL_REGULAR_EXPRESSION "test cases: +0 +[|]")
endif()
