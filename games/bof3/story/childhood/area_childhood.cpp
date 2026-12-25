// [bof3:area.childhood] Source: AREA030..AREA104 (emi/area/area030..104/00 :: Area_ChildhoodPrograms)
#include <bof3/story/childhood/area_childhood.hpp>

#include <array>

namespace bof3::story {
namespace {

constexpr u32 Flag(AreaFeatureFlags f) noexcept {
    return static_cast<u32>(f);
}

constexpr i16 kDefaultPitch = -682;
constexpr i16 kInteriorPitch = -560;
constexpr i16 kDungeonPitch = -620;
constexpr i16 kDefaultYaw = 512;
constexpr i16 kWorldMapPitch = -740;

constexpr u32 kEventEnterPrefix = 0x1000u;
constexpr u32 kEventFishingTick = 0x2000u;
constexpr u32 kEventWorldReload = 0x3000u;
constexpr u32 kFrameByteMask = 0xFFu;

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

struct ChildhoodAreaDescriptor {
    u32 id;
    StrView name;
    StrView display_name;
    u32 features;
    AreaCameraRail rail;
};

constexpr u32 kInterior = Flag(AreaFeatureFlags::Interior);
constexpr u32 kDungeon = Flag(AreaFeatureFlags::Dungeon);
constexpr u32 kVillage = Flag(AreaFeatureFlags::Village);
constexpr u32 kCamRail = Flag(AreaFeatureFlags::HasCameraRails);
constexpr u32 kFishing = Flag(AreaFeatureFlags::HasFishing);
constexpr u32 kWallTrail = Flag(AreaFeatureFlags::HasWallTrail);
constexpr u32 kCellPal = Flag(AreaFeatureFlags::HasCellPaletteFx);
constexpr u32 kWorldReload = Flag(AreaFeatureFlags::HasWorldReload);

// Retail area036..area115 descriptors matching bof3-decomp/include/area/map.h and src/overlays/area/.
constexpr std::array<ChildhoodAreaDescriptor, kChildhoodAreaCount> kChildhoodDescriptors{{
    {36u, "area036", "Unused Transition 36", kInterior, {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {37u, "area037", "Wyndia Lower", kVillage | kCamRail, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {38u, "area038", "Wyndia Upper", kVillage, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {39u, "area039", "Wyndia Castle", kInterior, {0, 64, 0, 64, kInteriorPitch, kDefaultYaw}},
    {40u, "area040", "Momo's Tower 1F", kDungeon | kCellPal, {0, 64, 0, 64, kDungeonPitch, kDefaultYaw}},
    {41u, "area041", "Wyndia Castle Basement", kDungeon | kCellPal, {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {42u, "area042", "Momo's Tower Outside", kDungeon | kCamRail, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {43u, "area043", "Mikba Checkpoint", kDungeon | kCellPal, {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {44u, "area044", "Momo's Tower Upper", kDungeon, {0, 64, 0, 64, kDungeonPitch, kDefaultYaw}},
    {45u, "area045", "Wyndia World Map", kWorldReload, {0, 96, 0, 96, kWorldMapPitch, kDefaultYaw}},
    {46u, "area046", "Rhapala Checkpoint", kVillage, {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {47u, "area047", "Wyndia Honey Balcony", kInterior | kWallTrail, {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {48u, "area048", "Momo's Tower Top", kDungeon | kCamRail | kCellPal, {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {49u, "area049", "Plant", kDungeon | kCellPal, {0, 80, 0, 80, kDefaultPitch, kDefaultYaw}},
    {50u, "area050", "Genmel", kVillage, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {51u, "area051", "Mount Myrneg", kDungeon, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {52u, "area052", "Dump", kDungeon | kCamRail, {0, 64, 0, 64, kDungeonPitch, kDefaultYaw}},
    {53u, "area053", "Camp Before Angel Tower", kVillage, {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {54u, "area054", "Rocket Landing", kDungeon, {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {55u, "area055", "Yggdrasil Master", kVillage, {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {56u, "area056", "Wyndian Catacombs", kDungeon | kCellPal, {0, 64, 0, 64, kDungeonPitch, kDefaultYaw}},
    {57u, "area057", "Rhapala Entrance", kVillage, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {58u, "area058", "Junk Town", kVillage, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {59u, "area059", "Durandal", kInterior, {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {60u, "area060", "Checkpoint Bridge", kDungeon, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {61u, "area061", "Mygas", kVillage, {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {62u, "area062", "Bandit Hideout", kDungeon, {0, 48, 0, 48, kDungeonPitch, kDefaultYaw}},
    {63u, "area063", "Wyndia Central Battlefield", kDungeon, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {64u, "area064", "Wyndia Eastern Battlefield", kDungeon, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {65u, "area065", "Momo Tower World Map", kWorldReload, {0, 96, 0, 96, kWorldMapPitch, kDefaultYaw}},
    {66u, "area066", "Garr Deis Scene", kInterior, {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {67u, "area067", "Maekyss Gorge", kDungeon, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {68u, "area068", "Cafe", kInterior, {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {69u, "area069", "Eygnock Road", kDungeon, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {70u, "area070", "Mount Levett", kDungeon, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {71u, "area071", "Mount Boumore 2nd", kDungeon, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {72u, "area072", "Rhapala Battlefield", kDungeon, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {73u, "area073", "Urkan Battlefield", kDungeon, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {74u, "area074", "Urkan Tapa", kVillage, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {75u, "area075", "Steel Beach", kDungeon, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {76u, "area076", "Lighthouse Outside", kDungeon, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {77u,
     "area077",
     "Lighthouse Inside",
     kDungeon | kCamRail | kWallTrail | kCellPal,
     {0, 64, 0, 64, kDungeonPitch, kDefaultYaw}},
    {78u, "area078", "Contest Outer", kVillage, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {79u, "area079", "Contest First Fight", kDungeon, {0, 80, 0, 48, kDefaultPitch, kDefaultYaw}},
    {80u,
     "area080",
     "Contest Garr Fight",
     kDungeon | kCamRail | kWallTrail,
     {0, 80, 0, 48, kDefaultPitch, kDefaultYaw}},
    {81u, "area081", "Contest Emitai Fight", kDungeon, {0, 80, 0, 48, kDefaultPitch, kDefaultYaw}},
    {82u, "area082", "Angel Tower Outside", kDungeon | kCamRail | kCellPal, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {83u, "area083", "Angel Tower Upper", kDungeon, {0, 64, 0, 64, kDungeonPitch, kDefaultYaw}},
    {84u, "area084", "Angel Tower Lower", kDungeon | kCellPal, {0, 64, 0, 64, kDungeonPitch, kDefaultYaw}},
    {85u, "area085", "Angel Tower Garr Fight", kDungeon, {0, 64, 0, 64, kDungeonPitch, kDefaultYaw}},
    {86u, "area086", "Steel Beach Freighter", kInterior, {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {87u, "area087", "Rhapala World Map", kWorldReload, {0, 96, 0, 96, kWorldMapPitch, kDefaultYaw}},
    {88u, "area088", "Urkan Tapa World Map", kWorldReload | kWallTrail, {0, 96, 0, 96, kWorldMapPitch, kDefaultYaw}},
    {89u, "area089", "Fishing Rhapala", kFishing, {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {90u, "area090", "Camp Angel Tower", kVillage, {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {91u, "area091", "Scramasax Woods", kDungeon | kCellPal, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {92u, "area092", "Beyd Training", kInterior, {0, 48, 0, 64, kInteriorPitch, kDefaultYaw}},
    {93u, "area093", "Rhapala Hut", kInterior, {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {94u, "area094", "Rhapala Dock", kVillage, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {95u, "area095", "Before Mount Glaus", kDungeon, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {96u, "area096", "Before Mount Glaus Pre-Nue", kDungeon, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {97u, "area097", "Mount Zublo Entrance", kDungeon, {0, 64, 0, 64, kDungeonPitch, kDefaultYaw}},
    {98u, "area098", "Deis Room", kInterior | kCamRail | kWallTrail, {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {99u, "area099", "Mount Boumore 1st", kDungeon, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {100u,
     "area100",
     "Wyndia Basement Teleporter",
     kInterior | kCamRail | kCellPal,
     {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {101u, "area101", "Legendary Mariner Hut", kInterior, {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {102u, "area102", "Mount Zublo Early", kDungeon, {0, 64, 0, 64, kDungeonPitch, kDefaultYaw}},
    {103u,
     "area103",
     "Mount Zublo Gisshan",
     kDungeon | kCamRail | kWallTrail | kCellPal,
     {0, 64, 0, 64, kDungeonPitch, kDefaultYaw}},
    {104u, "area104", "Tidal Caves Entrance", kDungeon | kCellPal, {0, 64, 0, 64, kDungeonPitch, kDefaultYaw}},
    {105u, "area105", "Tidal Caves Outside", kDungeon, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {106u, "area106", "Tidal Caves Inner", kDungeon | kCellPal, {0, 64, 0, 64, kDungeonPitch, kDefaultYaw}},
    {107u, "area107", "Tidal Caves Inner Tidal", kDungeon, {0, 64, 0, 64, kDungeonPitch, kDefaultYaw}},
    {108u, "area108", "Dauna Mine Zombie Dragon", kDungeon | kCellPal, {0, 80, 0, 80, kDungeonPitch, kDefaultYaw}},
    {109u, "area109", "Dauna Mine Lower", kDungeon, {0, 64, 0, 64, kDungeonPitch, kDefaultYaw}},
    {110u, "area110", "Dauna Hills Battlefield", kDungeon, {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {111u,
     "area111",
     "Relay Point A Platform",
     kDungeon | kCamRail | kWallTrail | kCellPal,
     {0, 64, 0, 64, kDungeonPitch, kDefaultYaw}},
    {112u, "area112", "Relay Point A Portal", kInterior, {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {113u, "area113", "Giotto", kVillage, {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {114u, "area114", "Master Fisherman Hut", kInterior, {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {115u, "area115", "Dauna World Map", kWorldReload, {0, 96, 0, 96, kWorldMapPitch, kDefaultYaw}},
}};

[[nodiscard]] const ChildhoodAreaDescriptor* FindDescriptor(u32 area_id) noexcept {
    if (area_id < kChildhoodAreaMinId || area_id > kChildhoodAreaMaxId) {
        return nullptr;
    }
    return &kChildhoodDescriptors[area_id - kChildhoodAreaMinId];
}

void ChildhoodOnEnter(AreaScriptContext& ctx) {
    ctx.triggered_events.push_back(kEventEnterPrefix | ctx.area_id);
    if (const auto* desc = FindDescriptor(ctx.area_id); desc != nullptr) {
        AreaSharedApplyCameraRail(ctx, desc->rail);
        if ((desc->features & kWorldReload) != 0u) {
            ctx.triggered_events.push_back(kEventWorldReload | ctx.area_id);
        }
    }
}

void ChildhoodOnTick(AreaScriptContext& ctx) {
    ++ctx.frame_count;
    const auto* desc = FindDescriptor(ctx.area_id);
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
        ctx.triggered_events.push_back(kEventFishingTick | (ctx.frame_count & kFrameByteMask));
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
            if (const auto* desc = FindDescriptor(ctx.area_id); desc != nullptr && (desc->features & kCellPal) != 0u &&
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
