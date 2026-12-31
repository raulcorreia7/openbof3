--!strict
-- Orthogonal World Tier enemy scaling and party hazard mitigation pack.

local ENEMY_BASE_SCALING_FACTOR: number = 0.90
local WORLD_TIER_PER_STEP_MUL: number = 1.10
local HAZARD_MITIGATION_FACTOR: number = 0.90

local function on_enemy_stat(val: number, cancelled: boolean): (number, boolean)
    if cancelled then
        return val, cancelled
    end
    local tier: number = rules.param("world_tier") or 0
    local scaled: number = val * ENEMY_BASE_SCALING_FACTOR
    if tier > 0 then
        scaled = scaled * (WORLD_TIER_PER_STEP_MUL ^ tier)
    end
    return math.max(1, math.floor(scaled + 0.5)), cancelled
end

local function on_hazard_damage(val: number, cancelled: boolean): (number, boolean)
    if cancelled then
        return val, cancelled
    end
    local is_party: number = rules.param("favored_party") or 1
    if is_party > 0 then
        return math.max(1, math.floor((val * HAZARD_MITIGATION_FACTOR) + 0.5)), cancelled
    end
    return val, cancelled
end

rules.add("battle.enemy_stat", "world_tier_enemy_scaling", "resolve", 10, on_enemy_stat)
rules.add("battle.hazard_damage", "world_tier_hazard_mitigation", "resolve", 10, on_hazard_damage)
