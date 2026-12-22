#pragma once

#include <bof3/domain/world/field_layout.hpp>

namespace bof3::domain::world {

using HeightReadStepFn = i32 (*)(i32, i32, i32);
using HeightReadFn = void (*)(i32, i32);

inline constexpr usize kScratchByte0Offset = 0x00u;
inline constexpr usize kScratchWord2Offset = 0x08u;
inline constexpr usize kScratchWord3Offset = 0x0Cu;
inline constexpr u8 kFacingUpRight = 2u;
inline constexpr u8 kFacingDownLeft = 6u;
inline constexpr i16 kWalkHeightStepMax = 0x41;

enum class WalkTileKind : u8 {
    Blocked = 0,
    Open = 1,
    BlockedAlt = 2,
    Step = 3,
    Blocked4 = 4,
    Blocked5 = 5,
    EdgeA = 6,
    EdgeB = 7,
};

[[nodiscard]] inline i32 resolve_walk_tile_result(u8* self, const u8* scratchpad, u8 saved, i32 masked, i32 next_x,
                                                  i32 next_y, HeightReadStepFn read_step, HeightReadFn read_height) {
    switch (static_cast<WalkTileKind>(masked)) {
    case WalkTileKind::Blocked:
    case WalkTileKind::BlockedAlt:
    case WalkTileKind::Blocked4:
    case WalkTileKind::Blocked5:
        return 1;
    case WalkTileKind::Step: {
        const i32 res = read_step(next_x, next_y, saved);
        if (scratchpad[kScratchByte0Offset] != 0u) {
            if (static_cast<i16>(res) >= kWalkHeightStepMax) {
                write_at<u8>(self, kActorDirectionOffset, saved);
                return 1;
            }
            read_height(next_x, next_y);
        }
        return 0;
    }
    case WalkTileKind::EdgeA:
        return 5;
    case WalkTileKind::EdgeB:
        return 6;
    default:
        return 0;
    }
}

[[nodiscard]] inline i32 check_party_walk_step(u8* self, const u8* game, u8* scratchpad, const u8* route_speed_scale,
                                               const FacingOffset32* facing_offsets, I32Fn get_walk_type,
                                               HeightReadStepFn read_step, HeightReadFn read_height) {
    const auto saved = read_at<u8>(self, kActorDirectionOffset);
    const i32 type = get_walk_type();
    const u8 base_timer = (saved == kFacingUpRight || saved == kFacingDownLeft) ? 32u : 16u;
    const auto* current = read_at<const u8*>(game, kGameCurrentOffset);
    const auto rate = read_at<u8>(route_speed_scale, read_at<u8>(current, kPartyMemberFieldCounterOffset));
    const u8 timer = rate != 0u ? static_cast<u8>(base_timer / rate) : base_timer;
    write_at<u8>(self, kActorTimerOffset, timer);
    const i32 scale = read_at<u8>(self, kActorVoiceFlagsRawOffset) == 0u ? 1 : 2;
    const i32 next_x = read_at<i32>(self, kActorPosXOffset) + facing_offsets[saved].x * rate * timer * scale;
    const i32 next_y = read_at<i32>(self, kActorPosYOffset) + facing_offsets[saved].y * rate * timer * scale;
    write_at<i32>(scratchpad, kScratchWord2Offset, next_x);
    write_at<i32>(scratchpad, kScratchWord3Offset, next_y);
    return resolve_walk_tile_result(self, scratchpad, saved, type & 0xFF, next_x, next_y, read_step, read_height);
}

} // namespace bof3::domain::world
