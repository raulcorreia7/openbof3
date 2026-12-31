--!strict
-- Orthogonal per-turn HP/AP regeneration pack for battle.turn_regen.

local DEFAULT_TURN_REGEN_PCT: number = 2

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

rules.add("battle.turn_regen", "turn_regen_recovery", "resolve", 10, on_turn_regen)
