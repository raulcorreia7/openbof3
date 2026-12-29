#include <bof3/systems/core/catalog_view.hpp>
#include <engine/core/checked.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <initializer_list>
#include <string>
#include <vector>

namespace bof3::core {
namespace internal {

using ::core::u8;

constexpr u32 kEquipmentCategoryMax = 3u;
constexpr usize kMaxEnemyResistSlots = 8u;
constexpr usize kMaxEnemySkillSlots = 16u;
constexpr u8 kDefaultResistance = 3u;
constexpr i64 kMaxResistance = 255;

[[nodiscard]] Opt<u32> ExtractExplicitNumericId(const sim::PrototypeRecord& rec) noexcept;

template <typename T> [[nodiscard]] const T* FindById(const std::vector<T>& items, u32 id) noexcept {
    const auto it = std::ranges::find_if(items, [id](const T& entry) { return entry.id == id; });
    return it != items.end() ? &*it : nullptr;
}

template <typename T, typename ApplyFn>
[[nodiscard]] Opt<T> ResolveOverlay(const T* retail, const sim::PrototypeRecord* proto, u32 id, ApplyFn&& apply) {
    if (retail == nullptr && proto == nullptr) return {};
    T out{};
    if (retail != nullptr) out = *retail;
    if (proto != nullptr) apply(*proto, out);
    out.id = id;
    return out;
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
    return m_catalog->find("growth", Str{char_slug} + "_" + std::to_string(level));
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
    return m_content != nullptr ? internal::FindById(m_content->items, item_id) : nullptr;
}

const Ability* CatalogView::FindAbility(u32 ability_id) const noexcept {
    return m_content != nullptr ? internal::FindById(m_content->abilities, ability_id) : nullptr;
}

const Enemy* CatalogView::FindEnemy(u32 enemy_id) const noexcept {
    return m_content != nullptr ? internal::FindById(m_content->enemy_catalog, enemy_id) : nullptr;
}

Span<const Item> CatalogView::Items() const noexcept {
    return m_content != nullptr ? Span<const Item>{m_content->items} : Span<const Item>{};
}

Span<const Ability> CatalogView::Abilities() const noexcept {
    return m_content != nullptr ? Span<const Ability>{m_content->abilities} : Span<const Ability>{};
}

Span<const Enemy> CatalogView::Enemies() const noexcept {
    return m_content != nullptr ? Span<const Enemy>{m_content->enemy_catalog} : Span<const Enemy>{};
}

Opt<Ability> CatalogView::ResolveAbility(u32 ability_id) const {
    return internal::ResolveOverlay(FindAbility(ability_id), FindByNumericId("ability", ability_id), ability_id,
                                    internal::ApplyAbilityOverrides);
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
    return internal::ResolveOverlay(retail, proto, item_id, [retail](const sim::PrototypeRecord& rec, Item& out) {
        if (retail == nullptr && rec.category == "equipment" && !rec.numbers.contains("category")) {
            out.category = 1u;
        }
        internal::ApplyItemOverrides(rec, out);
    });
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
    return internal::ResolveOverlay(FindEnemy(enemy_id), FindByNumericId("enemy", enemy_id), enemy_id,
                                    internal::ApplyEnemyOverrides);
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
    return it != rec.strings.end() ? StrView{it->second} : fallback;
}

bool CatalogView::ReadBool(const sim::PrototypeRecord& rec, StrView key, bool fallback) noexcept {
    const auto it = rec.flags.find(Str{key});
    return it != rec.flags.end() ? it->second : fallback;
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

} // namespace bof3::core
