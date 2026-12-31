#include <bof3/sim/party/party_state.hpp>

#include <algorithm>
#include <limits>

namespace bof3::sim_party {
namespace {

constexpr std::array<u8, kRetailCharIdMapSize> kRetailCharSlotMap{{
    0u,
    1u,
    2u,
    3u,
    4u,
    5u,
    6u,
    0u,
    1u,
    0u,
    7u,
    0u,
}};

constexpr u32 kItemTypeWeapon = 1u;
constexpr u32 kItemTypeShield = 2u;
constexpr u32 kItemTypeHelmet = 3u;
constexpr u32 kItemTypeArmor = 4u;
constexpr u32 kItemTypeAccessory = 5u;
constexpr u32 kFirstFishingAccessory = 28u;
constexpr u8 kPercentFull = 100u;

// Retail weapon/armor/accessory IDs carrying special passive modifiers in Char_ApplyWeapon/Armor/Accessories.
constexpr u32 kWeaponDeadlyBlade = 13u;
constexpr u32 kWeaponSeekingSword = 21u;
constexpr u32 kWeaponAshurasSword = 26u;
constexpr u32 kWeaponMagicianRod = 32u;
constexpr u32 kWeaponBerylRod = 37u;
constexpr u32 kWeaponBlessedStaff = 39u;
constexpr u32 kWeaponOuroboros = 40u;
constexpr u32 kWeaponGunginir = 52u;
constexpr u32 kWeaponThievesKnife = 65u;
constexpr u32 kWeaponSlicer = 67u;
constexpr u32 kWeaponLifestealer = 68u;
constexpr u32 kWeaponHomingBomb = 77u;

constexpr u32 kArmorAsbestosArmor = 12u;
constexpr u32 kArmorMagmaArmor = 15u;
constexpr u32 kArmorRobeOfWind = 17u;
constexpr u32 kArmorPhantomDress = 19u;
constexpr u32 kArmorBlizzardMail = 20u;
constexpr u32 kArmorSagesFrock = 22u;
constexpr u32 kArmorHolyRobe = 24u;
constexpr u32 kArmorBurglarGarb = 25u;
constexpr u32 kArmorForceArmor = 27u;
constexpr u32 kArmorGideonsGarb = 28u;
constexpr u32 kArmorDianasDress = 29u;
constexpr u32 kArmorDragonArmor = 30u;
constexpr u32 kArmorMistArmor = 32u;
constexpr u32 kArmorLaurel = 40u;
constexpr u32 kArmorTigersCap = 44u;
constexpr u32 kArmorSunMask = 45u;
constexpr u32 kArmorSilverTiara = 47u;
constexpr u32 kArmorDivineHelm = 48u;
constexpr u32 kArmorDragonHelm = 49u;
constexpr u32 kArmorFlameShield = 57u;
constexpr u32 kArmorIceShield = 59u;
constexpr u32 kArmorSpikedGauntlets = 60u;
constexpr u32 kArmorProtectors = 62u;
constexpr u32 kArmorMindShield = 64u;
constexpr u32 kArmorDragonShield = 65u;
constexpr u32 kArmorAriesGloves = 66u;

constexpr u32 kAccessoryTitanBelt = 1u;
constexpr u32 kAccessoryHighBoots = 2u;
constexpr u32 kAccessorySpeedBoots = 3u;
constexpr u32 kAccessoryWisdomRing = 4u;
constexpr u32 kAccessoryLionsBelt = 5u;
constexpr u32 kAccessoryRingOfIce = 10u;
constexpr u32 kAccessoryRingOfFire = 11u;
constexpr u32 kAccessoryThunderRing = 12u;
constexpr u32 kAccessoryTalisman = 13u;
constexpr u32 kAccessoryDiamondRing = 14u;
constexpr u32 kAccessoryLifeSandals = 15u;
constexpr u32 kAccessoryLightBangle = 16u;
constexpr u32 kAccessoryBarrierRing = 17u;
constexpr u32 kAccessoryHawksRing = 18u;
constexpr u32 kAccessoryArtemisCap = 19u;
constexpr u32 kAccessoryIvoryCharm = 23u;

[[nodiscard]] constexpr i64 SatAdd(i64 a, i64 b) noexcept {
    if (b > 0 && a > std::numeric_limits<i64>::max() - b) return std::numeric_limits<i64>::max();
    if (b < 0 && a < std::numeric_limits<i64>::min() - b) return std::numeric_limits<i64>::min();
    return a + b;
}

void AddStat(i64& value, i64 delta, const PartyLimits& limits) noexcept {
    if (delta == 0) return;
    if (limits.IsClassic()) {
        const i64 cap =
            limits.rules.max_stat > 0 ? limits.rules.max_stat : sim_rules::RuleLimits::Classic1to1().max_stat;
        if (delta > 0) {
            if (value == cap) return;
            const i64 next = value + delta;
            value = next > cap ? cap : next;
            return;
        }
        if (value == 0) return;
        const i64 next = value + delta;
        value = next < 0 ? 0 : next;
        return;
    }
    const i64 next = SatAdd(value, delta);
    if (next < 0) {
        value = 0;
    } else if (limits.rules.max_stat > 0 && next > limits.rules.max_stat) {
        value = limits.rules.max_stat;
    } else {
        value = next;
    }
}

void AddWillpower(u8& value, u16 delta) noexcept {
    if (value == 99u) return;
    const u32 sum = static_cast<u32>(value) + static_cast<u32>(delta);
    value = sum >= 100u ? 99u : static_cast<u8>(sum);
}

void AddResistance(u8& counter, i32 delta) noexcept {
    const i8 signed_delta = static_cast<i8>(delta);
    if (signed_delta > 0) {
        if (counter >= 6u) return;
        const u8 next = static_cast<u8>(counter + static_cast<u8>(delta));
        counter = next >= 7u ? 6u : next;
        return;
    }
    if (signed_delta < 0) {
        if (counter >= 6u) return;
        const u8 next = static_cast<u8>(counter + static_cast<u8>(delta));
        counter = static_cast<i8>(next) < 0 ? 0u : next;
        return;
    }
    if (counter < 7u) counter = 7u;
}

void AddPercent(u8& value, u8 delta) noexcept {
    if (value == kPercentFull) return;
    const u8 next = static_cast<u8>(value + delta);
    if (static_cast<i8>(next) < 0) {
        value = 0u;
    } else if (next > kPercentFull) {
        value = kPercentFull;
    } else {
        value = next;
    }
}

[[nodiscard]] const data::ItemPrototype* FindItemProto(const data::PrototypeCatalog* catalog, ItemCategory category,
                                                       u32 retail_id) noexcept {
    if (catalog == nullptr || retail_id == 0u) return nullptr;
    const u32 want_cat = static_cast<u32>(category);
    for (const auto& rec : catalog->Items().All()) {
        if (rec.active && rec.category_code == want_cat && rec.retail_index == retail_id) return &rec;
    }
    return nullptr;
}

[[nodiscard]] const data::WeaponPrototype* FindWeaponProto(const data::PrototypeCatalog* catalog,
                                                           u32 retail_id) noexcept {
    if (catalog == nullptr || retail_id == 0u) return nullptr;
    for (const auto& rec : catalog->Weapons().All()) {
        if (rec.active && rec.retail_index == retail_id) return &rec;
    }
    return nullptr;
}

[[nodiscard]] const data::ArmorPrototype* FindArmorProto(const data::PrototypeCatalog* catalog,
                                                         u32 retail_id) noexcept {
    if (catalog == nullptr || retail_id == 0u) return nullptr;
    for (const auto& rec : catalog->Armors().All()) {
        if (rec.active && rec.retail_index == retail_id) return &rec;
    }
    return nullptr;
}

[[nodiscard]] const data::AccessoryPrototype* FindAccessoryProto(const data::PrototypeCatalog* catalog,
                                                                 u32 retail_id) noexcept {
    if (catalog == nullptr || retail_id == 0u) return nullptr;
    for (const auto& rec : catalog->Accessories().All()) {
        if (rec.active && rec.retail_index == retail_id) return &rec;
    }
    return nullptr;
}

void ApplyWeaponSpecials(u32 weapon_id, CharacterStatsBlock& stats, const PartyLimits& limits) noexcept {
    switch (weapon_id) {
    case kWeaponDeadlyBlade:
        AddPercent(stats.critical_chance, 8u);
        break;
    case kWeaponSeekingSword:
        AddStat(stats.defense, 5, limits);
        AddStat(stats.agility, 5, limits);
        AddStat(stats.intelligence, 5, limits);
        break;
    case kWeaponAshurasSword:
        AddResistance(stats.resistances[8u], 3);
        break;
    case kWeaponMagicianRod:
        AddStat(stats.intelligence, 3, limits);
        break;
    case kWeaponBerylRod:
        AddStat(stats.intelligence, 5, limits);
        break;
    case kWeaponBlessedStaff:
        AddResistance(stats.resistances[8u], 1);
        break;
    case kWeaponOuroboros:
        AddStat(stats.intelligence, 10, limits);
        AddResistance(stats.resistances[8u], 1);
        AddResistance(stats.resistances[7u], 1);
        break;
    case kWeaponGunginir:
        AddPercent(stats.accuracy, 10u);
        break;
    case kWeaponThievesKnife:
        AddPercent(stats.surprise_chance, 5u);
        AddPercent(stats.critical_chance, 4u);
        break;
    case kWeaponSlicer:
        AddPercent(stats.critical_chance, 8u);
        break;
    case kWeaponLifestealer:
        AddResistance(stats.resistances[8u], 3);
        break;
    case kWeaponHomingBomb:
        AddPercent(stats.accuracy, 30u);
        break;
    default:
        break;
    }
}

void ApplyArmorSpecials(u32 armor_id, CharacterStatsBlock& stats, const PartyLimits& limits) noexcept {
    switch (armor_id) {
    case kArmorAsbestosArmor:
    case kArmorSunMask:
    case kArmorFlameShield:
        AddResistance(stats.resistances[0u], 2);
        break;
    case kArmorMagmaArmor:
        AddResistance(stats.resistances[0u], 0);
        AddResistance(stats.resistances[1u], -1);
        break;
    case kArmorRobeOfWind:
        AddResistance(stats.resistances[2u], 2);
        AddResistance(stats.resistances[3u], 4);
        AddResistance(stats.resistances[4u], 2);
        break;
    case kArmorPhantomDress:
        AddResistance(stats.resistances[5u], -3);
        AddResistance(stats.resistances[8u], 0);
        AddResistance(stats.resistances[7u], 0);
        AddResistance(stats.resistances[6u], 0);
        break;
    case kArmorBlizzardMail:
    case kArmorIceShield:
        AddResistance(stats.resistances[1u], 2);
        break;
    case kArmorSagesFrock:
        AddStat(stats.intelligence, 5, limits);
        break;
    case kArmorHolyRobe:
    case kArmorDianasDress:
    case kArmorSilverTiara:
        AddResistance(stats.resistances[8u], 2);
        AddResistance(stats.resistances[6u], 2);
        AddResistance(stats.resistances[7u], 2);
        break;
    case kArmorBurglarGarb:
        AddStat(stats.agility, 5, limits);
        break;
    case kArmorForceArmor:
        AddResistance(stats.resistances[6u], 0);
        break;
    case kArmorMistArmor:
        AddResistance(stats.resistances[5u], 1);
        AddResistance(stats.resistances[8u], 2);
        AddResistance(stats.resistances[6u], 2);
        AddResistance(stats.resistances[7u], 2);
        break;
    case kArmorLaurel:
        AddStat(stats.extra_stat, 1, limits);
        break;
    case kArmorTigersCap:
    case kArmorSpikedGauntlets:
        AddStat(stats.power, 5, limits);
        break;
    case kArmorDivineHelm:
        AddResistance(stats.resistances[8u], 0);
        break;
    case kArmorProtectors:
        AddResistance(stats.resistances[7u], 2);
        break;
    case kArmorMindShield:
        AddResistance(stats.resistances[6u], 2);
        AddStat(stats.intelligence, 5, limits);
        break;
    case kArmorDragonArmor:
    case kArmorDragonHelm:
    case kArmorDragonShield:
        AddResistance(stats.resistances[0u], 0);
        break;
    case kArmorGideonsGarb:
    case kArmorAriesGloves:
        AddStat(stats.power, 10, limits);
        break;
    default:
        break;
    }
}

void ApplyAccessorySpecials(u32 acc_id, CharacterStatsBlock& stats, const PartyLimits& limits) noexcept {
    switch (acc_id) {
    case kAccessoryTitanBelt:
        AddStat(stats.power, 10, limits);
        break;
    case kAccessoryHighBoots:
        AddStat(stats.defense, 5, limits);
        break;
    case kAccessorySpeedBoots:
        AddStat(stats.agility, 10, limits);
        break;
    case kAccessoryWisdomRing:
        AddStat(stats.intelligence, 30, limits);
        break;
    case kAccessoryLionsBelt:
        AddWillpower(stats.willpower, 10u);
        break;
    case kAccessoryRingOfIce:
        AddResistance(stats.resistances[1u], 0);
        break;
    case kAccessoryRingOfFire:
        AddResistance(stats.resistances[0u], 0);
        break;
    case kAccessoryThunderRing:
        AddResistance(stats.resistances[2u], 0);
        break;
    case kAccessoryTalisman:
        AddResistance(stats.resistances[8u], 1);
        break;
    case kAccessoryDiamondRing:
        AddResistance(stats.resistances[8u], 3);
        break;
    case kAccessoryLifeSandals:
        AddResistance(stats.resistances[7u], 1);
        break;
    case kAccessoryLightBangle:
        AddResistance(stats.resistances[7u], 3);
        break;
    case kAccessoryBarrierRing:
        AddResistance(stats.resistances[6u], 3);
        break;
    case kAccessoryHawksRing:
        AddPercent(stats.surprise_chance, 20u);
        break;
    case kAccessoryArtemisCap:
        AddPercent(stats.accuracy, 10u);
        break;
    case kAccessoryIvoryCharm:
        for (u8& res : stats.resistances) AddResistance(res, 2);
        break;
    default:
        break;
    }
}

void ApplyMasterPassives(u32 master_id, CharacterStatsBlock& stats) noexcept {
    // Matches g_CharMasterModifiers scripts in Char_ApplyMaster.
    switch (master_id) {
    case 1u: // Mygas
        AddPercent(stats.surprise_chance, 5u);
        AddPercent(stats.evasion, static_cast<u8>(-2));
        break;
    case 2u: // Yggdrasil
        AddResistance(stats.resistances[0u], -1);
        break;
    case 3u: // D'lonzo
        AddPercent(stats.surprise_chance, 10u);
        AddPercent(stats.evasion, 5u);
        AddPercent(stats.accuracy, 5u);
        break;
    case 4u: // Fahl
        AddPercent(stats.evasion, static_cast<u8>(-5));
        break;
    case 7u: // Hondara
        AddResistance(stats.resistances[5u], 1);
        AddResistance(stats.resistances[8u], 2);
        break;
    case 10u: // Hachio
        AddPercent(stats.critical_chance, 3u);
        break;
    case 15u: // Ladon
        AddResistance(stats.resistances[0u], 3);
        AddResistance(stats.resistances[7u], 1);
        AddResistance(stats.resistances[8u], 1);
        break;
    case 16u: // Meryleep
        AddPercent(stats.evasion, 10u);
        break;
    default:
        break;
    }
}

} // namespace

u32 EquipmentLoadout::GetSlot(u32 slot_index) const noexcept {
    switch (slot_index) {
    case 0u:
        return weapon;
    case 1u:
        return shield;
    case 2u:
        return helmet;
    case 3u:
        return armor;
    default: {
        const usize acc_idx = static_cast<usize>(slot_index - 4u);
        return acc_idx < accessories.size() ? accessories[acc_idx] : 0u;
    }
    }
}

void EquipmentLoadout::SetSlot(u32 slot_index, u32 item_id) {
    switch (slot_index) {
    case 0u:
        weapon = item_id;
        return;
    case 1u:
        shield = item_id;
        return;
    case 2u:
        helmet = item_id;
        return;
    case 3u:
        armor = item_id;
        return;
    default: {
        const usize acc_idx = static_cast<usize>(slot_index - 4u);
        if (acc_idx >= accessories.size()) accessories.resize(acc_idx + 1u, 0u);
        accessories[acc_idx] = item_id;
        return;
    }
    }
}

PartySimulationState::PartySimulationState() : PartySimulationState(PartyLimits::UnlockedModern()) {}

PartySimulationState::PartySimulationState(PartyLimits lim) : limits(lim) {
    roster.resize(kRetailCharacterSlots);
    for (u32 i = 0u; i < kRetailCharacterSlots; ++i) {
        roster[i].record_slot = i;
        roster[i].character_id = (i == 7u) ? 10u : i;
        roster[i].derived_stats = roster[i].base_stats;
    }
}

CharacterRecord* PartySimulationState::FindCharacterBySlot(u32 record_slot) noexcept {
    if (record_slot < roster.size() && roster[record_slot].record_slot == record_slot) return &roster[record_slot];
    for (auto& rec : roster) {
        if (rec.record_slot == record_slot) return &rec;
    }
    return nullptr;
}

const CharacterRecord* PartySimulationState::FindCharacterBySlot(u32 record_slot) const noexcept {
    if (record_slot < roster.size() && roster[record_slot].record_slot == record_slot) return &roster[record_slot];
    for (const auto& rec : roster) {
        if (rec.record_slot == record_slot) return &rec;
    }
    return nullptr;
}

CharacterRecord* PartySimulationState::FindCharacterById(u32 character_id) noexcept {
    return FindCharacterBySlot(ResolveCharacterSlot(character_id));
}

const CharacterRecord* PartySimulationState::FindCharacterById(u32 character_id) const noexcept {
    return FindCharacterBySlot(ResolveCharacterSlot(character_id));
}

bool PartySimulationState::HasVitalItem(u32 item_id) const noexcept {
    return item_id != 0u && std::ranges::contains(inventory.vital_items, item_id);
}

bool PartySimulationState::HasUnlockedGene(u32 gene_id) const noexcept {
    if (gene_id < 64u) return (unlocked_genes_mask & (u64{1u} << gene_id)) != 0u;
    return std::ranges::contains(extra_unlocked_genes, gene_id);
}

bool PartySimulationState::HasLearnedAbility(u32 ability_id) const noexcept {
    const u32 word = ability_id >> 5u;
    if (word < learned_abilities_bits.size()) {
        return (learned_abilities_bits[word] & (u32{1u} << (ability_id & 31u))) != 0u;
    }
    return std::ranges::contains(extra_learned_abilities, ability_id);
}

bool PartySimulationState::TestEventFlag(u32 bit_index) const noexcept {
    const u32 byte_idx = (bit_index & 0xFFu) >> 3u;
    if (byte_idx >= scene_event_flags.size()) return false;
    return ((static_cast<u32>(scene_event_flags[byte_idx]) >> (bit_index & 7u)) & 1u) != 0u;
}

void PartySimulationState::SetEventFlag(u32 bit_index) noexcept {
    const u32 byte_idx = (bit_index & 0xFFu) >> 3u;
    if (byte_idx < scene_event_flags.size()) scene_event_flags[byte_idx] |= static_cast<u8>(1u << (bit_index & 7u));
}

void PartySimulationState::ClearEventFlag(u32 bit_index) noexcept {
    const u32 byte_idx = (bit_index & 0xFFu) >> 3u;
    if (byte_idx < scene_event_flags.size()) {
        scene_event_flags[byte_idx] &= static_cast<u8>(~(1u << (bit_index & 7u)));
    }
}

bool PartySimulationState::HasActivePartyAccessory(u32 accessory_id) const noexcept {
    for (const u32 cid : field_order) {
        const auto* rec = FindCharacterById(cid);
        if (rec == nullptr) continue;
        if (std::ranges::contains(rec->equip.accessories, accessory_id)) return true;
    }
    return false;
}

u32 PartySimulationState::ComputeActiveShopDiscountPercent(u32 shop_id) const noexcept {
    const bool accepts_flier = (shop_id == kShopGenmelEquipmentId || shop_id == kShopGenmelItemsId);
    return sim_rules::ComputeShopDiscountPercent(sim_rules::ShopDiscountInput{
        .has_coupons = HasActivePartyAccessory(kAccessoryCouponsId),
        .has_flier = HasVitalItem(kVitalFlierId),
        .shop_accepts_flier = accepts_flier,
    });
}

u32 ResolveCharacterSlot(u32 character_id) noexcept {
    if (character_id < kRetailCharSlotMap.size()) return kRetailCharSlotMap[character_id];
    return character_id;
}

bool CanEquipItem(u32 character_slot, u32 equip_slot, ItemCategory category, u32 item_id,
                  const data::PrototypeCatalog* catalog, const PartyLimits& limits) noexcept {
    if (item_id == 0u) return false;
    u32 item_type = 0u;
    u32 eligible_mask = 0xFFu;
    if (category == ItemCategory::Weapon) {
        if (const auto* w = FindWeaponProto(catalog, item_id)) {
            item_type = w->slot;
            eligible_mask = w->eligible_mask;
        } else {
            item_type = kItemTypeWeapon;
        }
    } else if (category == ItemCategory::Armor) {
        if (const auto* a = FindArmorProto(catalog, item_id)) {
            item_type = a->slot;
            eligible_mask = a->eligible_mask;
        } else {
            item_type = (equip_slot >= 1u && equip_slot <= 3u) ? (equip_slot + 1u) : 0u;
        }
    } else if (category == ItemCategory::Accessory) {
        if (const auto* acc = FindAccessoryProto(catalog, item_id)) {
            item_type = acc->slot;
            eligible_mask = acc->eligible_mask;
        } else {
            item_type = item_id >= kFirstFishingAccessory ? 10u : kItemTypeAccessory;
        }
    } else {
        return false;
    }

    u32 required_slot = 0xFFu;
    switch (item_type & 0xFFu) {
    case kItemTypeWeapon:
        required_slot = 0u;
        break;
    case kItemTypeShield:
        required_slot = 1u;
        break;
    case kItemTypeHelmet:
        required_slot = 2u;
        break;
    case kItemTypeArmor:
        required_slot = 3u;
        break;
    case kItemTypeAccessory:
        required_slot = 4u;
        break;
    default:
        return false;
    }

    if (character_slot < 32u) {
        if (((eligible_mask >> (character_slot & 31u)) & 1u) == 0u) return false;
    } else if (limits.IsClassic()) {
        return false;
    }

    if (required_slot < 4u) return equip_slot == required_slot;
    if (limits.max_accessory_slots > 0u) {
        return equip_slot >= 4u && equip_slot < 4u + static_cast<u32>(limits.max_accessory_slots);
    }
    return equip_slot >= 4u;
}

i64 CountInventoryItem(const InventoryBag& bag, ItemCategory category, u32 item_id) noexcept {
    if (item_id == 0u) return 0;
    if (category == ItemCategory::Vital) {
        return std::ranges::contains(bag.vital_items, item_id) ? 1 : 0;
    }
    const usize cat_idx = static_cast<usize>(category);
    if (cat_idx >= bag.categories.size()) return 0;
    for (const auto& stack : bag.categories[cat_idx]) {
        if (stack.item_id == item_id) return stack.count;
    }
    return 0;
}

i64 CountEquippedItem(const CharacterRecord& rec, ItemCategory category, u32 item_id) noexcept {
    if (item_id == 0u) return 0;
    if (category == ItemCategory::Weapon) return rec.equip.weapon == item_id ? 1 : 0;
    if (category == ItemCategory::Armor) {
        return static_cast<i64>(rec.equip.shield == item_id) + static_cast<i64>(rec.equip.helmet == item_id) +
               static_cast<i64>(rec.equip.armor == item_id);
    }
    if (category == ItemCategory::Accessory) {
        return static_cast<i64>(std::ranges::count(rec.equip.accessories, item_id));
    }
    return 0;
}

i64 LookupItemBasePrice(ItemCategory category, u32 item_id, const data::PrototypeCatalog* catalog) noexcept {
    if (item_id == 0u) return 0;
    switch (category) {
    case ItemCategory::Item:
    case ItemCategory::Vital:
        if (const auto* it = FindItemProto(catalog, category, item_id)) return it->price;
        return 0;
    case ItemCategory::Weapon:
        if (const auto* w = FindWeaponProto(catalog, item_id)) return w->price;
        return 0;
    case ItemCategory::Armor:
        if (const auto* a = FindArmorProto(catalog, item_id)) return a->price;
        return 0;
    case ItemCategory::Accessory:
        if (const auto* acc = FindAccessoryProto(catalog, item_id)) return acc->price;
        return 0;
    }
    return 0;
}

bool IsItemSellable(ItemCategory category, u32 item_id, const data::PrototypeCatalog* catalog) noexcept {
    if (item_id == 0u || category == ItemCategory::Vital) return false;
    u32 flags = 0u;
    switch (category) {
    case ItemCategory::Item:
        if (const auto* it = FindItemProto(catalog, category, item_id)) flags = it->flags;
        break;
    case ItemCategory::Weapon:
        if (const auto* w = FindWeaponProto(catalog, item_id)) flags = w->flags;
        break;
    case ItemCategory::Armor:
        if (const auto* a = FindArmorProto(catalog, item_id)) flags = a->flags;
        break;
    case ItemCategory::Accessory:
        if (const auto* acc = FindAccessoryProto(catalog, item_id)) flags = acc->flags;
        break;
    case ItemCategory::Vital:
        return false;
    }
    return (flags & kItemUnsellableFlag) == 0u;
}

bool IsFishingGear(ItemCategory category, u32 item_id, const data::PrototypeCatalog* catalog) noexcept {
    if (category != ItemCategory::Accessory || item_id == 0u) return false;
    if (const auto* acc = FindAccessoryProto(catalog, item_id)) return acc->is_fishing_gear;
    return item_id >= kFirstFishingAccessory;
}

void RebuildCharacterStats(CharacterRecord& rec, const data::PrototypeCatalog* catalog, const PartyLimits& limits,
                           Span<const u8> char_stat_bonuses) {
    rec.derived_stats = rec.base_stats;

    // 1. Weapon (Char_ApplyWeapon)
    if (rec.equip.weapon != 0u) {
        if (const auto* w = FindWeaponProto(catalog, rec.equip.weapon)) {
            AddStat(rec.derived_stats.power, w->power, limits);
            AddStat(rec.derived_stats.defense, w->defense, limits);
            AddStat(rec.derived_stats.agility, w->agility, limits);
            AddStat(rec.derived_stats.intelligence, w->intelligence, limits);
        }
        ApplyWeaponSpecials(rec.equip.weapon, rec.derived_stats, limits);
    }

    // 2. Shield, helmet, body armor (Char_ApplyArmor)
    const std::array<u32, 3u> armor_slots{{rec.equip.shield, rec.equip.helmet, rec.equip.armor}};
    for (const u32 armor_id : armor_slots) {
        if (armor_id == 0u) continue;
        if (const auto* a = FindArmorProto(catalog, armor_id)) {
            AddStat(rec.derived_stats.power, a->power, limits);
            AddStat(rec.derived_stats.defense, a->defense, limits);
            AddStat(rec.derived_stats.agility, a->agility, limits);
            AddStat(rec.derived_stats.intelligence, a->intelligence, limits);
        }
        ApplyArmorSpecials(armor_id, rec.derived_stats, limits);
    }

    // 3. Accessories (Char_ApplyAccessories; supports > 2 slots in UnlockedModern)
    const usize acc_count = limits.max_accessory_slots > 0u
                                ? std::min(rec.equip.accessories.size(), limits.max_accessory_slots)
                                : rec.equip.accessories.size();
    for (usize i = 0u; i < acc_count; ++i) {
        const u32 acc_id = rec.equip.accessories[i];
        if (acc_id == 0u) continue;
        if (const auto* acc = FindAccessoryProto(catalog, acc_id)) {
            AddStat(rec.derived_stats.power, acc->power, limits);
            AddStat(rec.derived_stats.defense, acc->defense, limits);
            AddStat(rec.derived_stats.agility, acc->agility, limits);
            AddStat(rec.derived_stats.intelligence, acc->intelligence, limits);
        }
        ApplyAccessorySpecials(acc_id, rec.derived_stats, limits);
    }

    // 4. Master passive stat/resistance modifiers (Char_ApplyMaster)
    if (rec.master_id != kNoMaster) {
        ApplyMasterPassives(rec.master_id, rec.derived_stats);
    }

    // 5. Fatigue max-HP reduction: (base.max_hp * fatigue + 5) / 10
    const i64 fatigue_penalty = (rec.base_stats.max_hp * static_cast<i64>(rec.fatigue) + 5) / 10;
    rec.derived_stats.max_hp = std::max<i64>(0, rec.derived_stats.max_hp - fatigue_penalty);
    if (rec.derived_stats.max_hp < rec.hp) rec.hp = rec.derived_stats.max_hp;

    // 6. Inoculations (bits 0..4 -> res 0..4, bits 5..7 -> res 6..8)
    static constexpr std::array<usize, 8u> kInocResSlots{{0u, 1u, 2u, 3u, 4u, 6u, 7u, 8u}};
    for (usize bit = 0u; bit < 8u; ++bit) {
        if ((rec.inoculations & static_cast<u8>(1u << bit)) != 0u) {
            AddResistance(rec.derived_stats.resistances[kInocResSlots[bit]], 2);
        }
    }

    // 7. Per-slot non-zero percent bonuses (g_CharStatBonuses[slot * 5])
    const usize bonus_offset = static_cast<usize>(rec.record_slot) * kRetailCharStatBonusStride;
    if (bonus_offset + kRetailCharStatBonusStride <= char_stat_bonuses.size()) {
        if (rec.derived_stats.surprise_chance != 0u) {
            AddPercent(rec.derived_stats.surprise_chance, char_stat_bonuses[bonus_offset + 0u]);
        }
        if (rec.derived_stats.reprisal_chance != 0u) {
            AddPercent(rec.derived_stats.reprisal_chance, char_stat_bonuses[bonus_offset + 1u]);
        }
        if (rec.derived_stats.critical_chance != 0u) {
            AddPercent(rec.derived_stats.critical_chance, char_stat_bonuses[bonus_offset + 2u]);
        }
        if (rec.derived_stats.evasion != 0u) {
            AddPercent(rec.derived_stats.evasion, char_stat_bonuses[bonus_offset + 3u]);
        }
        if (rec.derived_stats.accuracy != 0u) {
            AddPercent(rec.derived_stats.accuracy, char_stat_bonuses[bonus_offset + 4u]);
        }
    }
}

EquipPreviewResult PreviewEquipStats(const PartySimulationState& state, u32 character_slot, u32 equip_slot, u32 item_id,
                                     const data::PrototypeCatalog* catalog) {
    EquipPreviewResult out{};
    const auto* original = state.FindCharacterBySlot(character_slot);
    if (original == nullptr) return out;

    CharacterRecord preview = *original;
    preview.equip.SetSlot(equip_slot, item_id);
    // Note: retail Char_PreviewEquip calls Char_RebuildStats(&preview) on a stack copy, so
    // record != &g_SaveData.characters[i] and g_CharStatBonuses is intentionally skipped during preview.
    RebuildCharacterStats(preview, catalog, state.limits, {});

    const std::array<i64, 4u> before{{
        original->derived_stats.power,
        original->derived_stats.defense,
        original->derived_stats.intelligence,
        original->derived_stats.agility,
    }};
    const std::array<i64, 4u> after{{
        preview.derived_stats.power,
        preview.derived_stats.defense,
        preview.derived_stats.intelligence,
        preview.derived_stats.agility,
    }};

    for (usize i = 0u; i < 4u; ++i) {
        out.values[i] = after[i];
        if (after[i] > before[i]) {
            out.trends[i] = EquipPreviewTrend::Higher;
        } else if (after[i] < before[i]) {
            out.trends[i] = EquipPreviewTrend::Lower;
        } else {
            out.trends[i] = EquipPreviewTrend::Same;
        }
    }
    return out;
}

void SeedRosterFromCatalog(PartySimulationState& state, const data::PrototypeCatalog& catalog) {
    for (const auto& proto : catalog.Characters().All()) {
        if (!proto.active) continue;
        const u32 slot = ResolveCharacterSlot(proto.retail_index);
        if (slot >= state.roster.size()) {
            const usize prev = state.roster.size();
            state.roster.resize(static_cast<usize>(slot) + 1u);
            for (usize i = prev; i < state.roster.size(); ++i) {
                state.roster[i].record_slot = static_cast<u32>(i);
                state.roster[i].character_id = static_cast<u32>(i);
            }
        }
        auto& rec = state.roster[slot];
        rec.record_slot = slot;
        rec.character_id = proto.retail_index;
        rec.name = proto.name;
        rec.level = proto.starting_level;
        rec.exp = proto.starting_exp;
        rec.base_stats.max_hp = proto.hp;
        rec.base_stats.max_ap = proto.ap;
        rec.base_stats.power = proto.power;
        rec.base_stats.defense = proto.defense;
        rec.base_stats.agility = proto.agility;
        rec.base_stats.intelligence = proto.intelligence;
        for (usize r = 0u; r < proto.resistances.size() && r < rec.base_stats.resistances.size(); ++r) {
            rec.base_stats.resistances[r] = proto.resistances[r];
        }
        if (proto.starting_equipment.size() >= 6u) {
            rec.equip.weapon = proto.starting_equipment[0u];
            rec.equip.shield = proto.starting_equipment[1u];
            rec.equip.helmet = proto.starting_equipment[2u];
            rec.equip.armor = proto.starting_equipment[3u];
            rec.equip.accessories.resize(std::max<usize>(kRetailAccessorySlots, rec.equip.accessories.size()), 0u);
            rec.equip.accessories[0u] = proto.starting_equipment[4u];
            rec.equip.accessories[1u] = proto.starting_equipment[5u];
        }
        RebuildCharacterStats(rec, &catalog, state.limits, state.char_stat_bonuses);
        rec.hp = rec.derived_stats.max_hp;
        rec.ap = rec.derived_stats.max_ap;
    }
}

} // namespace bof3::sim_party
