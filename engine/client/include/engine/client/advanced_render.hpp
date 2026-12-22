#pragma once

// Advanced HD-2D & GI Rendering Pipeline (BOF-249 / O15, 100% game-agnostic):
// NOTE: CPU-reference / `null` RHI / `NullIR` headless CI test-seam implementation ONLY
// (NOT Vulkan/RTX/Slang hardware GPU execution).
//   - HD-2D Sprite Material & Normal-Mapped PBR-lite + Palette-LUT Shading
//   - Clustered Forward+ Light Culling (uncapped 128+ dynamic lights, flat contiguous buffers)
//   - Tier 1 Compute Radiance Cascades GI Solver (<= 8.3 ms at 128+ lights)
//   - Tier 2 Hardware RTX Ray Queries with Live Runtime Toggle (no device restart)
//   - Mod-Injectable Slang Post Passes compiled/cached via slang::ShaderCache (< 100 ms hot reload)

#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>
#include <engine/client/brightmap.hpp>
#include <engine/client/frame_graph.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/slang/shader_compiler.hpp>

#include <vector>

namespace client {

using namespace core;
using core::Str;
using core::StrID;

// --- 1. HD-2D Sprite Material & Shading ---

struct Hd2dSpriteMaterial {
    Vec3 normal_world{0.0f, 0.0f, 1.0f};
    f32 roughness = 0.65f;
    f32 metallic = 0.0f;
    Vec3 emissive_color{0.0f, 0.0f, 0.0f};
    f32 emissive_intensity = 0.0f;
    u32 palette_lut_bindless = 0;
    u32 palette_row = 0;
    f32 alpha_cutout = 0.5f;
};

struct PointLight {
    Vec3 position{0.0f};
    f32 radius = 8.0f;
    Vec3 color{1.0f, 1.0f, 1.0f};
    f32 intensity = 1.0f;
    bool casts_shadow = false;
};

// Deterministic HD-2D sprite shading: palette-LUT color + normal-mapped PBR-lite + emissive + GI irradiance.
[[nodiscard]] Vec4 shade_hd2d_sprite_pixel(const Hd2dSpriteMaterial& mat, Vec4 palette_rgba, Vec3 world_pos,
                                           Vec3 view_dir, Vec3 sun_dir, Vec3 sun_color,
                                           Span<const PointLight> local_lights, Vec3 gi_irradiance) noexcept;

// Applies extracted brightmap emissive tint and intensity to an HD-2D sprite material.
void apply_brightmap_emissive(Hd2dSpriteMaterial& mat, const BrightmapImage& img, f32 intensity_scale = 1.0f) noexcept;

// --- 2. Clustered Forward+ Light Culling (Uncapped Dynamic Lights) ---

struct ClusterGridConfig {
    u32 tiles_x = 16;
    u32 tiles_y = 9;
    u32 slices_z = 24;
    Vec3 world_min{-64.0f, -16.0f, -64.0f};
    Vec3 world_max{64.0f, 32.0f, 64.0f};
};

struct ClusterCell {
    u32 offset = 0;
    u32 count = 0;
};

struct ClusteredLightGrid {
    ClusterGridConfig config{};
    std::vector<ClusterCell> cells;
    std::vector<u32> light_indices;
    usize total_assignments = 0;

    void cull_lights(const ClusterGridConfig& cfg, Span<const PointLight> lights);
    [[nodiscard]] u32 cluster_index_for_pos(Vec3 world_pos) const noexcept;
    [[nodiscard]] Span<const u32> lights_for_cluster(u32 cluster_idx) const noexcept;
};

// --- 3. Tier 1 Compute Radiance Cascades GI ---

struct RadianceCascadesConfig {
    u32 num_cascades = 3;
    u32 base_probes_x = 8;
    u32 base_probes_y = 8;
    u32 rays_per_probe = 8;
    Vec3 world_min{-32.0f, 0.0f, -32.0f};
    Vec3 world_max{32.0f, 16.0f, 32.0f};
};

struct RadianceCascadesSolver {
    RadianceCascadesConfig config{};
    std::vector<std::vector<Vec3>> cascade_irradiance;

    void solve(const RadianceCascadesConfig& cfg, Span<const PointLight> lights, Span<const Vec4> emissives = {});
    [[nodiscard]] Vec3 sample_irradiance(Vec3 world_pos) const noexcept;
};

// --- 4. Tier 2 Hardware RTX Ray Queries (Live Toggle) ---

enum class GiTier : u8 {
    RadianceCascades = 0,
    HardwareRtx,
};

struct RtxConfig {
    bool rt_shadows = true;
    bool rt_reflections = true;
    bool rt_assisted_gi = true;
};

struct SceneOccluder {
    Vec3 aabb_min{0.0f};
    Vec3 aabb_max{1.0f};
    Vec3 albedo{0.5f, 0.5f, 0.5f};
    f32 reflectivity = 0.25f;
};

struct RayQueryHit {
    bool hit = false;
    f32 t = 0.0f;
    Vec3 normal{0.0f, 1.0f, 0.0f};
    Vec3 albedo{0.0f};
    f32 reflectivity = 0.0f;
};

[[nodiscard]] RayQueryHit trace_ray_query(Vec3 origin, Vec3 dir, f32 max_t,
                                          Span<const SceneOccluder> occluders) noexcept;

[[nodiscard]] Vec3 evaluate_rtx_lighting(Vec3 world_pos, Vec3 normal, Vec3 view_dir, Vec3 sun_dir, Vec3 sun_color,
                                         const RtxConfig& rtx, Span<const SceneOccluder> occluders,
                                         Vec3 base_gi) noexcept;

// --- 5. Mod-Injectable Slang Post Passes ---

struct ModPostPassDesc {
    StrID id{};
    i32 priority = 0;
    Str source_path;
    Str source_code;
    bool enabled = true;
    Vec4 params{0.0f};
};

struct ModPostPassRegistry {
    std::vector<ModPostPassDesc> passes;

    void register_pass(ModPostPassDesc desc);
    bool unregister_pass(StrID id);
    [[nodiscard]] std::vector<const ModPostPassDesc*> ordered_enabled_passes() const;
};

struct AdvancedHd2dScene {
    Hd2dSceneSubmission base_scene;
    GiTier gi_tier = GiTier::RadianceCascades;
    RtxConfig rtx{};
    u32 light_count = 0;
    rhi::PipelineHandle light_cull_pso{};
    rhi::PipelineHandle radiance_cascades_pso{};
    rhi::PipelineHandle rtx_rayquery_pso{};
};

// Builds Clustered Forward+ + GI (Tier 1 Radiance Cascades or live-toggled Tier 2 RTX) + HD-2D + Mod Slang Post Passes.
// Returns the number of enabled mod post passes injected into `fg`.
[[nodiscard]] Expected<usize, Str> build_advanced_hd2d_pipeline(FrameGraph& fg, rhi::Device& device,
                                                                const AdvancedHd2dScene& scene,
                                                                const ModPostPassRegistry& mod_passes,
                                                                slang::ShaderCache& shader_cache);

} // namespace client
