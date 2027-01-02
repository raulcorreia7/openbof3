#include "games/bof3/bridge/video/gp0_decoder.hpp"

#include "compat_platform.hpp"
#include "games/bof3/bridge/video/vram_texture_cache.hpp"
#include "gpu/precision.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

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

constexpr u8 kClassMask = 0xE0u;
constexpr u8 kRawTexture = 0x01u;
constexpr u8 kSemiTransparent = 0x02u;
constexpr u8 kTextured = 0x04u;
constexpr u8 kQuad = 0x08u;
constexpr u8 kPolyline = 0x08u;
constexpr u8 kGouraud = 0x10u;
constexpr usize kQuadVertices = 4u;
constexpr usize kTriangleVertices = 3u;
constexpr u32 kNeutralTextureColor = 0x00808080u;

enum class PrimitiveKind : u8 {
    Polygon = 0x20,
    Line = 0x40,
    Rectangle = 0x60,
};

struct RGB {
    u8 r;
    u8 g;
    u8 b;
};

[[nodiscard]] constexpr RGB UnpackRGB(u32 word) noexcept {
    return {static_cast<u8>(word), static_cast<u8>(word >> kByteShift), static_cast<u8>(word >> kHalfShift)};
}

struct PacketPosition {
    i16 x;
    i16 y;
};

[[nodiscard]] constexpr PacketPosition UnpackPosition(u32 word) noexcept {
    return {static_cast<i16>(psx::compat::SignExtend<kCoordBits>(word)),
            static_cast<i16>(psx::compat::SignExtend<kCoordBits>(word >> kHalfShift))};
}

[[nodiscard]] constexpr u8 ReadOpcode(std::span<const u32> words) noexcept {
    return static_cast<u8>(words.front() >> kOpcodeShift);
}

// The first word is the command and initial color. Keep XY addresses in the original packet for GTE lookups.
struct Packet {
    std::span<const u32> words;
    usize next = 1u;

    [[nodiscard]] const u32* Read() noexcept {
        if (next == words.size()) return nullptr;
        return &words[next++];
    }

    [[nodiscard]] u32 ReadOrZero() noexcept {
        const auto* word = Read();
        return word ? *word : 0u;
    }

    [[nodiscard]] i32 Consumed() const noexcept { return static_cast<i32>(next); }
};

using UVAxis = std::array<f32, kQuadVertices>;

[[nodiscard]] bool UnwrapMirroredQuadAxis(UVAxis& axis) noexcept {
    // Mirrored sprite cells up to 32 texels wide encode exclusive -1 as 255.
    constexpr f32 kWrappedEdge = static_cast<f32>(kByteMask);
    constexpr f32 kCellLimit = 32.0f;
    const auto [low, high] = std::ranges::minmax(axis);
    if (high != kWrappedEdge || low >= kCellLimit) return false;
    for (auto& uv : axis) uv = uv == kWrappedEdge ? 0.0f : uv + 1.0f;
    return true;
}

void AlignMirroredAxis(UVAxis& axis, i32 screen_delta, f32 texture_delta) noexcept {
    if (texture_delta != 0.0f && ((screen_delta > 0) != (texture_delta > 0.0f))) {
        for (auto& uv : axis) uv += 1.0f;
    }
}

struct Polygon {
    usize count;
    u16 tpage;
    u16 clut = 0u;
    std::array<i16, kQuadVertices> x{};
    std::array<i16, kQuadVertices> y{};
    UVAxis u{};
    UVAxis v{};
    std::array<u32, kQuadVertices> colors{};
    std::array<const void*, kQuadVertices> xy_addrs{};

    [[nodiscard]] bool IsOversized() const noexcept {
        const auto [left, right] = std::minmax_element(x.begin(), x.begin() + count);
        const auto [top, bottom] = std::minmax_element(y.begin(), y.begin() + count);
        return *right - *left >= kVramW + 2 * psx::WidescreenHostExtraCols() || *bottom - *top >= kVramH;
    }

    void AlignMirroredUVs() noexcept {
        const bool wrapped_u = UnwrapMirroredQuadAxis(u);
        const bool wrapped_v = UnwrapMirroredQuadAxis(v);
        // Only axis-aligned sprite cells get the additional one-texel correction.
        if (x[0] != x[2] || x[1] != x.back() || y[0] != y[1] || y[2] != y.back()) return;
        if (u[0] != u[2] || u[1] != u.back() || v[0] != v[1] || v[2] != v.back()) return;
        const i32 dx = x[1] - x[0];
        const i32 dy = y[2] - y[0];
        if (dx == 0 || dy == 0) return;
        if (!wrapped_u) AlignMirroredAxis(u, dx, u[1] - u[0]);
        if (!wrapped_v) AlignMirroredAxis(v, dy, v[2] - v[0]);
    }
};

[[nodiscard]] Polygon ReadPolygon(Packet& packet, psx::GPURegisters& gpu, u8 code) noexcept {
    constexpr u32 kTexturePageMask = 0x01FFu;
    const bool textured = (code & kTextured) != 0u;
    const bool gouraud = (code & kGouraud) != 0u;
    Polygon poly{(code & kQuad) != 0u ? kQuadVertices : kTriangleVertices, gpu.cur_tpage};
    for (usize i = 0u; i < poly.count; ++i) {
        const u32 color = gouraud && i != 0u ? packet.ReadOrZero() : packet.words.front();
        const auto* xy = packet.Read();
        if (!xy) break;
        poly.colors[i] = color;
        poly.xy_addrs[i] = xy;
        const auto position = UnpackPosition(*xy);
        poly.x[i] = position.x;
        poly.y[i] = position.y;
        if (!textured) continue;
        const auto* uv = packet.Read();
        if (!uv) break;
        poly.u[i] = static_cast<f32>(*uv & kByteMask);
        poly.v[i] = static_cast<f32>((*uv >> kByteShift) & kByteMask);
        const auto high = static_cast<u16>(*uv >> kHalfShift);
        if (i == 0u) poly.clut = high;
        if (i == 1u) {
            // Hardware latches the low nine bits before any draw-target or span rejection.
            poly.tpage = high;
            gpu.cur_tpage = static_cast<u16>((gpu.cur_tpage & ~kTexturePageMask) | (high & kTexturePageMask));
        }
    }
    return poly;
}

[[nodiscard]] bool IsMatchingProjection(const PreciseVertex& point, i16 x, i16 y) noexcept {
    constexpr f32 kTolerance = 2.0f;
    const u32 packed = static_cast<u16>(x) | (static_cast<u32>(static_cast<u16>(y)) << kHalfShift);
    return point.packed == packed && point.depth > 0.0f && std::isfinite(point.depth) && std::isfinite(point.x) &&
           std::isfinite(point.y) && std::fabs(point.x - x) < kTolerance && std::fabs(point.y - y) < kTolerance;
}

struct PolygonProjection {
    psx::FieldProjection field{};
    std::array<PreciseVertex, kQuadVertices> points{};

    [[nodiscard]] bool Resolve(const u32* packet, const Polygon& poly) noexcept {
        if (const auto* corners = psx::FindProjection(packet, &field)) {
            std::copy_n(corners, poly.count, points.begin());
        } else if (!psx::FindProjectedVertices(poly.xy_addrs.data(), poly.count, points.data())) {
            return false;
        }
        // One stale corner invalidates the entire projection, including the depth of every corner.
        for (usize i = 0u; i < poly.count; ++i) {
            if (!IsMatchingProjection(points[i], poly.x[i], poly.y[i])) return false;
        }
        return true;
    }
};

struct InkBounds {
    i32 left = kPageDim;
    i32 right = 0;
    i32 top = kPageDim;
    i32 bottom = 0;

    const VramTextureCache::IndexedCell& cell;
    psx::HiddenSlots slots;
    i32 x0, x1, y1;

    bool Enclosed(i32 start, i32 end, i32 y) const noexcept {
        // Ground ink between boots continues below the gap. A detail inside a boot does not.
        const auto body = [&](i32 x, i32 row) {
            const auto idx = cell.Index(x, row);
            return !slots.Contains(idx) && cell.Color(idx) != 0u;
        };
        for (i32 x = start; x < end;) {
            if (!slots.Contains(cell.Index(x, y))) {
                ++x;
                continue;
            }
            const auto first = x;
            while (x < end && slots.Contains(cell.Index(x, y))) ++x;
            if (first == x0 || x == x1 || !body(first - 1, y) || !body(x, y)) continue;
            if (y + 1 == y1) return true;
            auto col = first;
            while (col < x && body(col, y + 1)) ++col;
            if (col == x) return true;
        }
        return false;
    }

    bool Scan(i32 y) noexcept {
        i32 start = x0;
        i32 end = x1;
        if (!cell.packed && slots.first == slots.last && slots.second_first == 0u) {
            const auto* row = cell.pixels + y * (2 * kVramW);
            const auto* hit = static_cast<const u8*>(std::memchr(row + x0, slots.first, static_cast<usize>(x1 - x0)));
            if (!hit) return true;
            start = static_cast<i32>(hit - row);
            while (row[end - 1] != slots.first) --end;
        } else {
            while (start < end && !slots.Contains(cell.Index(start, y))) ++start;
            if (start == end) return true;
            while (!slots.Contains(cell.Index(end - 1, y))) --end;
        }
        // A palette entry shared with an enclosed detail or a disconnected row is ambiguous.
        if (bottom != 0 && bottom != y) return false;
        if (Enclosed(start, end, y)) return false;
        left = std::min(left, start);
        right = std::max(right, end);
        top = std::min(top, y);
        bottom = y + 1;
        return true;
    }
};

ShadowInk SpriteInk(const VramTextureCache& vram, const DisplayPageBuffer& page, const RecordedPrim& prim,
                    psx::HiddenSlots slots) noexcept {
    if (slots.Empty() || !prim.owner_anchored || prim.owner_raised || !prim.textured ||
        prim.vertex_count != kQuadVertices || prim.scene_layer != psx::SceneLayer::World ||
        (prim.bucket != psx::DrawBucket::FieldScene && prim.bucket != psx::DrawBucket::BattleScene))
        return {};
    const auto* v = page.vertices.data() + prim.first_vertex;
    if (v[0].y != v[1].y || v[2].y != v[kQuadVertices - 1u].y || v[0].x != v[2].x || v[1].x != v[kQuadVertices - 1u].x)
        return {};
    if (v[0].u != v[2].u || v[1].u != v[kQuadVertices - 1u].u || v[0].v != v[1].v || v[2].v != v[kQuadVertices - 1u].v)
        return {};
    const auto left = std::min(v[0].u, v[1].u);
    const auto right = std::max(v[0].u, v[1].u);
    const auto top = std::min(v[0].v, v[2].v);
    const auto bottom = std::max(v[0].v, v[2].v);
    const auto cell = vram.Indexed(prim.tpage, prim.clut, prim.twin, left, right);
    if (!cell || top < 0.f || bottom > kPageDim) return {};
    InkBounds bounds{.cell = *cell,
                     .slots = slots,
                     .x0 = static_cast<i32>(left),
                     .x1 = static_cast<i32>(right),
                     .y1 = static_cast<i32>(bottom)};
    for (i32 y = static_cast<i32>(top); y < static_cast<i32>(bottom); ++y)
        if (!bounds.Scan(y)) return {};
    if (!bounds.bottom) return {};
    const auto x = [&](i32 u) {
        return v[0].x + (static_cast<f32>(u) - v[0].u) * (v[1].x - v[0].x) / (v[1].u - v[0].u);
    };
    const auto y = [&](i32 t) {
        return v[0].y + (static_cast<f32>(t) - v[0].v) * (v[2].y - v[0].y) / (v[2].v - v[0].v);
    };
    const auto x0 = x(bounds.left);
    const auto x1 = x(bounds.right);
    const auto y0 = y(bounds.top);
    const auto y1 = y(bounds.bottom);
    return {std::min(x0, x1), std::max(x0, x1), std::min(y0, y1), std::max(y0, y1), slots};
}

void ClassifyFloorShadow(DisplayPageBuffer& page, RecordedPrim& prim, const RecordedSpriteMeta& meta) noexcept {
    const auto& ink = meta.ink;
    if (ink.slots.Empty()) return;
    if (ink.left <= meta.anchor_x && meta.anchor_x <= ink.right && ink.top <= prim.anchor_row &&
        prim.anchor_row <= ink.bottom && ink.right - ink.left > ink.bottom - ink.top)
        prim.painted_shadow = ink.slots;

    // A single ground stamp can straddle cells. Only join ink at a shared edge of the same sprite.
    for (auto it = page.prims.rbegin(); it != page.prims.rend() && it->owner_name == prim.owner_name; ++it) {
        if (it->sprite_meta_idx >= page.sprite_metas.size() || it->clut != prim.clut || it->bucket != prim.bucket)
            continue;
        const auto& other = page.sprite_metas[it->sprite_meta_idx].ink;
        if (other.slots != ink.slots || (it->painted_shadow.Empty() && prim.painted_shadow.Empty())) continue;
        const auto dx = std::min(ink.right, other.right) - std::max(ink.left, other.left);
        const auto dy = std::min(ink.bottom, other.bottom) - std::max(ink.top, other.top);
        if ((dx == 0.f && dy > 0.f) || (dy == 0.f && dx > 0.f)) prim.painted_shadow = it->painted_shadow = ink.slots;
    }
}

struct DrawOrigin {
    i32 x;
    i32 y;
};

[[nodiscard]] DrawOrigin ResolveOrigin(const psx::GPURegisters& gpu, const psx::PrimitiveOwner& owner,
                                       i32 page_y) noexcept {
    return {gpu.draw_offset_x + owner.offset.x, gpu.draw_offset_y + owner.offset.y - page_y};
}

[[nodiscard]] RecordedPrim BeginPrimitive(const Gp0DecodeContext& ctx, const DisplayPageBuffer& page, u8 code,
                                          usize count) noexcept {
    RecordedPrim prim{};
    prim.first_vertex = static_cast<u32>(page.vertices.size());
    prim.vertex_count = static_cast<u8>(count);
    prim.semi = (code & kSemiTransparent) != 0u;
    prim.tpage = ctx.gpu.cur_tpage;
    prim.twin = ctx.gpu.cur_twin;
    prim.clip_x0 = static_cast<i16>(ctx.gpu.area_start_x);
    prim.clip_y0 = static_cast<i16>(ctx.gpu.area_start_y - page.origin_y);
    prim.clip_x1 = static_cast<i16>(ctx.gpu.area_end_x);
    prim.clip_y1 = static_cast<i16>(ctx.gpu.area_end_y - page.origin_y);
    prim.viewport_clip = ctx.viewport_clip;
    prim.bucket = ctx.draw_bucket;
    prim.scene_layer = ctx.scene_layer;
    return prim;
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

DisplayPageBuffer& Gp0Decoder::PreparePageForDraw(Gp0DecodeContext& ctx) noexcept {
    const i32 page_idx = ActiveDrawPageIndex(ctx.gpu);
    auto& page = ctx.pages[static_cast<usize>(page_idx)];
    if (!page.started_this_frame) {
        page.vertices.clear();
        page.prims.clear();
        page.ClearUIProjection();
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
    return page;
}

void Gp0Decoder::RecordOwnedPrim(const Gp0DecodeContext& ctx, DisplayPageBuffer& page, RecordedPrim& prim,
                                 const psx::PrimitiveOwner& owner) noexcept {
    prim.owner_name = owner.name;
    prim.clearance = owner.clearance;
    prim.shadow_root = owner.shadow_root;
    prim.anchor_row = static_cast<f32>(owner.anchor_y + ctx.gpu.draw_offset_y + owner.offset.y - page.origin_y);
    prim.support_y = owner.has_world_pos ? owner.world_y : 0.0f;
    prim.battle_role = owner.battle_role;
    prim.owner_anchored = owner.anchored;
    prim.owner_raised = owner.raised;
    prim.owner_sprite = owner.sprite.active || owner.pose != 0u;
    if (owner.sprite.active || (owner.name != 0u && (owner.anchored || owner.pose != 0u))) {
        prim.sprite_meta_idx = static_cast<u32>(page.sprite_metas.size());
        const auto origin = ResolveOrigin(ctx.gpu, owner, page.origin_y);
        const auto anchor_x = static_cast<i16>(owner.anchor_x + origin.x);
        auto& meta =
            page.sprite_metas.emplace_back(RecordedSpriteMeta{owner.sprite, anchor_x, owner.anchor_y, owner.pose});
        meta.ink = SpriteInk(ctx.vram, page, prim, owner.painted_shadow);
        ClassifyFloorShadow(page, prim, meta);
    }
    page.prims.push_back(prim);
}

i32 Gp0Decoder::PushPrim(Gp0DecodeContext& ctx, const u32* packets, i32 max_len) {
    if (packets == nullptr || max_len <= 0) return 0;
    const std::span words{packets, static_cast<usize>(max_len)};
    switch (static_cast<PrimitiveKind>(ReadOpcode(words) & kClassMask)) {
    case PrimitiveKind::Polygon:
        return DecodePolygon(ctx, words);
    case PrimitiveKind::Line:
        return DecodeLine(ctx, words);
    case PrimitiveKind::Rectangle:
        return DecodeRect(ctx, words);
    default:
        return 1;
    }
}

i32 Gp0Decoder::DecodePolygon(Gp0DecodeContext& ctx, std::span<const u32> words) {
    Packet packet{words};
    const u8 code = ReadOpcode(words);
    auto poly = ReadPolygon(packet, ctx.gpu, code);
    if (IsOffscreenDrawTarget(ctx.gpu) || poly.IsOversized()) return packet.Consumed();
    const bool textured = (code & kTextured) != 0u;
    if (textured && poly.count == kQuadVertices && ctx.gpu.cur_twin == psx::GPURegisters::kDefaultWindow) {
        poly.AlignMirroredUVs();
    }

    const auto owner = psx::FindPrimitiveOwner(words.data());
    PolygonProjection projection{};
    const bool projected = projection.Resolve(words.data(), poly);
    auto& page = PreparePageForDraw(ctx);
    auto prim = BeginPrimitive(ctx, page, code, poly.count);
    prim.textured = textured;
    prim.raw_tex = textured && (code & kRawTexture) != 0u;
    prim.tpage = poly.tpage;
    prim.clut = poly.clut;
    prim.is_scrolling_decal = projection.field.step != 0u;

    const auto offset = ResolveOrigin(ctx.gpu, owner, page.origin_y);
    const f32 off_x = static_cast<f32>(offset.x);
    const f32 off_y = static_cast<f32>(offset.y);
    for (usize i = 0u; i < poly.count; ++i) {
        const auto& point = projection.points[i];
        const f32 x = poly.x[i] + off_x;
        const f32 y = poly.y[i] + off_y;
        const f32 depth = projected ? point.depth : projection.field.sprite_depth;
        const auto rgb = UnpackRGB(prim.raw_tex ? kNeutralTextureColor : poly.colors[i]);
        auto& vertex =
            page.vertices.emplace_back(RecordedVertex{x, y, depth, poly.u[i], poly.v[i], rgb.r, rgb.g, rgb.b, 0u});
        if (owner.anchored && poly.count == kQuadVertices && !owner.edges.Empty()) {
            vertex.sub_x = (i & 1u) != 0u ? owner.edges.right : owner.edges.left;
            vertex.sub_y = i >= 2u ? owner.edges.bottom : 0;
        } else if (projected && !owner.anchored) {
            vertex.sub_x = point.x - poly.x[i];
            vertex.sub_y = point.y - poly.y[i];
        }
    }
    RecordOwnedPrim(ctx, page, prim, owner);
    return packet.Consumed();
}

namespace {
struct Rectangle {
    i32 x;
    i32 y;
    i32 w = 0;
    i32 h = 0;
    i32 u = 0;
    i32 v = 0;
    u16 clut = 0u;
};

[[nodiscard]] Rectangle ReadRectangle(Packet& packet, u8 code) noexcept {
    const auto* xy = packet.Read();
    if (!xy) return {};
    const auto position = UnpackPosition(*xy);
    Rectangle rect{position.x, position.y};
    if ((code & kTextured) != 0u) {
        const u32 uv = packet.ReadOrZero();
        rect.u = static_cast<i32>(uv & kByteMask);
        rect.v = static_cast<i32>((uv >> kByteShift) & kByteMask);
        rect.clut = static_cast<u16>(uv >> kHalfShift);
    }
    constexpr u8 kSizeShift = 3u;
    constexpr u8 kSizeMask = 3u;
    constexpr std::array<i32, 4u> kFixedDims{0, 1, 8, 16};
    const i32 side = kFixedDims[(code >> kSizeShift) & kSizeMask];
    if (side != 0) {
        rect.w = rect.h = side;
    } else {
        const u32 size = packet.ReadOrZero();
        const u32 width_mask = psx::WidescreenHostExtraCols() > 0 ? 2 * kVramW - 1 : kVramXMask;
        rect.w = static_cast<i32>(size & width_mask);
        rect.h = static_cast<i32>((size >> kHalfShift) & kVramYMask);
    }
    return rect;
}

// Hardware readback includes opaque fixed-size dots and offscreen solid rectangles.
void MirrorSolidRectangle(Gp0DecodeContext& ctx, const Rectangle& rect, RGB rgb) noexcept {
    const auto& gpu = ctx.gpu;
    const i32 x = rect.x + gpu.draw_offset_x;
    const i32 y = rect.y + gpu.draw_offset_y;
    const i32 x0 = std::max(x, gpu.area_start_x);
    const i32 y0 = std::max(y, gpu.area_start_y);
    const i32 x1 = std::min(x + rect.w - 1, gpu.area_end_x);
    const i32 y1 = std::min(y + rect.h - 1, gpu.area_end_y);
    ctx.vram.FillClampedPixelRect(x0, y0, x1, y1, PackRgb555(rgb.r, rgb.g, rgb.b));
}
} // namespace

i32 Gp0Decoder::DecodeRect(Gp0DecodeContext& ctx, std::span<const u32> words) {
    Packet packet{words};
    const u8 code = ReadOpcode(words);
    const auto rect = ReadRectangle(packet, code);
    if (rect.w <= 0 || rect.h <= 0) return packet.Consumed();

    constexpr u8 kDotSize = 0x08u;
    constexpr u8 kSizeBits = 0x18u;
    const auto& gpu = ctx.gpu;
    const bool offscreen = IsOffscreenDrawTarget(gpu);
    const bool solid = (code & (kTextured | kSemiTransparent)) == 0u;
    if (solid && (offscreen || (code & kSizeBits) == kDotSize)) {
        MirrorSolidRectangle(ctx, rect, UnpackRGB(words.front()));
    }
    if (offscreen) return packet.Consumed();

    const auto owner = psx::FindPrimitiveOwner(words.data());
    psx::FieldProjection field{};
    (void)psx::FindProjection(words.data(), &field);
    auto& page = PreparePageForDraw(ctx);
    auto prim = BeginPrimitive(ctx, page, code, kQuadVertices);
    prim.textured = (code & kTextured) != 0u;
    prim.raw_tex = prim.textured && (code & kRawTexture) != 0u;
    prim.clut = rect.clut;

    const auto offset = ResolveOrigin(gpu, owner, page.origin_y);
    const f32 x0 = static_cast<f32>(rect.x + offset.x);
    const f32 y0 = static_cast<f32>(rect.y + offset.y);
    const f32 x1 = x0 + static_cast<f32>(rect.w);
    const f32 y1 = y0 + static_cast<f32>(rect.h);
    const f32 u0 = static_cast<f32>(gpu.tex_flip_x ? rect.u + 1 : rect.u);
    const f32 u1 = static_cast<f32>(gpu.tex_flip_x ? rect.u + 1 - rect.w : rect.u + rect.w);
    const f32 v0 = static_cast<f32>(gpu.tex_flip_y ? rect.v + 1 : rect.v);
    const f32 v1 = static_cast<f32>(gpu.tex_flip_y ? rect.v + 1 - rect.h : rect.v + rect.h);

    const auto [r, g, b] = UnpackRGB(prim.raw_tex ? kNeutralTextureColor : words.front());
    const f32 z = field.sprite_depth;
    page.vertices.push_back({x0, y0, z, u0, v0, r, g, b, 0u});
    page.vertices.push_back({x1, y0, z, u1, v0, r, g, b, 0u});
    page.vertices.push_back({x0, y1, z, u0, v1, r, g, b, 0u});
    page.vertices.push_back({x1, y1, z, u1, v1, r, g, b, 0u});
    RecordOwnedPrim(ctx, page, prim, owner);
    return packet.Consumed();
}

void Gp0Decoder::EmitLineQuad(const Gp0DecodeContext& ctx, DisplayPageBuffer& page, u8 code, const LinePoint& start,
                              const LinePoint& end) {
    constexpr f32 kMinLength = 1e-4f;
    const f32 off_x = static_cast<f32>(ctx.gpu.draw_offset_x);
    const f32 off_y = static_cast<f32>(ctx.gpu.draw_offset_y - page.origin_y);
    const f32 x0 = start.x + off_x;
    const f32 y0 = start.y + off_y;
    f32 x1 = end.x + off_x;
    const f32 y1 = end.y + off_y;
    const f32 dx = x1 - x0;
    const f32 dy = y1 - y0;
    const f32 len = std::hypot(dx, dy);
    f32 nx = 0.0f;
    f32 ny = 0.5f;
    if (len > kMinLength) {
        nx = (-dy / len) * 0.5f;
        ny = (dx / len) * 0.5f;
    } else {
        x1 = x0 + 1.0f;
    }

    const auto [r0, g0, b0] = UnpackRGB(start.color);
    const auto [r1, g1, b1] = UnpackRGB(end.color);
    const auto prim = BeginPrimitive(ctx, page, code, kQuadVertices);
    page.vertices.push_back({x0 + nx, y0 + ny, 0.0f, 0.0f, 0.0f, r0, g0, b0, 0u});
    page.vertices.push_back({x1 + nx, y1 + ny, 0.0f, 0.0f, 0.0f, r1, g1, b1, 0u});
    page.vertices.push_back({x0 - nx, y0 - ny, 0.0f, 0.0f, 0.0f, r0, g0, b0, 0u});
    page.vertices.push_back({x1 - nx, y1 - ny, 0.0f, 0.0f, 0.0f, r1, g1, b1, 0u});
    page.prims.push_back(prim);
}

namespace {
[[nodiscard]] const u32* ReadLineWord(Packet& packet, bool polyline) noexcept {
    constexpr u32 kMask = 0xF000F000u;
    constexpr u32 kEnd = 0x50005000u;
    const auto* word = packet.Read();
    if (polyline && word && (*word & kMask) == kEnd) return nullptr;
    return word;
}
} // namespace

i32 Gp0Decoder::DecodeLine(Gp0DecodeContext& ctx, std::span<const u32> words) {
    Packet packet{words};
    const u8 code = ReadOpcode(words);
    const bool gouraud = (code & kGouraud) != 0u;
    const bool polyline = (code & kPolyline) != 0u;
    m_line_scratch.clear();
    u32 color = words.front();
    while (const auto* xy = ReadLineWord(packet, polyline)) {
        if (gouraud && !m_line_scratch.empty()) {
            color = *xy;
            xy = ReadLineWord(packet, polyline);
            if (!xy) break;
        }
        const auto position = UnpackPosition(*xy);
        m_line_scratch.push_back({position.x, position.y, color});
        if (!polyline && m_line_scratch.size() == 2u) break;
    }

    if (m_line_scratch.size() < 2u || IsOffscreenDrawTarget(ctx.gpu)) return packet.Consumed();
    auto& page = PreparePageForDraw(ctx);
    const i32 max_span_x = kVramW + (2 * psx::WidescreenHostExtraCols());
    for (usize i = 1u; i < m_line_scratch.size(); ++i) {
        const auto& start = m_line_scratch[i - 1u];
        const auto& end = m_line_scratch[i];
        if (std::abs(end.x - start.x) >= max_span_x || std::abs(end.y - start.y) >= kVramH) continue;
        EmitLineQuad(ctx, page, code, start, end);
    }
    return packet.Consumed();
}

} // namespace bof3::bridge
