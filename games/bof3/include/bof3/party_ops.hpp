#pragma once

#include <bof3/types.hpp>

#include <array>
#include <cstddef>
#include <cstring>

namespace bof3::party_ops {

// Retail table strides and byte offsets verified against LP64 objdump -dr.
inline constexpr std::size_t kItemStride = 0x12u;
inline constexpr std::size_t kItemFlagsOffset = 0x0Cu;
inline constexpr std::size_t kArmorStride = 0x16u;
inline constexpr std::size_t kArmorWeightOffset = 0x0Fu;
inline constexpr std::size_t kArmorPowerOffset = 0x10u;
inline constexpr std::size_t kAccessoryStride = 0x14u;
inline constexpr std::size_t kAccessoryWeightOffset = 0x0Fu;
inline constexpr std::size_t kAbilityStride = 0x14u;
inline constexpr std::size_t kAbilityTargetFlagsOffset = 0x0Cu;
inline constexpr std::size_t kAbilityElementHighOffset = 0x11u;
inline constexpr std::size_t kLevelGrowthStride = 0x08u;
inline constexpr std::size_t kLevelGrowthLevels = 99u;
inline constexpr std::size_t kLevelGrowthCharStride = kLevelGrowthStride * kLevelGrowthLevels;

inline constexpr std::size_t kCharacterStride = 0xA4u;
inline constexpr std::size_t kPartyMemberStride = 0x150u;
inline constexpr std::size_t kPartyMemberSlotCount = 3u;
inline constexpr std::size_t kCharSlotCount = 12u;
inline constexpr std::size_t kFieldOrderSize = 3u;

inline constexpr std::size_t kSaveCharactersOffset = 0x90u;
inline constexpr std::size_t kSaveFieldOrderOffset = 0x682u;
inline constexpr std::size_t kSaveBattleOrderOffset = 0x685u;
inline constexpr std::size_t kSaveAbilityCursorsOffset = 0xC1Cu;
inline constexpr std::size_t kSaveBonebreakTimerOffset = 0xC7Cu;
inline constexpr std::size_t kSaveCelerityTimerOffset = 0xC80u;

inline constexpr std::size_t kCharLevelOffset = 0x06u;
inline constexpr std::size_t kCharPartyFlagsOffset = 0x07u;
inline constexpr std::size_t kCharExpOffset = 0x08u;
inline constexpr std::size_t kCharHpOffset = 0x0Cu;
inline constexpr std::size_t kCharWeaponOffset = 0x0Eu;
inline constexpr std::size_t kCharShieldOffset = 0x0Fu;
inline constexpr std::size_t kCharHelmetOffset = 0x10u;
inline constexpr std::size_t kCharArmorOffset = 0x11u;
inline constexpr std::size_t kCharAccessory0Offset = 0x12u;
inline constexpr std::size_t kCharAccessory1Offset = 0x13u;
inline constexpr std::size_t kCharStatusOffset = 0x14u;
inline constexpr std::size_t kCharApOffset = 0x16u;
inline constexpr std::size_t kCharWillpowerOffset = 0x18u;
inline constexpr std::size_t kCharFatigueOffset = 0x1Au;
inline constexpr std::size_t kCharStatsMaxHpOffset = 0x1Cu;
inline constexpr std::size_t kCharStatsMaxApOffset = 0x1Eu;
inline constexpr std::size_t kCharStatsPowerOffset = 0x20u;
inline constexpr std::size_t kCharStatsDefenseOffset = 0x22u;
inline constexpr std::size_t kCharStatsAgilityOffset = 0x24u;
inline constexpr std::size_t kCharStatsIntelligenceOffset = 0x26u;
inline constexpr std::size_t kCharStatsUnk0COffset = 0x28u;
inline constexpr std::size_t kCharStatsWillpowerOffset = 0x2Au;
inline constexpr std::size_t kCharStatsResistancesOffset = 0x2Bu;
inline constexpr std::size_t kCharStatsSurpriseOffset = 0x34u;
inline constexpr std::size_t kCharStatsAccuracyOffset = 0x38u;
inline constexpr std::size_t kCharBaseOffset = 0x3Cu;
inline constexpr std::size_t kCharLevelUpModifiersOffset = 0x85u;

inline constexpr std::size_t kMemberFlagsOffset = 0x00u;
inline constexpr std::size_t kMemberModeOffset = 0x01u;
inline constexpr std::size_t kMemberPosXIntOffset = 0x36u;
inline constexpr std::size_t kMemberPosYIntOffset = 0x3Au;
inline constexpr std::size_t kMemberCharOffset = 0x84u;
inline constexpr std::size_t kGamePartySizeOffset = 0x3F8u;
inline constexpr std::size_t kBattleEncounterOffset = 0x0Au;

// Retail enum values from decomp include/game/*.h and include/battle/records.h.
inline constexpr u8 kItemCategoryItem = 0u;
inline constexpr u8 kItemNothing = 0u;
inline constexpr u8 kItemFaerieTiara = 87u;
inline constexpr u8 kItemTargetBoth = 0x01u;
inline constexpr u8 kItemTargetSelectable = 0x02u;
inline constexpr u8 kItemUnsellable = 0x08u;
inline constexpr u8 kFaerieTiaraCellCode = 0xAEu;

inline constexpr u8 kItemTestTargetBoth = 1u;
inline constexpr u8 kItemTestSelectable = 2u;
inline constexpr u8 kItemTestSellable = 3u;
inline constexpr u8 kItemTestEquippable = 4u;

inline constexpr u8 kEquipGroupWeapon = 1u;
inline constexpr u8 kEquipGroupArmor = 2u;
inline constexpr u8 kEquipGroupAccessory = 3u;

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

inline constexpr std::size_t kResFire = 0u;
inline constexpr std::size_t kResFrost = 1u;
inline constexpr std::size_t kResElectric = 2u;
inline constexpr std::size_t kResEarth = 3u;
inline constexpr std::size_t kResWind = 4u;
inline constexpr std::size_t kResHoly = 5u;
inline constexpr std::size_t kResPsionic = 6u;
inline constexpr std::size_t kResStatus = 7u;
inline constexpr std::size_t kResDeath = 8u;

inline constexpr u8 kArmorAsbestosArmor = 12u;
inline constexpr u8 kArmorMagmaArmor = 15u;
inline constexpr u8 kArmorRobeOfWind = 17u;
inline constexpr u8 kArmorPhantomDress = 19u;
inline constexpr u8 kArmorBlizzardMail = 20u;
inline constexpr u8 kArmorSagesFrock = 22u;
inline constexpr u8 kArmorHolyRobe = 24u;
inline constexpr u8 kArmorBurglarGarb = 25u;
inline constexpr u8 kArmorForceArmor = 27u;
inline constexpr u8 kArmorGideonsGarb = 28u;
inline constexpr u8 kArmorDianasDress = 29u;
inline constexpr u8 kArmorDragonArmor = 30u;
inline constexpr u8 kArmorMistArmor = 32u;
inline constexpr u8 kArmorLaurel = 40u;
inline constexpr u8 kArmorTigersCap = 44u;
inline constexpr u8 kArmorSunMask = 45u;
inline constexpr u8 kArmorSilverTiara = 47u;
inline constexpr u8 kArmorDivineHelm = 48u;
inline constexpr u8 kArmorDragonHelm = 49u;
inline constexpr u8 kArmorFlameShield = 57u;
inline constexpr u8 kArmorIceShield = 59u;
inline constexpr u8 kArmorSpikedGauntlets = 60u;
inline constexpr u8 kArmorProtectors = 62u;
inline constexpr u8 kArmorMindShield = 64u;
inline constexpr u8 kArmorDragonShield = 65u;
inline constexpr u8 kArmorAriesGloves = 66u;

inline constexpr u8 kAccTitanBelt = 1u;
inline constexpr u8 kAccHighBoots = 2u;
inline constexpr u8 kAccSpeedBoots = 3u;
inline constexpr u8 kAccWisdomRing = 4u;
inline constexpr u8 kAccLionsBelt = 5u;
inline constexpr u8 kAccRingOfIce = 10u;
inline constexpr u8 kAccRingOfFire = 11u;
inline constexpr u8 kAccThunderRing = 12u;
inline constexpr u8 kAccTalisman = 13u;
inline constexpr u8 kAccDiamondRing = 14u;
inline constexpr u8 kAccLifeSandals = 15u;
inline constexpr u8 kAccLightBangle = 16u;
inline constexpr u8 kAccBarrierRing = 17u;
inline constexpr u8 kAccHawksRing = 18u;
inline constexpr u8 kAccArtemisCap = 19u;
inline constexpr u8 kAccIvoryCharm = 23u;

inline constexpr i32 kHookFuncApplyLevelUps = 4;
inline constexpr i32 kHookFuncCanUseAbility = 9;
inline constexpr i32 kHookCapHp = 4;
inline constexpr i32 kHookCapAp = 5;
inline constexpr i32 kHookCapStat = 6;
inline constexpr i32 kHookLevelStatGain = 19;

using TableBaseFn = void* (*)(const char* name, const volatile void* default_base);
using HookCapFn = i64 (*)(const char* name, i64 default_cap);
using HookCapValueFn = i64 (*)(i32 id, i64 value);
using HookGainValueFn = i64 (*)(i32 id, i64 value, i32 char_id, i32 level, i32 stat_idx);
using HookFuncLevelUpFn = i32 (*)(i32 id, i32 char_id);
using HookFuncCanUseFn = i32 (*)(i32 id, i32* out_result, i32 category, i32 char_index, i32 ability_id);
using GetItemFlagsFn = u32 (*)(u32 category, u32 item_id);
using GetItemEquipFn = u8 (*)(u8 category, u8 item_id);
using CellCodeFn = u8 (*)(i32 x, i32 y);
using AbilityCostFn = u8 (*)(u8 char_index, u8 ability_id, u8 mode);
using AddStatFn = void (*)(u16* value, i32 delta);
using AddByteFn = void (*)(u8* value, i32 delta);
using GainStatFn = u16 (*)(u16 current, i32 gain, u32 cap);
using AddAbilityFn = void (*)(u8 ability_id, u8 char_id, u8 flag0, u8 flag1);
using RebuildStatsFn = void (*)(u8* character);

struct ItemPassOps {
    const void* default_items = nullptr;
    TableBaseFn hook_table = nullptr;
    GetItemFlagsFn get_flags = nullptr;
    GetItemEquipFn get_equipability = nullptr;
    CellCodeFn cell_code = nullptr;
};

struct CanUseAbilityOps {
    const void* default_abilities = nullptr;
    HookFuncCanUseFn hook_func = nullptr;
    TableBaseFn hook_table = nullptr;
    AbilityCostFn get_cost = nullptr;
};

struct LevelUpOps {
    const void* default_growth = nullptr;
    HookFuncLevelUpFn hook_func = nullptr;
    TableBaseFn hook_table = nullptr;
    HookCapFn hook_cap = nullptr;
    HookCapValueFn hook_cap_value = nullptr;
    HookGainValueFn hook_gain = nullptr;
    GainStatFn gain_hp = nullptr;
    GainStatFn gain_ap = nullptr;
    GainStatFn gain_stat = nullptr;
    AddAbilityFn add_ability = nullptr;
    RebuildStatsFn rebuild_stats = nullptr;
};

struct StatModOps {
    AddStatFn add_stat = nullptr;
    AddByteFn add_resistance = nullptr;
    AddByteFn add_willpower = nullptr;
    AddByteFn add_percent = nullptr;
};

[[nodiscard]] inline i16 read_i16(const u8* ptr) noexcept {
    i16 value = 0;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

[[nodiscard]] inline u16 read_u16(const u8* ptr) noexcept {
    u16 value = 0u;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

inline void write_u16(u8* ptr, u16 value) noexcept {
    std::memcpy(ptr, &value, sizeof(value));
}

[[nodiscard]] inline u32 read_u32(const u8* ptr) noexcept {
    u32 value = 0u;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

// Evaluates item filter predicates used by menus and shops.
[[nodiscard]] inline bool item_passes_test(u8 test, u8 character_id, u8 category, u8 item_id, const u8* game,
                                           const ItemPassOps& ops) {
    if (item_id == kItemNothing) {
        return false;
    }
    switch (test) {
        case kItemTestTargetBoth: {
            if (category != kItemCategoryItem) {
                return false;
            }
            const auto* items = static_cast<const u8*>(ops.hook_table("items", ops.default_items));
            if ((items[(static_cast<std::size_t>(item_id) * kItemStride) + kItemFlagsOffset] & kItemTargetBoth) == 0u) {
                return false;
            }
            if (item_id != kItemFaerieTiara) {
                return true;
            }
            return ops.cell_code(read_i16(game + kMemberPosXIntOffset), read_i16(game + kMemberPosYIntOffset)) ==
                   kFaerieTiaraCellCode;
        }
        case kItemTestSelectable:
            return (ops.get_flags(category, item_id) & kItemTargetSelectable) != 0u;
        case kItemTestSellable:
            return (ops.get_flags(category, item_id) & kItemUnsellable) == 0u;
        case kItemTestEquippable:
            return ((static_cast<i32>(ops.get_equipability(category, item_id)) >> character_id) & 1) != 0;
        default:
            return true;
    }
}

// Counts how many equipment slots in equip_group hold item_id for character_index.
[[nodiscard]] inline i32 count_equipped(i32 character_index, i32 equip_group, i32 item_id, const u8* char_slots,
                                        const u8* save_data) noexcept {
    const u8 slot = char_slots[static_cast<u8>(character_index)];
    const u8* record = save_data + kSaveCharactersOffset + (static_cast<std::size_t>(slot) * kCharacterStride);
    const u8 target = static_cast<u8>(item_id);
    i32 count = 0;
    switch (static_cast<u8>(equip_group)) {
        case kEquipGroupWeapon:
            count = (record[kCharWeaponOffset] == target) ? 1 : 0;
            break;
        case kEquipGroupArmor:
            count += (record[kCharShieldOffset] == target) ? 1 : 0;
            count += (record[kCharHelmetOffset] == target) ? 1 : 0;
            count += (record[kCharArmorOffset] == target) ? 1 : 0;
            break;
        case kEquipGroupAccessory:
            count += (record[kCharAccessory0Offset] == target) ? 1 : 0;
            count += (record[kCharAccessory1Offset] == target) ? 1 : 0;
            break;
        default:
            break;
    }
    return count & 0xFF;
}

// Clears the four header state bytes (offsets +1..+4) of one battle party slot.
inline void battlers_clear_state(i32 character_index, u8* game) noexcept {
    u8* member = game + (static_cast<std::size_t>(static_cast<u8>(character_index)) * kPartyMemberStride);
    std::memset(member + kMemberModeOffset, 0, 4u);
}

// Clears header flags and state bytes for all three battle party slots.
inline void battlers_reset(u8* game) noexcept {
    for (std::size_t i = 0; i < kPartyMemberSlotCount; ++i) {
        game[i * kPartyMemberStride + kMemberFlagsOffset] = 0u;
        battlers_clear_state(static_cast<i32>(i), game);
    }
}

// Clears state bytes for each battle party slot whose active flag byte is non-zero.
inline void battlers_clear_active(u8* game) noexcept {
    for (std::size_t i = 0; i < kPartyMemberSlotCount; ++i) {
        if (game[i * kPartyMemberStride + kMemberFlagsOffset] != 0u) {
            battlers_clear_state(static_cast<i32>(i), game);
        }
    }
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
    if (ability_id == 0u) {
        return 0u;
    }
    const auto* abilities = static_cast<const u8*>(ops.hook_table("spells", ops.default_abilities));
    const u8* ability = abilities + (static_cast<std::size_t>(ability_id) * kAbilityStride);
    const u8 char_idx = static_cast<u8>(character_index);
    const u8 ctx = static_cast<u8>(context);

    if (ctx == kAbilityContextField) {
        const u8 slot = char_slots[save_data[kSaveFieldOrderOffset + char_idx]];
        const u8* record = save_data + kSaveCharactersOffset + (static_cast<std::size_t>(slot) * kCharacterStride);
        if (read_u16(record + kCharApOffset) < ops.get_cost(slot, ability_id, 0u)) {
            return 0u;
        }
        return (ability[kAbilityTargetFlagsOffset] & kAbilityUsableInField) != 0u ? 1u : 0u;
    }
    if (ctx == kAbilityContextBattle) {
        const u8* record = game + (static_cast<std::size_t>(char_idx) * kPartyMemberStride) + kMemberCharOffset;
        const u16 ap = read_u16(record + kCharApOffset);
        if (ap < ops.get_cost(char_idx, ability_id, 1u)) {
            return 0u;
        }
        if ((ability[kAbilityTargetFlagsOffset] & kAbilityUsableInBattle) == 0u) {
            return 0u;
        }
        if ((record[kCharStatusOffset] & kStatusSilenced) != 0u &&
            (ability[kAbilityElementHighOffset] & kAbilitySilenceableHighBit) != 0u) {
            return 0u;
        }
        if (ability_id == kAbilityDisembowel && record[kCharFatigueOffset] >= 5u) {
            return 0u;
        }
        if (ability_id == kAbilityBonebreak && read_u32(save_data + kSaveBonebreakTimerOffset) != 0u) {
            return 0u;
        }
        if (ability_id == kAbilityCelerity && read_u32(save_data + kSaveCelerityTimerOffset) != 0u) {
            return 0u;
        }
        if (ability_id == kAbilityTrump && ap != 0u) {
            return 0u;
        }
        if (ability_id == kAbilityAccession && battle[kBattleEncounterOffset] == kBattleEncounterElder) {
            return 0u;
        }
    }
    return 1u;
}

inline void apply_armor_bonus(u8* character, u8 armor_id, const StatModOps& ops) {
    auto* agility = reinterpret_cast<u16*>(character + kCharStatsAgilityOffset);
    auto* power = reinterpret_cast<u16*>(character + kCharStatsPowerOffset);
    auto* intelligence = reinterpret_cast<u16*>(character + kCharStatsIntelligenceOffset);
    auto* unk0c = reinterpret_cast<u16*>(character + kCharStatsUnk0COffset);
    u8* res = character + kCharStatsResistancesOffset;
    switch (armor_id) {
        case kArmorAsbestosArmor:
        case kArmorSunMask:
        case kArmorFlameShield:
            ops.add_resistance(res + kResFire, 2);
            break;
        case kArmorMagmaArmor:
            ops.add_resistance(res + kResFire, 0);
            ops.add_resistance(res + kResFrost, -1);
            break;
        case kArmorRobeOfWind:
            ops.add_resistance(res + kResElectric, 2);
            ops.add_resistance(res + kResEarth, 4);
            ops.add_resistance(res + kResWind, 2);
            break;
        case kArmorPhantomDress:
            ops.add_resistance(res + kResHoly, -3);
            ops.add_resistance(res + kResDeath, 0);
            ops.add_resistance(res + kResStatus, 0);
            ops.add_resistance(res + kResPsionic, 0);
            break;
        case kArmorBlizzardMail:
        case kArmorIceShield:
            ops.add_resistance(res + kResFrost, 2);
            break;
        case kArmorSagesFrock:
            ops.add_stat(intelligence, 5);
            break;
        case kArmorHolyRobe:
        case kArmorDianasDress:
        case kArmorSilverTiara:
            ops.add_resistance(res + kResDeath, 2);
            ops.add_resistance(res + kResPsionic, 2);
            ops.add_resistance(res + kResStatus, 2);
            break;
        case kArmorBurglarGarb:
            ops.add_stat(agility, 5);
            break;
        case kArmorForceArmor:
            ops.add_resistance(res + kResPsionic, 0);
            break;
        case kArmorMistArmor:
            ops.add_resistance(res + kResHoly, 1);
            ops.add_resistance(res + kResDeath, 2);
            ops.add_resistance(res + kResPsionic, 2);
            ops.add_resistance(res + kResStatus, 2);
            break;
        case kArmorLaurel:
            ops.add_stat(unk0c, 1);
            break;
        case kArmorTigersCap:
        case kArmorSpikedGauntlets:
            ops.add_stat(power, 5);
            break;
        case kArmorDivineHelm:
            ops.add_resistance(res + kResDeath, 0);
            break;
        case kArmorProtectors:
            ops.add_resistance(res + kResStatus, 2);
            break;
        case kArmorMindShield:
            ops.add_resistance(res + kResPsionic, 2);
            ops.add_stat(intelligence, 5);
            break;
        case kArmorDragonArmor:
        case kArmorDragonHelm:
        case kArmorDragonShield:
            ops.add_resistance(res + kResFire, 0);
            break;
        case kArmorGideonsGarb:
        case kArmorAriesGloves:
            ops.add_stat(power, 10);
            break;
        default:
            break;
    }
}

// Applies defense, weight, and special stat/resistance bonuses for shield, helmet, and armor.
inline void apply_armor(u8* character, const void* default_armors, TableBaseFn hook_table, const StatModOps& ops) {
    const std::array<u8, 3> equipped = {
        character[kCharShieldOffset],
        character[kCharHelmetOffset],
        character[kCharArmorOffset],
    };
    auto* defense = reinterpret_cast<u16*>(character + kCharStatsDefenseOffset);
    auto* agility = reinterpret_cast<u16*>(character + kCharStatsAgilityOffset);
    for (u8 armor_id : equipped) {
        const auto* armors = static_cast<const u8*>(hook_table("armors", default_armors));
        const std::size_t off = static_cast<std::size_t>(armor_id) * kArmorStride;
        ops.add_stat(defense, static_cast<i32>(armors[off + kArmorPowerOffset]));
        const auto* armors_w = static_cast<const u8*>(hook_table("armors", default_armors));
        ops.add_stat(agility, -static_cast<i32>(armors_w[off + kArmorWeightOffset]));
        apply_armor_bonus(character, armor_id, ops);
    }
}

inline void apply_accessory_bonus(u8* character, u8 acc_id, const StatModOps& ops) {
    u8* res = character + kCharStatsResistancesOffset;
    switch (acc_id) {
        case kAccTitanBelt:
            ops.add_stat(reinterpret_cast<u16*>(character + kCharStatsPowerOffset), 10);
            break;
        case kAccHighBoots:
            ops.add_stat(reinterpret_cast<u16*>(character + kCharStatsDefenseOffset), 5);
            break;
        case kAccSpeedBoots:
            ops.add_stat(reinterpret_cast<u16*>(character + kCharStatsAgilityOffset), 10);
            break;
        case kAccWisdomRing:
            ops.add_stat(reinterpret_cast<u16*>(character + kCharStatsIntelligenceOffset), 30);
            break;
        case kAccLionsBelt:
            ops.add_willpower(character + kCharStatsWillpowerOffset, 10);
            break;
        case kAccRingOfIce:
            ops.add_resistance(res + kResFrost, 0);
            break;
        case kAccRingOfFire:
            ops.add_resistance(res + kResFire, 0);
            break;
        case kAccThunderRing:
            ops.add_resistance(res + kResElectric, 0);
            break;
        case kAccTalisman:
            ops.add_resistance(res + kResDeath, 1);
            break;
        case kAccDiamondRing:
            ops.add_resistance(res + kResDeath, 3);
            break;
        case kAccLifeSandals:
            ops.add_resistance(res + kResStatus, 1);
            break;
        case kAccLightBangle:
            ops.add_resistance(res + kResStatus, 3);
            break;
        case kAccBarrierRing:
            ops.add_resistance(res + kResPsionic, 3);
            break;
        case kAccHawksRing:
            ops.add_percent(character + kCharStatsSurpriseOffset, 20);
            break;
        case kAccArtemisCap:
            ops.add_percent(character + kCharStatsAccuracyOffset, 10);
            break;
        case kAccIvoryCharm:
            for (std::size_t r = kResFire; r <= kResDeath; ++r) {
                ops.add_resistance(res + r, 2);
            }
            break;
        default:
            break;
    }
}

// Applies weight and special stat/resistance bonuses for both equipped accessory slots.
inline void apply_accessories(u8* character, const void* default_accessories, TableBaseFn hook_table,
                              const StatModOps& ops) {
    const std::array<u8, 2> equipped = {
        character[kCharAccessory0Offset],
        character[kCharAccessory1Offset],
    };
    auto* agility = reinterpret_cast<u16*>(character + kCharStatsAgilityOffset);
    for (u8 acc_id : equipped) {
        const auto* accs = static_cast<const u8*>(hook_table("accessories", default_accessories));
        const std::size_t off = static_cast<std::size_t>(acc_id) * kAccessoryStride;
        ops.add_stat(agility, -static_cast<i32>(accs[off + kAccessoryWeightOffset]));
        apply_accessory_bonus(character, acc_id, ops);
    }
}

// Applies all pending level-ups for char_id, preserving every hook call and order.
inline void apply_level_ups(i32 char_id, u8* save_data, const LevelUpOps& ops) {
    if (ops.hook_func(kHookFuncApplyLevelUps, char_id) != 0) {
        return;
    }
    const u8 cid = static_cast<u8>(char_id);
    u8* record = save_data + kSaveCharactersOffset + (static_cast<std::size_t>(cid) * kCharacterStride);
    const std::size_t growth_char_off = static_cast<std::size_t>(cid) * kLevelGrowthCharStride;
    const i32 exp = static_cast<i32>(read_u32(record + kCharExpOffset));

    i32 exp_sum = 0;
    u8 new_level = 1u;
    while (static_cast<i64>(new_level) < ops.hook_cap("level", static_cast<i64>(kLevelGrowthLevels))) {
        const auto* table = static_cast<const u8*>(ops.hook_table("level_growth", ops.default_growth));
        exp_sum += read_u16(table + growth_char_off + (static_cast<std::size_t>(new_level) * kLevelGrowthStride));
        if (exp < exp_sum) {
            break;
        }
        ++new_level;
    }

    const u8 current_level = record[kCharLevelOffset];
    if (static_cast<i64>(current_level) == ops.hook_cap("level", static_cast<i64>(kLevelGrowthLevels)) ||
        static_cast<i32>(new_level) - static_cast<i32>(current_level) <= 0) {
        return;
    }

    static constexpr std::array<const char*, 6> kCapNames = {"hp", "ap", "stat", "stat", "stat", "stat"};
    static constexpr std::array<i32, 6> kCapHookIds = {kHookCapHp, kHookCapAp, kHookCapStat,
                                                       kHookCapStat, kHookCapStat, kHookCapStat};

    for (u8 level = current_level; level < new_level; ++level) {
        const std::size_t row_off = growth_char_off + (static_cast<std::size_t>(level) * kLevelGrowthStride);
        for (i32 stat_idx = 0; stat_idx < 6; ++stat_idx) {
            const auto* table = static_cast<const u8*>(ops.hook_table("level_growth", ops.default_growth));
            const u8* row = table + row_off;
            i32 growth = 0;
            if (stat_idx == 0) {
                growth = row[2];
            } else if (stat_idx == 1) {
                growth = row[3];
            } else if (stat_idx == 2) {
                growth = row[4] >> 4;
            } else if (stat_idx == 3) {
                growth = row[4] & 0x0F;
            } else if (stat_idx == 4) {
                growth = row[5] >> 4;
            } else {
                growth = row[5] & 0x0F;
            }
            const i32 mod = static_cast<i8>(record[kCharLevelUpModifiersOffset + static_cast<std::size_t>(stat_idx)]);
            const i64 hooked = ops.hook_gain(kHookLevelStatGain, static_cast<i64>(growth + mod),
                                             static_cast<i32>(cid), static_cast<i32>(level), stat_idx);
            const i64 cap_raw = ops.hook_cap(kCapNames[static_cast<std::size_t>(stat_idx)], 999);
            const i64 cap = ops.hook_cap_value(kCapHookIds[static_cast<std::size_t>(stat_idx)], cap_raw);
            const i32 clamped = (hooked < 0) ? 0 : static_cast<i32>(hooked);
            u8* stat_ptr = record + kCharBaseOffset + (static_cast<std::size_t>(stat_idx) * sizeof(u16));
            const u16 current_val = read_u16(stat_ptr);
            u16 next_val = 0u;
            if (stat_idx == 0) {
                next_val = ops.gain_hp(current_val, clamped, static_cast<u32>(cap));
            } else if (stat_idx == 1) {
                next_val = ops.gain_ap(current_val, clamped, static_cast<u32>(cap));
            } else {
                next_val = ops.gain_stat(current_val, clamped, static_cast<u32>(cap));
            }
            write_u16(stat_ptr, next_val);
        }
        const auto* table_a = static_cast<const u8*>(ops.hook_table("level_growth", ops.default_growth));
        ops.add_ability(table_a[row_off + 6u], cid, 0u, 0u);
        const auto* table_b = static_cast<const u8*>(ops.hook_table("level_growth", ops.default_growth));
        ops.add_ability(table_b[row_off + 7u], cid, 0u, 0u);
    }

    record[kCharLevelOffset] = new_level;
    ops.rebuild_stats(record);
}

// Rebuilds stats and restores HP/AP/willpower for all recruited characters, then copies active party rows.
inline void rebuild_party_stats(u8* save_data, u8* game, const u8* char_slots, RebuildStatsFn rebuild_stats) {
    for (std::size_t i = 0; i < kCharSlotCount; ++i) {
        u8* record = save_data + kSaveCharactersOffset + (i * kCharacterStride);
        if ((record[kCharPartyFlagsOffset] & 0x01u) != 0u) {
            record[kCharFatigueOffset] = 0u;
            rebuild_stats(record);
            std::memset(record + kCharStatusOffset, 0, sizeof(u32));
            record[kCharWillpowerOffset] = record[kCharStatsWillpowerOffset];
            write_u16(record + kCharHpOffset, read_u16(record + kCharStatsMaxHpOffset));
            write_u16(record + kCharApOffset, read_u16(record + kCharStatsMaxApOffset));
        }
    }
    const i16 party_size = static_cast<i16>(game[kGamePartySizeOffset]);
    if (party_size > 0) {
        for (i32 i = 0; i < static_cast<i32>(game[kGamePartySizeOffset]); ++i) {
            const u8 slot = char_slots[save_data[kSaveFieldOrderOffset + static_cast<std::size_t>(i)]];
            const u8* src = save_data + kSaveCharactersOffset + (static_cast<std::size_t>(slot) * kCharacterStride);
            u8* dst = game + kMemberCharOffset + (static_cast<std::size_t>(i) * kPartyMemberStride);
            std::memcpy(dst, src, kCharacterStride);
        }
    }
}

// Zeroes the 3x3 battle ability cursor table in save data.
inline void clear_battle_ability_cursors(u8* save_data) noexcept {
    std::memset(save_data + kSaveAbilityCursorsOffset, 0, 9u);
}

} // namespace bof3::party_ops
