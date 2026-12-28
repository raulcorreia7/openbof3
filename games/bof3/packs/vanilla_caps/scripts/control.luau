--!strict
-- Opt-in Classic Retail Caps Compatibility Pack.
-- Enforces classic console caps ONLY when this mod pack is enabled:
--   Level <= 99, HP/AP/Stats <= 999, Damage in [-9999, 9999], Zenny <= 9,999,999,
--   active party <= 3, battle enemies <= 8, gear slots <= 6, stack <= 99,
--   village food <= 99, village fairies <= 60.

local MAX_LEVEL: number = 99
local MAX_HP_AP_STAT: number = 999
local MAX_DAMAGE: number = 9999
local MAX_ZENNY: number = 9999999
local MAX_PARTY: number = 3
local MAX_BATTLE_ENEMIES: number = 8
local MAX_GEAR_SLOTS: number = 6
local MAX_STACK: number = 99
local MAX_VILLAGE_FOOD: number = 99
local MAX_VILLAGE_FAIRIES: number = 60

local function make_cap_rule(limit: number): RuleCallback
    return function(val: number, cancelled: boolean): (number, boolean)
        if val > limit then
            return limit, cancelled
        end
        return val, cancelled
    end
end

local function make_signed_cap_rule(limit: number): RuleCallback
    return function(val: number, cancelled: boolean): (number, boolean)
        if val > limit then
            return limit, cancelled
        elseif val < -limit then
            return -limit, cancelled
        end
        return val, cancelled
    end
end

rules.add("bof3.stat_clamp_level", "vanilla_caps_level", "after", 100, make_cap_rule(MAX_LEVEL))
rules.add("bof3.stat_clamp_hp", "vanilla_caps_hp", "after", 100, make_cap_rule(MAX_HP_AP_STAT))
rules.add("bof3.stat_clamp_ap", "vanilla_caps_ap", "after", 100, make_cap_rule(MAX_HP_AP_STAT))
rules.add("bof3.stat_clamp_pwr", "vanilla_caps_pwr", "after", 100, make_cap_rule(MAX_HP_AP_STAT))
rules.add("bof3.stat_clamp_def", "vanilla_caps_def", "after", 100, make_cap_rule(MAX_HP_AP_STAT))
rules.add("bof3.stat_clamp_agl", "vanilla_caps_agl", "after", 100, make_cap_rule(MAX_HP_AP_STAT))
rules.add("bof3.stat_clamp_int", "vanilla_caps_int", "after", 100, make_cap_rule(MAX_HP_AP_STAT))
rules.add("bof3.damage_limit", "vanilla_caps_damage", "after", 100, make_signed_cap_rule(MAX_DAMAGE))
rules.add("bof3.zenny_limit", "vanilla_caps_zenny", "after", 100, make_cap_rule(MAX_ZENNY))
rules.add("bof3.party_limit", "vanilla_caps_party", "after", 100, make_cap_rule(MAX_PARTY))
rules.add("bof3.battle_enemy_limit", "vanilla_caps_enemies", "after", 100, make_cap_rule(MAX_BATTLE_ENEMIES))
rules.add("bof3.gear_slot_limit", "vanilla_caps_gear", "after", 100, make_cap_rule(MAX_GEAR_SLOTS))
rules.add("bof3.stack_limit", "vanilla_caps_stack", "after", 100, make_cap_rule(MAX_STACK))
rules.add("bof3.village_food_limit", "vanilla_caps_village_food", "after", 100, make_cap_rule(MAX_VILLAGE_FOOD))
rules.add("bof3.village_fairy_limit", "vanilla_caps_village_fairies", "after", 100, make_cap_rule(MAX_VILLAGE_FAIRIES))
