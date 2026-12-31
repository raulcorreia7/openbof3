#include <bof3/assets/formats/abilities.hpp>
#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/area.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/encounters.hpp>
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

using bof3::assets::formats::EmiArchive;
using bof3::assets::formats::kUsaAddresses;
using bof3::assets::formats::kUsaShops;
using bof3::assets::formats::MessageTable;
using bof3::assets::formats::ShopCategory;

// Retail binary table offsets within NTSC-U EMI module payloads (zero retail data bytes).
constexpr usize kGameHeaderBytes = 0x800u;
constexpr u32 kHelpRefBase = 0x4000u;
constexpr usize kItemNameBytes = 12u;
constexpr u32 kFirstFishingAccessoryId = 28u;
constexpr usize kItemFlagsOffset = 12u;
constexpr usize kEquipFlagsOffset = 13u;
constexpr usize kEquipSlotOffset = 14u;
constexpr usize kEquipElementOffset = 15u;
constexpr usize kEquipAglOffset = 16u;
constexpr usize kWeaponPwrOffset = 18u;
constexpr usize kArmorDefOffset = 16u;
constexpr usize kHelpRefTailOffset = 4u;

constexpr usize kEnemyPatternTableAddr = 0x800b51f8u;
constexpr u8 kEnemyPatternCount = 35u;
constexpr u8 kUnusedEnemyActionCondition = 99u;
constexpr u8 kBossMarkerByte = 255u;
constexpr u8 kMaxDropRate = 7u;
constexpr usize kSpecialIdOffset = 3u;
constexpr usize kActionPatternOffset = 3u;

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
constexpr usize kCharStatsOffset = 28u;
constexpr usize kCharResistOffset = 43u;
constexpr usize kCharResistCount = 9u;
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
constexpr u32 kGeneEmptyRecipe = 0xFFu;
constexpr usize kGeneNameSlotBase = 370u;
constexpr usize kGeneDescSlotBase = 388u;
constexpr u32 kSpliceKaiserControlled = 4u;
constexpr u32 kSpliceFailA = 7u;
constexpr u32 kSpliceBerserk = 8u;
constexpr u32 kSpliceFailB = 9u;
constexpr u32 kSpliceHybridBase = 15u;

constexpr char32_t kAsciiLimit = 128u;
constexpr usize kChoiceCountMask = 0xfu;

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

[[nodiscard]] Str ToLowerAscii(StrView text) {
    Str out;
    out.reserve(text.size());
    for (char c : text) out.push_back(static_cast<char>(std::tolower(static_cast<u8>(c))));
    return out;
}

[[nodiscard]] Str ToUpperAscii(StrView text) {
    Str out;
    out.reserve(text.size());
    for (char c : text) out.push_back(static_cast<char>(std::toupper(static_cast<u8>(c))));
    return out;
}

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

[[nodiscard]] Str DecodeNameBytes(ByteSpan bytes) {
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

struct DecodedDialogue {
    Str text{};
    std::vector<Str> choices{};
};

[[nodiscard]] DecodedDialogue DecodeFieldDialogue(ByteSpan bytes) {
    using sdk::l10n::TextCode;
    using sdk::l10n::TextControl;
    const auto decoded = sdk::l10n::DecodeText(sdk::l10n::TextEncoding::Message, bytes);
    DecodedDialogue out{};
    bool selecting = false;
    usize remaining = 0u;
    Str cur;
    for (const auto& token : decoded.tokens) {
        if (const auto* ch = std::get_if<char32_t>(&token)) {
            if (*ch == U'：')
                cur.push_back(':');
            else if (*ch == U'，')
                cur.push_back(',');
            else if (*ch < kAsciiLimit)
                cur.push_back(static_cast<char>(*ch));
        } else if (const auto* op = std::get_if<TextControl>(&token)) {
            if (op->code == TextCode::Choice) {
                out.text = std::move(cur);
                cur.clear();
                selecting = true;
            } else if (selecting && op->code == TextCode::Box) {
                if (!op->operand.has_value()) break;
                remaining = std::to_integer<usize>(*op->operand) & kChoiceCountMask;
            } else if (op->code == TextCode::End || op->code == TextCode::BoxEnd) {
                if (!selecting) break;
                if (!cur.empty()) out.choices.push_back(std::move(cur));
                cur.clear();
                if (remaining <= 1u) break;
                --remaining;
            } else if (op->code == TextCode::Newline) {
                cur.push_back('\n');
            } else if (op->code == TextCode::Page) {
                cur.push_back('\f');
            } else if (op->code == TextCode::Number) {
                cur += "{number}";
            } else if (op->code == TextCode::Variable) {
                cur += "{var}";
            } else if (op->code == TextCode::Insert) {
                cur += "{char}";
            }
        }
    }
    if (!selecting) out.text = std::move(cur);
    return out;
}

[[nodiscard]] Expected<std::vector<byte>, Str> ReadRequiredFile(const DiscContentReader& reader, StrView rel_path) {
    if (!reader.read_file) return std::unexpected(Str{"disc reader has no read_file callback"});
    if (auto bytes = reader.read_file(rel_path); bytes.has_value() && !bytes->empty()) {
        return std::move(*bytes);
    }
    const Str upper = ToUpperAscii(rel_path);
    if (upper != rel_path) {
        if (auto bytes = reader.read_file(upper); bytes.has_value() && !bytes->empty()) {
            return std::move(*bytes);
        }
    }
    return std::unexpected(std::format("missing required disc archive '{}'", rel_path));
}

// Fast zero-copy EMI entry slicer built directly on bof3::assets::formats::ParseEmiToc.
[[nodiscard]] Opt<ByteSpan> SliceEmiEntry(ByteSpan archive_bytes, u32 ram_ptr, u16 file_type = 0u) {
    if (archive_bytes.size() < bof3::assets::formats::kEmiSectorSize) return std::nullopt;
    const EmiArchive toc = bof3::assets::formats::ParseEmiToc(archive_bytes, archive_bytes.size());
    for (const auto& entry : toc.entries) {
        if (entry.file_type == file_type && entry.ram_ptr == ram_ptr) {
            const auto off = static_cast<usize>(entry.offset);
            const auto sz = static_cast<usize>(entry.size);
            if (off <= archive_bytes.size() && sz <= archive_bytes.size() - off) {
                return archive_bytes.subspan(off, sz);
            }
        }
    }
    return std::nullopt;
}

[[nodiscard]] u32 ParseAreaIndex(StrView path) noexcept {
    const Str lower = ToLowerAscii(path);
    const usize pos = lower.rfind("area");
    if (pos == Str::npos) return 0u;
    u32 val = 0u;
    bool any = false;
    for (usize i = pos + 4u; i < lower.size(); ++i) {
        const char c = lower[i];
        if (c < '0' || c > '9') break;
        val = val * 10u + static_cast<u32>(c - '0');
        any = true;
    }
    return any ? val : 0u;
}

void CompileItemsAndEquipment(ByteSpan game_payload, const MessageTable& help_bank, PrototypeCatalog& out) {
    if (game_payload.size() < kUsaShops.offset) {
        throw std::runtime_error("truncated GAME.EMI item tables");
    }
    for (u32 cat = 0u; cat < kItemTables.size(); ++cat) {
        const auto [start, stride] = kItemTables[cat];
        const usize count = kUsaShops.category_sizes[cat];
        if (start + stride * count > kUsaShops.offset) {
            throw std::runtime_error("item table exceeds shop offset");
        }
        // Slot 0 denotes empty slot in every retail category.
        for (u32 id = 1u; id < count; ++id) {
            const ByteSpan row = game_payload.subspan(start + stride * id, stride);
            const Str name = DecodeNameBytes(row.first(kItemNameBytes));
            const i64 price = static_cast<i64>(::core::LoadLe<u16>(row.data() + stride - 2u));
            const u32 ref = ::core::LoadLe<u16>(row.data() + stride - kHelpRefTailOffset);
            if (ref < kHelpRefBase) throw std::runtime_error("invalid item help reference");
            const u32 effect_id = ref - kHelpRefBase;
            const Str desc = ref == kHelpRefBase ? Str{} : DecodeMessageSlot(help_bank, effect_id);

            if (cat == std::to_underlying(ShopCategory::Item) || cat == std::to_underlying(ShopCategory::Vital)) {
                ItemPrototype proto{};
                proto.id = cat == std::to_underlying(ShopCategory::Vital) ? std::format("vital_{}", id)
                                                                          : std::format("item_{}", id);
                proto.retail_index = id;
                proto.category_code = cat;
                proto.name = name;
                proto.description = desc;
                proto.price = price;
                proto.effect_id = effect_id;
                proto.flags =
                    cat == std::to_underlying(ShopCategory::Item) ? std::to_integer<u32>(row[kItemFlagsOffset]) : 0u;
                if (auto r = out.Extend(std::move(proto)); !r) throw std::runtime_error(r.error());
            } else if (cat == std::to_underlying(ShopCategory::Weapon)) {
                WeaponPrototype proto{};
                proto.id = std::format("weapon_{}", id);
                proto.retail_index = id;
                proto.name = name;
                proto.description = desc;
                proto.price = price;
                proto.eligible_mask = std::to_integer<u32>(row[kItemFlagsOffset]);
                proto.flags = std::to_integer<u32>(row[kEquipFlagsOffset]);
                proto.slot = std::to_integer<u32>(row[kEquipSlotOffset]);
                proto.elements = std::to_integer<u32>(row[kEquipElementOffset]);
                proto.agility = -static_cast<i64>(std::to_integer<i32>(row[kEquipAglOffset]));
                proto.power = static_cast<i64>(::core::LoadLe<u16>(row.data() + kWeaponPwrOffset));
                proto.effect_id = effect_id;
                if (auto r = out.Extend(std::move(proto)); !r) throw std::runtime_error(r.error());
            } else if (cat == std::to_underlying(ShopCategory::Armor)) {
                ArmorPrototype proto{};
                proto.id = std::format("armor_{}", id);
                proto.retail_index = id;
                proto.name = name;
                proto.description = desc;
                proto.price = price;
                proto.eligible_mask = std::to_integer<u32>(row[kItemFlagsOffset]);
                proto.flags = std::to_integer<u32>(row[kEquipFlagsOffset]);
                proto.slot = std::to_integer<u32>(row[kEquipSlotOffset]);
                proto.agility = -static_cast<i64>(std::to_integer<i32>(row[kEquipElementOffset]));
                proto.defense = static_cast<i64>(::core::LoadLe<u16>(row.data() + kArmorDefOffset));
                proto.effect_id = effect_id;
                if (auto r = out.Extend(std::move(proto)); !r) throw std::runtime_error(r.error());
            } else if (cat == std::to_underlying(ShopCategory::Accessory)) {
                AccessoryPrototype proto{};
                proto.id = std::format("accessory_{}", id);
                proto.retail_index = id;
                proto.name = name;
                proto.description = desc;
                proto.price = price;
                proto.eligible_mask = std::to_integer<u32>(row[kItemFlagsOffset]);
                proto.flags = std::to_integer<u32>(row[kEquipFlagsOffset]);
                proto.slot = std::to_integer<u32>(row[kEquipSlotOffset]);
                proto.agility = -static_cast<i64>(std::to_integer<i32>(row[kEquipElementOffset]));
                proto.effect_id = effect_id;
                proto.is_fishing_gear = id >= kFirstFishingAccessoryId;
                if (auto r = out.Extend(std::move(proto)); !r) throw std::runtime_error(r.error());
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
        proto.name = DecodeNameBytes(row.name);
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

void CompileCharacters(ByteSpan status_payload, ByteSpan game_payload, PrototypeCatalog& out) {
    constexpr std::array<u32, 8u> kExpectedIndices{{0u, 1u, 2u, 3u, 4u, 5u, 6u, 10u}};
    if (status_payload.size() < kStatusStart + kStatusStride * kExpectedIndices.size()) {
        throw std::runtime_error("truncated STATUS.EMI character records");
    }
    for (usize i = 0u; i < kExpectedIndices.size(); ++i) {
        const ByteSpan row = status_payload.subspan(kStatusStart + i * kStatusStride, kStatusStride);
        const u32 char_index = std::to_integer<u32>(row[kCharNameBytes]);
        if (char_index != kExpectedIndices[i]) throw std::runtime_error("unexpected character index in STATUS.EMI");
        if (char_index == kDragonFormCharIndex) continue;

        CharacterPrototype proto{};
        proto.retail_index = char_index;
        proto.name = DecodeNameBytes(row.first(kCharNameBytes));
        proto.id = SlugId(proto.name, "char", char_index);
        proto.starting_level = std::to_integer<i64>(row[kCharLevelOffset]);
        proto.starting_exp = static_cast<i64>(::core::LoadLe<u32>(row.data() + kCharExpOffset));
        proto.hp = static_cast<i64>(::core::LoadLe<u16>(row.data() + kCharStatsOffset + 0u));
        proto.ap = static_cast<i64>(::core::LoadLe<u16>(row.data() + kCharStatsOffset + 2u));
        proto.power = static_cast<i64>(::core::LoadLe<u16>(row.data() + kCharStatsOffset + 4u));
        proto.defense = static_cast<i64>(::core::LoadLe<u16>(row.data() + kCharStatsOffset + 6u));
        proto.agility = static_cast<i64>(::core::LoadLe<u16>(row.data() + kCharStatsOffset + 8u));
        proto.intelligence = static_cast<i64>(::core::LoadLe<u16>(row.data() + kCharStatsOffset + 10u));

        proto.starting_equipment.reserve(6u);
        for (usize j = 0u; j < 6u; ++j) {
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

        const usize growth_base = kGrowthStart + kGrowthStride * kGrowthLevels * char_index;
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
        if (auto r = out.Extend(std::move(proto)); !r) throw std::runtime_error(r.error());
    }
}

void CompileMasters(ByteSpan sisyou_payload, const MessageTable& afld_first, PrototypeCatalog& out) {
    if (sisyou_payload.size() < kMasterModsOffset + 6u * kMasterCount) {
        throw std::runtime_error("truncated SISYOU.EMI master table");
    }
    for (u32 i = 0u; i < kMasterCount; ++i) {
        MasterPrototype proto{};
        proto.retail_index = i;
        proto.name = DecodeMessageSlot(afld_first, kMasterNameSlotBase + i);
        proto.id = SlugId(proto.name, "master", i);
        proto.description = DecodeMessageSlot(afld_first, kMasterDescSlotBase + i);
        proto.hp_mod = std::bit_cast<i8>(sisyou_payload[kMasterModsOffset + 6u * i + 0u]);
        proto.ap_mod = std::bit_cast<i8>(sisyou_payload[kMasterModsOffset + 6u * i + 1u]);
        proto.power_mod = std::bit_cast<i8>(sisyou_payload[kMasterModsOffset + 6u * i + 2u]);
        proto.defense_mod = std::bit_cast<i8>(sisyou_payload[kMasterModsOffset + 6u * i + 3u]);
        proto.agility_mod = std::bit_cast<i8>(sisyou_payload[kMasterModsOffset + 6u * i + 4u]);
        proto.intelligence_mod = std::bit_cast<i8>(sisyou_payload[kMasterModsOffset + 6u * i + 5u]);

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

void CompileDragonGenesAndSplices(ByteSpan battle_payload, const MessageTable& afld_second,
                                  const MessageTable& battle_labels, PrototypeCatalog& out) {
    if (battle_payload.size() < kGeneSpecialSkillsOffset + kGeneSpecialSkillCount * kGeneSpecialForms) {
        throw std::runtime_error("truncated BATTLE.EMI dragon gene tables");
    }
    std::array<Str, kGeneCount> gene_ids{};
    for (u32 i = 0u; i < kGeneCount; ++i) {
        DragonGenePrototype gene{};
        gene.retail_index = i;
        gene.name = DecodeMessageSlot(afld_second, kGeneNameSlotBase + i);
        gene.id = SlugId(gene.name, "gene", i);
        gene.description = DecodeMessageSlot(afld_second, kGeneDescSlotBase + i);
        gene.ap_cost = std::to_integer<i64>(battle_payload[kGeneCostsOffset + i]);
        gene.affinities.reserve(kGeneAffinityRowSize);
        for (usize j = 0u; j < kGeneAffinityRowSize; ++j) {
            gene.affinities.push_back(
                std::bit_cast<i8>(battle_payload[kGeneAffinitiesOffset + kGeneAffinityRowSize * i + j]));
        }
        if (i < kGeneAffinityCount) {
            const ByteSpan skills = battle_payload.subspan(
                kGeneBasicSkillsOffset + kGeneBasicSkillCount * (kGeneBasicForms + i), kGeneBasicSkillCount);
            for (const byte sb : skills) {
                const u32 ab = std::to_integer<u32>(sb);
                if (ab != 0u) gene.bonus_skills.push_back(ab);
            }
            for (usize j = 0u; j < kGeneAffinityCount; ++j) {
                const i8 aff = gene.affinities[j];
                if (aff == 0) continue;
                if (aff < -2 || aff > 2) throw std::runtime_error("invalid dragon gene affinity");
                const u8 rank = std::to_integer<u8>(battle_payload[kGeneRanksOffset + static_cast<usize>(2 + aff)]);
                gene.resistance_overrides.emplace_back(static_cast<u32>(j), rank);
            }
        }
        gene_ids[i] = gene.id;
        if (auto r = out.Extend(std::move(gene)); !r) throw std::runtime_error(r.error());
    }

    for (u32 i = 0u; i < kGeneBasicForms + kGeneSpecialForms; ++i) {
        const u32 label_slot = std::to_integer<u32>(battle_payload[kGeneNamesOffset + i]);
        DragonSplicePrototype splice{};
        splice.retail_index = i;
        splice.is_basic = i < kGeneBasicForms;
        splice.name = DecodeMessageSlot(battle_labels, label_slot);
        splice.id = SlugId(splice.name, "splice", i);
        if (i == kSpliceKaiserControlled) splice.id += "_controlled";
        if (i == kSpliceFailA || i == kSpliceFailB) splice.id += "_failure";
        if (i == kSpliceBerserk) splice.id += "_berserk";
        if (i >= kSpliceHybridBase) splice.id += "_" + std::to_string(i - kSpliceHybridBase);

        const usize row = splice.is_basic ? i : i - kGeneBasicForms;
        const usize offset =
            splice.is_basic ? kGeneBasicStatsOffset + row * 5u : kGeneSpecialStatsOffset + row * kGeneSpecialRowStride;
        splice.hp_mult_tenths = std::to_integer<i64>(battle_payload[offset + 0u]);
        splice.power_mult_tenths = std::to_integer<i64>(battle_payload[offset + 1u]);
        splice.defense_mult_tenths = std::to_integer<i64>(battle_payload[offset + 2u]);
        splice.agility_mult_tenths = std::to_integer<i64>(battle_payload[offset + 3u]);
        splice.intelligence_mult_tenths = std::to_integer<i64>(battle_payload[offset + 4u]);

        const usize res_offset =
            splice.is_basic ? kGeneSpecialStatsOffset + kGeneWhelpRefRow * kGeneSpecialRowStride : offset;
        splice.resistances.reserve(kCharResistCount);
        for (usize j = 0u; j < kCharResistCount; ++j) {
            splice.resistances.push_back(std::to_integer<u8>(battle_payload[res_offset + 5u + j]));
        }
        const ByteSpan skill_span =
            splice.is_basic
                ? battle_payload.subspan(kGeneBasicSkillsOffset + kGeneBasicSkillCount * row, kGeneBasicSkillCount)
                : battle_payload.subspan(kGeneSpecialSkillsOffset + kGeneSpecialSkillCount * row,
                                         kGeneSpecialSkillCount);
        for (const byte sb : skill_span) {
            const u32 ab = std::to_integer<u32>(sb);
            if (ab != 0u) splice.skills.push_back(ab);
        }
        if (!splice.is_basic && row < kGeneRecipeRowCount) {
            for (usize j = 0u; j < kGeneBasicSkillCount; ++j) {
                const u32 g = std::to_integer<u32>(battle_payload[kGeneRecipesOffset + row * kGeneBasicSkillCount + j]);
                if (g == kGeneEmptyRecipe || g >= gene_ids.size()) break;
                splice.recipe_genes.push_back(gene_ids[g]);
            }
        }
        if (auto r = out.Extend(std::move(splice)); !r) throw std::runtime_error(r.error());
    }
}

void CompileAreaArchive(StrView area_path, ByteSpan area_bytes, ByteSpan battle_payload, usize ability_count,
                        const CompileOptions& options, u32& next_enemy, u32& next_formation, u32& next_boss,
                        u32& next_dialogue, PrototypeCatalog& out) {
    const Str norm_path = ToLowerAscii(area_path);
    const u32 area_idx = ParseAreaIndex(norm_path);
    AreaPrototype area{};
    area.id = std::format("area_{:03}", area_idx);
    area.area_index = area_idx;
    area.emi_path = norm_path;

    if (options.parse_areas) {
        if (const auto map_span = SliceEmiEntry(area_bytes, kUsaAddresses.map); map_span.has_value()) {
            const auto parsed_area = bof3::assets::formats::ParseArea(*map_span);
            const auto& layout = parsed_area.Layout();
            area.width = layout.width;
            area.height = layout.height;
            area.tile_count = static_cast<u32>(layout.tiles.size());
            area.cell_count = static_cast<u32>(layout.cells.size());
        }
    }

    if (options.parse_encounters) {
        if (const auto enc_span = SliceEmiEntry(area_bytes, kUsaAddresses.encounters); enc_span.has_value()) {
            const auto block = bof3::assets::formats::ParseEncounters(*enc_span);
            const auto pattern_at = [&](u8 index) -> u32 {
                constexpr usize kTableOffset = kEnemyPatternTableAddr - kUsaAddresses.modules[0];
                if (index >= kEnemyPatternCount || kTableOffset + index >= battle_payload.size()) {
                    throw std::runtime_error("invalid enemy AI decision pattern");
                }
                return std::to_integer<u32>(battle_payload[kTableOffset + index]);
            };
            const auto make_loot = [](bof3::assets::formats::EnemyItem item) -> LootEntry {
                const auto& sizes = kUsaShops.category_sizes;
                if (item.category >= sizes.size() || item.index >= sizes[item.category] || item.rate > kMaxDropRate) {
                    throw std::runtime_error("invalid enemy loot item");
                }
                return LootEntry{
                    .item_index = item.index,
                    .category = item.category,
                    .rate = item.rate,
                    .flags = item.flags,
                };
            };

            u32 enc_slot = 0u;
            for (const auto& enc : block.encounters) {
                if (enc.rate != 0u) {
                    FormationPrototype form{};
                    form.id = std::format("formation_{}", next_formation++);
                    form.area_path = norm_path;
                    form.encounter_slot = enc_slot;
                    form.rate = enc.rate;
                    for (const u8 eslot : enc.enemies) {
                        if (eslot != 0xFFu) form.enemy_slots.push_back(eslot);
                    }
                    if (auto r = out.Extend(std::move(form)); !r) throw std::runtime_error(r.error());
                    ++area.encounter_count;
                }
                ++enc_slot;
            }

            for (const auto& raw : block.enemies) {
                if (raw.hp == 0u) continue;
                EnemyPrototype unit{};
                unit.id = std::format("enemy_{}", next_enemy++);
                unit.retail_index = raw.id;
                unit.area_path = norm_path;
                unit.name = DecodeNameBytes(std::as_bytes(std::span{raw.name}));
                unit.level = raw.level;
                unit.hp = raw.hp;
                unit.ap = raw.ap;
                unit.power = raw.power;
                unit.defense = raw.defense;
                unit.agility = raw.agility;
                unit.intelligence = raw.intellect;
                unit.exp = raw.experience;
                unit.zenny = raw.zenny;
                unit.drop = make_loot(raw.drop);
                unit.steal = make_loot(raw.steal);
                unit.resistances.assign(raw.resistances.begin(), raw.resistances.end());
                unit.special_id = raw.unknown_81[kSpecialIdOffset];

                if (raw.hp != std::numeric_limits<u16>::max()) {
                    unit.is_boss = unit.special_id != 0u && raw.unknown_15[1u] == kBossMarkerByte &&
                                   raw.unknown_15[2u] == kBossMarkerByte;
                    unit.action_flags = raw.target;
                    unit.decision_pattern = pattern_at(raw.choice_ai);
                    unit.initial_skills.assign(raw.initial_skills.begin(), raw.initial_skills.end());
                    const auto add_skills = [&](const auto& ids) {
                        for (const u8 sk : ids) {
                            if (sk == 0u) continue;
                            if (sk >= ability_count) throw std::runtime_error("unknown enemy skill index");
                            if (!std::ranges::contains(unit.skills, static_cast<u32>(sk))) {
                                unit.skills.push_back(sk);
                            }
                        }
                    };
                    add_skills(raw.initial_skills);
                    for (const auto& act : raw.actions) {
                        if (act.condition == kUnusedEnemyActionCondition) continue;
                        EnemyReactionSpec rx{};
                        rx.condition = act.condition;
                        rx.modifier = act.parameters[0u];
                        rx.mask = act.parameters[1u];
                        rx.value = act.parameters[2u];
                        rx.pattern = pattern_at(act.parameters[kActionPatternOffset]);
                        rx.skills.assign(act.skills.begin(), act.skills.end());
                        add_skills(act.skills);
                        unit.reactions.push_back(std::move(rx));
                    }
                }

                const bool is_boss = unit.is_boss;
                BossPrototype boss{};
                if (is_boss) {
                    boss.id = std::format("boss_{}", next_boss++);
                    boss.enemy_id = unit.id;
                    boss.retail_index = unit.retail_index;
                    boss.special_id = unit.special_id;
                    boss.area_path = unit.area_path;
                    boss.name = unit.name;
                    boss.level = unit.level;
                    boss.hp = unit.hp;
                    boss.ap = unit.ap;
                    boss.exp = unit.exp;
                    boss.zenny = unit.zenny;
                }
                if (auto r = out.Extend(std::move(unit)); !r) throw std::runtime_error(r.error());
                if (is_boss) {
                    if (auto r = out.Extend(std::move(boss)); !r) throw std::runtime_error(r.error());
                }
                ++area.enemy_count;
            }
        }
    }

    if (options.parse_dialogues) {
        if (const auto msg_span = SliceEmiEntry(area_bytes, kUsaAddresses.messages); msg_span.has_value()) {
            const auto msgs = bof3::assets::formats::ParseMessages(*msg_span);
            for (usize slot = 0u; slot < msgs.slots.size(); ++slot) {
                if (!msgs.slots[slot].has_value()) continue;
                const usize msg_idx = *msgs.slots[slot];
                if (msg_idx >= msgs.messages.size()) continue;
                DecodedDialogue dec = DecodeFieldDialogue(msgs.messages[msg_idx]);
                if (dec.text.empty() && dec.choices.empty()) continue;
                DialoguePrototype dlg{};
                dlg.id = std::format("dlg_{:03}_{}", area_idx, next_dialogue++);
                dlg.area_path = norm_path;
                dlg.message_slot = static_cast<u32>(slot);
                dlg.text = std::move(dec.text);
                dlg.choices = std::move(dec.choices);
                if (auto r = out.Extend(std::move(dlg)); !r) throw std::runtime_error(r.error());
                ++area.dialogue_count;
            }
        }
    }

    if (options.parse_areas) {
        if (auto r = out.Extend(std::move(area)); !r) throw std::runtime_error(r.error());
    }
}

void CollectVfsAreaPaths(const io::Vfs& vfs, StrView prefix, std::vector<Str>& out) {
    constexpr std::array<StrView, 5u> kWorlds{
        {"bin/world00", "bin/world01", "bin/world02", "bin/world03", "bin/world04"}};
    for (const StrView world : kWorlds) {
        for (const Str& dir : {Str{world}, ToUpperAscii(world)}) {
            const Str full_dir = prefix.empty() ? dir : (Str{prefix} + "/" + dir);
            const auto listed = vfs.List(full_dir);
            if (!listed) continue;
            for (const auto& entry : *listed) {
                if (entry.directory) continue;
                const Str lower_name = ToLowerAscii(entry.name);
                if (!lower_name.starts_with("area") || !lower_name.ends_with(".emi")) continue;
                const Str rel = dir + "/" + entry.name;
                if (!std::ranges::contains(out, rel)) out.push_back(rel);
            }
            if (!listed->empty()) break;
        }
    }
    std::ranges::sort(out);
}

} // namespace

Expected<PrototypeCatalog, Str> DiscContentCompiler::Compile(const DiscContentReader& reader,
                                                             const CompileOptions& options) {
    PrototypeCatalog catalog{};
    try {
        const auto game_bytes = ReadRequiredFile(reader, "bin/etc/game.emi");
        if (!game_bytes) return std::unexpected(game_bytes.error());
        const auto first_bytes = ReadRequiredFile(reader, "bin/etc/first.emi");
        if (!first_bytes) return std::unexpected(first_bytes.error());
        const auto status_bytes = ReadRequiredFile(reader, "bin/etc/status.emi");
        if (!status_bytes) return std::unexpected(status_bytes.error());
        const auto sisyou_bytes = ReadRequiredFile(reader, "bin/etc/sisyou.emi");
        if (!sisyou_bytes) return std::unexpected(sisyou_bytes.error());
        const auto afld_bytes = ReadRequiredFile(reader, "bin/etc/afldkwa.emi");
        if (!afld_bytes) return std::unexpected(afld_bytes.error());
        const auto battle_bytes = ReadRequiredFile(reader, "bin/battle/battle.emi");
        if (!battle_bytes) return std::unexpected(battle_bytes.error());

        const auto game_payload = SliceEmiEntry(*game_bytes, kUsaAddresses.game);
        const auto first_res_span = SliceEmiEntry(*first_bytes, kUsaAddresses.resources);
        const auto status_payload = SliceEmiEntry(*status_bytes, kUsaAddresses.modules[kStatusMenuModule]);
        const auto sisyou_payload = SliceEmiEntry(*sisyou_bytes, kUsaAddresses.modules[kStatusMenuModule]);
        const auto afld_res_span = SliceEmiEntry(*afld_bytes, kUsaAddresses.resources);
        const auto battle_payload = SliceEmiEntry(*battle_bytes, kUsaAddresses.modules[0u]);
        const auto battle_res_span = SliceEmiEntry(*battle_bytes, kUsaAddresses.resources);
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

        if (reader.list_area_paths && (options.parse_areas || options.parse_encounters || options.parse_dialogues)) {
            std::vector<Str> area_paths = reader.list_area_paths();
            std::ranges::sort(area_paths);
            u32 next_enemy = 0u;
            u32 next_formation = 0u;
            u32 next_boss = 0u;
            u32 next_dialogue = 0u;
            for (const Str& area_path : area_paths) {
                const auto area_bytes = reader.read_file(area_path);
                if (!area_bytes.has_value() || area_bytes->empty()) continue;
                CompileAreaArchive(area_path, *area_bytes, *battle_payload, ability_count, options, next_enemy,
                                   next_formation, next_boss, next_dialogue, catalog);
            }
        }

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

    DiscContentReader reader{};
    reader.read_file = [&vfs, prefix](StrView rel_path) -> Opt<std::vector<byte>> {
        const Str full = prefix.empty() ? Str{rel_path} : (prefix + "/" + Str{rel_path});
        const auto opened = vfs.Open(full);
        if (!opened) return std::nullopt;
        const u64 sz = (*opened)->size();
        if (sz == 0u || sz > static_cast<u64>(std::numeric_limits<usize>::max())) return std::nullopt;
        std::vector<byte> out(static_cast<usize>(sz));
        if (!io::ReadExact(**opened, 0u, ::core::MutByteSpan{out})) return std::nullopt;
        return out;
    };
    reader.list_area_paths = [&vfs, prefix]() -> std::vector<Str> {
        std::vector<Str> paths;
        CollectVfsAreaPaths(vfs, prefix, paths);
        return paths;
    };
    return Compile(reader, options);
}

} // namespace bof3::data
