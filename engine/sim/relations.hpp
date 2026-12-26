#pragma once

// Uncapped entity relationship store (exclusive 1-to-1 / N-to-1 and multi-target links)
// with sparse reverse indices and automatic on_destroy cleanup (zero dangling targets).

#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/entity_store.hpp>

#include <ankerl/unordered_dense.h>
#include <vector>

namespace sim {

using core::StrID;
using core::u32;
using core::u64;
using core::usize;

class RelationStore {
public:
    RelationStore() = default;

    // Exclusive N-to-1 / 1-to-1 link keyed by (source, relation, optional slot).
    void SetExclusive(Entity source, StrID relation, Entity target, StrID slot = {});
    bool ClearExclusive(Entity source, StrID relation, StrID slot = {});
    [[nodiscard]] Entity GetExclusive(Entity source, StrID relation, StrID slot = {}) const noexcept;
    [[nodiscard]] std::vector<Entity> SourcesForExclusive(Entity target, StrID relation) const;

    // Multi-target link keyed by (source, relation).
    void AddMulti(Entity source, StrID relation, Entity target);
    bool RemoveMulti(Entity source, StrID relation, Entity target);
    [[nodiscard]] std::vector<Entity> GetMulti(Entity source, StrID relation) const;
    [[nodiscard]] std::vector<Entity> SourcesForMulti(Entity target, StrID relation) const;

    // Clears all outgoing and incoming links referencing `entity` in O(degree).
    void OnEntityDestroyed(Entity entity);

    void clear();

private:
    struct ExclusiveKey {
        Entity source = kNullEntity;
        StrID relation{};
        StrID slot{};

        bool operator==(const ExclusiveKey&) const noexcept = default;
    };

    static constexpr u64 kHashCombineGolden = 0x9E3779B97F4A7C15ULL;
    static constexpr u32 kHashCombineLeftShift = 6u;
    static constexpr u32 kHashCombineRightShift = 2u;

    static constexpr void HashCombine(u64& h, u64 v) noexcept {
        h ^= v + kHashCombineGolden + (h << kHashCombineLeftShift) + (h >> kHashCombineRightShift);
    }

    struct ExclusiveKeyHash {
        [[nodiscard]] usize operator()(const ExclusiveKey& k) const noexcept {
            u64 h = EntityToRaw(k.source);
            HashCombine(h, k.relation.hash);
            HashCombine(h, k.slot.hash);
            return static_cast<usize>(h);
        }
    };

    struct MultiKey {
        Entity source = kNullEntity;
        StrID relation{};

        bool operator==(const MultiKey&) const noexcept = default;
    };

    struct MultiKeyHash {
        [[nodiscard]] usize operator()(const MultiKey& k) const noexcept {
            u64 h = EntityToRaw(k.source);
            HashCombine(h, k.relation.hash);
            return static_cast<usize>(h);
        }
    };

    ankerl::unordered_dense::map<ExclusiveKey, Entity, ExclusiveKeyHash> m_exclusive;
    ankerl::unordered_dense::map<Entity, std::vector<ExclusiveKey>> m_exclusive_by_source;
    ankerl::unordered_dense::map<Entity, std::vector<ExclusiveKey>> m_exclusive_by_target;

    ankerl::unordered_dense::map<MultiKey, std::vector<Entity>, MultiKeyHash> m_multi;
    ankerl::unordered_dense::map<Entity, std::vector<MultiKey>> m_multi_by_source;
    ankerl::unordered_dense::map<Entity, std::vector<MultiKey>> m_multi_by_target;
};

} // namespace sim
