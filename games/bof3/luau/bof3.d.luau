--!strict
-- Game-specific Luau 0.751 ambient extensions for BOF3 packs.
-- Loaded alongside sdk/luau/engine.d.luau for scripts under games/bof3/.

export type Bof3Entity = number
export type Bof3NumberList = { number }
export type Bof3StringList = { string }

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

-- Schema 2 data-driven sprite composition types (games/bof3/bridge/ext/sprite_composition.hpp).
export type SpriteComposeOp = "replace" | "attach" | "suppress"
export type SpriteLayer = "behind" | "replace" | "front" | "overlay"
export type SpriteSideMask = "none" | "front" | "back" | "both"
export type SpriteInheritFlag =
    "clut"
    | "hit_flash"
    | "status_tint"
    | "fade"
    | "lighting"
    | "shadow"
export type SpriteInheritFlagList = { SpriteInheritFlag }

export type SpriteAnimationFrame = {
    rel_x: number?,
    rel_y: number?,
    sub_x: number?,
    sub_y: number?,
    u: number?,
    v: number?,
    w: number?,
    h: number?,
    duration_ticks: number?,
    texture_id: number?,
    texture_path: string?,
}
export type SpriteAnimationFrameList = { SpriteAnimationFrame }

export type SpritePartSpec = {
    id: number?,
    op: SpriteComposeOp?,
    layer: SpriteLayer?,
    z_bias: number?,
    side: number?,
    anchor_x: number?,
    anchor_y: number?,
    rel_x: number?,
    rel_y: number?,
    pivot_x: number?,
    pivot_y: number?,
    sub_x: number?,
    sub_y: number?,
    u: number?,
    v: number?,
    w: number,
    h: number,
    tpage: number?,
    clut: number?,
    texture_id: number?,
    texture_path: string?,
    indexed: boolean?,
    flip_aware: boolean?,
    flip_x: boolean?,
    flip_y: boolean?,
    inherit_tpage: boolean?,
    inherit_clut: boolean?,
    inherit: SpriteInheritFlagList?,
    alpha: number?,
    ticks_per_frame: number?,
    phase_offset: number?,
    loop: boolean?,
    frames: SpriteAnimationFrameList?,
    luau_callback: string?,
}
export type SpritePartSpecList = { SpritePartSpec }

export type SpriteRulePredicate = {
    owner_name: number?,
    tpage: number?,
    clut: number?,
    areas: Bof3NumberList?,
    encounters: Bof3NumberList?,
    poses: Bof3NumberList?,
    actions: Bof3NumberList?,
    actor_states: Bof3NumberList?,
}

export type SpriteCompositionRule = {
    id: string,
    schema_version: number?,
    priority: number?,
    enabled: boolean?,
    op: SpriteComposeOp?,
    suppress_parent: boolean?,
    suppress_sides: SpriteSideMask?,
    match: SpriteRulePredicate?,
    parts: SpritePartSpecList?,
    luau_callback: string?,
}
export type SpriteCompositionRuleList = { SpriteCompositionRule }

export type SpritePartAdjustment = {
    visible: boolean?,
    offset_x: number?,
    offset_y: number?,
    alpha: number?,
    frame_index: number?,
    layer: SpriteLayer?,
    z_bias: number?,
}

-- Plane 1 data.raw.* typed prototype categories (all 16 categories in games/bof3/data/prototype_schema.hpp).
export type Bof3PrototypeCategory =
    "item"
    | "weapon"
    | "armor"
    | "accessory"
    | "ability"
    | "enemy"
    | "formation"
    | "boss"
    | "shop"
    | "master"
    | "dragon_gene"
    | "dragon_splice"
    | "character"
    | "area"
    | "dialogue"
    | "sprite_composition"

export type Bof3LootEntry = {
    item_index: number,
    category: number,
    rate: number,
    flags: number,
}

export type Bof3EnemyReactionSpec = {
    condition: number,
    modifier: number,
    mask: number,
    value: number,
    pattern: number,
    skills: Bof3NumberList,
}
export type Bof3EnemyReactionList = { Bof3EnemyReactionSpec }

export type Bof3ShopStockEntry = {
    category: number,
    item_index: number,
}
export type Bof3ShopStockList = { Bof3ShopStockEntry }

export type Bof3MasterMilestone = {
    levels_required: number,
    ability_index: number,
}
export type Bof3MasterMilestoneList = { Bof3MasterMilestone }

export type Bof3LevelGrowthRow = {
    level: number,
    exp_step: number,
    cumulative_exp: number,
    hp: number,
    ap: number,
    power: number,
    defense: number,
    agility: number,
    intelligence: number,
    learned_abilities: Bof3NumberList,
}
export type Bof3LevelGrowthList = { Bof3LevelGrowthRow }

export type Bof3ResistanceOverride = {
    element: number,
    value: number,
}
export type Bof3ResistanceOverrideList = { Bof3ResistanceOverride }

export type Bof3ItemPrototype = {
    type: "item",
    id: string,
    runtime_id: number?,
    retail_index: number?,
    category_code: number?,
    name: string,
    description: string?,
    price: number,
    effect_id: number?,
    flags: number?,
    active: boolean?,
}

export type Bof3WeaponPrototype = {
    type: "weapon",
    id: string,
    runtime_id: number?,
    retail_index: number?,
    name: string,
    description: string?,
    price: number,
    power: number,
    defense: number,
    agility: number,
    intelligence: number,
    elements: number?,
    eligible_mask: number?,
    slot: number?,
    flags: number?,
    effect_id: number?,
    active: boolean?,
}

export type Bof3ArmorPrototype = {
    type: "armor",
    id: string,
    runtime_id: number?,
    retail_index: number?,
    name: string,
    description: string?,
    price: number,
    power: number,
    defense: number,
    agility: number,
    intelligence: number,
    elements: number?,
    eligible_mask: number?,
    slot: number?,
    flags: number?,
    effect_id: number?,
    active: boolean?,
}

export type Bof3AccessoryPrototype = {
    type: "accessory",
    id: string,
    runtime_id: number?,
    retail_index: number?,
    name: string,
    description: string?,
    price: number,
    power: number,
    defense: number,
    agility: number,
    intelligence: number,
    elements: number?,
    eligible_mask: number?,
    slot: number?,
    flags: number?,
    effect_id: number?,
    is_fishing_gear: boolean?,
    active: boolean?,
}

export type Bof3AbilityPrototype = {
    type: "ability",
    id: string,
    runtime_id: number?,
    retail_index: number?,
    name: string,
    description: string?,
    ap_cost: number,
    power: number,
    elements: number?,
    ability_type: number?,
    flags: number?,
    ability_flags: number?,
    active: boolean?,
}

export type Bof3EnemyPrototype = {
    type: "enemy",
    id: string,
    runtime_id: number?,
    retail_index: number?,
    area_path: string?,
    name: string,
    level: number,
    hp: number,
    ap: number,
    power: number,
    defense: number,
    agility: number,
    intelligence: number,
    exp: number,
    zenny: number,
    action_flags: number?,
    decision_pattern: number?,
    special_id: number?,
    is_boss: boolean?,
    drop: Bof3LootEntry?,
    steal: Bof3LootEntry?,
    initial_skills: Bof3NumberList?,
    skills: Bof3NumberList?,
    resistances: Bof3NumberList?,
    reactions: Bof3EnemyReactionList?,
    active: boolean?,
}

export type Bof3FormationPrototype = {
    type: "formation",
    id: string,
    runtime_id: number?,
    area_path: string?,
    encounter_slot: number,
    rate: number,
    enemy_slots: Bof3NumberList,
    active: boolean?,
}

export type Bof3BossPrototype = {
    type: "boss",
    id: string,
    runtime_id: number?,
    enemy_id: string,
    retail_index: number?,
    special_id: number?,
    area_path: string?,
    name: string,
    level: number,
    hp: number,
    ap: number,
    exp: number,
    zenny: number,
    active: boolean?,
}

export type Bof3ShopPrototype = {
    type: "shop",
    id: string,
    runtime_id: number?,
    retail_index: number?,
    stock: Bof3ShopStockList,
    active: boolean?,
}

export type Bof3MasterPrototype = {
    type: "master",
    id: string,
    runtime_id: number?,
    retail_index: number?,
    name: string,
    description: string?,
    hp_mod: number,
    ap_mod: number,
    power_mod: number,
    defense_mod: number,
    agility_mod: number,
    intelligence_mod: number,
    milestones: Bof3MasterMilestoneList?,
    active: boolean?,
}

export type Bof3DragonGenePrototype = {
    type: "dragon_gene",
    id: string,
    runtime_id: number?,
    retail_index: number?,
    name: string,
    description: string?,
    ap_cost: number,
    affinities: Bof3NumberList?,
    bonus_skills: Bof3NumberList?,
    resistance_overrides: Bof3ResistanceOverrideList?,
    active: boolean?,
}

export type Bof3DragonSplicePrototype = {
    type: "dragon_splice",
    id: string,
    runtime_id: number?,
    retail_index: number?,
    name: string,
    is_basic: boolean?,
    hp_mult_tenths: number,
    power_mult_tenths: number,
    defense_mult_tenths: number,
    agility_mult_tenths: number,
    intelligence_mult_tenths: number,
    resistances: Bof3NumberList?,
    skills: Bof3NumberList?,
    recipe_genes: Bof3StringList?,
    active: boolean?,
}

export type Bof3CharacterPrototype = {
    type: "character",
    id: string,
    runtime_id: number?,
    retail_index: number?,
    name: string,
    starting_level: number,
    starting_exp: number,
    hp: number,
    ap: number,
    power: number,
    defense: number,
    agility: number,
    intelligence: number,
    starting_equipment: Bof3NumberList?,
    resistances: Bof3NumberList?,
    starting_skills: Bof3NumberList?,
    growth: Bof3LevelGrowthList?,
    combat_rates: {
        willpower: number,
        surprise_chance: number,
        reprisal_chance: number,
        critical_chance: number,
        evasion: number,
        accuracy: number,
    }?,
    active: boolean?,
}

export type Bof3AreaPrototype = {
    type: "area",
    id: string,
    runtime_id: number?,
    area_index: number,
    emi_path: string?,
    width: number,
    height: number,
    tile_count: number?,
    cell_count: number?,
    encounter_count: number?,
    enemy_count: number?,
    dialogue_count: number?,
    active: boolean?,
}

export type Bof3DialoguePrototype = {
    type: "dialogue",
    id: string,
    runtime_id: number?,
    area_path: string?,
    message_slot: number,
    text: string,
    choices: Bof3StringList?,
    active: boolean?,
}

export type SpriteCompositionPrototype = {
    type: "sprite_composition",
    id: string,
    runtime_id: number?,
    schema_version: number?,
    priority: number?,
    op: SpriteComposeOp?,
    suppress_parent: boolean?,
    suppress_sides: SpriteSideMask?,
    areas: Bof3NumberList?,
    encounters: Bof3NumberList?,
    poses: Bof3NumberList?,
    part_count: number?,
    parts: SpritePartSpecList?,
    luau_callback: string?,
    active: boolean?,
}

export type Bof3ItemMap = { [string]: Bof3ItemPrototype? }
export type Bof3WeaponMap = { [string]: Bof3WeaponPrototype? }
export type Bof3ArmorMap = { [string]: Bof3ArmorPrototype? }
export type Bof3AccessoryMap = { [string]: Bof3AccessoryPrototype? }
export type Bof3AbilityMap = { [string]: Bof3AbilityPrototype? }
export type Bof3EnemyMap = { [string]: Bof3EnemyPrototype? }
export type Bof3FormationMap = { [string]: Bof3FormationPrototype? }
export type Bof3BossMap = { [string]: Bof3BossPrototype? }
export type Bof3ShopMap = { [string]: Bof3ShopPrototype? }
export type Bof3MasterMap = { [string]: Bof3MasterPrototype? }
export type Bof3DragonGeneMap = { [string]: Bof3DragonGenePrototype? }
export type Bof3DragonSpliceMap = { [string]: Bof3DragonSplicePrototype? }
export type Bof3CharacterMap = { [string]: Bof3CharacterPrototype? }
export type Bof3AreaMap = { [string]: Bof3AreaPrototype? }
export type Bof3DialogueMap = { [string]: Bof3DialoguePrototype? }
export type Bof3SpriteCompositionMap = { [string]: SpriteCompositionPrototype? }

export type Bof3DataRaw = {
    read item: Bof3ItemMap,
    read weapon: Bof3WeaponMap,
    read armor: Bof3ArmorMap,
    read accessory: Bof3AccessoryMap,
    read ability: Bof3AbilityMap,
    read enemy: Bof3EnemyMap,
    read formation: Bof3FormationMap,
    read boss: Bof3BossMap,
    read shop: Bof3ShopMap,
    read master: Bof3MasterMap,
    read dragon_gene: Bof3DragonGeneMap,
    read dragon_splice: Bof3DragonSpliceMap,
    read character: Bof3CharacterMap,
    read area: Bof3AreaMap,
    read dialogue: Bof3DialogueMap,
    read sprite_composition: Bof3SpriteCompositionMap,
}

export type Bof3GameExtensions = {
    zenny: () -> number,
    add_zenny: (delta: number) -> number,
    unlock_gene: (geneId: string, entity: Bof3Entity?) -> boolean,
    enroll_master: (masterId: string, entity: Bof3Entity?) -> boolean,
    get_limit: (key: string, fallback: number?) -> number,
    set_limit: (key: string, value: number) -> boolean,
    set_enemy_scale: (
        enemyId: number,
        hpMult: number?,
        powerMult: number?,
        defenseMult: number?,
        expMult: number?,
        zennyMult: number?
    ) -> boolean,
    queue_enemy_spawn: (enemyId: number, slot: number?, x: number?, y: number?) -> number,
    clear_enemy_scales: () -> boolean,
    hook_count: () -> number,
}

declare bof3_game: Bof3GameExtensions
