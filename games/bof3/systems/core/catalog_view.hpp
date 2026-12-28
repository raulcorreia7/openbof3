#pragma once

#include <bof3/assets/schema/content.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/luau_host.hpp>

#include <ankerl/unordered_dense.h>

namespace bof3::core {

using ::core::Expected;
using ::core::f64;
using ::core::i32;
using ::core::i64;
using ::core::Opt;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u32;
using ::core::usize;

// Custom mod IDs hash into [kCustomIdBase, kCustomIdBase + kCustomIdSpan) so they fit in u16 saves and stay
// load-order-independent when unrelated mods are removed.
class StableIdRegistry {
public:
    static constexpr u32 kCustomIdBase = 0x4000u;
    static constexpr u32 kCustomIdSpan = 0xB000u;

    [[nodiscard]] static u32 DeterministicCustomId(StrView category, StrView str_id) noexcept;

    u32 Register(StrView category, StrView str_id, Opt<u32> explicit_numeric_id = {});
    void RegisterFromCatalog(const sim::PrototypeDb& db);

    [[nodiscard]] Opt<u32> FindNumericId(StrView category, StrView str_id) const noexcept;
    [[nodiscard]] Opt<StrView> FindStringId(StrView category, u32 numeric_id) const noexcept;
    [[nodiscard]] usize Count(StrView category) const noexcept;
    void Clear() noexcept;

private:
    struct CategoryTable {
        ankerl::unordered_dense::map<Str, u32> str_to_num{};
        ankerl::unordered_dense::map<u32, Str> num_to_str{};
    };

    ankerl::unordered_dense::map<Str, CategoryTable> m_categories{};
};

class CatalogView {
public:
    CatalogView() noexcept = default;
    explicit CatalogView(const GameContent& content) noexcept : m_content(&content), m_catalog(content.CatalogPtr()) {}
    CatalogView(const GameContent& content, const sim::PrototypeDb& catalog,
                const StableIdRegistry* ids = nullptr) noexcept
        : m_content(&content), m_catalog(&catalog), m_ids(ids) {}
    explicit CatalogView(const sim::PrototypeDb& catalog, const StableIdRegistry* ids = nullptr) noexcept
        : m_catalog(&catalog), m_ids(ids) {}

    [[nodiscard]] bool HasContent() const noexcept { return m_content != nullptr; }
    [[nodiscard]] bool HasCatalog() const noexcept { return m_catalog != nullptr; }
    [[nodiscard]] const GameContent* Content() const noexcept { return m_content; }
    [[nodiscard]] const sim::PrototypeDb* Prototypes() const noexcept { return m_catalog; }
    [[nodiscard]] const StableIdRegistry* StableIds() const noexcept { return m_ids; }

    [[nodiscard]] const sim::PrototypeRecord* FindRecord(StrView category, StrView id) const noexcept;
    [[nodiscard]] const sim::PrototypeRecord* FindByNumericId(StrView category, u32 numeric_id) const noexcept;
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

    [[nodiscard]] Opt<Ability> ResolveAbility(u32 ability_id) const;
    [[nodiscard]] Opt<Item> ResolveItem(u32 item_id) const;
    [[nodiscard]] Opt<Enemy> ResolveEnemy(u32 enemy_id) const;
    [[nodiscard]] Opt<Shop> ResolveShop(u32 store_index) const;
    [[nodiscard]] Enemy OverlayEnemy(const Enemy& base) const;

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
    const StableIdRegistry* m_ids = nullptr;
};

void SeedRetailPrototypes(const GameContent* content, sim::PrototypeDb& out_db, StableIdRegistry* ids = nullptr);

[[nodiscard]] sim::ModScriptSet BuildRetailSeedScript(const sim::PrototypeDb& baseline);

// Atomic: leaves host.Prototypes() and ids untouched on failure.
[[nodiscard]] Expected<void, sim::LuauError> RunStage1WithRetailSeed(sim::LuauHost& host,
                                                                     const sim::PrototypeDb& baseline,
                                                                     Span<const sim::ModScriptSet> ordered_mods,
                                                                     StableIdRegistry* ids = nullptr);

} // namespace bof3::core
