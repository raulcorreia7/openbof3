// [bof3:area.shared] Clean-room shared area tick helper (AREA000..AREA200).
#include <bof3/story/areas/area.hpp>

#include <array>
#include <utility>

namespace bof3::story {
namespace {

constexpr i16 kCameraStep = 22;
constexpr u32 kEventBaseWallTrail = 0x9000u;
constexpr u32 kEventBaseAreaScript = 0xA000u;
constexpr u16 kWallTrailPaletteId = 0x10u;
constexpr u32 kAreaIdByteMask = 0xFFu;
constexpr u32 kAreaIdEventShift = 8u;

[[nodiscard]] i16 StepToward(i16 current, i16 target, i16 step) noexcept {
    if (current < target) {
        const i32 next = static_cast<i32>(current) + step;
        return next > target ? target : static_cast<i16>(next);
    }
    if (current > target) {
        const i32 next = static_cast<i32>(current) - step;
        return next < target ? target : static_cast<i16>(next);
    }
    return current;
}

} // namespace

void AreaSharedApplyCameraRail(AreaScriptContext& ctx, const AreaCameraRail& rail) noexcept {
    if (ctx.camera_locked) {
        return;
    }
    const bool in_zone =
        (rail.max_x == 0 && rail.max_y == 0) || (ctx.player_cell_x >= rail.min_x && ctx.player_cell_x <= rail.max_x &&
                                                 ctx.player_cell_y >= rail.min_y && ctx.player_cell_y <= rail.max_y);
    if (!in_zone) {
        return;
    }
    ctx.camera_pitch = StepToward(ctx.camera_pitch, rail.target_pitch, kCameraStep);
    ctx.camera_yaw = StepToward(ctx.camera_yaw, rail.target_yaw, kCameraStep);
}

void AreaSharedTriggerCellPalette(AreaScriptContext& ctx, u16 cell_x, u16 cell_y, u16 palette_id) {
    if (ctx.prim_emitter != nullptr) {
        ctx.prim_emitter->CellSetPalette(cell_x, cell_y, palette_id);
    }
}

void AreaSharedEmitWallTrail(AreaScriptContext& ctx, i32 cell_x, i32 cell_y) {
    if (cell_x >= 0 && cell_y >= 0) {
        AreaSharedTriggerCellPalette(ctx, static_cast<u16>(cell_x), static_cast<u16>(cell_y), kWallTrailPaletteId);
    }
    ctx.triggered_events.push_back(kEventBaseWallTrail | (ctx.area_id & kAreaIdByteMask));
}

u8 AreaSharedDefaultScript(AreaScriptContext& ctx, u8 script_index) {
    ctx.script_index = script_index;
    ctx.triggered_events.push_back(kEventBaseAreaScript | ((ctx.area_id & kAreaIdByteMask) << kAreaIdEventShift) |
                                   script_index);
    return ctx.result_facing;
}

} // namespace bof3::story

// --- Act 1 Area Catalog (AREA000..AREA035) ---
namespace bof3::story {
namespace {

constexpr u32 AreaFlag(AreaFeatureFlags f) noexcept {
    return static_cast<u32>(f);
}

constexpr i16 kDefaultPitch = -682;
constexpr i16 kInteriorPitch = -560;
constexpr i16 kDefaultYaw = 512;
constexpr u16 kDaunaCharX = 99u;
constexpr u16 kDaunaCharY = 20u;
constexpr u16 kDaunaCharPal = 20u;
constexpr u32 kEventEnterPrefix = 0x1000u;
constexpr u32 kEventFishingTick = 0x2000u;
constexpr u32 kFrameByteMask = 0xFFu;
constexpr u32 kAreaIdDaunaMineWhelp = 24u;

constexpr std::array<AreaDesc, kAct1AreaCount> kAct1Descriptors{{
    {0u, "area000", "McNeil Village", AreaFlag(AreaFeatureFlags::Village), {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {1u, "area001", "McNeil Farm", AreaFlag(AreaFeatureFlags::Village), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {2u,
     "area002",
     "McNeil House 1",
     AreaFlag(AreaFeatureFlags::Interior),
     {0, 24, 0, 24, kInteriorPitch, kDefaultYaw}},
    {3u,
     "area003",
     "McNeil Manor Gate",
     AreaFlag(AreaFeatureFlags::Village),
     {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {4u,
     "area004",
     "McNeil House 2",
     AreaFlag(AreaFeatureFlags::Interior),
     {0, 24, 0, 24, kInteriorPitch, kDefaultYaw}},
    {5u,
     "area005",
     "McNeil Manor Roof",
     AreaFlag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {6u,
     "area006",
     "McNeil Manor Courtyard",
     AreaFlag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {7u,
     "area007",
     "McNeil Manor Hall",
     AreaFlag(AreaFeatureFlags::Interior),
     {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {8u,
     "area008",
     "Overworld Bridge",
     AreaFlag(AreaFeatureFlags::HasCameraRails) | AreaFlag(AreaFeatureFlags::HasWorldReload),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {9u,
     "area009",
     "McNeil Manor Cellar",
     AreaFlag(AreaFeatureFlags::Dungeon),
     {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {10u, "area010", "Mt. Glaus Foot", AreaFlag(AreaFeatureFlags::Dungeon), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {11u,
     "area011",
     "Mt. Glaus Trail",
     AreaFlag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {12u,
     "area012",
     "Mt. Glaus Cave",
     AreaFlag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {13u,
     "area013",
     "Mt. Glaus Summit",
     AreaFlag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {14u,
     "area014",
     "Wyndia Outskirts",
     AreaFlag(AreaFeatureFlags::Village),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {15u, "area015", "Wyndia Gate", AreaFlag(AreaFeatureFlags::Village), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {16u, "area016", "Wyndia Town", AreaFlag(AreaFeatureFlags::Village), {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {17u, "area017", "Wyndia Inn", AreaFlag(AreaFeatureFlags::Interior), {0, 24, 0, 24, kInteriorPitch, kDefaultYaw}},
    {18u,
     "area018",
     "Wyndia Castle Hall",
     AreaFlag(AreaFeatureFlags::Interior),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {19u,
     "area019",
     "Wyndia Throne Room",
     AreaFlag(AreaFeatureFlags::Interior),
     {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {20u,
     "area020",
     "Wyndia Catacombs 1",
     AreaFlag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {21u,
     "area021",
     "Wyndia Catacombs 2",
     AreaFlag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {22u,
     "area022",
     "Dauna Mine Outer",
     AreaFlag(AreaFeatureFlags::Dungeon),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {23u,
     "area023",
     "Dauna Mine Entrance",
     AreaFlag(AreaFeatureFlags::Dungeon),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {24u,
     "area024",
     "Dauna Mine Whelp Chamber",
     AreaFlag(AreaFeatureFlags::Dungeon) | AreaFlag(AreaFeatureFlags::HasCellPaletteFx),
     {0, 128, 0, 128, kDefaultPitch, kDefaultYaw}},
    {25u,
     "area025",
     "Dauna Mine Worker Shaft",
     AreaFlag(AreaFeatureFlags::Dungeon),
     {0, 96, 0, 96, kDefaultPitch, kDefaultYaw}},
    {26u,
     "area026",
     "Dauna Mine Rail",
     AreaFlag(AreaFeatureFlags::Dungeon) | AreaFlag(AreaFeatureFlags::HasCameraRails),
     {0, 96, 0, 96, kDefaultPitch, kDefaultYaw}},
    {27u,
     "area027",
     "Cedar Woods House",
     AreaFlag(AreaFeatureFlags::Interior) | AreaFlag(AreaFeatureFlags::HasWallTrail),
     {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {28u,
     "area028",
     "Cedar Woods Trail",
     AreaFlag(AreaFeatureFlags::Dungeon),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {29u, "area029", "Bunyan's Hut", AreaFlag(AreaFeatureFlags::Interior), {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {30u,
     "area030",
     "Fishing Spot",
     AreaFlag(AreaFeatureFlags::HasFishing),
     {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {31u,
     "area031",
     "Cedar Woods Clearing",
     AreaFlag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {32u, "area032", "Yraall Road", AreaFlag(AreaFeatureFlags::Dungeon), {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {33u,
     "area033",
     "Momo's Tower Entrance",
     AreaFlag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {34u,
     "area034",
     "Momo's Tower Interior",
     AreaFlag(AreaFeatureFlags::Interior),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {35u, "area035", "Coffee Shop", AreaFlag(AreaFeatureFlags::Interior), {0, 24, 0, 24, kInteriorPitch, kDefaultYaw}},
}};

void DefaultOnEnter(AreaScriptContext& ctx) {
    ctx.triggered_events.push_back(kEventEnterPrefix | ctx.area_id);
    if (ctx.area_id < kAct1AreaCount) {
        AreaSharedApplyCameraRail(ctx, kAct1Descriptors[ctx.area_id].rail);
    }
}

void DefaultOnTick(AreaScriptContext& ctx) {
    ++ctx.frame_count;
    if (ctx.area_id >= kAct1AreaCount) {
        return;
    }
    const auto& desc = kAct1Descriptors[ctx.area_id];
    if ((desc.features & AreaFlag(AreaFeatureFlags::HasCameraRails)) != 0u) {
        AreaSharedApplyCameraRail(ctx, desc.rail);
    }
    if ((desc.features & AreaFlag(AreaFeatureFlags::HasWallTrail)) != 0u) {
        AreaSharedEmitWallTrail(ctx, ctx.player_cell_x, ctx.player_cell_y);
    }
    if ((desc.features & AreaFlag(AreaFeatureFlags::HasFishing)) != 0u) {
        ctx.triggered_events.push_back(kEventFishingTick | (ctx.frame_count & kFrameByteMask));
    }
}

u8 Area024OnScript(AreaScriptContext& ctx, u8 script_index) {
    if (script_index == 1u) {
        AreaSharedTriggerCellPalette(ctx, kDaunaCharX, kDaunaCharY, kDaunaCharPal);
    }
    return AreaSharedDefaultScript(ctx, script_index);
}

} // namespace

void RegisterAct1AreaPrograms(ProgramRegistry<AreaProgram>& registry) {
    for (const auto& desc : kAct1Descriptors) {
        AreaProgram prog{};
        prog.area_id = desc.id;
        prog.name = desc.name;
        prog.display_name = desc.display_name;
        prog.features = desc.features;
        prog.default_rail = desc.rail;
        prog.on_enter = DefaultOnEnter;
        prog.on_tick = DefaultOnTick;
        prog.on_area_script = desc.id == kAreaIdDaunaMineWhelp ? Area024OnScript : AreaSharedDefaultScript;
        registry.Register(prog.area_id, prog.name, prog);
    }
}

} // namespace bof3::story

// --- Childhood Area Catalog (AREA036..AREA115) ---
namespace bof3::story {
namespace {

constexpr i16 kChild_kDefaultPitch = -682;
constexpr i16 kChild_kInteriorPitch = -560;
constexpr i16 kDungeonPitch = -620;
constexpr i16 kChild_kDefaultYaw = 512;
constexpr i16 kWorldMapPitch = -740;

constexpr u32 kChild_kEventFishingTick = 0x2000u;
constexpr u32 kEventWorldReload = 0x3000u;
constexpr u32 kChild_kFrameByteMask = 0xFFu;

constexpr u16 kFxDefaultPaletteId = 0x14u;
constexpr u16 kFxBeaconPaletteId = 0x1Cu;
constexpr u16 kFxSealPaletteId = 0x20u;
constexpr u16 kFxLavaPaletteId = 0x24u;
constexpr u16 kFxTidePaletteId = 0x28u;

constexpr u32 kAreaIdMomoTower1F = 40u;
constexpr u32 kAreaIdWyndianCatacombs = 56u;
constexpr u32 kAreaIdLighthouseInside = 77u;
constexpr u32 kAreaIdAngelTowerLower = 84u;
constexpr u32 kAreaIdMountZubloGisshan = 103u;
constexpr u32 kAreaIdTidalCavesInner = 106u;

constexpr u16 kMomoTrapCellX = 42u;
constexpr u16 kMomoTrapCellY = 33u;
constexpr u16 kCatacombPedestalX = 16u;
constexpr u16 kCatacombPedestalY = 24u;
constexpr u16 kLighthouseBeaconX = 22u;
constexpr u16 kLighthouseBeaconY = 18u;
constexpr u16 kAngelSealCellX = 30u;
constexpr u16 kAngelSealCellY = 24u;
constexpr u16 kZubloLavaCellX = 16u;
constexpr u16 kZubloLavaCellY = 32u;
constexpr u16 kTidalGateCellX = 24u;
constexpr u16 kTidalGateCellY = 18u;

constexpr u32 kInterior = std::to_underlying(AreaFeatureFlags::Interior);
constexpr u32 kDungeon = std::to_underlying(AreaFeatureFlags::Dungeon);
constexpr u32 kVillage = std::to_underlying(AreaFeatureFlags::Village);
constexpr u32 kCamRail = std::to_underlying(AreaFeatureFlags::HasCameraRails);
constexpr u32 kFishing = std::to_underlying(AreaFeatureFlags::HasFishing);
constexpr u32 kWallTrail = std::to_underlying(AreaFeatureFlags::HasWallTrail);
constexpr u32 kCellPal = std::to_underlying(AreaFeatureFlags::HasCellPaletteFx);
constexpr u32 kWorldReload = std::to_underlying(AreaFeatureFlags::HasWorldReload);

// Childhood area descriptors (AREA036..AREA115).
constexpr std::array<AreaDesc, kChildhoodAreaCount> kChildhoodDescriptors{{
    {36u, "area036", "Unused Transition 36", kInterior, {0, 32, 0, 32, kChild_kInteriorPitch, kChild_kDefaultYaw}},
    {37u, "area037", "Wyndia Lower", kVillage | kCamRail, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {38u, "area038", "Wyndia Upper", kVillage, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {39u, "area039", "Wyndia Castle", kInterior, {0, 64, 0, 64, kChild_kInteriorPitch, kChild_kDefaultYaw}},
    {40u, "area040", "Momo's Tower 1F", kDungeon | kCellPal, {0, 64, 0, 64, kDungeonPitch, kChild_kDefaultYaw}},
    {41u,
     "area041",
     "Wyndia Castle Basement",
     kDungeon | kCellPal,
     {0, 48, 0, 48, kChild_kInteriorPitch, kChild_kDefaultYaw}},
    {42u,
     "area042",
     "Momo's Tower Outside",
     kDungeon | kCamRail,
     {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {43u, "area043", "Mikba Checkpoint", kDungeon | kCellPal, {0, 48, 0, 48, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {44u, "area044", "Momo's Tower Upper", kDungeon, {0, 64, 0, 64, kDungeonPitch, kChild_kDefaultYaw}},
    {45u, "area045", "Wyndia World Map", kWorldReload, {0, 96, 0, 96, kWorldMapPitch, kChild_kDefaultYaw}},
    {46u, "area046", "Rhapala Checkpoint", kVillage, {0, 48, 0, 48, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {47u,
     "area047",
     "Wyndia Honey Balcony",
     kInterior | kWallTrail,
     {0, 32, 0, 32, kChild_kInteriorPitch, kChild_kDefaultYaw}},
    {48u,
     "area048",
     "Momo's Tower Top",
     kDungeon | kCamRail | kCellPal,
     {0, 48, 0, 48, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {49u, "area049", "Plant", kDungeon | kCellPal, {0, 80, 0, 80, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {50u, "area050", "Genmel", kVillage, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {51u, "area051", "Mount Myrneg", kDungeon, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {52u, "area052", "Dump", kDungeon | kCamRail, {0, 64, 0, 64, kDungeonPitch, kChild_kDefaultYaw}},
    {53u, "area053", "Camp Before Angel Tower", kVillage, {0, 48, 0, 48, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {54u, "area054", "Rocket Landing", kDungeon, {0, 48, 0, 48, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {55u, "area055", "Yggdrasil Master", kVillage, {0, 48, 0, 48, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {56u, "area056", "Wyndian Catacombs", kDungeon | kCellPal, {0, 64, 0, 64, kDungeonPitch, kChild_kDefaultYaw}},
    {57u, "area057", "Rhapala Entrance", kVillage, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {58u, "area058", "Junk Town", kVillage, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {59u, "area059", "Durandal", kInterior, {0, 32, 0, 32, kChild_kInteriorPitch, kChild_kDefaultYaw}},
    {60u, "area060", "Checkpoint Bridge", kDungeon, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {61u, "area061", "Mygas", kVillage, {0, 48, 0, 48, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {62u, "area062", "Bandit Hideout", kDungeon, {0, 48, 0, 48, kDungeonPitch, kChild_kDefaultYaw}},
    {63u, "area063", "Wyndia Central Battlefield", kDungeon, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {64u, "area064", "Wyndia Eastern Battlefield", kDungeon, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {65u, "area065", "Momo Tower World Map", kWorldReload, {0, 96, 0, 96, kWorldMapPitch, kChild_kDefaultYaw}},
    {66u, "area066", "Garr Deis Scene", kInterior, {0, 48, 0, 48, kChild_kInteriorPitch, kChild_kDefaultYaw}},
    {67u, "area067", "Maekyss Gorge", kDungeon, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {68u, "area068", "Cafe", kInterior, {0, 32, 0, 32, kChild_kInteriorPitch, kChild_kDefaultYaw}},
    {69u, "area069", "Eygnock Road", kDungeon, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {70u, "area070", "Mount Levett", kDungeon, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {71u, "area071", "Mount Boumore 2nd", kDungeon, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {72u, "area072", "Rhapala Battlefield", kDungeon, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {73u, "area073", "Urkan Battlefield", kDungeon, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {74u, "area074", "Urkan Tapa", kVillage, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {75u, "area075", "Steel Beach", kDungeon, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {76u, "area076", "Lighthouse Outside", kDungeon, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {77u,
     "area077",
     "Lighthouse Inside",
     kDungeon | kCamRail | kWallTrail | kCellPal,
     {0, 64, 0, 64, kDungeonPitch, kChild_kDefaultYaw}},
    {78u, "area078", "Contest Outer", kVillage, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {79u, "area079", "Contest First Fight", kDungeon, {0, 80, 0, 48, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {80u,
     "area080",
     "Contest Garr Fight",
     kDungeon | kCamRail | kWallTrail,
     {0, 80, 0, 48, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {81u, "area081", "Contest Emitai Fight", kDungeon, {0, 80, 0, 48, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {82u,
     "area082",
     "Angel Tower Outside",
     kDungeon | kCamRail | kCellPal,
     {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {83u, "area083", "Angel Tower Upper", kDungeon, {0, 64, 0, 64, kDungeonPitch, kChild_kDefaultYaw}},
    {84u, "area084", "Angel Tower Lower", kDungeon | kCellPal, {0, 64, 0, 64, kDungeonPitch, kChild_kDefaultYaw}},
    {85u, "area085", "Angel Tower Garr Fight", kDungeon, {0, 64, 0, 64, kDungeonPitch, kChild_kDefaultYaw}},
    {86u, "area086", "Steel Beach Freighter", kInterior, {0, 48, 0, 48, kChild_kInteriorPitch, kChild_kDefaultYaw}},
    {87u, "area087", "Rhapala World Map", kWorldReload, {0, 96, 0, 96, kWorldMapPitch, kChild_kDefaultYaw}},
    {88u,
     "area088",
     "Urkan Tapa World Map",
     kWorldReload | kWallTrail,
     {0, 96, 0, 96, kWorldMapPitch, kChild_kDefaultYaw}},
    {89u, "area089", "Fishing Rhapala", kFishing, {0, 48, 0, 48, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {90u, "area090", "Camp Angel Tower", kVillage, {0, 48, 0, 48, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {91u, "area091", "Scramasax Woods", kDungeon | kCellPal, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {92u, "area092", "Beyd Training", kInterior, {0, 48, 0, 64, kChild_kInteriorPitch, kChild_kDefaultYaw}},
    {93u, "area093", "Rhapala Hut", kInterior, {0, 32, 0, 32, kChild_kInteriorPitch, kChild_kDefaultYaw}},
    {94u, "area094", "Rhapala Dock", kVillage, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {95u, "area095", "Before Mount Glaus", kDungeon, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {96u, "area096", "Before Mount Glaus Pre-Nue", kDungeon, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {97u, "area097", "Mount Zublo Entrance", kDungeon, {0, 64, 0, 64, kDungeonPitch, kChild_kDefaultYaw}},
    {98u,
     "area098",
     "Deis Room",
     kInterior | kCamRail | kWallTrail,
     {0, 48, 0, 48, kChild_kInteriorPitch, kChild_kDefaultYaw}},
    {99u, "area099", "Mount Boumore 1st", kDungeon, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {100u,
     "area100",
     "Wyndia Basement Teleporter",
     kInterior | kCamRail | kCellPal,
     {0, 32, 0, 32, kChild_kInteriorPitch, kChild_kDefaultYaw}},
    {101u, "area101", "Legendary Mariner Hut", kInterior, {0, 32, 0, 32, kChild_kInteriorPitch, kChild_kDefaultYaw}},
    {102u, "area102", "Mount Zublo Early", kDungeon, {0, 64, 0, 64, kDungeonPitch, kChild_kDefaultYaw}},
    {103u,
     "area103",
     "Mount Zublo Gisshan",
     kDungeon | kCamRail | kWallTrail | kCellPal,
     {0, 64, 0, 64, kDungeonPitch, kChild_kDefaultYaw}},
    {104u, "area104", "Tidal Caves Entrance", kDungeon | kCellPal, {0, 64, 0, 64, kDungeonPitch, kChild_kDefaultYaw}},
    {105u, "area105", "Tidal Caves Outside", kDungeon, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {106u, "area106", "Tidal Caves Inner", kDungeon | kCellPal, {0, 64, 0, 64, kDungeonPitch, kChild_kDefaultYaw}},
    {107u, "area107", "Tidal Caves Inner Tidal", kDungeon, {0, 64, 0, 64, kDungeonPitch, kChild_kDefaultYaw}},
    {108u,
     "area108",
     "Dauna Mine Zombie Dragon",
     kDungeon | kCellPal,
     {0, 80, 0, 80, kDungeonPitch, kChild_kDefaultYaw}},
    {109u, "area109", "Dauna Mine Lower", kDungeon, {0, 64, 0, 64, kDungeonPitch, kChild_kDefaultYaw}},
    {110u, "area110", "Dauna Hills Battlefield", kDungeon, {0, 64, 0, 64, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {111u,
     "area111",
     "Relay Point A Platform",
     kDungeon | kCamRail | kWallTrail | kCellPal,
     {0, 64, 0, 64, kDungeonPitch, kChild_kDefaultYaw}},
    {112u, "area112", "Relay Point A Portal", kInterior, {0, 48, 0, 48, kChild_kInteriorPitch, kChild_kDefaultYaw}},
    {113u, "area113", "Giotto", kVillage, {0, 48, 0, 48, kChild_kDefaultPitch, kChild_kDefaultYaw}},
    {114u, "area114", "Master Fisherman Hut", kInterior, {0, 32, 0, 32, kChild_kInteriorPitch, kChild_kDefaultYaw}},
    {115u, "area115", "Dauna World Map", kWorldReload, {0, 96, 0, 96, kWorldMapPitch, kChild_kDefaultYaw}},
}};

[[nodiscard]] const AreaDesc* FindChildDesc(u32 area_id) noexcept {
    if (area_id < kChildhoodAreaMinId || area_id > kChildhoodAreaMaxId) {
        return nullptr;
    }
    return &kChildhoodDescriptors[area_id - kChildhoodAreaMinId];
}

void ChildhoodOnEnter(AreaScriptContext& ctx) {
    ctx.triggered_events.push_back(kEventEnterPrefix | ctx.area_id);
    if (const auto* desc = FindChildDesc(ctx.area_id); desc != nullptr) {
        AreaSharedApplyCameraRail(ctx, desc->rail);
        if ((desc->features & kWorldReload) != 0u) {
            ctx.triggered_events.push_back(kEventWorldReload | ctx.area_id);
        }
    }
}

void ChildhoodOnTick(AreaScriptContext& ctx) {
    ++ctx.frame_count;
    const auto* desc = FindChildDesc(ctx.area_id);
    if (desc == nullptr) {
        return;
    }
    if ((desc->features & kCamRail) != 0u) {
        AreaSharedApplyCameraRail(ctx, desc->rail);
    }
    if ((desc->features & kWallTrail) != 0u) {
        AreaSharedEmitWallTrail(ctx, ctx.player_cell_x, ctx.player_cell_y);
    }
    if ((desc->features & kFishing) != 0u) {
        ctx.triggered_events.push_back(kChild_kEventFishingTick | (ctx.frame_count & kChild_kFrameByteMask));
    }
}

u8 ChildhoodOnScript(AreaScriptContext& ctx, u8 script_index) {
    if (script_index == 1u) {
        switch (ctx.area_id) {
        case kAreaIdMomoTower1F:
            AreaSharedTriggerCellPalette(ctx, kMomoTrapCellX, kMomoTrapCellY, kFxDefaultPaletteId);
            break;
        case kAreaIdWyndianCatacombs:
            AreaSharedTriggerCellPalette(ctx, kCatacombPedestalX, kCatacombPedestalY, kFxDefaultPaletteId);
            break;
        case kAreaIdLighthouseInside:
            AreaSharedTriggerCellPalette(ctx, kLighthouseBeaconX, kLighthouseBeaconY, kFxBeaconPaletteId);
            break;
        case kAreaIdAngelTowerLower:
            AreaSharedTriggerCellPalette(ctx, kAngelSealCellX, kAngelSealCellY, kFxSealPaletteId);
            break;
        case kAreaIdMountZubloGisshan:
            AreaSharedTriggerCellPalette(ctx, kZubloLavaCellX, kZubloLavaCellY, kFxLavaPaletteId);
            break;
        case kAreaIdTidalCavesInner:
            AreaSharedTriggerCellPalette(ctx, kTidalGateCellX, kTidalGateCellY, kFxTidePaletteId);
            break;
        default:
            if (const auto* desc = FindChildDesc(ctx.area_id); desc != nullptr && (desc->features & kCellPal) != 0u &&
                                                               ctx.player_cell_x >= 0 && ctx.player_cell_y >= 0) {
                AreaSharedTriggerCellPalette(ctx, static_cast<u16>(ctx.player_cell_x),
                                             static_cast<u16>(ctx.player_cell_y), kFxDefaultPaletteId);
            }
            break;
        }
    }
    return AreaSharedDefaultScript(ctx, script_index);
}

} // namespace

void RegisterChildhoodAreas(ProgramRegistry<AreaProgram>& registry) {
    for (const auto& desc : kChildhoodDescriptors) {
        AreaProgram prog{};
        prog.area_id = desc.id;
        prog.name = desc.name;
        prog.display_name = desc.display_name;
        prog.features = desc.features;
        prog.default_rail = desc.rail;
        prog.on_enter = ChildhoodOnEnter;
        prog.on_tick = ChildhoodOnTick;
        prog.on_area_script = ChildhoodOnScript;
        registry.Register(prog.area_id, prog.name, prog);
    }
}

} // namespace bof3::story

namespace bof3::story {

void RegisterAllAreaPrograms(ProgramRegistry<AreaProgram>& registry) {
    RegisterAct1AreaPrograms(registry);
    RegisterChildhoodAreas(registry);
    RegisterAdultAreas(registry);
}

} // namespace bof3::story
