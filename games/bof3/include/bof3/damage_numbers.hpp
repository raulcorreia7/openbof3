#pragma once

#include <cstdint>

namespace bof3 {

// Battle/03 damage number layout, step timing and rolling digit animation.
// The transition bridge owns the effect slot, battler flags and native draws;
// every policy input is explicit so a world can replace one rule independently.
struct DamageNumbers {
    static constexpr std::int32_t kFixedOne = 0x10000;
    static constexpr std::int32_t kRiseStep = 4 * kFixedOne;
    static constexpr std::int32_t kBounceVelocityX = 0x8000;
    static constexpr std::int32_t kBounceVelocityY = static_cast<std::int32_t>(0xFFFA0000u);
    static constexpr std::int32_t kBounceGravity = 0x14000;
    static constexpr std::uint8_t kStartCount = 8;
    static constexpr std::uint8_t kHoldCount = 4;
    static constexpr std::uint8_t kBounceHoldCount = 10;
    static constexpr std::uint8_t kMaxRiseDigits = 2;
    static constexpr std::int32_t kDigitDivisor = 0x64;
    static constexpr std::int16_t kStartOffsetY = 9;
    static constexpr std::int16_t kNumberXShift = 12;

    enum class DrawKind : std::uint8_t { None, RollingDigits, Number, Label };

    struct StartInput {
        std::uint16_t screen_x{};
        std::uint16_t screen_y{};
        std::int8_t panel_offset_x{};
        std::int8_t panel_offset_y{};
        bool lower_by_nine{};
        std::int32_t target_index{};
        std::uint8_t mode{};
    };

    struct StartResult {
        std::int16_t x{};
        std::int16_t y{};
        std::uint8_t timer{};
        std::uint8_t count{};
        std::uint8_t depth{};
        std::uint8_t mode{};
    };

    struct HoldInput {
        std::uint8_t count{};
        std::uint8_t mode{};
    };

    struct HoldResult {
        std::uint8_t count{};
        std::uint8_t mode{};
        bool advance{};
    };

    struct RiseInput {
        std::int32_t pos_y{};
        std::int16_t pos_x_int{};
        std::uint8_t count{};
        std::uint8_t mode{};
    };

    struct RiseResult {
        std::int32_t pos_y{};
        std::int32_t vars0{};
        std::int32_t vars1{};
        std::int32_t anchor_y{};
        std::int32_t anchor_x{};
        std::uint8_t count{};
        std::uint8_t mode{};
        bool advance{};
    };

    struct BounceInput {
        std::int32_t pos_x{};
        std::int32_t pos_y{};
        std::int32_t anchor_x{};
        std::int32_t anchor_y{};
        std::int32_t vx{};
        std::int32_t vy{};
        std::uint8_t mode{};
    };

    struct BounceResult {
        std::int32_t pos_x{};
        std::int32_t pos_y{};
        std::int32_t vy{};
        std::uint8_t count{};
        std::uint8_t mode{};
        bool advance{};
    };

    struct EndInput {
        std::uint8_t count{};
    };

    struct EndResult {
        std::uint8_t count{};
        bool finish{};
    };

    struct ViewInput {
        std::uint8_t label{};
        std::uint8_t mode{};
        std::int16_t x{};
        std::int16_t y{};
        std::uint8_t palette{};
        std::uint16_t value{};
    };

    struct DrawPlan {
        DrawKind kind{DrawKind::None};
        std::int16_t x{};
        std::int16_t y{};
        std::uint8_t palette{};
        std::uint16_t value{};
        std::int32_t label{};
    };

    struct GlyphInput {
        std::int16_t digit{};
        std::int8_t index{};
        std::uint16_t x{};
        std::int16_t y{};
        std::uint8_t palette{};
    };

    struct Glyph {
        std::int16_t x{};
        std::int16_t y{};
        std::uint8_t palette{};
        std::uint16_t value{};
    };

private:
    [[nodiscard]] static constexpr std::int16_t wrap16(std::int32_t value) noexcept {
        return static_cast<std::int16_t>(static_cast<std::uint16_t>(static_cast<std::uint32_t>(value)));
    }

    [[nodiscard]] static constexpr std::int32_t add32(std::int32_t left, std::int32_t right) noexcept {
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(left) + static_cast<std::uint32_t>(right));
    }

    // COORD_INT reads the signed high half of a 16.16 fixed coordinate.
    [[nodiscard]] static constexpr std::int16_t coord_int(std::int32_t fixed) noexcept {
        return static_cast<std::int16_t>(static_cast<std::uint16_t>(static_cast<std::uint32_t>(fixed) >> 16));
    }

public:
    [[nodiscard]] static constexpr StartResult start_default(const StartInput& in) noexcept {
        const std::int16_t x = wrap16(static_cast<std::int32_t>(in.screen_x) + in.panel_offset_x);
        std::int16_t y = wrap16(static_cast<std::int16_t>(in.screen_y) + in.panel_offset_y);
        if (in.lower_by_nine) y = wrap16(static_cast<std::int32_t>(y) - kStartOffsetY);

        // Drop a decimal place per pass until the value still fits the divisor.
        std::uint8_t digits = kMaxRiseDigits;
        std::int32_t divisor = kDigitDivisor;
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
        result.mode = static_cast<std::uint8_t>(in.mode + 1u);
        return result;
    }

    [[nodiscard]] static constexpr HoldResult hold_default(const HoldInput& in) noexcept {
        const bool advance = in.count == 0u;
        HoldResult result{};
        result.count = advance ? kHoldCount : static_cast<std::uint8_t>(in.count - 1u);
        result.mode = advance ? static_cast<std::uint8_t>(in.mode + 1u) : in.mode;
        result.advance = advance;
        return result;
    }

    [[nodiscard]] static constexpr RiseResult rise_default(const RiseInput& in) noexcept {
        RiseResult result{};
        result.pos_y = add32(in.pos_y, kRiseStep);
        result.count = static_cast<std::uint8_t>(in.count - 1u);
        result.advance = in.count == 0u;
        result.mode = result.advance ? static_cast<std::uint8_t>(in.mode + 1u) : in.mode;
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
            result.mode = static_cast<std::uint8_t>(in.mode + 1u);
            result.advance = true;
        } else {
            result.pos_x = add32(in.pos_x, in.vx);
            result.pos_y = add32(in.pos_y, in.vy);
            result.vy = add32(in.vy, kBounceGravity);
        }
        return result;
    }

    [[nodiscard]] static constexpr EndResult end_default(const EndInput& in) noexcept {
        return {static_cast<std::uint8_t>(in.count - 1u), in.count == 0u};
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
                plan.x = wrap16(static_cast<std::int32_t>(in.x) - kNumberXShift);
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

    [[nodiscard]] static constexpr std::int16_t rolling_advance_default(std::int16_t digit) noexcept {
        const std::int16_t counter = wrap16(static_cast<std::int32_t>(digit) + 1);
        return wrap16(static_cast<std::int32_t>(counter) % 10);
    }

    [[nodiscard]] static constexpr Glyph rolling_glyph_default(const GlyphInput& in) noexcept {
        Glyph glyph{};
        glyph.x = wrap16(static_cast<std::int32_t>(in.x) - static_cast<std::int32_t>(in.index) * 8 - 12);
        glyph.y = in.y;
        glyph.palette = in.palette;
        glyph.value = static_cast<std::uint16_t>(
            (static_cast<std::int32_t>(in.digit) + static_cast<std::int32_t>(in.index)) % 10);
        return glyph;
    }

    using StartFn = StartResult (*)(const StartInput&) noexcept;
    using ViewFn = DrawPlan (*)(const ViewInput&) noexcept;
    using HoldFn = HoldResult (*)(const HoldInput&) noexcept;
    using RiseFn = RiseResult (*)(const RiseInput&) noexcept;
    using BounceFn = BounceResult (*)(const BounceInput&) noexcept;
    using EndFn = EndResult (*)(const EndInput&) noexcept;
    using RollingAdvanceFn = std::int16_t (*)(std::int16_t) noexcept;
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
