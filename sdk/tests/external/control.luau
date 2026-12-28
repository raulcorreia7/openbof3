--!strict
-- Minimal zero-alloc Luau mod script for the non-BOF3 starter game proof.
saves.set("starter_mod_loaded", "v1")
rules.add("starter_speed", "base_scale", "resolve", 10, function(v: number, cancelled: boolean): (number, boolean)
    return v * 1.25, cancelled
end)
