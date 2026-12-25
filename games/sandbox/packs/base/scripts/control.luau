--!strict
-- Stage 2 control rules for the standalone sandbox total conversion.

local function clamp_speed(val: number, cancelled: boolean): (number, boolean)
    if val < 0.05 then
        return 0.05, cancelled
    end
    if val > 2.5 then
        return 2.5, cancelled
    end
    return val, cancelled
end

local function combo_bonus(val: number, cancelled: boolean): (number, boolean)
    if cancelled then
        return val, true
    end
    return val + 5, false
end

rules.add("sandbox.player_speed", "sandbox_base_speed_clamp", "resolve", 0, clamp_speed)
rules.add("sandbox.orb_score", "sandbox_base_combo_bonus", "after", 10, combo_bonus)
