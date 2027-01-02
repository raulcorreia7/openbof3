#include <bof3/sim/party/party_state.hpp>

#include <algorithm>
#include <limits>
#include <utility>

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
constexpr u32 kItemTypeAccessory = 5u;
constexpr u32 kFirstFishingAccessory = 28u;
constexpr u8 kPercentFull = 100u;
constexpr u32 kAccessoryStart = std::to_underlying(EquipSlot::Accessory1);
constexpr u32 kWhelp = 10u;
constexpr u32 kFlagBits = std::numeric_limits<u8>::digits;
constexpr u32 kAbilityWordBits = std::numeric_limits<u32>::digits;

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
    constexpr u32 kMaxWillpower = 99u;
    value = static_cast<u8>(std::min(kMaxWillpower, u32{value} + delta));
}

void AddResistance(u8& counter, i32 delta) noexcept {
    constexpr u8 kAbsorb = sim_rules::kResistanceRankCount - 1u;
    constexpr u8 kImmune = kAbsorb - 1u;
    const auto signed_delta = static_cast<i8>(delta);
    if (!signed_delta)
        counter = std::max(counter, kAbsorb);
    else if (counter < kImmune)
        counter = static_cast<u8>(std::clamp<i32>(counter + signed_delta, 0, kImmune));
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

// A zero rank delta grants absorption. Only the element mask distinguishes that from no bonus.
struct ResistanceBonus {
    u16 elements{};
    i8 delta{};
};

struct Passive {
    u32 id;
    u8 power{}, defense{}, agility{}, intelligence{}, extra_stat{}, willpower{};
    i8 surprise{}, critical{}, accuracy{}, evasion{};
    ResistanceBonus resist{}, secondary{};
};

constexpr auto kWeaponPassives = std::to_array<Passive>({
    {.id = kWeaponDeadlyBlade, .critical = 8},
    {.id = kWeaponSeekingSword, .defense = 5, .agility = 5, .intelligence = 5},
    {.id = kWeaponAshurasSword, .resist = {sim_rules::kElemDeath, 3}},
    {.id = kWeaponMagicianRod, .intelligence = 3},
    {.id = kWeaponBerylRod, .intelligence = 5},
    {.id = kWeaponBlessedStaff, .resist = {sim_rules::kElemDeath, 1}},
    {.id = kWeaponOuroboros, .intelligence = 10, .resist = {sim_rules::kElemDeath | sim_rules::kElemStatus, 1}},
    {.id = kWeaponGunginir, .accuracy = 10},
    {.id = kWeaponThievesKnife, .surprise = 5, .critical = 4},
    {.id = kWeaponSlicer, .critical = 8},
    {.id = kWeaponLifestealer, .resist = {sim_rules::kElemDeath, 3}},
    {.id = kWeaponHomingBomb, .accuracy = 30},
});

constexpr u16 kAilments = sim_rules::kElemPsionic | sim_rules::kElemStatus | sim_rules::kElemDeath;
constexpr auto kArmorPassives = std::to_array<Passive>({
    {.id = kArmorAsbestosArmor, .resist = {sim_rules::kElemFire, 2}},
    {.id = kArmorMagmaArmor, .resist = {sim_rules::kElemFire, 0}, .secondary = {sim_rules::kElemFrost, -1}},
    {.id = kArmorRobeOfWind,
     .resist = {sim_rules::kElemElectric | sim_rules::kElemWind, 2},
     .secondary = {sim_rules::kElemEarth, 4}},
    {.id = kArmorPhantomDress, .resist = {sim_rules::kElemHoly, -3}, .secondary = {kAilments, 0}},
    {.id = kArmorBlizzardMail, .resist = {sim_rules::kElemFrost, 2}},
    {.id = kArmorSagesFrock, .intelligence = 5},
    {.id = kArmorHolyRobe, .resist = {kAilments, 2}},
    {.id = kArmorBurglarGarb, .agility = 5},
    {.id = kArmorForceArmor, .resist = {sim_rules::kElemPsionic, 0}},
    {.id = kArmorGideonsGarb, .power = 10},
    {.id = kArmorDianasDress, .resist = {kAilments, 2}},
    {.id = kArmorDragonArmor, .resist = {sim_rules::kElemFire, 0}},
    {.id = kArmorMistArmor, .resist = {sim_rules::kElemHoly, 1}, .secondary = {kAilments, 2}},
    {.id = kArmorLaurel, .extra_stat = 1},
    {.id = kArmorTigersCap, .power = 5},
    {.id = kArmorSunMask, .resist = {sim_rules::kElemFire, 2}},
    {.id = kArmorSilverTiara, .resist = {kAilments, 2}},
    {.id = kArmorDivineHelm, .resist = {sim_rules::kElemDeath, 0}},
    {.id = kArmorDragonHelm, .resist = {sim_rules::kElemFire, 0}},
    {.id = kArmorFlameShield, .resist = {sim_rules::kElemFire, 2}},
    {.id = kArmorIceShield, .resist = {sim_rules::kElemFrost, 2}},
    {.id = kArmorSpikedGauntlets, .power = 5},
    {.id = kArmorProtectors, .resist = {sim_rules::kElemStatus, 2}},
    {.id = kArmorMindShield, .intelligence = 5, .resist = {sim_rules::kElemPsionic, 2}},
    {.id = kArmorDragonShield, .resist = {sim_rules::kElemFire, 0}},
    {.id = kArmorAriesGloves, .power = 10},
});

constexpr auto kAccessoryPassives = std::to_array<Passive>({
    {.id = kAccessoryTitanBelt, .power = 10},
    {.id = kAccessoryHighBoots, .defense = 5},
    {.id = kAccessorySpeedBoots, .agility = 10},
    {.id = kAccessoryWisdomRing, .intelligence = 30},
    {.id = kAccessoryLionsBelt, .willpower = 10},
    {.id = kAccessoryRingOfIce, .resist = {sim_rules::kElemFrost, 0}},
    {.id = kAccessoryRingOfFire, .resist = {sim_rules::kElemFire, 0}},
    {.id = kAccessoryThunderRing, .resist = {sim_rules::kElemElectric, 0}},
    {.id = kAccessoryTalisman, .resist = {sim_rules::kElemDeath, 1}},
    {.id = kAccessoryDiamondRing, .resist = {sim_rules::kElemDeath, 3}},
    {.id = kAccessoryLifeSandals, .resist = {sim_rules::kElemStatus, 1}},
    {.id = kAccessoryLightBangle, .resist = {sim_rules::kElemStatus, 3}},
    {.id = kAccessoryBarrierRing, .resist = {sim_rules::kElemPsionic, 3}},
    {.id = kAccessoryHawksRing, .surprise = 20},
    {.id = kAccessoryArtemisCap, .accuracy = 10},
    {.id = kAccessoryIvoryCharm, .resist = {sim_rules::kElemAllMask, 2}},
});

// g_CharMasterModifiers scripts in Char_ApplyMaster.
constexpr auto kMasterPassives = std::to_array<Passive>({
    {.id = 1, .surprise = 5, .evasion = -2},                                                 // Mygas
    {.id = 2, .resist = {sim_rules::kElemFire, -1}},                                         // Yggdrasil
    {.id = 3, .surprise = 10, .accuracy = 5, .evasion = 5},                                  // D'lonzo
    {.id = 4, .evasion = -5},                                                                // Fahl
    {.id = 7, .resist = {sim_rules::kElemHoly, 1}, .secondary = {sim_rules::kElemDeath, 2}}, // Hondara
    {.id = 10, .critical = 3},                                                               // Hachio
    {.id = 15,
     .resist = {sim_rules::kElemFire, 3},
     .secondary = {sim_rules::kElemStatus | sim_rules::kElemDeath, 1}}, // Ladon
    {.id = 16, .evasion = 10},                                          // Meryleep
});

void ApplyPassive(Span<const Passive> table, u32 id, CharacterStatsBlock& stats, const PartyLimits& limits) noexcept {
    const auto p = std::ranges::find(table, id, &Passive::id);
    if (p == table.end()) return;
    AddStat(stats.power, p->power, limits);
    AddStat(stats.defense, p->defense, limits);
    AddStat(stats.agility, p->agility, limits);
    AddStat(stats.intelligence, p->intelligence, limits);
    AddStat(stats.extra_stat, p->extra_stat, limits);
    if (p->willpower) AddWillpower(stats.willpower, p->willpower);
    if (p->surprise) AddPercent(stats.surprise_chance, static_cast<u8>(p->surprise));
    if (p->critical) AddPercent(stats.critical_chance, static_cast<u8>(p->critical));
    if (p->accuracy) AddPercent(stats.accuracy, static_cast<u8>(p->accuracy));
    if (p->evasion) AddPercent(stats.evasion, static_cast<u8>(p->evasion));
    for (const auto bonus : {p->resist, p->secondary}) {
        if (!bonus.elements) continue;
        for (usize i = 0u; i < stats.resistances.size(); ++i)
            if ((bonus.elements & (1u << i)) != 0u) AddResistance(stats.resistances[i], bonus.delta);
    }
}

void SeedBaseStats(CharacterRecord& rec, const data::CharacterPrototype& proto) {
    rec.base_stats.max_hp = proto.hp;
    rec.base_stats.max_ap = proto.ap;
    rec.base_stats.power = proto.power;
    rec.base_stats.defense = proto.defense;
    rec.base_stats.agility = proto.agility;
    rec.base_stats.intelligence = proto.intelligence;
    if (proto.combat_rates) {
        const auto& rates = *proto.combat_rates;
        rec.willpower = rates.willpower;
        rec.base_stats.willpower = rates.willpower;
        rec.base_stats.surprise_chance = rates.surprise_chance;
        rec.base_stats.reprisal_chance = rates.reprisal_chance;
        rec.base_stats.critical_chance = rates.critical_chance;
        rec.base_stats.evasion = rates.evasion;
        rec.base_stats.accuracy = rates.accuracy;
    }
    auto& resistances = rec.base_stats.resistances;
    std::copy_n(proto.resistances.begin(), std::min(proto.resistances.size(), resistances.size()), resistances.begin());
}

} // namespace

u32 EquipmentLoadout::GetSlot(u32 slot_index) const noexcept {
    switch (slot_index) {
    case std::to_underlying(EquipSlot::Weapon):
        return weapon;
    case std::to_underlying(EquipSlot::Shield):
        return shield;
    case std::to_underlying(EquipSlot::Helmet):
        return helmet;
    case std::to_underlying(EquipSlot::Armor):
        return armor;
    default: {
        const u32 acc_idx = slot_index - kAccessoryStart;
        return acc_idx < accessories.size() ? accessories[acc_idx] : 0u;
    }
    }
}

void EquipmentLoadout::SetSlot(u32 slot_index, u32 item_id) {
    switch (slot_index) {
    case std::to_underlying(EquipSlot::Weapon):
        weapon = item_id;
        return;
    case std::to_underlying(EquipSlot::Shield):
        shield = item_id;
        return;
    case std::to_underlying(EquipSlot::Helmet):
        helmet = item_id;
        return;
    case std::to_underlying(EquipSlot::Armor):
        armor = item_id;
        return;
    default: {
        const u32 acc_idx = slot_index - kAccessoryStart;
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
        roster[i].character_id = i == kRetailCharSlotMap[kWhelp] ? kWhelp : i;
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
    if (gene_id < std::numeric_limits<u64>::digits) return (unlocked_genes_mask & (u64{1u} << gene_id)) != 0u;
    return std::ranges::contains(extra_unlocked_genes, gene_id);
}

void PartySimulationState::MarkLearnedAbility(u32 ability_id) {
    const u32 word = ability_id >> 5u;
    if (word < learned_abilities_bits.size()) {
        learned_abilities_bits[word] |= (u32{1u} << (ability_id % kAbilityWordBits));
    } else if (!std::ranges::contains(extra_learned_abilities, ability_id)) {
        extra_learned_abilities.push_back(ability_id);
    }
}

bool PartySimulationState::HasLearnedAbility(u32 ability_id) const noexcept {
    const u32 word = ability_id / kAbilityWordBits;
    if (word < learned_abilities_bits.size()) {
        return (learned_abilities_bits[word] & (u32{1u} << (ability_id % kAbilityWordBits))) != 0u;
    }
    return std::ranges::contains(extra_learned_abilities, ability_id);
}

bool PartySimulationState::TestEventFlag(u32 bit_index) const noexcept {
    const u32 byte_idx = static_cast<u8>(bit_index) / kFlagBits;
    if (byte_idx >= scene_event_flags.size()) return false;
    return ((static_cast<u32>(scene_event_flags[byte_idx]) >> (bit_index % kFlagBits)) & 1u) != 0u;
}

void PartySimulationState::SetEventFlag(u32 bit_index) noexcept {
    const u32 byte_idx = static_cast<u8>(bit_index) / kFlagBits;
    if (byte_idx < scene_event_flags.size())
        scene_event_flags[byte_idx] |= static_cast<u8>(1u << (bit_index % kFlagBits));
}

void PartySimulationState::ClearEventFlag(u32 bit_index) noexcept {
    const u32 byte_idx = static_cast<u8>(bit_index) / kFlagBits;
    if (byte_idx < scene_event_flags.size()) {
        scene_event_flags[byte_idx] &= static_cast<u8>(~(1u << (bit_index % kFlagBits)));
    }
}

bool PartySimulationState::HasActivePartyAccessory(u32 accessory_id) const noexcept {
    return std::ranges::any_of(field_order, [&](u32 cid) {
        const auto* rec = FindCharacterById(cid);
        return rec && std::ranges::contains(rec->equip.accessories, accessory_id);
    });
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
    u32 eligible_mask = std::numeric_limits<u8>::max();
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
            item_type = (equip_slot >= 1u && equip_slot < kAccessoryStart) ? (equip_slot + 1u) : 0u;
        }
    } else if (category == ItemCategory::Accessory) {
        if (const auto* acc = FindAccessoryProto(catalog, item_id)) {
            item_type = acc->slot;
            eligible_mask = acc->eligible_mask;
        } else {
            item_type = item_id >= kFirstFishingAccessory ? 0u : kItemTypeAccessory;
        }
    } else {
        return false;
    }

    const auto kind = static_cast<u8>(item_type);
    if (kind < kItemTypeWeapon || kind > kItemTypeAccessory) return false;
    const u32 required_slot = kind - kItemTypeWeapon;
    if (character_slot < std::numeric_limits<u32>::digits) {
        if (((eligible_mask >> character_slot) & 1u) == 0u) return false;
    } else if (limits.IsClassic()) {
        return false;
    }

    if (required_slot < kAccessoryStart) return equip_slot == required_slot;
    if (limits.max_accessory_slots > 0u) {
        return equip_slot >= kAccessoryStart &&
               equip_slot < kAccessoryStart + static_cast<u32>(limits.max_accessory_slots);
    }
    return equip_slot >= kAccessoryStart;
}

i64 CountInventoryItem(const InventoryBag& bag, ItemCategory category, u32 item_id) noexcept {
    if (item_id == 0u) return 0;
    if (category == ItemCategory::Vital) {
        return std::ranges::contains(bag.vital_items, item_id) ? 1 : 0;
    }
    const auto cat_idx = static_cast<usize>(category);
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
        ApplyPassive(kWeaponPassives, rec.equip.weapon, rec.derived_stats, limits);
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
        ApplyPassive(kArmorPassives, armor_id, rec.derived_stats, limits);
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
        ApplyPassive(kAccessoryPassives, acc_id, rec.derived_stats, limits);
    }

    // 4. Master passive stat/resistance modifiers (Char_ApplyMaster)
    if (rec.master_id != kNoMaster) {
        ApplyPassive(kMasterPassives, rec.master_id, rec.derived_stats, limits);
    }

    // 5. Fatigue max-HP reduction: (base.max_hp * fatigue + 5) / 10
    constexpr i64 kFatigueSteps = kMaxFatigue + 1;
    const i64 fatigue_penalty =
        (rec.base_stats.max_hp * static_cast<i64>(rec.fatigue) + kFatigueSteps / 2) / kFatigueSteps;
    rec.derived_stats.max_hp = std::max<i64>(0, rec.derived_stats.max_hp - fatigue_penalty);
    rec.hp = std::min(rec.hp, rec.derived_stats.max_hp);

    // 6. Inoculations (bits 0..4 -> res 0..4, bits 5..7 -> res 6..8)
    static constexpr std::array<usize, 8u> kInocResSlots{{0u, 1u, 2u, 3u, 4u, 6u, 7u, 8u}};
    for (usize bit = 0u; bit < kInocResSlots.size(); ++bit) {
        if ((rec.inoculations & static_cast<u8>(1u << bit)) != 0u) {
            AddResistance(rec.derived_stats.resistances[kInocResSlots[bit]], 2);
        }
    }

    // 7. Per-slot non-zero percent bonuses (g_CharStatBonuses[slot * 5])
    const usize bonus_offset = static_cast<usize>(rec.record_slot) * kRetailCharStatBonusStride;
    if (bonus_offset + kRetailCharStatBonusStride <= char_stat_bonuses.size()) {
        auto& stats = rec.derived_stats;
        const std::array rates{&stats.surprise_chance, &stats.reprisal_chance, &stats.critical_chance, &stats.evasion,
                               &stats.accuracy};
        static_assert(rates.size() == kRetailCharStatBonusStride);
        for (usize i = 0; i < rates.size(); ++i) {
            if (*rates[i] != 0u) AddPercent(*rates[i], char_stat_bonuses[bonus_offset + i]);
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

    for (usize i = 0u; i < after.size(); ++i) {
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
        SeedBaseStats(rec, proto);
        constexpr u32 kStartingSlots = kAccessoryStart + kRetailAccessorySlots;
        if (proto.starting_equipment.size() >= kStartingSlots) {
            for (u32 slot = 0; slot < kStartingSlots; ++slot) rec.equip.SetSlot(slot, proto.starting_equipment[slot]);
        }
        RebuildCharacterStats(rec, &catalog, state.limits, state.char_stat_bonuses);
        rec.hp = rec.derived_stats.max_hp;
        rec.ap = rec.derived_stats.max_ap;
    }
}

} // namespace bof3::sim_party
