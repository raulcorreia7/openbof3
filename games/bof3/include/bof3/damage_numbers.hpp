#pragma once

#include <bof3/types.hpp>

#include <cstdint>

namespace bof3 {

// Battle/03 damage number layout, step timing and rolling digit animation.
// The transition bridge owns the effect slot, battler flags and native draws;
// every policy input is explicit so a world can replace one rule independently.
struct DamageNumbers {
    static constexpr i32 kFixedOne = 0x10000;
    static constexpr i32 kRiseStep = 4 * kFixedOne;
    static constexpr i32 kBounceVelocityX = 0x8000;
    static constexpr i32 kBounceVelocityY = static_cast<i32>(0xFFFA0000u);
    static constexpr i32 kBounceGravity = 0x14000;
    static constexpr u8 kStartCount = 8;
    static constexpr u8 kHoldCount = 4;
    static constexpr u8 kBounceHoldCount = 10;
    static constexpr u8 kMaxRiseDigits = 2;
    static constexpr i32 kDigitDivisor = 0x64;
    static constexpr i16 kStartOffsetY = 9;
    static constexpr i16 kNumberXShift = 12;

    enum class DrawKind : u8 { None, RollingDigits, Number, Label };

    struct StartInput {
        u16 screen_x{};
        u16 screen_y{};
        i8 panel_offset_x{};
        i8 panel_offset_y{};
        bool lower_by_nine{};
        i32 target_index{};
        u8 mode{};
    };

    struct StartResult {
        i16 x{};
        i16 y{};
        u8 timer{};
        u8 count{};
        u8 depth{};
        u8 mode{};
    };

    struct HoldInput {
        u8 count{};
        u8 mode{};
    };

    struct HoldResult {
        u8 count{};
        u8 mode{};
        bool advance{};
    };

    struct RiseInput {
        i32 pos_y{};
        i16 pos_x_int{};
        u8 count{};
        u8 mode{};
    };

    struct RiseResult {
        i32 pos_y{};
        i32 vars0{};
        i32 vars1{};
        i32 anchor_y{};
        i32 anchor_x{};
        u8 count{};
        u8 mode{};
        bool advance{};
    };

    struct BounceInput {
        i32 pos_x{};
        i32 pos_y{};
        i32 anchor_x{};
        i32 anchor_y{};
        i32 vx{};
        i32 vy{};
        u8 mode{};
    };

    struct BounceResult {
        i32 pos_x{};
        i32 pos_y{};
        i32 vy{};
        u8 count{};
        u8 mode{};
        bool advance{};
    };

    struct EndInput {
        u8 count{};
    };

    struct EndResult {
        u8 count{};
        bool finish{};
    };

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

private:
    [[nodiscard]] static constexpr i16 wrap16(i32 value) noexcept {
        return static_cast<i16>(static_cast<u16>(static_cast<u32>(value)));
    }

    [[nodiscard]] static constexpr i32 add32(i32 left, i32 right) noexcept {
        return static_cast<i32>(static_cast<u32>(left) + static_cast<u32>(right));
    }

    // COORD_INT reads the signed high half of a 16.16 fixed coordinate.
    [[nodiscard]] static constexpr i16 coord_int(i32 fixed) noexcept {
        return static_cast<i16>(static_cast<u16>(static_cast<u32>(fixed) >> 16));
    }

public:
    [[nodiscard]] static constexpr StartResult start_default(const StartInput& in) noexcept {
        const i16 x = wrap16(static_cast<i32>(in.screen_x) + in.panel_offset_x);
        i16 y = wrap16(static_cast<i16>(in.screen_y) + in.panel_offset_y);
        if (in.lower_by_nine) y = wrap16(static_cast<i32>(y) - kStartOffsetY);

        // Drop a decimal place per pass until the value still fits the divisor.
        u8 digits = kMaxRiseDigits;
        i32 divisor = kDigitDivisor;
        while (digits != 0u) {
            if ((in.target_index / (divisor & 0xFF)) > 0) break;
            divisor = (divisor & 0xFF) / 10;
            --digits;
        }

        StartResult result{};
        result.x = x;
        result.y = y;
        result.timer = digits;
        result.count = kStartCount;
        result.depth = 0;
        result.mode = static_cast<u8>(in.mode + 1u);
        return result;
    }

    [[nodiscard]] static constexpr HoldResult hold_default(const HoldInput& in) noexcept {
        const bool advance = in.count == 0u;
        HoldResult result{};
        result.count = advance ? kHoldCount : static_cast<u8>(in.count - 1u);
        result.mode = advance ? static_cast<u8>(in.mode + 1u) : in.mode;
        result.advance = advance;
        return result;
    }

    [[nodiscard]] static constexpr RiseResult rise_default(const RiseInput& in) noexcept {
        RiseResult result{};
        result.pos_y = add32(in.pos_y, kRiseStep);
        result.count = static_cast<u8>(in.count - 1u);
        result.advance = in.count == 0u;
        result.mode = result.advance ? static_cast<u8>(in.mode + 1u) : in.mode;
        if (result.advance) {
            result.vars0 = kBounceVelocityX;
            result.vars1 = kBounceVelocityY;
            result.anchor_y = coord_int(result.pos_y);
            result.anchor_x = in.pos_x_int;
        }
        return result;
    }

    [[nodiscard]] static constexpr BounceResult bounce_default(const BounceInput& in) noexcept {
        BounceResult result{};
        result.pos_x = in.pos_x;
        result.pos_y = in.pos_y;
        result.vy = in.vy;
        result.mode = in.mode;
        if ((coord_int(in.pos_y) >= in.anchor_y) && (in.anchor_x != coord_int(in.pos_x))) {
            result.count = kBounceHoldCount;
            result.mode = static_cast<u8>(in.mode + 1u);
            result.advance = true;
        } else {
            result.pos_x = add32(in.pos_x, in.vx);
            result.pos_y = add32(in.pos_y, in.vy);
            result.vy = add32(in.vy, kBounceGravity);
        }
        return result;
    }

    [[nodiscard]] static constexpr EndResult end_default(const EndInput& in) noexcept {
        return {static_cast<u8>(in.count - 1u), in.count == 0u};
    }

    [[nodiscard]] static constexpr DrawPlan view_default(const ViewInput& in) noexcept {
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

    [[nodiscard]] static constexpr i16 rolling_advance_default(i16 digit) noexcept {
        const i16 counter = wrap16(static_cast<i32>(digit) + 1);
        return wrap16(static_cast<i32>(counter) % 10);
    }

    [[nodiscard]] static constexpr Glyph rolling_glyph_default(const GlyphInput& in) noexcept {
        Glyph glyph{};
        glyph.x = wrap16(static_cast<i32>(in.x) - static_cast<i32>(in.index) * 8 - 12);
        glyph.y = in.y;
        glyph.palette = in.palette;
        glyph.value = static_cast<u16>((static_cast<i32>(in.digit) + static_cast<i32>(in.index)) % 10);
        return glyph;
    }

    using StartFn = StartResult (*)(const StartInput&) noexcept;
    using ViewFn = DrawPlan (*)(const ViewInput&) noexcept;
    using HoldFn = HoldResult (*)(const HoldInput&) noexcept;
    using RiseFn = RiseResult (*)(const RiseInput&) noexcept;
    using BounceFn = BounceResult (*)(const BounceInput&) noexcept;
    using EndFn = EndResult (*)(const EndInput&) noexcept;
    using RollingAdvanceFn = i16 (*)(i16) noexcept;
    using RollingGlyphFn = Glyph (*)(const GlyphInput&) noexcept;

    StartFn start{start_default};
    ViewFn view{view_default};
    HoldFn hold{hold_default};
    RiseFn rise{rise_default};
    BounceFn bounce{bounce_default};
    EndFn end{end_default};
    RollingAdvanceFn rolling_advance{rolling_advance_default};
    RollingGlyphFn rolling_glyph{rolling_glyph_default};

    [[nodiscard]] bool valid() const noexcept {
        return start && view && hold && rise && bounce && end && rolling_advance && rolling_glyph;
    }
};

} // namespace bof3
