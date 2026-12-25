#include <bof3/assets/formats/records.hpp>

#include "retail_tables_internal.hpp"

#include <array>
#include <utility>

namespace bof3::assets::import {
namespace {

using bof3::assets::formats::ShopCategory;

constexpr u32 kElemFire = 1u << 0;
constexpr u32 kElemFrost = 1u << 1;
constexpr u32 kElemElectric = 1u << 2;
constexpr u32 kElemEarth = 1u << 3;
constexpr u32 kElemWind = 1u << 4;
constexpr u32 kElemHoly = 1u << 5;
constexpr u32 kElemPsionic = 1u << 6;
constexpr u32 kElemStatus = 1u << 7;
constexpr u32 kElemDeath = 1u << 8;
constexpr u32 kElemAll = (1u << 9) - 1u;

// Upper flag bits (>= 0x100) preserve the low GAME.EMI flags byte.
constexpr u32 kFlagApCostQuarterOff = 1u << 8;
constexpr u32 kFlagApCostHalf = 1u << 9;
constexpr u32 kFlagEncounterDown = 1u << 10;
constexpr u32 kFlagEncounterUp = 1u << 11;
constexpr u32 kFlagAutoRevive = 1u << 12;
constexpr u32 kFlagAllResistAmbushGuard = 1u << 13;
constexpr u32 kFlagShopDiscount = 1u << 14;
constexpr u32 kFlagHpRegen = 1u << 15;
constexpr u32 kFlagCombatRateBonus = 1u << 16;

struct EquipmentModifier {
    u32 id = 0;
    i32 pwr = 0;
    i32 def = 0;
    i32 agl = 0;
    i32 intl = 0;
    u32 elements = 0;
    u32 flags = 0;
};

constexpr std::array<EquipmentModifier, 12> kWeaponModifiers{{
    {13u, 0, 0, 0, 0, 0, kFlagCombatRateBonus},      // Deadly Blade
    {21u, 0, 5, 5, 5, 0, 0},                         // SeekingSword
    {26u, 0, 0, 0, 0, kElemDeath, 0},                // AshurasSword
    {32u, 0, 0, 0, 3, 0, 0},                         // Magician Rod
    {37u, 0, 0, 0, 5, 0, 0},                         // Beryl Rod
    {39u, 0, 0, 0, 0, kElemDeath, 0},                // BlessedStaff
    {40u, 0, 0, 0, 10, kElemStatus | kElemDeath, 0}, // Ouroboros
    {52u, 0, 0, 0, 0, 0, kFlagCombatRateBonus},      // Gunginir
    {65u, 0, 0, 0, 0, 0, kFlagCombatRateBonus},      // ThievesKnife
    {67u, 0, 0, 0, 0, 0, kFlagCombatRateBonus},      // Slicer
    {68u, 0, 0, 0, 0, kElemDeath, 0},                // Lifestealer
    {77u, 0, 0, 0, 0, 0, kFlagCombatRateBonus},      // Homing Bomb
}};

constexpr std::array<EquipmentModifier, 26> kArmorModifiers{{
    {12u, 0, 0, 0, 0, kElemFire, 0},                                           // AsbestosArmr
    {15u, 0, 0, 0, 0, kElemFire, 0},                                           // Magma Armor
    {17u, 0, 0, 0, 0, kElemElectric | kElemEarth | kElemWind, 0},              // Robe of Wind
    {19u, 0, 0, 0, 0, kElemPsionic | kElemStatus | kElemDeath, 0},             // PhantomDress
    {20u, 0, 0, 0, 0, kElemFrost, 0},                                          // BlizzardMail
    {22u, 0, 0, 0, 5, 0, 0},                                                   // Sage's Frock
    {24u, 0, 0, 0, 0, kElemPsionic | kElemStatus | kElemDeath, 0},             // Holy Robe
    {25u, 0, 0, 5, 0, 0, 0},                                                   // Burglar Garb
    {27u, 0, 0, 0, 0, kElemPsionic, 0},                                        // Force Armor
    {28u, 10, 0, 0, 0, 0, 0},                                                  // Gideon'sGarb
    {29u, 0, 0, 0, 0, kElemPsionic | kElemStatus | kElemDeath, 0},             // Diana'sDress
    {30u, 0, 0, 0, 0, kElemFire, 0},                                           // Dragon Armor
    {31u, 0, 0, 0, 0, 0, kFlagHpRegen},                                        // Life Armor
    {32u, 0, 0, 0, 0, kElemHoly | kElemPsionic | kElemStatus | kElemDeath, 0}, // Mist Armor
    {44u, 5, 0, 0, 0, 0, 0},                                                   // Tiger's Cap
    {45u, 0, 0, 0, 0, kElemFire, 0},                                           // Sun Mask
    {47u, 0, 0, 0, 0, kElemPsionic | kElemStatus | kElemDeath, 0},             // Silver Tiara
    {48u, 0, 0, 0, 0, kElemDeath, 0},                                          // Divine Helm
    {49u, 0, 0, 0, 0, kElemFire, 0},                                           // Dragon Helm
    {57u, 0, 0, 0, 0, kElemFire, 0},                                           // Flame Shield
    {59u, 0, 0, 0, 0, kElemFrost, 0},                                          // Ice Shield
    {60u, 5, 0, 0, 0, 0, 0},                                                   // SpikedGntlts
    {62u, 0, 0, 0, 0, kElemStatus, 0},                                         // Protectors
    {64u, 0, 0, 0, 5, kElemPsionic, 0},                                        // Mind Shield
    {65u, 0, 0, 0, 0, kElemFire, 0},                                           // DragonShield
    {66u, 10, 0, 0, 0, 0, 0},                                                  // Aries Gloves
}};

constexpr std::array<EquipmentModifier, 26> kAccessoryModifiers{{
    {1u, 10, 0, 0, 0, 0, 0},                                // Titan Belt
    {2u, 0, 5, 0, 0, 0, 0},                                 // High Boots
    {3u, 0, 0, 10, 0, 0, 0},                                // Speed Boots
    {4u, 0, 0, 0, 30, 0, 0},                                // Wisdom Ring
    {5u, 0, 0, 0, 0, 0, kFlagCombatRateBonus},              // Lion's Belt
    {6u, 0, 0, 0, 0, 0, kFlagCombatRateBonus},              // Dream Ring
    {8u, 0, 0, 0, 0, 0, kFlagCombatRateBonus},              // Balance Ring
    {9u, 0, 0, 0, 0, 0, kFlagCombatRateBonus},              // Bat Amulet
    {10u, 0, 0, 0, 0, kElemFrost, 0},                       // Ring of Ice
    {11u, 0, 0, 0, 0, kElemFire, 0},                        // Ring of Fire
    {12u, 0, 0, 0, 0, kElemElectric, 0},                    // Thunder Ring
    {13u, 0, 0, 0, 0, kElemDeath, 0},                       // Talisman
    {14u, 0, 0, 0, 0, kElemDeath, 0},                       // Diamond Ring
    {15u, 0, 0, 0, 0, kElemStatus, 0},                      // Life Sandals
    {16u, 0, 0, 0, 0, kElemStatus, 0},                      // Light Bangle
    {17u, 0, 0, 0, 0, kElemPsionic, 0},                     // Barrier Ring
    {18u, 0, 0, 0, 0, 0, kFlagCombatRateBonus},             // Hawk's Ring
    {19u, 0, 0, 0, 0, 0, kFlagCombatRateBonus},             // Artemis' Cap
    {20u, 0, 0, 0, 0, 0, kFlagEncounterUp},                 // Bell Collar
    {21u, 0, 0, 0, 0, 0, kFlagEncounterDown},               // Holy Mantle
    {22u, 0, 0, 0, 0, 0, kFlagHpRegen},                     // Cupid's Lyre
    {23u, 0, 0, 0, 0, kElemAll, kFlagAllResistAmbushGuard}, // Ivory Charm
    {24u, 0, 0, 0, 0, 0, kFlagAutoRevive},                  // Soul Gem
    {25u, 0, 0, 0, 0, 0, kFlagApCostQuarterOff},            // Shaman'sRing
    {26u, 0, 0, 0, 0, 0, kFlagApCostHalf},                  // Spirit Ring
    {27u, 0, 0, 0, 0, 0, kFlagShopDiscount},                // Coupons
}};

Span<const EquipmentModifier> ModifiersForCategory(u32 category) noexcept {
    if (category == std::to_underlying(ShopCategory::Weapon)) return kWeaponModifiers;
    if (category == std::to_underlying(ShopCategory::Armor)) return kArmorModifiers;
    if (category == std::to_underlying(ShopCategory::Accessory)) return kAccessoryModifiers;
    return {};
}

} // namespace

// Retail per-item bonuses mirror SLUS_004.22 Char_ApplyWeapon, Char_ApplyArmor, Char_ApplyAccessories,
// Char_AbilityGetCost, and Area_EncounterCheck.
void ApplyRetailEquipmentModifiers(Item& item) {
    for (const auto& mod : ModifiersForCategory(item.category)) {
        if (mod.id != item.id) continue;
        item.pwr += mod.pwr;
        item.def += mod.def;
        item.agl += mod.agl;
        item.intl += mod.intl;
        item.elements |= mod.elements;
        item.flags |= mod.flags;
        return;
    }
}

} // namespace bof3::assets::import
