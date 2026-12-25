#include "internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <span>
#include <utility>
#include <vector>

using namespace core;
using openbof::detail::editor::DrawItem;
using openbof::detail::editor::Guard;
using openbof::detail::editor::kMaxViewportDim;
using sim::BlendMode;
using sim::RenderFrameOutput;
using sim::RenderImage;
using sim::RenderLabel;
using sim::RenderQuad2D;
using sim::RenderTriangle;
using sim::SceneCamera;
using sim::SceneMesh;
using sim::SceneSprite;
using sim::SceneTexture;
using sim::SceneVertex;
using sim::Vec2;
using sim::Vec3;
using sim::Vec4;

namespace {

constexpr usize kRgbaBytesPerPixel = 4u;
constexpr usize kAlphaChannelIndex = 3u;
constexpr f32 kByteMaxF = 255.0f;
constexpr f32 kMinTriangleArea = 1e-6f;
constexpr f32 kReferenceAspect = 4.0f / 3.0f;
constexpr f32 kDefaultWorldDistance = 12.0f;
constexpr f32 kDefaultFocalScale = 1.6f;
constexpr f32 kMinCameraDepth = 0.05f;
constexpr f32 kDefaultFarPlane = 500.0f;
constexpr f32 kDepthEpsilon = 1e-4f;
constexpr f32 kMinQuatNormSq = 1e-6f;
constexpr f32 kQuatNormTolerance = 0.1f;
constexpr f32 kMinVisibleAlpha = 0.01f;
constexpr usize kTriangleStride = 3u;
constexpr u32 kDrawKindImage = 0u;
constexpr u32 kDrawKindQuad = 1u;
constexpr u32 kDrawKindTriangle = 2u;
constexpr u32 kDrawKindLabel = 3u;
constexpr u32 kGlyphWidth = 5u;
constexpr u32 kGlyphHeight = 7u;
constexpr u32 kGlyphAdvance = 6u;
constexpr u32 kGlyphTopBit = 4u;
constexpr f32 kGlyphHeightF = 7.0f;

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

constexpr u8 kMaxByteU8 = 255u;
constexpr usize kChannelLutSize = 256u;
constexpr usize kLutAreaThreshold = 256u;

[[nodiscard]] u8 ClampByte(f32 v) noexcept {
    if (!(v > 0.0f)) return 0u;
    if (v >= 1.0f) return kMaxByteU8;
    const f32 scaled = v * kByteMaxF;
    const auto trunc = static_cast<u32>(scaled);
    return static_cast<u8>(trunc + static_cast<u32>((scaled - static_cast<f32>(trunc)) >= 0.5f));
}

[[nodiscard]] u32 PackRgba(u8 r, u8 g, u8 b, u8 a) noexcept {
    const std::array<u8, kRgbaBytesPerPixel> bytes{r, g, b, a};
    u32 packed = 0u;
    std::memcpy(&packed, bytes.data(), sizeof(packed));
    return packed;
}

void FillPackedRgba(u8* dst, usize pixel_count, u32 packed) noexcept {
    if (pixel_count == 0u) return;
    if ((reinterpret_cast<uptr>(dst) % alignof(u32)) == 0u) {
        std::fill_n(reinterpret_cast<u32*>(dst), pixel_count, packed);
        return;
    }
    constexpr usize kTilePixels = 64u;
    std::array<u32, kTilePixels> tile{};
    tile.fill(packed);
    usize remaining = pixel_count;
    while (remaining > 0u) {
        const usize batch = std::min(remaining, kTilePixels);
        std::memcpy(dst, tile.data(), batch * kRgbaBytesPerPixel);
        dst += batch * kRgbaBytesPerPixel;
        remaining -= batch;
    }
}

using ChannelLut = std::array<u8, kChannelLutSize>;

struct QuadBlendLuts {
    ChannelLut r{};
    ChannelLut g{};
    ChannelLut b{};
    ChannelLut a{};
};

void BuildQuadBlendLuts(f32 sr, f32 sg, f32 sb, f32 sa, BlendMode mode, QuadBlendLuts& out) noexcept {
    const f32 a = std::clamp(sa, 0.0f, 1.0f);
    const f32 inv_a = 1.0f - a;
    const f32 q = a * 0.25f;
    for (usize d = 0u; d < out.r.size(); ++d) {
        const f32 df = static_cast<f32>(d) / kByteMaxF;
        switch (mode) {
        case BlendMode::Alpha:
            out.r[d] = ClampByte(sr * a + df * inv_a);
            out.g[d] = ClampByte(sg * a + df * inv_a);
            out.b[d] = ClampByte(sb * a + df * inv_a);
            out.a[d] = ClampByte(a + df * inv_a);
            break;
        case BlendMode::Additive:
            out.r[d] = ClampByte(df + sr * a);
            out.g[d] = ClampByte(df + sg * a);
            out.b[d] = ClampByte(df + sb * a);
            out.a[d] = ClampByte(std::max(df, a));
            break;
        case BlendMode::QuarterAdditive:
            out.r[d] = ClampByte(df + sr * q);
            out.g[d] = ClampByte(df + sg * q);
            out.b[d] = ClampByte(df + sb * q);
            out.a[d] = ClampByte(std::max(df, q));
            break;
        case BlendMode::Subtractive:
            out.r[d] = ClampByte(df - sr * a);
            out.g[d] = ClampByte(df - sg * a);
            out.b[d] = ClampByte(df - sb * a);
            out.a[d] = ClampByte(std::max(df, a));
            break;
        }
    }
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
    const u32 packed = PackRgba(ClampByte(color.x), ClampByte(color.y), ClampByte(color.z), ClampByte(color.w));
    FillPackedRgba(out, pixel_count, packed);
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
    const f32 alpha = std::clamp(q.rgba.w, 0.0f, 1.0f);
    if (alpha <= 0.0f && q.blend != BlendMode::Alpha) return;

    const auto span_w = static_cast<usize>(b.x1 - b.x0);
    if (alpha >= 1.0f && q.blend == BlendMode::Alpha) {
        const u32 packed = PackRgba(ClampByte(q.rgba.x), ClampByte(q.rgba.y), ClampByte(q.rgba.z), kMaxByteU8);
        for (u32 y = b.y0; y < b.y1; ++y) {
            u8* dst = out + (static_cast<usize>(y) * static_cast<usize>(vp_w) + static_cast<usize>(b.x0)) *
                                kRgbaBytesPerPixel;
            FillPackedRgba(dst, span_w, packed);
        }
        return;
    }

    const usize area = span_w * static_cast<usize>(b.y1 - b.y0);
    if (area >= kLutAreaThreshold) {
        QuadBlendLuts luts{};
        BuildQuadBlendLuts(q.rgba.x, q.rgba.y, q.rgba.z, q.rgba.w, q.blend, luts);
        for (u32 y = b.y0; y < b.y1; ++y) {
            u8* row = out + static_cast<usize>(y) * static_cast<usize>(vp_w) * kRgbaBytesPerPixel;
            for (u32 x = b.x0; x < b.x1; ++x) {
                u8* dst = row + static_cast<usize>(x) * kRgbaBytesPerPixel;
                dst[0] = luts.r[dst[0]];
                dst[1] = luts.g[dst[1]];
                dst[2] = luts.b[dst[2]];
                dst[kAlphaChannelIndex] = luts.a[dst[kAlphaChannelIndex]];
            }
        }
        return;
    }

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

struct CameraBasis {
    Vec3 target{0.0f};
    Vec3 right{1.0f, 0.0f, 0.0f};
    Vec3 up{0.0f, 1.0f, 0.0f};
    Vec3 forward{0.0f, 0.0f, -1.0f};
    f32 distance = kDefaultWorldDistance;
    f32 focal_x = kDefaultFocalScale;
    f32 focal_y = kDefaultFocalScale;
    f32 near_plane = kMinCameraDepth;
    f32 far_plane = kDefaultFarPlane;
};

[[nodiscard]] CameraBasis BuildCameraBasis(const SceneCamera& cam, u32 width, u32 height) noexcept {
    CameraBasis basis{};
    basis.target = cam.target;
    basis.distance = cam.distance > 0.0f ? cam.distance : kDefaultWorldDistance;
    basis.near_plane = std::max(kMinCameraDepth, cam.near_plane);
    basis.far_plane = std::max(basis.near_plane + 1.0f, cam.far_plane);
    const f32 aspect = height > 0u ? static_cast<f32>(width) / static_cast<f32>(height) : kReferenceAspect;
    const f32 focal = cam.focal_length > 0.0f ? cam.focal_length : kDefaultFocalScale;
    basis.focal_y = focal;
    basis.focal_x = cam.allow_widescreen ? (focal / aspect) : (focal / kReferenceAspect);

    const Vec4 q = cam.rotation;
    const f32 norm_sq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    const bool has_angles = (cam.angles.x != 0.0f || cam.angles.y != 0.0f || cam.angles.z != 0.0f);
    const bool is_identity_q = (std::abs(q.x) < kDepthEpsilon && std::abs(q.y) < kDepthEpsilon &&
                                std::abs(q.z) < kDepthEpsilon && std::abs(q.w - 1.0f) < kDepthEpsilon);
    if (norm_sq > kMinQuatNormSq && std::abs(norm_sq - 1.0f) < kQuatNormTolerance && !(is_identity_q && has_angles)) {
        const f32 xx = q.x * q.x;
        const f32 yy = q.y * q.y;
        const f32 zz = q.z * q.z;
        const f32 xy = q.x * q.y;
        const f32 xz = q.x * q.z;
        const f32 yz = q.y * q.z;
        const f32 wx = q.w * q.x;
        const f32 wy = q.w * q.y;
        const f32 wz = q.w * q.z;
        basis.right = {1.0f - 2.0f * (yy + zz), 2.0f * (xy + wz), 2.0f * (xz - wy)};
        basis.up = {2.0f * (xy - wz), 1.0f - 2.0f * (xx + zz), 2.0f * (yz + wx)};
        basis.forward = {-(2.0f * (xz + wy)), -(2.0f * (yz - wx)), -(1.0f - 2.0f * (xx + yy))};
        return basis;
    }

    const f32 cp = std::cos(cam.angles.x);
    const f32 sp = std::sin(cam.angles.x);
    const f32 cy = std::cos(cam.angles.z);
    const f32 sy = std::sin(cam.angles.z);
    const Vec3 eye_offset{basis.distance * cp * sy, basis.distance * (-sp), basis.distance * cp * cy};
    const f32 len = std::max(kDepthEpsilon, std::sqrt(eye_offset.x * eye_offset.x + eye_offset.y * eye_offset.y +
                                                      eye_offset.z * eye_offset.z));
    basis.forward = {-eye_offset.x / len, -eye_offset.y / len, -eye_offset.z / len};
    constexpr Vec3 kWorldUp{0.0f, 1.0f, 0.0f};
    const Vec3 r{basis.forward.y * kWorldUp.z - basis.forward.z * kWorldUp.y,
                 basis.forward.z * kWorldUp.x - basis.forward.x * kWorldUp.z,
                 basis.forward.x * kWorldUp.y - basis.forward.y * kWorldUp.x};
    const f32 rlen = std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z);
    basis.right = rlen > kDepthEpsilon ? Vec3{r.x / rlen, r.y / rlen, r.z / rlen} : Vec3{cy, 0.0f, -sy};
    basis.up = {basis.right.y * basis.forward.z - basis.right.z * basis.forward.y,
                basis.right.z * basis.forward.x - basis.right.x * basis.forward.z,
                basis.right.x * basis.forward.y - basis.right.y * basis.forward.x};
    return basis;
}

[[nodiscard]] Vec3 WorldToCam(const CameraBasis& cam, Vec3 world_pos) noexcept {
    const Vec3 eye{cam.target.x - cam.forward.x * cam.distance, cam.target.y - cam.forward.y * cam.distance,
                   cam.target.z - cam.forward.z * cam.distance};
    const Vec3 d{world_pos.x - eye.x, world_pos.y - eye.y, world_pos.z - eye.z};
    return {d.x * cam.right.x + d.y * cam.right.y + d.z * cam.right.z, d.x * cam.up.x + d.y * cam.up.y + d.z * cam.up.z,
            d.x * cam.forward.x + d.y * cam.forward.y + d.z * cam.forward.z};
}

[[nodiscard]] const SceneTexture* FindTexture(Span<const SceneTexture> textures,
                                              const ankerl::unordered_dense::map<u64, usize>& texture_index,
                                              u64 id) noexcept {
    if (id == 0u) return nullptr;
    const auto it = texture_index.find(id);
    if (it == texture_index.end()) return nullptr;
    return &textures[it->second];
}

void BuildTextureIndex(Span<const SceneTexture> textures, ankerl::unordered_dense::map<u64, usize>& out_index) {
    out_index.clear();
    if (textures.empty()) return;
    out_index.reserve(textures.size());
    for (usize i = 0u; i < textures.size(); ++i) {
        const auto& tex = textures[i];
        if (tex.id == 0u || tex.width == 0u || tex.height == 0u) continue;
        const usize expected = static_cast<usize>(tex.width) * static_cast<usize>(tex.height) * kRgbaBytesPerPixel;
        if (tex.rgba8.size() < expected) continue;
        out_index.try_emplace(tex.id, i);
    }
}

[[nodiscard]] Vec4 SampleSceneTexture(const SceneTexture& tex, f32 u, f32 v) noexcept {
    const f32 fu = u - std::floor(u);
    const f32 fv = v - std::floor(v);
    const auto sx =
        std::min(tex.width - 1u, static_cast<u32>(std::clamp(fu, 0.0f, 0.99999f) * static_cast<f32>(tex.width)));
    const auto sy =
        std::min(tex.height - 1u, static_cast<u32>(std::clamp(fv, 0.0f, 0.99999f) * static_cast<f32>(tex.height)));
    const usize si =
        (static_cast<usize>(sy) * static_cast<usize>(tex.width) + static_cast<usize>(sx)) * kRgbaBytesPerPixel;
    return {static_cast<f32>(static_cast<u8>(tex.rgba8[si])) / kByteMaxF,
            static_cast<f32>(static_cast<u8>(tex.rgba8[si + 1u])) / kByteMaxF,
            static_cast<f32>(static_cast<u8>(tex.rgba8[si + 2u])) / kByteMaxF,
            static_cast<f32>(static_cast<u8>(tex.rgba8[si + kAlphaChannelIndex])) / kByteMaxF};
}

struct ProjectedVertex {
    f32 sx = 0.0f;
    f32 sy = 0.0f;
    f32 depth = 1.0f;
    Vec2 uv{};
    Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
};

[[nodiscard]] bool ProjectVertex(const CameraBasis& cam, u32 vp_w, u32 vp_h, Vec3 world_pos, Vec2 uv, Vec4 color,
                                 ProjectedVertex& out) noexcept {
    const Vec3 cp = WorldToCam(cam, world_pos);
    if (cp.z < cam.near_plane || cp.z > cam.far_plane) return false;
    const f32 nx = 0.5f + 0.5f * (cp.x / cp.z) * cam.focal_x;
    const f32 ny = 0.5f - 0.5f * (cp.y / cp.z) * cam.focal_y;
    out.sx = nx * static_cast<f32>(vp_w);
    out.sy = ny * static_cast<f32>(vp_h);
    out.depth = cp.z;
    out.uv = uv;
    out.color = color;
    return std::isfinite(out.sx) && std::isfinite(out.sy);
}

void RasterDepthTriangle(u8* out, std::vector<f32>& zbuf, u32 vp_w, u32 vp_h, const ProjectedVertex& a,
                         const ProjectedVertex& b, const ProjectedVertex& c, const SceneTexture* tex, BlendMode blend,
                         bool depth_test, bool depth_write) noexcept {
    const f32 area = EdgeFn(a.sx, a.sy, b.sx, b.sy, c.sx, c.sy);
    if (std::abs(area) <= kMinTriangleArea || !std::isfinite(area)) return;

    const f32 min_x = std::clamp(std::min({a.sx, b.sx, c.sx}), 0.0f, static_cast<f32>(vp_w));
    const f32 max_x = std::clamp(std::max({a.sx, b.sx, c.sx}) + 1.0f, 0.0f, static_cast<f32>(vp_w));
    const f32 min_y = std::clamp(std::min({a.sy, b.sy, c.sy}), 0.0f, static_cast<f32>(vp_h));
    const f32 max_y = std::clamp(std::max({a.sy, b.sy, c.sy}) + 1.0f, 0.0f, static_cast<f32>(vp_h));
    const f32 inv_area = 1.0f / area;

    for (u32 y = static_cast<u32>(min_y); y < static_cast<u32>(max_y); ++y) {
        const f32 py = static_cast<f32>(y) + 0.5f;
        const usize row_px = static_cast<usize>(y) * static_cast<usize>(vp_w);
        u8* row = out + row_px * kRgbaBytesPerPixel;
        for (u32 x = static_cast<u32>(min_x); x < static_cast<u32>(max_x); ++x) {
            const f32 px = static_cast<f32>(x) + 0.5f;
            const f32 w0 = EdgeFn(b.sx, b.sy, c.sx, c.sy, px, py) * inv_area;
            const f32 w1 = EdgeFn(c.sx, c.sy, a.sx, a.sy, px, py) * inv_area;
            const f32 w2 = EdgeFn(a.sx, a.sy, b.sx, b.sy, px, py) * inv_area;
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;

            const f32 z = a.depth * w0 + b.depth * w1 + c.depth * w2;
            const usize idx = row_px + static_cast<usize>(x);
            if (depth_test && z > zbuf[idx]) continue;

            Vec4 col{a.color.x * w0 + b.color.x * w1 + c.color.x * w2, a.color.y * w0 + b.color.y * w1 + c.color.y * w2,
                     a.color.z * w0 + b.color.z * w1 + c.color.z * w2,
                     a.color.w * w0 + b.color.w * w1 + c.color.w * w2};
            if (tex != nullptr) {
                const f32 u = a.uv.x * w0 + b.uv.x * w1 + c.uv.x * w2;
                const f32 v = a.uv.y * w0 + b.uv.y * w1 + c.uv.y * w2;
                const Vec4 ts = SampleSceneTexture(*tex, u, v);
                col = {col.x * ts.x, col.y * ts.y, col.z * ts.z, col.w * ts.w};
            }
            if (col.w <= kMinVisibleAlpha) continue;
            if (depth_write) zbuf[idx] = z;
            BlendPixelRgba(row + static_cast<usize>(x) * kRgbaBytesPerPixel, col.x, col.y, col.z, col.w, blend);
        }
    }
}

void RasterWorldMesh(u8* out, std::vector<f32>& zbuf, u32 vp_w, u32 vp_h, const CameraBasis& cam, const SceneMesh& mesh,
                     Span<const SceneTexture> textures,
                     const ankerl::unordered_dense::map<u64, usize>& texture_index) noexcept {
    if (mesh.vertices.size() < kTriangleStride) return;
    const SceneTexture* tex = FindTexture(textures, texture_index, mesh.texture_id);
    const auto emit_tri = [&](const SceneVertex& v0, const SceneVertex& v1, const SceneVertex& v2) {
        ProjectedVertex p0{};
        ProjectedVertex p1{};
        ProjectedVertex p2{};
        if (!ProjectVertex(cam, vp_w, vp_h, v0.position, v0.uv, v0.color, p0) ||
            !ProjectVertex(cam, vp_w, vp_h, v1.position, v1.uv, v1.color, p1) ||
            !ProjectVertex(cam, vp_w, vp_h, v2.position, v2.uv, v2.color, p2)) {
            return;
        }
        RasterDepthTriangle(out, zbuf, vp_w, vp_h, p0, p1, p2, tex, mesh.blend, mesh.depth_test, mesh.depth_write);
    };

    if (!mesh.indices.empty()) {
        for (usize i = 0u; i + 2u < mesh.indices.size(); i += kTriangleStride) {
            const u32 i0 = mesh.indices[i];
            const u32 i1 = mesh.indices[i + 1u];
            const u32 i2 = mesh.indices[i + 2u];
            if (i0 < mesh.vertices.size() && i1 < mesh.vertices.size() && i2 < mesh.vertices.size()) {
                emit_tri(mesh.vertices[i0], mesh.vertices[i1], mesh.vertices[i2]);
            }
        }
    } else {
        for (usize i = 0u; i + 2u < mesh.vertices.size(); i += kTriangleStride) {
            emit_tri(mesh.vertices[i], mesh.vertices[i + 1u], mesh.vertices[i + 2u]);
        }
    }
}

void RasterWorldSprite(u8* out, std::vector<f32>& zbuf, u32 vp_w, u32 vp_h, const CameraBasis& cam,
                       const SceneSprite& sp, Span<const SceneTexture> textures,
                       const ankerl::unordered_dense::map<u64, usize>& texture_index) noexcept {
    const f32 half_w = std::abs(sp.size.x) * 0.5f;
    const f32 h = std::abs(sp.size.y);
    if (half_w <= 0.0f || h <= 0.0f) return;

    const Vec3 right_off{cam.right.x * half_w, cam.right.y * half_w, cam.right.z * half_w};
    const Vec3 up_off{cam.up.x * h, cam.up.y * h, cam.up.z * h};
    const Vec3 bl = sp.position - right_off;
    const Vec3 br = sp.position + right_off;
    const Vec3 tl = bl + up_off;
    const Vec3 tr = br + up_off;

    const f32 u0 = sp.mirror ? 1.0f : 0.0f;
    const f32 u1 = sp.mirror ? 0.0f : 1.0f;
    ProjectedVertex pbl{};
    ProjectedVertex pbr{};
    ProjectedVertex ptl{};
    ProjectedVertex ptr{};
    if (!ProjectVertex(cam, vp_w, vp_h, bl, {u0, 1.0f}, sp.color, pbl) ||
        !ProjectVertex(cam, vp_w, vp_h, br, {u1, 1.0f}, sp.color, pbr) ||
        !ProjectVertex(cam, vp_w, vp_h, tl, {u0, 0.0f}, sp.color, ptl) ||
        !ProjectVertex(cam, vp_w, vp_h, tr, {u1, 0.0f}, sp.color, ptr)) {
        return;
    }

    const SceneTexture* tex = FindTexture(textures, texture_index, sp.texture_id);
    RasterDepthTriangle(out, zbuf, vp_w, vp_h, pbl, pbr, ptr, tex, sp.blend, sp.depth_test, sp.depth_write);
    RasterDepthTriangle(out, zbuf, vp_w, vp_h, pbl, ptr, ptl, tex, sp.blend, sp.depth_test, sp.depth_write);
}

// Compact 5x7 monochrome glyph bitmaps for ASCII (lowercase folded to uppercase).
struct GlyphBitmapEntry {
    char ch;
    std::array<u8, kGlyphHeight> rows;
};

// NOLINTBEGIN(readability-magic-numbers)
constexpr std::array<GlyphBitmapEntry, 42u> kGlyphTable{{
    {' ', {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}}, {'#', {0x0A, 0x1F, 0x0A, 0x0A, 0x1F, 0x0A, 0x00}},
    {'-', {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}}, {'.', {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C}},
    {':', {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00}}, {'/', {0x01, 0x02, 0x04, 0x08, 0x10, 0x00, 0x00}},
    {'0', {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}}, {'1', {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'2', {0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F}}, {'3', {0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E}},
    {'4', {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}}, {'5', {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}},
    {'6', {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}}, {'7', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}},
    {'8', {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}}, {'9', {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}},
    {'A', {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}}, {'B', {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}},
    {'C', {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}}, {'D', {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E}},
    {'E', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}}, {'F', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}},
    {'G', {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}}, {'H', {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
    {'I', {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}}, {'J', {0x07, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0C}},
    {'K', {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}}, {'L', {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}},
    {'M', {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}}, {'N', {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}},
    {'O', {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}}, {'P', {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}},
    {'Q', {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}}, {'R', {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}},
    {'S', {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}}, {'T', {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}},
    {'U', {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}}, {'V', {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}},
    {'W', {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11}}, {'X', {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}},
    {'Y', {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}}, {'Z', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}},
}};
constexpr std::array<u8, kGlyphHeight> kFallbackGlyph{0x1F, 0x11, 0x15, 0x15, 0x11, 0x1F, 0x00};
// NOLINTEND(readability-magic-numbers)

[[nodiscard]] std::array<u8, kGlyphHeight> GlyphRows5x7(char raw_ch) noexcept {
    const char ch = (raw_ch >= 'a' && raw_ch <= 'z') ? static_cast<char>(raw_ch - ('a' - 'A')) : raw_ch;
    for (const auto& entry : kGlyphTable) {
        if (entry.ch == ch) return entry.rows;
    }
    return kFallbackGlyph;
}

void RasterScaledGlyphCell(u8* out, u32 vp_w, u32 vp_h, i32 cell_x, i32 cell_y, u32 scale, const Vec4& rgba) noexcept {
    for (u32 sy = 0u; sy < scale; ++sy) {
        const i32 py = cell_y + static_cast<i32>(sy);
        if (py < 0 || std::cmp_greater_equal(py, vp_h)) continue;
        u8* row = out + static_cast<usize>(py) * static_cast<usize>(vp_w) * kRgbaBytesPerPixel;
        for (u32 sx = 0u; sx < scale; ++sx) {
            const i32 px = cell_x + static_cast<i32>(sx);
            if (px < 0 || std::cmp_greater_equal(px, vp_w)) continue;
            BlendPixelRgba(row + static_cast<usize>(px) * kRgbaBytesPerPixel, rgba.x, rgba.y, rgba.z, rgba.w,
                           BlendMode::Alpha);
        }
    }
}

void RasterGlyph5x7(u8* out, u32 vp_w, u32 vp_h, i32 gx, i32 origin_y, u32 scale,
                    const std::array<u8, kGlyphHeight>& rows, const Vec4& rgba) noexcept {
    for (u32 r = 0u; r < kGlyphHeight; ++r) {
        const u8 bits = rows[r];
        if (bits == 0u) continue;
        const i32 cell_y = origin_y + static_cast<i32>(r * scale);
        for (u32 c = 0u; c < kGlyphWidth; ++c) {
            if ((bits & (1u << (kGlyphTopBit - c))) == 0u) continue;
            RasterScaledGlyphCell(out, vp_w, vp_h, gx + static_cast<i32>(c * scale), cell_y, scale, rgba);
        }
    }
}

void RasterLabel(u8* out, u32 vp_w, u32 vp_h, const RenderLabel& lbl) noexcept {
    if (lbl.text.empty() || lbl.height <= 0.0f || !std::isfinite(lbl.x) || !std::isfinite(lbl.y)) return;
    const f32 px_h = std::max(kGlyphHeightF, lbl.height * static_cast<f32>(vp_h));
    const u32 scale = std::max<u32>(1u, static_cast<u32>(std::lround(px_h / kGlyphHeightF)));
    const i32 origin_x = static_cast<i32>(std::lround(lbl.x * static_cast<f32>(vp_w)));
    const i32 origin_y = static_cast<i32>(std::lround(lbl.y * static_cast<f32>(vp_h)));
    const i32 advance = static_cast<i32>(kGlyphAdvance * scale);

    for (usize ci = 0u; ci < lbl.text.size(); ++ci) {
        const i32 gx = origin_x + static_cast<i32>(ci) * advance;
        if (std::cmp_greater_equal(gx, vp_w)) break;
        RasterGlyph5x7(out, vp_w, vp_h, gx, origin_y, scale, GlyphRows5x7(lbl.text[ci]), lbl.rgba);
    }
}

} // namespace

void openbof_editor_host::CollectDrawItems(const RenderFrameOutput& frame) {
    draw_items.clear();
    for (usize i = 0u; i < frame.images.size(); ++i) {
        draw_items.push_back(DrawItem{frame.images[i].layer, kDrawKindImage, i});
    }
    for (usize i = 0u; i < frame.quads.size(); ++i) {
        draw_items.push_back(DrawItem{frame.quads[i].layer, kDrawKindQuad, i});
    }
    for (usize i = 0u; i < frame.triangles.size(); ++i) {
        draw_items.push_back(DrawItem{frame.triangles[i].layer, kDrawKindTriangle, i});
    }
    for (usize i = 0u; i < frame.labels.size(); ++i) {
        draw_items.push_back(DrawItem{frame.labels[i].layer, kDrawKindLabel, i});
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

    // 1. Render 3D world meshes and world sprites with software Z-buffer when camera is active.
    if (frame.camera.active && (!frame.world_meshes.empty() || !frame.world_sprites.empty())) {
        if (zbuf.size() != pixel_count) zbuf.resize(pixel_count);
        std::ranges::fill(zbuf, std::numeric_limits<f32>::infinity());
        BuildTextureIndex(frame.textures, texture_index);
        const CameraBasis cam = BuildCameraBasis(frame.camera, width, height);
        for (const auto& mesh : frame.world_meshes) {
            RasterWorldMesh(out_rgba, zbuf, width, height, cam, mesh, frame.textures, texture_index);
        }
        for (const auto& sp : frame.world_sprites) {
            RasterWorldSprite(out_rgba, zbuf, width, height, cam, sp, frame.textures, texture_index);
        }
    }

    // 2. Render 2D images, quads, triangles, and entity/UI labels in sorted layer order.
    CollectDrawItems(frame);
    for (const DrawItem& item : draw_items) {
        if (item.kind == 0u) {
            RasterImage(out_rgba, width, height, frame.images[item.index]);
        } else if (item.kind == 1u) {
            RasterQuad(out_rgba, width, height, frame.quads[item.index]);
        } else if (item.kind == 2u) {
            RasterTriangle(out_rgba, width, height, frame.triangles[item.index]);
        } else {
            RasterLabel(out_rgba, width, height, frame.labels[item.index]);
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
