--!strict
-- Orthogonal 2RN True Hit smoothing pack for battle.hit.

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

local function on_hit_2rn(val: number, cancelled: boolean): (number, boolean)
    if cancelled then
        return val, cancelled
    end
    return eval_true_hit_2rn(val), cancelled
end

rules.add("battle.hit", "true_hit_2rn_curve", "resolve", 10, on_hit_2rn)
