--!strict
-- 1:1 retail base rules prototype: zero baked-in -10% scaling, zero WorldTier,
-- zero 2RN smoothing, zero pity timers, and zero turn regen.

local retail_base: Bof3BaseRulesPrototype = {
    type = "bof3_rules",
    id = "retail_base",
    enemy_scaling_pct = 0,
    world_tier = 0,
    true_hit_2rn = false,
    pity_enabled = false,
    turn_regen_pct = 0,
    hazard_mitigation_pct = 0,
}

data.extend({ retail_base })
