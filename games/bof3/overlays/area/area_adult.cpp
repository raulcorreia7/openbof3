#include <bof3/overlays/area/area_adult.hpp>

#include <algorithm>
#include <array>

namespace bof3::overlays {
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

constexpr u8 kShisuHorseradishBit = 1u << 0u;
constexpr u8 kShisuMackerelBit = 1u << 1u;
constexpr u8 kShisuAnglerBit = 1u << 2u;
constexpr u8 kShisuVinegarBit = 1u << 3u;
constexpr u8 kShisuFullRecipeMask = kShisuHorseradishBit | kShisuMackerelBit | kShisuAnglerBit | kShisuVinegarBit;
constexpr u8 kShisuCoreIngredientCount = 4u;
constexpr u8 kShisuMinGoodIngredients = 3u;

constexpr i32 kCompassHalfCircle = 2048;
constexpr i32 kCompassScreenCenterX = 160;
constexpr i32 kCompassScreenHalfW = 160;
constexpr i32 kCompassFovHalf = 512;
constexpr i32 kNorthStarScreenY = 36;
constexpr i32 kEveningStarScreenY = 48;
constexpr i32 kFakeStarScreenY = 42;
constexpr i32 kOasisGlowScreenY = 72;
constexpr i32 kOasisGlowAngleScale = 32;

constexpr f32 kParchRingOriginX = 140.0f;
constexpr f32 kParchRingOriginY = 90.0f;
constexpr f32 kParchRingRadius = 24.0f;
constexpr f32 kStarQuadSize = 4.0f;
constexpr i32 kOverlayOtZSky = 32;
constexpr i32 kOverlayOtZRing = 16;
constexpr u32 kOverlayLayerFx = 3u;
constexpr u8 kStarRed = 0xF0u;
constexpr u8 kStarGreen = 0xE8u;
constexpr u8 kStarBlue = 0xC0u;
constexpr u8 kRingCyan = 0xD0u;

struct AdultAreaDescriptor {
    u32 id;
    StrView name;
    StrView display_name;
    u32 features;
    AreaCameraRail rail;
};

constexpr std::array<AdultAreaDescriptor, kAdultAreaCount> kAdultDescriptors{{
    {116u, "area116", "Emitai House", Flag(AreaFeatureFlags::Interior), {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {117u,
     "area117",
     "Hidden Factory Entrance",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {118u,
     "area118",
     "Hidden Factory Rooms",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCellPaletteFx),
     {0, 64, 0, 64, kInteriorPitch, kDefaultYaw}},
    {119u,
     "area119",
     "Hidden Factory Huge Slug",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 64, 0, 64, kInteriorPitch, kDefaultYaw}},
    {120u,
     "area120",
     "Cliff Gaist",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCameraRails),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {121u,
     "area121",
     "Steel Beach Map",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasWorldReload),
     {0, 80, 0, 80, kDefaultPitch, kDefaultYaw}},
    {122u,
     "area122",
     "Yggdrasil Wyndia",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCellPaletteFx),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {123u,
     "area123",
     "Yggdrasil Kombinat",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCellPaletteFx),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {124u,
     "area124",
     "Lost Shore Battlefield",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {125u, "area125", "Desert Battlefield", Flag(AreaFeatureFlags::Dungeon), {0, 64, 0, 64, kDesertPitch, kDefaultYaw}},
    {126u, "area126", "Kombinat Arrival", Flag(AreaFeatureFlags::Village), {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {127u,
     "area127",
     "Steel Grave",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCameraRails),
     {0, 80, 0, 80, kDefaultPitch, kDefaultYaw}},
    {128u,
     "area128",
     "Machine Guild Dock",
     Flag(AreaFeatureFlags::Village) | Flag(AreaFeatureFlags::HasCameraRails),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {129u, "area129", "Fishing Dauna", Flag(AreaFeatureFlags::HasFishing), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {130u,
     "area130",
     "Parch",
     Flag(AreaFeatureFlags::Village) | Flag(AreaFeatureFlags::HasCellPaletteFx),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {131u,
     "area131",
     "Zig Boat",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCameraRails),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {132u,
     "area132",
     "Boat From Junk Town",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCameraRails),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {133u,
     "area133",
     "Boat After Black Ship",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCameraRails),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {134u,
     "area134",
     "Black Ship Ammonite",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCellPaletteFx),
     {0, 64, 0, 64, kInteriorPitch, kDefaultYaw}},
    {135u, "area135", "Black Ship Early", Flag(AreaFeatureFlags::Dungeon), {0, 64, 0, 64, kInteriorPitch, kDefaultYaw}},
    {136u,
     "area136",
     "Black Ship Boost Counter",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCellPaletteFx),
     {0, 64, 0, 64, kInteriorPitch, kDefaultYaw}},
    {137u,
     "area137",
     "Black Ship No Text",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 64, 0, 64, kInteriorPitch, kDefaultYaw}},
    {138u, "area138", "Factory Outside", Flag(AreaFeatureFlags::Dungeon), {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {139u,
     "area139",
     "Factory Outside Second",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {140u,
     "area140",
     "Factory Block Room",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasWallTrail),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {141u,
     "area141",
     "Ryu Dream First",
     Flag(AreaFeatureFlags::Interior) | Flag(AreaFeatureFlags::HasCellPaletteFx),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {142u,
     "area142",
     "Ryu Dream Last",
     Flag(AreaFeatureFlags::Interior) | Flag(AreaFeatureFlags::HasCellPaletteFx),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {143u,
     "area143",
     "Dragnier Surface",
     Flag(AreaFeatureFlags::Village) | Flag(AreaFeatureFlags::HasCameraRails),
     {0, 80, 0, 80, kDefaultPitch, kDefaultYaw}},
    {144u,
     "area144",
     "Dragnier Elder Fight",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {145u,
     "area145",
     "Colony Outside",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCellPaletteFx),
     {0, 80, 0, 80, kDefaultPitch, kDefaultYaw}},
    {146u,
     "area146",
     "Container Yard",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCameraRails),
     {0, 96, 0, 96, kDefaultPitch, kDefaultYaw}},
    {147u,
     "area147",
     "Caer Xhan Honey Room",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 64, 0, 64, kInteriorPitch, kDefaultYaw}},
    {148u,
     "area148",
     "Caer Xhan Lift Area",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCameraRails),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {149u,
     "area149",
     "Caer Xhan Lift Ride",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCameraRails),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {150u,
     "area150",
     "Oasis",
     Flag(AreaFeatureFlags::Village) | Flag(AreaFeatureFlags::HasWorldReload),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {151u,
     "area151",
     "Kombinat World Map",
     Flag(AreaFeatureFlags::HasWorldReload),
     {0, 96, 0, 96, kDefaultPitch, kDefaultYaw}},
    {152u,
     "area152",
     "Dragnier World Map",
     Flag(AreaFeatureFlags::HasWorldReload),
     {0, 96, 0, 96, kDefaultPitch, kDefaultYaw}},
    {153u, "area153", "Camp More", Flag(AreaFeatureFlags::Interior), {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {154u, "area154", "Camp Even More", Flag(AreaFeatureFlags::Interior), {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {155u, "area155", "Kombinat", Flag(AreaFeatureFlags::Village), {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {156u,
     "area156",
     "Zig Boat Arrival",
     Flag(AreaFeatureFlags::Village) | Flag(AreaFeatureFlags::HasCameraRails),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {157u,
     "area157",
     "Caer Xhan Lock",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCellPaletteFx),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {158u,
     "area158",
     "Boss Lookalike Sample 1",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {159u,
     "area159",
     "Boss Lookalike Sample 2",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {160u,
     "area160",
     "Boss Lookalike Sample 3",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {161u,
     "area161",
     "Boss Lookalike Sample 4",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {162u,
     "area162",
     "Boss Lookalike Sample 5 6",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {163u,
     "area163",
     "Boss Lookalike Sample 7",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {164u,
     "area164",
     "Boss Lookalike Sample 8",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {165u,
     "area165",
     "Boss Lookalike Sample 9",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {166u,
     "area166",
     "Boss Lookalike Sample 10 11 12",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {167u,
     "area167",
     "Myria Station Workers",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCellPaletteFx),
     {0, 64, 0, 64, kInteriorPitch, kDefaultYaw}},
    {168u,
     "area168",
     "Myria Station Main Hall",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCameraRails),
     {0, 80, 0, 80, kInteriorPitch, kDefaultYaw}},
    {169u,
     "area169",
     "Myria Station Heal",
     Flag(AreaFeatureFlags::Interior),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {170u,
     "area170",
     "Myria Station He Shells",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 64, 0, 64, kInteriorPitch, kDefaultYaw}},
    {171u,
     "area171",
     "Myria Station Plant Room",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCellPaletteFx),
     {0, 64, 0, 64, kInteriorPitch, kDefaultYaw}},
    {172u,
     "area172",
     "Eden Teepo Fight",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCellPaletteFx),
     {0, 64, 0, 64, kInteriorPitch, kDefaultYaw}},
    {173u,
     "area173",
     "Myria Station After Samples",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCameraRails),
     {0, 96, 0, 96, kInteriorPitch, kDefaultYaw}},
    {174u,
     "area174",
     "Myria Station Myria Room",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCellPaletteFx),
     {0, 96, 0, 96, kInteriorPitch, kDefaultYaw}},
    {175u,
     "area175",
     "Fairy Village Dolphin",
     Flag(AreaFeatureFlags::Village),
     {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {176u, "area176", "Fairy Village 176", Flag(AreaFeatureFlags::Village), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {177u, "area177", "Fairy Village 177", Flag(AreaFeatureFlags::Village), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {178u, "area178", "Fairy Village 178", Flag(AreaFeatureFlags::Village), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {179u, "area179", "Fairy Village 179", Flag(AreaFeatureFlags::Village), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {180u, "area180", "Fairy Village 180", Flag(AreaFeatureFlags::Village), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {181u, "area181", "Fairy Village 181", Flag(AreaFeatureFlags::Village), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {182u, "area182", "Fairy Village 182", Flag(AreaFeatureFlags::Village), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {183u, "area183", "Fairy Village 183", Flag(AreaFeatureFlags::Village), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {184u, "area184", "Fairy Village 184", Flag(AreaFeatureFlags::Village), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {185u, "area185", "Fairy Village 185", Flag(AreaFeatureFlags::Village), {0, 48, 0, 48, kDefaultPitch, kDefaultYaw}},
    {186u,
     "area186",
     "Loop Elevator",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCameraRails),
     {0, 48, 0, 48, kInteriorPitch, kDefaultYaw}},
    {187u, "area187", "Adult Camp", Flag(AreaFeatureFlags::Interior), {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {188u,
     "area188",
     "Black Ship",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCameraRails),
     {0, 80, 0, 80, kDefaultPitch, kDefaultYaw}},
    {189u,
     "area189",
     "Desert of Death Map",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCameraRails) |
         Flag(AreaFeatureFlags::HasCellPaletteFx),
     {kDesertOverlayMinX, kDesertOverlayMaxX, kDesertOverlayMinY, kDesertOverlayMaxY, kDesertPitch, kDefaultYaw}},
    {190u, "area190", "Dev Room World", Flag(AreaFeatureFlags::Interior), {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {191u,
     "area191",
     "Desert Camp First",
     Flag(AreaFeatureFlags::Interior),
     {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {192u,
     "area192",
     "Desert Camp Second",
     Flag(AreaFeatureFlags::Interior),
     {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {193u,
     "area193",
     "Desert Entrance Camp",
     Flag(AreaFeatureFlags::Interior),
     {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {194u, "area194", "Kombinat Camp", Flag(AreaFeatureFlags::Interior), {0, 32, 0, 32, kInteriorPitch, kDefaultYaw}},
    {195u,
     "area195",
     "Mount Zublo Entrance Adult",
     Flag(AreaFeatureFlags::Dungeon),
     {0, 64, 0, 64, kDefaultPitch, kDefaultYaw}},
    {196u, "area196", "Desert Manmo", Flag(AreaFeatureFlags::Dungeon), {0, 48, 0, 48, kDesertPitch, kDefaultYaw}},
    {197u,
     "area197",
     "Myria Station Chimera",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCellPaletteFx),
     {0, 64, 0, 64, kInteriorPitch, kDefaultYaw}},
    {198u,
     "area198",
     "Myria Station Myria Fight",
     Flag(AreaFeatureFlags::Dungeon) | Flag(AreaFeatureFlags::HasCellPaletteFx),
     {0, 64, 0, 64, kInteriorPitch, kDefaultYaw}},
    {199u,
     "area199",
     "End Game Save",
     Flag(AreaFeatureFlags::Interior) | Flag(AreaFeatureFlags::HasCameraRails),
     {0, 192, 0, 48, kDefaultPitch, kDefaultYaw}},
    {200u,
     "area200",
     "End Game Epilogue",
     Flag(AreaFeatureFlags::Interior) | Flag(AreaFeatureFlags::HasCameraRails),
     {0, 192, 0, 48, kDefaultPitch, kDefaultYaw}},
}};

[[nodiscard]] const AdultAreaDescriptor* FindDescriptor(u32 area_id) noexcept {
    if (area_id < kAdultAreaMinId || area_id > kAdultAreaMaxId) {
        return nullptr;
    }
    return &kAdultDescriptors[area_id - kAdultAreaMinId];
}

[[nodiscard]] i32 WrapSignedAngle(i32 delta) noexcept {
    i32 wrapped = delta & kDesertCompassMask;
    if (wrapped >= kCompassHalfCircle) {
        wrapped -= kDesertCompassCircle;
    }
    return wrapped;
}

[[nodiscard]] DesertStarPoint ProjectStar(i32 target_angle, i32 camera_yaw, i32 screen_y) noexcept {
    const i32 delta = WrapSignedAngle(target_angle - camera_yaw);
    if (delta < -kCompassFovHalf || delta > kCompassFovHalf) {
        return {.screen_x = 0, .screen_y = screen_y, .visible = false};
    }
    const i32 sx = kCompassScreenCenterX + (delta * kCompassScreenHalfW) / kCompassFovHalf;
    return {.screen_x = sx, .screen_y = screen_y, .visible = true};
}

void EmitStarQuad(PsxPrimEmitter* emitter, const DesertStarPoint& pt) {
    if (emitter == nullptr || !pt.visible) {
        return;
    }
    const f32 x = static_cast<f32>(pt.screen_x);
    const f32 y = static_cast<f32>(pt.screen_y);
    const std::array<PsxVertex, kPsxQuadVertexCount> quad{{
        {.position = {x, y, 0.0f}, .r = kStarRed, .g = kStarGreen, .b = kStarBlue},
        {.position = {x + kStarQuadSize, y, 0.0f}, .r = kStarRed, .g = kStarGreen, .b = kStarBlue},
        {.position = {x, y + kStarQuadSize, 0.0f}, .r = kStarRed, .g = kStarGreen, .b = kStarBlue},
        {.position = {x + kStarQuadSize, y + kStarQuadSize, 0.0f}, .r = kStarRed, .g = kStarGreen, .b = kStarBlue},
    }};
    emitter->EmitPolyG4(quad, kOverlayOtZSky, kOverlayLayerFx, true, PsxAbrMode::Additive, true);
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
    if (desc == nullptr) {
        return;
    }
    if ((desc->features & Flag(AreaFeatureFlags::HasCameraRails)) != 0u) {
        AreaSharedApplyCameraRail(ctx, desc->rail);
    }
    if ((desc->features & Flag(AreaFeatureFlags::HasWallTrail)) != 0u) {
        AreaSharedEmitWallTrail(ctx, ctx.player_cell_x, ctx.player_cell_y);
    }
    if ((desc->features & Flag(AreaFeatureFlags::HasFishing)) != 0u) {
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
        const DesertStarCompass compass = ComputeDesertCompass(nav);
        EmitStarQuad(ctx.prim_emitter, compass.north_star);
        EmitStarQuad(ctx.prim_emitter, compass.evening_star);
        EmitStarQuad(ctx.prim_emitter, compass.fake_star);
    } else if (ctx.area_id == kAreaIdMyriaStationRoom) {
        ctx.triggered_events.push_back(kEventMyriaPulseTick);
    }
}

u8 Area130OnScript(AreaScriptContext& ctx, u8 script_index) {
    if (script_index == 1u) {
        AreaSharedTriggerCellPalette(ctx, kShisuCellX, kShisuCellY, kShisuPaletteId);
    }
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

void ShisuAddIngredient(ShisuCookingState& state, ShisuIngredient ingredient) noexcept {
    switch (ingredient) {
    case ShisuIngredient::Horseradish:
        state.ingredient_mask |= kShisuHorseradishBit;
        break;
    case ShisuIngredient::Mackerel:
        state.ingredient_mask |= kShisuMackerelBit;
        break;
    case ShisuIngredient::Angler:
        state.ingredient_mask |= kShisuAnglerBit;
        break;
    case ShisuIngredient::Vinegar:
        state.ingredient_mask |= kShisuVinegarBit;
        break;
    case ShisuIngredient::ShalySeed:
        ++state.shaly_seed_count;
        break;
    case ShisuIngredient::BadHerb:
        ++state.bad_herb_count;
        break;
    case ShisuIngredient::None:
        break;
    }
}

ShisuDishGrade ShisuEvaluateDish(ShisuCookingState& state) noexcept {
    if (state.bad_herb_count > 0u) {
        state.grade = ShisuDishGrade::Failed;
        return state.grade;
    }
    if ((state.ingredient_mask & kShisuFullRecipeMask) == kShisuFullRecipeMask) {
        state.grade = ShisuDishGrade::Perfect;
        state.parch_ring_active = true;
        return state.grade;
    }
    u8 count = 0u;
    for (u8 bit = 0u; bit < kShisuCoreIngredientCount; ++bit) {
        if ((state.ingredient_mask & static_cast<u8>(1u << bit)) != 0u) {
            ++count;
        }
    }
    state.grade = count >= kShisuMinGoodIngredients ? ShisuDishGrade::Good : ShisuDishGrade::Failed;
    return state.grade;
}

void Area130EmitParchSpinFx(ShisuCookingState& state, PsxPrimEmitter* emitter) {
    ++state.spin_frame;
    if (emitter == nullptr) {
        return;
    }
    const f32 offset = static_cast<f32>(state.spin_frame & 0x0Fu);
    const std::array<PsxVertex, kPsxTriVertexCount> spin_tri{{
        {.position = {kParchRingOriginX + offset, kParchRingOriginY - kParchRingRadius, 0.0f},
         .r = kRingCyan,
         .g = kStarGreen,
         .b = kStarRed},
        {.position = {kParchRingOriginX + kParchRingRadius, kParchRingOriginY + kParchRingRadius, 0.0f},
         .r = kStarBlue,
         .g = kRingCyan,
         .b = kStarGreen},
        {.position = {kParchRingOriginX - kParchRingRadius, kParchRingOriginY + kParchRingRadius, 0.0f},
         .r = kStarGreen,
         .g = kStarBlue,
         .b = kRingCyan},
    }};
    emitter->EmitPolyG3(spin_tri, kOverlayOtZRing, kOverlayLayerFx, true, PsxAbrMode::Additive, true);

    if (state.parch_ring_active) {
        const std::array<PsxVertex, kPsxQuadVertexCount> ring_quad{{
            {.position = {kParchRingOriginX - kParchRingRadius, kParchRingOriginY - kParchRingRadius, 0.0f},
             .r = kRingCyan,
             .g = kRingCyan,
             .b = kStarRed},
            {.position = {kParchRingOriginX + kParchRingRadius, kParchRingOriginY - kParchRingRadius, 0.0f},
             .r = kRingCyan,
             .g = kRingCyan,
             .b = kStarRed},
            {.position = {kParchRingOriginX - kParchRingRadius, kParchRingOriginY + kParchRingRadius, 0.0f},
             .r = kRingCyan,
             .g = kRingCyan,
             .b = kStarRed},
            {.position = {kParchRingOriginX + kParchRingRadius, kParchRingOriginY + kParchRingRadius, 0.0f},
             .r = kRingCyan,
             .g = kRingCyan,
             .b = kStarRed},
        }};
        emitter->EmitPolyG4(ring_quad, kOverlayOtZRing, kOverlayLayerFx, true, PsxAbrMode::HalfAlpha, true);
    }
}

DesertSkyPhase ClassifyDesertSky(u16 clock) noexcept {
    const u16 wrapped = static_cast<u16>(clock % kDesertOverlayDayLength);
    if (wrapped < kDesertOverlayDawnTick) {
        return DesertSkyPhase::Night;
    }
    if (wrapped < kDesertOverlayDayTick) {
        return DesertSkyPhase::Dawn;
    }
    if (wrapped < kDesertOverlayDuskTick) {
        return DesertSkyPhase::Day;
    }
    return DesertSkyPhase::Dusk;
}

DesertStarCompass ComputeDesertCompass(const DesertNavState& nav) noexcept {
    DesertStarCompass out{};
    out.north_star = ProjectStar(kDesertNorthStarAngle, nav.camera_yaw, kNorthStarScreenY);
    out.evening_star = ProjectStar(kDesertEveningStarAngle, nav.camera_yaw, kEveningStarScreenY);
    out.fake_star = ProjectStar(kDesertFakeStarAngle, nav.camera_yaw, kFakeStarScreenY);
    const i32 oasis_angle = (nav.cell_x - kDesertOverlayStartX) * kOasisGlowAngleScale;
    out.oasis_glow = ProjectStar(oasis_angle, nav.camera_yaw, kOasisGlowScreenY);
    return out;
}

void StepDesertNavigation(DesertNavState& nav, i32 dx, i32 dy, u16 clock_advance, PsxPrimEmitter* emitter) {
    nav.cell_x = std::clamp(nav.cell_x + dx, kDesertOverlayMinX, kDesertOverlayMaxX);
    nav.cell_y = std::clamp(nav.cell_y + dy, kDesertOverlayMinY, kDesertOverlayMaxY);

    const u32 next_clock = static_cast<u32>(nav.clock) + clock_advance;
    nav.days_elapsed = static_cast<u16>(nav.days_elapsed + (next_clock / kDesertOverlayDayLength));
    nav.clock = static_cast<u16>(next_clock % kDesertOverlayDayLength);

    const DesertSkyPhase phase = ClassifyDesertSky(nav.clock);
    const u16 drain = (phase == DesertSkyPhase::Day) ? kDesertOverlayDayWaterDrain : kDesertOverlayNightWaterDrain;
    if (nav.water > drain) {
        nav.water = static_cast<u16>(nav.water - drain);
    } else {
        nav.water = 0u;
        ++nav.fatigue_hits;
        ++nav.hp_drain_ticks;
    }

    if (nav.cell_x >= kDesertOverlayManmoMinX && nav.cell_x <= kDesertOverlayManmoMaxX &&
        nav.cell_y <= kDesertOverlayManmoMaxY) {
        nav.manmo_triggered = true;
    }

    if (phase == DesertSkyPhase::Night && emitter != nullptr) {
        const DesertStarCompass compass = ComputeDesertCompass(nav);
        EmitStarQuad(emitter, compass.north_star);
        EmitStarQuad(emitter, compass.evening_star);
        EmitStarQuad(emitter, compass.fake_star);
        EmitStarQuad(emitter, compass.oasis_glow);
    }
}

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

} // namespace bof3::overlays
