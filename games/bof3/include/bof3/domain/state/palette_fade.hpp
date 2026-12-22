#pragma once

#include <bof3/domain/state/record_io.hpp>
#include <bof3/domain/state/scenario_dispatch.hpp>
#include <bof3/types.hpp>

namespace bof3::domain::state {

inline constexpr usize kFadeActorFlagsOffset = 0x00u;
inline constexpr usize kFadeActorModeOffset = 0x01u;
inline constexpr usize kFadeActorVars0Offset = 0x03u;
inline constexpr usize kFadeActorVars1Offset = 0x04u;
inline constexpr usize kFadeActorInteractionFlagsOffset = 0x84u;
inline constexpr usize kFadeActorSlotOffset = 0xA3u;

inline constexpr usize kPaletteFadeStride = 0x10u;
inline constexpr usize kPaletteFadeOffsetROffset = 0x02u;
inline constexpr usize kPaletteFadeOffsetGOffset = 0x03u;
inline constexpr usize kPaletteFadeOffsetBOffset = 0x04u;
inline constexpr usize kPaletteFadeTargetOffset = 0x08u;
inline constexpr usize kPaletteFadeCount = 32u;
inline constexpr u8 kColorChannelMax = 0x1Fu;

inline constexpr u8 kActorFlagHidden = 0x40u;
inline constexpr u8 kActorInteractionPending = 0x01u;
inline constexpr u8 kActorInteractionFadeWhite = 0x02u;
inline constexpr u8 kActorInteractionFadeBlack = 0x04u;
inline constexpr usize kFadeStepHandlerCount = 2u;
inline constexpr u8 kFadeStepStart = 0u;
inline constexpr u8 kFadeStepUpdate = 1u;

using FreeFadeFn = void (*)(u8);
using AllocFadeFn = u8 (*)(u8*, i32, i32, i32, i32);

[[nodiscard]] inline u8* fade_slot_ptr(u8* fades, usize slot) noexcept {
    return fades + slot * kPaletteFadeStride;
}

inline void finish_fade_actor(u8* self, u8* flag_actor, u8 clear_mask) noexcept {
    const u8 flags = read_at<u8>(flag_actor, kFadeActorInteractionFlagsOffset);
    write_at<u8>(flag_actor, kFadeActorInteractionFlagsOffset, static_cast<u8>(flags & ~clear_mask));
    write_at<u8>(self, kFadeActorModeOffset, read_at<u8>(self, kFadeActorVars0Offset));
    write_at<u8>(self, kFadeActorVars1Offset, kFadeStepStart);
}

inline i32 step_fade_channel(u8* entry, usize offset, bool towards_black) noexcept {
    u8 channel = read_at<u8>(entry, offset);
    if (towards_black) {
        if (channel < kColorChannelMax) ++channel;
    } else if (channel != 0u) {
        --channel;
    }
    write_at<u8>(entry, offset, channel);
    return static_cast<i32>(channel);
}

inline void guard_and_dispatch_fade(u8* self, u8* current_actor, u8* fades, u8 clear_mask, const VoidFn* handlers,
                                    FreeFadeFn free_fade) {
    const u8 step = read_at<u8>(self, kFadeActorVars1Offset);
    if (step >= kFadeStepHandlerCount) {
        const u8 slot = read_at<u8>(current_actor, kFadeActorSlotOffset);
        if (slot < kPaletteFadeCount) {
            const void* target = read_at<const void*>(fade_slot_ptr(fades, slot), kPaletteFadeTargetOffset);
            if (target == self) free_fade(slot);
        }
        finish_fade_actor(self, current_actor, clear_mask);
        return;
    }
    handlers[step]();
}

inline void fade_start_white(u8* self, u8* current_actor, AllocFadeFn alloc_fade) {
    const u8 slot = alloc_fade(self, kColorChannelMax, kColorChannelMax, kColorChannelMax, 1);
    write_at<u8>(current_actor, kFadeActorSlotOffset, slot);
    const u8 flags = read_at<u8>(self, kFadeActorFlagsOffset);
    write_at<u8>(self, kFadeActorFlagsOffset, static_cast<u8>(flags & ~kActorFlagHidden));
    write_at<u8>(self, kFadeActorVars1Offset, kFadeStepUpdate);
}

inline void fade_update_white(u8* self, u8* current_actor, u8* fades, FreeFadeFn free_fade) {
    const u8 slot = read_at<u8>(current_actor, kFadeActorSlotOffset);
    u8* entry = fade_slot_ptr(fades, slot);
    const i32 sum = step_fade_channel(entry, kPaletteFadeOffsetROffset, false) +
                    step_fade_channel(entry, kPaletteFadeOffsetGOffset, false) +
                    step_fade_channel(entry, kPaletteFadeOffsetBOffset, false);
    if (sum == 0) {
        free_fade(slot);
        finish_fade_actor(self, current_actor, kActorInteractionFadeWhite);
    }
}

inline void fade_start_black(u8* self, u8* current_actor, AllocFadeFn alloc_fade) {
    const u8 slot = alloc_fade(self, 0, 0, 0, 1);
    write_at<u8>(current_actor, kFadeActorSlotOffset, slot);
    write_at<u8>(self, kFadeActorVars1Offset, kFadeStepUpdate);
}

inline void fade_update_black(u8* self, u8* current_actor, u8* work_actor, u8* fades, FreeFadeFn free_fade) {
    const u8 slot = read_at<u8>(current_actor, kFadeActorSlotOffset);
    u8* entry = fade_slot_ptr(fades, slot);
    const i32 sum = step_fade_channel(entry, kPaletteFadeOffsetROffset, true) +
                    step_fade_channel(entry, kPaletteFadeOffsetGOffset, true) +
                    step_fade_channel(entry, kPaletteFadeOffsetBOffset, true);
    if (sum == 3 * kColorChannelMax) {
        free_fade(slot);
        finish_fade_actor(self, work_actor, kActorInteractionFadeBlack);
    }
}

} // namespace bof3::domain::state
