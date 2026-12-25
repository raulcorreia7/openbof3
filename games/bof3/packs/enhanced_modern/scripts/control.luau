--!strict
-- Optional Enhanced Modern Rules Pack runtime hooks:
--   1. -10% enemy scaling & WorldTier pressure on battle.enemy_stat
--   2. -10% party hazard mitigation on battle.hazard_damage
--   3. 2RN True Hit smoothing on battle.hit
--   4. Pity accumulator boost on battle.drop_pity
--   5. Per-turn HP/AP regeneration on battle.turn_regen

local ENEMY_BASE_SCALING_FACTOR: number = 0.90
local WORLD_TIER_PER_STEP_MUL: number = 1.10
local HAZARD_MITIGATION_FACTOR: number = 0.90
local DEFAULT_PITY_CEILING: number = 20
local DEFAULT_TURN_REGEN_PCT: number = 2

local function clamp_number(v: number, lo: number, hi: number): number
    if v < lo then
        return lo
    end
    if v > hi then
        return hi
    end
    return v
end

-- Exact 2RN True Hit curve: P(avg(U1, U2) < p) in [0, 100].
local function eval_true_hit_2rn(pct: number): number
    local clamped: number = clamp_number(pct, 0, 100)
    if clamped <= 50 then
        return (clamped * (2 * clamped + 1)) / 100
    end
    local inv: number = 100 - clamped
    return 100 - ((inv * (2 * inv - 1)) / 100)
end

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

local function on_hit_2rn(val: number, cancelled: boolean): (number, boolean)
    if cancelled then
        return val, cancelled
    end
    return eval_true_hit_2rn(val), cancelled
end

local function on_drop_pity(val: number, cancelled: boolean): (number, boolean)
    if cancelled then
        return val, cancelled
    end
    local misses: number = rules.param("misses") or 0
    local ceiling: number = rules.param("ceiling") or DEFAULT_PITY_CEILING
    if ceiling <= 0 then
        return val, cancelled
    end
    if misses + 1 >= ceiling then
        return 100, cancelled
    end
    local bonus: number = (misses * 100) / ceiling
    return clamp_number(val + bonus, 0, 100), cancelled
end

local function on_turn_regen(val: number, cancelled: boolean): (number, boolean)
    if cancelled then
        return val, cancelled
    end
    local max_pool: number = rules.param("max_pool") or 0
    local regen_pct: number = rules.param("regen_pct") or DEFAULT_TURN_REGEN_PCT
    if max_pool <= 0 or regen_pct == 0 then
        return val, cancelled
    end
    local delta: number = math.floor(((max_pool * regen_pct) / 100) + 0.5)
    return val + delta, cancelled
end

rules.add("battle.enemy_stat", "enhanced_modern_enemy_scaling", "resolve", 10, on_enemy_stat)
rules.add("battle.hazard_damage", "enhanced_modern_hazard_mitigation", "resolve", 10, on_hazard_damage)
rules.add("battle.hit", "enhanced_modern_2rn_hit", "resolve", 10, on_hit_2rn)
rules.add("battle.drop_pity", "enhanced_modern_drop_pity", "resolve", 10, on_drop_pity)
rules.add("battle.turn_regen", "enhanced_modern_turn_regen", "resolve", 10, on_turn_regen)
