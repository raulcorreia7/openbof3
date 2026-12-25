#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/records.hpp>
#include <bof3/assets/formats/resources.hpp>
#include <engine/core/bytes.hpp>
#include <engine/sim/luau_host.hpp>

#include "catalog.hpp"

#include <charconv>
#include <utility>

namespace bof3::assets::import {

using bof3::Item;
using bof3::Shop;
using namespace bof3::assets::formats;

namespace {

constexpr byte kRawPercentByte{0x93};
constexpr byte kRawCommaByte{0x91};
constexpr byte kRawMultiplyByte{0x81};
constexpr byte kRawEqualsByte{0x40};

void AppendRawDescriptionByte(Str& text, byte raw) {
    switch (raw) {
    case kRawPercentByte:
        text.push_back('%');
        break;
    case kRawCommaByte:
        text.push_back(',');
        break;
    case kRawMultiplyByte:
        text.push_back('x');
        break;
    case kRawEqualsByte:
        text.push_back('=');
        break;
    default:
        break;
    }
}

constexpr char32_t kAsciiLimit = 128;
constexpr u32 kFirstFishItemId = 56u;
constexpr u32 kLastFishItemId = 77u;
constexpr u32 kLureEquipSlot = 10u;
constexpr u32 kRodEquipSlot = 11u;
constexpr u32 kFishingGearTextBase = 32u;
constexpr u32 kFirstLureItemId = 28u;
constexpr u32 kFirstRodItemId = 46u;
constexpr u32 kRodCount = 6u;
constexpr usize kRodTableOffset = 0x11d14u;
constexpr usize kRodTableStride = 10u;
constexpr u32 kLureCount = 18u;
constexpr usize kLureTableOffset = 0x11d50u;
constexpr usize kLureTableStride = 20u;
constexpr u32 kLureFamilyMask = 127u;
constexpr u32 kFishCount = 22u;
constexpr u32 kFishSpeciesCols = 23u;
constexpr usize kFishTableOffset = 0x11eb8u;
constexpr usize kFishTableStride = 36u;
constexpr u32 kFishLureSlots = 6u;
constexpr u32 kManilloCount = 55u;
constexpr usize kManilloTableOffset = 0x1237cu;
constexpr usize kManilloTableStride = 8u;
constexpr u32 kManilloIngredientCount = 3u;
constexpr u32 kEmptyMarker = 255u;
constexpr u32 kSpotCount = 17u;
constexpr usize kSpotPopulationOffset = 0x121f4u;
constexpr usize kSpotTradeOffset = 0x12534u;
constexpr u32 kSpotTradeSlots = 10u;
constexpr usize kFishingCatalogMinSize = 0x125deu;
constexpr usize kFishingModuleIndex = 4u;

bool AppendDescriptionToken(Str& text, const openbof::l10n::TextToken& token) {
    using namespace openbof::l10n;
    if (const auto* control = std::get_if<TextControl>(&token)) {
        if (control->code == TextCode::End) return false;
        if ((control->code == TextCode::Newline || control->code == TextCode::Page) && !text.empty() &&
            text.back() != ' ') {
            text.push_back(' ');
        }
        return true;
    }
    if (const auto* glyph = std::get_if<char32_t>(&token)) {
        if (*glyph == U'\uff0c') {
            text += ',';
        } else if (*glyph == U'\uff1a') {
            text += ':';
        } else if (*glyph < kAsciiLimit) {
            text.push_back(static_cast<char>(*glyph));
        }
        return true;
    }
    AppendRawDescriptionByte(text, std::get<byte>(token));
    return true;
}

} // namespace

// Menu descriptions include inline colour commands and line breaks. Shape only visible text.
Str CatalogDescription(const MessageTable& table, usize slot) {
    using namespace openbof::l10n;
    const auto index = table.slots.at(slot);
    if (!index) return {};
    const auto message = DecodeText(TextEncoding::Message, table.messages.at(*index));
    Str text;
    for (const auto& token : message.tokens) {
        if (!AppendDescriptionToken(text, token)) break;
    }
    return text;
}

namespace {
// The USA fishing guide prints average lengths as a decimal number immediately before CM.
u32 AverageLength(StrView guide) {
    const auto end = guide.rfind("CM");
    if (end == StrView::npos || end == 0) throw std::runtime_error("missing fishing guide length");
    const auto start = guide.find_last_not_of("0123456789", end - 1) + 1;
    u32 value = 0;
    const auto result = std::from_chars(guide.data() + start, guide.data() + end, value);
    if (result.ec != std::errc{} || result.ptr != guide.data() + end || !value)
        throw std::runtime_error("bad fishing guide length");
    return value;
}

std::vector<Shop> Stores(const CatalogSource& disc) {
    const auto game = ReadArchive(disc, "bin/etc/game.emi");
    const auto shops = ParseShops(Entry(game, kUsaAddresses.game));
    std::vector<Shop> result(shops.Profile().count);
    for (usize i = 0; i < result.size(); ++i) {
        const auto& row = shops.GetRows()[i];
        for (auto slot : std::span{row.slots}.first(row.count)) {
            result[i].slots.emplace_back(std::to_underlying(slot.category), slot.index);
        }
    }
    return result;
}
} // namespace

void DescribeItems(const CatalogSource& disc, std::vector<Item>& items) {
    const auto first = ReadArchive(disc, "bin/etc/first.emi");
    const auto resources = ParseResources(Entry(first, kUsaAddresses.resources));
    const auto area = ReadArchive(disc, "bin/world00/area030.emi");
    const auto fishing = ParseMessages(Entry(area, kUsaAddresses.messages));
    // USA Bate uses slots 0..21 for fish and 32..55 for lures followed by rods.
    for (auto& item : items) {
        item.description = CatalogDescription(resources.second, item.effect);
        if (item.category == std::to_underlying(ShopCategory::Item) && item.id >= kFirstFishItemId &&
            item.id <= kLastFishItemId) {
            item.magnitude = AverageLength(CatalogDescription(fishing, item.id - kFirstFishItemId));
        } else if (item.slot == kLureEquipSlot || item.slot == kRodEquipSlot) {
            item.description = CatalogDescription(fishing, kFishingGearTextBase + item.id - kFirstLureItemId);
        }
    }
}

namespace {

sim::PrototypeRecord MakeFishingRecord(Str category, u32 id) {
    sim::PrototypeRecord result;
    result.category = std::move(category);
    result.id = std::to_string(id);
    return result;
}

constexpr usize kRodStrengthOffset = 3u;
constexpr usize kLureFamilyOffset = 14u;
constexpr usize kLureLevelOffset = 15u;
constexpr usize kFishLureOffset = 20u;
constexpr usize kFishMaxCmOffset = 31u;
constexpr usize kFishPointsOffset = 34u;
constexpr usize kManilloQtyOffset = 5u;

void LowerFishingGear(ByteSpan data, sim::PrototypeDb& db) {
    const auto number = [&](usize p) { return std::to_integer<u32>(data[p]); };
    for (u32 i = 0; i < kRodCount; ++i) {
        const usize row = kRodTableOffset + kRodTableStride * i;
        auto rod = MakeFishingRecord("rod", kFirstRodItemId + i);
        rod.numbers["range"] = number(row + 2u);
        rod.numbers["strength"] = number(row + kRodStrengthOffset);
        db.Upsert(std::move(rod));
    }
    for (u32 i = 0; i < kLureCount; ++i) {
        const usize row = kLureTableOffset + kLureTableStride * i;
        auto lure = MakeFishingRecord("lure", kFirstLureItemId + i);
        lure.numbers["family"] = number(row + kLureFamilyOffset) & kLureFamilyMask;
        lure.numbers["level"] = number(row + kLureLevelOffset);
        db.Upsert(std::move(lure));
    }
    for (u32 i = 0; i < kFishCount; ++i) {
        const usize row = kFishTableOffset + kFishTableStride * i;
        auto fish = MakeFishingRecord("fish", kFirstFishItemId + i);
        fish.numbers["max_cm"] = number(row + kFishMaxCmOffset);
        fish.numbers["points"] = core::LoadLe<u16>(data.data() + row + kFishPointsOffset);
        for (u32 j = 0; j < kFishLureSlots; ++j)
            fish.numbers["lure_" + std::to_string(j)] = number(row + kFishLureOffset + j);
        db.Upsert(std::move(fish));
    }
}

void LowerFishingSpots(ByteSpan data, sim::PrototypeDb& db) {
    const auto number = [&](usize p) { return std::to_integer<u32>(data[p]); };
    for (u32 i = 0; i < kManilloCount; ++i) {
        const usize row = kManilloTableOffset + kManilloTableStride * i;
        auto trade = MakeFishingRecord("manillo", i);
        trade.numbers["item"] = number(row);
        trade.numbers["category"] = number(row + 1u);
        for (u32 j = 0; j < kManilloIngredientCount; ++j) {
            const auto fish = number(row + 2u + j);
            if (fish == kEmptyMarker) continue;
            if (fish >= kFishCount) throw std::runtime_error("invalid Manillo fish index");
            trade.numbers["fish_" + std::to_string(kFirstFishItemId + fish)] = number(row + kManilloQtyOffset + j);
        }
        db.Upsert(std::move(trade));
    }
    for (u32 i = 0; i < kSpotCount; ++i) {
        auto spot = MakeFishingRecord("fishing_spot", i);
        for (u32 j = 0; j < kFishCount; ++j) {
            const auto count = number(kSpotPopulationOffset + i * kFishSpeciesCols + j);
            if (count) spot.numbers["fish_" + std::to_string(kFirstFishItemId + j)] = count;
        }
        for (u32 j = 0; j < kSpotTradeSlots; ++j) {
            const auto trade = number(kSpotTradeOffset + i * kSpotTradeSlots + j);
            if (trade == kEmptyMarker) break;
            if (trade >= kManilloCount) throw std::runtime_error("invalid Manillo recipe");
            spot.numbers["trade_" + std::to_string(j)] = trade;
        }
        db.Upsert(std::move(spot));
    }
}

} // namespace

// The USA fishing overlay follows the rod and lure records with a 23rd species
// (Manillo), the population matrix, barter recipes and ten recipe indices per spot.
void LowerFishingCatalog(const CatalogSource& disc, sim::PrototypeDb& db) {
    const auto area = ReadArchive(disc, "bin/world00/area030.emi");
    const auto data = Entry(area, kUsaAddresses.modules[kFishingModuleIndex]);
    if (data.size() < kFishingCatalogMinSize) throw std::runtime_error("truncated fishing catalog");
    LowerFishingGear(data, db);
    LowerFishingSpots(data, db);
}

std::vector<Shop> LoadStores(const CatalogSource& disc) {
    return Stores(disc);
}

extern "C" bool engine_load_stores(const char* source, std::vector<Shop>* out, Str* error) {
    return LoadCatalog(source, out, error, Stores);
}
} // namespace bof3::assets::import
