#include <bof3/types.hpp>
#include <content/retail/addresses.hpp>
#include <content/retail/resources.hpp>
#include <engine/sim/luau_host.hpp>
#include <foundation/base/bytes.hpp>

#include "catalog.hpp"

#include <array>
#include <bit>
#include <cctype>

namespace bof3::legacy {
namespace {
using content::retail::MessageTable;
using content::retail::usa_addresses;
using engine::sim::PrototypeDb;
using engine::sim::PrototypeRecord;

Str message(const MessageTable& table, usize index) {
    const auto slot = table.slots.at(index);
    if (!slot) throw std::runtime_error("missing character catalog text");
    return catalog_name(table.messages.at(*slot));
}

PrototypeRecord named(Str category, Str name, u32 index) {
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

void read_skills(PrototypeRecord& rec, ByteSpan bytes) {
    usize slot = 0;
    for (byte ability : bytes) {
        if (ability != byte{}) rec.numbers["skill_" + std::to_string(slot++)] = std::to_integer<u32>(ability);
    }
}

void read_resistances(PrototypeRecord& rec, ByteSpan bytes) {
    for (usize i = 0; i < bytes.size(); ++i)
        rec.numbers["resistance_" + std::to_string(i)] = std::to_integer<u32>(bytes[i]);
}

void decode_growth(ByteSpan game, PrototypeRecord& rec, u32 index, PrototypeDb& db) {
    // Seven contiguous growth tables immediately follow the last USA ability (MeteorStrike).
    constexpr usize start = 0x368dc - 0x800;
    constexpr usize levels = 99;
    constexpr usize stride = 8;
    const usize first = start + stride * levels * index;
    if (game.size() < first + levels * stride) throw std::runtime_error("truncated character growth table");
    rec.numbers["growth_levels"] = levels;
    u32 experience = 0;
    for (usize i = 0; i < levels; ++i) {
        const auto row = game.subspan(first + i * stride, stride);
        const auto step = foundation::base::load_le<u16>(row.data());
        // The last Peco row is all zeroes. Keep the row and its threshold.
        if (step) rec.numbers["growth_step"] = step;
        experience += step;
        PrototypeRecord gain;
        gain.category = "growth";
        gain.id = rec.id + "_" + std::to_string(i + 1);
        gain.numbers["exp"] = experience;
        gain.numbers["step"] = step;
        gain.numbers["hp"] = std::to_integer<u32>(row[2]);
        gain.numbers["ap"] = std::to_integer<u32>(row[3]);
        gain.numbers["pwr"] = std::to_integer<u32>(row[4]) >> 4;
        gain.numbers["def"] = std::to_integer<u32>(row[4]) & 15u;
        gain.numbers["agl"] = std::to_integer<u32>(row[5]) >> 4;
        gain.numbers["intel"] = std::to_integer<u32>(row[5]) & 15u;
        read_skills(gain, row.last(2));
        db.upsert(std::move(gain));
    }
}

void decode_characters(ByteSpan status, ByteSpan game, PrototypeDb& db) {
    // The opening Whelp follows the seven party members in USA STATUS and START.
    constexpr usize start = 0x1b114 - 0x800;
    constexpr usize stride = 164;
    constexpr auto indices = std::to_array<u32>({0, 1, 2, 3, 4, 5, 6, 10});
    constexpr auto stats = std::to_array<cstr>({"hp", "ap", "pwr", "def", "agl", "intel"});
    constexpr auto equipment = std::to_array<cstr>({"weapon", "shield", "head", "armor", "accessory", "accessory2"});
    if (status.size() < start + stride * indices.size()) throw std::runtime_error("truncated character records");
    for (usize i = 0; i < indices.size(); ++i) {
        const auto row = status.subspan(start + i * stride, stride);
        const auto index = std::to_integer<u32>(row[5]);
        if (index != indices[i]) throw std::runtime_error("invalid character row");
        auto rec = named(index == 10 ? "dragon_form" : "character", catalog_name(row.first(5)), index);
        rec.numbers["level"] = std::to_integer<u32>(row[6]);
        rec.numbers["exp"] = foundation::base::load_le<u32>(row.data() + 8);
        for (usize j = 0; j < stats.size(); ++j) {
            rec.numbers[stats[j]] = foundation::base::load_le<u16>(row.data() + 28 + 2 * j);
        }
        for (usize j = 0; j < equipment.size(); ++j) {
            rec.numbers[equipment[j]] = std::to_integer<u32>(row[14 + j]);
        }
        read_resistances(rec, row.subspan(43, 9));
        read_skills(rec, row.subspan(92, 30));
        if (index != 10) decode_growth(game, rec, index, db);
        db.upsert(std::move(rec));
    }
}

void decode_masters(ByteSpan menu, const MessageTable& text, PrototypeDb& db) {
    // SISYOU stores the level/ability pairs immediately before the signed growth modifiers.
    constexpr usize skills = 0x3c88 - 0x800;
    constexpr usize modifiers = 0x3d54 - 0x800;
    constexpr usize stride = 12;
    constexpr usize count = (modifiers - skills) / stride;
    constexpr auto fields = std::to_array<cstr>({"hp_mod", "ap_mod", "pwr_mod", "def_mod", "agl_mod", "intel_mod"});
    if (menu.size() < modifiers + fields.size() * count) throw std::runtime_error("truncated Master records");
    for (u32 i = 0; i < count; ++i) {
        auto rec = named("master", message(text, 273 + i), i);
        rec.strings["description"] = catalog_description(text, 290 + i);
        for (usize j = 0; j < fields.size(); ++j) {
            rec.numbers[fields[j]] = std::bit_cast<i8>(menu[modifiers + fields.size() * i + j]);
        }
        const auto lessons = menu.subspan(skills + i * stride, stride);
        for (usize j = 0; j < stride; j += 2) {
            if (lessons[j + 1] == byte{0xff}) break;
            const auto suffix = j == 0 ? Str{} : "_" + std::to_string(j / 2);
            rec.numbers["milestone_level" + suffix] = std::to_integer<u32>(lessons[j]);
            rec.numbers["milestone_skill" + suffix] = std::to_integer<u32>(lessons[j + 1]);
        }
        db.upsert(std::move(rec));
    }
}

void decode_genes(ByteSpan battle, const MessageTable& text, const MessageTable& forms, PrototypeDb& db) {
    // USA battle module 0. Costs, menu slots and recipe rows all use the same zero-based gene indices.
    constexpr usize costs = 0xa847c - 0x8a000;
    constexpr usize names = 0xa8490 - 0x8a000;
    constexpr usize recipes = 0xa8558 - 0x8a000;
    constexpr usize affinities = 0xa857c - 0x8a000;
    constexpr usize basic_stats = 0xa8678 - 0x8a000;
    constexpr usize ranks = 0xa8694 - 0x8a000;
    constexpr usize basic_skills = 0xa86a4 - 0x8a000;
    constexpr usize special_stats = 0xa86e0 - 0x8a000;
    constexpr usize special_skills = 0xa8808 - 0x8a000;
    constexpr u32 basic_forms = 4;
    constexpr u32 special_forms = 21;
    constexpr u32 gene_count = 18;
    if (battle.size() < special_skills + 8 * special_forms) throw std::runtime_error("truncated Dragon Gene table");

    std::array<Str, gene_count> ids;
    for (u32 i = 0; i < gene_count; ++i) {
        auto gene = named("dragon_gene", message(text, 370 + i), i);
        gene.flags["base"] = true;
        gene.strings["description"] = catalog_description(text, 388 + i);
        gene.numbers["ap_cost"] = std::to_integer<u32>(battle[costs + i]);
        if (i < 5) {
            read_skills(gene, battle.subspan(basic_skills + 3 * (basic_forms + i), 3));
            for (usize j = 0; j < 5; ++j) {
                const auto affinity = std::bit_cast<i8>(battle[affinities + 14 * i + j]);
                if (!affinity) continue;
                if (affinity < -2 || affinity > 2) throw std::runtime_error("invalid Dragon Gene affinity");
                const auto rank = battle[ranks + static_cast<usize>(2 + affinity)];
                gene.numbers["resistance_" + std::to_string(j)] = std::to_integer<u32>(rank);
            }
        }
        ids[i] = gene.id;
        db.upsert(std::move(gene));
    }

    constexpr auto stats = std::to_array<cstr>({"hp_mult", "pwr_mult", "def_mult", "agl_mult", "intel_mult"});
    for (u32 i = 0; i < basic_forms + special_forms; ++i) {
        const auto label = std::to_integer<u32>(battle[names + i]);
        auto form = named("dragon_splice", message(forms, label), i);
        const bool basic = i < basic_forms;
        const usize row = basic ? i : i - basic_forms;
        const auto offset = basic ? basic_stats + row * stats.size() : special_stats + row * 14;
        for (usize j = 0; j < stats.size(); ++j)
            form.numbers[stats[j]] = std::to_integer<u32>(battle[offset + j]) / 10.0;
        // The unmodified Whelp row supplies the neutral ranks for the four basic forms.
        const auto resistances = basic ? special_stats + 3 * 14 : offset;
        read_resistances(form, battle.subspan(resistances + stats.size(), 9));
        read_skills(form,
                    basic ? battle.subspan(basic_skills + 3 * row, 3) : battle.subspan(special_skills + 8 * row, 8));

        // Three Kaiser rows, two Whelps and the ally-specific Hybrids share their menu labels.
        if (i == 4) form.id += "_controlled";
        if (i == 7 || i == 9) form.id += "_failure";
        if (i == 8) form.id += "_berserk";
        if (i >= 15) form.id += "_" + std::to_string(i - 15);
        if (!basic && row < 11) {
            for (usize j = 0; j < 3; ++j) {
                const auto gene = std::to_integer<u32>(battle[recipes + row * 3 + j]);
                if (gene == 0xff) break;
                form.strings["gene_" + std::to_string(j)] = ids.at(gene);
            }
        }
        db.upsert(std::move(form));
    }
}

} // namespace

void lower_party_catalog(const CatalogSource& disc, PrototypeDb& db) {
    const auto resources = read_archive(disc, "bin/etc/afldkwa.emi");
    const auto text = content::retail::parse_resources(entry(resources, usa_addresses.resources));
    const auto menu = read_archive(disc, "bin/etc/sisyou.emi");
    const auto status = read_archive(disc, "bin/etc/status.emi");
    decode_masters(entry(menu, usa_addresses.modules[4]), text.first, db);
    const auto game = read_archive(disc, "bin/etc/game.emi");
    decode_characters(entry(status, usa_addresses.modules[4]), entry(game, usa_addresses.game), db);
    const auto battle = read_archive(disc, "bin/battle/battle.emi");
    const auto labels = content::retail::parse_resources(entry(battle, usa_addresses.resources));
    decode_genes(entry(battle, usa_addresses.modules[0]), text.second, labels.first, db);
    lower_fishing_catalog(disc, db);
    lower_minigames_catalog(disc, db);
}

extern "C" bool engine_load_party(const char* source, PrototypeDb* out, Str* error) {
    return load_catalog(source, out, error, [](const CatalogSource& disc) {
        PrototypeDb db;
        lower_party_catalog(disc, db);
        return db;
    });
}

} // namespace bof3::legacy
