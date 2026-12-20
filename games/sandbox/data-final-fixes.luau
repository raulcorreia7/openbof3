--!strict
type StructurePrototype = {
    type: "structure",
    id: string,
    range: number,
}

type StructurePrototypeList = { StructurePrototype }

assert(data.count("structure") == 1, "expected one structure before final-fixes")
local prototypes: StructurePrototypeList = {
    {
        id = "entity.relay",
        type = "structure",
        range = 64.0,
    },
}

data.extend(prototypes)
