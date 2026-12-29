#include <bof3/render/scene/area_presenter.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace bof3::field {
namespace {

using namespace ::core::literals;

constexpr f32 kDefaultTileSize = 1.0f;
constexpr u32 kTerrainLayer = 1u;
constexpr u32 kPlumeLayer = 3u;
constexpr i32 kBaseTerrainOtZ = 200;
constexpr i32 kPlumeOtZ = 100;
constexpr u8 kCharredGouraudR = 0x38u;
constexpr u8 kCharredGouraudG = 0x34u;
constexpr u8 kCharredGouraudB = 0x30u;
constexpr f32 kPlumeSize = 0.25f;
constexpr f32 kPlumeJitterScale = 0.0625f;
constexpr u32 kMaxPlumeMarginCols = 8u;

} // namespace

FieldRenderer::FieldRenderer(u64 sideband_seed) noexcept : m_sideband_hub(sideband_seed) {}

i32 AreaPresenter::SampleSidebandPlumeJitter(u32 cell_x, u32 cell_y, u32 layer, u64 frame_count,
                                             bool in_extended_margin) noexcept {
    if (in_extended_margin) {
        // Extended-margin plume jitter uses a deterministic cell/frame mix on an isolated sideband stream.
        auto& sideband = m_sideband_hub.Stream("viewport_plume_margin"_id);
        const u64 mix = sideband.NextU64() ^ ((frame_count / 2u) + layer * 3u + cell_x + cell_y);
        return static_cast<i32>(mix & kPlumeJitterMask);
    }
    auto& sideband = m_sideband_hub.Stream("viewport_plume_core"_id);
    return static_cast<i32>(sideband.NextU64() & kPlumeJitterMask);
}

AreaPresentStats AreaPresenter::Present(const FieldMap& area, const FieldCamera& camera, story::PsxPrimEmitter& emitter,
                                        const AreaPresentOptions& options) {
    AreaPresentStats stats{};
    emitter.BeginFrame();

    const u32 width = area.width;
    const u32 height = area.height;
    const Vec3 cam_target = camera.Target();

    for (u32 z = 0u; z < height; ++z) {
        for (u32 x = 0u; x < width; ++x) {
            const usize idx = static_cast<usize>(z) * width + x;
            std::array<f32, story::kPsxQuadVertexCount> corners{0.0f, 0.0f, 0.0f, 0.0f};
            if (idx < area.corner_heights.size()) {
                corners = area.corner_heights[idx];
            }

            u8 r = story::kPsxGouraudNeutral;
            u8 g = story::kPsxGouraudNeutral;
            u8 b = story::kPsxGouraudNeutral;
            if (emitter.CellGetPalette(static_cast<u16>(x), static_cast<u16>(z)).has_value()) {
                r = kCharredGouraudR;
                g = kCharredGouraudG;
                b = kCharredGouraudB;
                ++stats.palette_overrides_applied;
            }

            const f32 fx = static_cast<f32>(x) * kDefaultTileSize;
            const f32 fz = static_cast<f32>(z) * kDefaultTileSize;
            const std::array<story::PsxVertex, 4> quad{{
                {.position = {fx, corners[0], fz}, .uv = {0.0f, 0.0f}, .r = r, .g = g, .b = b},
                {.position = {fx + kDefaultTileSize, corners[1], fz}, .uv = {1.0f, 0.0f}, .r = r, .g = g, .b = b},
                {.position = {fx, corners[2], fz + kDefaultTileSize}, .uv = {0.0f, 1.0f}, .r = r, .g = g, .b = b},
                {.position = {fx + kDefaultTileSize, corners[3], fz + kDefaultTileSize},
                 .uv = {1.0f, 1.0f},
                 .r = r,
                 .g = g,
                 .b = b},
            }};

            const i32 ot_z = kBaseTerrainOtZ + static_cast<i32>(std::floor((fz - cam_target.z) + (fx - cam_target.x)));
            emitter.EmitPolyFt4(quad, options.atlas_texture_id, ot_z, kTerrainLayer, false,
                                story::PsxAbrMode::HalfAlpha, false);
            ++stats.terrain_quads;
        }
    }

    // Emit widescreen plume particles using strictly the sideband RNGHub stream so simulation RNG is untouched.
    // Guardband columns extend the margin coverage beyond the 4:3 core inset without touching simulation streams.
    const f32 extra_aspect = options.allow_widescreen ? std::max(0.0f, options.aspect_ratio - kRetailAspect43) : 0.0f;
    const u32 guard_bonus = (extra_aspect > 0.0f && options.guard_columns > 0u) ? 1u : 0u;
    const u32 extra_cols =
        extra_aspect > 0.0f
            ? std::min(kMaxPlumeMarginCols, static_cast<u32>(std::ceil(extra_aspect * 2.0f)) + guard_bonus)
            : 0u;
    const f32 guard_margin_tiles = extra_cols > 0u ? (static_cast<f32>(options.guard_columns) / 32.0f) * 0.25f : 0.0f;
    for (u32 m = 0u; m < extra_cols; ++m) {
        const i32 jitter = SampleSidebandPlumeJitter(width + m, 0u, 0u, options.frame_count, true);
        const Vec3 origin{
            static_cast<f32>(width + m) + guard_margin_tiles + static_cast<f32>(jitter) * kPlumeJitterScale,
            0.5f,
            cam_target.z,
        };
        emitter.EmitSprt(origin, Vec2{kPlumeSize, kPlumeSize}, Vec2{0.0f, 0.0f}, Vec2{1.0f, 1.0f},
                         options.atlas_texture_id, kPlumeOtZ, kPlumeLayer, story::kPsxGouraudNeutral,
                         story::kPsxGouraudNeutral, story::kPsxGouraudNeutral, true, story::PsxAbrMode::Additive, true);
        ++stats.plume_particles;
    }

    emitter.FlushToMeshDraws(m_vertices, m_indices, m_draws);
    // Drain flushed terrain/plume primitives so callers appending overlays to the same emitter never double-submit
    // them.
    emitter.BeginFrame();
    stats.draw_calls = m_draws.size();
    return stats;
}

} // namespace bof3::field
