--!strict
-- Stage 1 data declarations for the standalone Horizon Rover Total Conversion.

type UnitPrototype = {
    type: "unit",
    id: string,
    speed: number,
    mass: number,
}

type StructurePrototype = {
    type: "structure",
    id: string,
    range: number,
}

type SandboxPrototype = UnitPrototype | StructurePrototype
type SandboxPrototypeList = { SandboxPrototype }

local prototypes: SandboxPrototypeList = {
    {
        id = "entity.rover",
        type = "unit",
        speed = 4.5,
        mass = 120.0,
    },
    {
        id = "entity.beacon",
        type = "structure",
        range = 32.0,
    },
    {
        id = "entity.relay",
        type = "structure",
        range = 64.0,
    },
}

data.extend(prototypes)
