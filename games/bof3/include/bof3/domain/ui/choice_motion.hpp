#pragma once

#include <bof3/domain/ui/memory_layout.hpp>

#include <array>

namespace bof3::domain::ui {

inline constexpr i16 kChoiceRampStep = 2;
inline constexpr i8 kChoiceBobLimit = 3;
inline constexpr i8 kChoiceStepBobLimit = 2;
inline constexpr i8 kChoiceBlinkLimit = -10;
inline constexpr u16 kChoiceHoldFrames = 15u;
inline constexpr u16 kChoiceStepFrames = 3u;

struct ChoiceMotionEntry {
    u8 mode{};
    i8 scroll_delta{};
    u16 timer{};
};

inline void begin_choice_ramp(u8* msg) noexcept {
    write_at<u16>(msg, kMsgFlagsOffset, static_cast<u16>(read_at<u16>(msg, kMsgFlagsOffset) | kFlagRequestPending));
    if (read_at<u16>(msg, kMsgChoiceTimerOffset) == 0u) {
        write_at<u16>(msg, kMsgChoiceTimerOffset, 1u);
        msg[kMsgChoiceStepOffset] = static_cast<u8>(msg[kMsgChoiceStepOffset] + 1u);
    }
}

inline void step_choice_ramp(u8* msg, u16* window_channel) noexcept {
    if (read_at<u16>(msg, kMsgChoiceTimerOffset) != 0u) {
        return;
    }
    const i16 cur = read_at<i16>(msg, kMsgCueCounterOffset);
    const bool descending = (msg[kMsgChoiceModeOffset] == 2u);
    const i16 delta = descending ? static_cast<i16>(-kChoiceRampStep) : kChoiceRampStep;
    const auto ramp = static_cast<i16>(cur + delta);
    write_at<i16>(msg, kMsgCueCounterOffset, ramp);
    const bool done = descending ? (ramp < 0) : (ramp > 0);
    if (done) {
        write_at<i16>(msg, kMsgCueCounterOffset, 0);
        msg[kMsgChoiceModeOffset] = 0u;
        *window_channel = static_cast<u16>(*window_channel & ~kFlagRequestPending);
    }
    write_at<u16>(msg, kMsgChoiceTimerOffset, 1u);
}

inline void update_choice_ramp(u8* msg, u16* window_channel) noexcept {
    if (msg[kMsgChoiceStepOffset] == 0u) {
        begin_choice_ramp(msg);
    } else {
        step_choice_ramp(msg, window_channel);
    }
    const u16 timer = read_at<u16>(msg, kMsgChoiceTimerOffset);
    if (timer != kChoiceTimerDisabled) {
        write_at<u16>(msg, kMsgChoiceTimerOffset, static_cast<u16>(timer - 1u));
    }
}

inline bool advance_bob_position(u8* msg, i8* bob_offset) noexcept {
    const u8 step = msg[kMsgChoiceStepOffset];
    i8 pos = *bob_offset;
    if (step != 0u) {
        if (pos == kChoiceBobLimit) {
            msg[kMsgChoiceStepOffset] = static_cast<u8>(step - 1u);
            return false;
        }
        *bob_offset = static_cast<i8>(pos + 1);
        return true;
    }
    if (pos == -kChoiceBobLimit) {
        msg[kMsgChoiceStepOffset] = static_cast<u8>(step + 1u);
        return false;
    }
    *bob_offset = static_cast<i8>(pos - 1);
    return true;
}

inline void step_choice_bob(u8* msg, i8* bob_offset, u8* blink_offset) noexcept {
    if (!advance_bob_position(msg, bob_offset)) {
        return;
    }
    const u16 cue_timer = read_at<u16>(msg, kMsgCueTimerOffset);
    if (cue_timer != 0u) {
        write_at<u16>(msg, kMsgCueTimerOffset, static_cast<u16>(cue_timer - 1u));
        return;
    }
    const auto next_blink = static_cast<u8>(*blink_offset + static_cast<u8>(read_at<i16>(msg, kMsgCueCounterOffset)));
    *blink_offset = next_blink;
    const auto signed_blink = static_cast<i8>(next_blink);
    if (signed_blink == 0) {
        write_at<u16>(msg, kMsgCueTimerOffset, kChoiceHoldFrames);
        const u16 timer = read_at<u16>(msg, kMsgChoiceTimerOffset);
        write_at<i16>(msg, kMsgCueCounterOffset, -1);
        if (timer != kChoiceTimerDisabled) {
            write_at<u16>(msg, kMsgChoiceTimerOffset, static_cast<u16>(timer - 1u));
            if (timer == 0u) {
                msg[kMsgChoiceModeOffset] = 0u;
                *blink_offset = 0u;
                *bob_offset = 0;
            }
        }
    } else if (signed_blink == kChoiceBlinkLimit) {
        write_at<u16>(msg, kMsgCueTimerOffset, kChoiceHoldFrames);
        write_at<i16>(msg, kMsgCueCounterOffset, 1);
    } else {
        write_at<u16>(msg, kMsgCueTimerOffset, kChoiceStepFrames);
    }
}

inline void begin_choice_shift(u8* msg) noexcept {
    const auto shifted = static_cast<u16>(read_at<u16>(msg, kMsgCueCounterOffset) << 4);
    write_at<u16>(msg, kMsgCueCounterOffset, shifted);
    write_at<u16>(msg, kMsgCueTimerOffset, read_at<u16>(msg, kMsgChoiceTimerOffset));
    msg[kMsgChoiceStepOffset] = static_cast<u8>(msg[kMsgChoiceStepOffset] + 1u);
}

inline void step_choice_shift(u8* msg, u8* blink_offset) noexcept {
    const u16 cue_timer = read_at<u16>(msg, kMsgCueTimerOffset);
    const auto value = static_cast<u8>(*blink_offset + static_cast<u8>(cue_timer >> 8));
    const auto delta = read_at<i16>(msg, kMsgCueCounterOffset);
    *blink_offset = value;
    write_at<u16>(msg, kMsgCueTimerOffset, static_cast<u16>(cue_timer + delta));
    if (static_cast<i8>(value) >= 0) {
        *blink_offset = 0u;
        msg[kMsgChoiceModeOffset] = 0u;
    }
}

inline void update_choice_shift(u8* msg, u8* blink_offset) noexcept {
    if (msg[kMsgChoiceStepOffset] == 0u) {
        begin_choice_shift(msg);
    } else {
        step_choice_shift(msg, blink_offset);
    }
}

inline void step_choice_down(u8* msg) noexcept {
    const auto value = static_cast<i8>(msg[kMsgChoiceBobOffset]);
    if (value == static_cast<i8>(-kChoiceStepBobLimit)) {
        msg[kMsgChoiceStepOffset] = static_cast<u8>(msg[kMsgChoiceStepOffset] + 1u);
    } else {
        msg[kMsgChoiceBobOffset] = static_cast<u8>(value - 2);
    }
}

inline void step_choice_up(u8* msg) noexcept {
    const auto value = static_cast<i8>(msg[kMsgChoiceBobOffset]);
    if (value == kChoiceStepBobLimit) {
        msg[kMsgChoiceStepOffset] = static_cast<u8>(msg[kMsgChoiceStepOffset] - 1u);
    } else {
        msg[kMsgChoiceBobOffset] = static_cast<u8>(value + 2);
    }
}

inline void update_choice_motion(u8* msg, VoidCallback next_fn, VoidCallback prev_fn) {
    const std::array<VoidCallback, 2u> table{next_fn, prev_fn};
    table[msg[kMsgChoiceStepOffset]]();
    const u16 timer = read_at<u16>(msg, kMsgChoiceTimerOffset);
    if (timer != kChoiceTimerDisabled) {
        const auto next_timer = static_cast<u16>(timer - 1u);
        write_at<u16>(msg, kMsgChoiceTimerOffset, next_timer);
        if (next_timer == 0u) {
            msg[kMsgChoiceModeOffset] = 0u;
        }
    }
}

} // namespace bof3::domain::ui
