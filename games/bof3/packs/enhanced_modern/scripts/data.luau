--!strict
-- Optional Enhanced Modern Rules Pack:
-- Moves -10% hazard/enemy scaling, WorldTier, 2RN True Hit, drop pity, and turn regen
-- cleanly out of native C++ into an opt-in Luau mod pack.

local enhanced_modern: Bof3EnhancedModernPrototype = {
    type = "bof3_rules",
    id = "enhanced_modern",
    enemy_scaling_pct = -10,
    world_tier = 1,
    true_hit_2rn = true,
    pity_ceiling = 20,
    turn_regen_pct = 2,
    hazard_mitigation_pct = 10,
}

data.extend({ enhanced_modern })
