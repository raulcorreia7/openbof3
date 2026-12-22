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
inline constexpr usize kColorBytes = 4u;
inline constexpr usize kLinearColorBytes = 16u;
inline constexpr usize kOklabBytes = 16u;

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
inline constexpr f32 kRgbToLR = 0.4122214708f;
inline constexpr f32 kRgbToLG = 0.5363325363f;
inline constexpr f32 kRgbToLB = 0.0514459929f;
inline constexpr f32 kRgbToMR = 0.2119034982f;
inline constexpr f32 kRgbToMG = 0.6806995451f;
inline constexpr f32 kRgbToMB = 0.1073969566f;
inline constexpr f32 kRgbToSR = 0.0883024619f;
inline constexpr f32 kRgbToSG = 0.2817188376f;
inline constexpr f32 kRgbToSB = 0.6299787005f;

inline constexpr f32 kLmsToOkLL = 0.2104542553f;
inline constexpr f32 kLmsToOkLM = 0.7936177850f;
inline constexpr f32 kLmsToOkLS = -0.0040720468f;
inline constexpr f32 kLmsToOkAL = 1.9779984951f;
inline constexpr f32 kLmsToOkAM = -2.4285922050f;
inline constexpr f32 kLmsToOkAS = 0.4505937099f;
inline constexpr f32 kLmsToOkBL = 0.0259040371f;
inline constexpr f32 kLmsToOkBM = 0.7827717662f;
inline constexpr f32 kLmsToOkBS = -0.8086757660f;

inline constexpr f32 kOkToLA = 0.3963377774f;
inline constexpr f32 kOkToLB = 0.2158037573f;
inline constexpr f32 kOkToMA = -0.1055613458f;
inline constexpr f32 kOkToMB = -0.0638541728f;
inline constexpr f32 kOkToSA = -0.0894841775f;
inline constexpr f32 kOkToSB = -1.2914855480f;

inline constexpr f32 kLmsToRgbRL = 4.0767416621f;
inline constexpr f32 kLmsToRgbRM = -3.3077115913f;
inline constexpr f32 kLmsToRgbRS = 0.2309699292f;
inline constexpr f32 kLmsToRgbGL = -1.2684380046f;
inline constexpr f32 kLmsToRgbGM = 2.6097574011f;
inline constexpr f32 kLmsToRgbGS = -0.3413193965f;
inline constexpr f32 kLmsToRgbBL = -0.0041960863f;
inline constexpr f32 kLmsToRgbBM = -0.7034186147f;
inline constexpr f32 kLmsToRgbBS = 1.7076147010f;

[[nodiscard]] inline f32 ClampFiniteNonNegative(f32 v) noexcept {
    if (!std::isfinite(v) || v <= 0.0f) return 0.0f;
    return v;
}

[[nodiscard]] inline u8 UnitToU8(f32 v) noexcept {
    return static_cast<u8>(std::lround(math::Saturate(v) * kByteScale));
}

} // namespace color_detail

struct Color {
    u8 r = 0u;
    u8 g = 0u;
    u8 b = 0u;
    u8 a = color_detail::kOpaqueAlpha;

    constexpr bool operator==(const Color&) const noexcept = default;

    // Little-endian RGBA8 packing (R in LSB, A in MSB) matching memory byte order [r, g, b, a].
    [[nodiscard]] constexpr u32 PackRgba8() const noexcept {
        return static_cast<u32>(r) | (static_cast<u32>(g) << color_detail::kShiftByte1) |
               (static_cast<u32>(b) << color_detail::kShiftByte2) | (static_cast<u32>(a) << color_detail::kShiftByte3);
    }

    [[nodiscard]] static constexpr Color UnpackRgba8(u32 packed) noexcept {
        return Color{
            static_cast<u8>(packed & color_detail::kByteMask),
            static_cast<u8>((packed >> color_detail::kShiftByte1) & color_detail::kByteMask),
            static_cast<u8>((packed >> color_detail::kShiftByte2) & color_detail::kByteMask),
            static_cast<u8>((packed >> color_detail::kShiftByte3) & color_detail::kByteMask),
        };
    }

    // Interprets 0x00RRGGBB hex literal order.
    [[nodiscard]] static constexpr Color FromHexRgb(u32 rgb, u8 alpha = color_detail::kOpaqueAlpha) noexcept {
        return Color{
            static_cast<u8>((rgb >> color_detail::kShiftByte2) & color_detail::kByteMask),
            static_cast<u8>((rgb >> color_detail::kShiftByte1) & color_detail::kByteMask),
            static_cast<u8>(rgb & color_detail::kByteMask),
            alpha,
        };
    }

    // Interprets 0xRRGGBBAA hex literal order.
    [[nodiscard]] static constexpr Color FromHexRgba(u32 rgba) noexcept {
        return Color{
            static_cast<u8>((rgba >> color_detail::kShiftByte3) & color_detail::kByteMask),
            static_cast<u8>((rgba >> color_detail::kShiftByte2) & color_detail::kByteMask),
            static_cast<u8>((rgba >> color_detail::kShiftByte1) & color_detail::kByteMask),
            static_cast<u8>(rgba & color_detail::kByteMask),
        };
    }
};

using Color32 = Color;

static_assert(sizeof(Color) == color_detail::kColorBytes);

// IEC 61966-2-1 piecewise sRGB transfer functions clamped to [0, 1].
[[nodiscard]] inline f32 SrgbToLinear(f32 c) noexcept {
    const f32 s = math::Saturate(c);
    if (s <= color_detail::kSrgbToLinearThreshold) {
        return s / color_detail::kSrgbLinearSlope;
    }
    if (s >= 1.0f) {
        return 1.0f;
    }
    return std::pow((s + color_detail::kSrgbOffset) / color_detail::kSrgbScale, color_detail::kSrgbGamma);
}

[[nodiscard]] inline f32 LinearToSrgb(f32 c) noexcept {
    const f32 l = math::Saturate(c);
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

    [[nodiscard]] constexpr LinearColor Premultiply() const noexcept { return LinearColor{r * a, g * a, b * a, a}; }
    [[nodiscard]] constexpr Vec4 ToVec4() const noexcept { return Vec4{r, g, b, a}; }
    [[nodiscard]] static constexpr LinearColor FromVec4(Vec4 v) noexcept { return LinearColor{v.x, v.y, v.z, v.w}; }

    [[nodiscard]] Color ToColor32() const noexcept {
        return Color{
            color_detail::UnitToU8(LinearToSrgb(r)),
            color_detail::UnitToU8(LinearToSrgb(g)),
            color_detail::UnitToU8(LinearToSrgb(b)),
            color_detail::UnitToU8(a),
        };
    }

    [[nodiscard]] static LinearColor FromColor32(Color c) noexcept {
        return LinearColor{
            SrgbToLinear(static_cast<f32>(c.r) * color_detail::kInvByteScale),
            SrgbToLinear(static_cast<f32>(c.g) * color_detail::kInvByteScale),
            SrgbToLinear(static_cast<f32>(c.b) * color_detail::kInvByteScale),
            static_cast<f32>(c.a) * color_detail::kInvByteScale,
        };
    }
};

static_assert(sizeof(LinearColor) == color_detail::kLinearColorBytes);

inline constexpr LinearColor kWhite{1.0f, 1.0f, 1.0f, 1.0f};
inline constexpr LinearColor kBlack{0.0f, 0.0f, 0.0f, 1.0f};
inline constexpr LinearColor kTransparent{0.0f, 0.0f, 0.0f, 0.0f};

[[nodiscard]] inline LinearColor SrgbToLinear(LinearColor srgb) noexcept {
    return LinearColor{SrgbToLinear(srgb.r), SrgbToLinear(srgb.g), SrgbToLinear(srgb.b), srgb.a};
}

[[nodiscard]] inline LinearColor LinearToSrgb(LinearColor lin) noexcept {
    return LinearColor{LinearToSrgb(lin.r), LinearToSrgb(lin.g), LinearToSrgb(lin.b), lin.a};
}

[[nodiscard]] constexpr LinearColor MixLinear(LinearColor a, LinearColor b, f32 t) noexcept {
    const f32 u = math::Saturate(t);
    return LinearColor{
        a.r + (b.r - a.r) * u,
        a.g + (b.g - a.g) * u,
        a.b + (b.b - a.b) * u,
        a.a + (b.a - a.a) * u,
    };
}

// Perceptually uniform Oklab color space (Bjorn Ottosson exact linear sRGB matrices).
struct Oklab {
    f32 l = 0.0f;
    f32 a = 0.0f;
    f32 b = 0.0f;
    f32 alpha = 1.0f;

    constexpr bool operator==(const Oklab&) const noexcept = default;
};

static_assert(sizeof(Oklab) == color_detail::kOklabBytes);

[[nodiscard]] inline Oklab ToOklab(LinearColor c) noexcept {
    const f32 r = color_detail::ClampFiniteNonNegative(c.r);
    const f32 g = color_detail::ClampFiniteNonNegative(c.g);
    const f32 b = color_detail::ClampFiniteNonNegative(c.b);

    const f32 l = color_detail::kRgbToLR * r + color_detail::kRgbToLG * g + color_detail::kRgbToLB * b;
    const f32 m = color_detail::kRgbToMR * r + color_detail::kRgbToMG * g + color_detail::kRgbToMB * b;
    const f32 s = color_detail::kRgbToSR * r + color_detail::kRgbToSG * g + color_detail::kRgbToSB * b;

    const f32 l_cbrt = std::cbrt(l);
    const f32 m_cbrt = std::cbrt(m);
    const f32 s_cbrt = std::cbrt(s);

    return Oklab{
        color_detail::kLmsToOkLL * l_cbrt + color_detail::kLmsToOkLM * m_cbrt + color_detail::kLmsToOkLS * s_cbrt,
        color_detail::kLmsToOkAL * l_cbrt + color_detail::kLmsToOkAM * m_cbrt + color_detail::kLmsToOkAS * s_cbrt,
        color_detail::kLmsToOkBL * l_cbrt + color_detail::kLmsToOkBM * m_cbrt + color_detail::kLmsToOkBS * s_cbrt,
        math::Saturate(c.a),
    };
}

[[nodiscard]] inline LinearColor FromOklab(Oklab c) noexcept {
    const f32 safe_alpha = math::Saturate(c.alpha);
    if (!std::isfinite(c.l) || !std::isfinite(c.a) || !std::isfinite(c.b)) {
        return LinearColor{0.0f, 0.0f, 0.0f, safe_alpha};
    }

    const f32 l_root = c.l + color_detail::kOkToLA * c.a + color_detail::kOkToLB * c.b;
    const f32 m_root = c.l + color_detail::kOkToMA * c.a + color_detail::kOkToMB * c.b;
    const f32 s_root = c.l + color_detail::kOkToSA * c.a + color_detail::kOkToSB * c.b;

    const f32 l = l_root * l_root * l_root;
    const f32 m = m_root * m_root * m_root;
    const f32 s = s_root * s_root * s_root;

    return LinearColor{
        math::Saturate(color_detail::kLmsToRgbRL * l + color_detail::kLmsToRgbRM * m + color_detail::kLmsToRgbRS * s),
        math::Saturate(color_detail::kLmsToRgbGL * l + color_detail::kLmsToRgbGM * m + color_detail::kLmsToRgbGS * s),
        math::Saturate(color_detail::kLmsToRgbBL * l + color_detail::kLmsToRgbBM * m + color_detail::kLmsToRgbBS * s),
        safe_alpha,
    };
}

[[nodiscard]] inline LinearColor MixOklab(Oklab a, Oklab b, f32 t) noexcept {
    const f32 u = math::Saturate(t);
    return FromOklab(Oklab{
        a.l + (b.l - a.l) * u,
        a.a + (b.a - a.a) * u,
        a.b + (b.b - a.b) * u,
        a.alpha + (b.alpha - a.alpha) * u,
    });
}

[[nodiscard]] inline LinearColor MixOklab(LinearColor a, LinearColor b, f32 t) noexcept {
    return MixOklab(ToOklab(a), ToOklab(b), t);
}

namespace core {

using ::Color;
using ::Color32;
using ::FromOklab;
using ::kBlack;
using ::kTransparent;
using ::kWhite;
using ::LinearColor;
using ::LinearToSrgb;
using ::MixLinear;
using ::MixOklab;
using ::Oklab;
using ::SrgbToLinear;
using ::ToOklab;

} // namespace core
