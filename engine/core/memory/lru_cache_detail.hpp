#pragma once

#include <engine/core/types.hpp>

#include <algorithm>
#include <bit>
#include <limits>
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
    [[nodiscard]] bool NeedsRehash(usize live_count) const noexcept {
        return (live_count + m_tombstones + 1u) * kLRURehashLoadDenominator >=
               m_buckets.size() * kLRURehashLoadNumerator;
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

namespace core {} // namespace core
