#pragma once

// Strongly-typed sRGB, linear HDR, and Oklab color primitives.

#include <engine/core/math/scalar.hpp>
#include <engine/core/math/vector.hpp>

#include <array>
#include <cmath>

namespace core::math::internal {

inline constexpr usize kSrgbLutSize = 256u;
inline constexpr f64 kSrgbLutInvMax = 1.0 / 255.0;
inline constexpr f64 kSrgbThresholdF64 = 0.04045;
inline constexpr f64 kSrgbLinearSlopeF64 = 12.92;
inline constexpr f64 kSrgbOffsetF64 = 0.055;
inline constexpr f64 kSrgbScaleF64 = 1.055;
inline constexpr f64 kSrgbGammaFracF64 = 0.4;
inline constexpr f64 kSqrt2F64 = 1.4142135623730950488;
inline constexpr f64 kInvSqrt2F64 = 0.7071067811865475244;
inline constexpr f64 kLn2F64 = 0.6931471805599453094;
inline constexpr u32 kLnSeriesTerms = 14u;
inline constexpr u32 kExpSeriesTerms = 24u;

[[nodiscard]] consteval f64 ComputeLnF64(f64 v) noexcept {
    i32 exp2 = 0;
    while (v < kInvSqrt2F64) {
        v *= 2.0;
        --exp2;
    }
    while (v > kSqrt2F64) {
        v *= 0.5;
        ++exp2;
    }
    const f64 y = (v - 1.0) / (v + 1.0);
    const f64 y2 = y * y;
    f64 term = y;
    f64 sum = 0.0;
    for (u32 n = 0u; n < kLnSeriesTerms; ++n) {
        sum += term / static_cast<f64>(2u * n + 1u);
        term *= y2;
    }
    return 2.0 * sum + static_cast<f64>(exp2) * kLn2F64;
}

[[nodiscard]] consteval f64 ComputeExpF64(f64 x) noexcept {
    f64 sum = 1.0;
    f64 term = 1.0;
    for (u32 n = 1u; n <= kExpSeriesTerms; ++n) {
        term *= x / static_cast<f64>(n);
        sum += term;
    }
    return sum;
}

[[nodiscard]] consteval std::array<f32, kSrgbLutSize> BuildSrgbU8ToLinearLut() noexcept {
    std::array<f32, kSrgbLutSize> lut{};
    lut[0] = 0.0f;
    lut[kSrgbLutSize - 1u] = 1.0f;
    for (usize i = 1u; i < kSrgbLutSize - 1u; ++i) {
        const f64 s = static_cast<f64>(i) * kSrgbLutInvMax;
        if (s <= kSrgbThresholdF64) {
            lut[i] = static_cast<f32>(s / kSrgbLinearSlopeF64);
        } else {
            const f64 base = (s + kSrgbOffsetF64) / kSrgbScaleF64;
            lut[i] = static_cast<f32>(base * base * ComputeExpF64(kSrgbGammaFracF64 * ComputeLnF64(base)));
        }
    }
    return lut;
}

inline constexpr std::array<f32, kSrgbLutSize> kSrgbU8ToLinearLut = BuildSrgbU8ToLinearLut();

} // namespace core::math::internal

namespace core::math::detail {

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

} // namespace core::math::detail

struct Color {
    u8 r = 0u;
    u8 g = 0u;
    u8 b = 0u;
    u8 a = math::detail::kOpaqueAlpha;

    constexpr bool operator==(const Color&) const noexcept = default;

    // Little-endian RGBA8 packing (R in LSB, A in MSB) matching memory byte order [r, g, b, a].
    [[nodiscard]] constexpr u32 PackRgba8() const noexcept {
        return static_cast<u32>(r) | (static_cast<u32>(g) << math::detail::kShiftByte1) |
               (static_cast<u32>(b) << math::detail::kShiftByte2) | (static_cast<u32>(a) << math::detail::kShiftByte3);
    }

    [[nodiscard]] static constexpr Color UnpackRgba8(u32 packed) noexcept {
        return Color{
            static_cast<u8>(packed & math::detail::kByteMask),
            static_cast<u8>((packed >> math::detail::kShiftByte1) & math::detail::kByteMask),
            static_cast<u8>((packed >> math::detail::kShiftByte2) & math::detail::kByteMask),
            static_cast<u8>((packed >> math::detail::kShiftByte3) & math::detail::kByteMask),
        };
    }

    // Interprets 0x00RRGGBB hex literal order.
    [[nodiscard]] static constexpr Color FromHexRgb(u32 rgb, u8 alpha = math::detail::kOpaqueAlpha) noexcept {
        return Color{
            static_cast<u8>((rgb >> math::detail::kShiftByte2) & math::detail::kByteMask),
            static_cast<u8>((rgb >> math::detail::kShiftByte1) & math::detail::kByteMask),
            static_cast<u8>(rgb & math::detail::kByteMask),
            alpha,
        };
    }

    // Interprets 0xRRGGBBAA hex literal order.
    [[nodiscard]] static constexpr Color FromHexRgba(u32 rgba) noexcept {
        return Color{
            static_cast<u8>((rgba >> math::detail::kShiftByte3) & math::detail::kByteMask),
            static_cast<u8>((rgba >> math::detail::kShiftByte2) & math::detail::kByteMask),
            static_cast<u8>((rgba >> math::detail::kShiftByte1) & math::detail::kByteMask),
            static_cast<u8>(rgba & math::detail::kByteMask),
        };
    }
};

using Color32 = Color;

static_assert(sizeof(Color) == math::detail::kColorBytes);

// IEC 61966-2-1 piecewise sRGB transfer functions clamped to [0, 1].
[[nodiscard]] inline f32 SrgbToLinear(f32 c) noexcept {
    const f32 s = math::Saturate(c);
    if (s <= math::detail::kSrgbToLinearThreshold) {
        return s / math::detail::kSrgbLinearSlope;
    }
    if (s >= 1.0f) {
        return 1.0f;
    }
    return std::pow((s + math::detail::kSrgbOffset) / math::detail::kSrgbScale, math::detail::kSrgbGamma);
}

[[nodiscard]] inline f32 LinearToSrgb(f32 c) noexcept {
    const f32 l = math::Saturate(c);
    if (l <= math::detail::kLinearToSrgbThreshold) {
        return l * math::detail::kSrgbLinearSlope;
    }
    if (l >= 1.0f) {
        return 1.0f;
    }
    return math::detail::kSrgbScale * std::pow(l, math::detail::kInvSrgbGamma) - math::detail::kSrgbOffset;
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
            math::detail::UnitToU8(LinearToSrgb(r)),
            math::detail::UnitToU8(LinearToSrgb(g)),
            math::detail::UnitToU8(LinearToSrgb(b)),
            math::detail::UnitToU8(a),
        };
    }

    [[nodiscard]] static constexpr LinearColor FromColor32(Color c) noexcept {
        return LinearColor{
            math::internal::kSrgbU8ToLinearLut[c.r],
            math::internal::kSrgbU8ToLinearLut[c.g],
            math::internal::kSrgbU8ToLinearLut[c.b],
            static_cast<f32>(c.a) * math::detail::kInvByteScale,
        };
    }
};

static_assert(sizeof(LinearColor) == math::detail::kLinearColorBytes);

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

static_assert(sizeof(Oklab) == math::detail::kOklabBytes);

[[nodiscard]] inline Oklab ToOklab(LinearColor c) noexcept {
    const f32 r = math::detail::ClampFiniteNonNegative(c.r);
    const f32 g = math::detail::ClampFiniteNonNegative(c.g);
    const f32 b = math::detail::ClampFiniteNonNegative(c.b);

    const f32 l = math::detail::kRgbToLR * r + math::detail::kRgbToLG * g + math::detail::kRgbToLB * b;
    const f32 m = math::detail::kRgbToMR * r + math::detail::kRgbToMG * g + math::detail::kRgbToMB * b;
    const f32 s = math::detail::kRgbToSR * r + math::detail::kRgbToSG * g + math::detail::kRgbToSB * b;

    const f32 l_cbrt = std::cbrt(l);
    const f32 m_cbrt = std::cbrt(m);
    const f32 s_cbrt = std::cbrt(s);

    return Oklab{
        math::detail::kLmsToOkLL * l_cbrt + math::detail::kLmsToOkLM * m_cbrt + math::detail::kLmsToOkLS * s_cbrt,
        math::detail::kLmsToOkAL * l_cbrt + math::detail::kLmsToOkAM * m_cbrt + math::detail::kLmsToOkAS * s_cbrt,
        math::detail::kLmsToOkBL * l_cbrt + math::detail::kLmsToOkBM * m_cbrt + math::detail::kLmsToOkBS * s_cbrt,
        math::Saturate(c.a),
    };
}

[[nodiscard]] inline LinearColor FromOklab(Oklab c) noexcept {
    const f32 safe_alpha = math::Saturate(c.alpha);
    if (!std::isfinite(c.l) || !std::isfinite(c.a) || !std::isfinite(c.b)) {
        return LinearColor{0.0f, 0.0f, 0.0f, safe_alpha};
    }

    const f32 l_root = c.l + math::detail::kOkToLA * c.a + math::detail::kOkToLB * c.b;
    const f32 m_root = c.l + math::detail::kOkToMA * c.a + math::detail::kOkToMB * c.b;
    const f32 s_root = c.l + math::detail::kOkToSA * c.a + math::detail::kOkToSB * c.b;

    const f32 l = l_root * l_root * l_root;
    const f32 m = m_root * m_root * m_root;
    const f32 s = s_root * s_root * s_root;

    return LinearColor{
        math::Saturate(math::detail::kLmsToRgbRL * l + math::detail::kLmsToRgbRM * m + math::detail::kLmsToRgbRS * s),
        math::Saturate(math::detail::kLmsToRgbGL * l + math::detail::kLmsToRgbGM * m + math::detail::kLmsToRgbGS * s),
        math::Saturate(math::detail::kLmsToRgbBL * l + math::detail::kLmsToRgbBM * m + math::detail::kLmsToRgbBS * s),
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
