#include "session_world.h"

MATCH u8 WorldMap_FindRegion(void) {
    const unsigned area = g_GameArea.area_id;
    const WorldMapRegion* rows = g_WorldMapRegions;
    unsigned ids[WORLD_MAP_REGION_COUNT];
    unsigned i;
    for (i = 0; i < WORLD_MAP_REGION_COUNT; ++i) ids[i] = rows[i].area_id;
    return (u8)session_map_region(ids, WORLD_MAP_REGION_COUNT, area);
}

static const WorldMapRegion* current_region(void) {
    const unsigned index = WorldMap_FindRegion();
    return index < WORLD_MAP_REGION_COUNT ? &g_WorldMapRegions[index] : NULL;
}

MATCH WorldMapPoint* WorldMap_GetPoints(void) {
    const WorldMapRegion* region = current_region();
    return region ? region->map_points : NULL;
}

MATCH void WorldMap_StepWalk(void) {
    const WorldMapRegion* region = current_region();
    if (region && region->walk) region->walk();
}

MATCH void WorldMap_StepEntry(void) {
    const WorldMapRegion* region = current_region();
    if (region && region->entry) region->entry();
}

MATCH void WorldMap_StepFlock(void) {
    const WorldMapRegion* region = current_region();
    if (region && region->flock) region->flock();
}

MATCH void WorldMap_StepScript(void) {
    const WorldMapRegion* region = current_region();
    if (region && region->script) region->script();
}

MATCH void WorldMap_DrawClouds(void) {
    const WorldMapRegion* region = current_region();
    if (region && region->clouds) region->clouds();
}

MATCH void WorldMap_UpdateLocationGuide(void) {
    const unsigned index = WorldMap_FindRegion();
    if (index < WORLD_MAP_REGION_COUNT && g_WorldMapGuides[index]) g_WorldMapGuides[index]();
}
