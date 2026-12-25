#include <bof3/render/ui/portrait_atlas.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace bof3::ui {
namespace {

constexpr usize kRgbaBytes = 4u;
constexpr usize kRgbaAlphaOffset = 3u;
constexpr u8 kOpaqueAlpha = 0xFFu;
constexpr u32 kHappyBounceDivisor = 8u;
constexpr u32 kClutSize = 16u;
constexpr u8 kBgr555Scale = 8u;
constexpr u16 kChannelMask5 = 0x1Fu;
constexpr u32 kGreenShift = 5u;
constexpr u32 kBlueShift = 10u;
constexpr f32 kMoodAngryShakePx = 1.5f;
constexpr f32 kMoodHappyBouncePx = 1.0f;
constexpr f32 kMouthWideOpen = 1.0f;
constexpr f32 kMouthMidOpen = 0.65f;
constexpr f32 kMouthNarrowOpen = 0.35f;
constexpr f32 kEyeBandYRatio = 0.34f;
constexpr f32 kEyeBandHeightRatio = 0.09f;
constexpr f32 kEyeBandLeftRatio = 0.22f;
constexpr f32 kEyeBandWidthRatio = 0.56f;
constexpr f32 kMouthBandYRatio = 0.66f;
constexpr f32 kMouthBandLeftRatio = 0.36f;
constexpr f32 kMouthBandWidthRatio = 0.28f;
constexpr f32 kMouthMaxHeightRatio = 0.11f;
constexpr Vec4 kAngryTint{1.08f, 0.92f, 0.90f, 1.0f};
constexpr Vec4 kSadTint{0.86f, 0.90f, 1.04f, 1.0f};
constexpr Vec4 kHappyTint{1.04f, 1.03f, 0.96f, 1.0f};
constexpr Vec4 kSurprisedTint{1.06f, 1.06f, 1.06f, 1.0f};
constexpr Vec4 kEyelidColor{0.18f, 0.12f, 0.10f, 0.72f};
constexpr Vec4 kMouthColor{0.22f, 0.08f, 0.08f, 0.78f};

[[nodiscard]] u8 Expand5To8(u16 v) noexcept {
    const u8 c5 = static_cast<u8>(v & kChannelMask5);
    return static_cast<u8>((c5 * kBgr555Scale) | (c5 >> 2u));
}

[[nodiscard]] f32 VisemeOpenRatio(Viseme v) noexcept {
    switch (v) {
    case Viseme::OpenA:
    case Viseme::OpenO:
        return kMouthWideOpen;
    case Viseme::MidE:
    case Viseme::RoundU:
        return kMouthMidOpen;
    case Viseme::ClosedM:
    case Viseme::FricativeF:
    case Viseme::DentalT:
        return kMouthNarrowOpen;
    case Viseme::Silence:
    default:
        return 0.0f;
    }
}

[[nodiscard]] u32 BindPortrait(sim::RenderFrameOutput& frame, const sim::RenderImage& img) {
    frame.images.push_back({0.0f, 0.0f, 0.0f, 0.0f, img.width, img.height, {}, 0u, img.rgba});
    return static_cast<u32>(frame.images.size());
}

} // namespace

sim::RenderImage DecodePortraitCell4bpp(ByteSpan page_4bpp, u32 page_stride_bytes, Span<const u16> clut_bgr555,
                                        u32 cell_slot) {
    sim::RenderImage out{};
    out.width = kPortraitWidthPx;
    out.height = kPortraitHeightPx;
    out.rgba.resize(usize{kPortraitWidthPx} * kPortraitHeightPx * kRgbaBytes, byte{0u});
    if (page_stride_bytes == 0u || clut_bgr555.size() < kClutSize) return out;

    const u32 cell_x = (cell_slot % kPortraitSheetColumns) * kPortraitWidthPx;
    const u32 cell_y = (cell_slot / kPortraitSheetColumns) * kPortraitHeightPx;

    for (u32 y = 0u; y < kPortraitHeightPx; ++y) {
        const usize row_off = usize{cell_y + y} * page_stride_bytes;
        for (u32 x = 0u; x < kPortraitWidthPx; ++x) {
            const u32 px_x = cell_x + x;
            const usize byte_off = row_off + (px_x / 2u);
            if (byte_off >= page_4bpp.size()) continue;
            const u8 packed = std::to_integer<u8>(page_4bpp[byte_off]);
            const u8 nibble = (px_x & 1u) == 0u ? static_cast<u8>(packed & 0x0Fu) : static_cast<u8>(packed >> 4u);
            const u16 bgr555 = clut_bgr555[nibble];
            if (bgr555 == 0u) continue;
            const usize dst = (usize{y} * kPortraitWidthPx + x) * kRgbaBytes;
            out.rgba[dst + 0u] = byte{Expand5To8(bgr555)};
            out.rgba[dst + 1u] = byte{Expand5To8(static_cast<u16>(bgr555 >> kGreenShift))};
            out.rgba[dst + 2u] = byte{Expand5To8(static_cast<u16>(bgr555 >> kBlueShift))};
            out.rgba[dst + kRgbaAlphaOffset] = byte{kOpaqueAlpha};
        }
    }
    return out;
}

PortraitDrawSpec BuildPortraitDrawSpec(const PortraitExpressionState& expr, u32 tick) noexcept {
    PortraitDrawSpec spec{};
    const u32 actor_idx = std::min<u32>(static_cast<u32>(expr.actor), kPortraitActorCount - 1u);
    spec.art_index = std::to_underlying(UIArt::Portraits) + actor_idx;
    spec.mouth_open_ratio = VisemeOpenRatio(expr.viseme);
    spec.eye_close_ratio = (expr.blinking || expr.mood == FacialMood::Blink) ? 1.0f : 0.0f;
    spec.flip_horizontal = expr.flip_horizontal;

    switch (expr.mood) {
    case FacialMood::Angry:
        spec.tint = kAngryTint;
        spec.shake_x_px = ((tick & 2u) == 0u) ? kMoodAngryShakePx : -kMoodAngryShakePx;
        break;
    case FacialMood::Sad:
        spec.tint = kSadTint;
        break;
    case FacialMood::Happy:
        spec.tint = kHappyTint;
        spec.bounce_y_px = ((tick / kHappyBounceDivisor) & 1u) == 0u ? -kMoodHappyBouncePx : 0.0f;
        break;
    case FacialMood::Surprised:
        spec.tint = kSurprisedTint;
        spec.bounce_y_px = -kMoodHappyBouncePx;
        break;
    case FacialMood::Determined:
    case FacialMood::Blink:
    case FacialMood::Neutral:
    default:
        break;
    }
    return spec;
}

bool DrawDialoguePortrait(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, const ViewportCanvas& canvas,
                          const PortraitExpressionState& expr, f32 lx, f32 ly, f32 height_px, u32 tick, u32 layer) {
    if (height_px <= 0.0f) return false;
    const PortraitDrawSpec spec = BuildPortraitDrawSpec(expr, tick);
    if (spec.art_index >= art.size()) return false;
    const auto& img = art[spec.art_index];
    if (img.width == 0u || img.height == 0u || img.rgba.empty()) return false;

    const f32 width_px = height_px * static_cast<f32>(img.width) / static_cast<f32>(img.height);
    const f32 px = lx + spec.shake_x_px;
    const f32 py = ly + spec.bounce_y_px;
    const u32 tex = BindPortrait(frame, img);
    const f32 u0 = spec.flip_horizontal ? static_cast<f32>(img.width) : 0.0f;
    const f32 u1 = spec.flip_horizontal ? 0.0f : static_cast<f32>(img.width);
    const Vec2 a{canvas.X(px), canvas.Y(py)};
    const Vec2 b{canvas.X(px + width_px), canvas.Y(py + height_px)};
    const Vec2 c{b.x, a.y};
    const Vec2 d{a.x, b.y};
    const Vec2 uv0{u0, 0.0f};
    const Vec2 uv1{u1, static_cast<f32>(img.height)};
    const Vec2 u{uv1.x, uv0.y};
    const Vec2 v{uv0.x, uv1.y};
    frame.triangles.push_back({a, c, d, spec.tint, layer, tex, uv0, u, v, sim::BlendMode::Alpha});
    frame.triangles.push_back({c, b, d, spec.tint, layer, tex, u, uv1, v, sim::BlendMode::Alpha});

    if (spec.eye_close_ratio > 0.0f) {
        const f32 ex = px + width_px * kEyeBandLeftRatio;
        const f32 ey = py + height_px * kEyeBandYRatio;
        const f32 ew = width_px * kEyeBandWidthRatio;
        const f32 eh = height_px * kEyeBandHeightRatio * spec.eye_close_ratio;
        frame.quads.push_back({canvas.X(ex), canvas.Y(ey), canvas.W(ew), canvas.H(eh), kEyelidColor, 0.0f, layer + 1u,
                               sim::BlendMode::Alpha});
    }
    if (spec.mouth_open_ratio > 0.0f) {
        const f32 mx = px + width_px * kMouthBandLeftRatio;
        const f32 my = py + height_px * kMouthBandYRatio;
        const f32 mw = width_px * kMouthBandWidthRatio;
        const f32 mh = height_px * kMouthMaxHeightRatio * spec.mouth_open_ratio;
        frame.quads.push_back({canvas.X(mx), canvas.Y(my), canvas.W(mw), canvas.H(mh), kMouthColor, 0.0f, layer + 1u,
                               sim::BlendMode::Alpha});
    }
    return true;
}

} // namespace bof3::ui
