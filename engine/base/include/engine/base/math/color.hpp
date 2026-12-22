#pragma once

// Strongly-typed sRGB, linear HDR, and Oklab color primitives.

#include <engine/base/math/scalar.hpp>
#include <engine/base/math/vector.hpp>

#include <cmath>

namespace color_detail {

inline constexpr u32 kByteMask = 0xFFu;
inline constexpr u32 kShiftByte1 = 8u;
inline constexpr u32 kShiftByte2 = 16u;
inline constexpr u32 kShiftByte3 = 24u;
inline constexpr u8 kOpaqueAlpha = 255u;

inline constexpr f32 kByteScale = 255.0f;
inline constexpr f32 kInvByteScale = 1.0f / 255.0f;
inline constexpr f32 kSrgbToLinearThreshold = 0.04045f;
inline constexpr f32 kLinearToSrgbThreshold = 0.0031308f;
inline constexpr f32 kSrgbLinearSlope = 12.92f;
inline constexpr f32 kSrgbOffset = 0.055f;
inline constexpr f32 kSrgbScale = 1.055f;
inline constexpr f32 kSrgbGamma = 2.4f;
inline constexpr f32 kInvSrgbGamma = 1.0f / 2.4f;

// Bjorn Ottosson Oklab transform matrices (linear sRGB <-> LMS <-> Oklab).
inline constexpr f32 kRgbToL_R = 0.4122214708f;
inline constexpr f32 kRgbToL_G = 0.5363325363f;
inline constexpr f32 kRgbToL_B = 0.0514459929f;
inline constexpr f32 kRgbToM_R = 0.2119034982f;
inline constexpr f32 kRgbToM_G = 0.6806995451f;
inline constexpr f32 kRgbToM_B = 0.1073969566f;
inline constexpr f32 kRgbToS_R = 0.0883024619f;
inline constexpr f32 kRgbToS_G = 0.2817188376f;
inline constexpr f32 kRgbToS_B = 0.6299787005f;

inline constexpr f32 kLmsToOkL_L = 0.2104542553f;
inline constexpr f32 kLmsToOkL_M = 0.7936177850f;
inline constexpr f32 kLmsToOkL_S = -0.0040720468f;
inline constexpr f32 kLmsToOkA_L = 1.9779984951f;
inline constexpr f32 kLmsToOkA_M = -2.4285922050f;
inline constexpr f32 kLmsToOkA_S = 0.4505937099f;
inline constexpr f32 kLmsToOkB_L = 0.0259040371f;
inline constexpr f32 kLmsToOkB_M = 0.7827717662f;
inline constexpr f32 kLmsToOkB_S = -0.8086757660f;

inline constexpr f32 kOkToL_A = 0.3963377774f;
inline constexpr f32 kOkToL_B = 0.2158037573f;
inline constexpr f32 kOkToM_A = -0.1055613458f;
inline constexpr f32 kOkToM_B = -0.0638541728f;
inline constexpr f32 kOkToS_A = -0.0894841775f;
inline constexpr f32 kOkToS_B = -1.2914855480f;

inline constexpr f32 kLmsToRgbR_L = 4.0767416621f;
inline constexpr f32 kLmsToRgbR_M = -3.3077115913f;
inline constexpr f32 kLmsToRgbR_S = 0.2309699292f;
inline constexpr f32 kLmsToRgbG_L = -1.2684380046f;
inline constexpr f32 kLmsToRgbG_M = 2.6097574011f;
inline constexpr f32 kLmsToRgbG_S = -0.3413193965f;
inline constexpr f32 kLmsToRgbB_L = -0.0041960863f;
inline constexpr f32 kLmsToRgbB_M = -0.7034186147f;
inline constexpr f32 kLmsToRgbB_S = 1.7076147010f;

[[nodiscard]] inline f32 clamp_finite_non_negative(f32 v) noexcept {
    if (!std::isfinite(v) || v <= 0.0f) return 0.0f;
    return v;
}

[[nodiscard]] inline u8 unit_to_u8(f32 v) noexcept {
    return static_cast<u8>(std::lround(math::saturate(v) * kByteScale));
}

} // namespace color_detail

struct Color {
    u8 r = 0u;
    u8 g = 0u;
    u8 b = 0u;
    u8 a = color_detail::kOpaqueAlpha;

    constexpr bool operator==(const Color&) const noexcept = default;

    // Little-endian RGBA8 packing (R in LSB, A in MSB) matching memory byte order [r, g, b, a].
    [[nodiscard]] constexpr u32 pack_rgba8() const noexcept {
        return static_cast<u32>(r) | (static_cast<u32>(g) << color_detail::kShiftByte1) |
               (static_cast<u32>(b) << color_detail::kShiftByte2) | (static_cast<u32>(a) << color_detail::kShiftByte3);
    }

    [[nodiscard]] static constexpr Color unpack_rgba8(u32 packed) noexcept {
        return Color{
            static_cast<u8>(packed & color_detail::kByteMask),
            static_cast<u8>((packed >> color_detail::kShiftByte1) & color_detail::kByteMask),
            static_cast<u8>((packed >> color_detail::kShiftByte2) & color_detail::kByteMask),
            static_cast<u8>((packed >> color_detail::kShiftByte3) & color_detail::kByteMask),
        };
    }

    // Interprets 0x00RRGGBB hex literal order.
    [[nodiscard]] static constexpr Color from_hex_rgb(u32 rgb, u8 alpha = color_detail::kOpaqueAlpha) noexcept {
        return Color{
            static_cast<u8>((rgb >> color_detail::kShiftByte2) & color_detail::kByteMask),
            static_cast<u8>((rgb >> color_detail::kShiftByte1) & color_detail::kByteMask),
            static_cast<u8>(rgb & color_detail::kByteMask),
            alpha,
        };
    }

    // Interprets 0xRRGGBBAA hex literal order.
    [[nodiscard]] static constexpr Color from_hex_rgba(u32 rgba) noexcept {
        return Color{
            static_cast<u8>((rgba >> color_detail::kShiftByte3) & color_detail::kByteMask),
            static_cast<u8>((rgba >> color_detail::kShiftByte2) & color_detail::kByteMask),
            static_cast<u8>((rgba >> color_detail::kShiftByte1) & color_detail::kByteMask),
            static_cast<u8>(rgba & color_detail::kByteMask),
        };
    }
};

using Color32 = Color;

static_assert(sizeof(Color) == 4u);

// IEC 61966-2-1 piecewise sRGB transfer functions clamped to [0, 1].
[[nodiscard]] inline f32 srgb_to_linear(f32 c) noexcept {
    const f32 s = math::saturate(c);
    if (s <= color_detail::kSrgbToLinearThreshold) {
        return s / color_detail::kSrgbLinearSlope;
    }
    if (s >= 1.0f) {
        return 1.0f;
    }
    return std::pow((s + color_detail::kSrgbOffset) / color_detail::kSrgbScale, color_detail::kSrgbGamma);
}

[[nodiscard]] inline f32 linear_to_srgb(f32 c) noexcept {
    const f32 l = math::saturate(c);
    if (l <= color_detail::kLinearToSrgbThreshold) {
        return l * color_detail::kSrgbLinearSlope;
    }
    if (l >= 1.0f) {
        return 1.0f;
    }
    return color_detail::kSrgbScale * std::pow(l, color_detail::kInvSrgbGamma) - color_detail::kSrgbOffset;
}

struct LinearColor {
    f32 r = 0.0f;
    f32 g = 0.0f;
    f32 b = 0.0f;
    f32 a = 1.0f;

    constexpr bool operator==(const LinearColor&) const noexcept = default;

    [[nodiscard]] constexpr LinearColor premultiply() const noexcept { return LinearColor{r * a, g * a, b * a, a}; }
    [[nodiscard]] constexpr Vec4 to_vec4() const noexcept { return Vec4{r, g, b, a}; }
    [[nodiscard]] static constexpr LinearColor from_vec4(Vec4 v) noexcept { return LinearColor{v.x, v.y, v.z, v.w}; }

    [[nodiscard]] Color to_color32() const noexcept {
        return Color{
            color_detail::unit_to_u8(linear_to_srgb(r)),
            color_detail::unit_to_u8(linear_to_srgb(g)),
            color_detail::unit_to_u8(linear_to_srgb(b)),
            color_detail::unit_to_u8(a),
        };
    }

    [[nodiscard]] static LinearColor from_color32(Color c) noexcept {
        return LinearColor{
            srgb_to_linear(static_cast<f32>(c.r) * color_detail::kInvByteScale),
            srgb_to_linear(static_cast<f32>(c.g) * color_detail::kInvByteScale),
            srgb_to_linear(static_cast<f32>(c.b) * color_detail::kInvByteScale),
            static_cast<f32>(c.a) * color_detail::kInvByteScale,
        };
    }
};

static_assert(sizeof(LinearColor) == 16u);

inline constexpr LinearColor kWhite{1.0f, 1.0f, 1.0f, 1.0f};
inline constexpr LinearColor kBlack{0.0f, 0.0f, 0.0f, 1.0f};
inline constexpr LinearColor kTransparent{0.0f, 0.0f, 0.0f, 0.0f};

[[nodiscard]] inline LinearColor srgb_to_linear(LinearColor srgb) noexcept {
    return LinearColor{srgb_to_linear(srgb.r), srgb_to_linear(srgb.g), srgb_to_linear(srgb.b), srgb.a};
}

[[nodiscard]] inline LinearColor linear_to_srgb(LinearColor lin) noexcept {
    return LinearColor{linear_to_srgb(lin.r), linear_to_srgb(lin.g), linear_to_srgb(lin.b), lin.a};
}

[[nodiscard]] constexpr LinearColor mix_linear(LinearColor a, LinearColor b, f32 t) noexcept {
    const f32 u = math::saturate(t);
    return LinearColor{
        a.r + (b.r - a.r) * u,
        a.g + (b.g - a.g) * u,
        a.b + (b.b - a.b) * u,
        a.a + (b.a - a.a) * u,
    };
}

// Perceptually uniform Oklab color space (Bjorn Ottosson exact linear sRGB matrices).
struct Oklab {
    f32 L = 0.0f;
    f32 a = 0.0f;
    f32 b = 0.0f;
    f32 alpha = 1.0f;

    constexpr bool operator==(const Oklab&) const noexcept = default;
};

static_assert(sizeof(Oklab) == 16u);

[[nodiscard]] inline Oklab to_oklab(LinearColor c) noexcept {
    const f32 r = color_detail::clamp_finite_non_negative(c.r);
    const f32 g = color_detail::clamp_finite_non_negative(c.g);
    const f32 b = color_detail::clamp_finite_non_negative(c.b);

    const f32 l = color_detail::kRgbToL_R * r + color_detail::kRgbToL_G * g + color_detail::kRgbToL_B * b;
    const f32 m = color_detail::kRgbToM_R * r + color_detail::kRgbToM_G * g + color_detail::kRgbToM_B * b;
    const f32 s = color_detail::kRgbToS_R * r + color_detail::kRgbToS_G * g + color_detail::kRgbToS_B * b;

    const f32 l_cbrt = std::cbrt(l);
    const f32 m_cbrt = std::cbrt(m);
    const f32 s_cbrt = std::cbrt(s);

    return Oklab{
        color_detail::kLmsToOkL_L * l_cbrt + color_detail::kLmsToOkL_M * m_cbrt + color_detail::kLmsToOkL_S * s_cbrt,
        color_detail::kLmsToOkA_L * l_cbrt + color_detail::kLmsToOkA_M * m_cbrt + color_detail::kLmsToOkA_S * s_cbrt,
        color_detail::kLmsToOkB_L * l_cbrt + color_detail::kLmsToOkB_M * m_cbrt + color_detail::kLmsToOkB_S * s_cbrt,
        math::saturate(c.a),
    };
}

[[nodiscard]] inline LinearColor from_oklab(Oklab c) noexcept {
    const f32 safe_alpha = math::saturate(c.alpha);
    if (!std::isfinite(c.L) || !std::isfinite(c.a) || !std::isfinite(c.b)) {
        return LinearColor{0.0f, 0.0f, 0.0f, safe_alpha};
    }

    const f32 l_root = c.L + color_detail::kOkToL_A * c.a + color_detail::kOkToL_B * c.b;
    const f32 m_root = c.L + color_detail::kOkToM_A * c.a + color_detail::kOkToM_B * c.b;
    const f32 s_root = c.L + color_detail::kOkToS_A * c.a + color_detail::kOkToS_B * c.b;

    const f32 l = l_root * l_root * l_root;
    const f32 m = m_root * m_root * m_root;
    const f32 s = s_root * s_root * s_root;

    return LinearColor{
        math::saturate(color_detail::kLmsToRgbR_L * l + color_detail::kLmsToRgbR_M * m +
                       color_detail::kLmsToRgbR_S * s),
        math::saturate(color_detail::kLmsToRgbG_L * l + color_detail::kLmsToRgbG_M * m +
                       color_detail::kLmsToRgbG_S * s),
        math::saturate(color_detail::kLmsToRgbB_L * l + color_detail::kLmsToRgbB_M * m +
                       color_detail::kLmsToRgbB_S * s),
        safe_alpha,
    };
}

[[nodiscard]] inline LinearColor mix_oklab(Oklab a, Oklab b, f32 t) noexcept {
    const f32 u = math::saturate(t);
    return from_oklab(Oklab{
        a.L + (b.L - a.L) * u,
        a.a + (b.a - a.a) * u,
        a.b + (b.b - a.b) * u,
        a.alpha + (b.alpha - a.alpha) * u,
    });
}

[[nodiscard]] inline LinearColor mix_oklab(LinearColor a, LinearColor b, f32 t) noexcept {
    return mix_oklab(to_oklab(a), to_oklab(b), t);
}

namespace core {

using ::Color;
using ::Color32;
using ::from_oklab;
using ::kBlack;
using ::kTransparent;
using ::kWhite;
using ::linear_to_srgb;
using ::LinearColor;
using ::mix_linear;
using ::mix_oklab;
using ::Oklab;
using ::srgb_to_linear;
using ::to_oklab;

} // namespace core
