#pragma once

#include <bof3/domain/memory_io.hpp>

namespace bof3::domain::menu {

inline constexpr usize kSaveCharactersOffset = 0x90u;
inline constexpr usize kSaveWindowClutOffset = 0x7Bu;
inline constexpr usize kCharStride = 0xA4u;
inline constexpr usize kCharWeaponOffset = 0x0Eu;
inline constexpr usize kCharArmorOffset = 0x11u;
inline constexpr usize kCharApOffset = 0x16u;
inline constexpr usize kCharIntOffset = 0x26u;
inline constexpr usize kCharWhelpIndex = 7u;

inline constexpr usize kMemberStride = 0x150u;
inline constexpr usize kMemberChrOffset = 0x84u;
inline constexpr usize kMemberIndexOffset = 0x14Cu;

inline constexpr u8 kAbilityHeal = 0x46u;
inline constexpr u8 kAbilityNoting80 = 0x80u;
inline constexpr u8 kAbilityRemedy = 0x5Au;
inline constexpr u8 kAbilityRemedySkill = 0x5Bu;
inline constexpr u8 kAbilityCure = 0xA8u;
inline constexpr u8 kStatusPoisoned = 0x20u;
inline constexpr u8 kStatusConfusePoison = 0xA0u;

using AbilityHandler = i32 (*)(i32, i32, i32);

inline constexpr i32 kAbilityResultApplied = 1;
inline constexpr i32 kAbilityResultNoEffect = 4;
inline constexpr i32 kAbilityResultAltApplied = 5;
inline constexpr i32 kHealIntBias = 100;
inline constexpr i32 kHealInt20Divisor = 5;
inline constexpr i32 kHealPercentDenom = 100;
inline constexpr u32 kAbilityHealRangeCount = 6u;
inline constexpr i32 kAbilityHealHandlerBase = 0x45;
inline constexpr i32 kAbilityAltRangeBias = 0x52;
inline constexpr i32 kAbilityAltHandlerBase = 0x53;
inline constexpr u8 kAbilitySlotNoting80 = 7u;
inline constexpr u8 kAbilitySlotRemedy = 8u;
inline constexpr u8 kAbilitySlotCure = 9u;
inline constexpr i32 kHookUserWildcard = 0xFF;

inline i32 ability_result(u8 updated) noexcept {
    return updated != 0u ? kAbilityResultApplied : kAbilityResultNoEffect;
}

inline u16 heal_amount_int20(const u8* save_data, u8 char_index) noexcept {
    const i32 intel =
        read_at<i16>(save_data, kSaveCharactersOffset + static_cast<usize>(char_index) * kCharStride + kCharIntOffset);
    return static_cast<u16>((intel + kHealIntBias) / kHealInt20Divisor);
}

inline u16 heal_amount_int_pct(const u8* save_data, u8 char_index, i32 pct) noexcept {
    const i32 intel =
        read_at<i16>(save_data, kSaveCharactersOffset + static_cast<usize>(char_index) * kCharStride + kCharIntOffset);
    return static_cast<u16>(((intel + kHealIntBias) * pct) / kHealPercentDenom);
}

inline i32 ability_restore_hp_party(const u8* save_data, const u8* game_members, i32 char_index, i32 record_index,
                                    i32 pct, u8 (*count_order)(i32), u8 (*hp_restore)(u32, u16, u32)) noexcept {
    u32 updated = 0u;
    const u8 caster = static_cast<u8>(char_index);
    const u8 rec = static_cast<u8>(record_index);
    for (u8 i = 0u; i < count_order(0); ++i) {
        const u8 target = game_members[static_cast<usize>(i) * kMemberStride + kMemberIndexOffset];
        const u16 amount = heal_amount_int_pct(save_data, caster, pct);
        updated |= hp_restore(target, amount, rec);
    }
    return ability_result(static_cast<u8>(updated & 0xFFu));
}

inline u8 classify_ability_handler(i32 ability_id) noexcept {
    const u8 ability = static_cast<u8>(ability_id);
    const u32 heal_offset = static_cast<u32>(ability_id - static_cast<i32>(kAbilityHeal)) & 0xFFu;
    if (heal_offset < kAbilityHealRangeCount) {
        return static_cast<u8>((ability_id - kAbilityHealHandlerBase) & 0xFF);
    }
    const u32 alt_offset = static_cast<u32>(ability_id + kAbilityAltRangeBias) & 0xFFu;
    if (alt_offset < kAbilityHealRangeCount) {
        return static_cast<u8>((ability_id + kAbilityAltHandlerBase) & 0xFF);
    }
    if (ability == kAbilityRemedy || ability == kAbilityRemedySkill) {
        return kAbilitySlotRemedy;
    }
    if (ability == kAbilityNoting80) {
        return kAbilitySlotNoting80;
    }
    return ability == kAbilityCure ? kAbilitySlotCure : 0u;
}

inline i32 use_menu_ability(u8* save_data, u8* game_members, i32 char_index, i32 target_index, i32 ability_id,
                            i32 use_battle, const AbilityHandler* handlers, u8 (*get_cost)(u32, u32, u32),
                            void (*hook_use)(i32, i32, i32)) noexcept {
    const u8 caster = static_cast<u8>(char_index);
    const u8 target = static_cast<u8>(target_index);
    const u8 ability = static_cast<u8>(ability_id);
    const u8 battle = static_cast<u8>(use_battle);
    u8* const record = (battle != 0u) ? (game_members + static_cast<usize>(caster) * kMemberStride + kMemberChrOffset)
                                      : (save_data + kSaveCharactersOffset + static_cast<usize>(caster) * kCharStride);
    const u16 initial_cost = static_cast<u16>(get_cost(caster, ability, 0u) & 0xFFu);
    if (read_at<u16>(record, kCharApOffset) < initial_cost) {
        return 0;
    }
    const u8 slot = classify_ability_handler(ability_id);
    hook_use(kHookUserWildcard, target, ability);
    const u8 result = static_cast<u8>(handlers[slot](caster, target, battle) & 0xFF);
    if (result == static_cast<u8>(kAbilityResultApplied) || result == static_cast<u8>(kAbilityResultAltApplied)) {
        const u16 ap = read_at<u16>(record, kCharApOffset);
        const u16 spend = static_cast<u16>(get_cost(caster, ability, 0u) & 0xFFu);
        write_at<u16>(record, kCharApOffset, static_cast<u16>(ap - spend));
    }
    return result;
}

} // namespace bof3::domain::menu
