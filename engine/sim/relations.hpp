#pragma once

// Uncapped entity relationship store (exclusive 1-to-1 / N-to-1 and multi-target links)
// with sparse reverse indices and automatic on_destroy cleanup (zero dangling targets).

#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>

#include <ankerl/unordered_dense.h>
#include <entt/entity/entity.hpp>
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
    void SetExclusive(entt::entity source, StrID relation, entt::entity target, StrID slot = {});
    bool ClearExclusive(entt::entity source, StrID relation, StrID slot = {});
    [[nodiscard]] entt::entity GetExclusive(entt::entity source, StrID relation, StrID slot = {}) const noexcept;
    [[nodiscard]] std::vector<entt::entity> SourcesForExclusive(entt::entity target, StrID relation) const;

    // Multi-target link keyed by (source, relation).
    void AddMulti(entt::entity source, StrID relation, entt::entity target);
    bool RemoveMulti(entt::entity source, StrID relation, entt::entity target);
    [[nodiscard]] std::vector<entt::entity> GetMulti(entt::entity source, StrID relation) const;
    [[nodiscard]] std::vector<entt::entity> SourcesForMulti(entt::entity target, StrID relation) const;

    // Clears all outgoing and incoming links referencing `entity` in O(degree).
    void OnEntityDestroyed(entt::entity entity);

    void clear();

private:
    struct ExclusiveKey {
        entt::entity source = entt::null;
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
            u64 h = static_cast<u64>(entt::to_integral(k.source));
            HashCombine(h, k.relation.hash);
            HashCombine(h, k.slot.hash);
            return static_cast<usize>(h);
        }
    };

    struct MultiKey {
        entt::entity source = entt::null;
        StrID relation{};

        bool operator==(const MultiKey&) const noexcept = default;
    };

    struct MultiKeyHash {
        [[nodiscard]] usize operator()(const MultiKey& k) const noexcept {
            u64 h = static_cast<u64>(entt::to_integral(k.source));
            HashCombine(h, k.relation.hash);
            return static_cast<usize>(h);
        }
    };

    ankerl::unordered_dense::map<ExclusiveKey, entt::entity, ExclusiveKeyHash> m_exclusive;
    ankerl::unordered_dense::map<entt::entity, std::vector<ExclusiveKey>> m_exclusive_by_source;
    ankerl::unordered_dense::map<entt::entity, std::vector<ExclusiveKey>> m_exclusive_by_target;

    ankerl::unordered_dense::map<MultiKey, std::vector<entt::entity>, MultiKeyHash> m_multi;
    ankerl::unordered_dense::map<entt::entity, std::vector<MultiKey>> m_multi_by_source;
    ankerl::unordered_dense::map<entt::entity, std::vector<MultiKey>> m_multi_by_target;
};

} // namespace sim
