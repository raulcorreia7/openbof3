#include <bof3/assets/formats/abilities.hpp>
#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/messages.hpp>
#include <bof3/assets/formats/records.hpp>
#include <bof3/assets/formats/resources.hpp>
#include <bof3/data/disc_content_compiler.hpp>
#include <content/localization/text.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/vfs/source.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <format>
#include <limits>
#include <stdexcept>
#include <utility>

namespace bof3::data {
namespace {

using bof3::assets::formats::kUsaAddresses;
using bof3::assets::formats::kUsaShops;
using bof3::assets::formats::MessageTable;
using bof3::assets::formats::ShopCategory;
using bof3::assets::formats::SliceEmiEntry;

// Retail binary table offsets within NTSC-U EMI module payloads (zero retail data bytes).
constexpr usize kGameHeaderBytes = 0x800u;
constexpr u32 kHelpRefBase = 0x4000u;
constexpr usize kItemNameBytes = 12u;
constexpr u32 kFirstFishingAccessoryId = 28u;
constexpr usize kItemFlagsOffset = 12u;
constexpr usize kEquipFlagsOffset = 13u;
constexpr usize kEquipSlotOffset = 14u;
constexpr usize kWeaponElementOffset = 15u;
constexpr usize kWearableAglOffset = 15u;
constexpr usize kWeaponAglOffset = 16u;
constexpr usize kWeaponPwrOffset = 18u;
constexpr usize kArmorDefOffset = 16u;
constexpr usize kHelpRefTailOffset = 4u;

constexpr usize kGrowthStart = 0x368dcu - kGameHeaderBytes;
constexpr usize kGrowthLevels = 99u;
constexpr usize kGrowthStride = 8u;
constexpr usize kGrowthApByteOffset = 3u;
constexpr usize kGrowthPwrDefOffset = 4u;
constexpr usize kGrowthAglIntOffset = 5u;
constexpr u32 kNibbleBits = 4u;
constexpr u32 kNibbleMask = 15u;

constexpr usize kStatusStart = 0x1b114u - kGameHeaderBytes;
constexpr usize kStatusStride = 164u;
constexpr usize kCharNameBytes = 5u;
constexpr usize kCharLevelOffset = 6u;
constexpr usize kCharExpOffset = 8u;
constexpr usize kCharEquipOffset = 14u;
constexpr usize kCharEquipCount = 6u;
constexpr usize kCharStatsOffset = 28u;
constexpr usize kCharWillpowerOffset = kCharStatsOffset + 14u;
constexpr usize kCharResistOffset = 43u;
constexpr usize kCharResistCount = 9u;
constexpr usize kCharRateOffset = kCharResistOffset + kCharResistCount;
constexpr usize kCharSkillOffset = 92u;
constexpr usize kCharSkillCount = 30u;
constexpr u32 kDragonFormCharIndex = 10u;

constexpr usize kStatusMenuModule = 4u;
constexpr usize kMasterSkillsOffset = 0x3c88u - kGameHeaderBytes;
constexpr usize kMasterModsOffset = 0x3d54u - kGameHeaderBytes;
constexpr usize kMasterStride = 12u;
constexpr usize kMasterCount = (kMasterModsOffset - kMasterSkillsOffset) / kMasterStride;
constexpr usize kMasterNameSlotBase = 273u;
constexpr usize kMasterDescSlotBase = 290u;
constexpr byte kMasterSkillEnd{0xff};

constexpr usize kGeneCostsOffset = 0xa847cu - 0x8a000u;
constexpr usize kGeneNamesOffset = 0xa8490u - 0x8a000u;
constexpr usize kGeneRecipesOffset = 0xa8558u - 0x8a000u;
constexpr usize kGeneAffinitiesOffset = 0xa857cu - 0x8a000u;
constexpr usize kGeneBasicStatsOffset = 0xa8678u - 0x8a000u;
constexpr usize kGeneRanksOffset = 0xa8694u - 0x8a000u;
constexpr usize kGeneBasicSkillsOffset = 0xa86a4u - 0x8a000u;
constexpr usize kGeneSpecialStatsOffset = 0xa86e0u - 0x8a000u;
constexpr usize kGeneSpecialSkillsOffset = 0xa8808u - 0x8a000u;
constexpr u32 kGeneBasicForms = 4u;
constexpr u32 kGeneSpecialForms = 21u;
constexpr u32 kGeneCount = 18u;
constexpr usize kGeneBasicSkillCount = 3u;
constexpr usize kGeneSpecialSkillCount = 8u;
constexpr usize kGeneAffinityCount = 5u;
constexpr usize kGeneAffinityRowSize = 14u;
constexpr usize kGeneSpecialRowStride = 14u;
constexpr usize kGeneWhelpRefRow = 3u;
constexpr usize kGeneRecipeRowCount = 11u;
constexpr usize kGeneRecipeSlots = 3u;
constexpr usize kGeneNameSlotBase = 370u;
constexpr usize kGeneDescSlotBase = 388u;
constexpr u32 kSpliceKaiserControlled = 4u;
constexpr u32 kSpliceFailA = 7u;
constexpr u32 kSpliceBerserk = 8u;
constexpr u32 kSpliceFailB = 9u;
constexpr u32 kSpliceHybridBase = 15u;

constexpr char32_t kAsciiLimit = 128u;

struct ItemTableLayout {
    usize start = 0u;
    usize stride = 0u;
};

constexpr std::array<ItemTableLayout, 5u> kItemTables{{
    {0x33964u - kGameHeaderBytes, 18u},
    {0x340dcu - kGameHeaderBytes, 24u},
    {0x348a4u - kGameHeaderBytes, 22u},
    {0x34e7cu - kGameHeaderBytes, 20u},
    {0x33fdcu - kGameHeaderBytes, 16u},
}};

[[nodiscard]] Str SlugId(StrView name, StrView fallback_prefix, u32 index) {
    if (name == "???") return "question";
    Str slug;
    slug.reserve(name.size());
    for (char c : name) {
        const auto uc = static_cast<u8>(c);
        if (std::isalnum(uc) != 0) {
            slug.push_back(static_cast<char>(std::tolower(uc)));
        } else if (c == ' ' || c == '-' || c == '_') {
            if (!slug.empty() && slug.back() != '_') slug.push_back('_');
        }
    }
    while (!slug.empty() && slug.back() == '_') slug.pop_back();
    if (slug.empty()) return std::format("{}_{}", fallback_prefix, index);
    return slug;
}

[[nodiscard]] Str DecodeMessageSlot(const MessageTable& table, usize slot) {
    if (slot >= table.slots.size() || !table.slots[slot].has_value()) return {};
    const usize msg_idx = *table.slots[slot];
    if (msg_idx >= table.messages.size()) return {};
    const auto decoded = sdk::l10n::DecodeText(sdk::l10n::TextEncoding::Message, table.messages[msg_idx]);
    Str out;
    for (const auto& token : decoded.tokens) {
        if (const auto* ch = std::get_if<char32_t>(&token)) {
            if (*ch == U'：') {
                out.push_back(':');
            } else if (*ch == U'，') {
                out.push_back(',');
            } else if (*ch < kAsciiLimit) {
                out.push_back(static_cast<char>(*ch));
            }
        } else if (const auto* ctrl = std::get_if<sdk::l10n::TextControl>(&token)) {
            if (ctrl->code == sdk::l10n::TextCode::End) break;
            if (ctrl->code == sdk::l10n::TextCode::Newline) out.push_back('\n');
            if (ctrl->code == sdk::l10n::TextCode::Page) out.push_back('\f');
        }
    }
    return out;
}

[[nodiscard]] Expected<std::vector<byte>, Str> ReadRequiredFile(const DiscContentReader& reader, StrView rel_path) {
    if (!reader.read_file) return std::unexpected(Str{"disc reader has no read_file callback"});
    if (auto bytes = reader.read_file(rel_path); bytes.has_value() && !bytes->empty()) {
        return std::move(*bytes);
    }
    const Str upper = core::ToUpperAscii(rel_path);
    if (upper != rel_path) {
        if (auto bytes = reader.read_file(upper); bytes.has_value() && !bytes->empty()) {
            return std::move(*bytes);
        }
    }
    return std::unexpected(std::format("missing required disc archive '{}'", rel_path));
}

struct ItemRow {
    ByteSpan bytes;
    const MessageTable& help_bank;
    u32 index;

    template <class Prototype> [[nodiscard]] Prototype Decode(StrView kind) const {
        Prototype item{};
        item.id = std::format("{}_{}", kind, index);
        item.retail_index = index;
        item.name = catalog_text::DecodeNameBytes(bytes.first(kItemNameBytes));
        item.price = core::LoadLe<u16>(bytes.data() + bytes.size() - sizeof(u16));
        const u32 ref = core::LoadLe<u16>(bytes.data() + bytes.size() - kHelpRefTailOffset);
        if (ref < kHelpRefBase) throw std::runtime_error("invalid item help reference");
        item.effect_id = ref - kHelpRefBase;
        if (ref != kHelpRefBase) item.description = DecodeMessageSlot(help_bank, item.effect_id);
        return item;
    }

    template <class Prototype> [[nodiscard]] Prototype Equipment(StrView kind, usize agility_offset) const {
        auto item = Decode<Prototype>(kind);
        item.eligible_mask = std::to_integer<u32>(bytes[kItemFlagsOffset]);
        item.flags = std::to_integer<u32>(bytes[kEquipFlagsOffset]);
        item.slot = std::to_integer<u32>(bytes[kEquipSlotOffset]);
        item.agility = -std::to_integer<i64>(bytes[agility_offset]);
        return item;
    }

    [[nodiscard]] Expected<u32, Str> Extend(ShopCategory category, PrototypeCatalog& out) const {
        switch (category) {
        case ShopCategory::Item:
        case ShopCategory::Vital: {
            auto item = Decode<ItemPrototype>(category == ShopCategory::Item ? "item" : "vital");
            item.category_code = std::to_underlying(category);
            if (category == ShopCategory::Item) item.flags = std::to_integer<u32>(bytes[kItemFlagsOffset]);
            return out.Extend(std::move(item));
        }
        case ShopCategory::Weapon: {
            auto weapon = Equipment<WeaponPrototype>("weapon", kWeaponAglOffset);
            weapon.elements = std::to_integer<u32>(bytes[kWeaponElementOffset]);
            weapon.power = core::LoadLe<u16>(bytes.data() + kWeaponPwrOffset);
            return out.Extend(std::move(weapon));
        }
        case ShopCategory::Armor: {
            auto armor = Equipment<ArmorPrototype>("armor", kWearableAglOffset);
            armor.defense = core::LoadLe<u16>(bytes.data() + kArmorDefOffset);
            return out.Extend(std::move(armor));
        }
        case ShopCategory::Accessory: {
            auto accessory = Equipment<AccessoryPrototype>("accessory", kWearableAglOffset);
            accessory.is_fishing_gear = index >= kFirstFishingAccessoryId;
            return out.Extend(std::move(accessory));
        }
        case ShopCategory::Empty:
            break;
        }
        return std::unexpected(Str{"invalid item table category"});
    }
};

void CompileItemsAndEquipment(ByteSpan game_payload, const MessageTable& help_bank, PrototypeCatalog& out) {
    static_assert(kItemTables.size() == kUsaShops.category_sizes.size());
    if (game_payload.size() < kUsaShops.offset) throw std::runtime_error("truncated GAME.EMI item tables");
    for (usize cat = 0u; cat < kItemTables.size(); ++cat) {
        const auto [start, stride] = kItemTables[cat];
        const usize count = kUsaShops.category_sizes[cat];
        if (start + stride * count > kUsaShops.offset) throw std::runtime_error("item table exceeds shop offset");
        // Slot zero denotes no item in every category.
        for (u32 id = 1u; id < count; ++id) {
            const ItemRow row{
                .bytes = game_payload.subspan(start + stride * id, stride), .help_bank = help_bank, .index = id};
            if (auto result = row.Extend(static_cast<ShopCategory>(cat), out); !result) {
                throw std::runtime_error(result.error());
            }
        }
    }
}

void CompileShops(ByteSpan game_payload, PrototypeCatalog& out) {
    const auto shops = bof3::assets::formats::ParseShops(game_payload);
    u32 shop_idx = 0u;
    for (const auto& row : shops.GetRows()) {
        ShopPrototype proto{};
        proto.id = std::format("shop_{}", shop_idx);
        proto.retail_index = shop_idx++;
        proto.stock.reserve(row.count);
        for (usize i = 0u; i < row.count && i < row.slots.size(); ++i) {
            proto.stock.push_back(ShopStockEntry{
                .category = std::to_underlying(row.slots[i].category),
                .item_index = row.slots[i].index,
            });
        }
        if (auto r = out.Extend(std::move(proto)); !r) throw std::runtime_error(r.error());
    }
}

usize CompileAbilities(ByteSpan game_payload, const MessageTable& help_bank, PrototypeCatalog& out) {
    const auto table = bof3::assets::formats::ParseAbilities(game_payload);
    u32 idx = 0u;
    for (const auto& row : table.rows) {
        const u32 ref = ::core::LoadLe<u16>(row.reserved.data());
        if (ref < kHelpRefBase) throw std::runtime_error("invalid ability help reference");
        AbilityPrototype proto{};
        proto.id = std::format("ability_{}", idx);
        proto.retail_index = idx++;
        proto.name = catalog_text::DecodeNameBytes(row.name);
        proto.description = ref == kHelpRefBase ? Str{} : DecodeMessageSlot(help_bank, ref - kHelpRefBase);
        proto.ap_cost = row.cost;
        proto.power = row.power;
        proto.elements = row.elements;
        proto.type = row.type;
        proto.flags = row.flags;
        proto.ability_flags = row.ability_flags;
        if (auto r = out.Extend(std::move(proto)); !r) throw std::runtime_error(r.error());
    }
    return table.rows.size();
}

void ReadCharacterStats(ByteSpan row, CharacterPrototype& proto) noexcept {
    constexpr std::array kBaseStats{
        &CharacterPrototype::hp,      &CharacterPrototype::ap,      &CharacterPrototype::power,
        &CharacterPrototype::defense, &CharacterPrototype::agility, &CharacterPrototype::intelligence,
    };
    for (usize j = 0u; j < kBaseStats.size(); ++j) {
        proto.*kBaseStats[j] = ::core::LoadLe<u16>(row.data() + kCharStatsOffset + sizeof(u16) * j);
    }
    auto& rates = proto.combat_rates.emplace();
    rates.willpower = std::to_integer<u8>(row[kCharWillpowerOffset]);
    constexpr std::array kRates{
        &CharacterCombatRates::surprise_chance, &CharacterCombatRates::reprisal_chance,
        &CharacterCombatRates::critical_chance, &CharacterCombatRates::evasion,
        &CharacterCombatRates::accuracy,
    };
    for (usize j = 0u; j < kRates.size(); ++j) {
        rates.*kRates[j] = std::to_integer<u8>(row[kCharRateOffset + j]);
    }
}

void ReadCharacterGrowth(ByteSpan game_payload, CharacterPrototype& proto) {
    // STATUS.EMI includes Whelp's starting record, but GAME.EMI has no corresponding level curve.
    if (proto.retail_index == kDragonFormCharIndex) return;
    const usize growth_base = kGrowthStart + kGrowthStride * kGrowthLevels * proto.retail_index;
    if (game_payload.size() < growth_base + kGrowthLevels * kGrowthStride) {
        throw std::runtime_error("truncated character growth table in GAME.EMI");
    }
    proto.growth.reserve(kGrowthLevels);
    i64 cumulative = 0;
    for (usize lv = 0u; lv < kGrowthLevels; ++lv) {
        const ByteSpan grow = game_payload.subspan(growth_base + lv * kGrowthStride, kGrowthStride);
        const i64 step = static_cast<i64>(::core::LoadLe<u16>(grow.data()));
        cumulative += step;
        LevelGrowthRow grow_row{};
        grow_row.level = static_cast<u32>(lv + 1u);
        grow_row.exp_step = step;
        grow_row.cumulative_exp = cumulative;
        grow_row.hp = std::to_integer<i64>(grow[2u]);
        grow_row.ap = std::to_integer<i64>(grow[kGrowthApByteOffset]);
        grow_row.power = static_cast<i64>(std::to_integer<u32>(grow[kGrowthPwrDefOffset]) >> kNibbleBits);
        grow_row.defense = static_cast<i64>(std::to_integer<u32>(grow[kGrowthPwrDefOffset]) & kNibbleMask);
        grow_row.agility = static_cast<i64>(std::to_integer<u32>(grow[kGrowthAglIntOffset]) >> kNibbleBits);
        grow_row.intelligence = static_cast<i64>(std::to_integer<u32>(grow[kGrowthAglIntOffset]) & kNibbleMask);
        for (const byte ab_b : grow.last(2u)) {
            const u32 ab = std::to_integer<u32>(ab_b);
            if (ab != 0u) grow_row.learned_abilities.push_back(ab);
        }
        proto.growth.push_back(std::move(grow_row));
    }
}

void CompileCharacters(ByteSpan status_payload, ByteSpan game_payload, PrototypeCatalog& out) {
    constexpr std::array<u32, 8u> kExpectedIndices{{0u, 1u, 2u, 3u, 4u, 5u, 6u, kDragonFormCharIndex}};
    if (status_payload.size() < kStatusStart + kStatusStride * kExpectedIndices.size()) {
        throw std::runtime_error("truncated STATUS.EMI character records");
    }
    for (usize i = 0u; i < kExpectedIndices.size(); ++i) {
        const ByteSpan row = status_payload.subspan(kStatusStart + i * kStatusStride, kStatusStride);
        const u32 char_index = std::to_integer<u32>(row[kCharNameBytes]);
        if (char_index != kExpectedIndices[i]) throw std::runtime_error("unexpected character index in STATUS.EMI");

        CharacterPrototype proto{};
        proto.retail_index = char_index;
        proto.name = catalog_text::DecodeNameBytes(row.first(kCharNameBytes));
        proto.id = SlugId(proto.name, "char", char_index);
        proto.starting_level = std::to_integer<i64>(row[kCharLevelOffset]);
        proto.starting_exp = static_cast<i64>(::core::LoadLe<u32>(row.data() + kCharExpOffset));
        ReadCharacterStats(row, proto);

        proto.starting_equipment.reserve(kCharEquipCount);
        for (usize j = 0u; j < kCharEquipCount; ++j) {
            proto.starting_equipment.push_back(std::to_integer<u32>(row[kCharEquipOffset + j]));
        }
        proto.resistances.reserve(kCharResistCount);
        for (usize j = 0u; j < kCharResistCount; ++j) {
            proto.resistances.push_back(std::to_integer<u8>(row[kCharResistOffset + j]));
        }
        for (usize j = 0u; j < kCharSkillCount; ++j) {
            const u32 ab = std::to_integer<u32>(row[kCharSkillOffset + j]);
            if (ab != 0u) proto.starting_skills.push_back(ab);
        }

        ReadCharacterGrowth(game_payload, proto);
        if (auto r = out.Extend(std::move(proto)); !r) throw std::runtime_error(r.error());
    }
}

void CompileMasters(ByteSpan sisyou_payload, const MessageTable& afld_first, PrototypeCatalog& out) {
    constexpr std::array kModifiers{&MasterPrototype::hp_mod,      &MasterPrototype::ap_mod,
                                    &MasterPrototype::power_mod,   &MasterPrototype::defense_mod,
                                    &MasterPrototype::agility_mod, &MasterPrototype::intelligence_mod};
    if (sisyou_payload.size() < kMasterModsOffset + kModifiers.size() * kMasterCount) {
        throw std::runtime_error("truncated SISYOU.EMI master table");
    }
    for (u32 i = 0u; i < kMasterCount; ++i) {
        MasterPrototype proto{};
        proto.retail_index = i;
        proto.name = DecodeMessageSlot(afld_first, kMasterNameSlotBase + i);
        proto.id = SlugId(proto.name, "master", i);
        proto.description = DecodeMessageSlot(afld_first, kMasterDescSlotBase + i);
        const auto modifiers = sisyou_payload.subspan(kMasterModsOffset + kModifiers.size() * i, kModifiers.size());
        // Promote the signed wire value before storing a potentially negative stat adjustment.
        for (usize j = 0u; j < kModifiers.size(); ++j) {
            proto.*kModifiers[j] = +std::bit_cast<i8>(modifiers[j]);
        }

        const ByteSpan lessons = sisyou_payload.subspan(kMasterSkillsOffset + i * kMasterStride, kMasterStride);
        for (usize j = 0u; j < kMasterStride; j += 2u) {
            if (lessons[j + 1u] == kMasterSkillEnd) break;
            proto.milestones.push_back(MasterMilestone{
                .levels_required = std::to_integer<u32>(lessons[j]),
                .ability_index = std::to_integer<u32>(lessons[j + 1u]),
            });
        }
        if (auto r = out.Extend(std::move(proto)); !r) throw std::runtime_error(r.error());
    }
}

using GeneIds = std::array<Str, kGeneCount>;

void AppendSkills(ByteSpan bytes, std::vector<u32>& skills) {
    for (const byte value : bytes) {
        const auto skill = std::to_integer<u32>(value);
        if (skill != 0u) skills.push_back(skill);
    }
}

void CompileGeneBonuses(ByteSpan battle, DragonGenePrototype& gene) {
    const usize row = kGeneBasicForms + gene.retail_index;
    AppendSkills(battle.subspan(kGeneBasicSkillsOffset + kGeneBasicSkillCount * row, kGeneBasicSkillCount),
                 gene.bonus_skills);
    constexpr i32 kNeutralRank = 2;
    for (usize j = 0u; j < kGeneAffinityCount; ++j) {
        const i8 affinity = gene.affinities[j];
        if (affinity == 0) continue;
        if (affinity < -kNeutralRank || affinity > kNeutralRank)
            throw std::runtime_error("invalid dragon gene affinity");
        const i32 rank = kNeutralRank + affinity;
        gene.resistance_overrides.emplace_back(
            static_cast<u32>(j), std::to_integer<u8>(battle[kGeneRanksOffset + static_cast<usize>(rank)]));
    }
}

[[nodiscard]] GeneIds CompileGenes(ByteSpan battle, const MessageTable& labels, PrototypeCatalog& out) {
    GeneIds gene_ids{};
    for (u32 i = 0u; i < kGeneCount; ++i) {
        DragonGenePrototype gene{};
        gene.retail_index = i;
        gene.name = DecodeMessageSlot(labels, kGeneNameSlotBase + i);
        gene.id = SlugId(gene.name, "gene", i);
        gene.description = DecodeMessageSlot(labels, kGeneDescSlotBase + i);
        gene.ap_cost = std::to_integer<i64>(battle[kGeneCostsOffset + i]);
        const ByteSpan affinities =
            battle.subspan(kGeneAffinitiesOffset + kGeneAffinityRowSize * i, kGeneAffinityRowSize);
        gene.affinities.reserve(affinities.size());
        for (const byte affinity : affinities) gene.affinities.push_back(std::bit_cast<i8>(affinity));
        if (i < kGeneAffinityCount) CompileGeneBonuses(battle, gene);
        gene_ids[i] = gene.id;
        if (auto result = out.Extend(std::move(gene)); !result) throw std::runtime_error(result.error());
    }
    return gene_ids;
}

[[nodiscard]] Str SpliceId(StrView name, u32 index) {
    Str id = SlugId(name, "splice", index);
    switch (index) {
    case kSpliceKaiserControlled:
        id += "_controlled";
        break;
    case kSpliceFailA:
    case kSpliceFailB:
        id += "_failure";
        break;
    case kSpliceBerserk:
        id += "_berserk";
        break;
    default:
        if (index >= kSpliceHybridBase) id += "_" + std::to_string(index - kSpliceHybridBase);
    }
    return id;
}

void ReadSpliceStats(ByteSpan battle, usize row, DragonSplicePrototype& splice) {
    constexpr std::array kMultipliers{&DragonSplicePrototype::hp_mult_tenths, &DragonSplicePrototype::power_mult_tenths,
                                      &DragonSplicePrototype::defense_mult_tenths,
                                      &DragonSplicePrototype::agility_mult_tenths,
                                      &DragonSplicePrototype::intelligence_mult_tenths};
    static_assert(kMultipliers.size() + kCharResistCount == kGeneSpecialRowStride);
    const usize offset = splice.is_basic ? kGeneBasicStatsOffset + row * kMultipliers.size()
                                         : kGeneSpecialStatsOffset + row * kGeneSpecialRowStride;
    for (usize j = 0u; j < kMultipliers.size(); ++j) {
        splice.*kMultipliers[j] = std::to_integer<i64>(battle[offset + j]);
    }
    // Basic forms share the Whelp resistance row.
    const usize resistance_row = splice.is_basic ? kGeneWhelpRefRow : row;
    const usize start = kGeneSpecialStatsOffset + resistance_row * kGeneSpecialRowStride + kMultipliers.size();
    splice.resistances.reserve(kCharResistCount);
    for (const byte value : battle.subspan(start, kCharResistCount))
        splice.resistances.push_back(std::to_integer<u8>(value));
}

void ReadSpliceSkills(ByteSpan battle, usize row, const GeneIds& gene_ids, DragonSplicePrototype& splice) {
    const usize start = splice.is_basic ? kGeneBasicSkillsOffset : kGeneSpecialSkillsOffset;
    const usize count = splice.is_basic ? kGeneBasicSkillCount : kGeneSpecialSkillCount;
    AppendSkills(battle.subspan(start + count * row, count), splice.skills);
    if (splice.is_basic || row >= kGeneRecipeRowCount) return;
    const ByteSpan recipe = battle.subspan(kGeneRecipesOffset + row * kGeneRecipeSlots, kGeneRecipeSlots);
    for (const byte value : recipe) {
        const auto index = std::to_integer<usize>(value);
        // Any out-of-range index, including the empty marker 0xff, ends the recipe.
        if (index >= gene_ids.size()) break;
        splice.recipe_genes.push_back(gene_ids[index]);
    }
}

void CompileDragonGenesAndSplices(ByteSpan battle, const MessageTable& afld_second, const MessageTable& battle_labels,
                                  PrototypeCatalog& out) {
    if (battle.size() < kGeneSpecialSkillsOffset + kGeneSpecialSkillCount * kGeneSpecialForms) {
        throw std::runtime_error("truncated BATTLE.EMI dragon gene tables");
    }
    const GeneIds gene_ids = CompileGenes(battle, afld_second, out);
    for (u32 i = 0u; i < kGeneBasicForms + kGeneSpecialForms; ++i) {
        const auto label_slot = std::to_integer<u32>(battle[kGeneNamesOffset + i]);
        DragonSplicePrototype splice{};
        splice.retail_index = i;
        splice.is_basic = i < kGeneBasicForms;
        splice.name = DecodeMessageSlot(battle_labels, label_slot);
        splice.id = SpliceId(splice.name, i);
        const usize row = splice.is_basic ? i : i - kGeneBasicForms;
        ReadSpliceStats(battle, row, splice);
        ReadSpliceSkills(battle, row, gene_ids, splice);
        if (auto result = out.Extend(std::move(splice)); !result) throw std::runtime_error(result.error());
    }
}

void CollectVfsAreaPaths(const io::Vfs& vfs, StrView prefix, std::vector<Str>& out) {
    constexpr std::array<StrView, 5u> kWorlds{
        {"bin/world00", "bin/world01", "bin/world02", "bin/world03", "bin/world04"}};
    for (const StrView world : kWorlds) {
        for (const Str& dir : {Str{world}, core::ToUpperAscii(world)}) {
            const Str full_dir = prefix.empty() ? dir : (Str{prefix} + "/" + dir);
            const auto listed = vfs.List(full_dir);
            if (!listed) continue;
            for (const auto& entry : *listed) {
                if (entry.directory) continue;
                const Str lower_name = core::ToLowerAscii(entry.name);
                if (!lower_name.starts_with("area") || !lower_name.ends_with(".emi")) continue;
                const Str rel = dir + "/" + entry.name;
                if (!std::ranges::contains(out, rel)) out.push_back(rel);
            }
            if (!listed->empty()) break;
        }
    }
}

} // namespace

Str catalog_text::DecodeNameBytes(ByteSpan bytes) {
    const auto text = sdk::l10n::DecodeText(sdk::l10n::TextEncoding::Name, bytes);
    Str out;
    for (const auto& token : text.tokens) {
        if (const auto* ctrl = std::get_if<sdk::l10n::TextControl>(&token)) {
            if (ctrl->code == sdk::l10n::TextCode::End) break;
            continue;
        }
        if (const auto* ch = std::get_if<char32_t>(&token)) {
            if (*ch < kAsciiLimit) out.push_back(static_cast<char>(*ch));
        }
    }
    return out;
}

Expected<PrototypeCatalog, Str> DiscContentCompiler::Compile(const DiscContentReader& reader,
                                                             const CompileOptions& options) {
    PrototypeCatalog catalog{};
    try {
        constexpr auto kPaths =
            std::to_array<StrView>({"bin/etc/game.emi", "bin/etc/first.emi", "bin/etc/status.emi", "bin/etc/sisyou.emi",
                                    "bin/etc/afldkwa.emi", "bin/battle/battle.emi"});
        std::array<std::vector<byte>, kPaths.size()> archives;
        for (usize i = 0u; i < kPaths.size(); ++i) {
            auto bytes = ReadRequiredFile(reader, kPaths[i]);
            if (!bytes) return std::unexpected(bytes.error());
            archives[i] = std::move(*bytes);
        }
        const auto& [game, first, status, sisyou, afld, battle] = archives;
        const auto game_payload = SliceEmiEntry(game, kUsaAddresses.game);
        const auto first_res_span = SliceEmiEntry(first, kUsaAddresses.resources);
        const auto status_payload = SliceEmiEntry(status, kUsaAddresses.modules[kStatusMenuModule]);
        const auto sisyou_payload = SliceEmiEntry(sisyou, kUsaAddresses.modules[kStatusMenuModule]);
        const auto afld_res_span = SliceEmiEntry(afld, kUsaAddresses.resources);
        const auto battle_payload = SliceEmiEntry(battle, kUsaAddresses.modules[0u]);
        const auto battle_res_span = SliceEmiEntry(battle, kUsaAddresses.resources);
        if (!game_payload || !first_res_span || !status_payload || !sisyou_payload || !afld_res_span ||
            !battle_payload || !battle_res_span) {
            return std::unexpected(Str{"required EMI entry missing from retail disc archives"});
        }

        const auto first_res = bof3::assets::formats::ParseResources(*first_res_span);
        const auto afld_res = bof3::assets::formats::ParseResources(*afld_res_span);
        const auto battle_res = bof3::assets::formats::ParseResources(*battle_res_span);

        CompileItemsAndEquipment(*game_payload, first_res.second, catalog);
        CompileShops(*game_payload, catalog);
        const usize ability_count = CompileAbilities(*game_payload, first_res.second, catalog);
        CompileCharacters(*status_payload, *game_payload, catalog);
        CompileMasters(*sisyou_payload, afld_res.first, catalog);
        CompileDragonGenesAndSplices(*battle_payload, afld_res.second, battle_res.first, catalog);

        CompileAreas(reader, options, *battle_payload, ability_count, catalog);

        if (options.freeze) {
            catalog.Freeze();
        } else {
            (void)catalog.RecomputeDigest();
        }
    } catch (const std::exception& err) {
        return std::unexpected(Str{"disc content compiler: "} + err.what());
    }
    return catalog;
}

Expected<PrototypeCatalog, Str> DiscContentCompiler::CompileFromVfs(const io::Vfs& vfs, StrView disc_prefix,
                                                                    const CompileOptions& options) {
    Str prefix{disc_prefix};
    while (!prefix.empty() && prefix.back() == '/') prefix.pop_back();

    const auto open = [&vfs, &prefix](StrView rel_path) -> std::unique_ptr<io::ByteSource> {
        const Str full = prefix.empty() ? Str{rel_path} : (prefix + "/" + Str{rel_path});
        auto opened = vfs.Open(full);
        return opened ? std::move(*opened) : nullptr;
    };
    DiscContentReader reader{};
    reader.open_area = open;
    reader.read_file = [&open](StrView rel_path) -> Opt<std::vector<byte>> {
        const auto opened = open(rel_path);
        if (!opened) return std::nullopt;
        const u64 sz = opened->size();
        if (sz == 0u || sz > static_cast<u64>(std::numeric_limits<usize>::max())) return std::nullopt;
        std::vector<byte> out(static_cast<usize>(sz));
        if (!io::ReadExact(*opened, 0u, ::core::MutByteSpan{out})) return std::nullopt;
        return out;
    };
    reader.list_area_paths = [&vfs, &prefix]() -> std::vector<Str> {
        std::vector<Str> paths;
        CollectVfsAreaPaths(vfs, prefix, paths);
        return paths;
    };
    return Compile(reader, options);
}

} // namespace bof3::data
