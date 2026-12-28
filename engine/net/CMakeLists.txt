set(_engine_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

set(_engine_net_sources
	protocol.cpp
	loopback.cpp
	input_sync.cpp
	session.cpp
	udp_transport.cpp
)

engine_library(engine_net
	ALIAS engine::net
	HEADER_BASE "${_engine_root}"
	SOURCES ${_engine_net_sources}
	HEADERS
		protocol.hpp
		transport.hpp
		input_sync.hpp
		session.hpp
	PUBLIC_LIBS
		engine::core
	PRIVATE_LIBS
		engine::primitives
		engine::platform_os
		ankerl::unordered_dense
)

if(BUILD_TESTING)
	engine_test(engine_net_tests
		SOURCES
			tests/net_test.cpp
		LIBS
			engine::net
			engine::core
	)
endif()
