#include "area/area_renderer.hpp"

#include <engine/core/arena.hpp>

#include "ui/canvas.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <span>
#include <vector>

namespace bof3 {

namespace {

constexpr u32 kTilePixels = 16u;
constexpr f32 kTwoPi = 6.28318530717958647692f;
// Retail g_ActorFacingAngles[8] (src/engine/game/00/data.c) in 4096-unit PS1 angles.
constexpr std::array<u16, 8> kActorFacingAngles = {
    0x0600u, 0x0800u, 0x0A00u, 0x0C00u, 0x0E00u, 0x0000u, 0x0200u, 0x0400u,
};

[[nodiscard]] BlendMode blend_from_abr(bool semi, u8 abr) noexcept {
    if (!semi) return BlendMode::Alpha;
    switch (abr & 3u) {
    case 1u:
        return BlendMode::Additive;
    case 2u:
        return BlendMode::Subtractive;
    case 3u:
        return BlendMode::QuarterAdditive;
    default:
        return BlendMode::Alpha;
    }
}

[[nodiscard]] bool gate_active(const FieldStory& story, u16 gate, u32 initial_chapter, u32 room) {
    if (gate == 0x4001u || gate == 0xfc01u) return true;
    if (gate == 0x4000u) return false;
    if (gate >= 0x2000u && gate < 0x4000u) {
        const u32 bank = ((gate >> 8u) & 31u) + ((gate & 255u) >> 6u);
        return !story.test(FieldStory::local_flag(bank, gate & 63u), initial_chapter, room);
    }
    return story.test(gate, initial_chapter, room);
}

[[nodiscard]] bool animation_gate_open(const TileAnimation& anim, const FieldStory& story) noexcept {
    switch (anim.gate_kind) {
    case TileAnimGate::Always:
        return true;
    case TileAnimGate::Disabled:
        return false;
    case TileAnimGate::LocalFlag:
        return story.test(anim.gate_flag, anim.gate_bank, 0u) != anim.gate_negated;
    }
    return false;
}

[[nodiscard]] u32 resolve_anim_slot(const TileAnimation& anim, f64 sim_seconds) noexcept {
    if (anim.period == 0u || anim.frames.empty()) return anim.slot;
    const f64 rate = anim.frame_rate_hz > 0.0f ? static_cast<f64>(anim.frame_rate_hz) : 30.0;
    const auto step = static_cast<u64>(std::floor(std::max(0.0, sim_seconds) * rate + 1e-6)) % anim.period;
    for (const auto& [last_step, target_slot] : anim.frames) {
        if (step <= last_step) return target_slot;
    }
    return anim.frames.back().second;
}

[[nodiscard]] u32 bind_static_image(engine::sim::RenderFrameOutput& frame, u32 width, u32 height, ByteSpan bytes) {
    if (width == 0u || height == 0u || bytes.empty()) return 0u;
    engine::sim::RenderImage img{};
    img.width = width;
    img.height = height;
    img.view = bytes;
    frame.images.push_back(std::move(img));
    return static_cast<u32>(frame.images.size());
}

[[nodiscard]] Vec3 rotate_y_facing(Vec3 v, u8 direction) noexcept {
    const f32 rad = static_cast<f32>(kActorFacingAngles[direction & 7u]) * (kTwoPi / 4096.0f);
    const f32 c = std::cos(rad);
    const f32 s = std::sin(rad);
    return {v.x * c - v.z * s, v.y, v.x * s + v.z * c};
}

struct SemiQuad {
    f32 mean_cam_z = 0.0f;
    engine::sim::RenderTriangle t0{};
    engine::sim::RenderTriangle t1{};
};

} // namespace

void AreaRenderer::render(engine::sim::RenderFrameOutput& frame, const FieldMap& area, const FieldCamera& camera,
                          const PsxCanvas& canvas, const FieldStory& story, f64 sim_seconds,
                          Span<const ModelInstance> extra_models) {
    frame.clear_color = area.clear_color;

    const u32 atlas_tex =
        bind_static_image(frame, area.atlas_width, area.atlas_height, ByteSpan(area.atlas.data(), area.atlas.size()));
    const u32 atlas_cols = area.atlas_width / kTilePixels;
    const u32 atlas_rows = area.atlas_height / kTilePixels;
    const u32 total_slots = atlas_cols * atlas_rows;
    const u32 room = story.room.value_or(0u);

    auto scratch = engine::core::acquire_scratch();
    u32 active_anims = 0u;
    usize emitted_terrain_quads = 0u;
    usize emitted_models = 0u;

    std::vector<SemiQuad> semi_quads;

    if (atlas_tex != 0u && total_slots > 0u) {
        auto remap_span = scratch.arena().alloc_span<u32>(total_slots);
        std::span<u32> slot_remap(remap_span.data(), remap_span.size());
        std::ranges::iota(slot_remap, 0u);
        for (const auto& anim : area.animations) {
            if (anim.slot >= slot_remap.size() || !animation_gate_open(anim, story)) continue;
            const u32 resolved = resolve_anim_slot(anim, sim_seconds);
            if (resolved < slot_remap.size()) {
                slot_remap[anim.slot] = resolved;
                ++active_anims;
            }
        }

        // Apply active CellPatches into scratch grid/height buffers when present.
        const usize cell_count = static_cast<usize>(area.width) * area.height;
        std::span<u16> patched_grid;
        std::span<std::array<f32, 4>> patched_heights;
        if (!area.cell_patches.empty() && area.grid.size() >= cell_count && area.corner_heights.size() >= cell_count) {
            auto g_span = scratch.arena().alloc_span<u16>(cell_count);
            auto h_span = scratch.arena().alloc_span<std::array<f32, 4>>(cell_count);
            if (g_span.size() == cell_count && h_span.size() == cell_count) {
                patched_grid = std::span<u16>(g_span.data(), g_span.size());
                patched_heights = std::span<std::array<f32, 4>>(h_span.data(), h_span.size());
                std::copy_n(area.grid.begin(), cell_count, patched_grid.begin());
                std::copy_n(area.corner_heights.begin(), cell_count, patched_heights.begin());
                for (const auto& patch : area.cell_patches) {
                    if (patch.x >= area.width || patch.y >= area.height) continue;
                    if (!gate_active(story, patch.gate, area.initial_chapter, room)) continue;
                    const usize idx = static_cast<usize>(patch.y) * area.width + patch.x;
                    if (patch.grid != 0u) patched_grid[idx] = patch.grid;
                    if (patch.has_corners) patched_heights[idx] = patch.corners;
                }
            }
        }

        auto emit_terrain_quad = [&](const std::array<Vec3, 4>& verts, u32 raw_slot, bool default_semi,
                                     u8 default_abr) {
            if (raw_slot == 0u || raw_slot >= total_slots) return;
            std::array<ProjectedPoint, 4> pts{};
            f32 min_x = 1e9f;
            f32 max_x = -1e9f;
            f32 min_y = 1e9f;
            f32 max_y = -1e9f;
            f32 sum_z = 0.0f;
            for (usize j = 0; j < 4; ++j) {
                pts[j] = camera.project(verts[j], canvas);
                if (!pts[j].visible) return;
                min_x = std::min(min_x, pts[j].screen.x);
                max_x = std::max(max_x, pts[j].screen.x);
                min_y = std::min(min_y, pts[j].screen.y);
                max_y = std::max(max_y, pts[j].screen.y);
                sum_z += pts[j].cam_z;
            }
            if (max_x <= 0.0f || min_x >= 1.0f || max_y <= 0.0f || min_y >= 1.0f) return;

            u32 slot = raw_slot;
            if (slot < slot_remap.size()) slot = slot_remap[slot];
            if (slot >= total_slots) return;

            bool semi = default_semi;
            u8 abr = default_abr;
            if (slot < area.tile_blend.size()) {
                const u8 tb = area.tile_blend[slot];
                semi = (tb & 1u) != 0u;
                abr = static_cast<u8>((tb >> 1u) & 3u);
            }
            const BlendMode blend = blend_from_abr(semi, abr);

            const u32 col = slot % atlas_cols;
            const u32 row = slot / atlas_cols;
            const f32 u0 = static_cast<f32>(col * kTilePixels) + 0.01f;
            const f32 v0 = static_cast<f32>(row * kTilePixels) + 0.01f;
            const f32 u1 = static_cast<f32>((col + 1u) * kTilePixels) - 0.01f;
            const f32 v1 = static_cast<f32>((row + 1u) * kTilePixels) - 0.01f;

            constexpr Vec4 kWhite{1.0f, 1.0f, 1.0f, 1.0f};
            engine::sim::RenderTriangle t0{};
            t0.a = pts[0].screen;
            t0.b = pts[1].screen;
            t0.c = pts[2].screen;
            t0.rgba = kWhite;
            t0.layer = semi ? 3u : 1u;
            t0.texture = atlas_tex;
            t0.uv_a = {u0, v0};
            t0.uv_b = {u1, v0};
            t0.uv_c = {u0, v1};
            t0.blend = blend;
            t0.z_a = pts[0].depth;
            t0.z_b = pts[1].depth;
            t0.z_c = pts[2].depth;
            t0.depth_test = true;
            t0.depth_write = !semi;

            engine::sim::RenderTriangle t1 = t0;
            t1.a = pts[1].screen;
            t1.b = pts[3].screen;
            t1.c = pts[2].screen;
            t1.uv_a = {u1, v0};
            t1.uv_b = {u1, v1};
            t1.uv_c = {u0, v1};
            t1.z_a = pts[1].depth;
            t1.z_b = pts[3].depth;
            t1.z_c = pts[2].depth;

            ++emitted_terrain_quads;
            if (semi) {
                semi_quads.push_back({sum_z * 0.25f, t0, t1});
            } else {
                frame.triangles.push_back(t0);
                frame.triangles.push_back(t1);
            }
        };

        // Floor tiles from area.grid + area.corner_heights (with optional active CellPatches).
        if (area.grid.size() >= cell_count && area.corner_heights.size() >= cell_count) {
            const u16* grid_ptr = !patched_grid.empty() ? patched_grid.data() : area.grid.data();
            const std::array<f32, 4>* h_ptr =
                !patched_heights.empty() ? patched_heights.data() : area.corner_heights.data();
            for (u32 z = 0u; z < area.height; ++z) {
                for (u32 x = 0u; x < area.width; ++x) {
                    const usize idx = static_cast<usize>(z) * area.width + x;
                    const u32 slot = grid_ptr[idx];
                    if (slot == 0u || slot >= total_slots) continue;
                    const auto& h = h_ptr[idx];
                    const f32 fx = static_cast<f32>(x);
                    const f32 fz = static_cast<f32>(z);
                    const std::array<Vec3, 4> verts{
                        Vec3{fx, h[0], fz},
                        Vec3{fx + 1.0f, h[1], fz},
                        Vec3{fx, h[2], fz + 1.0f},
                        Vec3{fx + 1.0f, h[3], fz + 1.0f},
                    };
                    emit_terrain_quad(verts, slot, false, 0u);
                }
            }
        }

        // Exposed walls, fences, and packed opcode-0 quads.
        for (const auto& q : area.geometry) {
            if (!gate_active(story, q.gate, area.initial_chapter, room)) continue;
            emit_terrain_quad(q.vertices, q.texture, q.semi_transparent, q.abr);
        }
    }

    if (!area.models.empty() && !area.model_textures.empty()) {
        std::vector<u32> model_tex_ids(area.model_textures.size(), 0u);
        for (usize i = 0; i < area.model_textures.size(); ++i) {
            const auto& tex = area.model_textures[i];
            const ByteSpan span = !tex.view.empty() ? tex.view : ByteSpan(tex.rgba.data(), tex.rgba.size());
            model_tex_ids[i] = bind_static_image(frame, tex.width, tex.height, span);
        }

        const Vec3 light_dir{0.35f, 0.85f, 0.40f};
        auto emit_model = [&](const ModelInstance& inst) {
            if (inst.model_index >= area.models.size()) return;
            const auto& model = area.models[inst.model_index];
            const BlendMode blend = blend_from_abr(model.semi_transparent, model.abr);
            ++emitted_models;

            for (const auto& q : model.quads) {
                if (q.texture >= model_tex_ids.size() || model_tex_ids[q.texture] == 0u) continue;
                std::array<ProjectedPoint, 4> pts{};
                f32 min_x = 1e9f;
                f32 max_x = -1e9f;
                f32 min_y = 1e9f;
                f32 max_y = -1e9f;
                f32 sum_z = 0.0f;
                bool all_visible = true;
                for (usize j = 0; j < 4; ++j) {
                    const Vec3 rotated = rotate_y_facing(q.vertices[j], inst.direction);
                    pts[j] = camera.project(inst.position + rotated, canvas);
                    if (!pts[j].visible) {
                        all_visible = false;
                        break;
                    }
                    min_x = std::min(min_x, pts[j].screen.x);
                    max_x = std::max(max_x, pts[j].screen.x);
                    min_y = std::min(min_y, pts[j].screen.y);
                    max_y = std::max(max_y, pts[j].screen.y);
                    sum_z += pts[j].cam_z;
                }
                if (!all_visible || max_x <= 0.0f || min_x >= 1.0f || max_y <= 0.0f || min_y >= 1.0f) continue;

                f32 shade = 1.0f;
                if (model.lit) {
                    const Vec3 rn = rotate_y_facing(q.normal, inst.direction);
                    const f32 ndotl = std::max(0.0f, rn.x * light_dir.x + rn.y * light_dir.y + rn.z * light_dir.z);
                    shade = 0.55f + 0.45f * ndotl;
                }
                const Vec4 color{inst.tint.x * shade, inst.tint.y * shade, inst.tint.z * shade, inst.tint.w};

                engine::sim::RenderTriangle t0{};
                t0.a = pts[0].screen;
                t0.b = pts[1].screen;
                t0.c = pts[2].screen;
                t0.rgba = color;
                t0.layer = model.semi_transparent ? 3u : 2u;
                t0.texture = model_tex_ids[q.texture];
                t0.uv_a = q.uv[0];
                t0.uv_b = q.uv[1];
                t0.uv_c = q.uv[2];
                t0.blend = blend;
                t0.z_a = pts[0].depth;
                t0.z_b = pts[1].depth;
                t0.z_c = pts[2].depth;
                t0.depth_test = true;
                t0.depth_write = !model.semi_transparent;

                engine::sim::RenderTriangle t1 = t0;
                t1.a = pts[1].screen;
                t1.b = pts[3].screen;
                t1.c = pts[2].screen;
                t1.uv_a = q.uv[1];
                t1.uv_b = q.uv[3];
                t1.uv_c = q.uv[2];
                t1.z_a = pts[1].depth;
                t1.z_b = pts[3].depth;
                t1.z_c = pts[2].depth;

                if (model.semi_transparent) {
                    semi_quads.push_back({sum_z * 0.25f, t0, t1});
                } else {
                    frame.triangles.push_back(t0);
                    frame.triangles.push_back(t1);
                }
            }
        };

        for (const auto& placement : area.placements) {
            if (!placement.model_index.has_value()) continue;
            if (!placement.active(story, area)) continue;
            const f32 y = sample_terrain_height(area.width, area.height, area.corner_heights, placement.position);
            emit_model(
                {*placement.model_index, Vec3{placement.position.x, y, placement.position.y}, placement.direction});
        }

        for (const auto& inst : extra_models) {
            emit_model(inst);
        }
    }

    if (!semi_quads.empty()) {
        std::ranges::stable_sort(semi_quads,
                                 [](const SemiQuad& a, const SemiQuad& b) { return a.mean_cam_z > b.mean_cam_z; });
        frame.triangles.reserve(frame.triangles.size() + semi_quads.size() * 2u);
        for (const auto& sq : semi_quads) {
            frame.triangles.push_back(sq.t0);
            frame.triangles.push_back(sq.t1);
        }
    }

    frame.counters.emplace_back("geometry", emitted_terrain_quads);
    frame.counters.emplace_back("models", emitted_models);
    frame.counters.emplace_back("animations", active_anims);
}

} // namespace bof3
