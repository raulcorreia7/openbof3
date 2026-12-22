#include <bof3/content/retail/addresses.hpp>
#include <bof3/content/retail/records.hpp>
#include <bof3/content/retail/resources.hpp>
#include <engine/base/bytes.hpp>
#include <engine/sim/luau_host.hpp>

#include "catalog.hpp"

#include <charconv>
#include <utility>

namespace bof3::importer {

using bof3::Item;
using bof3::Shop;
using namespace bof3::retail;

namespace {

void append_raw_description_byte(Str& text, byte raw) {
    switch (raw) {
    case byte{0x93}:
        text.push_back('%');
        break;
    case byte{0x91}:
        text.push_back(',');
        break;
    case byte{0x81}:
        text.push_back('x');
        break;
    case byte{0x40}:
        text.push_back('=');
        break;
    default:
        break;
    }
}

bool append_description_token(Str& text, const openbof::l10n::TextToken& token) {
    using namespace openbof::l10n;
    if (const auto* control = std::get_if<TextControl>(&token)) {
        if (control->code == TextCode::end) return false;
        if ((control->code == TextCode::newline || control->code == TextCode::page) && !text.empty() &&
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
        } else if (*glyph < 128) {
            text.push_back(static_cast<char>(*glyph));
        }
        return true;
    }
    append_raw_description_byte(text, std::get<byte>(token));
    return true;
}

} // namespace

// Menu descriptions include inline colour commands and line breaks. Shape only visible text.
Str catalog_description(const MessageTable& table, usize slot) {
    using namespace openbof::l10n;
    const auto index = table.slots.at(slot);
    if (!index) return {};
    const auto message = decode_text(TextEncoding::message, table.messages.at(*index));
    Str text;
    for (const auto& token : message.tokens) {
        if (!append_description_token(text, token)) break;
    }
    return text;
}

namespace {
// The USA fishing guide prints average lengths as a decimal number immediately before CM.
u32 average_length(StrView guide) {
    const auto end = guide.rfind("CM");
    if (end == StrView::npos || end == 0) throw std::runtime_error("missing fishing guide length");
    const auto start = guide.find_last_not_of("0123456789", end - 1) + 1;
    u32 value = 0;
    const auto result = std::from_chars(guide.data() + start, guide.data() + end, value);
    if (result.ec != std::errc{} || result.ptr != guide.data() + end || !value)
        throw std::runtime_error("bad fishing guide length");
    return value;
}

std::vector<Shop> stores(const CatalogSource& disc) {
    const auto game = read_archive(disc, "bin/etc/game.emi");
    const auto shops = parse_shops(entry(game, usa_addresses.game));
    std::vector<Shop> result(shops.profile().count);
    for (usize i = 0; i < result.size(); ++i) {
        const auto& row = shops.rows()[i];
        for (auto slot : std::span{row.slots}.first(row.count)) {
            result[i].slots.emplace_back(std::to_underlying(slot.category), slot.index);
        }
    }
    return result;
}
} // namespace

void describe_items(const CatalogSource& disc, std::vector<Item>& items) {
    const auto first = read_archive(disc, "bin/etc/first.emi");
    const auto resources = parse_resources(entry(first, usa_addresses.resources));
    const auto area = read_archive(disc, "bin/world00/area030.emi");
    const auto fishing = parse_messages(entry(area, usa_addresses.messages));
    // USA Bate uses slots 0..21 for fish and 32..55 for lures followed by rods.
    for (auto& item : items) {
        item.description = catalog_description(resources.second, item.effect);
        if (item.category == std::to_underlying(ShopCategory::item) && item.id >= 56 && item.id <= 77) {
            item.magnitude = average_length(catalog_description(fishing, item.id - 56));
        } else if (item.slot == 10 || item.slot == 11) {
            item.description = catalog_description(fishing, 32 + item.id - 28);
        }
    }
}

namespace {

sim::PrototypeRecord make_fishing_record(Str category, u32 id) {
    sim::PrototypeRecord result;
    result.category = std::move(category);
    result.id = std::to_string(id);
    return result;
}

void lower_fishing_gear(ByteSpan data, sim::PrototypeDb& db) {
    const auto number = [&](usize p) { return std::to_integer<u32>(data[p]); };
    for (u32 i = 0; i < 6u; ++i) {
        const usize row = 0x11d14u + 10u * i;
        auto rod = make_fishing_record("rod", 46u + i);
        rod.numbers["range"] = number(row + 2u);
        rod.numbers["strength"] = number(row + 3u);
        db.upsert(std::move(rod));
    }
    for (u32 i = 0; i < 18u; ++i) {
        const usize row = 0x11d50u + 20u * i;
        auto lure = make_fishing_record("lure", 28u + i);
        lure.numbers["family"] = number(row + 14u) & 127u;
        lure.numbers["level"] = number(row + 15u);
        db.upsert(std::move(lure));
    }
    for (u32 i = 0; i < 22u; ++i) {
        const usize row = 0x11eb8u + 36u * i;
        auto fish = make_fishing_record("fish", 56u + i);
        fish.numbers["max_cm"] = number(row + 31u);
        fish.numbers["points"] = core::load_le<u16>(data.data() + row + 34u);
        for (u32 j = 0; j < 6u; ++j) fish.numbers["lure_" + std::to_string(j)] = number(row + 20u + j);
        db.upsert(std::move(fish));
    }
}

void lower_fishing_spots(ByteSpan data, sim::PrototypeDb& db) {
    const auto number = [&](usize p) { return std::to_integer<u32>(data[p]); };
    for (u32 i = 0; i < 55u; ++i) {
        const usize row = 0x1237cu + 8u * i;
        auto trade = make_fishing_record("manillo", i);
        trade.numbers["item"] = number(row);
        trade.numbers["category"] = number(row + 1u);
        for (u32 j = 0; j < 3u; ++j) {
            const auto fish = number(row + 2u + j);
            if (fish == 255u) continue;
            if (fish >= 22u) throw std::runtime_error("invalid Manillo fish index");
            trade.numbers["fish_" + std::to_string(56u + fish)] = number(row + 5u + j);
        }
        db.upsert(std::move(trade));
    }
    for (u32 i = 0; i < 17u; ++i) {
        auto spot = make_fishing_record("fishing_spot", i);
        for (u32 j = 0; j < 22u; ++j) {
            const auto count = number(0x121f4u + i * 23u + j);
            if (count) spot.numbers["fish_" + std::to_string(56u + j)] = count;
        }
        for (u32 j = 0; j < 10u; ++j) {
            const auto trade = number(0x12534u + i * 10u + j);
            if (trade == 255u) break;
            if (trade >= 55u) throw std::runtime_error("invalid Manillo recipe");
            spot.numbers["trade_" + std::to_string(j)] = trade;
        }
        db.upsert(std::move(spot));
    }
}

} // namespace

// The USA fishing overlay follows the rod and lure records with a 23rd species
// (Manillo), the population matrix, barter recipes and ten recipe indices per spot.
void lower_fishing_catalog(const CatalogSource& disc, sim::PrototypeDb& db) {
    const auto area = read_archive(disc, "bin/world00/area030.emi");
    const auto data = entry(area, usa_addresses.modules[4]);
    if (data.size() < 0x125deu) throw std::runtime_error("truncated fishing catalog");
    lower_fishing_gear(data, db);
    lower_fishing_spots(data, db);
}

std::vector<Shop> load_stores(const CatalogSource& disc) {
    return stores(disc);
}

extern "C" bool engine_load_stores(const char* source, std::vector<Shop>* out, Str* error) {
    return load_catalog(source, out, error, stores);
}
} // namespace bof3::importer
