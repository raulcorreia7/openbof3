#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/party/dragon.hpp>
#include <bof3/systems/party/masters.hpp>
#include <engine/core/checked.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace bof3::core {
namespace internal {

using ::core::u8;

constexpr u64 kFnvOffset = 14695981039346656037ULL;
constexpr u64 kFnvPrime = 1099511628211ULL;
constexpr u32 kEquipmentCategoryMax = 3u;
constexpr usize kSeedBatchSize = 16u;
constexpr usize kMaxEnemyResistSlots = 8u;
constexpr usize kMaxEnemySkillSlots = 16u;
constexpr f64 kDragonTenthsScale = 10.0;

constexpr u64 kCategorySeparator = 0xFFu;
constexpr u8 kDefaultResistance = 3u;
constexpr i64 kMaxResistance = 255;
constexpr u8 kAsciiControlLimit = 0x20u;
constexpr f64 kMaxExactLuauInt = 9007199254740992.0;
constexpr usize kApproxBytesPerRecord = 160u;

[[nodiscard]] u64 HashCategoryAndId(StrView category, StrView str_id) noexcept {
    u64 h = kFnvOffset;
    for (const char c : category) {
        h = (h ^ static_cast<u8>(c)) * kFnvPrime;
    }
    h = (h ^ kCategorySeparator) * kFnvPrime;
    for (const char c : str_id) {
        h = (h ^ static_cast<u8>(c)) * kFnvPrime;
    }
    return h;
}

[[nodiscard]] Opt<u32> ParseUnsigned(StrView text) noexcept {
    if (text.empty()) return {};
    u32 val = 0u;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), val);
    if (ec != std::errc{} || ptr != text.data() + text.size()) return {};
    return val;
}

[[nodiscard]] Opt<u32> ParseRetailSuffix(StrView category, StrView id) noexcept {
    constexpr std::array<std::pair<StrView, StrView>, 7u> kPrefixes{{
        {"ability", "ability_"},
        {"item", "item_"},
        {"equipment", "equip_"},
        {"enemy", "enemy_"},
        {"shop", "shop_"},
        {"boss", "boss_"},
        {"boss", "boss"},
    }};
    for (const auto& [cat, pfx] : kPrefixes) {
        if (category == cat && id.starts_with(pfx)) {
            if (const auto parsed = ParseUnsigned(id.substr(pfx.size()))) return parsed;
        }
    }
    constexpr StrView kMagicPrefix = "magic";
    if (category == "spell" && id.starts_with(kMagicPrefix)) {
        return ParseUnsigned(id.substr(kMagicPrefix.size()));
    }
    return {};
}

[[nodiscard]] Opt<u32> ExtractExplicitNumericId(const sim::PrototypeRecord& rec) noexcept {
    for (const StrView key : {"index", "boss_id", "magic_id"}) {
        if (const auto it = rec.numbers.find(Str{key});
            it != rec.numbers.end() && std::isfinite(it->second) && it->second >= 0.0) {
            return static_cast<u32>(std::llround(it->second));
        }
    }
    return ParseRetailSuffix(rec.category, rec.id);
}

template <typename T>
void ApplyNumOverride(const sim::PrototypeRecord& rec, std::initializer_list<StrView> keys, T& target) noexcept {
    for (const StrView key : keys) {
        const auto it = rec.numbers.find(Str{key});
        if (it == rec.numbers.end() || !std::isfinite(it->second)) continue;
        const i64 rounded = static_cast<i64>(std::llround(it->second));
        if constexpr (std::is_unsigned_v<T>) {
            target = rounded < 0 ? static_cast<T>(0u) : static_cast<T>(rounded);
        } else {
            target = static_cast<T>(rounded);
        }
        return;
    }
}

void ApplyStrOverride(const sim::PrototypeRecord& rec, std::initializer_list<StrView> keys, Str& target) {
    for (const StrView key : keys) {
        const auto it = rec.strings.find(Str{key});
        if (it != rec.strings.end()) {
            target = it->second;
            return;
        }
    }
}

void ApplyAbilityOverrides(const sim::PrototypeRecord& rec, Ability& out) {
    ApplyStrOverride(rec, {"name"}, out.name);
    ApplyStrOverride(rec, {"description"}, out.description);
    ApplyNumOverride(rec, {"ap_cost", "cost"}, out.cost);
    ApplyNumOverride(rec, {"power"}, out.power);
    ApplyNumOverride(rec, {"elements"}, out.elements);
    ApplyNumOverride(rec, {"ability_type", "type"}, out.type);
    ApplyNumOverride(rec, {"flags"}, out.flags);
    ApplyNumOverride(rec, {"ability_flags"}, out.ability_flags);
}

void ApplyItemOverrides(const sim::PrototypeRecord& rec, Item& out) {
    ApplyStrOverride(rec, {"name"}, out.name);
    ApplyStrOverride(rec, {"description"}, out.description);
    ApplyNumOverride(rec, {"category"}, out.category);
    ApplyNumOverride(rec, {"price"}, out.price);
    ApplyNumOverride(rec, {"pwr_bonus", "pwr", "attack"}, out.pwr);
    ApplyNumOverride(rec, {"def_bonus", "def", "defense"}, out.def);
    ApplyNumOverride(rec, {"agl_bonus", "agl", "agility"}, out.agl);
    ApplyNumOverride(rec, {"intl_bonus", "intl", "intel"}, out.intl);
    ApplyNumOverride(rec, {"slot"}, out.slot);
    ApplyNumOverride(rec, {"eligible"}, out.eligible);
    ApplyNumOverride(rec, {"effect"}, out.effect);
    ApplyNumOverride(rec, {"magnitude", "power"}, out.magnitude);
    ApplyNumOverride(rec, {"elements"}, out.elements);
    ApplyNumOverride(rec, {"flags"}, out.flags);
}

void ApplyEnemyOverrides(const sim::PrototypeRecord& rec, Enemy& out) {
    ApplyStrOverride(rec, {"name"}, out.name);
    ApplyNumOverride(rec, {"hp"}, out.hp);
    ApplyNumOverride(rec, {"ap"}, out.ap);
    ApplyNumOverride(rec, {"level"}, out.level);
    ApplyNumOverride(rec, {"pwr", "power"}, out.pwr);
    ApplyNumOverride(rec, {"def", "defense"}, out.def);
    ApplyNumOverride(rec, {"agl", "agility"}, out.agl);
    ApplyNumOverride(rec, {"intellect", "intel", "int"}, out.intellect);
    ApplyNumOverride(rec, {"xp", "exp"}, out.xp);
    ApplyNumOverride(rec, {"zenny", "money"}, out.money);
    ApplyNumOverride(rec, {"special_id"}, out.special_id);
    ApplyNumOverride(rec, {"action_flags"}, out.action_flags);
    ApplyNumOverride(rec, {"drop_item"}, out.drop.id);
    ApplyNumOverride(rec, {"drop_category"}, out.drop.category);
    ApplyNumOverride(rec, {"drop_rate"}, out.drop.rate);
    ApplyNumOverride(rec, {"steal_item"}, out.steal.id);
    ApplyNumOverride(rec, {"steal_category"}, out.steal.category);
    ApplyNumOverride(rec, {"steal_rate"}, out.steal.rate);
    if (const auto it = rec.flags.find("boss"); it != rec.flags.end()) {
        out.boss = it->second;
    }
    for (usize i = 0u; i < kMaxEnemyResistSlots; ++i) {
        const Str key = std::format("resistance_{}", i);
        if (const auto it = rec.numbers.find(key); it != rec.numbers.end() && std::isfinite(it->second)) {
            if (out.resistances.size() <= i) out.resistances.resize(i + 1u, kDefaultResistance);
            out.resistances[i] = ::core::ClampTo<u8>(std::llround(it->second), i64{0}, kMaxResistance);
        }
    }
    for (usize i = 0u; i < kMaxEnemySkillSlots; ++i) {
        const Str key = std::format("skill_{}", i);
        if (const auto it = rec.numbers.find(key); it != rec.numbers.end() && std::isfinite(it->second)) {
            if (out.skills.size() <= i) out.skills.resize(i + 1u, 0u);
            out.skills[i] = static_cast<u32>(std::max<i64>(0, std::llround(it->second)));
        }
    }
}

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
    for (usize i = 0u; i < unit.skills.size(); ++i) {
        rec.numbers[std::format("skill_{}", i)] = unit.skills[i];
    }
    for (usize i = 0u; i < unit.resistances.size(); ++i) {
        rec.numbers[std::format("resistance_{}", i)] = unit.resistances[i];
    }
    out_db.Upsert(std::move(rec), "bof3.retail_baseline");
}

void SeedEnemiesAndEncounters(const GameContent& content, sim::PrototypeDb& out_db) {
    for (const Enemy& e : content.enemy_catalog) {
        SeedOneEnemy(e, {}, out_db);
    }
    usize enc_idx = 0u;
    for (const FieldMap& area : content.areas) {
        for (const Enemy& e : area.units) {
            SeedOneEnemy(e, area.area_id, out_db);
        }
        for (usize f = 0u; f < area.formations.size(); ++f) {
            const Str id = std::format("enc_{}", enc_idx++);
            if (out_db.find("encounter", id) != nullptr) continue;
            sim::PrototypeRecord rec{};
            rec.category = "encounter";
            rec.id = id;
            rec.strings["area"] = area.area_id;
            rec.numbers["index"] = static_cast<f64>(enc_idx - 1u);
            if (f < area.formation_weights.size()) {
                rec.numbers["rate"] = area.formation_weights[f];
            }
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

void AppendLuauRecord(Str& out, const sim::PrototypeRecord& rec) {
    out += "{type=";
    AppendEscapedLuauString(out, rec.category);
    out += ",id=";
    AppendEscapedLuauString(out, rec.id);

    std::vector<Str> num_keys;
    num_keys.reserve(rec.numbers.size());
    for (const auto& [k, _] : rec.numbers) {
        if (k != "type" && k != "id") num_keys.push_back(k);
    }
    std::ranges::sort(num_keys);
    for (const Str& k : num_keys) {
        out += ",[";
        AppendEscapedLuauString(out, k);
        out += "]=";
        AppendLuauNumber(out, rec.numbers.at(k));
    }

    std::vector<Str> str_keys;
    str_keys.reserve(rec.strings.size());
    for (const auto& [k, _] : rec.strings) {
        if (k != "type" && k != "id") str_keys.push_back(k);
    }
    std::ranges::sort(str_keys);
    for (const Str& k : str_keys) {
        out += ",[";
        AppendEscapedLuauString(out, k);
        out += "]=";
        AppendEscapedLuauString(out, rec.strings.at(k));
    }

    std::vector<Str> flag_keys;
    flag_keys.reserve(rec.flags.size());
    for (const auto& [k, _] : rec.flags) {
        if (k != "type" && k != "id") flag_keys.push_back(k);
    }
    std::ranges::sort(flag_keys);
    for (const Str& k : flag_keys) {
        out += ",[";
        AppendEscapedLuauString(out, k);
        out += "]=";
        out += rec.flags.at(k) ? "true" : "false";
    }

    std::vector<Str> nested_keys;
    nested_keys.reserve(rec.nested.size());
    for (const auto& [k, _] : rec.nested) {
        if (k != "type" && k != "id") nested_keys.push_back(k);
    }
    std::ranges::sort(nested_keys);
    for (const Str& k : nested_keys) {
        out += ",[";
        AppendEscapedLuauString(out, k);
        out += "]=";
        AppendLuauNode(out, rec.tree, rec.nested.at(k));
    }
    out += '}';
}

[[nodiscard]] const sim::PrototypeRecord* LookupCanonicalNumericRecord(const sim::PrototypeDb& db, StrView category,
                                                                       u32 numeric_id) {
    if (category == "ability") return db.find(category, std::format("ability_{}", numeric_id));
    if (category == "item") return db.find(category, std::format("item_{}", numeric_id));
    if (category == "equipment") return db.find(category, std::format("equip_{}", numeric_id));
    if (category == "enemy") return db.find(category, std::format("enemy_{}", numeric_id));
    if (category == "shop") return db.find(category, std::format("shop_{}", numeric_id));
    if (category == "boss") {
        if (const auto* r = db.find(category, std::format("boss{:03d}", numeric_id))) return r;
        return db.find(category, std::format("boss_{}", numeric_id));
    }
    if (category == "spell") return db.find(category, std::format("magic{:03d}", numeric_id));
    return nullptr;
}

} // namespace internal

u32 StableIdRegistry::DeterministicCustomId(StrView category, StrView str_id) noexcept {
    const u64 h = internal::HashCategoryAndId(category, str_id);
    return kCustomIdBase + static_cast<u32>(h % kCustomIdSpan);
}

u32 StableIdRegistry::Register(StrView category, StrView str_id, Opt<u32> explicit_numeric_id) {
    auto& tbl = m_categories[Str{category}];
    if (const auto it = tbl.str_to_num.find(Str{str_id}); it != tbl.str_to_num.end()) {
        return it->second;
    }
    u32 assigned = 0u;
    if (explicit_numeric_id.has_value() && !tbl.num_to_str.contains(*explicit_numeric_id)) {
        assigned = *explicit_numeric_id;
    } else {
        const u32 base_offset = DeterministicCustomId(category, str_id) - kCustomIdBase;
        for (u32 probe = 0u; probe < kCustomIdSpan; ++probe) {
            const u32 cand = kCustomIdBase + ((base_offset + probe) % kCustomIdSpan);
            if (!tbl.num_to_str.contains(cand)) {
                assigned = cand;
                break;
            }
        }
    }
    tbl.str_to_num.emplace(Str{str_id}, assigned);
    tbl.num_to_str.emplace(assigned, Str{str_id});
    return assigned;
}

void StableIdRegistry::RegisterFromCatalog(const sim::PrototypeDb& db) {
    auto categories = db.Categories();
    std::ranges::sort(categories);
    for (const Str& cat : categories) {
        auto ids = db.Ids(cat);
        std::ranges::sort(ids);
        // Reserve explicit retail numeric IDs before hashing custom mod IDs.
        for (const Str& id : ids) {
            const auto* rec = db.find(cat, id);
            if (rec == nullptr) continue;
            if (const auto num = internal::ExtractExplicitNumericId(*rec); num.has_value()) {
                (void)Register(cat, id, num);
            }
        }
        for (const Str& id : ids) {
            if (!FindNumericId(cat, id).has_value()) {
                (void)Register(cat, id, {});
            }
        }
    }
}

Opt<u32> StableIdRegistry::FindNumericId(StrView category, StrView str_id) const noexcept {
    const auto cat_it = m_categories.find(Str{category});
    if (cat_it == m_categories.end()) return {};
    const auto it = cat_it->second.str_to_num.find(Str{str_id});
    if (it == cat_it->second.str_to_num.end()) return {};
    return it->second;
}

Opt<StrView> StableIdRegistry::FindStringId(StrView category, u32 numeric_id) const noexcept {
    const auto cat_it = m_categories.find(Str{category});
    if (cat_it == m_categories.end()) return {};
    const auto it = cat_it->second.num_to_str.find(numeric_id);
    if (it == cat_it->second.num_to_str.end()) return {};
    return it->second;
}

usize StableIdRegistry::Count(StrView category) const noexcept {
    const auto cat_it = m_categories.find(Str{category});
    return cat_it == m_categories.end() ? 0u : cat_it->second.str_to_num.size();
}

void StableIdRegistry::Clear() noexcept {
    m_categories.clear();
}

const sim::PrototypeRecord* CatalogView::FindRecord(StrView category, StrView id) const noexcept {
    if (m_catalog == nullptr || category.empty() || id.empty()) return nullptr;
    return m_catalog->find(category, id);
}

const sim::PrototypeRecord* CatalogView::FindByNumericId(StrView category, u32 numeric_id) const noexcept {
    if (m_catalog == nullptr || category.empty()) return nullptr;
    if (m_ids != nullptr) {
        if (const auto sid = m_ids->FindStringId(category, numeric_id); sid.has_value()) {
            if (const auto* rec = m_catalog->find(category, *sid)) return rec;
        }
    }
    if (const auto* direct = internal::LookupCanonicalNumericRecord(*m_catalog, category, numeric_id)) {
        return direct;
    }
    for (const Str& id : m_catalog->Ids(category)) {
        const auto* rec = m_catalog->find(category, id);
        if (rec == nullptr) continue;
        if (const auto explicit_id = internal::ExtractExplicitNumericId(*rec); explicit_id == numeric_id) {
            return rec;
        }
        if (numeric_id >= StableIdRegistry::kCustomIdBase &&
            StableIdRegistry::DeterministicCustomId(category, id) == numeric_id) {
            return rec;
        }
    }
    return nullptr;
}

const sim::PrototypeRecord* CatalogView::FindGrowthRow(StrView char_slug, i64 level) const {
    if (m_catalog == nullptr || char_slug.empty() || level < 1) return nullptr;
    const Str key = Str{char_slug} + "_" + std::to_string(level);
    return m_catalog->find("growth", key);
}

const sim::PrototypeRecord* CatalogView::FindMaster(StrView master_slug) const noexcept {
    return FindRecord("master", master_slug);
}

const sim::PrototypeRecord* CatalogView::FindDragonGene(StrView gene_slug) const noexcept {
    return FindRecord("dragon_gene", gene_slug);
}

const sim::PrototypeRecord* CatalogView::FindDragonSplice(StrView splice_slug) const noexcept {
    return FindRecord("dragon_splice", splice_slug);
}

const Item* CatalogView::FindItem(u32 item_id) const noexcept {
    if (m_content == nullptr) return nullptr;
    const auto it = std::ranges::find_if(m_content->items, [item_id](const Item& item) { return item.id == item_id; });
    return it != m_content->items.end() ? &*it : nullptr;
}

const Ability* CatalogView::FindAbility(u32 ability_id) const noexcept {
    if (m_content == nullptr) return nullptr;
    const auto it =
        std::ranges::find_if(m_content->abilities, [ability_id](const Ability& ab) { return ab.id == ability_id; });
    return it != m_content->abilities.end() ? &*it : nullptr;
}

const Enemy* CatalogView::FindEnemy(u32 enemy_id) const noexcept {
    if (m_content == nullptr) return nullptr;
    const auto it =
        std::ranges::find_if(m_content->enemy_catalog, [enemy_id](const Enemy& e) { return e.id == enemy_id; });
    return it != m_content->enemy_catalog.end() ? &*it : nullptr;
}

Span<const Item> CatalogView::Items() const noexcept {
    if (m_content == nullptr) return {};
    return m_content->items;
}

Span<const Ability> CatalogView::Abilities() const noexcept {
    if (m_content == nullptr) return {};
    return m_content->abilities;
}

Span<const Enemy> CatalogView::Enemies() const noexcept {
    if (m_content == nullptr) return {};
    return m_content->enemy_catalog;
}

Opt<Ability> CatalogView::ResolveAbility(u32 ability_id) const {
    const Ability* retail = FindAbility(ability_id);
    const sim::PrototypeRecord* proto = FindByNumericId("ability", ability_id);
    if (retail == nullptr && proto == nullptr) return {};
    Ability out{};
    if (retail != nullptr) out = *retail;
    if (proto != nullptr) internal::ApplyAbilityOverrides(*proto, out);
    out.id = ability_id;
    return out;
}

Opt<Item> CatalogView::ResolveItem(u32 item_id) const {
    const Item* retail = FindItem(item_id);
    const bool prefer_equip =
        retail != nullptr && retail->category >= 1u && retail->category <= internal::kEquipmentCategoryMax;
    const sim::PrototypeRecord* proto =
        prefer_equip ? FindByNumericId("equipment", item_id) : FindByNumericId("item", item_id);
    if (proto == nullptr) {
        proto = prefer_equip ? FindByNumericId("item", item_id) : FindByNumericId("equipment", item_id);
    }
    if (retail == nullptr && proto == nullptr) return {};
    Item out{};
    if (retail != nullptr) out = *retail;
    if (proto != nullptr) {
        if (retail == nullptr && proto->category == "equipment" && !proto->numbers.contains("category")) {
            out.category = 1u;
        }
        internal::ApplyItemOverrides(*proto, out);
    }
    out.id = item_id;
    return out;
}

Enemy CatalogView::OverlayEnemy(const Enemy& base) const {
    Enemy out = base;
    if (const sim::PrototypeRecord* proto = FindByNumericId("enemy", base.id)) {
        internal::ApplyEnemyOverrides(*proto, out);
        out.id = base.id;
    }
    return out;
}

Opt<Enemy> CatalogView::ResolveEnemy(u32 enemy_id) const {
    const Enemy* retail = FindEnemy(enemy_id);
    const sim::PrototypeRecord* proto = FindByNumericId("enemy", enemy_id);
    if (retail == nullptr && proto == nullptr) return {};
    Enemy out{};
    if (retail != nullptr) out = *retail;
    if (proto != nullptr) internal::ApplyEnemyOverrides(*proto, out);
    out.id = enemy_id;
    return out;
}

Opt<Shop> CatalogView::ResolveShop(u32 store_index) const {
    const Shop* retail =
        (m_content != nullptr && store_index < m_content->stores.size()) ? &m_content->stores[store_index] : nullptr;
    const sim::PrototypeRecord* proto = FindByNumericId("shop", store_index);
    if (retail == nullptr && proto == nullptr) return {};
    Shop out = retail != nullptr ? *retail : Shop{};
    if (proto == nullptr || !proto->numbers.contains("stock_count")) return out;

    const u32 count = ReadU32(*proto, "stock_count", 0u);
    out.slots.clear();
    out.slots.reserve(count);
    for (u32 i = 0u; i < count; ++i) {
        const u32 cat = ReadU32(*proto, std::format("category_{}", i), 0u);
        u32 item_id = ReadU32(*proto, std::format("item_{}", i), 0u);
        if (item_id == 0u) {
            const StrView str_ref = ReadStr(*proto, std::format("item_{}", i));
            if (!str_ref.empty()) {
                const StrView item_cat = (cat >= 1u && cat <= internal::kEquipmentCategoryMax) ? "equipment" : "item";
                if (m_ids != nullptr) {
                    item_id = m_ids->FindNumericId(item_cat, str_ref)
                                  .value_or(StableIdRegistry::DeterministicCustomId(item_cat, str_ref));
                } else {
                    item_id = StableIdRegistry::DeterministicCustomId(item_cat, str_ref);
                }
            }
        }
        if (item_id != 0u) out.slots.emplace_back(cat, item_id);
    }
    return out;
}

i64 CatalogView::ReadI64(const sim::PrototypeRecord& rec, StrView key, i64 fallback) noexcept {
    const auto it = rec.numbers.find(Str{key});
    if (it == rec.numbers.end() || !std::isfinite(it->second)) return fallback;
    return static_cast<i64>(std::llround(it->second));
}

i32 CatalogView::ReadI32(const sim::PrototypeRecord& rec, StrView key, i32 fallback) noexcept {
    return static_cast<i32>(ReadI64(rec, key, fallback));
}

u32 CatalogView::ReadU32(const sim::PrototypeRecord& rec, StrView key, u32 fallback) noexcept {
    const i64 val = ReadI64(rec, key, static_cast<i64>(fallback));
    return val < 0 ? 0u : static_cast<u32>(val);
}

f64 CatalogView::ReadF64(const sim::PrototypeRecord& rec, StrView key, f64 fallback) noexcept {
    const auto it = rec.numbers.find(Str{key});
    if (it == rec.numbers.end() || !std::isfinite(it->second)) return fallback;
    return it->second;
}

StrView CatalogView::ReadStr(const sim::PrototypeRecord& rec, StrView key, StrView fallback) noexcept {
    const auto it = rec.strings.find(Str{key});
    if (it == rec.strings.end()) return fallback;
    return it->second;
}

bool CatalogView::ReadBool(const sim::PrototypeRecord& rec, StrView key, bool fallback) noexcept {
    const auto it = rec.flags.find(Str{key});
    if (it == rec.flags.end()) return fallback;
    return it->second;
}

const sim::PrototypeNode* CatalogView::FindNested(const sim::PrototypeRecord& rec, StrView key) noexcept {
    return rec.FindNested(key);
}

StrView CatalogView::ReadNestedStr(const sim::PrototypeRecord& rec, u32 table_node_index, StrView key,
                                   StrView fallback) noexcept {
    const sim::PrototypeNode* field = rec.tree.FindField(table_node_index, key);
    if (field == nullptr || field->kind != sim::PrototypeNodeKind::String) return fallback;
    return rec.tree.NodeString(*field);
}

f64 CatalogView::ReadNestedF64(const sim::PrototypeRecord& rec, u32 table_node_index, StrView key,
                               f64 fallback) noexcept {
    const sim::PrototypeNode* field = rec.tree.FindField(table_node_index, key);
    if (field == nullptr || field->kind != sim::PrototypeNodeKind::Number || !std::isfinite(field->number_value)) {
        return fallback;
    }
    return field->number_value;
}

i64 CatalogView::ReadNestedI64(const sim::PrototypeRecord& rec, u32 table_node_index, StrView key,
                               i64 fallback) noexcept {
    const sim::PrototypeNode* field = rec.tree.FindField(table_node_index, key);
    if (field == nullptr || field->kind != sim::PrototypeNodeKind::Number || !std::isfinite(field->number_value)) {
        return fallback;
    }
    return static_cast<i64>(std::llround(field->number_value));
}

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
        internal::SeedAbilities(*content, out_db);
        internal::SeedItemsAndEquipment(*content, out_db);
        internal::SeedShops(*content, out_db);
        internal::SeedEnemiesAndEncounters(*content, out_db);
    }
    internal::SeedDragonsAndMasters(out_db);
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
    src.reserve(baseline.TotalCount() * internal::kApproxBytesPerRecord);

    usize batch_count = 0u;
    for (const Str& cat : categories) {
        auto ids = baseline.Ids(cat);
        std::ranges::sort(ids);
        for (const Str& id : ids) {
            const auto* rec = baseline.find(cat, id);
            if (rec == nullptr) continue;
            if (batch_count == 0u) {
                src += "data.extend({";
            } else {
                src.push_back(',');
            }
            internal::AppendLuauRecord(src, *rec);
            ++batch_count;
            if (batch_count == internal::kSeedBatchSize) {
                src += "})\n";
                batch_count = 0u;
            }
        }
    }
    if (batch_count > 0u) {
        src += "})\n";
    }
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
