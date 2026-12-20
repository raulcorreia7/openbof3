--!strict
type StructurePrototype = {
    type: "structure",
    id: string,
    range: number,
}

type StructurePrototypeList = { StructurePrototype }

assert(data.count("unit") == 1, "expected one unit before updates")
local prototypes: StructurePrototypeList = {
    {
        id = "entity.beacon",
        type = "structure",
        range = 32.0,
    },
}

data.extend(prototypes)
