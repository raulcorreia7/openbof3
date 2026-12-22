#pragma once

#include <bof3/types.hpp>

#include <cstring>

namespace bof3::area {

// Verified LP64 Actor offsets shared by screen slides and floor quads.
inline constexpr usize kActorStepOffset = 0x02u;
inline constexpr usize kActorScreenYOffset = 0x30u;

inline constexpr u8 kGameRequestIdle = 0u;
inline constexpr u16 kAreaSeSlideDone = 0x201u;
inline constexpr i16 kSlideStepHalf = 0x10;
inline constexpr i16 kSlideStepFull = 0x20;

template <typename T> inline T read_at(const u8* base, usize offset) noexcept {
    T value{};
    std::memcpy(&value, base + offset, sizeof(T));
    return value;
}

template <typename T> inline void write_at(u8* base, usize offset, T value) noexcept {
    std::memcpy(base + offset, &value, sizeof(T));
}

inline i16 wrap_i16(i32 value) noexcept {
    return static_cast<i16>(static_cast<u16>(value));
}

enum class SlideDirection : u8 {
    Down = 0u,
    Up = 1u,
};

inline void slide_screen_step(u8* actor, u8 game_request, i16 delta, SlideDirection direction, void (*play_se)(u16),
                              void (*update_fn)()) {
    const i16 next_y = wrap_i16(static_cast<i32>(read_at<i16>(actor, kActorScreenYOffset)) + delta);
    write_at<i16>(actor, kActorScreenYOffset, next_y);
    const bool done = (direction == SlideDirection::Up) ? (next_y >= 0) : (next_y <= 0);
    if (done) {
        if (game_request == kGameRequestIdle) {
            play_se(kAreaSeSlideDone);
        }
        actor[kActorStepOffset] = 1u;
    }
    update_fn();
}

} // namespace bof3::area
