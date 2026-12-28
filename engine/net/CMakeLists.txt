set(_engine_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

set(_engine_net_sources
	protocol.cpp
	loopback.cpp
	input_sync.cpp
	session.cpp
)

if(EMSCRIPTEN)
	list(APPEND _engine_net_sources udp_stub.cpp)
elseif(WIN32)
	list(APPEND _engine_net_sources udp_win32.cpp)
elseif(UNIX)
	list(APPEND _engine_net_sources udp_posix.cpp)
else()
	list(APPEND _engine_net_sources udp_stub.cpp)
endif()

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
		ankerl::unordered_dense
)

if(WIN32)
	target_link_libraries(engine_net PRIVATE ws2_32)
endif()

if(BUILD_TESTING)
	engine_test(engine_net_tests
		SOURCES
			tests/net_test.cpp
		LIBS
			engine::net
			engine::core
	)
endif()
