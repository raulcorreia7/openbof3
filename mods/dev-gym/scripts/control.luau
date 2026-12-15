--!strict
-- OpenBOF3 Dev Sandbox Gym ('dev-gym') Stage-2 Control Script.
-- Exposes an in-game Mod Menu entry point, live quick-launch controls, and spatial trigger tracking.

local function read_saved_counter(key: string): number
    local raw: string? = saves.get(key)
    if raw == nil then
        return 0
    end
    return tonumber(raw) or 0
end

local selected_chapter: number = 0
local terrace_visits: number = read_saved_counter("terrace_visits")
local stations_used: number = read_saved_counter("stations_used")

events.subscribe("dev_gym.terrace_entered", function(_payload: number): ()
    terrace_visits = terrace_visits + 1
    saves.set("terrace_visits", tostring(terrace_visits))
end)

events.subscribe("dev_gym.station_used", function(_payload: number): ()
    stations_used = stations_used + 1
    saves.set("stations_used", tostring(stations_used))
end)

ui.action({
    id = "enter_dev_gym",
    label = "Enter Dev Sandbox Gym",
    on_press = function(): string?
        events.emit("bof3.enter_area", 0)
        return "Entering Dev Sandbox Gym"
    end,
})

ui.action({
    id = "unlock_kit",
    label = "Unlock Party + 18 Genes + Kit",
    on_press = function(): string?
        events.emit("bof3.unlock_all", 1)
        return "Full Party, 18 Dragon Genes & Kit Ready"
    end,
})

ui.action({
    id = "heal_party",
    label = "Full Restore Party",
    on_press = function(): string?
        events.emit("bof3.heal_party", 1)
        return "Party HP/AP restored"
    end,
})

ui.submenu({
    id = "combat",
    label = "Battle & Boss Spawner",
})

ui.action({
    id = "spawn_enemy",
    label = "Normal Enemy Picker",
    parent = "combat",
    on_press = function(): string?
        events.emit("bof3.spawn_battle", 0)
        return "Opening Enemy Picker"
    end,
})

ui.action({
    id = "spawn_wildcard_boss",
    label = "Spawn Wildcard Boss",
    parent = "combat",
    on_press = function(): string?
        events.emit("bof3.spawn_battle", 2)
        return "Spawning Wildcard Boss"
    end,
})

ui.action({
    id = "spawn_chapter_boss",
    label = "Chapter Boss Roster",
    parent = "combat",
    on_press = function(): string?
        events.emit("bof3.spawn_battle", 1)
        return "Opening Chapter Boss Roster"
    end,
})

ui.submenu({
    id = "activities",
    label = "Side-Activity Portals",
})

ui.action({
    id = "open_fishing",
    label = "Fishing",
    parent = "activities",
    on_press = function(): string?
        events.emit("bof3.open_activity", 0)
        return "Opening Fishing"
    end,
})

ui.action({
    id = "open_village",
    label = "Fairy Village",
    parent = "activities",
    on_press = function(): string?
        events.emit("bof3.open_activity", 1)
        return "Opening Fairy Village"
    end,
})

ui.action({
    id = "open_shisu",
    label = "Shisu",
    parent = "activities",
    on_press = function(): string?
        events.emit("bof3.open_activity", 2)
        return "Opening Shisu"
    end,
})

ui.action({
    id = "open_desert",
    label = "Desert of Death",
    parent = "activities",
    on_press = function(): string?
        events.emit("bof3.open_activity", 3)
        return "Opening Desert of Death"
    end,
})

ui.action({
    id = "open_casino",
    label = "Fairy Casino",
    parent = "activities",
    on_press = function(): string?
        events.emit("bof3.open_activity", 4)
        return "Opening Fairy Casino"
    end,
})

ui.submenu({
    id = "chapters",
    label = "Chapter Warps (SCENA00..19)",
})

ui.int({
    id = "chapter_idx",
    label = "Chapter Index",
    parent = "chapters",
    min = 0,
    max = 19,
    step = 1,
    default = 0,
    on_change = function(value: number): ()
        selected_chapter = value
    end,
})

ui.action({
    id = "warp_chapter",
    label = "Warp to Chapter",
    parent = "chapters",
    on_press = function(): string?
        events.emit("bof3.warp_chapter", selected_chapter)
        return string.format("Warping to SCENA%02d", selected_chapter)
    end,
})

ui.action({
    id = "telemetry",
    label = "Dev-Gym Telemetry",
    on_press = function(): string?
        return string.format("Terrace visits: %d | Stations: %d", terrace_visits, stations_used)
    end,
})
