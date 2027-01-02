#pragma once

// Individual spell/VFX preview inspector session and automated visual anomaly
// validator covering shadow sovereignty, particle bounds, expiry, luminance,
// flash safety, and ground-ring depth anchoring.

#include <engine/client/render/visual_fx.hpp>
#include <engine/client/render/weather_particles.hpp>
#include <engine/client/render/world_lighting.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace client {

using core::f32;
using core::f64;
using core::Opt;
using core::Span;
using core::Str;
using core::u32;
using core::u8;
using core::usize;
using core::UVec2;
using core::Vec2;

inline constexpr f32 kDefaultVfxMaxDurationSec = 2.5f;
inline constexpr f32 kDefaultGroundRingMaxOffsetPx = 12.0f;
inline constexpr f32 kMinGroundSurfaceDepth = 0.0f;
inline constexpr f32 kMaxGroundSurfaceDepth = 1.0f;
inline constexpr f32 kMaxGroundRingDepthDelta = 0.05f;
inline constexpr UVec2 kDefaultVfxValidationViewport{320u, 240u};

enum class VfxAnomalyKind : u8 {
    StrayFloatingRing = 0,
    ErasedWorldShadow = 1,
    OffTargetSpawn = 2,
    StuckEffect = 3,
    ClippedFade = 4,
    FlashHazard = 5,
};

struct VfxAnomaly {
    VfxAnomalyKind kind = VfxAnomalyKind::StrayFloatingRing;
    f32 timestamp_sec = 0.0f;
    Str description;
};

struct VfxCatalogEntry {
    u32 id = 0u;
    Str name;
    Str category;
    CombatMotifId motif = CombatMotifId::SlashArc;
    bool non_luminous = false;
    f32 expected_max_duration_sec = kDefaultVfxMaxDurationSec;
    f32 max_actor_spill_cap = kMaxActorSpillCap;
};

struct VfxValidationReport {
    u32 effect_id = 0u;
    Str effect_name;
    bool passed = true;
    u32 peak_particles = 0u;
    f32 min_world_shadow_opacity = 1.0f;
    u32 surviving_particles_post_expiry = 0u;
    std::vector<VfxAnomaly> anomalies;
};

class VfxInspectorSession final {
public:
    void RegisterCatalog(Span<const VfxCatalogEntry> entries);
    [[nodiscard]] Span<const VfxCatalogEntry> Catalog() const noexcept { return m_catalog; }

    bool SelectByIndex(usize index) noexcept;
    bool SelectById(u32 id) noexcept;
    [[nodiscard]] Opt<usize> SelectedIndex() const noexcept { return m_selected; }
    [[nodiscard]] const VfxCatalogEntry* SelectedEntry() const noexcept;

    void SetPlaying(bool playing) noexcept { m_playing = playing; }
    void SetLooping(bool looping) noexcept { m_looping = looping; }
    void ScrubTo(f32 time_sec) noexcept;

    [[nodiscard]] bool IsPlaying() const noexcept { return m_playing; }
    [[nodiscard]] bool IsLooping() const noexcept { return m_looping; }
    [[nodiscard]] f32 CurrentTimeSec() const noexcept { return m_time_sec; }

    void StepPreview(f32 dt_sec, const VisualViewportCoord& anchor, VisualFxSystem& fx, WeatherParticlePool& pool);

private:
    void TriggerSelected(const VisualViewportCoord& anchor, VisualFxSystem& fx, WeatherParticlePool& pool) const;

    std::vector<VfxCatalogEntry> m_catalog;
    Opt<usize> m_selected;
    f32 m_time_sec = 0.0f;
    bool m_playing = false;
    bool m_looping = false;
    bool m_needs_trigger = false;
};

[[nodiscard]] Opt<VfxAnomaly> CheckGroundRingAnomaly(Vec2 ring_pos, Vec2 foot_pos, f32 surface_z, f32 foot_z,
                                                     f32 max_offset_px = kDefaultGroundRingMaxOffsetPx);

[[nodiscard]] Opt<VfxAnomaly> CheckWorldShadowAnomaly(const WorldLightingState& baseline,
                                                      const WorldLightingState& current, Vec2 foot_px,
                                                      f32 timestamp_sec = 0.0f);

struct WorldCouplingMetrics {
    f32 max_height_err = 0.0f;
    f32 max_hue_delta_deg = 0.0f;
    f32 occluded_alpha = 0.0f;
    f32 fade_at_zero = 0.0f;
    f32 fade_at_width = 1.0f;
    u32 flashes_per_sec = 0u;
    u32 steady_heap_allocs = 0u;
};

[[nodiscard]] bool ValidateWorldCouplingMetrics(const WorldCouplingMetrics& metrics,
                                                std::vector<VfxAnomaly>& out_anomalies) noexcept;

[[nodiscard]] VfxValidationReport ValidateVfxEffectRun(const VfxCatalogEntry& entry,
                                                       const WorldLightingState& baseline_world_lighting,
                                                       UVec2 viewport = kDefaultVfxValidationViewport);

} // namespace client
