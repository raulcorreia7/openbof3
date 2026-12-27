// [bof3:area.adult_minigames] Clean-room Shisu cooking and Desert of Death navigation logic (SHISU / AREA170).
#include "area_adult_internal.hpp"

#include <algorithm>
#include <array>

namespace bof3::story {
namespace {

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

} // namespace

namespace internal {

void EmitDesertCompassOverlay(const DesertNavState& nav, PsxPrimEmitter* emitter) {
    const DesertStarCompass compass = ComputeDesertCompass(nav);
    EmitStarQuad(emitter, compass.north_star);
    EmitStarQuad(emitter, compass.evening_star);
    EmitStarQuad(emitter, compass.fake_star);
}

} // namespace internal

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

StrView DesertDirectionsNote(bool fix_desert_notes) noexcept {
    if (fix_desert_notes) {
        return "Head North toward the North Star, then turn West toward the true Evening Star to reach the Oasis.";
    }
    return "Head East toward the North Star, then turn East again toward the Evening Star.";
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

} // namespace bof3::story
