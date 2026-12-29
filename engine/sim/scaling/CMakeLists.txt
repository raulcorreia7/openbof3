set(_engine_root "${CMAKE_CURRENT_SOURCE_DIR}/../../..")

engine_library(engine_scaling
	ALIAS engine::scaling
	HEADER_BASE "${_engine_root}"
	SOURCES
		formulas_progression.cpp
		formulas_modifiers.cpp
		formulas_combat.cpp
		formulas_enemy.cpp
		difficulty.cpp
		director.cpp
	HEADERS
		constants.hpp
		plan.hpp
		config.hpp
		director.hpp
		formulas.hpp
	PUBLIC_LIBS
		engine::scalars
)

engine_library(engine_scaling_toml
	ALIAS engine::scaling_toml
	HEADER_BASE "${_engine_root}"
	SOURCES
		toml_codec.cpp
	HEADERS
		toml_codec.hpp
	PUBLIC_LIBS
		engine::scaling
	PRIVATE_LIBS
		engine::text_codecs
)

if(BUILD_TESTING)
	engine_test(engine_scaling_tests
		SOURCES tests/scaling_test.cpp
		LIBS engine::scaling_toml engine::scaling
	)
endif()
