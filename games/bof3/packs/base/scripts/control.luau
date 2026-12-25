--!strict
-- 1:1 retail base control stage: identity pass-through on modern-only hooks.

local function identity_rule(val: number, cancelled: boolean): (number, boolean)
    return val, cancelled
end

rules.add("battle.enemy_stat", "base_retail_enemy_stat", "resolve", 0, identity_rule)
rules.add("battle.hazard_damage", "base_retail_hazard_damage", "resolve", 0, identity_rule)
rules.add("battle.hit", "base_retail_hit_1rn", "resolve", 0, identity_rule)
rules.add("battle.drop_pity", "base_retail_no_pity", "resolve", 0, identity_rule)
rules.add("battle.turn_regen", "base_retail_no_regen", "resolve", 0, identity_rule)
