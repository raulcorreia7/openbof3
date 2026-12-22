--!strict
-- Root Factorio-style Stage 1 data manifest for Breath of Fire III domain packs.

type DataModuleRecord = {
    type: "data_module",
    id: string,
    path: string,
    order: number,
}

type BalanceProfileRecord = {
    type: "balance_profile",
    id: string,
    curve: string,
    rng_mode: string,
    favored_edge_pct: number,
    soft_cap: number,
}

type RootDataRecord = DataModuleRecord | BalanceProfileRecord
type RootDataRecordList = { RootDataRecord }

local records: RootDataRecordList = {
    {
        type = "data_module",
        id = "area_catalog",
        path = "areas/area_catalog.luau",
        order = 10,
    },
    {
        type = "data_module",
        id = "area024",
        path = "areas/area024.luau",
        order = 20,
    },
    {
        type = "data_module",
        id = "scena00",
        path = "chapters/scena00.luau",
        order = 30,
    },
    {
        type = "data_module",
        id = "boss001",
        path = "bosses/boss001.luau",
        order = 40,
    },
    {
        type = "data_module",
        id = "bmagic_core",
        path = "magic/bmagic_core.luau",
        order = 50,
    },
    {
        type = "data_module",
        id = "sample_affixes",
        path = "affixes/sample_affixes.luau",
        order = 60,
    },
    {
        type = "data_module",
        id = "roguelite_tower",
        path = "modes/roguelite_tower.luau",
        order = 70,
    },
    {
        type = "balance_profile",
        id = "modern_default",
        curve = "revamped",
        rng_mode = "modern",
        favored_edge_pct = 10,
        soft_cap = 0,
    },
    {
        type = "balance_profile",
        id = "vanilla_classic",
        curve = "classic",
        rng_mode = "original",
        favored_edge_pct = 0,
        soft_cap = 0,
    },
}

data.extend(records)
