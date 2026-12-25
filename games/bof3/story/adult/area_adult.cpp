// [bof3:area.adult] Source: AREA105..AREA200 (emi/area/area105..200/00 :: Area_AdultPrograms)
#include "area_adult_internal.hpp"

#include <array>

namespace bof3::story {
namespace {

constexpr u32 Flag(AreaFeatureFlags f) noexcept {
    return static_cast<u32>(f);
}

constexpr i16 kDefaultPitch = -682;
constexpr i16 kInteriorPitch = -560;
constexpr i16 kDesertPitch = -740;
constexpr i16 kDefaultYaw = 512;

constexpr u32 kEventEnterAdultPrefix = 0x3000u;
constexpr u32 kEventShisuSpinFx = 0x3130u;
constexpr u32 kEventDesertSkyTick = 0x3189u;
constexpr u32 kEventMyriaPulseTick = 0x3174u;
constexpr u32 kEventFishingTick = 0x2000u;
constexpr u32 kFrameByteMask = 0xFFu;

constexpr u16 kShisuCellX = 14u;
constexpr u16 kShisuCellY = 10u;
constexpr u16 kShisuPaletteId = 0x1Eu;
constexpr u16 kDesertSandPaletteId = 0x2Au;
constexpr u16 kMyriaPanelPaletteId = 0x34u;

constexpr u32 kFDungeon = Flag(AreaFeatureFlags::Dungeon);
constexpr u32 kFInterior = Flag(AreaFeatureFlags::Interior);
constexpr u32 kFVillage = Flag(AreaFeatureFlags::Village);
constexpr u32 kFRails = Flag(AreaFeatureFlags::HasCameraRails);
constexpr u32 kFPalFx = Flag(AreaFeatureFlags::HasCellPaletteFx);
constexpr u32 kFReload = Flag(AreaFeatureFlags::HasWorldReload);
constexpr u32 kFWall = Flag(AreaFeatureFlags::HasWallTrail);
constexpr u32 kFFish = Flag(AreaFeatureFlags::HasFishing);

constexpr AreaCameraRail kR32I{0, 32, 0, 32, kInteriorPitch, kDefaultYaw};
constexpr AreaCameraRail kR48{0, 48, 0, 48, kDefaultPitch, kDefaultYaw};
constexpr AreaCameraRail kR48I{0, 48, 0, 48, kInteriorPitch, kDefaultYaw};
constexpr AreaCameraRail kR48D{0, 48, 0, 48, kDesertPitch, kDefaultYaw};
constexpr AreaCameraRail kR64{0, 64, 0, 64, kDefaultPitch, kDefaultYaw};
constexpr AreaCameraRail kR64I{0, 64, 0, 64, kInteriorPitch, kDefaultYaw};
constexpr AreaCameraRail kR64D{0, 64, 0, 64, kDesertPitch, kDefaultYaw};
constexpr AreaCameraRail kR80{0, 80, 0, 80, kDefaultPitch, kDefaultYaw};
constexpr AreaCameraRail kR80I{0, 80, 0, 80, kInteriorPitch, kDefaultYaw};
constexpr AreaCameraRail kR96{0, 96, 0, 96, kDefaultPitch, kDefaultYaw};
constexpr AreaCameraRail kR96I{0, 96, 0, 96, kInteriorPitch, kDefaultYaw};
constexpr AreaCameraRail kREnd{0, 192, 0, 48, kDefaultPitch, kDefaultYaw};
constexpr AreaCameraRail kRDesert{kDesertOverlayMinX, kDesertOverlayMaxX, kDesertOverlayMinY,
                                  kDesertOverlayMaxY, kDesertPitch,       kDefaultYaw};

struct AdultAreaDescriptor {
    u32 id;
    StrView name;
    StrView display_name;
    u32 features;
    AreaCameraRail rail;
};

constexpr std::array<AdultAreaDescriptor, kAdultAreaCount> kAdultDescriptors{{
    {116u, "area116", "Emitai House", kFInterior, kR32I},
    {117u, "area117", "Hidden Factory Entrance", kFDungeon, kR64},
    {118u, "area118", "Hidden Factory Rooms", kFDungeon | kFPalFx, kR64I},
    {119u, "area119", "Hidden Factory Huge Slug", kFDungeon, kR64I},
    {120u, "area120", "Cliff Gaist", kFDungeon | kFRails, kR64},
    {121u, "area121", "Steel Beach Map", kFDungeon | kFReload, kR80},
    {122u, "area122", "Yggdrasil Wyndia", kFDungeon | kFPalFx, kR64},
    {123u, "area123", "Yggdrasil Kombinat", kFDungeon | kFPalFx, kR64},
    {124u, "area124", "Lost Shore Battlefield", kFDungeon, kR64},
    {125u, "area125", "Desert Battlefield", kFDungeon, kR64D},
    {126u, "area126", "Kombinat Arrival", kFVillage, kR64},
    {127u, "area127", "Steel Grave", kFDungeon | kFRails, kR80},
    {128u, "area128", "Machine Guild Dock", kFVillage | kFRails, kR64},
    {129u, "area129", "Fishing Dauna", kFFish, kR48},
    {130u, "area130", "Parch", kFVillage | kFPalFx, kR64},
    {131u, "area131", "Zig Boat", kFDungeon | kFRails, kR64},
    {132u, "area132", "Boat From Junk Town", kFDungeon | kFRails, kR64},
    {133u, "area133", "Boat After Black Ship", kFDungeon | kFRails, kR64},
    {134u, "area134", "Black Ship Ammonite", kFDungeon | kFPalFx, kR64I},
    {135u, "area135", "Black Ship Early", kFDungeon, kR64I},
    {136u, "area136", "Black Ship Boost Counter", kFDungeon | kFPalFx, kR64I},
    {137u, "area137", "Black Ship No Text", kFDungeon, kR64I},
    {138u, "area138", "Factory Outside", kFDungeon, kR64},
    {139u, "area139", "Factory Outside Second", kFDungeon, kR64},
    {140u, "area140", "Factory Block Room", kFDungeon | kFWall, kR48I},
    {141u, "area141", "Ryu Dream First", kFInterior | kFPalFx, kR48I},
    {142u, "area142", "Ryu Dream Last", kFInterior | kFPalFx, kR48I},
    {143u, "area143", "Dragnier Surface", kFVillage | kFRails, kR80},
    {144u, "area144", "Dragnier Elder Fight", kFDungeon, kR48I},
    {145u, "area145", "Colony Outside", kFDungeon | kFPalFx, kR80},
    {146u, "area146", "Container Yard", kFDungeon | kFRails, kR96},
    {147u, "area147", "Caer Xhan Honey Room", kFDungeon, kR64I},
    {148u, "area148", "Caer Xhan Lift Area", kFDungeon | kFRails, kR64},
    {149u, "area149", "Caer Xhan Lift Ride", kFDungeon | kFRails, kR64},
    {150u, "area150", "Oasis", kFVillage | kFReload, kR64},
    {151u, "area151", "Kombinat World Map", kFReload, kR96},
    {152u, "area152", "Dragnier World Map", kFReload, kR96},
    {153u, "area153", "Camp More", kFInterior, kR32I},
    {154u, "area154", "Camp Even More", kFInterior, kR32I},
    {155u, "area155", "Kombinat", kFVillage, kR64},
    {156u, "area156", "Zig Boat Arrival", kFVillage | kFRails, kR64},
    {157u, "area157", "Caer Xhan Lock", kFDungeon | kFPalFx, kR48I},
    {158u, "area158", "Boss Lookalike Sample 1", kFDungeon, kR48I},
    {159u, "area159", "Boss Lookalike Sample 2", kFDungeon, kR48I},
    {160u, "area160", "Boss Lookalike Sample 3", kFDungeon, kR48I},
    {161u, "area161", "Boss Lookalike Sample 4", kFDungeon, kR48I},
    {162u, "area162", "Boss Lookalike Sample 5 6", kFDungeon, kR48I},
    {163u, "area163", "Boss Lookalike Sample 7", kFDungeon, kR48I},
    {164u, "area164", "Boss Lookalike Sample 8", kFDungeon, kR48I},
    {165u, "area165", "Boss Lookalike Sample 9", kFDungeon, kR48I},
    {166u, "area166", "Boss Lookalike Sample 10 11 12", kFDungeon, kR48I},
    {167u, "area167", "Myria Station Workers", kFDungeon | kFPalFx, kR64I},
    {168u, "area168", "Myria Station Main Hall", kFDungeon | kFRails, kR80I},
    {169u, "area169", "Myria Station Heal", kFInterior, kR48I},
    {170u, "area170", "Myria Station He Shells", kFDungeon, kR64I},
    {171u, "area171", "Myria Station Plant Room", kFDungeon | kFPalFx, kR64I},
    {172u, "area172", "Eden Teepo Fight", kFDungeon | kFPalFx, kR64I},
    {173u, "area173", "Myria Station After Samples", kFDungeon | kFRails, kR96I},
    {174u, "area174", "Myria Station Myria Room", kFDungeon | kFPalFx, kR96I},
    {175u, "area175", "Fairy Village Dolphin", kFVillage, kR48},
    {176u, "area176", "Fairy Village 176", kFVillage, kR48},
    {177u, "area177", "Fairy Village 177", kFVillage, kR48},
    {178u, "area178", "Fairy Village 178", kFVillage, kR48},
    {179u, "area179", "Fairy Village 179", kFVillage, kR48},
    {180u, "area180", "Fairy Village 180", kFVillage, kR48},
    {181u, "area181", "Fairy Village 181", kFVillage, kR48},
    {182u, "area182", "Fairy Village 182", kFVillage, kR48},
    {183u, "area183", "Fairy Village 183", kFVillage, kR48},
    {184u, "area184", "Fairy Village 184", kFVillage, kR48},
    {185u, "area185", "Fairy Village 185", kFVillage, kR48},
    {186u, "area186", "Loop Elevator", kFDungeon | kFRails, kR48I},
    {187u, "area187", "Adult Camp", kFInterior, kR32I},
    {188u, "area188", "Black Ship", kFDungeon | kFRails, kR80},
    {189u, "area189", "Desert of Death Map", kFDungeon | kFRails | kFPalFx, kRDesert},
    {190u, "area190", "Dev Room World", kFInterior, kR32I},
    {191u, "area191", "Desert Camp First", kFInterior, kR32I},
    {192u, "area192", "Desert Camp Second", kFInterior, kR32I},
    {193u, "area193", "Desert Entrance Camp", kFInterior, kR32I},
    {194u, "area194", "Kombinat Camp", kFInterior, kR32I},
    {195u, "area195", "Mount Zublo Entrance Adult", kFDungeon, kR64},
    {196u, "area196", "Desert Manmo", kFDungeon, kR48D},
    {197u, "area197", "Myria Station Chimera", kFDungeon | kFPalFx, kR64I},
    {198u, "area198", "Myria Station Myria Fight", kFDungeon | kFPalFx, kR64I},
    {199u, "area199", "End Game Save", kFInterior | kFRails, kREnd},
    {200u, "area200", "End Game Epilogue", kFInterior | kFRails, kREnd},
}};

[[nodiscard]] const AdultAreaDescriptor* FindDescriptor(u32 area_id) noexcept {
    if (area_id < kAdultAreaMinId || area_id > kAdultAreaMaxId) return nullptr;
    return &kAdultDescriptors[area_id - kAdultAreaMinId];
}

void AdultOnEnter(AreaScriptContext& ctx) {
    ctx.triggered_events.push_back(kEventEnterAdultPrefix | ctx.area_id);
    if (const auto* desc = FindDescriptor(ctx.area_id); desc != nullptr) {
        AreaSharedApplyCameraRail(ctx, desc->rail);
    }
}

void AdultOnTick(AreaScriptContext& ctx) {
    ++ctx.frame_count;
    const auto* desc = FindDescriptor(ctx.area_id);
    if (desc == nullptr) return;
    if ((desc->features & kFRails) != 0u) AreaSharedApplyCameraRail(ctx, desc->rail);
    if ((desc->features & kFWall) != 0u) AreaSharedEmitWallTrail(ctx, ctx.player_cell_x, ctx.player_cell_y);
    if ((desc->features & kFFish) != 0u) {
        ctx.triggered_events.push_back(kEventFishingTick | (ctx.frame_count & kFrameByteMask));
    }
    if (ctx.area_id == kAreaIdShisuParch) {
        ctx.triggered_events.push_back(kEventShisuSpinFx);
        ShisuCookingState spin_state{};
        spin_state.spin_frame = static_cast<u8>(ctx.frame_count & kFrameByteMask);
        spin_state.parch_ring_active = true;
        Area130EmitParchSpinFx(spin_state, ctx.prim_emitter);
    } else if (ctx.area_id == kAreaIdDesertOfDeath) {
        ctx.triggered_events.push_back(kEventDesertSkyTick);
        DesertNavState nav{};
        nav.cell_x = ctx.player_cell_x != 0 ? ctx.player_cell_x : kDesertOverlayStartX;
        nav.cell_y = ctx.player_cell_y != 0 ? ctx.player_cell_y : kDesertOverlayStartY;
        nav.camera_yaw = ctx.camera_yaw;
        internal::EmitDesertCompassOverlay(nav, ctx.prim_emitter);
    } else if (ctx.area_id == kAreaIdMyriaStationRoom) {
        ctx.triggered_events.push_back(kEventMyriaPulseTick);
    }
}

u8 Area130OnScript(AreaScriptContext& ctx, u8 script_index) {
    if (script_index == 1u) AreaSharedTriggerCellPalette(ctx, kShisuCellX, kShisuCellY, kShisuPaletteId);
    return AreaSharedDefaultScript(ctx, script_index);
}

u8 Area189OnScript(AreaScriptContext& ctx, u8 script_index) {
    if (script_index == 1u) {
        AreaSharedTriggerCellPalette(ctx, static_cast<u16>(kDesertOverlayStartX),
                                     static_cast<u16>(kDesertOverlayStartY), kDesertSandPaletteId);
    }
    return AreaSharedDefaultScript(ctx, script_index);
}

u8 Area174OnScript(AreaScriptContext& ctx, u8 script_index) {
    if (script_index == 1u) {
        AreaSharedTriggerCellPalette(ctx, static_cast<u16>(ctx.player_cell_x), static_cast<u16>(ctx.player_cell_y),
                                     kMyriaPanelPaletteId);
    }
    return AreaSharedDefaultScript(ctx, script_index);
}

} // namespace

void RegisterAdultAreas(ProgramRegistry<AreaProgram>& registry) {
    for (const auto& desc : kAdultDescriptors) {
        AreaProgram prog{};
        prog.area_id = desc.id;
        prog.name = desc.name;
        prog.display_name = desc.display_name;
        prog.features = desc.features;
        prog.default_rail = desc.rail;
        prog.on_enter = AdultOnEnter;
        prog.on_tick = AdultOnTick;
        if (desc.id == kAreaIdShisuParch) {
            prog.on_area_script = Area130OnScript;
        } else if (desc.id == kAreaIdDesertOfDeath) {
            prog.on_area_script = Area189OnScript;
        } else if (desc.id == kAreaIdMyriaStationRoom) {
            prog.on_area_script = Area174OnScript;
        } else {
            prog.on_area_script = AreaSharedDefaultScript;
        }
        registry.Register(prog.area_id, prog.name, prog);
    }
}

} // namespace bof3::story
