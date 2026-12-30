// [bof3:area.shared] Shared area tick helpers, multi-zone camera rails, and Act 1 / Childhood catalogs
// (AREA000..AREA115). Source: bof3-decomp src/overlays/area/area000/13/ .. area115/, src/overlays/area/shared/
#include <bof3/story/areas/area.hpp>
#include <bof3/story/scenarios/scenario.hpp>

#include <array>
#include <span>

namespace bof3::story {
namespace {

constexpr i16 kCameraStep = 22;
constexpr u32 kEventBaseWallTrail = 0x9000u;
constexpr u32 kEventBaseAreaScript = 0xA000u;
constexpr u16 kWallTrailPaletteId = 0x10u;
constexpr u32 kAreaIdByteMask = 0xFFu;
constexpr u32 kAreaIdEventShift = 8u;
constexpr f32 kCamDistDefault = 35.15625f;
constexpr f32 kCamDistTight = 30.0f;
constexpr f32 kCamDistWide = 40.0f;

// Multi-zone retail camera rails for key story, dungeon, village, and boss areas.
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea000{{
    {0, 28, 0, 64, -682, 512, kCamDistDefault, false},
    {29, 48, 0, 64, -620, 560, kCamDistTight, false},
    {49, 64, 0, 64, -700, 480, kCamDistWide, false},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea004{{
    {0, 32, 0, 48, -600, 512, kCamDistTight, false},
    {33, 64, 0, 48, -660, 480, kCamDistDefault, false},
    {65, 112, 0, 48, -720, 540, kCamDistWide, false},
}};
constexpr std::array<AreaCameraZoneSpec, 2u> kCamZonesArea005{{
    {0, 20, 0, 48, -560, 512, kCamDistTight, false},
    {21, 48, 0, 48, -660, 540, kCamDistDefault, false},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea008{{
    {0, 22, 0, 64, -660, 480, kCamDistDefault, false},
    {23, 44, 0, 64, -710, 512, kCamDistWide, false},
    {45, 64, 0, 64, -620, 560, kCamDistDefault, false},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea015{{
    {0, 32, 0, 96, -682, 512, kCamDistDefault, false},
    {33, 64, 48, 96, -640, 540, kCamDistDefault, false},
    {33, 64, 0, 47, -580, 480, kCamDistTight, false},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea022{{
    {0, 32, 0, 80, -640, 480, kCamDistTight, false},
    {33, 64, 0, 80, -620, 512, kCamDistDefault, false},
    {65, 96, 0, 80, -580, 540, kCamDistTight, false},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea024{{
    {80, 128, 0, 40, -600, 512, kCamDistTight, false},
    {32, 79, 0, 96, -650, 480, kCamDistDefault, false},
    {0, 31, 0, 96, -682, 540, kCamDistWide, false},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea026{{
    {0, 32, 0, 96, -620, 512, kCamDistTight, false},
    {33, 64, 0, 96, -682, 480, kCamDistDefault, false},
    {65, 96, 0, 96, -640, 550, kCamDistWide, false},
}};
constexpr std::array<AreaCameraZoneSpec, 2u> kCamZonesArea027{{
    {0, 32, 0, 48, -560, 512, kCamDistTight, false},
    {33, 80, 0, 48, -600, 480, kCamDistDefault, false},
}};
constexpr std::array<AreaCameraZoneSpec, 2u> kCamZonesArea028{{
    {0, 32, 0, 64, -700, 512, kCamDistWide, false},
    {33, 64, 0, 64, -640, 550, kCamDistDefault, false},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea035{{
    {0, 32, 0, 80, -682, 490, kCamDistDefault, false},
    {33, 56, 0, 80, -640, 512, kCamDistTight, false},
    {57, 96, 0, 80, -700, 540, kCamDistWide, false},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea037{{
    {0, 32, 32, 64, -682, 512, kCamDistDefault, false},
    {0, 64, 16, 31, -640, 540, kCamDistWide, false},
    {0, 64, 0, 15, -600, 480, kCamDistTight, false},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea039{{
    {0, 32, 32, 64, -560, 512, kCamDistTight, false},
    {33, 64, 24, 64, -580, 480, kCamDistDefault, false},
    {0, 96, 0, 23, -540, 512, kCamDistTight, false},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea040{{
    {0, 28, 0, 64, -620, 512, kCamDistTight, false},
    {29, 48, 0, 64, -650, 550, kCamDistDefault, false},
    {49, 64, 0, 64, -600, 480, kCamDistTight, false},
}};
constexpr std::array<AreaCameraZoneSpec, 2u> kCamZonesArea042{{
    {0, 32, 0, 64, -682, 512, kCamDistDefault, false},
    {33, 64, 0, 64, -720, 540, kCamDistWide, false},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea048{{
    {0, 64, 0, 48, -682, 512, kCamDistDefault, false},
    {65, 112, 0, 48, -640, 480, kCamDistDefault, false},
    {113, 160, 0, 48, -740, 512, kCamDistWide, false},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea052{{
    {0, 48, 0, 64, -620, 512, kCamDistDefault, false},
    {49, 96, 0, 64, -660, 480, kCamDistDefault, false},
    {97, 160, 0, 64, -600, 540, kCamDistTight, false},
}};
constexpr std::array<AreaCameraZoneSpec, 2u> kCamZonesArea056{{
    {0, 32, 0, 64, -620, 512, kCamDistTight, false},
    {33, 64, 0, 64, -580, 480, kCamDistTight, false},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea057{{
    {0, 32, 48, 96, -682, 512, kCamDistDefault, false},
    {33, 64, 32, 96, -660, 540, kCamDistWide, false},
    {0, 64, 0, 31, -620, 490, kCamDistDefault, false},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea077{{
    {0, 64, 32, 80, -620, 512, kCamDistTight, false},
    {65, 108, 24, 64, -650, 480, kCamDistDefault, false},
    {109, 144, 0, 32, -700, 512, kCamDistWide, false},
}};
constexpr std::array<AreaCameraZoneSpec, 2u> kCamZonesArea080{{
    {0, 36, 0, 48, -640, 512, kCamDistDefault, false},
    {37, 80, 0, 48, -700, 512, kCamDistWide, true},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea082{{
    {0, 48, 48, 96, -682, 512, kCamDistDefault, false},
    {49, 96, 48, 96, -720, 480, kCamDistWide, false},
    {0, 96, 0, 47, -640, 540, kCamDistWide, false},
}};
constexpr std::array<AreaCameraZoneSpec, 2u> kCamZonesArea098{{
    {0, 24, 0, 48, -560, 512, kCamDistTight, false},
    {25, 64, 0, 48, -600, 512, kCamDistDefault, true},
}};
constexpr std::array<AreaCameraZoneSpec, 2u> kCamZonesArea100{{
    {0, 16, 0, 32, -560, 512, kCamDistTight, false},
    {17, 32, 0, 32, -620, 480, kCamDistDefault, false},
}};
constexpr std::array<AreaCameraZoneSpec, 2u> kCamZonesArea103{{
    {0, 32, 0, 64, -620, 512, kCamDistDefault, false},
    {33, 64, 0, 64, -700, 540, kCamDistWide, false},
}};
constexpr std::array<AreaCameraZoneSpec, 2u> kCamZonesArea106{{
    {0, 32, 0, 64, -620, 512, kCamDistTight, false},
    {33, 64, 0, 64, -660, 480, kCamDistDefault, false},
}};
constexpr std::array<AreaCameraZoneSpec, 2u> kCamZonesArea107{{
    {0, 32, 0, 64, -620, 512, kCamDistDefault, false},
    {33, 64, 0, 64, -680, 540, kCamDistWide, false},
}};
constexpr std::array<AreaCameraZoneSpec, 2u> kCamZonesArea111{{
    {0, 32, 0, 64, -620, 512, kCamDistDefault, false},
    {33, 64, 0, 64, -682, 480, kCamDistWide, false},
}};
constexpr std::array<AreaCameraZoneSpec, 2u> kCamZonesArea118{{
    {0, 48, 0, 64, -560, 512, kCamDistTight, false},
    {49, 96, 0, 64, -600, 540, kCamDistDefault, false},
}};
constexpr std::array<AreaCameraZoneSpec, 2u> kCamZonesArea119{{
    {0, 48, 0, 80, -580, 512, kCamDistTight, false},
    {49, 96, 0, 80, -640, 480, kCamDistDefault, false},
}};
constexpr std::array<AreaCameraZoneSpec, 2u> kCamZonesArea120{{
    {0, 32, 0, 64, -682, 512, kCamDistDefault, false},
    {33, 64, 0, 64, -720, 480, kCamDistWide, false},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea127{{
    {0, 28, 0, 80, -660, 512, kCamDistDefault, false},
    {29, 56, 0, 80, -700, 480, kCamDistWide, false},
    {57, 80, 0, 80, -640, 540, kCamDistDefault, false},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea128{{
    {0, 32, 0, 64, -682, 512, kCamDistDefault, false},
    {33, 64, 0, 64, -640, 550, kCamDistWide, false},
    {65, 96, 0, 64, -600, 480, kCamDistDefault, false},
}};
constexpr std::array<AreaCameraZoneSpec, 2u> kCamZonesArea131{{
    {0, 32, 0, 64, -660, 512, kCamDistDefault, false},
    {33, 64, 0, 64, -720, 480, kCamDistWide, false},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea143{{
    {0, 32, 0, 80, -682, 512, kCamDistDefault, false},
    {33, 56, 0, 80, -640, 540, kCamDistDefault, false},
    {57, 80, 0, 80, -600, 480, kCamDistTight, false},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea146{{
    {0, 32, 0, 96, -640, 512, kCamDistDefault, false},
    {33, 64, 0, 96, -682, 480, kCamDistWide, false},
    {65, 96, 0, 96, -600, 540, kCamDistTight, false},
}};
constexpr std::array<AreaCameraZoneSpec, 2u> kCamZonesArea148{{
    {0, 32, 0, 64, -682, 512, kCamDistDefault, false},
    {33, 64, 0, 64, -740, 480, kCamDistWide, false},
}};
constexpr std::array<AreaCameraZoneSpec, 2u> kCamZonesArea149{{
    {0, 32, 0, 64, -700, 512, kCamDistWide, false},
    {33, 64, 0, 64, -760, 540, kCamDistWide, true},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea168{{
    {0, 28, 0, 80, -560, 512, kCamDistTight, false},
    {29, 56, 0, 80, -620, 480, kCamDistDefault, false},
    {57, 80, 0, 80, -660, 540, kCamDistWide, false},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea173{{
    {0, 32, 0, 128, -580, 512, kCamDistTight, false},
    {33, 64, 0, 128, -640, 480, kCamDistDefault, false},
    {65, 96, 0, 128, -682, 512, kCamDistWide, false},
}};
constexpr std::array<AreaCameraZoneSpec, 2u> kCamZonesArea174{{
    {0, 40, 0, 96, -580, 512, kCamDistDefault, false},
    {41, 96, 0, 96, -680, 512, kCamDistWide, false},
}};
constexpr std::array<AreaCameraZoneSpec, 2u> kCamZonesArea186{{
    {0, 48, 0, 24, -560, 512, kCamDistTight, true},
    {0, 48, 25, 48, -600, 512, kCamDistTight, true},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea188{{
    {0, 28, 0, 80, -640, 512, kCamDistDefault, false},
    {29, 56, 0, 80, -682, 480, kCamDistWide, false},
    {57, 80, 0, 80, -600, 540, kCamDistTight, false},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea189{{
    {kDesert.min_x, kDesert.manmo_min_x - 1, kDesert.min_y, kDesert.max_y, -740, 512, kCamDistWide, false},
    {kDesert.manmo_min_x, kDesert.max_x, kDesert.min_y, kDesert.manmo_max_y, -700, 512, kCamDistWide, false},
    {kDesert.min_x, kDesert.max_x, kDesert.manmo_max_y + 1, kDesert.max_y, -740, 512, kCamDistWide, false},
}};
constexpr std::array<AreaCameraZoneSpec, 2u> kCamZonesArea198{{
    {0, 32, 0, 64, -600, 512, kCamDistDefault, false},
    {33, 64, 0, 64, -680, 512, kCamDistWide, false},
}};
constexpr std::array<AreaCameraZoneSpec, 3u> kCamZonesArea199{{
    {0, 64, 0, 48, -810, 512, kCamDistWide, false},
    {65, 140, 0, 48, -682, 512, kCamDistWide, false},
    {141, 192, 0, 48, -740, 300, kCamDistWide, false},
}};

[[nodiscard]] bool RailsEqual(const AreaCameraRail& a, const AreaCameraRail& b) noexcept {
    return a.min_x == b.min_x && a.max_x == b.max_x && a.min_y == b.min_y && a.max_y == b.max_y &&
           a.target_pitch == b.target_pitch && a.target_yaw == b.target_yaw;
}

[[nodiscard]] AreaCameraRail ResolveActiveRail(const AreaScriptContext& ctx, const AreaCameraRail& fallback,
                                               const AreaCameraRail* stock_rail) noexcept {
    if (stock_rail != nullptr && !RailsEqual(fallback, *stock_rail)) {
        return fallback;
    }
    const auto zones = AreaCameraZones(ctx.area_id);
    for (const auto& z : zones) {
        if (ctx.player_cell_x >= z.min_x && ctx.player_cell_x <= z.max_x && ctx.player_cell_y >= z.min_y &&
            ctx.player_cell_y <= z.max_y) {
            return AreaCameraRail{z.min_x, z.max_x, z.min_y, z.max_y, z.target_pitch, z.target_yaw};
        }
    }
    return fallback;
}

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

void ApplyCameraRail(AreaScriptContext& ctx, const AreaCameraRail& rail) {
    if (ctx.camera_locked) {
        return;
    }
    const bool in_zone =
        (rail.max_x == 0 && rail.max_y == 0) || (ctx.player_cell_x >= rail.min_x && ctx.player_cell_x <= rail.max_x &&
                                                 ctx.player_cell_y >= rail.min_y && ctx.player_cell_y <= rail.max_y);
    if (!in_zone) {
        return;
    }
    const i16 prev_pitch = ctx.camera_pitch;
    const i16 prev_yaw = ctx.camera_yaw;
    ctx.camera_pitch = StepToward(ctx.camera_pitch, rail.target_pitch, kCameraStep);
    ctx.camera_yaw = StepToward(ctx.camera_yaw, rail.target_yaw, kCameraStep);
    if (ctx.camera_pitch != prev_pitch || ctx.camera_yaw != prev_yaw) {
        ctx.EmitAction(
            AreaAction::CameraRail(ctx.area_id, ctx.camera_pitch, ctx.camera_yaw, ctx.puzzle.camera_offset_y));
    }
}

void SetCellPalette(AreaScriptContext& ctx, u16 cell_x, u16 cell_y, u16 palette_id) {
    if (ctx.prim_emitter != nullptr) {
        ctx.prim_emitter->CellSetPalette(cell_x, cell_y, palette_id);
    }
    ctx.EmitAction(AreaAction::CellPalette(ctx.area_id, Cell{cell_x, cell_y}, palette_id));
}

void EmitWallTrail(AreaScriptContext& ctx, i32 cell_x, i32 cell_y) {
    Cell pos{};
    if (cell_x >= 0 && cell_y >= 0) {
        pos = Cell{static_cast<u16>(cell_x), static_cast<u16>(cell_y)};
        SetCellPalette(ctx, pos.x, pos.y, kWallTrailPaletteId);
    }
    ctx.triggered_events.push_back(kEventBaseWallTrail | (ctx.area_id & kAreaIdByteMask));
    ctx.EmitAction(AreaAction::WallTrail(ctx.area_id, pos, kWallTrailPaletteId));
}

u8 RunDefaultAreaScript(AreaScriptContext& ctx, u8 script_index) {
    ctx.script_index = script_index;
    ctx.triggered_events.push_back(kEventBaseAreaScript | ((ctx.area_id & kAreaIdByteMask) << kAreaIdEventShift) |
                                   script_index);
    ctx.EmitAction(AreaAction::Script(ctx.area_id, script_index, ctx.result_facing));
    return ctx.result_facing;
}

std::span<const AreaCameraZoneSpec> AreaCameraZones(u32 area_id) noexcept {
    switch (area_id) {
    case 0u:
        return kCamZonesArea000;
    case 4u:
        return kCamZonesArea004;
    case 5u:
        return kCamZonesArea005;
    case 8u:
        return kCamZonesArea008;
    case 15u:
        return kCamZonesArea015;
    case 22u:
        return kCamZonesArea022;
    case 24u:
        return kCamZonesArea024;
    case 26u:
        return kCamZonesArea026;
    case 27u:
        return kCamZonesArea027;
    case 28u:
        return kCamZonesArea028;
    case 35u:
        return kCamZonesArea035;
    case 37u:
        return kCamZonesArea037;
    case 39u:
        return kCamZonesArea039;
    case 40u:
        return kCamZonesArea040;
    case 42u:
        return kCamZonesArea042;
    case 48u:
        return kCamZonesArea048;
    case 52u:
        return kCamZonesArea052;
    case 56u:
        return kCamZonesArea056;
    case 57u:
        return kCamZonesArea057;
    case 77u:
        return kCamZonesArea077;
    case 80u:
        return kCamZonesArea080;
    case 82u:
        return kCamZonesArea082;
    case 98u:
        return kCamZonesArea098;
    case 100u:
        return kCamZonesArea100;
    case 103u:
        return kCamZonesArea103;
    case 106u:
        return kCamZonesArea106;
    case 107u:
        return kCamZonesArea107;
    case 111u:
        return kCamZonesArea111;
    case 118u:
        return kCamZonesArea118;
    case 119u:
        return kCamZonesArea119;
    case 120u:
        return kCamZonesArea120;
    case 127u:
        return kCamZonesArea127;
    case 128u:
        return kCamZonesArea128;
    case 131u:
    case 132u:
    case 133u:
        return kCamZonesArea131;
    case 143u:
        return kCamZonesArea143;
    case 146u:
        return kCamZonesArea146;
    case 148u:
        return kCamZonesArea148;
    case 149u:
        return kCamZonesArea149;
    case 168u:
        return kCamZonesArea168;
    case 173u:
        return kCamZonesArea173;
    case 174u:
        return kCamZonesArea174;
    case 186u:
        return kCamZonesArea186;
    case 188u:
        return kCamZonesArea188;
    case 189u:
        return kCamZonesArea189;
    case 198u:
        return kCamZonesArea198;
    case 199u:
    case 200u:
        return kCamZonesArea199;
    default:
        return {};
    }
}

} // namespace bof3::story

// --- Act 1 Area Catalog (AREA000..AREA035) ---
namespace bof3::story {
namespace {

using F = AreaFeatureFlags;

constexpr Cell kDaunaCharCell{99u, 20u};
constexpr u16 kDaunaCharPal = 20u;
constexpr u32 kEventEnterPrefix = 0x1000u;
constexpr u32 kEventFishingTick = 0x2000u;
constexpr u32 kFrameByteMask = 0xFFu;

constexpr std::array<AreaDesc, kAct1AreaCount> kAct1Descriptors{{
    MakeArea(0u, "area000", "McNeil Village", F::Village | F::HasCameraRails, 64, 64),
    MakeArea(1u, "area001", "Dauna Mine Adult", F::Dungeon, 64, 64),
    MakeArea(2u, "area002", "Dauna Mine Worker", F::Dungeon, 96, 96),
    MakeArea(3u, "area003", "Cedar Woods Bunyan", F::Village, 96, 64),
    MakeArea(4u, "area004", "Dauna Mine Intro", F::Dungeon | F::HasCameraRails, 112, 48),
    MakeArea(5u, "area005", "Cedar Woods House", F::Interior | F::HasCameraRails, 48, 48, kCamInterior),
    MakeArea(6u, "area006", "Cedar Woods Ryu Found", F::Dungeon, 64, 64),
    MakeArea(7u, "area007", "McNeil Before Nue", F::Village, 64, 64),
    MakeArea(8u, "area008", "Cedar Woods Bunyan Early", F::HasCameraRails | F::HasWorldReload, 64, 64),
    MakeArea(9u, "area009", "Cedar Woods", F::Dungeon, 96, 96),
    MakeArea(10u, "area010", "Cedar Woods House Early", F::Interior, 48, 48, kCamInterior),
    MakeArea(11u, "area011", "Cedar Woods Ambush", F::Dungeon, 64, 64),
    MakeArea(12u, "area012", "Cedar Woods After Ambush", F::Interior, 48, 48, kCamInterior),
    MakeArea(13u, "area013", "McNeil Farm", F::Village, 64, 64),
    MakeArea(14u, "area014", "McNeil Farm Early", F::Village, 64, 64),
    MakeArea(15u, "area015", "McNeil Manor Grounds", F::Dungeon | F::HasCameraRails, 64, 96),
    MakeArea(16u, "area016", "Yraal World Map", F::HasWorldReload, 96, 96, kCamWorldMap),
    MakeArea(17u, "area017", "McNeil Manor Grounds Early", F::Dungeon, 64, 96),
    MakeArea(18u, "area018", "Yraal Road", F::Dungeon, 64, 64),
    MakeArea(19u, "area019", "Yraal Road Early", F::Dungeon, 64, 64),
    MakeArea(20u, "area020", "Yraal Battlefield", F::Dungeon, 64, 64),
    MakeArea(21u, "area021", "Syn City", F::Village, 64, 64),
    MakeArea(22u, "area022", "Nue Cave", F::Dungeon | F::HasCameraRails, 96, 80, kCamDungeon),
    MakeArea(23u, "area023", "Mount Glaus", F::Dungeon, 80, 64),
    MakeArea(24u, "area024", "Dauna Mine Whelp Chamber", F::Dungeon | F::HasCellPaletteFx | F::HasCameraRails, 128,
             128),
    MakeArea(25u, "area025", "Dauna Mine Cage Rail", F::Dungeon, 96, 96),
    MakeArea(26u, "area026", "McNeil Manor Courtyard", F::Dungeon | F::HasCameraRails, 96, 96),
    MakeArea(27u, "area027", "McNeil Manor Hall", F::Interior | F::HasWallTrail | F::HasCameraRails, 80, 48,
             kCamInterior),
    MakeArea(28u, "area028", "McNeil Manor Roof", F::Dungeon | F::HasCameraRails, 64, 64),
    MakeArea(29u, "area029", "Yraal Battlefield Early", F::Dungeon, 64, 64),
    MakeArea(30u, "area030", "Fishing Spot", F::HasFishing, 48, 48),
    MakeArea(31u, "area031", "Title Intro", F::Dungeon, 48, 48),
    MakeArea(32u, "area032", "Dauna Mine Garr", F::Dungeon, 160, 96),
    MakeArea(33u, "area033", "Yraal World Map Early", F::HasWorldReload, 96, 96, kCamWorldMap),
    MakeArea(34u, "area034", "Dauna Mine Bais", F::Dungeon, 64, 64, kCamDungeon),
    MakeArea(35u, "area035", "Ogre Road", F::Dungeon | F::HasCameraRails, 96, 80),
}};

void ApplyAreaTickFeatures(AreaScriptContext& ctx, u32 features, const AreaCameraRail& rail) {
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
}

u8 OnDaunaWhelpChamberScript(AreaScriptContext& ctx, u8 script_index) {
    if (script_index == 1u) {
        SetCellPalette(ctx, kDaunaCharCell.x, kDaunaCharCell.y, kDaunaCharPal);
    }
    (void)RunCustomAreaScript(ctx, script_index);
    return RunDefaultAreaScript(ctx, script_index);
}

u8 OnAct1CustomScript(AreaScriptContext& ctx, u8 script_index) {
    (void)RunCustomAreaScript(ctx, script_index);
    return RunDefaultAreaScript(ctx, script_index);
}

} // namespace

void OnDefaultAreaEnter(AreaScriptContext& ctx) {
    ctx.triggered_events.push_back(kEventEnterPrefix | ctx.area_id);
    u32 features = 0u;
    if (ctx.program != nullptr) {
        features = ctx.program->features;
    } else if (ctx.area_id < kAct1AreaCount) {
        features = kAct1Descriptors[ctx.area_id].features;
    }
    ctx.EmitAction(AreaAction::Entered(ctx.area_id, features));
    if (HasAreaFeature(features, F::HasWorldReload)) {
        ctx.EmitAction(AreaAction::WorldReload(ctx.area_id));
    }
    if (HasCustomAreaCallback(ctx.area_id)) {
        OnCustomAreaEnter(ctx);
    }
    const AreaCameraRail* stock_rail = ctx.area_id < kAct1AreaCount ? &kAct1Descriptors[ctx.area_id].rail : nullptr;
    if (ctx.program != nullptr) {
        ApplyCameraRail(ctx, ResolveActiveRail(ctx, ctx.program->default_rail, stock_rail));
        return;
    }
    if (stock_rail != nullptr) {
        ApplyCameraRail(ctx, ResolveActiveRail(ctx, *stock_rail, stock_rail));
    }
}

void OnDefaultAreaTick(AreaScriptContext& ctx) {
    ++ctx.frame_count;
    const AreaCameraRail* stock_rail = ctx.area_id < kAct1AreaCount ? &kAct1Descriptors[ctx.area_id].rail : nullptr;
    if (ctx.program != nullptr) {
        ApplyAreaTickFeatures(ctx, ctx.program->features,
                              ResolveActiveRail(ctx, ctx.program->default_rail, stock_rail));
    } else if (ctx.area_id < kAct1AreaCount) {
        const auto& desc = kAct1Descriptors[ctx.area_id];
        ApplyAreaTickFeatures(ctx, desc.features, ResolveActiveRail(ctx, desc.rail, stock_rail));
    }
    if (HasCustomAreaCallback(ctx.area_id)) {
        OnCustomAreaTick(ctx);
    }
}

void RegisterAct1AreaPrograms(ProgramRegistry<AreaProgram>& registry) {
    for (const auto& desc : kAct1Descriptors) {
        AreaProgram prog{};
        prog.area_id = desc.id;
        prog.name = Str{desc.name};
        prog.display_name = Str{desc.display_name};
        prog.features = desc.features;
        prog.default_rail = desc.rail;
        if (desc.id == Id(Area::DaunaMineWhelp)) {
            prog.on_area_script = OnDaunaWhelpChamberScript;
        } else if (HasCustomAreaCallback(desc.id)) {
            prog.on_area_script = OnAct1CustomScript;
        } else {
            prog.on_area_script = RunDefaultAreaScript;
        }
        registry.Register(prog.area_id, prog.name, prog);
    }
}

} // namespace bof3::story

// --- Childhood Area Catalog (AREA036..AREA115) ---
namespace bof3::story {
namespace {

using F = AreaFeatureFlags;

constexpr u32 kEventWorldReload = 0x3000u;

constexpr u16 kFxDefaultPaletteId = 0x14u;

struct AreaPaletteTrigger {
    Area area = Area::None;
    Cell cell{};
    u16 palette_id = kFxDefaultPaletteId;
};

constexpr auto kChildhoodPaletteTriggers = std::to_array<AreaPaletteTrigger>({
    {Area::MomoTowerFirstFloor, {42u, 33u}, 0x14u},
    {Area::WyndianCatacombs, {16u, 24u}, 0x14u},
    {Area::LighthouseInside, {22u, 18u}, 0x1Cu},
    {Area::AngelTowerLower, {30u, 24u}, 0x20u},
    {Area::MountZubloGisshan, {16u, 32u}, 0x24u},
    {Area::TidalCavesInner, {24u, 18u}, 0x28u},
});

// Childhood area descriptors (AREA036..AREA115).
constexpr std::array<AreaDesc, kChildhoodAreaCount> kChildhoodDescriptors{{
    MakeArea(36u, "area036", "Unused Transition 36", F::Interior, 32, 32, kCamInterior),
    MakeArea(37u, "area037", "Wyndia Lower", F::Village | F::HasCameraRails, 64, 64),
    MakeArea(38u, "area038", "Wyndia Upper", F::Village, 64, 64),
    MakeArea(39u, "area039", "Wyndia Castle", F::Interior, 64, 64, kCamInterior),
    MakeArea(40u, "area040", "Momo's Tower 1F", F::Dungeon | F::HasCellPaletteFx, 64, 64, kCamDungeon),
    MakeArea(41u, "area041", "Wyndia Castle Basement", F::Dungeon | F::HasCellPaletteFx, 48, 48, kCamInterior),
    MakeArea(42u, "area042", "Momo's Tower Outside", F::Dungeon | F::HasCameraRails, 64, 64),
    MakeArea(43u, "area043", "Mikba Checkpoint", F::Dungeon | F::HasCellPaletteFx, 48, 48),
    MakeArea(44u, "area044", "Momo's Tower Upper", F::Dungeon, 64, 64, kCamDungeon),
    MakeArea(45u, "area045", "Wyndia World Map", F::HasWorldReload, 96, 96, kCamWorldMap),
    MakeArea(46u, "area046", "Rhapala Checkpoint", F::Village, 48, 48),
    MakeArea(47u, "area047", "Wyndia Honey Balcony", F::Interior | F::HasWallTrail, 32, 32, kCamInterior),
    MakeArea(48u, "area048", "Momo's Tower Top", F::Dungeon | F::HasCameraRails | F::HasCellPaletteFx, 48, 48),
    MakeArea(49u, "area049", "Plant", F::Dungeon | F::HasCellPaletteFx, 80, 80),
    MakeArea(50u, "area050", "Genmel", F::Village, 64, 64),
    MakeArea(51u, "area051", "Mount Myrneg", F::Dungeon, 64, 64),
    MakeArea(52u, "area052", "Dump", F::Dungeon | F::HasCameraRails, 64, 64, kCamDungeon),
    MakeArea(53u, "area053", "Camp Before Angel Tower", F::Village, 48, 48),
    MakeArea(54u, "area054", "Rocket Landing", F::Dungeon, 48, 48),
    MakeArea(55u, "area055", "Yggdrasil Master", F::Village, 48, 48),
    MakeArea(56u, "area056", "Wyndian Catacombs", F::Dungeon | F::HasCellPaletteFx, 64, 64, kCamDungeon),
    MakeArea(57u, "area057", "Rhapala Entrance", F::Village, 64, 64),
    MakeArea(58u, "area058", "Junk Town", F::Village, 64, 64),
    MakeArea(59u, "area059", "Durandal", F::Interior, 32, 32, kCamInterior),
    MakeArea(60u, "area060", "Checkpoint Bridge", F::Dungeon, 64, 64),
    MakeArea(61u, "area061", "Mygas", F::Village, 48, 48),
    MakeArea(62u, "area062", "Bandit Hideout", F::Dungeon, 48, 48, kCamDungeon),
    MakeArea(63u, "area063", "Wyndia Central Battlefield", F::Dungeon, 64, 64),
    MakeArea(64u, "area064", "Wyndia Eastern Battlefield", F::Dungeon, 64, 64),
    MakeArea(65u, "area065", "Momo Tower World Map", F::HasWorldReload, 96, 96, kCamWorldMap),
    MakeArea(66u, "area066", "Garr Deis Scene", F::Interior, 48, 48, kCamInterior),
    MakeArea(67u, "area067", "Maekyss Gorge", F::Dungeon, 64, 64),
    MakeArea(68u, "area068", "Cafe", F::Interior, 32, 32, kCamInterior),
    MakeArea(69u, "area069", "Eygnock Road", F::Dungeon, 64, 64),
    MakeArea(70u, "area070", "Mount Levett", F::Dungeon, 64, 64),
    MakeArea(71u, "area071", "Mount Boumore 2nd", F::Dungeon, 64, 64),
    MakeArea(72u, "area072", "Rhapala Battlefield", F::Dungeon, 64, 64),
    MakeArea(73u, "area073", "Urkan Battlefield", F::Dungeon, 64, 64),
    MakeArea(74u, "area074", "Urkan Tapa", F::Village, 64, 64),
    MakeArea(75u, "area075", "Steel Beach", F::Dungeon, 64, 64),
    MakeArea(76u, "area076", "Lighthouse Outside", F::Dungeon, 64, 64),
    MakeArea(77u, "area077", "Lighthouse Inside",
             F::Dungeon | F::HasCameraRails | F::HasWallTrail | F::HasCellPaletteFx, 64, 64, kCamDungeon),
    MakeArea(78u, "area078", "Contest Outer", F::Village, 64, 64),
    MakeArea(79u, "area079", "Contest First Fight", F::Dungeon, 80, 48),
    MakeArea(80u, "area080", "Contest Garr Fight", F::Dungeon | F::HasCameraRails | F::HasWallTrail, 80, 48),
    MakeArea(81u, "area081", "Contest Emitai Fight", F::Dungeon, 80, 48),
    MakeArea(82u, "area082", "Angel Tower Outside", F::Dungeon | F::HasCameraRails | F::HasCellPaletteFx, 64, 64),
    MakeArea(83u, "area083", "Angel Tower Upper", F::Dungeon, 64, 64, kCamDungeon),
    MakeArea(84u, "area084", "Angel Tower Lower", F::Dungeon | F::HasCellPaletteFx, 64, 64, kCamDungeon),
    MakeArea(85u, "area085", "Angel Tower Garr Fight", F::Dungeon, 64, 64, kCamDungeon),
    MakeArea(86u, "area086", "Steel Beach Freighter", F::Interior, 48, 48, kCamInterior),
    MakeArea(87u, "area087", "Rhapala World Map", F::HasWorldReload, 96, 96, kCamWorldMap),
    MakeArea(88u, "area088", "Urkan Tapa World Map", F::HasWorldReload | F::HasWallTrail, 96, 96, kCamWorldMap),
    MakeArea(89u, "area089", "Fishing Rhapala", F::HasFishing, 48, 48),
    MakeArea(90u, "area090", "Camp Angel Tower", F::Village, 48, 48),
    MakeArea(91u, "area091", "Scramasax Woods", F::Dungeon | F::HasCellPaletteFx, 64, 64),
    MakeArea(92u, "area092", "Beyd Training", F::Interior, 48, 64, kCamInterior),
    MakeArea(93u, "area093", "Rhapala Hut", F::Interior, 32, 32, kCamInterior),
    MakeArea(94u, "area094", "Rhapala Dock", F::Village, 64, 64),
    MakeArea(95u, "area095", "Before Mount Glaus", F::Dungeon, 64, 64),
    MakeArea(96u, "area096", "Before Mount Glaus Pre-Nue", F::Dungeon, 64, 64),
    MakeArea(97u, "area097", "Mount Zublo Entrance", F::Dungeon, 64, 64, kCamDungeon),
    MakeArea(98u, "area098", "Deis Room", F::Interior | F::HasCameraRails | F::HasWallTrail, 48, 48, kCamInterior),
    MakeArea(99u, "area099", "Mount Boumore 1st", F::Dungeon, 64, 64),
    MakeArea(100u, "area100", "Wyndia Basement Teleporter", F::Interior | F::HasCameraRails | F::HasCellPaletteFx, 32,
             32, kCamInterior),
    MakeArea(101u, "area101", "Legendary Mariner Hut", F::Interior, 32, 32, kCamInterior),
    MakeArea(102u, "area102", "Mount Zublo Early", F::Dungeon, 64, 64, kCamDungeon),
    MakeArea(103u, "area103", "Mount Zublo Gisshan",
             F::Dungeon | F::HasCameraRails | F::HasWallTrail | F::HasCellPaletteFx, 64, 64, kCamDungeon),
    MakeArea(104u, "area104", "Tidal Caves Entrance", F::Dungeon | F::HasCellPaletteFx, 64, 64, kCamDungeon),
    MakeArea(105u, "area105", "Tidal Caves Outside", F::Dungeon, 64, 64),
    MakeArea(106u, "area106", "Tidal Caves Inner", F::Dungeon | F::HasCellPaletteFx, 64, 64, kCamDungeon),
    MakeArea(107u, "area107", "Tidal Caves Inner Tidal", F::Dungeon, 64, 64, kCamDungeon),
    MakeArea(108u, "area108", "Dauna Mine Zombie Dragon", F::Dungeon | F::HasCellPaletteFx, 80, 80, kCamDungeon),
    MakeArea(109u, "area109", "Dauna Mine Lower", F::Dungeon, 64, 64, kCamDungeon),
    MakeArea(110u, "area110", "Dauna Hills Battlefield", F::Dungeon, 64, 64),
    MakeArea(111u, "area111", "Relay Point A Platform",
             F::Dungeon | F::HasCameraRails | F::HasWallTrail | F::HasCellPaletteFx, 64, 64, kCamDungeon),
    MakeArea(112u, "area112", "Relay Point A Portal", F::Interior, 48, 48, kCamInterior),
    MakeArea(113u, "area113", "Giotto", F::Village, 48, 48),
    MakeArea(114u, "area114", "Master Fisherman Hut", F::Interior, 32, 32, kCamInterior),
    MakeArea(115u, "area115", "Dauna World Map", F::HasWorldReload, 96, 96, kCamWorldMap),
}};

[[nodiscard]] const AreaDesc* FindChildDesc(u32 area_id) noexcept {
    if (area_id < kChildhoodAreaMinId || area_id > kChildhoodAreaMaxId) {
        return nullptr;
    }
    return &kChildhoodDescriptors[area_id - kChildhoodAreaMinId];
}

void ChildhoodOnEnter(AreaScriptContext& ctx) {
    ctx.triggered_events.push_back(kEventEnterPrefix | ctx.area_id);
    u32 features = 0u;
    if (ctx.program != nullptr) {
        features = ctx.program->features;
    } else if (const auto* desc = FindChildDesc(ctx.area_id); desc != nullptr) {
        features = desc->features;
    }
    ctx.EmitAction(AreaAction::Entered(ctx.area_id, features));
    if (HasCustomAreaCallback(ctx.area_id)) {
        OnCustomAreaEnter(ctx);
    }
    const auto* desc = FindChildDesc(ctx.area_id);
    const AreaCameraRail* stock_rail = desc != nullptr ? &desc->rail : nullptr;
    if (ctx.program != nullptr) {
        ApplyCameraRail(ctx, ResolveActiveRail(ctx, ctx.program->default_rail, stock_rail));
        if (HasAreaFeature(ctx.program->features, F::HasWorldReload)) {
            ctx.triggered_events.push_back(kEventWorldReload | ctx.area_id);
            ctx.EmitAction(AreaAction::WorldReload(ctx.area_id));
        }
        return;
    }
    if (desc != nullptr) {
        ApplyCameraRail(ctx, ResolveActiveRail(ctx, desc->rail, stock_rail));
        if (HasAreaFeature(desc->features, F::HasWorldReload)) {
            ctx.triggered_events.push_back(kEventWorldReload | ctx.area_id);
            ctx.EmitAction(AreaAction::WorldReload(ctx.area_id));
        }
    }
}

void ChildhoodOnTick(AreaScriptContext& ctx) {
    ++ctx.frame_count;
    u32 features = 0u;
    AreaCameraRail rail{};
    const auto* desc = FindChildDesc(ctx.area_id);
    const AreaCameraRail* stock_rail = desc != nullptr ? &desc->rail : nullptr;
    if (ctx.program != nullptr) {
        features = ctx.program->features;
        rail = ResolveActiveRail(ctx, ctx.program->default_rail, stock_rail);
    } else if (desc != nullptr) {
        features = desc->features;
        rail = ResolveActiveRail(ctx, desc->rail, stock_rail);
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
    if (HasCustomAreaCallback(ctx.area_id)) {
        OnCustomAreaTick(ctx);
    }
}

u8 ChildhoodOnScript(AreaScriptContext& ctx, u8 script_index) {
    if (script_index == 1u) {
        bool handled = false;
        for (const auto& trigger : kChildhoodPaletteTriggers) {
            if (ctx.area_id == Id(trigger.area)) {
                SetCellPalette(ctx, trigger.cell.x, trigger.cell.y, trigger.palette_id);
                handled = true;
                break;
            }
        }
        if (!handled) {
            if (const auto* desc = FindChildDesc(ctx.area_id); desc != nullptr &&
                                                               HasAreaFeature(desc->features, F::HasCellPaletteFx) &&
                                                               ctx.player_cell_x >= 0 && ctx.player_cell_y >= 0) {
                SetCellPalette(ctx, static_cast<u16>(ctx.player_cell_x), static_cast<u16>(ctx.player_cell_y),
                               kFxDefaultPaletteId);
            }
        }
    }
    if (HasCustomAreaCallback(ctx.area_id)) {
        (void)RunCustomAreaScript(ctx, script_index);
    }
    return RunDefaultAreaScript(ctx, script_index);
}

} // namespace

void RegisterChildhoodAreas(ProgramRegistry<AreaProgram>& registry) {
    for (const auto& desc : kChildhoodDescriptors) {
        AreaProgram prog{};
        prog.area_id = desc.id;
        prog.name = Str{desc.name};
        prog.display_name = Str{desc.display_name};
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
