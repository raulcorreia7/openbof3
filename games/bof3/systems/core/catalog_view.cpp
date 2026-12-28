#include <bof3/systems/core/catalog_view.hpp>

#include <algorithm>
#include <cmath>
#include <string>

namespace bof3::core {

const sim::PrototypeRecord* CatalogView::FindRecord(StrView category, StrView id) const noexcept {
    if (m_catalog == nullptr || category.empty() || id.empty()) return nullptr;
    return m_catalog->find(category, id);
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

} // namespace bof3::core
