#pragma once

// Bounded O(1) LRU cache with dual entry-count and byte-budget eviction and STL container contract.
// Zero third-party header leakage; uses flat contiguous slot storage with an intrusive
// index-based doubly-linked list and open-addressed hash table (zero per-node heap allocs).

#include <engine/base/containers/lru_cache_detail.hpp>
#include <engine/base/types.hpp>

#include <algorithm>
#include <functional>
#include <iterator>
#include <utility>
#include <vector>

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
        : m_max_entries(std::max<usize>(1u, max_entries)), m_max_bytes(max_bytes),
          m_table(std::max<usize>(detail::kLRUMinTableCapacity, m_max_entries * 2u)) {
        m_slots.reserve(std::min<usize>(m_max_entries, detail::kLRUInitialReserveCap));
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

    template <class K> [[nodiscard]] const Value* Peek(const K& key) const {
        const u32 slot_idx = lookup_slot(key);
        if (slot_idx == kInvalid) return nullptr;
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
            Slot& s = m_slots[existing];
            m_bytes_used -= s.byte_cost;
            s.value = std::move(value);
            s.byte_cost = byte_cost;
            m_bytes_used += byte_cost;
            MoveToFront(existing);
            EvictIfNeeded();
            return true;
        }

        // Ensure room before allocating a new slot if already at capacity.
        while (m_count >= m_max_entries ||
               (m_max_bytes > 0u && m_bytes_used + byte_cost > m_max_bytes && m_count > 0u)) {
            EvictTail();
        }

        if (m_table.NeedsRehash(m_count)) {
            Rehash(m_table.capacity() * 2u);
        }

        const u32 idx = AllocateSlot();
        Slot& s = m_slots[idx];
        s.key = std::move(key);
        s.value = std::move(value);
        s.byte_cost = byte_cost;
        s.occupied = true;
        s.prev = kInvalid;
        s.next = kInvalid;

        m_table.InsertBucket(idx, ComputeHash(s.key));
        detail::LruPushFront(m_slots, m_head, m_tail, idx);
        ++m_count;
        m_bytes_used += byte_cost;
        return true;
    }

    template <class... Args> bool emplace(Key key, Args&&... args) {
        return Put(std::move(key), Value(std::forward<Args>(args)...), 0u);
    }

    template <class K> bool erase(const K& key) {
        const usize bucket_idx = FindBucket(key);
        if (bucket_idx == m_table.capacity()) return false;
        ReleaseSlot(m_table.SlotAt(bucket_idx), bucket_idx);
        return true;
    }

    void clear() noexcept {
        m_slots.clear();
        m_free_list.clear();
        m_table.clear();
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

    [[nodiscard]] LRUCacheStats Stats() const noexcept {
        return LRUCacheStats{m_count, m_max_entries, m_bytes_used, m_max_bytes, m_hits, m_misses, m_evictions};
    }

    void ResetStats() noexcept {
        m_hits = 0u;
        m_misses = 0u;
        m_evictions = 0u;
    }

private:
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
    template <class K> [[nodiscard]] u64 ComputeHash(const K& key) const {
        const u64 h = static_cast<u64>(m_hasher(key));
        return h == 0u ? 1u : h;
    }

    template <class K> [[nodiscard]] usize FindBucket(const K& key) const {
        return m_table.FindBucket(ComputeHash(key), m_count, [&](u32 slot) { return m_eq(m_slots[slot].key, key); });
    }

    template <class K> [[nodiscard]] u32 LookupSlot(const K& key) const { return m_table.SlotAt(FindBucket(key)); }

    void Rehash(usize new_cap) {
        m_table.Reset(new_cap);
        for (u32 i = 0; i < static_cast<u32>(m_slots.size()); ++i) {
            if (m_slots[i].occupied) {
                m_table.InsertBucket(i, ComputeHash(m_slots[i].key));
            }
        }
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

    void ReleaseSlot(u32 slot_idx, usize bucket_idx) {
        m_table.MarkTombstone(bucket_idx);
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
        ReleaseSlot(victim, FindBucket(m_slots[victim].key));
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
    detail::LRUHashTable m_table;
    Hash m_hasher{};
    KeyEqual m_eq{};
};

} // namespace core
