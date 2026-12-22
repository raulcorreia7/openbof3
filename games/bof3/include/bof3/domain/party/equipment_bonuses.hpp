#pragma once

#include <bof3/domain/party/layout.hpp>
#include <bof3/domain/state/scenario_dispatch.hpp>
#include <bof3/types.hpp>

#include <array>

namespace bof3::domain::party {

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

using AddStatFn = void (*)(u16* value, i32 delta);
using AddByteFn = void (*)(u8* value, i32 delta);

struct StatModOps {
    AddStatFn add_stat = nullptr;
    AddByteFn add_resistance = nullptr;
    AddByteFn add_willpower = nullptr;
    AddByteFn add_percent = nullptr;
};

struct ResistanceBonus {
    u8 item_id = 0u;
    usize index = 0u;
    i32 delta = 0;
};

struct StatBonus {
    u8 item_id = 0u;
    usize offset = 0u;
    i32 delta = 0;
};

inline void add_status_resistances(u8* res, i32 delta, const StatModOps& ops) {
    ops.add_resistance(res + kResDeath, delta);
    ops.add_resistance(res + kResPsionic, delta);
    ops.add_resistance(res + kResStatus, delta);
}

inline void apply_armor_elemental_bonus(u8* res, u8 armor_id, const StatModOps& ops) {
    static constexpr std::array<ResistanceBonus, 14> kTable{{
        {kArmorAsbestosArmor, kResFire, 2},
        {kArmorSunMask, kResFire, 2},
        {kArmorFlameShield, kResFire, 2},
        {kArmorMagmaArmor, kResFire, 0},
        {kArmorMagmaArmor, kResFrost, -1},
        {kArmorRobeOfWind, kResElectric, 2},
        {kArmorRobeOfWind, kResEarth, 4},
        {kArmorRobeOfWind, kResWind, 2},
        {kArmorBlizzardMail, kResFrost, 2},
        {kArmorIceShield, kResFrost, 2},
        {kArmorDragonArmor, kResFire, 0},
        {kArmorDragonHelm, kResFire, 0},
        {kArmorDragonShield, kResFire, 0},
        {0u, 0u, 0},
    }};
    for (const auto& entry : kTable) {
        if (entry.item_id == armor_id && entry.item_id != 0u) {
            ops.add_resistance(res + entry.index, entry.delta);
        }
    }
}

inline void apply_armor_resistance_bonus(u8* res, u8 armor_id, const StatModOps& ops) {
    switch (armor_id) {
    case kArmorPhantomDress:
        ops.add_resistance(res + kResHoly, -3);
        add_status_resistances(res, 0, ops);
        return;
    case kArmorHolyRobe:
    case kArmorDianasDress:
    case kArmorSilverTiara:
        add_status_resistances(res, 2, ops);
        return;
    case kArmorMistArmor:
        ops.add_resistance(res + kResHoly, 1);
        add_status_resistances(res, 2, ops);
        return;
    case kArmorForceArmor:
        ops.add_resistance(res + kResPsionic, 0);
        return;
    case kArmorDivineHelm:
        ops.add_resistance(res + kResDeath, 0);
        return;
    case kArmorProtectors:
        ops.add_resistance(res + kResStatus, 2);
        return;
    default:
        apply_armor_elemental_bonus(res, armor_id, ops);
        return;
    }
}

inline void apply_armor_bonus(u8* character, u8 armor_id, const StatModOps& ops) {
    static constexpr std::array<StatBonus, 8> kStats{{
        {kArmorSagesFrock, kCharStatsIntelligenceOffset, 5},
        {kArmorBurglarGarb, kCharStatsAgilityOffset, 5},
        {kArmorLaurel, kCharStatsUnk0COffset, 1},
        {kArmorTigersCap, kCharStatsPowerOffset, 5},
        {kArmorSpikedGauntlets, kCharStatsPowerOffset, 5},
        {kArmorGideonsGarb, kCharStatsPowerOffset, 10},
        {kArmorAriesGloves, kCharStatsPowerOffset, 10},
        {0u, 0u, 0},
    }};
    for (const auto& entry : kStats) {
        if (entry.item_id == armor_id && entry.item_id != 0u) {
            ops.add_stat(reinterpret_cast<u16*>(character + entry.offset), entry.delta);
            return;
        }
    }
    u8* res = character + kCharStatsResistancesOffset;
    if (armor_id == kArmorMindShield) {
        ops.add_resistance(res + kResPsionic, 2);
        ops.add_stat(reinterpret_cast<u16*>(character + kCharStatsIntelligenceOffset), 5);
        return;
    }
    apply_armor_resistance_bonus(res, armor_id, ops);
}

// Applies defense, weight, and special stat/resistance bonuses for shield, helmet, and armor.
inline void apply_armor(u8* character, const void* default_armors, state::TableBaseFn hook_table,
                        const StatModOps& ops) {
    const u8 equipped[] = {
        character[kCharShieldOffset],
        character[kCharHelmetOffset],
        character[kCharArmorOffset],
    };
    auto* defense = reinterpret_cast<u16*>(character + kCharStatsDefenseOffset);
    auto* agility = reinterpret_cast<u16*>(character + kCharStatsAgilityOffset);
    for (u8 armor_id : equipped) {
        const auto* armors = static_cast<const u8*>(hook_table("armors", default_armors));
        const usize off = static_cast<usize>(armor_id) * kArmorStride;
        ops.add_stat(defense, static_cast<i32>(armors[off + kArmorPowerOffset]));
        const auto* armors_w = static_cast<const u8*>(hook_table("armors", default_armors));
        ops.add_stat(agility, -static_cast<i32>(armors_w[off + kArmorWeightOffset]));
        apply_armor_bonus(character, armor_id, ops);
    }
}

inline void apply_accessory_resistance_bonus(u8* res, u8 acc_id, const StatModOps& ops) {
    if (acc_id == kAccIvoryCharm) {
        for (usize r = kResFire; r <= kResDeath; ++r) ops.add_resistance(res + r, 2);
        return;
    }
    static constexpr std::array<ResistanceBonus, 8> kTable{{
        {kAccRingOfIce, kResFrost, 0},
        {kAccRingOfFire, kResFire, 0},
        {kAccThunderRing, kResElectric, 0},
        {kAccTalisman, kResDeath, 1},
        {kAccDiamondRing, kResDeath, 3},
        {kAccLifeSandals, kResStatus, 1},
        {kAccLightBangle, kResStatus, 3},
        {kAccBarrierRing, kResPsionic, 3},
    }};
    for (const auto& entry : kTable) {
        if (entry.item_id == acc_id) {
            ops.add_resistance(res + entry.index, entry.delta);
            return;
        }
    }
}

inline void apply_accessory_bonus(u8* character, u8 acc_id, const StatModOps& ops) {
    static constexpr std::array<StatBonus, 4> kStats{{
        {kAccTitanBelt, kCharStatsPowerOffset, 10},
        {kAccHighBoots, kCharStatsDefenseOffset, 5},
        {kAccSpeedBoots, kCharStatsAgilityOffset, 10},
        {kAccWisdomRing, kCharStatsIntelligenceOffset, 30},
    }};
    for (const auto& entry : kStats) {
        if (entry.item_id == acc_id) {
            ops.add_stat(reinterpret_cast<u16*>(character + entry.offset), entry.delta);
            return;
        }
    }
    if (acc_id == kAccLionsBelt) {
        ops.add_willpower(character + kCharStatsWillpowerOffset, 10);
    } else if (acc_id == kAccHawksRing) {
        ops.add_percent(character + kCharStatsSurpriseOffset, 20);
    } else if (acc_id == kAccArtemisCap) {
        ops.add_percent(character + kCharStatsAccuracyOffset, 10);
    } else {
        apply_accessory_resistance_bonus(character + kCharStatsResistancesOffset, acc_id, ops);
    }
}

// Applies weight and special stat/resistance bonuses for both equipped accessory slots.
inline void apply_accessories(u8* character, const void* default_accessories, state::TableBaseFn hook_table,
                              const StatModOps& ops) {
    const std::array<u8, 2> equipped = {
        character[kCharAccessory0Offset],
        character[kCharAccessory1Offset],
    };
    auto* agility = reinterpret_cast<u16*>(character + kCharStatsAgilityOffset);
    for (u8 acc_id : equipped) {
        const auto* accs = static_cast<const u8*>(hook_table("accessories", default_accessories));
        const usize off = static_cast<usize>(acc_id) * kAccessoryStride;
        ops.add_stat(agility, -static_cast<i32>(accs[off + kAccessoryWeightOffset]));
        apply_accessory_bonus(character, acc_id, ops);
    }
}

} // namespace bof3::domain::party
