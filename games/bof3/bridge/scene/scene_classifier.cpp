#include "games/bof3/bridge/scene/scene_classifier.hpp"

#include "games/bof3/bridge/host/port.h"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <limits>
#include <span>

extern "C" {
#include "area/area.h"
#include "area/map.h"
#include "game/game.h"
#include "match/bss_aliases.h"
#include "scenario/state.h"
#include "slus/data.h"
}

namespace bof3::bridge {
namespace {

using ::core::usize;

constexpr usize kFieldAreas = 200u;

// Canonical sorted list of all 35 authentic BOF3 boss encounter IDs.
constexpr std::array<u16, kAuthenticBossCount> kCanonicalBossEncounterIds{{
    1u,  2u,  4u,  7u,  8u,  12u, 13u, 14u, 15u, 17u, 18u, 21u, 22u, 23u, 24u, 25u, 28u, 29u,
    30u, 31u, 32u, 33u, 34u, 35u, 36u, 37u, 38u, 40u, 42u, 49u, 50u, 51u, 52u, 54u, 55u,
}};
static_assert(std::ranges::is_sorted(kCanonicalBossEncounterIds));

struct PaintedShadowRule {
    u16 sprite = 0u;
    PaintedShadow shadow{};
};

// Sorted table of sheets whose shadow palette entry differs from slot 31.
constexpr auto kPaintedShadowRules = std::to_array<PaintedShadowRule>({
    {0x003u, {}},                                  // pot
    {0x01Fu, {.slots = {17u, 17u}, .min_y = -11}}, // scarecrow
    {0x04Bu, {}},                                  // treasure chest
    {0x088u, {.slots = {15u, 15u}, .min_y = -4}},  // ghosts
    {0x0BFu, {.slots = {15u, 15u}, .min_y = -4}},
    {0x0C0u, {.slots = {15u, 15u}, .min_y = -4}},
    {0x0C1u, {.slots = {15u, 15u}, .min_y = -4}},
    {0x0C2u, {.slots = {15u, 15u}, .min_y = -4}},
    {0x0F8u, {.slots = {31u, 31u, 63u, 63u}}}, // packed scene pieces
    {0x115u, {.slots = {31u, 31u, 95u, 95u}}},
    {0x12Fu, {}}, // small item
    {0x154u, {.slots = {63u, 63u}}},
    {0x159u, {.slots = {95u, 95u}}},
    {0x15Eu, {}}, // beetle
    {0x163u, {.slots = {95u, 95u}}},
    {0x185u, {}}, // horned sea boss
    {0x189u, {}}, // feast boss
    {0x18Bu, {.slots = {95u, 95u}}},
    {0x1AAu, {}}, // teal dragon
    {0x231u, {}}, // orbs
    {0x232u, {}},
    {0x2C0u, {}},                                  // pale disc
    {0x2CEu, {}},                                  // orb
    {0x2D6u, {.slots = {37u, 39u}}},               // Ryu soft edge
    {0x2DBu, {}},                                  // sword
    {0x309u, {.slots = {33u, 35u, 37u, 39u}}},     // Nina soft edge
    {0x30Cu, {}},                                  // Myria body and wings
    {0x30Du, {}},                                  // Myria coils
    {0x30Fu, {.slots = {29u, 31u}}},               // Rei soft edge
    {0x311u, {.slots = {44u, 46u}, .min_y = -26}}, // Momo soft edge
});
static_assert(std::ranges::is_sorted(kPaintedShadowRules, {}, &PaintedShadowRule::sprite));

struct LightZone {
    SceneEnvironment region = SceneDefault;
    SceneEnvironment elsewhere = SceneDefault;
    i16 left = std::numeric_limits<i16>::min();
    i16 top = std::numeric_limits<i16>::min();
    i16 right = std::numeric_limits<i16>::max();
    i16 bottom = std::numeric_limits<i16>::max();

    [[nodiscard]] constexpr SceneEnvironment At(i32 x, i32 y) const noexcept {
        return x >= left && y >= top && x < right && y < bottom ? region : elsewhere;
    }
};

constexpr auto kLightZones = [] {
    std::array<LightZone, kFieldAreas> zones{};
    auto set = [&zones](std::initializer_list<usize> areas, LightZone zone) {
        for (const usize area : areas) zones[area] = zone;
    };
    set({AREA_ID_DAUNA_MINE_WORKER, AREA_ID_DAUNA_MINE_INTRO, AREA_ID_NUE_CAVE, AREA_ID_DAUNA_MINE_WHELP,
         AREA_ID_DAUNA_MINE_GARR, AREA_ID_DAUNA_MINE_BAIS, AREA_ID_WYNDIA_CASTLE_BASEMENT, AREA_ID_WYNDIAN_CATACOMBS,
         AREA_ID_MOUNT_ZUBLO_EARLY, AREA_ID_MOUNT_ZUBLO_GISSHAN, AREA_ID_TIDAL_CAVES_INNER,
         AREA_ID_TIDAL_CAVES_INNER_TIDAL, AREA_ID_DAUNA_MINE_ZOMBIE_DRAGON, AREA_ID_DAUNA_MINE_NO_TEXT,
         AREA_ID_DRAGNIER_ELDER_FIGHT},
        {.region = SceneMine});
    set({AREA_ID_CEDAR_WOODS_RYU_FOUND, AREA_ID_CEDAR_WOODS_BEFORE_NUE, AREA_ID_YGGDRASIL_MASTER,
         AREA_ID_SCRAMASAX_WOODS, AREA_ID_YGGDRASIL_WYNDIA, AREA_ID_YGGDRASIL_KOMBINAT},
        {.region = SceneWoods});
    set({AREA_ID_YRAAL_ROAD, AREA_ID_YRAAL_ROAD_BEFORE_NUE, AREA_ID_OGRE_ROAD}, {.region = SceneRoad});
    set({AREA_ID_YRAAL_WORLD_MAP, AREA_ID_YRAAL_WORLD_MAP_BEFORE_NUE, AREA_ID_WYNDIA_WORLD_MAP,
         AREA_ID_MOMO_TOWER_WORLD_MAP, AREA_ID_RHAPALA_WORLD_MAP, AREA_ID_URKAN_TAPA_WORLD_MAP,
         AREA_ID_TIDAL_CAVES_ENTRANCE, AREA_ID_DAUNA_WORLD_MAP, AREA_ID_STEEL_BEACH_MAP, AREA_ID_KOMBINAT_WORLD_MAP,
         AREA_ID_DRAGNIER_WORLD_MAP},
        {.region = SceneMap});
    set({AREA_ID_FISHING_YRAAL, AREA_ID_FISHING_RHAPALA, AREA_ID_FISHING_DAUNA, AREA_ID_BLACK_SHIP_AMMONITE,
         AREA_ID_ZIG_BOAT_ARRIVAL, AREA_ID_RHAPALA_DOCK, AREA_ID_TIDAL_CAVES_OUTSIDE, AREA_ID_KOMBINAT_ARRIVAL},
        {.region = SceneWater});
    set({AREA_ID_DESERT_BATTLEFIELD, AREA_ID_DESERT_OF_DEATH_MAP, AREA_ID_DESERT_MANMO}, {.region = SceneDesert});
    zones[AREA_ID_DESERT_ENTRANCE_CAMP] = {.region = SceneCamp};
    set({AREA_ID_YRAAL_BATTLEFIELD,
         AREA_ID_NO_TEXT_25,
         AREA_ID_YRAAL_BATTLEFIELD_BEFORE_NUE,
         AREA_ID_MOUNT_MYRNEG,
         AREA_ID_ROCKET_LANDING,
         AREA_ID_CHECKPOINT_BRIDGE,
         AREA_ID_MYGAS,
         AREA_ID_WYNDIA_CENTRAL_BATTLEFIELD,
         AREA_ID_WYNDIA_EASTERN_BATTLEFIELD,
         AREA_ID_MOUNT_BOUMORE_SECOND,
         AREA_ID_RHAPALA_BATTLEFIELD,
         AREA_ID_URKAN_BATTLEFIELD,
         AREA_ID_LIGHTHOUSE_OUTSIDE,
         AREA_ID_RHAPALA_HUT,
         AREA_ID_BEFORE_MOUNT_GLAUS,
         AREA_ID_BEFORE_MOUNT_GLAUS_BEFORE_NUE,
         AREA_ID_MOUNT_ZUBLO_ENTRANCE,
         AREA_ID_DAUNA_HILLS_BATTLEFIELD,
         AREA_ID_GIOTTO,
         AREA_ID_LOST_SHORE_BATTLEFIELD,
         AREA_ID_FACTORY_OUTSIDE,
         AREA_ID_MOUNT_ZUBLO_ENTRANCE_ADULT},
        {.region = SceneOutdoor});
    struct AreaZone {
        usize area;
        LightZone zone;
    };
    constexpr auto kBoundedAreas = std::to_array<AreaZone>({
        {AREA_ID_DAUNA_MINE_ADULT, {.region = SceneOutdoor, .elsewhere = SceneMine, .right = 58}},
        {AREA_ID_MOUNT_GLAUS, {.region = SceneDefault, .elsewhere = SceneOutdoor, .left = 68, .bottom = 13}},
        {AREA_ID_MCNEIL_MANOR_COURTYARD, {.region = SceneOutdoor, .left = 21}},
        {AREA_ID_MCNEIL_MANOR_ROOF, {.region = SceneOutdoor, .bottom = 63}},
        {AREA_ID_WYNDIA_LOWER, {.region = SceneOutdoor, .right = 61}},
        {AREA_ID_WYNDIA_UPPER, {.region = SceneOutdoor, .right = 51}},
        {AREA_ID_WYNDIA_CASTLE, {.region = SceneOutdoor, .left = 21, .top = 8, .right = 44, .bottom = 32}},
        {AREA_ID_MOMO_TOWER_OUTSIDE, {.region = SceneOutdoor, .right = 47}},
        {AREA_ID_MIKBA_CHECKPOINT, {.region = SceneOutdoor, .right = 50}},
        {AREA_ID_RHAPALA_CHECKPOINT, {.region = SceneOutdoor, .right = 37}},
        {AREA_ID_WYNDIA_HONEY_BALCONY, {.region = SceneDefault, .elsewhere = SceneOutdoor, .left = 80, .top = 36}},
        {AREA_ID_MOMO_TOWER_TOP, {.region = SceneOutdoor, .left = 122}},
        {AREA_ID_PLANT, {.region = SceneOutdoor, .bottom = 70}},
        {AREA_ID_GENMEL, {.region = SceneOutdoor, .bottom = 77}},
        {AREA_ID_DUMP, {.region = SceneOutdoor, .elsewhere = SceneMine, .right = 70}},
        {AREA_ID_BEYD_TRAINING, {.region = SceneWater, .right = 52}},
        {AREA_ID_RHAPALA_ENTRANCE, {.region = SceneWater, .right = 52}},
        {AREA_ID_JUNK_TOWN, {.region = SceneOutdoor, .right = 44}},
        {AREA_ID_DURANDAL, {.region = SceneOutdoor, .right = 56}},
        {AREA_ID_BANDIT_HIDEOUT, {.region = SceneOutdoor, .right = 49}},
        {AREA_ID_MAEKYSS_GORGE, {.region = SceneOutdoor, .bottom = 76}},
        {AREA_ID_CAFE, {.region = SceneOutdoor, .bottom = 63}},
        {AREA_ID_EYGNOCK_ROAD, {.region = SceneRoad, .right = 60}},
        {AREA_ID_MOUNT_LEVETT, {.region = SceneOutdoor, .elsewhere = SceneMine, .right = 69}},
        {AREA_ID_URKAN_TAPA, {.region = SceneOutdoor, .right = 64}},
        {AREA_ID_STEEL_BEACH, {.region = SceneOutdoor, .bottom = 75}},
        {AREA_ID_ANGEL_TOWER_OUTSIDE, {.region = SceneOutdoor, .bottom = 81}},
        {AREA_ID_LIGHTHOUSE_INSIDE, {.region = SceneOutdoor, .left = 88, .bottom = 34}},
        {AREA_ID_MOUNT_BOUMORE_FIRST, {.region = SceneMine, .elsewhere = SceneOutdoor, .right = 23, .bottom = 60}},
        {AREA_ID_RELAY_POINT_A_PLATFORM, {.region = SceneOutdoor, .bottom = 32}},
        {AREA_ID_WYNDIA_BASEMENT_TELEPORTER, {.region = SceneOutdoor, .elsewhere = SceneMine, .right = 56}},
        {AREA_ID_LEGENDARY_MARINER_HUT, {.region = SceneWater, .right = 50}},
        {AREA_ID_MASTER_FISHERMAN_HUT, {.region = SceneWater, .right = 53}},
        {AREA_ID_EMITAI_HOUSE, {.region = SceneOutdoor, .right = 51}},
        {AREA_ID_CLIFF_GAIST, {.region = SceneOutdoor, .elsewhere = SceneMine, .bottom = 33}},
        {AREA_ID_STEEL_GRAVE, {.region = SceneOutdoor, .right = 68}},
        {AREA_ID_MACHINE_GUILD_DOCK, {.region = SceneWater, .right = 68}},
        {AREA_ID_PARCH, {.region = SceneWater, .bottom = 65}},
        {AREA_ID_FACTORY_OUTSIDE_SECOND, {.region = SceneOutdoor, .right = 88, .bottom = 52}},
        {AREA_ID_DRAGNIER_SURFACE, {.region = SceneOutdoor, .bottom = 63}},
        {AREA_ID_COLONY_OUTSIDE, {.region = SceneOutdoor, .bottom = 52}},
        {AREA_ID_CONTAINER_YARD, {.region = SceneOutdoor, .right = 46}},
        {AREA_ID_OASIS, {.region = SceneOutdoor, .right = 42}},
        {AREA_ID_KOMBINAT, {.region = SceneWater, .top = 13, .right = 63, .bottom = 68}},
        {AREA_ID_DESERT_CAMP_FIRST, {.region = SceneCamp, .right = 51}},
    });
    for (const auto& entry : kBoundedAreas) zones[entry.area] = entry.zone;
    constexpr LightZone kMcNeil = {.region = SceneOutdoor, .right = 40, .bottom = 39};
    set({AREA_ID_MCNEIL, AREA_ID_MCNEIL_BEFORE_NUE}, kMcNeil);
    constexpr LightZone kBunyan = {.region = SceneWoods, .right = 58};
    set({AREA_ID_CEDAR_WOODS_BUNYAN, AREA_ID_CEDAR_WOODS_BUNYAN_BEFORE_NUE}, kBunyan);
    constexpr LightZone kCedarHouse = {.region = SceneWoods, .right = 60};
    set({AREA_ID_CEDAR_WOODS_HOUSE, AREA_ID_CEDAR_WOODS_HOUSE_BEFORE_NUE, AREA_ID_CEDAR_WOODS_HOUSE_BALIO_SUNDER,
         AREA_ID_CEDAR_WOODS_HOUSE_AFTER_BALIO_SUNDER},
        kCedarHouse);
    constexpr LightZone kFarm = {.region = SceneOutdoor, .bottom = 65};
    set({AREA_ID_FARM, AREA_ID_FARM_BEFORE_NUE}, kFarm);
    constexpr LightZone kManor = {.region = SceneDefault, .elsewhere = SceneOutdoor, .right = 10, .bottom = 11};
    set({AREA_ID_MCNEIL_MANOR_AREA, AREA_ID_MCNEIL_MANOR_AREA_BEFORE_NUE}, kManor);
    constexpr LightZone kGarrDeis = {.region = SceneOutdoor, .right = 42};
    set({AREA_ID_NO_SCRIPT_36, AREA_ID_GARR_DEIS_SCENE}, kGarrDeis);
    constexpr LightZone kCamp = {.region = SceneCamp, .right = 30};
    set({AREA_ID_CAMP_BEFORE_ANGEL_TOWER, AREA_ID_CAMP_ANGEL_TOWER, AREA_ID_CAMP_MORE, AREA_ID_CAMP_EVEN_MORE,
         AREA_ID_DESERT_CAMP_SECOND, AREA_ID_KOMBINAT_CAMP},
        kCamp);
    constexpr LightZone kBoat = {.region = SceneWater, .bottom = 64};
    set({AREA_ID_ZIG_BOAT, AREA_ID_BOAT_FROM_JUNK_TOWN, AREA_ID_BOAT_AFTER_BLACK_SHIP, AREA_ID_ADULT_CAMP}, kBoat);
    constexpr LightZone kFairyVillage = {.region = SceneOutdoor, .bottom = 53};
    for (usize area = AREA_ID_FAIRY_VILLAGE_DOLPHIN; area <= AREA_ID_FAIRY_VILLAGE_185; ++area) {
        zones[area] = kFairyVillage;
    }
    return zones;
}();

constexpr SceneEnvironment LightRegionAt(usize area, i32 x, i32 y) noexcept {
    constexpr LightZone kFactoryEntrance = {.region = SceneOutdoor, .right = 24, .bottom = 17};
    if (area == AREA_ID_FACTORY_OUTSIDE_SECOND && y < kFactoryEntrance.bottom)
        return x < kFactoryEntrance.right ? SceneOutdoor : SceneDefault;
    return area < kLightZones.size() ? kLightZones[area].At(x, y) : SceneDefault;
}

} // namespace

PaintedShadow PaintedShadowFor(u16 sprite) noexcept {
    const std::span rules{kPaintedShadowRules};
    const auto it = std::ranges::lower_bound(rules, sprite, {}, &PaintedShadowRule::sprite);
    return it != rules.end() && it->sprite == sprite ? it->shadow : kDefaultPaintedShadow;
}

SceneEnvironment FieldRegion() noexcept {
    if ((g_GameArea.request_flags & AREA_LOAD_FLAG_WORLD_MAP) != 0u) return SceneMap;
    if ((g_GameArea.request_flags & AREA_LOAD_FLAG_FISHING) != 0u) return SceneWater;
    return LightRegionAt(static_cast<usize>(g_GameArea.area_id), COORD_INT(g_AreaCamera.scroll_x),
                         COORD_INT(g_AreaCamera.scroll_y));
}

u8 FieldEnvironmentFlags(bool paused) noexcept {
    u8 flags = static_cast<u8>(SceneEnvFlagHasClock | (paused ? SceneEnvFlagPaused : 0));
    switch (g_GameArea.area_id) {
    case AREA_ID_MYRIA_STATION_MYRIA_FIGHT:
        flags |= SceneEnvFlagLeftStage;
        break;
    case AREA_ID_CEDAR_WOODS_HOUSE_BEFORE_NUE:
        if (g_ScenarioState.step == 2 && g_ScenarioState.sub_step >= 2) {
            flags |= SceneEnvFlagBoundedStage;
        }
        break;
    default:
        break;
    }
    return flags;
}

u16 FieldLightAtlas(i32 area, SceneEnvironment region) noexcept {
    if (area == AREA_ID_ANGEL_TOWER_OUTSIDE) return region == SceneDefault ? SceneAtlasAngelTower : SceneAtlasCommon;
    return visuals::FieldAtlas(static_cast<usize>(area));
}

std::span<const u16> CanonicalBossEncounterIds() noexcept {
    return kCanonicalBossEncounterIds;
}

u32 CanonicalBossEncounterAt(u32 boss_index) noexcept {
    return boss_index < kCanonicalBossEncounterIds.size() ? kCanonicalBossEncounterIds[boss_index] : 0u;
}

bool IsBossEncounterId(u32 encounter_id) noexcept {
    if (encounter_id == 0u || encounter_id > std::numeric_limits<u16>::max()) return false;
    return std::ranges::binary_search(kCanonicalBossEncounterIds, static_cast<u16>(encounter_id));
}

} // namespace bof3::bridge
