--!strict

local enabled: boolean = false
local power: number = 1

ui.toggle({
    id = "enabled",
    label = "Enabled",
    default = true,
    on_change = function(value: boolean): ()
        enabled = value
    end,
})

ui.slider({
    id = "power",
    label = "Power",
    min = 1,
    max = 5,
    default = 2,
    visible_when = "enabled",
    on_change = function(value: number): ()
        power = value
    end,
})

ui.action({
    id = "report",
    label = "Report",
    on_press = function(): string?
        saves.set("reported", tostring(enabled) .. ":" .. tostring(power))
        return "Ready " .. tostring(power)
    end,
})
