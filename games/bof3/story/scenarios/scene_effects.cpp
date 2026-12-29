// [bof3:story.scene_effects] 1:1 C++23 implementations of the 5 PS1 scenario effect overlays:
// SCE10EFF (band/orbit), SCE15EF0 (fan/portal), SCE15EF1 (orb/dissolve/ring/reform),
// SCE15EF2 (glow/scan/ellipse/red gradient), SCE15EF3 (sparks/pillar/beam/red fade/scan).
// Source: bof3-decomp src/overlays/scenario/sce10eff/00/ .. sce15ef3/00/

#include <bof3/story/scenarios/scenario.hpp>
#include <bof3/systems/core/dispatch_table.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace bof3::story {
namespace {

constexpr f32 kTwoPi = 2.0f * std::numbers::pi_v<f32>;
constexpr f32 kScreenWidth = 320.0f;
constexpr f32 kScreenHeight = 240.0f;
constexpr i32 kOtZBackdrop = 36;
constexpr i32 kOtZEffectFront = 10;
constexpr i32 kOtZUi = 6;
constexpr u32 kLayerBackdrop = 1u;
constexpr u32 kLayerEffectFront = 3u;
constexpr u32 kLayerUi = 4u;

constexpr u32 kSfxBandStart = 3u;
constexpr u32 kSfxPortalOpen = 13u;
constexpr u32 kSfxPortalClose = 14u;
constexpr u32 kSfxOrbStart = 11u;
constexpr u32 kSfxOrbLaunch = 9u;
constexpr u32 kSfxOrbFade = 10u;
constexpr u32 kSfxRingPulse = 8u;
constexpr u32 kSfxBeamDrop = 2u;

constexpr u32 kRngFallbackSeed = 0x9E3779B9u;
constexpr u32 kRngShiftA = 13u;
constexpr u32 kRngShiftB = 17u;
constexpr u32 kRngShiftC = 5u;
constexpr i32 kByteMax = 255;
constexpr u8 kByteMaxU8 = 0xFFu;
constexpr u8 kColorC0 = 0xC0u;
constexpr u8 kColorE0 = 0xE0u;
constexpr u8 kColor90 = 0x90u;
constexpr u8 kColor80 = 0x80u;
constexpr u8 kColor40 = 0x40u;
constexpr u8 kColor20 = 0x20u;
constexpr u8 kColor10 = 0x10u;
constexpr u32 kNibbleMask = 0x0Fu;
constexpr u32 kTwoBitMask = 3u;
constexpr u32 kRedGradDivisor = 4u;

constexpr f32 kScanBarBaseSpeed = 3.0f;
constexpr u32 kScanBarSpeedMask = 0x03u;
constexpr u32 kScanBarBaseIntensity = 0x50u;
constexpr u32 kScanBarIntensityMask = 0x3Fu;
constexpr f32 kScanBarHeight = 4.0f;
constexpr u8 kScanBarBaseSpawnTicks = 24u;

constexpr usize kSegQuad = 4u;
constexpr usize kSegOct = 8u;
constexpr usize kSegDodec = 12u;
constexpr usize kSegHex = 16u;
constexpr usize kSeg32 = 32u;

// Deterministic xorshift32 helper (replaces global PS1 rand() for replay safety).
[[nodiscard]] constexpr u32 NextRng(u32& state) noexcept {
    u32 x = state == 0u ? kRngFallbackSeed : state;
    x ^= x << kRngShiftA;
    x ^= x >> kRngShiftB;
    x ^= x << kRngShiftC;
    state = x;
    return x;
}

[[nodiscard]] constexpr u8 ClampU8(i32 value) noexcept {
    if (value < 0) return 0u;
    if (value > kByteMax) return kByteMaxU8;
    return static_cast<u8>(value);
}

void EmitQuad(PsxPrimEmitter* emitter, f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, f32 x3, f32 y3, u8 r0, u8 g0,
              u8 b0, u8 r1, u8 g1, u8 b1, i32 ot_z, u32 layer, PsxAbrMode abr = PsxAbrMode::Additive) {
    if (emitter == nullptr) return;
    const std::array<PsxVertex, kPsxQuadVertexCount> quad{{
        {.position = {x0, y0, 0.0f}, .r = r0, .g = g0, .b = b0},
        {.position = {x1, y1, 0.0f}, .r = r1, .g = g1, .b = b1},
        {.position = {x2, y2, 0.0f}, .r = r0, .g = g0, .b = b0},
        {.position = {x3, y3, 0.0f}, .r = r1, .g = g1, .b = b1},
    }};
    emitter->EmitPolyG4(quad, ot_z, layer, true, abr, true);
}

void EmitTriFan(PsxPrimEmitter* emitter, f32 cx, f32 cy, f32 rx, f32 ry, usize segments, u8 r0, u8 g0, u8 b0, u8 r1,
                u8 g1, u8 b1, i32 ot_z, u32 layer, PsxAbrMode abr = PsxAbrMode::Additive) {
    if (emitter == nullptr || segments == 0u) return;
    const f32 step = kTwoPi / static_cast<f32>(segments);
    for (usize i = 0u; i < segments; ++i) {
        const f32 a0 = static_cast<f32>(i) * step;
        const f32 a1 = static_cast<f32>(i + 1u) * step;
        const std::array<PsxVertex, kPsxTriVertexCount> tri{{
            {.position = {cx, cy, 0.0f}, .r = r0, .g = g0, .b = b0},
            {.position = {cx + (std::cos(a0) * rx), cy + (std::sin(a0) * ry), 0.0f}, .r = r1, .g = g1, .b = b1},
            {.position = {cx + (std::cos(a1) * rx), cy + (std::sin(a1) * ry), 0.0f}, .r = r1, .g = g1, .b = b1},
        }};
        emitter->EmitPolyG3(tri, ot_z, layer, true, abr, true);
    }
}

void EmitRingFan(PsxPrimEmitter* emitter, f32 cx, f32 cy, f32 r_inner, f32 r_outer, usize segments, u8 r0, u8 g0, u8 b0,
                 u8 r1, u8 g1, u8 b1, i32 ot_z, u32 layer, PsxAbrMode abr = PsxAbrMode::Additive) {
    if (emitter == nullptr || segments == 0u) return;
    const f32 step = kTwoPi / static_cast<f32>(segments);
    for (usize i = 0u; i < segments; ++i) {
        const f32 a0 = static_cast<f32>(i) * step;
        const f32 a1 = static_cast<f32>(i + 1u) * step;
        const f32 c0 = std::cos(a0);
        const f32 s0 = std::sin(a0);
        const f32 c1 = std::cos(a1);
        const f32 s1 = std::sin(a1);
        EmitQuad(emitter, cx + (c0 * r_inner), cy + (s0 * r_inner), cx + (c0 * r_outer), cy + (s0 * r_outer),
                 cx + (c1 * r_inner), cy + (s1 * r_inner), cx + (c1 * r_outer), cy + (s1 * r_outer), r0, g0, b0, r1, g1,
                 b1, ot_z, layer, abr);
    }
}

void EmitRedGradient(PsxPrimEmitter* emitter, u8 red, i32 ot_z, u32 layer) {
    if (emitter == nullptr || red == 0u) return;
    EmitQuad(emitter, 0.0f, 0.0f, kScreenWidth, 0.0f, 0.0f, kScreenHeight, kScreenWidth, kScreenHeight, red, 0u, 0u,
             static_cast<u8>(red / kRedGradDivisor), 0u, 0u, ot_z, layer, PsxAbrMode::Additive);
}

// --- Shared Scan Bars (sce15ef2 & sce15ef3) ---
void ClaimScanBar(SceneScanBarPool& pool) {
    for (auto& bar : pool.bars) {
        if (!bar.active) {
            bar.active = true;
            bar.y = 0.0f;
            bar.speed = kScanBarBaseSpeed + static_cast<f32>(NextRng(pool.rng_state) & kScanBarSpeedMask);
            bar.intensity = static_cast<u8>(kScanBarBaseIntensity + (NextRng(pool.rng_state) & kScanBarIntensityMask));
            return;
        }
    }
}

bool UpdateScanBars(SceneScanBarPool& pool, f32 max_y, PsxPrimEmitter* emitter) {
    bool any_active = false;
    for (auto& bar : pool.bars) {
        if (!bar.active) continue;
        bar.y += bar.speed;
        if (bar.y >= max_y) {
            bar.active = false;
            continue;
        }
        any_active = true;
        EmitQuad(emitter, 0.0f, bar.y, kScreenWidth, bar.y, 0.0f, bar.y + kScanBarHeight, kScreenWidth,
                 bar.y + kScanBarHeight, bar.intensity, static_cast<u8>(bar.intensity / 2u),
                 static_cast<u8>(bar.intensity / 2u), 0u, 0u, 0u, kOtZUi, kLayerUi, PsxAbrMode::Additive);
    }
    return any_active;
}

// --- SCE10EFF: Band & Orbit Effect ---
constexpr u8 kBandPart0Limit = 18u;
constexpr u8 kBandOrbitLimit = 16u;
constexpr u8 kBandHoldTicks = 60u;
constexpr i32 kBandOrbitMask = 127;
constexpr f32 kBandOrbitAngleStep = kTwoPi / 128.0f;
constexpr f32 kBandPart1Radius = 32.0f;
constexpr f32 kBandPart2PlaceRadius = 24.0f;
constexpr f32 kBandPart2OrbitRadius = 16.0f;
constexpr f32 kBandPart0BaseRadius = 32.0f;
constexpr f32 kBandPart1BaseRadius = 20.0f;
constexpr f32 kBandPart2BaseRadius = 16.0f;
constexpr f32 kBandPhaseStep = 0.392699f;
constexpr f32 kBandWaveAmp = 16.0f;
constexpr usize kBandSegmentCount = 18u;
constexpr i32 kBandOrbitSeedShift = 5;
constexpr i32 kBandPart2SeedOffset = 0x10;
constexpr usize kBandOrbitGroupCount = 4u;
constexpr usize kBandPart2StartIdx = 5u;

struct BandStepContext {
    SceneBandEffectState* parent = nullptr;
    SceneBandChildState* child = nullptr;
};

void EmitBandVisuals(SceneBandEffectState& parent, const SceneBandChildState& child, PsxPrimEmitter* emitter) {
    if (emitter == nullptr || child.band == 0u) return;
    f32 base_radius = kBandPart2BaseRadius;
    if (child.part_kind == 0u) {
        base_radius = kBandPart0BaseRadius;
    } else if (child.part_kind == 1u) {
        base_radius = kBandPart1BaseRadius;
    }
    const f32 jitter_mask = child.part_kind == 0u ? 7.0f : 3.0f;
    const u8 g_shade = ClampU8(static_cast<i32>(child.band) * 7);
    const u8 r_shade = ClampU8(static_cast<i32>(child.band) * 13);
    const f32 band_h = child.part_kind == 0u ? 24.0f : 12.0f;

    f32 prev_y =
        child.screen_y + std::sin(static_cast<f32>(child.ticker & kNibbleMask) * kBandPhaseStep) * kBandWaveAmp;
    f32 prev_x = child.screen_x;
    for (usize i = 1u; i < kBandSegmentCount; ++i) {
        const f32 jitter = static_cast<f32>(NextRng(parent.rng_state) & static_cast<u32>(jitter_mask));
        const f32 signed_jitter = (NextRng(parent.rng_state) & 1u) != 0u ? jitter : -jitter;
        const f32 r = base_radius + signed_jitter;
        const f32 phase = static_cast<f32>((static_cast<usize>(child.ticker) + i) & kNibbleMask) * kBandPhaseStep;
        const f32 cur_x = child.screen_x + (static_cast<f32>(i) * (child.part_kind == 0u ? 0.0f : 2.0f));
        const f32 cur_y = child.screen_y + (std::sin(phase) * r * 0.5f);
        EmitQuad(emitter, cur_x, cur_y, cur_x, cur_y - band_h, prev_x, prev_y, prev_x, prev_y - band_h, g_shade,
                 g_shade, g_shade, r_shade, g_shade, 1u, kOtZEffectFront, kLayerEffectFront, PsxAbrMode::Additive);
        prev_x = cur_x;
        prev_y = cur_y;
    }

    // Core glow fan (8 additive POLY_G3 triangles) and trail lines.
    const f32 glow_r = static_cast<f32>(NextRng(parent.rng_state) & 7u) + (static_cast<f32>(child.band) * 3.0f);
    const u8 glow_rg = ClampU8(static_cast<i32>(child.band) * 8);
    const u8 glow_b = ClampU8(static_cast<i32>(child.band) * 6);
    EmitTriFan(emitter, child.screen_x, child.screen_y, glow_r, glow_r, kSegOct, glow_rg, glow_rg, glow_b, 1u, 1u, 1u,
               kOtZEffectFront, kLayerEffectFront, PsxAbrMode::Additive);
}

void BandOrbitPlace(SceneBandEffectState& parent, SceneBandChildState& child, f32 radius, i32 seed_offset) {
    child.ticker = static_cast<u8>(NextRng(parent.rng_state) & kNibbleMask);
    child.timer = 0u;
    child.band = 0u;
    child.orbit_counter = (static_cast<i32>(child.orbit_seed) << kBandOrbitSeedShift) + seed_offset;
    const f32 angle = static_cast<f32>(child.orbit_counter & kBandOrbitMask) * kBandOrbitAngleStep;
    child.proj_x = parent.origin_x + (std::cos(angle) * radius);
    child.proj_y = parent.origin_y + (std::sin(angle) * radius);
    child.proj_z = parent.origin_z;
    child.screen_x = child.proj_x;
    child.screen_y = child.proj_y;
    ++child.step_index;
}

void BandOrbitAdvance(SceneBandEffectState& parent, SceneBandChildState& child, f32 radius, bool fading) {
    ++child.ticker;
    ++child.orbit_counter;
    const f32 angle = static_cast<f32>(child.orbit_counter & kBandOrbitMask) * kBandOrbitAngleStep;
    child.proj_x = parent.origin_x + (std::cos(angle) * radius);
    child.proj_y = parent.origin_y + (std::sin(angle) * radius);
    child.screen_x = child.proj_x;
    child.screen_y = child.proj_y;
    if (fading) {
        if (child.band <= 2u) {
            child.band = 0u;
            child.active = false;
            ++parent.finished_children;
        } else {
            child.band = static_cast<u8>(child.band - 2u);
        }
    } else if (child.timer > 0u) {
        --child.timer;
        if (child.timer == 0u) ++child.step_index;
    }
}

void BandPart0Place(BandStepContext& ctx) {
    ctx.child->ticker = static_cast<u8>(NextRng(ctx.parent->rng_state) & kNibbleMask);
    ctx.child->timer = 0u;
    ctx.child->band = 0u;
    ctx.child->proj_x = ctx.parent->origin_x;
    ctx.child->proj_y = ctx.parent->origin_y;
    ctx.child->proj_z = ctx.parent->origin_z;
    ctx.child->screen_x = ctx.parent->origin_x;
    ctx.child->screen_y = ctx.parent->origin_y;
    ++ctx.child->step_index;
}
void BandPart0Grow(BandStepContext& ctx) {
    ++ctx.child->ticker;
    if (ctx.child->band < kBandPart0Limit) {
        ctx.child->band = static_cast<u8>(ctx.child->band + 2u);
    } else {
        ctx.child->timer = kBandHoldTicks;
        ++ctx.child->step_index;
    }
}
void BandPart0Wait(BandStepContext& ctx) {
    ++ctx.child->ticker;
    if (ctx.child->timer > 0u) --ctx.child->timer;
    if (ctx.child->timer == 0u) ++ctx.child->step_index;
}
void BandPart0Fade(BandStepContext& ctx) {
    ++ctx.child->ticker;
    if (ctx.child->band <= 2u) {
        ctx.child->band = 0u;
        ctx.child->active = false;
        ++ctx.parent->finished_children;
    } else {
        ctx.child->band = static_cast<u8>(ctx.child->band - 2u);
    }
}

void BandPart1Place(BandStepContext& ctx) {
    BandOrbitPlace(*ctx.parent, *ctx.child, kBandPart1Radius, 0);
}
void BandPart1Grow(BandStepContext& ctx) {
    ++ctx.child->ticker;
    if (ctx.child->band < kBandOrbitLimit) {
        ctx.child->band = static_cast<u8>(ctx.child->band + 2u);
    } else {
        ctx.child->timer = kBandHoldTicks;
        ++ctx.child->step_index;
    }
}
void BandPart1Orbit(BandStepContext& ctx) {
    BandOrbitAdvance(*ctx.parent, *ctx.child, kBandPart1Radius, false);
}
void BandPart1Fade(BandStepContext& ctx) {
    BandOrbitAdvance(*ctx.parent, *ctx.child, kBandPart1Radius, true);
}

void BandPart2Place(BandStepContext& ctx) {
    BandOrbitPlace(*ctx.parent, *ctx.child, kBandPart2PlaceRadius, kBandPart2SeedOffset);
}
void BandPart2Grow(BandStepContext& ctx) {
    if (ctx.child->band < kBandOrbitLimit) {
        ctx.child->band = static_cast<u8>(ctx.child->band + 2u);
    } else {
        ctx.child->timer = kBandHoldTicks;
        ++ctx.child->step_index;
    }
}
void BandPart2Orbit(BandStepContext& ctx) {
    BandOrbitAdvance(*ctx.parent, *ctx.child, kBandPart2OrbitRadius, false);
}
void BandPart2Fade(BandStepContext& ctx) {
    BandOrbitAdvance(*ctx.parent, *ctx.child, kBandPart2PlaceRadius, true);
}

using BandStepFn = void (*)(BandStepContext&);
constexpr std::array<BandStepFn, 4u> kBandPart0Steps{{BandPart0Place, BandPart0Grow, BandPart0Wait, BandPart0Fade}};
constexpr std::array<BandStepFn, 4u> kBandPart1Steps{{BandPart1Place, BandPart1Grow, BandPart1Orbit, BandPart1Fade}};
constexpr std::array<BandStepFn, 4u> kBandPart2Steps{{BandPart2Place, BandPart2Grow, BandPart2Orbit, BandPart2Fade}};

// --- SCE15EF0: Fan Portal Effect ---
constexpr f32 kFanCenterHalfW = 8.0f;
constexpr f32 kFanTargetHalfW = 12.0f;
constexpr usize kFanPanelCount = 4u;
constexpr f32 kFanPanelHalfW = 10.0f;
constexpr f32 kFanPanelHalfH = 24.0f;
constexpr f32 kFanBeamTaper = 0.4f;
constexpr f32 kFanTargetOffsetY = 52.0f;
constexpr u8 kFanStartTicks = 8u;
constexpr u8 kFanHoldTicks = 60u;
constexpr u8 kFanPanelTicks = 4u;
constexpr u8 kFanFadeTicks = 16u;
constexpr u8 kFanTintStep = 8u;
constexpr i16 kFanRadiusStep = 0x10;
constexpr u8 kFanPanelTintStep = 0x40u;
constexpr i16 kFanBeamAmount = 64;
constexpr i32 kFanBeamFadeStep = 4;

struct FanStepContext {
    SceneFanPortalState* state = nullptr;
    PsxPrimEmitter* emitter = nullptr;
    SceneEffectStepResult* result = nullptr;
};

void EmitFanPortalDraw(const SceneFanPortalState& s, PsxPrimEmitter* emitter, bool draw_panels, bool draw_beams) {
    if (emitter == nullptr) return;
    const f32 rad = static_cast<f32>(std::max<i16>(0, s.radius)) * 0.4f;
    if (rad > 0.0f) {
        EmitTriFan(emitter, s.center_x, s.center_y, rad, rad, kSegHex, s.tint_r, static_cast<u8>(s.tint_r / 2u),
                   kColor80, 0u, 0u, 0u, kOtZEffectFront, kLayerEffectFront, PsxAbrMode::Additive);
        EmitQuad(emitter, s.center_x - kFanCenterHalfW, s.center_y, s.center_x + kFanCenterHalfW, s.center_y,
                 s.target_x - kFanTargetHalfW, s.target_y, s.target_x + kFanTargetHalfW, s.target_y, s.tint_r,
                 static_cast<u8>(s.tint_r / 2u), s.tint_r, 0u, 0u, 0u, kOtZEffectFront, kLayerEffectFront,
                 PsxAbrMode::Additive);
    }
    if (draw_panels) {
        const u8 p = s.tint_g == 0u ? kByteMaxU8 : s.tint_g;
        for (usize i = 0u; i < kFanPanelCount; ++i) {
            const f32 x = s.center_x + ((static_cast<f32>(i) - 1.5f) * 28.0f);
            EmitQuad(emitter, x - kFanPanelHalfW, s.center_y - kFanPanelHalfH, x + kFanPanelHalfW,
                     s.center_y - kFanPanelHalfH, x - kFanPanelHalfW, s.center_y + kFanPanelHalfH, x + kFanPanelHalfW,
                     s.center_y + kFanPanelHalfH, p, p, p, p / 2u, p / 2u, p / 2u, kOtZEffectFront, kLayerEffectFront,
                     PsxAbrMode::Additive);
        }
    }
    if (draw_beams && s.beam_amount > 0) {
        const f32 w = static_cast<f32>(s.beam_amount) * 0.5f;
        EmitQuad(emitter, s.center_x - w, 0.0f, s.center_x + w, 0.0f, s.center_x - (w * kFanBeamTaper), s.center_y,
                 s.center_x + (w * kFanBeamTaper), s.center_y, kColorC0, kColorC0, kByteMaxU8, kColor10, kColor10,
                 kColor40, kOtZEffectFront, kLayerEffectFront, PsxAbrMode::Additive);
    }
}

void FanStart(FanStepContext& c) {
    c.state->radius = 0;
    c.state->tint_r = 0u;
    c.state->tint_g = 0u;
    c.state->beam_amount = 0;
    c.state->timer = kFanStartTicks;
    ++c.state->mode;
}
void FanGrow(FanStepContext& c) {
    c.state->tint_r = static_cast<u8>(c.state->tint_r + kFanTintStep);
    c.state->radius = static_cast<i16>(c.state->radius + kFanRadiusStep);
    EmitFanPortalDraw(*c.state, c.emitter, false, false);
    if (c.state->timer > 0u) --c.state->timer;
    if (c.state->timer == 0u) {
        c.state->timer = kFanHoldTicks;
        ++c.state->mode;
        c.result->sfx_id = kSfxPortalOpen;
    }
}
void FanHold(FanStepContext& c) {
    EmitFanPortalDraw(*c.state, c.emitter, false, false);
    if (c.state->timer > 0u) --c.state->timer;
    if (c.state->timer == 0u) {
        c.state->tint_g = 0u;
        c.state->timer = kFanPanelTicks;
        ++c.state->mode;
    }
}
void FanPanelsIn(FanStepContext& c) {
    c.state->tint_g = static_cast<u8>(c.state->tint_g + kFanPanelTintStep);
    EmitFanPortalDraw(*c.state, c.emitter, true, false);
    if (c.state->timer > 0u) --c.state->timer;
    if (c.state->timer == 0u) {
        c.state->timer = kFanPanelTicks;
        ++c.state->mode;
    }
}
void FanPanelsOut(FanStepContext& c) {
    c.state->tint_g = static_cast<u8>(c.state->tint_g - kFanPanelTintStep);
    c.state->beam_amount = kFanBeamAmount;
    EmitFanPortalDraw(*c.state, c.emitter, true, true);
    if (c.state->timer > 0u) --c.state->timer;
    if (c.state->timer == 0u) {
        c.state->timer = kFanHoldTicks;
        ++c.state->mode;
    }
}
void FanBeams(FanStepContext& c) {
    c.state->beam_amount = kFanBeamAmount;
    EmitFanPortalDraw(*c.state, c.emitter, false, true);
    if (c.state->timer > 0u) --c.state->timer;
    if (c.state->timer == 0u) {
        c.state->timer = kFanHoldTicks;
        ++c.state->mode;
        c.result->sfx_id = kSfxPortalClose;
    }
}
void FanShrink(FanStepContext& c) {
    if (c.state->radius > 0) c.state->radius = static_cast<i16>(c.state->radius - kFanRadiusStep);
    if (c.state->tint_r >= kFanTintStep) c.state->tint_r = static_cast<u8>(c.state->tint_r - kFanTintStep);
    c.state->beam_amount = kFanBeamAmount;
    EmitFanPortalDraw(*c.state, c.emitter, false, true);
    if (c.state->timer > 0u) --c.state->timer;
    if (c.state->timer == 0u) {
        c.state->timer = kFanFadeTicks;
        c.state->beam_amount = kFanBeamAmount;
        ++c.state->mode;
    }
}
void FanFade(FanStepContext& c) {
    c.state->beam_amount = static_cast<i16>(std::max(0, static_cast<i32>(c.state->beam_amount) - kFanBeamFadeStep));
    EmitFanPortalDraw(*c.state, c.emitter, false, true);
    if (c.state->timer > 0u) --c.state->timer;
    if (c.state->timer == 0u) {
        c.state->active = false;
        c.result->finished = true;
    }
}

using FanStepFn = void (*)(FanStepContext&);
constexpr std::array<FanStepFn, 8u> kFanPortalSteps{{
    FanStart,
    FanGrow,
    FanHold,
    FanPanelsIn,
    FanPanelsOut,
    FanBeams,
    FanShrink,
    FanFade,
}};

// --- SCE15EF1: Orb / Dissolve / Ring / Reform ---
constexpr i32 kOrbSparkVelCenter = 8;
constexpr f32 kOrbSparkVelScale = 0.25f;
constexpr u8 kOrbSparkLife = 16u;
constexpr f32 kSparkTriSize = 4.0f;
constexpr f32 kOrbShardAngleStep = 0.12f;
constexpr u8 kOrbShortTicks = 8u;
constexpr i16 kOrbGrowStep = 0x20;
constexpr u8 kOrbHoldTicks = 64u;
constexpr u8 kOrbRiseTicks = 32u;
constexpr f32 kOrbRiseStepZ = 12.0f;
constexpr i32 kOrbShrinkStep = 6;
constexpr usize kOrbShardCount = 16u;
constexpr f32 kOrbShardBaseRadius = 12.0f;
constexpr usize kOrbShardRingMod = 4u;
constexpr f32 kOrbShardRingStep = 5.0f;
constexpr f32 kOrbShardScale = 5.0f;
constexpr u8 kOrbSparkleVar = 0x14u;
constexpr f32 kOrbFlightTicksF = 128.0f;
constexpr u8 kOrbFlyTicks = 32u;
constexpr f32 kOrbFlyBeamHalfW = 4.0f;
constexpr u8 kOrbFlyWaitTicks = 128u;
constexpr f32 kOrbFlyWaitBeamHalfW = 6.0f;
constexpr u8 kOrbFadeVar = 0x17u;
constexpr u8 kOrbFadeStep = 16u;
constexpr f32 kOrbFadeRadius = 20.0f;
constexpr f32 kRingOuterThickness = 8.0f;
constexpr f32 kRingInnerThickness = 6.0f;
constexpr u32 kTrailColorBase = 0x80u;
constexpr u32 kTrailColorMask = 0x7Fu;
constexpr u8 kDissolveModeSeeded = 3u;
constexpr u8 kDissolveModeDone = 4u;
constexpr u8 kDissolveFadeStep = 8u;
constexpr u8 kReformStartVar = 0x29u;
constexpr f32 kReformScatterScale = 12.0f;
constexpr f32 kReformPullFactor = 0.2f;
constexpr u8 kReformModeDone = 3u;
constexpr u8 kRingPulseTicks = 20u;
constexpr f32 kRingFastAccel = 4.0f;
constexpr f32 kRingStepScale = 0.05f;
constexpr u8 kRingModeDone = 3u;

struct OrbStepContext {
    SceneOrbPortalState* state = nullptr;
    u8 script_var0 = 0u;
    PsxPrimEmitter* emitter = nullptr;
    SceneEffectStepResult* result = nullptr;
};

void SpawnOrbSpark(SceneOrbPortalState& s) {
    for (auto& sp : s.sparks) {
        if (!sp.active) {
            sp.active = true;
            sp.x = s.pos_x;
            sp.y = s.pos_y;
            sp.vx = static_cast<f32>(static_cast<i32>(NextRng(s.rng_state) & kNibbleMask) - kOrbSparkVelCenter) *
                    kOrbSparkVelScale;
            sp.vy = static_cast<f32>(static_cast<i32>(NextRng(s.rng_state) & kNibbleMask) - kOrbSparkVelCenter) *
                    kOrbSparkVelScale;
            sp.life = kOrbSparkLife;
            return;
        }
    }
}

void DrawOrbSparksAndShards(SceneOrbPortalState& s, PsxPrimEmitter* emitter, bool draw_sparks, bool draw_shards) {
    if (draw_sparks) {
        for (auto& sp : s.sparks) {
            if (!sp.active) continue;
            sp.x += sp.vx;
            sp.y += sp.vy;
            if (sp.life <= 1u) {
                sp.active = false;
                continue;
            }
            --sp.life;
            EmitScenarioSparkTri(emitter, sp.x, sp.y, kSparkTriSize);
        }
    }
    if (draw_shards) {
        for (auto& sh : s.shards) {
            if (sh.fade == 0u || sh.scale <= 0.0f) continue;
            sh.angle += kOrbShardAngleStep;
            const f32 sx = s.pos_x + (std::cos(sh.angle) * sh.radius);
            const f32 sy = s.pos_y + (std::sin(sh.angle) * sh.radius * 0.6f);
            EmitTriFan(emitter, sx, sy, sh.scale, sh.scale, kSegQuad, sh.fade, sh.fade, kByteMaxU8, 0u, 0u, 0u,
                       kOtZEffectFront, kLayerEffectFront, PsxAbrMode::Additive);
        }
    }
}

void OrbStart(OrbStepContext& c) {
    c.state->timer = kOrbShortTicks;
    c.state->radius = 0;
    ++c.state->mode;
    c.result->sfx_id = kSfxOrbStart;
}
void OrbGrow(OrbStepContext& c) {
    c.state->radius = static_cast<i16>(c.state->radius + kOrbGrowStep);
    const f32 r = static_cast<f32>(c.state->radius) * 0.2f;
    EmitTriFan(c.emitter, c.state->pos_x, c.state->pos_y, r, r, kSegHex, kColorE0, kColor90, kByteMaxU8, 0u, 0u, 0u,
               kOtZEffectFront, kLayerEffectFront, PsxAbrMode::Additive);
    if (c.state->timer > 0u) --c.state->timer;
    if (c.state->timer == 0u) {
        c.state->timer = kOrbHoldTicks;
        ++c.state->mode;
    }
}
void OrbHold(OrbStepContext& c) {
    const f32 r = static_cast<f32>(c.state->radius) * 0.2f;
    EmitTriFan(c.emitter, c.state->pos_x, c.state->pos_y, r, r, kSegHex, kColorE0, kColor90, kByteMaxU8, 0u, 0u, 0u,
               kOtZEffectFront, kLayerEffectFront, PsxAbrMode::Additive);
    if (c.state->timer > 0u) --c.state->timer;
    if (c.state->timer == 0u) {
        c.state->timer = kOrbRiseTicks;
        ++c.state->mode;
    }
}
void OrbRise(OrbStepContext& c) {
    c.state->pos_z += kOrbRiseStepZ;
    c.state->pos_y -= 1.0f;
    c.state->radius = static_cast<i16>(std::max(0, static_cast<i32>(c.state->radius) - kOrbShrinkStep));
    const f32 r = static_cast<f32>(c.state->radius) * 0.2f;
    EmitTriFan(c.emitter, c.state->pos_x, c.state->pos_y, r, r, kSegHex, kColorE0, kColor90, kByteMaxU8, 0u, 0u, 0u,
               kOtZEffectFront, kLayerEffectFront, PsxAbrMode::Additive);
    if (c.state->timer > 0u) --c.state->timer;
    if (c.state->timer == 0u) {
        c.state->timer = kOrbRiseTicks;
        c.state->spark_phase = 0u;
        for (usize i = 0u; i < kOrbShardCount; ++i) {
            c.state->shards[i] = {
                .angle = static_cast<f32>(i) * (kTwoPi / static_cast<f32>(kOrbShardCount)),
                .radius = kOrbShardBaseRadius + static_cast<f32>(i % kOrbShardRingMod) * kOrbShardRingStep,
                .scale = kOrbShardScale,
                .fade = kColorC0,
            };
        }
        ++c.state->mode;
    }
}
void OrbSparkle(OrbStepContext& c) {
    if ((c.state->spark_phase++ & kTwoBitMask) == 0u) SpawnOrbSpark(*c.state);
    DrawOrbSparksAndShards(*c.state, c.emitter, true, true);
    if (c.script_var0 == kOrbSparkleVar) {
        c.state->vel_x = (c.state->target_x - c.state->pos_x) / kOrbFlightTicksF;
        c.state->vel_y = (c.state->target_y - c.state->pos_y) / kOrbFlightTicksF;
        c.state->vel_z = (c.state->target_z - c.state->pos_z) / kOrbFlightTicksF;
        ++c.state->mode;
    }
}
void OrbLaunch(OrbStepContext& c) {
    if ((c.state->spark_phase++ & kTwoBitMask) == 0u) SpawnOrbSpark(*c.state);
    DrawOrbSparksAndShards(*c.state, c.emitter, true, true);
    c.state->timer = kOrbFlyTicks;
    ++c.state->mode;
    c.result->sfx_id = kSfxOrbLaunch;
}
void OrbFly(OrbStepContext& c) {
    if ((c.state->spark_phase++ & kTwoBitMask) == 0u) SpawnOrbSpark(*c.state);
    DrawOrbSparksAndShards(*c.state, c.emitter, true, true);
    EmitQuad(c.emitter, c.state->pos_x - kOrbFlyBeamHalfW, c.state->pos_y, c.state->pos_x + kOrbFlyBeamHalfW,
             c.state->pos_y, c.state->target_x - kOrbFlyBeamHalfW, c.state->target_y,
             c.state->target_x + kOrbFlyBeamHalfW, c.state->target_y, kColor40, kColor40, kColor80, 0u, 0u, 0u,
             kOtZEffectFront, kLayerEffectFront, PsxAbrMode::Additive);
    c.state->pos_x += c.state->vel_x;
    c.state->pos_y += c.state->vel_y;
    c.state->pos_z += c.state->vel_z;
    if (c.state->timer > 0u) --c.state->timer;
    if (c.state->timer == 0u) {
        c.state->timer = kOrbFlyWaitTicks;
        ++c.state->mode;
    }
}
void OrbFlyWait(OrbStepContext& c) {
    if ((c.state->spark_phase++ & kTwoBitMask) == 0u) SpawnOrbSpark(*c.state);
    DrawOrbSparksAndShards(*c.state, c.emitter, true, true);
    EmitQuad(c.emitter, c.state->pos_x - kOrbFlyWaitBeamHalfW, c.state->pos_y, c.state->pos_x + kOrbFlyWaitBeamHalfW,
             c.state->pos_y, c.state->target_x - kOrbFlyWaitBeamHalfW, c.state->target_y,
             c.state->target_x + kOrbFlyWaitBeamHalfW, c.state->target_y, kColor40, kColor40, kColor80, 0u, 0u, 0u,
             kOtZEffectFront, kLayerEffectFront, PsxAbrMode::Additive);
    if (c.script_var0 == kOrbFadeVar) {
        c.state->fade_level = kColor80;
        c.state->timer = kOrbShortTicks;
        ++c.state->mode;
        c.result->sfx_id = kSfxOrbFade;
    }
}
void OrbFade(OrbStepContext& c) {
    c.state->fade_level =
        c.state->fade_level >= kOrbFadeStep ? static_cast<u8>(c.state->fade_level - kOrbFadeStep) : 0u;
    DrawOrbSparksAndShards(*c.state, c.emitter, true, false);
    if (c.state->fade_level > 0u) {
        EmitTriFan(c.emitter, c.state->pos_x, c.state->pos_y, kOrbFadeRadius, kOrbFadeRadius, kSegDodec,
                   c.state->fade_level, c.state->fade_level, c.state->fade_level, 0u, 0u, 0u, kOtZEffectFront,
                   kLayerEffectFront, PsxAbrMode::Additive);
    }
    if (c.state->timer > 0u) --c.state->timer;
    if (c.state->timer == 0u) {
        c.state->active = false;
        c.result->finished = true;
    }
}

using OrbStepFn = void (*)(OrbStepContext&);
constexpr std::array<OrbStepFn, 9u> kOrbPortalSteps{{
    OrbStart,
    OrbGrow,
    OrbHold,
    OrbRise,
    OrbSparkle,
    OrbLaunch,
    OrbFly,
    OrbFlyWait,
    OrbFade,
}};

void EmitRingPair(const SceneOrbPortalState& s, PsxPrimEmitter* emitter) {
    if (s.ring_outer_r > 0.0f) {
        EmitRingFan(emitter, s.pos_x, s.pos_y, std::max(0.0f, s.ring_outer_r - kRingOuterThickness), s.ring_outer_r,
                    kSegHex, kByteMaxU8, kColor80, 0x00u, kColor80, kColor20, 0x00u, kOtZEffectFront, kLayerEffectFront,
                    PsxAbrMode::Additive);
    }
    if (s.ring_inner_r > 0.0f) {
        EmitRingFan(emitter, s.pos_x, s.pos_y, std::max(0.0f, s.ring_inner_r - kRingInnerThickness), s.ring_inner_r,
                    kSegHex, kColor20, kColor10, kColor10, 0x00u, 0x00u, 0x00u, kOtZEffectFront, kLayerEffectFront,
                    PsxAbrMode::Subtractive);
    }
}

void SeedTrailDots(SceneOrbPortalState& s) {
    for (usize i = 0u; i < kSceneTrailDotCap; ++i) {
        const f32 ang = static_cast<f32>(i) * (kTwoPi / static_cast<f32>(kSceneTrailDotCap));
        const f32 dist = static_cast<f32>(NextRng(s.rng_state) & kNibbleMask);
        s.trail_dots[i] = {
            .x = s.pos_x + (std::cos(ang) * dist),
            .y = s.pos_y + (std::sin(ang) * dist),
            .vx = std::cos(ang) * (1.0f + static_cast<f32>(NextRng(s.rng_state) & kTwoBitMask) * 0.5f),
            .vy = std::sin(ang) * (1.0f + static_cast<f32>(NextRng(s.rng_state) & kTwoBitMask) * 0.5f),
            .color = static_cast<u8>(kTrailColorBase + (NextRng(s.rng_state) & kTrailColorMask)),
            .active = true,
        };
    }
}

void EmitTrailDots(const SceneOrbPortalState& s, PsxPrimEmitter* emitter) {
    if (emitter == nullptr) return;
    for (const auto& dot : s.trail_dots) {
        if (!dot.active) continue;
        EmitQuad(emitter, dot.x, dot.y, dot.x + 2.0f, dot.y, dot.x, dot.y + 2.0f, dot.x + 2.0f, dot.y + 2.0f, dot.color,
                 dot.color, kByteMaxU8, dot.color, dot.color, kByteMaxU8, kOtZEffectFront, kLayerEffectFront,
                 PsxAbrMode::Additive);
    }
}

// --- SCE15EF2: Glow / Scan / Ellipse / Red Gradient ---
constexpr u8 kGlowModeShrink = 3u;
constexpr u8 kGlowModeDone = 4u;
constexpr u8 kGlowEdgeTicks = 16u;
constexpr u8 kGlowHoldTicks = 32u;
constexpr i16 kGlowRadiusStep = 0x10;
constexpr u8 kEllipseModeShrink = 3u;
constexpr u8 kEllipseModeDone = 4u;
constexpr u8 kEllipseGrowTicks = 10u;
constexpr i16 kEllipseGrowRx = 0x15;
constexpr i16 kEllipseGrowRy = 9;
constexpr u8 kEllipseHoldTicks = 90u;
constexpr u8 kEllipseShrinkVar = 9u;
constexpr u8 kEllipseShrinkTicks = 30u;
constexpr i32 kEllipseShrinkRx = 7;
constexpr i32 kEllipseShrinkRy = 3;
constexpr u8 kGlowScanStopVar = 14u;
constexpr u8 kGlowRedGradTicks = 16u;
constexpr i32 kGlowRedGradStep = 16;
constexpr u8 kRedGradModeDone = 3u;

void EmitGlowFan(const SceneGlowScanState& s, PsxPrimEmitter* emitter) {
    if (s.glow_radius <= 0) return;
    const f32 r = static_cast<f32>(s.glow_radius) * 0.25f + static_cast<f32>(s.frame_count & 1u);
    const u8 cr = static_cast<u8>((s.glow_color_mask & 4u) << 5u);
    const u8 cg = static_cast<u8>((s.glow_color_mask & 2u) << 6u);
    const u8 cb = static_cast<u8>((s.glow_color_mask & 1u) << 7u);
    EmitTriFan(emitter, s.center_x, s.center_y, r, r, kSeg32, cr, cg, cb, 0u, 0u, 0u, kOtZBackdrop, kLayerBackdrop,
               PsxAbrMode::Additive);
}

void EmitEllipseFan(const SceneGlowScanState& s, PsxPrimEmitter* emitter) {
    if (s.ellipse_rx <= 0 || s.ellipse_ry <= 0) return;
    const f32 parity = static_cast<f32>((s.frame_count & 1u) << 2u);
    EmitTriFan(emitter, s.center_x + parity, kScreenHeight + parity, static_cast<f32>(s.ellipse_rx),
               static_cast<f32>(s.ellipse_ry), kSeg32, kColor80, kColor20, kColor20, 0u, 0u, 0u, kOtZBackdrop,
               kLayerBackdrop, PsxAbrMode::Additive);
}

// --- SCE15EF3: Sparks / Pillar / Beam / Red Fade / Scan ---
constexpr f32 kSparkRefX = 23.0f;
constexpr f32 kSparkRefY = 18.0f;
constexpr f32 kSparkScaleX = 8.0f;
constexpr f32 kSparkScaleY = 6.0f;
constexpr f32 kSparkBaseVy = -1.5f;
constexpr f32 kSparkVyStep = 0.4f;
constexpr u8 kSparkLifeTicks = 120u;
constexpr u8 kPillarInitTicks = 32u;
constexpr f32 kPillarRiseStep = 8.0f;
constexpr u8 kPillarStopVar = 0x0Bu;
constexpr u8 kPillarModeDone = 4u;
constexpr f32 kBeamStartZ = 128.0f;
constexpr i16 kBeamStartRadA = 128;
constexpr i16 kBeamStartRadB = 384;
constexpr u8 kBeamDropTicks = 8u;
constexpr f32 kBeamDropStepZ = 16.0f;
constexpr u8 kBeamOpenTicks = 4u;
constexpr i16 kBeamPulseStep = 64;
constexpr u8 kBeamModeClose = 3u;
constexpr u8 kBeamModeShrink = 4u;
constexpr u8 kBeamShrinkTicks = 16u;
constexpr i32 kBeamShrinkStep = 16;
constexpr u8 kBeamModeDone = 5u;
constexpr f32 kBeamYScale = 0.25f;
constexpr i32 kRedFadeStep = 16;
constexpr u8 kRedFadeStepU8 = 16u;
constexpr u8 kRedFadeModeDone = 3u;
constexpr u8 kBeamRedGradTicks = 8u;
constexpr i32 kBeamRedGradStep = 32;
constexpr u32 kPreviewBaseTicks = 4u;

constexpr std::array<Vec2, kSceneSparkEmitterCount> kSparkOffsets{{
    {23.0f, 18.0f},
    {25.0f, 19.0f},
    {25.0f, 17.0f},
    {22.0f, 17.0f},
    {22.0f, 20.0f},
    {21.0f, 17.0f},
    {24.0f, 20.0f},
    {22.0f, 20.0f},
}};

void EmitPillarCylinder(const SceneBeamPillarState& s, PsxPrimEmitter* emitter) {
    const f32 top_y = std::max(0.0f, s.center_y - s.pillar_z);
    for (usize i = 0u; i < kSegHex; ++i) {
        const f32 a0 = static_cast<f32>(i) * (kTwoPi / 16.0f);
        const f32 a1 = static_cast<f32>(i + 1u) * (kTwoPi / 16.0f);
        const f32 x0 = s.center_x + (std::cos(a0) * 20.0f);
        const f32 x1 = s.center_x + (std::cos(a1) * 20.0f);
        EmitQuad(emitter, x0, top_y, x1, top_y, x0, s.center_y, x1, s.center_y, 0x00u, kColor80, kColor80, 0x00u,
                 kColor20, kColor20, kOtZUi, kLayerUi, PsxAbrMode::Additive);
    }
}

void EmitBeamRing(const SceneBeamPillarState& s, PsxPrimEmitter* emitter) {
    const f32 r0 = static_cast<f32>(std::max<i16>(0, s.beam_radius_a)) * 0.125f;
    const f32 r1 = static_cast<f32>(std::max<i16>(0, s.beam_radius_b)) * 0.125f;
    const f32 inner = std::min(r0, r1);
    const f32 outer = std::max(r0, r1);
    EmitRingFan(emitter, s.center_x, s.center_y - (s.beam_z * kBeamYScale), inner, outer, kSegHex, kColorC0, kColorC0,
                kColorC0, 0u, 0u, 0u, kOtZUi, kLayerUi, PsxAbrMode::Additive);
}

} // namespace

// --- Public Scene Effects API ---
void InitSceneBandEffect(SceneBandEffectState& state, f32 origin_x, f32 origin_y, f32 origin_z) noexcept {
    state = {};
    state.origin_x = origin_x;
    state.origin_y = origin_y;
    state.origin_z = origin_z;
    state.mode = 0u;
}

SceneEffectStepResult StepSceneBandEffect(SceneBandEffectState& state, PsxPrimEmitter* emitter) {
    SceneEffectStepResult result{};
    if (state.mode == 0u) {
        state.children[0] = {.part_kind = 0u, .active = true};
        for (usize i = 0u; i < kBandOrbitGroupCount; ++i) {
            state.children[1u + i] = {.part_kind = 1u, .orbit_seed = static_cast<u8>(i), .active = true};
            state.children[kBandPart2StartIdx + i] = {
                .part_kind = 2u, .orbit_seed = static_cast<u8>(i), .active = true};
        }
        state.mode = 2u;
        result.sfx_id = kSfxBandStart;
        return result;
    }
    if (state.mode == 1u) {
        if (state.finished_children >= kSceneBandChildCount) result.finished = true;
        return result;
    }
    for (auto& child : state.children) {
        if (!child.active) continue;
        BandStepContext ctx{&state, &child};
        if (child.part_kind == 0u) {
            (void)DispatchByteFrom(kBandPart0Steps, 0u, child.step_index, ctx);
        } else if (child.part_kind == 1u) {
            (void)DispatchByteFrom(kBandPart1Steps, 0u, child.step_index, ctx);
        } else {
            (void)DispatchByteFrom(kBandPart2Steps, 0u, child.step_index, ctx);
        }
        if (child.active && child.step_index != 0u) {
            EmitBandVisuals(state, child, emitter);
        }
    }
    if (state.finished_children >= kSceneBandChildCount) {
        state.mode = 1u;
        result.finished = true;
    }
    return result;
}

void InitSceneFanPortal(SceneFanPortalState& state, f32 center_x, f32 center_y) noexcept {
    state = {};
    state.center_x = center_x;
    state.center_y = center_y;
    state.target_x = center_x;
    state.target_y = center_y - kFanTargetOffsetY;
    state.active = true;
}

SceneEffectStepResult StepSceneFanPortal(SceneFanPortalState& state, PsxPrimEmitter* emitter) {
    SceneEffectStepResult result{};
    if (!state.active) {
        result.finished = true;
        return result;
    }
    FanStepContext ctx{&state, emitter, &result};
    if (!DispatchByteFrom(kFanPortalSteps, 0u, state.mode, ctx)) {
        state.active = false;
        result.finished = true;
    }
    return result;
}

void InitSceneOrbPortal(SceneOrbPortalState& state, f32 pos_x, f32 pos_y) noexcept {
    state = {};
    state.pos_x = pos_x;
    state.pos_y = pos_y;
    state.active = true;
}

SceneEffectStepResult StepSceneOrbPortal(SceneOrbPortalState& state, u8 script_var0, PsxPrimEmitter* emitter) {
    SceneEffectStepResult result{};
    if (!state.active) {
        result.finished = true;
        return result;
    }
    OrbStepContext ctx{&state, script_var0, emitter, &result};
    if (!DispatchByteFrom(kOrbPortalSteps, 0u, state.mode, ctx)) {
        state.active = false;
        result.finished = true;
    }
    return result;
}

SceneEffectStepResult StepSceneRingPulse(SceneOrbPortalState& state, bool rewind, PsxPrimEmitter* emitter) {
    SceneEffectStepResult result{};
    if (state.ring_mode == 0u) {
        state.ring_timer = kRingPulseTicks;
        state.ring_outer_r = 0.0f;
        state.ring_inner_r = 0.0f;
        state.ring_outer_v = 0.0f;
        state.ring_inner_v = 0.0f;
        if (rewind) {
            for (u32 i = 0u; i < kRingPulseTicks; ++i) {
                state.ring_outer_v += 2.0f;
                state.ring_inner_v += kRingFastAccel;
                state.ring_outer_r += state.ring_outer_v;
                state.ring_inner_r += state.ring_inner_v;
            }
            state.ring_mode = 2u;
        } else {
            state.ring_mode = 1u;
        }
        result.sfx_id = kSfxRingPulse;
        return result;
    }
    if (state.ring_mode == 1u) {
        state.ring_outer_v += kRingFastAccel;
        state.ring_inner_v += 2.0f;
        state.ring_outer_r += state.ring_outer_v * kRingStepScale;
        state.ring_inner_r += state.ring_inner_v * kRingStepScale;
        EmitRingPair(state, emitter);
    } else if (state.ring_mode == 2u) {
        EmitRingPair(state, emitter);
        state.ring_outer_r = std::max(0.0f, state.ring_outer_r - state.ring_outer_v * kRingStepScale);
        state.ring_inner_r = std::max(0.0f, state.ring_inner_r - state.ring_inner_v * kRingStepScale);
        state.ring_outer_v = std::max(0.0f, state.ring_outer_v - 2.0f);
        state.ring_inner_v = std::max(0.0f, state.ring_inner_v - kRingFastAccel);
    }
    if (state.ring_timer > 0u) --state.ring_timer;
    if (state.ring_timer == 0u) {
        state.ring_mode = kRingModeDone;
        result.finished = true;
    }
    return result;
}

SceneEffectStepResult StepSceneDissolve(SceneOrbPortalState& state, PsxPrimEmitter* emitter) {
    SceneEffectStepResult result{};
    if (state.dissolve_mode < 2u) {
        ++state.dissolve_mode;
        return result;
    }
    if (state.dissolve_mode == 2u) {
        SeedTrailDots(state);
        state.dissolve_mode = kDissolveModeSeeded;
    } else if (state.dissolve_mode == kDissolveModeSeeded) {
        for (auto& dot : state.trail_dots) {
            if (!dot.active) continue;
            dot.x += dot.vx;
            dot.y += dot.vy;
            dot.color = dot.color >= kDissolveFadeStep ? static_cast<u8>(dot.color - kDissolveFadeStep) : 0u;
            if (dot.color == 0u) dot.active = false;
        }
        EmitTrailDots(state, emitter);
        const bool alive = std::ranges::any_of(state.trail_dots, [](const SceneTrailDot& d) { return d.active; });
        if (!alive) {
            state.dissolve_mode = kDissolveModeDone;
            result.finished = true;
        }
    } else {
        result.finished = true;
    }
    return result;
}

SceneEffectStepResult StepSceneReform(SceneOrbPortalState& state, u8 script_var0, PsxPrimEmitter* emitter) {
    SceneEffectStepResult result{};
    if (state.reform_mode == 0u) {
        if (script_var0 == kReformStartVar) ++state.reform_mode;
        return result;
    }
    if (state.reform_mode == 1u) {
        SeedTrailDots(state);
        for (auto& dot : state.trail_dots) {
            dot.x += dot.vx * kReformScatterScale;
            dot.y += dot.vy * kReformScatterScale;
        }
        state.reform_mode = 2u;
        return result;
    }
    if (state.reform_mode == 2u) {
        bool remaining = false;
        for (auto& dot : state.trail_dots) {
            if (!dot.active) continue;
            dot.x += (state.pos_x - dot.x) * kReformPullFactor;
            dot.y += (state.pos_y - dot.y) * kReformPullFactor;
            if (std::fabs(state.pos_x - dot.x) > 1.0f || std::fabs(state.pos_y - dot.y) > 1.0f) remaining = true;
        }
        EmitTrailDots(state, emitter);
        if (!remaining) {
            state.reform_mode = kReformModeDone;
            result.finished = true;
        }
        return result;
    }
    result.finished = true;
    return result;
}

void InitSceneGlowScan(SceneGlowScanState& state, f32 center_x, f32 center_y) noexcept {
    state = {};
    state.center_x = center_x;
    state.center_y = center_y;
    state.scan.mode = 1u;
    state.active = true;
}

SceneEffectStepResult StepSceneGlowScan(SceneGlowScanState& state, u8 script_var0, PsxPrimEmitter* emitter) {
    SceneEffectStepResult result{};
    ++state.frame_count;

    // Glow 4-mode state machine (Start -> Grow -> Hold -> Shrink).
    if (state.glow_mode == 0u) {
        state.glow_timer = kGlowEdgeTicks;
        state.glow_radius = 0;
        state.glow_mode = 1u;
    } else if (state.glow_mode == 1u) {
        state.glow_radius = static_cast<i16>(state.glow_radius + kGlowRadiusStep);
        if (--state.glow_timer == 0u) {
            state.glow_timer = kGlowHoldTicks;
            state.glow_mode = 2u;
        }
    } else if (state.glow_mode == 2u) {
        if (--state.glow_timer == 0u) {
            state.glow_timer = kGlowEdgeTicks;
            state.glow_mode = kGlowModeShrink;
        }
    } else if (state.glow_mode == kGlowModeShrink) {
        state.glow_radius = static_cast<i16>(std::max(0, static_cast<i32>(state.glow_radius) - kGlowRadiusStep));
        if (state.glow_timer > 0u) --state.glow_timer;
        if (state.glow_timer == 0u) state.glow_mode = kGlowModeDone;
    }
    if (state.glow_mode >= 1u && state.glow_mode <= kGlowModeShrink) EmitGlowFan(state, emitter);

    // Ellipse 4-mode state machine (Start -> Grow -> Hold until var[0]==9 -> Shrink).
    if (state.ellipse_mode == 0u) {
        state.ellipse_timer = kEllipseGrowTicks;
        state.ellipse_rx = 0;
        state.ellipse_ry = 0;
        state.ellipse_mode = 1u;
    } else if (state.ellipse_mode == 1u) {
        state.ellipse_rx = static_cast<i16>(state.ellipse_rx + kEllipseGrowRx);
        state.ellipse_ry = static_cast<i16>(state.ellipse_ry + kEllipseGrowRy);
        if (--state.ellipse_timer == 0u) {
            state.ellipse_timer = kEllipseHoldTicks;
            state.ellipse_mode = 2u;
        }
    } else if (state.ellipse_mode == 2u) {
        if (script_var0 == kEllipseShrinkVar) {
            state.ellipse_timer = kEllipseShrinkTicks;
            state.ellipse_mode = kEllipseModeShrink;
        }
    } else if (state.ellipse_mode == kEllipseModeShrink) {
        state.ellipse_rx = static_cast<i16>(std::max(0, static_cast<i32>(state.ellipse_rx) - kEllipseShrinkRx));
        state.ellipse_ry = static_cast<i16>(std::max(0, static_cast<i32>(state.ellipse_ry) - kEllipseShrinkRy));
        if (state.ellipse_timer > 0u) --state.ellipse_timer;
        if (state.ellipse_timer == 0u) state.ellipse_mode = kEllipseModeDone;
    }
    if (state.ellipse_mode >= 1u && state.ellipse_mode <= kEllipseModeShrink) EmitEllipseFan(state, emitter);

    // Scan bars (Spawn while var[0] != 14, then Drain).
    if (state.scan.mode == 1u) {
        if (state.scan.spawn_timer == 0u) {
            ClaimScanBar(state.scan);
            state.scan.spawn_timer =
                static_cast<u8>((NextRng(state.scan.rng_state) & kNibbleMask) + kScanBarBaseSpawnTicks);
        } else {
            --state.scan.spawn_timer;
        }
        (void)UpdateScanBars(state.scan, kScreenHeight, emitter);
        if (script_var0 == kGlowScanStopVar) state.scan.mode = 2u;
    } else if (state.scan.mode == 2u) {
        if (!UpdateScanBars(state.scan, kScreenHeight, emitter)) state.scan.mode = 0u;
    }

    // Red gradient (Start -> FadeIn 16 -> FadeOut 16).
    if (state.red_grad_mode == 0u) {
        state.red_grad_timer = kGlowRedGradTicks;
        state.red_grad_mode = 1u;
    } else if (state.red_grad_mode == 1u) {
        EmitRedGradient(emitter, ClampU8(static_cast<i32>(kGlowRedGradTicks - state.red_grad_timer) * kGlowRedGradStep),
                        kOtZBackdrop, kLayerBackdrop);
        if (--state.red_grad_timer == 0u) {
            state.red_grad_timer = kGlowRedGradTicks;
            state.red_grad_mode = 2u;
        }
    } else if (state.red_grad_mode == 2u) {
        EmitRedGradient(emitter, ClampU8(static_cast<i32>(state.red_grad_timer) * kGlowRedGradStep), kOtZBackdrop,
                        kLayerBackdrop);
        if (--state.red_grad_timer == 0u) state.red_grad_mode = kRedGradModeDone;
    }

    if (state.glow_mode >= kGlowModeDone && state.ellipse_mode >= kEllipseModeDone && state.scan.mode == 0u &&
        state.red_grad_mode >= kRedGradModeDone) {
        state.active = false;
        result.finished = true;
    }
    return result;
}

void InitSceneBeamPillar(SceneBeamPillarState& state, f32 center_x, f32 center_y) noexcept {
    state = {};
    state.center_x = center_x;
    state.center_y = center_y;
    state.scan.mode = 1u;
    state.active = true;
}

namespace {

void StepBeamPillarSparks(SceneBeamPillarState& state, u32 draw_flags, PsxPrimEmitter* emitter) {
    if (state.sparks_mode == 0u) {
        for (usize i = 0u; i < kSceneSparkEmitterCount; ++i) {
            state.emitters[i] = {
                .x = state.center_x + ((kSparkOffsets[i].x - kSparkRefX) * kSparkScaleX),
                .y = state.center_y + ((kSparkOffsets[i].y - kSparkRefY) * kSparkScaleY),
                .vy = kSparkBaseVy - static_cast<f32>(i & kTwoBitMask) * kSparkVyStep,
                .life = kSparkLifeTicks,
                .active = true,
            };
        }
        state.sparks_timer = kSparkLifeTicks;
        state.sparks_mode = 1u;
        return;
    }
    if (state.sparks_mode != 1u) return;
    if (draw_flags == 0u) {
        state.sparks_mode = 2u;
        return;
    }
    for (auto& em : state.emitters) {
        if (!em.active) continue;
        em.y += em.vy;
        if (em.life <= 1u) {
            em.y = state.center_y;
            em.life = kSparkLifeTicks;
        } else {
            --em.life;
        }
        EmitScenarioSparkTri(emitter, em.x, em.y, kSparkTriSize);
    }
}

void StepBeamPillarCylinderAndBeam(SceneBeamPillarState& state, u8 script_var0, PsxPrimEmitter* emitter,
                                   SceneEffectStepResult& result) {
    // Pillar (Start -> Rise until var[0]==0xB -> Clear).
    if (state.pillar_mode == 0u) {
        state.pillar_z = 0.0f;
        state.pillar_timer = kPillarInitTicks;
        state.pillar_mode = 1u;
    } else if (state.pillar_mode == 1u) {
        state.pillar_z += kPillarRiseStep;
        EmitPillarCylinder(state, emitter);
        if (script_var0 == kPillarStopVar) state.pillar_mode = kPillarModeDone;
    }

    // Beam (Start SFX 2 -> Drop 8 -> Open 4 -> Close 2 -> Shrink 16).
    if (state.beam_mode == 0u) {
        state.beam_z = kBeamStartZ;
        state.beam_radius_a = kBeamStartRadA;
        state.beam_radius_b = kBeamStartRadB;
        state.beam_timer = kBeamDropTicks;
        state.beam_mode = 1u;
        result.sfx_id = kSfxBeamDrop;
    } else if (state.beam_mode == 1u) {
        state.beam_z = std::max(0.0f, state.beam_z - kBeamDropStepZ);
        EmitBeamRing(state, emitter);
        if (--state.beam_timer == 0u) {
            state.beam_timer = kBeamOpenTicks;
            state.beam_mode = 2u;
        }
    } else if (state.beam_mode == 2u) {
        state.beam_radius_a = static_cast<i16>(state.beam_radius_a + kBeamPulseStep);
        state.beam_radius_b = static_cast<i16>(state.beam_radius_b - kBeamPulseStep);
        EmitBeamRing(state, emitter);
        if (--state.beam_timer == 0u) {
            state.beam_timer = 2u;
            state.beam_mode = kBeamModeClose;
        }
    } else if (state.beam_mode == kBeamModeClose) {
        state.beam_radius_a = static_cast<i16>(state.beam_radius_a - kBeamPulseStep);
        state.beam_radius_b = static_cast<i16>(state.beam_radius_b + kBeamPulseStep);
        EmitBeamRing(state, emitter);
        if (--state.beam_timer == 0u) {
            state.beam_timer = kBeamShrinkTicks;
            state.beam_mode = kBeamModeShrink;
        }
    } else if (state.beam_mode == kBeamModeShrink) {
        state.beam_radius_a = static_cast<i16>(std::max(0, static_cast<i32>(state.beam_radius_a) - kBeamShrinkStep));
        state.beam_radius_b = static_cast<i16>(std::max(0, static_cast<i32>(state.beam_radius_b) - kBeamShrinkStep));
        EmitBeamRing(state, emitter);
        if (--state.beam_timer == 0u) state.beam_mode = kBeamModeDone;
    }
}

void StepBeamPillarFadesAndScan(SceneBeamPillarState& state, u32 draw_flags, PsxPrimEmitter* emitter) {
    // Red fade pulse (Start -> FadeIn +16 -> FadeOut -16).
    if (state.red_fade_mode == 0u) {
        state.red_fade_level = 0u;
        state.red_fade_mode = 1u;
    } else if (state.red_fade_mode == 1u) {
        const i32 next = static_cast<i32>(state.red_fade_level) + kRedFadeStep;
        if (next >= kByteMax) {
            state.red_fade_level = kByteMaxU8;
            state.red_fade_mode = 2u;
        } else {
            state.red_fade_level = static_cast<u8>(next);
        }
        EmitRedGradient(emitter, state.red_fade_level, kOtZUi, kLayerUi);
    } else if (state.red_fade_mode == 2u) {
        state.red_fade_level =
            state.red_fade_level >= kRedFadeStepU8 ? static_cast<u8>(state.red_fade_level - kRedFadeStepU8) : 0u;
        if (draw_flags != 0u) EmitRedGradient(emitter, state.red_fade_level, kOtZUi, kLayerUi);
        if (state.red_fade_level == 0u) state.red_fade_mode = draw_flags == 0u ? kRedFadeModeDone : 1u;
    }

    // Scan bars.
    if (state.scan.mode == 1u) {
        if (state.scan.spawn_timer == 0u) {
            ClaimScanBar(state.scan);
            state.scan.spawn_timer =
                static_cast<u8>((NextRng(state.scan.rng_state) & kNibbleMask) + kScanBarBaseSpawnTicks);
        } else {
            --state.scan.spawn_timer;
        }
        if (draw_flags != 0u) (void)UpdateScanBars(state.scan, kScreenHeight, emitter);
        if (draw_flags == 0u) state.scan.mode = 0u;
    }

    // Red gradient (8-tick fade).
    if (state.red_grad_mode == 0u) {
        state.red_grad_timer = kBeamRedGradTicks;
        state.red_grad_mode = 1u;
    } else if (state.red_grad_mode == 1u) {
        EmitRedGradient(emitter, ClampU8(static_cast<i32>(kBeamRedGradTicks - state.red_grad_timer) * kBeamRedGradStep),
                        kOtZBackdrop, kLayerBackdrop);
        if (--state.red_grad_timer == 0u) {
            state.red_grad_timer = kBeamRedGradTicks;
            state.red_grad_mode = 2u;
        }
    } else if (state.red_grad_mode == 2u) {
        EmitRedGradient(emitter, ClampU8(static_cast<i32>(state.red_grad_timer) * kBeamRedGradStep), kOtZBackdrop,
                        kLayerBackdrop);
        if (--state.red_grad_timer == 0u) state.red_grad_mode = kRedGradModeDone;
    }
}

} // namespace

SceneEffectStepResult StepSceneBeamPillar(SceneBeamPillarState& state, u8 script_var0, u32 draw_flags,
                                          PsxPrimEmitter* emitter) {
    SceneEffectStepResult result{};
    StepBeamPillarSparks(state, draw_flags, emitter);
    StepBeamPillarCylinderAndBeam(state, script_var0, emitter, result);
    StepBeamPillarFadesAndScan(state, draw_flags, emitter);
    if (draw_flags == 0u && state.beam_mode >= kBeamModeDone && state.red_fade_mode >= kRedFadeModeDone) {
        state.active = false;
        result.finished = true;
    }
    return result;
}

void EmitSceneEffectPreview(SceneEffectKind kind, PsxPrimEmitter* emitter, f32 center_x, f32 center_y, u32 phase_tick) {
    if (emitter == nullptr || kind == SceneEffectKind::None) return;
    const u32 phase_extra = phase_tick & kTwoBitMask;
    switch (kind) {
    case SceneEffectKind::BandOrbit: {
        SceneBandEffectState st{};
        InitSceneBandEffect(st, center_x, center_y);
        for (u32 i = 0u; i < kPreviewBaseTicks + phase_extra; ++i) (void)StepSceneBandEffect(st, emitter);
        break;
    }
    case SceneEffectKind::FanPortal: {
        SceneFanPortalState st{};
        InitSceneFanPortal(st, center_x, center_y);
        for (u32 i = 0u; i < kPreviewBaseTicks + phase_extra; ++i) (void)StepSceneFanPortal(st, emitter);
        break;
    }
    case SceneEffectKind::OrbPortal: {
        SceneOrbPortalState st{};
        InitSceneOrbPortal(st, center_x, center_y);
        for (u32 i = 0u; i < kPreviewBaseTicks + phase_extra; ++i) (void)StepSceneOrbPortal(st, 0u, emitter);
        break;
    }
    case SceneEffectKind::GlowScan: {
        SceneGlowScanState st{};
        InitSceneGlowScan(st, center_x, center_y);
        for (u32 i = 0u; i < 2u + phase_extra; ++i) (void)StepSceneGlowScan(st, 0u, emitter);
        break;
    }
    case SceneEffectKind::BeamPillar: {
        SceneBeamPillarState st{};
        InitSceneBeamPillar(st, center_x, center_y);
        for (u32 i = 0u; i < 2u + phase_extra; ++i) (void)StepSceneBeamPillar(st, 0u, 1u, emitter);
        break;
    }
    case SceneEffectKind::None:
        break;
    }
}

namespace {

constexpr f32 kInvScreenWidth = 1.0f / kScreenWidth;
constexpr f32 kInvScreenHeight = 1.0f / kScreenHeight;
constexpr f32 kOrthoAlphaNorm = 1.0f / 255.0f;
constexpr f32 kOrthoHalfAlpha = 0.5f;
constexpr f32 kOrthoAdditiveAlpha = 0.75f;
constexpr f32 kOrthoSubtractiveAlpha = 0.35f;
constexpr f32 kOrthoQuarterAdditiveAlpha = 0.25f;
constexpr f32 kAxisAlignedEps = 1e-3f;

[[nodiscard]] constexpr u32 MapSceneFxOrthoLayer(u32 emitter_layer) noexcept {
    if (emitter_layer <= kLayerBackdrop) return kSceneFxOrthoLayerBackdrop;
    if (emitter_layer >= kLayerUi) return kSceneFxOrthoLayerUi;
    return kSceneFxOrthoLayerFront;
}

[[nodiscard]] sdk::ColorRGBA ResolveOrthoFxColor(const PsxPrimitive& prim, usize vert_count) noexcept {
    f32 r = 0.0f;
    f32 g = 0.0f;
    f32 b = 0.0f;
    f32 a = 0.0f;
    const usize n = std::max<usize>(1u, vert_count);
    for (usize i = 0u; i < vert_count; ++i) {
        r += std::clamp(PsxPrimEmitter::DecodeGouraud2x(prim.verts[i].r), 0.0f, 1.0f);
        g += std::clamp(PsxPrimEmitter::DecodeGouraud2x(prim.verts[i].g), 0.0f, 1.0f);
        b += std::clamp(PsxPrimEmitter::DecodeGouraud2x(prim.verts[i].b), 0.0f, 1.0f);
        a += static_cast<f32>(prim.verts[i].a) * kOrthoAlphaNorm;
    }
    const f32 inv_n = 1.0f / static_cast<f32>(n);
    f32 abr_scale = 1.0f;
    if (prim.semi_transparent || prim.stp) {
        switch (prim.abr) {
        case PsxAbrMode::HalfAlpha:
            abr_scale = kOrthoHalfAlpha;
            break;
        case PsxAbrMode::Additive:
            abr_scale = kOrthoAdditiveAlpha;
            break;
        case PsxAbrMode::Subtractive:
            abr_scale = kOrthoSubtractiveAlpha;
            break;
        case PsxAbrMode::QuarterAdditive:
            abr_scale = kOrthoQuarterAdditiveAlpha;
            break;
        }
    }
    return {r * inv_n, g * inv_n, b * inv_n, std::clamp(a * inv_n * abr_scale, 0.0f, 1.0f)};
}

[[nodiscard]] sdk::Point2D ToOrthoNorm(const Vec3& p) noexcept {
    return {p.x * kInvScreenWidth, p.y * kInvScreenHeight};
}

[[nodiscard]] bool IsAxisAlignedQuad(const PsxPrimitive& prim) noexcept {
    const f32 x0 = prim.verts[0].position.x;
    const f32 y0 = prim.verts[0].position.y;
    const f32 x1 = prim.verts[1].position.x;
    const f32 y1 = prim.verts[1].position.y;
    const f32 x2 = prim.verts[2].position.x;
    const f32 y2 = prim.verts[2].position.y;
    const f32 x3 = prim.verts[3].position.x;
    const f32 y3 = prim.verts[3].position.y;
    const bool horiz_rect = std::fabs(y0 - y1) <= kAxisAlignedEps && std::fabs(y2 - y3) <= kAxisAlignedEps &&
                            std::fabs(x0 - x2) <= kAxisAlignedEps && std::fabs(x1 - x3) <= kAxisAlignedEps;
    const bool vert_rect = std::fabs(x0 - x1) <= kAxisAlignedEps && std::fabs(x2 - x3) <= kAxisAlignedEps &&
                           std::fabs(y0 - y2) <= kAxisAlignedEps && std::fabs(y1 - y3) <= kAxisAlignedEps;
    return horiz_rect || vert_rect;
}

void RecordStepSfx(PersistentSceneEffects& fx, const SceneEffectStepResult& step) {
    if (step.sfx_id != 0u) fx.pending_sfx.push_back(step.sfx_id);
}

} // namespace

void PersistentSceneEffects::Clear() noexcept {
    band = {};
    fan = {};
    orb = {};
    glow = {};
    beam = {};
    band_active = false;
    fan_active = false;
    orb_active = false;
    orb_ring_active = false;
    orb_ring_rewind = false;
    orb_dissolve_active = false;
    orb_reform_active = false;
    glow_active = false;
    beam_active = false;
    beam_draw_flags = 1u;
    pending_sfx.clear();
    ortho_prims.clear();
    ortho_quads.clear();
    ortho_tris.clear();
}

void StartPersistentSceneEffect(PersistentSceneEffects& fx, SceneEffectKind kind, f32 center_x, f32 center_y) noexcept {
    switch (kind) {
    case SceneEffectKind::BandOrbit:
        InitSceneBandEffect(fx.band, center_x, center_y);
        fx.band_active = true;
        break;
    case SceneEffectKind::FanPortal:
        InitSceneFanPortal(fx.fan, center_x, center_y);
        fx.fan_active = true;
        break;
    case SceneEffectKind::OrbPortal:
        InitSceneOrbPortal(fx.orb, center_x, center_y);
        fx.orb_active = true;
        fx.orb_ring_active = false;
        fx.orb_dissolve_active = false;
        fx.orb_reform_active = false;
        break;
    case SceneEffectKind::GlowScan:
        InitSceneGlowScan(fx.glow, center_x, center_y);
        fx.glow_active = true;
        break;
    case SceneEffectKind::BeamPillar:
        InitSceneBeamPillar(fx.beam, center_x, center_y);
        fx.beam_active = true;
        fx.beam_draw_flags = 1u;
        break;
    case SceneEffectKind::None:
        break;
    }
}

void StepPersistentSceneEffects(PersistentSceneEffects& fx, u8 script_var0, PsxPrimEmitter* emitter) {
    fx.pending_sfx.clear();
    fx.ortho_prims.clear();
    fx.ortho_quads.clear();
    fx.ortho_tris.clear();
    if (!fx.AnyActive()) return;

    PsxPrimEmitter local_emitter{};
    PsxPrimEmitter* target = emitter != nullptr ? emitter : &local_emitter;
    const usize start_idx = target->PrimitiveCount();

    if (fx.band_active) {
        const auto res = StepSceneBandEffect(fx.band, target);
        RecordStepSfx(fx, res);
        if (res.finished) fx.band_active = false;
    }
    if (fx.fan_active) {
        const auto res = StepSceneFanPortal(fx.fan, target);
        RecordStepSfx(fx, res);
        if (res.finished) fx.fan_active = false;
    }
    if (fx.orb_active) {
        const auto res = StepSceneOrbPortal(fx.orb, script_var0, target);
        RecordStepSfx(fx, res);
        if (res.finished) fx.orb_active = false;
    }
    if (fx.orb_ring_active) {
        const auto res = StepSceneRingPulse(fx.orb, fx.orb_ring_rewind, target);
        RecordStepSfx(fx, res);
        if (res.finished) fx.orb_ring_active = false;
    }
    if (fx.orb_dissolve_active) {
        const auto res = StepSceneDissolve(fx.orb, target);
        RecordStepSfx(fx, res);
        if (res.finished) fx.orb_dissolve_active = false;
    }
    if (fx.orb_reform_active) {
        const auto res = StepSceneReform(fx.orb, script_var0, target);
        RecordStepSfx(fx, res);
        if (res.finished) fx.orb_reform_active = false;
    }
    if (fx.glow_active) {
        const auto res = StepSceneGlowScan(fx.glow, script_var0, target);
        RecordStepSfx(fx, res);
        if (res.finished) fx.glow_active = false;
    }
    if (fx.beam_active) {
        const auto res = StepSceneBeamPillar(fx.beam, script_var0, fx.beam_draw_flags, target);
        RecordStepSfx(fx, res);
        if (res.finished) fx.beam_active = false;
    }

    const auto all_prims = target->Primitives();
    if (start_idx < all_prims.size()) {
        const auto added = all_prims.subspan(start_idx);
        fx.ortho_prims.assign(added.begin(), added.end());
        BuildSceneEffectOrtho2D(fx.ortho_prims, fx.ortho_quads, fx.ortho_tris);
    }
}

void BuildSceneEffectOrtho2D(std::span<const PsxPrimitive> prims, std::vector<sdk::Quad2D>& out_quads,
                             std::vector<sdk::Triangle2D>& out_tris) {
    for (const auto& prim : prims) {
        const u32 layer = MapSceneFxOrthoLayer(prim.layer);
        if (prim.kind == PsxPrimKind::PolyG3) {
            const sdk::ColorRGBA col = ResolveOrthoFxColor(prim, kPsxTriVertexCount);
            out_tris.push_back({ToOrthoNorm(prim.verts[0].position), ToOrthoNorm(prim.verts[1].position),
                                ToOrthoNorm(prim.verts[2].position), col, layer});
            continue;
        }
        const sdk::ColorRGBA col = ResolveOrthoFxColor(prim, kPsxQuadVertexCount);
        if (IsAxisAlignedQuad(prim)) {
            const f32 min_x = std::min({prim.verts[0].position.x, prim.verts[1].position.x, prim.verts[2].position.x,
                                        prim.verts[3].position.x});
            const f32 max_x = std::max({prim.verts[0].position.x, prim.verts[1].position.x, prim.verts[2].position.x,
                                        prim.verts[3].position.x});
            const f32 min_y = std::min({prim.verts[0].position.y, prim.verts[1].position.y, prim.verts[2].position.y,
                                        prim.verts[3].position.y});
            const f32 max_y = std::max({prim.verts[0].position.y, prim.verts[1].position.y, prim.verts[2].position.y,
                                        prim.verts[3].position.y});
            const f32 w = (max_x - min_x) * kInvScreenWidth;
            const f32 h = (max_y - min_y) * kInvScreenHeight;
            if (w > 0.0f && h > 0.0f) {
                out_quads.push_back({min_x * kInvScreenWidth, min_y * kInvScreenHeight, w, h, col, layer});
            }
            continue;
        }
        const sdk::Point2D p0 = ToOrthoNorm(prim.verts[0].position);
        const sdk::Point2D p1 = ToOrthoNorm(prim.verts[1].position);
        const sdk::Point2D p2 = ToOrthoNorm(prim.verts[2].position);
        const sdk::Point2D p3 = ToOrthoNorm(prim.verts[3].position);
        out_tris.push_back({p0, p1, p2, col, layer});
        out_tris.push_back({p1, p3, p2, col, layer});
    }
}

} // namespace bof3::story
