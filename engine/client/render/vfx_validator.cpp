#include <engine/client/render/vfx_validator.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace client {

namespace {

constexpr f32 kFixedStepSec = 1.0f / 60.0f;
constexpr f32 kExpiryGraceSec = 0.25f;
constexpr f32 kValidatorActorRadiusPx = 14.0f;
constexpr f32 kValidatorActorHeightPx = 28.0f;
constexpr f32 kShadowOpacityEpsilon = 1.0e-4f;
constexpr f32 kBoundsMarginScale = 0.5f;
constexpr f32 kMinPositiveDurationSec = 0.05f;
constexpr f32 kCenterNorm = 0.5f;
constexpr u32 kValidatorRngSeed = 0x51A7C0DEu;
constexpr f32 kPi = std::numbers::pi_v<f32>;

struct AnomalyLatch {
    bool off_target = false;
    bool clipped_fade = false;
    bool erased_shadow = false;
    bool flash_hazard = false;
};

struct ValidationRunContext {
    const VfxCatalogEntry& entry;
    WorldLightingState baseline{};
    UVec2 viewport{};
    Vec2 foot_px{};
    VisualFxSystem fx{};
    WeatherParticlePool pool{};
    FlashSafetyGovernor flash_gov{};
    VfxValidationReport report{};
    AnomalyLatch latch{};
};

[[nodiscard]] bool IsFiniteVec2(Vec2 v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y);
}

void RecordAnomaly(VfxValidationReport& report, VfxAnomalyKind kind, f32 time_sec, Str desc) {
    report.anomalies.push_back(VfxAnomaly{.kind = kind, .timestamp_sec = time_sec, .description = std::move(desc)});
}

void TriggerEntryEffect(const VfxCatalogEntry& entry, const VisualViewportCoord& anchor, VisualFxSystem& fx,
                        WeatherParticlePool& pool) noexcept {
    if (entry.motif == CombatMotifId::TransformShift) {
        const std::array<TransformBeat, 3u> beats{TransformBeat::Gather, TransformBeat::Expand, TransformBeat::Settle};
        for (const TransformBeat beat : beats) {
            (void)EmitTransformShiftChoreography(
                TransformShiftSpec{
                    .anchor = anchor,
                    .beat = beat,
                    .intensity = 1.0f,
                    .actor_spill_cap = entry.max_actor_spill_cap,
                    .non_luminous = entry.non_luminous,
                },
                pool, &fx);
        }
        return;
    }

    VisualMotifDesc motif = MakeCombatMotif(entry.motif, CombatMotifParams{.anchor = anchor, .origin = anchor});
    if (entry.non_luminous) {
        motif.luminance = VisualLuminanceTier::NonLuminous;
        motif.primary.emissive = 0.0f;
        motif.secondary.emissive = 0.0f;
        motif.cascade_emissive = 0.0f;
        motif.use_preset_impulse = false;
        motif.custom_impulse_peak = 0.0f;
        motif.trigger_wave = false;
    }
    (void)fx.Dispatch(motif, pool);
}

[[nodiscard]] WorldLightingState BuildAugmentedLighting(const WorldLightingState& baseline, const VisualFxSystem& fx,
                                                        UVec2 viewport) noexcept {
    WorldLightingState out = baseline;
    out.viewport = UVec2{std::max(1u, viewport.x), std::max(1u, viewport.y)};
    const f32 inv_w = 1.0f / static_cast<f32>(out.viewport.x);
    const f32 inv_h = 1.0f / static_cast<f32>(out.viewport.y);

    for (const LocalLightSlot& light : fx.LocalLights()) {
        if (!light.active || out.local_light_count >= kMaxUnifiedLocalLights) continue;
        out.local_lights[out.local_light_count++] = UnifiedLocalLight{
            .screen_pos = Vec3{light.position.x * inv_w, light.position.y * inv_h, light.position.z},
            .screen_radius = light.radius * inv_w,
            .linear_color = light.linear_color,
            .intensity = light.intensity,
            .priority = LightPriorityTier::SecondaryAccent,
            .active = true,
        };
    }
    return out;
}

void InspectFrameVertices(ValidationRunContext& ctx, f32 time_sec) {
    static thread_local std::vector<WeatherParticleVertex> verts{};
    const usize needed = ctx.pool.ActiveCount() * kVerticesPerWeatherParticle;
    if (needed == 0u) return;
    verts.resize(needed);
    const f32 view_w = static_cast<f32>(ctx.viewport.x);
    const f32 view_h = static_cast<f32>(ctx.viewport.y);
    const f32 margin_x = view_w * kBoundsMarginScale;
    const f32 margin_y = view_h * kBoundsMarginScale;
    const usize count = ctx.pool.FillParticleVertices(MutSpan<WeatherParticleVertex>{verts}, view_w, view_h);

    for (usize i = 0u; i < count; ++i) {
        const WeatherParticleVertex& v = verts[i];
        const bool finite_pos = std::isfinite(v.x) && std::isfinite(v.y);
        const bool finite_shade = std::isfinite(v.r) && std::isfinite(v.g) && std::isfinite(v.b) &&
                                  std::isfinite(v.a) && std::isfinite(v.emissive);
        if (!finite_pos || !finite_shade) {
            if (!ctx.latch.clipped_fade) {
                ctx.latch.clipped_fade = true;
                RecordAnomaly(ctx.report, VfxAnomalyKind::ClippedFade, time_sec,
                              "non-finite particle vertex attribute");
            }
            continue;
        }
        if (!ctx.latch.off_target &&
            (v.x < -margin_x || v.x > view_w + margin_x || v.y < -margin_y || v.y > view_h + margin_y)) {
            ctx.latch.off_target = true;
            RecordAnomaly(ctx.report, VfxAnomalyKind::OffTargetSpawn, time_sec,
                          "particle escaped bounded viewport envelope");
        }
        if (!ctx.latch.clipped_fade && (v.emissive < 0.0f || (ctx.entry.non_luminous && v.emissive != 0.0f))) {
            ctx.latch.clipped_fade = true;
            RecordAnomaly(ctx.report, VfxAnomalyKind::ClippedFade, time_sec,
                          "invalid or luminous emissive on particle");
        }
    }
}

void InspectFramePulses(ValidationRunContext& ctx, f32 time_sec) {
    if (ctx.entry.non_luminous && !ctx.latch.clipped_fade &&
        (ctx.fx.ActiveLocalLightCount() > 0u || ctx.fx.ActiveImpactPulseCount() > 0u)) {
        ctx.latch.clipped_fade = true;
        RecordAnomaly(ctx.report, VfxAnomalyKind::ClippedFade, time_sec,
                      "non-luminous effect spawned lights or pulses");
    }

    const f32 view_area = static_cast<f32>(ctx.viewport.x) * static_cast<f32>(ctx.viewport.y);
    for (const ImpactPulse& pulse : ctx.fx.ImpactPulses()) {
        if (!pulse.active || pulse.elapsed_sec > kFixedStepSec) continue;
        const f32 area_ratio = (kPi * pulse.radius * pulse.radius) / std::max(1.0f, view_area);
        const FlashDecision dec = ctx.flash_gov.TryApprove(FlashRequest{
            .wall_clock_sec = static_cast<f64>(time_sec),
            .intensity = pulse.peak_intensity,
            .screen_area_ratio = area_ratio,
        });
        if (!ctx.latch.flash_hazard && (!dec.allowed || area_ratio >= kMaxFlashAreaRatio)) {
            ctx.latch.flash_hazard = true;
            RecordAnomaly(ctx.report, VfxAnomalyKind::FlashHazard, time_sec,
                          "impact pulse exceeded flash safety limits");
        }
    }
}

void InspectFrameShadow(ValidationRunContext& ctx, f32 time_sec) {
    const WorldLightingState frame_lighting = BuildAugmentedLighting(ctx.baseline, ctx.fx, ctx.viewport);
    const CharacterShadowProjection frame_shadow =
        SolveCharacterShadow(ctx.foot_px, kValidatorActorRadiusPx, kValidatorActorHeightPx, frame_lighting);
    ctx.report.min_world_shadow_opacity = std::min(ctx.report.min_world_shadow_opacity, frame_shadow.cast_opacity);
    if (!ctx.latch.erased_shadow) {
        if (auto shadow_anom = CheckWorldShadowAnomaly(ctx.baseline, frame_lighting, ctx.foot_px, time_sec)) {
            ctx.latch.erased_shadow = true;
            ctx.report.anomalies.push_back(std::move(*shadow_anom));
        }
    }
}

} // namespace

void VfxInspectorSession::RegisterCatalog(Span<const VfxCatalogEntry> entries) {
    m_catalog.assign(entries.begin(), entries.end());
    m_selected.reset();
    m_time_sec = 0.0f;
    m_playing = false;
    m_needs_trigger = false;
}

bool VfxInspectorSession::SelectByIndex(usize index) noexcept {
    if (index >= m_catalog.size()) return false;
    m_selected = index;
    m_time_sec = 0.0f;
    m_needs_trigger = true;
    return true;
}

bool VfxInspectorSession::SelectById(u32 id) noexcept {
    for (usize i = 0u; i < m_catalog.size(); ++i) {
        if (m_catalog[i].id == id) return SelectByIndex(i);
    }
    return false;
}

const VfxCatalogEntry* VfxInspectorSession::SelectedEntry() const noexcept {
    if (!m_selected || *m_selected >= m_catalog.size()) return nullptr;
    return &m_catalog[*m_selected];
}

void VfxInspectorSession::ScrubTo(f32 time_sec) noexcept {
    const f32 clamped_in = std::isfinite(time_sec) ? std::max(0.0f, time_sec) : 0.0f;
    if (const VfxCatalogEntry* entry = SelectedEntry()) {
        const f32 max_dur = std::max(kMinPositiveDurationSec, entry->expected_max_duration_sec);
        m_time_sec = std::min(clamped_in, max_dur);
        m_needs_trigger = true;
    } else {
        m_time_sec = clamped_in;
    }
}

void VfxInspectorSession::TriggerSelected(const VisualViewportCoord& anchor, VisualFxSystem& fx,
                                          WeatherParticlePool& pool) const {
    const VfxCatalogEntry* entry = SelectedEntry();
    if (!entry) return;
    fx.ClearOnSceneCut();
    pool.Clear();
    pool.Seed(kValidatorRngSeed);
    TriggerEntryEffect(*entry, anchor, fx, pool);
}

void VfxInspectorSession::StepPreview(f32 dt_sec, const VisualViewportCoord& anchor, VisualFxSystem& fx,
                                      WeatherParticlePool& pool) {
    const VfxCatalogEntry* entry = SelectedEntry();
    if (!entry) return;

    const f32 max_dur = std::max(kMinPositiveDurationSec, entry->expected_max_duration_sec);
    if (m_needs_trigger) {
        m_needs_trigger = false;
        TriggerSelected(anchor, fx, pool);
        f32 sim_t = 0.0f;
        while (sim_t + kFixedStepSec <= m_time_sec) {
            fx.Step(kFixedStepSec);
            pool.Step(kFixedStepSec, WeatherPreset::Clear, 0.0f);
            sim_t += kFixedStepSec;
        }
        const f32 rem = m_time_sec - sim_t;
        if (rem > 0.0f) {
            fx.Step(rem);
            pool.Step(rem, WeatherPreset::Clear, 0.0f);
        }
    }

    if (!m_playing || !std::isfinite(dt_sec) || dt_sec <= 0.0f) return;

    fx.Step(dt_sec);
    pool.Step(dt_sec, WeatherPreset::Clear, 0.0f);
    m_time_sec += dt_sec;

    if (m_time_sec >= max_dur) {
        if (m_looping) {
            m_time_sec = 0.0f;
            TriggerSelected(anchor, fx, pool);
        } else {
            m_time_sec = max_dur;
            m_playing = false;
        }
    }
}

Opt<VfxAnomaly> CheckGroundRingAnomaly(Vec2 ring_pos, Vec2 foot_pos, f32 surface_z, f32 foot_z, f32 max_offset_px) {
    if (!IsFiniteVec2(ring_pos) || !IsFiniteVec2(foot_pos) || !std::isfinite(surface_z) || !std::isfinite(foot_z) ||
        !std::isfinite(max_offset_px) || max_offset_px < 0.0f) {
        return VfxAnomaly{
            .kind = VfxAnomalyKind::StrayFloatingRing,
            .timestamp_sec = 0.0f,
            .description = "non-finite ground ring coordinates or bounds",
        };
    }
    const f32 dx = ring_pos.x - foot_pos.x;
    const f32 dy = ring_pos.y - foot_pos.y;
    if (dx * dx + dy * dy > max_offset_px * max_offset_px) {
        return VfxAnomaly{
            .kind = VfxAnomalyKind::StrayFloatingRing,
            .timestamp_sec = 0.0f,
            .description = "ground ring detached from actor foot anchor",
        };
    }
    if (surface_z < kMinGroundSurfaceDepth || surface_z > kMaxGroundSurfaceDepth ||
        std::abs(surface_z - foot_z) > kMaxGroundRingDepthDelta) {
        return VfxAnomaly{
            .kind = VfxAnomalyKind::StrayFloatingRing,
            .timestamp_sec = 0.0f,
            .description = "ground ring violated surface depth bounds",
        };
    }
    return std::nullopt;
}

Opt<VfxAnomaly> CheckWorldShadowAnomaly(const WorldLightingState& baseline, const WorldLightingState& current,
                                        Vec2 foot_px, f32 timestamp_sec) {
    const CharacterShadowProjection base_shadow =
        SolveCharacterShadow(foot_px, kValidatorActorRadiusPx, kValidatorActorHeightPx, baseline);
    const CharacterShadowProjection cur_shadow =
        SolveCharacterShadow(foot_px, kValidatorActorRadiusPx, kValidatorActorHeightPx, current);
    if (base_shadow.cast_opacity > kShadowOpacityEpsilon &&
        cur_shadow.cast_opacity + kShadowOpacityEpsilon < base_shadow.cast_opacity) {
        return VfxAnomaly{
            .kind = VfxAnomalyKind::ErasedWorldShadow,
            .timestamp_sec = timestamp_sec,
            .description = "transient effect reduced world shadow opacity below baseline",
        };
    }
    return std::nullopt;
}

bool ValidateWorldCouplingMetrics(const WorldCouplingMetrics& metrics,
                                  std::vector<VfxAnomaly>& out_anomalies) noexcept {
    constexpr f32 kMaxHeightErr = 0.5f;
    constexpr f32 kMaxHueDeltaDeg = 2.0f;
    constexpr f32 kMinFadeAtWidth = 0.99f;
    constexpr u32 kMaxFlashes = 3u;
    const usize before = out_anomalies.size();
    if (metrics.max_height_err > kMaxHeightErr) {
        out_anomalies.push_back(
            VfxAnomaly{VfxAnomalyKind::StrayFloatingRing, 0.0f, "world height parity exceeded 0.5 units"});
    }
    if (metrics.max_hue_delta_deg > kMaxHueDeltaDeg) {
        out_anomalies.push_back(VfxAnomaly{VfxAnomalyKind::ClippedFade, 0.0f, "OKLCH hue drift exceeded 2.0 degrees"});
    }
    if (metrics.occluded_alpha > 0.0f || metrics.fade_at_zero > 0.0f || metrics.fade_at_width < kMinFadeAtWidth) {
        out_anomalies.push_back(
            VfxAnomaly{VfxAnomalyKind::ClippedFade, 0.0f, "depth occlusion or Beer-Lambert fade violated bounds"});
    }
    if (metrics.flashes_per_sec > kMaxFlashes) {
        out_anomalies.push_back(
            VfxAnomaly{VfxAnomalyKind::FlashHazard, 0.0f, "flash rate exceeded 3/s wall-clock cap"});
    }
    if (metrics.steady_heap_allocs > 0u) {
        out_anomalies.push_back(VfxAnomaly{VfxAnomalyKind::StuckEffect, 0.0f, "steady-state frame allocated on heap"});
    }
    return out_anomalies.size() == before;
}

VfxValidationReport ValidateVfxEffectRun(const VfxCatalogEntry& entry,
                                         const WorldLightingState& baseline_world_lighting, UVec2 viewport) {
    const UVec2 safe_vp{std::max(1u, viewport.x), std::max(1u, viewport.y)};
    const f32 view_w = static_cast<f32>(safe_vp.x);
    const f32 view_h = static_cast<f32>(safe_vp.y);

    ValidationRunContext ctx{.entry = entry, .baseline = baseline_world_lighting, .viewport = safe_vp};
    ctx.baseline.viewport = safe_vp;
    ctx.report.effect_id = entry.id;
    ctx.report.effect_name = entry.name;
    ctx.fx.SetViewportSize(view_w, view_h);
    ctx.pool.Seed(kValidatorRngSeed);

    const VisualViewportCoord anchor = ctx.fx.MapScreen(view_w * kCenterNorm, view_h * kCenterNorm);
    ctx.foot_px = Vec2{anchor.screen_x, anchor.screen_y};
    ctx.report.min_world_shadow_opacity =
        SolveCharacterShadow(ctx.foot_px, kValidatorActorRadiusPx, kValidatorActorHeightPx, ctx.baseline).cast_opacity;

    if (!std::isfinite(entry.max_actor_spill_cap) || entry.max_actor_spill_cap < 0.0f ||
        entry.max_actor_spill_cap > kMaxActorSpillCap) {
        ctx.latch.clipped_fade = true;
        RecordAnomaly(ctx.report, VfxAnomalyKind::ClippedFade, 0.0f, "actor spill cap exceeded strict 0.35 limit");
    }

    TriggerEntryEffect(entry, anchor, ctx.fx, ctx.pool);

    const f32 total_sec = std::max(kMinPositiveDurationSec, entry.expected_max_duration_sec) + kExpiryGraceSec;
    const u32 step_count = static_cast<u32>(std::ceil(total_sec / kFixedStepSec));
    for (u32 step = 0u; step <= step_count; ++step) {
        const f32 t = static_cast<f32>(step) * kFixedStepSec;
        ctx.report.peak_particles = std::max(ctx.report.peak_particles, static_cast<u32>(ctx.pool.ActiveCount()));
        InspectFrameVertices(ctx, t);
        InspectFramePulses(ctx, t);
        InspectFrameShadow(ctx, t);
        ctx.fx.Step(kFixedStepSec);
        ctx.pool.Step(kFixedStepSec, WeatherPreset::Clear, 0.0f);
    }

    ctx.report.surviving_particles_post_expiry = static_cast<u32>(ctx.pool.ActiveCount());
    if (ctx.report.surviving_particles_post_expiry > 0u || ctx.fx.ActiveImpactPulseCount() > 0u ||
        ctx.fx.ActiveLocalLightCount() > 0u) {
        RecordAnomaly(ctx.report, VfxAnomalyKind::StuckEffect, total_sec,
                      "effect left active particles or lights post-expiry");
    }

    ctx.report.passed = ctx.report.anomalies.empty();
    return std::move(ctx.report);
}

} // namespace client
