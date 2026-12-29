#pragma once

#include <bof3/assets/schema/content.hpp>
#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>
#include <bof3/systems/field/camera.hpp>
#include <engine/core/random/rng.hpp>

#include <sdk/contract.hpp>
#include <vector>

namespace bof3::field {

using ::core::f32;
using ::core::i32;
using ::core::Span;
using ::core::u32;
using ::core::u64;
using ::core::usize;
struct AreaPresentOptions {
    u64 frame_count = 0u;
    f32 aspect_ratio = 4.0f / 3.0f; // 4:3 .. 32:9 widescreen support
    bool allow_widescreen = true;
    u64 atlas_texture_id = 0x100000ULL;
    u32 guard_columns = 48u;
};

struct AreaPresentStats {
    usize terrain_quads = 0u;
    usize plume_particles = 0u;
    usize draw_calls = 0u;
    usize palette_overrides_applied = 0u;
};

// GTE AreaPresenter built on PsxPrimEmitter with a dedicated sideband RNGHub stream
// for widescreen margin plume jitter so 4:3..32:9 simulation RNG stays identical across aspect ratios.
class FieldRenderer {
public:
    static constexpr u32 kPlumeJitterMask = 3u;
    static constexpr f32 kRetailAspect43 = 4.0f / 3.0f;

    explicit FieldRenderer(u64 sideband_seed = 0xB0F30001ULL) noexcept;

    void ReseedSideband(u64 seed) noexcept { m_sideband_hub.Reseed(seed); }

    // Draws retail area tiles + widescreen margin plumes via PsxPrimEmitter, flushes them into
    // LastMeshDraws(), and drains the emitter so subsequent overlay passes do not resubmit them.
    // Never touches the caller's simulation RNG stream.
    AreaPresentStats Present(const FieldMap& area, const FieldCamera& camera, story::PsxPrimEmitter& emitter,
                             const AreaPresentOptions& options = {});

    // Sideband plume jitter roll: isolated from simulation RNG across 4:3..32:9 viewports.
    [[nodiscard]] i32 SampleSidebandPlumeJitter(u32 cell_x, u32 cell_y, u32 layer, u64 frame_count,
                                                bool in_extended_margin) noexcept;

    [[nodiscard]] Span<const sdk::MeshDraw> LastMeshDraws() const noexcept { return m_draws; }
    [[nodiscard]] Span<const sdk::MeshVertex> LastVertices() const noexcept { return m_vertices; }
    [[nodiscard]] Span<const u32> LastIndices() const noexcept { return m_indices; }

private:
    ::core::RNGHub m_sideband_hub;
    std::vector<sdk::MeshVertex> m_vertices{};
    std::vector<u32> m_indices{};
    std::vector<sdk::MeshDraw> m_draws{};
};

using AreaPresenter = FieldRenderer;
} // namespace bof3::field
