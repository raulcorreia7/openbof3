#pragma once

#include <bof3/systems/battle/damage_number_motion.hpp>
#include <bof3/assets/schema/types.hpp>

namespace bof3::damage_numbers {

enum class DrawKind : u8 { None, RollingDigits, Number, Label };

struct ViewInput {
    u8 label{};
    u8 mode{};
    i16 x{};
    i16 y{};
    u8 palette{};
    u16 value{};
};

struct DrawPlan {
    DrawKind kind{DrawKind::None};
    i16 x{};
    i16 y{};
    u8 palette{};
    u16 value{};
    i32 label{};
};

struct GlyphInput {
    i16 digit{};
    i8 index{};
    u16 x{};
    i16 y{};
    u8 palette{};
};

struct Glyph {
    i16 x{};
    i16 y{};
    u8 palette{};
    u16 value{};
};

inline constexpr u8 kRollingModeLimit = 3u;
inline constexpr u8 kLabelIdMiss = 3u;
inline constexpr i32 kGlyphAdvancePx = 8;
inline constexpr i32 kGlyphStartOffsetPx = 12;

[[nodiscard]] constexpr DrawPlan ViewDefault(const ViewInput& in) noexcept {
    DrawPlan plan{};
    switch (in.label) {
    case 0:
        plan.palette = in.palette;
        if (in.mode < kRollingModeLimit) {
            plan.kind = DrawKind::RollingDigits;
        } else {
            plan.kind = DrawKind::Number;
            plan.x = Wrap16(static_cast<i32>(in.x) - kNumberXShift);
            plan.y = in.y;
            plan.value = in.value;
        }
        break;
    case 1:
        plan.kind = DrawKind::Label;
        plan.x = in.x;
        plan.y = in.y;
        plan.palette = in.palette;
        plan.label = 2;
        break;
    case 2:
        plan.kind = DrawKind::Label;
        plan.x = in.x;
        plan.y = in.y;
        plan.palette = in.palette;
        plan.label = 1;
        break;
    case kLabelIdMiss:
        plan.kind = DrawKind::Label;
        plan.x = in.x;
        plan.y = in.y;
        plan.palette = in.palette;
        plan.label = 0;
        break;
    default:
        break;
    }
    return plan;
}

[[nodiscard]] constexpr i16 RollingAdvanceDefault(i16 digit) noexcept {
    const i16 counter = Wrap16(static_cast<i32>(digit) + 1);
    return Wrap16(static_cast<i32>(counter) % kDecimalRadix);
}

[[nodiscard]] constexpr Glyph RollingGlyphDefault(const GlyphInput& in) noexcept {
    return {
        .x = Wrap16(static_cast<i32>(in.x) - static_cast<i32>(in.index) * kGlyphAdvancePx - kGlyphStartOffsetPx),
        .y = in.y,
        .palette = in.palette,
        .value = static_cast<u16>((static_cast<i32>(in.digit) + static_cast<i32>(in.index)) % kDecimalRadix),
    };
}

} // namespace bof3::damage_numbers
