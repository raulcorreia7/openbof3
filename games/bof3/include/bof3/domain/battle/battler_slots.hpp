#pragma once

#include <bof3/domain/party/layout.hpp>
#include <bof3/types.hpp>

#include <cstring>

namespace bof3::domain::battle {

// Clears the four header state bytes (offsets +1..+4) of one battle party slot.
inline void battlers_clear_state(i32 character_index, u8* game) noexcept {
    u8* member = game + (static_cast<usize>(static_cast<u8>(character_index)) * party::kPartyMemberStride);
    std::memset(member + party::kMemberModeOffset, 0, 4u);
}

// Clears header flags and state bytes for all three battle party slots.
inline void battlers_reset(u8* game) noexcept {
    for (usize i = 0; i < party::kPartyMemberSlotCount; ++i) {
        game[i * party::kPartyMemberStride + party::kMemberFlagsOffset] = 0u;
        battlers_clear_state(static_cast<i32>(i), game);
    }
}

// Clears state bytes for each battle party slot whose active flag byte is non-zero.
inline void battlers_clear_active(u8* game) noexcept {
    for (usize i = 0; i < party::kPartyMemberSlotCount; ++i) {
        if (game[i * party::kPartyMemberStride + party::kMemberFlagsOffset] != 0u) {
            battlers_clear_state(static_cast<i32>(i), game);
        }
    }
}

} // namespace bof3::domain::battle
