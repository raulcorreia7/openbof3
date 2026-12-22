#pragma once

#include <bof3/types.hpp>

namespace bof3::domain::bmagic {

inline constexpr usize kEnemyModeOffset = 0x01u;
inline constexpr usize kEnemyStride = 0x138u;
inline constexpr usize kPartyModeOffset = 0x01u;
inline constexpr usize kPartyStride = 0x150u;
inline constexpr usize kBattleEnemySlotCount = 8u;
inline constexpr usize kEnemyBaseSlot = 3u;
inline constexpr usize kPartySlotCount = 3u;
inline constexpr u8 kBattlerModeBusy = 6u;

inline constexpr usize kVitalizePoolCount = 160u;
inline constexpr usize kVitalizePoolStride = 0x30u;
inline constexpr usize kVitalizeHeaderBytes = 5u;
inline constexpr u8 kEffectAllocNone = 0xFFu;

inline constexpr u8 kEffectActiveBit = 1u;
inline constexpr u32 kByteMask = 0xFFu;

inline u32 alloc_vitalize_effect(u8* pool) noexcept {
    for (usize i = 0u; i < kVitalizePoolCount; ++i) {
        u8* const slot = pool + i * kVitalizePoolStride;
        if ((slot[0] & kEffectActiveBit) == 0u) {
            slot[0] = static_cast<u8>(slot[0] | kEffectActiveBit);
            return static_cast<u32>(i);
        }
    }
    return kEffectAllocNone;
}

inline void clear_vitalize_orbit_header(u8* header) noexcept {
    for (usize i = 0u; i < kVitalizeHeaderBytes; ++i) {
        header[i] = 0u;
    }
}

inline u8 count_vitalize_busy(const u8* enemy_battlers, const u8* party_members, u8 (*slot_is_blocked)(u32)) noexcept {
    u32 count = 0u;
    for (usize i = 0u; i < kBattleEnemySlotCount; ++i) {
        const usize slot = i + kEnemyBaseSlot;
        if ((slot_is_blocked(static_cast<u32>(slot & kByteMask)) & kByteMask) == 0u && slot < kBattleEnemySlotCount &&
            enemy_battlers[slot * kEnemyStride + kEnemyModeOffset] == kBattlerModeBusy) {
            ++count;
        }
    }
    for (usize i = 0u; i < kPartySlotCount; ++i) {
        if ((slot_is_blocked(static_cast<u32>(i & kByteMask)) & kByteMask) == 0u &&
            party_members[i * kPartyStride + kPartyModeOffset] == kBattlerModeBusy) {
            ++count;
        }
    }
    return static_cast<u8>(count);
}

} // namespace bof3::domain::bmagic
