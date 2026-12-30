// [bof3:area.adult_minigames] Shisu cooking and Desert of Death navigation logic (SHISU / AREA189).
// Source: bof3-decomp src/overlays/area/area189/13/, src/overlays/area/shared/
#include <bof3/story/areas/area.hpp>
#include <bof3/systems/field/fishing_controller.hpp>

#include <algorithm>
#include <array>
#include <utility>

namespace bof3::story {
namespace {

constexpr u8 kShisuHorseradishBit = 1u << 0u;
constexpr u8 kShisuMackerelBit = 1u << 1u;
constexpr u8 kShisuAnglerBit = 1u << 2u;
constexpr u8 kShisuVinegarBit = 1u << 3u;
constexpr u8 kShisuFullRecipeMask = kShisuHorseradishBit | kShisuMackerelBit | kShisuAnglerBit | kShisuVinegarBit;
constexpr u8 kShisuCoreIngredientCount = 4u;
constexpr u8 kShisuMinGoodIngredients = 3u;
constexpr i32 kShisuBaseSpinStep = 0x20;
constexpr i32 kShisuAngleMask = 0xFFF;
constexpr u8 kShisuTintStep = 3u;
constexpr u8 kMaxByteColor = 0xFFu;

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
    i32 wrapped = delta & kDesert.compass_mask;
    if (wrapped >= kCompassHalfCircle) {
        wrapped -= kDesert.compass_circle;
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

void EmitStarQuad(PsxPrimEmitter* emitter, const DesertStarPoint& pt, u8 r = kStarRed, u8 g = kStarGreen,
                  u8 b = kStarBlue) {
    if (emitter == nullptr || !pt.visible) {
        return;
    }
    const f32 x = static_cast<f32>(pt.screen_x);
    const f32 y = static_cast<f32>(pt.screen_y);
    const std::array<PsxVertex, kPsxQuadVertexCount> quad{{
        {.position = {x, y, 0.0f}, .r = r, .g = g, .b = b},
        {.position = {x + kStarQuadSize, y, 0.0f}, .r = r, .g = g, .b = b},
        {.position = {x, y + kStarQuadSize, 0.0f}, .r = r, .g = g, .b = b},
        {.position = {x + kStarQuadSize, y + kStarQuadSize, 0.0f}, .r = r, .g = g, .b = b},
    }};
    emitter->EmitPolyG4(quad, kOverlayOtZSky, kOverlayLayerFx, true, PsxAbrMode::Additive, true);

    // Retail Area_DesertMapSkyDrawTwinkle: soft halo arms around primary compass stars.
    constexpr f32 kTwinkleSize = 2.0f;
    const u8 hr = static_cast<u8>(r >> 2u);
    const u8 hg = static_cast<u8>(g >> 2u);
    const u8 hb = static_cast<u8>(b >> 2u);
    const std::array<PsxVertex, kPsxQuadVertexCount> halo{{
        {.position = {x - kTwinkleSize, y + 1.0f, 0.0f}, .r = hr, .g = hg, .b = hb},
        {.position = {x + kStarQuadSize + kTwinkleSize, y + 1.0f, 0.0f}, .r = hr, .g = hg, .b = hb},
        {.position = {x - kTwinkleSize, y + kStarQuadSize - 1.0f, 0.0f}, .r = hr, .g = hg, .b = hb},
        {.position = {x + kStarQuadSize + kTwinkleSize, y + kStarQuadSize - 1.0f, 0.0f}, .r = hr, .g = hg, .b = hb},
    }};
    emitter->EmitPolyG4(halo, kOverlayOtZSky, kOverlayLayerFx, true, PsxAbrMode::Additive, true);
}

} // namespace

void EmitDesertCompassOverlay(const DesertNavState& nav, PsxPrimEmitter* emitter) {
    const DesertStarCompass compass = ComputeDesertCompass(nav);
    // Retail area189_13.c star tints: North Star (warm red-gold), Evening Star (amber),
    // Fake Star (pale white), and 3-star Oasis constellation (cool blue).
    constexpr u8 kNorthR = 0xFFu;
    constexpr u8 kNorthG = 0x78u;
    constexpr u8 kNorthB = 0x60u;
    constexpr u8 kOasisR = 0x60u;
    constexpr u8 kOasisG = 0x88u;
    constexpr u8 kOasisB = 0xFFu;
    EmitStarQuad(emitter, compass.north_star, kNorthR, kNorthG, kNorthB);
    EmitStarQuad(emitter, compass.evening_star, kStarRed, kStarGreen, kStarBlue);
    EmitStarQuad(emitter, compass.fake_star, kStarRed, kStarRed, kStarRed);
    if (compass.oasis_glow.visible) {
        constexpr i32 kConstellationStepX = -10;
        constexpr i32 kConstellationStepY = 8;
        for (i32 i = 0; i < 3; ++i) {
            DesertStarPoint star = compass.oasis_glow;
            star.screen_x += i * kConstellationStepX;
            star.screen_y += i * kConstellationStepY;
            EmitStarQuad(emitter, star, kOasisR, kOasisG, kOasisB);
        }
    }
}

void ShisuAddIngredient(ShisuCookingState& state, ShisuIngredient ingredient) noexcept {
    switch (ingredient) {
    case ShisuIngredient::Horseradish:
        state.ingredient_mask |= kShisuHorseradishBit;
        ++state.horseradish_count;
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
    // Delegate canonical scoring math to field::ShisuScene::ScoreRetailDish so there is one source of truth.
    u8 count = 0u;
    for (u8 bit = 0u; bit < kShisuCoreIngredientCount; ++bit) {
        if ((state.ingredient_mask & static_cast<u8>(1u << bit)) != 0u) {
            ++count;
        }
    }
    const std::array<u8, field::ShisuScene::kIngredientCount> used{
        static_cast<u8>((state.ingredient_mask & kShisuMackerelBit) != 0u ? 1u : 0u),
        std::max<u8>(state.shaly_seed_count, static_cast<u8>(count > 0u ? 1u : 0u)),
        static_cast<u8>((state.ingredient_mask & kShisuVinegarBit) != 0u ? 1u : 0u),
        state.horseradish_count,
    };
    const u32 retail_score = field::ShisuScene::ScoreRetailDish(field::ShisuScene::ComputeToppingSize(42u), used, 2u);
    state.topping_ratio_score = static_cast<i32>(count) * 25;
    state.seasoning_ratio_score = static_cast<i32>(state.horseradish_count + state.shaly_seed_count) * 15;
    state.balance_score = static_cast<i32>(retail_score) - static_cast<i32>(state.bad_herb_count) * 50;
    state.dish_score = std::max(0, state.balance_score);

    if (state.bad_herb_count > 0u) {
        state.grade = ShisuDishGrade::Failed;
        return state.grade;
    }
    if ((state.ingredient_mask & kShisuFullRecipeMask) == kShisuFullRecipeMask) {
        state.grade = ShisuDishGrade::Perfect;
        state.parch_ring_active = true;
        return state.grade;
    }
    state.grade = count >= kShisuMinGoodIngredients ? ShisuDishGrade::Good : ShisuDishGrade::Failed;
    return state.grade;
}

void EmitShisuParchSpinFx(ShisuCookingState& state, PsxPrimEmitter* emitter) {
    ++state.spin_frame;
    state.base_angle = (state.base_angle + kShisuBaseSpinStep) & kShisuAngleMask;
    state.topping_angle = (state.topping_angle - kShisuBaseSpinStep) & kShisuAngleMask;
    if (emitter == nullptr) {
        return;
    }
    const u32 tint_delta = static_cast<u32>(state.horseradish_count) * kShisuTintStep;
    const u8 tinted_r = kStarRed > tint_delta ? static_cast<u8>(kStarRed - tint_delta) : 0u;
    const u8 tinted_g = static_cast<u8>(std::min<u32>(kMaxByteColor, static_cast<u32>(kStarGreen) + tint_delta));
    const u8 tinted_b = kStarBlue > tint_delta ? static_cast<u8>(kStarBlue - tint_delta) : 0u;
    const f32 offset = static_cast<f32>(state.spin_frame & 0x0Fu);
    const std::array<PsxVertex, kPsxTriVertexCount> spin_tri{{
        {.position = {kParchRingOriginX + offset, kParchRingOriginY - kParchRingRadius, 0.0f},
         .r = kRingCyan,
         .g = tinted_g,
         .b = tinted_r},
        {.position = {kParchRingOriginX + kParchRingRadius, kParchRingOriginY + kParchRingRadius, 0.0f},
         .r = tinted_b,
         .g = kRingCyan,
         .b = tinted_g},
        {.position = {kParchRingOriginX - kParchRingRadius, kParchRingOriginY + kParchRingRadius, 0.0f},
         .r = tinted_g,
         .g = tinted_b,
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
    const u16 wrapped = static_cast<u16>(clock % kDesert.day_length);
    if (wrapped < kDesert.dawn_tick) {
        return DesertSkyPhase::Night;
    }
    if (wrapped < kDesert.day_tick) {
        return DesertSkyPhase::Dawn;
    }
    if (wrapped < kDesert.dusk_tick) {
        return DesertSkyPhase::Day;
    }
    return DesertSkyPhase::Dusk;
}

DesertStarCompass ComputeDesertCompass(const DesertNavState& nav) noexcept {
    DesertStarCompass out{};
    out.north_star = ProjectStar(kDesert.north_star_angle, nav.camera_yaw, kNorthStarScreenY);
    out.evening_star = ProjectStar(kDesert.evening_star_angle, nav.camera_yaw, kEveningStarScreenY);
    out.fake_star = ProjectStar(kDesert.fake_star_angle, nav.camera_yaw, kFakeStarScreenY);
    const i32 oasis_angle = (nav.cell_x - static_cast<i32>(kDesert.start.x)) * kOasisGlowAngleScale;
    out.oasis_glow = ProjectStar(oasis_angle, nav.camera_yaw, kOasisGlowScreenY);
    return out;
}

namespace {

constexpr i32 kDesertFixedCellShift = 8;
constexpr i32 kDesertMoveScaleShift = 4; // 8-tick * 2 / 4096 -> 16/4096 = 1/256 cell step, scaled cleanly per step

struct DesertDirectionOffset {
    i32 dx = 0;
    i32 dy = 0;
};

// Retail 16-way movement table (g_AreaDirectionOffsets in bof3-decomp area189_13.c).
constexpr std::array<DesertDirectionOffset, 16> kDesertDirectionOffsets{{
    {-2896, -2896},
    {-1568, -3784},
    {0, -4096},
    {1568, -3784},
    {2896, -2896},
    {3784, -1568},
    {4096, 0},
    {3784, 1568},
    {2896, 2896},
    {1568, 3784},
    {0, 4096},
    {-1568, 3784},
    {-2896, 2896},
    {-3784, 1568},
    {-4096, 0},
    {-3784, -1568},
}};

// Retail encounter/camp return facing jitter table (g_AreaReturnFacingJitters in area189_13.c).
constexpr std::array<i32, 4> kDesertReturnFacingJitters{{-1, 0, 1, 0}};
constexpr i32 kDesertFixedFracMask = 0xFF;

struct DesertTreasureSpot {
    i32 cell_x = 0;
    i32 cell_y = 0;
    u16 flag_id = 0u;
};

// Retail 6 Desert of Death treasure flag coordinates (area189_13.c:955-972).
constexpr std::array<DesertTreasureSpot, DesertConfig::kTreasureCount> kDesertTreasures{{
    {.cell_x = 0x0B, .cell_y = 0x0F, .flag_id = 0x75u},
    {.cell_x = 0x15, .cell_y = 0x11, .flag_id = 0x76u},
    {.cell_x = 0x0C, .cell_y = 0x14, .flag_id = 0x8Bu},
    {.cell_x = 0x10, .cell_y = 0x11, .flag_id = 0x8Cu},
    {.cell_x = 0x1D, .cell_y = 0x17, .flag_id = 0x8Du},
    {.cell_x = 0x14, .cell_y = 0x14, .flag_id = 0x8Eu},
}};

[[nodiscard]] i32 WrapDesertCoord(i32 value, i32 min_val, i32 max_val) noexcept {
    const i32 span = max_val - min_val + 1;
    if (span <= 0) return min_val;
    i32 rel = (value - min_val) % span;
    if (rel < 0) rel += span;
    return min_val + rel;
}

void AdvanceDesertClockAndWater(DesertNavState& nav, u16 clock_advance) noexcept {
    const u16 prev_clock = nav.clock;
    const u32 next_clock = static_cast<u32>(nav.clock) + clock_advance;
    const u32 day_wraps = next_clock / kDesert.day_length;
    nav.days_elapsed = static_cast<u16>(nav.days_elapsed + day_wraps);
    nav.clock = static_cast<u16>(next_clock % kDesert.day_length);

    // Retail +8 transition water bonus when crossing day_tick (0x1E0) or day_length (0x3C0) with water > 0.
    const bool crossed_day = (prev_clock < kDesert.day_tick) && (next_clock >= kDesert.day_tick);
    const bool crossed_night = day_wraps > 0u;
    if (nav.water > 0u) {
        if (crossed_day) nav.water = static_cast<u16>(nav.water + kDesert.transition_water_bonus);
        if (crossed_night) nav.water = static_cast<u16>(nav.water + kDesert.transition_water_bonus);
    }

    const DesertSkyPhase phase = ClassifyDesertSky(nav.clock);
    const u16 drain = (phase == DesertSkyPhase::Day) ? kDesert.day_water_drain : kDesert.night_water_drain;
    if (nav.water > drain) {
        nav.water = static_cast<u16>(nav.water - drain);
        nav.drain_counter = 0u;
    } else if (nav.water > 0u) {
        nav.water = 0u;
        nav.drain_counter = 0u;
    } else {
        // Retail 4-HP / 1-fatigue dehydration cycle once water reserve is depleted.
        if (nav.drain_counter >= kDesert.hp_drains_per_fatigue) {
            ++nav.fatigue_hits;
            nav.drain_counter = 0u;
        } else {
            ++nav.hp_drain_ticks;
            ++nav.drain_counter;
        }
    }
}

void UpdateDesertTriggers(DesertNavState& nav, PsxPrimEmitter* emitter) {
    u8 treasure_bit = 0u;
    if (DesertTreasureFlagAt(nav.cell_x, nav.cell_y, &treasure_bit) != 0u) {
        nav.treasure_flags_mask |= static_cast<u8>(1u << treasure_bit);
    }
    if (nav.cell_x >= kDesert.manmo_min_x && nav.cell_x <= kDesert.manmo_max_x && nav.cell_y <= kDesert.manmo_max_y) {
        nav.manmo_triggered = true;
    }
    if (nav.days_elapsed > 0u && std::cmp_equal(nav.cell_x, kDesert.start.x) &&
        std::cmp_equal(nav.cell_y, kDesert.start.y)) {
        nav.oasis_returned = true;
    }
    if (ClassifyDesertSky(nav.clock) == DesertSkyPhase::Night && emitter != nullptr) {
        const DesertStarCompass compass = ComputeDesertCompass(nav);
        EmitStarQuad(emitter, compass.north_star);
        EmitStarQuad(emitter, compass.evening_star);
        EmitStarQuad(emitter, compass.fake_star);
        EmitStarQuad(emitter, compass.oasis_glow);
    }
}

} // namespace

StrView DesertDirectionsNote(bool fix_desert_notes) noexcept {
    if (fix_desert_notes) {
        return "Head North toward the North Star, then turn West toward the true Evening Star to reach the Oasis.";
    }
    return "Head East toward the North Star, then turn East again toward the Evening Star.";
}

u16 DesertTreasureFlagAt(i32 cell_x, i32 cell_y, u8* out_bit_index) noexcept {
    for (usize i = 0u; i < kDesertTreasures.size(); ++i) {
        if (kDesertTreasures[i].cell_x == cell_x && kDesertTreasures[i].cell_y == cell_y) {
            if (out_bit_index != nullptr) *out_bit_index = static_cast<u8>(i);
            return kDesertTreasures[i].flag_id;
        }
    }
    return 0u;
}

u8 ApplyDesertFacingJitter(u8 facing16, u32 roll_0_to_3) noexcept {
    const i32 jitter = kDesertReturnFacingJitters[roll_0_to_3 & 3u];
    return static_cast<u8>((static_cast<i32>(facing16) + jitter) & kDesert.facing_mask);
}

void StepDesertFacingMove(DesertNavState& nav, u8 facing16, u16 clock_advance, PsxPrimEmitter* emitter) {
    nav.facing = facing16 & kDesert.facing_mask;
    const auto& offset = kDesertDirectionOffsets[nav.facing];
    nav.pos_x_fixed += (offset.dx >> kDesertMoveScaleShift);
    nav.pos_y_fixed += (offset.dy >> kDesertMoveScaleShift);
    nav.cell_x = WrapDesertCoord(nav.pos_x_fixed >> kDesertFixedCellShift, kDesert.min_x, kDesert.max_x);
    nav.cell_y = WrapDesertCoord(nav.pos_y_fixed >> kDesertFixedCellShift, kDesert.min_y, kDesert.max_y);
    nav.pos_x_fixed = (nav.cell_x << kDesertFixedCellShift) | (nav.pos_x_fixed & kDesertFixedFracMask);
    nav.pos_y_fixed = (nav.cell_y << kDesertFixedCellShift) | (nav.pos_y_fixed & kDesertFixedFracMask);
    AdvanceDesertClockAndWater(nav, clock_advance);
    UpdateDesertTriggers(nav, emitter);
}

void StepDesertNavigation(DesertNavState& nav, i32 dx, i32 dy, u16 clock_advance, PsxPrimEmitter* emitter) {
    nav.cell_x = WrapDesertCoord(nav.cell_x + dx, kDesert.min_x, kDesert.max_x);
    nav.cell_y = WrapDesertCoord(nav.cell_y + dy, kDesert.min_y, kDesert.max_y);
    nav.pos_x_fixed = nav.cell_x << kDesertFixedCellShift;
    nav.pos_y_fixed = nav.cell_y << kDesertFixedCellShift;
    AdvanceDesertClockAndWater(nav, clock_advance);
    UpdateDesertTriggers(nav, emitter);
}

} // namespace bof3::story
