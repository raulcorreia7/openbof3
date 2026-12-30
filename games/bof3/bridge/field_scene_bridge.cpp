#include "games/bof3/bridge/field_scene_bridge.hpp"

#include "compat/bus/arena.h"
#include "games/bof3/bridge/hook_bridge.hpp"
#include "games/bof3/bridge/port.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <span>

extern "C" {
#include "area/area.h"
#include "area/map.h"
#include "battle/functions.h"
#include "battle/records.h"
#include "engine/area/map/map.h"
#include "engine/slus/slus.h"
#include "engine/state/mode/mode.h"
#include "game/ability.h"
#include "game/character.h"
#include "game/enemy.h"
#include "game/game.h"
#include "game/item.h"
#include "game/state.h"
#include "gfx/prim.h"
#include "match/bss_aliases.h"
#include "scenario/state.h"
#include "slus/data.h"
#include "slus/exports.h"
#include "slus/system.h"
#include "sys/actor.h"
#include "sys/math.h"
#include "sys/sched.h"

#include <libgpu.h>
#include <libgte.h>

extern BattleEffect g_BattleEffects__emi_battle_battle_03[BATTLE_EFFECT_COUNT];
}

namespace bof3::bridge {
namespace {

using ::core::f32;
using ::core::f64;
using ::core::i32;
using ::core::i8;
using ::core::u64;
using ::core::u8;
using ::core::uptr;
using ::core::usize;

constexpr usize kFieldAreas = 200u;
constexpr usize kFieldOwnerCapacity = 2048u;
constexpr u32 kFieldOwnerNameShift = 32u;
constexpr u32 kFieldSurfaceRoleBits = 2u;
constexpr u16 kBattleUpdateStep = 5u;
constexpr u32 kMaxWeatherFrameDelta = 8u;
constexpr f64 kFullTurn = 6.283185307179586;
constexpr f64 kYawWrapLimit = kFullTurn * 512.0;
constexpr f64 kPitchScreenScale = 180.0;
constexpr u16 kBattleModeTurns = 3u;

enum : u16 {
    kFieldSurfaceTop = 1u,
    kFieldSurfaceEastWall = 2u,
    kFieldSurfaceSouthWall = 3u,
};

struct PaintedShadowRule {
    u16 sprite = 0u;
    PaintedShadow shadow{};
};

constexpr PaintedShadow kDefaultPaintedShadow{.slots = {31u, 31u}};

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
    set({AREA_ID_MCNEIL, AREA_ID_MCNEIL_BEFORE_NUE}, {.region = SceneOutdoor, .right = 40, .bottom = 39});
    zones[AREA_ID_DAUNA_MINE_ADULT] = {.region = SceneOutdoor, .elsewhere = SceneMine, .right = 58};
    set({AREA_ID_CEDAR_WOODS_BUNYAN, AREA_ID_CEDAR_WOODS_BUNYAN_BEFORE_NUE}, {.region = SceneWoods, .right = 58});
    set({AREA_ID_CEDAR_WOODS_HOUSE, AREA_ID_CEDAR_WOODS_HOUSE_BEFORE_NUE, AREA_ID_CEDAR_WOODS_HOUSE_BALIO_SUNDER,
         AREA_ID_CEDAR_WOODS_HOUSE_AFTER_BALIO_SUNDER},
        {.region = SceneWoods, .right = 60});
    set({AREA_ID_FARM, AREA_ID_FARM_BEFORE_NUE}, {.region = SceneOutdoor, .bottom = 65});
    set({AREA_ID_MCNEIL_MANOR_AREA, AREA_ID_MCNEIL_MANOR_AREA_BEFORE_NUE},
        {.region = SceneDefault, .elsewhere = SceneOutdoor, .right = 10, .bottom = 11});
    zones[AREA_ID_MOUNT_GLAUS] = {.region = SceneDefault, .elsewhere = SceneOutdoor, .left = 68, .bottom = 13};
    zones[AREA_ID_MCNEIL_MANOR_COURTYARD] = {.region = SceneOutdoor, .left = 21};
    zones[AREA_ID_MCNEIL_MANOR_ROOF] = {.region = SceneOutdoor, .bottom = 63};
    set({AREA_ID_NO_SCRIPT_36, AREA_ID_GARR_DEIS_SCENE}, {.region = SceneOutdoor, .right = 42});
    zones[AREA_ID_WYNDIA_LOWER] = {.region = SceneOutdoor, .right = 61};
    zones[AREA_ID_WYNDIA_UPPER] = {.region = SceneOutdoor, .right = 51};
    zones[AREA_ID_WYNDIA_CASTLE] = {.region = SceneOutdoor, .left = 21, .top = 8, .right = 44, .bottom = 32};
    zones[AREA_ID_MOMO_TOWER_OUTSIDE] = {.region = SceneOutdoor, .right = 47};
    zones[AREA_ID_MIKBA_CHECKPOINT] = {.region = SceneOutdoor, .right = 50};
    zones[AREA_ID_RHAPALA_CHECKPOINT] = {.region = SceneOutdoor, .right = 37};
    zones[AREA_ID_WYNDIA_HONEY_BALCONY] = {.region = SceneDefault, .elsewhere = SceneOutdoor, .left = 80, .top = 36};
    zones[AREA_ID_MOMO_TOWER_TOP] = {.region = SceneOutdoor, .left = 122};
    zones[AREA_ID_PLANT] = {.region = SceneOutdoor, .bottom = 70};
    zones[AREA_ID_GENMEL] = {.region = SceneOutdoor, .bottom = 77};
    zones[AREA_ID_DUMP] = {.region = SceneOutdoor, .elsewhere = SceneMine, .right = 70};
    set({AREA_ID_CAMP_BEFORE_ANGEL_TOWER, AREA_ID_CAMP_ANGEL_TOWER, AREA_ID_CAMP_MORE, AREA_ID_CAMP_EVEN_MORE,
         AREA_ID_DESERT_CAMP_SECOND, AREA_ID_KOMBINAT_CAMP},
        {.region = SceneCamp, .right = 30});
    zones[AREA_ID_BEYD_TRAINING] = {.region = SceneWater, .right = 52};
    zones[AREA_ID_RHAPALA_ENTRANCE] = {.region = SceneWater, .right = 52};
    zones[AREA_ID_JUNK_TOWN] = {.region = SceneOutdoor, .right = 44};
    zones[AREA_ID_DURANDAL] = {.region = SceneOutdoor, .right = 56};
    zones[AREA_ID_BANDIT_HIDEOUT] = {.region = SceneOutdoor, .right = 49};
    zones[AREA_ID_MAEKYSS_GORGE] = {.region = SceneOutdoor, .bottom = 76};
    zones[AREA_ID_CAFE] = {.region = SceneOutdoor, .bottom = 63};
    zones[AREA_ID_EYGNOCK_ROAD] = {.region = SceneRoad, .right = 60};
    zones[AREA_ID_MOUNT_LEVETT] = {.region = SceneOutdoor, .elsewhere = SceneMine, .right = 69};
    zones[AREA_ID_URKAN_TAPA] = {.region = SceneOutdoor, .right = 64};
    zones[AREA_ID_STEEL_BEACH] = {.region = SceneOutdoor, .bottom = 75};
    zones[AREA_ID_ANGEL_TOWER_OUTSIDE] = {.region = SceneOutdoor, .bottom = 81};
    zones[AREA_ID_LIGHTHOUSE_INSIDE] = {.region = SceneOutdoor, .left = 88, .bottom = 34};
    zones[AREA_ID_MOUNT_BOUMORE_FIRST] = {.region = SceneMine, .elsewhere = SceneOutdoor, .right = 23, .bottom = 60};
    zones[AREA_ID_RELAY_POINT_A_PLATFORM] = {.region = SceneOutdoor, .bottom = 32};
    zones[AREA_ID_WYNDIA_BASEMENT_TELEPORTER] = {.region = SceneOutdoor, .elsewhere = SceneMine, .right = 56};
    zones[AREA_ID_LEGENDARY_MARINER_HUT] = {.region = SceneWater, .right = 50};
    zones[AREA_ID_MASTER_FISHERMAN_HUT] = {.region = SceneWater, .right = 53};
    zones[AREA_ID_EMITAI_HOUSE] = {.region = SceneOutdoor, .right = 51};
    zones[AREA_ID_CLIFF_GAIST] = {.region = SceneOutdoor, .elsewhere = SceneMine, .bottom = 33};
    zones[AREA_ID_STEEL_GRAVE] = {.region = SceneOutdoor, .right = 68};
    zones[AREA_ID_MACHINE_GUILD_DOCK] = {.region = SceneWater, .right = 68};
    zones[AREA_ID_PARCH] = {.region = SceneWater, .bottom = 65};
    set({AREA_ID_ZIG_BOAT, AREA_ID_BOAT_FROM_JUNK_TOWN, AREA_ID_BOAT_AFTER_BLACK_SHIP, AREA_ID_ADULT_CAMP},
        {.region = SceneWater, .bottom = 64});
    zones[AREA_ID_FACTORY_OUTSIDE_SECOND] = {.region = SceneOutdoor, .right = 88, .bottom = 52};
    zones[AREA_ID_DRAGNIER_SURFACE] = {.region = SceneOutdoor, .bottom = 63};
    zones[AREA_ID_COLONY_OUTSIDE] = {.region = SceneOutdoor, .bottom = 52};
    zones[AREA_ID_CONTAINER_YARD] = {.region = SceneOutdoor, .right = 46};
    zones[AREA_ID_OASIS] = {.region = SceneOutdoor, .right = 42};
    zones[AREA_ID_KOMBINAT] = {.region = SceneWater, .top = 13, .right = 63, .bottom = 68};
    for (usize area = AREA_ID_FAIRY_VILLAGE_DOLPHIN; area <= AREA_ID_FAIRY_VILLAGE_185; ++area) {
        zones[area] = {.region = SceneOutdoor, .bottom = 53};
    }
    zones[AREA_ID_DESERT_CAMP_FIRST] = {.region = SceneCamp, .right = 51};
    return zones;
}();

constexpr SceneEnvironment LightRegionAt(usize area, i32 x, i32 y) noexcept {
    if (area == AREA_ID_FACTORY_OUTSIDE_SECOND && y < 17) return x < 24 ? SceneOutdoor : SceneDefault;
    return area < kLightZones.size() ? kLightZones[area].At(x, y) : SceneDefault;
}

u16 FieldLightAtlas(i32 area, SceneEnvironment region) noexcept {
    switch (area) {
    case AREA_ID_MCNEIL_MANOR:
        return SceneAtlasManor;
    case AREA_ID_PLANT:
        return SceneAtlasPlant;
    case AREA_ID_WYNDIA_LOWER:
    case AREA_ID_WYNDIA_CASTLE:
    case AREA_ID_RHAPALA_CHECKPOINT:
    case AREA_ID_BANDIT_HIDEOUT:
    case AREA_ID_EYGNOCK_ROAD:
    case AREA_ID_MOUNT_BOUMORE_FIRST:
    case AREA_ID_MASTER_FISHERMAN_HUT:
    case AREA_ID_PARCH:
    case AREA_ID_OASIS:
    case AREA_ID_KOMBINAT:
        return SceneAtlasTableLights;
    case AREA_ID_MOMO_TOWER_TOP:
        return SceneAtlasOilLamp;
    case AREA_ID_DURANDAL:
    case AREA_ID_RELAY_POINT_A_PORTAL:
    case AREA_ID_EMITAI_HOUSE:
    case AREA_ID_COLONY_OUTSIDE:
    case AREA_ID_CONTAINER_YARD:
        return SceneAtlasRelay;
    case AREA_ID_WYNDIA_CASTLE_BASEMENT:
    case AREA_ID_WYNDIA_BASEMENT_TELEPORTER:
        return SceneAtlasWyndia;
    case AREA_ID_MCNEIL:
    case AREA_ID_MCNEIL_BEFORE_NUE:
    case AREA_ID_CEDAR_WOODS_HOUSE:
    case AREA_ID_CEDAR_WOODS_HOUSE_BEFORE_NUE:
    case AREA_ID_CEDAR_WOODS_HOUSE_BALIO_SUNDER:
    case AREA_ID_CEDAR_WOODS_HOUSE_AFTER_BALIO_SUNDER:
    case AREA_ID_NO_SCRIPT_36:
    case AREA_ID_GARR_DEIS_SCENE:
        return SceneAtlasHearth;
    case AREA_ID_CLIFF_GAIST:
        return SceneAtlasForge;
    case AREA_ID_ANGEL_TOWER_OUTSIDE:
        return region == SceneDefault ? SceneAtlasAngelTower : SceneAtlasCommon;
    case AREA_ID_DUMP:
    case AREA_ID_CONTEST_OUTER:
    case AREA_ID_CONTEST_FIRST_FIGHT:
    case AREA_ID_CONTEST_GARR_FIGHT:
    case AREA_ID_CONTEST_EMITAI_FIGHT:
        return SceneAtlasMagma;
    case AREA_ID_MYRIA_STATION_WORKERS:
    case AREA_ID_MYRIA_STATION_MAIN_HALL:
    case AREA_ID_MYRIA_STATION_HEAL:
    case AREA_ID_MYRIA_STATION_HE_SHELLS:
    case AREA_ID_MYRIA_STATION_PLANT_ROOM:
    case AREA_ID_MYRIA_STATION_AFTER_SAMPLES:
    case AREA_ID_MYRIA_STATION_MYRIA_ROOM:
    case AREA_ID_MYRIA_STATION_CHIMERA:
    case AREA_ID_MYRIA_STATION_MYRIA_FIGHT:
        return SceneAtlasStation;
    case AREA_ID_UNUSED_190:
        return SceneAtlasSanctuary;
    case AREA_ID_RYU_DREAM_FIRST:
    case AREA_ID_RYU_DREAM_LAST:
        return SceneAtlasDream;
    case AREA_ID_DAUNA_MINE_INTRO:
    case AREA_ID_DAUNA_MINE_WORKER:
    case AREA_ID_DAUNA_MINE_WHELP:
    case AREA_ID_DAUNA_MINE_GARR:
    case AREA_ID_DAUNA_MINE_BAIS:
    case AREA_ID_DAUNA_MINE_ZOMBIE_DRAGON:
    case AREA_ID_DAUNA_MINE_NO_TEXT:
        return SceneAtlasWhelp;
    case AREA_ID_MOUNT_ZUBLO_EARLY:
    case AREA_ID_MOUNT_ZUBLO_GISSHAN:
        return SceneAtlasVolcano;
    case AREA_ID_SYN_CITY:
        return SceneAtlasMarket;
    case AREA_ID_CAER_XHAN_HONEY_ROOM:
    case AREA_ID_CAER_XHAN_LIFT_AREA:
    case AREA_ID_CAER_XHAN_LOCK:
        return SceneAtlasLock;
    case AREA_ID_BLACK_SHIP_EARLY:
    case AREA_ID_BLACK_SHIP:
    case AREA_ID_BLACK_SHIP_AMMONITE:
    case AREA_ID_BLACK_SHIP_BOOST_COUNTER:
    case AREA_ID_BLACK_SHIP_NO_TEXT:
        return SceneAtlasBridge;
    case AREA_ID_TIDAL_CAVES_OUTSIDE:
    case AREA_ID_TIDAL_CAVES_INNER:
    case AREA_ID_TIDAL_CAVES_INNER_TIDAL:
        return SceneAtlasTidal;
    default:
        return SceneAtlasCommon;
    }
}

struct FieldViewState {
    u32 last_frame = 0u;
    u32 clock_tick = 0u;
    u16 last_area = 0u;
    u8 had_camera = 0u;
    u8 valid = 0u;
    i32 scroll_x = 0;
    i32 scroll_y = 0;
    i32 cam_x = 0;
    u32 cam_y = 0u;
    i32 cam_height = 0;
    i16 off_x = 0;
    i16 off_y = 0;
    i16 yaw = 0;
    i16 pitch = 0;
    f64 accum_x = 0.0;
    f64 accum_y = 0.0;
    f64 accum_yaw = 0.0;
    i32 host_cols = -1;
    i32 visible_cols = -1;
};

struct FieldOwner {
    const u8* begin = nullptr;
    const u8* end = nullptr;
    u32 address = 0u;
    i16 anchor[2]{};
    f32 sub_x = 0.0f;
    f32 sub_y = 0.0f;
    f32 world_x = 0.0f;
    f32 world_y = 0.0f;
    f32 world_z = 0.0f;
    u8 has_world_pos = 0u;
    u8 anchored = 0u;
    u8 buffer = 0u;
    u16 pose = 0u;
    psx::SpriteState sprite{};
    PaintedShadow shadow{};
    bool shadow_known = false;
};

FieldViewState s_field_view{};
std::array<FieldOwner, kFieldOwnerCapacity> s_field_owners{};
usize s_field_owner_count = 0u;
u32 s_field_owners_frame = 0u;
bool s_field_owner_open = false;
const Actor* s_scaled_actor = nullptr;

std::array<u32, DECOMP_CELL_STORAGE> s_field_surfaces{};
u32 s_field_surfaces_frame = 0xFFFFFFFFu;

const void* s_panel_tail = nullptr;
const void* s_panel_start = nullptr;
u32 s_panel_frame = 0u;
u8 s_panel_buffer = 0u;

u32 s_battle_role_frame = 0xFFFFFFFFu;
i32 s_battle_role_buffer = -1;
bool s_battle_role_blocked = false;
u32 s_battle_party_begin = 0u;
u32 s_battle_party_end = 0u;
u32 s_battle_enemy_begin = 0u;
u32 s_battle_enemy_end = 0u;

f64 WrapYaw(f64 yaw) noexcept {
    constexpr f64 kStep = kFullTurn * 256.0;
    while (yaw > kYawWrapLimit) yaw -= kStep;
    while (yaw < -kYawWrapLimit) yaw += kStep;
    return yaw;
}

void AccumulateWeatherCameraMotion() noexcept {
    constexpr f64 kFocal = 1000.0;
    constexpr f64 kDefaultDepth = 4500.0;
    constexpr f64 kMinDepth = 512.0;
    constexpr f64 kFixedScale = 1.0 / 4096.0;
    constexpr f64 kScrollToGte = 1.0 / 512.0;
    constexpr f64 kMaxWorldStep = 4096.0;

    const f64 dc_x = (static_cast<f64>(g_AreaCamera.x) - s_field_view.cam_x) * 0.5;
    const f64 dc_y = static_cast<f64>(static_cast<i32>(g_AreaCamera.y - s_field_view.cam_y)) * 0.5;
    const f64 ds_x = -(static_cast<f64>(g_AreaCamera.scroll_x.fixed) - s_field_view.scroll_x) * kScrollToGte;
    const f64 ds_y = -(static_cast<f64>(g_AreaCamera.scroll_y.fixed) - s_field_view.scroll_y) * kScrollToGte;
    const bool use_scroll = g_GameArea.area_id == AREA_ID_DESERT_OF_DEATH_MAP;
    const f64 dx_w = use_scroll ? ds_x : dc_x;
    const f64 dy_w = use_scroll ? ds_y : dc_y;
    const f64 dz_w = (static_cast<f64>(g_AreaCamera.height) - s_field_view.cam_height) * 0.5;
    if (std::fabs(dx_w) > kMaxWorldStep || std::fabs(dy_w) > kMaxWorldStep || std::fabs(dz_w) > kMaxWorldStep) {
        return;
    }

    const f64 m00 = static_cast<f64>(g_AreaCamera.matrix.m[0][0]) * kFixedScale;
    const f64 m01 = static_cast<f64>(g_AreaCamera.matrix.m[0][1]) * kFixedScale;
    const f64 m02 = static_cast<f64>(g_AreaCamera.matrix.m[0][2]) * kFixedScale;
    const f64 m10 = static_cast<f64>(g_AreaCamera.matrix.m[1][0]) * kFixedScale;
    const f64 m11 = static_cast<f64>(g_AreaCamera.matrix.m[1][1]) * kFixedScale;
    const f64 m12 = static_cast<f64>(g_AreaCamera.matrix.m[1][2]) * kFixedScale;
    const f64 dcam_x =
        (m00 * dx_w) + (m01 * dy_w) + (m02 * dz_w) + static_cast<f64>(g_AreaCameraOffsetX - s_field_view.off_x);
    const f64 dcam_y =
        (m10 * dx_w) + (m11 * dy_w) + (m12 * dz_w) + static_cast<f64>(g_AreaCameraOffsetY - s_field_view.off_y);
    const f64 z = std::max(kDefaultDepth + static_cast<f64>(g_AreaCameraOffsetZ), kMinDepth);
    const f64 proj = kFocal / z;
    const i32 dyaw_u = ((g_AreaCamera.angle.vz - s_field_view.yaw + ANGLE_180) & ANGLE_MASK) - ANGLE_180;
    const i32 dpitch_u = ((g_AreaCamera.angle.vx - s_field_view.pitch + ANGLE_180) & ANGLE_MASK) - ANGLE_180;
    s_field_view.accum_x += dcam_x * proj;
    s_field_view.accum_y +=
        (dcam_y * proj) + (static_cast<f64>(dpitch_u) * (kFullTurn * kFixedScale) * kPitchScreenScale);
    s_field_view.accum_yaw = WrapYaw(s_field_view.accum_yaw + (static_cast<f64>(dyaw_u) * kFullTurn * kFixedScale));
}

void UpdateWeatherAndClock(FieldEnvironment* env, bool paused, bool has_camera) noexcept {
    constexpr f64 kFixedScale = 1.0 / 4096.0;
    const u32 frame = g_FrameCount;
    const bool same_area = s_field_view.valid != 0u && s_field_view.last_area == g_GameArea.area_id;
    const bool monotonic = s_field_view.valid != 0u && frame >= s_field_view.last_frame;
    const u32 dt = monotonic ? (frame - s_field_view.last_frame) : 0u;

    if (!same_area || !monotonic) {
        s_field_view.accum_x = 0.0;
        s_field_view.accum_y = 0.0;
        s_field_view.accum_yaw = static_cast<f64>(g_AreaCamera.angle.vz & ANGLE_MASK) * (kFullTurn * kFixedScale);
    }
    if (dt > 0u && dt <= kMaxWeatherFrameDelta) {
        if (psx::ReceivesSunlight(env->region) && !paused) {
            s_field_view.clock_tick += dt;
        }
        if (has_camera && same_area && s_field_view.had_camera != 0u) {
            AccumulateWeatherCameraMotion();
        }
    }

    s_field_view.last_frame = frame;
    s_field_view.last_area = g_GameArea.area_id;
    s_field_view.had_camera = has_camera ? 1u : 0u;
    s_field_view.scroll_x = g_AreaCamera.scroll_x.fixed;
    s_field_view.scroll_y = g_AreaCamera.scroll_y.fixed;
    s_field_view.cam_x = g_AreaCamera.x;
    s_field_view.cam_y = g_AreaCamera.y;
    s_field_view.cam_height = g_AreaCamera.height;
    s_field_view.off_x = g_AreaCameraOffsetX;
    s_field_view.off_y = g_AreaCameraOffsetY;
    s_field_view.yaw = g_AreaCamera.angle.vz;
    s_field_view.pitch = g_AreaCamera.angle.vx;
    s_field_view.valid = 1u;

    env->cam_x = static_cast<f32>(s_field_view.accum_x);
    env->cam_y = static_cast<f32>(s_field_view.accum_y);
    env->cam_yaw = static_cast<f32>(s_field_view.accum_yaw);
    env->clock_tick = s_field_view.clock_tick;
    env->area_id = static_cast<u16>(g_GameArea.area_id);
    env->light_atlas = FieldLightAtlas(g_GameArea.area_id, env->region);
    env->flags = FieldEnvironmentFlags(paused);
}

bool ValidBattleScreenPos(i16 x, i16 y) noexcept {
    constexpr i16 kMinX = static_cast<i16>(-(psx::kMaxWidescreenExtraCols + 64));
    constexpr i16 kMaxX = static_cast<i16>(320 + psx::kMaxWidescreenExtraCols + 64);
    constexpr i16 kMaxY = 260;
    return (x != 0 || y != 0) && x > kMinX && x < kMaxX && y > 0 && y < kMaxY;
}

MATRIX CopyVolatileMatrix(const volatile MATRIX& src) noexcept {
    MATRIX dst{};
    for (i32 r = 0; r < 3; ++r) {
        for (i32 c = 0; c < 3; ++c) dst.m[r][c] = src.m[r][c];
        dst.t[r] = src.t[r];
    }
    return dst;
}

f32 ComputeWorldPosViewZ(i32 x_fixed, i32 y_fixed, i32 z_fixed) noexcept {
    const f64 focal = static_cast<f64>(ReadGeomScreen());
    if (focal <= 0.0) return 0.0f;
    const MATRIX m = CopyVolatileMatrix(g_CameraMatrix);
    constexpr f64 kXyScale = 1.0 / 512.0;
    constexpr f64 kZScale = -1.0 / 131072.0;
    const f64 inv_one = 1.0 / static_cast<f64>(ONE);
    const f64 vx = (static_cast<f64>(x_fixed) * kXyScale) - static_cast<f64>(AREA_CELL_ORIGIN);
    const f64 vy = (static_cast<f64>(y_fixed) * kXyScale) - static_cast<f64>(AREA_CELL_ORIGIN);
    const f64 vz = static_cast<f64>(z_fixed) * kZScale;
    const f64 view_z =
        static_cast<f64>(m.t[2]) + (((static_cast<f64>(m.m[2][0]) * vx) + (static_cast<f64>(m.m[2][1]) * vy) +
                                     (static_cast<f64>(m.m[2][2]) * vz)) *
                                    inv_one);
    return (std::isfinite(view_z) && view_z > focal * 0.5) ? static_cast<f32>(view_z) : 0.0f;
}

f32 FallbackDepthViewZ(i16 depth) noexcept {
    return depth > 0 ? static_cast<f32>(depth) * 4.0f : 0.0f;
}

bool IsFieldEnvironmentPaused() noexcept {
    return g_GameMode != GAME_MODE_FIELD || ((g_Game.flags & (GAME_FLAG_MENU_LOCK | GAME_FLAG_SCRIPT_ACTIVE)) != 0u) ||
           ((g_Game.walk_flags & (AREA_WALK_MENU_ACTIVE | AREA_WALK_TRANSITION | AREA_WALK_MAP_LOADING)) != 0u);
}

bool IsAnyPartyMemberPoisoned() noexcept {
    return std::ranges::any_of(g_Game.members, [](const PartyMember& pm) {
        return (pm.header.flags & PARTY_MEMBER_FLAG_OCCUPIED) != 0u && (pm.chr.status & STATUS_KO) == 0u &&
               (pm.chr.status & STATUS_POISONED) != 0u;
    });
}

bool IsActivePartyCombatant(const PartyMember& pm) noexcept {
    return (pm.header.flags & PARTY_MEMBER_FLAG_OCCUPIED) != 0u && (pm.chr.status & STATUS_KO) == 0u &&
           ValidBattleScreenPos(pm.screen_x.signed_value, pm.screen_y.signed_value);
}

bool IsActiveEnemyCombatant(const EnemyBattler& eb) noexcept {
    return (eb.header.flags & ACTOR_FLAG_IN_USE) != 0u && eb.type != GAME_NONE && (eb.status & STATUS_KO) == 0u &&
           ValidBattleScreenPos(eb.screen_x, eb.screen_y);
}

u16 ComputeBattlerAuraFlags(u8 slot, u32 action_flags, u32 damage_flags, u8 focus_cnt, u8 med_cnt, const i8* stat_mults,
                            u8& out_hint) noexcept {
    constexpr u8 kMaxDragonFormHint = 24u;
    constexpr u8 kWeretigerHint = 25u;
    constexpr u8 kExamineHint = 10u;
    constexpr u8 kLearningHint = 11u;
    constexpr u8 kStatMultiplierCount = 7u;
    out_hint = 0u;
    u16 aura = SceneAuraActive;
    const u8 char_id = slot < BATTLE_PARTY_CHARACTERS_COUNT ? g_Game.members[slot].chr.character_id : 0u;
    if ((action_flags & BATTLER_ACTION_DRAGON_FORM) != 0u) {
        out_hint = static_cast<u8>(std::min<u32>(g_Battle.dragon_form, kMaxDragonFormHint));
        aura |= SceneAuraDragonForm;
    } else if (slot < BATTLE_PARTY_CHARACTERS_COUNT && char_id == CHAR_ID_REI &&
               (action_flags & (BATTLER_ACTION_CHARGING | BATTLER_ACTION_DRAGON_FORM_BERSERK)) != 0u) {
        out_hint = kWeretigerHint;
        aura |= SceneAuraWeretiger;
    }
    if ((damage_flags & (BATTLER_DAMAGE_IMMUNE | BATTLER_DAMAGE_DEFENDING)) != 0u ||
        (action_flags & BATTLER_ACTION_DAMAGE_HALVED) != 0u) {
        aura |= SceneAuraWardBarrier;
    }
    const bool has_stance =
        focus_cnt > 0u || med_cnt > 0u ||
        (action_flags & (BATTLER_ACTION_POWER_BOOST | BATTLER_ACTION_MEDITATION | BATTLER_ACTION_CHARGING |
                         BATTLER_ACTION_ALWAYS_HITS)) != 0u ||
        (damage_flags & (BATTLER_DAMAGE_REPRISAL | BATTLER_DAMAGE_EXAMINING | BATTLER_DAMAGE_LEARNING)) != 0u;
    if (has_stance) {
        aura |= SceneAuraStanceFocus;
        if (out_hint == 0u && (damage_flags & (BATTLER_DAMAGE_EXAMINING | BATTLER_DAMAGE_LEARNING)) != 0u) {
            out_hint = (damage_flags & BATTLER_DAMAGE_LEARNING) != 0u ? kLearningHint : kExamineHint;
        }
    }
    if ((action_flags & BATTLER_ACTION_FIRE_RESIST_ZERO) != 0u) aura |= SceneAuraVulnFire;
    if ((action_flags & BATTLER_ACTION_HOLY_RESIST_ZERO) != 0u) aura |= SceneAuraVulnCurse;

    i8 best_buff = 0;
    u8 best_stat = 0u;
    for (u8 k = 0u; k < kStatMultiplierCount; ++k) {
        if (stat_mults[k] > best_buff) {
            best_buff = stat_mults[k];
            best_stat = k;
            aura |= SceneAuraStatBuff;
        } else if (stat_mults[k] < 0) {
            aura |= SceneAuraStatDebuff;
        }
    }
    if (out_hint == 0u && best_buff > 0) out_hint = best_stat;
    return aura;
}

f32 ResolveNearestCombatantViewZ(const FieldEnvironment& env, i16 sx, i16 sy) noexcept {
    f32 best_z = 0.0f;
    i32 best_dist = 1000000;
    for (u8 i = 0u; i < env.combatant_count; ++i) {
        const BattleCombatantVisual& c = env.combatants[i];
        if (c.view_z <= 0.0f || !std::isfinite(c.view_z)) continue;
        const i32 dx = static_cast<i32>(c.screen_x) - static_cast<i32>(sx);
        const i32 dy = static_cast<i32>(c.screen_y) - static_cast<i32>(sy);
        const i32 dist = (dx * dx) + (dy * dy);
        if (dist < best_dist) {
            best_dist = dist;
            best_z = c.view_z;
        }
    }
    return best_z;
}

void PopulateFieldLeaderAura(FieldEnvironment* env) noexcept {
    constexpr u8 kChrysmOrPoisonHint = 3u;
    const bool poisoned = IsAnyPartyMemberPoisoned();
    const bool chrysm_room = (env->flags & SceneEnvFlagChrysm) != 0u;
    if (!poisoned && !chrysm_room) return;
    env->combatants[0] = {
        .screen_x = env->foot_x,
        .screen_y = env->foot_y,
        .status_flags = poisoned ? static_cast<u16>(STATUS_POISONED) : u16{0u},
        .aura_flags = static_cast<u16>(SceneAuraActive | (poisoned ? 0u : SceneAuraStatBuff)),
        .form_or_stat_hint = kChrysmOrPoisonHint,
        .surface = {},
        .view_z = env->foot_view_z,
    };
    env->combatant_count = 1u;
}

const void* PopulateFieldEnvironment(FieldEnvironment* env, bool world_menu_fade) noexcept {
    const PartyMember* leader = &g_Game.members[0];
    const bool paused = IsFieldEnvironmentPaused();
    env->region = FieldRegion();
    env->frame = g_FrameCount;
    env->active_bmagic_id = 0u;
    UpdateWeatherAndClock(env, paused, env->region != SceneMap && !world_menu_fade);
    if (env->region == SceneMap) {
        env->foot_view_z = 0.0f;
        return &g_GfxCurrentBuffer->ot[GFX_LAYER_SCENE_BACK];
    }
    env->foot_x = leader->screen_x.signed_value;
    env->foot_y = leader->screen_y.signed_value;
    env->foot_view_z = ValidBattleScreenPos(env->foot_x, env->foot_y)
                           ? ComputeWorldPosViewZ(leader->pos.x.fixed, leader->pos.y.fixed, leader->pos.z.fixed)
                           : 0.0f;
    env->combatant_count = 0u;
    if (ValidBattleScreenPos(env->foot_x, env->foot_y)) {
        env->walking = (!paused && leader->header.mode == 1 && leader->header.step == 2 &&
                        leader->u.field.mode.unsigned_value == 1)
                           ? 1
                           : 0;
        if (!paused) PopulateFieldLeaderAura(env);
    } else {
        env->walking = 0;
    }
    return &g_GfxCurrentBuffer->ot[GFX_LAYER_UI];
}

void PopulateBattleCombatants(FieldEnvironment* env) noexcept {
    constexpr usize kPartyStatSlots = 8u;
    u8 out_count = 0u;
    for (u8 i = 0u; i < BATTLE_PARTY_CHARACTERS_COUNT; ++i) {
        const PartyMember& pm = g_Game.members[i];
        if (!IsActivePartyCombatant(pm)) continue;
        std::array<i8, kPartyStatSlots> mults{};
        for (usize k = 0u; k < kPartyStatSlots; ++k) {
            mults[k] = static_cast<i8>(pm.status.stat_multipliers[k]);
        }
        u8 hint = 0u;
        const u16 aura = ComputeBattlerAuraFlags(i, pm.u.turn.action_flags.value, pm.u.turn.damage_flags.value,
                                                 pm.focus_counter, pm.meditation_counter, mults.data(), hint);
        const f32 vz = ComputeWorldPosViewZ(pm.pos.x.fixed, pm.pos.y.fixed, pm.pos.z.fixed);
        env->combatants[out_count++] = {
            .screen_x = pm.screen_x.signed_value,
            .screen_y = pm.screen_y.signed_value,
            .status_flags = pm.chr.status,
            .aura_flags = aura,
            .form_or_stat_hint = static_cast<u8>(hint & SceneCombatantHintMask),
            .surface = {},
            .view_z = vz > 0.0f ? vz : FallbackDepthViewZ(static_cast<i16>(pm.depth)),
        };
    }
    for (u8 i = 0u; i < BATTLE_ENEMY_SLOT_COUNT && out_count < SCENE_MAX_BATTLE_COMBATANTS; ++i) {
        const EnemyBattler& eb = g_BattleEnemyBattlers[i];
        if (!IsActiveEnemyCombatant(eb)) continue;
        u8 hint = 0u;
        const u16 aura = ComputeBattlerAuraFlags(static_cast<u8>(i + BATTLE_PARTY_CHARACTERS_COUNT),
                                                 eb.turn.action_flags.value, eb.turn.damage_flags.value,
                                                 eb.focus_counter, eb.meditation_counter, eb.stat_multipliers, hint);
        const f32 vz = ComputeWorldPosViewZ(eb.pos.x.fixed, eb.pos.y.fixed, eb.pos.z.fixed);
        env->combatants[out_count++] = {
            .screen_x = eb.screen_x,
            .screen_y = eb.screen_y,
            .status_flags = eb.status,
            .aura_flags = aura,
            .form_or_stat_hint = static_cast<u8>((hint & SceneCombatantHintMask) | SceneCombatantEnemyFlag),
            .surface = {},
            .view_z = vz > 0.0f ? vz : FallbackDepthViewZ(static_cast<i16>(eb.depth)),
        };
    }
    env->combatant_count = out_count;
}

bool ResolveBattleTargetCenter(u8 selector, i16& out_x, i16& out_y) noexcept {
    i32 sum_x = 0;
    i32 sum_y = 0;
    i32 count = 0;
    if ((selector & BATTLE_TARGET_ENEMY_SIDE) != 0u) {
        for (const EnemyBattler& eb : g_BattleEnemyBattlers) {
            if (IsActiveEnemyCombatant(eb)) {
                sum_x += eb.screen_x;
                sum_y += eb.screen_y;
                ++count;
            }
        }
    }
    if ((selector & BATTLE_TARGET_PARTY_SIDE) != 0u) {
        for (const PartyMember& pm : g_Game.members) {
            if (IsActivePartyCombatant(pm)) {
                sum_x += pm.screen_x.signed_value;
                sum_y += pm.screen_y.signed_value;
                ++count;
            }
        }
    }
    if (count == 0) return false;
    out_x = static_cast<i16>(sum_x / count);
    out_y = static_cast<i16>(sum_y / count);
    return true;
}

bool ResolveBattleSlotScreenPos(i32 slot, i16& out_x, i16& out_y) noexcept {
    if (slot == BATTLE_TARGET_PARTY_SIDE || slot == BATTLE_TARGET_ENEMY_SIDE || slot == BATTLE_TARGET_BOTH_SIDES) {
        return ResolveBattleTargetCenter(static_cast<u8>(slot), out_x, out_y);
    }
    if (slot >= 0 && slot < BATTLE_PARTY_CHARACTERS_COUNT) {
        const PartyMember& pm = g_Game.members[slot];
        if (!IsActivePartyCombatant(pm)) return false;
        out_x = pm.screen_x.signed_value;
        out_y = pm.screen_y.signed_value;
        return true;
    }
    const i32 enemy_idx = slot - BATTLE_PARTY_CHARACTERS_COUNT;
    if (enemy_idx >= 0 && enemy_idx < BATTLE_ENEMY_SLOT_COUNT) {
        const EnemyBattler& eb = g_BattleEnemyBattlers[enemy_idx];
        if (!IsActiveEnemyCombatant(eb)) return false;
        out_x = eb.screen_x;
        out_y = eb.screen_y;
        return true;
    }
    return false;
}

u16 ResolveActiveElementMask(u16 active_ability_id) noexcept {
    if (active_ability_id != 0u && active_ability_id < ABILITY_COUNT) {
        const volatile Ability& ab = g_Abilities[active_ability_id];
        const u32 death_bit = (ab.ability_flags & ABILITY_ELEMENT_DEATH) != 0u ? static_cast<u32>(ELEM_DEATH) : 0u;
        return static_cast<u16>(static_cast<u32>(ab.element) | death_bit);
    }
    if (g_Battle.action_type == BATTLE_ACTION_ATTACK && g_Battle.active_battler < BATTLE_PARTY_CHARACTERS_COUNT) {
        const u8 wid = g_Game.members[g_Battle.active_battler].chr.equip.weapon;
        if (wid < WEAPON_COUNT) return static_cast<u16>(g_Weapons[wid].element);
    }
    return 0u;
}

void ResolveBattleFocusAnchors(FieldEnvironment* env) noexcept {
    env->active_actor_view_z = 0.0f;
    env->target_actor_view_z = 0.0f;
    if (!ValidBattleScreenPos(env->active_actor_x, env->active_actor_y)) {
        for (u8 i = 0u; i < env->combatant_count; ++i) {
            const BattleCombatantVisual& c = env->combatants[i];
            if ((c.form_or_stat_hint & SceneCombatantEnemyFlag) == 0u && ValidBattleScreenPos(c.screen_x, c.screen_y)) {
                env->active_actor_x = c.screen_x;
                env->active_actor_y = c.screen_y;
                break;
            }
        }
    }
    if (ValidBattleScreenPos(env->active_actor_x, env->active_actor_y)) {
        env->battle_visual_flags |= SceneBattleVisActiveActor;
        const f32 vz = ResolveNearestCombatantViewZ(*env, env->active_actor_x, env->active_actor_y);
        env->active_actor_view_z = vz > 0.0f ? vz : FallbackDepthViewZ(static_cast<i16>(g_Battle.active_screen_depth));
    }
    if (ValidBattleScreenPos(env->target_actor_x, env->target_actor_y)) {
        env->battle_visual_flags |= SceneBattleVisTargetActor;
        const f32 vz = ResolveNearestCombatantViewZ(*env, env->target_actor_x, env->target_actor_y);
        env->target_actor_view_z = vz > 0.0f ? vz : FallbackDepthViewZ(g_Battle.target_screen_depth);
    }
}

bool HasActiveBattleMagicEffect() noexcept {
    return std::ranges::any_of(g_BattleEffects__emi_battle_battle_03, [](const BattleEffect& effect) noexcept {
        return effect.header.flags != 0u && effect.slot_mode == BATTLE_EFFECT_MODE_MAGIC;
    });
}

const void* PopulateBattleEnvironment(FieldEnvironment* env) noexcept {
    constexpr u16 kActiveSpell = BATTLE_STATE_EFFECT_LOADING | BATTLE_STATE_AP_PAID;
    constexpr u8 kTurnEffectStep = 2u;
    env->frame = g_FrameCount;
    env->region = psx::ReceivesSunlight(FieldRegion()) ? SceneOutdoorBattle : SceneBattle;
    UpdateWeatherAndClock(env, false, true);
    if (g_GameEntrySubstate != kBattleUpdateStep) {
        return &g_GfxCurrentBuffer->ot[GFX_LAYER_UI];
    }

    const bool spell_fx =
        g_Battle.phase.mode == kBattleModeTurns && g_Battle.phase.step == kTurnEffectStep &&
        (g_Battle.action_type == BATTLE_ACTION_ABILITY || g_Battle.action_type == BATTLE_ACTION_ITEM) &&
        (g_Battle.flags & (kActiveSpell | BATTLE_STATE_EFFECT_PLAYING)) == kActiveSpell && HasActiveBattleMagicEffect();
    if (!ResolveBattleSlotScreenPos(g_Battle.active_battler, env->active_actor_x, env->active_actor_y)) {
        env->active_actor_x = g_Battle.active_screen_x;
        env->active_actor_y = g_Battle.active_screen_y;
    }
    const u8 target = spell_fx ? g_Battle.target_selector : g_Battle.target;
    if (!ResolveBattleSlotScreenPos(target, env->target_actor_x, env->target_actor_y)) {
        env->target_actor_x = g_Battle.target_screen_x;
        env->target_actor_y = g_Battle.target_screen_y;
    }
    env->active_ability_id =
        (spell_fx && g_Battle.action_type == BATTLE_ACTION_ABILITY && g_Battle.action_id < ABILITY_COUNT)
            ? g_Battle.action_id
            : u16{0u};
    env->active_element_mask = ResolveActiveElementMask(env->active_ability_id);
    u8 vis_flags = (g_Battle.boss_flags != 0u || g_Battle.boss_event_hook != nullptr) ? SceneBattleVisBoss : 0u;
    if (spell_fx) vis_flags |= SceneBattleVisSpellActive;
    env->battle_visual_flags = vis_flags;
    PopulateBattleCombatants(env);
    ResolveBattleFocusAnchors(env);
    return &g_GfxCurrentBuffer->ot[GFX_LAYER_UI];
}

const void* PopulateFishingEnvironment(FieldEnvironment* env) noexcept {
    env->region = SceneWater;
    env->frame = g_FrameCount;
    env->active_bmagic_id = 0u;
    UpdateWeatherAndClock(env, false, false);
    return &g_GfxCurrentBuffer->ot[GFX_LAYER_BATTLE_SCENE];
}

bool HasFieldPackets() noexcept {
    const i32 layer =
        (g_GameArea.request_flags & AREA_LOAD_FLAG_WORLD_MAP) != 0u ? GFX_LAYER_BACKDROP : GFX_LAYER_FIELD_SCENE;
    return g_GfxBufferIndex < GFX_BUFFER_COUNT && g_GfxOTHeads[layer] != nullptr &&
           g_GfxOTHeads[layer] != &g_GfxLayerLinks[g_GfxBufferIndex][layer];
}

bool QueryOrderingTableBuckets(const void* root, psx::OrderingTableBuckets* out) noexcept {
    if (out == nullptr || g_GfxCurrentBuffer == nullptr || root != &g_GfxCurrentBuffer->ot[GFX_LAYER_BACKDROP]) {
        return false;
    }
    for (usize i = 0u; i < psx::kDrawBucketCount; ++i) {
        out->heads[i] = &g_GfxCurrentBuffer->ot[i];
    }
    out->valid = true;
    return true;
}

void QueryOrderingTableClip(const void* root, const void** begin, const void** end) noexcept {
    if (g_GfxCurrentBuffer == nullptr || root != &g_GfxCurrentBuffer->ot[GFX_LAYER_BACKDROP]) return;
    if (g_GameMode == GAME_MODE_SHOP) {
        *begin = &g_GfxCurrentBuffer->ot[GFX_LAYER_UI];
    } else if (g_GameMode == GAME_MODE_MENU && s_panel_start != nullptr && (g_FrameCount - s_panel_frame) <= 1u &&
               s_panel_buffer == g_GfxBufferIndex) {
        *begin = s_panel_start;
    } else {
        return;
    }
    *end = &g_GfxCurrentBuffer->ot[GFX_LAYER_TOP];
}

const void* QueryOrderingTableWorldEnd(const void* root, FieldEnvironment* env) noexcept {
    if (env == nullptr || g_GfxCurrentBuffer == nullptr || root != &g_GfxCurrentBuffer->ot[GFX_LAYER_BACKDROP]) {
        return nullptr;
    }
    const auto entry = g_SysThreads[0].entry;
    if (entry == SYS_StartFrontend || entry == Game_UpdateCampMenu) {
        if (s_field_view.valid != 0u) s_field_view = {};
        env->flags = SceneEnvFlagStandard4x3Scene;
        return nullptr;
    }
    if (entry != Game_UpdateMain || g_GameMode >= GAME_MODE_COUNT) return nullptr;

    const void* result = nullptr;
    if (g_GameMode == GAME_MODE_BATTLE) {
        result = PopulateBattleEnvironment(env);
    } else if (g_GameMode == GAME_MODE_FISHING) {
        result = PopulateFishingEnvironment(env);
    } else if (g_GameMode != GAME_MODE_NEW_GAME && HasFieldPackets()) {
        const bool menu =
            g_GameMode == GAME_MODE_MENU || g_GameMode == GAME_MODE_ABILITY_MENU || g_GameMode == GAME_MODE_SHISU;
        result = PopulateFieldEnvironment(env, menu);
    }
    env->flags |= SceneEnvFlagWidescreenScene;
    return result;
}

void NameFieldSurface(u32 slot, const AreaCell* cell, u32 role) noexcept {
    if (slot == 0u || slot >= DECOMP_CELL_STORAGE) return;
    const u32 tile = (static_cast<u32>(cell->tile_x) << 8u) | cell->tile_y;
    if (tile != 0u) s_field_surfaces[slot] = (tile << kFieldSurfaceRoleBits) | role;
}

void RefreshFieldSurfaces() noexcept {
    if (s_field_surfaces_frame == g_FrameCount) return;
    s_field_surfaces_frame = g_FrameCount;
    s_field_surfaces.fill(0u);
    for (const auto& row_cells : g_AreaCells) {
        for (const AreaCell& cell : row_cells) {
            const u32 slot = cell.prim_slot & AREA_CELL_PRIM_MASK;
            if (slot != 0u && slot < DECOMP_CELL_STORAGE) {
                NameFieldSurface(slot, &cell, kFieldSurfaceTop);
                NameFieldSurface(g_AreaCellPrims[slot][1].pad1, &cell, kFieldSurfaceEastWall);
                NameFieldSurface(g_AreaCellPrims[slot][1].pad2, &cell, kFieldSurfaceSouthWall);
            }
        }
    }
}

u32 FieldSurface(const void* packet) noexcept {
    const auto offset = static_cast<usize>(reinterpret_cast<uptr>(packet) - reinterpret_cast<uptr>(g_AreaCellPrims));
    if (offset >= sizeof(g_AreaCellPrims)) return 0u;
    RefreshFieldSurfaces();
    return s_field_surfaces[offset / sizeof(g_AreaCellPrims[0])];
}

const FieldOwner* FindFieldOwner(const u8* packet) noexcept {
    const bool frame_ok = s_field_owners_frame == g_FrameCount || (s_field_owners_frame + 1u) == g_FrameCount;
    usize first = 0u;
    usize count = frame_ok ? s_field_owner_count : 0u;
    while (count != 0u) {
        const usize half = count / 2u;
        const FieldOwner* entry = &s_field_owners[first + half];
        if (packet < entry->begin) {
            count = half;
        } else if (packet >= entry->end) {
            first += half + 1u;
            count -= half + 1u;
        } else {
            return entry->buffer == g_GfxBufferIndex ? entry : nullptr;
        }
    }
    return nullptr;
}

PaintedShadow AreaSpriteShadow(const Actor& actor) noexcept {
    if (g_SceneActorDefs == nullptr) return {};
    constexpr usize kMaxSceneRecords = 255u;
    const usize count = std::min<usize>(static_cast<usize>(g_AreaSceneRecordCount), kMaxSceneRecords);
    const AreaActorDef* found = nullptr;
    for (usize i = 0u; i < count; ++i) {
        const AreaActorDef& def = g_SceneActorDefs[i];
        if (def.texture_page != actor.sheet_page || def.texture_v != actor.sheet_row ||
            def.texture_mode != actor.palette_8bit || def.script_section != actor.script_section) {
            continue;
        }
        if (static_cast<u8>(def.clut_select) == actor.clut_select) return PaintedShadowFor(def.id);
        if (found == nullptr) found = &def;
    }
    return found != nullptr ? PaintedShadowFor(found->id) : PaintedShadow{};
}

PaintedShadow ActorShadow(const Actor& actor) noexcept {
    constexpr u32 kPartyBank = 1u;
    constexpr u32 kOffscreen = 8u;
    if ((actor.active_flags & kOffscreen) != 0u) return {};
    PaintedShadow shadow = (actor.active_flags & kPartyBank) != 0u ? kDefaultPaintedShadow : AreaSpriteShadow(actor);
    if (shadow.min_y != PaintedShadow::kAnyRow && actor.scale_flag != 0u) {
        const auto scaled = (static_cast<::core::i64>(shadow.min_y) * actor.scale.y) >> 16;
        shadow.min_y = static_cast<i16>(std::clamp<::core::i64>(scaled, -32767, 32767));
    }
    return shadow;
}

psx::HiddenSlots CellShadow(const FieldOwner& owner, const void* packet) noexcept {
    if (!owner.shadow_known && owner.address == 0u) return {};
    const PaintedShadow shadow = owner.shadow_known ? owner.shadow : ActorShadow(*MEM_PTR(const Actor, owner.address));
    if (shadow.min_y != PaintedShadow::kAnyRow && packet != nullptr) {
        i16 top = 0;
        std::memcpy(&top, static_cast<const u8*>(packet) + offsetof(SPRT, y0) - offsetof(SPRT, r0), sizeof(top));
        if ((top - owner.anchor[1]) < shadow.min_y) return {};
    }
    return shadow.slots;
}

void ActorWorldPosition(const Actor* sprite, f64& out_vx, f64& out_vy, f64& out_vz) noexcept {
    constexpr f64 kXyScale = 1.0 / 512.0;
    constexpr f64 kZScale = -1.0 / 131072.0;
    out_vx = (static_cast<f64>(sprite->pos.x.fixed) * kXyScale) - static_cast<f64>(AREA_CELL_ORIGIN);
    out_vy = (static_cast<f64>(sprite->pos.y.fixed) * kXyScale) - static_cast<f64>(AREA_CELL_ORIGIN);
    out_vz = static_cast<f64>(sprite->pos.z.fixed) * kZScale;
}

psx::SpriteState CaptureSpriteState(const Actor& actor) noexcept {
    const auto table = reinterpret_cast<uptr>(actor.range_54.table);
    const auto script = reinterpret_cast<uptr>(actor.script);
    constexpr std::array<psx::ArenaID, 3> kBanks = {
        psx::ArenaID::AreaScripts,
        psx::ArenaID::BattleScripts,
        psx::ArenaID::PartySprites,
    };
    for (const psx::ArenaID bank : kBanks) {
        const auto& arena = psx::kArenaTable[static_cast<usize>(bank)];
        const auto* base = MEM_PTR(u8, arena.ps1_base);
        const auto start = reinterpret_cast<uptr>(base);
        if ((table - start) >= arena.size) continue;
        const usize at = static_cast<usize>(table - start) + actor.frame_cells;
        if (at >= arena.size) return {};
        const usize length = static_cast<usize>(base[at]) * sizeof(SpriteCell);
        if (length > (arena.size - at - 1u)) return {};
        u8 tick = 0u;
        if (actor.script_pc >= 2u && actor.script_pc <= (2u * actor.script_step_count) &&
            (script - start) < arena.size && ((script - start) + actor.script_pc) <= arena.size) {
            const u8 duration = actor.script[actor.script_pc - 2u];
            if (duration < 128u && duration >= actor.anim_delay) {
                tick = static_cast<u8>(duration - actor.anim_delay);
            }
        }
        return psx::SpriteState{
            .tick = g_FrameCount,
            .area = g_GameArea.area_id,
            .section = actor.script_section,
            .pose = actor.frame_cells,
            .encounter = static_cast<u16>(g_GameMode == GAME_MODE_BATTLE ? g_Battle.encounter : 0u),
            .action = actor.script_record,
            .actor_state = actor.header.mode,
            .step_tick = tick,
            .active = true,
            .cells = {base + at + 1u, length},
        };
    }
    return {};
}

void BeginFieldOwner(const void* owner, bool anchored, i32 x, i32 y) noexcept {
    if (s_field_owners_frame != g_FrameCount) {
        s_field_owners_frame = g_FrameCount;
        s_field_owner_count = 0u;
    }
    const u32 address = owner != nullptr ? PSX_GUEST_ADDR(owner) : 0u;
    s_scaled_actor = nullptr;
    const bool anonymous_model = owner == nullptr && !anchored;
    s_field_owner_open = (address != 0u || anonymous_model) && s_field_owner_count < kFieldOwnerCapacity;
    if (!s_field_owner_open) return;

    FieldOwner& entry = s_field_owners[s_field_owner_count];
    entry = FieldOwner{
        .begin = g_GfxPrimCursor,
        .address = address,
        .anchor = {static_cast<i16>(x), static_cast<i16>(y)},
        .anchored = anchored ? u8{1u} : u8{0u},
        .buffer = g_GfxBufferIndex,
        .shadow_known = true,
    };
}

bool IsRaisedSurface(u64 name) noexcept {
    const u32 role = static_cast<u32>(name & ((1u << kFieldSurfaceRoleBits) - 1u));
    return (name >> kFieldOwnerNameShift) != 0u || role == kFieldSurfaceEastWall || role == kFieldSurfaceSouthWall;
}

bool AnyBattleFormEffectPlaying() noexcept {
    if (HasActiveBattleMagicEffect()) return true;
    return std::ranges::any_of(std::span(g_Game.members).first(BATTLE_PARTY_CHARACTERS_COUNT),
                               [](const PartyMember& member) noexcept {
                                   return (member.u.turn.damage_flags.value & BATTLER_DAMAGE_FORM_EFFECT_PLAYING) != 0u;
                               });
}

u8 QueryBattleCombatantRole(u64 name) noexcept {
    if (g_GameMode != GAME_MODE_BATTLE || name == 0u) return 0u;
    if (s_battle_role_frame != g_FrameCount || s_battle_role_buffer != static_cast<i32>(g_GfxBufferIndex)) {
        s_battle_role_frame = g_FrameCount;
        s_battle_role_buffer = static_cast<i32>(g_GfxBufferIndex);
        s_battle_role_blocked = AnyBattleFormEffectPlaying();
        s_battle_party_begin = PSX_GUEST_ADDR(&g_Game.members[0]);
        s_battle_party_end =
            s_battle_party_begin + static_cast<u32>(sizeof(g_Game.members[0]) * BATTLE_PARTY_CHARACTERS_COUNT);
        s_battle_enemy_begin = PSX_GUEST_ADDR(&g_BattleEnemyBattlers[0]);
        s_battle_enemy_end =
            s_battle_enemy_begin + static_cast<u32>(sizeof(g_BattleEnemyBattlers[0]) * BATTLE_ENEMY_SLOT_COUNT);
    }
    if (s_battle_role_blocked) return 0u;
    const auto addr = static_cast<u32>(name >> kFieldOwnerNameShift);
    if (addr >= s_battle_party_begin && addr < s_battle_party_end) return 1u;
    if (addr >= s_battle_enemy_begin && addr < s_battle_enemy_end) return 2u;
    return 0u;
}

u64 LookupPrimitiveOwner(const void* packet, const i16** anchor) noexcept {
    const FieldOwner* owner = FindFieldOwner(static_cast<const u8*>(packet));
    if (owner == nullptr) return FieldSurface(packet);
    if (owner->address == 0u) return 0u;
    const u64 name = static_cast<u64>(owner->address) << kFieldOwnerNameShift;
    if (owner->anchored != 0u) {
        *anchor = owner->anchor;
        return name;
    }
    return name | static_cast<u32>(static_cast<const u8*>(packet) - owner->begin);
}

void FillSpritePlacement(const void* packet, psx::PrimitiveOwner* placement) noexcept {
    const FieldOwner* owner = FindFieldOwner(static_cast<const u8*>(packet));
    if (owner == nullptr || owner->anchored == 0u || placement == nullptr) return;
    placement->sub_x = owner->sub_x;
    placement->sub_y = owner->sub_y;
    placement->world_x = owner->world_x;
    placement->world_y = owner->world_y;
    placement->world_z = owner->world_z;
    placement->has_world_pos = owner->has_world_pos != 0u;
    placement->pose = owner->pose;
    placement->sprite = owner->sprite;
    placement->painted_shadow = CellShadow(*owner, packet);
}

} // namespace

PaintedShadow PaintedShadowFor(u16 sprite) noexcept {
    const auto it = std::ranges::lower_bound(kPaintedShadowRules, sprite, {}, &PaintedShadowRule::sprite);
    return it != kPaintedShadowRules.end() && it->sprite == sprite ? it->shadow : kDefaultPaintedShadow;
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
    case AREA_ID_DAUNA_MINE_INTRO:
    case AREA_ID_DAUNA_MINE_WHELP:
        flags |= SceneEnvFlagChrysm;
        break;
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

bool HasRecentFieldOwners() noexcept {
    return s_field_owner_count != 0u &&
           (s_field_owners_frame == g_FrameCount || (s_field_owners_frame + 1u) == g_FrameCount);
}

void InstallFieldSceneHooks() noexcept {
    ResetFieldSceneCaches();
    psx::SetOrderingTableBuckets(&QueryOrderingTableBuckets);
    psx::SetOrderingTableWorldEnd(&QueryOrderingTableWorldEnd);
    psx::SetOrderingTableClip(&QueryOrderingTableClip);
    psx::SetPrimitiveOwner(&LookupPrimitiveOwner, psx::SceneOwnerHooks{
                                                      .raised = &IsRaisedSurface,
                                                      .battle_role = &QueryBattleCombatantRole,
                                                      .sprite_placement = &FillSpritePlacement,
                                                  });
}

void ResetFieldSceneCaches() noexcept {
    s_field_view = {};
    s_field_owner_count = 0u;
    s_field_owners_frame = 0u;
    s_field_owner_open = false;
    s_scaled_actor = nullptr;
    s_field_surfaces.fill(0u);
    s_field_surfaces_frame = 0xFFFFFFFFu;
    s_panel_tail = nullptr;
    s_panel_start = nullptr;
    s_panel_frame = 0u;
    s_panel_buffer = 0u;
    s_battle_role_frame = 0xFFFFFFFFu;
    s_battle_role_buffer = -1;
    s_battle_role_blocked = false;
    Port_ClearFieldCameraFrame();
}

void FieldSceneBeginDecal(const void* /*cell*/, u32 /*scroll*/, u32 /*drift*/) {
    BeginFieldOwner(nullptr, false, 0, 0);
}

void FieldSceneBeginModel(const void* owner) {
    BeginFieldOwner(owner, false, 0, 0);
}

void FieldSceneBeginSprite(const void* actor) {
    if (actor == nullptr) return;
    const auto* sprite = static_cast<const Actor*>(actor);
    BeginFieldOwner(actor, true, static_cast<i16>(sprite->screen_x), sprite->screen_y);
    if (!s_field_owner_open) return;

    FieldOwner& entry = s_field_owners[s_field_owner_count];
    entry.shadow = ActorShadow(*sprite);
    constexpr u32 kOffscreenActorFlag = 8u;
    if ((sprite->active_flags & kOffscreenActorFlag) == 0u) {
        entry.sprite = CaptureSpriteState(*sprite);
        s_scaled_actor = sprite->scale_flag != 0u ? sprite : nullptr;
        f64 wx = 0.0;
        f64 wy = 0.0;
        f64 wz = 0.0;
        ActorWorldPosition(sprite, wx, wy, wz);
        entry.world_x = static_cast<f32>(wx);
        entry.world_y = static_cast<f32>(wy);
        entry.world_z = static_cast<f32>(wz);
        entry.has_world_pos = 1u;
    }
}

void FieldSceneEndDraw() {
    if (!s_field_owner_open) return;
    FieldOwner& owner = s_field_owners[s_field_owner_count];
    if (owner.begin != g_GfxPrimCursor) {
        owner.end = g_GfxPrimCursor;
        if (s_scaled_actor != nullptr) owner.shadow = ActorShadow(*s_scaled_actor);
        ++s_field_owner_count;
    }
    s_field_owner_open = false;
    s_scaled_actor = nullptr;
}

void FieldSceneUIPanelBegin() {
    s_panel_tail = g_GfxOTHeads[GFX_LAYER_UI];
}

void FieldSceneUIPanelEnd() {
    if (g_GameMode != GAME_MODE_MENU) return;
    s_panel_start =
        (s_panel_tail != nullptr && s_panel_tail != g_GfxOTHeads[GFX_LAYER_UI]) ? nextPrim(s_panel_tail) : nullptr;
    s_panel_frame = g_FrameCount;
    s_panel_buffer = g_GfxBufferIndex;
}

} // namespace bof3::bridge
