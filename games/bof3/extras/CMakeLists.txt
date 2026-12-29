# Non-original-game BOF3 extras: scaling runtime, enhanced settings, achievements,
# StudioHd FDN reverb, Dev Room map/roster, and extra HUD overlay planning.
# Zero dependency on bof3_systems, bof3_story, or bof3_render.
engine_library(bof3_extras
	ALIAS bof3::extras
	SOURCES
		achievements.cpp
		dev_room_map.cpp
		dev_room_roster.cpp
		field_light_zones.cpp
		hud_overlays.cpp
		scaling_runtime.cpp
		spell_vfx_catalog.cpp
		studio_hd_reverb.cpp
	HEADERS
		achievements.hpp
		dev_room.hpp
		enhanced_settings.hpp
		field_light_zones.hpp
		gameplay_fixes.hpp
		hud_overlays.hpp
		scaling_runtime.hpp
		spell_vfx_catalog.hpp
		studio_hd_reverb.hpp
	PUBLIC_LIBS
		bof3::schema
		engine::core
		engine::scaling
	PRIVATE_LIBS
		engine::scaling_toml
)

if(BUILD_TESTING AND TARGET engine::test_main)
	engine_test(bof3_extras_tests
		SOURCES tests/extras_test.cpp
		LIBS bof3::extras
	)
endif()
