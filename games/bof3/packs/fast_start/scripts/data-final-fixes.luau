--!strict
-- Stage 1c: compute all four additive escape bonuses for second attempt × low HP.

type EscapeFormula = {
    type: "combat_formula",
    id: "escape",
    first_attempt: number,
    second_attempt: number,
    first_attempt_low_hp: number,
    second_attempt_low_hp: number,
}

local FIRST_ATTEMPT_BONUS: number = 1
local SECOND_ATTEMPT_BONUS: number = 12
local LOW_HP_BONUS: number = 4

local function escape_bonus(second_attempt: boolean, low_hp: boolean): number
    local bonus: number = if second_attempt then SECOND_ATTEMPT_BONUS else FIRST_ATTEMPT_BONUS
    if low_hp then
        bonus += LOW_HP_BONUS
    end
    return bonus
end

local escape: EscapeFormula = {
    type = "combat_formula",
    id = "escape",
    first_attempt = escape_bonus(false, false),
    second_attempt = escape_bonus(true, false),
    first_attempt_low_hp = escape_bonus(false, true),
    second_attempt_low_hp = escape_bonus(true, true),
}

data.extend({ escape })
