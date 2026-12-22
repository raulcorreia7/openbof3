#pragma once

#include <bof3/domain/battle/damage_number_motion.hpp>
#include <bof3/types.hpp>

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

[[nodiscard]] constexpr DrawPlan view_default(const ViewInput& in) noexcept {
    DrawPlan plan{};
    switch (in.label) {
    case 0:
        plan.palette = in.palette;
        if (in.mode < 3u) {
            plan.kind = DrawKind::RollingDigits;
        } else {
            plan.kind = DrawKind::Number;
            plan.x = wrap16(static_cast<i32>(in.x) - kNumberXShift);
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
    case 3:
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

[[nodiscard]] constexpr i16 rolling_advance_default(i16 digit) noexcept {
    const i16 counter = wrap16(static_cast<i32>(digit) + 1);
    return wrap16(static_cast<i32>(counter) % 10);
}

[[nodiscard]] constexpr Glyph rolling_glyph_default(const GlyphInput& in) noexcept {
    return {
        .x = wrap16(static_cast<i32>(in.x) - static_cast<i32>(in.index) * 8 - 12),
        .y = in.y,
        .palette = in.palette,
        .value = static_cast<u16>((static_cast<i32>(in.digit) + static_cast<i32>(in.index)) % 10),
    };
}

} // namespace bof3::damage_numbers
