// [bof3:prologue.rules] Source: SCENA00 (emi/scenario/scena00/00 :: Scene_TestStepTrigger / Scene_RunCageEscape)
#include <bof3/story/prologue/cage_escape.hpp>
#include <bof3/story/prologue/mine_triggers.hpp>

#include <utility>

namespace bof3 {

MineTriggers::Effect MineTriggers::Test(u32 area, u32 room, i32 column, std::span<const u8> flags) const noexcept {
    for (const auto& rule : rules) {
        if (area != rule.area || std::cmp_not_equal(column, rule.column)) continue;
        if (rule.room >= 0 && std::cmp_not_equal(room, rule.room)) continue;
        const auto index = rule.flag / 8;
        if (index >= flags.size()) continue;
        const bool set = (flags[index] & (1u << (rule.flag % 8))) != 0;
        if (set == rule.required) return rule.effect;
    }
    return {};
}

CageEscape::Cue CageEscape::Advance(const Input& input) noexcept {
    Cue cue{};
    switch (state.phase) {
    case Enter:
        if (Expired()) {
            state.signal = kSignalStart;
            cue = {Cue::Start, state};
            state.timer = rules.settle;
            state.phase = Settle;
        }
        break;
    case Settle:
        if (state.timer) {
            --state.timer;
        } else {
            state.signal = kSignalPrompt;
            state.phase = Prompt;
            state.timer = rules.timeout;
        }
        break;
    case Prompt:
    case Rock:
        return Press(input);
    case Shake:
        cue = {Cue::Rattle, state};
        if (input.frame % kRattleIntervalFrames == 0)
            cue.direction = static_cast<i32>((input.facing + 1) % kFacingCycleCount);
        if (state.signal == kSignalAwaitDrop) {
            cue.clear_after = true;
            state.phase = AwaitDrop;
        }
        break;
    case AwaitDrop:
        if (state.signal == kSignalFade) state.phase = Fade;
        break;
    case Fade:
        cue = {Cue::FadeOut, state};
        state.phase = Leave;
        break;
    case Leave:
        if (input.window_idle) cue = {Cue::Woods, state};
        break;
    default:
        break;
    }
    return cue;
}

bool CageEscape::Expired() noexcept {
    if (state.timer) --state.timer;
    return state.timer == 0;
}

CageEscape::Cue CageEscape::Press(const Input& input) noexcept {
    const bool pressed = input.up || input.right || input.down || input.left;
    const i32 x = static_cast<i32>(input.right) - static_cast<i32>(input.left);
    const i32 y = static_cast<i32>(input.down) - static_cast<i32>(input.up);
    if (state.phase == Prompt) {
        if (!Expired() && !pressed) return {};
        state.taps = state.idle = 0;
        state.signal = kSignalTilt;
        const Cue start{Cue::Tilt, state, x, y};
        state.phase = Rock;
        state.timer = rules.timeout;
        return start;
    }

    Cue cue{.clear_before = true};
    if (pressed) {
        state.idle = 0;
        state.taps = input.increment(state.taps);
        cue = {Cue::Tilt, state, x, y, input.direction, true};
    } else {
        state.idle = input.increment(state.idle);
        if (state.idle >= rules.reset_after) state.taps = state.idle = 0;
    }
    cue.won = state.taps >= rules.presses;
    if (cue.won || Expired()) {
        state.timer = 0;
        state.signal = kSignalShake;
        state.phase = Shake;
    }
    return cue;
}

} // namespace bof3
