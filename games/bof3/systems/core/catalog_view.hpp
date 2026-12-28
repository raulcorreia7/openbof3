#pragma once

// Non-owning read-only CatalogView over GameContent and sim::PrototypeDb.
// Centralizes typed queries for growth rows, masters, dragon genes/splices, items, abilities, and enemies.

#include <bof3/assets/schema/content.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/luau_host.hpp>

namespace bof3::core {

using ::core::f64;
using ::core::i32;
using ::core::i64;
using ::core::Span;
using ::core::StrView;
using ::core::u32;
class CatalogView {
public:
    CatalogView() noexcept = default;
    explicit CatalogView(const GameContent& content) noexcept : m_content(&content), m_catalog(content.CatalogPtr()) {}
    explicit CatalogView(const sim::PrototypeDb& catalog) noexcept : m_catalog(&catalog) {}

    [[nodiscard]] bool HasContent() const noexcept { return m_content != nullptr; }
    [[nodiscard]] bool HasCatalog() const noexcept { return m_catalog != nullptr; }
    [[nodiscard]] const GameContent* Content() const noexcept { return m_content; }
    [[nodiscard]] const sim::PrototypeDb* Prototypes() const noexcept { return m_catalog; }

    [[nodiscard]] const sim::PrototypeRecord* FindRecord(StrView category, StrView id) const noexcept;
    [[nodiscard]] const sim::PrototypeRecord* FindGrowthRow(StrView char_slug, i64 level) const;
    [[nodiscard]] const sim::PrototypeRecord* FindMaster(StrView master_slug) const noexcept;
    [[nodiscard]] const sim::PrototypeRecord* FindDragonGene(StrView gene_slug) const noexcept;
    [[nodiscard]] const sim::PrototypeRecord* FindDragonSplice(StrView splice_slug) const noexcept;

    [[nodiscard]] const Item* FindItem(u32 item_id) const noexcept;
    [[nodiscard]] const Ability* FindAbility(u32 ability_id) const noexcept;
    [[nodiscard]] const Enemy* FindEnemy(u32 enemy_id) const noexcept;
    [[nodiscard]] Span<const Item> Items() const noexcept;
    [[nodiscard]] Span<const Ability> Abilities() const noexcept;
    [[nodiscard]] Span<const Enemy> Enemies() const noexcept;

    [[nodiscard]] static i64 ReadI64(const sim::PrototypeRecord& rec, StrView key, i64 fallback = 0) noexcept;
    [[nodiscard]] static i32 ReadI32(const sim::PrototypeRecord& rec, StrView key, i32 fallback = 0) noexcept;
    [[nodiscard]] static u32 ReadU32(const sim::PrototypeRecord& rec, StrView key, u32 fallback = 0u) noexcept;
    [[nodiscard]] static f64 ReadF64(const sim::PrototypeRecord& rec, StrView key, f64 fallback = 0.0) noexcept;
    [[nodiscard]] static StrView ReadStr(const sim::PrototypeRecord& rec, StrView key, StrView fallback = {}) noexcept;
    [[nodiscard]] static bool ReadBool(const sim::PrototypeRecord& rec, StrView key, bool fallback = false) noexcept;
    [[nodiscard]] static const sim::PrototypeNode* FindNested(const sim::PrototypeRecord& rec, StrView key) noexcept;
    [[nodiscard]] static StrView ReadNestedStr(const sim::PrototypeRecord& rec, u32 table_node_index, StrView key,
                                               StrView fallback = {}) noexcept;
    [[nodiscard]] static f64 ReadNestedF64(const sim::PrototypeRecord& rec, u32 table_node_index, StrView key,
                                           f64 fallback = 0.0) noexcept;
    [[nodiscard]] static i64 ReadNestedI64(const sim::PrototypeRecord& rec, u32 table_node_index, StrView key,
                                           i64 fallback = 0) noexcept;

private:
    const GameContent* m_content = nullptr;
    const sim::PrototypeDb* m_catalog = nullptr;
};

} // namespace bof3::core
