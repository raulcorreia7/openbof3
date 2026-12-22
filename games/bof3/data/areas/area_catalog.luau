--!strict
-- Data-driven area catalog binding typed area IDs to worlds and scripts.

type AreaCatalogRecord = {
    type: "area_catalog_entry",
    id: string,
    world: string,
    display_name: string,
    data_script: string,
    bgm_id: string,
    safe_zone: boolean,
}

type AreaCatalogList = { AreaCatalogRecord }

local areas: AreaCatalogList = {
    {
        type = "area_catalog_entry",
        id = "area001",
        world = "world_childhood",
        display_name = "Cedar Woods",
        data_script = "areas/area001.luau",
        bgm_id = "bgm_cedar_woods",
        safe_zone = false,
    },
    {
        type = "area_catalog_entry",
        id = "area024",
        world = "world_childhood",
        display_name = "Dauna Mine",
        data_script = "areas/area024.luau",
        bgm_id = "bgm_dauna_mine",
        safe_zone = false,
    },
    {
        type = "area_catalog_entry",
        id = "area030",
        world = "world_childhood",
        display_name = "McNeil Village",
        data_script = "areas/area030.luau",
        bgm_id = "bgm_village_day",
        safe_zone = true,
    },
    {
        type = "area_catalog_entry",
        id = "roguelite_floor_01",
        world = "world_endless_tower",
        display_name = "Endless Tower Floor 1",
        data_script = "modes/roguelite_tower.luau",
        bgm_id = "bgm_tower_ascent",
        safe_zone = false,
    },
}

data.extend(areas)
