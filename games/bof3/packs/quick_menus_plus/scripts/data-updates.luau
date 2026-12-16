--!strict
-- The dependency creates this row in data.luau before the update phase.
local patch: PrototypePatch = {
    title_banner = 120,
    repeat_delay = 4,
}

assert(data.patch("timing", "campaign", patch), "Missing campaign timing from bof3.quick_menus")
