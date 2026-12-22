#pragma once

#include <bof3/types.hpp>

#include <array>
#include <cstddef>
#include <cstring>

namespace bof3::party_equip {

// Verified LP64 g_Game.members[0..2].header.flags layout (stride 0x150, ACTOR_FLAG_HIDDEN = 0x40).
inline constexpr std::size_t kBattleMemberStride = 0x150u;
inline constexpr std::size_t kBattleMemberCount = 3u;
inline constexpr u8 kActorFlagHidden = 0x40u;

// Pointer-free Character / SaveData / Weapon offsets verified against decomp headers and objdump -dr.
inline constexpr std::size_t kSaveCharactersOffset = 0x90u;
inline constexpr std::size_t kCharacterSize = 0xA4u;
inline constexpr std::size_t kCharacterEquipOffset = 0x0Eu;
inline constexpr std::size_t kEquipPatchBytes = 6u;
inline constexpr std::size_t kPreviewStatCount = 4u;

inline constexpr std::size_t kStatsPowerOffset = 0x20u;
inline constexpr std::size_t kStatsDefenseOffset = 0x22u;
inline constexpr std::size_t kStatsAgilityOffset = 0x24u;
inline constexpr std::size_t kStatsIntelligenceOffset = 0x26u;
inline constexpr std::size_t kStatsResStatusOffset = 0x32u;
inline constexpr std::size_t kStatsResDeathOffset = 0x33u;
inline constexpr std::size_t kStatsSurpriseOffset = 0x34u;
inline constexpr std::size_t kStatsCriticalOffset = 0x36u;
inline constexpr std::size_t kStatsAccuracyOffset = 0x38u;

inline constexpr std::size_t kWeaponStride = 0x18u;
inline constexpr std::size_t kWeaponWeightOffset = 0x10u;
inline constexpr std::size_t kWeaponPowerOffset = 0x12u;

// Special weapon IDs from include/game/item.h.
inline constexpr u8 kWeaponDeadlyBlade = 13u;
inline constexpr u8 kWeaponSeekingSword = 21u;
inline constexpr u8 kWeaponAshurasSword = 26u;
inline constexpr u8 kWeaponMagicianRod = 32u;
inline constexpr u8 kWeaponBerylRod = 37u;
inline constexpr u8 kWeaponBlessedStaff = 39u;
inline constexpr u8 kWeaponOuroboros = 40u;
inline constexpr u8 kWeaponGunginir = 52u;
inline constexpr u8 kWeaponThievesKnife = 65u;
inline constexpr u8 kWeaponSlicer = 67u;
inline constexpr u8 kWeaponLifestealer = 68u;
inline constexpr u8 kWeaponHomingBomb = 77u;

using RebuildStatsFn = void (*)(u8* character);
using HookTableBaseFn = void* (*)(const char* name, const volatile void* default_base);
using AddStatFn = i16 (*)(u16* value, i32 change);
using AddPercentFn = u32 (*)(u8* value, u8 delta);
using AddResistanceFn = i32 (*)(u8* counter, i32 delta);

// Clears ACTOR_FLAG_HIDDEN on the three battle party member headers.
inline void battlers_show(u8* game_members, std::size_t stride = kBattleMemberStride) noexcept {
    for (std::size_t i = 0u; i < kBattleMemberCount; ++i) {
        game_members[i * stride] = static_cast<u8>(game_members[i * stride] & static_cast<u8>(~kActorFlagHidden));
    }
}

// Sets ACTOR_FLAG_HIDDEN on the three battle party member headers.
inline void battlers_hide(u8* game_members, std::size_t stride = kBattleMemberStride) noexcept {
    for (std::size_t i = 0u; i < kBattleMemberCount; ++i) {
        game_members[i * stride] = static_cast<u8>(game_members[i * stride] | kActorFlagHidden);
    }
}

// Copies one Character record, applies the 6-byte equipment patch, rebuilds stats on the copy,
// and writes comparison flags (0=equal, 2=lower, 3=higher) and preview values for
// [power, defense, intelligence, agility] in that exact retail order.
inline void preview_equip_stats(const u8* save_data, i32 index, const u8* patch, u8* flags, u16* values,
                                RebuildStatsFn rebuild_stats) {
    static constexpr std::array<std::size_t, kPreviewStatCount> kStatOffsets{
        kStatsPowerOffset,
        kStatsDefenseOffset,
        kStatsIntelligenceOffset,
        kStatsAgilityOffset,
    };

    const std::size_t record_offset =
        kSaveCharactersOffset + (static_cast<std::size_t>(static_cast<u32>(index) & 0xFFu) * kCharacterSize);
    const u8* record = save_data + record_offset;

    std::array<u8, kCharacterSize> copy{};
    std::memcpy(copy.data(), record, kCharacterSize);
    std::memcpy(copy.data() + kCharacterEquipOffset, patch, kEquipPatchBytes);
    rebuild_stats(copy.data());

    for (std::size_t i = 0u; i < kPreviewStatCount; ++i) {
        u16 org_val = 0u;
        u16 new_val = 0u;
        std::memcpy(&org_val, record + kStatOffsets[i], sizeof(u16));
        std::memcpy(&new_val, copy.data() + kStatOffsets[i], sizeof(u16));
        u8 flag = 0u;
        if (org_val < new_val) {
            flag = 3u;
        }
        if (org_val > new_val) {
            flag = 2u;
        }
        flags[i] = flag;
        values[i] = new_val;
    }
}

// Applies weapon base power/weight (calling hook_table_base("weapons", default_weapons) twice
// in the exact retail order) plus special per-weapon stat/percent/resistance bonuses.
inline void apply_weapon(u8* character, const volatile void* default_weapons, HookTableBaseFn hook_table_base,
                         AddStatFn add_stat, AddPercentFn add_percent, AddResistanceFn add_resistance) {
    const u8 type = character[kCharacterEquipOffset];
    const std::size_t weapon_offset = static_cast<std::size_t>(type) * kWeaponStride;

    const auto* weapons_power = static_cast<const u8*>(hook_table_base("weapons", default_weapons));
    add_stat(reinterpret_cast<u16*>(character + kStatsPowerOffset),
             static_cast<i32>(weapons_power[weapon_offset + kWeaponPowerOffset]));

    const auto* weapons_weight = static_cast<const u8*>(hook_table_base("weapons", default_weapons));
    add_stat(reinterpret_cast<u16*>(character + kStatsAgilityOffset),
             -static_cast<i32>(weapons_weight[weapon_offset + kWeaponWeightOffset]));

    switch (type) {
        case kWeaponDeadlyBlade:
            (void)add_percent(character + kStatsCriticalOffset, 8u);
            break;
        case kWeaponSeekingSword:
            (void)add_stat(reinterpret_cast<u16*>(character + kStatsDefenseOffset), 5);
            (void)add_stat(reinterpret_cast<u16*>(character + kStatsAgilityOffset), 5);
            (void)add_stat(reinterpret_cast<u16*>(character + kStatsIntelligenceOffset), 5);
            break;
        case kWeaponAshurasSword:
            (void)add_resistance(character + kStatsResDeathOffset, 3);
            break;
        case kWeaponMagicianRod:
            (void)add_stat(reinterpret_cast<u16*>(character + kStatsIntelligenceOffset), 3);
            break;
        case kWeaponBerylRod:
            (void)add_stat(reinterpret_cast<u16*>(character + kStatsIntelligenceOffset), 5);
            break;
        case kWeaponBlessedStaff:
            (void)add_resistance(character + kStatsResDeathOffset, 1);
            break;
        case kWeaponOuroboros:
            (void)add_stat(reinterpret_cast<u16*>(character + kStatsIntelligenceOffset), 10);
            (void)add_resistance(character + kStatsResDeathOffset, 1);
            (void)add_resistance(character + kStatsResStatusOffset, 1);
            break;
        case kWeaponGunginir:
            (void)add_percent(character + kStatsAccuracyOffset, 10u);
            break;
        case kWeaponThievesKnife:
            (void)add_percent(character + kStatsSurpriseOffset, 5u);
            (void)add_percent(character + kStatsCriticalOffset, 4u);
            break;
        case kWeaponSlicer:
            (void)add_percent(character + kStatsCriticalOffset, 8u);
            break;
        case kWeaponLifestealer:
            (void)add_resistance(character + kStatsResDeathOffset, 3);
            break;
        case kWeaponHomingBomb:
            (void)add_percent(character + kStatsAccuracyOffset, 30u);
            break;
        default:
            break;
    }
}

} // namespace bof3::party_equip
