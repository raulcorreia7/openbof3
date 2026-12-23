#include <engine/base/arena.hpp>

#include "area/area_render_internal.hpp"

#include <numeric>
#include <span>

namespace bof3 {
namespace {

using namespace area_render_detail;

constexpr f64 kDefaultAnimFrameRateHz = 30.0;
constexpr f64 kAnimStepEpsilon = 1e-6;
constexpr u8 kTileBlendSemiMask = 1u;
constexpr u8 kTileBlendAbrShift = 1u;
constexpr u8 kTileBlendAbrMask = 3u;
constexpr f32 kAtlasUvInsetPx = 0.01f;
constexpr u32 kOpaqueTerrainLayer = 1u;
constexpr u32 kSemiTerrainLayer = 3u;

[[nodiscard]] bool AnimationGateOpen(const TileAnimation& anim, const FieldStory& story) noexcept {
    switch (anim.gate_kind) {
    case TileAnimGate::Always:
        return true;
    case TileAnimGate::Disabled:
        return false;
    case TileAnimGate::LocalFlag:
        return story.Test(anim.gate_flag, anim.gate_bank, 0u) != anim.gate_negated;
    }
    return false;
}

[[nodiscard]] u32 ResolveAnimSlot(const TileAnimation& anim, f64 sim_seconds) noexcept {
    if (anim.period == 0u || anim.frames.empty()) return anim.slot;
    const f64 rate = anim.frame_rate_hz > 0.0f ? static_cast<f64>(anim.frame_rate_hz) : kDefaultAnimFrameRateHz;
    const auto step = static_cast<u64>(std::floor(std::max(0.0, sim_seconds) * rate + kAnimStepEpsilon)) % anim.period;
    for (const auto& [last_step, target_slot] : anim.frames) {
        if (step <= last_step) return target_slot;
    }
    return anim.frames.back().second;
}

u32 BuildSlotRemap(std::span<u32> slot_remap, const FieldMap& area, const FieldStory& story, f64 sim_seconds) {
    std::ranges::iota(slot_remap, 0u);
    u32 active_anims = 0u;
    for (const auto& anim : area.animations) {
        if (anim.slot >= slot_remap.size() || !AnimationGateOpen(anim, story)) continue;
        const u32 resolved = ResolveAnimSlot(anim, sim_seconds);
        if (resolved < slot_remap.size()) {
            slot_remap[anim.slot] = resolved;
            ++active_anims;
        }
    }
    return active_anims;
}

struct TerrainView {
    const u16* grid{};
    const std::array<f32, kQuadVertexCount>* heights{};
};

TerrainView BuildTerrainView(core::VirtualArena& arena, const FieldMap& area, const FieldStory& story, u32 room) {
    TerrainView view{area.grid.data(), area.corner_heights.data()};
    const usize cell_count = static_cast<usize>(area.width) * area.height;
    if (area.cell_patches.empty() || area.grid.size() < cell_count || area.corner_heights.size() < cell_count) {
        return view;
    }
    auto g_span = arena.AllocSpan<u16>(cell_count);
    auto h_span = arena.AllocSpan<std::array<f32, kQuadVertexCount>>(cell_count);
    if (g_span.size() != cell_count || h_span.size() != cell_count) return view;

    std::copy_n(area.grid.begin(), cell_count, g_span.begin());
    std::copy_n(area.corner_heights.begin(), cell_count, h_span.begin());
    for (const auto& patch : area.cell_patches) {
        if (patch.x >= area.width || patch.y >= area.height) continue;
        if (!GateActive(story, patch.gate, area.initial_chapter, room)) continue;
        const usize idx = static_cast<usize>(patch.y) * area.width + patch.x;
        if (patch.grid != 0u) g_span[idx] = patch.grid;
        if (patch.has_corners) h_span[idx] = patch.corners;
    }
    return {g_span.data(), h_span.data()};
}

struct TerrainContext {
    sim::RenderFrameOutput& frame;
    std::vector<SemiQuad>& semi_quads;
    const FieldMap& area;
    const FieldCamera& camera;
    const ViewportCanvas& canvas;
    std::span<const u32> slot_remap;
    u32 atlas_tex{};
    u32 atlas_cols{};
    u32 total_slots{};
    usize emitted_quads{};
};

void EmitTerrainQuad(TerrainContext& ctx, const std::array<Vec3, kQuadVertexCount>& verts, u32 raw_slot,
                     bool default_semi, u8 default_abr) {
    if (raw_slot == 0u || raw_slot >= ctx.total_slots) return;
    u32 slot = raw_slot < ctx.slot_remap.size() ? ctx.slot_remap[raw_slot] : raw_slot;
    if (slot >= ctx.total_slots) return;

    const u32 col = slot % ctx.atlas_cols;
    const u32 row = slot / ctx.atlas_cols;
    const f32 u0 = static_cast<f32>(col * kTilePixels) + kAtlasUvInsetPx;
    const f32 v0 = static_cast<f32>(row * kTilePixels) + kAtlasUvInsetPx;
    const f32 u1 = static_cast<f32>((col + 1u) * kTilePixels) - kAtlasUvInsetPx;
    const f32 v1 = static_cast<f32>((row + 1u) * kTilePixels) - kAtlasUvInsetPx;
    const std::array<Vec2, kQuadVertexCount> uvs{Vec2{u0, v0}, Vec2{u1, v0}, Vec2{u0, v1}, Vec2{u1, v1}};

    ProjectedQuad pq{};
    if (!ProjectQuad(ctx.camera, ctx.canvas, verts, uvs, pq)) return;

    bool semi = default_semi;
    u8 abr = default_abr;
    if (slot < ctx.area.tile_blend.size()) {
        const u8 tb = ctx.area.tile_blend[slot];
        semi = (tb & kTileBlendSemiMask) != 0u;
        abr = static_cast<u8>((tb >> kTileBlendAbrShift) & kTileBlendAbrMask);
    }
    constexpr Vec4 kWhite{1.0f, 1.0f, 1.0f, 1.0f};
    EmitQuadTriangles(ctx.frame, ctx.semi_quads, pq, kWhite, semi ? kSemiTerrainLayer : kOpaqueTerrainLayer,
                      ctx.atlas_tex, BlendFromAbr(semi, abr), semi);
    ++ctx.emitted_quads;
}

void RenderFloorCells(TerrainContext& ctx, const TerrainView& view) {
    const usize cell_count = static_cast<usize>(ctx.area.width) * ctx.area.height;
    if (ctx.area.grid.size() < cell_count || ctx.area.corner_heights.size() < cell_count) return;
    for (u32 z = 0u; z < ctx.area.height; ++z) {
        for (u32 x = 0u; x < ctx.area.width; ++x) {
            const usize idx = static_cast<usize>(z) * ctx.area.width + x;
            const u32 slot = view.grid[idx];
            if (slot == 0u || slot >= ctx.total_slots) continue;
            const auto& h = view.heights[idx];
            const f32 fx = static_cast<f32>(x);
            const f32 fz = static_cast<f32>(z);
            const std::array<Vec3, kQuadVertexCount> verts{Vec3{fx, h[0], fz}, Vec3{fx + 1.0f, h[1], fz},
                                                           Vec3{fx, h[2], fz + 1.0f}, Vec3{fx + 1.0f, h[3], fz + 1.0f}};
            EmitTerrainQuad(ctx, verts, slot, false, 0u);
        }
    }
}

void FlushSemiQuads(sim::RenderFrameOutput& frame, std::vector<SemiQuad>& semi_quads) {
    if (semi_quads.empty()) return;
    std::ranges::stable_sort(semi_quads,
                             [](const SemiQuad& a, const SemiQuad& b) { return a.mean_cam_z > b.mean_cam_z; });
    frame.triangles.reserve(frame.triangles.size() + semi_quads.size() * kMaxClippedTriangles);
    for (const auto& sq : semi_quads) {
        for (usize i = 0u; i < sq.tri_count; ++i) {
            frame.triangles.push_back(sq.tris[i]);
        }
    }
}

} // namespace

void AreaRenderer::Render(sim::RenderFrameOutput& frame, const FieldMap& area, const FieldCamera& camera,
                          const ViewportCanvas& canvas, const FieldStory& story, f64 sim_seconds,
                          Span<const ModelInstance> extra_models) {
    frame.clear_color = area.clear_color;
    const u32 atlas_tex =
        BindStaticImage(frame, area.atlas_width, area.atlas_height, ByteSpan(area.atlas.data(), area.atlas.size()));
    const u32 atlas_cols = area.atlas_width / kTilePixels;
    const u32 total_slots = atlas_cols * (area.atlas_height / kTilePixels);
    const u32 room = story.room.value_or(0u);

    auto scratch = core::AcquireScratch();
    std::vector<SemiQuad> semi_quads;
    u32 active_anims = 0u;
    usize emitted_terrain_quads = 0u;

    if (atlas_tex != 0u && total_slots > 0u) {
        auto remap_span = scratch.Arena().AllocSpan<u32>(total_slots);
        std::span<u32> slot_remap(remap_span.data(), remap_span.size());
        active_anims = BuildSlotRemap(slot_remap, area, story, sim_seconds);
        const TerrainView view = BuildTerrainView(scratch.Arena(), area, story, room);
        TerrainContext ctx{frame, semi_quads, area, camera, canvas, slot_remap, atlas_tex, atlas_cols, total_slots};
        RenderFloorCells(ctx, view);
        for (const auto& q : area.geometry) {
            if (GateActive(story, q.gate, area.initial_chapter, room)) {
                EmitTerrainQuad(ctx, q.vertices, q.texture, q.semi_transparent, q.abr);
            }
        }
        emitted_terrain_quads = ctx.emitted_quads;
    }

    const usize emitted_models = RenderAreaModels(frame, semi_quads, area, camera, canvas, story, extra_models);
    FlushSemiQuads(frame, semi_quads);

    frame.counters.emplace_back("geometry", emitted_terrain_quads);
    frame.counters.emplace_back("models", emitted_models);
    frame.counters.emplace_back("animations", active_anims);
}

} // namespace bof3
