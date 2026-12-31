#include "games/bof3/bridge/video/gp0_decoder.hpp"

#include "compat/compat_platform.hpp"
#include "games/bof3/bridge/video/vram_texture_cache.hpp"
#include "gpu/precision.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace bof3::bridge {
namespace {

using ::core::f32;
using ::core::f64;
using ::core::i16;
using ::core::i32;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;

constexpr u32 kCoordBits = 11u;
constexpr u32 kByteMask = 0xFFu;
constexpr u32 kByteShift = 8u;
constexpr u32 kHalfShift = 16u;
constexpr u32 kOpcodeShift = 24u;
constexpr f32 kStandard4x3Aspect = 4.0f / 3.0f;
constexpr f32 kWidescreenDeadzone = 1.025f;

[[nodiscard]] bool UnwrapMirroredQuadAxis(std::array<f32, 4u>& uvs, usize n_verts) noexcept {
    if (n_verts != 4u) return false;
    f32 lo = uvs[0];
    f32 hi = uvs[0];
    for (usize i = 1u; i < n_verts; ++i) {
        lo = std::min(lo, uvs[i]);
        hi = std::max(hi, uvs[i]);
    }
    // Mirrored sprite cells (width <= 32) encode exclusive -1 as 255.
    if (hi == 255.0f && lo < 32.0f) {
        for (usize i = 0u; i < n_verts; ++i) {
            uvs[i] = (uvs[i] == 255.0f) ? 0.0f : (uvs[i] + 1.0f);
        }
        return true;
    }
    return false;
}

} // namespace

void Gp0Decoder::ConfigureWidescreen(u32 viewport_w, u32 viewport_h, bool vanilla, bool wide_boss_framing) noexcept {
    if (vanilla || viewport_w == 0u || viewport_h == 0u) {
        psx::SetWidescreenVisibleExtraCols(0);
        psx::SetWidescreenHostExtraCols(0);
        psx::SetWideBossFraming(false);
        return;
    }
    const f32 aspect = static_cast<f32>(viewport_w) / static_cast<f32>(viewport_h);
    if (aspect <= kStandard4x3Aspect * kWidescreenDeadzone) {
        psx::SetWidescreenVisibleExtraCols(0);
        psx::SetWidescreenHostExtraCols(0);
        psx::SetWideBossFraming(false);
        return;
    }
    const f64 raw_extra = std::round(160.0 * (static_cast<f64>(aspect) / static_cast<f64>(kStandard4x3Aspect) - 1.0));
    const i32 vis_extra =
        std::clamp<i32>(std::isfinite(raw_extra) ? static_cast<i32>(raw_extra) : 0, 0, psx::kMaxWidescreenExtraCols);
    psx::SetWidescreenVisibleExtraCols(vis_extra);
    psx::SetWidescreenHostExtraCols(vis_extra > 0 ? (vis_extra + psx::kWidescreenRenderGuardCols) : 0);
    psx::SetWideBossFraming(wide_boss_framing && vis_extra > 0);
}

void Gp0Decoder::PreparePageForDraw(Gp0DecodeContext& ctx, i32 page_idx) noexcept {
    auto& page = ctx.pages[static_cast<usize>(page_idx)];
    if (!page.started_this_frame) {
        page.vertices.clear();
        page.prims.clear();
        page.sprite_metas.clear();
        page.has_field_env = false;
        page.aura_count = 0u;
        page.started_this_frame = true;
        page.origin_y = (ctx.gpu.disp_h <= psx::GPURegisters::kDefaultHeight && page_idx == 1)
                            ? psx::GPURegisters::kDefaultHeight
                            : 0;
    }
    page.dirty_since_present = true;
    ctx.last_drawn_page = page_idx;
    ctx.restored_hold_frames = 0u;
}

void Gp0Decoder::PopulatePrimOwnerMeta(const Gp0DecodeContext& ctx, DisplayPageBuffer& page, RecordedPrim& prim,
                                       const psx::PrimitiveOwner& owner) noexcept {
    prim.clip_x0 = static_cast<i16>(ctx.gpu.area_start_x);
    prim.clip_y0 = static_cast<i16>(ctx.gpu.area_start_y - page.origin_y);
    prim.clip_x1 = static_cast<i16>(ctx.gpu.area_end_x);
    prim.clip_y1 = static_cast<i16>(ctx.gpu.area_end_y - page.origin_y);
    prim.viewport_clip = ctx.viewport_clip;
    prim.bucket = ctx.draw_bucket;
    prim.scene_layer = ctx.scene_layer;
    prim.owner_name = owner.name;
    prim.clearance = owner.clearance;
    prim.shadow_root = owner.shadow_root;
    prim.anchor_row = static_cast<f32>(owner.anchor_y + ctx.gpu.draw_offset_y + owner.offset.y - page.origin_y) +
                      (psx::PrecisionEnabled() ? owner.sub_y : 0.0f);
    prim.support_y = owner.has_world_pos ? owner.world_y : 0.0f;
    prim.battle_role = owner.battle_role;
    prim.owner_anchored = owner.anchored;
    prim.owner_raised = owner.raised;
    prim.owner_sprite = owner.sprite.active || owner.pose != 0u;
    prim.painted_shadow = owner.painted_shadow;
    if (owner.sprite.active || (owner.name != 0u && (owner.anchored || owner.pose != 0u))) {
        prim.sprite_meta_idx = static_cast<u32>(page.sprite_metas.size());
        page.sprite_metas.push_back(RecordedSpriteMeta{owner.sprite, owner.anchor_x, owner.anchor_y, owner.pose});
    }
}

i32 Gp0Decoder::PushPrim(Gp0DecodeContext& ctx, const u32* packets, i32 max_len) {
    if (packets == nullptr || max_len <= 0) return 0;
    const auto code = static_cast<u8>((packets[0] >> kOpcodeShift) & kByteMask);
    switch (code & 0xE0u) {
    case 0x20u:
        return DecodePolygon(ctx, packets, max_len, code);
    case 0x40u:
        return DecodeLine(ctx, packets, max_len, code);
    case 0x60u:
        return DecodeRect(ctx, packets, max_len, code);
    default:
        return 1;
    }
}

i32 Gp0Decoder::DecodePolygon(Gp0DecodeContext& ctx, const u32* packets, i32 max_len, u8 code) {
    const bool textured = (code & 0x04u) != 0u;
    const bool quad = (code & 0x08u) != 0u;
    const bool gouraud = (code & 0x10u) != 0u;
    const bool semi = (code & 0x02u) != 0u;
    const bool raw_tex = textured && ((code & 0x01u) != 0u);
    const usize n_verts = quad ? 4u : 3u;

    std::array<i16, 4u> raw_x{};
    std::array<i16, 4u> raw_y{};
    std::array<f32, 4u> u_arr{};
    std::array<f32, 4u> v_arr{};
    std::array<u32, 4u> col_arr{};
    std::array<const void*, 4u> xy_addrs{};

    u16 clut = 0u;
    u16 tpage = ctx.gpu.cur_tpage;
    u32 color_word = packets[0];
    i32 at = 1;

    for (usize i = 0u; i < n_verts && at < max_len; ++i) {
        col_arr[i] = color_word;
        xy_addrs[i] = &packets[at];
        const u32 xy = packets[at++];
        raw_x[i] = static_cast<i16>(psx::compat::SignExtend<kCoordBits>(xy));
        raw_y[i] = static_cast<i16>(psx::compat::SignExtend<kCoordBits>(xy >> kHalfShift));
        if (textured && at < max_len) {
            const u32 uv = packets[at++];
            u_arr[i] = static_cast<f32>(uv & kByteMask);
            v_arr[i] = static_cast<f32>((uv >> kByteShift) & kByteMask);
            if (i == 0u) clut = static_cast<u16>(uv >> kHalfShift);
            if (i == 1u) {
                tpage = static_cast<u16>(uv >> kHalfShift);
                // PS1 hardware updates texpage low 9 bits from textured polygon packets.
                ctx.gpu.cur_tpage = static_cast<u16>((ctx.gpu.cur_tpage & ~0x01FFu) | (tpage & 0x01FFu));
            }
        }
        if (gouraud && i + 1u < n_verts && at < max_len) {
            color_word = packets[at++];
        }
    }

    if (IsOffscreenDrawTarget(ctx.gpu)) return at;

    // PS1 hardware discards polygons whose span exceeds 1024x512 (expanded by widescreen cols).
    const i32 max_span_x = kVramW + (2 * psx::WidescreenHostExtraCols());
    i32 min_x = raw_x[0];
    i32 max_x = raw_x[0];
    i32 min_y = raw_y[0];
    i32 max_y = raw_y[0];
    for (usize i = 1u; i < n_verts; ++i) {
        min_x = std::min<i32>(min_x, raw_x[i]);
        max_x = std::max<i32>(max_x, raw_x[i]);
        min_y = std::min<i32>(min_y, raw_y[i]);
        max_y = std::max<i32>(max_y, raw_y[i]);
    }
    if ((max_x - min_x) >= max_span_x || (max_y - min_y) >= kVramH) {
        return at;
    }

    if (textured && ctx.gpu.cur_twin == psx::GPURegisters::kDefaultWindow) {
        const bool unwrapped_u = UnwrapMirroredQuadAxis(u_arr, n_verts);
        const bool unwrapped_v = UnwrapMirroredQuadAxis(v_arr, n_verts);
        if (n_verts == 4u && raw_x[0] == raw_x[2] && raw_x[1] == raw_x[3] && raw_y[0] == raw_y[1] &&
            raw_y[2] == raw_y[3] && u_arr[0] == u_arr[2] && u_arr[1] == u_arr[3] && v_arr[0] == v_arr[1] &&
            v_arr[2] == v_arr[3]) {
            const i32 dx = static_cast<i32>(raw_x[1]) - static_cast<i32>(raw_x[0]);
            const i32 dy = static_cast<i32>(raw_y[2]) - static_cast<i32>(raw_y[0]);
            if (dx != 0 && dy != 0) {
                const f32 du = u_arr[1] - u_arr[0];
                const f32 dv = v_arr[2] - v_arr[0];
                if (!unwrapped_u && du != 0.0f && ((dx > 0) != (du > 0.0f))) {
                    for (f32& u : u_arr) u += 1.0f;
                }
                if (!unwrapped_v && dv != 0.0f && ((dy > 0) != (dv > 0.0f))) {
                    for (f32& v : v_arr) v += 1.0f;
                }
            }
        }
    }

    // Lookup precision float coordinates + GTE view_z and primitive owner metadata.
    const psx::PrimitiveOwner owner = psx::FindPrimitiveOwner(packets);
    psx::FieldProjection field_proj{};
    std::array<PreciseVertex, 4u> precise{};
    bool has_precise = false;
    if (const PreciseVertex* corners = psx::FindProjection(packets, &field_proj); corners != nullptr) {
        for (usize i = 0u; i < n_verts; ++i) precise[i] = corners[i];
        has_precise = true;
    } else if (psx::FindProjectedVertices(xy_addrs.data(), n_verts, precise.data())) {
        has_precise = true;
    }

    // Validate precise points match packed integer coordinates (guards against stale cache hits).
    if (has_precise) {
        constexpr f32 kTolerance = 2.0f;
        for (usize i = 0u; i < n_verts; ++i) {
            const u32 packed =
                static_cast<u16>(raw_x[i]) | (static_cast<u32>(static_cast<u16>(raw_y[i])) << kHalfShift);
            const auto& pt = precise[i];
            const bool ok = pt.packed == packed && pt.depth > 0.0f && std::isfinite(pt.x) && std::isfinite(pt.y) &&
                            std::isfinite(pt.depth) && std::fabs(pt.x - static_cast<f32>(raw_x[i])) < kTolerance &&
                            std::fabs(pt.y - static_cast<f32>(raw_y[i])) < kTolerance;
            if (!ok) {
                has_precise = false;
                break;
            }
        }
    }

    const i32 page_idx = ActiveDrawPageIndex(ctx.gpu);
    PreparePageForDraw(ctx, page_idx);
    auto& page = ctx.pages[static_cast<usize>(page_idx)];

    const bool use_subpixel = psx::PrecisionEnabled();
    const f32 off_x = static_cast<f32>(ctx.gpu.draw_offset_x + owner.offset.x);
    const f32 off_y = static_cast<f32>(ctx.gpu.draw_offset_y + owner.offset.y - page.origin_y);
    const f32 sub_x = (use_subpixel && owner.anchored) ? owner.sub_x : 0.0f;
    const f32 sub_y = (use_subpixel && owner.anchored) ? owner.sub_y : 0.0f;

    const u32 first_v = static_cast<u32>(page.vertices.size());
    for (usize i = 0u; i < n_verts; ++i) {
        RecordedVertex rv{};
        if (has_precise && use_subpixel) {
            rv.x = precise[i].x + off_x;
            rv.y = precise[i].y + off_y;
            rv.view_z = precise[i].depth;
        } else {
            rv.x = static_cast<f32>(raw_x[i]) + off_x + sub_x;
            rv.y = static_cast<f32>(raw_y[i]) + off_y + sub_y;
            rv.view_z = has_precise ? precise[i].depth : field_proj.sprite_depth;
        }
        rv.u = u_arr[i];
        rv.v = v_arr[i];
        if (raw_tex) {
            rv.r = rv.g = rv.b = 128u;
        } else {
            rv.r = static_cast<u8>(col_arr[i] & kByteMask);
            rv.g = static_cast<u8>((col_arr[i] >> kByteShift) & kByteMask);
            rv.b = static_cast<u8>((col_arr[i] >> kHalfShift) & kByteMask);
        }
        page.vertices.push_back(rv);
    }

    RecordedPrim prim{};
    prim.first_vertex = first_v;
    prim.vertex_count = static_cast<u8>(n_verts);
    prim.textured = textured;
    prim.semi = semi;
    prim.raw_tex = raw_tex;
    prim.tpage = tpage;
    prim.clut = clut;
    prim.twin = ctx.gpu.cur_twin;
    prim.is_scrolling_decal = field_proj.step != 0u;
    PopulatePrimOwnerMeta(ctx, page, prim, owner);
    page.prims.push_back(prim);
    return at;
}

i32 Gp0Decoder::DecodeRect(Gp0DecodeContext& ctx, const u32* packets, i32 max_len, u8 code) {
    const bool textured = (code & 0x04u) != 0u;
    const bool semi = (code & 0x02u) != 0u;
    const bool raw_tex = textured && ((code & 0x01u) != 0u);
    const u32 size_kind = (static_cast<u32>(code) >> 3u) & 3u;
    const u32 color_word = packets[0];

    i32 at = 1;
    if (at >= max_len) return at;
    const u32 xy = packets[at++];
    const i32 rx = psx::compat::SignExtend<kCoordBits>(xy);
    const i32 ry = psx::compat::SignExtend<kCoordBits>(xy >> kHalfShift);

    i32 tu = 0;
    i32 tv = 0;
    u16 clut = 0u;
    if (textured && at < max_len) {
        const u32 uv = packets[at++];
        tu = static_cast<i32>(uv & kByteMask);
        tv = static_cast<i32>((uv >> kByteShift) & kByteMask);
        clut = static_cast<u16>(uv >> kHalfShift);
    }

    i32 w = 0;
    i32 h = 0;
    if (size_kind == 0u) {
        if (at < max_len) {
            const u32 wh = packets[at++];
            const u32 w_mask = psx::WidescreenHostExtraCols() > 0 ? 0x7FFu : 0x3FFu;
            w = static_cast<i32>(wh & w_mask);
            h = static_cast<i32>((wh >> kHalfShift) & 0x1FFu);
        }
    } else {
        static constexpr std::array<i32, 4u> kFixedDims{0, 1, 8, 16};
        w = h = kFixedDims[size_kind];
    }

    if (w <= 0 || h <= 0) return at;

    // Mirror opaque single-pixel and offscreen solid rects into software VRAM for bit-exact readbacks.
    if (!textured && !semi) {
        const i32 vx0 = std::max(rx + ctx.gpu.draw_offset_x, ctx.gpu.area_start_x);
        const i32 vy0 = std::max(ry + ctx.gpu.draw_offset_y, ctx.gpu.area_start_y);
        const i32 vx1 = std::min(rx + ctx.gpu.draw_offset_x + w - 1, ctx.gpu.area_end_x);
        const i32 vy1 = std::min(ry + ctx.gpu.draw_offset_y + h - 1, ctx.gpu.area_end_y);
        if (size_kind == 1u || IsOffscreenDrawTarget(ctx.gpu)) {
            const u16 px = PackRgb555(static_cast<u8>(color_word & kByteMask),
                                      static_cast<u8>((color_word >> kByteShift) & kByteMask),
                                      static_cast<u8>((color_word >> kHalfShift) & kByteMask));
            ctx.vram.FillClampedPixelRect(vx0, vy0, vx1, vy1, px);
        }
    }

    if (IsOffscreenDrawTarget(ctx.gpu)) return at;

    const psx::PrimitiveOwner owner = psx::FindPrimitiveOwner(packets);
    psx::FieldProjection field_proj{};
    (void)psx::FindProjection(packets, &field_proj);

    const i32 page_idx = ActiveDrawPageIndex(ctx.gpu);
    PreparePageForDraw(ctx, page_idx);
    auto& page = ctx.pages[static_cast<usize>(page_idx)];

    const bool use_subpixel = psx::PrecisionEnabled();
    const f32 x0 = static_cast<f32>(rx + ctx.gpu.draw_offset_x + owner.offset.x) +
                   ((use_subpixel && owner.anchored) ? owner.sub_x : 0.0f);
    const f32 y0 = static_cast<f32>(ry + ctx.gpu.draw_offset_y + owner.offset.y - page.origin_y) +
                   ((use_subpixel && owner.anchored) ? owner.sub_y : 0.0f);
    const f32 x1 = x0 + static_cast<f32>(w);
    const f32 y1 = y0 + static_cast<f32>(h);

    const f32 u0 = static_cast<f32>(ctx.gpu.tex_flip_x ? (tu + 1) : tu);
    const f32 u1 = static_cast<f32>(ctx.gpu.tex_flip_x ? (tu + 1 - w) : (tu + w));
    const f32 v0 = static_cast<f32>(ctx.gpu.tex_flip_y ? (tv + 1) : tv);
    const f32 v1 = static_cast<f32>(ctx.gpu.tex_flip_y ? (tv + 1 - h) : (tv + h));

    const u8 cr = raw_tex ? 128u : static_cast<u8>(color_word & kByteMask);
    const u8 cg = raw_tex ? 128u : static_cast<u8>((color_word >> kByteShift) & kByteMask);
    const u8 cb = raw_tex ? 128u : static_cast<u8>((color_word >> kHalfShift) & kByteMask);
    const f32 z = field_proj.sprite_depth;

    const u32 first_v = static_cast<u32>(page.vertices.size());
    page.vertices.push_back({x0, y0, z, u0, v0, cr, cg, cb, 0u});
    page.vertices.push_back({x1, y0, z, u1, v0, cr, cg, cb, 0u});
    page.vertices.push_back({x0, y1, z, u0, v1, cr, cg, cb, 0u});
    page.vertices.push_back({x1, y1, z, u1, v1, cr, cg, cb, 0u});

    RecordedPrim prim{};
    prim.first_vertex = first_v;
    prim.vertex_count = 4u;
    prim.textured = textured;
    prim.semi = semi;
    prim.raw_tex = raw_tex;
    prim.tpage = ctx.gpu.cur_tpage;
    prim.clut = clut;
    prim.twin = ctx.gpu.cur_twin;
    PopulatePrimOwnerMeta(ctx, page, prim, owner);
    page.prims.push_back(prim);
    return at;
}

void Gp0Decoder::EmitLineQuad(const Gp0DecodeContext& ctx, f32 x0, f32 y0, f32 x1, f32 y1, u32 c0, u32 c1, bool semi,
                              i32 page_idx) {
    auto& page = ctx.pages[static_cast<usize>(page_idx)];
    const f32 dx = x1 - x0;
    const f32 dy = y1 - y0;
    const f32 len = std::hypot(dx, dy);
    f32 nx = 0.0f;
    f32 ny = 0.5f;
    if (len > 1e-4f) {
        nx = (-dy / len) * 0.5f;
        ny = (dx / len) * 0.5f;
    } else {
        x1 = x0 + 1.0f;
    }

    const u8 r0 = static_cast<u8>(c0 & kByteMask);
    const u8 g0 = static_cast<u8>((c0 >> kByteShift) & kByteMask);
    const u8 b0 = static_cast<u8>((c0 >> kHalfShift) & kByteMask);
    const u8 r1 = static_cast<u8>(c1 & kByteMask);
    const u8 g1 = static_cast<u8>((c1 >> kByteShift) & kByteMask);
    const u8 b1 = static_cast<u8>((c1 >> kHalfShift) & kByteMask);

    const u32 first_v = static_cast<u32>(page.vertices.size());
    page.vertices.push_back({x0 + nx, y0 + ny, 0.0f, 0.0f, 0.0f, r0, g0, b0, 0u});
    page.vertices.push_back({x1 + nx, y1 + ny, 0.0f, 0.0f, 0.0f, r1, g1, b1, 0u});
    page.vertices.push_back({x0 - nx, y0 - ny, 0.0f, 0.0f, 0.0f, r0, g0, b0, 0u});
    page.vertices.push_back({x1 - nx, y1 - ny, 0.0f, 0.0f, 0.0f, r1, g1, b1, 0u});

    RecordedPrim prim{};
    prim.first_vertex = first_v;
    prim.vertex_count = 4u;
    prim.textured = false;
    prim.semi = semi;
    prim.tpage = ctx.gpu.cur_tpage;
    prim.twin = ctx.gpu.cur_twin;
    prim.clip_x0 = static_cast<i16>(ctx.gpu.area_start_x);
    prim.clip_y0 = static_cast<i16>(ctx.gpu.area_start_y - page.origin_y);
    prim.clip_x1 = static_cast<i16>(ctx.gpu.area_end_x);
    prim.clip_y1 = static_cast<i16>(ctx.gpu.area_end_y - page.origin_y);
    prim.viewport_clip = ctx.viewport_clip;
    prim.bucket = ctx.draw_bucket;
    prim.scene_layer = ctx.scene_layer;
    page.prims.push_back(prim);
}

i32 Gp0Decoder::DecodeLine(Gp0DecodeContext& ctx, const u32* packets, i32 max_len, u8 code) {
    const bool gouraud = (code & 0x10u) != 0u;
    const bool polyline = (code & 0x08u) != 0u;
    const bool semi = (code & 0x02u) != 0u;

    m_line_scratch.clear();
    i32 at = 1;
    if (!polyline) {
        if (at < max_len) {
            const u32 xy0 = packets[at++];
            m_line_scratch.push_back({static_cast<i16>(psx::compat::SignExtend<kCoordBits>(xy0)),
                                      static_cast<i16>(psx::compat::SignExtend<kCoordBits>(xy0 >> kHalfShift)),
                                      packets[0]});
        }
        const u32 c1 = (gouraud && at < max_len) ? packets[at++] : packets[0];
        if (at < max_len) {
            const u32 xy1 = packets[at++];
            m_line_scratch.push_back({static_cast<i16>(psx::compat::SignExtend<kCoordBits>(xy1)),
                                      static_cast<i16>(psx::compat::SignExtend<kCoordBits>(xy1 >> kHalfShift)), c1});
        }
    } else {
        u32 cur_color = packets[0];
        while (at < max_len) {
            if ((packets[at] & 0xF000F000u) == 0x50005000u) {
                ++at;
                break;
            }
            if (gouraud && !m_line_scratch.empty()) {
                cur_color = packets[at++];
                if (at >= max_len || (packets[at] & 0xF000F000u) == 0x50005000u) {
                    if (at < max_len) ++at;
                    break;
                }
            }
            const u32 xy = packets[at++];
            m_line_scratch.push_back({static_cast<i16>(psx::compat::SignExtend<kCoordBits>(xy)),
                                      static_cast<i16>(psx::compat::SignExtend<kCoordBits>(xy >> kHalfShift)),
                                      cur_color});
        }
    }

    if (m_line_scratch.size() < 2u || IsOffscreenDrawTarget(ctx.gpu)) return at;
    const i32 page_idx = ActiveDrawPageIndex(ctx.gpu);
    PreparePageForDraw(ctx, page_idx);
    const auto& page = ctx.pages[static_cast<usize>(page_idx)];
    const f32 off_x = static_cast<f32>(ctx.gpu.draw_offset_x);
    const f32 off_y = static_cast<f32>(ctx.gpu.draw_offset_y - page.origin_y);
    const i32 max_span_x = kVramW + (2 * psx::WidescreenHostExtraCols());

    for (usize i = 0u; i + 1u < m_line_scratch.size(); ++i) {
        const auto& a = m_line_scratch[i];
        const auto& b = m_line_scratch[i + 1u];
        if (std::abs(static_cast<i32>(b.x) - static_cast<i32>(a.x)) >= max_span_x ||
            std::abs(static_cast<i32>(b.y) - static_cast<i32>(a.y)) >= kVramH) {
            continue;
        }
        EmitLineQuad(ctx, static_cast<f32>(a.x) + off_x, static_cast<f32>(a.y) + off_y, static_cast<f32>(b.x) + off_x,
                     static_cast<f32>(b.y) + off_y, a.color, b.color, semi, page_idx);
    }
    return at;
}

} // namespace bof3::bridge
