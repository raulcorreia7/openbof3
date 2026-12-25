#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>

using namespace core;
using openbof::detail::editor::DrawItem;
using openbof::detail::editor::Guard;
using openbof::detail::editor::kMaxViewportDim;
using sim::BlendMode;
using sim::RenderFrameOutput;
using sim::RenderImage;
using sim::RenderQuad2D;
using sim::RenderTriangle;
using sim::Vec4;

namespace {

constexpr usize kRgbaBytesPerPixel = 4u;
constexpr usize kAlphaChannelIndex = 3u;
constexpr f32 kByteMaxF = 255.0f;
constexpr f32 kMinTriangleArea = 1e-6f;

[[nodiscard]] bool RgbaByteSize(u32 width, u32 height, usize& out_bytes) noexcept {
    if (width == 0u || height == 0u || width > kMaxViewportDim || height > kMaxViewportDim) {
        return false;
    }
    const u64 pixels = static_cast<u64>(width) * static_cast<u64>(height);
    if (pixels > static_cast<u64>(std::numeric_limits<usize>::max() / kRgbaBytesPerPixel)) {
        return false;
    }
    out_bytes = static_cast<usize>(pixels * kRgbaBytesPerPixel);
    return true;
}

[[nodiscard]] u8 ClampByte(f32 v) noexcept {
    const f32 clamped = std::clamp(v, 0.0f, 1.0f);
    return static_cast<u8>(std::lround(clamped * kByteMaxF));
}

void BlendPixelRgba(u8* dst, f32 sr, f32 sg, f32 sb, f32 sa, BlendMode mode) noexcept {
    const f32 a = std::clamp(sa, 0.0f, 1.0f);
    if (a <= 0.0f && mode != BlendMode::Alpha) return;
    const f32 dr = static_cast<f32>(dst[0]) / kByteMaxF;
    const f32 dg = static_cast<f32>(dst[1]) / kByteMaxF;
    const f32 db = static_cast<f32>(dst[2]) / kByteMaxF;
    const f32 da = static_cast<f32>(dst[kAlphaChannelIndex]) / kByteMaxF;

    switch (mode) {
    case BlendMode::Alpha:
        dst[0] = ClampByte(sr * a + dr * (1.0f - a));
        dst[1] = ClampByte(sg * a + dg * (1.0f - a));
        dst[2] = ClampByte(sb * a + db * (1.0f - a));
        dst[kAlphaChannelIndex] = ClampByte(a + da * (1.0f - a));
        return;
    case BlendMode::Additive:
        dst[0] = ClampByte(dr + sr * a);
        dst[1] = ClampByte(dg + sg * a);
        dst[2] = ClampByte(db + sb * a);
        dst[kAlphaChannelIndex] = ClampByte(std::max(da, a));
        return;
    case BlendMode::QuarterAdditive: {
        const f32 q = a * 0.25f;
        dst[0] = ClampByte(dr + sr * q);
        dst[1] = ClampByte(dg + sg * q);
        dst[2] = ClampByte(db + sb * q);
        dst[kAlphaChannelIndex] = ClampByte(std::max(da, q));
        return;
    }
    case BlendMode::Subtractive:
        dst[0] = ClampByte(dr - sr * a);
        dst[1] = ClampByte(dg - sg * a);
        dst[2] = ClampByte(db - sb * a);
        dst[kAlphaChannelIndex] = ClampByte(std::max(da, a));
        return;
    }
}

void RasterClear(u8* out, usize pixel_count, const Vec4& color) noexcept {
    const u8 r = ClampByte(color.x);
    const u8 g = ClampByte(color.y);
    const u8 b = ClampByte(color.z);
    const u8 a = ClampByte(color.w);
    for (usize i = 0u; i < pixel_count; ++i) {
        u8* dst = out + i * kRgbaBytesPerPixel;
        dst[0] = r;
        dst[1] = g;
        dst[2] = b;
        dst[kAlphaChannelIndex] = a;
    }
}

struct PixelBounds {
    u32 x0 = 0u;
    u32 y0 = 0u;
    u32 x1 = 0u;
    u32 y1 = 0u;
    bool empty = true;
};

[[nodiscard]] PixelBounds RectBounds(f32 x, f32 y, f32 w, f32 h, u32 vp_w, u32 vp_h) noexcept {
    if (w <= 0.0f || h <= 0.0f || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(w) || !std::isfinite(h)) {
        return {};
    }
    const f32 fx0 = std::clamp(x * static_cast<f32>(vp_w), 0.0f, static_cast<f32>(vp_w));
    const f32 fy0 = std::clamp(y * static_cast<f32>(vp_h), 0.0f, static_cast<f32>(vp_h));
    const f32 fx1 = std::clamp((x + w) * static_cast<f32>(vp_w), 0.0f, static_cast<f32>(vp_w));
    const f32 fy1 = std::clamp((y + h) * static_cast<f32>(vp_h), 0.0f, static_cast<f32>(vp_h));
    const auto x0 = static_cast<u32>(fx0);
    const auto y0 = static_cast<u32>(fy0);
    const auto x1 = static_cast<u32>(fx1);
    const auto y1 = static_cast<u32>(fy1);
    return PixelBounds{x0, y0, x1, y1, x1 <= x0 || y1 <= y0};
}

void RasterQuad(u8* out, u32 vp_w, u32 vp_h, const RenderQuad2D& q) noexcept {
    const PixelBounds b = RectBounds(q.x, q.y, q.w, q.h, vp_w, vp_h);
    if (b.empty) return;
    for (u32 y = b.y0; y < b.y1; ++y) {
        u8* row = out + static_cast<usize>(y) * static_cast<usize>(vp_w) * kRgbaBytesPerPixel;
        for (u32 x = b.x0; x < b.x1; ++x) {
            BlendPixelRgba(row + static_cast<usize>(x) * kRgbaBytesPerPixel, q.rgba.x, q.rgba.y, q.rgba.z, q.rgba.w,
                           q.blend);
        }
    }
}

void RasterImage(u8* out, u32 vp_w, u32 vp_h, const RenderImage& img) noexcept {
    if (img.width == 0u || img.height == 0u) return;
    const usize expected = static_cast<usize>(img.width) * static_cast<usize>(img.height) * kRgbaBytesPerPixel;
    const auto src_bytes = img.view.empty() ? std::span<const std::byte>{img.rgba} : img.view;
    if (src_bytes.size() < expected) return;
    const PixelBounds b = RectBounds(img.x, img.y, img.w, img.h, vp_w, vp_h);
    if (b.empty) return;

    const f32 inv_dst_w = 1.0f / (img.w * static_cast<f32>(vp_w));
    const f32 inv_dst_h = 1.0f / (img.h * static_cast<f32>(vp_h));
    const f32 origin_x = img.x * static_cast<f32>(vp_w);
    const f32 origin_y = img.y * static_cast<f32>(vp_h);

    for (u32 y = b.y0; y < b.y1; ++y) {
        const f32 v = std::clamp((static_cast<f32>(y) + 0.5f - origin_y) * inv_dst_h, 0.0f, 0.99999f);
        const auto sy = static_cast<u32>(v * static_cast<f32>(img.height));
        u8* row = out + static_cast<usize>(y) * static_cast<usize>(vp_w) * kRgbaBytesPerPixel;
        for (u32 x = b.x0; x < b.x1; ++x) {
            const f32 u = std::clamp((static_cast<f32>(x) + 0.5f - origin_x) * inv_dst_w, 0.0f, 0.99999f);
            const auto sx = static_cast<u32>(u * static_cast<f32>(img.width));
            const usize si =
                (static_cast<usize>(sy) * static_cast<usize>(img.width) + static_cast<usize>(sx)) * kRgbaBytesPerPixel;
            const auto sr = static_cast<f32>(static_cast<u8>(src_bytes[si])) / kByteMaxF;
            const auto sg = static_cast<f32>(static_cast<u8>(src_bytes[si + 1u])) / kByteMaxF;
            const auto sb = static_cast<f32>(static_cast<u8>(src_bytes[si + 2u])) / kByteMaxF;
            const auto sa = static_cast<f32>(static_cast<u8>(src_bytes[si + kAlphaChannelIndex])) / kByteMaxF;
            BlendPixelRgba(row + static_cast<usize>(x) * kRgbaBytesPerPixel, sr, sg, sb, sa, BlendMode::Alpha);
        }
    }
}

[[nodiscard]] f32 EdgeFn(f32 ax, f32 ay, f32 bx, f32 by, f32 px, f32 py) noexcept {
    return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
}

void RasterTriangle(u8* out, u32 vp_w, u32 vp_h, const RenderTriangle& tri) noexcept {
    const f32 ax = tri.a.x * static_cast<f32>(vp_w);
    const f32 ay = tri.a.y * static_cast<f32>(vp_h);
    const f32 bx = tri.b.x * static_cast<f32>(vp_w);
    const f32 by = tri.b.y * static_cast<f32>(vp_h);
    const f32 cx = tri.c.x * static_cast<f32>(vp_w);
    const f32 cy = tri.c.y * static_cast<f32>(vp_h);
    const f32 area = EdgeFn(ax, ay, bx, by, cx, cy);
    if (std::abs(area) <= kMinTriangleArea || !std::isfinite(area)) return;

    const f32 min_x = std::clamp(std::min({ax, bx, cx}), 0.0f, static_cast<f32>(vp_w));
    const f32 max_x = std::clamp(std::max({ax, bx, cx}) + 1.0f, 0.0f, static_cast<f32>(vp_w));
    const f32 min_y = std::clamp(std::min({ay, by, cy}), 0.0f, static_cast<f32>(vp_h));
    const f32 max_y = std::clamp(std::max({ay, by, cy}) + 1.0f, 0.0f, static_cast<f32>(vp_h));
    const f32 inv_area = 1.0f / area;
    const Vec4& cb = tri.has_vertex_colors ? tri.rgba_b : tri.rgba;
    const Vec4& cc = tri.has_vertex_colors ? tri.rgba_c : tri.rgba;

    for (u32 y = static_cast<u32>(min_y); y < static_cast<u32>(max_y); ++y) {
        const f32 py = static_cast<f32>(y) + 0.5f;
        u8* row = out + static_cast<usize>(y) * static_cast<usize>(vp_w) * kRgbaBytesPerPixel;
        for (u32 x = static_cast<u32>(min_x); x < static_cast<u32>(max_x); ++x) {
            const f32 px = static_cast<f32>(x) + 0.5f;
            const f32 w0 = EdgeFn(bx, by, cx, cy, px, py) * inv_area;
            const f32 w1 = EdgeFn(cx, cy, ax, ay, px, py) * inv_area;
            const f32 w2 = EdgeFn(ax, ay, bx, by, px, py) * inv_area;
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;
            const f32 r = tri.rgba.x * w0 + cb.x * w1 + cc.x * w2;
            const f32 g = tri.rgba.y * w0 + cb.y * w1 + cc.y * w2;
            const f32 b = tri.rgba.z * w0 + cb.z * w1 + cc.z * w2;
            const f32 a = tri.rgba.w * w0 + cb.w * w1 + cc.w * w2;
            BlendPixelRgba(row + static_cast<usize>(x) * kRgbaBytesPerPixel, r, g, b, a, tri.blend);
        }
    }
}

} // namespace

void openbof_editor_host::CollectDrawItems(const RenderFrameOutput& frame) {
    draw_items.clear();
    for (usize i = 0u; i < frame.images.size(); ++i) {
        draw_items.push_back(DrawItem{frame.images[i].layer, 0u, i});
    }
    for (usize i = 0u; i < frame.quads.size(); ++i) {
        draw_items.push_back(DrawItem{frame.quads[i].layer, 1u, i});
    }
    for (usize i = 0u; i < frame.triangles.size(); ++i) {
        draw_items.push_back(DrawItem{frame.triangles[i].layer, 2u, i});
    }
    std::ranges::sort(draw_items, [](const DrawItem& a, const DrawItem& b) {
        if (a.layer != b.layer) return a.layer < b.layer;
        if (a.kind != b.kind) return a.kind < b.kind;
        return a.index < b.index;
    });
}

void openbof_editor_host::RenderIntoRgba(u8* out_rgba) {
    RenderFrameOutput& frame = bridge.frame;
    if (inspector.IsOpen()) inspector.Draw(frame, InspectorSnapshot(), width, height);
    if (console.IsOpen()) console.Draw(frame, width, height);

    const usize pixel_count = static_cast<usize>(width) * static_cast<usize>(height);
    RasterClear(out_rgba, pixel_count, frame.clear_color);
    CollectDrawItems(frame);
    for (const DrawItem& item : draw_items) {
        if (item.kind == 0u) {
            RasterImage(out_rgba, width, height, frame.images[item.index]);
        } else if (item.kind == 1u) {
            RasterQuad(out_rgba, width, height, frame.quads[item.index]);
        } else {
            RasterTriangle(out_rgba, width, height, frame.triangles[item.index]);
        }
    }

    console.Reclaim(frame);
    inspector.Reclaim(frame);
}

extern "C" {

openbof_editor_status_t openbof_editor_render_rgba(openbof_editor_host_t* host, u8* out_rgba, usize cap, u32* out_w,
                                                   u32* out_h) {
    if (!host || !out_w || !out_h || (!out_rgba && cap != 0u)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    usize required = 0u;
    if (!RgbaByteSize(host->width, host->height, required)) {
        return OPENBOF_EDITOR_STATUS_INTERNAL_ERROR;
    }
    *out_w = host->width;
    *out_h = host->height;
    if (!out_rgba) {
        return OPENBOF_EDITOR_STATUS_OK;
    }
    if (cap < required) {
        return OPENBOF_EDITOR_STATUS_BUFFER_TOO_SMALL;
    }
    return Guard([&] {
        host->RenderIntoRgba(out_rgba);
        return OPENBOF_EDITOR_STATUS_OK;
    });
}

} // extern "C"
