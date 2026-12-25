--!strict
-- Opt-in Classic Retail Caps Compatibility Pack.
-- Enforces classic console caps ONLY when this mod pack is enabled:
--   active party <= 3, stats <= 999, level <= 99, gear slots <= 6, stack <= 99, zenny <= 9,999,999.

local function make_cap_rule(limit: number): RuleCallback
    return function(val: number, cancelled: boolean): (number, boolean)
        if val > limit then
            return limit, cancelled
        end
        return val, cancelled
    end
end

rules.add("bof3.stat_clamp_hp", "vanilla_caps_hp", "after", 100, make_cap_rule(999))
rules.add("bof3.stat_clamp_pwr", "vanilla_caps_pwr", "after", 100, make_cap_rule(999))
rules.add("bof3.stat_clamp_level", "vanilla_caps_level", "after", 100, make_cap_rule(99))
rules.add("bof3.party_limit", "vanilla_caps_party", "after", 100, make_cap_rule(3))
rules.add("bof3.gear_slot_limit", "vanilla_caps_gear", "after", 100, make_cap_rule(6))
rules.add("bof3.stack_limit", "vanilla_caps_stack", "after", 100, make_cap_rule(99))
rules.add("bof3.zenny_limit", "vanilla_caps_zenny", "after", 100, make_cap_rule(9999999))
rules.add("bof3.village_food_limit", "vanilla_caps_village_food", "after", 100, make_cap_rule(99))
