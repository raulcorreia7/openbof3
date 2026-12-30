--!strict
-- Game-specific Luau 0.750 ambient extensions for BOF3 packs.
-- Loaded alongside sdk/luau/engine.d.luau for scripts under games/bof3/.

export type Bof3Entity = number

export type Bof3PipelineId =
    "bof3.stat_clamp_hp"
    | "bof3.stat_clamp_pwr"
    | "bof3.stat_clamp_level"
    | "bof3.party_limit"
    | "bof3.gear_slot_limit"
    | "bof3.stack_limit"
    | "bof3.zenny_limit"
    | "bof3.village_food_limit"
    | "bof3.village_fairy_limit"
    | "bof3.damage_limit"
    | "battle.damage"
    | "battle.hit"
    | "battle.crit"
    | "battle.turn_speed"
    | "battle.ex_turn"
    | "battle.escape"
    | "battle.exp"
    | "battle.zenny"
    | "battle.enemy_stat"
    | "battle.hazard_damage"
    | "battle.turn_regen"
    | "battle.drop_pity"
    | "character.stat"
    | "master.level_threshold"
    | "master.stat_delta"
    | "dragon.ap_drain"
    | "dragon.stat_mult"
    | "field.encounter_rate"
    | "shop.buy_price"
    | "shop.sell_price"

export type Bof3BaseRulesPrototype = {
    type: "bof3_rules",
    id: "retail_base",
    enemy_scaling_pct: number,
    world_tier: number,
    true_hit_2rn: boolean,
    pity_enabled: boolean,
    turn_regen_pct: number,
    hazard_mitigation_pct: number,
}

export type Bof3EnhancedModernPrototype = {
    type: "bof3_rules",
    id: "enhanced_modern",
    enemy_scaling_pct: number,
    world_tier: number,
    true_hit_2rn: boolean,
    pity_ceiling: number,
    turn_regen_pct: number,
    hazard_mitigation_pct: number,
}

export type Bof3GameExtensions = {
    zenny: () -> number,
    add_zenny: (delta: number) -> number,
    unlock_gene: (geneId: string, entity: Bof3Entity?) -> boolean,
    enroll_master: (masterId: string, entity: Bof3Entity?) -> boolean,
}

declare bof3_game: Bof3GameExtensions
