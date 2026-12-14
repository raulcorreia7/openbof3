-- Opt-in Classic Retail Caps Compatibility Pack.
-- Enforces classic console caps ONLY when this mod pack is enabled:
--   active party <= 3, stats <= 999, level <= 99, gear slots <= 6, stack <= 99, zenny <= 9,999,999.
rules.add("bof3.stat_clamp_hp", "vanilla_caps_hp", "after", 100, function(val, cancelled)
    if val > 999 then
        return 999, cancelled
    end
    return val, cancelled
end)

rules.add("bof3.stat_clamp_pwr", "vanilla_caps_pwr", "after", 100, function(val, cancelled)
    if val > 999 then
        return 999, cancelled
    end
    return val, cancelled
end)

rules.add("bof3.stat_clamp_level", "vanilla_caps_level", "after", 100, function(val, cancelled)
    if val > 99 then
        return 99, cancelled
    end
    return val, cancelled
end)

rules.add("bof3.party_limit", "vanilla_caps_party", "after", 100, function(val, cancelled)
    if val > 3 then
        return 3, cancelled
    end
    return val, cancelled
end)

rules.add("bof3.gear_slot_limit", "vanilla_caps_gear", "after", 100, function(val, cancelled)
    if val > 6 then
        return 6, cancelled
    end
    return val, cancelled
end)

rules.add("bof3.stack_limit", "vanilla_caps_stack", "after", 100, function(val, cancelled)
    if val > 99 then
        return 99, cancelled
    end
    return val, cancelled
end)

rules.add("bof3.zenny_limit", "vanilla_caps_zenny", "after", 100, function(val, cancelled)
    if val > 9999999 then
        return 9999999, cancelled
    end
    return val, cancelled
end)
