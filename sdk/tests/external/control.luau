--!strict
-- Minimal zero-alloc Luau mod script for the non-BOF3 starter game proof.
local manifest = vfs.read_text("pack.toml")
assert(manifest and #manifest == vfs.file_size("pack.toml"), "starter pack manifest is unavailable")
saves.set("starter_mod_loaded", "v1")
rules.add("starter_speed", "base_scale", "resolve", 10, function(v: number, cancelled: boolean): (number, boolean)
    return v * 1.25, cancelled
end)
