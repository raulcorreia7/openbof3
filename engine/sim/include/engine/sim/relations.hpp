#pragma once

// Uncapped entity relationship store (exclusive 1-to-1 / N-to-1 and multi-target links)
// with sparse reverse indices and automatic on_destroy cleanup (zero dangling targets).

#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>

#include <ankerl/unordered_dense.h>
#include <entt/entity/entity.hpp>
#include <vector>

namespace sim {

using namespace core;
using core::StrID;

class RelationStore {
public:
    RelationStore() = default;

    // Exclusive N-to-1 / 1-to-1 link keyed by (source, relation, optional slot).
    void set_exclusive(entt::entity source, StrID relation, entt::entity target, StrID slot = {});
    bool clear_exclusive(entt::entity source, StrID relation, StrID slot = {});
    [[nodiscard]] entt::entity get_exclusive(entt::entity source, StrID relation, StrID slot = {}) const noexcept;
    [[nodiscard]] std::vector<entt::entity> sources_for_exclusive(entt::entity target, StrID relation) const;

    // Multi-target link keyed by (source, relation).
    void add_multi(entt::entity source, StrID relation, entt::entity target);
    bool remove_multi(entt::entity source, StrID relation, entt::entity target);
    [[nodiscard]] std::vector<entt::entity> get_multi(entt::entity source, StrID relation) const;
    [[nodiscard]] std::vector<entt::entity> sources_for_multi(entt::entity target, StrID relation) const;

    // Clears all outgoing and incoming links referencing `entity` in O(degree).
    void on_entity_destroyed(entt::entity entity);

    void clear();

private:
    struct ExclusiveKey {
        entt::entity source = entt::null;
        StrID relation{};
        StrID slot{};

        bool operator==(const ExclusiveKey&) const noexcept = default;
    };

    struct ExclusiveKeyHash {
        [[nodiscard]] usize operator()(const ExclusiveKey& k) const noexcept {
            u64 h = static_cast<u64>(entt::to_integral(k.source));
            h ^= k.relation.hash + 0x9E3779B97F4A7C15ULL + (h << 6u) + (h >> 2u);
            h ^= k.slot.hash + 0x9E3779B97F4A7C15ULL + (h << 6u) + (h >> 2u);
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
            h ^= k.relation.hash + 0x9E3779B97F4A7C15ULL + (h << 6u) + (h >> 2u);
            return static_cast<usize>(h);
        }
    };

    ankerl::unordered_dense::map<ExclusiveKey, entt::entity, ExclusiveKeyHash> exclusive_;
    ankerl::unordered_dense::map<entt::entity, std::vector<ExclusiveKey>> exclusive_by_source_;
    ankerl::unordered_dense::map<entt::entity, std::vector<ExclusiveKey>> exclusive_by_target_;

    ankerl::unordered_dense::map<MultiKey, std::vector<entt::entity>, MultiKeyHash> multi_;
    ankerl::unordered_dense::map<entt::entity, std::vector<MultiKey>> multi_by_source_;
    ankerl::unordered_dense::map<entt::entity, std::vector<MultiKey>> multi_by_target_;
};

} // namespace sim
