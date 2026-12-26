#pragma once

// Hierarchical dot-separated gameplay tags (e.g. "State.Debuff.Stun") with
// precomputed ancestor StrID hashes for O(1) prefix matching.

#include <engine/core/memory/small_vector.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <ankerl/unordered_dense.h>

namespace core::memory {

class GameplayTag {
public:
    static constexpr usize kInlineDepth = 4u;

    GameplayTag() = default;

    explicit GameplayTag(StrView name) {
        if (name.empty()) return;
        m_id = StrID{name};
        usize pos = 0u;
        while (pos < name.size()) {
            const usize dot = name.find('.', pos);
            const usize end = dot == StrView::npos ? name.size() : dot;
            if (end > 0u) {
                m_ancestors.push_back(StrID{name.substr(0u, end)});
            }
            if (dot == StrView::npos) break;
            pos = dot + 1u;
        }
    }

    [[nodiscard]] StrID Id() const noexcept { return m_id; }
    [[nodiscard]] bool Empty() const noexcept { return m_id.empty(); }
    [[nodiscard]] Span<const StrID> Ancestors() const noexcept {
        return Span<const StrID>{m_ancestors.data(), m_ancestors.size()};
    }

    [[nodiscard]] bool Matches(StrID prefix_or_exact) const noexcept {
        if (prefix_or_exact.empty() || m_id.empty()) return false;
        for (const StrID anc : m_ancestors) {
            if (anc == prefix_or_exact) return true;
        }
        return false;
    }

    [[nodiscard]] bool Matches(StrView prefix_or_exact) const noexcept { return Matches(StrID{prefix_or_exact}); }

private:
    StrID m_id{};
    SmallVector<StrID, kInlineDepth> m_ancestors{};
};

class TagSet {
public:
    TagSet() = default;

    void Add(const GameplayTag& tag) {
        if (tag.Empty()) return;
        if (!m_exact.insert(tag.Id()).second) return;
        for (const StrID anc : tag.Ancestors()) {
            ++m_prefix_counts[anc];
        }
    }

    void Add(StrView name) { Add(GameplayTag{name}); }

    bool Remove(const GameplayTag& tag) {
        if (tag.Empty()) return false;
        if (m_exact.erase(tag.Id()) == 0u) return false;
        for (const StrID anc : tag.Ancestors()) {
            if (const auto it = m_prefix_counts.find(anc); it != m_prefix_counts.end()) {
                if (it->second <= 1u) {
                    m_prefix_counts.erase(it);
                } else {
                    --it->second;
                }
            }
        }
        return true;
    }

    bool Remove(StrView name) { return Remove(GameplayTag{name}); }

    [[nodiscard]] bool HasExact(StrID tag_id) const noexcept { return m_exact.contains(tag_id); }
    [[nodiscard]] bool HasExact(StrView name) const noexcept { return HasExact(StrID{name}); }
    [[nodiscard]] bool HasPrefix(StrID prefix_id) const noexcept { return m_prefix_counts.contains(prefix_id); }
    [[nodiscard]] bool HasPrefix(StrView prefix) const noexcept { return HasPrefix(StrID{prefix}); }

    [[nodiscard]] bool HasAny(Span<const StrID> prefixes) const noexcept {
        for (const StrID id : prefixes) {
            if (HasPrefix(id)) return true;
        }
        return false;
    }

    [[nodiscard]] bool HasAll(Span<const StrID> prefixes) const noexcept {
        for (const StrID id : prefixes) {
            if (!HasPrefix(id)) return false;
        }
        return true;
    }

    void Clear() noexcept {
        m_exact.clear();
        m_prefix_counts.clear();
    }

    [[nodiscard]] usize Size() const noexcept { return m_exact.size(); }
    [[nodiscard]] bool Empty() const noexcept { return m_exact.empty(); }

private:
    ankerl::unordered_dense::set<StrID> m_exact{};
    ankerl::unordered_dense::map<StrID, u32> m_prefix_counts{};
};

} // namespace core::memory
