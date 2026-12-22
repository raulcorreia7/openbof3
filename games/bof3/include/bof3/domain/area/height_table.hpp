#pragma once

#include <bof3/domain/memory_io.hpp>

namespace bof3::domain::area {

inline constexpr usize kEntityMax = 30u;
inline constexpr usize kActorStride = 0xA8u;
inline constexpr usize kActorFlagsOffset = 0x00u;
inline constexpr usize kActorModeOffset = 0x01u;
inline constexpr usize kActorVars3Offset = 0x06u;
inline constexpr usize kActorOptionFlagsOffset = 0x07u;
inline constexpr usize kActorDirectionOffset = 0x08u;
inline constexpr usize kActorTimerOffset = 0x09u;
inline constexpr usize kActorInteractionFlagsOffset = 0x84u;
inline constexpr usize kActorMoveModeOffset = 0x88u;
inline constexpr usize kActorTargetDirOffset = 0x89u;
inline constexpr usize kActorRoll90Offset = 0xA0u;

inline constexpr u8 kActorFlagInUse = 1u << 0;
inline constexpr u8 kActorFlagStepMove = 1u << 4;
inline constexpr u8 kActorOptKeepFacing = 1u << 1;
inline constexpr u8 kActorOptRouteLocked = 1u << 3;
inline constexpr u8 kActorOptWaitStream = 1u << 5;
inline constexpr u8 kActorIntPending = 1u << 0;
inline constexpr u8 kActorIntMoving = 1u << 3;
inline constexpr u8 kActorIntScriptRequest = 1u << 4;
inline constexpr u8 kActorIntScriptPending = 1u << 5;
inline constexpr u8 kActorModeTurn = 10u;
inline constexpr u16 kWalkLeaderSwitchActive = 1u << 10;
inline constexpr usize kBundleHeightOffsetField = 0x2Au;
inline constexpr isize kBundleSectionWordBytes = 4;

inline void set_area_height(u8* bundle, i32 x, i32 y, u8 value) noexcept {
    const u16 height_offset = read_at<u16>(bundle, kBundleHeightOffsetField);
    const u8 width = bundle[0];
    const isize idx =
        static_cast<isize>(height_offset) * kBundleSectionWordBytes + static_cast<i16>(x) + static_cast<i16>(y) * width;
    bundle[idx] = value;
}

} // namespace bof3::domain::area
