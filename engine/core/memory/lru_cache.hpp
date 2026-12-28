#pragma once

// Bounded O(1) LRU cache with dual entry-count and byte-budget eviction and STL container contract.
// Zero third-party header leakage; uses flat contiguous slot storage with an intrusive
// index-based doubly-linked list and open-addressed hash table (zero per-node heap allocs).

#include <engine/core/types.hpp>

#include <algorithm>
#include <bit>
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
inline constexpr usize kLRUMinTableCapacity = 16u;
inline constexpr usize kLRUDefaultMaxEntries = 256u;
inline constexpr usize kLRUDefaultMaxBytes = usize{16} * kBytesPerMiB;
inline constexpr usize kLRUInitialReserveCap = 1024u;
inline constexpr usize kLRURehashLoadNumerator = 7u;
inline constexpr usize kLRURehashLoadDenominator = 10u;

enum class LRUBucketState : u8 { Empty = 0, Occupied = 1, Tombstone = 2 };

struct LRUBucket {
    u64 hash = 0u;
    u32 slot = kLRUInvalid;
    LRUBucketState state = LRUBucketState::Empty;
};

class LRUHashTable {
public:
    explicit LRUHashTable(usize min_cap = kLRUMinTableCapacity) { Reset(min_cap); }

    void Reset(usize new_cap) {
        const usize cap = std::bit_ceil(std::max<usize>(kLRUMinTableCapacity, new_cap));
        m_buckets.assign(cap, LRUBucket{});
        m_tombstones = 0u;
    }

    void clear() noexcept {
        std::ranges::fill(m_buckets, LRUBucket{});
        m_tombstones = 0u;
    }

    [[nodiscard]] usize capacity() const noexcept { return m_buckets.size(); }
    [[nodiscard]] usize Tombstones() const noexcept { return m_tombstones; }

    [[nodiscard]] static usize MaxLoadForCapacity(usize cap) noexcept {
        return (cap / kLRURehashLoadDenominator) * kLRURehashLoadNumerator +
               ((cap % kLRURehashLoadDenominator) * kLRURehashLoadNumerator) / kLRURehashLoadDenominator;
    }

    [[nodiscard]] bool NeedsRehash(usize live_count) const noexcept {
        const usize max_load = MaxLoadForCapacity(m_buckets.size());
        return live_count >= max_load || m_tombstones >= max_load - live_count;
    }

    // Grows only when live occupancy itself exceeds the load factor; otherwise cleans up tombstones in place.
    [[nodiscard]] usize TargetRehashCapacity(usize live_count) const noexcept {
        const usize cap = m_buckets.size();
        if (live_count >= MaxLoadForCapacity(cap)) {
            constexpr usize kMaxPow2 = usize{1} << (std::numeric_limits<usize>::digits - 1);
            return cap < kMaxPow2 ? cap * 2u : cap;
        }
        return cap;
    }

    template <class KeyMatch> [[nodiscard]] usize FindBucket(u64 h, usize live_count, KeyMatch&& match) const {
        if (m_buckets.empty() || live_count == 0u) return m_buckets.size();
        const usize mask = m_buckets.size() - 1u;
        usize idx = static_cast<usize>(h) & mask;
        for (usize probe = 0; probe < m_buckets.size(); ++probe) {
            const LRUBucket& b = m_buckets[idx];
            if (b.state == LRUBucketState::Empty) return m_buckets.size();
            if (b.state == LRUBucketState::Occupied && b.hash == h && match(b.slot)) {
                return idx;
            }
            idx = (idx + 1u) & mask;
        }
        return m_buckets.size();
    }

    [[nodiscard]] u32 SlotAt(usize bucket_idx) const noexcept {
        return bucket_idx == m_buckets.size() ? kLRUInvalid : m_buckets[bucket_idx].slot;
    }

    void InsertBucket(u32 slot_idx, u64 h) noexcept {
        const usize mask = m_buckets.size() - 1u;
        usize idx = static_cast<usize>(h) & mask;
        usize first_tombstone = m_buckets.size();
        for (usize probe = 0; probe < m_buckets.size(); ++probe) {
            LRUBucket& b = m_buckets[idx];
            if (b.state == LRUBucketState::Empty) {
                const usize target = first_tombstone != m_buckets.size() ? first_tombstone : idx;
                if (target == first_tombstone) --m_tombstones;
                m_buckets[target] = LRUBucket{h, slot_idx, LRUBucketState::Occupied};
                return;
            }
            if (b.state == LRUBucketState::Tombstone && first_tombstone == m_buckets.size()) {
                first_tombstone = idx;
            }
            idx = (idx + 1u) & mask;
        }
        if (first_tombstone != m_buckets.size()) {
            --m_tombstones;
            m_buckets[first_tombstone] = LRUBucket{h, slot_idx, LRUBucketState::Occupied};
        }
    }

    void MarkTombstone(usize bucket_idx) noexcept {
        if (bucket_idx == m_buckets.size()) return;
        m_buckets[bucket_idx].state = LRUBucketState::Tombstone;
        m_buckets[bucket_idx].slot = kLRUInvalid;
        ++m_tombstones;
    }

private:
    std::vector<LRUBucket> m_buckets;
    usize m_tombstones = 0u;
};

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
        : m_max_entries(std::max<usize>(1u, max_entries)), m_max_bytes(max_bytes),
          m_table(InitialTableCapacity(m_max_entries)) {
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

        if (m_table.NeedsRehash(m_count)) {
            Rehash(m_table.TargetRehashCapacity(m_count));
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
    [[nodiscard]] usize TableCapacity() const noexcept { return m_table.capacity(); }

    [[nodiscard]] LRUCacheStats Stats() const noexcept {
        return LRUCacheStats{m_count, m_max_entries, m_bytes_used, m_max_bytes, m_hits, m_misses, m_evictions};
    }

    void ResetStats() noexcept {
        m_hits = 0u;
        m_misses = 0u;
        m_evictions = 0u;
    }

private:
    [[nodiscard]] static usize InitialTableCapacity(usize max_entries) noexcept {
        constexpr usize kHalfMax = std::numeric_limits<usize>::max() / 2u;
        const usize doubled = max_entries > kHalfMax ? detail::kLRUInitialReserveCap * 2u : max_entries * 2u;
        return std::max<usize>(detail::kLRUMinTableCapacity, doubled);
    }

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
