#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/party/dragon.hpp>
#include <bof3/systems/party/masters.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <vector>

namespace bof3::core {
namespace {

using ::core::u8;

constexpr u32 kEquipmentCategoryMax = 3u;
constexpr usize kSeedBatchSize = 16u;
constexpr f64 kDragonTenthsScale = 10.0;
constexpr u8 kAsciiControlLimit = 0x20u;
constexpr f64 kMaxExactLuauInt = 9007199254740992.0;
constexpr usize kApproxBytesPerRecord = 160u;

void SeedAbilities(const GameContent& content, sim::PrototypeDb& out_db) {
    for (const Ability& ab : content.abilities) {
        const Str id = std::format("ability_{}", ab.id);
        if (out_db.find("ability", id) != nullptr) continue;
        sim::PrototypeRecord rec{};
        rec.category = "ability";
        rec.id = id;
        rec.strings["name"] = ab.name;
        if (!ab.description.empty()) rec.strings["description"] = ab.description;
        rec.numbers["index"] = ab.id;
        rec.numbers["ap_cost"] = ab.cost;
        rec.numbers["power"] = ab.power;
        rec.numbers["elements"] = ab.elements;
        rec.numbers["ability_type"] = ab.type;
        rec.numbers["flags"] = ab.flags;
        rec.numbers["ability_flags"] = ab.ability_flags;
        out_db.Upsert(std::move(rec), "bof3.retail_baseline");
    }
}

void SeedItemsAndEquipment(const GameContent& content, sim::PrototypeDb& out_db) {
    for (const Item& item : content.items) {
        const bool is_equip = item.category >= 1u && item.category <= kEquipmentCategoryMax;
        const Str cat = is_equip ? "equipment" : "item";
        const Str id = is_equip ? std::format("equip_{}", item.id) : std::format("item_{}", item.id);
        if (out_db.find(cat, id) != nullptr) continue;
        sim::PrototypeRecord rec{};
        rec.category = cat;
        rec.id = id;
        rec.strings["name"] = item.name;
        if (!item.description.empty()) rec.strings["description"] = item.description;
        rec.numbers["index"] = item.id;
        rec.numbers["category"] = item.category;
        rec.numbers["price"] = item.price;
        rec.numbers["pwr_bonus"] = item.pwr;
        rec.numbers["def_bonus"] = item.def;
        rec.numbers["agl_bonus"] = item.agl;
        rec.numbers["intl_bonus"] = item.intl;
        rec.numbers["slot"] = item.slot;
        rec.numbers["eligible"] = item.eligible;
        rec.numbers["effect"] = item.effect;
        rec.numbers["magnitude"] = item.magnitude;
        rec.numbers["elements"] = item.elements;
        rec.numbers["flags"] = item.flags;
        out_db.Upsert(std::move(rec), "bof3.retail_baseline");
    }
}

void SeedShops(const GameContent& content, sim::PrototypeDb& out_db) {
    for (usize i = 0u; i < content.stores.size(); ++i) {
        const Str id = std::format("shop_{}", i);
        if (out_db.find("shop", id) != nullptr) continue;
        const Shop& shop = content.stores[i];
        sim::PrototypeRecord rec{};
        rec.category = "shop";
        rec.id = id;
        rec.numbers["index"] = static_cast<f64>(i);
        rec.numbers["stock_count"] = static_cast<f64>(shop.slots.size());
        for (usize s = 0u; s < shop.slots.size(); ++s) {
            rec.numbers[std::format("category_{}", s)] = shop.slots[s].first;
            rec.numbers[std::format("item_{}", s)] = shop.slots[s].second;
        }
        out_db.Upsert(std::move(rec), "bof3.retail_baseline");
    }
}

void SeedOneEnemy(const Enemy& unit, StrView area_slug, sim::PrototypeDb& out_db) {
    const Str id = std::format("enemy_{}", unit.id);
    if (out_db.find("enemy", id) != nullptr) return;
    sim::PrototypeRecord rec{};
    rec.category = "enemy";
    rec.id = id;
    rec.strings["name"] = unit.name;
    if (!area_slug.empty()) rec.strings["area"] = Str{area_slug};
    rec.flags["boss"] = unit.boss;
    rec.numbers["index"] = unit.id;
    rec.numbers["level"] = unit.level;
    rec.numbers["hp"] = unit.hp;
    rec.numbers["ap"] = unit.ap;
    rec.numbers["pwr"] = unit.pwr;
    rec.numbers["def"] = unit.def;
    rec.numbers["agl"] = unit.agl;
    rec.numbers["intellect"] = unit.intellect;
    rec.numbers["xp"] = unit.xp;
    rec.numbers["zenny"] = unit.money;
    rec.numbers["special_id"] = unit.special_id;
    rec.numbers["action_flags"] = unit.action_flags;
    rec.numbers["drop_item"] = unit.drop.id;
    rec.numbers["drop_category"] = unit.drop.category;
    rec.numbers["drop_rate"] = unit.drop.rate;
    rec.numbers["steal_item"] = unit.steal.id;
    rec.numbers["steal_category"] = unit.steal.category;
    rec.numbers["steal_rate"] = unit.steal.rate;
    for (usize i = 0u; i < unit.skills.size(); ++i) rec.numbers[std::format("skill_{}", i)] = unit.skills[i];
    for (usize i = 0u; i < unit.resistances.size(); ++i) {
        rec.numbers[std::format("resistance_{}", i)] = unit.resistances[i];
    }
    out_db.Upsert(std::move(rec), "bof3.retail_baseline");
}

void SeedEnemiesAndEncounters(const GameContent& content, sim::PrototypeDb& out_db) {
    for (const Enemy& e : content.enemy_catalog) SeedOneEnemy(e, {}, out_db);
    usize enc_idx = 0u;
    for (const FieldMap& area : content.areas) {
        for (const Enemy& e : area.units) SeedOneEnemy(e, area.area_id, out_db);
        for (usize f = 0u; f < area.formations.size(); ++f) {
            const Str id = std::format("enc_{}", enc_idx++);
            if (out_db.find("encounter", id) != nullptr) continue;
            sim::PrototypeRecord rec{};
            rec.category = "encounter";
            rec.id = id;
            rec.strings["area"] = area.area_id;
            rec.numbers["index"] = static_cast<f64>(enc_idx - 1u);
            if (f < area.formation_weights.size()) rec.numbers["rate"] = area.formation_weights[f];
            for (usize s = 0u; s < area.formations[f].size(); ++s) {
                rec.numbers[std::format("slot_{}", s)] = area.formations[f][s];
            }
            out_db.Upsert(std::move(rec), "bof3.retail_baseline");
        }
    }
}

void SeedDragonsAndMasters(sim::PrototypeDb& out_db) {
    const party::DragonCatalog default_dragons{};
    for (const auto& gene : default_dragons.Genes()) {
        if (out_db.find("dragon_gene", gene.slug) != nullptr) continue;
        sim::PrototypeRecord rec{};
        rec.category = "dragon_gene";
        rec.id = Str{gene.slug};
        rec.strings["name"] = gene.name.empty() ? Str{gene.slug} : gene.name;
        rec.numbers["index"] = static_cast<f64>(gene.id);
        rec.numbers["ap_cost"] = gene.ap_cost;
        rec.flags["base"] = true;
        out_db.Upsert(std::move(rec), "bof3.retail_baseline");
    }
    static constexpr std::array<StrView, party::kDragonStatCount> kMultKeys{
        "hp_mult", "pwr_mult", "def_mult", "agl_mult", "int_mult",
    };
    for (const auto& splice : default_dragons.Splices()) {
        if (out_db.find("dragon_splice", splice.slug) != nullptr) continue;
        sim::PrototypeRecord rec{};
        rec.category = "dragon_splice";
        rec.id = Str{splice.slug};
        rec.strings["name"] = splice.name.empty() ? Str{splice.slug} : splice.name;
        rec.numbers["index"] = static_cast<f64>(splice.id);
        for (usize i = 0u; i < party::kDragonStatCount; ++i) {
            rec.numbers[Str{kMultKeys[i]}] = static_cast<f64>(splice.multipliers_tenths[i]) / kDragonTenthsScale;
        }
        out_db.Upsert(std::move(rec), "bof3.retail_baseline");
    }
    const party::MasterRoster default_masters{};
    for (const auto& m : default_masters.All()) {
        if (out_db.find("master", m.slug) != nullptr) continue;
        sim::PrototypeRecord rec{};
        rec.category = "master";
        rec.id = Str{m.slug};
        rec.strings["name"] = m.name.empty() ? Str{m.slug} : m.name;
        rec.numbers["index"] = static_cast<f64>(m.id);
        rec.numbers["hp_mod"] = m.deltas.hp;
        rec.numbers["ap_mod"] = m.deltas.ap;
        rec.numbers["pwr_mod"] = m.deltas.power;
        rec.numbers["def_mod"] = m.deltas.defense;
        rec.numbers["agl_mod"] = m.deltas.agility;
        rec.numbers["intel_mod"] = m.deltas.intelligence;
        for (u8 i = 0u; i < m.milestone_count; ++i) {
            const Str suffix = i == 0u ? Str{} : std::format("_{}", i);
            rec.numbers["milestone_level" + suffix] = m.milestones[i].levels_required;
            rec.numbers["milestone_skill" + suffix] = m.milestones[i].skill_id;
        }
        out_db.Upsert(std::move(rec), "bof3.retail_baseline");
    }
}

void AppendEscapedLuauString(Str& out, StrView text) {
    out.push_back('"');
    for (const char c : text) {
        if (c == '\\') {
            out += "\\\\";
        } else if (c == '"') {
            out += "\\\"";
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else if (c == '\t') {
            out += "\\t";
        } else if (static_cast<u8>(c) < kAsciiControlLimit) {
            out += std::format("\\{:03d}", static_cast<u32>(static_cast<u8>(c)));
        } else {
            out.push_back(c);
        }
    }
    out.push_back('"');
}

void AppendLuauNumber(Str& out, f64 v) {
    if (!std::isfinite(v)) {
        out += "0";
        return;
    }
    const f64 trunc_v = std::trunc(v);
    if (trunc_v == v && std::abs(v) < kMaxExactLuauInt) {
        out += std::format("{}", static_cast<i64>(trunc_v));
    } else {
        out += std::format("{:.17g}", v);
    }
}

void AppendLuauNode(Str& out, const sim::PrototypeTree& tree, u32 node_idx) {
    const sim::PrototypeNode* node = tree.NodeAt(node_idx);
    if (node == nullptr) {
        out += "nil";
        return;
    }
    switch (node->kind) {
    case sim::PrototypeNodeKind::Nil:
        out += "nil";
        return;
    case sim::PrototypeNodeKind::Bool:
        out += node->bool_value ? "true" : "false";
        return;
    case sim::PrototypeNodeKind::Number:
        AppendLuauNumber(out, node->number_value);
        return;
    case sim::PrototypeNodeKind::String:
        AppendEscapedLuauString(out, tree.NodeString(*node));
        return;
    case sim::PrototypeNodeKind::Array: {
        out.push_back('{');
        const auto items = tree.ArrayItems(*node);
        for (usize i = 0u; i < items.size(); ++i) {
            if (i > 0u) out.push_back(',');
            AppendLuauNode(out, tree, items[i]);
        }
        out.push_back('}');
        return;
    }
    case sim::PrototypeNodeKind::Table: {
        out.push_back('{');
        const auto entries = tree.TableEntries(*node);
        for (usize i = 0u; i < entries.size(); ++i) {
            if (i > 0u) out.push_back(',');
            out.push_back('[');
            AppendEscapedLuauString(out, tree.EntryKey(entries[i]));
            out += "]=";
            AppendLuauNode(out, tree, entries[i].value_node);
        }
        out.push_back('}');
        return;
    }
    }
}

template <typename Map, typename EmitFn> void AppendSortedMapEntries(Str& out, const Map& map, EmitFn&& emit) {
    std::vector<Str> keys;
    keys.reserve(map.size());
    for (const auto& [k, _] : map) {
        if (k != "type" && k != "id") keys.push_back(k);
    }
    std::ranges::sort(keys);
    for (const Str& k : keys) {
        out += ",[";
        AppendEscapedLuauString(out, k);
        out += "]=";
        emit(map.at(k));
    }
}

void AppendLuauRecord(Str& out, const sim::PrototypeRecord& rec) {
    out += "{type=";
    AppendEscapedLuauString(out, rec.category);
    out += ",id=";
    AppendEscapedLuauString(out, rec.id);
    AppendSortedMapEntries(out, rec.numbers, [&](f64 v) { AppendLuauNumber(out, v); });
    AppendSortedMapEntries(out, rec.strings, [&](const Str& s) { AppendEscapedLuauString(out, s); });
    AppendSortedMapEntries(out, rec.flags, [&](bool b) { out += b ? "true" : "false"; });
    AppendSortedMapEntries(out, rec.nested, [&](u32 idx) { AppendLuauNode(out, rec.tree, idx); });
    out += '}';
}

} // namespace

void SeedRetailPrototypes(const GameContent* content, sim::PrototypeDb& out_db, StableIdRegistry* ids) {
    if (content != nullptr) {
        if (const sim::PrototypeDb* existing = content->CatalogPtr(); existing != nullptr) {
            for (const Str& cat : existing->Categories()) {
                for (const Str& id : existing->Ids(cat)) {
                    if (const auto* rec = existing->find(cat, id); rec != nullptr && out_db.find(cat, id) == nullptr) {
                        out_db.Upsert(*rec, "bof3.retail_baseline");
                    }
                }
            }
        }
        SeedAbilities(*content, out_db);
        SeedItemsAndEquipment(*content, out_db);
        SeedShops(*content, out_db);
        SeedEnemiesAndEncounters(*content, out_db);
    }
    SeedDragonsAndMasters(out_db);
    if (ids != nullptr) {
        ids->RegisterFromCatalog(out_db);
    }
}

sim::ModScriptSet BuildRetailSeedScript(const sim::PrototypeDb& baseline) {
    sim::ModScriptSet seed{};
    seed.mod_id = "bof3.retail_baseline";
    if (baseline.TotalCount() == 0u) return seed;

    auto categories = baseline.Categories();
    std::ranges::sort(categories);
    Str src{};
    src.reserve(baseline.TotalCount() * kApproxBytesPerRecord);

    usize batch_count = 0u;
    for (const Str& cat : categories) {
        auto ids = baseline.Ids(cat);
        std::ranges::sort(ids);
        for (const Str& id : ids) {
            const auto* rec = baseline.find(cat, id);
            if (rec == nullptr) continue;
            src += (batch_count == 0u) ? "data.extend({" : ",";
            AppendLuauRecord(src, *rec);
            if (++batch_count == kSeedBatchSize) {
                src += "})\n";
                batch_count = 0u;
            }
        }
    }
    if (batch_count > 0u) src += "})\n";
    seed.data_luau = std::move(src);
    return seed;
}

Expected<void, sim::LuauError> RunStage1WithRetailSeed(sim::LuauHost& host, const sim::PrototypeDb& baseline,
                                                       Span<const sim::ModScriptSet> ordered_mods,
                                                       StableIdRegistry* ids) {
    std::vector<sim::ModScriptSet> combined{};
    combined.reserve(ordered_mods.size() + 1u);
    if (baseline.TotalCount() > 0u) {
        combined.push_back(BuildRetailSeedScript(baseline));
    }
    combined.insert(combined.end(), ordered_mods.begin(), ordered_mods.end());
    auto res = host.RunStage1Data(combined);
    if (!res) return res;
    if (ids != nullptr) {
        ids->RegisterFromCatalog(host.Prototypes());
    }
    return {};
}

} // namespace bof3::core
