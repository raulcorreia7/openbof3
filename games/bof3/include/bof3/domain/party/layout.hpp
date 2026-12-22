#pragma once

#include <bof3/types.hpp>

namespace bof3::domain::party {

// Retail table strides and byte offsets verified against LP64 objdump -dr.
inline constexpr usize kItemStride = 0x12u;
inline constexpr usize kItemFlagsOffset = 0x0Cu;
inline constexpr usize kArmorStride = 0x16u;
inline constexpr usize kArmorWeightOffset = 0x0Fu;
inline constexpr usize kArmorPowerOffset = 0x10u;
inline constexpr usize kAccessoryStride = 0x14u;
inline constexpr usize kAccessoryWeightOffset = 0x0Fu;
inline constexpr usize kAbilityStride = 0x14u;
inline constexpr usize kAbilityTargetFlagsOffset = 0x0Cu;
inline constexpr usize kAbilityElementHighOffset = 0x11u;
inline constexpr usize kLevelGrowthStride = 0x08u;
inline constexpr usize kLevelGrowthLevels = 99u;
inline constexpr usize kLevelGrowthCharStride = kLevelGrowthStride * kLevelGrowthLevels;

inline constexpr usize kCharacterStride = 0xA4u;
inline constexpr usize kPartyMemberStride = 0x150u;
inline constexpr usize kPartyMemberSlotCount = 3u;
inline constexpr usize kCharSlotCount = 12u;
inline constexpr usize kFieldOrderSize = 3u;

inline constexpr usize kSaveCharactersOffset = 0x90u;
inline constexpr usize kSaveFieldOrderOffset = 0x682u;
inline constexpr usize kSaveBattleOrderOffset = 0x685u;
inline constexpr usize kSaveAbilityCursorsOffset = 0xC1Cu;
inline constexpr usize kSaveCelerityTimerOffset = 0xC7Cu;
inline constexpr usize kSaveBonebreakTimerOffset = 0xC80u;

inline constexpr usize kCharLevelOffset = 0x06u;
inline constexpr usize kCharPartyFlagsOffset = 0x07u;
inline constexpr usize kCharExpOffset = 0x08u;
inline constexpr usize kCharCurrentHpOffset = 0x0Cu;
inline constexpr usize kCharWeaponOffset = 0x0Eu;
inline constexpr usize kCharShieldOffset = 0x0Fu;
inline constexpr usize kCharHelmetOffset = 0x10u;
inline constexpr usize kCharArmorOffset = 0x11u;
inline constexpr usize kCharAccessory0Offset = 0x12u;
inline constexpr usize kCharAccessory1Offset = 0x13u;
inline constexpr usize kCharStatusOffset = 0x14u;
inline constexpr usize kCharApOffset = 0x16u;
inline constexpr usize kCharWillpowerOffset = 0x18u;
inline constexpr usize kCharInoculationsOffset = 0x19u;
inline constexpr usize kCharFatigueOffset = 0x1Au;
inline constexpr usize kCharMasterIdOffset = 0x1Bu;
inline constexpr usize kCharStatsOffset = 0x1Cu;
inline constexpr usize kCharStatsSize = 0x20u;

inline constexpr usize kStatsMaxHpOffset = 0x00u;
inline constexpr usize kStatsMaxApOffset = 0x02u;
inline constexpr usize kStatsPowerOffset = 0x04u;
inline constexpr usize kStatsDefenseOffset = 0x06u;
inline constexpr usize kStatsAgilityOffset = 0x08u;
inline constexpr usize kStatsIntelligenceOffset = 0x0Au;
inline constexpr usize kStatsUnk0COffset = 0x0Cu;
inline constexpr usize kStatsWillpowerOffset = 0x0Eu;
inline constexpr usize kStatsResistancesOffset = 0x0Fu;
inline constexpr usize kStatsSurpriseOffset = 0x18u;
inline constexpr usize kStatsReprisalOffset = 0x19u;
inline constexpr usize kStatsCriticalOffset = 0x1Au;
inline constexpr usize kStatsEvasionOffset = 0x1Bu;
inline constexpr usize kStatsAccuracyOffset = 0x1Cu;

inline constexpr usize kCharStatsMaxHpOffset = kCharStatsOffset + kStatsMaxHpOffset;
inline constexpr usize kCharStatsMaxApOffset = kCharStatsOffset + kStatsMaxApOffset;
inline constexpr usize kCharStatsPowerOffset = kCharStatsOffset + kStatsPowerOffset;
inline constexpr usize kCharStatsDefenseOffset = kCharStatsOffset + kStatsDefenseOffset;
inline constexpr usize kCharStatsAgilityOffset = kCharStatsOffset + kStatsAgilityOffset;
inline constexpr usize kCharStatsIntelligenceOffset = kCharStatsOffset + kStatsIntelligenceOffset;
inline constexpr usize kCharStatsUnk0COffset = kCharStatsOffset + kStatsUnk0COffset;
inline constexpr usize kCharStatsWillpowerOffset = kCharStatsOffset + kStatsWillpowerOffset;
inline constexpr usize kCharStatsResistancesOffset = kCharStatsOffset + kStatsResistancesOffset;
inline constexpr usize kCharStatsSurpriseOffset = kCharStatsOffset + kStatsSurpriseOffset;
inline constexpr usize kCharStatsAccuracyOffset = kCharStatsOffset + kStatsAccuracyOffset;

inline constexpr usize kCharBaseOffset = 0x3Cu;
inline constexpr usize kCharLevelUpModifiersOffset = 0x85u;

inline constexpr usize kMemberFlagsOffset = 0x00u;
inline constexpr usize kMemberModeOffset = 0x01u;
inline constexpr usize kMemberPosXIntOffset = 0x36u;
inline constexpr usize kMemberPosYIntOffset = 0x3Au;
inline constexpr usize kMemberCharOffset = 0x84u;
inline constexpr usize kGamePartySizeOffset = 0x3F8u;
inline constexpr usize kBattleEncounterOffset = 0x0Au;

inline constexpr usize kResFire = 0u;
inline constexpr usize kResFrost = 1u;
inline constexpr usize kResElectric = 2u;
inline constexpr usize kResEarth = 3u;
inline constexpr usize kResWind = 4u;
inline constexpr usize kResHoly = 5u;
inline constexpr usize kResPsionic = 6u;
inline constexpr usize kResStatus = 7u;
inline constexpr usize kResDeath = 8u;

} // namespace bof3::domain::party
