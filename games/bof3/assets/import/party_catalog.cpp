#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/resources.hpp>
#include <bof3/assets/schema/types.hpp>
#include <engine/core/bytes.hpp>
#include <engine/sim/luau_host.hpp>

#include "catalog.hpp"

#include <array>
#include <bit>
#include <cctype>

namespace bof3::assets::import {
namespace {
using bof3::assets::formats::kUsaAddresses;
using bof3::assets::formats::MessageTable;
using sim::PrototypeDb;
using sim::PrototypeRecord;

Str Message(const MessageTable& table, usize index) {
    const auto slot = table.slots.at(index);
    if (!slot) throw std::runtime_error("missing character catalog text");
    return CatalogName(table.messages.at(*slot));
}

PrototypeRecord Named(Str category, Str name, u32 index) {
    PrototypeRecord record;
    record.category = std::move(category);
    if (name.empty()) throw std::runtime_error("empty party catalog name");
    for (char c : name) {
        if (c != '\'') record.id.push_back(static_cast<char>(std::tolower(static_cast<u8>(c))));
    }
    if (name == "???") record.id = "question";
    record.strings["name"] = std::move(name);
    record.numbers["index"] = index;
    return record;
}

void ReadSkills(PrototypeRecord& rec, ByteSpan bytes) {
    usize slot = 0;
    for (byte ability : bytes) {
        if (ability != byte{}) rec.numbers["skill_" + std::to_string(slot++)] = std::to_integer<u32>(ability);
    }
}

void ReadResistances(PrototypeRecord& rec, ByteSpan bytes) {
    for (usize i = 0; i < bytes.size(); ++i)
        rec.numbers["resistance_" + std::to_string(i)] = std::to_integer<u32>(bytes[i]);
}

constexpr u32 kNibbleBits = 4u;
constexpr u32 kNibbleMask = 15u;
constexpr u32 kDragonFormCharIndex = 10u;
constexpr usize kCharNameBytes = 5u;
constexpr usize kCharLevelOffset = 6u;
constexpr usize kCharExpOffset = 8u;
constexpr usize kCharEquipOffset = 14u;
constexpr usize kCharStatsOffset = 28u;
constexpr usize kCharResistOffset = 43u;
constexpr usize kCharResistCount = 9u;
constexpr usize kCharSkillOffset = 92u;
constexpr usize kCharSkillCount = 30u;
constexpr usize kMasterNameSlotBase = 273u;
constexpr usize kMasterDescSlotBase = 290u;
constexpr usize kStatusMenuModule = 4u;
constexpr byte kMasterSkillEnd{0xff};
constexpr usize kGrowthApByteOffset = 3u;
constexpr usize kGrowthPwrDefOffset = 4u;
constexpr usize kGrowthAglIntOffset = 5u;

void DecodeGrowth(ByteSpan game, PrototypeRecord& rec, u32 index, PrototypeDb& db) {
    // Seven contiguous growth tables immediately follow the last USA ability (MeteorStrike).
    constexpr usize kStart = 0x368dc - 0x800;
    constexpr usize kLevels = 99;
    constexpr usize kStride = 8;
    const usize first = kStart + kStride * kLevels * index;
    if (game.size() < first + kLevels * kStride) throw std::runtime_error("truncated character growth table");
    rec.numbers["growth_levels"] = kLevels;
    u32 experience = 0;
    for (usize i = 0; i < kLevels; ++i) {
        const auto row = game.subspan(first + i * kStride, kStride);
        const auto step = core::LoadLe<u16>(row.data());
        // The last Peco row is all zeroes. Keep the row and its threshold.
        if (step) rec.numbers["growth_step"] = step;
        experience += step;
        PrototypeRecord gain;
        gain.category = "growth";
        gain.id = rec.id + "_" + std::to_string(i + 1);
        gain.numbers["exp"] = experience;
        gain.numbers["step"] = step;
        gain.numbers["hp"] = std::to_integer<u32>(row[2]);
        gain.numbers["ap"] = std::to_integer<u32>(row[kGrowthApByteOffset]);
        gain.numbers["pwr"] = std::to_integer<u32>(row[kGrowthPwrDefOffset]) >> kNibbleBits;
        gain.numbers["def"] = std::to_integer<u32>(row[kGrowthPwrDefOffset]) & kNibbleMask;
        gain.numbers["agl"] = std::to_integer<u32>(row[kGrowthAglIntOffset]) >> kNibbleBits;
        gain.numbers["intel"] = std::to_integer<u32>(row[kGrowthAglIntOffset]) & kNibbleMask;
        ReadSkills(gain, row.last(2));
        db.Upsert(std::move(gain));
    }
}

void DecodeCharacters(ByteSpan status, ByteSpan game, PrototypeDb& db) {
    // The opening Whelp follows the seven party members in USA STATUS and START.
    constexpr usize kStart = 0x1b114 - 0x800;
    constexpr usize kStride = 164;
    constexpr auto kIndices = std::to_array<u32>({0, 1, 2, 3, 4, 5, 6, 10});
    constexpr auto kStats = std::to_array<cstr>({"hp", "ap", "pwr", "def", "agl", "intel"});
    constexpr auto kEquipment = std::to_array<cstr>({"weapon", "shield", "head", "armor", "accessory", "accessory2"});
    if (status.size() < kStart + kStride * kIndices.size()) throw std::runtime_error("truncated character records");
    for (usize i = 0; i < kIndices.size(); ++i) {
        const auto row = status.subspan(kStart + i * kStride, kStride);
        const auto index = std::to_integer<u32>(row[kCharNameBytes]);
        if (index != kIndices[i]) throw std::runtime_error("invalid character row");
        auto rec = Named(index == kDragonFormCharIndex ? "dragon_form" : "character",
                         CatalogName(row.first(kCharNameBytes)), index);
        rec.numbers["level"] = std::to_integer<u32>(row[kCharLevelOffset]);
        rec.numbers["exp"] = core::LoadLe<u32>(row.data() + kCharExpOffset);
        for (usize j = 0; j < kStats.size(); ++j) {
            rec.numbers[kStats[j]] = core::LoadLe<u16>(row.data() + kCharStatsOffset + 2 * j);
        }
        for (usize j = 0; j < kEquipment.size(); ++j) {
            rec.numbers[kEquipment[j]] = std::to_integer<u32>(row[kCharEquipOffset + j]);
        }
        ReadResistances(rec, row.subspan(kCharResistOffset, kCharResistCount));
        ReadSkills(rec, row.subspan(kCharSkillOffset, kCharSkillCount));
        if (index != kDragonFormCharIndex) DecodeGrowth(game, rec, index, db);
        db.Upsert(std::move(rec));
    }
}

void DecodeMasters(ByteSpan menu, const MessageTable& text, PrototypeDb& db) {
    // SISYOU stores the level/ability pairs immediately before the signed growth modifiers.
    constexpr usize kSkills = 0x3c88 - 0x800;
    constexpr usize kModifiers = 0x3d54 - 0x800;
    constexpr usize kStride = 12;
    constexpr usize kCount = (kModifiers - kSkills) / kStride;
    constexpr auto kFields = std::to_array<cstr>({"hp_mod", "ap_mod", "pwr_mod", "def_mod", "agl_mod", "intel_mod"});
    if (menu.size() < kModifiers + kFields.size() * kCount) throw std::runtime_error("truncated Master records");
    for (u32 i = 0; i < kCount; ++i) {
        auto rec = Named("master", Message(text, kMasterNameSlotBase + i), i);
        rec.strings["description"] = CatalogDescription(text, kMasterDescSlotBase + i);
        for (usize j = 0; j < kFields.size(); ++j) {
            rec.numbers[kFields[j]] = std::bit_cast<i8>(menu[kModifiers + kFields.size() * i + j]);
        }
        const auto lessons = menu.subspan(kSkills + i * kStride, kStride);
        for (usize j = 0; j < kStride; j += 2) {
            if (lessons[j + 1] == kMasterSkillEnd) break;
            const auto suffix = j == 0 ? Str{} : "_" + std::to_string(j / 2);
            rec.numbers["milestone_level" + suffix] = std::to_integer<u32>(lessons[j]);
            rec.numbers["milestone_skill" + suffix] = std::to_integer<u32>(lessons[j + 1]);
        }
        db.Upsert(std::move(rec));
    }
}

constexpr usize kGeneCosts = 0xa847c - 0x8a000;
constexpr usize kGeneNames = 0xa8490 - 0x8a000;
constexpr usize kGeneRecipes = 0xa8558 - 0x8a000;
constexpr usize kGeneAffinities = 0xa857c - 0x8a000;
constexpr usize kGeneBasicStats = 0xa8678 - 0x8a000;
constexpr usize kGeneRanks = 0xa8694 - 0x8a000;
constexpr usize kGeneBasicSkills = 0xa86a4 - 0x8a000;
constexpr usize kGeneSpecialStats = 0xa86e0 - 0x8a000;
constexpr usize kGeneSpecialSkills = 0xa8808 - 0x8a000;
constexpr u32 kGeneBasicForms = 4u;
constexpr u32 kGeneSpecialForms = 21u;
constexpr u32 kGeneCount = 18u;
constexpr usize kGeneBasicSkillCount = 3u;
constexpr usize kGeneSpecialSkillCount = 8u;
constexpr usize kGeneAffinityCount = 5u;
constexpr usize kGeneSpecialRowStride = 14u;
constexpr usize kGeneWhelpRefRow = 3u;
constexpr usize kGeneRecipeRowCount = 11u;
constexpr u32 kGeneEmptyRecipe = 0xFFu;
constexpr usize kGeneNameSlotBase = 370u;
constexpr usize kGeneDescSlotBase = 388u;
constexpr f64 kGeneStatScale = 10.0;
constexpr u32 kSpliceKaiserControlled = 4u;
constexpr u32 kSpliceFailA = 7u;
constexpr u32 kSpliceBerserk = 8u;
constexpr u32 kSpliceFailB = 9u;
constexpr u32 kSpliceHybridBase = 15u;

void ApplyBaseGeneAffinities(ByteSpan battle, u32 index, PrototypeRecord& gene) {
    ReadSkills(gene, battle.subspan(kGeneBasicSkills + kGeneBasicSkillCount * (kGeneBasicForms + index),
                                    kGeneBasicSkillCount));
    for (usize j = 0; j < kGeneAffinityCount; ++j) {
        const auto affinity = std::bit_cast<i8>(battle[kGeneAffinities + kGeneSpecialRowStride * index + j]);
        if (!affinity) continue;
        if (affinity < -2 || affinity > 2) throw std::runtime_error("invalid Dragon Gene affinity");
        const auto rank = battle[kGeneRanks + static_cast<usize>(2 + affinity)];
        gene.numbers["resistance_" + std::to_string(j)] = std::to_integer<u32>(rank);
    }
}

void ApplySpliceIdentity(u32 index, Str& id) {
    // Three Kaiser rows, two Whelps and the ally-specific Hybrids share their menu labels.
    if (index == kSpliceKaiserControlled) id += "_controlled";
    if (index == kSpliceFailA || index == kSpliceFailB) id += "_failure";
    if (index == kSpliceBerserk) id += "_berserk";
    if (index >= kSpliceHybridBase) id += "_" + std::to_string(index - kSpliceHybridBase);
}

void DecodeDragonSplices(ByteSpan battle, const MessageTable& forms, Span<const Str> ids, PrototypeDb& db) {
    constexpr auto kStats = std::to_array<cstr>({"hp_mult", "pwr_mult", "def_mult", "agl_mult", "intel_mult"});
    for (u32 i = 0; i < kGeneBasicForms + kGeneSpecialForms; ++i) {
        const auto label = std::to_integer<u32>(battle[kGeneNames + i]);
        auto form = Named("dragon_splice", Message(forms, label), i);
        const bool basic = i < kGeneBasicForms;
        const usize row = basic ? i : i - kGeneBasicForms;
        const auto offset =
            basic ? kGeneBasicStats + row * kStats.size() : kGeneSpecialStats + row * kGeneSpecialRowStride;
        for (usize j = 0; j < kStats.size(); ++j) {
            form.numbers[kStats[j]] = std::to_integer<u32>(battle[offset + j]) / kGeneStatScale;
        }
        // The unmodified Whelp row supplies the neutral ranks for the four basic forms.
        const auto resistances = basic ? kGeneSpecialStats + kGeneWhelpRefRow * kGeneSpecialRowStride : offset;
        ReadResistances(form, battle.subspan(resistances + kStats.size(), kCharResistCount));
        ReadSkills(form,
                   basic ? battle.subspan(kGeneBasicSkills + kGeneBasicSkillCount * row, kGeneBasicSkillCount)
                         : battle.subspan(kGeneSpecialSkills + kGeneSpecialSkillCount * row, kGeneSpecialSkillCount));
        ApplySpliceIdentity(i, form.id);
        if (!basic && row < kGeneRecipeRowCount) {
            for (usize j = 0; j < kGeneBasicSkillCount; ++j) {
                const auto gene = std::to_integer<u32>(battle[kGeneRecipes + row * kGeneBasicSkillCount + j]);
                if (gene == kGeneEmptyRecipe) break;
                form.strings["gene_" + std::to_string(j)] = ids[gene];
            }
        }
        db.Upsert(std::move(form));
    }
}

void DecodeGenes(ByteSpan battle, const MessageTable& text, const MessageTable& forms, PrototypeDb& db) {
    // USA battle module 0. Costs, menu slots and recipe rows all use the same zero-based gene indices.
    if (battle.size() < kGeneSpecialSkills + kGeneSpecialSkillCount * kGeneSpecialForms) {
        throw std::runtime_error("truncated Dragon Gene table");
    }
    std::array<Str, kGeneCount> ids;
    for (u32 i = 0; i < kGeneCount; ++i) {
        auto gene = Named("dragon_gene", Message(text, kGeneNameSlotBase + i), i);
        gene.flags["base"] = true;
        gene.strings["description"] = CatalogDescription(text, kGeneDescSlotBase + i);
        gene.numbers["ap_cost"] = std::to_integer<u32>(battle[kGeneCosts + i]);
        if (i < kGeneAffinityCount) ApplyBaseGeneAffinities(battle, i, gene);
        ids[i] = gene.id;
        db.Upsert(std::move(gene));
    }
    DecodeDragonSplices(battle, forms, ids, db);
}

} // namespace

void LowerPartyCatalog(const CatalogSource& disc, PrototypeDb& db) {
    const auto resources = ReadArchive(disc, "bin/etc/afldkwa.emi");
    const auto text = bof3::assets::formats::ParseResources(Entry(resources, kUsaAddresses.resources));
    const auto menu = ReadArchive(disc, "bin/etc/sisyou.emi");
    const auto status = ReadArchive(disc, "bin/etc/status.emi");
    DecodeMasters(Entry(menu, kUsaAddresses.modules[kStatusMenuModule]), text.first, db);
    const auto game = ReadArchive(disc, "bin/etc/game.emi");
    DecodeCharacters(Entry(status, kUsaAddresses.modules[kStatusMenuModule]), Entry(game, kUsaAddresses.game), db);
    const auto battle = ReadArchive(disc, "bin/battle/battle.emi");
    const auto labels = bof3::assets::formats::ParseResources(Entry(battle, kUsaAddresses.resources));
    DecodeGenes(Entry(battle, kUsaAddresses.modules[0]), text.second, labels.first, db);
    LowerFishingCatalog(disc, db);
    LowerMinigamesCatalog(disc, db);
}

extern "C" bool engine_load_party(const char* source, PrototypeDb* out, Str* error) {
    return LoadCatalog(source, out, error, [](const CatalogSource& disc) {
        PrototypeDb db;
        LowerPartyCatalog(disc, db);
        return db;
    });
}

} // namespace bof3::assets::import
