#include <bof3/combat_formulas.hpp>
#include <bof3/domain/battle/damage_numbers_policy.hpp>
#include <bof3/types.hpp>

#include "session_combat.h"
#include "session_damage_numbers.h"

using bof3::i16;

namespace {

using Policy = bof3::DamageNumbers;

bof3::i32 draw_kind(Policy::DrawKind kind) {
    switch (kind) {
    case Policy::DrawKind::RollingDigits:
        return DAMAGE_NUMBERS_DRAW_ROLLING;
    case Policy::DrawKind::Number:
        return DAMAGE_NUMBERS_DRAW_NUMBER;
    case Policy::DrawKind::Label:
        return DAMAGE_NUMBERS_DRAW_LABEL;
    case Policy::DrawKind::None:
    default:
        return DAMAGE_NUMBERS_DRAW_NONE;
    }
}

} // namespace

DamageNumbersStartResult session_damage_numbers_start(DamageNumbersStartInput input) {
    Policy::StartInput in{};
    in.screen_x = input.screen_x;
    in.screen_y = input.screen_y;
    in.panel_offset_x = input.panel_offset_x;
    in.panel_offset_y = input.panel_offset_y;
    in.lower_by_nine = input.lower_by_nine != 0;
    in.target_index = input.target_index;
    in.mode = input.mode;
    const auto out = session_combat().numbers.start(in);
    return {out.x, out.y, out.timer, out.count, out.depth, out.mode};
}

DamageNumbersDrawPlan session_damage_numbers_view(DamageNumbersViewInput input) {
    Policy::ViewInput in{};
    in.label = input.label;
    in.mode = input.mode;
    in.x = input.x;
    in.y = input.y;
    in.palette = input.palette;
    in.value = input.value;
    const auto out = session_combat().numbers.view(in);
    return {draw_kind(out.kind), out.x, out.y, out.palette, out.value, out.label};
}

DamageNumbersHoldResult session_damage_numbers_hold(DamageNumbersHoldInput input) {
    Policy::HoldInput in{};
    in.count = input.count;
    in.mode = input.mode;
    const auto out = session_combat().numbers.hold(in);
    return {out.count, out.mode, out.advance ? 1 : 0};
}

DamageNumbersRiseResult session_damage_numbers_rise(DamageNumbersRiseInput input) {
    Policy::RiseInput in{};
    in.pos_y = input.pos_y;
    in.pos_x_int = input.pos_x_int;
    in.count = input.count;
    in.mode = input.mode;
    const auto out = session_combat().numbers.rise(in);
    return {out.pos_y, out.vars0, out.vars1, out.anchor_y, out.anchor_x, out.count, out.mode, out.advance ? 1 : 0};
}

DamageNumbersBounceResult session_damage_numbers_bounce(DamageNumbersBounceInput input) {
    Policy::BounceInput in{};
    in.pos_x = input.pos_x;
    in.pos_y = input.pos_y;
    in.anchor_x = input.anchor_x;
    in.anchor_y = input.anchor_y;
    in.vx = input.vx;
    in.vy = input.vy;
    in.mode = input.mode;
    const auto out = session_combat().numbers.bounce(in);
    return {out.pos_x, out.pos_y, out.vy, out.count, out.mode, out.advance ? 1 : 0};
}

DamageNumbersEndResult session_damage_numbers_end(DamageNumbersEndInput input) {
    Policy::EndInput in{};
    in.count = input.count;
    const auto out = session_combat().numbers.end(in);
    return {out.count, out.finish ? 1 : 0};
}

i16 session_damage_numbers_rolling_advance(i16 digit) {
    return session_combat().numbers.rolling_advance(digit);
}

DamageNumbersGlyph session_damage_numbers_rolling_glyph(DamageNumbersGlyphInput input) {
    Policy::GlyphInput in{};
    in.digit = input.digit;
    in.index = input.index;
    in.x = input.x;
    in.y = input.y;
    in.palette = input.palette;
    const auto out = session_combat().numbers.rolling_glyph(in);
    return {out.x, out.y, out.palette, out.value};
}
