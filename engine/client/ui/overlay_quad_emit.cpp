#include <engine/core/quad_geometry.hpp>
#include <engine/sim/host_bridge.hpp>

#include "overlay_rml_internal.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <cmath>
#include <cstddef>

namespace client {

namespace {

constexpr long kMaxChannelLong = 255L;
constexpr core::usize kVerticesPerTriangle = 3u;
constexpr core::usize kMaxClippedVerts = 8u;

struct ClipVertex {
    core::f32 x = 0.0f;
    core::f32 y = 0.0f;
    core::f32 u = 0.0f;
    core::f32 v = 0.0f;
    core::Vec4 rgba{1.0f, 1.0f, 1.0f, 1.0f};
};

struct ScissorRectF {
    core::f32 x0 = 0.0f;
    core::f32 y0 = 0.0f;
    core::f32 x1 = 0.0f;
    core::f32 y1 = 0.0f;
    bool enabled = false;
    bool empty = false;
};

struct ClipTriangle {
    ClipVertex a{};
    ClipVertex b{};
    ClipVertex c{};
};

struct TriangleEmitContext {
    core::f32 inv_w = 1.0f;
    core::f32 inv_h = 1.0f;
    core::u32 tex_slot = 0u;
    core::f32 tex_w = 1.0f;
    core::f32 tex_h = 1.0f;
    core::u32 layer = 0u;
};

[[nodiscard]] core::Vec4 UnpremultiplyVertexColor(const OverlayVertex& v) noexcept {
    const core::f32 a = static_cast<core::f32>(v.a) * internal::kInvByte;
    if (a <= 0.0f) return core::Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    const core::f32 inv_a = 1.0f / a;
    return core::Vec4{
        std::min(1.0f, (static_cast<core::f32>(v.r) * internal::kInvByte) * inv_a),
        std::min(1.0f, (static_cast<core::f32>(v.g) * internal::kInvByte) * inv_a),
        std::min(1.0f, (static_cast<core::f32>(v.b) * internal::kInvByte) * inv_a),
        a,
    };
}

[[nodiscard]] ClipVertex LerpClipVertex(const ClipVertex& a, const ClipVertex& b, core::f32 t) noexcept {
    return ClipVertex{
        .x = a.x + ((b.x - a.x) * t),
        .y = a.y + ((b.y - a.y) * t),
        .u = a.u + ((b.u - a.u) * t),
        .v = a.v + ((b.v - a.v) * t),
        .rgba = a.rgba + ((b.rgba - a.rgba) * t),
    };
}

template <class SignedDistFn>
[[nodiscard]] core::usize ClipPolygonHalfPlane(const std::array<ClipVertex, kMaxClippedVerts>& in, core::usize in_count,
                                               std::array<ClipVertex, kMaxClippedVerts>& out,
                                               SignedDistFn signed_dist) noexcept {
    if (in_count < kVerticesPerTriangle) return 0u;
    core::usize out_count = 0u;
    for (core::usize i = 0u; i < in_count; ++i) {
        const ClipVertex& prev = in[(i + in_count - 1u) % in_count];
        const ClipVertex& curr = in[i];
        const core::f32 d_prev = signed_dist(prev);
        const core::f32 d_curr = signed_dist(curr);
        if ((d_prev >= 0.0f) != (d_curr >= 0.0f)) {
            const core::f32 denom = d_prev - d_curr;
            const core::f32 t = std::abs(denom) > 1e-6f ? std::clamp(d_prev / denom, 0.0f, 1.0f) : 0.0f;
            if (out_count < kMaxClippedVerts) out[out_count++] = LerpClipVertex(prev, curr, t);
        }
        if (d_curr >= 0.0f && out_count < kMaxClippedVerts) out[out_count++] = curr;
    }
    return out_count;
}

[[nodiscard]] core::usize ClipPolygonToScissor(const ClipTriangle& tri, const ScissorRectF& scissor,
                                               std::array<ClipVertex, kMaxClippedVerts>& out) noexcept {
    std::array<ClipVertex, kMaxClippedVerts> buf_a{tri.a, tri.b, tri.c};
    std::array<ClipVertex, kMaxClippedVerts> buf_b{};
    core::usize n = ClipPolygonHalfPlane(buf_a, kVerticesPerTriangle, buf_b,
                                         [&scissor](const ClipVertex& v) noexcept { return v.x - scissor.x0; });
    n = ClipPolygonHalfPlane(buf_b, n, buf_a, [&scissor](const ClipVertex& v) noexcept { return scissor.x1 - v.x; });
    n = ClipPolygonHalfPlane(buf_a, n, buf_b, [&scissor](const ClipVertex& v) noexcept { return v.y - scissor.y0; });
    n = ClipPolygonHalfPlane(buf_b, n, out, [&scissor](const ClipVertex& v) noexcept { return scissor.y1 - v.y; });
    return n;
}

[[nodiscard]] ScissorRectF ClampScissorRect(const OverlayScissorRect& scissor, core::i32 viewport_width,
                                            core::i32 viewport_height) noexcept {
    if (!scissor.enabled) {
        return ScissorRectF{
            0.0f, 0.0f, static_cast<core::f32>(viewport_width), static_cast<core::f32>(viewport_height), false, false};
    }
    const core::f32 x0 = static_cast<core::f32>(std::clamp(scissor.x, 0, viewport_width));
    const core::f32 y0 = static_cast<core::f32>(std::clamp(scissor.y, 0, viewport_height));
    const core::f32 x1 = static_cast<core::f32>(std::clamp(scissor.x + scissor.width, 0, viewport_width));
    const core::f32 y1 = static_cast<core::f32>(std::clamp(scissor.y + scissor.height, 0, viewport_height));
    return ScissorRectF{x0, y0, x1, y1, true, x1 <= x0 || y1 <= y0};
}

void AppendUnpremultipliedImage(const OverlayTexture& tex, core::u32 layer, sim::RenderFrameOutput& out_frame) {
    sim::RenderImage img{};
    img.width = static_cast<core::u32>(std::max(0, tex.width));
    img.height = static_cast<core::u32>(std::max(0, tex.height));
    img.layer = layer;
    img.rgba.resize(tex.rgba.size());
    for (core::usize i = 0u; i + internal::kRgbaAlphaOffset < tex.rgba.size(); i += internal::kRgbaStride) {
        const core::u8 a = tex.rgba[i + internal::kRgbaAlphaOffset];
        if (a == 0u) {
            img.rgba[i] = img.rgba[i + 1u] = img.rgba[i + 2u] = img.rgba[i + internal::kRgbaAlphaOffset] = std::byte{0};
        } else if (a == internal::kWhiteChannel) {
            for (core::usize c = 0u; c < internal::kRgbaStride; ++c) {
                img.rgba[i + c] = static_cast<std::byte>(tex.rgba[i + c]);
            }
        } else {
            const core::f32 inv_a = 255.0f / static_cast<core::f32>(a);
            for (core::usize c = 0u; c < internal::kRgbaAlphaOffset; ++c) {
                img.rgba[i + c] = static_cast<std::byte>(static_cast<core::u8>(
                    std::clamp(std::lround(static_cast<core::f32>(tex.rgba[i + c]) * inv_a), 0L, kMaxChannelLong)));
            }
            img.rgba[i + internal::kRgbaAlphaOffset] = static_cast<std::byte>(a);
        }
    }
    out_frame.images.push_back(std::move(img));
}

void EmitTriangleToFrame(const ClipTriangle& src, const TriangleEmitContext& ctx, sim::RenderFrameOutput& out_frame) {
    sim::RenderTriangle tri{};
    tri.a = core::Vec2{src.a.x * ctx.inv_w, src.a.y * ctx.inv_h};
    tri.b = core::Vec2{src.b.x * ctx.inv_w, src.b.y * ctx.inv_h};
    tri.c = core::Vec2{src.c.x * ctx.inv_w, src.c.y * ctx.inv_h};
    tri.rgba = src.a.rgba;
    tri.rgba_b = src.b.rgba;
    tri.rgba_c = src.c.rgba;
    tri.has_vertex_colors = true;
    tri.layer = ctx.layer;
    tri.texture = ctx.tex_slot;
    if (ctx.tex_slot != 0u) {
        tri.uv_a = core::Vec2{src.a.u * ctx.tex_w, src.a.v * ctx.tex_h};
        tri.uv_b = core::Vec2{src.b.u * ctx.tex_w, src.b.v * ctx.tex_h};
        tri.uv_c = core::Vec2{src.c.u * ctx.tex_w, src.c.v * ctx.tex_h};
    }
    out_frame.triangles.push_back(tri);
}

void EmitOverlayCommandQuads(const OverlayFrameOutput& rml_frame, const OverlayDrawCommand& cmd,
                             const ankerl::unordered_dense::map<core::u64, core::u32>& tex_slots,
                             core::i32 viewport_width, core::i32 viewport_height, core::u32 layer,
                             sim::RenderFrameOutput& out_frame) {
    if (cmd.index_count < kVerticesPerTriangle || cmd.vertex_count == 0u) return;
    if (cmd.vertex_offset + cmd.vertex_count > rml_frame.vertices.size()) return;
    if (cmd.index_offset + cmd.index_count > rml_frame.indices.size()) return;

    const ScissorRectF scissor = ClampScissorRect(cmd.scissor, viewport_width, viewport_height);
    if (scissor.empty) return;

    core::u32 tex_slot = 0u;
    core::f32 tex_w = 1.0f;
    core::f32 tex_h = 1.0f;
    if (cmd.texture_id != 0u) {
        if (const auto it = tex_slots.find(cmd.texture_id); it != tex_slots.end()) {
            tex_slot = it->second;
            const auto& img = out_frame.images[tex_slot - 1u];
            tex_w = static_cast<core::f32>(img.width);
            tex_h = static_cast<core::f32>(img.height);
        }
    }

    const TriangleEmitContext emit_ctx{
        .inv_w = 1.0f / static_cast<core::f32>(viewport_width),
        .inv_h = 1.0f / static_cast<core::f32>(viewport_height),
        .tex_slot = tex_slot,
        .tex_w = tex_w,
        .tex_h = tex_h,
        .layer = layer,
    };
    const auto make_clip = [&cmd](const OverlayVertex& v) noexcept {
        return ClipVertex{
            .x = v.x + cmd.translate_x,
            .y = v.y + cmd.translate_y,
            .u = v.u,
            .v = v.v,
            .rgba = UnpremultiplyVertexColor(v),
        };
    };

    for (core::usize i = 0u; i + 2u < cmd.index_count; i += kVerticesPerTriangle) {
        const core::u32 ia = rml_frame.indices[cmd.index_offset + i];
        const core::u32 ib = rml_frame.indices[cmd.index_offset + i + 1u];
        const core::u32 ic = rml_frame.indices[cmd.index_offset + i + 2u];
        if (ia >= cmd.vertex_count || ib >= cmd.vertex_count || ic >= cmd.vertex_count) continue;

        const ClipTriangle src{
            .a = make_clip(rml_frame.vertices[cmd.vertex_offset + ia]),
            .b = make_clip(rml_frame.vertices[cmd.vertex_offset + ib]),
            .c = make_clip(rml_frame.vertices[cmd.vertex_offset + ic]),
        };
        if (!scissor.enabled) {
            EmitTriangleToFrame(src, emit_ctx, out_frame);
            continue;
        }
        std::array<ClipVertex, kMaxClippedVerts> clipped{};
        const core::usize clipped_n = ClipPolygonToScissor(src, scissor, clipped);
        for (core::usize k = 1u; k + 1u < clipped_n; ++k) {
            EmitTriangleToFrame(ClipTriangle{clipped[0], clipped[k], clipped[k + 1u]}, emit_ctx, out_frame);
        }
    }
}

} // namespace

void EmitOverlayFrameQuads(const OverlayFrameOutput& overlay_frame, core::i32 viewport_width, core::i32 viewport_height,
                           core::u32 layer, sim::RenderFrameOutput& out_frame) {
    if (viewport_width <= 0 || viewport_height <= 0) return;

    ankerl::unordered_dense::map<core::u64, core::u32> tex_slots{};
    for (const OverlayTexture& tex : overlay_frame.textures) {
        if (tex.id == 0u || tex.width <= 0 || tex.height <= 0 || tex.rgba.empty()) continue;
        AppendUnpremultipliedImage(tex, layer, out_frame);
        tex_slots.emplace(tex.id, static_cast<core::u32>(out_frame.images.size()));
    }

    for (const OverlayDrawCommand& cmd : overlay_frame.commands) {
        EmitOverlayCommandQuads(overlay_frame, cmd, tex_slots, viewport_width, viewport_height, layer, out_frame);
    }
}

bool EmitOverlayFrame(IOverlayHost& host, OverlayFrameOutput& cache, core::i32 viewport_width,
                      core::i32 viewport_height, bool has_focus, core::u32 layer, sim::RenderFrameOutput& out_frame) {
    if (!host.IsInitialized() || viewport_width <= 0 || viewport_height <= 0) return false;
    const core::u64 generation = host.ContentGeneration();
    if (cache.IsCacheValidFor(viewport_width, viewport_height, has_focus, generation)) {
        EmitOverlayFrameQuads(cache, viewport_width, viewport_height, layer, out_frame);
        return true;
    }
    if (cache.cached_viewport_width != viewport_width || cache.cached_viewport_height != viewport_height) {
        host.Resize(viewport_width, viewport_height);
    }
    cache.InvalidateCache();
    host.UpdateAndRender(cache);
    cache.cached_has_focus = has_focus;
    EmitOverlayFrameQuads(cache, viewport_width, viewport_height, layer, out_frame);
    return false;
}

} // namespace client
