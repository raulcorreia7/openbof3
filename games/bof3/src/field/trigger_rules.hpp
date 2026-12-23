#pragma once

#include <bof3/field_triggers.hpp>

namespace bof3::triggers {

constexpr u64 FlagBit(u32 bit) noexcept {
    return u64{1} << bit;
}

inline constexpr u32 kFacingDirectionMask = 7u;

constexpr u8 FacingBit(u32 facing) noexcept {
    return static_cast<u8>(1u << (facing & kFacingDirectionMask));
}

// Direction masks use the eight facing indices shared with area scripts.
inline constexpr u8 kFacingAny = 0xffu;
inline constexpr u8 kFacingNotDown = static_cast<u8>(~(FacingBit(4) | FacingBit(5) | FacingBit(6)));
inline constexpr u8 kFacingLe2 = static_cast<u8>(FacingBit(0) | FacingBit(1) | FacingBit(2));
inline constexpr u8 kFacingGe3 = static_cast<u8>(~kFacingLe2);
inline constexpr u8 kFacingSea = static_cast<u8>(FacingBit(0) | FacingBit(6) | FacingBit(7));
inline constexpr u8 kFacingNotSea = static_cast<u8>(~kFacingSea);

constexpr TriggerEffect BlockingScene(u32 scene, u32 sub_step = 0) noexcept {
    return {.scene = scene, .sub_step = sub_step, .blocks_step = true, .script_active = true};
}

constexpr TriggerEffect StartScene(u32 scene, u32 sub_step = 0) noexcept {
    return {.scene = scene, .sub_step = sub_step, .script_active = true};
}

} // namespace bof3::triggers
