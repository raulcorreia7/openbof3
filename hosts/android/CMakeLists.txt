engine_library(host_android_bridge
	SOURCES bridge.cpp
	HEADERS bridge.hpp
	HEADER_BASE "${CMAKE_CURRENT_SOURCE_DIR}"
	PUBLIC_LIBS
		engine::math
		engine::primitives
	PRIVATE_LIBS
		engine::core
)

if(ANDROID)
	engine_library(host_android
		TYPE SHARED
		SOURCES jni_entry.cpp
		PRIVATE_LIBS host_android_bridge android log
	)
endif()

if(BUILD_TESTING AND TARGET engine::test_main)
	engine_test(host_android_tests
		SOURCES tests/android_bridge_test.cpp
		LIBS host_android_bridge
	)
endif()
