#include <content/retail/addresses.hpp>
#include <content/retail/records.hpp>
#include <content/retail/resources.hpp>
#include <engine/sim/luau_host.hpp>
#include <foundation/base/bytes.hpp>

#include "catalog.hpp"

#include <charconv>
#include <utility>

namespace bof3::legacy {

using bof3::Item;
using bof3::Shop;
using namespace content::retail;

// Menu descriptions include inline colour commands and line breaks. Shape only visible text.
Str catalog_description(const MessageTable& table, usize slot) {
    using namespace content::localization;
    const auto index = table.slots.at(slot);
    if (!index) return {};
    const auto message = decode_text(TextEncoding::message, table.messages.at(*index));
    Str text;
    for (const auto& token : message.tokens) {
        if (const auto* control = std::get_if<TextControl>(&token)) {
            if (control->code == TextCode::end) break;
            if ((control->code == TextCode::newline || control->code == TextCode::page) && !text.empty() &&
                text.back() != ' ')
                text.push_back(' ');
        } else if (const auto* glyph = std::get_if<char32_t>(&token)) {
            if (*glyph == U'\uff0c')
                text += ',';
            else if (*glyph == U'\uff1a')
                text += ':';
            else if (*glyph < 128)
                text.push_back(static_cast<char>(*glyph));
        } else {
            switch (std::get<byte>(token)) {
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

std::vector<Shop> stores(const DiscCueReader& disc) {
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

void describe_items(const DiscCueReader& disc, std::vector<Item>& items) {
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

// The USA fishing overlay follows the rod and lure records with a 23rd species
// (Manillo), the population matrix, barter recipes and ten recipe indices per spot.
void lower_fishing_catalog(const DiscCueReader& disc, engine::sim::PrototypeDb& db) {
    const auto area = read_archive(disc, "bin/world00/area030.emi");
    const auto data = entry(area, usa_addresses.modules[4]);
    if (data.size() < 0x125de) throw std::runtime_error("truncated fishing catalog");
    const auto number = [&](usize p) { return std::to_integer<u32>(data[p]); };
    const auto record = [](Str category, u32 id) {
        engine::sim::PrototypeRecord result;
        result.category = std::move(category);
        result.id = std::to_string(id);
        return result;
    };
    for (u32 i = 0; i < 6; ++i) {
        const usize row = 0x11d14 + 10 * i;
        auto rod = record("rod", 46 + i);
        rod.numbers["range"] = number(row + 2);
        rod.numbers["strength"] = number(row + 3);
        db.upsert(std::move(rod));
    }
    for (u32 i = 0; i < 18; ++i) {
        const usize row = 0x11d50 + 20 * i;
        auto lure = record("lure", 28 + i);
        lure.numbers["family"] = number(row + 14) & 127u;
        lure.numbers["level"] = number(row + 15);
        db.upsert(std::move(lure));
    }
    for (u32 i = 0; i < 22; ++i) {
        const usize row = 0x11eb8 + 36 * i;
        auto fish = record("fish", 56 + i);
        fish.numbers["max_cm"] = number(row + 31);
        fish.numbers["points"] = foundation::base::load_le<u16>(data.data() + row + 34);
        for (u32 j = 0; j < 6; ++j) fish.numbers["lure_" + std::to_string(j)] = number(row + 20 + j);
        db.upsert(std::move(fish));
    }
    for (u32 i = 0; i < 55; ++i) {
        const usize row = 0x1237c + 8 * i;
        auto trade = record("manillo", i);
        trade.numbers["item"] = number(row);
        trade.numbers["category"] = number(row + 1);
        for (u32 j = 0; j < 3; ++j) {
            const auto fish = number(row + 2 + j);
            if (fish == 255) continue;
            if (fish >= 22) throw std::runtime_error("invalid Manillo fish index");
            trade.numbers["fish_" + std::to_string(56 + fish)] = number(row + 5 + j);
        }
        db.upsert(std::move(trade));
    }
    for (u32 i = 0; i < 17; ++i) {
        auto spot = record("fishing_spot", i);
        for (u32 j = 0; j < 22; ++j) {
            const auto count = number(0x121f4 + i * 23 + j);
            if (count) spot.numbers["fish_" + std::to_string(56 + j)] = count;
        }
        for (u32 j = 0; j < 10; ++j) {
            const auto trade = number(0x12534 + i * 10 + j);
            if (trade == 255) break;
            if (trade >= 55) throw std::runtime_error("invalid Manillo recipe");
            spot.numbers["trade_" + std::to_string(j)] = trade;
        }
        db.upsert(std::move(spot));
    }
}

std::vector<Shop> load_stores(const DiscCueReader& disc) {
    return stores(disc);
}

extern "C" bool engine_load_stores(const char* source, std::vector<Shop>* out, Str* error) {
    return load_catalog(source, out, error, stores);
}
} // namespace bof3::legacy
