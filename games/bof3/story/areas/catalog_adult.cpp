// [bof3:area.adult] Adult area descriptors and programs (AREA116..AREA200).
// Source: bof3-decomp src/overlays/area/area116/ .. area199/13/
#include <bof3/story/areas/area.hpp>

#include <array>

namespace bof3::story {
namespace {

using F = AreaFeatureFlags;

constexpr u32 kEventEnterAdultPrefix = 0x3000u;
constexpr u32 kEventShisuSpinFx = 0x3130u;
constexpr u32 kEventDesertSkyTick = 0x3189u;
constexpr u32 kEventMyriaPulseTick = 0x3174u;
constexpr u32 kEventFishingTick = 0x2000u;
constexpr u32 kFrameByteMask = 0xFFu;
constexpr i32 kDesertFixedCellShift = 8;

constexpr Cell kShisuCell{14u, 10u};
constexpr u16 kShisuPaletteId = 0x1Eu;
constexpr u16 kDesertSandPaletteId = 0x2Au;
constexpr u16 kMyriaPanelPaletteId = 0x34u;

constexpr AreaCameraRail kDesertRail{kDesert.min_x, kDesert.max_x,      kDesert.min_y,
                                     kDesert.max_y, kCamWorldMap.pitch, kCamWorldMap.yaw};

constexpr std::array<AreaDesc, kAdultAreaCount> kAdultDescriptors{{
    MakeArea(116u, "area116", "Emitai House", F::Interior, 32, 32, kCamInterior),
    MakeArea(117u, "area117", "Hidden Factory Entrance", F::Dungeon, 64, 64),
    MakeArea(118u, "area118", "Hidden Factory Rooms", F::Dungeon | F::HasCellPaletteFx, 64, 64, kCamInterior),
    MakeArea(119u, "area119", "Hidden Factory Huge Slug", F::Dungeon, 64, 64, kCamInterior),
    MakeArea(120u, "area120", "Cliff Gaist", F::Dungeon | F::HasCameraRails, 64, 64),
    MakeArea(121u, "area121", "Steel Beach Map", F::Dungeon | F::HasWorldReload, 80, 80),
    MakeArea(122u, "area122", "Yggdrasil Wyndia", F::Dungeon | F::HasCellPaletteFx, 64, 64),
    MakeArea(123u, "area123", "Yggdrasil Kombinat", F::Dungeon | F::HasCellPaletteFx, 64, 64),
    MakeArea(124u, "area124", "Lost Shore Battlefield", F::Dungeon, 64, 64),
    MakeArea(125u, "area125", "Desert Battlefield", F::Dungeon, 64, 64, kCamWorldMap),
    MakeArea(126u, "area126", "Kombinat Arrival", F::Village, 64, 64),
    MakeArea(127u, "area127", "Steel Grave", F::Dungeon | F::HasCameraRails, 80, 80),
    MakeArea(128u, "area128", "Machine Guild Dock", F::Village | F::HasCameraRails, 64, 64),
    MakeArea(129u, "area129", "Fishing Dauna", F::HasFishing, 48, 48),
    MakeArea(130u, "area130", "Parch", F::Village | F::HasCellPaletteFx, 64, 64),
    MakeArea(131u, "area131", "Zig Boat", F::Dungeon | F::HasCameraRails, 64, 64),
    MakeArea(132u, "area132", "Boat From Junk Town", F::Dungeon | F::HasCameraRails, 64, 64),
    MakeArea(133u, "area133", "Boat After Black Ship", F::Dungeon | F::HasCameraRails, 64, 64),
    MakeArea(134u, "area134", "Black Ship Ammonite", F::Dungeon | F::HasCellPaletteFx, 64, 64, kCamInterior),
    MakeArea(135u, "area135", "Black Ship Early", F::Dungeon, 64, 64, kCamInterior),
    MakeArea(136u, "area136", "Black Ship Boost Counter", F::Dungeon | F::HasCellPaletteFx, 64, 64, kCamInterior),
    MakeArea(137u, "area137", "Black Ship No Text", F::Dungeon, 64, 64, kCamInterior),
    MakeArea(138u, "area138", "Factory Outside", F::Dungeon, 64, 64),
    MakeArea(139u, "area139", "Factory Outside Second", F::Dungeon, 64, 64),
    MakeArea(140u, "area140", "Factory Block Room", F::Dungeon | F::HasWallTrail, 48, 48, kCamInterior),
    MakeArea(141u, "area141", "Ryu Dream First", F::Interior | F::HasCellPaletteFx, 48, 48, kCamInterior),
    MakeArea(142u, "area142", "Ryu Dream Last", F::Interior | F::HasCellPaletteFx, 48, 48, kCamInterior),
    MakeArea(143u, "area143", "Dragnier Surface", F::Village | F::HasCameraRails, 80, 80),
    MakeArea(144u, "area144", "Dragnier Elder Fight", F::Dungeon, 48, 48, kCamInterior),
    MakeArea(145u, "area145", "Colony Outside", F::Dungeon | F::HasCellPaletteFx, 80, 80),
    MakeArea(146u, "area146", "Container Yard", F::Dungeon | F::HasCameraRails, 96, 96),
    MakeArea(147u, "area147", "Caer Xhan Honey Room", F::Dungeon, 64, 64, kCamInterior),
    MakeArea(148u, "area148", "Caer Xhan Lift Area", F::Dungeon | F::HasCameraRails, 64, 64),
    MakeArea(149u, "area149", "Caer Xhan Lift Ride", F::Dungeon | F::HasCameraRails, 64, 64),
    MakeArea(150u, "area150", "Oasis", F::Village | F::HasWorldReload, 64, 64),
    MakeArea(151u, "area151", "Kombinat World Map", F::HasWorldReload, 96, 96),
    MakeArea(152u, "area152", "Dragnier World Map", F::HasWorldReload, 96, 96),
    MakeArea(153u, "area153", "Camp More", F::Interior, 32, 32, kCamInterior),
    MakeArea(154u, "area154", "Camp Even More", F::Interior, 32, 32, kCamInterior),
    MakeArea(155u, "area155", "Kombinat", F::Village, 64, 64),
    MakeArea(156u, "area156", "Zig Boat Arrival", F::Village | F::HasCameraRails, 64, 64),
    MakeArea(157u, "area157", "Caer Xhan Lock", F::Dungeon | F::HasCellPaletteFx, 48, 48, kCamInterior),
    MakeArea(158u, "area158", "Boss Lookalike Sample 1", F::Dungeon, 48, 48, kCamInterior),
    MakeArea(159u, "area159", "Boss Lookalike Sample 2", F::Dungeon, 48, 48, kCamInterior),
    MakeArea(160u, "area160", "Boss Lookalike Sample 3", F::Dungeon, 48, 48, kCamInterior),
    MakeArea(161u, "area161", "Boss Lookalike Sample 4", F::Dungeon, 48, 48, kCamInterior),
    MakeArea(162u, "area162", "Boss Lookalike Sample 5 6", F::Dungeon, 48, 48, kCamInterior),
    MakeArea(163u, "area163", "Boss Lookalike Sample 7", F::Dungeon, 48, 48, kCamInterior),
    MakeArea(164u, "area164", "Boss Lookalike Sample 8", F::Dungeon, 48, 48, kCamInterior),
    MakeArea(165u, "area165", "Boss Lookalike Sample 9", F::Dungeon, 48, 48, kCamInterior),
    MakeArea(166u, "area166", "Boss Lookalike Sample 10 11 12", F::Dungeon, 48, 48, kCamInterior),
    MakeArea(167u, "area167", "Myria Station Workers", F::Dungeon | F::HasCellPaletteFx, 64, 64, kCamInterior),
    MakeArea(168u, "area168", "Myria Station Main Hall", F::Dungeon | F::HasCameraRails, 80, 80, kCamInterior),
    MakeArea(169u, "area169", "Myria Station Heal", F::Interior, 48, 48, kCamInterior),
    MakeArea(170u, "area170", "Myria Station He Shells", F::Dungeon, 64, 64, kCamInterior),
    MakeArea(171u, "area171", "Myria Station Plant Room", F::Dungeon | F::HasCellPaletteFx, 64, 64, kCamInterior),
    MakeArea(172u, "area172", "Eden Teepo Fight", F::Dungeon | F::HasCellPaletteFx, 64, 64, kCamInterior),
    MakeArea(173u, "area173", "Myria Station After Samples", F::Dungeon | F::HasCameraRails, 96, 96, kCamInterior),
    MakeArea(174u, "area174", "Myria Station Myria Room", F::Dungeon | F::HasCellPaletteFx, 96, 96, kCamInterior),
    MakeArea(175u, "area175", "Fairy Village Dolphin", F::Village, 48, 48),
    MakeArea(176u, "area176", "Fairy Village 176", F::Village, 48, 48),
    MakeArea(177u, "area177", "Fairy Village 177", F::Village, 48, 48),
    MakeArea(178u, "area178", "Fairy Village 178", F::Village, 48, 48),
    MakeArea(179u, "area179", "Fairy Village 179", F::Village, 48, 48),
    MakeArea(180u, "area180", "Fairy Village 180", F::Village, 48, 48),
    MakeArea(181u, "area181", "Fairy Village 181", F::Village, 48, 48),
    MakeArea(182u, "area182", "Fairy Village 182", F::Village, 48, 48),
    MakeArea(183u, "area183", "Fairy Village 183", F::Village, 48, 48),
    MakeArea(184u, "area184", "Fairy Village 184", F::Village, 48, 48),
    MakeArea(185u, "area185", "Fairy Village 185", F::Village, 48, 48),
    MakeArea(186u, "area186", "Loop Elevator", F::Dungeon | F::HasCameraRails, 48, 48, kCamInterior),
    MakeArea(187u, "area187", "Adult Camp", F::Interior, 32, 32, kCamInterior),
    MakeArea(188u, "area188", "Black Ship", F::Dungeon | F::HasCameraRails, 80, 80),
    MakeArea(189u, "area189", "Desert of Death Map", F::Dungeon | F::HasCameraRails | F::HasCellPaletteFx, kDesertRail),
    MakeArea(190u, "area190", "Dev Room World", F::Interior, 32, 32, kCamInterior),
    MakeArea(191u, "area191", "Desert Camp First", F::Interior, 32, 32, kCamInterior),
    MakeArea(192u, "area192", "Desert Camp Second", F::Interior, 32, 32, kCamInterior),
    MakeArea(193u, "area193", "Desert Entrance Camp", F::Interior, 32, 32, kCamInterior),
    MakeArea(194u, "area194", "Kombinat Camp", F::Interior, 32, 32, kCamInterior),
    MakeArea(195u, "area195", "Mount Zublo Entrance Adult", F::Dungeon, 64, 64),
    MakeArea(196u, "area196", "Desert Manmo", F::Dungeon, 48, 48, kCamWorldMap),
    MakeArea(197u, "area197", "Myria Station Chimera", F::Dungeon | F::HasCellPaletteFx, 64, 64, kCamInterior),
    MakeArea(198u, "area198", "Myria Station Myria Fight", F::Dungeon | F::HasCellPaletteFx, 64, 64, kCamInterior),
    MakeArea(199u, "area199", "End Game Save", F::Interior | F::HasCameraRails, 192, 48),
    MakeArea(200u, "area200", "End Game Epilogue", F::Interior | F::HasCameraRails, 192, 48),
}};

[[nodiscard]] const AreaDesc* FindDescriptor(u32 area_id) noexcept {
    if (area_id < kAdultAreaMinId || area_id > kAdultAreaMaxId) {
        return nullptr;
    }
    return &kAdultDescriptors[area_id - kAdultAreaMinId];
}

void AdultOnEnter(AreaScriptContext& ctx) {
    ctx.triggered_events.push_back(kEventEnterAdultPrefix | ctx.area_id);
    u32 features = 0u;
    if (ctx.program != nullptr) {
        features = ctx.program->features;
    } else if (const auto* desc = FindDescriptor(ctx.area_id); desc != nullptr) {
        features = desc->features;
    }
    ctx.EmitAction(AreaAction::Entered(ctx.area_id, features));
    if (HasAreaFeature(features, F::HasWorldReload)) {
        ctx.EmitAction(AreaAction::WorldReload(ctx.area_id));
    }
    if (HasCustomAreaCallback(ctx.area_id)) {
        OnCustomAreaEnter(ctx);
    }
    if (ctx.area_id == Id(Area::DesertOfDeath) && !ctx.desert_nav.initialized) {
        ctx.desert_nav = DesertNavState{};
        if (ctx.player_cell_x != 0) {
            ctx.desert_nav.cell_x = ctx.player_cell_x;
            ctx.desert_nav.pos_x_fixed = ctx.player_cell_x << kDesertFixedCellShift;
        }
        if (ctx.player_cell_y != 0) {
            ctx.desert_nav.cell_y = ctx.player_cell_y;
            ctx.desert_nav.pos_y_fixed = ctx.player_cell_y << kDesertFixedCellShift;
        }
        ctx.player_cell_x = ctx.desert_nav.cell_x;
        ctx.player_cell_y = ctx.desert_nav.cell_y;
        ctx.desert_nav.camera_yaw = ctx.camera_yaw;
        ctx.desert_nav.initialized = true;
    }
    if (ctx.program != nullptr) {
        ApplyCameraRail(ctx, ctx.program->default_rail);
        return;
    }
    if (const auto* desc = FindDescriptor(ctx.area_id); desc != nullptr) {
        ApplyCameraRail(ctx, desc->rail);
    }
}

void AdultOnTick(AreaScriptContext& ctx) {
    ++ctx.frame_count;
    u32 features = 0u;
    AreaCameraRail rail{};
    if (ctx.program != nullptr) {
        features = ctx.program->features;
        rail = ctx.program->default_rail;
    } else if (const auto* desc = FindDescriptor(ctx.area_id); desc != nullptr) {
        features = desc->features;
        rail = desc->rail;
    } else {
        return;
    }
    if (HasAreaFeature(features, F::HasCameraRails)) {
        ApplyCameraRail(ctx, rail);
    }
    if (HasAreaFeature(features, F::HasWallTrail)) {
        EmitWallTrail(ctx, ctx.player_cell_x, ctx.player_cell_y);
    }
    if (HasAreaFeature(features, F::HasFishing)) {
        const u32 phase = ctx.frame_count & kFrameByteMask;
        ctx.triggered_events.push_back(kEventFishingTick | phase);
        ctx.EmitAction(AreaAction::Fishing(ctx.area_id, phase));
    }
    if (ctx.area_id == Id(Area::ParchShisu)) {
        const u32 phase = ctx.frame_count & kFrameByteMask;
        ctx.triggered_events.push_back(kEventShisuSpinFx);
        ctx.EmitAction(AreaAction::Fx(ctx.area_id, AreaFxKind::ShisuSpin, phase));
        ShisuCookingState spin_state{};
        spin_state.spin_frame = static_cast<u8>(phase);
        spin_state.parch_ring_active = true;
        EmitShisuParchSpinFx(spin_state, ctx.prim_emitter);
    } else if (ctx.area_id == Id(Area::DesertOfDeath)) {
        ctx.triggered_events.push_back(kEventDesertSkyTick);
        if (!ctx.desert_nav.initialized) {
            ctx.desert_nav.cell_x = ctx.player_cell_x != 0 ? ctx.player_cell_x : static_cast<i32>(kDesert.start.x);
            ctx.desert_nav.cell_y = ctx.player_cell_y != 0 ? ctx.player_cell_y : static_cast<i32>(kDesert.start.y);
            ctx.desert_nav.pos_x_fixed = ctx.desert_nav.cell_x << kDesertFixedCellShift;
            ctx.desert_nav.pos_y_fixed = ctx.desert_nav.cell_y << kDesertFixedCellShift;
            ctx.player_cell_x = ctx.desert_nav.cell_x;
            ctx.player_cell_y = ctx.desert_nav.cell_y;
            ctx.desert_nav.initialized = true;
        }
        const i32 dx = ctx.player_cell_x - ctx.desert_nav.cell_x;
        const i32 dy = ctx.player_cell_y - ctx.desert_nav.cell_y;
        ctx.desert_nav.camera_yaw = ctx.camera_yaw;
        StepDesertNavigation(ctx.desert_nav, dx, dy, 1u, ctx.prim_emitter);
        ctx.player_cell_x = ctx.desert_nav.cell_x;
        ctx.player_cell_y = ctx.desert_nav.cell_y;
        const u8 sky_phase = static_cast<u8>(ClassifyDesertSky(ctx.desert_nav.clock));
        const Cell pos{static_cast<u16>(std::max(0, ctx.desert_nav.cell_x)),
                       static_cast<u16>(std::max(0, ctx.desert_nav.cell_y))};
        ctx.EmitAction(
            AreaAction::Desert(ctx.area_id, pos, sky_phase, ctx.desert_nav.water, ctx.desert_nav.fatigue_hits));
        ctx.EmitAction(AreaAction::Fx(ctx.area_id, AreaFxKind::DesertSky, sky_phase));
        if (ctx.desert_nav.manmo_triggered) {
            ctx.EmitAction(AreaAction::Battle(Id(Area::DesertManmo), Id(Encounter::Manmo)));
        }
        EmitDesertCompassOverlay(ctx.desert_nav, ctx.prim_emitter);
    } else if (ctx.area_id == Id(Area::MyriaStationRoom)) {
        ctx.triggered_events.push_back(kEventMyriaPulseTick);
        ctx.EmitAction(AreaAction::Fx(ctx.area_id, AreaFxKind::MyriaPulse, ctx.frame_count & kFrameByteMask));
    }
    if (HasCustomAreaCallback(ctx.area_id)) {
        OnCustomAreaTick(ctx);
    }
}

u8 OnParchShisuScript(AreaScriptContext& ctx, u8 script_index) {
    if (script_index == 1u) {
        SetCellPalette(ctx, kShisuCell.x, kShisuCell.y, kShisuPaletteId);
    }
    return RunDefaultAreaScript(ctx, script_index);
}

u8 OnDesertOfDeathScript(AreaScriptContext& ctx, u8 script_index) {
    if (script_index == 1u) {
        SetCellPalette(ctx, kDesert.start.x, kDesert.start.y, kDesertSandPaletteId);
    }
    return RunDefaultAreaScript(ctx, script_index);
}

u8 OnMyriaStationRoomScript(AreaScriptContext& ctx, u8 script_index) {
    if (script_index == 1u) {
        SetCellPalette(ctx, static_cast<u16>(ctx.player_cell_x), static_cast<u16>(ctx.player_cell_y),
                       kMyriaPanelPaletteId);
    }
    return RunDefaultAreaScript(ctx, script_index);
}

u8 OnAdultCustomScript(AreaScriptContext& ctx, u8 script_index) {
    (void)RunCustomAreaScript(ctx, script_index);
    return RunDefaultAreaScript(ctx, script_index);
}

} // namespace

void RegisterAdultAreas(ProgramRegistry<AreaProgram>& registry) {
    for (const auto& desc : kAdultDescriptors) {
        AreaProgram prog{};
        prog.area_id = desc.id;
        prog.name = Str{desc.name};
        prog.display_name = Str{desc.display_name};
        prog.features = desc.features;
        prog.default_rail = desc.rail;
        prog.on_enter = AdultOnEnter;
        prog.on_tick = AdultOnTick;
        if (desc.id == Id(Area::ParchShisu)) {
            prog.on_area_script = OnParchShisuScript;
        } else if (desc.id == Id(Area::DesertOfDeath)) {
            prog.on_area_script = OnDesertOfDeathScript;
        } else if (desc.id == Id(Area::MyriaStationRoom)) {
            prog.on_area_script = OnMyriaStationRoomScript;
        } else if (HasCustomAreaCallback(desc.id)) {
            prog.on_area_script = OnAdultCustomScript;
        } else {
            prog.on_area_script = RunDefaultAreaScript;
        }
        registry.Register(prog.area_id, prog.name, prog);
    }
}

} // namespace bof3::story
