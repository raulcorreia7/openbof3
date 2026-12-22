--!strict
-- Area 024 (Dauna Mine) declared purely through strict custom area prototypes.

type Area024Record =
    CustomAreaPrototype
    | CustomAreaRegionPrototype
    | CustomAreaEntityPrototype
    | CustomAreaTriggerPrototype

type Area024RecordList = { Area024Record }

local records: Area024RecordList = {
    {
        type = "custom_area",
        id = "area024",
        name = "Dauna Mine",
        width = 24,
        height = 18,
        spawn_x = 3,
        spawn_y = 9,
        wall_border = true,
        safe_zone = false,
        bgm_area = "area024",
        bgm_track = 0,
    },
    {
        type = "custom_area_region",
        id = "area024_entry_tunnel",
        area = "area024",
        order = 1,
        x = 1,
        y = 7,
        w = 8,
        h = 5,
        height = 0,
    },
    {
        type = "custom_area_region",
        id = "area024_boss_cavern",
        area = "area024",
        order = 2,
        x = 12,
        y = 3,
        w = 10,
        h = 12,
        height = 1,
        ramp_dir = "east",
        height_start = 0,
        height_end = 1,
    },
    {
        type = "custom_area_entity",
        id = "area024_miner_guide",
        area = "area024",
        kind = "npc",
        x = 5,
        y = 8,
        label = "Mine Foreman",
        dialogue = "The deeper shaft trembles. Watch for the guardian.",
        pace = false,
    },
    {
        type = "custom_area_entity",
        id = "area024_guardian_spawner",
        area = "area024",
        kind = "spawner",
        x = 17,
        y = 9,
        label = "Mine Guardian",
        spawner_mode = "boss",
        control_event = "boss.spawn.boss001",
        control_payload = 1,
    },
    {
        type = "custom_area_trigger",
        id = "area024_exit_trigger",
        area = "area024",
        x = 1,
        y = 8,
        w = 1,
        h = 3,
        once = false,
        banner = "Returning to Cedar Woods",
        warp_area = "area001",
        warp_x = 12,
        warp_y = 6,
    },
}

data.extend(records)
