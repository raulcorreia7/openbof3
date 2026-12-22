#pragma once

// Strongly-typed sRGB, linear HDR, and Oklab color primitives.

#include <engine/base/math.hpp>
#include <engine/base/scalars.hpp>

#include <algorithm>
#include <cmath>

namespace core {

namespace detail {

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

[[nodiscard]] constexpr f32 clamp_finite_unit(f32 v) noexcept {
    if (!(v > 0.0f)) return 0.0f;
    if (!(v < 1.0f)) return 1.0f;
    return v;
}

[[nodiscard]] inline f32 clamp_finite_non_negative(f32 v) noexcept {
    if (!std::isfinite(v) || v <= 0.0f) return 0.0f;
    return v;
}

[[nodiscard]] inline u8 unit_to_u8(f32 v) noexcept {
    return static_cast<u8>(std::lround(clamp_finite_unit(v) * kByteScale));
}

} // namespace detail

struct Color32 {
    u8 r = 0u;
    u8 g = 0u;
    u8 b = 0u;
    u8 a = detail::kOpaqueAlpha;

    constexpr bool operator==(const Color32&) const noexcept = default;

    // Little-endian RGBA8 packing (R in LSB, A in MSB) matching memory byte order [r, g, b, a].
    [[nodiscard]] constexpr u32 pack_rgba8() const noexcept {
        return static_cast<u32>(r) | (static_cast<u32>(g) << detail::kShiftByte1) |
               (static_cast<u32>(b) << detail::kShiftByte2) | (static_cast<u32>(a) << detail::kShiftByte3);
    }

    [[nodiscard]] static constexpr Color32 unpack_rgba8(u32 packed) noexcept {
        return Color32{
            static_cast<u8>(packed & detail::kByteMask),
            static_cast<u8>((packed >> detail::kShiftByte1) & detail::kByteMask),
            static_cast<u8>((packed >> detail::kShiftByte2) & detail::kByteMask),
            static_cast<u8>((packed >> detail::kShiftByte3) & detail::kByteMask),
        };
    }

    // Interprets 0x00RRGGBB hex literal order.
    [[nodiscard]] static constexpr Color32 from_hex_rgb(u32 rgb, u8 alpha = detail::kOpaqueAlpha) noexcept {
        return Color32{
            static_cast<u8>((rgb >> detail::kShiftByte2) & detail::kByteMask),
            static_cast<u8>((rgb >> detail::kShiftByte1) & detail::kByteMask),
            static_cast<u8>(rgb & detail::kByteMask),
            alpha,
        };
    }

    // Interprets 0xRRGGBBAA hex literal order.
    [[nodiscard]] static constexpr Color32 from_hex_rgba(u32 rgba) noexcept {
        return Color32{
            static_cast<u8>((rgba >> detail::kShiftByte3) & detail::kByteMask),
            static_cast<u8>((rgba >> detail::kShiftByte2) & detail::kByteMask),
            static_cast<u8>((rgba >> detail::kShiftByte1) & detail::kByteMask),
            static_cast<u8>(rgba & detail::kByteMask),
        };
    }
};

static_assert(sizeof(Color32) == 4u);

// IEC 61966-2-1 piecewise sRGB transfer functions clamped to [0, 1].
[[nodiscard]] inline f32 srgb_to_linear(f32 c) noexcept {
    const f32 s = detail::clamp_finite_unit(c);
    if (s <= detail::kSrgbToLinearThreshold) {
        return s / detail::kSrgbLinearSlope;
    }
    if (s >= 1.0f) {
        return 1.0f;
    }
    return std::pow((s + detail::kSrgbOffset) / detail::kSrgbScale, detail::kSrgbGamma);
}

[[nodiscard]] inline f32 linear_to_srgb(f32 c) noexcept {
    const f32 l = detail::clamp_finite_unit(c);
    if (l <= detail::kLinearToSrgbThreshold) {
        return l * detail::kSrgbLinearSlope;
    }
    if (l >= 1.0f) {
        return 1.0f;
    }
    return detail::kSrgbScale * std::pow(l, detail::kInvSrgbGamma) - detail::kSrgbOffset;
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

    [[nodiscard]] Color32 to_color32() const noexcept {
        return Color32{
            detail::unit_to_u8(linear_to_srgb(r)),
            detail::unit_to_u8(linear_to_srgb(g)),
            detail::unit_to_u8(linear_to_srgb(b)),
            detail::unit_to_u8(a),
        };
    }

    [[nodiscard]] static LinearColor from_color32(Color32 c) noexcept {
        return LinearColor{
            srgb_to_linear(static_cast<f32>(c.r) * detail::kInvByteScale),
            srgb_to_linear(static_cast<f32>(c.g) * detail::kInvByteScale),
            srgb_to_linear(static_cast<f32>(c.b) * detail::kInvByteScale),
            static_cast<f32>(c.a) * detail::kInvByteScale,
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
    const f32 u = detail::clamp_finite_unit(t);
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
    const f32 r = detail::clamp_finite_non_negative(c.r);
    const f32 g = detail::clamp_finite_non_negative(c.g);
    const f32 b = detail::clamp_finite_non_negative(c.b);

    const f32 l = detail::kRgbToL_R * r + detail::kRgbToL_G * g + detail::kRgbToL_B * b;
    const f32 m = detail::kRgbToM_R * r + detail::kRgbToM_G * g + detail::kRgbToM_B * b;
    const f32 s = detail::kRgbToS_R * r + detail::kRgbToS_G * g + detail::kRgbToS_B * b;

    const f32 l_cbrt = std::cbrt(l);
    const f32 m_cbrt = std::cbrt(m);
    const f32 s_cbrt = std::cbrt(s);

    return Oklab{
        detail::kLmsToOkL_L * l_cbrt + detail::kLmsToOkL_M * m_cbrt + detail::kLmsToOkL_S * s_cbrt,
        detail::kLmsToOkA_L * l_cbrt + detail::kLmsToOkA_M * m_cbrt + detail::kLmsToOkA_S * s_cbrt,
        detail::kLmsToOkB_L * l_cbrt + detail::kLmsToOkB_M * m_cbrt + detail::kLmsToOkB_S * s_cbrt,
        detail::clamp_finite_unit(c.a),
    };
}

[[nodiscard]] inline LinearColor from_oklab(Oklab c) noexcept {
    const f32 safe_alpha = detail::clamp_finite_unit(c.alpha);
    if (!std::isfinite(c.L) || !std::isfinite(c.a) || !std::isfinite(c.b)) {
        return LinearColor{0.0f, 0.0f, 0.0f, safe_alpha};
    }

    const f32 l_root = c.L + detail::kOkToL_A * c.a + detail::kOkToL_B * c.b;
    const f32 m_root = c.L + detail::kOkToM_A * c.a + detail::kOkToM_B * c.b;
    const f32 s_root = c.L + detail::kOkToS_A * c.a + detail::kOkToS_B * c.b;

    const f32 l = l_root * l_root * l_root;
    const f32 m = m_root * m_root * m_root;
    const f32 s = s_root * s_root * s_root;

    return LinearColor{
        detail::clamp_finite_unit(detail::kLmsToRgbR_L * l + detail::kLmsToRgbR_M * m + detail::kLmsToRgbR_S * s),
        detail::clamp_finite_unit(detail::kLmsToRgbG_L * l + detail::kLmsToRgbG_M * m + detail::kLmsToRgbG_S * s),
        detail::clamp_finite_unit(detail::kLmsToRgbB_L * l + detail::kLmsToRgbB_M * m + detail::kLmsToRgbB_S * s),
        safe_alpha,
    };
}

[[nodiscard]] inline LinearColor mix_oklab(Oklab a, Oklab b, f32 t) noexcept {
    const f32 u = detail::clamp_finite_unit(t);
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

} // namespace core
