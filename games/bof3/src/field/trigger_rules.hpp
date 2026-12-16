#pragma once

#include <bof3/field_triggers.hpp>

namespace bof3::triggers {

constexpr u64 flag_bit(u32 bit) noexcept {
    return u64{1} << bit;
}

constexpr u8 facing_bit(u32 facing) noexcept {
    return static_cast<u8>(1u << (facing & 7u));
}

// Direction masks use the eight facing indices shared with area scripts.
inline constexpr u8 kFacingAny = 0xffu;
inline constexpr u8 kFacingNotDown = static_cast<u8>(~(facing_bit(4) | facing_bit(5) | facing_bit(6)));
inline constexpr u8 kFacingLe2 = static_cast<u8>(facing_bit(0) | facing_bit(1) | facing_bit(2));
inline constexpr u8 kFacingGe3 = static_cast<u8>(~kFacingLe2);
inline constexpr u8 kFacingSea = static_cast<u8>(facing_bit(0) | facing_bit(6) | facing_bit(7));
inline constexpr u8 kFacingNotSea = static_cast<u8>(~kFacingSea);

constexpr TriggerEffect blocking_scene(u32 scene, u32 sub_step = 0) noexcept {
    return {.scene = scene, .sub_step = sub_step, .blocks_step = true, .script_active = true};
}

constexpr TriggerEffect start_scene(u32 scene, u32 sub_step = 0) noexcept {
    return {.scene = scene, .sub_step = sub_step, .script_active = true};
}

} // namespace bof3::triggers
