--!strict
-- Stage 1 data declarations for the standalone Horizon Rover Total Conversion.

type UnitPrototype = {
    type: "unit",
    id: string,
    speed: number,
    mass: number,
}

type UnitPrototypeList = { UnitPrototype }

local prototypes: UnitPrototypeList = {
    {
        id = "entity.rover",
        type = "unit",
        speed = 4.5,
        mass = 120.0,
    },
}

data.extend(prototypes)
