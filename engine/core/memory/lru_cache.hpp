#pragma once

// Bounded O(1) LRU cache with dual entry-count and byte-budget eviction and STL container contract.
// Uses flat contiguous slot storage with an intrusive index-based doubly-linked list and
// ankerl::unordered_dense::map for O(1) lookup with zero per-node heap allocations.

#include <engine/core/types.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <functional>
#include <iterator>
#include <limits>
#include <utility>
#include <vector>

namespace core {

struct LRUCacheStats {
    usize entries = 0;
    usize max_entries = 0;
    usize bytes_used = 0;
    usize max_bytes = 0;
    u64 hits = 0;
    u64 misses = 0;
    u64 evictions = 0;
};

} // namespace core

namespace core::detail {

inline constexpr u32 kLRUInvalid = std::numeric_limits<u32>::max();
inline constexpr usize kLRUDefaultMaxEntries = 256u;
inline constexpr usize kLRUDefaultMaxBytes = usize{16} * kBytesPerMiB;
inline constexpr usize kLRUInitialReserveCap = 1024u;

template <class Slot> void LruPushFront(std::vector<Slot>& slots, u32& head, u32& tail, u32 idx) noexcept {
    slots[idx].prev = kLRUInvalid;
    slots[idx].next = head;
    if (head != kLRUInvalid) {
        slots[head].prev = idx;
    } else {
        tail = idx;
    }
    head = idx;
}

template <class Slot> void LruUnlink(std::vector<Slot>& slots, u32& head, u32& tail, u32 idx) noexcept {
    const u32 p = slots[idx].prev;
    const u32 n = slots[idx].next;
    if (p != kLRUInvalid) {
        slots[p].next = n;
    } else {
        head = n;
    }
    if (n != kLRUInvalid) {
        slots[n].prev = p;
    } else {
        tail = p;
    }
    slots[idx].prev = kLRUInvalid;
    slots[idx].next = kLRUInvalid;
}

} // namespace core::detail

namespace core {

template <class Key, class Value, class Hash = std::hash<Key>, class KeyEqual = std::equal_to<Key>>
class BoundedLRUCache {
public:
    using key_type = Key;
    using mapped_type = Value;
    using value_type = std::pair<const Key&, Value&>;
    using size_type = usize;
    using difference_type = isize;
    static constexpr u32 kInvalid = detail::kLRUInvalid;

    explicit BoundedLRUCache(usize max_entries = detail::kLRUDefaultMaxEntries,
                             usize max_bytes = detail::kLRUDefaultMaxBytes)
        : m_max_entries(std::max<usize>(1u, max_entries)), m_max_bytes(max_bytes) {
        const usize initial_reserve = std::min<usize>(m_max_entries, detail::kLRUInitialReserveCap);
        m_slots.reserve(initial_reserve);
        m_index.reserve(initial_reserve);
    }

    BoundedLRUCache(const BoundedLRUCache&) = delete;
    BoundedLRUCache& operator=(const BoundedLRUCache&) = delete;
    BoundedLRUCache(BoundedLRUCache&&) noexcept = default;
    BoundedLRUCache& operator=(BoundedLRUCache&&) noexcept = default;

    // O(1) lookup; promotes hit to MRU head.
    template <class K> [[nodiscard]] Value* find(const K& key) {
        const u32 slot_idx = LookupSlot(key);
        if (slot_idx == kInvalid) {
            ++m_misses;
            return nullptr;
        }
        ++m_hits;
        MoveToFront(slot_idx);
        return &m_slots[slot_idx].value;
    }

    template <class K> [[nodiscard]] bool contains(const K& key) const { return LookupSlot(key) != kInvalid; }

    // O(1) insert or update; evicts LRU tail entries until within both entry and byte budgets.
    // Returns false if a single item exceeds max_bytes_ (when max_bytes_ > 0) and was not cached.
    bool Put(Key key, Value value, usize byte_cost = 0u) {
        if (m_max_bytes > 0u && byte_cost > m_max_bytes) {
            (void)erase(key);
            return false;
        }

        const u32 existing = LookupSlot(key);
        if (existing != kInvalid) {
            MoveToFront(existing);
            while (m_count > 1u &&
                   WouldExceedBudget(m_bytes_used - m_slots[existing].byte_cost, byte_cost, m_max_bytes)) {
                EvictTail();
            }
            Slot& s = m_slots[existing];
            m_bytes_used = (m_bytes_used - s.byte_cost) + byte_cost;
            s.value = std::move(value);
            s.byte_cost = byte_cost;
            EvictIfNeeded();
            return true;
        }

        // Ensure room before allocating a new slot if already at capacity.
        while (m_count >= m_max_entries || (m_count > 0u && WouldExceedBudget(m_bytes_used, byte_cost, m_max_bytes))) {
            EvictTail();
        }

        const u32 idx = AllocateSlot();
        Slot& s = m_slots[idx];
        s.key = std::move(key);
        s.value = std::move(value);
        s.byte_cost = byte_cost;
        s.occupied = true;
        s.prev = kInvalid;
        s.next = kInvalid;

        m_index.emplace(s.key, idx);
        detail::LruPushFront(m_slots, m_head, m_tail, idx);
        ++m_count;
        m_bytes_used += byte_cost;
        return true;
    }

    template <class... Args> bool emplace(Key key, Args&&... args) {
        return Put(std::move(key), Value(std::forward<Args>(args)...), 0u);
    }

    template <class K> bool erase(const K& key) {
        const auto it = m_index.find(key);
        if (it == m_index.end()) return false;
        const u32 slot_idx = it->second;
        m_index.erase(it);
        ReleaseSlot(slot_idx);
        return true;
    }

    void clear() noexcept {
        m_slots.clear();
        m_free_list.clear();
        m_index.clear();
        m_head = kInvalid;
        m_tail = kInvalid;
        m_count = 0u;
        m_bytes_used = 0u;
    }

    void SetBudget(usize max_entries, usize max_bytes) {
        m_max_entries = std::max<usize>(1u, max_entries);
        m_max_bytes = max_bytes;
        EvictIfNeeded();
    }

    [[nodiscard]] size_type size() const noexcept { return m_count; }
    [[nodiscard]] bool empty() const noexcept { return m_count == 0u; }
    [[nodiscard]] size_type capacity() const noexcept { return m_max_entries; }
    [[nodiscard]] size_type MaxSize() const noexcept { return m_max_entries; }
    [[nodiscard]] usize BytesUsed() const noexcept { return m_bytes_used; }
    [[nodiscard]] usize MaxBytes() const noexcept { return m_max_bytes; }
    [[nodiscard]] usize MaxEntries() const noexcept { return m_max_entries; }
    [[nodiscard]] usize TableCapacity() const noexcept { return m_index.bucket_count(); }

    [[nodiscard]] LRUCacheStats Stats() const noexcept {
        return LRUCacheStats{m_count, m_max_entries, m_bytes_used, m_max_bytes, m_hits, m_misses, m_evictions};
    }

    void ResetStats() noexcept {
        m_hits = 0u;
        m_misses = 0u;
        m_evictions = 0u;
    }

private:
    [[nodiscard]] static bool WouldExceedBudget(usize current_bytes, usize add_bytes, usize max_bytes) noexcept {
        if (add_bytes > std::numeric_limits<usize>::max() - current_bytes) return true;
        return max_bytes > 0u && current_bytes + add_bytes > max_bytes;
    }

    struct Slot {
        Key key{};
        Value value{};
        usize byte_cost = 0u;
        u32 prev = kInvalid;
        u32 next = kInvalid;
        bool occupied = false;
    };

    template <bool IsConst> class Iterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using mapped_ref = std::conditional_t<IsConst, const Value&, Value&>;
        using value_type = std::pair<const Key&, mapped_ref>;
        using difference_type = isize;
        using SlotVec = std::conditional_t<IsConst, const std::vector<Slot>, std::vector<Slot>>;

        struct ArrowProxy {
            value_type pair;
            [[nodiscard]] const value_type* operator->() const noexcept { return &pair; }
        };

        Iterator() = default;
        Iterator(SlotVec* slots, u32 idx) noexcept : m_slots(slots), m_idx(idx) {}

        [[nodiscard]] value_type operator*() const noexcept {
            auto& s = (*m_slots)[m_idx];
            return {s.key, s.value};
        }

        [[nodiscard]] ArrowProxy operator->() const noexcept { return ArrowProxy{**this}; }

        Iterator& operator++() noexcept {
            if (m_slots != nullptr && m_idx != kInvalid) {
                m_idx = (*m_slots)[m_idx].next;
            }
            return *this;
        }
        Iterator operator++(int) noexcept {
            Iterator copy = *this;
            ++(*this);
            return copy;
        }

        [[nodiscard]] friend bool operator==(const Iterator& a, const Iterator& b) noexcept {
            return a.m_slots == b.m_slots && a.m_idx == b.m_idx;
        }

    private:
        SlotVec* m_slots = nullptr;
        u32 m_idx = kInvalid;
    };

public:
    using iterator = Iterator<false>;
    using const_iterator = Iterator<true>;

    // Iterates in MRU -> LRU order.
    [[nodiscard]] iterator begin() noexcept { return iterator{&m_slots, m_head}; }
    [[nodiscard]] iterator end() noexcept { return iterator{&m_slots, kInvalid}; }
    [[nodiscard]] const_iterator begin() const noexcept { return const_iterator{&m_slots, m_head}; }
    [[nodiscard]] const_iterator end() const noexcept { return const_iterator{&m_slots, kInvalid}; }
    [[nodiscard]] const_iterator cbegin() const noexcept { return begin(); }
    [[nodiscard]] const_iterator cend() const noexcept { return end(); }

private:
    template <class K> [[nodiscard]] u32 LookupSlot(const K& key) const {
        const auto it = m_index.find(key);
        return it == m_index.end() ? kInvalid : it->second;
    }

    [[nodiscard]] u32 AllocateSlot() {
        if (!m_free_list.empty()) {
            const u32 idx = m_free_list.back();
            m_free_list.pop_back();
            return idx;
        }
        const u32 idx = static_cast<u32>(m_slots.size());
        m_slots.emplace_back();
        return idx;
    }

    void ReleaseSlot(u32 slot_idx) {
        detail::LruUnlink(m_slots, m_head, m_tail, slot_idx);
        m_bytes_used -= m_slots[slot_idx].byte_cost;
        m_slots[slot_idx].occupied = false;
        m_slots[slot_idx].key = Key{};
        m_slots[slot_idx].value = Value{};
        m_slots[slot_idx].byte_cost = 0u;
        m_free_list.push_back(slot_idx);
        --m_count;
    }

    void MoveToFront(u32 idx) noexcept {
        if (m_head == idx) return;
        detail::LruUnlink(m_slots, m_head, m_tail, idx);
        detail::LruPushFront(m_slots, m_head, m_tail, idx);
    }

    void EvictTail() {
        if (m_tail == kInvalid) return;
        const u32 victim = m_tail;
        m_index.erase(m_slots[victim].key);
        ReleaseSlot(victim);
        ++m_evictions;
    }

    void EvictIfNeeded() {
        while (m_count > m_max_entries || (m_max_bytes > 0u && m_bytes_used > m_max_bytes && m_count > 0u)) {
            EvictTail();
        }
    }

    usize m_max_entries = detail::kLRUDefaultMaxEntries;
    usize m_max_bytes = detail::kLRUDefaultMaxBytes;
    usize m_count = 0u;
    usize m_bytes_used = 0u;
    u32 m_head = kInvalid;
    u32 m_tail = kInvalid;
    u64 m_hits = 0u;
    u64 m_misses = 0u;
    u64 m_evictions = 0u;

    std::vector<Slot> m_slots;
    std::vector<u32> m_free_list;
    ankerl::unordered_dense::map<Key, u32, Hash, KeyEqual> m_index;
};

} // namespace core
