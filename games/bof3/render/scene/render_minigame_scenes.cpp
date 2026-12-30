#include <bof3/assets/schema/map_geometry.hpp>
#include <bof3/render/scene/world_map_render.hpp>
#include <bof3/render/ui/widgets_render.hpp>
#include <bof3/story/areas/area.hpp>
#include <bof3/systems/world/region_registry.hpp>

#include "host_internal.hpp"
#include "render_scratch.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace bof3::scene {

[[nodiscard]] u16 ResolveCampAreaId(u16 return_area_id) noexcept;
[[nodiscard]] u16 ResolveFishingAreaId(u32 spot_index) noexcept;
[[nodiscard]] u16 ResolveFairyVillageAreaId(field::CommuZone zone) noexcept;
[[nodiscard]] f32 SampleVisualTerrainHeight(const FieldMap& area, const RenderScratch& scratch, Vec2 pos) noexcept;

namespace {

constexpr usize kStackTextCap = 96u;
constexpr sdk::ColorRGBA kWhiteColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr sdk::ColorRGBA kWorldClearColor{0.10f, 0.14f, 0.22f, 1.0f};
constexpr sdk::ColorRGBA kFishingClearColor{0.06f, 0.14f, 0.24f, 1.0f};
constexpr sdk::ColorRGBA kVillageClearColor{0.10f, 0.16f, 0.12f, 1.0f};
constexpr Vec3 kFishingCamTarget{0.0f, 0.0f, 0.0f};
constexpr Vec3 kVillageCamTarget{12.0f, 0.0f, 12.0f};
constexpr Vec2 kCampClearingDefault{19.5f, 22.5f};
constexpr Vec2 kCampClearingAdult{36.5f, 44.5f};
constexpr Vec2 kCampClearingDesert{30.5f, 22.5f};
constexpr u16 kCampAreaDefaultId = 90u;
constexpr u16 kCampAreaAdultId = 187u;
constexpr u16 kCampAreaDesertId = 191u;
constexpr u16 kFishingFallbackAreaId = 30u;
constexpr u16 kFairyFallbackAreaId = 175u;
constexpr Vec2 kFishingDiscTarget{15.5f, 34.0f};
constexpr Vec2 kFairyDiscTarget{44.0f, 30.0f};
constexpr f32 kPercentScale = 100.0f;
constexpr ui::ChromeRect kCampDialogueRect{16.0f, 174.0f, 288.0f, 52.0f};
constexpr ui::ChromeRect kMinigameHudRect{16.0f, 14.0f, 288.0f, 28.0f};
constexpr f32 kHudTextPaddingX = 8.0f;
constexpr f32 kHudTextPaddingY = 8.0f;
constexpr f32 kHudTextHeightPx = 9.0f;
constexpr f32 kCompactHudFontPx = 7.5f;

constexpr u32 kBadgeTexSize = 16u;
constexpr usize kBadgeTexBytes = usize{kBadgeTexSize} * kBadgeTexSize * 4u;
constexpr u64 kWorldDotTexId = 0xB0F3'0004'0001ULL;
constexpr u64 kWorldPinFallbackTexId = 0xB0F3'0004'0002ULL;
constexpr u64 kWorldQuestionTexId = 0xB0F3'0004'0003ULL;
constexpr u64 kCampDollTexBaseId = 0xB0F3'0004'0010ULL;
constexpr u32 kCampDollVariantCount = 4u;
constexpr u64 kCampFireTexBaseId = 0xB0F3'0004'0020ULL;
constexpr u32 kCampFireFrameCount = 2u;
constexpr u64 kWorldWakeTexId = 0xB0F3'0004'0006ULL;
constexpr u64 kWorldCrestTexId = 0xB0F3'0004'0007ULL;
constexpr u64 kWorldShipTexId = 0xB0F3'0004'0008ULL;
constexpr u64 kWorldBlackShipTexId = 0xB0F3'0004'0009ULL;
constexpr u64 kWorldMarkerTexBaseId = 0xB0F3'0005'0000ULL;
constexpr u64 kWorldCaptionTexBaseId = 0xB0F3'0006'0000ULL;
constexpr u8 kWaterCellCodeMask = 0xF0u;
constexpr u8 kWaterCellCodeValue = 0x40u;
constexpr usize kWakeRingCapacity = 16u;
constexpr u64 kWakeLifetimeTicks = 48u;
constexpr f32 kWakeMinStepSq = 0.0625f;
constexpr i32 kSeaCrestRadiusX = 10;
constexpr i32 kSeaCrestRadiusZ = 8;

constexpr usize kWorldRouteDotsPerEdge = 4u;
constexpr f32 kWorldMaxRouteSpanSq = 1600.0f;
constexpr f32 kWorldRouteDotLift = 0.22f;
constexpr f32 kWorldPinLift = 0.15f;
constexpr f32 kWorldCaptionLift = 1.55f;
constexpr f32 kWorldCaptionLeaderClearance = 0.42f;
constexpr f32 kWorldCaptionNearLeaderSq = 5.0625f;
constexpr f32 kWorldLeaderSpriteTopHeight = 1.50f;
constexpr f32 kWorldAirLift = 1.6f;
constexpr f32 kWorldQuestionLift = 1.85f;
constexpr u32 kWorldLayerDot = 2u;
constexpr u32 kWorldLayerPin = 3u;
constexpr u32 kWorldLayerCaption = 4u;
constexpr u32 kWorldLayerLeader = 5u;
constexpr u32 kWorldLayerQuestion = 6u;
constexpr u32 kCampLayerDoll = 2u;
constexpr u32 kCampLayerFire = 3u;
constexpr u32 kCampLayerActor = 4u;

constexpr usize kFishingLureCount = 18u;
constexpr usize kFishingLureFrames = 4u;
constexpr usize kFishingAnglerFrames = 6u;
constexpr usize kFairyJobCount = 13u;

template <usize N = kStackTextCap> struct StackText {
    std::array<char, N> buf{};
    usize len = 0u;
    [[nodiscard]] StrView View() const noexcept { return StrView{buf.data(), len}; }
};

template <usize N = kStackTextCap, class... Args>
[[nodiscard]] StackText<N> FormatStack(std::format_string<Args...> fmt, Args&&... args) {
    StackText<N> out{};
    const auto res = std::format_to_n(out.buf.data(), static_cast<isize>(N - 1u), fmt, std::forward<Args>(args)...);
    out.len = static_cast<usize>(res.out - out.buf.data());
    out.buf[out.len] = '\0';
    return out;
}

[[nodiscard]] sdk::ColorRGBA SafeColor(Vec4 c) noexcept {
    if (c.r == 0.0f && c.g == 0.0f && c.b == 0.0f) return kWorldClearColor;
    return {c.r, c.g, c.b, 1.0f};
}

[[nodiscard]] bool HasRenderableDiscTerrain(const FieldMap* fm) noexcept {
    return fm != nullptr && fm->width > 0u && fm->height > 0u && !fm->grid.empty() && fm->atlas_width > 0u &&
           fm->atlas_height > 0u && !fm->atlas.empty();
}

void WriteRgbaPixel(std::array<byte, kBadgeTexBytes>& buf, u32 x, u32 y, u8 r, u8 g, u8 b, u8 a) noexcept {
    const usize idx = (usize{y} * kBadgeTexSize + x) * 4u;
    buf[idx + 0u] = static_cast<byte>(r);
    buf[idx + 1u] = static_cast<byte>(g);
    buf[idx + 2u] = static_cast<byte>(b);
    buf[idx + 3u] = static_cast<byte>(a);
}

[[nodiscard]] const std::array<byte, kBadgeTexBytes>& CircleDotPixels() noexcept {
    static const std::array<byte, kBadgeTexBytes> pixels = [] {
        std::array<byte, kBadgeTexBytes> buf{};
        for (u32 y = 0u; y < kBadgeTexSize; ++y) {
            for (u32 x = 0u; x < kBadgeTexSize; ++x) {
                const f32 dx = static_cast<f32>(x) - 7.5f;
                const f32 dy = static_cast<f32>(y) - 7.5f;
                const f32 r = std::sqrt(dx * dx + dy * dy);
                if (r <= 4.5f) {
                    WriteRgbaPixel(buf, x, y, 255u, 255u, 255u, 255u);
                } else if (r <= 6.2f) {
                    WriteRgbaPixel(buf, x, y, 42u, 36u, 28u, 235u);
                }
            }
        }
        return buf;
    }();
    return pixels;
}

[[nodiscard]] const std::array<byte, kBadgeTexBytes>& DiamondPinPixels() noexcept {
    static const std::array<byte, kBadgeTexBytes> pixels = [] {
        std::array<byte, kBadgeTexBytes> buf{};
        for (u32 y = 0u; y < kBadgeTexSize; ++y) {
            for (u32 x = 0u; x < kBadgeTexSize; ++x) {
                const f32 ax = std::abs(static_cast<f32>(x) - 7.5f);
                const f32 ay = std::abs(static_cast<f32>(y) - 7.5f);
                const f32 d = ax + ay;
                if (d <= 5.2f) {
                    const u8 shade = static_cast<u8>(std::clamp(255.0f - d * 12.0f, 185.0f, 255.0f));
                    WriteRgbaPixel(buf, x, y, shade, shade, shade, 255u);
                } else if (d <= 6.8f) {
                    WriteRgbaPixel(buf, x, y, 28u, 24u, 32u, 255u);
                }
            }
        }
        return buf;
    }();
    return pixels;
}

[[nodiscard]] const std::array<byte, kBadgeTexBytes>& QuestionBadgePixels() noexcept {
    static const std::array<byte, kBadgeTexBytes> pixels = [] {
        std::array<byte, kBadgeTexBytes> buf{};
        for (u32 y = 0u; y < kBadgeTexSize; ++y) {
            for (u32 x = 0u; x < kBadgeTexSize; ++x) {
                const f32 dx = static_cast<f32>(x) - 7.5f;
                const f32 dy = static_cast<f32>(y) - 7.5f;
                const f32 r = std::sqrt(dx * dx + dy * dy);
                if (r <= 6.2f) {
                    WriteRgbaPixel(buf, x, y, 48u, 34u, 14u, 240u);
                } else if (r <= 7.2f) {
                    WriteRgbaPixel(buf, x, y, 255u, 240u, 160u, 255u);
                }
            }
        }
        // Crisp '?' pixel mask centered in the 16x16 medallion.
        constexpr std::array<std::pair<u32, u32>, 17u> kQuestionGlyphPixels{{
            {6u, 3u},
            {7u, 3u},
            {8u, 3u},
            {9u, 3u},
            {5u, 4u},
            {10u, 4u},
            {10u, 5u},
            {9u, 6u},
            {8u, 7u},
            {7u, 8u},
            {7u, 9u},
            {7u, 11u},
            {8u, 11u},
            {7u, 12u},
            {8u, 12u},
            {6u, 4u},
            {9u, 5u},
        }};
        for (const auto& [px, py] : kQuestionGlyphPixels) {
            WriteRgbaPixel(buf, px, py, 255u, 252u, 220u, 255u);
        }
        return buf;
    }();
    return pixels;
}

[[nodiscard]] const std::array<byte, kBadgeTexBytes>& MasterDollPixels(u32 variant) noexcept {
    struct DollPalette {
        u8 robe_r, robe_g, robe_b;
        u8 trim_r, trim_g, trim_b;
        u8 hat_r, hat_g, hat_b;
    };
    constexpr std::array<DollPalette, kCampDollVariantCount> kPalettes{{
        {178u, 52u, 56u, 242u, 206u, 102u, 132u, 36u, 42u},  // Crimson mage
        {56u, 96u, 184u, 214u, 232u, 255u, 42u, 68u, 138u},  // Sapphire sage
        {54u, 136u, 76u, 232u, 204u, 120u, 38u, 98u, 52u},   // Emerald ranger
        {148u, 114u, 68u, 248u, 224u, 128u, 112u, 82u, 46u}, // Gilded knight
    }};
    const auto build = [&](u32 idx) {
        const auto& pal = kPalettes[idx % kCampDollVariantCount];
        std::array<byte, kBadgeTexBytes> buf{};
        for (u32 y = 0u; y < kBadgeTexSize; ++y) {
            for (u32 x = 0u; x < kBadgeTexSize; ++x) {
                const f32 dx = static_cast<f32>(x) - 7.5f;
                const f32 adx = std::abs(dx);
                const bool crest = (y >= 1u && y <= 3u && adx <= (y == 1u ? 1.6f : 2.8f));
                const bool head = (y >= 4u && y <= 6u && adx <= 2.6f);
                const bool robe = (y >= 7u && y <= 12u && adx <= (2.8f + static_cast<f32>(y - 7u) * 0.25f));
                const bool plinth = (y >= 13u && y <= 15u && adx <= 4.6f);
                if (!crest && !head && !robe && !plinth) continue;

                const bool outer_rim =
                    (y == 1u || y == 15u || (crest && adx >= 2.0f) || (head && adx >= 2.0f) ||
                     (robe && adx >= (2.0f + static_cast<f32>(y - 7u) * 0.25f)) || (plinth && adx >= 3.8f));
                if (outer_rim) {
                    WriteRgbaPixel(buf, x, y, 36u, 24u, 18u, 255u);
                } else if (plinth) {
                    const bool top_lip = (y == 13u);
                    WriteRgbaPixel(buf, x, y, top_lip ? 148u : 104u, top_lip ? 102u : 68u, top_lip ? 62u : 40u, 255u);
                } else if (crest) {
                    const bool band = (y == 3u);
                    WriteRgbaPixel(buf, x, y, band ? pal.trim_r : pal.hat_r, band ? pal.trim_g : pal.hat_g,
                                   band ? pal.trim_b : pal.hat_b, 255u);
                } else if (head) {
                    const bool eye = (y == 5u && (x == 6u || x == 9u));
                    if (eye) {
                        WriteRgbaPixel(buf, x, y, 42u, 28u, 22u, 255u);
                    } else {
                        WriteRgbaPixel(buf, x, y, 244u, 214u, 182u, 255u);
                    }
                } else {
                    const bool sash = (adx <= 0.8f || y == 9u);
                    const bool lit = (dx < 0.0f);
                    if (sash) {
                        WriteRgbaPixel(buf, x, y, pal.trim_r, pal.trim_g, pal.trim_b, 255u);
                    } else {
                        const u8 r = lit ? static_cast<u8>(std::min<u32>(255u, u32{pal.robe_r} + 24u)) : pal.robe_r;
                        const u8 g = lit ? static_cast<u8>(std::min<u32>(255u, u32{pal.robe_g} + 24u)) : pal.robe_g;
                        const u8 b = lit ? static_cast<u8>(std::min<u32>(255u, u32{pal.robe_b} + 24u)) : pal.robe_b;
                        WriteRgbaPixel(buf, x, y, r, g, b, 255u);
                    }
                }
            }
        }
        return buf;
    };
    static const std::array<std::array<byte, kBadgeTexBytes>, kCampDollVariantCount> kVariants{build(0u), build(1u),
                                                                                               build(2u), build(3u)};
    return kVariants[variant % kCampDollVariantCount];
}

[[nodiscard]] const std::array<byte, kBadgeTexBytes>& CampFirePixels(u32 frame) noexcept {
    const auto build = [](u32 f) {
        std::array<byte, kBadgeTexBytes> buf{};
        const f32 lean = (f == 0u) ? -0.65f : 0.65f;
        for (u32 y = 1u; y < kBadgeTexSize; ++y) {
            const f32 ny = static_cast<f32>(y) / 15.0f; // 0 = tip, 1 = wood base
            const f32 half_w = std::max(0.0f, std::sin(ny * 3.14159f) * 5.6f * (0.45f + 0.55f * ny));
            const f32 sway = lean * (1.0f - ny) * (1.0f - ny) * 2.4f;
            for (u32 x = 0u; x < kBadgeTexSize; ++x) {
                const f32 dx = (static_cast<f32>(x) - (7.5f + sway));
                const f32 adx = std::abs(dx);
                if (half_w <= 0.1f || adx > half_w) continue;
                const f32 norm_x = adx / half_w;
                const f32 heat = std::clamp((1.0f - norm_x * 0.85f) * (0.35f + 0.75f * ny), 0.0f, 1.0f);
                if (heat > 0.74f && y >= 8u && y <= 14u) {
                    WriteRgbaPixel(buf, x, y, 255u, 252u, 205u, 250u);
                } else if (heat > 0.48f) {
                    WriteRgbaPixel(buf, x, y, 255u, 198u, 64u, 235u);
                } else if (heat > 0.24f) {
                    WriteRgbaPixel(buf, x, y, 242u, 108u, 26u, 210u);
                } else {
                    WriteRgbaPixel(buf, x, y, 196u, 48u, 18u, 145u);
                }
            }
        }
        // Rising ember sparks near flame tips.
        WriteRgbaPixel(buf, f == 0u ? 6u : 9u, 1u, 255u, 224u, 118u, 220u);
        WriteRgbaPixel(buf, f == 0u ? 10u : 5u, 3u, 255u, 168u, 62u, 190u);
        return buf;
    };
    static const std::array<std::array<byte, kBadgeTexBytes>, kCampFireFrameCount> kFrames{build(0u), build(1u)};
    return kFrames[frame % kCampFireFrameCount];
}

[[nodiscard]] Vec2 CampFirePitOrigin(u16 camp_area_id, Vec2 clearing) noexcept {
    if (camp_area_id == kCampAreaAdultId) return {clearing.x, clearing.y + 2.0f};
    if (camp_area_id == kCampAreaDesertId) return {clearing.x + 1.0f, clearing.y + 3.0f};
    // Exact retail campfire wood pit center in area090/053/153/154 (cells x=19..21, z=25..27).
    return {20.5f, 26.5f};
}

[[nodiscard]] Vec2 CampMasterDollGroundXZ(Vec2 clearing, u32 slot_index) noexcept {
    constexpr u32 kBackRowCount = 9u;
    if (slot_index < kBackRowCount) {
        const f32 col = static_cast<f32>(slot_index) - 4.0f;
        return {clearing.x + 3.8f + col * 0.44f, clearing.y + 1.4f + col * 0.16f};
    }
    const f32 col = static_cast<f32>(slot_index - kBackRowCount) - 3.5f;
    return {clearing.x + 4.1f + col * 0.44f, clearing.y + 2.7f + col * 0.16f};
}

[[nodiscard]] const std::array<byte, kBadgeTexBytes>& SeaWakePixels() noexcept {
    static const std::array<byte, kBadgeTexBytes> pixels = [] {
        std::array<byte, kBadgeTexBytes> buf{};
        for (u32 y = 0u; y < kBadgeTexSize; ++y) {
            for (u32 x = 0u; x < kBadgeTexSize; ++x) {
                const f32 dx = (static_cast<f32>(x) - 7.5f) / 7.0f;
                const f32 dy = (static_cast<f32>(y) - 7.5f) / 7.0f;
                const f32 r = std::sqrt(dx * dx + dy * dy);
                if (r >= 0.45f && r <= 0.96f) {
                    const f32 ring = 1.0f - std::abs(r - 0.70f) / 0.28f;
                    const auto a = static_cast<u8>(std::clamp(ring * 215.0f, 0.0f, 255.0f));
                    WriteRgbaPixel(buf, x, y, 224u, 246u, 255u, a);
                }
            }
        }
        return buf;
    }();
    return pixels;
}

[[nodiscard]] const std::array<byte, kBadgeTexBytes>& SeaCrestPixels() noexcept {
    static const std::array<byte, kBadgeTexBytes> pixels = [] {
        std::array<byte, kBadgeTexBytes> buf{};
        for (u32 y = 6u; y <= 9u; ++y) {
            for (u32 x = 2u; x <= 13u; ++x) {
                const f32 nx = std::abs(static_cast<f32>(x) - 7.5f) / 6.0f;
                const f32 ny = std::abs(static_cast<f32>(y) - 7.5f) / 2.2f;
                const f32 d = nx * nx + ny * ny;
                if (d < 1.0f) {
                    const auto a = static_cast<u8>(std::clamp((1.0f - d) * 190.0f, 0.0f, 255.0f));
                    WriteRgbaPixel(buf, x, y, 215u, 242u, 255u, a);
                }
            }
        }
        return buf;
    }();
    return pixels;
}

[[nodiscard]] const std::array<byte, kBadgeTexBytes>& BoatHullPixels(bool black_ship) noexcept {
    const auto build = [](bool is_black) {
        std::array<byte, kBadgeTexBytes> buf{};
        const u8 hull_r = is_black ? 58u : 152u;
        const u8 hull_g = is_black ? 62u : 98u;
        const u8 hull_b = is_black ? 76u : 56u;
        const u8 sail_r = is_black ? 186u : 246u;
        const u8 sail_g = is_black ? 196u : 240u;
        const u8 sail_b = is_black ? 214u : 224u;
        for (u32 y = 2u; y <= 9u; ++y) {
            for (u32 x = 7u; x <= 12u; ++x) {
                const f32 width = static_cast<f32>(y - 1u) * 0.72f;
                if (static_cast<f32>(x - 7u) <= width) {
                    WriteRgbaPixel(buf, x, y, sail_r, sail_g, sail_b, 255u);
                }
            }
            WriteRgbaPixel(buf, 6u, y, 88u, 62u, 38u, 255u);
        }
        for (u32 y = 10u; y <= 14u; ++y) {
            const u32 inset = (y - 10u) / 2u;
            for (u32 x = 2u + inset; x <= 13u - inset; ++x) {
                const bool rim = (y == 10u || y == 14u || x == 2u + inset || x == 13u - inset);
                WriteRgbaPixel(buf, x, y, rim ? 34u : hull_r, rim ? 28u : hull_g, rim ? 30u : hull_b, 255u);
            }
        }
        return buf;
    };
    static const std::array<byte, kBadgeTexBytes> kNormalShip = build(false);
    static const std::array<byte, kBadgeTexBytes> kBlackShip = build(true);
    return black_ship ? kBlackShip : kNormalShip;
}

[[nodiscard]] sdk::SpriteDraw MakeWorldBillboard(Vec3 pos, sdk::Float2 size, sdk::ColorRGBA tint, u64 tex_id, u32 layer,
                                                 u8 blend = sdk::kBlendAlpha, bool depth_test = true) noexcept {
    return sdk::SpriteDraw{
        .position = {pos.x, pos.y, pos.z},
        .size = size,
        .pivot = {0.5f, 1.0f},
        .uv_min = {0.0f, 0.0f},
        .uv_max = {1.0f, 1.0f},
        .color = tint,
        .texture_id = tex_id,
        .brightmap_id = 0u,
        .layer = layer,
        .blend = blend,
        .world_space = true,
        .mirror = false,
        .depth_test = depth_test,
        .depth_write = false,
        .flash = false,
    };
}

[[nodiscard]] sdk::DrawMeta MakeSceneActorMeta(u64 draw_id, f32 support_y, bool grounded = true) noexcept {
    sdk::DrawMeta meta{};
    meta.struct_size = static_cast<u32>(sizeof(sdk::DrawMeta));
    meta.draw_id = draw_id;
    meta.render_class = static_cast<u8>(ENGINE_RENDER_CLASS_ACTOR);
    meta.flags = static_cast<u8>(ENGINE_DRAW_META_FLAG_NO_BLOOM | (grounded ? ENGINE_DRAW_META_FLAG_GROUNDED : 0u));
    meta.support_y = std::isfinite(support_y) ? support_y : 0.0f;
    return meta;
}

[[nodiscard]] sdk::DrawMeta MakeSceneEffectMeta(u64 draw_id, f32 support_y = 0.0f) noexcept {
    sdk::DrawMeta meta{};
    meta.struct_size = static_cast<u32>(sizeof(sdk::DrawMeta));
    meta.draw_id = draw_id;
    meta.render_class = static_cast<u8>(ENGINE_RENDER_CLASS_EFFECT);
    meta.flags = static_cast<u8>(ENGINE_DRAW_META_FLAG_NO_BLOOM);
    meta.support_y = std::isfinite(support_y) ? support_y : 0.0f;
    return meta;
}

struct WorldWakeSample {
    Vec3 world_pos{0.0f};
    u64 spawn_tick = 0u;
    bool valid = false;
};

struct WorldWakeHistory {
    u16 area_id = 0u;
    Vec2 last_recorded_xz{0.0f, 0.0f};
    bool has_last = false;
    usize cursor = 0u;
    std::array<WorldWakeSample, kWakeRingCapacity> samples{};
};

void EmitWorldOceanAndBoatWake(const sdk::HostServiceTable* services, const FieldMap& fm, u16 world_area_id,
                               const world::WorldMapController& ctrl, u64 tick_count, RenderScratch& scratch) {
    const world::WorldVehicle vehicle = ctrl.Vehicle();
    const bool sailing = (vehicle == world::WorldVehicle::Ship || vehicle == world::WorldVehicle::BlackShip);
    const Vec3 leader_pos = ctrl.LeaderPosition();

    UploadRawCached(services, scratch.uploaded_stamps, kWorldCrestTexId, kBadgeTexSize, kBadgeTexSize, SeaCrestPixels(),
                    1u);

    // World-anchored sea-current foam crests locked to integer world water cells so ocean motion
    // tracks world coordinates cleanly as the camera or boat moves across the sea.
    bool emitted_crest = false;
    if (!fm.cell_codes.empty() && fm.width > 0u && fm.height > 0u) {
        const i32 base_x = ::core::math::FloorI32(leader_pos.x);
        const i32 base_z = ::core::math::FloorI32(leader_pos.z);
        const f32 time_s = static_cast<f32>(tick_count) * (1.0f / 30.0f);
        for (i32 dz = -kSeaCrestRadiusZ; dz <= kSeaCrestRadiusZ; ++dz) {
            const i32 cz = base_z + dz;
            if (cz < 0 || !std::cmp_less(cz, fm.height)) continue;
            for (i32 dx = -kSeaCrestRadiusX; dx <= kSeaCrestRadiusX; ++dx) {
                const i32 cx = base_x + dx;
                if (cx < 0 || !std::cmp_less(cx, fm.width)) continue;
                const u32 h = (static_cast<u32>(cx) * 73856093u) ^ (static_cast<u32>(cz) * 19349663u);
                if ((h & 7u) != 0u) continue;
                const usize idx = static_cast<usize>(cz) * fm.width + static_cast<usize>(cx);
                if (idx >= fm.cell_codes.size() || (fm.cell_codes[idx] & kWaterCellCodeMask) != kWaterCellCodeValue) {
                    continue;
                }
                const f32 phase = static_cast<f32>((h >> 3u) & 63u) * 0.1f + time_s * 0.85f;
                const f32 crest_alpha = 0.25f + 0.35f * (0.5f + 0.5f * std::sin(phase));
                const f32 drift_x = std::fmod(time_s * 0.32f + static_cast<f32>((h >> 9u) & 31u) * 0.03125f, 1.0f);
                const f32 wx = static_cast<f32>(cx) + drift_x;
                const f32 wz = static_cast<f32>(cz) + 0.5f + 0.18f * std::cos(phase * 0.7f);
                const f32 wy = ctrl.SampleFieldHeight({wx, wz}) + 0.07f;
                scratch.sprites.push_back(MakeWorldBillboard(
                    {wx, wy, wz}, {0.58f, 0.22f}, {0.85f, 0.96f, 1.0f, crest_alpha}, kWorldCrestTexId, kWorldLayerDot));
                emitted_crest = true;
            }
        }
    }
    if (emitted_crest) scratch.draw_meta.push_back(MakeSceneEffectMeta(kWorldCrestTexId));

    static thread_local WorldWakeHistory wake{};
    if (wake.area_id != world_area_id) {
        wake = {};
        wake.area_id = world_area_id;
    }
    if (!sailing) {
        wake.has_last = false;
        return;
    }

    UploadRawCached(services, scratch.uploaded_stamps, kWorldWakeTexId, kBadgeTexSize, kBadgeTexSize, SeaWakePixels(),
                    1u);
    const bool is_black_ship = vehicle == world::WorldVehicle::BlackShip;
    const u64 ship_tex = is_black_ship ? kWorldBlackShipTexId : kWorldShipTexId;
    UploadRawCached(services, scratch.uploaded_stamps, ship_tex, kBadgeTexSize, kBadgeTexSize,
                    BoatHullPixels(is_black_ship), 1u);

    const Vec2 cur_xz{leader_pos.x, leader_pos.z};
    const f32 mdx = cur_xz.x - wake.last_recorded_xz.x;
    const f32 mdz = cur_xz.y - wake.last_recorded_xz.y;
    if (!wake.has_last || (mdx * mdx + mdz * mdz) >= kWakeMinStepSq) {
        const f32 wy = ctrl.SampleFieldHeight(cur_xz) + 0.08f;
        wake.samples[wake.cursor] = WorldWakeSample{Vec3{cur_xz.x, wy, cur_xz.y}, tick_count, true};
        wake.cursor = (wake.cursor + 1u) % kWakeRingCapacity;
        wake.last_recorded_xz = cur_xz;
        wake.has_last = true;
    }

    bool emitted_wake = false;
    for (const auto& s : wake.samples) {
        if (!s.valid || tick_count < s.spawn_tick) continue;
        const u64 age = tick_count - s.spawn_tick;
        if (age >= kWakeLifetimeTicks) continue;
        const f32 life = static_cast<f32>(age) / static_cast<f32>(kWakeLifetimeTicks);
        const f32 scale = 0.55f + life * 1.05f;
        const f32 alpha = (1.0f - life) * 0.78f;
        scratch.sprites.push_back(MakeWorldBillboard(s.world_pos, {scale, scale * 0.65f}, {0.88f, 0.97f, 1.0f, alpha},
                                                     kWorldWakeTexId, kWorldLayerDot));
        emitted_wake = true;
    }
    if (emitted_wake) scratch.draw_meta.push_back(MakeSceneEffectMeta(kWorldWakeTexId));

    const f32 bob_y = 0.06f * std::sin(static_cast<f32>(tick_count) * 0.14f);
    const f32 water_y = ctrl.SampleFieldHeight(cur_xz);
    scratch.sprites.push_back(MakeWorldBillboard({cur_xz.x, water_y + 0.04f + bob_y, cur_xz.y}, {1.25f, 1.15f},
                                                 kWhiteColor, ship_tex, kWorldLayerCaption));
    scratch.draw_meta.push_back(MakeSceneActorMeta(ship_tex, water_y, true));
}

[[nodiscard]] Vec2 CampClearingOrigin(u16 camp_area_id) noexcept {
    if (camp_area_id == kCampAreaAdultId) return kCampClearingAdult;
    if (camp_area_id == kCampAreaDesertId) return kCampClearingDesert;
    return kCampClearingDefault;
}

[[nodiscard]] usize UploadPartyMemberSprite(const sdk::HostServiceTable* services, const GameContent* content,
                                            RenderScratch& scratch, usize base_slot, u64 tick_count, bool animate_walk,
                                            u64& out_tex_id) {
    if (content == nullptr || content->sprites.empty()) {
        out_tex_id = kSpriteTexBaseId + base_slot;
        return base_slot;
    }
    constexpr std::array<usize, 4u> kWalkOffsets{0u, kFieldSpriteStride, 0u, 2u * kFieldSpriteStride};
    const usize safe_base = base_slot < content->sprites.size() ? base_slot : (base_slot % content->sprites.size());
    usize sprite_idx = safe_base;
    if (animate_walk && content->sprites.size() > 2u * kFieldSpriteStride + safe_base) {
        sprite_idx = safe_base + kWalkOffsets[(tick_count / 8u) & 3u];
    }
    out_tex_id = kSpriteTexBaseId + sprite_idx;
    UploadEnemyImageCached(services, scratch.uploaded_stamps, out_tex_id, content->sprites[sprite_idx]);
    return sprite_idx;
}

[[nodiscard]] StrView FishingPhaseLabel(field::FishingPhase phase) noexcept {
    switch (phase) {
    case field::FishingPhase::SpotSelect:
        return "Spot";
    case field::FishingPhase::TackleSelect:
        return "Tackle";
    case field::FishingPhase::CastRadar:
        return "Cast";
    case field::FishingPhase::UnderwaterWait:
        return "Wait";
    case field::FishingPhase::HookedReel:
        return "Reel";
    case field::FishingPhase::CatchCard:
        return "Catch";
    case field::FishingPhase::ManilloShop:
        return "Manillo";
    }
    return "Fishing";
}

[[nodiscard]] StrView CommuZoneLabel(field::CommuZone zone) noexcept {
    switch (zone) {
    case field::CommuZone::VillageHub:
        return "Hub";
    case field::CommuZone::VillageMenus:
        return "Shops";
    case field::CommuZone::CasinoAndArts:
        return "Casino";
    case field::CommuZone::CopyAndExplore:
        return "Explore";
    case field::CommuZone::ScholarAndGift:
        return "Scholar";
    case field::CommuZone::ExpansionPlaza:
        return "Plaza";
    }
    return "Village";
}

} // namespace

void SceneHost::RenderCampScene(const sdk::HostServiceTable* services, const CampSceneState& camp) const {
    auto& scratch = m_render_subhost->scratch;
    CharacterId leader = m_roster.leader;
    if (!leader.Valid() && !m_roster.active_members.empty()) leader = m_roster.active_members.front();
    const usize leader_slot = ResolvePartySpriteSlot(m_roster, leader);
    u64 leader_tex = kSpriteTexBaseId + leader_slot;
    const usize leader_sprite_idx =
        UploadPartyMemberSprite(services, m_content, scratch, leader_slot, m_tick_count, false, leader_tex);

    const u16 camp_area_id = ResolveCampAreaId(camp.return_area_id);
    const FieldMap* camp_area = m_area_cache.Find(camp_area_id);
    if (camp_area == nullptr && camp_area_id != kCampAreaDefaultId) {
        camp_area = m_area_cache.Find(kCampAreaDefaultId);
    }

    if (HasRenderableDiscTerrain(camp_area)) {
        const Vec2 clearing = CampClearingOrigin(camp_area_id);
        const Vec2 cam_xz{clearing.x + 0.6f, clearing.y + 1.2f};
        const f32 center_y =
            SampleTerrainHeight(camp_area->width, camp_area->height, camp_area->corner_heights, cam_xz);
        field::FieldCamera cam{};
        cam.SnapCut(Vec3{cam_xz.x, center_y + 0.45f, cam_xz.y});
        RenderFieldAreaGeometry(services, *camp_area, camp_area_id, cam, nullptr, true);
        scratch.chrome.clear_color = ClampSafeColor(camp_area->clear_color);

        // Apply warm flickering campfire illumination on top of the disc-backed camp terrain & trees.
        if (sdk::SupportsRender(services) && services->render->set_environment != nullptr) {
            const f32 flicker = 0.92f + 0.08f * std::sin(static_cast<f32>(m_tick_count) * 0.14f);
            sdk::SceneEnvironment env{
                sdk::ColorRGBA{0.07f, 0.08f, 0.12f, 1.0f},
                sdk::ColorRGBA{0.62f, 0.56f, 0.48f, 1.0f},
                {0.25f, 0.85f, 0.45f},
                sdk::ColorRGBA{1.0f, 0.84f * flicker, 0.64f, 0.85f},
                0u,
                0.0f,
                0.0f,
                sdk::kTonemapOriginal,
                false,
                1u,
                false,
            };
            env.presentation_phase = 1u;
            (void)services->render->set_environment(services->host, &env);
        }

        for (u32 v = 0u; v < kCampDollVariantCount; ++v) {
            UploadRawCached(services, scratch.uploaded_stamps, kCampDollTexBaseId + v, kBadgeTexSize, kBadgeTexSize,
                            MasterDollPixels(v), 1u);
        }
        const u32 fire_frame = static_cast<u32>((m_tick_count / 6u) % kCampFireFrameCount);
        const u64 fire_tex = kCampFireTexBaseId + fire_frame;
        UploadRawCached(services, scratch.uploaded_stamps, fire_tex, kBadgeTexSize, kBadgeTexSize,
                        CampFirePixels(fire_frame), 1u);

        const auto to_camp_world = [&](Vec3 local) noexcept -> Vec3 {
            const Vec2 xz{clearing.x + local.x, clearing.y + local.z};
            const f32 y = SampleVisualTerrainHeight(*camp_area, scratch, xz);
            return Vec3{xz.x, y + local.y, xz.y};
        };

        // Seat the flickering campfire flame directly onto the disc campfire wood pit.
        const Vec2 fire_xz = CampFirePitOrigin(camp_area_id, clearing);
        const f32 fire_y = SampleVisualTerrainHeight(*camp_area, scratch, fire_xz);
        const f32 fire_pulse = 0.94f + 0.12f * std::sin(static_cast<f32>(m_tick_count) * 0.22f);
        scratch.sprites.push_back(
            MakeWorldBillboard({fire_xz.x, fire_y, fire_xz.y}, {1.15f * fire_pulse, 1.35f * fire_pulse},
                               {1.0f, 0.96f, 0.86f, 0.96f}, fire_tex, kCampLayerFire, sdk::kBlendAlpha, true));
        scratch.sprites.push_back(
            MakeWorldBillboard({fire_xz.x, fire_y + 0.05f, fire_xz.y}, {1.45f * fire_pulse, 1.20f * fire_pulse},
                               {1.0f, 0.72f, 0.32f, 0.42f}, fire_tex, kCampLayerFire, sdk::kBlendAdditive, true));
        scratch.draw_meta.push_back(MakeSceneEffectMeta(fire_tex, fire_y));

        const sim::RenderImage* leader_img = (m_content != nullptr && leader_sprite_idx < m_content->sprites.size())
                                                 ? &m_content->sprites[leader_sprite_idx]
                                                 : nullptr;
        const Vec3 leader_world = to_camp_world(camp.scene.LeaderPosition());
        scratch.sprites.push_back(MakeWorldBillboard(leader_world, ComputeSpriteWorldSize(leader_img, 0.95f, 1.50f),
                                                     kWhiteColor, leader_tex, kCampLayerActor));
        scratch.draw_meta.push_back(MakeSceneActorMeta(leader_tex, leader_world.y, true));

        const auto dolls = camp.scene.MasterDolls();
        std::array<bool, kCampDollVariantCount> emitted_doll_meta{};
        for (const menu::CampStation& st : camp.scene.Stations()) {
            if (st.kind == menu::CampStationKind::Companion) {
                const usize comp_slot = ResolvePartySpriteSlot(m_roster, st.companion);
                u64 comp_tex = leader_tex;
                const usize comp_idx =
                    UploadPartyMemberSprite(services, m_content, scratch, comp_slot, m_tick_count, false, comp_tex);
                const sim::RenderImage* comp_img = (m_content != nullptr && comp_idx < m_content->sprites.size())
                                                       ? &m_content->sprites[comp_idx]
                                                       : nullptr;
                const Vec3 comp_world = to_camp_world(st.position);
                scratch.sprites.push_back(MakeWorldBillboard(comp_world, ComputeSpriteWorldSize(comp_img, 0.90f, 1.45f),
                                                             {0.96f, 0.95f, 0.92f, 1.0f}, comp_tex, kCampLayerActor));
                scratch.draw_meta.push_back(MakeSceneActorMeta(comp_tex, comp_world.y, true));
            } else if (st.kind == menu::CampStationKind::MasterDoll) {
                const bool apprenticed = st.slot_index < dolls.size() && dolls[st.slot_index].apprenticed;
                const u32 variant = st.master_id % kCampDollVariantCount;
                const u64 doll_tex = kCampDollTexBaseId + variant;
                const sdk::ColorRGBA doll_tint = apprenticed ? sdk::ColorRGBA{1.0f, 0.98f, 0.78f, 1.0f} : kWhiteColor;
                const Vec2 doll_xz = CampMasterDollGroundXZ(clearing, st.slot_index);
                const f32 doll_y = SampleVisualTerrainHeight(*camp_area, scratch, doll_xz);
                scratch.sprites.push_back(MakeWorldBillboard({doll_xz.x, doll_y, doll_xz.y}, {0.52f, 0.72f}, doll_tint,
                                                             doll_tex, kCampLayerDoll));
                if (!emitted_doll_meta[variant]) {
                    scratch.draw_meta.push_back(MakeSceneActorMeta(doll_tex, doll_y, true));
                    emitted_doll_meta[variant] = true;
                }
            }
        }
    } else {
        camp.scene.BuildRenderBatch(scratch.camp_batch, leader_tex);
        if (sdk::SupportsRender(services)) {
            if (services->render->set_camera != nullptr) {
                (void)services->render->set_camera(services->host, &scratch.camp_batch.camera);
            }
            if (services->render->set_environment != nullptr) {
                (void)services->render->set_environment(services->host, &scratch.camp_batch.environment);
            }
            if (!scratch.camp_batch.vertices.empty() && services->render->draw_meshes != nullptr) {
                const sdk::MeshDraw mesh{scratch.camp_batch.vertices.data(),
                                         scratch.camp_batch.vertices.size(),
                                         scratch.camp_batch.indices.data(),
                                         scratch.camp_batch.indices.size(),
                                         0u,
                                         0u,
                                         1u,
                                         sdk::kBlendAlpha,
                                         true,
                                         true,
                                         false,
                                         false};
                (void)services->render->draw_meshes(services->host, &mesh, 1u);
            }
            scratch.sprites.assign(scratch.camp_batch.sprites.begin(), scratch.camp_batch.sprites.end());
        }
    }

    if (ui::ShouldRenderNativeUiScreen(1u << 3u)) {
        scratch.ui_batch.Clear();
        const auto canvas = ui::UICanvas::MakeCanvas(m_viewport_w, m_viewport_h);
        if (!camp.scene.ActiveDialogue().empty()) {
            m_render_subhost->ui_presenter.DrawWindow(scratch.ui_batch, ActiveWindowSkin(), canvas, kCampDialogueRect,
                                                      ui::kDefaultWindowLayer);
            (void)m_render_subhost->ui_presenter.DrawText(
                scratch.ui_batch, canvas, kCampDialogueRect.x + kHudTextPaddingX,
                kCampDialogueRect.y + kHudTextPaddingY, kHudTextHeightPx, camp.scene.ActiveDialogue(), kWhiteColor,
                ui::kDefaultTextLayer, m_viewport_w, m_viewport_h);
        } else {
            const auto camp_bar = FormatStack("Camp  Masters:{}", camp.scene.MasterDolls().size());
            m_render_subhost->ui_presenter.DrawWindow(scratch.ui_batch, ActiveWindowSkin(), canvas, kMinigameHudRect,
                                                      ui::kDefaultWindowLayer);
            (void)m_render_subhost->ui_presenter.DrawText(
                scratch.ui_batch, canvas, kMinigameHudRect.x + kHudTextPaddingX, kMinigameHudRect.y + kHudTextPaddingY,
                kCompactHudFontPx, camp_bar.View(), kWhiteColor, ui::kDefaultTextLayer, m_viewport_w, m_viewport_h);
            constexpr std::array<ui::RetailUiPresenter::FooterHint, 2u> kCampHints{
                {{"[X]", "Interact"}, {"[O]", "Leave Camp"}}};
            m_render_subhost->ui_presenter.DrawFooterHints(scratch.ui_batch, ActiveWindowSkin(), canvas, kCampHints,
                                                           ui::kDefaultWindowLayer + 2u, m_viewport_w, m_viewport_h);
        }
        MergeUiBatch(scratch.ui_batch, scratch);
    }
    Submit2DAndSprites(services, scratch, m_fade);
}

void SceneHost::RenderWorldMapScene(const sdk::HostServiceTable* services, const WorldMapScene& wm) const {
    auto& scratch = m_render_subhost->scratch;
    const FieldMap* fm = wm.controller.ActiveFieldMap();
    const Vec3 leader_pos = wm.controller.LeaderPosition();

    if (HasRenderableDiscTerrain(fm)) {
        field::FieldCamera cam{};
        cam.SnapCut(leader_pos);
        RenderFieldAreaGeometry(services, *fm, wm.world_area_id, cam, nullptr, true);
        scratch.chrome.clear_color = ClampSafeColor(fm->clear_color);

        UploadRawCached(services, scratch.uploaded_stamps, kWorldDotTexId, kBadgeTexSize, kBadgeTexSize,
                        CircleDotPixels(), 1u);
        UploadRawCached(services, scratch.uploaded_stamps, kWorldPinFallbackTexId, kBadgeTexSize, kBadgeTexSize,
                        DiamondPinPixels(), 1u);
        UploadRawCached(services, scratch.uploaded_stamps, kWorldQuestionTexId, kBadgeTexSize, kBadgeTexSize,
                        QuestionBadgePixels(), 1u);

        const WorldMapContent::Region* region = nullptr;
        u64 region_marker_tex = kWorldPinFallbackTexId;
        const sim::RenderImage* region_marker_img = nullptr;
        if (m_content != nullptr) {
            for (const auto& reg : m_content->world_map.regions) {
                if (reg.area == wm.world_area_id) {
                    region = &reg;
                    if (reg.marker.width > 0u && reg.marker.height > 0u && !reg.marker.rgba.empty()) {
                        region_marker_tex = kWorldMarkerTexBaseId + wm.world_area_id;
                        UploadEnemyImageCached(services, scratch.uploaded_stamps, region_marker_tex, reg.marker);
                        region_marker_img = &reg.marker;
                    }
                    break;
                }
            }
        }

        bool emitted_route_dots = false;
        const auto nodes = wm.controller.Nodes();
        for (usize i = 0u; i + 1u < nodes.size(); ++i) {
            if (!nodes[i].discovered || !nodes[i + 1u].discovered) continue;
            const Vec2 a = nodes[i].position;
            const Vec2 b = nodes[i + 1u].position;
            const f32 span_dx = b.x - a.x;
            const f32 span_dz = b.y - a.y;
            if (span_dx * span_dx + span_dz * span_dz > kWorldMaxRouteSpanSq) continue;
            for (usize step = 1u; step <= kWorldRouteDotsPerEdge; ++step) {
                const f32 t = static_cast<f32>(step) / static_cast<f32>(kWorldRouteDotsPerEdge + 1u);
                const Vec2 p{a.x + span_dx * t, a.y + span_dz * t};
                const f32 y = wm.controller.SampleFieldHeight(p) + kWorldRouteDotLift;
                scratch.sprites.push_back(MakeWorldBillboard(
                    {p.x, y, p.y}, {0.32f, 0.32f}, {0.96f, 0.88f, 0.62f, 0.92f}, kWorldDotTexId, kWorldLayerDot));
                emitted_route_dots = true;
            }
        }
        if (emitted_route_dots) scratch.draw_meta.push_back(MakeSceneEffectMeta(kWorldDotTexId));

        const bool airborne = (wm.controller.Vehicle() == world::WorldVehicle::Air);
        const bool on_ship = (wm.controller.Vehicle() == world::WorldVehicle::Ship ||
                              wm.controller.Vehicle() == world::WorldVehicle::BlackShip);
        const f32 leader_lift =
            airborne ? kWorldAirLift
                     : (on_ship ? (0.32f + 0.06f * std::sin(static_cast<f32>(m_tick_count) * 0.14f)) : 0.0f);
        const f32 leader_top_y = leader_pos.y + leader_lift + kWorldLeaderSpriteTopHeight;

        bool emitted_marker_meta = false;
        const world::WorldLocationNode* nearest = wm.controller.NearestNode();
        for (const auto& node : nodes) {
            if (!node.discovered) continue;
            const f32 base_y = wm.controller.SampleFieldHeight(node.position);
            sdk::ColorRGBA tint{1.0f, 0.95f, 0.72f, 1.0f};
            if (node.is_fairy_village) {
                tint = {1.0f, 0.68f, 1.0f, 1.0f};
            } else if (node.is_teleporter) {
                tint = {0.58f, 1.0f, 1.0f, 1.0f};
            } else if (node.fishing_spot > 0u) {
                tint = {0.55f, 0.85f, 1.0f, 1.0f};
            } else if (node.is_sea_port) {
                tint = {0.68f, 0.92f, 1.0f, 1.0f};
            }
            const sdk::Float2 pin_sz = region_marker_img != nullptr
                                           ? ComputeSpriteWorldSize(region_marker_img, 0.85f, 0.85f)
                                           : sdk::Float2{0.82f, 0.82f};
            scratch.sprites.push_back(MakeWorldBillboard({node.position.x, base_y + kWorldPinLift, node.position.y},
                                                         pin_sz, tint, region_marker_tex, kWorldLayerPin));
            if (!emitted_marker_meta) {
                scratch.draw_meta.push_back(MakeSceneEffectMeta(region_marker_tex, base_y));
                emitted_marker_meta = true;
            }

            if (region != nullptr) {
                for (usize li = 0u; li < region->landmarks.size(); ++li) {
                    const auto& lm = region->landmarks[li];
                    const bool match = (node.fishing_spot > 0u && lm.spot == node.fishing_spot) ||
                                       (node.fishing_spot == 0u && lm.area == node.area_id);
                    if (!match || lm.caption.width == 0u || lm.caption.height == 0u || lm.caption.rgba.empty())
                        continue;
                    const u64 cap_tex = kWorldCaptionTexBaseId + (u64{wm.world_area_id} << 8u) + li;
                    UploadEnemyImageCached(services, scratch.uploaded_stamps, cap_tex, lm.caption);
                    const bool highlighted = (nearest != nullptr && nearest == &node);
                    const f32 ldx = node.position.x - leader_pos.x;
                    const f32 ldz = node.position.y - leader_pos.z;
                    const bool near_leader = highlighted || ((ldx * ldx + ldz * ldz) <= kWorldCaptionNearLeaderSq);
                    const f32 caption_y =
                        near_leader ? std::max(base_y + kWorldCaptionLift, leader_top_y + kWorldCaptionLeaderClearance)
                                    : (base_y + kWorldCaptionLift);
                    const u32 caption_layer = near_leader ? kWorldLayerQuestion : kWorldLayerCaption;
                    const sdk::ColorRGBA cap_tint =
                        highlighted ? kWhiteColor : sdk::ColorRGBA{0.92f, 0.92f, 0.96f, 0.92f};
                    const sdk::Float2 cap_sz = ComputeSpriteWorldSize(&lm.caption, 2.0f, 0.62f);
                    scratch.sprites.push_back(MakeWorldBillboard({node.position.x, caption_y, node.position.y}, cap_sz,
                                                                 cap_tint, cap_tex, caption_layer, sdk::kBlendAlpha,
                                                                 false));
                    scratch.draw_meta.push_back(MakeSceneEffectMeta(cap_tex, base_y));
                    break;
                }
            }
        }

        // World-anchored ocean wave crests, boat wake rings, and sailing hull sprite.
        EmitWorldOceanAndBoatWake(services, *fm, wm.world_area_id, wm.controller, m_tick_count, scratch);

        // Render Ryu's real party leader sprite on the World Map.
        CharacterId leader = m_roster.leader;
        if (!leader.Valid() && !m_roster.active_members.empty()) leader = m_roster.active_members.front();
        const usize leader_slot = ResolvePartySpriteSlot(m_roster, leader);
        u64 leader_tex = kSpriteTexBaseId + leader_slot;
        const usize leader_idx =
            UploadPartyMemberSprite(services, m_content, scratch, leader_slot, m_tick_count, true, leader_tex);
        const sim::RenderImage* leader_img = (m_content != nullptr && leader_idx < m_content->sprites.size())
                                                 ? &m_content->sprites[leader_idx]
                                                 : nullptr;
        const f32 leader_ground_y = wm.controller.SampleFieldHeight({leader_pos.x, leader_pos.z});
        scratch.sprites.push_back(MakeWorldBillboard({leader_pos.x, leader_pos.y + leader_lift, leader_pos.z},
                                                     ComputeSpriteWorldSize(leader_img, 0.95f, 1.45f), kWhiteColor,
                                                     leader_tex, kWorldLayerLeader));
        scratch.draw_meta.push_back(MakeSceneActorMeta(leader_tex, leader_ground_y, !airborne));

        if (wm.controller.ActiveQuestionMark().active) {
            const f32 pulse = 1.0f + 0.18f * std::sin(wm.controller.PulsePhase());
            sdk::ColorRGBA q_tint{1.0f, 0.94f, 0.35f, 1.0f};
            if (wm.controller.ActiveQuestionMark().kind == world::QuestionEventKind::Treasure) {
                q_tint = {0.48f, 1.0f, 0.56f, 1.0f};
            } else if (wm.controller.ActiveQuestionMark().kind == world::QuestionEventKind::Merchant) {
                q_tint = {0.48f, 0.84f, 1.0f, 1.0f};
            } else if (wm.controller.ActiveQuestionMark().kind == world::QuestionEventKind::RestSpot) {
                q_tint = {0.72f, 1.0f, 0.86f, 1.0f};
            }
            scratch.sprites.push_back(MakeWorldBillboard(
                {leader_pos.x, leader_pos.y + kWorldQuestionLift, leader_pos.z}, {0.85f * pulse, 0.85f * pulse}, q_tint,
                kWorldQuestionTexId, kWorldLayerQuestion, sdk::kBlendAlpha, false));
            scratch.draw_meta.push_back(MakeSceneEffectMeta(kWorldQuestionTexId, leader_ground_y));
        }
    } else {
        const f32 aspect = static_cast<f32>(m_viewport_w) / static_cast<f32>(std::max(1u, m_viewport_h));
        (void)world::RenderWorldMap(
            wm.controller, m_render_subhost->area_presenter, scratch.emitter,
            {.frame_count = m_tick_count, .aspect_ratio = aspect, .allow_widescreen = true, .atlas_texture_id = 0u});
        const sdk::ColorRGBA clear = fm != nullptr ? SafeColor(fm->clear_color) : kWorldClearColor;
        scratch.chrome.clear_color = clear;
        ApplyCameraAndEnvironment(services, leader_pos, clear);
        const auto draws = m_render_subhost->area_presenter.LastMeshDraws();
        scratch.meshes.assign(draws.begin(), draws.end());
        if (scratch.emitter.PrimitiveCount() > 0u) {
            FlushEmitterAndSubmitMeshes(services, scratch.emitter, scratch);
        } else if (sdk::SupportsRender(services) && services->render->draw_meshes != nullptr) {
            (void)services->render->draw_meshes(services->host, scratch.meshes.data(), scratch.meshes.size());
        }
    }

    if (ui::ShouldRenderNativeUiScreen(1u << 7u)) {
        scratch.ui_batch.Clear();
        const auto canvas = ui::UICanvas::MakeCanvas(m_viewport_w, m_viewport_h);
        if (wm.controller.IsDesertRegion()) {
            const auto& nav = wm.controller.DesertNav();
            const auto sky_phase = story::ClassifyDesertSky(nav.clock);
            const auto compass = story::ComputeDesertCompass(nav);
            constexpr f32 kPsxWidth = 320.0f;
            constexpr f32 kPsxHeight = 240.0f;
            constexpr f32 kStarNormW = 4.0f / kPsxWidth;
            constexpr f32 kStarNormH = 4.0f / kPsxHeight;
            auto draw_star_2d = [&](const story::DesertStarPoint& pt, sdk::ColorRGBA color) {
                if (!pt.visible) return;
                const f32 nx = std::clamp(static_cast<f32>(pt.screen_x) / kPsxWidth, 0.0f, 1.0f - kStarNormW);
                const f32 ny = std::clamp(static_cast<f32>(pt.screen_y) / kPsxHeight, 0.0f, 1.0f - kStarNormH);
                scratch.ui_batch.PushQuad({nx, ny, kStarNormW, kStarNormH}, color, ui::kDefaultWindowLayer + 3u);
            };
            if (sky_phase != story::DesertSkyPhase::Day) {
                draw_star_2d(compass.north_star, {1.0f, 0.48f, 0.38f, 1.0f});
                draw_star_2d(compass.evening_star, {1.0f, 0.92f, 0.72f, 1.0f});
                draw_star_2d(compass.fake_star, {0.95f, 0.95f, 0.98f, 0.85f});
                draw_star_2d(compass.oasis_glow, {0.42f, 0.65f, 1.0f, 0.95f});
            }
            const StrView phase_label = sky_phase == story::DesertSkyPhase::Night  ? "Night"
                                        : sky_phase == story::DesertSkyPhase::Dawn ? "Dawn"
                                        : sky_phase == story::DesertSkyPhase::Day  ? "Day"
                                                                                   : "Dusk";
            m_render_subhost->ui_presenter.DrawWindow(scratch.ui_batch, ActiveWindowSkin(), canvas, kMinigameHudRect,
                                                      ui::kDefaultWindowLayer);
            const auto desert_line =
                FormatStack("Desert {}  Water:{}/{}  Cell:({},{})  Day:{}", phase_label, nav.water,
                            story::kDesert.initial_water, nav.cell_x, nav.cell_y, nav.days_elapsed);
            (void)m_render_subhost->ui_presenter.DrawText(
                scratch.ui_batch, canvas, kMinigameHudRect.x + kHudTextPaddingX, kMinigameHudRect.y + kHudTextPaddingY,
                kCompactHudFontPx, desert_line.View(), kWhiteColor, ui::kDefaultTextLayer, m_viewport_w, m_viewport_h);
        } else {
            const auto* spec = world::FindRegionalWorldByArea(wm.world_area_id);
            const StrView region_name =
                (spec != nullptr && !spec->display_name.empty()) ? spec->display_name : StrView{"World Map"};
            const world::WorldLocationNode* nearest = wm.controller.NearestNode();
            const auto world_line = (nearest != nullptr && !nearest->label.empty())
                                        ? FormatStack("{} - {}", region_name, nearest->label)
                                        : FormatStack("{}", region_name);
            m_render_subhost->ui_presenter.DrawWindow(scratch.ui_batch, ActiveWindowSkin(), canvas, kMinigameHudRect,
                                                      ui::kDefaultWindowLayer);
            (void)m_render_subhost->ui_presenter.DrawText(
                scratch.ui_batch, canvas, kMinigameHudRect.x + kHudTextPaddingX, kMinigameHudRect.y + kHudTextPaddingY,
                kCompactHudFontPx, world_line.View(), kWhiteColor, ui::kDefaultTextLayer, m_viewport_w, m_viewport_h);
            const std::array<ui::RetailUiPresenter::FooterHint, 2u> world_hints{{
                {"[X]", nearest != nullptr ? StrView{"Enter"} : StrView{"Inspect"}},
                {"[Menu]", (spec == nullptr || spec->allows_camp) ? StrView{"Camp"} : StrView{"Menu"}},
            }};
            m_render_subhost->ui_presenter.DrawFooterHints(scratch.ui_batch, ActiveWindowSkin(), canvas, world_hints,
                                                           ui::kDefaultWindowLayer + 2u, m_viewport_w, m_viewport_h);
        }
        MergeUiBatch(scratch.ui_batch, scratch);
    }
    Submit2DAndSprites(services, scratch, m_fade);
}

void SceneHost::RenderFishingScene(const sdk::HostServiceTable* services, const FishingScene& fishing) const {
    auto& scratch = m_render_subhost->scratch;
    constexpr u8 kPresentationPhaseFishing = 8u;
    const u16 fish_area_id = ResolveFishingAreaId(fishing.spot_index);
    const FieldMap* fish_area = m_area_cache.Find(fish_area_id);
    if (fish_area == nullptr && fish_area_id != kFishingFallbackAreaId) {
        fish_area = m_area_cache.Find(kFishingFallbackAreaId);
    }

    if (HasRenderableDiscTerrain(fish_area)) {
        const f32 pier_y =
            SampleTerrainHeight(fish_area->width, fish_area->height, fish_area->corner_heights, kFishingDiscTarget);
        field::FieldCamera cam{};
        cam.SnapCut(Vec3{kFishingDiscTarget.x, pier_y, kFishingDiscTarget.y});
        RenderFieldAreaGeometry(services, *fish_area, fish_area_id, cam, nullptr, true);
        scratch.chrome.clear_color = ClampSafeColor(fish_area->clear_color);
    } else {
        scratch.chrome.clear_color = kFishingClearColor;
        ApplyCameraAndEnvironment(services, kFishingCamTarget, kFishingClearColor, kPresentationPhaseFishing);
        scratch.emitter.BeginFrame();
        (void)fishing.controller.Render(scratch.emitter);
        scratch.emitter.FlushToMeshDraws(scratch.emitter_verts, scratch.emitter_indices, scratch.emitter_draws);
        if (sdk::SupportsRender(services) && services->render->draw_meshes != nullptr) {
            (void)services->render->draw_meshes(services->host, scratch.emitter_draws.data(),
                                                scratch.emitter_draws.size());
        }
    }

    scratch.ui_batch.Clear();
    if (!ui::ShouldRenderNativeUiScreen(1u << 8u)) {
        Submit2DAndSprites(services, scratch, m_fade);
        return;
    }
    const auto canvas = ui::UICanvas::MakeCanvas(m_viewport_w, m_viewport_h);
    m_render_subhost->ui_presenter.DrawWindow(scratch.ui_batch, ActiveWindowSkin(), canvas, kMinigameHudRect,
                                              ui::kDefaultWindowLayer);
    const field::FishingPhase phase = fishing.controller.Phase();
    const f32 tension = std::clamp(fishing.controller.Tension(), 0.0f, 1.0f);
    const f32 depth = std::clamp(fishing.controller.LureDepth(), 0.0f, 1.0f);
    const bool line_in_water =
        (phase == field::FishingPhase::CastRadar || phase == field::FishingPhase::UnderwaterWait ||
         phase == field::FishingPhase::HookedReel);
    const auto tension_pct = static_cast<u32>(std::lround(tension * kPercentScale));
    const auto depth_pct = static_cast<u32>(std::lround(depth * kPercentScale));
    const auto line = line_in_water
                          ? FormatStack("Spot {} {} R#{} L#{} D:{}% Fish:{} T:{}%",
                                        fishing.controller.ActiveSpot() + 1u, FishingPhaseLabel(phase),
                                        fishing.controller.SelectedRodId(), fishing.controller.SelectedLureId(),
                                        depth_pct, fishing.controller.ActiveFish().size(), tension_pct)
                          : FormatStack("Spot {} {} R#{} L#{} Fish:{}", fishing.controller.ActiveSpot() + 1u,
                                        FishingPhaseLabel(phase), fishing.controller.SelectedRodId(),
                                        fishing.controller.SelectedLureId(), fishing.controller.ActiveFish().size());
    (void)m_render_subhost->ui_presenter.DrawText(scratch.ui_batch, canvas, kMinigameHudRect.x + kHudTextPaddingX,
                                                  kMinigameHudRect.y + kHudTextPaddingY, kCompactHudFontPx, line.View(),
                                                  kWhiteColor, ui::kDefaultTextLayer, m_viewport_w, m_viewport_h);
    StrView fish_prompt = "Select";
    if (phase == field::FishingPhase::CastRadar)
        fish_prompt = "Cast";
    else if (phase == field::FishingPhase::UnderwaterWait)
        fish_prompt = "Tech Rhythm";
    else if (phase == field::FishingPhase::HookedReel)
        fish_prompt = "Reel / Slack";
    else if (phase == field::FishingPhase::CatchCard)
        fish_prompt = "Continue";
    const std::array<ui::RetailUiPresenter::FooterHint, 2u> fish_hints{{{"[X]", fish_prompt}, {"[Menu]", "Exit"}}};
    m_render_subhost->ui_presenter.DrawFooterHints(scratch.ui_batch, ActiveWindowSkin(), canvas, fish_hints,
                                                   ui::kDefaultWindowLayer + 2u, m_viewport_w, m_viewport_h);
    constexpr ui::ChromeRect kTensionGaugeRect{22.0f, 34.0f, 120.0f, 5.0f};
    constexpr sdk::ColorRGBA kTensionGaugeColor{0.95f, 0.45f, 0.22f, 1.0f};
    constexpr ui::ChromeRect kAnglerRect{24.0f, 138.0f, 44.0f, 56.0f};
    constexpr f32 kLureX = 148.0f;
    constexpr f32 kLureBaseY = 152.0f;
    constexpr f32 kLureDepthSpanY = 34.0f;
    constexpr f32 kLureSize = 20.0f;
    constexpr usize kMaxFishIcons = 4u;
    constexpr usize kFishSpriteStride = 4u;
    constexpr f32 kFishStartX = 192.0f;
    constexpr f32 kFishStepX = 26.0f;
    constexpr f32 kFishBaseY = 160.0f;
    constexpr f32 kFishW = 24.0f;
    constexpr f32 kFishH = 16.0f;
    if (phase == field::FishingPhase::HookedReel || tension > 0.0f) {
        ui::RetailUiPresenter::DrawGauge(scratch.ui_batch, canvas, kTensionGaugeRect, tension, kTensionGaugeColor,
                                         ui::kDefaultGaugeLayer);
    }
    const usize angler_base = phase == field::FishingPhase::HookedReel  ? 4u
                              : phase == field::FishingPhase::CastRadar ? 2u
                                                                        : 0u;
    const usize angler_frame = (angler_base + static_cast<usize>((m_tick_count / 10u) & 1u)) % kFishingAnglerFrames;
    (void)m_render_subhost->ui_presenter.DrawArtSprite(scratch.ui_batch, UIArt::Angler, angler_frame, canvas,
                                                       kAnglerRect, kWhiteColor, ui::kDefaultWindowLayer + 2u);
    const usize lure_idx = (fishing.controller.SelectedLureId() % kFishingLureCount) * kFishingLureFrames +
                           static_cast<usize>((m_tick_count / 8u) % kFishingLureFrames);
    const f32 lure_y = kLureBaseY + (line_in_water ? depth * kLureDepthSpanY : 12.0f);
    (void)m_render_subhost->ui_presenter.DrawArtSprite(scratch.ui_batch, UIArt::Lures, lure_idx, canvas,
                                                       {kLureX, lure_y, kLureSize, kLureSize}, kWhiteColor,
                                                       ui::kDefaultWindowLayer + 2u);
    const usize fish_count = std::min<usize>(fishing.controller.ActiveFish().size(), kMaxFishIcons);
    for (usize fi = 0u; fi < fish_count; ++fi) {
        const usize anim_frame = static_cast<usize>((m_tick_count / 8u + fi) % kFishSpriteStride);
        const f32 bob_y = 2.5f * std::sin(static_cast<f32>(m_tick_count) * 0.08f + static_cast<f32>(fi) * 1.4f);
        (void)m_render_subhost->ui_presenter.DrawArtSprite(
            scratch.ui_batch, UIArt::Fish, fi * kFishSpriteStride + anim_frame, canvas,
            {kFishStartX + static_cast<f32>(fi) * kFishStepX, kFishBaseY + bob_y, kFishW, kFishH}, kWhiteColor,
            ui::kDefaultWindowLayer + 2u);
    }
    MergeUiBatch(scratch.ui_batch, scratch);
    Submit2DAndSprites(services, scratch, m_fade);
}

void SceneHost::RenderFairyVillageScene(const sdk::HostServiceTable* services, const FairyVillageScene& village) const {
    auto& scratch = m_render_subhost->scratch;
    constexpr usize kMaxVisibleFairies = 5u;
    constexpr usize kFairySpriteStride = 6u;
    constexpr f32 kFairyStartX = 32.0f;
    constexpr f32 kFairyStepX = 44.0f;
    constexpr f32 kFairyY = 152.0f;
    constexpr f32 kFairyW = 28.0f;
    constexpr f32 kFairyH = 32.0f;
    constexpr ui::ChromeRect kJobIconRect{264.0f, 154.0f, 28.0f, 28.0f};

    const u16 village_area_id = ResolveFairyVillageAreaId(village.controller.ActiveZone());
    const FieldMap* village_area = m_area_cache.Find(village_area_id);
    if (village_area == nullptr && village_area_id != kFairyFallbackAreaId) {
        village_area = m_area_cache.Find(kFairyFallbackAreaId);
    }

    if (HasRenderableDiscTerrain(village_area)) {
        const f32 ground_y = SampleTerrainHeight(village_area->width, village_area->height,
                                                 village_area->corner_heights, kFairyDiscTarget);
        field::FieldCamera cam{};
        cam.SnapCut(Vec3{kFairyDiscTarget.x, ground_y, kFairyDiscTarget.y});
        RenderFieldAreaGeometry(services, *village_area, village_area_id, cam, nullptr, true);
        scratch.chrome.clear_color = ClampSafeColor(village_area->clear_color);
    } else {
        scratch.chrome.clear_color = kVillageClearColor;
        ApplyCameraAndEnvironment(services, kVillageCamTarget, kVillageClearColor);
        scratch.emitter.BeginFrame();
        (void)village.controller.Render(scratch.emitter);
        scratch.emitter.FlushToMeshDraws(scratch.emitter_verts, scratch.emitter_indices, scratch.emitter_draws);
        if (sdk::SupportsRender(services) && services->render->draw_meshes != nullptr) {
            (void)services->render->draw_meshes(services->host, scratch.emitter_draws.data(),
                                                scratch.emitter_draws.size());
        }
    }

    scratch.ui_batch.Clear();
    if (!ui::ShouldRenderNativeUiScreen(1u << 9u)) {
        Submit2DAndSprites(services, scratch, m_fade);
        return;
    }
    const auto canvas = ui::UICanvas::MakeCanvas(m_viewport_w, m_viewport_h);
    m_render_subhost->ui_presenter.DrawWindow(scratch.ui_batch, ActiveWindowSkin(), canvas, kMinigameHudRect,
                                              ui::kDefaultWindowLayer);
    const auto line =
        FormatStack("Zone:{}  Food:{}  Culture:{}  Fairies:{}", CommuZoneLabel(village.controller.ActiveZone()),
                    village.controller.FoodStock(), village.controller.Culture(), village.controller.FairyCount());
    (void)m_render_subhost->ui_presenter.DrawText(scratch.ui_batch, canvas, kMinigameHudRect.x + kHudTextPaddingX,
                                                  kMinigameHudRect.y + kHudTextPaddingY, kHudTextHeightPx, line.View(),
                                                  kWhiteColor, ui::kDefaultTextLayer, m_viewport_w, m_viewport_h);
    u32 completed_expeditions = 0u;
    for (const auto& exp : village.controller.ActiveExpeditions()) {
        if (exp.completed) ++completed_expeditions;
    }
    if (completed_expeditions > 0u) {
        constexpr ui::ChromeRect kReadyBadgeRect{206.0f, 46.0f, 98.0f, 16.0f};
        constexpr f32 kReadyBadgePadX = 6.0f;
        constexpr f32 kReadyBadgePadY = 4.0f;
        m_render_subhost->ui_presenter.DrawWindow(scratch.ui_batch, ActiveWindowSkin(), canvas, kReadyBadgeRect,
                                                  ui::kDefaultWindowLayer + 2u);
        (void)m_render_subhost->ui_presenter.DrawText(
            scratch.ui_batch, canvas, kReadyBadgeRect.x + kReadyBadgePadX, kReadyBadgeRect.y + kReadyBadgePadY,
            kCompactHudFontPx, FormatStack("EXP READY: {}", completed_expeditions).View(),
            ui::LookupSkinPalette(ActiveWindowSkin()).accent, ui::kDefaultTextLayer + 2u, m_viewport_w, m_viewport_h);
    }
    const usize fairy_vis = std::min<usize>(std::max<usize>(1u, village.controller.FairyCount()), kMaxVisibleFairies);
    for (usize fi = 0u; fi < fairy_vis; ++fi) {
        const usize anim_frame = static_cast<usize>((m_tick_count / 6u + fi) % kFairySpriteStride);
        const f32 hover_y = 3.0f * std::sin(static_cast<f32>(m_tick_count) * 0.10f + static_cast<f32>(fi) * 1.25f);
        (void)m_render_subhost->ui_presenter.DrawArtSprite(
            scratch.ui_batch, UIArt::Fairies, fi * kFairySpriteStride + anim_frame, canvas,
            {kFairyStartX + static_cast<f32>(fi) * kFairyStepX, kFairyY + hover_y, kFairyW, kFairyH}, kWhiteColor,
            ui::kDefaultWindowLayer + 2u);
    }
    const usize job_idx = static_cast<usize>(village.controller.ActiveZone()) % kFairyJobCount;
    (void)m_render_subhost->ui_presenter.DrawArtSprite(scratch.ui_batch, UIArt::Jobs, job_idx, canvas, kJobIconRect,
                                                       kWhiteColor, ui::kDefaultWindowLayer + 2u);
    constexpr std::array<ui::RetailUiPresenter::FooterHint, 3u> kVillageHints{
        {{"[L1/R1]", "Zone"}, {"[X]", "Manage"}, {"[Menu]", "Exit"}}};
    m_render_subhost->ui_presenter.DrawFooterHints(scratch.ui_batch, ActiveWindowSkin(), canvas, kVillageHints,
                                                   ui::kDefaultWindowLayer + 2u, m_viewport_w, m_viewport_h);
    MergeUiBatch(scratch.ui_batch, scratch);
    Submit2DAndSprites(services, scratch, m_fade);
}

void SceneHost::RenderMenuScene(const sdk::HostServiceTable* services, const MenuScene& menu_scene) const {
    ClearWorldDrawState(services);
    m_render_subhost->scratch.ui_batch.Clear();
    menu::CampMenuConfig cfg = menu_scene.config;
    const menu::CampMenuBindings bindings{
        .roster = const_cast<party::PartyRoster*>(&m_roster),
        .inventory = const_cast<party::Inventory*>(&m_inventory),
        .content = m_content,
        .config = &cfg,
        .in_dungeon = menu_scene.in_dungeon,
        .free_skill_notes = false,
        .allow_dev_room = (CanEnterDevRoom() == DevRoomEntryVerdict::Allowed),
    };
    ui::RenderCampMenu(menu_scene.camp_menu, m_render_subhost->ui_presenter, m_render_subhost->scratch.ui_batch,
                       bindings, static_cast<u32>(m_tick_count), static_cast<u32>(m_play_seconds), m_viewport_w,
                       m_viewport_h);
    AppendScenePhaseHudOverlays(m_render_subhost->scratch.ui_batch);
    SubmitUiBatchWithFade(services, m_render_subhost->scratch.ui_batch, m_fade, m_render_subhost->scratch);
}

void SceneHost::RenderInnScene(const sdk::HostServiceTable* services, const InnScene& inn) const {
    ClearWorldDrawState(services);
    m_render_subhost->scratch.ui_batch.Clear();
    ui::RenderInn(inn.controller, m_render_subhost->ui_presenter, m_render_subhost->scratch.ui_batch, m_roster,
                  m_inventory, ActiveWindowSkin(), static_cast<u32>(m_tick_count), m_viewport_w, m_viewport_h);
    AppendScenePhaseHudOverlays(m_render_subhost->scratch.ui_batch);
    SubmitUiBatchWithFade(services, m_render_subhost->scratch.ui_batch, m_fade, m_render_subhost->scratch);
}

void SceneHost::RenderShopScene(const sdk::HostServiceTable* services, const ShopScene& shop) const {
    ClearWorldDrawState(services);
    m_render_subhost->scratch.ui_batch.Clear();
    if (m_content != nullptr) {
        ui::RenderShop(shop.controller, m_render_subhost->ui_presenter, m_render_subhost->scratch.ui_batch, *m_content,
                       m_inventory, ActiveWindowSkin(), static_cast<u32>(m_tick_count), m_viewport_w, m_viewport_h,
                       &m_roster);
    }
    AppendScenePhaseHudOverlays(m_render_subhost->scratch.ui_batch);
    SubmitUiBatchWithFade(services, m_render_subhost->scratch.ui_batch, m_fade, m_render_subhost->scratch);
}

} // namespace bof3::scene
