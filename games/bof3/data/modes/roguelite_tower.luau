--!strict
-- Endless Roguelite Tower mode supporting 8-member parties and 16-enemy swarm floors.

type GameModeRecord = {
    type: "game_mode",
    id: string,
    display_name: string,
    max_active_party: number,
    max_enemies_per_wave: number,
    scaling_curve: string,
    allow_unique_loot: boolean,
    allow_affixes: boolean,
}

type TowerFloorRuleRecord = {
    type: "tower_floor_rule",
    id: string,
    mode: string,
    start_floor: number,
    enemy_count: number,
    affix_budget: number,
    level_scale_exp: number,
}

type RogueliteRecord = GameModeRecord | TowerFloorRuleRecord
type RogueliteRecordList = { RogueliteRecord }

local records: RogueliteRecordList = {
    {
        type = "game_mode",
        id = "roguelite_tower",
        display_name = "Endless Chrysm Tower",
        max_active_party = 8,
        max_enemies_per_wave = 16,
        scaling_curve = "surge",
        allow_unique_loot = true,
        allow_affixes = true,
    },
    {
        type = "tower_floor_rule",
        id = "tower_tier_early",
        mode = "roguelite_tower",
        start_floor = 1,
        enemy_count = 6,
        affix_budget = 1,
        level_scale_exp = 1.05,
    },
    {
        type = "tower_floor_rule",
        id = "tower_tier_mid",
        mode = "roguelite_tower",
        start_floor = 10,
        enemy_count = 12,
        affix_budget = 2,
        level_scale_exp = 1.25,
    },
    {
        type = "tower_floor_rule",
        id = "tower_tier_swarm",
        mode = "roguelite_tower",
        start_floor = 25,
        enemy_count = 16,
        affix_budget = 4,
        level_scale_exp = 1.45,
    },
}

data.extend(records)
