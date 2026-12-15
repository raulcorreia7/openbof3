local enabled, power, stance, extra = false, 1, 1, 0

ui.toggle {
    id = "boost", label = "Boost", default = true,
    on_change = function(value) enabled = value end,
}
ui.slider {
    id = "power", label = "Power", min = 1, max = 10, default = 2, visible_when = "boost",
    on_change = function(value) power = value end,
}
ui.submenu { id = "tactics", label = "Tactics" }
ui.choice {
    id = "stance", label = "Stance", parent = "tactics", choices = { "Normal", "Focus" },
    on_change = function(value) stance = value end,
}
ui.section { id = "focus", label = "Focus", parent = "tactics" }
ui.int {
    id = "extra", label = "Focus bonus", min = 0, max = 150, step = 5, parent = "focus",
    on_change = function(value) extra = value end,
}
ui.action {
    id = "report", label = "Check power",
    on_press = function()
        local factor = if enabled then power else 1
        saves.set("last_factor", tostring(factor))
        return "Astral power x" .. tostring(factor)
    end,
}

rules.add("bof3.luau_damage_mod", "astral.boost", "after", 10, function(value, cancelled)
    local bonus = if stance == 2 then extra else 0
    return (if enabled then value * power else value) + bonus, cancelled
end)
