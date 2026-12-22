#pragma once

#include <bof3/domain/party/layout.hpp>
#include <bof3/domain/state/record_io.hpp>
#include <bof3/domain/state/scenario_dispatch.hpp>
#include <bof3/types.hpp>

namespace bof3::domain::party {

inline constexpr u8 kAbilityContextField = 1u;
inline constexpr u8 kAbilityContextBattle = 2u;
inline constexpr u8 kAbilityUsableInField = 0x01u;
inline constexpr u8 kAbilityUsableInBattle = 0x02u;
inline constexpr u8 kAbilitySilenceableHighBit = 0x04u;
inline constexpr u8 kStatusSilenced = 0x10u;
inline constexpr u8 kAbilityDisembowel = 20u;
inline constexpr u8 kAbilityBonebreak = 21u;
inline constexpr u8 kAbilityCelerity = 62u;
inline constexpr u8 kAbilityTrump = 140u;
inline constexpr u8 kAbilityAccession = 151u;
inline constexpr u8 kBattleEncounterElder = 37u;

inline constexpr i32 kHookFuncCanUseAbility = 9;

using HookFuncCanUseFn = i32 (*)(i32 id, i32* out_result, i32 category, i32 char_index, i32 ability_id);
using AbilityCostFn = u8 (*)(u8 char_index, u8 ability_id, u8 mode);

struct CanUseAbilityOps {
    const void* default_abilities = nullptr;
    HookFuncCanUseFn hook_func = nullptr;
    state::TableBaseFn hook_table = nullptr;
    AbilityCostFn get_cost = nullptr;
};

[[nodiscard]] inline bool is_ability_restricted_in_battle(u8 ability_id, u16 ap, const u8* record, const u8* save_data,
                                                          const u8* battle) noexcept {
    if (ability_id == kAbilityDisembowel && record[kCharFatigueOffset] >= 5u) return true;
    if (ability_id == kAbilityBonebreak && state::read_at<u32>(save_data, kSaveBonebreakTimerOffset) != 0u) {
        return true;
    }
    if (ability_id == kAbilityCelerity && state::read_at<u32>(save_data, kSaveCelerityTimerOffset) != 0u) return true;
    if (ability_id == kAbilityTrump && ap != 0u) return true;
    if (ability_id == kAbilityAccession && battle[kBattleEncounterOffset] == kBattleEncounterElder) return true;
    return false;
}

[[nodiscard]] inline bool can_use_ability_battle(u8 char_idx, u8 ability_id, const u8* ability, const u8* save_data,
                                                 const u8* game, const u8* battle, const CanUseAbilityOps& ops) {
    const u8* record = game + (static_cast<usize>(char_idx) * kPartyMemberStride) + kMemberCharOffset;
    const u16 ap = state::read_at<u16>(record, kCharApOffset);
    if (ap < ops.get_cost(char_idx, ability_id, 1u) ||
        (ability[kAbilityTargetFlagsOffset] & kAbilityUsableInBattle) == 0u) {
        return false;
    }
    if ((record[kCharStatusOffset] & kStatusSilenced) != 0u &&
        (ability[kAbilityElementHighOffset] & kAbilitySilenceableHighBit) != 0u) {
        return false;
    }
    return !is_ability_restricted_in_battle(ability_id, ap, record, save_data, battle);
}

// Reports whether character_index may use ability_type in the specified context (0=any, 1=field, 2=battle).
[[nodiscard]] inline u8 can_use_ability(i32 context, i32 character_index, i32 ability_type, const u8* char_slots,
                                        const u8* save_data, const u8* game, const u8* battle,
                                        const CanUseAbilityOps& ops) {
    i32 override_result = 0;
    if (ops.hook_func(kHookFuncCanUseAbility, &override_result, context, character_index, ability_type) != 0) {
        return static_cast<u8>(override_result);
    }
    const u8 ability_id = static_cast<u8>(ability_type);
    if (ability_id == 0u) return 0u;
    const auto* abilities = static_cast<const u8*>(ops.hook_table("spells", ops.default_abilities));
    const u8* ability = abilities + (static_cast<usize>(ability_id) * kAbilityStride);
    const u8 char_idx = static_cast<u8>(character_index);
    const u8 ctx = static_cast<u8>(context);
    if (ctx == kAbilityContextField) {
        const u8 slot = char_slots[save_data[kSaveFieldOrderOffset + char_idx]];
        const u8* record = save_data + kSaveCharactersOffset + (static_cast<usize>(slot) * kCharacterStride);
        if (state::read_at<u16>(record, kCharApOffset) < ops.get_cost(slot, ability_id, 0u)) return 0u;
        return (ability[kAbilityTargetFlagsOffset] & kAbilityUsableInField) != 0u ? 1u : 0u;
    }
    if (ctx == kAbilityContextBattle) {
        return can_use_ability_battle(char_idx, ability_id, ability, save_data, game, battle, ops) ? 1u : 0u;
    }
    return 1u;
}

} // namespace bof3::domain::party
