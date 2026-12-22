#pragma once

#include <bof3/domain/battle/damage_number_motion.hpp>
#include <bof3/domain/battle/damage_number_view.hpp>
#include <bof3/types.hpp>

namespace bof3 {

// Battle/03 damage number layout, step timing and rolling digit animation.
// The transition bridge owns the effect slot, battler flags and native draws;
// every policy input is explicit so a world can replace one rule independently.
struct DamageNumbers {
    static constexpr i32 kFixedOne = damage_numbers::kFixedOne;
    static constexpr i32 kRiseStep = damage_numbers::kRiseStep;
    static constexpr i32 kBounceVelocityX = damage_numbers::kBounceVelocityX;
    static constexpr i32 kBounceVelocityY = damage_numbers::kBounceVelocityY;
    static constexpr i32 kBounceGravity = damage_numbers::kBounceGravity;
    static constexpr u8 kStartCount = damage_numbers::kStartCount;
    static constexpr u8 kHoldCount = damage_numbers::kHoldCount;
    static constexpr u8 kBounceHoldCount = damage_numbers::kBounceHoldCount;
    static constexpr u8 kMaxRiseDigits = damage_numbers::kMaxRiseDigits;
    static constexpr i32 kDigitDivisor = damage_numbers::kDigitDivisor;
    static constexpr i16 kStartOffsetY = damage_numbers::kStartOffsetY;
    static constexpr i16 kNumberXShift = damage_numbers::kNumberXShift;

    using DrawKind = damage_numbers::DrawKind;
    using StartInput = damage_numbers::StartInput;
    using StartResult = damage_numbers::StartResult;
    using HoldInput = damage_numbers::HoldInput;
    using HoldResult = damage_numbers::HoldResult;
    using RiseInput = damage_numbers::RiseInput;
    using RiseResult = damage_numbers::RiseResult;
    using BounceInput = damage_numbers::BounceInput;
    using BounceResult = damage_numbers::BounceResult;
    using EndInput = damage_numbers::EndInput;
    using EndResult = damage_numbers::EndResult;
    using ViewInput = damage_numbers::ViewInput;
    using DrawPlan = damage_numbers::DrawPlan;
    using GlyphInput = damage_numbers::GlyphInput;
    using Glyph = damage_numbers::Glyph;

    [[nodiscard]] static constexpr StartResult StartDefault(const StartInput& in) noexcept {
        return damage_numbers::StartDefault(in);
    }
    [[nodiscard]] static constexpr HoldResult HoldDefault(const HoldInput& in) noexcept {
        return damage_numbers::HoldDefault(in);
    }
    [[nodiscard]] static constexpr RiseResult RiseDefault(const RiseInput& in) noexcept {
        return damage_numbers::RiseDefault(in);
    }
    [[nodiscard]] static constexpr BounceResult BounceDefault(const BounceInput& in) noexcept {
        return damage_numbers::BounceDefault(in);
    }
    [[nodiscard]] static constexpr EndResult EndDefault(const EndInput& in) noexcept {
        return damage_numbers::EndDefault(in);
    }
    [[nodiscard]] static constexpr DrawPlan ViewDefault(const ViewInput& in) noexcept {
        return damage_numbers::ViewDefault(in);
    }
    [[nodiscard]] static constexpr i16 RollingAdvanceDefault(i16 digit) noexcept {
        return damage_numbers::RollingAdvanceDefault(digit);
    }
    [[nodiscard]] static constexpr Glyph RollingGlyphDefault(const GlyphInput& in) noexcept {
        return damage_numbers::RollingGlyphDefault(in);
    }

    using StartFn = StartResult (*)(const StartInput&) noexcept;
    using ViewFn = DrawPlan (*)(const ViewInput&) noexcept;
    using HoldFn = HoldResult (*)(const HoldInput&) noexcept;
    using RiseFn = RiseResult (*)(const RiseInput&) noexcept;
    using BounceFn = BounceResult (*)(const BounceInput&) noexcept;
    using EndFn = EndResult (*)(const EndInput&) noexcept;
    using RollingAdvanceFn = i16 (*)(i16) noexcept;
    using RollingGlyphFn = Glyph (*)(const GlyphInput&) noexcept;

    StartFn start{StartDefault};
    ViewFn view{ViewDefault};
    HoldFn hold{HoldDefault};
    RiseFn rise{RiseDefault};
    BounceFn bounce{BounceDefault};
    EndFn end{EndDefault};
    RollingAdvanceFn rolling_advance{RollingAdvanceDefault};
    RollingGlyphFn rolling_glyph{RollingGlyphDefault};

    [[nodiscard]] bool Valid() const noexcept {
        return start && view && hold && rise && bounce && end && rolling_advance && rolling_glyph;
    }
};

} // namespace bof3
