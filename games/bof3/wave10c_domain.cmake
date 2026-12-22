# Wave 10C clean-room domain headers (scenario and battle).
target_sources(bof3_gameplay PUBLIC
	FILE_SET HEADERS
	BASE_DIRS include
	FILES
		include/bof3/domain/scenario/runtime.hpp
		include/bof3/domain/scenario/chapter_stub.hpp
		include/bof3/domain/scenario/manor_fights.hpp
		include/bof3/domain/scenario/manor_infiltration.hpp
		include/bof3/domain/scenario/manor_roof.hpp
		include/bof3/domain/scenario/manor_courtyard.hpp
		include/bof3/domain/scenario/cedar_woods_house.hpp
		include/bof3/domain/scenario/rooftop_confrontation.hpp
		include/bof3/domain/scenario/bunyan_raid.hpp
		include/bof3/domain/scenario/mcneil_approach.hpp
		include/bof3/domain/scenario/wyndia_lower.hpp
		include/bof3/domain/scenario/wyndia_castle.hpp
		include/bof3/domain/scenario/arena_entry.hpp
		include/bof3/domain/scenario/garr_match.hpp
		include/bof3/domain/scenario/emitai_match.hpp
		include/bof3/domain/scenario/fairy_dolphin.hpp
		include/bof3/domain/scenario/gisshan_camp.hpp
		include/bof3/domain/scenario/shisu_voyage.hpp
		include/bof3/domain/scenario/parch_shisu.hpp
		include/bof3/domain/scenario/ogre_road.hpp
		include/bof3/domain/scenario/mine_dragon.hpp
		include/bof3/domain/scenario/momo_tower.hpp
		include/bof3/domain/scenario/dragnier_surface.hpp
		include/bof3/domain/scenario/desert_lift.hpp
		include/bof3/domain/scenario/desert_oasis.hpp
		include/bof3/domain/battle/levelup_formats.hpp
		include/bof3/domain/battle/command_grid_icon.hpp
		include/bof3/domain/battle/enemy_initializer.hpp
		include/bof3/domain/battle/examine_command.hpp
		include/bof3/domain/battle/attack_command.hpp
		include/bof3/domain/battle/effect_slots.hpp
)
