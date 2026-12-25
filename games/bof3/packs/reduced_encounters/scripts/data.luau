--!strict
-- Halve random encounter frequency while keeping scripted battles unchanged.

type EncounterPacing = {
    type: "encounter",
    id: "pacing",
    percent: number,
}

local reduced: EncounterPacing = {
    type = "encounter",
    id = "pacing",
    percent = 50,
}

data.extend({ reduced })
