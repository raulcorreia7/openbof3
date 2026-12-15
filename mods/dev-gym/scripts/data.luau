--!strict
-- OpenBOF3 Opt-In Dev Sandbox Area ('dev-gym', qasmoke-style testing room).
-- Reuses retail disc tile atlases (area002) and authentic retail sprites — zero synthetic placeholders.

type GymPartyMemberPrototype = {
    type: "party_member",
    id: string,
    level: number,
}

type DevGymRecord =
    CustomAreaPrototype
    | CustomAreaRegionPrototype
    | CustomAreaEntityPrototype
    | CustomAreaTriggerPrototype
    | GymPartyMemberPrototype

type DevGymRecordList = { DevGymRecord }

local records: DevGymRecordList = {
    -- Core custom playable area definition (32 x 28 tiles).
    {
        type = "custom_area",
        id = "dev-gym",
        name = "Dev Sandbox Gym",
        atlas_source = "area002",
        width = 32,
        height = 28,
        spawn_x = 16.5,
        spawn_y = 14.5,
        wall_border = true,
        safe_zone = true,
        all_items_shop = true,
        guaranteed_escape = true,
        unlock_sandbox_kit = true,
        bgm_area = "area000",
        floor_tile_x = 38,
        floor_tile_y = 28,
        floor_alt_tile_x = 38,
        floor_alt_tile_y = 29,
    },

    -- =========================================================================
    -- WEST WING: Height Steps, High Terrace, 0x70 One-Way Ledge & 0xB3 Ladder
    -- =========================================================================

    -- High terrace platform (elevation 0.75 = 12 corner units, 3D cliff walls auto-generated).
    {
        type = "custom_area_region",
        id = "dev-gym.terrace",
        area = "dev-gym",
        order = 10,
        x = 3,
        y = 10,
        w = 4,
        h = 6,
        cell_code = 0x00,
        height = 0.75,
        tile_x = 38,
        tile_y = 28,
    },

    -- Walkable 5-step staircase approaching terrace from the south (each rise == 0.125 <= kMaxStepRiseTiles).
    {
        type = "custom_area_region",
        id = "dev-gym.step_1",
        area = "dev-gym",
        order = 11,
        x = 3,
        y = 20,
        w = 2,
        h = 1,
        cell_code = 0x00,
        height = 0.125,
    },
    {
        type = "custom_area_region",
        id = "dev-gym.step_2",
        area = "dev-gym",
        order = 12,
        x = 3,
        y = 19,
        w = 2,
        h = 1,
        cell_code = 0x00,
        height = 0.25,
    },
    {
        type = "custom_area_region",
        id = "dev-gym.step_3",
        area = "dev-gym",
        order = 13,
        x = 3,
        y = 18,
        w = 2,
        h = 1,
        cell_code = 0x00,
        height = 0.375,
    },
    {
        type = "custom_area_region",
        id = "dev-gym.step_4",
        area = "dev-gym",
        order = 14,
        x = 3,
        y = 17,
        w = 2,
        h = 1,
        cell_code = 0x00,
        height = 0.50,
    },
    {
        type = "custom_area_region",
        id = "dev-gym.step_5",
        area = "dev-gym",
        order = 15,
        x = 3,
        y = 16,
        w = 2,
        h = 1,
        cell_code = 0x00,
        height = 0.625,
    },

    -- One-way 0x70 jump-down ledge on the north edge of the terrace:
    -- Stepping North (y=10 -> y=9) drops from 0.75 to 0.0; stepping South back up is blocked.
    {
        type = "custom_area_region",
        id = "dev-gym.ledge_upper",
        area = "dev-gym",
        order = 20,
        x = 4,
        y = 10,
        w = 2,
        h = 1,
        cell_code = 0x70,
        height = 0.75,
    },
    {
        type = "custom_area_region",
        id = "dev-gym.ledge_lower",
        area = "dev-gym",
        order = 21,
        x = 4,
        y = 9,
        w = 2,
        h = 1,
        cell_code = 0x70,
        height = 0.0,
    },

    -- Climbable 0xB3 directional ladder on the east face of the terrace:
    -- Connects lower floor (x=8, height=0.0) and upper terrace (x=6, height=0.75).
    {
        type = "custom_area_region",
        id = "dev-gym.ladder_east",
        area = "dev-gym",
        order = 30,
        x = 7,
        y = 12,
        w = 1,
        h = 2,
        cell_code = 0xB3,
        height = 0.375,
    },

    -- Spatial trigger on the High Terrace (fires Stage 2 Luau event & HUD notice).
    {
        type = "custom_area_trigger",
        id = "dev-gym.trig_terrace",
        area = "dev-gym",
        x = 4.0,
        y = 11.0,
        w = 2.0,
        h = 2.0,
        once = false,
        banner = "High Terrace: 0x70 Ledge North / 0xB3 Ladder East / Steps South",
        event = "dev_gym.terrace_entered",
        payload = 1,
    },

    -- =========================================================================
    -- EAST WING: Party & 18 Genes, Battle & Boss Spawners, Shop/Inn/Master/Ink
    -- =========================================================================

    {
        type = "custom_area_entity",
        id = "dev-gym.chest_zenny",
        area = "dev-gym",
        kind = "chest",
        x = 19.5,
        y = 14.5,
        label = "Sandbox Chest (5000 Z)",
        value = 5000,
        sprite_area = "area103",
        sprite_kind = "chest",
    },
    {
        type = "custom_area_entity",
        id = "dev-gym.station_party",
        area = "dev-gym",
        kind = "party_station",
        x = 21.5,
        y = 12.5,
        label = "Party & 18 Dragon Genes",
        character_sprite = 0,
        control_event = "dev_gym.station_used",
        control_payload = 1,
    },
    {
        type = "custom_area_entity",
        id = "dev-gym.spawner_battle",
        area = "dev-gym",
        kind = "battle_spawner",
        x = 24.5,
        y = 12.5,
        label = "Battle Spawner (Enemies)",
        spawner_mode = "enemy_picker",
        character_sprite = 2,
        control_event = "dev_gym.station_used",
        control_payload = 2,
    },
    {
        type = "custom_area_entity",
        id = "dev-gym.spawner_wildcard_boss",
        area = "dev-gym",
        kind = "boss_spawner",
        x = 27.5,
        y = 12.5,
        label = "Wildcard Boss Spawner",
        spawner_mode = "wildcard_boss",
        character_sprite = 4,
        control_event = "dev_gym.station_used",
        control_payload = 3,
    },
    {
        type = "custom_area_entity",
        id = "dev-gym.spawner_chapter_boss",
        area = "dev-gym",
        kind = "boss_spawner",
        x = 27.5,
        y = 15.5,
        label = "Chapter Boss Roster",
        spawner_mode = "boss_picker",
        character_sprite = 5,
        control_event = "dev_gym.station_used",
        control_payload = 4,
    },
    {
        type = "custom_area_entity",
        id = "dev-gym.station_shop",
        area = "dev-gym",
        kind = "shop",
        x = 21.5,
        y = 16.5,
        label = "All-Items Shop",
        sprite_area = "area000",
        sprite_kind = "shop",
        pace = true,
    },
    {
        type = "custom_area_entity",
        id = "dev-gym.station_inn",
        area = "dev-gym",
        kind = "inn",
        x = 24.5,
        y = 16.5,
        label = "Inn Station",
        sprite_area = "area000",
        sprite_kind = "inn",
    },
    {
        type = "custom_area_entity",
        id = "dev-gym.station_master",
        area = "dev-gym",
        kind = "master",
        x = 21.5,
        y = 19.5,
        label = "Master Apprenticeship",
        character_sprite = 1,
    },
    {
        type = "custom_area_entity",
        id = "dev-gym.station_skill_ink",
        area = "dev-gym",
        kind = "skills",
        x = 24.5,
        y = 19.5,
        label = "Skill-Ink Station",
        character_sprite = 3,
    },
    {
        type = "custom_area_entity",
        id = "dev-gym.station_camp",
        area = "dev-gym",
        kind = "camp",
        x = 27.5,
        y = 19.5,
        label = "Campfire Station",
        character_sprite = 6,
    },

    -- =========================================================================
    -- CENTER-NORTH ALLEY: Field Personal-Action Practice Targets
    -- =========================================================================

    {
        type = "custom_area_entity",
        id = "dev-gym.target_bush",
        area = "dev-gym",
        kind = "target",
        target_kind = "bush",
        x = 11.5,
        y = 9.5,
    },
    {
        type = "custom_area_entity",
        id = "dev-gym.target_tree",
        area = "dev-gym",
        kind = "target",
        target_kind = "tree",
        x = 14.5,
        y = 9.5,
    },
    {
        type = "custom_area_entity",
        id = "dev-gym.target_rock",
        area = "dev-gym",
        kind = "target",
        target_kind = "heavy_rock",
        x = 17.5,
        y = 9.5,
    },
    {
        type = "custom_area_entity",
        id = "dev-gym.target_lock",
        area = "dev-gym",
        kind = "target",
        target_kind = "locked_door",
        x = 20.5,
        y = 9.5,
    },
    {
        type = "custom_area_entity",
        id = "dev-gym.target_wall",
        area = "dev-gym",
        kind = "target",
        target_kind = "cracked_wall",
        x = 23.5,
        y = 9.5,
    },
    {
        type = "custom_area_entity",
        id = "dev-gym.target_switch",
        area = "dev-gym",
        kind = "target",
        target_kind = "switch",
        x = 26.5,
        y = 9.5,
    },

    -- =========================================================================
    -- SOUTH WING: Side-Activity Portals (Fishing, Fairy Village, Shisu, Desert, Casino, Well)
    -- =========================================================================

    {
        type = "custom_area_entity",
        id = "dev-gym.act_fishing",
        area = "dev-gym",
        kind = "activity_portal",
        target_activity = "fishing",
        x = 11.5,
        y = 24.5,
        label = "Fishing",
    },
    {
        type = "custom_area_entity",
        id = "dev-gym.act_fairy_village",
        area = "dev-gym",
        kind = "activity_portal",
        target_activity = "fairy_village",
        x = 14.5,
        y = 24.5,
        label = "Fairy Village",
    },
    {
        type = "custom_area_entity",
        id = "dev-gym.act_shisu",
        area = "dev-gym",
        kind = "activity_portal",
        target_activity = "shisu",
        x = 17.5,
        y = 24.5,
        label = "Shisu",
    },
    {
        type = "custom_area_entity",
        id = "dev-gym.act_desert",
        area = "dev-gym",
        kind = "activity_portal",
        target_activity = "desert",
        x = 20.5,
        y = 24.5,
        label = "Desert",
    },
    {
        type = "custom_area_entity",
        id = "dev-gym.act_casino",
        area = "dev-gym",
        kind = "activity_portal",
        target_activity = "casino",
        x = 23.5,
        y = 24.5,
        label = "Casino",
    },
    {
        type = "custom_area_entity",
        id = "dev-gym.act_well",
        area = "dev-gym",
        kind = "activity_portal",
        target_activity = "well",
        x = 26.5,
        y = 24.5,
        label = "Vinegar Well",
    },

    -- =========================================================================
    -- NORTH WING: Retail Area Portals & Chapter Portals (SCENA00..SCENA19)
    -- =========================================================================

    {
        type = "custom_area_entity",
        id = "dev-gym.portal_dauna",
        area = "dev-gym",
        kind = "portal",
        target_area = "area004",
        target_x = 59.0,
        target_y = 5.0,
        x = 13.5,
        y = 7.0,
        label = "Portal: area004",
    },
    {
        type = "custom_area_entity",
        id = "dev-gym.portal_area000",
        area = "dev-gym",
        kind = "portal",
        target_area = "area000",
        x = 16.5,
        y = 7.0,
        label = "Portal: area000",
    },
    {
        type = "custom_area_entity",
        id = "dev-gym.portal_mt_glaus",
        area = "dev-gym",
        kind = "portal",
        target_area = "area023",
        x = 19.5,
        y = 7.0,
        label = "Portal: area023",
    },
}

-- Generate all 20 Chapter Portals (SCENA00..SCENA19) in two clean rows along the north gallery.
for ch = 0, 19 do
    local col: number = ch % 10
    local row: number = if ch < 10 then 0 else 1
    local tag: string = string.format("SCENA%02d", ch)
    local portal: CustomAreaEntityPrototype = {
        type = "custom_area_entity",
        id = string.format("dev-gym.ch_%02d", ch),
        area = "dev-gym",
        kind = "chapter_portal",
        target_chapter = ch,
        x = 3.5 + col * 2.7,
        y = 2.0 + row * 2.5,
        label = tag,
    }
    table.insert(records, portal)
end

-- Level all 7 sandbox party slots to 40 using authentic retail growth curves so chapter bosses & Dragon Genes are immediately playable.
for slot = 1, 7 do
    local member: GymPartyMemberPrototype = {
        type = "party_member",
        id = string.format("gym_slot_%d", slot),
        level = 40,
    }
    table.insert(records, member)
end

data.extend(records)
