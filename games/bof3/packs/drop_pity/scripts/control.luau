--!strict
-- Orthogonal drop-rate pity accumulator pack for battle.drop_pity.

local DEFAULT_PITY_CEILING: number = 20

local function clamp_number(v: number, lo: number, hi: number): number
    if v < lo then
        return lo
    end
    if v > hi then
        return hi
    end
    return v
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

rules.add("battle.drop_pity", "drop_pity_accumulator", "resolve", 10, on_drop_pity)
